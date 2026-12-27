// Talks to Spotify's Web API. Checked against the documentation of December
// 2026: what used to be "Development Mode" is now called the Personal tier.
import type { Track } from "./track";

const ACCOUNTS = "https://accounts.spotify.com";
const CURRENTLY_PLAYING = "https://api.spotify.com/v1/me/player/currently-playing";
export const SCOPE = "user-read-currently-playing";

export type Fetch = (url: string, init?: RequestInit) => Promise<Response>;

export interface Credentials {
  clientId: string;
  clientSecret: string;
}

export type TokenResult =
  | { ok: true; accessToken: string; expiresIn: number; refreshToken: string | null }
  /** `expired` means the stored authorization is gone for good. */
  | { ok: false; expired: boolean; message: string };

export type PlaybackResult =
  | { kind: "playing"; id: string; progressMs: number; track: Track; imageUrl: string | null }
  /** Nothing, a paused song, a podcast or an ad. */
  | { kind: "idle" }
  | { kind: "unauthorized" }
  | { kind: "wait"; ms: number; message: string };

export function authorizeUrl(clientId: string, redirectUri: string, state: string): string {
  const query = new URLSearchParams({
    response_type: "code",
    client_id: clientId,
    scope: SCOPE,
    redirect_uri: redirectUri,
    state,
  });
  return `${ACCOUNTS}/authorize?${query}`;
}

export async function requestToken(
  http: Fetch,
  { clientId, clientSecret }: Credentials,
  grant: Record<string, string>,
): Promise<TokenResult> {
  try {
    const response = await http(`${ACCOUNTS}/api/token`, {
      method: "POST",
      headers: {
        authorization: `Basic ${btoa(`${clientId}:${clientSecret}`)}`,
        "content-type": "application/x-www-form-urlencoded",
      },
      body: new URLSearchParams(grant).toString(),
      signal: AbortSignal.timeout(10_000),
    });
    const body = (await response.json().catch(() => ({}))) as Record<string, unknown>;
    if (response.ok && typeof body.access_token === "string") {
      return {
        ok: true,
        accessToken: body.access_token,
        expiresIn: Number(body.expires_in) || 3600,
        refreshToken: typeof body.refresh_token === "string" ? body.refresh_token : null,
      };
    }
    const error = typeof body.error === "string" ? body.error : `status ${response.status}`;
    return { ok: false, expired: error === "invalid_grant", message: `Spotify sign-in failed: ${error}` };
  } catch {
    return { ok: false, expired: false, message: "Spotify could not be reached" };
  }
}

interface ApiTrack {
  type?: string;
  id?: string | null;
  uri?: string;
  name?: string;
  duration_ms?: number;
  is_local?: boolean;
  artists?: { name?: string }[];
  external_urls?: { spotify?: string };
  album?: { name?: string; images?: { url?: string; width?: number | null }[] };
}

export async function currentlyPlaying(http: Fetch, accessToken: string): Promise<PlaybackResult> {
  let response: Response;
  try {
    response = await http(CURRENTLY_PLAYING, {
      headers: { authorization: `Bearer ${accessToken}` },
      signal: AbortSignal.timeout(10_000),
    });
  } catch {
    return { kind: "wait", ms: 60_000, message: "Spotify could not be reached" };
  }
  if (response.status === 204) return { kind: "idle" };
  if (response.status === 401) return { kind: "unauthorized" };
  const body = (await response.json().catch(() => null)) as {
    is_playing?: boolean;
    progress_ms?: number | null;
    item?: ApiTrack | null;
    error?: { message?: string; reason?: string };
  } | null;

  if (response.status === 429) {
    // A used-up quota lasts, unlike an ordinary rate limit.
    const quota = body?.error?.reason === "QUOTA_EXCEEDED";
    const header = response.headers.get("retry-after");
    const seconds = header === null ? NaN : Number(header);
    const ms = Number.isFinite(seconds) && seconds >= 0 ? seconds * 1000 : quota ? 3_600_000 : 60_000;
    return { kind: "wait", ms: Math.max(ms, 1000), message: quota ? "Spotify quota used up" : "Spotify asked for a break" };
  }
  if (response.status === 403) {
    return {
      kind: "wait",
      ms: 900_000,
      message: "Spotify refused access. The app's owner needs Premium, and you must be on the app's user list.",
    };
  }
  if (!response.ok || !body) {
    return { kind: "wait", ms: 60_000, message: `Spotify answered with status ${response.status}` };
  }

  const item = body.item;
  if (!body.is_playing || !item?.name || (item.type ?? "track") !== "track") return { kind: "idle" };
  return {
    kind: "playing",
    id: item.id ?? item.uri ?? item.name,
    progressMs: Math.max(0, body.progress_ms ?? 0),
    imageUrl: pickImage(item.album?.images ?? []),
    track: {
      title: item.name,
      artist: (item.artists ?? []).map((artist) => artist.name).filter(Boolean).join(", "),
      album: item.album?.name ?? "",
      url: item.external_urls?.spotify ?? null,
      durationMs: item.duration_ms ?? null,
    },
  };
}

/** The smallest cover of at least 300 pixels, from Spotify's own servers only. */
function pickImage(images: { url?: string; width?: number | null }[]): string | null {
  const usable = images.filter(({ url }) => {
    try {
      const { protocol, hostname } = new URL(url ?? "");
      return protocol === "https:" && /\.(scdn\.co|spotifycdn\.com)$/.test(hostname);
    } catch {
      return false;
    }
  });
  const bySize = usable.sort((a, b) => (a.width ?? 0) - (b.width ?? 0));
  return (bySize.find(({ width }) => (width ?? 0) >= 300) ?? bySize.at(-1))?.url ?? null;
}
