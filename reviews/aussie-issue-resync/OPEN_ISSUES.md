# Aussie issue resync

Live open-issue inventory; titles/descriptions/labels searched for Aussie. This is routing, not completion evidence.

## Dedicated Aussie issues (30)

- #479 — Aussie rules PROGRAMME: Coherent on-pitch football and release readiness
- #480 — Aussie rules EPIC A: Action coherence and motion quality
- #481 — Aussie rules A1: Establish continuous visual baseline and disposal-under-pressure fixture
- #482 — Aussie rules A2: Implement authoritative disposal prepare-contact-recovery lifecycle
- #483 — Aussie rules A3: Review owned clips and author verified contact metadata
- #484 — Aussie rules A4: Validate locomotion transitions and measure stance-foot drift
- #485 — Aussie rules EPIC B: Contested possession and purposeful team flow
- #486 — Aussie rules B1: Instrument pressure and tackle opportunity-to-outcome funnel
- #487 — Aussie rules B2: Tune closing pressure and carrier disposal decisions
- #488 — Aussie rules B3: Build aerial-entry and boundary-restart acceptance fixture
- #489 — Aussie rules B4: Validate support lanes, defensive cover and transitions
- #490 — Aussie rules EPIC C: Gameplay readability, camera and player control
- #491 — Aussie rules C1: Finish ball-and-contest camera composition acceptance
- #492 — Aussie rules C2: Validate selection, switching and controller responsiveness
- #493 — Aussie rules C3: Make possession, action and umpire feedback unambiguous
- #494 — Aussie rules EPIC D: Rules integration and coherent restarts
- #495 — Aussie rules D1: Audit tackle and prior-opportunity outcomes end to end
- #496 — Aussie rules D2: Decide advantage, stand-rule and ruck-crossing semantics
- #497 — Aussie rules D3: Verify marks, scoring and all restart return-to-play paths
- #498 — Aussie rules EPIC E: Shared sports contracts and reusable tooling
- #499 — Aussie rules E1: Define cross-language motion and diagnostics contracts
- #500 — Aussie rules E2: Harden reproducible owned-motion and LOD asset builds
- #501 — Aussie rules E3: Decide simulation and multiplayer reuse architecture
- #502 — Aussie rules EPIC F: Full-match acceptance and product readiness
- #503 — Aussie rules F1: Establish real-device performance, stability and asset budgets
- #504 — Aussie rules F2: Validate accessibility, controls and mechanics training
- #505 — Aussie rules F3: Remediate dependency risks and consolidate current documentation
- #506 — Aussie rules F4: Accept a complete shortened match across seeds and human play
- #507 — Aussie rules F5: Scope training expansion, competitions and save persistence
- #508 — Aussie rules F6: Decide original content, creation-sharing and presentation uplift

## Cross-project matches

- #645 — Shared motion: production trajectory path + corpus quality gates + Meshy/Sprite Forge export alignment
- #638 — Hurling 3D: port two-bone IK, hip inertial smoothing & paired hurley-sliotar contact motion
- #635 — PROGRAMME: Gaelic / Hurling / Aussie Rules — FC 25-like playability, motion, graphics & product parity (shared motion first)
- #580 — Revisit WASM motion adoption at production scale
- #520 — Arena FC: investigate zero possession changes in PR gameplay recording gate
- #453 — SF 7.4: Oval ball in engine exports
- #405 — M1 ADR: Single C simulation core compiled to WebAssembly for Aussie Rules (vs TypeScript port)
- #383 — ARCH: Keep MatchCore and the Arena Motion Engine sport-agnostic (sport profiles)
- #326 — M5: Implement versioned settings, save migration and recovery framework
- #325 — M5: Implement shared audio event, crowd ambience and commentary adapter
- #324 — M5: Standardise stadium, pitch and environment asset pipeline
- #322 — M4: Build training, tutorials and contextual skill-practice framework
- #319 — M2: Implement shared input action map and device abstraction
- #318 — M1: Define reusable field geometry, zones, goals and restart-location contracts
- #316 — M5: Establish CI, build matrix, quality gates and agent contribution contract
- #314 — M5: Implement shared competition, season, career and player progression framework
- #313 — M5: Implement shared broadcast presentation, replay camera and match event feeds
- #311 — M4: Integrate shared engine contracts into Aussie TypeScript/three.js client
- #309 — M4: Implement Aussie tactical policies, formations and role intelligence
- #308 — M4: Implement Aussie-specific ball actions, marks, tackles and contests
- #305 — M4: Audit and correct Aussie Rules laws with official AFL-source traceability
- #302 — M3: Implement paired player interaction and synchronized contact animation
- #301 — M3: Implement foot, hand, ball and ground contact IK framework
- #300 — M3: Implement inertialisation and robust animation transition blending
- #299 — M3: Implement robust motion matching queries and action deadline alignment
- #298 — M3: Add authentic root-motion and trajectory extraction/baking
- #295 — M2: Implement player archetypes, skill profiles and fatigue modifiers
- #294 — M2: Implement shared spatial positioning, navigation and formation primitives
- #293 — M2: Implement shared decision engine and action-contract executor
- #292 — M2: Implement tactical coordinator and team-role assignment
- #290 — M2: Implement possession, carrying and action execution contracts
- #289 — M2: Define pluggable ball physics and sport-specific ball profiles
- #287 — M2: Implement shared player state, attributes and locomotion model
- #285 — M1: Define shared gameplay event bus and sport-rule adapter boundary
- #281 — M1: Approve shared engine architecture and technology decision records
- #278 — EPIC: Build C-Games Sports Engine and upgrade Gaelic Football 3D + Aussie Rules 3D

## Next focused work

Start #486: inspect existing tackle_funnel summary and multi-seed audit integration; extend tests/reporting only where missing. No tackle-count target or law changes. Coordinate #481 capture evidence, #488 aerial/spoil/boundary and #491 camera matrix; these still require continuous human review.

#645 is shared source-trajectory/export work and remains a separate PR. #520/#383 are Arena FC matches, not permission to edit Arena FC. #496 requires rule decisions before implementation. #503 needs named-device evidence, not SwiftShader FPS.

Current source already has tackle_funnel.mjs; do not duplicate it. Next inspect multi-seed report integration and explicit rejection coverage before tuning gameplay. Restored workspace snapshot preserved in stash before fast-forwarding main.
