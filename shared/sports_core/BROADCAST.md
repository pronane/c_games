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

## What this does not do

- It does not make the pictures look like broadcast. It chooses shots; whether a shot is
  a good one is a human judgement, and the acceptance on #705 is a human acceptance.
- It is not a tracker. There is no smoothing, no prediction and no operator leaning on
  a joystick mid-cut; the shots are fixed placements around the ball.
- It says nothing about replay, lower-thirds or set-piece ceremony. Those are still open
  on #705, and this module is deliberately only the cut policy.
