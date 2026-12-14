// Arena FC - choosing a goal celebration from the match situation (#758).
// Owner, 13 Dec: "if the player scores a long range shot ... they could run to the corner flag.  They might choose the
// corner flag based off which corner the ball went into or where their fans are.  If it's a goal that wins the game in
// the last few minutes then a bigger celebration ... all players piling on top of the scorer after he goes to the
// corner or fans ... He may slide to the ground or go on his knees."
// Each option is scored against the situation and the best taken - rules a learned model can later replace or tune
// (the same inputs, the same outputs).  Deterministic: the only "randomness" is a hash of the scorer and the minute.
using System;
using System.Numerics;

namespace ArenaFC.Core;

public enum CelebrationRun { ShortRun, CornerFlag, ToFans, BackToCentre }

public readonly record struct CelebrationContext(
    Vector3 ShotFrom,          // where the scorer struck it
    Vector3 BallAtLine,        // where the ball crossed the line (its Z says which corner)
    int AttackSign,            // +1: scoring at +X
    int FansSide,              // the scorer's fans' touchline: +1 (+Z) or -1
    float Minute,              // game minute
    float FullTime,            // minutes in the match
    int ScoreFor, int ScoreAgainst,   // after this goal
    int Seed);

public readonly record struct CelebrationPlan(
    CelebrationRun Run,
    Vector3 Spot,              // where the scorer runs to
    string Finish,             // the action when he gets there: celebrate / celebrate_jump / slide
    bool PileOn,               // team-mates pile on him
    float Duration,            // seconds the goal phase should last
    string Why);

public static class CelebrationDirector
{
    public const float BoxDepth = 16.5f, BoxHalfWidth = 20.16f;
    public const float RunSpeed = 6.0f;

    /// <summary>Struck from outside the penalty area.</summary>
    public static bool LongRange(Vector3 shotFrom, int attackSign)
        => MathF.Abs(attackSign * Mx.HalfLength - shotFrom.X) > BoxDepth || MathF.Abs(shotFrom.Z) > BoxHalfWidth;

    /// <summary>The corner flag on side `zSign` of the goal at `attackSign`, a step inside the pitch.</summary>
    public static Vector3 Corner(int attackSign, int zSign)
        => new(attackSign * (Mx.HalfLength - 1.8f), 0, zSign * (Mx.HalfWidth - 1.8f));

    public static CelebrationPlan Plan(CelebrationContext c)
    {
        int diff = c.ScoreFor - c.ScoreAgainst;
        bool late = c.Minute >= c.FullTime - 8f;
        bool winner = late && diff == 1, equaliser = late && diff == 0;
        bool consolation = diff < 0;
        uint h = unchecked((uint)(c.Seed * 2654435761u) ^ (uint)(c.Minute * 97f));
        float r = (h % 1000) / 1000f;
        var from = new Vector3(c.ShotFrom.X, 0, c.ShotFrom.Z);

        // still behind: no time to celebrate - grab the ball and run it back to the centre spot
        if (consolation)
            return new(CelebrationRun.BackToCentre, Vector3.Zero, "run", false, 3.4f, "behind: ball back to the centre");

        // where to run: the corner the ball went into or the fans' side (long range, big goals), else a short wheel away
        bool longRange = LongRange(c.ShotFrom, c.AttackSign);
        // the corner the ball went in; a ball through the middle sends him to the corner on his own side
        int ballSide = MathF.Abs(c.BallAtLine.Z) > 1f ? (c.BallAtLine.Z > 0 ? 1 : -1) : (from.Z >= 0 ? 1 : -1);
        float scoreCorner = (longRange ? 2f : .4f) + (winner || equaliser ? 1f : 0f) + .3f * r;
        float scoreFans = .8f + (winner || equaliser ? 1.2f : 0f) + .3f * (1 - r);
        float scoreShort = longRange ? .3f : 1.2f;
        CelebrationRun run; Vector3 spot; string why;
        if (scoreCorner >= scoreFans && scoreCorner >= scoreShort)
        {
            // which corner: the one the ball went in, unless the fans are on the other side and it is a big goal
            int side = (winner || equaliser) && r < .5f ? c.FansSide : ballSide;
            run = CelebrationRun.CornerFlag; spot = Corner(c.AttackSign, side);
            why = (longRange ? "long range" : "big goal") + (side == ballSide ? ": the corner the ball went in" : ": the fans' corner");
        }
        else if (scoreFans >= scoreShort)
        {
            float x = Math.Clamp(from.X, -(Mx.HalfLength - 8f), Mx.HalfLength - 8f);
            run = CelebrationRun.ToFans; spot = new Vector3(x, 0, c.FansSide * (Mx.HalfWidth - 2.5f));
            why = "to the fans";
        }
        else
        {
            run = CelebrationRun.ShortRun;
            var to = Corner(c.AttackSign, from.Z >= 0 ? 1 : -1) - from;
            float d = to.Length();
            spot = d > 12f ? from + to / d * 12f : from + to;
            why = "close range: a short wheel away";
        }
        spot.X = Math.Clamp(spot.X, -(Mx.HalfLength - 1.5f), Mx.HalfLength - 1.5f);
        spot.Z = Math.Clamp(spot.Z, -(Mx.HalfWidth - 1.5f), Mx.HalfWidth - 1.5f);

        // the finish: a late winner or equaliser - on his knees or on the ground, and the team piles on
        bool big = winner || equaliser;
        string finish = big ? "slide" : r < .4f ? "celebrate_jump" : "celebrate";
        float travel = Vector3.Distance(from, spot) / RunSpeed;
        // time to get there from a standing start (and ease in) and still celebrate
        float duration = Math.Clamp(travel * 1.15f + .6f + (big ? 2.6f : 1.6f), 3.4f, 7.5f);
        return new(run, spot, finish, big, duration, why + (big ? (winner ? ", late winner: slide and pile-on" : ", late equaliser: slide and pile-on") : ""));
    }
}
