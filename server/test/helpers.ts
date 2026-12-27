import { env } from "cloudflare:workers";
import { runDurableObjectAlarm, runInDurableObject } from "cloudflare:test";
import type { NowPlaying } from "../src/now-playing";

export const T0 = 1_800_000_000_000;

/** A fresh server with a hand-cranked clock. */
export class World {
  stub = env.EARSHOT.get(env.EARSHOT.newUniqueId()) as DurableObjectStub<NowPlaying>;
  time = T0;

  async tick(ms: number) {
    this.time += ms;
    const time = this.time;
    await runInDurableObject(this.stub, (object: NowPlaying) => {
      object.clock = () => time;
    });
  }

  async device(name = "Laptop") {
    await this.tick(0);
    return new TestDevice(this, await this.stub.addDevice(name));
  }

  state() {
    return this.stub.publicState();
  }

  alarmAt(): Promise<number | null> {
    return runInDurableObject(this.stub, (_: NowPlaying, ctx: DurableObjectState) => ctx.storage.getAlarm());
  }

  runAlarm() {
    return runDurableObjectAlarm(this.stub);
  }
}

export class TestDevice {
  constructor(private world: World, public token: string) {}

  send(state: string, song: Partial<Song> = {}) {
    const { title = "Song A", artist = "Artist A", playId = title, positionMs = 0, durationMs = 200_000, counted = false, art = null, url = null, album = "", ageMs = 0 } = song;
    return this.world.stub.update(this.token, {
      state, playId, positionMs, counted, art, ageMs, track: { title, artist, album, durationMs, url },
    });
  }
  play(song: Partial<Song> = {}) {
    return this.send("playing", song);
  }
  pause(song: Partial<Song> = {}) {
    return this.send("paused", song);
  }
  hide(song: unknown = null) {
    return this.world.stub.hide(this.token, song);
  }
}

interface Song {
  title: string; artist: string; album: string; playId: string; positionMs: number;
  durationMs: number | null; counted: boolean; art: string | null; url: string | null; ageMs: number;
}

/** A minimal header that says "JPEG of this size". */
export function fakeJpeg(width = 300, height = 300, padding = 0): Uint8Array<ArrayBuffer> {
  return new Uint8Array([
    0xff, 0xd8, 0xff, 0xe0, 0, 4, 0, 0, 0xff, 0xc0, 0, 11, 8,
    height >> 8, height & 255, width >> 8, width & 255, 1, 1, 0x11, 0, 0xff, 0xd9,
    ...new Uint8Array(padding),
  ]);
}
