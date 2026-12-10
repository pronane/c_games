#!/usr/bin/env python3
"""Second implementation of the ball model in shared/sports_core/ball_physics.h (#781).

This is the language-agnostic claim made testable: the spec is written tightly
enough that an implementation outside C reproduces it bit for bit, not just
"close enough". Every intermediate value here is rounded to IEEE-754 binary32,
exactly as the C step does, and every frame in contracts/ball_physics_vectors.json
must match exactly - no epsilon.

    python3 shared/sports_core/tests/test_ball_physics_vectors.py
    python3 shared/sports_core/tests/test_ball_physics_vectors.py --rewrite-hint

A mismatch means one of three things: the C model changed without the vectors
being regenerated (`ball_physics_tests --write`), the spec in the header no
longer describes the C code, or this port drifted. All three are failures.
"""

from __future__ import annotations

import json
import math
import struct
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
VECTORS = ROOT / "shared/sports_core/contracts/ball_physics_vectors.json"
HEADER = ROOT / "shared/sports_core/ball_physics.h"

GRASS = 0
HARD = 1


def f32(value: float) -> float:
    """Round a Python float to binary32, the width every value in the model uses."""
    return struct.unpack("<f", struct.pack("<f", value))[0]


class F:
    """A binary32 float. Operators round after every operation, like the C code."""

    __slots__ = ("v",)

    def __init__(self, value: float | int) -> None:
        self.v = f32(float(value))

    def __add__(self, other: "F | float") -> "F":
        return F(self.v + _v(other))

    def __radd__(self, other: "F | float") -> "F":
        return F(_v(other) + self.v)

    def __sub__(self, other: "F | float") -> "F":
        return F(self.v - _v(other))

    def __rsub__(self, other: "F | float") -> "F":
        return F(_v(other) - self.v)

    def __mul__(self, other: "F | float") -> "F":
        return F(self.v * _v(other))

    def __rmul__(self, other: "F | float") -> "F":
        return F(_v(other) * self.v)

    def __truediv__(self, other: "F | float") -> "F":
        return F(self.v / _v(other))

    def __rtruediv__(self, other: "F | float") -> "F":
        return F(_v(other) / self.v)

    def __neg__(self) -> "F":
        return F(-self.v)

    def __float__(self) -> float:
        return self.v

    def __repr__(self) -> str:
        return f"F({self.v!r})"


def _v(value: "F | float") -> float:
    return value.v if isinstance(value, F) else f32(float(value))


def sqrtf(value: "F") -> F:
    return F(math.sqrt(value.v))


# 2*pi as a binary32: the tumble wrap subtracts this rather than calling fmod, so
# that C, Python and TypeScript land on the same bits.
TURN = F(6.28318530717958647692)


def fmaxf(a: float, b: F) -> F:
    return F(max(float(a), b.v))


class Params:
    def __init__(self, data: dict) -> None:
        self.gravity = F(data["gravity"])
        self.radius = F(data["radius"])
        self.drag_linear = F(data["drag_linear"])
        self.drag_quadratic = F(data["drag_quadratic"])
        self.magnus = F(data["magnus"])
        self.magnus_speed_gain = F(data["magnus_speed_gain"])
        self.magnus_altitude_min = F(data["magnus_altitude_min"])
        self.spin_decay = F(data["spin_decay"])
        self.roll_drag = F(data["roll_drag"])
        self.restitution = [F(data["restitution_grass"]), F(data["restitution_hard"])]
        self.friction = [F(data["friction_grass"]), F(data["friction_hard"])]
        self.spin_bounce = F(data["spin_bounce"])
        self.bounce_variation = F(data["bounce_variation"])
        self.min_bounce_speed = F(data["min_bounce_speed"])
        # #694: all three are inert at 1 / 0 / 0, which is what the twelve cases
        # recorded before the oval existed carry.
        self.axis_ratio = F(data.get("axis_ratio", 1.0))
        self.tumble_rate = F(data.get("tumble_rate", 0.0))
        self.point_bounce = F(data.get("point_bounce", 0.0))


class Ball:
    def __init__(self, state: list) -> None:
        self.x, self.y, self.z, self.vx, self.vy, self.vz, self.spin = (F(v) for v in state[:7])
        self.in_flight = int(state[7])
        # Nine values per frame since #694: the eighth is the orientation.
        self.tumble = F(state[8]) if len(state) > 8 else F(0.0)

    def snapshot(self) -> list:
        return [self.x.v, self.y.v, self.z.v, self.vx.v, self.vy.v, self.vz.v, self.spin.v,
                self.in_flight, self.tumble.v]


def step(ball: Ball, p: Params, surface: int, dt: F, rng01: F) -> tuple[int, int]:
    """Transcription of sports_ball_step(), in the order the header specifies."""
    bounced = 0
    landed = 0
    restitution = p.restitution[surface]

    prev_x, prev_z, prev_vx, prev_vz = ball.x, ball.z, ball.vx, ball.vz

    # 1a. Orientation, only for an oval that is flying. area is exactly 1.0 for a
    #     sphere, so the drag line below stays the pre-#694 line for every ball
    #     that was already round.
    area = F(1.0)
    if p.axis_ratio.v > 1.0 and ball.in_flight:
        hs = sqrtf(ball.vx * ball.vx + ball.vz * ball.vz)
        ball.tumble = ball.tumble + p.tumble_rate * hs * dt
        while ball.tumble.v >= TURN.v:
            ball.tumble = ball.tumble - TURN
        while ball.tumble.v < 0.0:
            ball.tumble = ball.tumble + TURN
        sn = F(math.sin(ball.tumble.v))
        cs = F(math.cos(ball.tumble.v))
        area = sqrtf(cs * cs + p.axis_ratio * p.axis_ratio * sn * sn)

    # 2. Magnus
    if ball.in_flight and p.magnus.v != 0.0 and abs(ball.spin.v) > 0.001 and \
            ball.y.v >= p.magnus_altitude_min.v:
        hs = sqrtf(ball.vx * ball.vx + ball.vz * ball.vz)
        if hs.v > 0.001:
            accel = ball.spin * p.magnus
            if p.magnus_speed_gain.v > 0.0:
                speed = sqrtf(ball.vx * ball.vx + ball.vy * ball.vy + ball.vz * ball.vz)
                accel = accel * speed
            ball.vx = ball.vx + (-prev_vz) / hs * accel * dt
            ball.vz = ball.vz + prev_vx / hs * accel * dt
            ball.spin = ball.spin * fmaxf(0.0, F(1.0) - p.spin_decay * dt)

    # 3. Drag: linear, then quadratic, each only when its coefficient is positive
    if ball.in_flight and p.drag_linear.v > 0.0:
        k = p.drag_linear * dt
        ball.vx = ball.vx - ball.vx * k
        ball.vy = ball.vy - ball.vy * k
        ball.vz = ball.vz - ball.vz * k
    if ball.in_flight and p.drag_quadratic.v > 0.0:
        speed = sqrtf(ball.vx * ball.vx + ball.vy * ball.vy + ball.vz * ball.vz)
        if speed.v > 1e-6:
            k = p.drag_quadratic * area * speed * dt
            ball.vx = ball.vx - ball.vx * k
            ball.vy = ball.vy - ball.vy * k
            ball.vz = ball.vz - ball.vz * k

    # 4. Horizontal integration
    ball.x = ball.x + (prev_vx + ball.vx) * F(0.5) * dt
    ball.z = ball.z + (prev_vz + ball.vz) * F(0.5) * dt

    if ball.in_flight:
        # 5. Vertical integration
        next_y = ball.y + ball.vy * dt - F(0.5) * p.gravity * dt * dt
        if next_y.v <= p.radius.v:
            # 6. Ground contact
            disc = ball.vy * ball.vy + F(2.0) * p.gravity * fmaxf(0.0, ball.y - p.radius)
            t_land = (ball.vy + sqrtf(disc)) / p.gravity
            if t_land.v < 0.0:
                t_land = F(0.0)
            if t_land.v > dt.v:
                t_land = dt
            t_roll = dt - t_land
            drag_roll = fmaxf(0.0, F(1.0) - p.roll_drag * t_roll)
            roll_factor = t_roll * (F(1.0) + drag_roll) * F(0.5)
            ax = (ball.vx - prev_vx) / dt
            az = (ball.vz - prev_vz) / dt
            ball.x = prev_x + prev_vx * t_land + F(0.5) * ax * t_land * t_land + ball.vx * roll_factor
            ball.z = prev_z + prev_vz * t_land + F(0.5) * az * t_land * t_land + ball.vz * roll_factor
            vy_impact = ball.vy - p.gravity * t_land

            # 7. Bounce or absorb
            if restitution.v > 0.0 and abs(vy_impact.v) >= p.min_bounce_speed.v:
                e = restitution
                if p.bounce_variation.v > 0.0:
                    u = min(max(rng01.v, 0.0), 1.0)
                    e = restitution * (F(1.0) + p.bounce_variation * (F(2.0) * F(u) - F(1.0)))
                if e.v < 0.0:
                    e = F(0.0)
                if e.v > 0.98:
                    e = F(0.98)
                ball.vy = -vy_impact * e
                ball.vx = ball.vx * p.friction[surface]
                ball.vz = ball.vz * p.friction[surface]
                ball.spin = ball.spin * p.spin_bounce
                # The peel: the ground's impulse tilted by phi, so part of it
                # goes along the ground instead of all of it up.
                if p.axis_ratio.v > 1.0 and p.point_bounce.v != 0.0:
                    hs = sqrtf(ball.vx * ball.vx + ball.vz * ball.vz)
                    if hs.v > 1e-3:
                        two_tumble = F(2.0) * ball.tumble   # the f32 argument, as the C passes it
                        phi = p.point_bounce * F(math.sin(two_tumble.v))
                        rebound = ball.vy
                        along = rebound * F(math.sin(phi.v))
                        ball.vy = rebound * F(math.cos(phi.v))
                        ball.vx = ball.vx + along * (ball.vx / hs)
                        ball.vz = ball.vz + along * (ball.vz / hs)
                ball.y = p.radius
                ball.in_flight = 1
                bounced = 1
            else:
                ball.vx = ball.vx * drag_roll
                ball.vz = ball.vz * drag_roll
                ball.y = p.radius
                ball.vy = F(0.0)
                ball.spin = F(0.0)
                ball.in_flight = 0
                landed = 1
        else:
            ball.y = next_y
            ball.vy = ball.vy - p.gravity * dt
    else:
        # 8. Rolling
        drag = fmaxf(0.0, F(1.0) - p.roll_drag * dt)
        ball.vx = ball.vx * drag
        ball.vz = ball.vz * drag

    return bounced, landed


class BallPhysicsVectors(unittest.TestCase):
    """The recorded frames must be reproducible from the header's specification alone."""

    @classmethod
    def setUpClass(cls) -> None:
        cls.data = json.loads(VECTORS.read_text())
        cls.header = HEADER.read_text()

    def test_file_carries_the_model_version_the_header_declares(self):
        declared = None
        for line in self.header.splitlines():
            if line.startswith("#define SPORTS_BALL_MODEL_VERSION"):
                declared = int(line.split()[-1].rstrip("u"))
        self.assertIsNotNone(declared, "the header must define the model version")
        self.assertEqual(self.data["model_version"], declared,
                         "vectors are from a different model version; rerun "
                         "ball_physics_tests --write after checking the change was intended")

    def test_every_frame_matches_exactly(self):
        self.assertGreaterEqual(len(self.data["cases"]), 15)
        for case in self.data["cases"]:
            params = Params(case["params"])
            ball = Ball(case["initial"])
            dt = F(case["dt"])
            rng = F(case["rng01"])
            self.assertEqual(case["steps"], len(case["frames"]))
            with self.subTest(case=case["name"]):
                for index, frame in enumerate(case["frames"]):
                    bounced, landed = step(ball, params, case["surface"], dt, rng)
                    got = ball.snapshot() + [bounced, landed]
                    # [x, y, z, vx, vy, vz, spin, in_flight, tumble, bounced, landed]:
                    # everything but the two flags is a binary32.
                    want = [f32(v) if i != 7 else int(v) for i, v in enumerate(frame)]
                    want[9] = int(want[9])
                    want[10] = int(want[10])
                    self.assertEqual(got, want,
                                     f"{case['name']} frame {index} diverged; "
                                     f"got {got} want {want}")

    def test_cases_cover_drag_spin_and_both_magnus_models(self):
        cases = self.data["cases"]
        quadratic = [c for c in cases if c["params"]["drag_quadratic"] > 0.0]
        linear = [c for c in cases if c["params"]["drag_linear"] > 0.0]
        coupled = [c for c in cases if c["params"]["magnus_speed_gain"] > 0.0]
        constant = [c for c in cases if c["params"]["magnus_speed_gain"] == 0.0]
        spinning = [c for c in coupled if any(f[6] != 0.0 for f in c["frames"])]
        self.assertTrue(quadratic, "no case exercises quadratic drag")
        self.assertTrue(linear, "no case exercises the linear drag both games shipped")
        self.assertTrue(coupled and spinning, "no case exercises the speed-coupled Magnus")
        self.assertTrue(constant, "no case keeps the shipped constant-acceleration Magnus")

    def test_cases_cover_both_balls_and_both_behaviours(self):
        names = " ".join(case["name"] for case in self.data["cases"])
        self.assertIn("gaelic_", names)
        self.assertIn("hurling_", names)
        self.assertIn("aussie_", names)
        # At least one case has to actually bounce, or the bounce code is untested.
        bounced = any(frame[9] == 1 for case in self.data["cases"] for frame in case["frames"])
        self.assertTrue(bounced, "no recorded case bounces")
        # ... and at least one has to land and roll, or the absorb path is untested.
        landed = any(frame[10] == 1 for case in self.data["cases"] for frame in case["frames"])
        self.assertTrue(landed, "no recorded case lands and rolls")

    def test_cases_cover_the_oval(self):
        """#694: the oval rules need a case of their own, or they are untestable."""
        cases = self.data["cases"]
        oval = [c for c in cases if c["params"]["axis_ratio"] > 1.0]
        self.assertTrue(oval, "no case flies an oval")
        tumbling = [c for c in oval if c["params"]["tumble_rate"] > 0.0]
        self.assertTrue(tumbling, "no oval case tumbles")
        peeled = [c for c in oval if c["params"]["point_bounce"] > 0.0]
        self.assertTrue(peeled, "no oval case can peel off a shoulder")
        # A sphere must record a tumble of exactly zero: that column is what
        # proves the oval rules stayed switched off for every round ball.
        spheres = [c for c in cases if c["params"]["axis_ratio"] <= 1.0]
        self.assertTrue(spheres)
        for case in spheres:
            for frame in case["frames"]:
                self.assertEqual(frame[8], 0.0, f"{case['name']} gave a sphere a tumble")


def main() -> int:
    if "--rewrite-hint" in sys.argv:
        print("Regenerate with:")
        print("  cc -std=c99 -Ishared/sports_core shared/sports_core/tests/ball_physics_tests.c \\")
        print("     shared/sports_core/ball_physics.c -lm -o /tmp/ball_physics_tests")
        print("  /tmp/ball_physics_tests --write shared/sports_core/contracts/ball_physics_vectors.json")
        return 0
    unittest.main(argv=[sys.argv[0]])


if __name__ == "__main__":
    raise SystemExit(main())
