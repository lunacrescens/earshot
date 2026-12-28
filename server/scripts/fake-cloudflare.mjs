// Stands in for Cloudflare's API, so that the app's "Create my server" can be
// rehearsed without an account. It checks what the app uploads the way the API
// documentation describes it, then really runs the uploaded Worker.
//   npm run fake-cloudflare
//   EARSHOT_CLOUDFLARE_STAND_IN=http://127.0.0.1:8799 Earshot --simulate --config /tmp/try.ini
// The token to paste is "test".
import assert from "node:assert/strict";
import { createServer } from "node:http";
import { convertV4MiniflareOptions, Miniflare } from "miniflare";

const PORT = 8799;
const API = "/client/v4/accounts/acc1/workers";
const state = { subdomain: null, manifest: null, files: new Map(), worker: null, metadata: null, readyAt: 0, public: false };

const ok = (result, status = 200) => Response.json({ success: true, errors: [], messages: [], result }, { status });
const no = (status, code, message) => Response.json({ success: false, errors: [{ code, message }], messages: [], result: null }, { status });

async function api(request, path) {
  const token = request.headers.get("authorization")?.replace("Bearer ", "");
  const route = `${request.method} ${path}`;
  if (route === `POST ${API}/assets/upload?base64=true`) {
    assert.equal(token, "session-token");
    for (const [hash, file] of await request.formData()) {
      const content = Buffer.from(await file.text(), "base64");
      const [name, entry] = Object.entries(state.manifest).find(([, value]) => value.hash === hash);
      assert.equal(content.length, entry.size);
      state.files.set(name, { content, type: file.type });
    }
    return ok({ jwt: "completion-token" }, 201);
  }
  if (token !== "test") return no(403, 9109, "Invalid access token");
  switch (route) {
    case "GET /client/v4/accounts?per_page=50":
      return ok([{ id: "acc1", name: "Test account" }]);
    case `GET ${API}/scripts/earshot/settings`:
      return state.metadata ? ok({ bindings: state.metadata.bindings.map(({ text, ...binding }) => binding) })
        : no(404, 10007, "This Worker does not exist on your account.");
    case `GET ${API}/subdomain`:
      return state.subdomain ? ok({ subdomain: state.subdomain }) : no(404, 10007, "No workers.dev subdomain.");
    case `PUT ${API}/subdomain`:
      state.subdomain = (await request.json()).subdomain;
      assert.match(state.subdomain, /^[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?$/);
      return ok({ subdomain: state.subdomain });
    case `POST ${API}/scripts/earshot/assets-upload-session`: {
      state.manifest = (await request.json()).manifest;
      const missing = [];
      for (const [name, { hash }] of Object.entries(state.manifest)) {
        assert.match(name, /^\//);
        assert.match(hash, /^([0-9a-f]{2}){1,16}$/);
        if (!state.files.has(name)) missing.push(hash);
      }
      return ok(missing.length ? { jwt: "session-token", buckets: [missing] } : { jwt: "completion-token", buckets: [] });
    }
    case `PUT ${API}/scripts/earshot`: {
      const form = await request.formData();
      const metadata = JSON.parse(await textOf(form.get("metadata")));
      const main = form.get(metadata.main_module);
      assert.equal(main.type, "application/javascript+module");
      assert.equal(metadata.assets.jwt, "completion-token");
      const first = !state.metadata;
      if (first) assert.deepEqual(metadata.migrations.steps, [{ new_sqlite_classes: ["NowPlaying"] }]);
      else assert.equal(metadata.migrations, undefined, "a migration must not run twice");
      state.metadata = metadata;
      await run(metadata, await main.text());
      state.readyAt = Date.now() + 4_000;
      return ok({ id: "earshot" });
    }
    case `POST ${API}/scripts/earshot/subdomain`:
      state.public = (await request.json()).enabled;
      return ok({ enabled: state.public });
  }
  return no(404, 7003, `No route for ${route}`);
}

const textOf = (part) => (typeof part === "string" ? part : part.text());

async function run(metadata, script) {
  const options = convertV4MiniflareOptions({
    name: "earshot",
    modules: [{ type: "ESModule", path: "index.js", contents: script }],
    compatibilityDate: metadata.compatibility_date,
    durableObjects: Object.fromEntries(metadata.bindings.filter((b) => b.type === "durable_object_namespace")
      .map((b) => [b.name, { className: b.class_name, useSQLite: true }])),
    bindings: Object.fromEntries(metadata.bindings.filter((b) => b.type === "secret_text").map((b) => [b.name, b.text])),
  });
  if (state.worker) await state.worker.setOptions(options);
  else state.worker = new Miniflare(options);
  await state.worker.ready;
}

async function answer(request) {
  const url = new URL(request.url);
  if (url.pathname.startsWith("/client/v4")) return api(request, url.pathname + url.search);
  if (!state.public || Date.now() < state.readyAt) return new Response("There is nothing here yet", { status: 404 });
  const file = state.files.get(url.pathname);
  if (file) return new Response(file.content, { headers: { "content-type": file.type } });
  const body = request.body ? await request.arrayBuffer() : undefined;
  return state.worker.dispatchFetch(request.url, {
    method: request.method, headers: Object.fromEntries(request.headers), body, redirect: "manual",
  });
}

createServer(async (incoming, outgoing) => {
  const chunks = [];
  for await (const chunk of incoming) chunks.push(chunk);
  const request = new Request(`http://${incoming.headers.host}${incoming.url}`, {
    method: incoming.method, headers: incoming.headers, body: chunks.length ? Buffer.concat(chunks) : undefined,
  });
  let response;
  try {
    response = await answer(request);
  } catch (error) {
    console.error(`${incoming.method} ${incoming.url}:`, error);
    response = no(400, 10021, String(error.message).split("\n")[0]);
  }
  if (!incoming.url.startsWith("/api/status")) console.log(incoming.method, incoming.url.split("?")[0], response.status);
  outgoing.writeHead(response.status, Object.fromEntries(response.headers));
  outgoing.end(Buffer.from(await response.arrayBuffer()));
}).listen(PORT, "127.0.0.1", () => console.log(`Stand-in for Cloudflare on http://127.0.0.1:${PORT}, token "test"`));
