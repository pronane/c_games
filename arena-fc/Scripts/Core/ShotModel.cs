using System;
using System.Numerics;

namespace ArenaFC.Core;

/// <summary>Kinds of finish (#352).  Placement..Low are struck off the ground (Shoot);
/// the first-time kinds come from FirstTimeStrike.</summary>
public enum ShotKind { Placement = 0, Control, Power, Finesse, Trivela, Chip, Low, Volley, HalfVolley, Header, AerialVolley }

public struct ShotInput
{
    public ShotKind Kind;
    public Vector3 BallPos, ShooterPos, ShooterVel, ShooterFacing;
    /// <summary>Goal being attacked: centre of the goal line.</summary>
    public Vector3 Goal;
    public float GoalHalfWidth, GoalHeight;
    public Vector3 KeeperPos;
    public bool HasKeeper;
    /// <summary>Attributes: finishing (Shooting) 0..1, stamina 0..1; preferred foot 0 L, 1 R, 2 both.</summary>
    public float Finishing, Stamina;
    public int PreferredFoot;
    /// <summary>Nearest opponent distance (m).</summary>
    public float PressureDist;
    /// <summary>0..1 timing quality of the strike (1 = perfect, from TimedFinishing).</summary>
    public float Timing;
    /// <summary>Stick aim (x = along the pitch, y = across); zero = the AI picks.</summary>
    public Vector2 Aim;
    /// <summary>Pace-profile scale on the error spread (0 = 1).  FC 25 strikes are cleaner than real ones:
    /// ~55% of its shots hit the target against real football's ~33% (#517).</summary>
    public float ProfileSpread;
}

public struct ShotPlan
{
    /// <summary>The aimed point on the goal line (before error).</summary>
    public Vector3 Aimed;
    /// <summary>Where the error sends it (on the goal line plane).</summary>
    public Vector3 Target;
    /// <summary>Error spread: horizontal angle (radians) and height (m), one standard deviation.</summary>
    public float SpreadAngle, SpreadHeight;
    public bool WeakFoot;
    /// <summary>Body angle to the goal (deg, 0 = square on) and the multipliers it all came to.</summary>
    public float Orientation, ErrorScale;
}

/// <summary>#352: where a finisher aims and how far from it the ball goes.  Aim: the stick
/// for a human; for the AI, the larger gap beside the keeper, inside the post by an amount
/// that a better finisher shaves finer.  Error: a spread from finishing, the kind of finish,
/// weak foot, body shape (square or turned away), balance (speed), pressure, fatigue and
/// timing, applied as an angle (so it grows with distance) and a height.
/// Pure and deterministic: the rolls come from the match's seeded RNG.</summary>
public static class ShotModel
{
    static Vector3 Flat(Vector3 v) => new(v.X, 0f, v.Z);
    static Vector3 Norm(Vector3 v) { float l = v.Length(); return l > 1e-5f ? v / l : Vector3.Zero; }

    /// <summary>Two uniform rolls to an approximately standard-normal value (sum of two,
    /// rescaled): bounded, symmetric, deterministic.</summary>
    public static float Gauss(float a, float b) => (a + b - 1f) * 2.45f;

    /// <summary>Spread multiplier per kind of finish (1 = a normal driven shot).</summary>
    public static float KindScale(ShotKind k) => k switch
    {
        ShotKind.Placement => .70f,
        ShotKind.Control => 1.00f,
        ShotKind.Power => 1.40f,
        ShotKind.Finesse => .75f,
        ShotKind.Trivela => 1.10f,
        ShotKind.Chip => 1.00f,
        ShotKind.Low => .90f,
        ShotKind.Volley => 2.30f,
        ShotKind.HalfVolley => 1.80f,
        ShotKind.Header => 1.90f,
        ShotKind.AerialVolley => 2.80f,
        _ => 1f,
    };

    /// <summary>Aimed height on the goal line by kind (m).</summary>
    public static float AimHeight(ShotKind k, float goalHeight, float roll) => k switch
    {
        ShotKind.Low => .20f,
        ShotKind.Placement => .35f + roll * .5f,
        ShotKind.Chip => goalHeight * .8f,
        ShotKind.Header => .30f + roll * .4f,                       // head it down
        ShotKind.Power => .6f + roll * 1.4f,
        ShotKind.Finesse or ShotKind.Trivela => .9f + roll * 1.1f,
        _ => .4f + roll * 1.3f,
    };

    /// <summary>Angle (deg) between where he faces and the goal: 0 = square on.</summary>
    public static float Orientation(in ShotInput i)
    {
        Vector3 f = Norm(Flat(i.ShooterFacing)), g = Norm(Flat(i.Goal - i.BallPos));
        if (f == Vector3.Zero || g == Vector3.Zero) return 0f;
        return MathF.Acos(Math.Clamp(Vector3.Dot(f, g), -1f, 1f)) * 180f / MathF.PI;
    }

    /// <summary>Struck with the weaker foot: the ball is on that side of him, or he
    /// has to wrap a foot round it to reach the far side of the goal.</summary>
    public static bool WeakFoot(in ShotInput i, float aimZ)
    {
        if (i.PreferredFoot == 2 || i.Kind is ShotKind.Header) return false;
        Vector3 f = Norm(Flat(i.ShooterFacing)); if (f == Vector3.Zero) f = Norm(Flat(i.Goal - i.BallPos));
        Vector3 toTarget = Flat(new Vector3(i.Goal.X, 0, aimZ) - i.BallPos);
        float side = f.X * toTarget.Z - f.Z * toTarget.X;           // > 0: aiming to his left
        // A right-footer naturally opens up to his left (inside of the right foot); placing it
        // to his right with power is the left foot's job.  Mirror for a left-footer.
        bool toLeft = side > 0f;
        return i.PreferredFoot == 1 ? !toLeft && MathF.Abs(side) > .5f : toLeft && MathF.Abs(side) > .5f;
    }

    /// <summary>The AI's aim: the bigger gap beside the keeper (or the stick's post for a
    /// human), inside the post by 0.35-1.0 m depending on finishing.</summary>
    public static float AimZ(in ShotInput i, float roll)
    {
        float hw = i.GoalHalfWidth;
        float inset = 1.05f - i.Finishing * .70f;                    // a finer finish shaves the post
        if (i.Aim.LengthSquared() > .1f)
        {
            if (MathF.Abs(i.Aim.Y) > .2f) return MathF.Sign(i.Aim.Y) * Math.Clamp(hw - (inset * .8f + .30f) * (1.3f - MathF.Abs(i.Aim.Y) * .3f), .3f, hw - .4f);
            return (roll - .5f) * .6f;                               // stick straight at goal: central
        }
        if (!i.HasKeeper) return (roll < .5f ? -1f : 1f) * (hw - inset);
        // Gap either side of the keeper, as seen along the line from the ball.
        float kz = Math.Clamp(i.KeeperPos.Z, -hw, hw);
        float left = hw - kz, right = hw + kz;                       // room to the +Z post / -Z post
        float side;
        if (MathF.Abs(left - right) < .6f) side = roll < .5f ? -1f : 1f;   // keeper central: either side
        else
        {
            side = left > right ? 1f : -1f;
            // A poorer finisher reads it less well: sometimes picks the smaller side.
            float wrong = .35f - i.Finishing * .30f;
            if (roll < wrong) side = -side;
        }
        return side * (hw - inset);
    }

    public static ShotPlan Plan(in ShotInput i, float rollAim, float rollH, float rollE1, float rollE2, float rollE3, float rollE4)
    {
        var p = new ShotPlan();
        float z = AimZ(i, rollAim);
        p.Aimed = new Vector3(i.Goal.X, AimHeight(i.Kind, i.GoalHeight, rollH), z);
        p.WeakFoot = WeakFoot(i, z);
        p.Orientation = Orientation(i);
        float orient = p.Orientation > 70f ? (p.Orientation - 70f) / 90f : 0f;   // turned away from goal
        float balance = Math.Clamp((Flat(i.ShooterVel).Length() - 4.5f) / 4f, 0f, 1f);
        float pressure = Math.Clamp(1f - (i.PressureDist - .8f) / 2.7f, 0f, 1f);
        float fatigue = i.Stamina < .35f ? (.35f - i.Stamina) * 1.5f : 0f;
        float scale = KindScale(i.Kind) * (p.WeakFoot ? 1.35f : 1f) * (1f + orient * .8f) * (1f + balance * .35f)
                      * (1f + pressure * .55f) * (1f + fatigue) * (2f - Math.Clamp(i.Timing, 0f, 1f));
        if (i.ProfileSpread > 0f) scale *= i.ProfileSpread;
        p.ErrorScale = scale;
        p.SpreadAngle = (.032f + (1f - i.Finishing) * .090f) * scale;     // radians
        p.SpreadHeight = (.30f + (1f - i.Finishing) * .60f) * scale;      // m at the line
        // Error as an angle about the shooter (grows with distance) and a height.
        Vector3 from = Flat(i.BallPos), to = Flat(p.Aimed) - from;
        float dist = to.Length();
        float ang = Gauss(rollE1, rollE2) * p.SpreadAngle;
        float c = MathF.Cos(ang), s = MathF.Sin(ang);
        Vector3 rot = new(to.X * c - to.Z * s, 0f, to.X * s + to.Z * c);
        // Re-project onto the goal line.
        float k = MathF.Abs(rot.X) > 1e-3f ? (i.Goal.X - from.X) / rot.X : 1f;
        Vector3 onLine = from + rot * k;
        float h = MathF.Max(.1f, p.Aimed.Y + Gauss(rollE3, rollE4) * p.SpreadHeight * (dist / 16f));
        p.Target = new Vector3(i.Goal.X, h, onLine.Z);
        return p;
    }

    /// <summary>How much of the goal a shot from here can actually see: 1 = clear,
    /// down to ~0.15 when bodies stand in the lane (each defender within 0.9 m of the line
    /// to goal, in front of the ball, takes a share).</summary>
    public static float LaneOpen(Vector3 ball, Vector3 goal, ReadOnlySpan<Vector3> blockers)
    {
        Vector3 from = Flat(ball), to = Flat(goal) - from; float len = to.Length();
        if (len < .5f) return 1f;
        Vector3 u = to / len; float open = 1f;
        foreach (var q in blockers)
        {
            Vector3 d = Flat(q) - from; float along = Vector3.Dot(d, u);
            if (along < .6f || along > len - .5f) continue;
            float off = (d - u * along).Length();
            float width = .9f + along * .03f;                        // the cone widens with distance
            if (off < width) open *= .45f + .55f * off / width;
        }
        return MathF.Max(.15f, open);
    }
}
