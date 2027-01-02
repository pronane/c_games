# Ball / controlled-player framing

## Default demo camera (1 January 2027, #1032)

The title-menu AI-vs-AI match uses the live-match spectator camera. Stadium fly-around is only `?attract=1` or the **Stadium Attract** menu item. Watch Demo hides the title and shows the compact score bug. Celebration no longer rewrites the ball, which had looked like a restart and cut the camera. The spectator camera starts on the planned broadcast pose, so the centre ball-up does not inherit the 46° world lens.

## When a long kick goes up (25 December 2026, #672, #491)

As a kick rises past 2 m the place it will land becomes the contest, up to 61 m from where it was one tick
earlier. #672 recorded a 57 m jump of that point and a 24 m camera step. On main at `5d543abb` the television
view no longer moved the camera, but the fault was still there in two other forms:

| 2 to 4 seeds, 200 s each | Before | After |
|---|---|---|
| Largest camera step in one frame: chase / aerial / tactical / wing | 58.7 / 54.8 / 53.8 / 4.1 m | 0.74 / 0.57 / 0.31 / 0.35 m |
| Largest lens change in one frame, playing in the television view | 50 degrees | under 5 degrees |
| Median player height in 720 lines: wing / chase / aerial | 15 / 34 / 21 px | 42 / 40 / 27 px |

- Those four views share one rig. Position, aim and lens are speed-limited; only the lens makes room, and only
  the ball is a hard limit. It cuts when the ball is put somewhere else for a restart.
- The lens starts to open when the leg swings and never by more than about 8% of itself in one frame.
- The chase and aerial cameras stay within 3 m of the boundary, in front of the stands. The old wing view
  could go behind the roof.
- `tests/landingCamera.spec.ts` checks all of it in every view against the real stadium mesh.

Everything below this section is older.

> **Current policy:** see `GAMEPLAY_RECOVERY.md`. The gameplay review supersedes the original always-fit-both requirement below. The camera now prioritises the live ball, plans nearby selection before easing, holds pullback distance, and uses the existing edge arrow for distant selection. The historical guarantee/test description below describes the first implementation, not current visual acceptance.

Gameplay camera views and set shots retain their normal tracking and easing. A final framing correction checks ball and controlled-player centres against NDC ±0.78, recentres on a ball-weighted centroid when necessary, and pulls back enough to fit both. The solve includes each subject's perspective depth, not just their lateral spread. Attract mode frames only the ball. Celebration orbits remain cinematic and exempt.

This is a centre-point framing constraint, not an occlusion test or a guarantee of readable subject size when the player and ball are far apart. Manual browser review is still required for camera feel, zoom pumping, occlusion, and GPU performance.

## Verification

- Pure tests: projection, behind-camera rejection, no-op, portrait/wide aspects, deterministic spread/depth cases and vertical/degenerate views.
- Camera integration test: all five gameplay views plus set shots; ball/player jumps, portrait and landscape, corrected after easing.
- Local `node scripts/check.mjs`: TypeScript, tests, production build and asset contracts.
- Motion A/B workflow: experimental SwiftShader capture logs `AB_CAMSTAT` into **console.log** (electron.log is process diagnostics). The summary and sticky PR comment show observed visibility. `check_framing.mjs` fails the experimental job on absent samples, visibility below 100%, or a peak outside ±0.78. The job remains non-blocking.
- A fourth `ball` leg (#694) is the ball close-up: `?ab=1&scenario=match&drive=manual&ballcam=1`
  keeps the same simulation and physics and moves only the camera, to 2.4 m from the
  ball and side-on to its travel (`src/render/ballCloseup.ts`, pose and frame fraction
  unit-tested). It exists because broadcast framing renders a 175 mm Sherrin at about
  1.7 px of a 720-line frame, so "does the silhouette read, does the spin read" cannot
  be answered from the match capture at all. Its previews are published with an id
  offset of 100 (`GAMEPLAY_PREVIEW_100`..`130`) so that both legs' frames survive the
  annotation transport, which keys a picture by id.
- A fifth `ball-peel` leg (#694) captures the ground interaction: `?ab=1&scenario=match&drive=manual&fixture=ball-peel&ball=oval&ballcam=1`.
  Every player is parked 60 m away, a loose ball is dropped at an angle, and the leg
  is its own workflow job because a check run holds 50 annotations and the match and
  close-up legs already spend all of them. Two capture-only switches make it possible
  at all: `fixture=ball-peel` (`setupBallPeelFixture`, tumble fixed at the model's
  maximum-peel angle) and `ball=oval`, which steps the ball with
  `BALL_PROFILES.oval` through `setBallParams`. Both are read from the capture URL
  only; the shipped default is still the sphere and a test pins it. The frames show
  the deflection, `tools/peel_report.mjs` publishes the numbers that say what it
  should have been (`phi = point_bounce * sin(2 * tumble)`, the tumble at contact and
  the velocity either side). What the leg proves is that the peel happens and is
  visible at close-up scale when the profile is requested - it does not show what the
  shipped game looks like, because the shipped game still has a sphere.
- The peel leg captures **two ticks a frame** (`--ticks-per-frame 2`, 33 ms, about
  17 cm of ball travel per frame) with a preview for every frame (`--preview-every 1`),
  and `tools/publish_peel.mjs` publishes four consecutive frames chosen from the contact
  it finds in the state files: two of the descent, the contact, the rebound (`200`..`203`,
  one step each). Its first version published every sixth frame at four ticks each,
  which bracketed the bounce by 0.4 s on a 0.45 s flight: the frames showed an oval in
  the air and an oval near the ground and left the deflection entirely between them. The
  window is chosen by contact, not by frame number, so a drift of a frame or two in where
  the ball lands does not publish the wrong moment.
- **A step's annotations are what gets truncated, not the run's.** A nine-frame version of
  this window, published from a single step, arrived as three complete pictures and half
  of a fourth - 19 annotations, 32.7 KB - and every step reported success, so the loss
  looked like frames that were never captured. The same run's other leg, publishing four
  frames from four steps, arrived at 21 annotations and 34.8 KB intact. The window is
  therefore four frames, one step per frame, and the ids are labelled by position in the
  window rather than by frame number (`PEEL_WINDOW` publishes the map). Four frames is not
  a judgement about how the peel looks - it is what fits inside the transport; the dense
  ladder settles "which frame is the bounce", and the numbers in `PEEL_FRAMES` still carry
  how far it went.
- `?trace=1` draws a **dotted trail of the ball's recent path** (`src/render/ballTrace.ts`):
  one `THREE.Points`, magenta, 9 cm dots, `toneMapped: false` so the colour survives the
  scene's tone mapping, sampled once per simulated tick and thinned so a dot is never the
  previous dot twice, capped at 120 dots (two seconds of flight). The first capture ran it
  cyan at 5 cm and the dots washed out to specks at preview size - a trail has to be read,
  not admired. The
  peel leg uses it, because the peel is a 12-degree deflection that moves the ball about
  4 cm across the capture window - a number, not a picture, however tight the frames are.
  The cells above settle *which* frame is the bounce; the trail is what lets a reviewer
  see the kink at the floor. It is capture-only and off by default: it is a review
  instrument, not part of how the game looks, and the shipped frames are unchanged.
  `traceDots` is published with each capture state so a frame that shows no trail cannot
  be mistaken for a trail that was too short.
- Given a continuous trail, the four published frames are **strided** (`--before 2
  --after 8 --stride 3`: the descent, the bounce, and 0.13 s and 0.27 s after it) rather
  than consecutive. Consecutive frames differ by 3 cm of path and by nothing else; the
  thing a reviewer has to see is the kink, which only exists once there is post-bounce
  path in the same frame.
- Attract captures exercise **ball only**. A third `match` leg uses `?ab=1&scenario=match`, a fixed seed, the LOD candidate, and a live controlled player with neutral input. This exercises real match/camera code but is not scripted human movement or exhaustive gameplay coverage. Its check requires observed player samples; n/a fails rather than silently passing.
- Visibility is emitted every two seconds even on very slow software renderers (previously it required 30 frames per sample). Hidden-window background throttling is disabled for capture. Both are capture robustness improvements, not a confirmed diagnosis of the earlier failure.
- The checker requires at least two samples per log and emits GitHub error annotations containing failing values or missing-sample diagnostics. All three legs are included in summaries, video assembly and artifacts.

Workflow edits must be pushed before GitHub can run them. No remote workflow success or human GPU review is implied by passing local checks.

## Follow-up of PR #266

GitHub run `45385258534` (PR) and run `45386185166` (post-merge) had successful `ab-metrics` jobs but failed experimental `visual-ab` jobs. The PR run completed both attract captures and MP4 assembly; the camera visibility check failed. A green overall workflow is **not** proof that this non-blocking job passed.

Detailed logs/video could not be fetched in this environment: GitHub redirected downloads to an artifact host outside the available network access. No captured video has been visually reviewed here, and the cause of the framing-check failure is not yet confirmed.

**The annotation channel has a hard budget too: 50 annotations per check run.** Each
preview costs about five of them (a state notice and four to five base64 parts), so a
job can carry roughly eight pictures in total, shared with every other diagnostic the
workflow emits. Exceeding it does not error — the extra annotations are silently
dropped, which looks exactly like a publication step that matched no files. Measured
on runs `150021112150` / `150027976459` / `150045565616`, all exactly 50. That is why
the close-up publishes before the match previews and why the match leg now publishes
three frames instead of six: what gets dropped should be the tail of the older
evidence, not the ball.

**That constraint is permanent for an agent without egress to the artifact host, not a repo defect** — the download 302s to `*.blob.core.windows.net`. The route that does work is the check-run annotation transport (`tools/preview_transport.cjs`): it carries JPEGs through annotations, which are served by `api.github.com`, and the ball close-up leg above is published that way so the ball itself is reviewable without an artifact download. Preview frames are still 10 KB each, so they are evidence for "is the ball centred, is it an oval, is it turning", not for grain, shading or 60 fps feel. The new match leg and diagnostics need a fresh workflow run after these changes are pushed; no success is claimed in advance.
