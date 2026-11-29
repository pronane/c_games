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
