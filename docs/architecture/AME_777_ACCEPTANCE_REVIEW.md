# AME contract #777: acceptance review

This is a scoped assessment of the existing code and tests, not a claim that
#777 is complete. Keep the issue open until the unresolved requirements have
evidence or the owner explicitly revises their scope.

| Criterion | Evidence | Status / limit |
|---|---|---|
| C public symbols, ownership and thread safety | `shared/arena_motion/arena_motion.h`; `arena_motion_abi.h`; `tests/arena_motion_abi_tests.c` | Opaque database ABI status, output, copy and lifetime rules are documented and exercised. The concrete core has general ownership/threading guidance, but some declarations still need a detailed per-function audit. |
| 24-dimensional feature layout, space and distance | `contracts/parity_vectors.json`, `arena_motion.c`, `docs/architecture/CROSS_LANGUAGE_MOTION_CONTRACT.md` | Layout and sample outputs are pinned; audit exact construction and distance formula for full machine-readable coverage. |
| Manifest and binary cache versions | `MANIFEST_SCHEMA.md`, `manifest.py`, Gaelic `motion_cache.h`, `motion_cache_tests.c` | Manifest and Gaelic-derived v5 cache are versioned and tested. The Gaelic cache is client-owned; this is not evidence of a universal portable cache across games. |
| C parity vectors and CI | `contract_probe.c`, `test_parity_vectors.py`, sports baseline workflow | Fixed native probe cases are checked against recorded expectations. |
| Second-language query and selected pose | `test_python_parity.py`, `test_opaque_abi.py`, `Gaelic_Football_3d/tests/ame_pose_parity_tests.py` | Python and C select the same fixed Gaelic entry; the client's raylib 5.5 sampler and an independent Python GLB evaluation compare all joint transforms for one selected baked-frame sample. The core does not sample poses; other clips, arbitrary times, raylib versions and platforms remain unproven. |
| Cross-platform determinism | `.github/workflows/ame-cross-platform-parity.yml` | Compares the fixed C probe's Linux/Windows outputs at `1e-5`. This is not proof for all inputs, architectures, compilers or simulation traces. |
| No game-specific types in C core | `arena_motion.h`, `arena_motion.c` | Core interfaces use generic identifiers and C primitives; preserve this boundary. |

Further acceptance requires explicit per-symbol review, a decision on whether
the single client-owned pose fixture satisfies the issue's intended scope, and
a clear determinism scope with platform/architecture evidence. The stateful
inertial helpers have important limits documented in `arena_motion.h`: success
is not a universal finiteness guarantee, and some failures can mutate state.
A stronger fail-closed guarantee would require a separately reviewed behavioral
change, not merely a documentation claim. Do not change simulation authority or
treat renderer-side interpolation as authoritative.
