# Execution roadmap — shared AME + Sprite Forge → cross-sport parity

Sequencing and dependency index for reaching commercial-grade motion,
gameplay feel and product parity across **Gaelic Football 3D**, **Hurling
3D** and **Aussie Rules 3D**, built on the shared Arena Motion Engine (AME)
and the Sprite Forge pipeline. Child issues remain the implementation source
of truth; this file is the reconciled current-state view (#783).

Last reconciled: **2026-12-19** (candidate `59735d2`).

## Owning programmes

- Shared Sports Engine: #278
- Cross-sport AAA playability: #635
- Gaelic + Aussie AAA parity: #690
- Hurling AAA playability: #700
- Aussie Rules programme: #479
- Sprite Forge motion pipeline: #449

## Six delivery priorities — execute in this order

### 0. Unblock the asset pipeline (prerequisite)

- [x] #919 — Sprite Forge self-containment failure (path/dependency leakage fixed, CI gate restored).
- [x] Verify the sidecar exporter and schema (PR #916) are reproducible from a clean
      checkout — verified 2026-12-19 at `59735d2`: `tools/test_motion_sidecar.py`,
      `tools/test_sport_profiles.py`, `tools/test_gaelic_fit.py` and
      `tools/test_pose_baker.py` pass in an isolated `git worktree` after
      `pip install -r requirements-core.txt` only.
- **Exit gate: MET** — Sprite Forge contract, sport-profile and sidecar tests pass in
  CI without cross-folder test leakage.

### 1. Freeze shared motion data contracts

- [x] #777 — Language-agnostic AME contracts, ABI and data formats (closed).
- [x] #922 — Canonical action, contact and equipment-socket vocabulary (closed).
- [x] #645 — Production trajectory path, corpus quality gates and export alignment
      (closed: PR #997, evidence `7843635379`).
- [x] #692 — Authentic root trajectories, contact metadata, foot-plant IK and full
      action corpus (closed: PR #999, evidence `7844398490`).
- [ ] #829 — Sprite Forge stride/contact/grip sidecars and sport-agnostic fit path —
      sidecars, schema, baker (`bake-pose`) and the fit path landed (PR #1000);
      **AC4 (baked carry-to-catch footage + independent visual review) is
      human-gated** and remains open.
- **Exit gate: MET except the #829 human visual review.**

### 2. Establish Gaelic as the reference consumer

- [ ] #778 — Full Gaelic production AME integration — PR #917 (sidecar consumer)
      merged; deterministic tests pass; **owner visual acceptance and
      contact/locomotion review are human-gated** (open).
- [x] Gaelic validated against the canonical #923 fixtures (PR #986).
- **Exit gate: automated half MET; owner-gated footage/review open.**

### 3. Bring Hurling onto the sidecar path and production motion bar

- [x] #920 — Hurling consumes Sprite Forge motion sidecars (closed: PR #993).
- [ ] #702 — Hurling production motion fidelity and action corpus — automated
      harness + fixtures landed (PR #1002); **continuous footage + human review
      are human-gated** (open).
- [ ] #829 — Complete the sport-agnostic fit path and Hurling asset/socket metadata
      (same issue as priority 1; fit path landed, socket metadata review open).
- [x] Hurling's C reader validated against #923.
- **Exit gate: automated half MET; strike/solo/lift/hook footage review open.**

### 4. Integrate Aussie Rules without losing its TypeScript runtime

- [x] #921 — Aussie TypeScript runtime consumes canonical Sprite Forge metadata
      (closed: PR #995).
- [ ] #780 — Aussie adopts shared AME and language-agnostic sports contracts —
      shared-motion adoption landed (PR #1005); follow-up contract work open.
- [ ] #779 — Cross-language binding layer and reference implementations
      (PR #1004 superseded/closed — re-scoped follow-up needed).
- [x] TypeScript runtime remains the browser production path; semantic parity is
      demonstrated through shared fixtures (#923), no contact frames fabricated.
- **Exit gate: partially MET (parity tests pass; 36+ player performance evidence open).**

### 5. Prove cross-sport conformance and full-match acceptance

- [x] #923 — Cross-sport motion-sidecar conformance and regression suite (closed: PR #986).
- [x] #924 — Deterministic match-quality scenario runner: M0 (PR #1010) +
      presentation parity, full fixture list (19), bounded metrics and #520
      cross-checks (PR #1014) — **closed**.
- [x] #989 — Deterministic transcendentals; match goldens byte-exact on every
      platform/compiler/libm (PR #1011) — **closed**. Ubuntu 26.04 requalified,
      all #948 pins lifted.
- [x] #827 — Windows build/test/hash matrix for both C games (PR #1006) — **closed**.
- [x] #1007 slice 1 — shared acceptance schemas (telemetry/result/capture) +
      fail-closed validator (PR #1017). **#1007 stays open** for the tactical,
      motion/contact, capture and per-sport report slices.
- [ ] #698 — Full-match human acceptance harness and continuous footage gates
      (human-review layer remains required by design).
- [ ] Reconcile the closed #641 (performance budgets and real-device acceptance
      contract) with current CI/device evidence; reopen or file follow-up where
      claimed gates are not enforced.
- **Exit gate: automated determinism/conformance half MET; human sign-off and
  real-device FPS/latency evidence open.**

## Follow-on priorities after the shared motion gates

7. **Physics:** #781 — language-agnostic hybrid sports physics. Improve ball
   flight, bounce and contest impulses while keeping sport rules and simulation
   authority explicit.
8. **AI:** #782 — shared sports AI and positional intelligence (#780-series
   tactical work). Improve team shape, support runs, pressure and purposeful
   play; do not centralise sport-specific rules.
9. **Presentation and product breadth:** under #690/#700 — #694 ball fidelity,
   #696 graphics stack, #695 broadcast presentation, #697 modes and content,
   #691 player models and stadiums.

## Dependency graph

```text
#919 Sprite Forge self-containment  [done]
  └─ #777 contracts  [done] + #922 canonical vocabulary  [done]
       ├─ #645 trajectory/corpus gates  [done] + #692 production motion  [done]
       │    └─ #829 Sprite Forge sidecar/fit pipeline  [automated done; human AC4 open]
       │         ├─ #778 Gaelic reference consumer  [PR #917 landed; owner review open]
       │         ├─ #920 Hurling consumer  [done] ── #702 Hurling action fidelity  [human review open]
       │         └─ #921 Aussie TS consumer  [done] ── #780 Aussie AME adoption  [partial]
       └─ #923 shared C/TS conformance  [done]
             └─ #924 scenario runner + #989 deterministic math + #827 windows matrix  [done]
                  └─ #1007 acceptance system  [schemas done; producers/reviews open]
                       └─ #698 full-match human/device acceptance
                            └─ #781 physics → #782 AI → presentation/product breadth
```

Some work proceeds in parallel once prerequisites are met: Hurling corpus work
(#702) and Aussie architecture/parity work (#780/#779) need not wait for
Gaelic's owner sign-off. Cross-sport completion is not declared until all
three consumers pass the shared conformance and acceptance gates.

## Human-gated items (never auto-closed)

| item | gate |
|---|---|
| #829 AC4 | baked carry-to-catch footage + independent visual review |
| #778 | owner visual acceptance + contact/locomotion review |
| #702 | continuous footage + human review of strike/solo/lift/hook |
| #698 | full-match human acceptance and continuous footage gates |
| #1007 families E/F partial | GPU/device evidence on named hardware; human authenticity sign-off |

Automated scores never silently close an issue (see
`shared/acceptance/README.md`).

## Global engineering guardrails

- Simulation remains the source of truth. Motion metadata may drive
  presentation and contact timing, never overwrite rules, possession or
  authoritative ball outcomes.
- Shared AME contracts and authored motion data are language-agnostic; sport
  rules and action policy remain sport-owned.
- Preserve provenance and hashes. Missing contacts, bones or sockets remain
  explicitly missing; never fabricate them.
- Keep the shipped asset/runtime fallback until the replacement path is
  validated end-to-end.
- Thresholds are never weakened solely to make a failing build green.
