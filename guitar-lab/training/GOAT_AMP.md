# GOAT amp adapter and head fine-tune

Research only. [GOAT](https://doi.org/10.5281/zenodo.15690894) is CC BY-NC 4.0.
Do not commit the audio, the tabs, the MIDI, or weights trained on them.
Official test items 35, 60, 103, 118, 152, 156, and 166 were not used.

This machine had no GPU. Training ran on CPU.

## What was trained

Local train items 4, 5, 46, and 101: DI, five amplifier renders, and nine
simulated chains on each DI (clean, reverb, overdrive, heavy distortion,
delay, chorus, phaser, wah, stacked multi). Labels are the fine-aligned MIDI.
300 ten-second segments.

Two candidates, both leave-one-item-out:

- A residual adapter on frozen Riley onset, offset and frame maps. 400 steps,
  about 0.05 s/step on CPU after the posterior cache.
- Riley recurrent and output heads, convolutional front ends frozen. 40 steps,
  about 10 s/step on CPU, learning rate 3e-5.

Weights, when reproduced, land in `training/runs/goat-amp/` (gitignored). The
app does not load them. Missing files fall back to the released
`guitar-fl.pth` checkpoint.

```sh
python -m training.goat_amp_data --root benchmarks/goat/private --out training/data/goat-amp
python -m training.train_goat_amp --data training/data/goat-amp --out training/runs/goat-amp --mode adapter --steps 400
python -m training.train_goat_amp --data training/data/goat-amp --out training/runs/goat-amp --mode heads --steps 40 --batch 2 --lr 3e-5
python -m training.eval_goat_amp --root benchmarks/goat/private --adapter training/runs/goat-amp/adapter.pth
python -m training.eval_goat_loo --root benchmarks/goat/private --runs training/runs/goat-amp --mode adapter
FRETWORK_RILEY_CHECKPOINT=training/runs/goat-amp/heads.pth python -m training.eval_goat_amp --root benchmarks/goat/private
```

`FRETWORK_RILEY_AMP_ADAPTER=1` loads `training/runs/goat-amp/adapter.pth`, or
`FRETWORK_RILEY_AMP_ADAPTER_PATH`. If the file is absent the adapter is a
no-op.

## Note F1, exact pitch, offsets ignored

Baseline is the decoder on current main, including the held-repeat collapse.
Leave-one-item-out scores each item with weights trained without that item.

### Adapter, trained on all four items

| | F1@50 before | after | F1@100 before | after |
| --- | ---: | ---: | ---: | ---: |
| DI (4) | 0.877 | 0.822 | 0.908 | 0.856 |
| amplifiers (20) | 0.624 | 0.591 | 0.645 | 0.599 |
| all 24 | 0.666 | 0.629 | 0.689 | 0.642 |

Exact means: DI F1@50 0.8765 to 0.8223, amplifiers 0.6237 to 0.5909, all 0.6658 to 0.6294.

Item 5 amplifiers rose. Item 4 amplifier 3, item 46, and most of item 101
fell. Not adopted.

### Adapter, leave-one-item-out

| Held-out item | F1@50 before | after |
| --- | ---: | ---: |
| 4 | 0.922 | 0.618 |
| 5 | 0.535 | 0.160 |
| 46 | 0.524 | 0.057 |
| 101 | 0.682 | 0.066 |

Every held-out file fell. The adapter suppressed onsets on audio it had not
seen.

### Head fine-tune, trained on all four items

| | F1@50 before | after | F1@100 before | after |
| --- | ---: | ---: | ---: | ---: |
| DI (4) | 0.877 | 0.886 | 0.908 | 0.918 |
| amplifiers (20) | 0.624 | 0.595 | 0.645 | 0.616 |
| all 24 | 0.666 | 0.644 | 0.689 | 0.666 |

DI rose. Ten amplifier files fell, including item 5 amplifier 2 (0.424 to
0.000). Not adopted.

### Head fine-tune, leave-one-item-out

| Held-out item | F1@50 before | after |
| --- | ---: | ---: |
| 4 | 0.922 | 0.932 |
| 5 | 0.535 | 0.405 |
| 46 | 0.524 | 0.525 |
| 101 | 0.682 | 0.442 |

Item 101 DI fell from 0.895 to 0.604 when that item was held out. Not adopted.

## Gated recovery, per train file

Baseline decoder versus the gated recovery now on by default. Unlisted files
did not move. No file fell.

| Item | Signal | F1@50 before | after | F1@100 before | after |
| --- | --- | ---: | ---: | ---: | ---: |
| 4 | DI | 0.901 | 0.901 | 0.901 | 0.901 |
| 4 | amp 1 | 0.909 | 0.909 | 0.909 | 0.909 |
| 4 | amp 2 | 0.919 | 0.919 | 0.919 | 0.919 |
| 4 | amp 3 | 0.955 | 0.955 | 0.955 | 0.955 |
| 4 | amp 4 | 0.930 | 0.930 | 0.930 | 0.930 |
| 4 | amp 5 | 0.920 | 0.920 | 0.920 | 0.920 |
| 5 | DI | 0.778 | 0.778 | 0.889 | 0.889 |
| 5 | amp 1 | 0.350 | 0.350 | 0.400 | 0.400 |
| 5 | amp 2 | 0.424 | 0.424 | 0.424 | 0.424 |
| 5 | amp 3 | 0.387 | 0.387 | 0.387 | 0.387 |
| 5 | amp 4 | 0.842 | 0.842 | 0.842 | 0.842 |
| 5 | amp 5 | 0.429 | 0.429 | 0.429 | 0.429 |
| 46 | DI | 0.933 | 0.933 | 0.933 | 0.933 |
| 46 | amp 1 | 0.640 | 0.716 | 0.667 | 0.737 |
| 46 | amp 2 | 0.448 | 0.462 | 0.448 | 0.462 |
| 46 | amp 3 | 0.432 | 0.432 | 0.523 | 0.523 |
| 46 | amp 4 | 0.517 | 0.517 | 0.562 | 0.562 |
| 46 | amp 5 | 0.174 | 0.315 | 0.290 | 0.427 |
| 101 | DI | 0.895 | 0.895 | 0.907 | 0.907 |
| 101 | amp 1 | 0.905 | 0.905 | 0.912 | 0.912 |
| 101 | amp 2 | 0.456 | 0.540 | 0.480 | 0.568 |
| 101 | amp 3 | 0.590 | 0.590 | 0.616 | 0.616 |
| 101 | amp 4 | 0.665 | 0.665 | 0.690 | 0.690 |
| 101 | amp 5 | 0.583 | 0.583 | 0.599 | 0.599 |

## Default versus flagged

- Default: gated missed-note recovery. No GOAT train file fell. EGSet12 /
  Guitar-TECHS no-drop gate passed. User-recording lock passed. Notation
  playback passed. `npm test`: 143 passed. `npm run build`: succeeded.
  `pytest server/tests`: 330 passed, 3 skipped.
- Flagged off: `FRETWORK_RILEY_AMP_RECOVER=0`.
- Flagged ungated comparison: `FRETWORK_RILEY_AMP_RECOVER=1`.
- Not loaded: adapter and head weights. Set the adapter flag or
  `FRETWORK_RILEY_CHECKPOINT` only to repeat the rejected comparison.
