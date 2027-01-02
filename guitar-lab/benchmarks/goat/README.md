# GOAT evaluation

Research only. [GOAT](https://doi.org/10.5281/zenodo.15690894) is CC BY-NC 4.0
(Loth, Sarmento, Sarkar, Guo, Barthet, and Sandler, ISMIR 2025). Do not commit
the audio, the tabs, or the MIDI, and do not ship weights trained on them.

The files live outside this tree. From `guitar-lab/`:

```sh
python -m benchmarks.goat --root /path/to/GOAT-parent --split train
python -m benchmarks.goat --root /path/to/GOAT-parent --split train --frame-join
python -m benchmarks.goat --root /path/to/GOAT-parent --split train --sustain
python -m benchmarks.goat --root /path/to/GOAT-parent --split test
```

`--split train` refuses the official test items 35, 60, 103, 118, 152, 156, and
166. Item 60 stays in the test split but is left out of the primary mean: its
fine-alignment is below the authors' 0.75 cutoff, which is a label-quality
decision, not a detector score. `--split test` prints the held-out scores. It
is not a place to choose a threshold.

A cropped item is scored from `audio_and_midi_crop` and that directory's
time-adjusted fine MIDI. `original_full_references` is the uncropped chart and
is not the timing reference. The fine MIDI's 120 BPM and 220 ticks per quarter
are the file's clock, not the musical tempo.

`item_*_gp.wav` / `.flac` is the Guitar Pro synthetic render. It is not one of
the five amplifier renders. Those renders are a random NAM profile plus a
cabinet impulse, with a room-reverb send on about a quarter of them. They are
not chorus, phaser, delay, or wah.

`--frame-join` repeats a same-pitch frame-dip comparison (cut 0.85, gap 0.20 s).
`--sustain` repeats an earlier ungated 0.12 s sustain comparison. Neither flag
is the app decoder. The app decoder's own sustain rule is below: distorted
audio only, gap 0.10 s.

## What the decoder scored before the sustain rule

Note F1 is exact pitch with offsets ignored. `offset_f1`
also requires the offset within 20% of the reference duration. Each item's DI
and five NAM amplifier renders are averaged together. The Guitar Pro render is
not in the mean. These are the files on disk for this pass: six 30 s crops and
one full short take (item 166, 28.052 s), not the full-duration GOAT test set.
Those official items are standard tuning, player 1: six Stratocasters and one
Jazzmaster (item 35). Train item 5 is downtuned and train item 101 is player 2.
They add a little development variety. They are not held-out evidence for other
guitars, tunings, players, or pedal effects.

Official primary test (items 35, 103, 118, 152, 156, 166; 36 signals), one pass,
thresholds left as they were:

| | F1@50 | precision | recall | F1@100 | offset F1 |
| --- | --- | --- | --- | --- | --- |
| DI only (6) | 0.756 | 0.751 | 0.761 | 0.884 | 0.574 |
| amplifiers (30) | 0.563 | 0.596 | 0.561 | 0.623 | 0.295 |
| primary mean | 0.595 | 0.622 | 0.595 | 0.666 | 0.341 |

Onset F1 at 50 ms on that primary mean is 0.629, and pitch recall inside 300 ms
is 0.695. The amplifier mean is what pulls both down.

Item 60 (alignment 0.746) is reported apart from that mean: F1@50 0.487 across
its DI and five amplifiers. It was not used to choose anything.

Item 35's DI is 0.122 at 50 ms and 0.875 at 100 ms, with pitch recall 0.873
inside 300 ms. Four of its five amplifiers also lose pitch at 300 ms (0.22 to
0.37). The crop's own alignment is 0.793. The reference was not shifted.

The held-out table above is the decoder from before the sustain rule. It has
not been re-scored since that rule was added. Train items 4, 5, 46, and 101
were re-measured. Before the rule, mean F1@50 was 0.577 and F1@100 was 0.598
across 24 signals. That split is for development. It is not a second test score.

## Sustain rule in the decoder

The rule runs only when `tone_estimate` calls the audio distorted. Clean,
crunch and uncertain audio, including EGSet12 clip 04 and the locked current
upload, are unchanged. On distorted audio, two things happen. A same-pitch
onset inside 0.10 s is joined when the frame posterior between the onsets
falls below 0.80 and the new onset peak is at least 0.05 weaker than the
first. A 20 s stretch uses onset 0.65 when at least 70% of the notes present
at 0.5 and missing at 0.65 are same-pitch neighbours, and it keeps onset 0.5
when the reverb ratio said wet but fewer than 40% of those notes are.

The cuts were read off the train items only. The five real repeats the wider
0.12 s join removed on EGSet12 clip 04 are 115–118 ms apart, so 0.10 s leaves
them. That wider ungated rule is what `--sustain` still repeats. It is not
the app path: it dropped clip 04 pitch recall from 0.8765 to 0.8471 and moved
the user-recording lock (current upload 238 → 261 notes, take B 565 → 536).

Note F1, exact pitch, offsets ignored, this narrower rule versus the previous
decoder:

| | F1@50 before | after | F1@100 before | after |
| --- | ---: | ---: | ---: | ---: |
| DI (4) | 0.877 | 0.877 | 0.908 | 0.908 |
| amplifiers (20) | 0.517 | 0.588 | 0.536 | 0.609 |
| all 24 | 0.577 | 0.636 | 0.598 | 0.659 |

No train file's F1@50 or F1@100 fell. The gains are item 4 amplifiers 2 and 3
(0.876 to 0.919, 0.736 to 0.955), item 46 amplifiers 3 and 4 (0.233 to 0.432,
0.448 to 0.517), and item 101 amplifiers 2 to 5 (0.296 to 0.456, 0.328 to
0.590, 0.270 to 0.665, 0.498 to 0.583). Item 5 did not move. Those false
onsets keep the frame posterior up (median floor about 0.92), and a join that
requires the frame to stay that high and the second onset to be much weaker
removed only a handful of them. Matched notes on item 5 DI stay about 0.63 s
short, because the note was never split.

## Held-repeat collapse

The dip join cannot see item 5. When the same-pitch share is at least 85% and
the decoded list is still at most 2.4 notes a second, a later onset of a held
pitch is collapsed unless the waveform rises, and a note an octave under a
sounding note is dropped. The 85% and 2.4-notes-a-second cuts keep the locked
user takes unchanged: take A is below 85%, and take B is denser than 2.4 notes
a second on each channel. EGSet12 and Guitar-TECHS are not piles.

Train items 4, 5, 46, and 101, note F1, exact pitch, offsets ignored. No
file's F1@50 or F1@100 fell. DI stayed 0.877. Held-out items were not scored.

| | F1@50 before | after | F1@100 before | after |
| --- | ---: | ---: | ---: | ---: |
| DI (4) | 0.877 | 0.877 | 0.908 | 0.908 |
| amplifiers (20) | 0.588 | 0.624 | 0.609 | 0.645 |
| all 24 | 0.636 | 0.666 | 0.659 | 0.689 |

| Item | Signal | F1@50 before | after | Notes before | after |
| --- | --- | ---: | ---: | ---: | ---: |
| 5 | amp 1 | 0.275 | 0.350 | 42 | 31 |
| 5 | amp 2 | 0.192 | 0.424 | 64 | 24 |
| 5 | amp 3 | 0.164 | 0.387 | 64 | 22 |
| 5 | amp 5 | 0.250 | 0.429 | 39 | 19 |

Item 5 is still far from the DI. The collapse removes sustain retriggers and
octave ghosts. It does not invent the notes a weak amplifier never emitted.

## Missed-note recovery, measured and not adopted

On weak amplifiers many missed notes still have an onset peak between 0.30
and 0.50. Adding those candidates when the onset, the frame, and a free pitch
agree raised some of those files (item 101 amplifier 2, 0.456 to 0.534; item
46 amplifier 5, 0.174 to 0.277) and lowered item 4 amplifiers 2 and 5
(0.919 to 0.885, 0.920 to 0.915). `FRETWORK_RILEY_AMP_RECOVER=1` repeats that
comparison.

## Gated recovery, adopted

The same candidate list is kept only when the effect guess is overdrive or
heavy distortion, the file is at most 45 s, the decoded list is at most 2.4
notes a second, and the candidate clears onset 0.46, frame 0.38 and a
stronger envelope rise. Repeat piles stay collapsed and are not filled back
in. Long song-path takes, including the locked user recordings, stay on the
previous decoder.

Train items 4, 5, 46, and 101, note F1, exact pitch, offsets ignored. No
file's F1@50 or F1@100 fell. DI stayed 0.877. Held-out items were not scored.

| | F1@50 before | after | F1@100 before | after |
| --- | ---: | ---: | ---: | ---: |
| DI (4) | 0.877 | 0.877 | 0.908 | 0.908 |
| amplifiers (20) | 0.624 | 0.639 | 0.645 | 0.660 |
| all 24 | 0.666 | 0.679 | 0.689 | 0.702 |

| Item | Signal | F1@50 before | after | F1@100 before | after |
| --- | --- | ---: | ---: | ---: | ---: |
| 46 | amp 1 | 0.640 | 0.716 | 0.667 | 0.737 |
| 46 | amp 2 | 0.448 | 0.462 | 0.448 | 0.462 |
| 46 | amp 5 | 0.174 | 0.315 | 0.290 | 0.427 |
| 101 | amp 2 | 0.456 | 0.540 | 0.480 | 0.568 |

`FRETWORK_RILEY_AMP_RECOVER=0` turns the gated path off. A CPU adapter and a
40-step head fine-tune on these train items dropped held-out folds and some
train files, so those weights stay local and unloaded. See
[training/GOAT_AMP.md](../../training/GOAT_AMP.md).

A fine-tune on re-amped GuitarSet was not run here: the pickup recordings
`training/build_data.py` expects are not on this machine, and an earlier
amp fine-tune was not adopted. No weights from GOAT were trained or shipped.

## Frame-dip join, measured and not adopted

On train item 4 amplifier 3 the join moved F1@50 from 0.736 to 0.955 and offset
F1 from 0.286 to 0.876. The rendered 16th-note chug stayed at onset F1 1.0.
Items 5, 46, and 101 barely moved. The same post-decoder join then missed the
locked electric floor: EGSet12 clip 02 note F1 0.8686 to 0.8428, clip 04 note
F1 0.9313 to 0.8742, clip 12 F1@100 0.9818 to 0.9434, Guitar-TECHS excerpt 02
pitch recall 0.9375 to 0.9107, and the amp-solo category F1@100 0.9136 to
0.9027. With the join left out, the electric gate and the rest of
`server/tests` pass (182 passed; the heavyweight separation test stays
skipped). That 0.20 s join is still not the decoder. The distorted-only 0.10 s
rule above is a different cut.
