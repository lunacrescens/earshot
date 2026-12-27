// Plays made-up songs against a running server, so you can watch the widget.
//   node scripts/fake-updates.mjs           keep playing until Ctrl+C
//   node scripts/fake-updates.mjs --once    play one song, pause, and exit
import { addDevice, cover, server, sleep } from "./client.mjs";

const songs = [
  { title: "Paper Lanterns", artist: "The Night Ferry", album: "Harbour Lights", durationMs: 40_000, cover: "dusk" },
  { title: "Slow Tide", artist: "Marigold Avenue", album: "Low Water", durationMs: 45_000, cover: "sea" },
  { title: "<b>Not Bold</b> & \"Quoted\"", artist: "Escaping <script>", album: "Edge Cases", durationMs: 30_000, cover: "moss" },
];
const once = process.argv.includes("--once");
const device = await addDevice("Fake updates");
console.log(`Playing fake songs on ${server}. Watch ${server}/overlay?history=3`);

for (let play = 0; ; play++) {
  const { cover: image, ...track } = songs[play % songs.length];
  const playId = `fake-${Date.now()}`;
  const send = (state, positionMs) =>
    device.update({ state, playId, positionMs, counted: positionMs >= track.durationMs / 2, track }, cover(image));
  console.log(`Playing ${track.title}`);
  await send("playing", 5_000);
  if (once) {
    await send("playing", track.durationMs / 2);
    await send("paused", track.durationMs / 2);
    break;
  }
  await sleep(track.durationMs / 2 - 5_000);
  await send("playing", track.durationMs / 2);
  await sleep(track.durationMs / 2);
}
