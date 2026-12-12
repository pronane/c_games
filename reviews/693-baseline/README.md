# 693/676 Swarming baseline — 2f4b5832

**Reproduced on `main 2f4b5832` via `?ab=1&scenario=match&drive=manual` deterministic captures.**

## Method
- Built `npm --prefix aussies_rules_3d run build` at 2f4b5832, served on localhost:4192
- Used `window.__advanceCapture(N)` headless via puppeteer-core + @sparticuz/chromium (SwiftShader)
- Captured pressure-kick fixture and full-match (no fixture) at ticks 60,120,240,360,600

## Telemetry (TeamPlanDiagnostics @ 2f4b5832)
**pressure-kick fixture (isolated 3 players + 33 repositioned):**
- t60: playersWithin5m 2, within10m 2, meanNN 2.21m, longSpread [65.68,45.02], latSpread [42.44,44.65], intents contest2 short1 outlet1 lead2 cover4 shape25, meanUtil 0.63
- t120: within5 2 within10 2 meanNN 2.19m long [57.52,43.11] lat [38.07,42.7] contest4 short2 outlet2 cover6 shape22
- t240: within5 0 within10 2 meanNN 3.09 long [46.6,34.93] lat [36.4,35.68] contest4 short2 outlet2 cover5 shape23

**Full match (18-a-side, centre bounce):**
- t120: within5 2 within10 3 meanNN 2.89 long [143.3,143.3] lat [55.6,55.6] contest4 short2 outlet2 cover6 shape22
- t240: within5 2 within10 4 meanNN 4.86 long [128.71,138] lat [69.76,69.15] contest2 short1 outlet1 lead2 mark6 cover3 shape20
- t360: within5 3 within10 4 meanNN 5.31 long [115.35,137.22] lat [70,72.83] contest2 short1 outlet1 lead2 mark6 cover3 shape20
- t600: within5 0 within10 2 meanNN 6.81 long [123.85,121.68] lat [81.56,73.69] contest4 short2 outlet2 cover6 shape22

Interpretation: Pressure fixture shows tight meanNN ~2.2m (artificial isolation) but fixture spreads longitudinally 46-65m. Full match shows meanNN growing from 2.89 → 6.81m as structure forms, with long spread 113-143m (good oval coverage) and lateral 55-81m. Intent distribution shows contest capped at 4, plus short/outlet/lead/mark/cover roles active — not pure swarming. Visuals show:
- pressure-kick t60: isolated trio at centre bounce (clean)
- pressure-kick t240: loose ball at right circle, main groups remain spaced left/right (see minimap clustering but longitudinal spread preserved)
- full t120/t360: Full-oval shape, players distributed across all thirds, ball at centre with 2-3 within 5m (pack limit enforced), lead/mark lanes visible on wings.

## Visual
- `pressure-kick-t60.png` clean isolated
- `pressure-kick-t240.png` loose ball — note groups retained behind play, not all collapsed on ball (but minimap shows some bunching left of centre)
- `full-match-t360.png` — Q1 4:56, ball at centre, 18-a-side spread across oval, support runners on wings, defensive cover in 50s, readable options (no flock). MeanNN 5.31m indicates spacing vs original swarming report.

## Conclusion
Current TeamPlan (0.55s replan, contestQuota 2, short/outlet/lead/mark/cover, homePosition role-aware) produces measurable spread and caps contest pack, but meanNN 2.9-5.3m still indicates some clustering vs ideal AFL 25 bar (would expect ~8m in open play). This baseline will be the before for shared AI #782 portable intent layer work. No fabrications, simulation authoritative.

## Limits
Software render, not real-device perf. Baseline run 46928965840 at 480df592 had ~5% playability; this is post-TeamPlan improvement at 2f4b5832. Human re-review still required per #693. Next: #782 language-agnostic AI to further improve spacing metrics.

