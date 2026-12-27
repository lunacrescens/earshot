import { beforeEach, describe, expect, it } from "vitest";
import { sha256 } from "../src/track";
import { fakeJpeg, T0, TestDevice, World } from "./helpers";

let world: World;
let laptop: TestDevice;
beforeEach(async () => {
  world = new World();
  laptop = await world.device("Laptop");
});

describe("playing, last and none", () => {
  it("starts empty", async () => {
    expect(await world.state()).toMatchObject({ state: "none", track: null, history: [] });
  });

  it("shows a playing song with a start time that matches its position", async () => {
    await laptop.play({ positionMs: 5_000 });
    expect(await world.state()).toMatchObject({
      state: "playing", track: { title: "Song A", artist: "Artist A" }, startedAt: T0 - 5_000, endedAt: null,
    });
  });

  it.each(["paused", "stopped"])("becomes last when %s", async (state) => {
    await laptop.play();
    await world.tick(20_000);
    await laptop.send(state);
    expect(await world.state()).toMatchObject({
      state: "last", track: { title: "Song A" }, endedAt: T0 + 20_000,
    });
  });

  it("becomes last after 150 seconds without a heartbeat", async () => {
    await laptop.play({ durationMs: 600_000 });
    await world.tick(149_999);
    expect((await world.state()).state).toBe("playing");
    await world.tick(1);
    expect(await world.state()).toMatchObject({ state: "last", endedAt: T0 });
  });

  it("stays playing while heartbeats arrive", async () => {
    for (let t = 0; t <= 300_000; t += 60_000) {
      await laptop.play({ durationMs: 600_000, positionMs: t });
      await world.tick(60_000);
    }
    expect((await world.state()).state).toBe("playing");
  });

  it("becomes last 30 seconds past the expected end", async () => {
    await laptop.play({ durationMs: 100_000, positionMs: 40_000 });
    await world.tick(89_999);
    expect((await world.state()).state).toBe("playing");
    await world.tick(1);
    expect(await world.state()).toMatchObject({ state: "last", endedAt: T0 + 60_000 });
  });

  it("does not let a player stuck at the end extend the song", async () => {
    await laptop.play({ durationMs: 60_000, positionMs: 50_000 });
    await world.tick(20_000);
    await laptop.play({ durationMs: 60_000, positionMs: 60_000 });
    await world.tick(20_000);
    await laptop.play({ durationMs: 60_000, positionMs: 60_000 });
    expect((await world.state()).state).toBe("last");
  });

  it("sets an alarm for the timeout, and clears it on pause", async () => {
    await laptop.play({ durationMs: 600_000 });
    expect(await world.alarmAt()).toBe(T0 + 150_000);
    await laptop.pause();
    expect(await world.alarmAt()).toBeNull();
  });

  it("keeps the start time steady through small jitter", async () => {
    await laptop.play();
    await world.tick(60_000);
    await laptop.play({ positionMs: 59_200 });
    expect((await world.state()).startedAt).toBe(T0);
  });
});

describe("a device that was offline", () => {
  it("can report the end of a song the server never heard about", async () => {
    await laptop.play({ title: "Before", counted: true });
    await world.tick(600_000);
    await laptop.pause({ title: "Offline", positionMs: 90_000, counted: true, ageMs: 120_000 });
    expect(await world.state()).toMatchObject({
      state: "last", track: { title: "Offline" }, endedAt: world.time - 120_000,
      history: [{ title: "Before" }],
    });
    await laptop.play({ title: "After" });
    expect((await world.state()).history[0]).toMatchObject({ title: "Offline" });
  });

  it("does not bring back a hidden song", async () => {
    await laptop.play({ title: "Secret" });
    await laptop.hide();
    await laptop.pause({ title: "Secret", playId: "other" });
    expect((await world.state()).state).toBe("none");
  });
});

describe("several devices", () => {
  let desktop: TestDevice;
  beforeEach(async () => {
    desktop = await world.device("Desktop");
  });

  it("shows the device that started playing most recently", async () => {
    await laptop.play({ title: "Old" });
    await world.tick(10_000);
    await desktop.play({ title: "New" });
    await world.tick(10_000);
    // A heartbeat or a next song is not a new start.
    await laptop.play({ title: "Old", positionMs: 20_000 });
    expect((await world.state()).track?.title).toBe("New");
    await laptop.play({ title: "Old 2" });
    expect((await world.state()).track?.title).toBe("New");
  });

  it("falls back to the other device when the newest one pauses", async () => {
    await laptop.play({ title: "Old" });
    await world.tick(10_000);
    await desktop.play({ title: "New" });
    await world.tick(10_000);
    await desktop.pause({ title: "New" });
    expect(await world.state()).toMatchObject({ state: "playing", track: { title: "Old" } });
  });

  it("wins again after pausing and resuming", async () => {
    await laptop.play({ title: "Old" });
    await world.tick(1_000);
    await desktop.play({ title: "New" });
    await world.tick(1_000);
    await laptop.pause({ title: "Old" });
    await world.tick(1_000);
    await laptop.play({ title: "Old", positionMs: 2_000 });
    expect((await world.state()).track?.title).toBe("Old");
  });

  it("counts one song reported by two sources once", async () => {
    await laptop.play({ title: "Song - Remastered 2011", artist: "Band, Guest", counted: true });
    await world.tick(5_000);
    await desktop.play({ title: "Song", artist: "Band", counted: true });
    expect((await world.state()).history).toHaveLength(0);
    await laptop.play({ title: "Next", artist: "Band" });
    await desktop.play({ title: "Next", artist: "Band" });
    expect((await world.state()).history).toHaveLength(1);
  });
});

describe("history", () => {
  it("only holds counted songs, newest first, without the current one", async () => {
    await laptop.play({ title: "Skipped" });
    await world.tick(10_000);
    await laptop.play({ title: "One", counted: true });
    await world.tick(60_000);
    await laptop.play({ title: "Two", counted: true });
    await world.tick(60_000);
    await laptop.play({ title: "Three", counted: true });
    expect((await world.state()).history.map((item) => item.title)).toEqual(["Two", "One"]);
  });

  it("returns 10 at most", async () => {
    for (let i = 0; i < 25; i++) {
      await laptop.play({ title: `Song ${i}`, counted: true });
      await world.tick(60_000);
    }
    const { history } = await world.state();
    expect(history).toHaveLength(10);
    expect(history[0]!.title).toBe("Song 23");
  });

  it("counts a looped song again, but a heartbeat only once", async () => {
    await laptop.play({ playId: "1", counted: true });
    await world.tick(60_000);
    await laptop.play({ playId: "1", counted: true, positionMs: 60_000 });
    await world.tick(140_000);
    await laptop.play({ playId: "2", counted: true });
    expect((await world.state()).history).toHaveLength(1);
  });
});

describe("hiding", () => {
  it("removes the song from the site and the history", async () => {
    await laptop.play({ title: "Fine", counted: true });
    await world.tick(60_000);
    await laptop.play({ title: "Secret", counted: true });
    await laptop.hide();
    const state = await world.state();
    expect(state).toMatchObject({ state: "last", track: { title: "Fine" }, history: [] });
    expect(JSON.stringify(state)).not.toContain("Secret");
  });

  it("stays hidden through later updates, on every device, until the song changes", async () => {
    const desktop = await world.device("Desktop");
    await desktop.play({ title: "Secret" });
    await laptop.play({ title: "Secret" });
    await laptop.hide({ title: "Secret", artist: "Artist A" });
    expect(await laptop.play({ title: "Secret", counted: true })).toMatchObject({ body: { hidden: true } });
    await desktop.play({ title: "Secret", counted: true });
    expect((await world.state()).state).toBe("none");
    await laptop.play({ title: "Open" });
    expect((await world.state()).track?.title).toBe("Open");
  });
});

describe("artwork", () => {
  it("asks for missing artwork once and shows it after the upload", async () => {
    const image = fakeJpeg();
    const art = await sha256(image);
    expect((await laptop.play({ art })).body.needArt).toBe(true);
    expect((await world.state()).track?.art).toBeNull();
    expect((await world.stub.putArt(laptop.token, art, image)).status).toBe(201);
    expect((await laptop.play({ art })).body.needArt).toBe(false);
    expect((await world.state()).track?.art).toBe(`/art/${art}`);
  });

  it("deletes artwork once nothing refers to it", async () => {
    const image = fakeJpeg();
    const art = await sha256(image);
    await laptop.play({ art });
    await world.stub.putArt(laptop.token, art, image);
    await world.tick(11 * 60_000);
    await laptop.play({ title: "Next" });
    expect(await world.stub.getArt(art)).toBeNull();
  });

  it("deletes artwork of a hidden song at once", async () => {
    const image = fakeJpeg();
    const art = await sha256(image);
    await laptop.play({ art, counted: true });
    await world.stub.putArt(laptop.token, art, image);
    await laptop.hide();
    expect(await world.stub.getArt(art)).toBeNull();
  });
});

it("removing a device revokes its token and its song", async () => {
  await laptop.play();
  const [device] = await world.stub.listDevices();
  await world.stub.removeDevice(device!.id);
  expect((await laptop.play()).status).toBe(401);
  expect((await world.state()).state).toBe("none");
});
