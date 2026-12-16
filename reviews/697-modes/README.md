# #697 Modes & content depth — audit (2026-12-15)

## Parent / issue
#690 AAA parity, #697 fictional-league path (Gaelic + Aussie). Related #598/#603 (season foundations), #713 (Aussie season/career/creation suite).

## Requirements (issue #697)

1. Season / ladder / premiership points framework
2. Tournament structures (knock-out, group, championship)
3. Career mode skeleton (player/manager path)
4. Creation suite: clubs, kits, players, competitions
5. Persistent save/load with versioned schema
6. Both games share mode layer where sensible; sport-specific presentation separate

AC: playable multi-match season/tournament w/ ladder; creation suite produces usable clubs/kits in matches; save/load round-trip; docs; human play-through; language-agnostic.

## What already ships

| piece | where | notes |
|---|---|---|
| **Gaelic season** — National League Div1 (6 rounds, 4 counties, League Final) + Championship (Prov Semi→Final, 4 rounds, 2 ties/round) + career stats | `shared/gaa/gaa_season.{h,c}` 661 LOC, `GaaSeasonState` | 4 fictional counties: North Coast / River County / Red Valley / Highland; `GAA_TEAM_COUNT=4`, `GAA_SEASON_LEAGUE_ROUNDS=6`, `GAA_CHAMP_ROUNDS=4`; ladder sorted by points→score_diff; scorers table (60 entries); `gaa_season_{init,reset,record_match,sim_round,league_table,top_scorers}` |
| **Gaelic persistence** — versioned text `gaa_season_v1=1` | `gaa_season.c:494 save_text/load_text` | all fields including `match_settings` (#825); 16 KB buffer; file helpers `save_file/load_file`; tolerant loader clamps enums, ignores unknown keys |
| **Aussie season** — Premiership round-robin + Top-4 finals + Grand Final, knock-out cup, career form/morale/premierships, fictional club creator | `aussies_rules_3d/src/modes/season.ts` 460 LOC `SEASON_SAVE_VERSION=1` | 8 default fictional clubs (Port Phillip Seagulls … Bayside Breakers), `createFictionalClub({...})` + `GuernseyPattern` (hstripes/vstripes/sash…), `addCustomClubToSeason`, `createSeason({mode,clubs,userClubId})`; JSON `localStorage` `aussie_rules_season_v1` |
| **Kits** — per-county tinting of `kit_home.png` | `Gaelic_Football_3d/src/main.c:applyCountyKit` `CountyColors {primary,trim}` | blue→primary, buff→trim luminance-mapped; `rebuildTeamKits()` on `homeCounty/awayCounty` |
| **PR #713** | `f44c36db` — wired `#screen-season` + `season.ts` + `seasonMode.spec.ts` + CI |

## Gap for #697 — creation suite in Gaelic

Aussie satisfies AC 1–3 + 4 (clubs/kits appear in matches via `addCustomClubToSeason` → `clubs` array → fixtures → ladder). Gaelic satisfies 1–3 + 5, but **creation suite is stubbed**: `GAA_TEAM_COUNT` is fixed, `gaa_team_name()` returns hard-coded 4 names, `COUNTY_COLORS` is a static array, no `createFictionalCounty` / `addCustomCountyToSeason` API, no UI, and `save_text` has no `custom_county` key — a custom kit cannot round-trip.

The shared-layer goal (req 6) is already met for season logic (C for Gaelic/Hurling, TS for Aussie both versioned text/JSON, no engine types, documented in `KERNEL_INVENTORY.md`). What remains is a **symmetric creation suite in Gaelic** so both games meet AC 2, and a **schema doc** so the formats are consumable from any language.

## This slice (branch `arena/137e2d3e-c-games`)

1. **Gaelic creation suite core** — pure C99, no rendering, no save-format break:
   * `GaaCustomCounty` struct (`id/name/shortName/primary/secondary/rating/custom`) in `gaa_season.h`
   * `gaa_season_create_fictional_county(spec)` sanitiser (hex colors, rating clamps, id/name defaults) — mirrors `createFictionalClub` sanitisation
   * `gaa_season_add_custom_county_to_season(state, county, slot)` — replaces a slot, re-inits league table, preserves `active_mode/rng/match_settings`
   * `save_text` emits `custom_county_{0..3}=...` when `custom==true`; `load_text` parses it back; old saves without the key load as before (defaults)
2. **Validation** — deterministic `tests/gaa_creation_suite_tests.c` (rating clamp, hex sanitise, add→save→load round-trip, old-save compat, `custom` flag survives `sim_round`)
3. **Documentation** — schema + extension-point section in `shared/gaa/SEASON_SCHEMA.md` (versioned keys, per-line grammar, language-agnostic consumption notes)

No UI in this slice (next slice wires `ST_SEASON` → create-county form → `COUNTY_COLORS` override + `seasonSaveNow`). No new asset, no rules change — kit tinting already consumes `CountyColors`.

## Verification

```
make -C Gaelic_Football_3d test                          # includes gaa_season + new creation tests
npm --prefix aussies_rules_3d exec -- vitest run tests/seasonMode.spec.ts
python3 shared/gaa/tests/test_gaa_season_roundtrip.py   # cross-format corpus if present
```

Deterministic, pure C, versioned `gaa_season_v1=1` unchanged — old saves load, new saves with `custom_county_*` load on old code as ignored keys.

## What remains for human acceptance

* UI form in Gaelic season hub + kit preview (next PR)
* Continuous multi-match play-through video (League 6 rounds + Final + Championship) on fixed seed
* Final docs polish + `SEASON_SAVE_VERSION` bump note if schema adds required keys
