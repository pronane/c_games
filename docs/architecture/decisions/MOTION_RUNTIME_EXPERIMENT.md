# Motion runtime experiment (#405)

Status: **measurement checkpoint; no runtime selected**. The scope is portable motion query and matching only. No gameplay tick, rules, asset migration, production binding, or Arena FC change.

## Options

- C compiled natively and to WASM: one primitive implementation, but the browser must load a binary and marshal inputs/results across a versioned boundary. Measure bulk vs scalar calls before designing a production ABI.
- Existing C and TS implementations: no extra browser binary or memory boundary, but shared semantics must remain covered by conformance. The TS matcher has additional client policies; this experiment does not remove them.
- Rust with C ABI/WASM bindings: memory-safety and tooling benefits, offset by a new implementation and toolchain. No Rust build measured here; do not rank it numerically from these data.

## Workload and limits

Reproduce with `.github/workflows/motion-runtime-benchmark.yml`. It builds the same C harness natively and as WASM with Emscripten-generated Node glue, and runs it against the existing TypeScript query/database via Vitest. There are 1,024 synthetic rows and 2,048 deterministic queries with an exact known winner per query. Each native, WASM scalar, WASM batch and TS result must match the full expected ID sequence. This tests ABI/query plumbing with an unambiguous corpus, not numerical robustness near ties or animation quality. The benchmark-only static C database is not a production instance/memory-ownership design. A future ABI must define instance ownership and query/result buffer lifetimes.

Single local x86-64 run on gameplay base `4e227d5` with this experiment applied: native setup **0.298 ms**, native query batch **65.593 ms**, TS setup **12.649 ms**, TS query batch **728.320 ms**. Native reports process CPU time, TS uses elapsed time, and setup paths do different work (native insertion/finalization versus TS object construction, normalization and validation); treat these as observations, not a speedup claim. `npm run check` passed with the native benchmark enabled (247 passed, one unrelated optional native-probe test skipped). No local Emscripten toolchain was available.

CI publishes WASM raw/gzip bytes for the module and Node glue, initialization, setup, scalar and batch costs, and scalar result read time. Scalar-minus-batch is not a pure ABI tax: JS looping/collection and engine warmup can affect it. Gzip payload is not the production bundle delta. Before deciding, use repeated runs, compare a representative authored corpus and near ties, measure actual browser bundle/startup and mobile/PWA behavior, and rerun on ARM/browser targets. Do not enable fast-math; this probe disables FMA contraction but only asserts matching IDs. #548 remains the semantic reference; retain tolerance-based feature and fallback checks even if a single WASM build is adopted. No migration is approved.

## Retained reference: synthetic Node baseline v1

[CI run 46422559180](https://github.com/pronane/c_games/actions/runs/46422559180), tested merge SHA `c101e3cbb6d2ecd85c57ffa9dcf92489ac7af0e8`, Linux x86-64, Node 22.23.5. All 2,048 match IDs agreed across native C, TypeScript, and WASM scalar and batch calls.

| Measurement | Single-run observation |
|---|---:|
| Native setup / query batch (CPU) | 0.299 / 45.286 ms |
| TypeScript setup / query batch (elapsed) | 21.424 / 1,369.608 ms |
| WASM initialization / setup (elapsed) | 2.098 / 0.776 ms |
| WASM scalar / batched queries (elapsed) | 80.771 / 79.021 ms |
| WASM batch result read (elapsed) | 0.704 ms |
| WASM module raw / gzip | 7,283 / 4,442 bytes |
| Emscripten Node loader raw / gzip | 7,626 / 2,489 bytes |

Keep this as a named reference workload. Compare timing trends only on matched toolchains and runners, using repeated runs and a reported distribution. No timing threshold is inferred from this single run; exact match IDs remain the correctness gate. Preserve the synthetic baseline when adding the authored-corpus and browser benchmarks so their numbers are not mistaken for a regression against a different workload.

## Authored locomotion reference v1 (native C and TS)

The separate authored probe reads the shipped `afl_motion_features.json` without changing assets. The TS adapter selects the 118 possessed locomotion rows, strips no feature dimensions, and supplies baked scales and weights to the test-only native harness. This intentionally compares the shared search subset: no style, incumbent, temporal penalty, or client action semantics cross the boundary. Queries are the 118 baked row vectors and 118 Float32 midpoints to nearest distinct neighbors. Both winners must be within `1e-6 * max(1, bestCost)` of the independent weighted minimum; a unique winner outside that tie band must have the same row index. The exact-ID gate in the synthetic benchmark is unchanged.

Local Linux x86-64 on base `0811be6`: corpus SHA-256 `7467179c55e515bb0af025e55b5b3d6e04d55a9a9086c868eed09f3941ae7c3c`, 236 queries passed (118 near ties, zero divergent equivalent winners). One observation: C query CPU time 0.871 ms; TS elapsed 18.115 ms. No timing gate and no comparison to the synthetic workload. Reproduce with the `Verify authored corpus near-tie conformance` workflow step. Authored WASM and production browser startup/bundle measurements remain follow-up work; no runtime is selected.

The follow-up WASM lane runs the same authored vectors, scales and weights through a benchmark-only 24-float staging buffer. Each measured query includes the JS-to-WASM copy and call; native CPU time and TS elapsed time remain separately labeled. The same cost and unique-winner gates apply to all three paths; equivalent tie differences are counted per runtime. This does not change the original reference values or impose a timing gate. Browser startup and production bundle work remains separate.

## Browser measurement slice (#572)

The authored Node run [46433851417](https://github.com/pronane/c_games/actions/runs/46433851417) passed all 236 queries, including 118 near ties and zero equivalent winner differences. Native query CPU time was 0.336 ms, TS elapsed 16.801 ms, and WASM elapsed including the input copy 1.715 ms (3,462-byte Node-experiment WASM binary). Keep this reference separate.

The `Motion browser benchmark` workflow builds two **isolated production-mode benchmark pages**, not game releases. It runs both in five fresh, cache-disabled Chromium sessions per variant, alternating order. Each page checks the same authored matches against the cost tolerance and measures 20 repeated batches after one initial batch. Startup is navigation-relative time to a ready matcher, including workload preparation; `initMs` separately covers matcher setup (plus loader/WASM fetch and instantiation for WASM). The report records raw and per-file gzip JS/loader/WASM totals and delta, excluding identical corpus data and HTML. This is the benchmark delivery delta, not the size delta of a hypothetical gameplay integration. No timing gates, mobile runs, PWA offline coverage, or production runtime decision are implied. Local production-mode page builds and normal Aussie verification passed; desktop Chromium execution requires configured CI.

### Retained reference: authored Chromium benchmark v1

[CI run 46471290639](https://github.com/pronane/c_games/actions/runs/46471290639), Chromium 130.0.6723.191: five complete fresh-session trial pairs passed the authored cost and unique-winner checks (118 rows, 236 queries per batch). This is a desktop Linux CI reference, not a threshold or a device target.

| Measurement | TypeScript | WASM |
|---|---:|---:|
| Median startup across five sessions | 63.2 ms | 70.9 ms |
| Startup range | 60.9–806.9 ms | 68.0–73.5 ms |
| Median matcher initialization across sessions | 1.1 ms | 8.6 ms |
| Per-session median batch time | 1.6 ms | 0.8 ms |
| Range of per-session p95 batch times | 1.8–2.7 ms | 0.9–1.1 ms |
| Benchmark code payload, raw / gzip | 8,632 / 3,483 bytes | 13,858 / 5,272 bytes |

The payload delta was **+5,226 raw / +1,789 gzipped bytes** (benchmark modules and loader, not a game release). The 806.9 ms startup was the first TS trial, which was also the first navigation in the Electron process; retain it and do not infer a runtime-specific cold-start regression from it. Preserve all three reference workloads separately.

**Recommendation:** retain the existing TypeScript client path for now. The isolated WASM matcher merits further evaluation, but its lower batch time does not establish meaningful game-loop benefit. Any adoption proposal needs a production integration footprint, repeated representative workload timings, ARM/mobile startup and offline/PWA verification; this benchmark did not exercise those. Do not migrate gameplay or Arena FC.
