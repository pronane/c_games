# Synchronized Pose & Client-Event Trace Format (`am-sync-trace-v1`)

Versioned trace contract for opt-in real-input capture harnesses across Arena Motion clients.

## Design Boundaries

- **Authoritative client events (`client_events`)** and **render-only pose/prop observations (`render_samples`)** are stored in separate top-level arrays and must never share or cross-contaminate fields.
- **Sport rules, ball physics, possession, legality, and action meanings** remain strictly client-owned. `shared/arena_motion` validates trace alignment, sample continuity, and relative timing against client-supplied `expectations` only.
- **Default vs. fallback modes** (`"default"` vs `"fallback"` / `"legacy"`) always emit separate traces and retain separate validation reports.
- **Coordinate frames and position roles are explicit.** `actor_pos`, `prop_pos`, and every joint must use the same declared frame, in metres, y-up. `coordinate_spaces` records that shared frame plus its origin and three required roles. `actor_pos_role` is `simulation_root_transformed` or `rendered_root`; `prop_pos_role` is `rendered_prop`, `carried_presentation`, `loose_simulation_transformed`, or `mixed_carried_presentation_and_loose_simulation`; `joints_role` is `rendered_joints`, `rendered_bone_proxy`, or `not_captured`. Missing/unknown roles invalidate a present declaration. A single root stream is not a rendered-versus-simulation comparison. A wholly absent legacy declaration remains structurally inspectable but ineligible; the validator never guesses that raw simulation, transformed simulation, centered render-world, and engine-world positions have identical semantics.
- Empty `joints` is valid root/prop-only evidence. It is not joint/contact coverage and cannot satisfy a joint contact gate. `contact_geometry_eligible` additionally requires a uniform `rendered_prop` stream and rendered joint/bone-proxy roles; mixed carried/loose props and uncaptured joints are ineligible even when all frame labels match. Raw contact-window arithmetic remains available for diagnosis and is labelled with `contact_geometry_ineligible_reasons`; a same-frame diagnostic threshold violation remains a distinct observed failure rather than being hidden as missing data. Coordinate/role eligibility alone does not prove visual contact or satisfy #1007 acceptance; calibrated semantics and independent review remain necessary.

## Top-Level Fields

```json
{
  "schema_version": "am-sync-trace-v1",
  "client": "gaelic_football",
  "scenario": "moving_bounce",
  "mode": "default",
  "sim_hz": 30,
  "render_hz": 30,
  "coordinate_spaces": {
    "actor_pos": "render_world",
    "prop_pos": "render_world",
    "joints": "render_world",
    "units": "m",
    "origin": "pitch_center",
    "up_axis": "y",
    "actor_pos_role": "rendered_root",
    "prop_pos_role": "rendered_prop",
    "joints_role": "rendered_joints"
  },
  "expectations": {
    "max_tick_gap": 1,
    "max_time_skew_s": 0.002,
    "require_unique_sample_ids": true,
    "require_unique_sim_ticks": true,
    "min_pose_drawn_ratio": 1.0,
    "required_events": [
      {"event_type": "action_start", "action": "bounce", "min_count": 1, "max_count": 1}
    ],
    "contact_windows": [
      {
        "event_type": "contact",
        "action": "bounce",
        "joint": "right_wrist",
        "min_offset_s": -0.05,
        "max_offset_s": 0.05,
        "max_dist_m": 0.35,
        "require_sample_in_window": true
      }
    ]
  },
  "client_events": [
    {
      "event_id": 0,
      "sim_tick": 76,
      "sim_time": 2.533333,
      "event_type": "action_start",
      "action": "bounce",
      "actor": {"team": 0, "player": 9},
      "meta": {"holder_team": 0, "holder_player": 9, "in_flight": 0}
    }
  ],
  "render_samples": [
    {
      "sample_id": 0,
      "sim_tick": 1,
      "sim_time": 0.033333,
      "pose_drawn": true,
      "clip": 14,
      "clip_time": 0.033333,
      "actor_pos": [70.0, 0.0, 42.0],
      "prop_pos": [70.21, 1.05, 42.02],
      "joints": {
        "left_wrist": [70.18, 1.02, 42.15],
        "right_wrist": [70.20, 1.04, 41.95]
      }
    }
  ]
}
```
