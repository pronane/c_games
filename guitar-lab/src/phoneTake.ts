import type { IncomingTake } from "./companion";

/** Decode a phone take (WAV from the companion) into a mono buffer in the studio context. */
export async function decodePhoneTake(context: AudioContext, take: IncomingTake) {
  const decoded = await context.decodeAudioData(take.bytes.slice(0));
  const mono = new Float32Array(decoded.length);
  for (let ch = 0; ch < decoded.numberOfChannels; ch++) {
    const data = decoded.getChannelData(ch);
    for (let i = 0; i < data.length; i++) mono[i] += data[i] / decoded.numberOfChannels;
  }
  const buffer = context.createBuffer(1, Math.max(1, mono.length), decoded.sampleRate);
  buffer.getChannelData(0).set(mono);
  return buffer;
}
