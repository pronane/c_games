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
| Second-language query and selected pose | `test_python_parity.py`, `test_opaque_abi.py` | Python calls the C core and matches feature vectors and selected row/clip IDs. The core does not output skeletal poses; identical sampled-pose parity has not been demonstrated. |
| Cross-platform determinism | `.github/workflows/ame-cross-platform-parity.yml` | Compares the fixed C probe's Linux/Windows outputs at `1e-5`. This is not proof for all inputs, architectures, compilers or simulation traces. |
| No game-specific types in C core | `arena_motion.h`, `arena_motion.c` | Core interfaces use generic identifiers and C primitives; preserve this boundary. |

Further acceptance requires explicit per-symbol review, a client-owned
pose-sampling fixture (or an agreed narrowing of the pose criterion), and a
clear determinism scope with platform/architecture evidence. Do not change
simulation authority or treat renderer-side interpolation as authoritative.
