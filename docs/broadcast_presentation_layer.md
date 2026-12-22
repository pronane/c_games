# Broadcast presentation layer (#695) — slice notes

Living implementation notes for #695 (broadcast presentation layer: director cuts,
instant replay, lower-thirds, set-piece and score presentation). Slices land
incrementally; this note records what exists, what each slice added, and what is
deliberately deferred. Human visual acceptance remains outstanding for the whole
issue — nothing here is signed off from tooling.

## What already existed on `main` (verified in code)

- **Aussie human play:** `broadcastDirector` converts drained sim `MatchEvent`s
  into overlay data — lower-thirds, quarter summaries, view recommendations —
  applied via `Hud.setBroadcastOverlay` in `stepMatch`. `replayDirector` keeps an
  instant-replay ring buffer of sim frames with slow-mo (0.50x) playback, named
  cuts and skip. Player identification exists (`Hud.setPlayer`).
- **C human play:** frontend director camera + commentary/lower-third text in
  `main.c` (human mode only).
- **Spectator (AI-vs-AI demo) modes** from #1031–#1033: smooth context camera,
  compact scorebug, fixed tactical map, one deduped context line. The broadcast
  overlay was explicitly nulled every frame and hidden by the spectator CSS.

## Slice 1: spectator score lower-thirds from shared event data

Goal: spectator presentations should use the same event-driven overlay data as
human broadcast, starting with score events — without reintroducing the defects
fixed by #1031–#1033 (macro close-ups, hard-cut jumps, commentary spam).

- **Aussie:** pure `stepSpectatorCard` in `src/render/spectatorContext.ts` turns
  goal/behind `MatchEvent`s into the exact `setBroadcastOverlay` lower-third
  shape (badge GOAL/BEHIND, team-name title, `scoreString` subtitle, scorebar
  accent colours #7fd0ff/#ffb3b3, 4.0 s/3.0 s TTL, replace-on-new-score).
  Both spectator paths feed it per tick next to the context line: the live
  demo (`stepSpectator`) and the recording bridge (`syncPresentation`).
  `#hud.spectator` no longer hides `#lowerThird`; replay banner and quarter
  summary stay hidden. While a card is up, the context line is suppressed
  except phase labels, so "Goal — NORTH" never duplicates the card.
- **Gaelic/Hurling:** pure `tcs_card_on_scores` in `src/tactical_camera.h`
  detects goal/point changes between score snapshots (goal priority, subtitle
  `Name G-P (total)`, 4.5 s TTL). `updateSpectatorCamera` drives it from sim
  score fields; `drawSpectatorHUD` draws the card with the scoring team's
  county-colour bar in place of the context line.
- Presentation only: no sim/rules/AI/tick changes, no new DOM in AFL (existing
  overlay elements), locked presentation specs pass untouched.

## Deliberate decisions

- **No hard director cuts in spectator mode.** Requirement 1's cuts remain a
  human-director feature; spectator framing stays smooth and event-driven
  (the #1031/#1032 defect reports were precisely about jumps/cuts).
- **No spectator instant replay yet.** Human `replayDirector` already satisfies
  requirement 2 for live play. A spectator replay needs a snapshot/render
  design that cannot perturb the deterministic recording hashes — separate slice.
- **Quarter summary not yet in spectator.** The data shape exists human-side;
  wiring it to quarter-break phases is a small follow-up slice.

## Deferred / remaining #695 scope

- Spectator instant replay (req. 2 for demo/recording paths).
- `quarterSummary` + half/full-time ceremony sequences in spectator (req. 5;
  phase labels exist today).
- Player-identification lower-thirds in spectator (req. 3 remainder).
- Performance measurement on real GPU hardware (software-renderer evidence only).

## Evidence for slice 1

- C: `test_score_card` in both `tactical_map_camera_tests` suites (detection,
  priority, subtitle, expiry, replacement).
- AFL: 3 tests in `tests/spectatorCameraMap.spec.ts` (goal/behind cards,
  routine-event silence, TTL/replacement).
- Regression: full `make test` (both C games) and full Aussie vitest suite
  green on `main` @ `5d92abd5` before this slice (see checklist §4).
