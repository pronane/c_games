# How to bind the Arena Motion Engine from language X (#779)

The AME core (`arena_motion.c`) is pure C99 with a flat, string-free ABI
(#777). Any language that can call C functions and lay out fixed structs
can drive it. This guide is the ownership and lifetime contract; the
Python ctypes binding (`bindings/python/arena_motion.py`) is the reference
implementation and `examples/ame_quickstart.py` is the minimal runnable
example (load a database, build a query, select a pose entry, read contact
timing).

## ABI surface

Build `arena_motion.c` into a shared library (see `build_library()` in the
Python binding for the Linux flags). Bind exactly these functions:

| function | purpose |
|---|---|
| `am_init`, `am_add`, `am_finalize` | database lifetime |
| `am_database_stats` | row count + ABI/schema versions |
| `am_query_init` | reset a query struct |
| `am_search` | nearest entry pose |
| `am_search_contact_deadline` | event-synced entry pose + rate (#692) |
| `am_build_features` | 24-dim feature vector from a simulated state |
| `am_action_time` | release/action timing from contact match values |
| `am_smooth` | inertial smoothing helper |

Structs: `AMRow` (24-dim feature + clip/category/ball/action/time), `AMQuery`
(feature + filter fields), `AMStats`, `AMContactMatch {row, entry_s,
contact_s, rate}`. The concrete layouts are part of the contract: bind only
a library built from the **matching header** and check
`api_version == 2 && schema_version == 1` right after the first
`am_database_stats` call (see `Database.__init__`).

## Ownership and lifetime rules

1. **The caller owns all memory.** The engine allocates nothing. The
   database is a caller-owned struct (`AMDatabase`): `am_init` on it, then
   `am_add` copies row values in, then `am_finalize` prepares it for
   searches. The binding language owns that struct's buffer and must keep
   it alive for every later call.
2. **One-way copies at the boundary.** Features are `float[24]` copied in;
   results (`AMStats`, `AMContactMatch`, search index) are copied out into
   caller memory. Nothing points from C back into the binding language.
3. **Queries are caller-owned and ephemeral.** `am_query_init` resets a
   query struct before filling it; queries are not retained by the engine.
4. **No strings, no callbacks, no global state.** The ABI crosses only
   numbers and fixed structs, which is what keeps it bindable everywhere.
5. **Sentinel semantics.** A `time_to_contact` of 1.5 means "declared
   missing": such rows are never deadline-viable and a clean miss from
   `am_search_contact_deadline` returns `row == -1` with zeroed fields —
   fall back to `am_search` and keep the simulation-authoritative release.
   Invalid input returns 0 without touching the out-parameter.

## Adding a binding (checklist)

1. Build the core as a library with your toolchain.
2. Map the structs and functions above (layout-compatible, not serialized).
3. Check the ABI/schema versions after the first stats call.
4. Port `examples/ame_quickstart.py` — the four steps must run.
5. Run the parity vectors from your binding: the same
   `contracts/parity_vectors.json` that `tests/test_python_parity.py` and
   the C probes use must match at epsilon 1e-5. Do not re-derive expected
   values; consume the shared fixtures.

## Parity evidence

`python3 shared/arena_motion/tests/test_python_parity.py` runs the shared
fixtures through the ctypes binding and compares against the C probe
(`tests/contract_probe.c`); CI runs it on the same platforms as the C core
(`ame-opaque-abi.yml`, `sports-baseline-traces.yml`). A new binding is
accepted the same way: same fixtures, same epsilon.
