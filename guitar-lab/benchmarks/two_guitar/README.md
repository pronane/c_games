# Two-guitar split

Research only. The mixes are built from GOAT train items 4, 5, 46 and 101.
GOAT is CC BY-NC 4.0. Do not commit the audio, the tabs, or the MIDI.
Official test items 35, 60, 103, 118, 152, 156 and 166 are not used.

From `guitar-lab/`:

```sh
python -m benchmarks.two_guitar_eval --root benchmarks/goat/private
```

Each pair is mixed centre and hard left/right, then degraded to mono, AAC at
96 kbps, MP3 at 128 kbps, a 6 kHz lowpass, and added hiss. Note F1 is exact
pitch at ±50 ms, averaged over the two guitars. Assignment accuracy is the
share of matched notes given to the right guitar. A pan split that never
names two guitars scores assignment 0.

The pan split stays the default. `FRETWORK_SOUND_GUITAR_SPLIT=1` turns on the
sound split. Pan is still used when left and right both carry a guitar.

| Pan | Condition | Pan F1 | Sound F1 | Pan assign | Sound assign |
| --- | --- | ---: | ---: | ---: | ---: |
| centre | stereo | 0.239 | 0.460 | 0.000 | 0.726 |
| centre | mono | 0.239 | 0.460 | 0.000 | 0.726 |
| centre | AAC 96k | 0.245 | 0.393 | 0.000 | 0.856 |
| centre | MP3 128k | 0.238 | 0.477 | 0.000 | 0.871 |
| centre | 6 kHz lowpass | 0.235 | 0.459 | 0.000 | 0.728 |
| centre | noise | 0.231 | 0.448 | 0.000 | 0.727 |
| hard | stereo | 0.559 | 0.559 | 0.950 | 0.950 |
| hard | mono | 0.242 | 0.465 | 0.000 | 0.731 |
| hard | AAC 96k | 0.525 | 0.541 | 0.623 | 0.955 |
| hard | MP3 128k | 0.489 | 0.596 | 0.798 | 0.965 |
| hard | 6 kHz lowpass | 0.566 | 0.566 | 0.950 | 0.950 |
| hard | noise | 0.520 | 0.538 | 0.617 | 0.950 |

Condition means beat or tie the pan split. A few individual mixes still lose
note F1 on one guitar, and a single synthetic guitar can look like two parts
if the split is forced, so the sound split stays behind the flag.
