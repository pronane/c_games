# Decaying match-entry infield bias candidate

For two seconds after beginMatch, the near-wing look target receives an extra
8m infield bias, decaying linearly to zero through existing aim easing. Position,
lens easing, subject fitting, broadcast-side safety and stadium visibility remain
unchanged. Timer runs in simulation update time; no hidden warmup or new ticks.
At two seconds the extra target term is zero, but normal easing retains history.

Six-second real-stadium replays use actual 10s aerial /20s wing demo histories,
both bench meshes and two aspects. Values below are geometry diagnostics, not
browser footage or depth-tested occlusion. Existing two-second tests are unchanged.

| History/aspect | Mean canopy before→candidate | Peak before→candidate |
|---|---|---|
|Aerial16:9|14.0247%→13.0417%|31.2778%→23.2222%|
|Aerial4:3|14.7350%→13.7292%|31.6458%→28.1528%|
|Wing16:9|12.6732%→12.4365%|20.3542%→18.8333%|
|Wing4:3|13.8657%→13.6010%|28.1111%→28.1250%|

The small wing4:3 peak increase is not hidden: mean improves but not every frame.
Reference 1.8m height at controlled position minima: aerial29.7911→29.7790px;
wing16:9 14.8240→14.8227px;wing4:3 14.8506→14.8492px (720p reference).
These can be small/offscreen controlled players; this is NOT action legibility
acceptance. Nearby contest/landing projection gates remain authoritative.

After excluding the first ownership/safety reposition, maximum displacement
per tick is aerial1.45034m unchanged;wing16:9 2.08513→2.08538m;
wing4:3 2.07932→2.07958m. Maximum quaternion angle per tick:
aerial16:9 0.04534→0.04957rad;aerial4:3 0.21689→0.21494;
wing16:9 0.02641→0.02723;wing4:3 0.21611→0.21468.
Large inherited transitions remain; bounds only guard regressions, not smoothness.

New six-second tests independently guard mean/peak coverage, reference size,
movement/rotation, context and landing. Full local check322PASS/3existing skips,
all five checks PASS. Candidate must pass new exact-head browser captures and
menu-history image/video inspection before merge recommendation. Startup
composition, continuous motion/contact/arrivals and spoil remain open.
