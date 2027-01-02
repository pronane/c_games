// Live microphone / amp input for the tuner and play-along scoring. Browser-only.
import { inputConstraints } from "./audioInputs";
import { buildToneChain, type ToneChain } from "./liveTone";
import type { GuitarSound } from "./guitarTone";
import { detectPitch } from "./tuner";
import { detectOnset, rmsOf } from "./playAlongLogic";

export type LiveReading = {
  rms: number;
  pitch: { hz: number; clarity: number } | null;
  onset: boolean;
  /** AudioContext time of this reading. */
  at: number;
};

/** Opens the selected input, keeps a short sample window, and optionally monitors through an amp. */
export class LiveListen {
  private stream: MediaStream | null = null;
  private source: MediaStreamAudioSourceNode | null = null;
  private analyser: AnalyserNode | null = null;
  private live: { chain: ToneChain; level: GainNode } | null = null;
  private samples = new Float32Array(8192);
  private previousRms = 0;
  private lastOnset = -1;
  constructor(public context: AudioContext) {}

  get connected() {
    return !!this.stream;
  }

  async open(deviceId = "") {
    if (this.stream) return;
    const stream = await navigator.mediaDevices.getUserMedia(inputConstraints(deviceId));
    const source = this.context.createMediaStreamSource(stream);
    const analyser = this.context.createAnalyser();
    analyser.fftSize = 8192;
    source.connect(analyser);
    this.stream = stream;
    this.source = source;
    this.analyser = analyser;
  }

  monitor(sound: GuitarSound | null, level = 0.8) {
    if (this.live) {
      this.live.chain.stop();
      this.live.level.disconnect();
      this.source?.disconnect(this.live.chain.input);
      this.live = null;
    }
    if (!sound || !this.source) return;
    const chain = buildToneChain(this.context, sound),
      gain = this.context.createGain();
    gain.gain.value = level;
    this.source.connect(chain.input);
    chain.output.connect(gain).connect(this.context.destination);
    this.live = { chain, level: gain };
  }

  read(minHz = 25, maxHz = 1500): LiveReading {
    const at = this.context.currentTime;
    if (!this.analyser) return { rms: 0, pitch: null, onset: false, at };
    this.analyser.getFloatTimeDomainData(this.samples);
    const rms = rmsOf(this.samples);
    const onset = detectOnset(rms, this.previousRms, at, this.lastOnset);
    if (onset) this.lastOnset = at;
    this.previousRms = rms * 0.65 + this.previousRms * 0.35;
    const pitch = detectPitch(this.samples, this.context.sampleRate, minHz, maxHz);
    return { rms, pitch, onset, at };
  }

  close() {
    this.monitor(null);
    this.stream?.getTracks().forEach((t) => t.stop());
    this.source?.disconnect();
    this.analyser?.disconnect();
    this.stream = null;
    this.source = null;
    this.analyser = null;
    this.previousRms = 0;
    this.lastOnset = -1;
  }
}
