# Broadcast direction

Television does not leave the camera on one wide shot. It cuts: a goal is seen from
behind the posts, a card from beside the referee, a high catch tight on the player who
won it. That is a **policy** — which event earns which shot, how long the shot holds,
and when a cut would be too soon — and a policy is something that can be written down
and tested, unlike "make it feel like television".

`broadcast_director.c` is that policy and nothing else. It has no camera and no
renderer: a game maps its own event vocabulary onto `BcEventKind`, asks what to show,
and puts its camera there. The judgement lives here with tests; the geometry, which
differs per sport, stays in the game.

## The decision table

| Event kind | Examples in hurling | Shot | Holds |
|---|---|---|---|
| `BC_EVENT_GOAL` | goal | behind the posts | 4.0 s |
| `BC_EVENT_CARD` | yellow / black / red / second yellow | referee and player | 3.5 s |
| `BC_EVENT_SCORE` | point | low on the goal line | 3.0 s |
| `BC_EVENT_WIDE` | wide, off the woodwork | low on the goal line | 3.0 s |
| `BC_EVENT_SAVE` | keeper save, penalty saved, block down | low on the goal line | 3.0 s |
| `BC_EVENT_SET_PIECE` | free, puck-out, 65, sideline, penalty | high and side-on | 2.5 s |
| `BC_EVENT_CONTEST` | high catch, hook, air bat, breaking ball | tight on the player | 2.0 s |

Priority, highest first: goal, card, goal line, close, wide. A goal may interrupt a
shot that is already on screen; a free may not.

## The rules, in order

1. A cut happens only when allowed — never in replay, never in training, never while a
   capture script owns the camera — and only once the current cut has been on screen
   for `BC_MIN_GAP` (2 s), unless the new shot is strictly higher priority and
   `BC_INTERRUPT_GAP` (0.6 s) has passed.
2. An event asking for the shot already on screen is not a cut. Two points in a row do
   not pin the camera to the goal line.
3. When a hold runs out the director returns `BC_SHOT_PLAY` and the game's own camera
   takes the picture back.
4. Refusals are counted. A run can say how often the director chose *not* to cut, not
   only what it showed.

## In the hurling game

`updateCamera` asks the director first; `directorCamera()` places the chosen shot and
every cut is a hard cut, because a cut that eases in is a pan. `onGameEvent` offers
every event it sees, and the director logs each decision:

```
DIRECTOR cut shot=behind-goal event=goal hold=4.0 cuts=1
DIRECTOR keep shot=behind-goal event=set-piece refused=1
```

Direction is on by default for an AI-vs-AI (demo) match, because that is watched rather
than played, and off in a played match — a director that takes the camera away from the
player is a bug, not a feature. `F8` toggles it.

`./hurling_3d --shot-director DIR` photographs the result: it fires one event per shot
through the same `onGameEvent` call the match uses and writes a PNG two frames after
each cut. That is evidence of the presentation path, not a mock of it.

## In the gaelic football game

The same policy, a different vocabulary. `Gaelic_Football_3d/src/main.c` maps its own
events onto `BcEventKind` and supplies its own camera geometry; the shared module sees
none of it. That mapping is the whole of requirement six - the rule that "a goal outranks
a wide" is shared, the fact that a two-pointer from outside the arc counts as the score
that changes the game is the sport's:

| Gaelic football event | Shared kind |
|---|---|
| goal, two-pointer (outside the arc) | `BC_EVENT_GOAL` |
| point | `BC_EVENT_SCORE` |
| wide, off the post | `BC_EVENT_WIDE` |
| keeper save, penalty saved | `BC_EVENT_SAVE` |
| yellow / black / red / second yellow / black+penalty | `BC_EVENT_CARD` |
| free, foul, kick-out, 45, sideline, penalty, throw-in, square ball, four steps, double bounce, advantage called back, dissent | `BC_EVENT_SET_PIECE` |
| high field, advanced mark, kick-out mark, breaking ball, tackle | `BC_EVENT_CONTEST` |

Direction is on by default for an AI-vs-AI (`--demo`) match and off in a played one;
`F8` toggles it. `./gaelic_football --shot-director DIR` photographs a goal, a black
card, a high catch and a point through the same `onGameEvent` call the match uses, and
CI checks the log for each cut by name.

The cards name the people: a scorer (the last player who released the ball, because
`event_team` is the kick-out side), a player booked - the sin bin card says so - and a
substitution. A two-pointer from outside the arc gets its own card.
`./gaelic_football --shot-lower DIR` photographs a card mid-slide, the same card
settled, a yellow card, and a substitution fired while the yellow card is still on
screen: the takeover is a rule of `lower_third.c`, so it gets a picture.

Restarts and breaks follow the same division. The hold a caption earns is the shared
schedule's (a penalty is the longest, because it is the one a viewer expects to see the
taker walk up to); what a restart is *called* is the sport's — a football caption says
**KICK-OUT** and **45**, not PUCK-OUT and 65. `sp_end` is called when the sim says the
ball was struck, never the other way round. The half-time and full-time sequences are
`period_break.c`'s schedule and computed headline; the old summary panel stands down
while a sequence owns the screen and comes back afterwards to read at leisure.
`./gaelic_football --shot-setpiece DIR` photographs each of the six restarts fully up
and waits for it to leave; `--shot-breaks DIR` photographs each sequence at its first
beat and with every line, timed against the schedule's own beats rather than frame
numbers.

## Instant replay

The ring buffer records the last 210 frames of match state; what a viewer reads is the
presentation around it, which is `replay_presentation.c`:

- **Three angles**, cycled by the automatic cut every 1.8 s of wall time: behind the
  posts, low on the touchline, high and wide. The cut counts wall time, not replay time,
  so a slow-motion replay does not spend four times as long on each angle.
- **Slow motion** at x1, x0.5 and x0.25, opening at x0.5 — the replay clock advances at
  the chosen speed, so x0.25 is fourteen seconds of wall time for 3.5 s of match.
- **The operator owns the angle** once they pick one: the automatic cut stands down
  rather than fighting for the camera, and handing it back restarts the timer instead of
  firing at once.
- A change of angle is a **cut**, not a pan. Easing inside an angle is fine; swinging
  fifty metres through the stands between two angles is not.

Keys during a replay: `R` speed, `V` angle, `B` hand the angle back, `Space` skip.

`./hurling_3d --shot-replay DIR` plays two seconds of hurling, replays it, and
photographs one frame per angle plus one at quarter speed with the angle locked.

## Lower-thirds

A broadcast names people, and the card that does it is a timing envelope with content in
it, so it is `lower_third.c`:

- **Envelope**: slides in over 0.35 s, holds 3.2 s, slides out over 0.45 s, then stops
  existing and the content is cleared. `lt_envelope` is monotonic in each phase, so a card
  never flickers mid-slide, and `lt_visible` is "there is a card" from the first frame -
  the envelope says how far in it has come.
- **A later card takes the screen at once** rather than queueing: on television the event
  the viewer has not seen is the one worth showing, and two cards in a queue is how a
  score gets named three seconds after the restart.
- Text is copied with `snprintf`, so an over-long name truncates inside the buffers
  instead of overrunning a HUD string.

In the game, a goal, point, yellow/black/red card, second yellow and substitution each
raise a card: the player's number and name, what happened and for whom, the county's
colour as the accent bar, and their current score in the corner. Every card logs
`LOWER title="..." sub="..." shown=N`.

`./hurling_3d --shot-lower DIR` photographs one card mid-slide, the same card settled, a
yellow card, and a substitution fired while that card is still up.

## Set pieces

Each restart gets its moment, and the moment is a duration, so it is `set_piece.c`:

- **Puck-out 1.6 s, free 2.0, 65 2.2, sideline 2.0, penalty 3.0, throw-in 2.4** - a
  penalty is the longest because it is the one a viewer expects to see the taker walk up
  to, and a throw-in opens a half.
- The caption fades in over a fifth of the hold and out over the last fifth, carries the
  taker's number and name and the county's colour, and shows a bar for how long it has
  left.
- **It never gates the ball.** `sp_end` is called when the simulator says the ball was
  struck, so the caption can be shorter than its hold but never longer; the presentation
  layer reads the restart state and does not write it. That is the line that keeps "the
  replay and the overlays changed nothing" true.

`./hurling_3d --shot-setpiece DIR` photographs all six, spaced far enough apart that each
also leaves before the next one begins.

## Half-time and full-time

The break panel used to be one block of text for 3.5 seconds. A sequence is a schedule, and
`period_break.c` owns it:

- **Half-time 6 s** (in 0.5, hold 4.5, out 1.0) and **full-time 9 s** (in 0.6, hold 7.4,
  out 1.0): the result is what a viewer stayed for, so it gets the longer read.
- Six lines arrive 0.35 s apart - title, home score, away score, headline, cards, and the
  note ("Second half to come", "Cork win!", "Match drawn") - and a line is never visible
  before its own start.
- **The headline is computed**, not typed: "Cork lead by 2 points", "Level at half-time on
  7 points", "No score yet". Those are asserts in the tests.
- The sequence clears itself when its time is up, and the permanent full-time summary panel
  is what remains afterwards for reading the cards and the fouls.
- Nothing here resumes the match. The whistle and the clock are the game's; this is a
  picture of the break, drawn over a dimmed pitch.

`./hurling_3d --shot-breaks DIR` photographs a break with only its first line up, the same
break complete, and the full-time sequence twice.

## One continuous passage

Stills cannot show a cut, a replay and a caption arriving in sequence, so there is a mode
for that: `--broadcast-demo` plays a real match with the director cutting, automatic replays
after scores, the cards and the restart captions, and the control legend hidden because it is
a broadcast and not a screenshot. CI records it with ffmpeg over the X server, keeps the mp4
in the `hurling-motion-review` artifact, and publishes a twelve-frame storyboard through the
same annotation transport the stills use. The mode logs what it showed at the end
(`BROADCAST demo end ... cuts= replays= cards= restarts=`), so the run's own record says
whether the passage contained the things the acceptance asks for.

## What it costs

The presentation is a per-frame logic cost, not a rendering one: a cut policy, a replay
clock, three caption schedules and the strings they build when an event fires. Measured with
the same calls in the same order the game makes them, over 200,000 frames:

```
presentation cost: 0.098 us/frame over 200000 frames      (CI runner)
  replay requested: 0.023 us/frame, captions and breaks: 0.027 us/frame
  budget: 50.0 us/frame (0.30% of a 16.6 ms frame)
```

The sandbox that wrote this measured 0.12-0.16 us/frame; the order of magnitude is the
claim, not the last digit.

That is a thousandth of one percent of a 60 Hz frame, on the CI machine, with an event every
90 frames and a replay in progress one frame in seven. `make -C Hurling_3d presentation-cost`
reproduces it and fails above 50 us/frame, which is the point of the number: it is a
measurement with a guard, not a claim. What it does **not** cover is the drawing of the
overlays - those are a handful of rectangles and a line of text each, and the `--bench`
frame-time benchmark is where rendering cost belongs.

## What this does not do

- It does not make the pictures look like broadcast. It chooses shots; whether a shot is
  a good one is a human judgement, and the acceptance on #705 is a human acceptance.
- It is not a tracker. There is no smoothing, no prediction and no operator leaning on
  a joystick mid-cut; the shots are fixed placements around the ball.
- It says nothing about the commentary, the scorebug or the crowd. Those predate #705 and
  are the game's, not this presentation layer's.

## Both sports, no shared rule leakage

The layer presents sport words; it never invents them. Each game supplies its own vocabulary
from its own rules, and the shared modules stay ignorant of both codes (this is the req-6
contract of #695):

- **Hurling / Gaelic football** (`shared/sports_core/set_piece.h`, `period_break.h`): the
  ceremony carries no names — the game maps its own (`spTitleFor`: SP_PUCK_OUT→"KICK-OUT",
  SP_65→"45"; gaelic draws its own KICK-OUT/45/FREE/SIDELINE/PENALTY/THROW-IN table and its
  own cards line). Restart enums come from the game's rules header, not the presentation.
- **Aussie rules** (`aussies_rules_3d`): the game's event stream carries its own words
  (goal/behind/mark/free/rush/stoppage/quarterEnd/siren); `BroadcastDirector` maps them to
  cards and cuts, the score bug shows the game's own interchange rotations
  (`formatInterchange`), and the siren is presented by the game's clock rule: folded into
  the score card when a score beats it, "THE FINAL SIREN" at full time. No shared module
  knows what a behind is.

This contract is machine-checked, not just documented:
`tests/check_no_rule_leakage.py` (run from the repo root, in `make test` for both C games
and in CI) proves the shared presentation modules include only each other and the C
standard library, that `broadcast_director`'s public surface takes only policy state,
neutral events and time, and that each game's director is fed from its own event stream;
`tests/broadcast_director_tests.c` runs one passage of play through two sports'
vocabularies and asserts the shared policy makes identical decisions from both; and
`aussies_rules_3d/tests/presentationIsolation.spec.ts` proves the aussie director imports
no simulation engine. If a future change leaks a rule into the shared layer, these fail.

A continuous passage is recorded, not claimed: each game's `--broadcast-demo` plays a real
match with the director cutting live (hurling for #705, gaelic football for #695), CI
grabs it with ffmpeg and publishes a storyboard beside the mp4, and the run record counts
the cuts, replays, cards and restarts the passage actually showed.
