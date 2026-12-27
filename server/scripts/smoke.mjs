// Checks a running server end to end, including the parts unit tests cannot
// see: static assets, real HTTP and real WebSockets.
import assert from "node:assert/strict";
import { addDevice, cover, now, server } from "./client.mjs";

const device = await addDevice("Smoke test");
const socket = new WebSocket(`${server.replace("http", "ws")}/api/live`);
const messages = [];
let wake = () => {};
socket.onmessage = ({ data }) => { messages.push(JSON.parse(data)); wake(); };
const next = async (test) => {
  const timeout = setTimeout(() => { console.error("Timed out waiting for a live update"); process.exit(1); }, 5000);
  while (!messages.some(test)) await new Promise((resolve) => { wake = resolve; });
  clearTimeout(timeout);
};
await next(() => true);
console.log("ok  /api/live sends the current state");

const title = `Smoke ${Date.now()}`;
// Unique, so no other song keeps this cover alive.
const image = Buffer.concat([cover("sea"), Buffer.from(title)]);
const song = { state: "playing", playId: title, positionMs: 30_000, counted: true, track: { title, artist: "Test", album: "", durationMs: 180_000 } };
assert.equal((await device.update(song, image)).status, 200);
await next((m) => m.state === "playing" && m.track.title === title && m.track.art);
console.log("ok  /api/live pushes the song and its artwork");

const state = await now();
assert.equal(state.track.title, title);
const art = await fetch(server + state.track.art);
assert.equal(art.headers.get("content-type"), "image/jpeg");
assert.deepEqual(Buffer.from(await art.arrayBuffer()), image);
console.log("ok  /api/now and /art/:hash");

const widget = await fetch(`${server}/widget.js`);
assert.match(widget.headers.get("content-type"), /javascript/);
assert.equal(widget.headers.get("access-control-allow-origin"), "*");
assert.match(await widget.text(), /customElements\.define\("now-playing"/);
console.log("ok  /widget.js");

assert.match(await (await fetch(`${server}/card.svg`)).text(), new RegExp(title));
assert.match(await (await fetch(`${server}/overlay`)).text(), /<now-playing>/);
console.log("ok  /card.svg and /overlay");

await device.update({ ...song, state: "paused" });
await next((m) => m.state === "last" && m.track.title === title);
assert.equal(await device.hide({ title, artist: "Test" }), 200);
assert.ok(!JSON.stringify(await now()).includes(title));
assert.equal((await fetch(server + state.track.art)).status, 404);
console.log("ok  pause, hide, and artwork removal");
socket.close();
