import { describe, expect, it } from "vitest";
import { cleanText, cleanUrl, isCounted, isSmallJpeg, jpegSize, parseUpdate, sameSong } from "../src/track";
import { fakeJpeg } from "./helpers";

describe("untrusted text", () => {
  it("caps the length and removes control and direction characters", () => {
    expect([...cleanText("🎵".repeat(500))]).toHaveLength(200);
    expect(cleanText("a\u0000b\n\tc\u202ed  e")).toBe("a b cd e");
    expect(cleanText("bad \ud800 surrogate")).toBe("bad \ufffd surrogate");
    expect(cleanText({ toString: () => "x" })).toBe("");
  });
  it("only accepts https links", () => {
    expect(cleanUrl("https://open.spotify.com/track/1")).toBe("https://open.spotify.com/track/1");
    for (const bad of ["javascript:alert(1)", "http://a.b", "https://u:p@a.b", "nope", 5, "https://a.b/" + "x".repeat(600)]) {
      expect(cleanUrl(bad)).toBeNull();
    }
  });
  it("rejects updates without a usable title", () => {
    expect(parseUpdate({ state: "playing", track: { title: "  \n " } })).toBeNull();
    expect(parseUpdate({ state: "playing" })).toBeNull();
    expect(parseUpdate({ state: "dancing", track: { title: "x" } })).toBeNull();
    expect(parseUpdate("playing")).toBeNull();
    expect(parseUpdate({ state: "stopped" })).not.toBeNull();
    expect(parseUpdate({ state: "playing", positionMs: -5, track: { title: "x", durationMs: Infinity } }))
      .toMatchObject({ positionMs: null, track: { durationMs: null } });
  });
});

describe("sameSong", () => {
  const same = (a: [string, string], b: [string, string]) =>
    sameSong({ title: a[0], artist: a[1] }, { title: b[0], artist: b[1] });
  it.each<[[string, string], [string, string]]>([
    [["Café", "Björk"], ["cafe", "bjork"]],
    [["Song (feat. B)", "A"], ["Song", "A, B"]],
    [["Come Together - Remastered 2009", "The Beatles"], ["Come Together", "The Beatles"]],
    [["Song", "A & B"], ["Song", "B"]],
  ])("matches %j and %j", (a, b) => expect(same(a, b)).toBe(true));
  it.each<[[string, string], [string, string]]>([
    [["Song", "A"], ["Song", "B"]],
    [["Song", "A"], ["Song II", "A"]],
    [["???", "A"], ["!!!", "A"]],
    [["Song", ""], ["Song", "A"]],
  ])("keeps %j and %j apart", (a, b) => expect(same(a, b)).toBe(false));
});

it("counts a song after 30 seconds or half its length", () => {
  expect(isCounted(29_999, 200_000)).toBe(false);
  expect(isCounted(30_000, 200_000)).toBe(true);
  expect(isCounted(20_000, 40_000)).toBe(true);
  expect(isCounted(19_999, 40_000)).toBe(false);
  expect(isCounted(29_999, null)).toBe(false);
});

it("only accepts small JPEGs", () => {
  expect(jpegSize(fakeJpeg(300, 200))).toEqual({ width: 300, height: 200 });
  expect(isSmallJpeg(fakeJpeg())).toBe(true);
  expect(isSmallJpeg(fakeJpeg(2000, 2000))).toBe(false);
  expect(isSmallJpeg(fakeJpeg(300, 300, 200_000))).toBe(false);
  expect(isSmallJpeg(new TextEncoder().encode("<svg onload=alert(1)>"))).toBe(false);
  expect(isSmallJpeg(new Uint8Array([0xff, 0xd8, 0xff]))).toBe(false);
});
