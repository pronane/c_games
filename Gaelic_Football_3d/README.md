# Sunday League: Gaelic Football (C + raylib), v3.4

3D Gaelic football on a full-size pitch (140 x 85 m) with two 15-a-side teams, a referee
and four umpires. The game runs on **your original rules engine** (`src/game.c` / `src/game.h`,
brought over from `legacy/` and extended), with a raylib 3D frontend in `src/main.c`.

## Build & run on Windows (MSYS2 UCRT64)
1. In an **MSYS2 UCRT64** shell, once:
   `pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-raylib mingw-w64-ucrt-x86_64-glfw`
2. Double-click `build_release.bat`, or run `build_release.bat build` / set `BUILD_ONLY=1` to build without launching. It builds `gaelic_football.exe` from the sources in `src/` and `../shared/`,
   linking `-lraylib -lglfw3 -lopengl32 -lgdi32 -lwinmm -lwinhttp -static-libgcc`. It then copies `glfw3.dll`,
   `libwinpthread-1.dll` and `libraylib.dll` from `%RAYLIB_DIR%\bin` and starts the game.
   Set `MSYS2_ROOT` or `RAYLIB_DIR` if MSYS2 is installed somewhere else.
   You can also build in the UCRT64 shell with `make && ./gaelic_football.exe`.
3. `make test` builds and runs the rules and motion tests (requires Python 3 for temporary cache fixtures).

Works with raylib 5.5 and 6.x. Run the game from this folder, because `assets/` is loaded
relative to the exe.

## Desktop release packages

See [`DESKTOP_RELEASE.md`](DESKTOP_RELEASE.md) for native Windows x64 and Linux x64
package builds, extraction/run/uninstall steps, bundled runtime libraries, and
the packaged headless smoke check. The package launch scripts work from any
current directory; game assets are resolved from the executable directory and
settings, controller profiles, and season progress are stored in the user's
data directory rather than the installation folder.

`--sim-hash [ticks]` (default 180, cap 3600) runs a seeded 60 Hz headless simulation
from seed `0x827` and prints `game_state_hash` lines without opening a window.

## Supported build matrix (#827)

CI (`gaa-windows.yml`) builds and tests every PR on `windows-latest` (MSYS2
UCRT64) against **raylib 5.5** (bundled with TurboTumble64) and **raylib 6.2**
(source tag `6.2`, commit `02566453880e06bec97f5b8160fa6fe1e98397ca`), side by
side with a Linux reference:

| row | toolchain | raylib | checked |
| --- | --- | --- | --- |
| windows-5.5 | MSYS2 UCRT64 gcc | 5.5 (bundled source) | make, make test, make test-motion-model, --bench smoke, build-only bat interface, seeded AI A/B, fixed-step and --sim-hash state hashes |
| windows-6.2 | MSYS2 UCRT64 gcc | 6.2 (pinned tag and commit, source) | same |
| linux (reference) | ubuntu-26.04 gcc | bundled 5.5 and pinned 6.2 | seeded AI A/B, fixed-step and --sim-hash state hashes, xvfb --bench smoke |

- Seeded `game_state_hash` lines from `ai_match_ab` are emitted on every row
  and compared Windows-vs-Linux (both built with `-ffp-contract=off`); the
  compare job fails on drift in any row. The lines are stdout-only - the
  pinned report goldens are untouched.
- Fixed-step conformance and headless `--sim-hash` lines are collected separately
  and compared byte-for-byte between Linux and every Windows raylib row. The
  Linux job also checks that its 5.5 and pinned 6.2 `--sim-hash` rows agree.
- Cross-platform comparison policy (documented): every row - `rule`,
  `learned` and `hybrid` - and its state hash is byte-exact on every platform,
  compiler and libm, and fails on drift. The hybrid confidence gate consumes
  raw float features that used to include libm transcendentals, which are not
  bit-portable (glibc vs msvcrt, glibc release to release); #989 replaced them
  with the deterministic kernels `am_expf/am_sinf/am_cosf` in
  `shared/arena_motion/arena_motion.c` (double-only arithmetic, pinned bit
  patterns in `shared/arena_motion/tests/test_portable_math.c`, built with
  `-ffp-contract=off`). No per-mode tolerance remains. Same seed on the same
  platform stays run-to-run identical.

- Version differences go through the `RAYLIB_VERSION_MAJOR >= 6` guards
  (`UpdateModelAnimationEx`, `DrawModelWiresEx`); each row exercises its own
  path, and a deliberately version-broken call fails exactly the row it
  breaks (demonstrated on the PR that introduced this matrix).
- The headless bench forces mesa's software renderer to `GALLIUM_DRIVER=softpipe`:
  llvmpipe corrupts process teardown after `glGenerateMipmap` on large textures
  (the process exits 87 at `CloseWindow`), a driver bug invisible on real GPUs.
- Each row uploads a release-candidate zip: the exe, its DLLs, `assets/` and
  `build_release.bat`, its recursive runtime DLL list, and version records, with
  the size reported in the job summary. CI alternates `BUILD_ONLY=1` and the
  `build` argument; a normal local invocation still builds and launches.

## v3.4: weight, defending, and the Sprite Forge footballer

The rules engine is still `src/game.c`. This pass makes a match feel less like ice and less
like the CPU is glued to your back. It does not change the renderer to another engine.

- **Carrying on the run (#1050).** Catches, pickups, kicks from the hand and hand-passes no longer
  stop the player: he brakes through them and runs on. Placed kicks, kick-outs and penalties still
  start from a stand. A chest-high pass is taken in stride, without a leap. A CPU carrier runs
  with solos and the odd bounce, bends around defenders, and hand-passes when he is closed down
  or has had his run; he kicks when a long ball is on. In space, or on a counter-attack, he keeps
  going, and a side that takes the ball off the other goes straight at them until they are set. Against a set defence the ball is worked around the 40 m arc and back until a man is free
  inside, there is a gap to run at, or a clear two-pointer; the defenders get back, hold their
  line and stand the carrier up. Three men always stay in each half, and everybody but the kicker is
  outside the 20 m line and its arc until a kick-out is kicked. `make possession-probe` measures all of
  this over ten seeded AI matches and fails if carriers go back to standing still.
- **Kick-outs.** About a quarter go short to a free back, the rest are fought for by marked men from the half-back
  line out. The kicking side keeps about two in three.
- **Space and near men.** A man who gets to the arc with grass in front of him goes on or shoots, and does not
  stop to give it back. A free man inside seven metres is given it by hand; kick-passes are for further away.
- **Patient play:** a man stopped at the arc can send the ball back out to a team-mate standing on his own about 50 m from goal. He takes
  it slowly and looks up for two or three seconds while the others walk, then sends it across. When you are on the ball there is a man out
  behind you too: point the left stick back at him (the ring shows who) and pass as usual, A by hand or a kick if he is further off.
- **The hand-pass is a strike.** The ball sits on one palm while the other hand swings back past the hip and
  comes through it from underneath with the fist (`strikeHandpass`).
- **Kicks from the hands**, in play and from frees, follow the GAA skill card: the ball out in front in both hands,
  across to the hand on the kicking side, dropped on to the instep and struck in front of him with the toe pointed;
  the other arm goes out wide and a free-taker keeps his head and chest over it (`strikeFromHands`). His back stays
  straight and his head goes down (`uprightBody`), and the knee only bends one way (`moveFoot`).
  The kicking foot is a weight on a loose ankle: it trails the leg back, is locked for the ball, then flicks up
  (`swingAnkle`). The standing foot lands on the heel, slaps down, rolls and comes up on the toe. Every player has his
  own small differences in run-up, backswing, lean, arms, follow-through and looseness (`kickStyle`).
- **Holding the ball.** Hands round the sides and back of it with the front showing, fingers their own length
  (`palmOn`, `wrapHand`).
- **Kick-outs, 45s and penalties** have a run-up. The far arm goes up high and sweeps out, he plants beside the ball,
  leans away from it and brings the leg round and across. The home keeper kicks off a tee, with a much higher
  follow-through, the away keeper off the grass (`STRIKE_*`, `GROUND_*` and `TEE_FOOT` in `src/main.c`).
- **Blocks.** A defender within about two metres of a kick goes for the boot from beside the line of it: down on one knee,
  both arms out straight and level, the hands a little apart, and the ball comes off his palms out in front of him or away
  to a side (`blockGoes`, `blockKick`). He gets about half (`GAME_EVENT_KICK_BLOCKED`). Yours blocks if you press tackle
  as the other man kicks.
- **Stepping in.** A defender beside the kicker, or a step behind on the side he turns to, steps across and gets down with
  both hands to the ball just off the boot (`can_step_in`, `blockGoes`): about three times in two ten-minute matches.
  Not through the kicker's body. Yours goes if you press tackle as he kicks.
- **Full-stretch blocks.** The last gasp: for a shot he cannot step across to, he goes full length, facing the kicker
  (`beside_the_kick`, `stretchGoes`). Under one a match.
- **Hand-offs.** A kicker with a man close on the side of his standing foot often holds him off with his free hand first
  (`hand_off`, `holdOff`), which costs that man the block.
- **Too close at a free.** Out the field, about one free in twelve has an opponent who has not gone back (`who_stands_in`).
  If the kick comes off him the free is brought forward 50 m (`GAME_EVENT_TOO_CLOSE`).
- **Reactions.** Arms up for a goal, one arm for a two-pointer, hands on the head for a miss or a save, an appeal against a
  free and a hand up for the ball (`reactBody`), from the waist up so that he goes on running.
- **Goalkeepers** set themselves when the ball is within about 55 m: tall, feet narrow, on their toes, hands at the
  waist, head forward (`keeperSet`).
- **Saves.** The rules settle a save as the ball reaches the goalkeeper; the drawing reads the shot about half a second
  before (`game_shot_at_keeper`), so he is on his way. He steps across and takes it out in front with both hands, goes
  up for a high one, gets down behind a low one, or dives full length to the side it is going (`keeperGoes`,
  `keeperSave`), then brings it into his chest or gets up again.
- **Frees at the posts.** He goes back to his mark, hops the ball or does not, looks up, takes a breath and shifts from
  foot to foot (`freeRoutine`; it changes with the man and the free), then runs in low and kicks it. A right-footer
  comes from the left of the ball and a left-footer from the right. Some men take theirs off the ground: a longer run,
  and he folds down over the ball as he follows through. A shot along the ground is struck bent over with a low leg.
- **Curl.** The ball comes back across off the instep, right to left off the right boot and left to right off the left,
  or the other way off the outside of the boot. Computer players start it wide by that much and allow for four fifths
  of the wind (`curl_aim`). Your own free at the posts curls too if you add no curl yourself; the wind is yours to
  judge.
- **Marks and frees.** A mark near goal is pointed. A free from the right of the posts is taken by a left-footed
  man, from the left by a right-footed one. He stands off the ball, looks at the posts, runs on to it and swings
  through with his head down.
- **Checked against real matches.** `make match-stats` prints our matches beside the GAA's own figures for 2026; `REAL_MATCH_STATS.md` has the table and sources.
- **CPU tackling.** A defender waits about 0.7 s inside range before he commits (0.2 s in the
  match AI, where the carrier keeps moving). About half of the clean tackles are ridden: the
  carrier is knocked off his stride but keeps the ball. A tackle
  from behind, or over the shoulder, is a free ("Free - tackle from behind" /
  "Free - over the shoulder"). He usually gets in front before he tackles, and only
  sometimes dives in. Chasing your carrier he closes at 7.25 m/s and, inside 8 m, holds
  at 6.35 m/s instead of sprinting through you.
- **Your tackle.** It lands when your man is reached, not when the button goes down: you are run in on him
  for the last stride, and the ball is won, knocked loose or ridden there. Ridden, he is often stopped and
  has to look for a pass, so press again. Pressed as he gathers the ball, it waits for him. From straight
  behind it is still a free. `make played-match-probe` plays forty spells through the pad input.
- **Three in each half.** Your CPU team-mates keep the shape for you, during restarts too, and leave the
  man you are playing out of the count. You are not whistled for a rule you cannot see coming.
- **Jockey.** Hold **L2** or **Ctrl**. You shadow the carrier about 2 m on your own goal
  side, at a jog, facing him. The stick only shades you across. A **tap of L2**, or **B**
  with no ball (keyboard **K** or **Space**), is the tackle. A solo or bounce in front of
  you is easier to time. **L2+Y** is still the straight red.
- **Solo rhythm.** A ring around your feet fills across four steps (HUD pips too).
  Steps 1–2 stay the normal pale green, step 3 is orange, and step 4 is red.
  A fifth step without a solo or a legal bounce is a free against you for overcarrying
  (GAA Official Guide Rule 4.1).
  **T** turns on an assist that toe-taps, or bounces when that is the legal one, on
  step 4. It starts **off**. Holding **B** still does the same touch.
- **The mark.** A clean catch inside the 20 m line, from a kick of 20 m or more that left
  from on or outside the 45 m line, is an advanced mark (FRC 2025/26 Rule 2.12(ii)).
  Kick-passes count. The catcher puts an arm up, a 15 s clock runs, and everyone else is
  kept 13 m away. Kick it, or **R** to play on.
- **Kick-outs.** While the kick-out is on, the d-pad (or **7 / 8 / 9**) picks **short**,
  **long** or **wing**. Teammates show for it. **U**, or the d-pad when the other keeper
  has it, sets your press: drop, zonal or press. The CPU kick-out answers that press.
- **Going up for it.** Computer players jump to meet a high ball: they go up about 0.4 s before it comes into
  reach, take it at full stretch (no higher than 2.8 m) and bring it down into the chest. A rival in the air
  beside them breaks it half the time. The drawing (`leapBody()` in `src/main.c`, over the shared
  `jump_arc.h`) dips, drives off the foot that is under him, follows a real parabola and gives at the knees.
- **On the ground.** A carrier held by two men or more is often brought down on top of the ball, and a loose
  ball with men on both sides is fought for: up to two from each side get down over it until somebody comes up
  with it, it squirts out, or the referee blows. A man who goes down has to get up again.
- **Close-ups.** In a match you watch, the picture cuts to the scorer, the man who kicked it wide, the free-taker
  or the man booked while the ball is dead: at most 2.6 s, and always back on the gantry before the kick.
- **Kicks.** Six kicks off either foot (`KICK_CLIPS`). The leg is fastest at the ball and eases out of the
  follow-through; `validate_every_kick()` measures all of them on the real model.
- **Whole matches.** `make full-match-probe` plays twelve full AI matches, throw-in to final whistle, and fails if
  play breaks or gets stuck, one side always wins, the carrier is left alone or men swarm to the ball. It
  found that a side set up to press won every match; the three team shapes are now within a couple of points
  of each other. A foul on a man who is hemmed in is whistled, not played on, and most men who catch a
  kick-out turn and go instead of stopping for the mark. Under a long dropping ball the next nearest man on
  each side goes up too, and two more wait a few metres off for the break.
- **Kick-passes that find a man.** A computer player's kick-pass is lofted to come down at the chest, and is only
  tried when his man is better placed than the defender. The receiver arrives with the ball instead of running
  past the drop. `make kick-pass-probe` follows about 270 of them over 40 matches: 79% are kept and 73% caught in the
  air, against 55% and 22% before.
- **Marking.** A marker goes with his man's run and works back when he is on the wrong side of him. The best-placed
  pairs are settled first. Markers are goal-side 80% of the time over whole matches (47% before);
  `make full-match-probe` fails under 75%. A man who is tightly marked gets the kick-pass in front of him.
- **The 2026 rules.** Checked against the March 2026 Official Guide; `RULES_AUDIT.md` has the list. One man each at the
  throw-in, four back and three up, 45s off the ground, no goals from the hand, and a defender's touch no longer
  costs the second point. `make rules-probe` referees whole matches and fails if a rule is broken without a whistle.
- **Shoot-outs end.** Low penalties count as goals (they were called wide once they were rolling), and nobody is
  whistled for a 3v3 while the teams wait at halfway.
- **High ball.** A landing marker sits on the drop. Jump timing is graded early / perfect /
  late. A clean take is the catch; a mistimed jump on a dropping ball spills it sideways.
- **Stamina, aim, curl.** Sprinting drains a bar on the HUD and, once it is low, cuts your
  speed and your kick. Charging a shot toward the posts draws an aim cone. The **right stick**
  (or **comma / period**) bends it while you hold the kick. **L1** or **Q** cancels a charge.
  An assisted pass is re-aimed at the contact frame.

Animation: on raylib 6 the pose is `UpdateModelAnimationEx` (float frames, two-clip blend).
On 5.5 the same blend is done in the game and uploaded as one pose, so an MSYS2 UCRT64
raylib 5.5 build still links. Squad looks upload their bone matrices before each draw, which
is what keeps the Sprite Forge body out of the bind pose on the GPU path. Far players skip
the cross-fade. On Low, and for anyone past about 24 m, shadows stay blobs. **F2 / F3 / F4**
are unchanged.

A walk, jog and sprint play the clip fast enough to follow the ground speed (the old 1x cycle
was a glide at 7 m/s). The stance foot stays where it landed until the leg has to push off.
A turn eases the stick and lets the chest lead the hips. Standing or jogging, the ball is in
both hands; sprinting, it is in the right hand and the other arm keeps the clip's swing.
A solo puts it on the toe and a bounce on the ground. Kicks and handpasses release on
the rules engine's contact clock from its authoritative ball position; the pose no longer
changes the simulated flight origin. Handpasses use a short presentation-only
correction when a recent hand pose is available.
`Gaelic_football_bounce.fbx` names Mixamo in its metadata. That is not a licence, so
no merged copy of it is in this tree. A moving bounce still uses the carry cycle. The GPU
skin shader reads bone indices and weights from the same attribute locations as the mesh
(7 and 8); without that the body was drawn stuck in the bind pose while the bones moved.
See `sprite_forge/tools/GAELIC_CLIP_MERGE.md`. The rest of the list is `ROADMAP.md`.

## Experimental Gaelic motion matching

The game samples foot poses from the loaded GLB at startup, or loads an optional
prebaked gait and action cache, and uses a deterministic
C matcher to choose an entry frame when changing between idle, jog, run, sidestep
and carry gaits, as well as handpass and solo action entries. Existing cross-fades,
foot planting and rules remain in control. Use `--no-motion-match` to compare with the old path.
A missing or invalid cache falls back to runtime sampling; if sampling also fails,
the original selector is used. This is an
initial pose-matching slice, not the full Arena FC motion engine: trajectory matching,
more action clips and visual validation remain outstanding. See
`MOTION_MATCHING.md` for the boundaries and follow-up work. On Linux,
`make test-motion-model` also bakes and checks the shipped model without a display.

## Start-up
The game opens with a **20-second AI-vs-AI attract demo**. It uses broadcast cameras (aerial
bowl sweep, main camera, Hill 16 end, tracking, crane), a title overlay and crowd sound.
Press **Enter**, or **Start / A** on the pad, to skip it. The title menu offers **Play match**,
**Training**, **Controller test**, **Graphics: Low/Medium/High** and **Quit**. Esc in a match
goes back to the menu.

Launch options:
- `--no-motion-match` uses the original gait and action selectors (for A/B comparisons).
- `--jog-arm-assist` opts into an experimental, bounded arm-swing adjustment for weak, coordinated forward-jog clips; it is off by default and does not affect ball-carrying or actions.
- `--jog-hand-relax` opts into a separate experimental, bounded idle-reference finger pose for nearly static jog fingers. It is off by default and excluded during ball carrying, actions and jumps.
- `--kick-release-assist` enables an **experimental, presentation-only** kick ball handoff; it is off by default. Missing, stale, blended or distant anchors fall back to uncorrected flight. It does not change kick timing or physics.
- `--bake-motion FILE` samples the loaded model and writes a versioned gait and action cache, then exits (requires a graphics environment).
- `--motion-cache FILE` loads that cache if it matches the model and raylib version; otherwise it samples the model at startup.
- `--no-intro`
- `--demo` (the CPU plays your team)
- `--training` (start straight in training)
- `--quality 0|1|2`
- `--cpu-skin`
- `--bench [frames]` (AI v AI, uncapped; prints average fps and a ms breakdown)
- `--screenshots` / `--shots31` / `--shots32` (scripted test scenes that write `v3_*.png` / `v31_*.png` / `v32_*.png`; the shots31/32 scripts drive a simulated pad)
- `--shots-motion` (stand, walk, jog, sprint, turn, stop, carry, solo, bounce, fist, kick, catch, keeper). `--record-motion FILE.mp4` writes that scene with ffmpeg
- `--model PATH` loads a candidate GLB instead of `assets/models/gaelic_player.glb`
- `--record-intro FILE` (raw 30 fps RGBA frames plus `FILE.wav`, for ffmpeg)

## Who am I?
- The player you control stands in a **yellow ring** with a facing tick, and a yellow arrow
  bobs above his head.
- His number, name and position are at the top of the HUD.
- In possession, a **cyan ring** marks the team-mate a hand pass (A / E) will go to, and the
  HUD names him. While you charge a kick (X), an **orange ring** marks the kick-pass target.
- When your player is off screen, an arrow with his number points to him from the screen edge.

## v3.2 gameplay changes
- **Auto-switching (FIFA-style):**
  - You take over your carrier instantly.
  - When the opposition has the ball, you get the best *goal-side* defender.
  - On a loose or high ball, you get the player who will reach it first.
  - After your pass, you get the receiver.
  - On restarts, you get the taker.
  - A shrinking ring flashes on each new player.
- **L1 / Tab / Q** switches to the player nearest the play. Tap again within 1.2 s to walk
  through the next-nearest players. A manual pick is kept for 2 s.
- **Pass assist:**
  - The left stick chooses the receiver (the cyan ring for a hand pass, the orange ring for a kick pass).
  - Passes are led into his run.
  - The kick power is fitted to the distance automatically, with your charge adding 15%.
  - Shots at the posts are not affected. When the posts are closer and better lined up, the kick goes to them.
- **Magnetism:**
  - With your stick idle, or pointed roughly at it, your player bends toward a loose ball within 7 m and picks it up.
  - With the stick idle while the ball is in the air, he runs to the drop and jumps to catch it.
- **Movement:** acceleration, turning that is slower at full speed, a plant-and-turn on
  reversals, and a sprint that builds up. It is smoother than the old instant movement.
- **Broadcast camera (1):** the television gantry of a watched match, with a wider lens. It opens further while
  a kick is charging, and keeps your man in the picture near play. The right stick zooms and swings it.
- **Screen text:** one column in the middle, so nothing prints over anything else. The key list shows for the
  first 20 seconds, or when you change a view setting; F1 always has it.
- **Dynamic camera (the other views):**
  - All views frame the ball, the carrier and nearby players, with smoothing.
  - The view widens for long kicks, kick-outs and spread play, and tightens for close contests.
  - Any right-stick zoom or orbit recentres after 3 s.
  - A trigger axis that rests off-centre (some EasySMX modes) no longer locks the zoom.
- **Team AI:** two team-mates make support runs (a short option and a deep option) when you carry the ball. Backs mark
  the nearest attacker goal-side.
- The design notes and future roadmap are in `GAMEPLAY_REVIEW.md`.

## Training (menu -> Training)
- Free play in the attacking half with you, two team-mates to pass to, and the opposition
  goalkeeper. No clock, no 3v3 rule.
- After a score, a wide, a save or a lost ball, it comes back to you after about 1.5 s.
- On-screen prompts show the pad buttons, or the keys when no pad is connected, for what you
  can do right now (with or without the ball).
- The tally counts points, goals, shots and wides/saves.
- Use it to practise solo, bounce, hand pass, kick, shot and power kick, and to check the
  controller.

## Match settings: difficulty tiers & assist profiles (#825)

The pre-match **MATCH SETTINGS** screen (main menu -> MATCH SETTINGS) is fully
operable with keyboard **or the EasySMX pad alone**: D-pad / left stick moves
the rows, Left/Right changes values, A / Enter / B / Esc backs out. The values
echo on the pause screen and in the full-time match summary, and they are saved
with the season file. Match length, wind on/off, referee strictness and the
camera preset live on the same screen.

### Difficulty tiers

The tier scales **CPU decisions only** - reaction time, tackle commit delay,
pass/shot error, pressing budget and stamina drain. Rules and physics never
change: `check_no_rule_leakage.py` fails if a difficulty identifier reaches a
rules or physics source, and the scripted-flight fixture in
`tests/difficulty_tier_tests.c` hashes identically across tiers with the CPU
deciding nothing.

| tier | what it does |
|---|---|
| `rookie` | CPU reacts ~35% later, commits tackles ~40% slower, makes ~50% more pass/shot error, presses on a ~55% budget, tires ~15% sooner |
| `club` | middle ground: ~15% later reactions, ~20% slower commits, ~25% more error, ~80% pressing, ~5% sooner tiring |
| `afl` | the identity multiplier - exactly today's behaviour. The default tier is never tuned |

Measured margin (`make difficulty-tests`, 100 seeded CPU-vs-CPU matches per
pair, seeds alternating home/away): the harder tier wins at least 55 of 100 and
outscores on average - recent runs landed at 96/94/68 of 100, with scorelines
and foul counts printed per pair.

### Assist profiles

Player aids only - the CPU, the rules and the physics are unaffected.

| profile | solo-rhythm helper (T) | assisted-pass re-aim | support runs + goal-side marking | aim cone + landing rings |
|---|---|---|---|---|
| **Arcade** | on | Assisted | on | on |
| **Standard** (default = today) | off | Assisted | on | on |
| **Simulation** | off | Manual | off | off |

The F5 pass-assist quick toggle still works mid-match and refines the
profile's choice.

## Graphics quality and performance (F2 / F3 / F4)
- **F2**, or the menu, cycles the graphics quality. The setting is saved in `settings.txt`.
  - **Low** (default): blob shadows, no shadow-map sampling, no MSAA.
  - **Medium**: projected player shadows plus 1-tap stadium shadows.
  - **High**: soft 3x3 PCF shadows plus 4x MSAA (MSAA takes effect at the next start).
- **F3** shows FPS and a per-frame ms breakdown: game update, pose/skinning, 3D submit, HUD,
  GPU+swap.
- **F4** switches character skinning between the GPU (default: vertex-shader skinning, only
  52 bone matrices sent per draw) and the CPU (v3 behaviour, about 0.5 M vertices skinned and
  re-uploaded every frame). Keep whichever F3 shows is faster on your PC; it is saved too.
- VSync is on, with a 60 fps cap. Characters outside the camera view are not posed or drawn.

## Controller test and troubleshooting
To open the test screen, use the menu (**Controller test**), **F1**, or **Back** on the pad.
- It shows a live pad diagram: stick dots inside their circles (the deadzone is the inner
  ring), d-pad arrows, and A/B/X/Y/L1/L2/R1/R2/Start/Back lighting up while held, with
  trigger travel bars.
- It also shows the raw axis values, the raw button and hat numbers, the pad name and GUID,
  and whether a mapping was found.
- In a match the game pauses while the screen is open.

If the pad is not working:
- The game loads `assets/input/gamecontrollerdb.txt` (the SDL community database) at
  start-up. With it, most DirectInput pads, including EasySMX in D-mode, get the standard
  layout. XInput pads (EasySMX X-mode) always work.
- If the screen says **[no mapping - generic layout]**, the generic DirectInput layout is
  used: b0 Y, b1 B, b2 A, b3 X, b4 L1, b5 R1, b6 L2, b7 R2, b8 Back, b9 Start, hat = d-pad.
- If the buttons are wrong, either switch the pad to X-mode (hold the mode/home button about
  5 s; see the pad's manual), or add a line for your GUID to `gamecontrollerdb.txt`. The
  test screen shows the GUID and the raw button numbers you need.
- "No controller detected": try another USB port, or re-plug the pad while the game is
  running. Slots 0-3 are scanned every frame.

## Controls: gamepad (EasySMX / any XInput pad)
The game uses the first connected pad (slots 0-3) and checks again every frame, so you can
plug the pad in at any time. On an EasySMX pad, X-input mode is the most reliable; D-input works through
the bundled gamecontrollerdb (see *Controller test and troubleshooting*). Sticks have a 0.22 radial deadzone with rescaling. The keyboard keeps working
alongside the pad.

| Pad | With the ball | Without the ball |
|---|---|---|
| Left stick | move (camera-relative) | move |
| Right stick | orbit / zoom the camera (R3 resets). While a kick is held, the stick curls it | same |
| A | hand pass | toe-lift pick-up. **Up for a high ball: palm it down** to a team-mate in space |
| X | kick: hold for power, release to kick | jump / high catch |
| Y | shoot: faces the posts; a low drive when close and central | - |
| R1 | sprint (about 9 m/s) | sprint |
| R2 | power kick: full-power long kick, aimed at the posts within 52 m (a two-point attempt from outside the arc) | - |
| L1 | - | switch to the player nearest the ball |
| L2 hold | - | jockey: shadow the carrier, goal side |
| L2 tap | **push off** a man running beside you, with your free hand | tackle / shoulder (a quick press and release) |
| L2 + B | **stop and turn**: stop dead, let your man run past, and turn back | - |
| B | solo or bounce (picks the legal one) | tackle / shoulder; on a man bent over the ball it puts him off it, but **it is nearly always a free against you**. **Under a high ball: punch it** the way the left stick points (stick idle: the best way is picked) |
| L2 + Y | - | **hook / head-hit special move: always a RED card** |
| Start | pause; skip the intro; menu select | |
| Back | controller test screen (F1 on the keyboard) | |
| D-pad | menu up/down; next/previous camera in a match. During a kick-out: short / long / wing, or your press | |

## Controls: keyboard
| Key | Action |
|---|---|
| WASD / arrows | move (relative to the camera) |
| Left Shift | sprint (drains stamina) |
| Left Ctrl | jockey |
| SPACE hold + release | drop-punt pass/shot, with power set by hold time; without the ball: tackle |
| , / . | curl a kick while it is held |
| F | low driven / ground shot |
| G | shoot at goal (auto-aim) |
| L | power kick / two-point attempt |
| E | hand pass; pick up a ground ball |
| R | solo (toe-tap), or *Solo & Go* / play on from a mark |
| B | bounce (only once in a row) |
| J | jump / high-field |
| K | tackle |
| H | hook / head hit (red card!) |
| Q / TAB | switch player |
| 1-6 / C | cameras: Broadcast, TV close, Chase, Behind goal, Tactical, Player close-up |
| Z / X, V | orbit the camera, reset |
| T | auto-solo on step 4, on/off (starts off) |
| U | cycle the kick-out press (drop / zonal / press) |
| 7 / 8 / 9 | during your kick-out: short / long / wing |
| P | pause. F1: controller test / controls. F2 graphics quality. F3 FPS / profiler. F4 GPU/CPU skinning. Enter: new match after full time |

## Controller calibration, remapping and haptics (#826)

Everything below lives in **MATCH SETTINGS** (menu) and works with the pad alone
(D-pad + A/B). Settings are saved **per pad GUID** to `pad_settings.txt` (next to
the save file), so each controller keeps its own profile across restarts.

- **Rumble** (off switch) and **Rumble intensity** (master slider 0-100%): the
  master slider scales every event. **TEST RUMBLE** fires the goal event from
  the page so you can verify the pad before playing. The event table is data
  (kick strike scaled by power, mistimed jump / spilled catch, shoulder contact
  and tackles, being tackled, goal / point, referee whistle, low stamina) — the
  backend uses raylib `SetGamepadVibration` where supported and is a silent
  no-op otherwise. Unsupported capabilities degrade silently; nothing errors.
- **PAD CALIBRATION**: per-stick deadzone / outer-ring and trigger threshold,
  with a live raw -> processed test readout (move the sticks and triggers to
  see both values). EasySMX X-mode (triggers on axes 4/5) and D-mode (10/9)
  are covered by unit-test fixtures in `shared/gaa/tests/pad_common_tests.c`.
- **BUTTON REMAP**: any action to any button. Choosing an input that is already
  bound **swaps** the two actions, so conflicts cannot strand an input. **RESET
  TO DEFAULTS** restores the shipped layout (L3 movement, camera on the right
  stick and shoulders).

Known limitation: the analog sticks stay movement / camera and cannot be
remapped (documented in the issue). Latency is unchanged: input is polled and
consumed in the same frame (bench numbers in the #826 PRs).

## Frame-time governor and bench reports (#828)

The games keep a **30 fps floor**: a presentation-only governor watches frame
times (120-frame p95 + EMA) and steps a quality ladder down when p95 exceeds
33.3 ms and back up when it drops below 22 ms, with at least 10 s between any
two changes. The ladder degrades in order: shadow resolution -> blob/planar
shadows -> crowd and LOD distances -> character skin mode (probed for 90
frames, keeping whichever measured faster) -> post-processing off -> render
scale. It never touches the sim (proven by the sim-hash guard test: governor
on == off).

- Active in interactive play. **Off switch**: `--gov-off`. **Manual override**:
  `--gov-pin N` (pin a ladder step) or the F2 quality cycle (a manually chosen
  tier disables the governor). Screenshot and `--bench` runs keep fixed
  quality for determinism unless `--gov-on` forces the governor.
- Every change is logged (`GOVERNOR: step ...` in the log).
- `--bench-report` (optionally with `--bench N`) prints a per-stage
  p50/p95/max table (frame, update, skin, world, hud, swap) plus a
  CI-parsable `BENCH_REPORT` line with the device, GL driver string, raylib
  version, resolution, tier, skin mode and governor state. Numbers quoted
  anywhere must cite device + command + commit; software-GL (SwiftShader)
  numbers are labelled as such and never presented as device numbers.

The delivery route to the NVIDIA Shield and the render budget table live in
`docs/architecture/decisions/SHIELD_DELIVERY.md`.

## Cards and discipline (shown by the referee)
* **Yellow**: a caution. A **second yellow = red**, and the player is sent off.
* **Black**: a **10-minute sin bin** (about 86 real seconds at the default match length). The
  HUD shows a countdown in match minutes for each binned player, and the team plays a man down.
  A black-card foul that denies a goal-scoring chance also gives a **penalty**.
* **Red**: sent off for the rest of the match. The player walks to the tunnel.
* The referee jogs to the offender and holds the card up. A large card graphic and the
  offender's name appear on screen, and the score bar shows each team's cards and man-down count.
* Also enforced: the advanced mark (a clean catch inside the 20 m line from a kick of 20 m or
  more), dissent (the free moves 50 m forward) and the back-pass to the keeper.

## Stadium, lighting and audio
* The stadium is modelled on Croke Park. It has a three-tier bowl of blue seats under a
  cantilever roof, the **Hill 16** terrace with a big screen, and a county-ground covered
  stand on the near side with yellow and blue seats and open terraces. The crowd moves more
  when play gets exciting. There is a sky dome and a distant city and hill backdrop.
* The grass is mown in stripes and the full GAA markings are painted on it: the 13, 20, 45
  and 65 m lines (the 65 m line is a hurling line, drawn as at Croke Park), the dashed halfway
  line, the 40 m scoring arc, the 20 m D, the small and large rectangles, and the penalty mark.
  The H-posts have nets.
* Lighting: a sun with a 2048 PCF shadow map for the stadium, hemispheric ambient, rim light
  and haze. Players and the ball cast sun-projected shadows (stencilled, so overlaps do not
  darken twice).
* Audio is generated in code, with no sound files. It includes a crowd bed and chants,
  whistles (single, long and double), a roar for goals, cheers, groans on wides, an "ooh"
  on cards, and kick and hand-pass thuds.
* **Commentary**: a text ticker at the bottom left. Each line also goes to
  `gf_commentary_hook(const char *line, int event, void *user)` in `src/sfx.c`. Set that
  pointer to connect a TTS voice later; no voice is included. Set the `GF_COMMENTARY=1`
  environment variable to print the lines to stdout.

## Rules implemented (2025/26 FRC rules, GAA Official Guide 2026)
* **Throw-in** by the referee at halfway to start each half: one midfielder per side contests
  it, and everyone else is behind the 45s.
* **Scoring**: goal = 3, point = 1, **two-pointer = 2** for a clean kick or free from on or
  outside the **40 m arc** (a 45 scores only 1). Umpires wave flags: green for a goal, white
  for a point, orange for a two-pointer.
* **Carrying**: at most 4 steps, then a solo (toe-tap) or bounce. You can't bounce twice in a
  row. A 5th step (**overcarry**) or a **double bounce** gives a free to the opposition
  (GAA Rule 4.1).
* **Square ball**: an attacker standing inside the opponent's small rectangle (14 m x 4.5 m)
  before an open-play ball enters cannot play it; doing so gives a free out from the 13 m
  line (GAA Rule 4.18).
* **Tackle**: a tackle from behind, or over the shoulder, is a free to the ball carrier.
* **Hand pass** uses a fist action; the rules engine releases the ball on the
  contact frame from its authoritative flight origin.
* **Ball on the ground** is lifted with the foot (pick-up action); a hand scoop off the ground is never used.
* **Kick-out** from the 20 m line by the keeper (distinct kit). The ball must travel beyond
  the 40 m arc, otherwise it's a free to the opposition. The opposition must be 13 m away and
  may contest it beyond the arc. Highlighted in yellow while pending.
* **Wide** gives a kick-out. Defender plays it over his own endline: **45**. Over the sideline:
  **sideline kick** for the other team.
* **Frees** for fouled tackles, with a deliberate run-up kick. *Solo & Go* (tap and play on) is
  allowed except inside the opposition 20 m line.
* **Penalty** for a foul in the large rectangle: off the ground from 11 m, only the keeper on
  the line, everyone else outside the 20 m / arc. The keeper may save.
* **Four back, three up**: each team keeps at least four in its own half, the goalkeeper included, and three outfield players in the other. A breach gives a free.
* Referee runs with play and signals frees and scores. Restarts and fouls show event text.

The advanced mark, kick-out mark, back-pass, dissent, advantage, cards,
early-movement offences at the throw-in (`GAME_EVENT_THROW_IN_FOUL`), extra
time (2 × 10 min), and 11 m penalty shootouts are implemented in `src/game.c`
and verified in `tests/core_tests.c`. See [RULES_AUDIT.md](RULES_AUDIT.md) for
the official GAA rule traceability matrix and accepted simplifications.

## Animation
`assets/models/gaelic_player.glb` holds the skinned player (52 bones) plus 97 clips: the original 32 and 65 additional Sprite Forge Meshy clips. The ball
(size 5, 22 cm) is attached to the hand bones while carrying. In a solo it drops to the foot
and comes back; in a bounce it goes to the ground ahead. Kicks and handpasses release on the
contact clock from the rules engine's flight origin. Clips cross-fade over 0.15 s.

| Source file | Clip | Used for |
|---|---|---|
| anim_idle | idle | standing, including an outfield player holding the ball |
| anim_run | run | running without the ball |
| anim_run_ball | run_ball | carrying the ball; also a bounce while he is moving |
| anim_keeper_ready | keeper_ready | goalkeeper's low set stance |
| anim_kick_run | kick_run | running drop punt, ground kick |
| anim_drop_kick | drop_kick | frees / sideline / 45 (run-up) |
| anim_kick_out | kick_out | keeper kick-out |
| anim_solo | solo | toe-tap solo |
| anim_hand_pass | hand_pass | hand pass, tackle (arm action), referee arm-out signal |
| anim_catch | catch | high fielding, referee arms-up signal |
| anim_pickup | pickup | ground pick-up |
| anim_dive_save / dive_high / dive_roll / get_up | dive_* | keeper saves (penalties) |

| anim_kick_place | kick_place | frees, penalties and kick-outs off the ground (placed ball) |
| anim_toe_lift | toe_lift | outfield toe-lift pick-up |
| anim_tackle_reach | tackle_reach | tackle (two-hand reach segment 0.45-1.15 s) |
| anim_hook / anim_head_hit | hook, head_hit | special move (straight red card) |
| anim_trip / anim_knocked_down | trip, knocked_down | the fouled player falls |
| anim_jog / anim_sidestep | jog, sidestep | slower movement, officials |
| anim_celebrate_jump | celebrate_jump | scorer celebration |
| anim_keeper_idle / keeper_high_catch / keeper_scoop | keeper_* | keeper stance and handling |
| anim_hit_react, stumble, pushed, solo_left | (in the GLB, spare) | for later |

The FBX files that are not in the GLB (run_stumble, toe_lift_left, idle_shuffle and the other
keeper dives) are kept in `assets/source/` for later use. Contact frames (foot for kicks, hand
for passes and hooks, head for head hits) are detected automatically from the bone motion,
so kicks release on the true contact frame.

## Assets
* `assets/source/` holds the original FBX files (renamed `anim_<skill>.fbx`), the skin
  texture `young_lightskinned_male_diffuse.png` and the eye texture `brown_eye.png`.
* **Players:** `assets/models/gaelic_player.glb` holds fifteen footballers generated with Meshy (fictional, owned) and stored in
  Sprite Forge (`sprite_forge/library_owned/src/meshy/fitted/squad52`), about 37k triangles each, on the game's 52-joint
  skeleton with all 97 clips. `assets/models/gaelic_player.parts` says which look and role (body, kit, boots, coat) each mesh has; the last two
  looks are the umpires in their white coats.
  Each player draws one look and the kit sheet is swapped per team. Rebuild with `python3 tools/build_sforge_players.py`
  (numpy only); `sprite_forge/tools/fit_squad52.py` fits the players themselves. Provenance is in
  `assets/models/MODEL_PROVENANCE.md`.
* **Kit sheets:** `python3 tools/paint_kit_sheets.py` paints `assets/textures/kit_*.png`.
* Nine imported Meshy clips are used for actions by default; `--no-meshy` keeps the original action clips. Their provenance is
  in `assets/models/meshy_clips.json`.
* `tools/convert_assets.sh` rebuilds the *animation clips* and the old MakeHuman model from the FBX files
  (needs FBX2glTF, python3, numpy and pillow). Afterwards run `build_sforge_players.py --base` on
  its output to put the footballers back on the new clips.
* `tools/modelview.c` renders a player GLB with the game's own shaders: turntable, close-ups, wireframe,
  animation strips and all kits.
* `assets/textures/` holds the kits: home, away, two keeper kits, referee, and umpire (long
  white coat).

`legacy/` keeps the original prototype sources for reference. The rules engine now lives in
`src/game.c`.
`./gaelic_football --screenshots` runs scripted scenes and writes `v3_*.png`.
`--demo` lets the computer play your team.

Performance budgets (`shared/arena_motion/budget_targets.json`), quality tiers (`shared/gaa/gaa_render_tier.h`), real-device GPU rules, and the PR CI evidence contract are documented in `docs/architecture/CI_EVIDENCE_CONTRACT.md`.

## Deterministic AI-vs-AI match recording (#1030)

A committed `--record-match` path is included in `src/main.c` and runs on the software `PLATFORM_MEMORY` (`rlsw`) raylib build so recordings reproduce on a headless checkout (no X11/GPU needed). Same seed and simulation config reproduce byte-identical `simTraceSha256` and `eventTraceSha256` across capture fps, wall-clock delays and camera policy; each manifest reports simulated seconds separately from actual encoded FPS and unique decoded-frame cadence, never sets `humanReviewApproved: true`, and fails explicitly (`complete:false`, non-empty `missing[]`, exit 1) on failure or safety ceilings.

Build and run from a clean checkout (from repo root, then game directory):

```bash
python3 tools/build_match_recorder_c.py --work-dir /tmp/cg_match_recorder --ffmpeg ffmpeg
cd Gaelic_Football_3d
FFMPEG=ffmpeg /tmp/cg_match_recorder/bin/gaelic_football_rlsw \
  --record-match /tmp/gf_match.mp4 \
  --record-seconds 60 --record-fps 15 \
  --record-width 1280 --record-height 720 \
  --seed 20261030 --record-camera legacy \
  --record-contact-sheet --record-frames /tmp/gf_stills
```

Full flags, defaults, duration/tick semantics, exit codes and contract tests are documented in [`docs/MATCH_RECORDING.md`](../docs/MATCH_RECORDING.md).
