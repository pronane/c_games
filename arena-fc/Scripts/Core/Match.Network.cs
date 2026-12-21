// Arena FC - networked/deterministic half of MatchEngine.
//
// Kept in a partial file so the offline game loop in Match.cs stays untouched.
// This is the layer the missing snapshot talked about: one authoritative tick can
// carry commands for several humans, and a complete engine checkpoint can be
// captured/restored for rollback, mid-match resume and peer-host handoff.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;
using ArenaFC.Core.Net;

namespace ArenaFC.Core;

public sealed class EngineCheckpoint
{
    public int Tick;
    public MatchState State = new();
    public uint Rng;
    public float Acc;
    public float GlobalTime;
    public List<MatchEvent> Events = new();
    /// <summary>The engine's own private match state (goal celebration, net, timers, the referee's counts...):
    /// every non-readonly private field of plain data, by reflection (#924: a checkpoint taken before a goal
    /// resumed with no celebration and the players walked off elsewhere).</summary>
    public Dictionary<string, object?> Private = new();
}

public sealed partial class MatchEngine
{
    public int CurrentTick
    {
        get => _tick;
        set => _tick = value;
    }

    /// <summary>Everything needed to re-seat a peer host / hard-reset a predictor.</summary>
    public (uint Rng, float Gt, int Tick, float Acc) Timing => (Rng.State, _globalTime, _tick, _acc);

    /// <summary>Clone another engine's complete live state into this one (same options).</summary>
    public void CopyFrom(MatchEngine other)
    {
        OverwriteState(other.State);
        Rng.State = other.Rng.State;
        _acc = other._acc;
        _globalTime = other._globalTime;
        _tick = other._tick;
        Events.Clear();
        Events.AddRange(other.Events.Select(CloneEvent));
        EnginePrivate.Apply(this, EnginePrivate.Capture(other));
        ResetTacticalCache();   // per-tick caches are keyed on _tick and would be stale
    }

    /// <summary>One authoritative fixed tick with per-player human commands.</summary>
    public void StepNetwork(float dt, Dictionary<int, PlayerCommand> cmds) =>
        Tick(dt <= 0f ? Dt : dt, PlayerCommand.None, Canonical(cmds));

    /// <summary>Exact 1/60 s step (used by replay, checkpoints and the server loop).</summary>
    public void StepOneTick(Dictionary<int, PlayerCommand> cmds) =>
        Tick(Dt, PlayerCommand.None, Canonical(cmds));

    /// <summary>Commands as they travel on the wire and in a replay (CommandDto: quantised stick and charge).  The
    /// authoritative tick consumes exactly that form, so a live match, its replay and a remote peer step the same
    /// numbers (#924: a 0.7 stick replayed as 0.69921875 and shots diverged).</summary>
    private static Dictionary<int, PlayerCommand> Canonical(Dictionary<int, PlayerCommand>? cmds)
    {
        if (cmds == null || cmds.Count == 0) return cmds ?? new Dictionary<int, PlayerCommand>();
        var outp = new Dictionary<int, PlayerCommand>(cmds.Count);
        foreach (var kv in cmds) outp[kv.Key] = CommandDto.From(kv.Value).To();
        return outp;
    }

    /// <summary>Nearest outfield player of the requested team to a world position.</summary>
    public int FindNearestForTeam(int team, Vector3 pos, bool excludeKeeper = true)
    {
        int start = team * Options.TeamSize;
        int best = -1;
        float bd = float.MaxValue;
        for (int i = start; i < start + Options.TeamSize && i < State.Players.Length; i++)
        {
            var p = State.Players[i];
            if (p.SentOff) continue;
            if (excludeKeeper && p.IsKeeper) continue;
            float d = Mx.FlatDist2(p.Pos, pos);
            if (d < bd) { bd = d; best = i; }
        }
        return best;
    }

    public EngineCheckpoint Capture() => new()
    {
        Tick = _tick,
        State = CloneState(State),
        Rng = Rng.State,
        Acc = _acc,
        GlobalTime = _globalTime,
        Events = Events.Select(CloneEvent).ToList(),
        Private = EnginePrivate.Capture(this),
    };

    public void Restore(EngineCheckpoint c)
    {
        OverwriteState(c.State);
        Rng.State = c.Rng;
        _acc = c.Acc;
        _globalTime = c.GlobalTime;
        _tick = c.Tick;
        Events.Clear();
        Events.AddRange(c.Events.Select(CloneEvent));
        EnginePrivate.Apply(this, c.Private);
        ResetTacticalCache();
    }

    /// <summary>Rewind to an authoritative snapshot state (rollback / reconnect).</summary>
    public void RestoreFrom(MatchState authoritative, uint rng, float globalTime, int tick)
    {
        OverwriteState(authoritative);
        Rng.State = rng;
        _globalTime = globalTime;
        _acc = 0f;
        _tick = tick;
        ResetTacticalCache();
    }

    /// <summary>Set only the timing/RNG words (snapshot application on a mirror engine).</summary>
    public void RestoreTiming(uint rng, float globalTime, int tick)
    {
        Rng.State = rng;
        _globalTime = globalTime;
        _acc = 0f;
        _tick = tick;
        ResetTacticalCache();
    }

    /// <summary>Overlay the networked fields of an authoritative state on a restored
    /// checkpoint, keeping the checkpoint's internal timers (RNG, decision, locks…).
    /// This is the rollback correction: the wire snapshot is intentionally compact.</summary>
    public void ApplyAuthoritative(MatchState authoritative, uint rng, float globalTime, int tick)
    {
        var s = State;
        int n = Math.Min(s.Players.Length, authoritative.Players.Length);
        for (int i = 0; i < n; i++)
        {
            var src = authoritative.Players[i];
            var dst = s.Players[i];
            dst.Pos = src.Pos;
            dst.Vel = src.Vel;
            dst.Facing = src.Facing;
            dst.Action = src.Action;
        }
        s.Ball.Pos = authoritative.Ball.Pos;
        s.Ball.Vel = authoritative.Ball.Vel;
        s.Ball.Owner = authoritative.Ball.Owner;
        s.Score = (int[])authoritative.Score.Clone();
        s.Clock = authoritative.Clock;
        s.Phase = authoritative.Phase;
        s.Half = authoritative.Half;
        s.Controlled = authoritative.Controlled;
        s.ControlledAway = authoritative.ControlledAway;
        s.Commentary = authoritative.Commentary;
        RestoreTiming(rng, globalTime, tick);
    }

    /// <summary>Apply a full v2 state checkpoint (join / replay / host migration).
    /// Mutates the existing player objects so their immutable CharacterSpec survives.</summary>
    public void ApplyFull(FullStateDto f)
    {
        var s = State;
        int n = Math.Min(f.Players.Length, s.Players.Length);
        for (int i = 0; i < n; i++)
        {
            var d = f.Players[i];
            var p = s.Players[i];
            p.Pos = new Vector3(d.X, 0f, d.Z);
            p.Vel = new Vector3(d.Vx, 0f, d.Vz);
            p.Facing = new Vector3(d.Fx, 0f, d.Fz);
            p.Home = new Vector3(d.Hx, 0f, d.Hz);
            p.Target = new Vector3(d.Tx, 0f, d.Tz);
            p.Stamina = d.St; p.AnimPhase = d.Ap; p.ActionTimer = d.At;
            p.ActionDuration = d.Ad; p.ActionContactAt = d.Ac;
            p.DecisionTimer = d.Dt; p.PossessionLock = d.Pl; p.TackleLock = d.Tl;
            p.Action = d.A; p.IsKeeper = d.Ik; p.Cards = d.C;
            p.Pressing = d.Pr; p.Shielding = d.Sh;
            // This used to read `p.Dribbling = d.Sh; p.Sprinting = false;` - a copy
            // -paste error that turned shielding into dribbling and killed sprint.
            p.Dribbling = d.Drb; p.Sprinting = d.Spr;
            p.MustPlayBall = d.Mpb; p.SentOff = d.So;
            p.JockeyState = d.Jk; p.RunType = d.Rt; p.SkillTimer = d.Sk;
            p.Tackle = (TackleKind)d.Tk; p.TackleClock = d.Tc;
            p.FirstTouchQuality = d.Fq; p.TacticsPressMult = d.Tp;
            p.Team = d.Team; p.Slot = d.Slot; p.Role = (Role)d.Role;
        }
        var b = f.Ball;
        s.Ball.Pos = new Vector3(b.X, b.Y, b.Z);
        s.Ball.Vel = new Vector3(b.Vx, b.Vy, b.Vz);
        s.Ball.Spin = new Vector3(b.Sx, b.Sy, b.Sz);
        s.Ball.Roll = new Vector3(b.Rx, b.Ry, b.Rz);
        s.Ball.SinceTouch = b.St;
        s.Ball.CarryVel = new Vector3(b.Cvx, 0f, b.Cvz); s.Ball.CarryOwner = b.Co;
        s.Ball.CarryLead = b.Cl; s.Ball.CarryGap = b.Cg; s.Ball.TouchDue = b.Td;
        s.Ball.CarryPos = new Vector3(b.Cpx, Mx.BallRadius, b.Cpz);
        s.Ball.Owner = b.O; s.Ball.LastTouch = b.Lt; s.Ball.LastTouchSide = b.Lts;
        s.Ball.PassFrom = b.Pf; s.Ball.PassReceiver = b.Pr;
        s.Ball.PassTarget = new Vector3(b.Px, 0f, b.Pz);
        s.Ball.LastTouchPos = new Vector3(b.Lx, b.Ly, b.Lz);
        s.Ball.FreeTime = b.Ft; s.Ball.NoPickup = b.Np;
        s.Ball.HasPending = b.Hp; s.Ball.PendingKind = b.Pk; s.Ball.PendingFrom = b.Pfm;
        s.Ball.PendingVel = new Vector3(b.Pvx, b.Pvy, b.Pvz);
        s.Ball.PendingPos = new Vector3(b.Ppx, b.Ppy, b.Ppz);
        s.Ball.PendingNoPickup = b.Pnp; s.Ball.PendingReceiver = b.Prec;
        if (f.Score.Length >= 2) s.Score = (int[])f.Score.Clone();
        if (f.Shots.Length >= 2) s.Shots = (int[])f.Shots.Clone();
        if (f.Sot.Length >= 2) s.ShotsOnTarget = (int[])f.Sot.Clone();
        if (f.Passes.Length >= 2) s.Passes = (int[])f.Passes.Clone();
        if (f.Fouls.Length >= 2) s.Fouls = (int[])f.Fouls.Clone();
        if (f.Corners.Length >= 2) s.Corners = (int[])f.Corners.Clone();
        if (f.Poss.Length >= 2) s.PossessionTime = (float[])f.Poss.Clone();
        s.AddedTime = f.Added;
        s.Xg = f.Xg is { Length: >= 2 } ? (float[])f.Xg.Clone() : new float[2];
        s.YellowCards = f.Yellows is { Length: >= 2 } ? (int[])f.Yellows.Clone() : new int[2];
        s.RedCards = f.Reds is { Length: >= 2 } ? (int[])f.Reds.Clone() : new int[2];
        s.ShootoutKicksHome = f.SkH; s.ShootoutKicksAway = f.SkA;
        s.ShootoutTakerSide = f.SkT; s.ShootoutShotTaken = f.SkS; s.ShootoutTimer = f.SkTimer;
        s.Phase = (Phase)f.Phase;
        s.PhaseTimer = f.Pt; s.Clock = f.Clock; s.Half = f.Half;
        s.Controlled = f.Ctrl; s.ControlledAway = f.CtrlA;
        s.KickoffSide = f.Ks; s.RestartSide = f.Rs; s.AttackSign = f.As;
        s.RestartPos = new Vector3(f.Rx, 0f, f.Rz);
        s.ControlLock = f.Cl; s.Commentary = f.Com; s.GoalScorer = f.Gs;
        Events.Clear();
        foreach (var text in f.Ev)
            Events.Add(new MatchEvent { Kind = EventKind.Info, Text = text, Clock = f.Clock, Side = 0 });
        RestoreTiming(f.Rng, f.Gt, f.Tick);
        _acc = f.Acc;
    }

    internal static MatchEvent CloneEvent(MatchEvent e) => new()
    {
        Kind = e.Kind, Text = e.Text, Clock = e.Clock, Side = e.Side,
    };

    /// <summary>Every mutable gameplay word of a player.  A partial copy used to
    /// lose dribbling, skill timers, jockey/run state and tactics multipliers, so a
    /// rollback or a resume handoff silently diverged from the authoritative tick.</summary>
    private static PlayerState ClonePlayer(PlayerState p) => StateCopy.Clone(p);

    private static BallState CloneBall(BallState b) => StateCopy.Clone(b);

    // Every field, by reflection (#924): the hand-kept lists here had fallen behind MatchState - possession
    // (PossTeam/PossSince) and the net state were never copied, so a restored checkpoint or a rollback quietly
    // diverged from the engine it came from.
    internal static MatchState CloneState(MatchState s) => StateCopy.Clone(s);

    /// <summary>Copy a foreign state into THIS engine's State object without aliasing it.</summary>
    internal void OverwriteState(MatchState src) => StateCopy.CopyInto(src, State);
}

/// <summary>Deep copy of the authoritative state classes, every public instance field (#924).  MatchState,
/// PlayerState and BallState (and arrays of them) are copied deeply; value arrays are cloned; anything else
/// (a player's CharacterSpec, strings) is shared, as before.</summary>
internal static class StateCopy
{
    private static readonly System.Collections.Concurrent.ConcurrentDictionary<Type, System.Reflection.FieldInfo[]> Fields = new();
    private static readonly HashSet<Type> Deep = new() { typeof(MatchState), typeof(PlayerState), typeof(BallState) };

    private static System.Reflection.FieldInfo[] Of(Type t) => Fields.GetOrAdd(t, x =>
        x.GetFields(System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.Public));

    public static T Clone<T>(T src) where T : class, new()
    {
        var dst = new T();
        CopyInto(src, dst);
        return dst;
    }

    public static void CopyInto(object src, object dst)
    {
        foreach (var f in Of(src.GetType()))
        {
            if (f.IsInitOnly) continue;
            f.SetValue(dst, DeepValue(f.GetValue(src)));
        }
    }

    private static object? DeepValue(object? v)
    {
        switch (v)
        {
            case null:
                return null;
            case Array a:
            {
                var et = a.GetType().GetElementType()!;
                if (!Deep.Contains(et)) return a.Clone();
                var copy = Array.CreateInstance(et, a.Length);
                for (int i = 0; i < a.Length; i++) copy.SetValue(DeepValue(a.GetValue(i)), i);
                return copy;
            }
        }
        var t = v.GetType();
        if (!Deep.Contains(t)) return v;
        var dst = Activator.CreateInstance(t)!;
        CopyInto(v, dst);
        return dst;
    }
}

/// <summary>The private plain-data fields of MatchEngine and of the stateful helpers it owns (the referee), for
/// checkpoints and engine copies (#924).  Value types, strings, nullable structs and arrays of value types are
/// copied; caches and object references are left alone (Restore resets the tactical caches).</summary>
internal static class EnginePrivate
{
    private const System.Reflection.BindingFlags Inst =
        System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic;
    private static readonly System.Collections.Concurrent.ConcurrentDictionary<Type, System.Reflection.FieldInfo[]> Fields = new();

    private static bool Plain(Type t) =>
        t.IsValueType || t == typeof(string) || (t.IsArray && t.GetElementType()!.IsValueType);

    private static System.Reflection.FieldInfo[] Of(Type t) => Fields.GetOrAdd(t, x =>
        x.GetFields(Inst).Where(f => !f.IsInitOnly && Plain(f.FieldType)).ToArray());

    private static IEnumerable<(string Key, object Target)> Owners(MatchEngine e)
    {
        yield return ("", e);
        var referee = typeof(MatchEngine).GetField("_referee", Inst)?.GetValue(e);
        if (referee != null) yield return ("referee.", referee);
    }

    public static Dictionary<string, object?> Capture(MatchEngine e)
    {
        var d = new Dictionary<string, object?>();
        foreach (var (key, target) in Owners(e))
            foreach (var f in Of(target.GetType()))
            {
                var v = f.GetValue(target);
                d[key + f.Name] = v is Array a ? a.Clone() : v;
            }
        return d;
    }

    public static void Apply(MatchEngine e, Dictionary<string, object?>? d)
    {
        if (d == null || d.Count == 0) return;
        foreach (var (key, target) in Owners(e))
            foreach (var f in Of(target.GetType()))
                if (d.TryGetValue(key + f.Name, out var v))
                    f.SetValue(target, v is Array a ? a.Clone() : v);
    }
}
