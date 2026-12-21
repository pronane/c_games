# Aussie adapter to shared synchronized traces (#636)

This slice reuses `shared/arena_motion/TRACE_SCHEMA.md` (`am-sync-trace-v1`)
and the shared Python validator. It does not introduce a separate schema.

Manual match captures now include actual rendered actor-root and ball-mesh world
positions and root visibility. The offline exporter reads a complete recording
(60Hz simulation, one sample each two ticks), checks capture alignment and
unchanged cumulative authoritative event history, and writes separate event and
render sample arrays. Event types remain client-owned: action is the raw event
type, not an invented animation/contact classification. Repeated identical events
are retained by cumulative-history index; dropped/truncated history fails.

```
node tools/export_sync_trace.mjs build/pressure build/pressure/sync-trace-default.json
python3 ../shared/arena_motion/trace_validator.py build/pressure/sync-trace-default.json
```

The pressure workflow exports/validates the default trace and archives it with
the existing artifact. Legacy captures lacking `tracePose` are rejected by the
exporter; missing observations are not synthesized from simulation coordinates.
The exporter declares `three_world` metres/y-up for root, prop and the joint
frame, with `rendered_root`/`rendered_prop`/`not_captured` position roles.
Since `joints` is empty and its role is `not_captured`, the validator reports
`geometry.contact_geometry_eligible=false`; declared root/prop coordinates do
not qualify as joint/contact acceptance.

## Explicit limitations

- `pose_drawn` observes the selected root's visibility after render. It is NOT
  proof of unoccluded visible pixels or contact. No bone/joint observations are
  sampled yet (`joints` is empty); no clip time or contact expectations fabricated.
- No contact-timing acceptance, foot-slide sign-off, or human visual review.
- Only default mode is exported. No fallback trace/report claim, and existing
  production fallbacks are unchanged. Default/fallback comparison remains open.
- Input is still the existing scripted fixture. This is not proof of real-input
  capture or completion of #636. Shared runner integration remains follow-up.
- Current cumulative events are capped by the client at128; exporter explicitly
  rejects a truncated history instead of silently losing events.
- Python3 is needed for the cross-client validator test, as in CI.

The adapter-only PR changes Aussie source/tools/tests/workflow, not shared core
or Arena FC. Unit tests invoke the actual shared validator on a synthetic adapter
fixture; exact-head browser traces must still be produced and reviewed.

## Archived report

The workflow invokes `tools/validate_sync_trace.py`, an Aussie-only wrapper of
`validate_trace` from the unchanged shared validator. It archives
`sync-trace-default-report.json` next to the trace, including valid/errors/metrics,
exact CI SHA/run/job and explicit limitations. A bounded job annotation exposes
metrics when artifact download is unavailable. Invalid input still exits nonzero;
tests verify both valid evidence and an overwritten failure report.

Initial d58f2364 CI pressure jobs passed for six scenarios including both menu
histories. Direct artifact retrieval in this environment failed at the GitHub
blob redirect (EOF); no claim of locally inspected browser traces is made.
Follow-up reports/annotations allow proactive inspection without that download.
