import { DurableObject } from "cloudflare:workers";
import {
  cleanText,
  isSmallJpeg,
  parseUpdate,
  sameSong,
  sha256,
  type Track,
  type Update,
} from "./track";

export const HEARTBEAT_TIMEOUT = 150_000;
export const END_GRACE = 30_000;
export const HISTORY_MAX = 10;
/** A few spare rows, so hiding a track does not leave the list short. */
const HISTORY_KEPT = 20;
/** Artwork is uploaded separately, so allow time for the update that uses it. */
const ART_GRACE = 10 * 60_000;
/** Two sources reporting one song within this time are one play. */
const SAME_PLAY_WINDOW = 90_000;
const MAX_SOCKETS = 2000;

export interface PublicTrack {
  title: string;
  artist: string;
  album: string;
  url: string | null;
  /** Path on this server, or null. */
  art: string | null;
  durationMs: number | null;
}

export interface PublicState {
  state: "playing" | "last" | "none";
  track: PublicTrack | null;
  /** When the song would have started, given its current position. */
  startedAt: number | null;
  /** When it stopped. Null while playing. */
  endedAt: number | null;
  history: (PublicTrack & { playedAt: number })[];
  /** Server clock, so browsers can correct their own. */
  now: number;
}

export interface Reply {
  status: number;
  body: Record<string, unknown>;
}

type SourceRow = {
  source: string;
  state: string;
  title: string | null;
  artist: string;
  album: string;
  url: string | null;
  art: string | null;
  duration_ms: number | null;
  play_id: string;
  started_at: number;
  playing_since: number;
  beat_at: number;
  expected_end: number | null;
  ended_at: number;
  history_id: number | null;
  hidden_title: string | null;
  hidden_artist: string | null;
};

type HistoryRow = {
  id: number;
  title: string;
  artist: string;
  album: string;
  url: string | null;
  art: string | null;
  duration_ms: number | null;
  played_at: number;
  last_at: number;
  sources: string;
};

const UNAUTHORIZED: Reply = { status: 401, body: { error: "unknown device token" } };

export class NowPlaying extends DurableObject<Env> {
  /** Replaced in tests. */
  clock = () => Date.now();
  protected sql: SqlStorage;
  private lastSent = "";

  constructor(ctx: DurableObjectState, env: Env) {
    super(ctx, env);
    this.sql = ctx.storage.sql;
    this.sql.exec(`
      CREATE TABLE IF NOT EXISTS devices (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        name TEXT NOT NULL,
        token_hash TEXT NOT NULL UNIQUE,
        created_at INTEGER NOT NULL
      );
      CREATE TABLE IF NOT EXISTS sources (
        source TEXT PRIMARY KEY,
        state TEXT NOT NULL,
        title TEXT,
        artist TEXT NOT NULL,
        album TEXT NOT NULL,
        url TEXT,
        art TEXT,
        duration_ms INTEGER,
        play_id TEXT NOT NULL,
        started_at INTEGER NOT NULL,
        playing_since INTEGER NOT NULL,
        beat_at INTEGER NOT NULL,
        expected_end INTEGER,
        ended_at INTEGER NOT NULL,
        history_id INTEGER,
        hidden_title TEXT,
        hidden_artist TEXT
      );
      CREATE TABLE IF NOT EXISTS history (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        title TEXT NOT NULL,
        artist TEXT NOT NULL,
        album TEXT NOT NULL,
        url TEXT,
        art TEXT,
        duration_ms INTEGER,
        played_at INTEGER NOT NULL,
        last_at INTEGER NOT NULL,
        sources TEXT NOT NULL
      );
      CREATE TABLE IF NOT EXISTS art (
        hash TEXT PRIMARY KEY,
        bytes BLOB NOT NULL,
        created_at INTEGER NOT NULL
      );
      CREATE TABLE IF NOT EXISTS settings (key TEXT PRIMARY KEY, value TEXT NOT NULL);
    `);
    ctx.setWebSocketAutoResponse(new WebSocketRequestResponsePair("ping", "pong"));
  }

  // --- Called by devices -------------------------------------------------

  async update(token: string, body: unknown): Promise<Reply> {
    const source = await this.device(token);
    if (!source) return UNAUTHORIZED;
    const update = parseUpdate(body);
    if (!update) return { status: 400, body: { error: "invalid update" } };
    const hidden = !this.apply(source, update);
    await this.changed();
    return {
      status: 200,
      body: {
        ok: true,
        hidden,
        needArt: !hidden && update.art !== null && !this.hasArt(update.art),
        ...this.deviceNotes(),
      },
    };
  }

  /** Hides one song. Without a track, hides the device's own, or the visible one. */
  async hide(token: string, body: unknown): Promise<Reply> {
    const source = await this.device(token);
    if (!source) return UNAUTHORIZED;
    const given = body as { title?: unknown; artist?: unknown } | null;
    let song: { title: string; artist: string } | null = null;
    if (given && typeof given === "object" && given.title) {
      song = { title: cleanText(given.title), artist: cleanText(given.artist) };
    } else {
      const own = this.source(source);
      if (own?.title) song = { title: own.title, artist: own.artist };
      else song = this.publicState().track;
    }
    if (song?.title) this.hideSong(song);
    await this.changed();
    return { status: 200, body: { ok: true } };
  }

  async putArt(token: string, hash: string, bytes: Uint8Array): Promise<Reply> {
    if (!(await this.device(token))) return UNAUTHORIZED;
    if (!isSmallJpeg(bytes)) return { status: 415, body: { error: "expected a small JPEG" } };
    if ((await sha256(bytes)) !== hash) {
      return { status: 422, body: { error: "hash does not match the content" } };
    }
    this.storeArt(hash, bytes);
    await this.changed();
    return { status: 201, body: { ok: true } };
  }

  async status(token: string): Promise<Reply> {
    if (!(await this.device(token))) return UNAUTHORIZED;
    return { status: 200, body: { ok: true, ...this.deviceNotes() } };
  }

  // --- Public ------------------------------------------------------------

  getArt(hash: string): Uint8Array | null {
    const row = this.sql
      .exec<{ bytes: ArrayBuffer }>("SELECT bytes FROM art WHERE hash = ?", hash)
      .toArray()[0];
    return row ? new Uint8Array(row.bytes) : null;
  }

  publicState(): PublicState {
    const now = this.clock();
    const rows = this.sql
      .exec<SourceRow>("SELECT * FROM sources WHERE title IS NOT NULL")
      .toArray();
    const playing = rows
      .filter((row) => ending(row, now) === null)
      .sort((a, b) => b.playing_since - a.playing_since)[0];
    const last = rows
      .filter((row) => ending(row, now) !== null)
      .sort((a, b) => ending(b, now)! - ending(a, now)!)[0];
    const history = this.sql
      .exec<HistoryRow>("SELECT * FROM history ORDER BY played_at DESC, id DESC")
      .toArray();

    const row = playing ?? last;
    if (row) {
      return {
        state: playing ? "playing" : "last",
        track: this.publicTrack(row),
        startedAt: row.started_at,
        endedAt: ending(row, now),
        history: this.publicHistory(history.filter((item) => item.id !== row.history_id)),
        now,
      };
    }
    const newest = history.shift();
    return {
      state: newest ? "last" : "none",
      track: newest ? this.publicTrack(newest) : null,
      startedAt: newest ? newest.played_at : null,
      endedAt: newest ? newest.last_at : null,
      history: this.publicHistory(history),
      now,
    };
  }

  /** WebSocket upgrades only. Everything else uses RPC. */
  override async fetch(): Promise<Response> {
    if (this.ctx.getWebSockets().length >= MAX_SOCKETS) {
      return new Response("Too many viewers", { status: 503 });
    }
    const { 0: client, 1: server } = new WebSocketPair();
    this.ctx.acceptWebSocket(server);
    server.send(JSON.stringify(this.publicState()));
    return new Response(null, { status: 101, webSocket: client });
  }

  override webSocketMessage(ws: WebSocket): void {
    // Viewers have nothing to say. "ping" is answered without waking this object.
    ws.close(1008, "unexpected message");
  }

  override webSocketClose(ws: WebSocket): void {
    try {
      ws.close();
    } catch {
      // Already closed.
    }
  }

  // --- Admin (the Worker checks ADMIN_TOKEN first) -------------------------

  listDevices(): { id: number; name: string; lastSeen: number | null }[] {
    return this.sql
      .exec<{ id: number; name: string; lastSeen: number | null }>(
        `SELECT d.id, d.name, s.beat_at AS lastSeen FROM devices d
         LEFT JOIN sources s ON s.source = 'device:' || d.id ORDER BY d.id`,
      )
      .toArray();
  }

  /** The token is returned once. Only its hash is stored. */
  async addDevice(name: string): Promise<string> {
    const random = crypto.getRandomValues(new Uint8Array(24));
    const token = "es_" + btoa(String.fromCharCode(...random)).replace(/\+/g, "-").replace(/\//g, "_");
    this.sql.exec(
      "INSERT INTO devices (name, token_hash, created_at) VALUES (?, ?, ?)",
      cleanText(name, 60) || "Unnamed computer",
      await sha256(token),
      this.clock(),
    );
    return token;
  }

  async removeDevice(id: number): Promise<void> {
    this.sql.exec("DELETE FROM devices WHERE id = ?", id);
    this.sql.exec("DELETE FROM sources WHERE source = ?", `device:${id}`);
    await this.changed();
  }

  // --- State rules ---------------------------------------------------------

  /** Records what one source is doing. Returns false when the song is hidden. */
  protected apply(source: string, update: Update): boolean {
    const now = this.clock();
    const old = this.source(source);

    const stopped = update.state !== "playing";
    const track = update.track;
    if (
      track &&
      old?.hidden_title &&
      sameSong({ title: old.hidden_title, artist: old.hidden_artist ?? "" }, track)
    ) {
      return false;
    }
    if (stopped) {
      const endedAt = now - update.ageMs;
      // A device that was offline may report the pause of a song it never got to announce.
      const missed = track?.title && update.playId && old?.play_id !== update.playId;
      if (missed) this.recordMissed(source, update, track, endedAt);
      else if (old?.title && old.state === "playing") {
        this.sql.exec(
          "UPDATE sources SET state = 'last', ended_at = ? WHERE source = ?",
          ending(old, now) ?? Math.max(endedAt, old.beat_at),
          source,
        );
      }
      return true;
    }
    if (!track) return true;

    const wasPlaying = old !== null && old.title !== null && ending(old, now) === null;
    const samePlay =
      old !== null &&
      old.play_id === update.playId &&
      old.title === track.title &&
      old.artist === track.artist;

    const position =
      update.positionMs ?? (samePlay ? Math.max(0, now - old.started_at) : 0);
    let startedAt = now - position;
    // Ignore small jitter, so heartbeats do not look like changes to viewers.
    if (samePlay && Math.abs(startedAt - old.started_at) < 2000) startedAt = old.started_at;

    let expectedEnd: number | null = null;
    if (track.durationMs) {
      expectedEnd = startedAt + track.durationMs;
      // A player stuck at the end keeps reporting "at the end". Do not extend it.
      if (position >= track.durationMs) {
        expectedEnd = samePlay && old.expected_end ? Math.min(old.expected_end, now) : now;
      }
    }

    const art = update.art ?? (samePlay ? old.art : null);
    let historyId = samePlay ? old.history_id : null;
    if (historyId !== null) {
      this.sql.exec(
        "UPDATE history SET last_at = ?, art = coalesce(?, art), url = coalesce(?, url) WHERE id = ?",
        now, art, track.url, historyId,
      );
    } else if (update.counted) {
      historyId = this.addHistory(source, track, art, startedAt, now);
    }

    this.writeSource({
      source, state: "playing", title: track.title, artist: track.artist, album: track.album,
      url: track.url, art, duration_ms: track.durationMs, play_id: update.playId,
      started_at: startedAt, playing_since: wasPlaying ? old.playing_since : now, beat_at: now,
      expected_end: expectedEnd, ended_at: 0, history_id: historyId,
    });
    return true;
  }

  private recordMissed(source: string, update: Update, track: Track, endedAt: number): void {
    const startedAt = endedAt - (update.positionMs ?? 0);
    this.writeSource({
      source, state: "last", title: track.title, artist: track.artist, album: track.album,
      url: track.url, art: update.art, duration_ms: track.durationMs, play_id: update.playId,
      started_at: startedAt, playing_since: 0, beat_at: this.clock(), expected_end: null,
      ended_at: endedAt,
      history_id: update.counted
        ? this.addHistory(source, track, update.art, startedAt, endedAt)
        : null,
    });
  }

  private writeSource(row: Omit<SourceRow, "hidden_title" | "hidden_artist">): void {
    this.sql.exec(
      `INSERT OR REPLACE INTO sources
        (source, state, title, artist, album, url, art, duration_ms, play_id, started_at,
         playing_since, beat_at, expected_end, ended_at, history_id, hidden_title, hidden_artist)
       VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, NULL, NULL)`,
      row.source, row.state, row.title, row.artist, row.album, row.url, row.art,
      row.duration_ms, row.play_id, row.started_at, row.playing_since, row.beat_at,
      row.expected_end, row.ended_at, row.history_id,
    );
  }

  private addHistory(
    source: string, track: Track, art: string | null, startedAt: number, now: number,
  ): number {
    // Another source may already have counted this play, for example Spotify's
    // own API and the desktop app.
    const recent = this.sql
      .exec<HistoryRow>("SELECT * FROM history WHERE last_at > ? ORDER BY id DESC", now - SAME_PLAY_WINDOW)
      .toArray()
      .find((row) => sameSong(row, track) && !row.sources.split(",").includes(source));
    if (recent) {
      this.sql.exec(
        `UPDATE history SET last_at = ?, sources = sources || ',' || ?,
         art = coalesce(art, ?), url = coalesce(url, ?) WHERE id = ?`,
        now, source, art, track.url, recent.id,
      );
      return recent.id;
    }
    const { id } = this.sql
      .exec<{ id: number }>(
        `INSERT INTO history (title, artist, album, url, art, duration_ms, played_at, last_at, sources)
         VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?) RETURNING id`,
        track.title, track.artist, track.album, track.url, art, track.durationMs, startedAt, now, source,
      )
      .one();
    this.sql.exec(
      "DELETE FROM history WHERE id NOT IN (SELECT id FROM history ORDER BY id DESC LIMIT ?)",
      HISTORY_KEPT,
    );
    return id;
  }

  private hideSong(song: { title: string; artist: string }): void {
    for (const row of this.sql.exec<HistoryRow>("SELECT * FROM history").toArray()) {
      if (sameSong(row, song)) this.sql.exec("DELETE FROM history WHERE id = ?", row.id);
    }
    // Every source forgets the song and ignores it until it plays something
    // else, so a second source cannot put it back.
    for (const row of this.sql.exec<SourceRow>("SELECT * FROM sources").toArray()) {
      const showing = row.title !== null && sameSong({ title: row.title, artist: row.artist }, song);
      this.sql.exec(
        `UPDATE sources SET hidden_title = ?, hidden_artist = ?
         ${showing ? ", state = 'last', title = NULL, artist = '', album = '', url = NULL, art = NULL, history_id = NULL" : ""}
         WHERE source = ?`,
        song.title, song.artist, row.source,
      );
    }
    this.collectArt(0);
  }

  // --- Internals -------------------------------------------------------------

  /** Extra facts for the agent's tray menu. */
  protected deviceNotes(): Record<string, unknown> {
    return {};
  }

  /** Runs after every change: tells viewers, plans the next alarm, tidies up. */
  protected async changed(): Promise<void> {
    this.collectArt(ART_GRACE);
    this.broadcast();
    await this.plan();
  }

  private broadcast(): void {
    const state = this.publicState();
    const key = JSON.stringify({ ...state, now: 0 });
    if (key === this.lastSent) return;
    this.lastSent = key;
    const message = JSON.stringify(state);
    for (const ws of this.ctx.getWebSockets()) {
      try {
        ws.send(message);
      } catch {
        // The socket is closing.
      }
    }
  }

  /** The earliest time something changes without a new update arriving. */
  protected nextWake(): number | null {
    const now = this.clock();
    const deadlines = this.sql
      .exec<SourceRow>("SELECT * FROM sources WHERE state = 'playing' AND title IS NOT NULL")
      .toArray()
      .filter((row) => ending(row, now) === null)
      .map(deadline);
    return deadlines.length ? Math.min(...deadlines) : null;
  }

  protected async plan(): Promise<void> {
    const next = this.nextWake();
    if (next === null) await this.ctx.storage.deleteAlarm();
    else await this.ctx.storage.setAlarm(next);
  }

  override async alarm(): Promise<void> {
    await this.changed();
  }

  protected source(source: string): SourceRow | null {
    return (
      this.sql.exec<SourceRow>("SELECT * FROM sources WHERE source = ?", source).toArray()[0] ?? null
    );
  }

  private async device(token: string): Promise<string | null> {
    if (!token) return null;
    const row = this.sql
      .exec<{ id: number }>("SELECT id FROM devices WHERE token_hash = ?", await sha256(token))
      .toArray()[0];
    return row ? `device:${row.id}` : null;
  }

  protected hasArt(hash: string): boolean {
    return this.sql.exec("SELECT 1 FROM art WHERE hash = ?", hash).toArray().length > 0;
  }

  protected storeArt(hash: string, bytes: Uint8Array): void {
    this.sql.exec(
      "INSERT OR IGNORE INTO art (hash, bytes, created_at) VALUES (?, ?, ?)",
      hash, bytes as Uint8Array<ArrayBuffer>, this.clock(),
    );
  }

  private collectArt(grace: number): void {
    this.sql.exec(
      `DELETE FROM art WHERE created_at <= ?
       AND hash NOT IN (SELECT art FROM sources WHERE art IS NOT NULL)
       AND hash NOT IN (SELECT art FROM history WHERE art IS NOT NULL)`,
      this.clock() - grace,
    );
  }

  private publicTrack(row: SourceRow | HistoryRow): PublicTrack {
    return {
      title: row.title!,
      artist: row.artist,
      album: row.album,
      url: row.url,
      art: row.art && this.hasArt(row.art) ? `/art/${row.art}` : null,
      durationMs: row.duration_ms,
    };
  }

  private publicHistory(rows: HistoryRow[]) {
    return rows
      .slice(0, HISTORY_MAX)
      .map((row) => ({ ...this.publicTrack(row), playedAt: row.played_at }));
  }
}

/** When a "playing" row stops counting as playing if nothing more is heard. */
function deadline(row: SourceRow): number {
  const beat = row.beat_at + HEARTBEAT_TIMEOUT;
  return row.expected_end === null ? beat : Math.min(beat, row.expected_end + END_GRACE);
}

/** When this source stopped, or null while it is playing. */
function ending(row: SourceRow, now: number): number | null {
  if (row.state !== "playing") return row.ended_at;
  if (now < deadline(row)) return null;
  return row.expected_end !== null && row.expected_end + END_GRACE <= row.beat_at + HEARTBEAT_TIMEOUT
    ? row.expected_end
    : row.beat_at;
}
