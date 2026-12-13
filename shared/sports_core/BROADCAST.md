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

## What this does not do

- It does not make the pictures look like broadcast. It chooses shots; whether a shot is
  a good one is a human judgement, and the acceptance on #705 is a human acceptance.
- It is not a tracker. There is no smoothing, no prediction and no operator leaning on
  a joystick mid-cut; the shots are fixed placements around the ball.
- It says nothing about half-time and full-time sequences. Those are the last open piece
  of #705, and this file and its modules are deliberately only cuts, replay, the cards
  that name people and the set-piece caption.
