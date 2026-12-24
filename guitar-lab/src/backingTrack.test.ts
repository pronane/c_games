import { test } from "node:test";
import assert from "node:assert/strict";
import { backingDownloadName, backingTrackUrl, stretchBacking } from "./backingTrack";

test("backing track URL names the song and the backing stem", () => {
  assert.equal(backingTrackUrl("abc123"), "/api/songs/abc123/tracks/backing?format=mp3");
  assert.equal(backingTrackUrl("abc123", "flac"), "/api/songs/abc123/tracks/backing?format=flac");
});

test("backing download name includes the speed when slowed", () => {
  assert.equal(backingDownloadName("Tune.mp3"), "Tune - backing track.wav");
  assert.equal(backingDownloadName("Tune.mp3", 0.7), "Tune - backing track 70pct.wav");
});

test("slowing the backing track keeps pitch", () => {
  const rate = 16000, hz = 196;
  const x = new Float32Array(rate);
  for (let i = 0; i < x.length; i++) x[i] = 0.4 * Math.sin((2 * Math.PI * hz * i) / rate);
  const [y] = stretchBacking([x], rate, 0.5);
  assert.ok(Math.abs(y.length - x.length / 0.5) < 2);
  let crossings = 0;
  const a = Math.round(y.length * 0.2), b = Math.round(y.length * 0.8);
  for (let i = a + 1; i < b; i++) if (y[i - 1] < 0 && y[i] >= 0) crossings++;
  const measured = crossings / ((b - a) / rate);
  assert.ok(Math.abs(measured - hz) < 4, `pitch ${measured}`);
});
