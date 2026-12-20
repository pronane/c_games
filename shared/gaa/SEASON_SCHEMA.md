# GAA season & creation-suite schema (shared/gaa/gaa_season.h)

**Version:** `gaa_season_v1=1` (bumped when a required key is added; old saves remain loadable).
**Language:** pure C99 text, no JSON, no engine types — consumable from C, Python, TS, GDScript via line-split.
**Encoding:** UTF-8, LF, `key=value` per line, blank lines ignored.

## File layout

```
gaa_season_v1=1
sport=0|1
user_county=0..3
active_mode=0|1
rng=uint32
match_settings=version,seed,difficulty,assists,minutes,wind,strictness,camera,hookBlock
league_round=0..7
league_champion=-1..3
champ_round=0..4
champ_eliminated=0|1
prov_champion=-1..3
champ_champion=-1..3
career=matches,wins,draws,losses,goals,points,twoPointers,leagueTitles,provTitles,allIrelandTitles
league_0=county,played,won,drawn,lost,gf,pf,tpf,ga,pa,diff,pts
… league_3
league_final=home,away,hg,hp,ag,ap,winner,played
champ_0_0=home,away,hg,hp,ag,ap,winner,played
… champ_3_0 (4 rounds × 2 ties; final round has 1 tie)
custom_0=id|name|short|primary|secondary|rating|custom   # optional, only when custom==1 (#697)
… custom_3
scorer_N=county,jersey,goals,points,twoPointers,matches   # sparse, only non-zero
```

## Keys

| key | type | notes |
|---|---|---|
| `gaa_season_v1` | `1` | must be first line; loader rejects without it |
| `sport` | `0=Hurling,1=GaelicFb` | |
| `user_county` | `0..3` | clamped on load |
| `active_mode` | `0=League,1=Championship` | |
| `rng` | `uint32` | LCG state, deterministic sim |
| `match_settings` | 9 ints | `GaaMatchSettings` versioned struct |
| `league_round` | `0..7` | `6=Final pending,7=Complete` |
| `league_champion` | `-1..3` | `-1 until decided` |
| `champ_round` | `0..4` | `4=Complete` |
| `custom_N` | pipe-delimited | `id` alnum+`_`, `name`/`short` sanitized, `primary`/`secondary` `#RRGGBB` fallback `#0b2545`/`#ffd23f`, `rating` 0.55..0.95, `custom` 1 |
| `scorer_N` | 6 ints | `N=county*15+jersey`, sparse |

## Creation suite (#697)

Fictional county spec (mirrors Aussie `createFictionalClub`):

```c
GaaCustomCounty c = gaa_season_create_fictional_county("New Town", "#112233", "#445566", "NT", 0.77f);
gaa_season_add_custom_county(&state, &c, 1); // replaces slot 1, user becomes that county if desired
```

* `id` derived from `name` (lower alnum+`_`), `short_name` first 3 alnum upper (fallback `CUS`), colors sanitized to `#RRGGBB`, rating clamped.
* Stored in `GaaSeasonState.custom_counties[4]`; `gaa_season_team_name(state, idx)` returns custom name when `custom==1` else hard-coded (`North Coast`…).
* `save_text` emits `custom_N` only when `custom==1`; `load_text` parses it, old saves without the key load with defaults (back-compat).
* No rule change — `GAA_TEAM_COUNT=4` fixed, `custom` only overrides presentation name/colors.

## Extension points

* Bump `gaa_season_v1=2` if a required key is added; loaders must reject old version or migrate.
* Optional keys (like `custom_N`, `scorer_N`) can be added without bump — loader ignores unknown lines.
* For new sport: reuse `GaaSeasonState` with `sport` discriminant, or add `gaa_season_v1` cousin with sport-specific prefix.

## Consumption

* **C:** `gaa_season_load_file(path)` / `gaa_season_save_file(path)`; pure `stdio` + `string.h`.
* **Python/TS/GDScript:** split on `\n`, `key=value`, split value on `,` or `|` per key grammar above; no JSON parser needed.
* **Determinism:** save → load → save is idempotent; `rng` preserves deterministic AI sim.
