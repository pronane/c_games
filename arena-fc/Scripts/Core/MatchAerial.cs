// Arena FC - the ball in the air: controlling a high ball (foot, thigh/knee,
// chest), jumping headers and aerial duels, player-directed first touches, and
// first-time headers / volleys at goal.
//
// Before: any ball above 1.55 m could not be played by anyone, the first touch
// always killed the ball dead at the receiver's feet whatever the stick said,
// and there was no way to head or volley at goal.
using System;
using System.Numerics;

namespace ArenaFC.Core;

public sealed partial class MatchEngine
{
    /// <summary>Where a ball in flight comes down to height <paramref name="h"/> (ballistic,
    /// with a little drag).  Falls back to the ground if it never rises to h.
    /// M1 scope: analytical fallback (fixed 0.93 horizontal drag factor), not BallTrajectory.Step parity.</summary>
    public static Vector3 LandingPoint(BallState b, float h)
    {
        const float g = 9.81f;
        float y0 = b.Pos.Y, vy = b.Vel.Y;
        float disc = vy * vy + 2f * g * (y0 - h);
        if (disc < 0f) { h = Mx.BallRadius; disc = vy * vy + 2f * g * (y0 - h); }
        float t = MathF.Max(0f, (vy + MathF.Sqrt(MathF.Max(0f, disc))) / g);
        return new Vector3(b.Pos.X + b.Vel.X * t * .93f, 0f, b.Pos.Z + b.Vel.Z * t * .93f);
    }

    /// <summary>Where players should go for the ball: the landing point of a loose
    /// ball in the air (chest/head height), otherwise the ball.  Chasing the ball's
    /// current position meant a high ball almost always dropped into space
    /// (a player was near it for ~1 s of the ~10 s per match it spent in the air).</summary>
    public Vector3 BallFocus()
    {
        var b = State.Ball;
        if (b.Owner < 0 && !b.HasPending)
        {
            if (IsSkill)
            {
                if (b.Pos.Y > .7f || b.Vel.Y > 1.5f || Mx.Flat(b.Vel).LengthSquared() > 9f)
                    return LandingPoint(b, 1.3f);
                return b.Pos;
            }
            if (b.Pos.Y > .7f || b.Vel.Y > 1.5f)
            {
                var pred = BallPred(2.0f);
                if (pred.TryFirstGroundedBelow(1.35f, out var s))
                    return new Vector3(s.Position.X, 0f, s.Position.Z);
                var end = pred.At(2.0f);
                return new Vector3(end.Position.X, 0f, end.Position.Z);
            }
            float flatSpeed = Mx.Flat(b.Vel).Length();
            if (flatSpeed > 8f)
            {
                var pred = BallPred(0.5f);
                var s = pred.At(MathF.Min(0.25f, 6f / MathF.Max(1f, flatSpeed)));
                return new Vector3(s.Position.X, 0f, s.Position.Z);
            }
        }
        return b.Pos;
    }

    /// <summary>Highest ball a player can head, jumping.</summary>
    public static float HeaderReach(PlayerState p) => p.Spec.Height + .55f;

    /// <summary>Aerial duel strength: height, power and the relevant skill.</summary>
    private float AerialScore(PlayerState p, Vector3 ball)
        => p.Spec.Height * 2f + p.Spec.Bulk * .6f + MathF.Max(p.Spec.Defending, p.Spec.Shooting) * .8f
           - Mx.FlatDist(p.Pos, ball) * .8f + Rng.Next() * .5f;

    /// <summary>Which part of the body controls a ball arriving at this height.</summary>
    public static string TouchFor(float ballY, float fallSpeed)
        => ballY > 1.55f ? "header"
         : ballY > .95f ? (fallSpeed < -1.5f && ballY > 1.25f ? "header" : "chest_control")
         : ballY > .45f ? "thigh_control"
         : "trap";

    /// <summary>A human's stick at the moment of a first touch steers it:
    /// recorded every tick while the touch is in progress.</summary>
    private void RecordTouchIntent(PlayerState p, PlayerCommand cmd)
    {
        var b = State.Ball;
        if (!(b.HasPending && b.PendingKind == 2 && b.PendingFrom == p.Index)) return;
        p.TouchDir = cmd.Move;
        p.TouchKnock = cmd.Sprint;
    }

    // (#350: the first touch at contact is judged by MatchEngine.JudgeReception / ReceiveModel.)

    /// <summary>First-time header or volley.  Shot = at goal (aim with the stick for a
    /// side of the goal), pass = to the best team-mate.  The ball is struck where it is.</summary>
    private void FirstTimeStrike(PlayerState p, bool atGoal, float charge, Vector2 aim)
    {
        var S = State; var b = S.Ball;
        bool header = b.Pos.Y > 1.25f;
        // 4.4: back to goal with the ball at head height - a good finisher goes for
        // the bicycle kick instead of a header (less accurate, much more power).
        bool bicycle = atGoal && b.Pos.Y > 1.1f && b.Pos.Y < 2.1f && p.Spec.Shooting > .55f
                       && Vector3.Dot(p.Facing, Mx.FlatDir(p.Pos, GoalPos(p.Team))) < -.3f;
        if (bicycle) header = false;
        Vector3 target;
        if (atGoal)
        {
            // #352: first-time finishes through ShotModel - a header (down, and less precise),
            // a half-volley (ball near the ground) or a volley / aerial volley (higher, harder).
            var kind = header ? ShotKind.Header
                     : b.Pos.Y < .45f ? ShotKind.HalfVolley
                     : b.Pos.Y > 1.0f || bicycle ? ShotKind.AerialVolley : ShotKind.Volley;
            NearestOpponent(p, out float pd);
            var inp = ShotInputFor(p, kind, pd, 1f, aim);
            if (header) inp.Finishing = MathF.Max(p.Spec.Shooting, p.Spec.Defending) * .85f;
            var plan = ShotModel.Plan(inp, Rng.Next(), Rng.Next(), Rng.Next(), Rng.Next(), Rng.Next(), Rng.Next());
            LastShotPlan = plan;
            ShotsByKind[(int)kind]++; _lastShotKind = (int)kind; _lastShotFrom = p.Pos;
            target = plan.Target;
            S.Shots[p.Team]++;
        }
        else
        {
            int t = FindBestPassTarget(p, false, false, aim);
            target = t >= 0 ? S.Players[t].Pos : p.Pos + p.Facing * 12f;
            S.Passes[p.Team]++;
        }
        Vector3 to = target - b.Pos;
        float flat = MathF.Sqrt(to.X * to.X + to.Z * to.Z);
        float speed = header ? 11f + charge * 9f : 17f + charge * 13f;
        if (!atGoal) speed = MathF.Min(speed, 8f + flat * .45f);
        Vector3 dirFlat = flat > .01f ? new Vector3(to.X / flat, 0, to.Z / flat) : p.Facing;
        float t2 = flat / speed;
        float vy = (to.Y + .5f * 9.81f * t2 * t2) / MathF.Max(t2, .05f);   // reach the target height
        vy = Mx.Clamp(vy, header ? -6f : -3f, 7f);
        b.Owner = -1; b.HasPending = false; b.PendingKind = 0; b.PendingFrom = -1;
        b.Vel = dirFlat * speed + new Vector3(0, vy, 0);
        b.FreeTime = 0f; b.NoPickup = .15f;
        if (bicycle)
        {
            // Struck over his own head: the ball leaves from the goal side of him (it
            // used to fly back through him and he headed it clear), and he is on his
            // back for a moment.
            b.Pos = new Vector3(p.Pos.X, MathF.Max(b.Pos.Y, 1.2f), p.Pos.Z) + dirFlat * .6f;
            b.NoPickup = .5f;
        }
        b.LastTouch = p.Index; b.LastTouchSide = p.Team; b.LastTouchPos = b.Pos;
        p.PossessionLock = bicycle ? .9f : .3f;
        if (!bicycle) p.Facing = dirFlat;
        SetAction(p, bicycle ? "bicycle" : header ? "header" : "volley", bicycle ? .9f : .45f, bicycle ? .5f : .4f);
        if (atGoal)
        {
            if (IsOnTarget(b.Pos, b.Vel, GoalPos(p.Team))) S.ShotsOnTarget[p.Team]++;
            S.Xg[p.Team] += XgFrom(p.Pos, p.Team, false) * (header ? .7f : .85f);
            Add(EventKind.Shot, bicycle ? $"{p.Spec.DisplayName} goes for the bicycle kick!"
                : header ? $"{p.Spec.DisplayName} goes for goal with a header!" : $"{p.Spec.DisplayName} hits it first time on the volley!");
        }
        else Add(EventKind.Pass, header ? $"{p.Spec.DisplayName} heads it on." : $"{p.Spec.DisplayName} volleys it on.");
    }

    /// <summary>Is a loose ball in the air within this player's strike range?</summary>
    private bool CanStrikeInAir(PlayerState p)
    {
        var b = State.Ball;
        return b.Owner < 0 && !b.HasPending && b.Pos.Y > .5f && b.Pos.Y < HeaderReach(p)
               && Mx.FlatDist(p.Pos, b.Pos) < 1.5f && p.PossessionLock <= 0f;
    }

    /// <summary>AI attackers attack crosses: header / volley at goal from inside ~18 m.</summary>
    private bool AiAttackHighBall(PlayerState p)
    {
        if (p.IsKeeper || !CanStrikeInAir(p)) return false;
        var b = State.Ball;
        if (b.LastTouchSide != p.Team && b.LastTouchSide >= 0 && Mx.FlatDist(p.Pos, GoalPos(p.Team)) > 18f) return false;
        if (Mx.FlatDist(p.Pos, GoalPos(p.Team)) > 18f) return false;
        // #517: a defender at the ball who is stronger in the air contests it - no clean
        // first-time strike; the aerial duel (TryPossession) decides who gets it.
        float mine = AerialScore(p, b.Pos);
        foreach (var q in State.Players)
            if (q.Team != p.Team && !q.SentOff && !q.IsKeeper && Mx.FlatDist(q.Pos, b.Pos) < 1.3f
                && b.Pos.Y < HeaderReach(q) && AerialScore(q, b.Pos) > mine) return false;
        // #352: only when it is worth a shot - xG after bodies in the lane, less for a ball
        // at head height; otherwise the normal touch rules bring it down or head it on.
        Span<Vector3> lane = stackalloc Vector3[State.Players.Length]; int nl = 0;
        foreach (var q in State.Players) if (q.Team != p.Team && !q.IsKeeper && !q.SentOff) lane[nl++] = q.Pos;
        float xgFt = XgFrom(p.Pos, p.Team, false) * ShotModel.LaneOpen(b.Pos, GoalPos(p.Team), lane[..nl]) * (b.Pos.Y > 1.25f ? .55f : .8f);
        if (xgFt < .12f && Rng.Next() > .008f) return false;   // (checked every tick)
        FirstTimeStrike(p, true, Rng.Range(.45f, .9f), Vector2.Zero);
        return true;
    }

    /// <summary>AI wide player in the final third crosses into the box when a
    /// team-mate is there (crosses were almost never played, so the aerial game
    /// barely existed).</summary>
    private bool AiCross(PlayerState p)
    {
        var goal = GoalPos(p.Team);
        if (MathF.Abs(p.Pos.Z) < Mx.HalfWidth * .4f || MathF.Abs(goal.X - p.Pos.X) > 36f) return false;
        // A real chance from here is taken, not crossed.
        if (XgFrom(p.Pos, p.Team, false) > .05f) return false;
        // The most advanced team-mate heading for the box.  A cross is played into an
        // area ahead of the run, not to feet: runners rarely got into the box before
        // the move broke down, so crosses (~3 a match) hardly happened.
        PlayerState? best = null; float bestD = 99f;
        foreach (var q in State.Players)
        {
            if (q.Team != p.Team || q.Index == p.Index || q.IsKeeper || q.SentOff) continue;
            // #517: a winger looks up before crossing - the most advanced runner was usually offside
            if (Options.Offside && IsOffside(q, p)) continue;
            float gd = Mx.FlatDist(q.Pos, goal);
            if (gd < 30f && MathF.Abs(q.Pos.Z) < 20f && gd < bestD) { bestD = gd; best = q; }
        }
        // #517: with offside runners skipped (above) a cross finds a legal team-mate; FC 25 teams cross
        // ~12-18 times a match against our ~9, so a wide player looks for it a little more often
        // #758 item 13 (radar footage, 23 Dec): 72% of our crosses flew over 30 m - eFootball wingers get to the edge of the
        // box first, so a cross from deep (over DeepCrossDepth m out) is the exception
        float depth = MathF.Abs(goal.X - p.Pos.X);
        if (best == null || Rng.Next() > (depth < 18f ? .6f : depth < DeepCrossDepth ? .3f : DeepCrossChance)) return false;
        int attack = SideSign(p.Team);
        float zone = bestD < 14f ? Mx.Clamp(best.Pos.Z, -5f, 5f) : Rng.Range(-5f, 5f);
        Vector3 spot = new(goal.X - attack * Rng.Range(6f, 12f), 0, zone);
        PassTo(p, best, 18f, false, true, spot);
        return true;
    }
}
