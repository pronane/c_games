using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.Json;
using ArenaFC.Core;
using Godot;

namespace ArenaFC.GodotGame;

/// <summary>
/// QA: `--gameplay-report PATH` makes a match write what happened while it ran (usually
/// alongside `--ai-vs-ai` and Godot's `--write-movie`), so CI can check a recording of the
/// game against targets: was there football (passes, shots, the ball and players moving,
/// possession changing), did the players animate (clips used, planted-foot slide, lock
/// coverage, contact timing), and what each frame cost (simulation step, rig sync).
/// Timings come from the CI machine and software rendering, so they are compared with
/// generous budgets; the football and animation numbers are the real checks.
/// </summary>
public sealed class GameplayReport
{
    public static string? PathFromArgs()
    {
        var args = OS.GetCmdlineUserArgs();
        int i = Array.IndexOf(args, "--gameplay-report");
        return i >= 0 && i + 1 < args.Length ? args[i + 1] : null;
    }

    private readonly string _path;
    private readonly List<double> _stepMs = new(), _syncMs = new(), _frameMs = new();
    private readonly HashSet<string> _clips = new(StringComparer.Ordinal);
    private readonly List<object> _matchTimeline = new();
    private int _frames, _ticksStart = -1, _ticks, _possessionChanges, _lastPossTeam = -2;
    private float _clockStart = -1f, _clock;
    private double _ballDistance, _playerDistance;
    private System.Numerics.Vector3 _lastBall;
    private System.Numerics.Vector3[]? _lastPlayers;
    private bool _written;

    public GameplayReport(string path) { _path = path; }

    public static long Now() => Stopwatch.GetTimestamp();
    public static double Ms(long since) => (Stopwatch.GetTimestamp() - since) * 1000.0 / Stopwatch.Frequency;

    public void AddStep(double ms) => _stepMs.Add(ms);
    public void AddSync(double ms) => _syncMs.Add(ms);

    /// <summary>Once per physics frame, after the rigs are synced.</summary>
    public void Frame(MatchEngine engine, CharacterRig[] rigs, double frameDelta)
    {
        var s = engine.State;
        _frames++;
        _frameMs.Add(frameDelta * 1000.0);
        if (_ticksStart < 0) { _ticksStart = engine.CurrentTick; _clockStart = s.Clock; _lastBall = s.Ball.Pos; }
        _ticks = engine.CurrentTick - _ticksStart;
        _clock = s.Clock - _clockStart;
        var ball = s.Ball.Pos;
        _ballDistance += Mx.FlatDist(ball, _lastBall);
        _lastBall = ball;
        if (_lastPlayers == null || _lastPlayers.Length != s.Players.Length)
            _lastPlayers = s.Players.Select(p => p.Pos).ToArray();
        for (int i = 0; i < s.Players.Length; i++)
        {
            _playerDistance += Mx.FlatDist(s.Players[i].Pos, _lastPlayers[i]);
            _lastPlayers[i] = s.Players[i].Pos;
        }
        int team = s.Ball.Owner >= 0 && s.Ball.Owner < s.Players.Length ? s.Players[s.Ball.Owner].Team : -1;
        if (team >= 0)
        {
            if (_lastPossTeam >= 0 && team != _lastPossTeam) _possessionChanges++;
            _lastPossTeam = team;
        }
        // One sample every 0.25 s ties visible footage to the live simulation:
        // possession, support runs, pressing and team-shape/recovery measurements.
        if (engine.CurrentTick % 15 == 0)
        {
            var homeShape = TeamShape(s.Players, 0);
            var awayShape = TeamShape(s.Players, 1);
            int supportRuns = team >= 0
                ? s.Players.Count(p => p.Team == team && p.Index != s.Ball.Owner && p.RunType > 0) : 0;
            int pressing = s.Players.Count(p => p.Pressing);
            double defensiveHomeDeviation = team >= 0
                ? s.Players.Where(p => p.Team != team && !p.IsKeeper).Select(p => Mx.FlatDist(p.Pos, p.Home)).DefaultIfEmpty().Average()
                : 0.0;
            _matchTimeline.Add(new
            {
                tick = engine.CurrentTick, clock = Math.Round(s.Clock, 3), phase = s.Phase.ToString(),
                possessionTeam = team, ballOwner = s.Ball.Owner, supportRunPlayers = supportRuns,
                pressingPlayers = pressing, defensiveHomeDeviationM = Math.Round(defensiveHomeDeviation, 3),
                homeShape, awayShape
            });
        }
        foreach (var r in rigs)
            if (r?.Soccer != null && r.Soccer.CurrentClip.Length > 0) _clips.Add(r.Soccer.CurrentClip);
        // #758 regression measures (owner, 12 Dec: gliding feet, kicks that never touch the ball)
        if (_lastClip.Length != rigs.Length) { _lastClip = new string[rigs.Length]; _lastSole = new Godot.Vector3[rigs.Length * 2]; _hasSole = new bool[rigs.Length]; }
        for (int i = 0; i < rigs.Length && i < s.Players.Length; i++)
        {
            var sr = rigs[i]?.Soccer; if (sr == null) continue;
            float v = Mx.Flat(s.Players[i].Vel).Length();
            if (v >= 2f)
            {
                _movingFrames++;
                if (_lastClip[i] != null && sr.CurrentClip != _lastClip[i]) _clipChanges++;
            }
            _lastClip[i] = sr.CurrentClip;
            if (!sr.BootSegments(out var lh, out var lt, out var rh, out var rt)) { _hasSole[i] = false; continue; }
            var up = new Godot.Vector3(0, .05f, 0);
            Godot.Vector3 sl = (lh + lt) * .5f - up, sR = (rh + rt) * .5f - up;
            float lY = Math.Min(lh.Y, lt.Y) - .05f, rY = Math.Min(rh.Y, rt.Y) - .05f;
            if (_hasSole[i] && v >= 2f && frameDelta > 0)
            {
                foreach (var (now, prev, y, left) in new[] { (sl, _lastSole[2 * i], lY, true), (sR, _lastSole[2 * i + 1], rY, false) })
                {
                    if (y > .03f) continue;
                    _soleGroundFrames++;
                    float sp = new Godot.Vector2(now.X - prev.X, now.Z - prev.Z).Length() / (float)frameDelta;
                    if (sp > .5f) _soleSkateFrames++;
                    int band = Math.Min(SkateBands.Length - 1, (int)((v - 2f) / 1f));
                    _skateBand[band, 0]++; if (sp > .5f) _skateBand[band, 1]++;
                    if (sp > .5f) { if (sr.FootLocked(left)) { _skateLocked++; if (sr.AnkleResidual(left) > .02f) _skateLockedShort++;
                        var an = sr.LockAnchor(left); var nw = now + up; _skateLockedOff += new Godot.Vector2(nw.X - an.X, nw.Z - an.Z).Length(); }
                        else if (y > .012f) _skateSkim++; else _skateDrag++; }
                    var ck = sr.CurrentClip;
                    _skateClip.TryGetValue(ck, out var cc); cc.g++; if (sp > .5f) cc.s++; _skateClip[ck] = cc;
                    if (y <= .015f) { _soleTurfFrames++; if (sp > .5f) _soleTurfSkateFrames++; }
                }
            }
            // the point of the boot actually on the grass (heel or toe, whichever is lower) - a planted foot rolling
            // from heel to toe moves its middle forward without sliding; this is the contact that must not slide
            Godot.Vector3 cl = lh.Y <= lt.Y ? lh : lt, cr = rh.Y <= rt.Y ? rh : rt;
            if (_hasSole[i] && v >= 2f && frameDelta > 0 && _lastContact.Length == _lastSole.Length)
                foreach (var (now, prev, y) in new[] { (cl, _lastContact[2 * i], lY), (cr, _lastContact[2 * i + 1], rY) })
                {
                    if (y > .03f) continue;
                    _contactGround++;
                    if (new Godot.Vector2(now.X - prev.X, now.Z - prev.Z).Length() / (float)frameDelta > .5f) _contactSkate++;
                }
            if (_lastContact.Length != _lastSole.Length) _lastContact = new Godot.Vector3[_lastSole.Length];
            _lastContact[2 * i] = cl; _lastContact[2 * i + 1] = cr;
            _lastSole[2 * i] = sl; _lastSole[2 * i + 1] = sR; _hasSole[i] = true;
        }
        // #758 arm swing (owner, 13 Dec: arms not moving / stuck out in front while running)
        for (int i = 0; i < rigs.Length && i < s.Players.Length; i++)
        {
            var sr = rigs[i]?.Soccer; if (sr == null) continue;
            float v = Mx.Flat(s.Players[i].Vel).Length();
            var a = sr.TrackArms((float)frameDelta, v >= 3f);
            if (a is not (float rl, float rr, float corr)) continue;
            _armFrames++;
            bool still = Math.Min(rl, rr) < 20f, unison = corr > .3f, stuck = sr.LastForearmSweep < 45f;
            if (stuck) _armStuck++;
            if (still) _armStill++;
            if (unison) _armUnison++;
            if (still || unison || stuck) { _armBadByClip.TryGetValue(sr.CurrentClip, out var c); _armBadByClip[sr.CurrentClip] = c + 1; }
            _armClipFrames.TryGetValue(sr.CurrentClip, out var cf); _armClipFrames[sr.CurrentClip] = cf + 1;
        }
        // #758 pose audit (owner, 13 Dec: odd poses found by eye in renders) - every player, every frame
        for (int i = 0; i < rigs.Length && i < s.Players.Length; i++)
        {
            var sr = rigs[i]?.Soccer; if (sr == null) continue;
            _auditFrames++;
            var fault = sr.AuditPose(out var detail);
            if (fault == PoseFault.None) continue;
            for (int k = 0; k < _auditFaults.Length; k++)
                if (((int)fault & (1 << k)) != 0)
                {
                    _auditFaults[k]++;
                    _auditByClip[k].TryGetValue(sr.CurrentClip, out var c); _auditByClip[k][sr.CurrentClip] = c + 1;
                    if (AuditPath != null && _auditDumped[k] < 25 && _frames % 7 == 0)
                    {
                        _auditDumped[k]++;
                        var p = s.Players[i];
                        System.IO.File.AppendAllText(AuditPath, System.FormattableString.Invariant(
                            $"{{\"fault\":\"{SoccerClipRig.PoseFaultNames[k]}\",\"frame\":{_frames},\"player\":{i},\"clip\":\"{sr.CurrentClip}\",\"speed\":{Mx.Flat(p.Vel).Length():F2},\"action\":\"{p.Action}\",\"detail\":\"{detail.Trim()}\",\"bones\":{sr.PoseJson()}}}\n"));
                    }
                }
        }
    }

    private long _armFrames, _armStill, _armUnison, _armStuck;
    private readonly Dictionary<string, int> _armBadByClip = new(), _armClipFrames = new();
    private static object TeamShape(PlayerState[] players, int team)
    {
        var members = players.Where(p => p.Team == team && !p.IsKeeper).ToArray();
        if (members.Length == 0) return new { players = 0, lengthM = 0.0, widthM = 0.0, homeDeviationM = 0.0 };
        float minX = members.Min(p => p.Pos.X), maxX = members.Max(p => p.Pos.X);
        float minZ = members.Min(p => p.Pos.Z), maxZ = members.Max(p => p.Pos.Z);
        double homeDeviation = members.Average(p => Mx.FlatDist(p.Pos, p.Home));
        return new
        {
            players = members.Length, lengthM = Math.Round(maxX - minX, 3),
            widthM = Math.Round(maxZ - minZ, 3), homeDeviationM = Math.Round(homeDeviation, 3)
        };
    }

    private static readonly string? AuditPath = System.Environment.GetEnvironmentVariable("ARENA_POSE_AUDIT");
    private long _auditFrames;
    private readonly long[] _auditFaults = new long[7];
    private readonly int[] _auditDumped = new int[7];
    private readonly Dictionary<string, int>[] _auditByClip = Enumerable.Range(0, 7).Select(_ => new Dictionary<string, int>()).ToArray();

    private string[] _lastClip = Array.Empty<string>();
    private Godot.Vector3[] _lastSole = Array.Empty<Godot.Vector3>();
    private bool[] _hasSole = Array.Empty<bool>();
    private long _movingFrames, _clipChanges, _soleGroundFrames, _soleSkateFrames, _soleTurfFrames, _soleTurfSkateFrames;
    // sole skating by player speed (2-3, 3-4, 4-5, 5-6, 6+ m/s) and by clip - where the feet slide (#758)
    private static readonly string[] SkateBands = { "2-3", "3-4", "4-5", "5-6", "6+" };
    private readonly long[,] _skateBand = new long[5, 2];
    private long _skateLocked, _skateLockedShort, _skateSkim, _skateDrag, _contactGround, _contactSkate;
    private double _skateLockedOff;
    private Godot.Vector3[] _lastContact = System.Array.Empty<Godot.Vector3>();
    private readonly Dictionary<string, (long g, long s)> _skateClip = new();
    private int _kicks, _kicksOnBoot;

    /// <summary>A pass or shot left a player: was the drawn ball at his boot (within 3 cm) on that frame?</summary>
    public void Kick(bool onBoot) { _kicks++; if (onBoot) _kicksOnBoot++; }
    private int _pickups, _pickupsOnBoot;
    /// <summary>A running player collected a loose ball: was the drawn ball at his boot on the frame before?</summary>
    public void Pickup(bool onBoot) { _pickups++; if (onBoot) _pickupsOnBoot++; }
    /// <summary>#758: a dribble touch, with the gap (m) between the drawn ball and the nearer boot.</summary>
    public void DribbleTouch(float gap) => _dribbleGaps.Add(gap);
    private readonly List<float> _dribbleGaps = new();

    public void Write(MatchEngine engine, CharacterRig[] rigs, ArenaFC.Core.Animation.AnimationMetrics metrics)
    {
        if (_written) return;
        _written = true;
        var s = engine.State;
        int plantFrames = 0, lockedFrames = 0; double contractSlide = 0; int rigsWithPlants = 0;
        foreach (var r in rigs)
        {
            if (r?.Soccer == null) continue;
            plantFrames += r.Soccer.PlantFrames;
            lockedFrames += r.Soccer.LockedPlantFrames;
            if (r.Soccer.PlantFrames > 0) { contractSlide += r.Soccer.ContractPlantSlide; rigsWithPlants++; }
        }
        static double P(List<double> v, double q)
        {
            if (v.Count == 0) return 0;
            var a = v.OrderBy(x => x).ToList();
            return a[Math.Clamp((int)Math.Ceiling(q * a.Count) - 1, 0, a.Count - 1)];
        }
        var events = engine.Events.GroupBy(e => e.Kind.ToString()).ToDictionary(g => g.Key, g => g.Count());
        double seconds = _frameMs.Sum() / 1000.0;
        var report = new Dictionary<string, object>
        {
            ["frames"] = _frames,
            ["seconds"] = Math.Round(seconds, 2),
            ["scenario"] = new
            {
                seed = engine.Options.Seed, teamSize = engine.Options.TeamSize,
                commitSha = System.Environment.GetEnvironmentVariable("ARENA_FC_COMMIT_SHA") ?? System.Environment.GetEnvironmentVariable("GITHUB_SHA") ?? "",
                simulationTicks = engine.CurrentTick
            },
            ["match_timeline"] = _matchTimeline,
            ["event_timeline"] = engine.Events.Select((e, i) => new
            {
                sequence = i, clock = e.Clock, kind = e.Kind.ToString(), side = e.Side, text = e.Text
            }).ToArray(),
            ["sim_ticks"] = _ticks,
            ["game_clock_seconds"] = Math.Round(_clock, 1),
            ["players"] = s.Players.Length,
            ["score"] = new[] { s.Score[0], s.Score[1] },
            ["shots"] = s.Shots[0] + s.Shots[1],
            ["shots_on_target"] = s.ShotsOnTarget[0] + s.ShotsOnTarget[1],
            ["passes"] = s.Passes[0] + s.Passes[1],
            ["possession_changes"] = _possessionChanges,
            ["ball_distance_m"] = Math.Round(_ballDistance, 1),
            ["player_distance_m"] = Math.Round(_playerDistance, 1),
            ["events"] = events,
            ["distinct_clips"] = _clips.Count,
            ["clips"] = _clips.OrderBy(c => c).ToArray(),
            ["planted_foot_slide_mps"] = Math.Round(metrics.AvgFootSlide, 4),
            ["planted_foot_slide_samples"] = metrics.Samples,
            ["plant_window_lock_coverage"] = plantFrames > 0 ? Math.Round((double)lockedFrames / plantFrames, 4) : 0.0,
            ["plant_window_slide_mps_all_frames"] = rigsWithPlants > 0 ? Math.Round(contractSlide / rigsWithPlants, 4) : 0.0,
            ["plant_missed_by_clip"] = SoccerClipRig.MissedPlantByClip
                .OrderByDescending(kv => kv.Value.Sum()).Take(25)
                .ToDictionary(kv => kv.Key, kv => (object)new Dictionary<string, int>
                {
                    ["plant_frames"] = SoccerClipRig.PlantFramesByClip.GetValueOrDefault(kv.Key),
                    ["stepping"] = kv.Value[0], ["waiting_after_stretch"] = kv.Value[1], ["never_engaged"] = kv.Value[2],
                }),
            ["footsteps"] = metrics.FootstepEvents,
            ["clip_transitions"] = metrics.TransitionEvents,
            ["avg_transition_discontinuity"] = Math.Round(metrics.AvgTransitionDiscontinuity, 4),
            ["contact_events"] = metrics.ContactEvents,
            ["avg_contact_frame_error"] = Math.Round(metrics.AvgContactFrameError, 3),
            ["kicks"] = _kicks,
            ["kick_boot_contact_fraction"] = _kicks > 0 ? Math.Round((double)_kicksOnBoot / _kicks, 3) : 1.0,
            ["pickups"] = _pickups,
            ["pickup_boot_contact_fraction"] = _pickups > 0 ? Math.Round((double)_pickupsOnBoot / _pickups, 3) : 1.0,
            ["turf_skim_fraction"] = _soleTurfFrames > 0 ? Math.Round((double)_soleTurfSkateFrames / _soleTurfFrames, 3) : 0.0,
            ["pose_audit_frames"] = _auditFrames,
            ["dribble_touches"] = _dribbleGaps.Count,
            ["dribble_touch_contact_fraction"] = _dribbleGaps.Count > 0 ? Math.Round((double)_dribbleGaps.Count(g => g < .05f) / _dribbleGaps.Count, 3) : 0.0,
            ["dribble_touch_gap_median_m"] = _dribbleGaps.Count > 0 ? Math.Round(_dribbleGaps.OrderBy(g => g).ElementAt(_dribbleGaps.Count / 2), 3) : 0.0,
            ["arm_still_fraction"] = _armFrames > 0 ? Math.Round((double)_armStill / _armFrames, 3) : 0.0,
            ["arm_forearm_stuck_fraction"] = _armFrames > 0 ? Math.Round((double)_armStuck / _armFrames, 3) : 0.0,
            ["arm_unison_fraction"] = _armFrames > 0 ? Math.Round((double)_armUnison / _armFrames, 3) : 0.0,
            ["arm_bad_clips"] = _armBadByClip.OrderByDescending(kv => kv.Value).Take(12)
                .ToDictionary(kv => kv.Key, kv => (object)$"{kv.Value}/{_armClipFrames.GetValueOrDefault(kv.Key)}"),
            ["pose_hand_in_torso_fraction"] = _auditFrames > 0 ? Math.Round((double)_auditFaults[0] / _auditFrames, 4) : 0.0,
            ["pose_leg_clash_fraction"] = _auditFrames > 0 ? Math.Round((double)_auditFaults[1] / _auditFrames, 4) : 0.0,
            ["pose_knee_backward_fraction"] = _auditFrames > 0 ? Math.Round((double)_auditFaults[2] / _auditFrames, 4) : 0.0,
            ["pose_elbow_backward_fraction"] = _auditFrames > 0 ? Math.Round((double)_auditFaults[3] / _auditFrames, 4) : 0.0,
            ["pose_heel_tuck_fraction"] = _auditFrames > 0 ? Math.Round((double)_auditFaults[4] / _auditFrames, 4) : 0.0,
            ["pose_foot_under_turf_fraction"] = _auditFrames > 0 ? Math.Round((double)_auditFaults[5] / _auditFrames, 4) : 0.0,
            ["pose_head_twist_fraction"] = _auditFrames > 0 ? Math.Round((double)_auditFaults[6] / _auditFrames, 4) : 0.0,
            ["pose_guard_corrections_per_s"] = new Dictionary<string, object>
            {
                ["knee_plane"] = _clock > 0 ? Math.Round(SoccerClipRig.GuardKnee / _clock, 2) : 0.0,
                ["shin_gap"] = _clock > 0 ? Math.Round(SoccerClipRig.GuardShins / _clock, 2) : 0.0,
                ["elbow"] = _clock > 0 ? Math.Round(SoccerClipRig.GuardElbow / _clock, 2) : 0.0,
            },
            ["pose_audit_worst_clips"] = Enumerable.Range(0, 7).ToDictionary(k => SoccerClipRig.PoseFaultNames[k],
                k => (object)_auditByClip[k].OrderByDescending(kv => kv.Value).Take(5).ToDictionary(kv => kv.Key, kv => kv.Value)),
            ["sole_skating_fraction"] = _soleGroundFrames > 0 ? Math.Round((double)_soleSkateFrames / _soleGroundFrames, 3) : 0.0,
            ["contact_skating_fraction"] = _contactGround > 0 ? Math.Round((double)_contactSkate / _contactGround, 3) : 0.0,
            ["sole_skating_kind"] = new Dictionary<string, long> { ["locked_foot"] = _skateLocked, ["locked_leg_short"] = _skateLockedShort, ["locked_mean_cm_off_anchor"] = (long)(100 * _skateLockedOff / Math.Max(1, _skateLocked)), ["swing_skim_12_30mm"] = _skateSkim, ["on_turf_unlocked"] = _skateDrag },
            ["sole_skating_by_speed"] = Enumerable.Range(0, SkateBands.Length).ToDictionary(b => SkateBands[b],
                b => _skateBand[b, 0] > 0 ? $"{(double)_skateBand[b, 1] / _skateBand[b, 0]:0.00} of {_skateBand[b, 0]}" : "-"),
            ["sole_skating_worst_clips"] = _skateClip.Where(kv => kv.Value.g >= 200).OrderByDescending(kv => kv.Value.s)
                .Take(12).ToDictionary(kv => kv.Key, kv => $"{(double)kv.Value.s / kv.Value.g:0.00} of {kv.Value.g}"),
            ["gait_clip_changes_per_s"] = _movingFrames > 0 ? Math.Round(_clipChanges / (_movingFrames * Math.Max(1e-6, seconds / Math.Max(1, _frames))), 2) : 0.0,
            ["sim_step_ms_p50"] = Math.Round(P(_stepMs, .5), 3),
            ["sim_step_ms_p95"] = Math.Round(P(_stepMs, .95), 3),
            ["sim_step_ms_max"] = Math.Round(P(_stepMs, 1), 3),
            ["rig_sync_ms_p50"] = Math.Round(P(_syncMs, .5), 3),
            ["rig_sync_ms_p95"] = Math.Round(P(_syncMs, .95), 3),
            ["rig_sync_ms_max"] = Math.Round(P(_syncMs, 1), 3),
            ["timing_note"] = "CI machine with software rendering; compare against generous budgets only",
        };
        var dir = System.IO.Path.GetDirectoryName(System.IO.Path.GetFullPath(_path));
        if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
        File.WriteAllText(_path, JsonSerializer.Serialize(report, new JsonSerializerOptions { WriteIndented = true }));
        GD.Print($"ARENA_FC_GAMEPLAY_REPORT {_path}");
    }
}
