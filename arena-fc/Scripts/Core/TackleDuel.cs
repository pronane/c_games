using System;
using System.Numerics;

namespace ArenaFC.Core;

/// <summary>Kinds of defensive challenge (#353).</summary>
public enum TackleKind { None = 0, Standing = 1, Slide = 2, Shoulder = 3 }

/// <summary>How a challenge ended.</summary>
public enum DuelOutcome { None = 0, Clean, Deflect, Foul, Miss, Whiff }

/// <summary>One side of a duel: what the resolver needs from a player, no engine types.</summary>
public struct DuelPlayer
{
    public Vector3 Pos, Vel, Facing;
    public float Defending, Pace, Passing, Bulk, Stamina;
}

/// <summary>Everything a challenge is judged on, at the moment of contact.</summary>
public struct DuelInput
{
    public TackleKind Kind;
    public DuelPlayer Defender, Carrier;
    public Vector3 Ball;
    /// <summary>0 none, 1 jockeying, 2 containing (goal-side and patient).</summary>
    public int Jockey;
    /// <summary>Carrier shielding effectiveness 0..1 (Shielding.Effectiveness).</summary>
    public float Shield;
    public bool CarrierDribbling;
    /// <summary>Carrier is mid pass / shot wind-up: the ball is about to leave the foot.</summary>
    public bool CarrierStriking;
}

/// <summary>Contact geometry of a challenge (all flat, metres).</summary>
public struct DuelGeometry
{
    /// <summary>Defender centre to ball.</summary>
    public float BallDist;
    /// <summary>Ball direction vs the defender's facing, degrees (0 = straight ahead).</summary>
    public float BallAngle;
    /// <summary>Defender centre to carrier centre.</summary>
    public float BodyDist;
    /// <summary>+1 defender is in front of the carrier (facing him), -1 from directly behind.</summary>
    public float Front;
    /// <summary>0..1: how far the ball is away from the carrier's feet (0 = under the boot, 1 = knocked on).</summary>
    public float Exposure;
    /// <summary>0..1: the carrier's body is between the defender and the ball.</summary>
    public float Screened;
    public bool BallInReach, BodyInReach;
}

public struct DuelResult
{
    public DuelOutcome Outcome;
    public DuelGeometry Geometry;
    public float PFoul, PWin, PClean;
}

/// <summary>#353: tackles as timed duels decided by reach, approach, timing, balance,
/// strength and skill, not one roll at the button press.
///
/// A challenge is an action with a contact window (<see cref="Window"/>).  Each tick
/// inside it the match asks <see cref="Contact"/> whether the defender's foot or body
/// reaches the ball or the man; the first contact is judged once by <see cref="Resolve"/>.
/// A window that ends without contact is a whiff, and the defender pays for it in
/// recovery time (<see cref="RecoveryAfter"/>), which is what makes spamming the button
/// lose to a well-timed challenge.
///
/// Pure and deterministic: the two rolls come from the match's seeded RNG.</summary>
public static class TackleDuel
{
    /// <summary>Contact window, seconds after the challenge starts: (opens, closes).</summary>
    public static (float Open, float Close) Window(TackleKind k) => k switch
    {
        TackleKind.Standing => (.08f, .30f),
        TackleKind.Slide => (.14f, .58f),
        TackleKind.Shoulder => (.00f, .26f),
        _ => (0f, 0f),
    };

    /// <summary>Foot reach from the defender's centre to the ball, metres, and the
    /// half-angle in front of him it covers.</summary>
    public static (float Reach, float HalfAngle) FootReach(TackleKind k) => k switch
    {
        TackleKind.Standing => (1.10f, 75f),
        TackleKind.Slide => (1.45f, 40f),
        TackleKind.Shoulder => (.95f, 110f),
        _ => (0f, 0f),
    };

    /// <summary>Body (shin, hip, shoulder) contact distance between the two centres.</summary>
    public const float BodyReach = .78f;

    /// <summary>Seconds the defender is out of the play after the challenge.</summary>
    public static float RecoveryAfter(TackleKind k, DuelOutcome o) => (k, o) switch
    {
        (TackleKind.Slide, DuelOutcome.Whiff or DuelOutcome.Miss) => 1.05f,
        (TackleKind.Slide, _) => .70f,
        (TackleKind.Standing, DuelOutcome.Whiff) => .55f,
        (TackleKind.Standing, DuelOutcome.Miss) => .40f,
        (TackleKind.Shoulder, DuelOutcome.Whiff or DuelOutcome.Miss) => .35f,
        _ => .20f,
    };

    static Vector3 Flat(Vector3 v) => new(v.X, 0f, v.Z);
    static Vector3 Norm(Vector3 v) { float l = v.Length(); return l > 1e-5f ? v / l : Vector3.Zero; }
    static float Clamp01(float v) => v < 0 ? 0 : v > 1 ? 1 : v;

    public static DuelGeometry Contact(in DuelInput i)
    {
        var g = new DuelGeometry();
        Vector3 dp = Flat(i.Defender.Pos), cp = Flat(i.Carrier.Pos), bp = Flat(i.Ball);
        Vector3 df = Norm(Flat(i.Defender.Facing)); if (df == Vector3.Zero) df = Norm(cp - dp);
        Vector3 cf = Norm(Flat(i.Carrier.Facing)); if (cf == Vector3.Zero) cf = Norm(dp - cp);
        Vector3 toBall = bp - dp;
        g.BallDist = toBall.Length();
        g.BallAngle = g.BallDist < 1e-4f ? 0f
            : MathF.Acos(Math.Clamp(Vector3.Dot(df, toBall / g.BallDist), -1f, 1f)) * 180f / MathF.PI;
        g.BodyDist = (cp - dp).Length();
        g.Front = g.BodyDist < 1e-4f ? 0f : Vector3.Dot(cf, (dp - cp) / g.BodyDist);
        float sep = (bp - cp).Length();
        g.Exposure = Clamp01((sep - .22f) / .40f);
        // Screened: the carrier's centre lies close to the defender->ball line, between them.
        if (g.BallDist > 1e-4f)
        {
            Vector3 u = toBall / g.BallDist;
            float along = Vector3.Dot(cp - dp, u);
            float off = (cp - dp - u * along).Length();
            if (along > 0f && along < g.BallDist) g.Screened = Clamp01(1f - off / .38f);
        }
        var (reach, half) = FootReach(i.Kind);
        g.BallInReach = g.BallDist <= reach && g.BallAngle <= half;
        if (i.Kind == TackleKind.Shoulder)
            // a shoulder charge is body on body, side by side, and only wins the ball close in
            g.BallInReach = g.BodyDist <= 1.05f && MathF.Abs(g.Front) < .75f && g.BallDist <= reach + .35f;
        g.BodyInReach = g.BodyDist <= BodyReach;
        return g;
    }

    /// <summary>Probabilities of the outcomes once contact is made.</summary>
    public static DuelResult Odds(in DuelInput i, in DuelGeometry g)
    {
        var r = new DuelResult { Geometry = g };
        float behind = MathF.Max(0f, -g.Front), front = MathF.Max(0f, g.Front);
        bool slide = i.Kind == TackleKind.Slide, shoulder = i.Kind == TackleKind.Shoulder;
        float control = i.Carrier.Pace * .5f + i.Carrier.Passing * .5f;
        float skill = i.Defender.Defending - control * .6f;
        float strength = (i.Defender.Bulk - i.Carrier.Bulk) * .9f + (i.Defender.Stamina - i.Carrier.Stamina) * .15f;

        if (!g.BallInReach)
        {
            // Body without ball: a trip, a clip of the heels, a push.
            r.PFoul = Clamp01(.30f + behind * .40f + (slide ? .30f : 0f) + (shoulder ? -.15f : 0f) - i.Defender.Defending * .10f);
            r.PWin = 0f;
            return r;
        }
        float pFoul = .17f + behind * .30f + g.Screened * .22f + (1f - g.Exposure) * .08f
                      + (slide ? .06f + behind * .25f : 0f)
                      - i.Defender.Defending * .05f;
        float pWin = .30f + g.Exposure * .38f + front * .10f + skill * .35f
                     + (i.Jockey == 2 ? .10f : i.Jockey == 1 ? .05f : 0f)
                     - i.Shield * .8f - (i.CarrierDribbling ? .10f : 0f) - g.Screened * .30f
                     + (slide ? .06f : 0f)
                     + (shoulder ? strength * .9f - .05f : 0f)
                     + (i.CarrierStriking ? .18f : 0f);
        r.PFoul = Math.Clamp(pFoul, .01f, .70f);
        r.PWin = Math.Clamp(pWin, .04f, .92f);
        // Of the won challenges, how many come away with the ball rather than knocking it loose.
        r.PClean = slide ? .22f
                 : shoulder ? Clamp01(.55f + strength * .4f)
                 : i.CarrierStriking ? .25f                  // a block deflects
                 : Clamp01(.38f + g.Exposure * .25f + skill * .25f);
        return r;
    }

    /// <summary>Judge one contact with two uniform rolls in [0,1).</summary>
    public static DuelResult Resolve(in DuelInput i, float roll, float rollClean)
    {
        var g = Contact(i);
        var r = Odds(i, g);
        if (!g.BallInReach)
        {
            r.Outcome = g.BodyInReach && roll < r.PFoul ? DuelOutcome.Foul : DuelOutcome.Miss;
            return r;
        }
        if (roll < r.PFoul) r.Outcome = DuelOutcome.Foul;
        else if (roll < r.PFoul + (1f - r.PFoul) * r.PWin)
            r.Outcome = rollClean < r.PClean ? DuelOutcome.Clean : DuelOutcome.Deflect;
        else r.Outcome = DuelOutcome.Miss;
        return r;
    }
}
