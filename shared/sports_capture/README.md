# Fixed-tick sports capture evidence (proposed shared contribution)

Dependency-free, renderer/sport-independent integrity validator. It checks paired
image/state SHA-256 digests, contiguous indices and simulation cadence. It never
scores motion quality or asserts real-time/GPU performance. Consumers supply
`recording.json` with `simulationHz`, `ticksPerFrame`, `wallSeconds`, and `frames`
containing `index`, relative `image`/`state` paths and their `*Sha256` digests.
Each state must contain a simulation `tick`. Playback FPS is simulationHz divided
by ticksPerFrame, NOT capture wall-clock throughput. Captures are untrusted input;
paths escaping the recording directory are rejected.

Run tests: `python3 -m unittest discover -s shared/sports_capture/tests`.
Validate: `python3 shared/sports_capture/validate.py CAPTURE_DIR`.

Separate shared-engine review required. No AFL rules, C/TS runtime dependency or
measurement thresholds are introduced here. This is tooling, not AME behaviour.

## Ball asset contract (`ball_assets.py`)

Adjacent to the capture validator and separate from it: this reads the three shipped
balls — `aussies_rules_3d/public/assets/ball.glb`,
`Gaelic_Football_3d/assets/models/gaelic_ball.glb` and `Hurling_3d/assets/sliotar.glb` —
and measures the *drawn* ball against the *simulated* one, using the profile files rather than copies of their
numbers. It is arithmetic on geometry and materials, not a quality judgement: it says
the Sherrin is 1.648 times longer than it is wide, the Gaelic ball is a 0.22 m sphere
and the sliotar is a 0.073 m sphere with a 5.2 mm raised seam, and it fails if a sphere
is offered as the Sherrin, or the Sherrin as the Gaelic ball, or either ball is drawn at
the wrong size, or a ball is one flat colour, or the sliotar's seam is absent, painted
in the leather's own colour, sitting flat on it, or too thin to be a line at three
metres. The sliotar's seam pixels at distance are reported, not asserted: 1.92 px at
3 m, 0.58 px at 10 m.

The sliotar asset is generated, not hand-authored:
`python3 Hurling_3d/tools/build_sliotar.py` (add `--check` to rebuild and compare).

Run: `python3 shared/sports_capture/ball_assets.py` (exit 1 on a violation).
Tests: `python3 -m unittest discover -s shared/sports_capture/tests`.
