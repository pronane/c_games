# Boundary composition: rendered follow-up to PR #573

## Evidence identity

- Source revision: `86731eb61ea59eb25718bbfeb9dafd0a86b5e5eb`
- Source run: https://github.com/pronane/c_games/actions/runs/46447606540
- Recovery: https://github.com/pronane/c_games/actions/runs/46474073151
- Boundary kick artifact: https://github.com/pronane/c_games/actions/runs/46447606540/artifacts/15393991165
- Throw-in artifact: https://github.com/pronane/c_games/actions/runs/46447606540/artifacts/15392154267

Recovery succeeded. All four aerial/boundary reports contain 180 frames, six
simulation seconds, zero context/landing failures and an empty scenario failure
list. All 24 transported previews decoded without integrity errors.
This is simulation-time playback, not a GPU or real-time benchmark.

## Sampled observations — not continuous-motion sign-off

Inspected boundary-kick `030`, boundary-throw-in `150`, aerial-contest `090`.
Compared against the same boundary sample indices from source run
`46430750933` (PR #567):

- Boundary action occupies more of the image in the new composition.
- The foreground canopy still occupies a substantial lower-frame region and
  appears larger too. Reduced canopy prominence is **not established**.
- The contest sample still shows small participants; this change intentionally
  targeted the camera-side wing, not the whole aerial camera programme.
- The out-on-the-full and mark overlays are present in the corresponding samples.

Do not infer frame-perfect possession/contact, arrivals, sliding, lens smoothness,
or absence of occlusion from these sparse stills.

## Regression-test limitation

`boundaryComposition.spec.ts` checks a local canopy-edge landmark, reference
player height, camera position and context projection. A lower projected edge
is not evidence of a smaller projected roof footprint. The test title has been
corrected to describe its actual assertions; thresholds are unchanged.

Before another composition adjustment, measure the full canopy footprint using
its transformed geometry, clipped to the camera frustum, and check overlap with
action silhouettes. A screen-space bounding box can overestimate area; a single
landmark can miss it entirely. Any metric remains a diagnostic, not a substitute
for rendered comparison or continuous human review. Do not hide stadium geometry
or weaken subject-framing gates to manufacture acceptance.

## Still open

- Foreground canopy clutter/possible action occlusion.
- Continuous motion, arrival and contact review.
- Wider seed/position coverage and broader action-scale improvements.
- Spoil gameplay/event implementation (not covered by these fixtures).

Issues #481, #488 and #491 remain open. PR #573's merge and green CI do not close
their visual acceptance criteria.

## Full-triangle footprint diagnostic

`projectedCoverage.ts` clips triangles against all six homogeneous frustum
planes, then samples their screen-space union on a 160×90 grid. Duplicate faces
are not counted twice. It reports optional action-rectangle overlap separately.
It runs in tests only; no renderer-frame cost is introduced.

The asset-derived static near-wing cases (x=-10,0,10; 16:9 and 4:3) measure
**12.7–23.1% canopy screen coverage**, with **21.7% at x=0 / 16:9**.
No covered samples overlap the small reference-player rectangle in these static
cases. That does NOT establish absence of occlusion in moving rendered fixtures:
the rectangle is synthetic, sampling can miss thin geometry, no depth test is
performed and other stadium meshes are excluded. Coverage is not an acceptance
threshold. These measurements quantify why a landmark passing below -0.4 NDC
can coexist with a substantial foreground roof.

Analytic tests cover duplicated faces, a half-screen triangle, near-plane
crossings, offscreen/behind-camera geometry, overlap fractions and invalid input.
Next: apply the diagnostic to actual paired moving camera states before choosing
a new camera composition; retain rendered review as the acceptance authority.

## Moving capture integration

Manual match captures now cache both `BenchCanopy.*` meshes' world-space
triangles (including parent transforms), and project them using the camera that
just rendered each tick. The paired state includes `canopy.tick`, both camera
matrices, screen coverage, and potential overlap with a projected world-aligned
2m cube around the ball. This region is not a player silhouette. Near-plane
crossings are explicitly unavailable, not zero coverage. No depth test is used.
The helper runs only in manual evidence capture, not live gameplay/timing loops.

`pressure_review.mjs` reports peak screen coverage/tick, potential overlap frame
count and unavailable frames. Legacy recordings explicitly report unavailable;
partial, nonfinite or misaligned telemetry is rejected. These are diagnostic
fields, not new visual acceptance thresholds. A fresh rendered source run is
required; old paired states lack the matrices and full triangle measurements.

### First integrated run failed — startup repair

Source `cc4b799d`, run `46481237317`, failed all eight captures: zero frames,
`CAPTURE_STALLED`, console stopped at `AB_BOOT world`. Visual-ab also failed.
No moving coverage result exists for this revision.

A real-asset GLTFLoader regression reproduces the initialization exception:
`Missing bench canopy geometry`. GLTFLoader removes periods from runtime
Object3D names but preserves original asset names in `userData.name`. The
lookup now uses that original identity (with runtime name fallback for manually
constructed objects). The regression fails against the previous helper and
passes against the repair. Fresh local verification: 279 tests pass, three
existing skips, all five checks pass. Rendered recovery must be demonstrated on
the repaired head; a local loader test is not a successful browser capture.

### First successful moving measurements (partial suite)

Head `660af318`, source run `46487617686`: seven captures succeeded, including
all four new scenarios. Tackle capture failed at zero frames (`capture-error`);
visual-ab also failed. The suite is **not green**.

| Scenario | Measured frames | Peak canopy fraction | Peak tick | Potential overlap frames |
| --- | ---: | ---: | ---: | ---: |
| Boundary kick | 180 | 0.195833 | 82 | 23 |
| Boundary throw-in | 180 | 0.249444 | 350 | 9 |
| Aerial contest | 180 | 0.004028 | 298 | 0 |
| Aerial ground | 180 | 0.003819 | 116 | 0 |

Each measured scenario has zero unavailable frames, context failures and landing
failures, and an empty scenario failure list. Values are from each source job's
`Pressure baseline` annotation, not static replay estimates. They quantify the
boundary clutter problem; potential overlap is not depth-tested occlusion.

Visual-ab's `original` sample reports nonfinite camera aspect (`null` in JSON),
nonfinite horizontal projection and `Invalid action rectangle`. Startup and resize
previously divided raw window dimensions without a zero/nonfinite guard. The
viewport repair uses a finite 1440×810 startup fallback only when necessary,
and ignores invalid resize dimensions to retain the last valid drawing buffer
and projection. Normal resizes remain unchanged. Strict evidence validation is
retained. The exact cause of the separate tackle capture failure is not yet
proven; it must not be declared fixed solely from this projection repair.

## Infield-aim candidate (after #579)

Near-wing broadcast look target now blends up to 6m infield, using the existing
z=40→70 blend and existing temporal easing. No lens, position, stadium visibility,
simulation or subject-fit safety margin changes. This aims to keep foreground
benches low without shrinking action. Subject fitting remains authoritative.

Static x=-10/0/10 ×16:9/4:3 canopy footprint changes from **12.7–23.1%** to
**1.3–4.9%**. These six narrowly defined regressions now require <6% coverage,
while retaining the >36px reference player height, local edge, outside-boundary
position, landing and context assertions. Old camera fails all six new coverage
assertions; candidate passes. This budget is not general visual acceptance.

Eight additional moving boundary tests (two fixtures × two seeds × two aspects)
check every paired tick through six seconds for landing/context visibility,
outside-boundary camera and finite projection. Fresh full local verification:
289 tests pass, three existing skips, all five checks pass.

Rendered CI must still establish actual moving coverage reduction, action/HUD
readability, and acceptable lens/aim transitions. Do not extrapolate static
measurements to the boundary source's 19.6%/24.9% peaks or claim contact sign-off.
