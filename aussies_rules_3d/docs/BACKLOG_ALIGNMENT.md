# Aussie work aligned to the current shared-motion programme

## Sources of truth

Read full live GitHub issue bodies before implementing; this is a routing map,
not a replacement acceptance checklist. For current runtime contracts (52 joints,
49 clips, 1,707 feature rows) and npm audit status, see
[`docs/CURRENT_STATUS.md`](./CURRENT_STATUS.md). For the cross-language
TS/C/Python motion & diagnostics contract (#499), see
[`../../docs/architecture/CROSS_LANGUAGE_MOTION_CONTRACT.md`](../../docs/architecture/CROSS_LANGUAGE_MOTION_CONTRACT.md).
Programme #278 remains architectural; #635 coordinates Gaelic/Hurling/Aussie
product outcomes.

| Issue | Ownership / next dependency |
|---|---|
| #634 | Shared trajectory production path + corpus provenance/schema gates. Inventory actual weighted dimensions first; do not assume TS/C parity. |
| #636 | Single completing issue for opt-in capture and separate versioned authoritative-event / rendered-pose traces; consolidates #622/#623. |
| #637 | Gaelic bounce/lean/barge presentation; do not infer Aussie action completion. |
| #638 | Hurling IK/inertial/paired contact; no Aussie production changes required. |
| #639 | Gaelic PBR/kit/stadium; rights-cleared assets and named-device evidence. |
| #640 | Gaelic local2P/netplay/competition persistence; #598 remains Hurling-related. |
| #641 | Owner-approved budgets, real-device acceptance, exact-head evidence contract. SwiftShader remains proxy only. |

## This session's boundaries

- No arena-fc source/targets/workflow changes.
- Shared/reusable implementation gets a separate PR from Aussie adapter work.
- Simulation owns ball, possession, laws and contacts. Camera/motion only observe.
- Do not fabricate missing trajectory, plant or contact metadata.
- No issue closure from tests or fixture existence alone: evidence every criterion.
- Do not treat commercial parity as achieved or copy proprietary assets/branding.

## Current Aussie carry-over

#491 camera/contest visual acceptance and #488 aerial/boundary/spoil work remain
open. Captures cover ten scenarios, including two explicit menu histories, but
sparse stills and geometric gates do not establish contact/arrival/motion quality.
The latest entry-aim runtime candidate landed via #621; it is not general camera
or gameplay completion. Spoil gameplay/event and wider coverage remain missing.

#632 diagnoses the historical A/B projection mismatch from run46644147765:
recovery46743045753 compares36frames; only ballNdc and cameraProjection differ
(72 field differences). Maximum projection element delta0.10951816270816161 at
tick390; maximum NDC delta0.0011390955103905906 at tick990. World-ball, camera
position, FOV and world-inverse matrices match exactly. This localizes projection
rather than orientation, but does not identify aspect/zoom/view-offset cause.
New capture telemetry includes quaternion, aspect/near/far/zoom and viewport
window/DPR/buffer/CSS dimensions. No tolerance or runtime camera fix is justified
yet. Historical failures remain failures, even when a fresh run passes.

## Execution order

1. Finish exact-head #632 CI and source diagnosis; retain strict equality.
2. For #634, inventory live C/TS query dimensions and provenance gates against
   current source. Use a separate shared-engine PR, not this camera PR.
3. Route reusable capture/trace work through #636, with Gaelic plus one second
   client, separate default/fallback reports and explicit missing observations.
   Existing Aussie state JSON is not proof that #636's event/pose contract is met.
4. Apply #641 to every subsequent claim: SHA, commands, job URLs, artifact names,
   before/after evidence and limitations. Hardware budgets need owner approval;
   do not invent approved numbers or call software rendering real-device proof.
5. Continue sport-owned gameplay/contact and product work under existing issues
   only after dependencies and evidence are clear; do not blindly implement
   unresolved rule semantics or merge separate sport laws.

No new optional Hurling issues, forms, project-board moves or issue closures are
implied by this resync. Those need specific scope/authority and actual evidence.

## Latest-main resync at c8e853da

Main now includes shared/arena_motion/TRACE_SCHEMA.md, capture_harness.c/.h,
capture_runner.py and trace_validator.py, plus Gaelic/Hurling integrations and
tests. Reuse and assess those implementations against the latest #636 body;
do NOT create a duplicate harness/schema based on the earlier routing map.
Their presence does not establish Aussie integration or full issue acceptance.
This branch merged that main revision without editing those shared/client files.

Projection triage on expanded telemetry (run46743054499): only ballNdc,
cameraProjection,cameraLens and viewport differ; viewport delta reaches28pixels,
lens delta0.062375674907644285. Camera quaternion/world-inverse remain equal.
The capture window previously specified outer1440x810 without content-size or
frame control, allowing window-manager decorations to alter the viewport.
Candidate fix requests frameless1440x810 content and asserts innerWidth/height
at readiness and every manual frame. No coordinate normalization/tolerance or
production camera change. The decoration explanation is consistent with the
observations, but exact-head original/LOD browser verification is still required.
