import { runInDurableObject } from "cloudflare:test";
import { beforeEach, describe, expect, it } from "vitest";
import type { NowPlaying } from "../src/now-playing";
import { fakeJpeg, T0, World } from "./helpers";

const REDIRECT = "https://earshot.test/setup/spotify/callback";

/** Spotify's side of the conversation. */
class FakeSpotify {
  calls: string[] = [];
  token: () => Response = () =>
    Response.json({ access_token: "access", expires_in: 3600, refresh_token: "refresh" });
  player: () => Response = () => new Response(null, { status: 204 });
  http = async (url: string, init?: RequestInit) => {
    const call = url.includes("/api/token") ? `token ${new URLSearchParams(String(init?.body)).get("grant_type")}`
      : url.includes("currently-playing") ? "player" : url;
    this.calls.push(call);
    if (call.startsWith("token")) return this.token();
    if (call === "player") return this.player();
    return new Response(fakeJpeg());
  };
  play(name: string, progress: number, extra: object = {}, artist = "Band") {
    this.player = () => Response.json({
      is_playing: true, progress_ms: progress, currently_playing_type: "track",
      item: {
        type: "track", id: name, name, duration_ms: 200_000, artists: [{ name: artist }, { name: "Guest" }],
        external_urls: { spotify: `https://open.spotify.com/track/${name}` },
        album: { name: "Album", images: [640, 300, 64].map((width) => ({ width, url: `https://i.scdn.co/image/${width}` })) },
        ...extra,
      },
    });
  }
}

let world: World;
let spotify: FakeSpotify;

async function connect() {
  const url = new URL((await world.stub.spotifyConnect(REDIRECT))!);
  return world.stub.spotifyCallback("code", url.searchParams.get("state")!);
}
/** Lets time pass and runs the alarm if it is due, as Cloudflare would. */
async function pass(ms: number) {
  const end = world.time + ms;
  for (let alarm = await world.alarmAt(); alarm !== null && alarm <= end; alarm = await world.alarmAt()) {
    await world.tick(Math.max(0, alarm - world.time));
    await world.runAlarm();
  }
  await world.tick(end - world.time);
}

beforeEach(async () => {
  world = new World();
  spotify = new FakeSpotify();
  await world.tick(0);
  await runInDurableObject(world.stub, (object: NowPlaying) => {
    object.http = spotify.http;
  });
});

describe("connecting", () => {
  it("uses the authorization code flow with a one-time state", async () => {
    const url = new URL((await world.stub.spotifyConnect(REDIRECT))!);
    expect(url.origin + url.pathname).toBe("https://accounts.spotify.com/authorize");
    expect(Object.fromEntries(url.searchParams)).toMatchObject({
      response_type: "code", client_id: "test-client-id", scope: "user-read-currently-playing", redirect_uri: REDIRECT,
    });
    expect(await world.stub.spotifyCallback("code", "forged")).toMatch(/expired/);
    // The failed attempt used the state up.
    expect(await world.stub.spotifyCallback("code", url.searchParams.get("state")!)).toMatch(/expired/);
    expect(spotify.calls).toEqual([]);
    expect(await connect()).toBeNull();
    expect(await world.stub.spotifyView()).toMatchObject({ state: "ok", authorizedAt: T0 });
  });

  it("never polls before it is connected", async () => {
    expect(await world.alarmAt()).toBeNull();
    expect(await world.stub.spotifyView()).toMatchObject({ state: "off" });
  });
});

describe("polling", () => {
  beforeEach(async () => {
    await connect();
    await pass(0);
    spotify.calls = [];
  });

  it("asks every 60 seconds when idle and every 20 while playing", async () => {
    await pass(180_000);
    expect(spotify.calls).toEqual(["player", "player", "player"]);
    spotify.play("One", 30_000);
    await pass(60_000);
    spotify.calls = [];
    await pass(60_000);
    expect(spotify.calls.filter((call) => call === "player")).toHaveLength(3);
  });

  it("shows a song with its 300 pixel cover and link", async () => {
    spotify.play("One", 30_000);
    await pass(60_000);
    expect(spotify.calls).toContain("https://i.scdn.co/image/300");
    expect(await world.state()).toMatchObject({
      state: "playing", startedAt: world.time - 30_000,
      track: { title: "One", artist: "Band, Guest", url: "https://open.spotify.com/track/One", art: expect.stringMatching(/^\/art\//) },
    });
  });

  it("applies the history rule to what was heard", async () => {
    spotify.play("One", 10_000);
    await pass(60_000);
    spotify.play("Two", 6_000);
    await pass(20_000);
    expect((await world.state()).history).toHaveLength(0);
    // A jump forward is not listening: 28 seconds were heard so far.
    spotify.play("Two", 90_000);
    await pass(20_000);
    expect(await runInDurableObject(world.stub, (_: NowPlaying, ctx: DurableObjectState) =>
      ctx.storage.sql.exec("SELECT * FROM history").toArray())).toHaveLength(0);
    spotify.play("Two", 110_000);
    await pass(20_000);
    spotify.play("Three", 6_000);
    await pass(20_000);
    expect((await world.state()).history.map((item) => item.title)).toEqual(["Two"]);
  });

  it("marks the song as last when Spotify pauses, and skips podcasts", async () => {
    spotify.play("One", 30_000);
    await pass(60_000);
    spotify.player = () => new Response(null, { status: 204 });
    await pass(20_000);
    expect(await world.state()).toMatchObject({ state: "last", track: { title: "One" } });
    spotify.play("Episode", 30_000, { type: "episode" });
    await pass(60_000);
    expect(await world.state()).toMatchObject({ state: "last", track: { title: "One" } });
  });

  it("honours Retry-After", async () => {
    spotify.player = () => new Response("{}", { status: 429, headers: { "retry-after": "500" } });
    await pass(60_000);
    spotify.calls = [];
    await pass(499_000);
    expect(spotify.calls).toEqual([]);
    await pass(1_000);
    expect(spotify.calls).toEqual(["player"]);
  });

  it("backs off for an hour when the quota is used up", async () => {
    spotify.player = () => Response.json({ error: { reason: "QUOTA_EXCEEDED" } }, { status: 429 });
    await pass(60_000);
    expect((await world.alarmAt())! - world.time).toBe(3_600_000);
    expect((await world.stub.spotifyView()).problem).toMatch(/quota/);
  });

  it("renews the access token, and once more after a 401", async () => {
    await pass(3_600_000);
    expect(spotify.calls.filter((call) => call === "token refresh_token")).toHaveLength(1);
    spotify.calls = [];
    let first = true;
    spotify.player = () => {
      if (!first) return new Response(null, { status: 204 });
      first = false;
      return new Response("{}", { status: 401 });
    };
    await pass(60_000);
    expect(spotify.calls).toEqual(["player", "token refresh_token", "player"]);
    expect((await world.stub.spotifyView()).state).toBe("ok");
  });

  it("drops the token on invalid_grant, stops, and asks to reconnect", async () => {
    const laptop = await world.device();
    spotify.play("One", 30_000);
    await pass(60_000);
    spotify.token = () => Response.json({ error: "invalid_grant" }, { status: 400 });
    spotify.player = () => new Response("{}", { status: 401 });
    await pass(20_000);
    expect((await world.stub.spotifyView()).state).toBe("reconnect");
    expect((await world.stub.status(laptop.token)).body.spotify).toBe("reconnect");
    expect((await world.state()).state).toBe("last");
    const stored = await runInDurableObject(world.stub, (_: NowPlaying, ctx: DurableObjectState) =>
      JSON.stringify(ctx.storage.sql.exec("SELECT * FROM settings").toArray()));
    expect(stored).not.toMatch(/refresh"|access"/);
    spotify.calls = [];
    await pass(24 * 3_600_000);
    expect(spotify.calls).toEqual([]);
    spotify.token = new FakeSpotify().token;
    expect(await connect()).toBeNull();
    expect((await world.stub.spotifyView()).state).toBe("ok");
  });

  it("keeps the token through an outage", async () => {
    spotify.player = () => new Response("oops", { status: 503 });
    await pass(3_600_000);
    spotify.token = () => new Response("oops", { status: 503 });
    await pass(3_600_000);
    expect((await world.stub.spotifyView()).state).toBe("ok");
  });

  it("disconnects", async () => {
    await world.stub.spotifyDisconnect();
    expect(await world.alarmAt()).toBeNull();
    expect((await world.stub.spotifyView()).state).toBe("off");
  });
});

describe("together with a computer", () => {
  it("shows a song reported by both once, and lets the computer lead", async () => {
    const laptop = await world.device();
    await connect();
    await laptop.play({ title: "One", artist: "Band", positionMs: 5_000, counted: true });
    spotify.play("One", 20_000);
    await pass(15_000);
    await pass(60_000);
    expect(await world.state()).toMatchObject({ state: "playing", track: { artist: "Band" }, history: [] });

    // Spotify still says "One" for a while after the computer moved on.
    await laptop.play({ title: "Two", artist: "Band" });
    const state = await world.state();
    expect(state.track?.title).toBe("Two");
    expect(state.history.map((item) => item.title)).toEqual(["One"]);
  });

  it("asks Spotify at once when the computer pauses", async () => {
    const laptop = await world.device();
    await connect();
    await laptop.play({ title: "One", artist: "Band", positionMs: 5_000 });
    spotify.play("One", 20_000);
    await pass(5_000);
    spotify.player = () => new Response(null, { status: 204 });
    await laptop.pause({ title: "One", artist: "Band" });
    await pass(0);
    expect((await world.state()).state).toBe("last");
  });

  it("keeps a hidden song hidden", async () => {
    const laptop = await world.device();
    await connect();
    spotify.play("Secret", 20_000);
    await pass(0);
    expect((await world.state()).track?.title).toBe("Secret");
    await laptop.hide({ title: "Secret", artist: "Band" });
    spotify.play("Secret", 60_000);
    await pass(60_000);
    expect((await world.state()).state).toBe("none");
  });
});
