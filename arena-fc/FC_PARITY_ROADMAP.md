# Arena FC — FC 25 parity roadmap (working tracker)

This is the **single working list**. It replaces the order (not the content) of
`GAP_ANALYSIS_AND_ROADMAP.md`, `ROADMAP_GRAPHICS_GAMEPLAY.md` and `GAP_ROADMAP_10_PHASES.md`.
Each item ships as its own PR; tick it here in the same PR.

Order rule: **simulation correctness → ball and player physics → controls → AI shape →
animation/visuals → modes**. Animation work comes after the football is right, because
no animation can make a scramble for a dead ball look like FC 25.

Measured with the headless soak harness (`Tools/soak`, 30 seeded matches per size).
Real-football targets used as gates are in §0.

Legend: ✅ done · 🔧 in progress · ⬜ to do

---

## 0. Football-realism gate (CI)
| Metric (11-a-side, per match) | Before | Target band |
|---|---|---|
| Pass reaches a team-mate | 53% | 75–90% |
| Shots (both teams) | 1.9 | 15–30 |
| Shots on target counted | 0 | 30–45% of shots |
| Throw-ins | 0 | 25–50 |
| Corners | 0 | 6–14 |
| Goal kicks | 0.6 | 10–20 |
| Offsides | 0 | 1–6 |
| Tackles won | ~120 | 25–60 |

- ✅ 0.3 (PR #7) `--ai-vs-ai`, `--size N`, `--seed N` for autoplay: full 11-a-side computer-vs-computer matches in the real app.
- ✅ 0.2 `--autoplay` QA flag (PR #3): plays a whole match / shootout / training session unattended in the real Godot app (headless, `--fixed-fps 60`), logs every 5 game-minutes and a full-time summary, then quits. A 90-minute match takes ~25 s. Verified: full match, shootout (decided early, 5 v 4 kicks), Training, Practice Arena — no script errors.
- ✅ 0.1 (PR #16) Add the soak harness to `Tests/` and fail CI when a metric leaves its band (bands widen until the AI items below land). MatchCoreTests now runs a realism gate: 4 full AI matches; shots 4–35, goals 0.5–6, passes 80–700, tackles 20–130, fouls 1–30, cards ≤ 8 per match.

## 1. Simulation correctness (PR #1)
- ✅ 1.1 Ground-ball friction ~5× too high (full-power pass rolled 12 m). Now: 15 m/s rolls ~30 m.
- ✅ 1.2 Pass weight computed from distance (ground passes arrive at the receiver with pace; lofted/chipped carry ~80% in the air).
- ✅ 1.3 Pass/shot wind-up could be tackled ~1 in 4 times before the ball left the foot.
- ✅ 1.4 Shots on target never counted (keeper saves derived from it were wrong).
- ✅ 1.5 xG formula clamped almost every shot to 0.01 → logistic model on distance + visible goal angle.
- ✅ 1.6 AI substitution replaced a player with himself; now uses the real bench, never on a human side.
- ✅ 1.7 Defensive header clearance aimed at the defender's own goal.
- ✅ 1.8 Skill-move cooldown never counted down (one skill per player per match).
- ✅ 1.9 Stale motion-database test fixture crashed `MatchCoreTests`.

## 2. Modes (PR #1)
- ✅ 2.1 Penalty shootout restarted into open play after kick 1 → proper shootout (only taker + keeper move, no clock, best-of-5 + sudden death, early finish, kick tally on screen).
- ✅ 2.2 Training was a normal match with fouls off → Training ground with drills (Attack / Defend) and a coach that teaches every move with pad + keyboard prompts and auto-detects completion.
- ✅ 2.3 Starting Training / Practice Arena switched fouls + offside off for every later match.
- ✅ 2.4 (#208) Skill Games are real scored challenges, not a plain match: Shooting, Passing, Dribbling, Crossing (60 s each) and Free Kicks (six over a wall), run by the match engine on the training ground; picker with best scores, HUD timer/points, result screen with new-best, bests saved. `--skill <game>` boots straight in for QA.
- ✅ 2.5 (PR #12) You control your keeper (dive left/right/stay) on the computer's penalties. The computer now takes a ~1.5 s run-up; the stick held at the strike picks the dive (centre = stay big). Also fixed: the keeper was walked round the 10-yard circle (off-centre) and rushed the penalty taker; and in a shootout the human taker could walk off the spot, which gave a free kick and turned the shootout into open play.

## 3. Ball physics & goal detection
- ✅ 3.1 Running the ball into the net while dribbling is not a goal (goal check only runs on a free ball).
- ✅ 3.2 (PR #6; #207 crosses into an area on a real arc arriving at head height, wingers go down the line, forwards attack near post / far post / penalty spot; #209 corners on the same arc) Lofted ground passes / clearances / crosses: real arcs, bounce and roll on landing; chips over the keeper.
- ✅ 3.3 (PR #15, #17) Curl: spin from the shot/pass type and stick, visible Magnus curve (finesse = inside foot curl, outside-foot trivela). Finesse starts outside the post and bends in; trivela (finesse + sprint) starts inside and swerves out; through balls and long passes with a defender in the lane are bent round him (pass spin used to be a random sign). Pass completion unchanged (67%).
- ✅ 3.4 (PR #18) Shot power: hold-to-charge bar + timed-finish second press; height from power and body shape; low driven vs dipping vs chipped finishes. Shots are now struck at a height at the goal line (by shot type), and the things that go wrong lift or scatter them: over-hitting (charge >.85, worse from range), bad timing, sprinting through it, weak foot. A perfectly timed shot from 16 m used to clear the bar every time; now 0/20. Full power from 24 m still goes over about half the time. Shots on target in AI matches went up to a realistic 35–45%.
- ✅ 3.5 (PR #7, #3; #207 keepers leave wide shots, shots hurried by pressure (on target ~31%), deflections, clearances; #209 challenges by the touchline go out for throws, defenders clear more readily. Per AI match: ~10-12 restarts, goal kicks ~7, throw-ins ~3, corners ~2 - in proportion to the ~105 passes of a compressed match (real: ~4.4 throw-ins per 100 passes). CI gate ≥10 restarts) Ball out of play really happens (throw-ins, corners, goal kicks at real rates).

## 4. First touch, aerial control and heading
- ✅ 4.1 (PR #6: foot <0.45 m, thigh/knee <0.95 m, chest <1.55 m, head above; quality from skill + pressure) Controlling a high ball: chest, thigh/knee, instep cushion — chosen by ball height and speed; quality from skill + pressure; heavy touches pop the ball away.
- ✅ 4.2 (PR #6: stick at reception knocks it that way, sprint knocks it further) Player-directed first touch: stick direction at the moment of the touch takes the ball that way; LT = soft touch-and-stop, RT = knock-on.
- ✅ 4.3 (PR #6; #209: crosses arrive at head height so headers happen ~2.5 → ~10 a match; corner zones filled by the best headers of the ball) Headers: attacking (aim with stick, `X` = header on goal, `A` = header pass), defensive clearances, jump timing, aerial duels decided by heading + jumping + strength.
- ✅ 4.4 (PR #6: first-time volleys at goal / volley passes; PR #20: bicycle kick - back to goal with the ball at head height, a good finisher goes overhead) Volleys / half-volleys and bicycle kicks from high balls in the box.

## 5. Controls — every move clear and reachable
Current scheme (Xbox / EasySMX labels): `LS` move · `RT/RB` sprint · `LT/L3` close control/shield · `A` pass · `Y` through · `X` shoot (hold) · `VIEW` long ball · `B` tackle · `RT+B` slide · `LB` switch (with ball: call a run) · `RS` flick skills (LT+RS advanced) · `X`→`A` fake shot.
- ✅ 5.1 Skill moves wired to input (were unreachable): RS flicks + keys 1–7.
- ✅ 5.2 Call a team-mate's run (LB / Tab with the ball).
- ✅ 5.3 (PR #8: B = poke tackle (foot in, no slide), RT+B = slide, hold LT = jockey, hold A = contain (auto goal-side), sprint alongside + B = shoulder charge — jockey/contain were AI-only) Defending set: `B` stand tackle / poke (foot in, no slide) · `RT+B` slide · `LT` jockey (contain, face-up, stay goal-side) · `A` (held) contain by team-mate · `B` (held) push/pull · shoulder charge = move into carrier while jockeying.
- ✅ 5.4 (PR #8: LT+X finesse/curl, LB+X chip, double-tap X low driven — finesse was a hidden 50–65% power window; **the stick now aims shots**, the post was random) Attacking extras: `RB` knock-on (speed burst touch) · `LB`+`Y` lofted through · `RB+X` finesse/curl shot · `LB+X` chip shot · `LT+X` low driven shot · `RB` (with pass) driven pass.
- ✅ 5.5 (PR #8) Switch play: `RS` flick off the ball = switch to the player in that direction (right-stick switching).
- ✅ 5.6 (PR #8: pause menu → "Controls – every move", generated from the coach's lessons; coach now 27 lessons) In-game control cards: pause-menu page with the full layout, plus first-time contextual prompts (“Press B to tackle”) in matches.
- ✅ 5.7 (PR #19) Remap screen covers every action, not just six: all ten (adds long ball, close control/finesse, camera, pause), with a prompt per step naming the Xbox default; Space keeps the default (for triggers that are axes). LB/RB combos follow the remapped buttons; older saves keep working.

## 6. Team shape & AI
- ✅ 6.1 (PR #3) Formation discipline — the block now steps up in possession and drops compact out of it (final-third entries 4 → 14/match): units hold lines (4-4-2 back four and midfield four), shift across with the ball, step up together; compactness between lines.
- ✅ 6.2 (PR #3) Marking — goal-side, away from the ball; chasers handle the ball: goal-side positioning, zonal by default, track runners, only the nearest one/two press; no crowding round the ball.
- ✅ 6.3 (PR #2, #7; #203: keepers no longer carry catches over their own line, and they read the shot's line - conversion ~35% → ~11–15%, real ~11%) AI attacking decisions: shoot when in range and on angle, cross from wide, through balls into runs, keep possession under pressure (AI keeps the ball rather than play into a lane a defender can cut out). AI matches: ~22 shots, 2–3.5 goals.
- ✅ 6.4 (one-challenger tackling PR #2; measured #206: over 10 AI matches the longest spell on the ball with an opponent within 2 m is ~3 s - the 80 s carrier is gone) Carrier who can't be dispossessed.
- ✅ 6.5 (#353) Tackles are timed duels, not a roll at the button press. Standing, slide and shoulder challenges each have a contact window, foot reach and recovery time. They are judged on approach, ball exposure, screening, shielding, strength and skill, and end clean, deflected, foul, miss or whiff. Timed challenges win 71% per attempt, against 33% for button spam. Real time, 16 AI matches: won tackles 1,003 → 32 (real 25–45), fouls 51 → 20 (16–26), cards 21 → 8 (2–5). Still to do: shots in flight are not body-blocked. Longer possessions expose the passing tempo (#351).
- ✅ 6.5 (1v1 off-the-line + smother, PR #2; #202 sweeper-keeper position; #203 distribution from hand, shot reading and dives to the crossing point, save reach from the chest; #207 leaves wide shots, catches shots at him; #209 comes for crosses dropping into his area that he can reach first, catches them or punches when challenged - keepers were excluded from every ball above 1.55 m; ~2 claims a match) Goalkeeper: comes off the line to narrow the angle and smother 1v1s, claims crosses, sweeper behaviour on through balls; distribution.
- ✅ 6.6 (PR #14) Defensive player-switch stability (ring hops between team-mates). While you steer, auto-switch needs a team-mate clearly closer (≥4 m or 40%): 18 → 9 switches a minute while defending, hops within 1 s 19% → 8%.
- ✅ 6.8 (PR #202) Team shape, speed and pressing calibrated to real tracking (SkillCorner open data, 3 A-League matches): length 23/23 → 32/30 m (real 34/30), width 33/30 → 43/32 (43/34), back line 34 → 22 m from the keeper (21), mean speed 4.3 → 3.2 m/s (2.1), sprinting 11% → 4% (0.6%). CI calibration gate in MatchCoreTests; targets in `Data/calibration/`.
- ✅ 6.9 (PR #203) AI pass completion 65% → 84% (real ~80%): receivers no longer run off mid-trap, ground balls are cushioned, pass lanes scored by interception reach.
- ✅ 6.7 (PR #3 onside line; #206: runners attack the box when the ball is wide, so offsides happen: 0.3 → ~2 a match; CI gate ≥0.5) Offside line held by the back four; offsides at realistic rates.

## 7. Set pieces
- ✅ 7.1 (PR #3) Free kicks: taker must play the ball (pass/shoot/cross) — no picking it up and dribbling; wall at 9.15 m (10 yards) for direct kicks near goal; every opponent at least 9.15 m away.
- ✅ 7.2 (PR #3; #209: AI corners are delivered on a real arc to the near post, penalty spot or far post, or played short; the five best headers of the ball attack zones; your corner is aimed with the stick (towards near post / neutral / across to far post) with lob or through; throw-ins are thrown - two hands, released over the line from head height with the throw-in clip - and no longer start out of play and give a repeat throw) Corners and throw-ins: aimable delivery, near/far post runs, short options; throw-in is a throw (hands), not a pass.
- ✅ 7.3 (PR #13) Penalty kicks in matches use the shootout aiming model. Yours: control jumps to the taker, you aim and strike (auto-taken after 8 s); it used to be struck for you instantly. Theirs: a run-up and your dive decides it; a committed dive the right way reaches full stretch. Also: an AI throw-in taker with nobody within 25 m (5-a-side) stood there forever; now plays it to the nearest team-mate after 3 s.
- ✅ 7.5 (PR #5) **Rules are enforced, not physically prevented** (FIFA/PES behaviour): a human may encroach — caution and sent back (second = red); a human taker may run off with a set piece — free kick to the opposition (foul throw → throw-in to them); a double touch — indirect free kick. AI players keep the distance by choice.
- ✅ 7.6 (PR #5) **Violent conduct**: punch (hold LB+RB, then B / key G) and headbutt (LB+RB, then Y / key T), human-only. Seen by the referee (likelier near the ball) → straight red + direct free kick / penalty; unseen → **VAR** review at the next stoppage or within 6 s → red, and a goal the offending side scored in the meantime is disallowed.
- ✅ 7.7 (PR #5) Skill moves and call-for-ball now work online (they were never sent over the wire).
- ✅ 7.4 Goal kicks: short or long choice (A short / VIEW long for you; the AI mixes them, measured 14 short and 6 long over six matches).
- ✅ 7.4a (PR #10) Law 16 / 13: opponents outside the penalty area at a goal kick (and a defending free kick in its own area) until the ball is played. Found in a 720p playtest: two attackers stood in the box. Referee waves them out; inside 10 yards is still a caution.

## 7b. Rules audit (PR #3)
- ✅ Full-match restart audit in `Tests/MatchCoreTests` (opponents 9.15 m / 2 m, taker can't carry the ball, throw-ins on the line, penalty area clear, parry direction). Found and fixed: opponents only 4 m back; ~10% double touches; throw-ins 1 m inside the pitch; a throw-in taker loop; **keeper parries aimed at his own net**; tackles/fouls animations carrying through stoppages; an idle human could stall a set piece forever (now auto-taken after 8 s).

## 8. Animation & body mechanics (after 3–7)
- ✅ **Fixed in PR #4** (`conform_to_bind` in `Tools/build_soccer_player.py`: upper arms 35°, forearms 46°, neck 18°, legs 6°). **Root cause (PR #3, `Tools/clip_sheet.gd` contact sheets):** every one of the 71 Sprite Forge clips has the arms ~45–60° too far out/up. Side-on, idle/run look like "boxer" arms at chest height; front-on, idle stands with arms out in an A/T shape, and pass/shoot throw both arms above the head. The clips themselves are authored correctly in `Tools/soccer_motions.py` (Sprite Forge's arm (0,0,0) = hanging down); the bias comes from `Tools/build_soccer_player.py` skinning the sculpted mesh to Arena's 18-bone skeleton bound in a different arm pose. Fix = rebuild the GLB through Sprite Forge with matching rest poses (next PR), then re-shoot the sheets.
- ✅ (PR #4: foul → `soccer_trip`) `soccer_foul` is a both-arms-up surrender pose for the whole clip and is what the fouled player plays at every free kick → use `soccer_trip`/`soccer_stumble` instead.
- ✅ (PR #4) `soccer_slide_tackle` is a crouch with one leg out, not a feet-first slide along the ground → re-author in `soccer_motions.py` (hips down to the turf, lead leg extended, travel along the ground).
- ✅ 8.1 (PR #4) Arms: no raised/T-pose arms off the ball; arms only go up for celebrations, appeals, headers and keeper actions.
- ✅ 8.2 (PR #4: the motion engine's Locomotion category held block/appeal/victory/keeper clips at speed 0, so standing players picked arms-up poses; reclassified + idle when stationary) No “jump with arms up” at the wrong time (trigger only from real events).
- ✅ 8.3 (PR #4) Slide tackles go feet first along the ground in the direction of travel.
- ✅ 8.4 (PR #20) Skill-move, chest/knee control, header and keeper clips via Sprite Forge (capture → solve → clean → export → feedback). 15 new clips authored in Sprite Forge's new field-sport pack (`sprite_forge/sforge/fieldsport_motions.py`): 8 skill moves, thigh control, chip, trivela, bicycle kick, keeper penalty set, punch, headbutt. Each engine action now plays its own clip (they used to play a cut / toe flick / fist shot / header stand-in); dedicated actions bypass the motion engine's nearest-category pick. Fed back: the field-sport pack + its QA (arms-up and ball-at-contact checks) and the bind-pose conform fix (`sforge/bindconform.py`) now live in Sprite Forge.
- ✅ 8.5 (PR #21) Motion engine (already in `Scripts/Core/Animation/`): extend the clip database; foot planting; ball-contact sync for every new action. **Pose-level motion matching now drives live selection across every category** (schema v2 feature table, 1.3k rows × 24 dims incl. time-to-contact): every clip switch enters at the best-matching frame (pose, path, wind-up left before contact); gaits re-match ~10×/s. Ball actions now play at 0.87× average speed instead of being fast-forwarded 2.07× (>2× on 70% → 1% of frames); clip switches 5.2 → 3.8 per player per second. Dedicated clips (Sprite Forge field-sport pack) enter at their matched frame and are never borrowed by a category search.
- ✅ 8.6 (PR #22) First real motion capture: 19 CMU takes (6 soccer kicks, 7 run/jog cycles, 4 running cuts, 2 sudden stops) imported through Sprite Forge's BVH pipeline (`Tools/import_cmu_football.py`, retarget error ~2 deg) and baked into the player GLB (105 clips). They sit in the same motion-matching table: in an AI match, captured kicks are chosen for ~29% of kick frames.
- ✅ 8.7 (PR #205) Real in-match motion: 56 moves from SkillCorner's open broadcast body pose (2 A-League matches, MIT): shots, passes, lofted passes, clearances, first touches, ball wins, dribble loops - cut at the event, contact from the ankle-speed peak, fitted with Sprite Forge's new `sforge.jointtrack` (1.4–2.6° error). GLB 161 clips; real captured motion fills ~51% of on-screen action frames under motion matching.

## 9. Presentation & UI
- ✅ 9.1 (PR #9) Main menu panel overlaps the subtitle (subtitle no longer wraps; menu anchored below it and stretched to the bottom).
- ✅ 9.2 (PR #9) Match preview off-centre on a blank grey screen; shows “Arena Stadium” instead of the home ground (now centred on a pitch-green backdrop, home club's ground).
- ✅ 9.3 (PR #9) Weather: “Rain” shown but not rendered. Three bugs: the preview weather never reached the match; the HUD looked for the stadium at the wrong node path (so rain *and* goal crowd celebrations never fired); the particles had no mesh. Weather is now a MatchOptions field (resets per match, affects ball drag/wind) and `--weather rain|windy|snow|fog` for QA.
- ✅ 9.4 (PR #9) HUD footprint at 720p: legend cut to two real lines and auto-hidden after 20 s of play (H brings it back), commentary fades after ~8 s idle, minimap ~25% smaller.
- ✅ 9.5 (PR #8: Input.Reset cleared the held state, so the Esc that opened pause read as a new press next frame and closed it) Esc / Menu pause screen and clock (verify on real hardware).
- ✅ 9.6 (PR #9) Training/shootout scoreboard shows a match clock (now “TRAINING GROUND” / “PENALTY SHOOTOUT”).

## 10. Later (modes & platform) — unchanged from the existing docs
Career skeleton, ranked online, replay editor, browser-edition parity (the GDScript web build has its own ball physics and needs 1.1/1.2 ported).

## Engineering housekeeping
- ✅ H.1 (PR #11) Build outputs (`obj/`, `bin/`, `.godot/`) are committed; add to `.gitignore` and remove from the index.
