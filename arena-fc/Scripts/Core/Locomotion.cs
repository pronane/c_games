// Arena FC - player locomotion: how velocity follows the wanted velocity (#348).
//
// The old rule moved velocity towards the target at a constant 12-18 m/s^2 in any direction: a player
// hit a sprint in about half a second and swung round a 90-degree turn at full pace on a smooth arc.
// Real players (and FC 25's, a little quicker) accelerate hard from a standstill and less and less
// near top speed, brake harder than they accelerate, and can only pull so much sideways at pace -
// a sharp change of direction at speed is a plant: brake, then go.
//
// Pure and deterministic (MatchEngine.MovePlayer calls it once per player per tick).
using System;
using System.Numerics;

namespace ArenaFC.Core;

public struct LocomotionLimits
{
    /// <summary>Forward acceleration from a standstill (m/s^2).</summary>
    public float AccelPeak;
    /// <summary>Speed at which forward acceleration has tapered to AccelMin (m/s).</summary>
    public float TaperSpeed;
    /// <summary>Forward acceleration left near top speed (m/s^2).</summary>
    public float AccelMin;
    /// <summary>Braking along the direction of travel (m/s^2).</summary>
    public float Brake;
    /// <summary>Sideways (turning) acceleration the studs hold (m/s^2).</summary>
    public float Grip;
}

public static class Locomotion
{
    /// <summary>FC 25 pace: top speed while sprinting / pressing, as a share of the player's MaxSpeed.  Measured
    /// on eFootball 27 and FC 25 radar footage (Tools/footage_movement.py, 20-22 Dec): the top 1% of speeds is
    /// 7.8 m/s in both; ours was 9.2 with 1.42 / 1.12.</summary>
    /// <summary>A tackle lunge's acceleration from the first step (m/s^2), whatever the running limits.</summary>
    public const float LungeAccel = 16f;

    public const float Fc25SprintBoost = 1.25f, Fc25PressBoost = 1.05f;

    /// <summary>The limits for a player: pace profile, human or AI, what he is doing, his build.</summary>
    public static LocomotionLimits For(PaceProfile pace, bool human, bool sprint, bool pressing, bool dribbling, Archetype archetype,
                                       bool keeper = false)
    {
        bool fc25 = pace == PaceProfile.Fc25;
        // Stage 3 measured outfield running on the radar; a keeper's set and spring is footwork, not a run, and keeps the
        // earlier FC 25 limits (central long shots are saved >= 85% - the #354 shot matrix)
        if (fc25 && keeper)
            return Scale(new LocomotionLimits { AccelPeak = 13f, TaperSpeed = 10.5f, AccelMin = 1.6f, Brake = 13f, Grip = 12f },
                         human, sprint, pressing, dribbling, archetype);
        var l = new LocomotionLimits
        {
            // FC 25: 0-7 m/s in ~1.1 s; real football ~1.6 s (elite 0-10 m in ~1.8 s)
            AccelPeak = fc25 ? 5.4f : 8f,
            TaperSpeed = fc25 ? 7.5f : 10f,
            AccelMin = fc25 ? 2.8f : 1.1f,
            Brake = fc25 ? 10f : 10f,
            Grip = fc25 ? 12.5f : 9f,
        };
        return Scale(l, human, sprint, pressing, dribbling, archetype);
    }

    static LocomotionLimits Scale(LocomotionLimits l, bool human, bool sprint, bool pressing, bool dribbling, Archetype archetype)
    {
        if (human) { l.AccelPeak *= 1.15f; l.Brake *= 1.1f; l.Grip *= 1.1f; }   // the pad answers a touch quicker
        // a sprint is all-out from the first step; a run builds up more gently
        if (sprint) { l.AccelPeak *= 1.2f; l.TaperSpeed *= 1.15f; }
        else l.AccelPeak *= .85f;
        if (pressing) { l.AccelPeak *= 1.2f; l.Brake *= 1.15f; l.Grip *= 1.15f; }   // a presser is set, on his toes, mirroring the carrier
        if (dribbling) { l.Grip *= .9f; l.Brake *= .9f; }                           // the ball has to come too
        float build = archetype switch { Archetype.Explosive => 1.12f, Archetype.Lengthy => .9f, _ => 1f };
        l.AccelPeak *= build; l.Grip *= build;
        return l;
    }

    /// <summary>One tick: velocity towards the wanted velocity within the limits.  The change is split
    /// along and across the current direction of travel; along it, speeding up is limited by the
    /// tapering acceleration and slowing down by braking; across it, by grip.  Near a standstill
    /// there is no direction of travel yet and the player simply accelerates towards the target.</summary>
    public static Vector3 Step(Vector3 vel, Vector3 target, float dt, in LocomotionLimits l)
    {
        vel.Y = 0; target.Y = 0;
        float speed = vel.Length();
        Vector3 dv = target - vel;
        if (dv.LengthSquared() < 1e-8f) return target;
        float accelNow = MathF.Max(l.AccelMin, l.AccelPeak * (1f - MathF.Min(1f, speed / MathF.Max(.1f, l.TaperSpeed))));
        if (speed < .6f)
        {
            float m = accelNow * dt;
            float len = dv.Length();
            return len <= m ? target : vel + dv / len * m;
        }
        Vector3 fwd = vel / speed;
        float along = Vector3.Dot(dv, fwd);
        Vector3 across = dv - fwd * along;
        float alongMax = (along >= 0f ? accelNow : l.Brake) * dt;
        float acrossMax = l.Grip * dt;
        along = Math.Clamp(along, -alongMax, alongMax);
        float al = across.Length();
        if (al > acrossMax) across *= acrossMax / al;
        return vel + fwd * along + across;
    }
}
