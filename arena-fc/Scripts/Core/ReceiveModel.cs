using System;
using System.Numerics;

namespace ArenaFC.Core;

/// <summary>Body part that takes the ball (#350).</summary>
public enum ReceiveSurface { Ground = 0, Driven, Thigh, Chest, Head, Awkward }

/// <summary>What the first touch does.</summary>
public enum TouchResult { Cushion = 0, Redirect, KnockOn, Heavy, Miss }

public struct ReceiveInput
{
    public Vector3 BallPos, BallVel;
    public Vector3 ReceiverPos, ReceiverVel, ReceiverFacing;
    /// <summary>First-touch technique 0..1 (from the receiver's attributes).</summary>
    public float Technique;
    /// <summary>0 left, 1 right, 2 both (CharacterSpec / PlayerState.PreferredFoot).</summary>
    public int PreferredFoot;
    public float Stamina;
    /// <summary>Nearest opponent: distance (m) and closing speed (m/s, + = coming at him).</summary>
    public float PressureDist, PressureClosing;
    /// <summary>Intended touch direction (flat, zero = none: kill it / let the model choose).</summary>
    public Vector3 Intent;
    /// <summary>Knock it on into space at pace (sprint held).</summary>
    public bool Knock;
}

public struct ReceiveResult
{
    public ReceiveSurface Surface;
    public TouchResult Result;
    /// <summary>0..1 control quality (before the roll).</summary>
    public float Quality;
    /// <summary>Ball velocity after the touch (zero = dead at his feet).</summary>
    public Vector3 BallVel;
    /// <summary>The receiver keeps the ball (cushion) rather than playing it into space or losing it.</summary>
    public bool Controlled => Result == TouchResult.Cushion;
    /// <summary>The touch went where he wanted (cushion, redirect or knock-on).</summary>
    public bool Clean => Result is TouchResult.Cushion or TouchResult.Redirect or TouchResult.KnockOn;
}

/// <summary>#350: receiving as a skill.  Touch quality from technique, surface, pace,
/// height, body orientation, weak foot, fatigue and pressure; the touch itself is a cushion
/// (killed at his feet), a redirect or knock-on (steered into space by the stick, or away
/// from pressure by the AI), a heavy touch (it gets away from him) or a miss (it goes
/// through him).  Pure and deterministic: the rolls come from the match's seeded RNG.</summary>
public static class ReceiveModel
{
    static Vector3 Flat(Vector3 v) => new(v.X, 0f, v.Z);
    static Vector3 Norm(Vector3 v) { float l = v.Length(); return l > 1e-5f ? v / l : Vector3.Zero; }

    /// <summary>Angle (deg) between where he faces and where the ball comes from: 0 = facing it.</summary>
    public static float Orientation(in ReceiveInput i)
    {
        Vector3 from = Norm(Flat(-i.BallVel)), f = Norm(Flat(i.ReceiverFacing));
        if (from == Vector3.Zero || f == Vector3.Zero) return 0f;
        return MathF.Acos(Math.Clamp(Vector3.Dot(from, f), -1f, 1f)) * 180f / MathF.PI;
    }

    public static ReceiveSurface SurfaceFor(in ReceiveInput i)
    {
        float y = i.BallPos.Y, spd = i.BallVel.Length();
        if (Orientation(i) > 115f && spd > 6f) return ReceiveSurface.Awkward;   // back to the ball
        if (y > 1.55f) return ReceiveSurface.Head;
        if (y > .95f) return spd > 17f ? ReceiveSurface.Awkward : ReceiveSurface.Chest;
        if (y > .45f) return ReceiveSurface.Thigh;
        return spd > 13f ? ReceiveSurface.Driven : ReceiveSurface.Ground;
    }

    /// <summary>The ball arrives on his weaker side (a ground or driven ball he must take with that foot).</summary>
    public static bool WeakSide(in ReceiveInput i)
    {
        if (i.PreferredFoot == 2) return false;
        Vector3 f = Norm(Flat(i.ReceiverFacing)), toBall = Flat(i.BallPos - i.ReceiverPos);
        float side = f.X * toBall.Z - f.Z * toBall.X;    // > 0: ball on his left
        return i.PreferredFoot == 1 ? side > .05f : side < -.05f;
    }

    public static float Quality(in ReceiveInput i, out ReceiveSurface surface)
    {
        surface = SurfaceFor(i);
        float spd = i.BallVel.Length();
        float difficulty = surface switch
        {
            ReceiveSurface.Ground => 0f,
            ReceiveSurface.Driven => .10f,
            ReceiveSurface.Thigh => .08f,
            ReceiveSurface.Chest => .10f,
            ReceiveSurface.Head => .22f,
            _ => .30f,
        };
        difficulty += MathF.Max(0f, spd - 7f) * .018f;                      // a hot pass is harder
        float orient = Orientation(i);
        difficulty += MathF.Max(0f, orient - 60f) / 120f * .12f;            // not open to the ball
        if (surface is ReceiveSurface.Ground or ReceiveSurface.Driven && WeakSide(i)) difficulty += .08f;
        float pressure = Math.Clamp(1f - i.PressureDist / 5f, 0f, 1f) * (1f + Math.Clamp(i.PressureClosing / 6f, 0f, .6f));
        float fatigue = i.Stamina < .3f ? (.3f - i.Stamina) * .6f : 0f;
        return Math.Clamp(.40f + i.Technique * .55f - difficulty - pressure * .22f - fatigue, .02f, 1f);
    }

    /// <summary>Judge a first touch with two uniform rolls in [0,1).</summary>
    public static ReceiveResult Resolve(in ReceiveInput i, float roll, float rollDir)
    {
        var r = new ReceiveResult { Quality = Quality(i, out var surface), Surface = surface };
        float spd = i.BallVel.Length();
        Vector3 inDir = Norm(Flat(i.BallVel));
        if (inDir == Vector3.Zero) inDir = Norm(Flat(i.ReceiverFacing));
        // The roll spreads the outcome around his quality: a good player still has an off touch.
        float eff = r.Quality + (roll - .5f) * .34f;
        if (eff < .11f && spd > 6f)
        {
            // Through him: it comes off his shin / goes under his foot, most of its pace kept.
            r.Result = TouchResult.Miss;
            float a = (rollDir - .5f) * .9f;
            r.BallVel = Rotate(inDir, a) * spd * .55f + new Vector3(0, i.BallPos.Y > .45f ? 1.0f : .3f, 0);
            return r;
        }
        if (eff < .29f)
        {
            // Heavy: it bounces off him, a few metres the way it was going, at an angle.
            r.Result = TouchResult.Heavy;
            float a = (rollDir - .5f) * 1.6f;
            r.BallVel = Rotate(inDir, a) * MathF.Max(2.6f, spd * (.30f + (1f - r.Quality) * .15f))
                        + new Vector3(0, i.BallPos.Y > .45f ? .8f : 0f, 0);
            return r;
        }
        Vector3 intent = Norm(Flat(i.Intent));
        if (intent != Vector3.Zero)
        {
            // Steered: further when knocking it on; a poorer touch overruns a little.
            r.Result = i.Knock ? TouchResult.KnockOn : TouchResult.Redirect;
            float pace = (i.Knock ? 6.0f : 3.2f) * (1.25f - r.Quality * .35f);
            float err = (1f - r.Quality) * (rollDir - .5f) * .6f;            // direction error, radians
            r.BallVel = Rotate(intent, err) * pace;
            return r;
        }
        r.Result = TouchResult.Cushion;
        r.BallVel = Vector3.Zero;
        return r;
    }

    static Vector3 Rotate(Vector3 d, float a)
    {
        float c = MathF.Cos(a), s = MathF.Sin(a);
        return new Vector3(d.X * c - d.Z * s, 0f, d.X * s + d.Z * c);
    }

    /// <summary>First-touch technique from the attributes there are (no dedicated stat yet).</summary>
    public static float TechniqueOf(CharacterSpec s) => Math.Clamp(s.Passing * .55f + s.Pace * .15f + s.Shooting * .15f + .10f, 0f, 1f);
}
