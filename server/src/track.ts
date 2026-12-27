// Pure helpers for untrusted track data. No I/O here.

export interface Track {
  title: string;
  artist: string;
  album: string;
  url: string | null;
  durationMs: number | null;
}

export interface Update {
  state: "playing" | "paused" | "stopped";
  /** Changes every time a song starts, so a looped song counts as a new play. */
  playId: string;
  /** True once the listener has heard enough for the song to enter the history. */
  counted: boolean;
  positionMs: number | null;
  /** How long ago the device noticed this, for updates delayed by being offline. */
  ageMs: number;
  /** SHA-256 of the JPEG artwork, in hex. */
  art: string | null;
  track: Track | null;
}

export const MAX_TEXT = 200;
export const MAX_URL = 500;
export const MAX_ART_BYTES = 128 * 1024;
export const MAX_ART_SIDE = 640;
const MAX_DURATION = 24 * 60 * 60 * 1000;

export const HASH = /^[0-9a-f]{64}$/;

/** Removes control and text-direction characters, then caps the length. */
export function cleanText(value: unknown, max = MAX_TEXT): string {
  if (typeof value !== "string") return "";
  const text = value
    .slice(0, max * 8)
    .toWellFormed()
    .replace(/[\u0000-\u001f\u007f-\u009f\u2028\u2029]+/g, " ")
    .replace(/[\u200e\u200f\u202a-\u202e\u2066-\u2069\ufeff\ufffe\uffff]/g, "")
    .replace(/\s+/g, " ")
    .trim();
  const chars = [...text];
  return chars.length > max ? chars.slice(0, max - 1).join("").trimEnd() + "…" : text;
}

export function cleanUrl(value: unknown): string | null {
  if (typeof value !== "string" || value.length > MAX_URL) return null;
  try {
    const url = new URL(value);
    if (url.protocol !== "https:" || url.username || url.password) return null;
    return url.href.length > MAX_URL ? null : url.href;
  } catch {
    return null;
  }
}

function cleanMs(value: unknown): number | null {
  if (typeof value !== "number" || !Number.isFinite(value) || value < 0) return null;
  return Math.min(Math.round(value), MAX_DURATION);
}

/** Returns null when the body is not a usable update. */
export function parseUpdate(body: unknown): Update | null {
  if (typeof body !== "object" || body === null) return null;
  const b = body as Record<string, unknown>;
  if (b.state !== "playing" && b.state !== "paused" && b.state !== "stopped") return null;

  let track: Track | null = null;
  if (typeof b.track === "object" && b.track !== null) {
    const t = b.track as Record<string, unknown>;
    track = {
      title: cleanText(t.title),
      artist: cleanText(t.artist),
      album: cleanText(t.album),
      url: cleanUrl(t.url),
      durationMs: cleanMs(t.durationMs) || null,
    };
  }
  if (b.state === "playing" && !track?.title) return null;

  return {
    state: b.state,
    playId: cleanText(b.playId, 64),
    counted: b.counted === true,
    positionMs: cleanMs(b.positionMs),
    ageMs: cleanMs(b.ageMs) ?? 0,
    art: typeof b.art === "string" && HASH.test(b.art) ? b.art : null,
    track,
  };
}

function simplify(text: string): string {
  const lower = text.toLowerCase();
  const simple = lower
    .normalize("NFKD")
    .replace(/\p{M}+/gu, "")
    .replace(/[([](feat|ft|with)\b[^)\]]*[)\]]/g, " ")
    .replace(/\s(feat|ft)\.?\s.*$/g, " ")
    .replace(/[([][^)\]]*\bremaster(ed)?\b[^)\]]*[)\]]/g, " ")
    .replace(/\s-\s[^-]*\bremaster(ed)?\b.*$/g, " ")
    .replace(/[^\p{L}\p{N}]+/gu, " ")
    .trim();
  // Titles made only of symbols would otherwise all look equal.
  return simple || lower.trim();
}

function artistNames(artist: string): string[] {
  return artist
    .split(/[,;&/]|\s(?:feat|ft)\.?\s|\s(?:x|and)\s/i)
    .map(simplify)
    .filter(Boolean);
}

/**
 * Different players describe one song differently ("A, B" against "A", or a
 * "- Remastered" suffix), so compare simplified titles and any shared artist.
 */
export function sameSong(
  a: { title: string; artist: string },
  b: { title: string; artist: string },
): boolean {
  if (simplify(a.title) !== simplify(b.title)) return false;
  const left = artistNames(a.artist);
  const right = artistNames(b.artist);
  if (left.length === 0 || right.length === 0) return left.length === right.length;
  return left.some((name) => right.includes(name));
}

/** Enough listening for the history: 30 seconds, or half of a shorter song. */
export function isCounted(playedMs: number, durationMs: number | null): boolean {
  return playedMs >= (durationMs ? Math.min(30_000, durationMs / 2) : 30_000);
}

/** Reads the pixel size from a JPEG header. Returns null for anything else. */
export function jpegSize(bytes: Uint8Array): { width: number; height: number } | null {
  if (bytes.length < 4 || bytes[0] !== 0xff || bytes[1] !== 0xd8 || bytes[2] !== 0xff) return null;
  let i = 2;
  while (i + 9 < bytes.length) {
    if (bytes[i] !== 0xff) return null;
    const marker = bytes[i + 1]!;
    if (marker === 0xff) {
      i++;
      continue;
    }
    const length = (bytes[i + 2]! << 8) | bytes[i + 3]!;
    const isFrame = marker >= 0xc0 && marker <= 0xcf && ![0xc4, 0xc8, 0xcc].includes(marker);
    if (isFrame) {
      return {
        height: (bytes[i + 5]! << 8) | bytes[i + 6]!,
        width: (bytes[i + 7]! << 8) | bytes[i + 8]!,
      };
    }
    if (length < 2 || marker === 0xda) return null;
    i += 2 + length;
  }
  return null;
}

export function isSmallJpeg(bytes: Uint8Array): boolean {
  if (bytes.length > MAX_ART_BYTES) return false;
  const size = jpegSize(bytes);
  return (
    size !== null &&
    size.width > 0 &&
    size.height > 0 &&
    size.width <= MAX_ART_SIDE &&
    size.height <= MAX_ART_SIDE
  );
}

export async function sha256(data: string | Uint8Array): Promise<string> {
  const bytes = typeof data === "string" ? new TextEncoder().encode(data) : data;
  const digest = await crypto.subtle.digest("SHA-256", bytes as Uint8Array<ArrayBuffer>);
  return [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, "0")).join("");
}
