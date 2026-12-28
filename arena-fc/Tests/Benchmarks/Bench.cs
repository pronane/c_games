// Arena FC benchmarks: performance and gameplay, for comparing a change with its base.
//
//   dotnet run -c Release --project Tests/Benchmarks -- perf     --out perf.json     [--reps 7]
//   dotnet run -c Release --project Tests/Benchmarks -- gameplay --out gameplay.json [--matches 64]
//
// perf      CPU time of the match simulation (11v11, 3 seeds x 3,600 ticks) and of motion
//           matching (MotionDriver.UpdatePlayer for all 22 players every tick), fastest of
//           --reps runs after --warmup warm-up runs (3).  CPU time, not wall time, so other load on the
//           machine matters less; CI still runs base and head alternately on one runner.
// gameplay  --matches full AI-vs-AI matches at FC 25's clock (#348: --time-speed, default 7.5 =
//           6-minute halves, 12 real minutes a match; judged as per-match totals against FC 25
//           ranges in Tools/benchmark_targets.json).  The simulation is deterministic, so these
//           numbers only change when the game changes: goals, shots, xG, passes, tackles, fouls,
//           possession, restarts, and motion-matching quality (clips used, transitions,
//           contact timing) per match.  Also the ball-physics checks (#401: ramp roll,
//           stopping, spin matching speed, skid-to-roll) and the dribble touch cycle (#349).
//
//           --profile real runs the real-football pace instead (real-time clock, TimeSpeed 1),
//           judged against the real-football ranges in the gameplay_real section.
//
// carrier   #747 scripted human-carrier scenarios (a forward dribble at the AI defence, jog and
//           sprint; a loose ball in midfield): pressure, swarming and with-ball speed.  --seeds 32.
//           Information only, not gated.
//
// Tools/compare_benchmarks.py compares two runs against Tools/benchmark_targets.json.
using System.Diagnostics;
using System.Text.Json;
using ArenaFC.Core;
using ArenaFC.GodotGame;

static string Arg(string[] a, string name, string def)
{
    int i = Array.IndexOf(a, name);
    return i >= 0 && i + 1 < a.Length ? a[i + 1] : def;
}

static string RepoFile(string rel)
{
    // run from anywhere inside arena-fc
    var dir = AppContext.BaseDirectory;
    for (int up = 0; up < 8 && dir != null; up++, dir = Path.GetDirectoryName(dir))
        if (File.Exists(Path.Combine(dir, rel))) return Path.Combine(dir, rel);
    var cwd = Directory.GetCurrentDirectory();
    for (int up = 0; up < 8 && cwd != null; up++, cwd = Path.GetDirectoryName(cwd))
        if (File.Exists(Path.Combine(cwd, rel))) return Path.Combine(cwd, rel);
    throw new FileNotFoundException(rel);
}

// #401: a ball rolling on dry grass, using the authoritative integration.  Found by
// reflection so this file still builds against a base without the roll state (CI builds
// the same benchmark code for base and head); a base without it reports no ball_physics.
static Dictionary<string, double>? BallPhysicsChecks()
{
    var bt = typeof(MatchEngine).Assembly.GetType("ArenaFC.Core.Football.BallTrajectory");
    var step = bt?.GetMethods().FirstOrDefault(m => m.Name == "Step" && m.GetParameters().Length == 9
                                                    && m.GetParameters()[3].ParameterType.IsByRef);
    if (step == null) return null;
    const float dt = 1f / 60f, R = ArenaFC.Core.Mx.BallRadius;
    var V = System.Numerics.Vector3.Zero;
    System.Numerics.Vector3 RollingSpin(System.Numerics.Vector3 v) => new(v.Z / R, 0f, -v.X / R);
    float Slip(System.Numerics.Vector3 v, System.Numerics.Vector3 w) => MathF.Sqrt((v.X + R * w.Z) * (v.X + R * w.Z) + (v.Z - R * w.X) * (v.Z - R * w.X));
    void Step(ref System.Numerics.Vector3 pos, ref System.Numerics.Vector3 vel, ref System.Numerics.Vector3 roll)
    {
        object?[] a = { pos, vel, V, roll, dt, false, 0f, 0f, null };
        step.Invoke(null, a);
        pos = (System.Numerics.Vector3)a[0]!; vel = (System.Numerics.Vector3)a[1]!; roll = (System.Numerics.Vector3)a[3]!;
    }
    var r = new Dictionary<string, double>();
    (double dist, double time, double lastSpeedBeforeStop, double spinErr) Roll(float v0)
    {
        var pos = new System.Numerics.Vector3(0, R, 0);
        var vel = new System.Numerics.Vector3(v0, 0, 0);
        var roll = RollingSpin(vel);
        double t = 0, last = v0, err = 0;
        while (vel.X > 0f && t < 60)
        {
            last = vel.X;
            Step(ref pos, ref vel, ref roll);
            t += dt;
            if (vel.X > .5f) err = Math.Max(err, Math.Abs(-roll.Z * R / vel.X - 1.0));
        }
        return (pos.X, t, last, err);
    }
    // FIFA Quality ball-roll test: released from a 1 m ramp a ball leaves it at ~3.43 m/s.
    r["ramp_roll_m"] = Math.Round(Roll(3.43f).dist, 2);
    foreach (var v in new[] { 5f, 10f, 20f })
    {
        var x = Roll(v);
        r[$"stop_m_from_{v:0}"] = Math.Round(x.dist, 2);
        r[$"stop_s_from_{v:0}"] = Math.Round(x.time, 2);
        r["max_spin_error"] = Math.Max(r.GetValueOrDefault("max_spin_error"), Math.Round(x.spinErr, 4));
        r["max_speed_before_stop"] = Math.Max(r.GetValueOrDefault("max_speed_before_stop"), Math.Round(x.lastSpeedBeforeStop, 4));
    }
    // Skid-to-roll: a ball put down at 10 m/s with no spin slides, then rolls at
    // v / (1 + I/mr^2) = 0.6 v for a shell ball.
    {
        var pos = new System.Numerics.Vector3(0, R, 0);
        var vel = new System.Numerics.Vector3(10f, 0, 0);
        var roll = System.Numerics.Vector3.Zero;
        double t = 0;
        while (t < 5 && Slip(vel, roll) > .05f) { Step(ref pos, ref vel, ref roll); t += dt; }
        r["skid_s"] = Math.Round(t, 3);
        r["skid_end_speed_ratio"] = Math.Round(vel.X / 10.0, 3);
    }
    return r;
}

// Telemetry fields that only exist from #349 on (reflection, as above).
static object? Field(object o, string name) => o.GetType().GetField(name)?.GetValue(o);

static MotionDriver? LoadMotion(int players)
{
    try
    {
        var d = new MotionDriver();
        d.EnsureCapacity(players);
        if (!d.LoadManifest(File.ReadAllText(RepoFile("Data/clips/clip_manifest.json")))) return null;
        string features = RepoFile("Data/clips/motion_features.json");
        string man = "";
        try { man = File.ReadAllText(RepoFile("Data/soccer_player_manifest.json")); } catch (FileNotFoundException) { }
        d.LoadFeatures(File.ReadAllText(features), man);
        return d;
    }
    catch (Exception ex) { Console.Error.WriteLine($"motion matching unavailable: {ex.Message}"); return null; }
}

static void DriveMotion(MotionDriver d, MatchEngine e)
{
    var s = e.State;
    for (int i = 0; i < s.Players.Length; i++)
    {
        e.LastActionContracts.TryGetValue(i, out var contract);
        d.UpdatePlayer(i, s.Players[i], s.Ball, s.Ball.Owner == i, e.CurrentTick, contract);
    }
}

static double Median(List<double> v) { var a = v.OrderBy(x => x).ToList(); return a.Count == 0 ? 0 : a[a.Count / 2]; }

var argv = args;
string mode = argv.Length > 0 ? argv[0] : "perf";
string outPath = Arg(argv, "--out", mode + ".json");
var proc = Process.GetCurrentProcess();
// CPU time of this thread, to the nanosecond where the system has it.  The process total moves in
// steps, counts the garbage collector's and the compiler's own threads, and is slow to read.
double Cpu()
{
    if (OperatingSystem.IsLinux() && Native.ClockGetTime(Native.ThreadCpu, out var ts) == 0) return ts.Seconds + ts.Nanoseconds * 1e-9;
    proc.Refresh(); return proc.TotalProcessorTime.TotalSeconds;
}
var result = new Dictionary<string, object>();

if (mode == "perf")
{
    int reps = int.Parse(Arg(argv, "--reps", "7"));
    var simUs = new List<double>();
    var motionUs = new List<double>();
    int warm = int.Parse(Arg(argv, "--warmup", "3"));       // the first runs are still being compiled: 520, 430, 370 us and then level
    for (int rep = 0; rep < warm + reps; rep++)
    {
        long ticks = 0;
        double c0 = Cpu();
        foreach (int seed in new[] { 91000, 91001, 91002 })
        {
            var e = new MatchEngine(new MatchOptions { TeamSize = 11, Seed = seed, TimeSpeed = 15f });
            for (int t = 0; t < 3600; t++) { e.State.Controlled = -1; e.Step(MatchEngine.Dt, PlayerCommand.None); ticks++; }
        }
        double sim = (Cpu() - c0) / ticks * 1e6;

        // Motion matching: replay one simulated stretch, timing only the per-player updates.
        var m = new MatchEngine(new MatchOptions { TeamSize = 11, Seed = 91003, TimeSpeed = 15f });
        var driver = LoadMotion(m.State.Players.Length);
        double motionCpu = 0; long updates = 0;
        if (driver != null)
            for (int t = 0; t < 900; t++)
            {
                m.State.Controlled = -1;
                m.Step(MatchEngine.Dt, PlayerCommand.None);
                double c1 = Cpu();
                DriveMotion(driver, m);
                motionCpu += Cpu() - c1;
                updates++;
            }
        if (rep < warm) continue;   // warm-up (JIT, tiering)
        simUs.Add(sim);
        if (updates > 0) motionUs.Add(motionCpu / updates * 1e6);
    }
    // The fastest run: the same code can only be held up, never helped, by what else the machine is doing.
    result["sim_us_per_tick"] = Math.Round(simUs.Min(), 3);
    result["sim_us_per_tick_runs"] = simUs.Select(x => Math.Round(x, 3)).ToArray();
    result["motion_us_per_frame_22_players"] = Math.Round(motionUs.DefaultIfEmpty(0).Min(), 2);
    result["motion_us_per_frame_runs"] = motionUs.Select(x => Math.Round(x, 2)).ToArray();
    result["machine"] = $"{Environment.ProcessorCount} cpus, {System.Runtime.InteropServices.RuntimeInformation.OSDescription}";
}
else if (mode == "gameplay")
{
    int matches = int.Parse(Arg(argv, "--matches", "64"));
    // Pace profiles side by side: fc25 (default, 6-minute halves) and real (real-time clock,
    // real-football movement), each judged against its own yardstick in benchmark_targets.json.
    string profile = Arg(argv, "--profile", "fc25");
    var pace = profile switch { "fc25" => PaceProfile.Fc25, "real" => PaceProfile.RealFootball,
        _ => throw new ArgumentException("--profile must be fc25 or real") };
    float timeSpeed = float.Parse(Arg(argv, "--time-speed", pace == PaceProfile.Fc25 ? "7.5" : "1"),
        System.Globalization.CultureInfo.InvariantCulture);
    var per = new List<Dictionary<string, double>>();
    if (BallPhysicsChecks() is { } bp) result["ball_physics"] = bp;
    var sprintCarry = new List<float>();
    foreach (int seed in Enumerable.Range(4100, matches))
    {
        var e = new MatchEngine(new MatchOptions { TeamSize = 11, Seed = seed, HalfMinutes = 45, TimeSpeed = timeSpeed, Pace = pace });
        e.GetType().GetField("RecordDribbleSamples")?.SetValue(e, seed == 4100);
        var s = e.State;
        // Motion matching is driven for the first game minute of the first match only: it
        // costs ~5 ms per frame for 22 players, and the simulation numbers don't depend on it.
        var driver = seed == 4100 ? LoadMotion(s.Players.Length) : null;
        var kinds = new Dictionary<EventKind, int>();
        MatchEvent? seen = null;
        int ticks = 0, restarts = 0; Phase prev = s.Phase;
        // #745 shape and possession flow (information only, not gated yet): sampled every 15 ticks in open play
        double nearBall = 0, press = 0, lenSum = 0, widSum = 0; int shapeN = 0, pressN = 0;
        int lastTeam = -1, spellStart = 0; var spells = new List<float>(); int changes = 0, quickRegains = 0;
        int lostAtTick = -1, lostBy = -1;
        int lastTackleTick = -100000; bool passInFlight = false; int prevOwner = -1;
        var cause = new Dictionary<string, int>(); var quickCause = new Dictionary<string, int>();
        while (s.Phase != Phase.FullTime && ticks < 60 * 60 * 130)
        {
            s.Controlled = -1;
            e.Step(MatchEngine.Dt, PlayerCommand.None);
            ticks++;
            // count every new event (the engine keeps only the last 250)
            for (int k = e.Events.Count - 1; k >= 0 && !ReferenceEquals(e.Events[k], seen); k--)
            {
                kinds[e.Events[k].Kind] = kinds.GetValueOrDefault(e.Events[k].Kind) + 1;
                if (e.Events[k].Kind == EventKind.Tackle) lastTackleTick = ticks;
            }
            if (e.Events.Count > 0) seen = e.Events[^1];
            bool wasSet = prev is Phase.FreeKick or Phase.ThrowIn or Phase.Corner or Phase.GoalKick or Phase.Penalty;
            if (wasSet && s.Phase == Phase.Play) restarts++;
            prev = s.Phase;
            if (driver != null && ticks % 2 == 0 && ticks < 3600) DriveMotion(driver, e);   // the game draws at 30-60 fps
            if (s.Phase == Phase.Play)
            {
                int own = s.Ball.Owner;
                int team = own >= 0 ? s.Players[own].Team : -1;
                if (own < 0 && prevOwner >= 0) passInFlight = s.Ball.PassReceiver >= 0;
                prevOwner = own;
                if (team >= 0 && team != lastTeam)
                {
                    if (lastTeam >= 0)
                    {
                        string why = ticks - lastTackleTick < 40 ? "tackle" : passInFlight ? "interception" : "loose_ball";
                        cause[why] = cause.GetValueOrDefault(why) + 1;
                        if (lostBy == team && ticks - lostAtTick < (int)(3f / MatchEngine.Dt)) quickCause[why] = quickCause.GetValueOrDefault(why) + 1;
                        changes++;
                        spells.Add((ticks - spellStart) * MatchEngine.Dt);
                        if (lostBy == team && ticks - lostAtTick < (int)(3f / MatchEngine.Dt)) quickRegains++;
                        lostBy = lastTeam; lostAtTick = ticks;
                    }
                    lastTeam = team; spellStart = ticks;
                }
                if (ticks % 15 == 0)
                {
                    var bpos = s.Ball.Pos; int nb = 0;
                    for (int t = 0; t < 2; t++)
                    {
                        float minX = 1e9f, maxX = -1e9f, minZ = 1e9f, maxZ = -1e9f;
                        foreach (var p in s.Players)
                        {
                            if (p.Team != t || p.Role == Role.Goalkeeper) continue;
                            minX = Math.Min(minX, p.Pos.X); maxX = Math.Max(maxX, p.Pos.X);
                            minZ = Math.Min(minZ, p.Pos.Z); maxZ = Math.Max(maxZ, p.Pos.Z);
                            float dx = p.Pos.X - bpos.X, dz = p.Pos.Z - bpos.Z;
                            if (dx * dx + dz * dz < 100f) nb++;
                        }
                        lenSum += maxX - minX; widSum += maxZ - minZ;
                    }
                    nearBall += nb; shapeN++;
                    if (own >= 0)
                    {
                        var c = s.Players[own]; int pr = 0;
                        foreach (var p in s.Players)
                            if (p.Team != c.Team && (p.Pos - c.Pos).LengthSquared() < 25f) pr++;
                        press += pr; pressN++;
                    }
                }
            }
        }
        float poss = s.PossessionTime[0] + s.PossessionTime[1];
        var mm = driver?.Metrics;
        per.Add(new Dictionary<string, double>
        {
            ["goals"] = s.Score[0] + s.Score[1],
            ["shots"] = s.Shots[0] + s.Shots[1],
            ["shots_on_target"] = s.ShotsOnTarget[0] + s.ShotsOnTarget[1],
            ["xg"] = s.Xg[0] + s.Xg[1],
            ["passes"] = s.Passes[0] + s.Passes[1],
            ["tackles"] = kinds.GetValueOrDefault(EventKind.Tackle),
            ["fouls"] = s.Fouls[0] + s.Fouls[1],
            // #924: challenges made and how each was judged (the tackle count alone can't tell too few
            // challenges from challenges that miss)
            ["challenges"] = e.DuelCounts[0],
            ["challenges_won"] = e.DuelCounts[1] + e.DuelCounts[2],
            ["challenges_fouled"] = e.DuelCounts[3],
            ["challenges_missed"] = e.DuelCounts[4] + e.DuelCounts[5], ["challenges_whiffed"] = e.DuelCounts[5],
            ["cards"] = s.YellowCards[0] + s.YellowCards[1] + s.RedCards[0] + s.RedCards[1],
            ["corners"] = s.Corners[0] + s.Corners[1],
            ["offsides"] = kinds.GetValueOrDefault(EventKind.Offside),
            ["out_of_play"] = kinds.GetValueOrDefault(EventKind.Out),
            ["restarts"] = restarts,
            ["possession_home_pct"] = poss > 0 ? 100.0 * s.PossessionTime[0] / poss : 50,
            ["finished"] = s.Phase == Phase.FullTime ? 1 : 0,
            ["dribble_touches"] = Field(e, "DribbleTouches") is int dt0 ? dt0 : 0,
            ["heavy_touch_losses"] = Field(e, "HeavyTouchLosses") is int hl ? hl : 0,
            ["shape_players_within_10m_of_ball"] = shapeN > 0 ? nearBall / shapeN : 0,
            ["shape_opponents_within_5m_of_carrier"] = pressN > 0 ? press / pressN : 0,
            ["shape_team_length_m"] = shapeN > 0 ? lenSum / (2 * shapeN) : 0,
            ["shape_team_width_m"] = shapeN > 0 ? widSum / (2 * shapeN) : 0,
            ["flow_possession_changes_per_10min"] = s.Clock > 0 ? changes / (s.Clock / 600.0) : 0,
            ["flow_median_spell_s"] = spells.Count > 0 ? spells.OrderBy(x => x).ElementAt(spells.Count / 2) : 0,
            ["flow_spells_under_3s_pct"] = spells.Count > 0 ? 100.0 * spells.Count(x => x < 3f) / spells.Count : 0,
            ["flow_regained_within_3s_pct"] = changes > 0 ? 100.0 * quickRegains / changes : 0,
            ["flow_change_by_tackle_pct"] = changes > 0 ? 100.0 * cause.GetValueOrDefault("tackle") / changes : 0,
            ["flow_change_by_interception_pct"] = changes > 0 ? 100.0 * cause.GetValueOrDefault("interception") / changes : 0,
            ["flow_change_by_loose_ball_pct"] = changes > 0 ? 100.0 * cause.GetValueOrDefault("loose_ball") / changes : 0,
            ["flow_quick_regain_by_tackle"] = quickCause.GetValueOrDefault("tackle"),
            ["flow_quick_regain_by_interception"] = quickCause.GetValueOrDefault("interception"),
            ["flow_quick_regain_by_loose_ball"] = quickCause.GetValueOrDefault("loose_ball"),
        });
        if (Field(e, "SprintCarryDistances") is List<float> sc) sprintCarry.AddRange(sc);
        if (mm != null)
            result["motion_first_minute"] = new Dictionary<string, double>
            {
                ["transitions"] = mm.TransitionEvents,
                ["contact_events"] = mm.ContactEvents,
                ["contact_frame_error"] = Math.Round(mm.AvgContactFrameError, 4),
                ["avg_transition_discontinuity"] = Math.Round(mm.AvgTransitionDiscontinuity, 4),
            };
    }
    var keys = per[0].Keys.ToList();
    sprintCarry.Sort();
    float Pct(double q) => sprintCarry.Count == 0 ? 0f : sprintCarry[(int)Math.Min(sprintCarry.Count - 1, q * sprintCarry.Count)];
    if (sprintCarry.Count > 0) result["dribble"] = new Dictionary<string, double>
    {
        // ball-to-carrier distance (m) while carrying above 5.5 m/s (first match)
        ["fast_carry_dist_p5"] = Math.Round(Pct(.05), 3),
        ["fast_carry_dist_p50"] = Math.Round(Pct(.5), 3),
        ["fast_carry_dist_p95"] = Math.Round(Pct(.95), 3),
        ["fast_carry_dist_spread"] = Math.Round(Pct(.95) - Pct(.05), 3),
        ["samples"] = sprintCarry.Count,
    };
    result["matches"] = matches;
    result["time_speed"] = timeSpeed;
    result["profile"] = profile;
    result["per_match_mean"] = keys.ToDictionary(k => k, k => Math.Round(per.Average(m => m[k]), 3));
    result["per_match_min"] = keys.ToDictionary(k => k, k => Math.Round(per.Min(m => m[k]), 3));
    result["per_match_max"] = keys.ToDictionary(k => k, k => Math.Round(per.Max(m => m[k]), 3));
}
else if (mode == "carrier")
{
    // #747: scripted human-carrier scenarios, measured against the AI defence.  Information only.
    //  forward_dribble  a human midfielder carries the ball straight at the opposition from 10 m inside
    //                   his own half (jog, then sprint), until he loses it, it goes out or 10 s pass.
    //  loose_ball       a free ball rolls slowly in midfield; who goes for it, and how many arrive.
    int seeds = int.Parse(Arg(argv, "--seeds", "32"));
    var res = new Dictionary<string, object>();
    foreach (bool sprint in new[] { false, true })
    {
        var opp5 = new List<double>(); var opp10 = new List<double>(); var conv = new List<double>();
        var mates10 = new List<double>(); var speed = new List<double>(); var carried = new List<double>();
        var held = new List<double>(); int lost = 0;
        foreach (int seed in Enumerable.Range(7400, seeds))
        {
            var e = new MatchEngine(new MatchOptions { TeamSize = 11, Seed = seed, HalfMinutes = 45, TimeSpeed = 7.5f, Pace = PaceProfile.Fc25 });
            var s = e.State; s.Phase = Phase.Play;
            int sg = e.SideSign(0);
            var me = s.Players.Where(q => q.Team == 0 && q.Role == Role.Midfielder).OrderBy(q => MathF.Abs(q.Pos.Z)).First();
            me.Pos = new System.Numerics.Vector3(-sg * 10f, 0, 0); me.Facing = new System.Numerics.Vector3(sg, 0, 0);
            s.Controlled = me.Index; s.ControlLock = 99f; s.Ball.Owner = me.Index; s.Ball.HasPending = false;
            s.Ball.Pos = me.Pos + me.Facing * .5f + new System.Numerics.Vector3(0, Mx.BallRadius, 0);
            var start = me.Pos; int t = 0, maxT = (int)(10f / MatchEngine.Dt);
            for (; t < maxT; t++)
            {
                s.Controlled = me.Index; s.ControlLock = 99f;
                e.Step(MatchEngine.Dt, new PlayerCommand { Move = new System.Numerics.Vector2(sg, 0), Sprint = sprint });
                if (s.Phase != Phase.Play || s.Ball.Owner != me.Index) break;
                if (t % 6 != 0 || t < 60) continue;      // skip the first second (getting going)
                int o5 = 0, o10 = 0, cv = 0, m10 = 0;
                foreach (var q in s.Players)
                {
                    if (q.Index == me.Index || q.IsKeeper) continue;
                    var d = q.Pos - me.Pos; d.Y = 0; float dist = d.Length();
                    if (q.Team == 0) { if (dist < 10f) m10++; continue; }
                    if (dist < 5f) o5++;
                    if (dist < 10f) o10++;
                    if (dist > .5f && dist < 25f && -System.Numerics.Vector3.Dot(q.Vel, d / dist) > 2f) cv++;
                }
                opp5.Add(o5); opp10.Add(o10); conv.Add(cv); mates10.Add(m10);
                speed.Add(new System.Numerics.Vector2(me.Vel.X, me.Vel.Z).Length());
            }
            var moved = me.Pos - start; moved.Y = 0;
            carried.Add(moved.Length()); held.Add(t * MatchEngine.Dt);
            if (t < maxT && s.Phase == Phase.Play && s.Ball.Owner != me.Index) lost++;
        }
        var sp = speed.OrderBy(x => x).ToList();
        res[sprint ? "forward_dribble_sprint" : "forward_dribble_jog"] = new Dictionary<string, double>
        {
            ["opponents_within_5m"] = Math.Round(opp5.DefaultIfEmpty().Average(), 3),
            ["opponents_within_10m"] = Math.Round(opp10.DefaultIfEmpty().Average(), 3),
            ["opponents_converging_25m"] = Math.Round(conv.DefaultIfEmpty().Average(), 3),
            ["opponents_converging_max"] = conv.DefaultIfEmpty().Max(),
            ["teammates_within_10m"] = Math.Round(mates10.DefaultIfEmpty().Average(), 3),
            ["carrier_speed_mps_p50"] = sp.Count > 0 ? Math.Round(sp[sp.Count / 2], 2) : 0,
            ["carrier_speed_mps_p90"] = sp.Count > 0 ? Math.Round(sp[(int)(sp.Count * .9)], 2) : 0,
            ["carried_m_mean"] = Math.Round(carried.Average(), 2),
            ["held_s_mean"] = Math.Round(held.Average(), 2),
            ["lost_pct"] = Math.Round(100.0 * lost / seeds, 1),
        };
    }
    {
        static float dist2(System.Numerics.Vector3 a, System.Numerics.Vector3 b) { float dx = a.X - b.X, dz = a.Z - b.Z; return dx * dx + dz * dz; }
        var targeting = new List<double>(); var targetingMaxTeam = new List<double>();
        var goers = new List<double>(); var arrive = new List<double>(); var claim = new List<double>(); int unclaimed = 0;
        foreach (int seed in Enumerable.Range(7500, seeds))
        {
            var e = new MatchEngine(new MatchOptions { TeamSize = 11, Seed = seed, HalfMinutes = 45, TimeSpeed = 7.5f, Pace = PaceProfile.Fc25 });
            var s = e.State; s.Phase = Phase.Play; s.Controlled = -1;
            for (int k = 0; k < 120; k++) { s.Controlled = -1; e.Step(MatchEngine.Dt, PlayerCommand.None); }   // let shapes settle
            var rng = new Random(seed);
            s.Phase = Phase.Play; s.Ball.Owner = -1; s.Ball.HasPending = false; s.Ball.FreeTime = 1f; s.Ball.PassReceiver = -1;
            s.Ball.Pos = new System.Numerics.Vector3(rng.NextSingle() * 20f - 10f, Mx.BallRadius, rng.NextSingle() * 20f - 10f);
            s.Ball.Vel = new System.Numerics.Vector3(rng.NextSingle() * 4f - 2f, 0, rng.NextSingle() * 4f - 2f);
            var went = new HashSet<int>(); var aimed = new int[2]; var aimedMax = new int[2]; int t = 0;
            for (; t < 240; t++)
            {
                s.Controlled = -1; e.Step(MatchEngine.Dt, PlayerCommand.None);
                if (s.Ball.Owner >= 0 || s.Phase != Phase.Play) break;
                foreach (var q in s.Players)
                {
                    if (q.IsKeeper) continue;
                    var d = s.Ball.Pos - q.Pos; d.Y = 0; float dist = d.Length();
                    if (dist > .5f && dist < 30f && System.Numerics.Vector3.Dot(q.Vel, d / dist) > 2.5f) went.Add(q.Index);
                }
                if (t % 6 == 0)
                {
                    // targeting the ball: his movement target within 3 m of the ball (or of where it is rolling)
                    var a2 = new int[2];
                    foreach (var q in s.Players)
                        if (!q.IsKeeper && dist2(q.Target, s.Ball.Pos) < 9f && Mx.FlatDist(q.Pos, s.Ball.Pos) > 1f) a2[q.Team]++;
                    for (int k = 0; k < 2; k++) { aimed[k] += a2[k]; aimedMax[k] = Math.Max(aimedMax[k], a2[k]); }
                }
            }
            if (s.Ball.Owner < 0) unclaimed++;
            int samples = Math.Max(1, t / 6 + 1);
            targeting.Add((aimed[0] + aimed[1]) / (double)samples); targetingMaxTeam.Add(Math.Max(aimedMax[0], aimedMax[1]));
            goers.Add(went.Count); claim.Add(t * MatchEngine.Dt);
            arrive.Add(s.Players.Count(q => !q.IsKeeper && Mx.FlatDist(q.Pos, s.Ball.Pos) < 5f));
        }
        res["loose_ball"] = new Dictionary<string, double>
        {
            ["players_chasing"] = Math.Round(goers.Average(), 2),
            ["players_targeting_ball"] = Math.Round(targeting.Average(), 2),
            ["players_targeting_max_per_team"] = Math.Round(targetingMaxTeam.Average(), 2),
            ["players_chasing_max"] = goers.Max(),
            ["players_within_5m_at_claim"] = Math.Round(arrive.Average(), 2),
            ["claim_s_mean"] = Math.Round(claim.Average(), 2),
            ["unclaimed_after_4s_pct"] = Math.Round(100.0 * unclaimed / seeds, 1),
        };
    }
    {
        // AI carriers in open play (both teams, AI vs AI): how fast does the man on the ball move?
        var sp = new List<double>(); int fast = 0;
        foreach (int seed in Enumerable.Range(7600, Math.Max(4, seeds / 4)))
        {
            var e = new MatchEngine(new MatchOptions { TeamSize = 11, Seed = seed, HalfMinutes = 45, TimeSpeed = 7.5f, Pace = PaceProfile.Fc25 });
            var s = e.State;
            for (int t = 0; t < 7200; t++)
            {
                s.Controlled = -1; e.Step(MatchEngine.Dt, PlayerCommand.None);
                if (s.Phase != Phase.Play || s.Ball.Owner < 0 || t % 6 != 0) continue;
                var c = s.Players[s.Ball.Owner]; if (c.IsKeeper) continue;
                double v = new System.Numerics.Vector2(c.Vel.X, c.Vel.Z).Length(); sp.Add(v); if (v > 7f) fast++;
            }
        }
        sp.Sort();
        res["ai_carrier"] = new Dictionary<string, double>
        {
            ["speed_mps_mean"] = Math.Round(sp.Average(), 2),
            ["speed_mps_p50"] = Math.Round(sp[sp.Count / 2], 2),
            ["speed_mps_p90"] = Math.Round(sp[(int)(sp.Count * .9)], 2),
            ["above_7mps_pct"] = Math.Round(100.0 * fast / sp.Count, 1),
            ["samples"] = sp.Count,
        };
    }
    {
        // #746 duel scenario: 1 v 1, then 2 v 1 - the ping-pong check.  After the
        // secure first-touch window and the dispossessed-recovery rules the ball
        // must not change hands more than once per 3 s on average (the #746 done
        // when).  Everyone but the three duellists is parked wide and re-parked
        // if they come near the duel zone.
        var per3 = new List<double>(); var per3a = new List<double>(); var per3b = new List<double>();
        foreach (int seed in Enumerable.Range(7600, seeds))
        {
            var e = new MatchEngine(new MatchOptions { TeamSize = 11, Seed = seed, HalfMinutes = 45, TimeSpeed = 7.5f, Pace = PaceProfile.Fc25 });
            var s = e.State; s.Phase = Phase.Play;
            int sg = e.SideSign(0);
            var me = s.Players.Where(q => q.Team == 0 && q.Role == Role.Midfielder).OrderBy(q => MathF.Abs(q.Pos.Z)).First();
            me.Pos = new System.Numerics.Vector3(-sg * 10f, 0, 0); me.Facing = new System.Numerics.Vector3(sg, 0, 0);
            var opps = s.Players.Where(q => q.Team == 1 && !q.IsKeeper).OrderBy(q => (q.Pos - me.Pos).LengthSquared()).ToList();
            opps[0].Pos = me.Pos + new System.Numerics.Vector3(sg * 4f, 0, 1.2f);
            opps[1].Pos = new System.Numerics.Vector3(-sg * 50f, 0, -55f);
            foreach (var q in s.Players)
                if (q.Index != me.Index && q.Index != opps[0].Index && q.Index != opps[1].Index)
                    q.Pos = new System.Numerics.Vector3(q.Pos.X, 0, System.MathF.Sign(q.Pos.Z + .01f) * 64f);
            s.Controlled = me.Index; s.ControlLock = 99f; s.Ball.Owner = me.Index; s.Ball.HasPending = false;
            s.Ball.Pos = me.Pos + me.Facing * .5f + new System.Numerics.Vector3(0, Mx.BallRadius, 0);
            int lastTeam = s.Players[s.Ball.Owner].Team, changes = 0, changesA = 0;
            int half = (int)(5f / MatchEngine.Dt), total = 2 * half;
            for (int t = 0; t < total; t++)
            {
                if (t == half)
                {
                    opps[1].Pos = me.Pos + new System.Numerics.Vector3(sg * 3f, 0, -2.5f);
                    opps[1].Vel = new System.Numerics.Vector3();
                }
                s.Controlled = me.Index; s.ControlLock = 99f;
                e.Step(MatchEngine.Dt, new PlayerCommand { Move = new System.Numerics.Vector2(sg, 0), Shield = true });
                if (s.Phase != Phase.Play) s.Phase = Phase.Play;
                if (t % 30 == 0)
                    foreach (var q in s.Players)
                        if (q.Index != me.Index && q.Index != opps[0].Index && q.Index != opps[1].Index)
                        {
                            var dd = s.Ball.Pos - q.Pos; dd.Y = 0;
                            if (dd.Length() < 30f)
                                q.Pos = new System.Numerics.Vector3(q.Pos.X, 0, System.MathF.Sign(q.Pos.Z + .01f) * 64f);
                        }
                if (s.Ball.Owner >= 0 && s.Players[s.Ball.Owner].Team != lastTeam)
                {
                    changes++;
                    if (t < half) changesA++;
                    lastTeam = s.Players[s.Ball.Owner].Team;
                }
            }
            per3.Add(changes * 3.0 / (total * MatchEngine.Dt));
            per3a.Add(changesA * 3.0 / (half * MatchEngine.Dt));
            per3b.Add((changes - changesA) * 3.0 / (half * MatchEngine.Dt));
        }
        res["duel"] = new Dictionary<string, double>
        {
            ["possession_changes_per_3s"] = Math.Round(per3.Average(), 3),
            ["possession_changes_per_3s_1v1"] = Math.Round(per3a.Average(), 3),
            ["possession_changes_per_3s_2v1"] = Math.Round(per3b.Average(), 3),
            ["seeds"] = seeds,
        };
    }
    result["carrier"] = res;
    result["seeds"] = seeds;
}
else
{
    Console.Error.WriteLine("usage: Bench (perf|gameplay|carrier) --out FILE");
    return 2;
}
File.WriteAllText(outPath, JsonSerializer.Serialize(result, new JsonSerializerOptions { WriteIndented = true }));
Console.WriteLine(File.ReadAllText(outPath));
return 0;

static class Native
{
    public const int ThreadCpu = 3;     // CLOCK_THREAD_CPUTIME_ID
    public struct TimeSpec { public long Seconds, Nanoseconds; }
    [System.Runtime.InteropServices.DllImport("libc", EntryPoint = "clock_gettime")]
    public static extern int ClockGetTime(int clock, out TimeSpec ts);
}
