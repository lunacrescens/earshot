import { NowPlaying, type Reply } from "./now-playing";
import { cardSvg, loginPage, overlayHtml, type Pairing, setupPage } from "./pages";
import { cleanText, HASH, MAX_ART_BYTES } from "./track";

export { NowPlaying };

const MAX_JSON = 16 * 1024;
const SESSION_MS = 60 * 60 * 1000;
const COOKIE = "earshot_setup";

const PUBLIC = {
  "access-control-allow-origin": "*",
  "cache-control": "no-store",
  "x-content-type-options": "nosniff",
};

type Stub = DurableObjectStub<NowPlaying>;

export default {
  async fetch(request, env): Promise<Response> {
    const url = new URL(request.url);
    const stub = env.EARSHOT.get(env.EARSHOT.idFromName("main"));
    try {
      return await route(request, url, env, stub);
    } catch (error) {
      console.error("request failed", url.pathname, error);
      return json(500, { error: "internal error" });
    }
  },
} satisfies ExportedHandler<Env>;

async function route(request: Request, url: URL, env: Env, stub: Stub): Promise<Response> {
  const { method } = request;
  const path = url.pathname;
  const isRead = method === "GET" || method === "HEAD";

  if (path === "/api/now") {
    if (method === "OPTIONS") {
      return new Response(null, {
        status: 204,
        headers: { ...PUBLIC, "access-control-allow-methods": "GET", "access-control-allow-headers": "*" },
      });
    }
    return isRead ? Response.json(await stub.publicState(), { headers: PUBLIC }) : notAllowed("GET");
  }
  if (path === "/api/live") {
    if (request.headers.get("upgrade")?.toLowerCase() !== "websocket") {
      return json(426, { error: "expected a WebSocket" });
    }
    return stub.fetch(request);
  }
  if (path === "/api/update") {
    if (method !== "POST") return notAllowed("POST");
    const body = await readJson(request);
    return body === undefined
      ? json(400, { error: "invalid JSON" })
      : reply(await stub.update(bearer(request), body));
  }
  if (path === "/api/current") {
    if (method !== "DELETE") return notAllowed("DELETE");
    return reply(await stub.hide(bearer(request), (await readJson(request)) ?? null));
  }
  if (path === "/api/status") {
    return isRead ? reply(await stub.status(bearer(request))) : notAllowed("GET");
  }
  if (path.startsWith("/art/")) {
    const hash = path.slice("/art/".length);
    if (!HASH.test(hash)) return json(404, { error: "not found" });
    if (method === "PUT") {
      const bytes = await readBytes(request, MAX_ART_BYTES);
      return bytes
        ? reply(await stub.putArt(bearer(request), hash, bytes))
        : json(413, { error: "image too large" });
    }
    if (!isRead) return notAllowed("GET, PUT");
    const art = await stub.getArt(hash);
    if (!art) return json(404, { error: "not found" });
    return new Response(art as Uint8Array<ArrayBuffer>, {
      headers: {
        ...PUBLIC,
        "content-type": "image/jpeg",
        "cache-control": "public, max-age=86400, immutable",
        "cross-origin-resource-policy": "cross-origin",
        "content-security-policy": "default-src 'none'; sandbox",
      },
    });
  }
  if (path === "/card.svg") {
    if (!isRead) return notAllowed("GET");
    const state = await stub.publicState();
    const art = state.track?.art ? await stub.getArt(state.track.art.slice("/art/".length)) : null;
    return new Response(cardSvg(state, art), {
      headers: {
        ...PUBLIC,
        "content-type": "image/svg+xml; charset=utf-8",
        // GitHub's image proxy keeps a copy unless told not to.
        "cache-control": "no-cache, no-store, must-revalidate, max-age=0",
        expires: "0",
        pragma: "no-cache",
        "content-security-policy": "default-src 'none'; img-src data:; style-src 'unsafe-inline'",
      },
    });
  }
  if (path === "/overlay") {
    if (!isRead) return notAllowed("GET");
    const history = Math.min(10, Math.max(0, Number.parseInt(url.searchParams.get("history") ?? "0") || 0));
    return html(200, overlayHtml(history), {
      "content-security-policy":
        "default-src 'none'; script-src 'self'; style-src 'unsafe-inline'; img-src 'self'; connect-src 'self'",
    });
  }
  if (path === "/setup" || path.startsWith("/setup/")) return setup(request, url, env, stub);
  if (path === "/" && isRead) return new Response("Earshot is running. To connect a computer, open the Earshot app on it.\n");
  return json(404, { error: "not found" });
}

// --- /setup ------------------------------------------------------------------

async function setup(request: Request, url: URL, env: Env, stub: Stub): Promise<Response> {
  const admin = env.ADMIN_TOKEN ?? "";
  if (admin.length < 16) {
    return html(503, loginPage({ message: "Set the ADMIN_TOKEN secret to at least 16 characters, then reload." }));
  }
  const post = request.method === "POST";
  if (!post && request.method !== "GET") return notAllowed("GET, POST");
  const path = url.pathname;

  // Scripts can add a computer with the admin token as a bearer token.
  if (post && path === "/setup/devices" && request.headers.has("authorization")) {
    if (!(await same(bearer(request), admin))) return json(401, { error: "wrong setup password" });
    const body = (await readJson(request)) as { name?: string } | undefined;
    return json(201, { token: await stub.addDevice(String(body?.name ?? "")) });
  }

  // Browsers always send Origin with a POST. This stops other sites from posting here.
  if (post && request.headers.get("origin") !== url.origin) return html(403, loginPage({ message: "Wrong origin." }));
  const form = post ? await readForm(request) : new URLSearchParams();
  // Earshot opens /setup?pair=…&name=… to connect the computer it runs on.
  const pairing = readPairing(post ? form : url.searchParams);

  if (post && path === "/setup/login") {
    if (!(await same(form.get("token") ?? "", admin))) {
      return html(401, loginPage({ message: "That password is not right.", pairing }));
    }
    const expires = Date.now() + SESSION_MS;
    const secure = url.protocol === "https:" ? "; Secure" : "";
    return redirect(pairing ? `/setup?${new URLSearchParams({ ...pairing })}` : "/setup", {
      "set-cookie": `${COOKIE}=${expires}.${await sign(admin, `setup:${expires}`)}; Path=/setup; HttpOnly; SameSite=Lax; Max-Age=${SESSION_MS / 1000}${secure}`,
    });
  }
  if (!(await hasSession(request, admin))) return html(post ? 401 : 200, loginPage({ pairing }));

  const show = async (extra: Partial<Parameters<typeof setupPage>[0]> = {}) =>
    html(200, setupPage({
      origin: url.origin,
      devices: await stub.listDevices(),
      spotify: await stub.spotifyView(),
      ...extra,
    }));

  if (path === "/setup" && !post) return show({ pairing });
  if (path === "/setup/devices/approve" && post) {
    if (!pairing) return show({ message: "That link is not complete. Start again in Earshot." });
    await stub.approveDevice(pairing.name, pairing.pair);
    return show({ message: `${pairing.name || "Your computer"} is connected. You can close this page and go back to Earshot.` });
  }
  if (path === "/setup/devices" && post) {
    const name = form.get("name") ?? "";
    return show({ newDevice: { name, token: await stub.addDevice(name) } });
  }
  if (path === "/setup/devices/remove" && post) {
    await stub.removeDevice(Number(form.get("id")));
    return redirect("/setup");
  }
  if (path === "/setup/spotify/connect" && post) {
    const target = await stub.spotifyConnect(`${url.origin}/setup/spotify/callback`);
    return redirect(target ?? "/setup");
  }
  if (path === "/setup/spotify/callback" && !post) {
    const denied = url.searchParams.get("error");
    const problem = denied
      ? "Spotify was not connected."
      : await stub.spotifyCallback(url.searchParams.get("code") ?? "", url.searchParams.get("state") ?? "");
    // Redirecting drops the one-time code from the address bar.
    return problem ? show({ message: problem }) : redirect("/setup");
  }
  if (path === "/setup/spotify/disconnect" && post) {
    await stub.spotifyDisconnect();
    return redirect("/setup");
  }
  return html(404, loginPage({ message: "Page not found." }));
}

/** `pair` is the SHA-256 of a token that so far only the agent knows. */
function readPairing(params: URLSearchParams): Pairing | undefined {
  const pair = params.get("pair") ?? "";
  return HASH.test(pair) ? { pair, name: cleanText(params.get("name"), 60) } : undefined;
}

async function hasSession(request: Request, admin: string): Promise<boolean> {
  const cookie = request.headers.get("cookie")?.match(new RegExp(`(?:^|;\\s*)${COOKIE}=(\\d+)\\.([0-9a-f]+)`));
  if (!cookie || Number(cookie[1]) < Date.now()) return false;
  return same(cookie[2]!, await sign(admin, `setup:${cookie[1]}`));
}

async function sign(secret: string, text: string): Promise<string> {
  const encoder = new TextEncoder();
  const key = await crypto.subtle.importKey(
    "raw", encoder.encode(secret), { name: "HMAC", hash: "SHA-256" }, false, ["sign"],
  );
  const signature = await crypto.subtle.sign("HMAC", key, encoder.encode(text));
  return [...new Uint8Array(signature)].map((b) => b.toString(16).padStart(2, "0")).join("");
}

/** Compares hashes, so timing reveals neither the content nor the length. */
async function same(a: string, b: string): Promise<boolean> {
  const encoder = new TextEncoder();
  const [left, right] = await Promise.all(
    [a, b].map((text) => crypto.subtle.digest("SHA-256", encoder.encode(text))),
  );
  return crypto.subtle.timingSafeEqual(left!, right!);
}

// --- Small helpers -------------------------------------------------------------

function bearer(request: Request): string {
  return request.headers.get("authorization")?.match(/^Bearer\s+(\S{1,200})$/i)?.[1] ?? "";
}

async function readBytes(request: Request, max: number): Promise<Uint8Array | null> {
  if (Number(request.headers.get("content-length") ?? 0) > max) return null;
  if (!request.body) return new Uint8Array();
  const chunks: Uint8Array[] = [];
  let size = 0;
  for await (const chunk of request.body as ReadableStream<Uint8Array>) {
    size += chunk.length;
    if (size > max) return null;
    chunks.push(chunk);
  }
  const all = new Uint8Array(size);
  let offset = 0;
  for (const chunk of chunks) {
    all.set(chunk, offset);
    offset += chunk.length;
  }
  return all;
}

async function readJson(request: Request): Promise<unknown> {
  const bytes = await readBytes(request, MAX_JSON);
  if (!bytes) return undefined;
  try {
    return JSON.parse(new TextDecoder().decode(bytes));
  } catch {
    return undefined;
  }
}

async function readForm(request: Request): Promise<URLSearchParams> {
  const bytes = await readBytes(request, MAX_JSON);
  return new URLSearchParams(bytes ? new TextDecoder().decode(bytes) : "");
}

function json(status: number, body: unknown): Response {
  return Response.json(body, { status, headers: { "cache-control": "no-store" } });
}

function reply({ status, body }: Reply): Response {
  return json(status, body);
}

function notAllowed(allow: string): Response {
  return Response.json({ error: "method not allowed" }, { status: 405, headers: { allow } });
}

function redirect(location: string, headers: Record<string, string> = {}): Response {
  return new Response(null, { status: 303, headers: { location, "cache-control": "no-store", ...headers } });
}

function html(status: number, body: string, headers: Record<string, string> = {}): Response {
  return new Response(body, {
    status,
    headers: {
      "content-type": "text/html; charset=utf-8",
      "cache-control": "no-store",
      "x-content-type-options": "nosniff",
      "referrer-policy": "same-origin",
      "content-security-policy":
        "default-src 'none'; style-src 'unsafe-inline'; form-action 'self' https://accounts.spotify.com; frame-ancestors 'none'; base-uri 'none'",
      ...headers,
    },
  });
}
