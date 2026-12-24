/** Song-minus-guitar helpers for play-along and other studio features.
 *
 * The engine writes `backing` after separation: the sum of the non-guitar stems,
 * or the mix minus the guitar when those stems are missing. Speed changes keep
 * pitch, using the same WSOLA stretch as the song player.
 */
import { encodeWav } from "./engineApi";
import { timeStretch } from "./songAudio";
import { trackUrl } from "./songApi";

export const BACKING_TRACK = "backing";

/** URL of the song-minus-guitar track. `format` is mp3 (playback) or flac (download/analysis). */
export function backingTrackUrl(songId: string, format: "mp3" | "flac" = "mp3") {
  return `${trackUrl(songId, BACKING_TRACK)}?format=${format}`;
}

/** Fetch and decode the backing track. */
export async function loadBackingTrack(songId: string, context: BaseAudioContext) {
  const response = await fetch(backingTrackUrl(songId, "flac"));
  if (!response.ok) throw new Error("The backing track is not ready.");
  return context.decodeAudioData(await response.arrayBuffer());
}

/** Slow or restore the backing track without changing pitch. speed is 0.5..1. */
export function stretchBacking(channels: Float32Array[], rate: number, speed: number) {
  const clamped = Math.min(1, Math.max(0.5, speed));
  return timeStretch(channels, rate, clamped);
}

/** WAV blob of the backing track at `speed`, for download or another feature. */
export function backingWav(channels: Float32Array[], rate: number, speed = 1) {
  return encodeWav(stretchBacking(channels, rate, speed), rate);
}

export function backingDownloadName(songName: string, speed = 1) {
  const stem = songName.replace(/\.[^.]+$/, "");
  const pace = speed === 1 ? "" : ` ${Math.round(speed * 100)}pct`;
  return `${stem} - backing track${pace}.wav`;
}
