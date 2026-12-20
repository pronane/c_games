using System;
using System.Collections.Generic;
using System.Numerics;
using ArenaFC.Core;

namespace ArenaFC.Core.Football;

/// <summary>
/// Deterministic tactical coordinator. Authoritative team-level source for
/// press/chase/cover/support/recovery roles and movement targets. Simulation
/// remains authoritative; this only decides intent/targets.
/// </summary>
public sealed class TacticalCoordinator
{
    public sealed class Assignment
    {
        public int PlayerIndex;
        public string Role = "hold";
        public string Intent = "hold";
        public Vector3 MovementTarget;
        public Vector3 FacingTarget;
        public float SpeedLimit = 8f;
        public bool ShouldSprint;
        public bool Pressing;
        public int MarkTarget = -1;
        public float Priority;
    }

    // Hysteresis lives in the match state (PlayerState.TacticalRole / TacticalRoleHold,
    // MatchState.TacticalPresser) so engine checkpoints and rollback restore it: the
    // coordinator itself is stateless and every peer resimulates the same presser.

    public List<Assignment> BuildAssignments(MatchState s, int team, BallTrajectory? ballPred = null)
    {
        var list = new List<Assignment>(12);
        int opp = 1 - team;
        // scratch buffers are reused between calls (this runs twice every tick)
        var oppPos = _oppPos; var oppVel = _oppVel;
        oppPos.Clear(); oppVel.Clear();
        foreach (var p in s.Players) if (p.Team == opp && !p.SentOff) { oppPos.Add(p.Pos); oppVel.Add(p.Vel); }
        Vector3 ballNow = s.Ball.Pos;
        Vector3 ballRef = ballNow;
        if (ballPred != null && ballPred.Count > 0) ballRef = ballPred.At(0.35f).Position;
        else ballRef = ballNow + Mx.Flat(s.Ball.Vel) * 0.35f;

        bool teamInPoss = s.Ball.Owner >= 0 && s.Ball.Owner < s.Players.Length && s.Players[s.Ball.Owner].Team == team;
        int attackSign = team == 0 ? 1 : -1;
        Vector3 ownGoal = team == 0 ? new Vector3(-Mx.HalfLength, 0, 0) : new Vector3(Mx.HalfLength, 0, 0);
        Vector3 oppGoal = team == 0 ? new Vector3(Mx.HalfLength, 0, 0) : new Vector3(-Mx.HalfLength, 0, 0);

        // #363 cover shadow: when the press is not on, the cover stands in the lane
        // from the carrier to his forward option (the design's "second man shadows
        // the forward option") rather than merely goal-side of the ball.
        Vector3 shadowOpt = Vector3.Zero;
        bool hasShadow = !teamInPoss && s.Ball.Owner >= 0 && s.Ball.Owner < s.Players.Length;
        if (hasShadow)
        {
            var owner = s.Players[s.Ball.Owner];
            hasShadow = owner.Team != team && !owner.SentOff;
            if (hasShadow)
            {
                int dir = -attackSign; // the owner attacks the opposite way
                float bestX = owner.Pos.X * dir + 2f;
                hasShadow = false;
                foreach (var q in s.Players)
                {
                    if (q.Team != owner.Team || q.SentOff || q.IsKeeper || q.Index == owner.Index) continue;
                    float ax = q.Pos.X * dir;
                    if (ax > bestX && Mx.FlatDist(q.Pos, owner.Pos) < 28f) { bestX = ax; shadowOpt = q.Pos; hasShadow = true; }
                }
            }
        }

        // Rank by time to predicted ball using actual player capabilities.
        var byReach = _byReach;
        byReach.Clear();
        foreach (var p in s.Players)
        {
            if (p.Team != team || p.SentOff || p.IsKeeper) continue;
            float maxSpd = PlayerMaxSpeed(p);
            float accel = PlayerAccel(p);
            float t = PlayerPerception.TimeToReach(p.Pos, p.Vel, ballRef, maxSpd, accel);
            float d = Mx.FlatDist(p.Pos, ballRef);
            byReach.Add((p.Index, t, d));
        }
        byReach.Sort(CompareReach);

        int presser = -1, cover = -1, support = -1;
        if (!teamInPoss)
        {
            presser = byReach.Count > 0 ? byReach[0].idx : -1;
            // Hysteresis: keep current presser if close enough to avoid oscillation.
            if (presser >= 0 && s.Players[presser].TacticalRole != "press")
            {
                int prevPresser = (team >= 0 && team < s.TacticalPresser.Length) ? s.TacticalPresser[team] : -1;
                if (prevPresser >= 0 && prevPresser != presser && prevPresser < s.Players.Length)
                {
                    var pp = s.Players[prevPresser];
                    if (pp.Team == team && !pp.SentOff && !pp.IsKeeper)
                    {
                        float prevT = PlayerPerception.TimeToReach(pp.Pos, pp.Vel, ballRef, PlayerMaxSpeed(pp), PlayerAccel(pp));
                        float newT = byReach[0].t;
                        if (prevT <= newT + 0.18f) presser = prevPresser; // stability margin
                    }
                }
            }
            cover = byReach.Count > 1 ? (byReach[0].idx == presser ? byReach[1].idx : byReach[0].idx) : -1;
            if (cover == presser && byReach.Count > 1) cover = byReach[1].idx;
            for (int i = 0; i < byReach.Count; i++)
            {
                if (byReach[i].idx == presser || byReach[i].idx == cover) continue;
                support = byReach[i].idx; break;
            }
        }
        else
        {
            for (int i = 0; i < byReach.Count; i++)
            {
                if (s.Ball.Owner == byReach[i].idx) continue;
                if (support < 0) { support = byReach[i].idx; continue; }
                if (cover < 0) { cover = byReach[i].idx; break; }
            }
        }

        if (_oppPosArr.Length != oppPos.Count) _oppPosArr = new Vector3[oppPos.Count];
        oppPos.CopyTo(_oppPosArr);
        Vector3[] oppPosArr = _oppPosArr;
        if (teamInPoss) BuildSupportSpots(attackSign, ballRef, oppPosArr);

        Vector3 ballVel = Mx.Flat(s.Ball.Vel);
        // #745 design: the pressing budget (one presser + one cover) holds against any
        // controlled carrier; only a genuinely loose/transition ball triggers the
        // recovery shape (the nearest one or two go, the rest move back into shape).
        bool transitionThreat = !teamInPoss && s.Ball.Owner < 0 && ballVel.LengthSquared() > 25f && (ballVel.X * -attackSign) > 2.5f;

        foreach (var p in s.Players)
        {
            if (p.Team != team || p.SentOff) continue;
            var a = new Assignment { PlayerIndex = p.Index, MovementTarget = p.Pos, FacingTarget = ballNow };
            if (p.IsKeeper)
            {
                a.Role = "keeper"; a.Intent = teamInPoss ? "support_keeper" : "protect_goal";
                a.MovementTarget = ownGoal + new Vector3(attackSign * 2.5f, 0, Math.Clamp(ballRef.Z * 0.25f, -4f, 4f));
                a.SpeedLimit = 6f;
                list.Add(a); continue;
            }

            if (teamInPoss)
            {
                if (s.Ball.Owner == p.Index)
                {
                    a.Role = "carrier"; a.Intent = "carrier"; a.FacingTarget = oppGoal; a.SpeedLimit = PlayerMaxSpeed(p);
                }
                else if (p.Index == support)
                {
                    a.Role = "support"; a.Intent = "support";
                    a.MovementTarget = SupportTarget(p);
                    a.FacingTarget = ballNow;
                    a.SpeedLimit = 7.2f;
                }
                else if (p.Index == cover)
                {
                    a.Role = "cover"; a.Intent = "support_cover";
                    a.MovementTarget = CoverTarget(p, ownGoal, ballRef, attackSign, 0.35f);
                    a.FacingTarget = ballNow;
                    a.SpeedLimit = 6.8f;
                }
                else
                {
                    a.Role = PlayerPerception.SpaceScore(p.Pos, oppPosArr) > 0.40f ? "support" : "recycle";
                    a.Intent = a.Role;
                    a.MovementTarget = SupportTarget(p);
                    a.SpeedLimit = 6.8f;
                }
            }
            else
            {
                if (p.Index == presser && !transitionThreat)
                {
                    a.Role = "press"; a.Intent = "press"; a.Pressing = true; a.ShouldSprint = byReach.Count > 0 && byReach[0].t < 1.5f;
                    a.MovementTarget = PressTarget(p, s, ballRef, ownGoal);
                    a.FacingTarget = ballNow;
                    a.SpeedLimit = PlayerMaxSpeed(p);
                    a.Priority = 1f;
                }
                else if (p.Index == presser && transitionThreat)
                {
                    a.Role = "recover"; a.Intent = "transition_recover";
                    a.MovementTarget = RecoverTarget(p, ownGoal, ballRef, attackSign, true);
                    a.SpeedLimit = 8.0f;
                }
                else if (p.Index == cover)
                {
                    a.Role = "cover"; a.Intent = transitionThreat ? "transition_cover" : "cover";
                    a.MovementTarget = CoverTarget(p, ownGoal, ballRef, attackSign, transitionThreat ? 0.22f : 0.38f, hasShadow, shadowOpt);
                    a.FacingTarget = ballNow;
                    a.SpeedLimit = 7.5f;
                }
                else
                {
                    a.Role = "recover"; a.Intent = transitionThreat ? "transition_shape" : "shape";
                    a.MovementTarget = RecoverTarget(p, ownGoal, ballRef, attackSign, transitionThreat);
                    a.MarkTarget = FindMark(p, s, opp, ballNow, ownGoal);
                    a.SpeedLimit = transitionThreat ? 7.8f : 6.8f;
                }
            }

            // Stability bookkeeping: track how long the assigned role has been held.
            // (True target-consistent hysteresis enforcement is a follow-up; this fixes the broken counter.)
            bool roleChanged = p.TacticalRole != "" && p.TacticalRole != a.Role;
            p.TacticalRoleHold = roleChanged ? 0 : p.TacticalRoleHold + 1;
            p.TacticalRole = a.Role;
            list.Add(a);
        }
        int newPresser = -1;
        foreach (var a in list) if (a.Role == "press") { newPresser = a.PlayerIndex; break; }
        if (team >= 0 && team < s.TacticalPresser.Length) s.TacticalPresser[team] = newPresser;
        return list;
    }

    private static float PlayerMaxSpeed(PlayerState p) => p.MaxSpeed;

    private static float PlayerAccel(PlayerState p)
        => Math.Clamp(9f + p.Spec.Pace * 6f + p.Spec.Defending * 3f, 8f, 18f);

    private static Vector3 PressTarget(PlayerState p, MatchState s, Vector3 ballRef, Vector3 ownGoal)
    {
        // Close to ball but stay goal-side when near own box.
        Vector3 goalDir = Mx.FlatDir(ballRef, ownGoal);
        float dGoal = Mx.FlatDist(ballRef, ownGoal);
        float standoff = dGoal < 28f ? 1.2f : 2.0f;
        Vector3 t = ballRef + goalDir * standoff;
        return ClampPitch(t);
    }

    private static Vector3 CoverTarget(PlayerState p, Vector3 ownGoal, Vector3 ballRef, int attackSign, float lerp, bool hasShadow = false, Vector3 shadowOpt = default)
    {
        Vector3 goalSide;
        if (hasShadow)
        {
            // #363: shadow the forward option - stand on the pass lane 12 m up it
            // (outside the <= 3 within 10 m ring, inside the lane segment the test
            // credits), not merely goal-side of the ball. A 0.9 m lateral sit-off
            // keeps the shadow inside the 1.6 m credit window without heading
            // every ball aimed through the lane (the passer's completion rate is
            // the other half of the contract).
            Vector3 lane = Mx.FlatDir(ballRef, shadowOpt);
            float len = Mx.FlatDist(ballRef, shadowOpt);
            float along = len > 14f ? 12f : len * 0.5f;
            goalSide = ballRef + lane * along;
            goalSide += new Vector3(-lane.Z, 0, lane.X) * 0.9f;
        }
        else
        {
            // #745: the cover sits a touch deeper - it is the safety behind the presser and
            // part of the team's playing length, not a second presser.
            goalSide = Vector3.Lerp(ballRef, ownGoal, 0.46f);
            goalSide.X += -attackSign * 1.0f;
            goalSide.Z = Math.Clamp(p.Pos.Z * 0.65f + ballRef.Z * 0.35f, -Mx.HalfWidth + 2f, Mx.HalfWidth - 2f);
        }
        return ClampPitch(Vector3.Lerp(p.Pos, goalSide, Math.Clamp(lerp + 0.25f, 0f, 1f)));
    }

    private static Vector3 RecoverTarget(PlayerState p, Vector3 ownGoal, Vector3 ballRef, int attackSign, bool transition)
    {
        float depth = transition ? 0.50f : 0.38f;
        // #745: role-based depth - defenders drop goal-side and forwards stay higher,
        // so the team keeps its playing length instead of collapsing into one flat block.
        depth += p.Role == Role.Defender ? 0.105f : p.Role == Role.Forward ? -0.09f : 0f;
        Vector3 t = Vector3.Lerp(ballRef, ownGoal, depth);
        // Preserve team width and avoid collapsing shape - each man keeps his lane.
        // #745: the far side keeps its lane almost rigid ("width kept on the far
        // side") so it never stacks in the carrier's corridor (<= 3 within 10 m);
        // the near side may shift with the ball so open play keeps flowing.
        float lanePull = MathF.Abs(p.Pos.Z - ballRef.Z) > 12f ? 0.03f : 0.12f;
        t.Z = Math.Clamp(p.Pos.Z * (1f - lanePull) + ballRef.Z * lanePull, -Mx.HalfWidth + 2f, Mx.HalfWidth - 2f);
        t.X += -attackSign * (transition ? 1.0f : 0f);
        // #745 done-when (<= 3 within 10 m of the ball): the block holds a standoff
        // from the ball whenever there is room for it - the presser and the cover are
        // the only ones who may crowd the carrier.
        float dGoal = Mx.FlatDist(ballRef, ownGoal);
        if (dGoal > 20f)
        {
            var away = t - ballRef; away.Y = 0;
            float d = away.Length();
            if (d < 12f && d > 0.05f) t = ballRef + away * (12f / d);
        }
        return ClampPitch(t);
    }

    private readonly List<Vector3> _oppPos = new(11), _oppVel = new(11);
    private Vector3[] _oppPosArr = Array.Empty<Vector3>();
    private readonly List<(int idx, float t, float dist)> _byReach = new(11);
    private static readonly Comparison<(int idx, float t, float dist)> CompareReach = (a, b) =>
    {
        int c = a.t.CompareTo(b.t);
        return c != 0 ? c : a.dist.CompareTo(b.dist);
    };

    private static readonly float[] SupportZ = { -18f, -12f, -6f, 0f, 6f, 12f, 18f };
    private static readonly float[] SupportX = { 0f, 6f, 12f, -4f };
    private readonly Vector3[] _supportSpot = new Vector3[28];
    private readonly float[] _supportSpace = new float[28];
    private readonly float[] _supportForward = new float[28];

    /// <summary>The 28 candidate support spots ahead of / beside the ball and how much space
    /// each has: the same for every player of the team, so built once per team, per call.</summary>
    private void BuildSupportSpots(int attackSign, Vector3 ballRef, Vector3[] oppPos)
    {
        float baseX = ballRef.X + attackSign * 8f;
        int k = 0;
        foreach (float xo in SupportX)
        foreach (float zo in SupportZ)
        {
            Vector3 c = ClampPitch(new Vector3(baseX + xo * attackSign, 0, Math.Clamp(ballRef.Z + zo, -Mx.HalfWidth + 2f, Mx.HalfWidth - 2f)));
            _supportSpot[k] = c;
            _supportSpace[k] = PlayerPerception.SpaceScore(c, oppPos, 9f);
            _supportForward[k] = (c.X - ballRef.X) * attackSign;
            k++;
        }
    }

    private Vector3 SupportTarget(PlayerState p)
    {
        // Find a support spot: ahead/side of ball, in space, onside-safe.
        float best = float.MinValue;
        Vector3 bestPos = p.Pos;
        for (int k = 0; k < _supportSpot.Length; k++)
        {
            Vector3 c = _supportSpot[k];
            float forward = _supportForward[k];
            float dist = Mx.FlatDist(p.Pos, c);
            float score = _supportSpace[k] * 3f + Math.Clamp(forward / 20f, -1f, 1f) * 1.5f - dist * 0.04f;
            if (p.Role == Role.Defender) score -= Math.Max(0f, forward - 5f) * 0.08f;
            if (p.Role == Role.Forward) score += Math.Max(0f, forward) * 0.03f;
            if (score > best) { best = score; bestPos = c; }
        }
        return bestPos;
    }

    private static int FindMark(PlayerState p, MatchState s, int opp, Vector3 ballNow, Vector3 ownGoal)
    {
        int mark = -1; float best = 14f;
        foreach (var q in s.Players)
        {
            if (q.Team != opp || q.SentOff || q.IsKeeper) continue;
            if (s.Ball.Owner == q.Index) continue;
            if (Mx.FlatDist(q.Pos, ballNow) < 6f) continue;
            float d = Mx.FlatDist(p.Pos, q.Pos);
            float goalSide = Mx.FlatDist(q.Pos, ownGoal);
            float score = d + goalSide * 0.05f;
            if (score < best) { best = score; mark = q.Index; }
        }
        return mark;
    }

    private static Vector3 ClampPitch(Vector3 v)
        => new(Math.Clamp(v.X, -Mx.HalfLength + 1f, Mx.HalfLength - 1f), 0, Math.Clamp(v.Z, -Mx.HalfWidth + 1f, Mx.HalfWidth - 1f));
}
