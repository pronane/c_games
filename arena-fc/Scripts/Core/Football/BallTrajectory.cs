using System;
using System.Collections.Generic;
using System.Numerics;
using ArenaFC.Core;

namespace ArenaFC.Core.Football;

public readonly struct BallSample
{
    public readonly float Time;
    public readonly Vector3 Position;
    public readonly Vector3 Velocity;
    public BallSample(float time, Vector3 position, Vector3 velocity)
    {
        Time = time;
        Position = position;
        Velocity = velocity;
    }
}

/// <summary>
/// Deterministic short-horizon ball predictor. Mirrors the authoritative
/// MatchEngine ball integration closely enough for AI/animation decisions, but
/// is never authoritative.
/// </summary>
public sealed class BallTrajectory
{
    public const float Dt = 1f / 60f;

    // Samples are integrated on demand: most callers read the first few tenths of a
    // second (At(0.35), the earliest intercept), so a 2.5 s prediction used to integrate
    // 150 steps to answer a question about the first 20.  Every sample is computed by the
    // same Step sequence, in order, so values are identical to integrating them all up front.
    private readonly List<BallSample> _samples = new();
    private int _steps;
    private Vector3 _p, _v, _s, _r;
    private bool _raining;
    private float _windX, _windZ;

    /// <summary>All samples (forces the whole horizon to be integrated).</summary>
    public List<BallSample> Samples { get { Fill(_steps); return _samples; } }
    /// <summary>Number of samples over the horizon (start sample included).</summary>
    public int Count => _steps + 1;
    /// <summary>Sample i (0 = start, i * Dt seconds ahead), integrated if not yet.</summary>
    public BallSample this[int i] { get { Fill(i); return _samples[i]; } }

    private void Fill(int index)
    {
        if (index > _steps) index = _steps;
        while (_samples.Count <= index)
        {
            Step(ref _p, ref _v, ref _s, ref _r, Dt, _raining, _windX, _windZ);
            _samples.Add(new BallSample(_samples.Count * Dt, _p, _v));
        }
    }

    /// <summary>
    /// Base-flight prediction using Step() physics only. Excludes post-Step match events:
    /// post/crossbar/keeper/boundary/goal collisions and knuckleball RNG wobble.
    /// Use for short-horizon AI/animation decisions; never authoritative.
    /// </summary>
    public static BallTrajectory Predict(Vector3 pos, Vector3 vel, Vector3 spin,
        float horizonSeconds, bool raining = false, float windX = 0f, float windZ = 0f, Vector3? roll = null)
    {
        var t = new BallTrajectory();
        t._r = roll ?? RollingSpinFor(vel);
        float h = Math.Clamp(horizonSeconds, 0f, 5f);
        t._steps = Math.Max(1, (int)MathF.Ceiling(h / Dt));
        t._p = pos; t._v = vel; t._s = spin;
        t._raining = raining; t._windX = windX; t._windZ = windZ;
        t._samples.Add(new BallSample(0f, pos, vel));
        return t;
    }

    public BallSample At(float seconds)
    {
        var first = this[0];
        if (seconds <= first.Time) return first;
        for (int i = 1; i <= _steps; i++)
        {
            var b = this[i];
            if (b.Time < seconds) continue;
            var a = _samples[i - 1];
            float span = MathF.Max(0.0001f, b.Time - a.Time);
            float u = Math.Clamp((seconds - a.Time) / span, 0f, 1f);
            return new BallSample(seconds, Vector3.Lerp(a.Position, b.Position, u), Vector3.Lerp(a.Velocity, b.Velocity, u));
        }
        return this[_steps];
    }

    public bool TryFirstGroundedBelow(float maxHeight, out BallSample sample)
    {
        for (int i = 0; i <= _steps; i++)
        {
            var s = this[i];
            if (s.Position.Y <= maxHeight)
            {
                sample = s;
                return true;
            }
        }
        sample = default;
        return false;
    }

    public bool TryInterceptXZ(Vector3 origin, float maxSpeed, float acceleration, out BallSample sample, float minT = 0f, Vector3 currentVelocity = default)
    {
        sample = default;
        bool found = false;
        float bestT = float.MaxValue;
        for (int i = 0; i <= _steps; i++)
        {
            var s = this[i];
            if (s.Time < minT) continue;
            float tReach = PlayerPerception.TimeToReach(origin, currentVelocity, s.Position, maxSpeed, acceleration);
            if (tReach <= s.Time + 0.03f && s.Time < bestT)
            {
                bestT = s.Time;
                sample = s;
                found = true;
                // Samples are in time order, so the first reachable one is the earliest:
                // nothing later can beat it (this loop used to scan the whole horizon).
                break;
            }
        }
        return found;
    }

    /// <summary>Shell-ball moment of inertia as a fraction of m r^2 (a football is a
    /// thin pressurised shell: I = 2/3 m r^2).</summary>
    public const float InertiaFactor = 2f / 3f;
    /// <summary>Sliding friction coefficient, ball on dry grass.</summary>
    public const float SlideFriction = 0.40f;
    /// <summary>Bounce restitution (vertical) on grass.</summary>
    public const float Restitution = 0.48f;
    /// <summary>Spin about the vertical axis decays on the ground at this rate (1/s).</summary>
    public const float GroundYawSpinDecay = 3f;

    /// <summary>Angular velocity (rad/s) of a ball rolling without slipping at
    /// ground velocity <paramref name="vel"/>: v = r (w x up), so w = (up x v) / r.</summary>
    public static Vector3 RollingSpinFor(Vector3 vel)
        => new Vector3(vel.Z, 0f, -vel.X) * (1f / Mx.BallRadius);

    /// <summary>Velocity of the ball's contact point with the ground (zero when rolling).</summary>
    public static Vector3 ContactSlip(Vector3 vel, Vector3 roll)
        => new Vector3(vel.X - Mx.BallRadius * -roll.Z, 0f, vel.Z - Mx.BallRadius * roll.X);

    /// <summary>
    /// Authoritative core ball integration: gravity, Magnus, optional knuckleball
    /// wobble, drag, wind, bounce with friction, skid-to-roll and rolling resistance.
    /// <paramref name="spin"/> is the aerodynamic (curve) spin that drives Magnus;
    /// <paramref name="roll"/> is the ball's physical angular velocity in rad/s, which
    /// ground contact couples to its velocity (and which the view draws).
    /// Does not apply collisions, goals, saves or out-of-bounds — those are sim-only.
    /// </summary>
    public static void Step(ref Vector3 pos, ref Vector3 vel, ref Vector3 spin, ref Vector3 roll, float dt,
        bool raining, float windX, float windZ, Func<float>? randomSigned = null)
    {
        Vector3 v = vel;
        v.Y += Mx.Gravity * dt;
        // Magnus effect from spin (side curve + dip).
        v += Vector3.Cross(spin, v) * (.055f * dt);
        // Knuckleball wobble for power shots (sim-only; predictor omits RNG).
        if (randomSigned != null && spin.LengthSquared() < 0.1f && v.Length() > 20f)
        {
            v.X += randomSigned() * 0.5f * dt;
            v.Z += randomSigned() * 0.5f * dt;
        }
        // Ball drag: air resistance proportional to velocity squared.
        float speed = v.Length();
        float dragCoeff = 0.0035f;
        if (raining) dragCoeff *= 1.5f;
        v -= v * (dragCoeff * speed * dt);
        // Wind: lateral force on airborne ball (matches MatchEngine.BallPhysics).
        if (pos.Y > Mx.BallRadius + 0.5f)
        {
            v.X += windX * dt * 0.5f;
            v.Z += windZ * dt * 0.5f;
        }
        bool airborne = v.Y > 0f || pos.Y > Mx.BallRadius + .05f;
        if (airborne)
        {
            v *= 1f - .045f * dt;
            roll *= 1f - .05f * dt; // air barely slows a spinning ball
        }
        pos += v * dt;

        if (pos.Y < Mx.BallRadius)
        {
            pos.Y = Mx.BallRadius;
            float mu = raining ? SlideFriction * .7f : SlideFriction;
            float k = 1f + 1f / InertiaFactor; // slip changes this much per unit linear impulse
            if (v.Y < 0f)
            {
                // Bounce: the normal impulse (1+e)|vy| allows a friction impulse of at
                // most mu times that, which drags the contact point towards rolling.
                float jn = (1f + Restitution) * -v.Y;
                v.Y = -v.Y * Restitution;
                ApplyFriction(ref v, ref roll, mu * jn, k);
            }
            if (MathF.Abs(v.Y) < .45f) v.Y = 0f;
            if (v.Y == 0f)
            {
                Vector3 slip = ContactSlip(v, roll);
                float slipSpeed = slip.Length();
                if (slipSpeed > .05f)
                {
                    // Skidding: sliding friction slows the ball and spins it up (or
                    // kills backspin) until the contact point stops slipping.
                    ApplyFriction(ref v, ref roll, mu * -Mx.Gravity * dt, k);
                }
                else
                {
                    // Rolling: speed-proportional drag plus constant rolling resistance
                    // (grass deforming under the ball), then spin matches speed exactly.
                    float flat = MathF.Sqrt(v.X * v.X + v.Z * v.Z);
                    float resist = MatchEngine.RollResistance * (raining ? .85f : 1f);
                    float next = MathF.Max(0f, flat * (1f - MatchEngine.RollDrag * dt) - resist * dt);
                    float f = flat > 1e-4f ? next / flat : 0f;
                    v.X *= f; v.Z *= f;
                    float yaw = roll.Y;
                    roll = RollingSpinFor(v);
                    roll.Y = yaw;
                }
                roll.Y *= MathF.Max(0f, 1f - GroundYawSpinDecay * dt);
            }
            spin *= MathF.Max(0f, 1f - 2f * dt);
        }
        vel = v;
    }

    /// <summary>Back-compatible overload: a ball whose roll is not tracked is assumed
    /// to be rolling cleanly (no skid).</summary>
    public static void Step(ref Vector3 pos, ref Vector3 vel, ref Vector3 spin, float dt,
        bool raining, float windX, float windZ, Func<float>? randomSigned = null)
    {
        Vector3 roll = RollingSpinFor(vel);
        Step(ref pos, ref vel, ref spin, ref roll, dt, raining, windX, windZ, randomSigned);
    }

    /// <summary>Friction at the contact point: a linear impulse (per unit mass) of at most
    /// <paramref name="maxImpulse"/> against the slip, and the matching torque. Never
    /// overshoots past rolling.</summary>
    private static void ApplyFriction(ref Vector3 v, ref Vector3 roll, float maxImpulse, float k)
    {
        Vector3 slip = ContactSlip(v, roll);
        float s = slip.Length();
        if (s < 1e-5f || maxImpulse <= 0f) return;
        float j = MathF.Min(maxImpulse, s / k);
        Vector3 dir = slip / s;
        v.X -= j * dir.X; v.Z -= j * dir.Z;
        // torque = (-r up) x F, dw = torque / I = (j / (c r)) (up x dir)
        float w = j / (InertiaFactor * Mx.BallRadius);
        roll.X += w * dir.Z;
        roll.Z -= w * dir.X;
    }
}
