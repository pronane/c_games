# Shared motion ownership (#408)

**Status: accepted scope and ownership boundary.** This decision is limited to a sport-neutral, presentation-only motion engine. It supersedes the proposal to build shared gameplay for this workstream; it does not close or retitle existing issues. See [the motion contract](../MOTION_CONTRACT.md) for the tested C/TS subset.

## Ownership boundary

`shared/arena_motion` is the reference implementation for portable motion primitives. The shared motion workstream maintains the public contract, conformance fixtures, and compatibility rules. Client maintainers own integration, asset selection, how authoritative state becomes a query, and how a result becomes a pose. They may consume the library or conform through an adapter; do not assume C and TS implementations are interchangeable beyond the tested subset. Each client keeps its licensed assets and playback policy. No sport action vocabulary, rules, physics or tactics may enter the shared API or receive animation feedback as gameplay authority.

Arena FC remains an independent implementation and a reference or optional future contract consumer. There is no P/Invoke requirement, migration commitment, or change to `arena-fc/`. A gameplay `SportProfile` is out of scope here: motion needs only renderer-independent units, coordinate mapping, capabilities, provenance and opaque caller-defined IDs. Any client profile stays client-side.

## Issue dispositions

| #408 overlap | Proposed ownership and disposition |
|---|---|
| Core / sport profiles (#281, #285, #328 / #383) | No shared gameplay core or profile in this scope. Shared motion contract is #548; #328/#383 can reference it if useful, without changing Arena FC. |
| Corpus / provenance (#296 / #340, #384) | #296 owns portable metadata and validation; each corpus and licence remains client-owned. Arena FC issues are optional schema consumers, not duplicate asset work. |
| Query quality (#297, #299 / #341) | Shared motion owns feature semantics and generic matching conformance through #297/#299; #341 remains responsible for Arena FC policy and any optional adapter. |
| Trajectory / root motion (#298 / #342) | #298 owns portable representation and missing-data behavior. #342 owns Arena FC extraction/integration; gameplay position remains authoritative. |
| Foot/contact IK (#301 / #343, #344) | #301 owns reusable math and generic constraints; Arena FC owns solver adoption, grounding and contact presentation policy. |
| Paired motion (#302 / #345, #386) | #302 owns generic relative-space alignment and timing. Clients own pair selection, semantics, authorization and interruption. |
| Animation LOD (#303 / #347) | #303 owns generic measurement/LOD contract; clients own thresholds, scheduling and quality budgets. |
| Movement and ball (#287, #289 / #348, #401) | Client gameplay only. No shared implementation or duplicate closure proposed. |
| Tactics, roles, archetypes and fatigue (#292, #294, #295 / #361–#366, #365, #388) | Client gameplay only; motion may observe a parameter but never decide it. |
| Officiating and keepers (#320, #321 / #355, #354) | Client gameplay only. |
| Broadcast, replay and audio (#313, #325 / #369, #390, #370) | Client presentation; motion diagnostics are not a broadcast or gameplay replay system. |
| Career, competitions and training (#314, #322 / #373, #374, #375) | Client features only. |
| CI and agent conventions (#316 / #339, #382) | #316 can own portable motion conformance; client workflows own application gates. |
| Online (#315, #327 / #377) | Client networking only; no shared motion requirement for simulation/network compatibility. |

## Review and implementation gate

The shared workstream owns portable motion contracts and primitives; the respective client workstreams own adoption. The overlap rows split distinct responsibilities, so none is automatically closed as a duplicate. Any duplicate closure requires evidence that a specific surviving issue covers the whole deliverable. The legacy gameplay scope needs a separate triage decision, not silent deletion. #405 should compare motion workloads only: use the #548 fixture plus a representative database and report query/build cost, transport overhead, binary/bundle cost and browser behavior. This ADR does not select C/WASM or require changing any client.
