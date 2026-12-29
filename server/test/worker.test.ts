import { exports } from "cloudflare:workers";
import { beforeAll, describe, expect, it } from "vitest";
import { sha256 } from "../src/track";
import { fakeJpeg } from "./helpers";

const ORIGIN = "https://earshot.test";
const ADMIN = "test-admin-token-123456";
const call = (path: string, init: RequestInit = {}): Promise<Response> =>
  exports.default.fetch(new Request(ORIGIN + path, { redirect: "manual", ...init }));

let auth: Record<string, string>;
const song = (title: string, extra: object = {}) => ({
  state: "playing", playId: title, positionMs: 0, counted: true, art: null,
  track: { title, artist: "Artist", album: "", durationMs: 200_000 }, ...extra,
});
const update = (body: unknown, headers = auth) =>
  call("/api/update", { method: "POST", headers, body: JSON.stringify(body) });

beforeAll(async () => {
  const response = await call("/setup/devices", {
    method: "POST", headers: { authorization: `Bearer ${ADMIN}` }, body: '{"name":"Secret Laptop Name"}',
  });
  expect(response.status).toBe(201);
  auth = { authorization: `Bearer ${(await response.json<{ token: string }>()).token}` };
});

describe("device endpoints", () => {
  it("need a valid token", async () => {
    for (const headers of [{}, { authorization: "Bearer wrong" }]) {
      expect((await update(song("X"), headers as never)).status).toBe(401);
      expect((await call("/api/current", { method: "DELETE", headers })).status).toBe(401);
      expect((await call("/api/status", { headers })).status).toBe(401);
      expect((await call(`/art/${"0".repeat(64)}`, { method: "PUT", headers, body: fakeJpeg() })).status).toBe(401);
    }
    expect((await call("/api/status", { headers: auth })).status).toBe(200);
  });

  it("reject bad input", async () => {
    expect((await update({ state: "playing" })).status).toBe(400);
    expect((await call("/api/update", { method: "POST", headers: auth, body: "{" })).status).toBe(400);
    expect((await update(song("x".repeat(20_000)))).status).toBe(400);
    expect((await call("/api/update", { headers: auth })).status).toBe(405);
  });

  it("only accept small JPEGs under their own hash", async () => {
    const put = (hash: string, body: Uint8Array<ArrayBuffer>) => call(`/art/${hash}`, { method: "PUT", headers: auth, body });
    const image = fakeJpeg();
    const text = new TextEncoder().encode("<script>");
    expect((await put(await sha256(text), text)).status).toBe(415);
    expect((await put("0".repeat(64), image)).status).toBe(422);
    expect((await put("../../x", image)).status).toBe(404);
    expect((await put("0".repeat(64), new Uint8Array(200_000))).status).toBe(413);
    const hash = await sha256(image);
    expect((await put(hash, image)).status).toBe(201);
    const got = await call(`/art/${hash}`);
    expect(got.headers.get("content-type")).toBe("image/jpeg");
    expect(await sha256(new Uint8Array(await got.arrayBuffer()))).toBe(hash);
  });
});

describe("public endpoints", () => {
  it("/api/now is open to other sites and leaks nothing private", async () => {
    await update({ ...song("Public Song"), app: "com.secret.app", device: "Secret Laptop Name" });
    const response = await call("/api/now");
    expect(response.headers.get("access-control-allow-origin")).toBe("*");
    const text = await response.text();
    expect(text).toContain("Public Song");
    expect(text).not.toMatch(/Secret|com\.|es_|device/);
    expect((await call("/api/now", { method: "OPTIONS" })).status).toBe(204);
  });

  it("/api/live sends the state, then changes", async () => {
    const response = await call("/api/live", { headers: { upgrade: "websocket" } });
    expect(response.status).toBe(101);
    const socket = response.webSocket!;
    const messages: string[] = [];
    let wake = () => {};
    socket.addEventListener("message", (event) => { messages.push(event.data as string); wake(); });
    socket.accept();
    const until = async (count: number) => {
      while (messages.length < count) await new Promise<void>((resolve) => { wake = resolve; });
    };
    await until(1);
    await update(song("Live Song"));
    await until(2);
    expect(JSON.parse(messages[1]!).track.title).toBe("Live Song");
    socket.send("ping");
    await until(3);
    expect(messages[2]).toBe("pong");
    socket.close();
    expect((await call("/api/live")).status).toBe(426);
  });

  it("/card.svg escapes text, inlines artwork and is not cached", async () => {
    const image = fakeJpeg(200, 200);
    const art = await sha256(image);
    await update(song(`</text><script>alert("1")</script>&'`, { art }));
    await call(`/art/${art}`, { method: "PUT", headers: auth, body: image });
    const response = await call("/card.svg");
    const svg = await response.text();
    expect(response.headers.get("cache-control")).toContain("no-cache");
    expect(response.headers.get("content-type")).toContain("image/svg+xml");
    expect(svg).not.toContain("<script");
    expect(svg).toContain("&lt;script&gt;alert(&quot;1");
    expect(svg).toContain("data:image/jpeg;base64,/9j/");
  });

  it("leaves the background to the page it is on", async () => {
    // Somebody else's site should not turn purple.
    for (const path of ["/card.svg", "/overlay"]) {
      expect(await (await call(path)).text()).not.toMatch(/3e02c7|2d0191/i);
    }
  });

  it("/overlay is transparent and ignores odd parameters", async () => {
    const body = await (await call('/overlay?history=3"><script>')).text();
    expect(body).toContain("background:transparent");
    expect(body).toContain('<now-playing history="3">');
    expect((await (await call("/overlay?history=x")).text())).toContain("<now-playing>");
  });
});

describe("/setup", () => {
  const form = (path: string, body: string, headers: Record<string, string> = {}) =>
    call(path, {
      method: "POST", body,
      headers: { origin: ORIGIN, "content-type": "application/x-www-form-urlencoded", ...headers },
    });

  it("needs the admin token", async () => {
    expect(await (await call("/setup")).text()).not.toContain("Computers");
    expect((await form("/setup/login", "token=wrong")).status).toBe(401);
    expect((await form("/setup/devices", "name=x")).status).toBe(401);
    const forged = { cookie: `earshot_setup=${Date.now() + 9e6}.${"0".repeat(64)}` };
    expect((await form("/setup/devices", "name=x", forged)).status).toBe(401);
    expect((await form("/setup/login", `token=${ADMIN}`, { origin: "https://evil.test" })).status).toBe(403);
    const bearer = { method: "POST", headers: { authorization: "Bearer wrong" }, body: "{}" };
    expect((await call("/setup/devices", bearer)).status).toBe(401);
  });

  it("sends the browser to Spotify and rejects a forged return", async () => {
    const login = await form("/setup/login", `token=${ADMIN}`);
    const cookie = { cookie: login.headers.get("set-cookie")!.split(";")[0]! };
    expect(await (await call("/setup", { headers: cookie })).text()).toContain("Connect Spotify");
    const connect = await form("/setup/spotify/connect", "", cookie);
    const target = new URL(connect.headers.get("location")!);
    expect(target.host).toBe("accounts.spotify.com");
    expect(target.searchParams.get("redirect_uri")).toBe(`${ORIGIN}/setup/spotify/callback`);
    const back = "/setup/spotify/callback?code=x&state=forged";
    expect(await (await call(back, { headers: cookie })).text()).toContain("has expired");
    expect(await (await call(back)).text()).toContain("Setup password");
  });

  it("adds and removes a computer", async () => {
    const login = await form("/setup/login", `token=${ADMIN}`);
    expect(login.status).toBe(303);
    const setCookie = login.headers.get("set-cookie")!;
    expect(setCookie).toMatch(/HttpOnly; SameSite=Lax.*Secure/);
    const cookie = { cookie: setCookie.split(";")[0]! };
    const added = await (await form("/setup/devices", "name=<b>Desk</b>", cookie)).text();
    expect(added).toContain("&lt;b&gt;Desk&lt;/b&gt;");
    const token = added.match(/es_[\w-]+/)![0];
    expect((await call("/api/status", { headers: { authorization: `Bearer ${token}` } })).status).toBe(200);
    const page = await (await call("/setup", { headers: cookie })).text();
    expect(page).not.toContain(token);
    const id = [...page.matchAll(/name="id" value="(\d+)"/g)].at(-1)![1];
    expect((await form("/setup/devices/remove", `id=${id}`, cookie)).status).toBe(303);
    expect((await call("/api/status", { headers: { authorization: `Bearer ${token}` } })).status).toBe(401);
  });

  it("connects a computer that made its own token", async () => {
    const token = "es_made-by-the-agent";
    const headers = { authorization: `Bearer ${token}` };
    const pair = await sha256(token);
    const link = `/setup?pair=${pair}&name=${encodeURIComponent('Desk "1"')}`;

    // Signing in on the way must not lose the request.
    const before = await (await call(link)).text();
    expect(before).toContain(pair);
    expect(before).not.toContain("Codes match");
    const login = await form("/setup/login", `token=${ADMIN}&pair=${pair}&name=Desk+%221%22`);
    const next = new URL(login.headers.get("location")!, ORIGIN);
    expect(Object.fromEntries(next.searchParams)).toEqual({ pair, name: 'Desk "1"' });

    const cookie = { cookie: login.headers.get("set-cookie")!.split(";")[0]! };
    const page = await (await call(next.pathname + next.search, { headers: cookie })).text();
    const code = pair.slice(0, 6).toUpperCase();
    expect(page).toContain(`${code.slice(0, 3)} ${code.slice(3)}`);
    expect(page).toContain("Desk &quot;1&quot;");
    // Looking at the page grants nothing. Neither does posting without a session.
    expect((await form("/setup/devices/approve", `pair=${pair}&name=x`)).status).toBe(401);
    expect((await form("/setup/devices/approve", `pair=${pair}&name=x`, { ...cookie, origin: "https://evil.test" })).status).toBe(403);
    expect((await call("/api/status", { headers })).status).toBe(401);

    for (let i = 0; i < 2; i++) {
      const done = await (await form("/setup/devices/approve", `pair=${pair}&name=Desk`, cookie)).text();
      expect(done).toContain("Desk is connected");
      expect(done.match(/<td>Desk<\/td>/g)).toHaveLength(1);
    }
    expect((await call("/api/status", { headers })).status).toBe(200);
  });

  it("ignores a broken pairing link", async () => {
    const login = await form("/setup/login", `token=${ADMIN}&pair=nonsense`);
    expect(login.headers.get("location")).toBe("/setup");
    const cookie = { cookie: login.headers.get("set-cookie")!.split(";")[0]! };
    expect(await (await call("/setup?pair=%3Cb%3E", { headers: cookie })).text()).not.toContain("Codes match");
    expect(await (await form("/setup/devices/approve", "pair=x&name=y", cookie)).text()).toContain("not complete");
  });
});
