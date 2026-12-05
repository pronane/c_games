using System;
using System.Numerics;

namespace ArenaFC.Core;

/// <summary>What a keeper does with a shot that reaches his plane (#354).</summary>
public enum SaveOutcome { Beaten = 0, Catch, Parry, Tip, Fumble }

/// <summary>A shot at the moment it crosses the keeper's plane (the vertical plane through
/// him, parallel to his goal line).  Flat pitch coordinates; the goal is at GoalX.</summary>
public struct KeeperShot
{
    /// <summary>Where the ball crosses his plane (X = his plane, Y = height, Z = across).</summary>
    public Vector3 Cross;
    public Vector3 BallVel;
    /// <summary>Keeper position and velocity at that moment.</summary>
    public Vector3 KeeperPos, KeeperVel;
    /// <summary>Seconds since the ball was struck (all of it was his to react in).</summary>
    public float SinceStrike;
    public float GoalX, GoalHalfWidth, GoalHeight;
    /// <summary>Keeper attributes: Goalkeeping 0..1, height (m), pace 0..1.</summary>
    public float Goalkeeping, Height, Pace;
    /// <summary>0..1: bodies between the ball and him when it was struck (a screened shot is seen late).</summary>
    public float Screen;
    /// <summary>Extra reaction time (s) from the pace profile: FC 25's strikes are quicker off the boot and
    /// its keepers beaten more often than real ones (#517).  0 at real-football pace.</summary>
    public float ProfileReaction;
    /// <summary>The shot was deflected on the way (he set himself for another line).</summary>
    public bool Deflected;
    /// <summary>Penalty dive already committed: -1 / +1 = towards -Z / +Z, 0 = none.</summary>
    public int CommittedSide;
    /// <summary>On target as the match's own ball-flight prediction says (+1 yes, -1 no);
    /// 0 = estimate it here along a straight-line, gravity-only carry.</summary>
    public int OnTargetKnown;
}

public struct SaveJudgement
{
    public SaveOutcome Outcome;
    /// <summary>Required reach (m) from his body centre, and what he could reach in the time.</summary>
    public float Required, Reach, Reaction, PTouch, PCatch;
    public bool OnTarget;
    /// <summary>Ball velocity after a parry, tip or fumble (unchanged when caught or beaten).</summary>
    public Vector3 NewVel;
}

/// <summary>#354: shot stopping from reaction, set stance, footwork and dive reach against
/// the shot's placement, height and pace; catch, parry, tip or fumble; and the rebound's
/// direction.  Pure and deterministic: the rolls come from the match's seeded RNG.
///
/// Positioning (angle, line depth, getting across to the shot's line) stays in the match
/// AI (GkHeuristics + TryShotCrossing): this judges the keeper where his feet actually are.</summary>
public static class KeeperModel
{
    /// <summary>Seconds before he can move his hands to the shot: perception plus motor.
    /// Better keepers read it sooner; a keeper moving when it is struck (not set) or
    /// unsighted (screened) is later; a deflection changes the line under him.</summary>
    public static float ReactionDelay(float goalkeeping, bool set, float screen, bool deflected) =>
        .26f - goalkeeping * .09f + (set ? 0f : .08f) + screen * .12f + (deflected ? .10f : 0f);

    /// <summary>How far from his body centre he can get a hand, given `te` seconds after
    /// reacting: arms (0.85 m + a little for height) plus a dive that takes ~0.32 s to full
    /// stretch.  Full stretch grows with height and goalkeeping.</summary>
    public static float ReachAfter(float te, float goalkeeping, float height, float pace)
    {
        float arms = .78f + (height - 1.85f) * .5f;
        float dive = (1.28f + goalkeeping * .42f + pace * .15f) * Math.Clamp(te / .32f, 0f, 1f);
        return MathF.Max(.3f, arms + dive);
    }

    /// <summary>Distance from his body centre (chest, ~1.0 m up) to the ball, weighted so a
    /// top corner is harder than a ball at his chest and a low ball at full stretch costs
    /// the drop as well as the width.</summary>
    public static float RequiredReach(Vector3 cross, Vector3 keeper, float height)
    {
        float dz = cross.Z - keeper.Z;
        float chest = .55f * height;
        float dy = cross.Y - chest;
        // Up is dearer (jump) than down (fall); the hands also reach higher than the chest.
        float vert = dy > 0f ? MathF.Max(0f, dy - .35f) * 1.5f : -dy * .55f;
        return MathF.Sqrt(dz * dz + vert * vert);
    }

    public static bool OnTarget(Vector3 cross, float goalHalfWidth, float goalHeight, Vector3 vel, float planeToLine)
    {
        // Carry the ball on to the goal line along its current line.
        float vx = MathF.Abs(vel.X);
        float t = vx < .5f ? 0f : planeToLine / vx;
        float z = cross.Z + vel.Z * t, y = cross.Y + vel.Y * t - 4.9f * t * t;
        return MathF.Abs(z) < goalHalfWidth - .05f && y < goalHeight && y > -.5f;
    }

    static float Sigmoid(float x) => 1f / (1f + MathF.Exp(-x));

    /// <summary>Judge a shot reaching his plane with three uniform rolls in [0,1).</summary>
    public static SaveJudgement Judge(in KeeperShot s, float roll, float rollCatch, float rollDir)
    {
        var j = new SaveJudgement { NewVel = s.BallVel };
        float side = MathF.Sign(s.GoalX);                 // +1: goal at +X (the ball travels +X towards it)
        float planeToLine = MathF.Abs(s.GoalX - s.Cross.X);
        j.OnTarget = s.OnTargetKnown != 0 ? s.OnTargetKnown > 0
                   : OnTarget(s.Cross, s.GoalHalfWidth, s.GoalHeight, s.BallVel, planeToLine);
        bool set = Mx.Flat(s.KeeperVel).Length() < 2.2f;
        j.Reaction = ReactionDelay(s.Goalkeeping, set, s.Screen, s.Deflected) + s.ProfileReaction;
        float te = s.SinceStrike - j.Reaction;
        j.Required = RequiredReach(s.Cross, s.KeeperPos, s.Height);
        j.Reach = ReachAfter(te, s.Goalkeeping, s.Height, s.Pace);
        if (s.Cross.Y > s.Height + 1.15f) j.Reach = MathF.Min(j.Reach, 0f);   // over him
        if (s.CommittedSide != 0)
        {
            // He went early, one way: full stretch that way, almost nothing the other.
            bool right = MathF.Sign(s.Cross.Z - s.KeeperPos.Z) == s.CommittedSide;
            j.Reach = right ? MathF.Max(j.Reach, 2.5f) : MathF.Min(j.Reach, .7f);
            te = MathF.Max(te, .4f);
        }
        // Soft edge: a ball just inside his reach is a fingertip, not a certain save.
        j.PTouch = te <= 0f ? 0f : Sigmoid((j.Reach - j.Required) / .20f);
        if (roll >= j.PTouch) { j.Outcome = SaveOutcome.Beaten; return j; }

        float spd = s.BallVel.Length();
        float handling = .50f + s.Goalkeeping * .45f;
        float stretch = Math.Clamp(j.Required / MathF.Max(.5f, j.Reach), 0f, 1f);
        float bodyHeight = s.Cross.Y is > .2f and < 1.9f ? 1f : .55f;
        j.PCatch = Math.Clamp(handling * Math.Clamp(1f - (spd - 13f) / 20f, .05f, 1f)
                              * (1f - stretch * .75f) * bodyHeight, 0f, .97f);
        if (rollCatch < j.PCatch) { j.Outcome = SaveOutcome.Catch; j.NewVel = Vector3.Zero; return j; }

        // Not held.  A good keeper pushes it wide or tips it over; a poor one spills it.
        float zFromCentre = s.Cross.Z;
        float outward = MathF.Abs(zFromCentre) < .05f ? (rollDir < .5f ? -1f : 1f) : MathF.Sign(zFromCentre);
        bool nearBar = s.Cross.Y > s.GoalHeight - .9f;
        bool nearPost = MathF.Abs(zFromCentre) > s.GoalHalfWidth - 1.6f;
        float pFumble = (1f - s.Goalkeeping) * .22f * (1f - stretch);
        if (j.OnTarget && rollDir < pFumble)
        {
            // Spilled in front of him: a live rebound (never towards his own goal line).
            j.Outcome = SaveOutcome.Fumble;
            j.NewVel = new Vector3(-side * (1.2f + spd * .06f), .6f, outward * .8f);
            return j;
        }
        if (j.OnTarget && (nearBar || nearPost) && stretch > .40f)
        {
            // Tipped over the bar or round the post: keep travelling to the line, but
            // high enough or wide enough to miss the goal.  Corner.
            j.Outcome = SaveOutcome.Tip;
            float vx = side * MathF.Max(2.5f, MathF.Abs(s.BallVel.X) * .22f);
            float t = planeToLine / MathF.Abs(vx);
            if (nearBar && (!nearPost || s.Cross.Y > s.GoalHeight - .35f))
            {
                // Clear the bar by 0.3 m at the line: y(t) = y0 + vy t - 4.9 t^2.
                float vy = (s.GoalHeight + .35f - s.Cross.Y + 4.9f * t * t) / MathF.Max(.05f, t);
                j.NewVel = new Vector3(vx, MathF.Max(vy, 4f), s.BallVel.Z * .2f);
            }
            else
            {
                // Clear the post by 0.35 m at the line.
                float need = (s.GoalHalfWidth + .35f - MathF.Abs(zFromCentre)) / MathF.Max(.05f, t);
                j.NewVel = new Vector3(vx, 1.0f, outward * MathF.Max(need, spd * .30f));
            }
            return j;
        }
        // Parried back out, away from the goal and towards the wing.  Better keepers
        // push it wider and further from the danger zone in front of goal.
        j.Outcome = SaveOutcome.Parry;
        float away = spd * (.22f + s.Goalkeeping * .14f);
        float wide = spd * (.20f + s.Goalkeeping * .25f) * (.8f + rollDir * .4f);
        j.NewVel = new Vector3(-side * away, 2.2f + rollDir * 2.0f, outward * wide);
        return j;
    }

    /// <summary>A high ball into his area: the chance he punches it clear rather than
    /// catching - higher when he is challenged in the air, the ball is fast, or he has
    /// to stretch for it; lower for a better keeper.</summary>
    public static float PunchChance(float goalkeeping, bool challenged, float ballSpeed, float stretch) =>
        Math.Clamp((challenged ? .50f : .05f) + MathF.Max(0f, ballSpeed - 16f) * .025f + stretch * .20f
                   - goalkeeping * .15f, 0f, .9f);
}
