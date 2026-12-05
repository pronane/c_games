# Menu aim experiment after #618

A proposed first-gameplay-update aim-only reset was tested and rejected locally.
It preserved position/lens easing but reset lookAt/renderedAim to the live ball.
No such runtime change is included here.

The new real-stadium replay test runs the actual demo simulation and camera for
10/20 seconds, then enters the throw-in fixture and measures both bench meshes
on every paired tick for two seconds. Two aspect ratios are covered. It retains
context and landing assertions. This is a geometry replay, not rendered motion
acceptance and not an exact reproduction of browser startup/render scheduling.

| History / aspect | Baseline peak | Rejected aim-only peak |
| --- | ---: | ---: |
| Aerial / 16:9 | 31.2778% | 32.0417% |
| Aerial / 4:3 | 31.6458% | 32.2222% |
| Wing / 16:9 | 20.3542% | 20.3750% |
| Wing / 4:3 | 25.1458% | 25.1389% |

The first-frame difference was small; aerial peak clutter worsened. Passing
visibility checks therefore did not justify publishing the candidate. A narrow
baseline non-regression budget now catches increased clutter, but these large
fractions are NOT acceptable-composition thresholds. Do not raise the budgets
to pass a future camera candidate. Coverage is approximate screen-space union,
not depth-tested occlusion. Future work needs a multi-frame initial-shot plan
balancing action scale, canopy coverage and safe transitions, followed by actual
browser capture review. Full-shot snapping was separately rejected earlier.
