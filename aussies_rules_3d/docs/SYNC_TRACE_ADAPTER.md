# Aussie adapter to shared synchronized traces (#636)

This slice reuses `shared/arena_motion/TRACE_SCHEMA.md` (`am-sync-trace-v1`)
and the unmodified shared Python validator. It does not introduce a shared schema.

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
