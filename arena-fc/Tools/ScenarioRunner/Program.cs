// Deterministic, headless scenario runner for Arena FC MatchCore (#924).
// Phase 1: manifest-driven fixed-step simulation, replay hash comparison and JSON evidence.
// Godot rendering and presentation parity are deliberately separate follow-on work.
using System.Numerics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using ArenaFC.Core;
using ArenaFC.Core.Net;

const string SchemaVersion = "1";
var options = new JsonSerializerOptions { IncludeFields = true, PropertyNamingPolicy = JsonNamingPolicy.CamelCase };
var manifestPath = args.Length > 0 ? args[0] : Path.Combine(AppContext.BaseDirectory, "scenarios.json");
var outputPath = args.Length > 1 ? args[1] : "scenario-results.json";
var sha = Environment.GetEnvironmentVariable("GITHUB_SHA") ?? Environment.GetEnvironmentVariable("ARENA_FC_SHA");
if (string.IsNullOrWhiteSpace(sha) || sha.Length != 40 || !sha.All(Uri.IsHexDigit))
{
    Console.Error.WriteLine("FAIL: set GITHUB_SHA (or ARENA_FC_SHA) to the exact 40-character candidate commit SHA.");
    return 2;
}
if (!File.Exists(manifestPath))
{
    Console.Error.WriteLine($"FAIL: scenario manifest not found: {manifestPath}");
    return 2;
}

try
{
    using var manifestDoc = JsonDocument.Parse(File.ReadAllText(manifestPath));
    var root = manifestDoc.RootElement;
    if (root.GetProperty("schemaVersion").GetString() != SchemaVersion)
        throw new InvalidDataException($"Unsupported scenario schema; expected {SchemaVersion}.");
    var fixtures = root.GetProperty("scenarios").EnumerateArray().ToArray();
    if (fixtures.Length == 0) throw new InvalidDataException("Scenario manifest contains no fixtures.");

    var results = new List<object>();
    var failed = false;
    foreach (var fixture in fixtures)
    {
        var name = fixture.GetProperty("name").GetString() ?? throw new InvalidDataException("Fixture name is required.");
        var only = Environment.GetEnvironmentVariable("SCENARIO_ONLY");   // local debugging: one fixture
        if (!string.IsNullOrEmpty(only) && !only.Split(',').Contains(name)) continue;
        var seed = fixture.GetProperty("seed").GetInt32();
        var teamSize = fixture.GetProperty("teamSize").GetInt32();
        var duration = fixture.GetProperty("durationSeconds").GetSingle();
        var timeSpeed = fixture.TryGetProperty("timeSpeed", out var speed) ? speed.GetSingle() : 15f;
        var expectedPlayers = fixture.GetProperty("expectedPlayers").GetInt32();
        if (duration <= 0 || duration > 3600 || !float.IsFinite(duration) || !float.IsFinite(timeSpeed) || timeSpeed <= 0)
            throw new InvalidDataException($"{name}: invalid duration/timeSpeed.");
        if (teamSize is not (5 or 7 or 11) || expectedPlayers != teamSize * 2)
            throw new InvalidDataException($"{name}: teamSize/expectedPlayers mismatch.");

        var actions = fixture.TryGetProperty("actions", out var actionArray) ? actionArray : default;
        var requiredEvents = fixture.TryGetProperty("requiredEventKinds", out var requiredArray)
            ? requiredArray.EnumerateArray().Select(x => x.GetString() ?? "").ToArray() : Array.Empty<string>();
        var requiredAnyEvents = fixture.TryGetProperty("requiredAnyEventKinds", out var anyArray)
            ? anyArray.EnumerateArray().Select(x => x.GetString() ?? "").ToArray() : Array.Empty<string>();
        var requiredEventSequence = fixture.TryGetProperty("requiredEventSequence", out var sequenceArray)
            ? sequenceArray.EnumerateArray().Select(x => x.GetString() ?? "").ToArray() : Array.Empty<string>();
        var minimumAcquisitions = fixture.TryGetProperty("minimumPossessionAcquisitions", out var minAcq) ? minAcq.GetInt32() : 0;
        var minimumOwnerChanges = fixture.TryGetProperty("minimumOwnerChanges", out var minChanges) ? minChanges.GetInt32() : 0;
        var minimumTeamChanges = fixture.TryGetProperty("minimumTeamPossessionChanges", out var minTeam) ? minTeam.GetInt32() : 0;
        var minimumPasses = fixture.TryGetProperty("minimumPasses", out var minPasses) ? minPasses.GetInt32() : 0;
        var minimumShots = fixture.TryGetProperty("minimumShots", out var minShots) ? minShots.GetInt32() : 0;
        var minimumTackles = fixture.TryGetProperty("minimumTackles", out var minTackles) ? minTackles.GetInt32() : 0;
        var minimumGoals = fixture.TryGetProperty("minimumGoals", out var minGoals) ? minGoals.GetInt32() : 0;
        var minimumSuccessfulReceives = fixture.TryGetProperty("minimumSuccessfulReceives", out var minReceives) ? minReceives.GetInt32() : 0;
        var minimumReceiveQuality = fixture.TryGetProperty("minimumReceiveQuality", out var minReceiveQualityValue) ? minReceiveQualityValue.GetSingle() : 0f;
        var minimumRoleChanges = fixture.TryGetProperty("minimumTacticalRoleChanges", out var minRoles) ? minRoles.GetInt32() : 0;
        var minimumPressAssignments = fixture.TryGetProperty("minimumPressAssignments", out var minPress) ? minPress.GetInt32() : 0;
        var minimumCoverAssignments = fixture.TryGetProperty("minimumCoverAssignments", out var minCover) ? minCover.GetInt32() : 0;
        var minimumSupportRunPlayers = fixture.TryGetProperty("minimumSupportRunPlayers", out var minSupport) ? minSupport.GetInt32() : 0;
        var minimumPressingPlayers = fixture.TryGetProperty("minimumPressingPlayers", out var minPressing) ? minPressing.GetInt32() : 0;
        if (new[] { minimumAcquisitions, minimumOwnerChanges, minimumPasses, minimumShots, minimumTackles, minimumGoals, minimumSuccessfulReceives, minimumRoleChanges, minimumPressAssignments, minimumCoverAssignments, minimumSupportRunPlayers, minimumPressingPlayers }.Any(x => x < 0))
            throw new InvalidDataException($"{name}: outcome thresholds cannot be negative.");
        if (!float.IsFinite(minimumReceiveQuality) || minimumReceiveQuality < 0f || minimumReceiveQuality > 1f)
            throw new InvalidDataException($"{name}: minimumReceiveQuality must be finite and in [0,1].");
        ValidateActions(name, actions, (int)Math.Ceiling(duration / MatchEngine.Dt), expectedPlayers);
        foreach (var kind in requiredEvents.Concat(requiredAnyEvents).Concat(requiredEventSequence.SelectMany(x => x.Split('|', StringSplitOptions.RemoveEmptyEntries))))
            if (!Enum.TryParse<EventKind>(kind, ignoreCase: false, out _)) throw new InvalidDataException($"{name}: unknown EventKind '{kind}'.");
        var first = Run(name, seed, teamSize, duration, timeSpeed, expectedPlayers, fixture, actions, requiredEvents);
        var second = Run(name, seed, teamSize, duration, timeSpeed, expectedPlayers, fixture, actions, requiredEvents);
        var stateEqual = first.Snapshot == second.Snapshot;
        var eventEqual = first.EventKinds.SequenceEqual(second.EventKinds);
        var inputEqual = first.Inputs.SequenceEqual(second.Inputs);
        var telemetryEqual = JsonSerializer.Serialize(first.Telemetry) == JsonSerializer.Serialize(second.Telemetry);
        var authoritativeTicksEqual = JsonSerializer.Serialize(first.AuthoritativeTicks) == JsonSerializer.Serialize(second.AuthoritativeTicks);
        var replayEqual = first.ReplayEqual && second.ReplayEqual;
        var checkpointEqual = first.CheckpointEqual && second.CheckpointEqual;
        var presentationOptionsEqual = first.PresentationOptionsEqual && second.PresentationOptionsEqual;
        var offsideLawPassed = first.OffsideLawPassed && second.OffsideLawPassed;
        var deterministic = stateEqual && eventEqual && inputEqual && telemetryEqual && authoritativeTicksEqual && replayEqual && checkpointEqual && presentationOptionsEqual;
        var firstDifference = stateEqual ? -1 : FirstDifference(first.Snapshot, second.Snapshot);
        var firstDifferenceContext = stateEqual ? "" : DifferenceContext(first.Snapshot, second.Snapshot, firstDifference);
        var acquisitionAssertion = first.PossessionAcquisitions >= minimumAcquisitions && second.PossessionAcquisitions >= minimumAcquisitions;
        var ownerChangeAssertion = first.OwnerChanges >= minimumOwnerChanges && second.OwnerChanges >= minimumOwnerChanges;
        var teamChangeAssertion = first.TeamPossessionChanges >= minimumTeamChanges && second.TeamPossessionChanges >= minimumTeamChanges;
        var passAssertion = first.Passes >= minimumPasses && second.Passes >= minimumPasses;
        var shotAssertion = first.Shots >= minimumShots && second.Shots >= minimumShots;
        var tackleAssertion = first.Tackles >= minimumTackles && second.Tackles >= minimumTackles;
        var goalAssertion = first.Goals >= minimumGoals && second.Goals >= minimumGoals;
        var receiveAssertion = first.SuccessfulReceives >= minimumSuccessfulReceives && second.SuccessfulReceives >= minimumSuccessfulReceives;
        var receiveQualityAssertion = minimumSuccessfulReceives == 0 || (first.ReceiveQualityMin >= minimumReceiveQuality && second.ReceiveQualityMin >= minimumReceiveQuality);
        var roleAssertion = first.TacticalRoleChanges >= minimumRoleChanges && second.TacticalRoleChanges >= minimumRoleChanges;
        var pressAssertion = first.TacticalPressAssignments >= minimumPressAssignments && second.TacticalPressAssignments >= minimumPressAssignments;
        var coverAssertion = first.TacticalCoverAssignments >= minimumCoverAssignments && second.TacticalCoverAssignments >= minimumCoverAssignments;
        var supportRunAssertion = first.SupportRunPlayers >= minimumSupportRunPlayers && second.SupportRunPlayers >= minimumSupportRunPlayers;
        var pressingPlayerAssertion = first.PressingPlayers >= minimumPressingPlayers && second.PressingPlayers >= minimumPressingPlayers;
        var anyEventAssertion = requiredAnyEvents.Length == 0 || requiredAnyEvents.Any(k => first.EventKinds.Contains(k));
        var orderedEventAssertion = requiredEventSequence.Length == 0
            || (ContainsOrderedEventSequence(first.EventKinds, requiredEventSequence) && ContainsOrderedEventSequence(second.EventKinds, requiredEventSequence));
        var passed = first.Passed && second.Passed && deterministic && acquisitionAssertion && ownerChangeAssertion && teamChangeAssertion && passAssertion && shotAssertion && tackleAssertion && goalAssertion && receiveAssertion && receiveQualityAssertion && roleAssertion && pressAssertion && coverAssertion && supportRunAssertion && pressingPlayerAssertion && anyEventAssertion && orderedEventAssertion && offsideLawPassed;
        failed |= !passed;
        results.Add(new
        {
            name, seed, teamSize, durationSeconds = duration, timeSpeed, minimumPossessionAcquisitions = minimumAcquisitions, minimumOwnerChanges,
            minimumPasses, minimumShots, minimumTackles, minimumGoals, minimumSuccessfulReceives, minimumReceiveQuality, minimumTacticalRoleChanges = minimumRoleChanges,
            minimumPressAssignments, minimumCoverAssignments, minimumSupportRunPlayers, minimumPressingPlayers, requiredAnyEventKinds = requiredAnyEvents, requiredEventSequence,
            passed, deterministic, firstDifference, firstDifferenceContext,
            firstRun = new { first.Hash, first.Ticks, first.PlayerCount, first.Finite, first.PossessionAcquisitions, first.OwnerChanges, first.Passes, first.Shots, first.Tackles, first.Goals, first.SuccessfulReceives, first.ReceiveQualityMin, first.TacticalRoleChanges, first.TacticalPressAssignments, first.TacticalCoverAssignments, first.SupportRunPlayers, first.PressingPlayers, first.EventKinds, InputSamples = first.Inputs.Count, TelemetrySamples = first.Telemetry.Count, AuthoritativeTickCount = first.AuthoritativeTicks.Count, first.ReplayHash, first.ReplayEqual, first.CheckpointEqual, first.PresentationOptionsEqual, first.OffsideLawPassed },
            repeatRun = new { second.Hash, second.Ticks, second.PlayerCount, second.Finite, second.PossessionAcquisitions, second.OwnerChanges, second.Passes, second.Shots, second.Tackles, second.Goals, second.SuccessfulReceives, second.ReceiveQualityMin, second.TacticalRoleChanges, second.TacticalPressAssignments, second.TacticalCoverAssignments, second.SupportRunPlayers, second.PressingPlayers, second.EventKinds, InputSamples = second.Inputs.Count, TelemetrySamples = second.Telemetry.Count, AuthoritativeTickCount = second.AuthoritativeTicks.Count, second.ReplayHash, second.ReplayEqual, second.CheckpointEqual, second.PresentationOptionsEqual, second.OffsideLawPassed },
            assertions = new[]
            {
                new { name = "expected-player-count", passed = first.PlayerCount == expectedPlayers },
                new { name = "finite-authoritative-state", passed = first.Finite },
                new { name = "repeat-state-hash", passed = deterministic },
                new { name = "repeat-event-sequence", passed = eventEqual },
                new { name = "repeat-input-log", passed = inputEqual },
                new { name = "repeat-telemetry", passed = telemetryEqual },
                new { name = "repeat-authoritative-ticks", passed = authoritativeTicksEqual },
                new { name = "canonical-replay-playback", passed = replayEqual },
                new { name = "replay-checkpoint-resume-parity", passed = checkpointEqual },
                new { name = "presentation-options-authoritative-state-parity", passed = presentationOptionsEqual },
                new { name = "law-11-offside-position-and-ball-test", passed = offsideLawPassed },
                new { name = "required-event-kinds", passed = requiredEvents.All(k => first.EventKinds.Contains(k)) },
                new { name = "minimum-possession-acquisitions", passed = acquisitionAssertion },
                new { name = "minimum-team-possession-changes", passed = teamChangeAssertion },
                new { name = "minimum-possession-owner-changes", passed = ownerChangeAssertion },
                new { name = "minimum-passes", passed = passAssertion },
                new { name = "minimum-shots", passed = shotAssertion },
                new { name = "minimum-tackles", passed = tackleAssertion },
                new { name = "minimum-goals", passed = goalAssertion },
                new { name = "minimum-successful-receives", passed = receiveAssertion },
                new { name = "minimum-receive-quality", passed = receiveQualityAssertion },
                new { name = "minimum-tactical-role-changes", passed = roleAssertion },
                new { name = "minimum-press-assignments", passed = pressAssertion },
                new { name = "minimum-cover-assignments", passed = coverAssertion },
                new { name = "minimum-support-run-players", passed = supportRunAssertion },
                new { name = "minimum-pressing-players", passed = pressingPlayerAssertion },
                new { name = "required-any-event-kinds", passed = anyEventAssertion },
                new { name = "required-ordered-event-sequence", passed = orderedEventAssertion }
            }
        });
        if (!passed)
        {
            var failedChecks = new List<string>();
            if (!(first.PlayerCount == expectedPlayers)) failedChecks.Add("expected-player-count");
            if (!first.Passed || !second.Passed) failedChecks.Add("required-event-kinds");
            if (!stateEqual) failedChecks.Add("repeat-state"); if (!eventEqual) failedChecks.Add("repeat-events");
            if (!inputEqual) failedChecks.Add("repeat-inputs"); if (!telemetryEqual) failedChecks.Add("repeat-telemetry");
            if (!authoritativeTicksEqual) failedChecks.Add("repeat-ticks"); if (!replayEqual) failedChecks.Add("replay");
            if (!checkpointEqual) failedChecks.Add("checkpoint"); if (!presentationOptionsEqual) failedChecks.Add("presentation");
            if (!acquisitionAssertion) failedChecks.Add($"acquisitions {first.PossessionAcquisitions}<{minimumAcquisitions}");
            if (!ownerChangeAssertion) failedChecks.Add($"ownerChanges {first.OwnerChanges}<{minimumOwnerChanges}");
            if (!teamChangeAssertion) failedChecks.Add($"teamPossessionChanges {first.TeamPossessionChanges}<{minimumTeamChanges}");
            if (!passAssertion) failedChecks.Add($"passes {first.Passes}<{minimumPasses}");
            if (!shotAssertion) failedChecks.Add($"shots {first.Shots}<{minimumShots}");
            if (!tackleAssertion) failedChecks.Add($"tackles {first.Tackles}<{minimumTackles}");
            if (!goalAssertion) failedChecks.Add($"goals {first.Goals}<{minimumGoals}");
            if (!receiveAssertion) failedChecks.Add($"receives {first.SuccessfulReceives}<{minimumSuccessfulReceives}");
            if (!receiveQualityAssertion) failedChecks.Add($"receiveQuality {first.ReceiveQualityMin}<{minimumReceiveQuality}");
            if (!roleAssertion) failedChecks.Add($"roleChanges {first.TacticalRoleChanges}<{minimumRoleChanges}");
            if (!pressAssertion) failedChecks.Add($"press {first.TacticalPressAssignments}<{minimumPressAssignments}");
            if (!coverAssertion) failedChecks.Add($"cover {first.TacticalCoverAssignments}<{minimumCoverAssignments}");
            if (!supportRunAssertion) failedChecks.Add($"supportRuns {first.SupportRunPlayers}<{minimumSupportRunPlayers}");
            if (!pressingPlayerAssertion) failedChecks.Add($"pressing {first.PressingPlayers}<{minimumPressingPlayers}");
            if (!anyEventAssertion) failedChecks.Add("any-event");
            if (!orderedEventAssertion) failedChecks.Add("ordered-sequence");
            if (!offsideLawPassed) failedChecks.Add("offside-law");
            Console.WriteLine($"  failed: {string.Join(", ", failedChecks)}  events: {string.Join(" ", first.EventKinds.Take(40))}");
        }
        Console.WriteLine($"{(passed ? "PASS" : "FAIL")} {name}: hash={first.Hash[..12]}/{second.Hash[..12]} replay={first.ReplayEqual}/{second.ReplayEqual} finite={first.Finite}/{second.Finite} events={first.EventKinds.Length}/{second.EventKinds.Length} pass/shot/tackle={first.Passes}/{first.Shots}/{first.Tackles} ownerChanges={first.OwnerChanges}/{second.OwnerChanges} teamChanges={first.TeamPossessionChanges}/{second.TeamPossessionChanges} acquisitions={first.PossessionAcquisitions} offsideLaw={offsideLawPassed} firstDiff={firstDifference}");
    }

    // Tackling as a rate, not one dice roll (#924, priority 1: "standing and sliding tackles make contact and can
    // win possession"): many staged challenges from in front, each judged by the engine's duel model
    var duels = CheckTackleDuels();
    Console.WriteLine($"{(duels.Passed ? "PASS" : "FAIL")} tackle-duel-rates: {duels.Summary}");
    failed |= !duels.Passed;
    var keeper = CheckKeeperSaves();
    Console.WriteLine($"{(keeper.Passed ? "PASS" : "FAIL")} keeper-save-rate: {keeper.Summary}");
    failed |= !keeper.Passed;
    var recovery = CheckSaveRecovery();
    Console.WriteLine($"{(recovery.Passed ? "PASS" : "FAIL")} save-recovery: {recovery.Summary}");
    failed |= !recovery.Passed;

    var report = new
    {
        schemaVersion = SchemaVersion,
        tackleDuels = new { duels.Passed, duels.Summary, duels.Standing, duels.Slide },
        keeperSaves = new { keeper.Passed, keeper.Summary, keeper.Saves, keeper.Goals, keeper.Other },
        saveRecovery = new { recovery.Passed, recovery.Summary, recovery.Saves, recovery.FirstM, recovery.LastM },
        repositorySha = sha.ToLowerInvariant(),
        manifest = Path.GetFileName(manifestPath),
        startedUtc = DateTimeOffset.UtcNow,
        runner = "ArenaFC.MatchCore.ScenarioRunner",
        framework = System.Runtime.InteropServices.RuntimeInformation.FrameworkDescription,
        platform = System.Runtime.InteropServices.RuntimeInformation.OSDescription,
        passed = !failed,
        scenarioCount = results.Count,
        results
    };
    File.WriteAllText(outputPath, JsonSerializer.Serialize(report, new JsonSerializerOptions(options) { WriteIndented = true }));
    Console.WriteLine($"Wrote {outputPath}; {(failed ? "FAIL" : "PASS")}");
    return failed ? 1 : 0;
}
catch (Exception ex)
{
    Console.Error.WriteLine($"FAIL: {ex.GetType().Name}: {ex.Message}");
    return 2;
}

static RunResult Run(string name, int seed, int teamSize, float duration, float timeSpeed, int expectedPlayers, JsonElement fixture, JsonElement actions, string[] requiredEvents)
{
    var engine = new MatchEngine(new MatchOptions { Seed = seed, TeamSize = teamSize, TimeSpeed = timeSpeed });
    ConfigureScenario(engine, fixture);
    // CharacterSpec defaults Id to Guid.NewGuid(). Stable IDs are fixture metadata, not match RNG;
    // normalize them before the first tick so repeat-run state hashes compare simulation state.
    foreach (var player in engine.State.Players) player.Spec.Id = StablePlayerId(seed, player.Index);
    var finite = engine.State.Players.Length == expectedPlayers;
    var previousOwner = engine.State.Ball.Owner;
    var acquisitions = 0;
    var ownerChanges = 0;
    int teamPossessionChanges = 0, lastPossTeam = -1;
    var lastOwner = -1;
    var successfulReceives = 0;
    var supportRunPlayers = new HashSet<int>();
    var pressingPlayers = new HashSet<int>();
    var receiveQualities = new List<float>();
    var inputs = new List<InputSample>();
    var telemetry = new List<TelemetrySample>();
    var authoritativeTicks = new List<AuthoritativeTick>();
    var replay = new Replay { Seed = seed, TeamSize = teamSize };
    var ticks = (int)Math.Ceiling(duration / MatchEngine.Dt);
    for (var i = 0; i < ticks; i++)
    {
        var commands = CommandsAt(actions, i, engine.State.Controlled);
        if (commands.Count == 0) inputs.Add(new InputSample(i, -1, 0, 0, false, false, false, false, false, false, false, false, false, false, false, 0));
        foreach (var pair in commands.OrderBy(kv => kv.Key))
        {
            var command = pair.Value;
            inputs.Add(new InputSample(i, pair.Key, command.Move.X, command.Move.Y, command.Sprint, command.Pass, command.Shoot,
                command.Through, command.Tackle, command.Shield, command.Dribble, command.Slide, command.Lob, command.Contain, command.ShootPress, command.Charge));
        }
        replay.Ticks.Add(commands.ToDictionary(kv => kv.Key, kv => CommandDto.From(kv.Value)));
        var expectedReceiver = engine.State.Ball.PassReceiver;
        var passFrom = engine.State.Ball.PassFrom;
        var eventStart = engine.Events.Count;
        engine.StepOneTick(commands);
        int currentOwner = engine.State.Ball.Owner;
        int currentPossessionTeam = currentOwner >= 0 ? engine.State.Players[currentOwner].Team : engine.State.PossTeam;
        foreach (var player in engine.State.Players)
        {
            if (player.Team == currentPossessionTeam && player.Index != currentOwner && player.RunType > 0)
                supportRunPlayers.Add(player.Index);
            if (player.Pressing) pressingPlayers.Add(player.Index);
        }
        if (passFrom >= 0 && expectedReceiver >= 0 && engine.State.Ball.Owner == expectedReceiver)
        {
            successfulReceives++;
            receiveQualities.Add(engine.State.Players[expectedReceiver].FirstTouchQuality);
        }
        var tickEvents = engine.Events.Skip(eventStart).Select(e => e.Kind.ToString()).ToArray();
        if (i % 6 == 0) telemetry.Add(new TelemetrySample(i, engine.State.Clock, engine.State.Phase.ToString(), engine.State.Ball.Owner, engine.State.PossTeam, engine.State.Ball.Pos.X, engine.State.Ball.Pos.Y, engine.State.Ball.Pos.Z, engine.State.Ball.TouchIn, engine.State.Ball.CarryLead, engine.State.Ball.CarryGap, engine.State.Ball.PassFrom, engine.State.Ball.PassReceiver, engine.State.Ball.LastTouch, engine.State.Ball.HasPending, engine.State.Score[0], engine.State.Score[1], engine.State.Shots[0], engine.State.Shots[1], engine.State.PossessionTime[0], engine.State.PossessionTime[1], engine.State.Passes[0], engine.State.Passes[1], engine.State.Fouls[0], engine.State.Fouls[1], engine.State.Players.Select(p => new PlayerTelemetry(p.Index, p.Team, p.Role.ToString(), p.Pos.X, p.Pos.Y, p.Pos.Z, p.Vel.X, p.Vel.Y, p.Vel.Z, p.Facing.X, p.Facing.Y, p.Facing.Z, p.AnimPhase, p.Stamina, p.Action, p.TacticalRole, p.TacticalRoleHold, p.Pressing, p.RunType, p.FirstTouchQuality, p.DribbleMomentum, p.Dribbling, p.Shielding)).ToArray()));
        finite &= IsFinite(engine.State.Ball.Pos) && IsFinite(engine.State.Ball.Vel)
            && engine.State.Players.All(p => IsFinite(p.Pos) && IsFinite(p.Vel));
        var owner = engine.State.Ball.Owner;
        if (previousOwner < 0 && owner >= 0) acquisitions++;
        // a change of owner counts across a loose ball too (a completed pass, an interception or a tackle leaves
        // the ball free for a tick or more between owners)
        if (owner >= 0)
        {
            if (lastOwner >= 0 && owner != lastOwner) ownerChanges++;
            lastOwner = owner;
        }
        previousOwner = owner;
        // #520: possession passing between the teams (the recording gate once saw none): PossTeam is the team with
        // the ball, kept through a loose ball
        var holdingTeam = engine.State.PossTeam;
        if (holdingTeam >= 0)
        {
            if (lastPossTeam >= 0 && holdingTeam != lastPossTeam) teamPossessionChanges++;
            lastPossTeam = holdingTeam;
        }
        authoritativeTicks.Add(new AuthoritativeTick(i, engine.State.Clock, engine.State.Phase.ToString(),
            engine.State.Ball.Owner, engine.State.PossTeam, engine.State.Ball.Pos.X, engine.State.Ball.Pos.Y,
            engine.State.Ball.Pos.Z, engine.State.Score[0], engine.State.Score[1], engine.State.Ball.PassFrom, engine.State.Ball.PassReceiver, engine.State.Ball.LastTouch, engine.State.Ball.TouchIn, engine.State.Ball.CarryLead, engine.State.Ball.CarryGap, engine.State.Ball.HasPending, engine.State.Players
                .Select(p => new PlayerTelemetry(p.Index, p.Team, p.Role.ToString(), p.Pos.X, p.Pos.Y, p.Pos.Z, p.Vel.X, p.Vel.Y, p.Vel.Z,
                    p.Facing.X, p.Facing.Y, p.Facing.Z, p.AnimPhase, p.Stamina, p.Action, p.TacticalRole, p.TacticalRoleHold, p.Pressing, p.RunType, p.FirstTouchQuality, p.DribbleMomentum, p.Dribbling, p.Shielding)).ToArray(),
            tickEvents));
        if (!finite) break;
    }

    // Include the complete public authoritative state and event stream in the hash.
    // JSON's default number handling rejects NaN/Infinity, so non-finite state fails closed.
    var snapshot = JsonSerializer.Serialize(new { engine.State, Events = engine.Events }, new JsonSerializerOptions { IncludeFields = true });
    var hash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(snapshot))).ToLowerInvariant();
    var eventKinds = engine.Events.Select(e => e.Kind.ToString()).ToArray();
    var requiredEventsPresent = requiredEvents.All(k => eventKinds.Contains(k));
    var passes = engine.State.Passes.Sum();
    var shots = engine.State.Shots.Sum();
    var tackles = eventKinds.Count(k => k == EventKind.Tackle.ToString());
    var goals = engine.State.Score.Sum();
    var receiveQualityMin = receiveQualities.Count > 0 ? receiveQualities.Min() : 0f;
    var roleChanges = engine.TacticalRoleChanges;
    var pressAssignments = engine.TacticalPressAssignments;
    var coverAssignments = engine.TacticalCoverAssignments;
    // Playback uses the production Replay serializer/deserializer and Replay.Play path.
    if (Environment.GetEnvironmentVariable("SCENARIO_DEBUG") == "1")
        Console.WriteLine($"  {name}: duels {string.Join(",", Enum.GetNames(typeof(DuelOutcome)).Select((n, k) => n + "=" + engine.DuelCounts[k]))}");
    var replayJson = replay.ToJson();
    var decodedReplay = Replay.FromJson(replayJson) ?? throw new InvalidDataException($"{name}: canonical replay failed to deserialize.");
    var replayEngine = new MatchEngine(new MatchOptions { Seed = seed, TeamSize = teamSize, TimeSpeed = timeSpeed });
    ConfigureScenario(replayEngine, fixture);
    foreach (var player in replayEngine.State.Players) player.Spec.Id = StablePlayerId(seed, player.Index);
    decodedReplay.Play(replayEngine);
    var replaySnapshot = JsonSerializer.Serialize(new { replayEngine.State, Events = replayEngine.Events }, new JsonSerializerOptions { IncludeFields = true });
    var replayHash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(replaySnapshot))).ToLowerInvariant();
    var replayEqual = snapshot == replaySnapshot;
    // Checkpoint/resume: replay to the midpoint, capture the complete engine checkpoint,
    // restore it into a clean engine, then replay the suffix and compare the final state.
    int midpoint = replay.Ticks.Count / 2;
    var checkpointPrefixEngine = new MatchEngine(new MatchOptions { Seed = seed, TeamSize = teamSize, TimeSpeed = timeSpeed });
    ConfigureScenario(checkpointPrefixEngine, fixture);
    foreach (var player in checkpointPrefixEngine.State.Players) player.Spec.Id = StablePlayerId(seed, player.Index);
    new Replay { Seed = seed, TeamSize = teamSize, Ticks = replay.Ticks.Take(midpoint).ToList() }.Play(checkpointPrefixEngine);
    var checkpoint = checkpointPrefixEngine.Capture();
    var resumedEngine = new MatchEngine(new MatchOptions { Seed = seed, TeamSize = teamSize, TimeSpeed = timeSpeed });
    ConfigureScenario(resumedEngine, fixture);
    foreach (var player in resumedEngine.State.Players) player.Spec.Id = StablePlayerId(seed, player.Index);
    resumedEngine.Restore(checkpoint);
    new Replay { Seed = seed, TeamSize = teamSize, Ticks = replay.Ticks.Skip(midpoint).ToList() }.Play(resumedEngine);
    var resumedSnapshot = JsonSerializer.Serialize(new { resumedEngine.State, Events = resumedEngine.Events }, new JsonSerializerOptions { IncludeFields = true });
    // compared with an uninterrupted playback of the same canonical ticks (not the live run, whose own replay
    // parity is a separate check)
    var checkpointEqual = replaySnapshot == resumedSnapshot;
    if (!checkpointEqual && Environment.GetEnvironmentVariable("SCENARIO_DEBUG") == "1")
    {
        var d = FirstDifference(replaySnapshot, resumedSnapshot);
        Console.WriteLine($"  checkpoint diff @{d}: {DifferenceContext(replaySnapshot, resumedSnapshot, d)}");
    }
    // Presentation-only quality/lighting/camera options must not alter authoritative simulation.
    var visualLow = new MatchEngine(new MatchOptions { Seed = seed, TeamSize = teamSize, TimeSpeed = timeSpeed,
        Quality = QualityPreset.Low, Lighting = "day", CameraMode = 0, CameraZoom = .68f });
    var visualHigh = new MatchEngine(new MatchOptions { Seed = seed, TeamSize = teamSize, TimeSpeed = timeSpeed,
        Quality = QualityPreset.High, Lighting = "night", CameraMode = 5, CameraZoom = .92f });
    ConfigureScenario(visualLow, fixture); ConfigureScenario(visualHigh, fixture);
    foreach (var player in visualLow.State.Players) player.Spec.Id = StablePlayerId(seed, player.Index);
    foreach (var player in visualHigh.State.Players) player.Spec.Id = StablePlayerId(seed, player.Index);
    decodedReplay.Play(visualLow);
    decodedReplay.Play(visualHigh);
    var visualLowSnapshot = JsonSerializer.Serialize(new { visualLow.State, Events = visualLow.Events }, new JsonSerializerOptions { IncludeFields = true });
    var visualHighSnapshot = JsonSerializer.Serialize(new { visualHigh.State, Events = visualHigh.Events }, new JsonSerializerOptions { IncludeFields = true });
    var presentationOptionsEqual = visualLowSnapshot == visualHighSnapshot;
    var offsideLawPassed = CheckOffsideLaw(seed, teamSize);
    return new RunResult(teamPossessionChanges, hash, snapshot, ticks, engine.State.Players.Length, finite, acquisitions, ownerChanges, passes, shots, tackles, goals, successfulReceives, receiveQualityMin, roleChanges, pressAssignments, coverAssignments, supportRunPlayers.Count, pressingPlayers.Count, eventKinds, inputs, telemetry, authoritativeTicks, replayHash, replayEqual, checkpointEqual, presentationOptionsEqual, offsideLawPassed, finite && requiredEventsPresent);
}

static void ValidateActions(string name, JsonElement actions, int totalTicks, int totalPlayers)
{
    if (actions.ValueKind == JsonValueKind.Undefined || actions.ValueKind == JsonValueKind.Null) return;
    if (actions.ValueKind != JsonValueKind.Array) throw new InvalidDataException($"{name}: actions must be an array.");
    var intervals = new List<(int Player, int Start, int End)>();
    foreach (var action in actions.EnumerateArray())
    {
        var start = action.GetProperty("startTick").GetInt32();
        var end = action.GetProperty("endTick").GetInt32();
        var player = action.TryGetProperty("player", out var playerValue) ? playerValue.GetInt32() : 0;
        if (player < 0 || player >= totalPlayers) throw new InvalidDataException($"{name}: player index {player} is outside [0,{totalPlayers - 1}].");
        if (start < 0 || end <= start || end > totalTicks) throw new InvalidDataException($"{name}: invalid action interval [{start},{end}).");
        if (action.TryGetProperty("charge", out var chargeValue))
        {
            var charge = chargeValue.GetSingle();
            if (!float.IsFinite(charge) || charge < 0f || charge > 1f) throw new InvalidDataException($"{name}: charge must be finite and in [0,1].");
        }
        foreach (var interval in intervals)
            if (player == interval.Player && start < interval.End && end > interval.Start)
                throw new InvalidDataException($"{name}: player {player} has overlapping action intervals [{start},{end}) and [{interval.Start},{interval.End}).");
        intervals.Add((player, start, end));
        foreach (var key in new[] { "moveX", "moveY" })
        {
            if (!action.TryGetProperty(key, out var value)) continue;
            var component = value.GetSingle();
            if (!float.IsFinite(component) || component < -1f || component > 1f) throw new InvalidDataException($"{name}: {key} must be finite and in [-1,1].");
        }
    }
}

static Dictionary<int, PlayerCommand> CommandsAt(JsonElement actions, int tick, int defaultPlayer)
{
    var commands = new Dictionary<int, PlayerCommand>();
    if (actions.ValueKind != JsonValueKind.Array) return commands;
    foreach (var action in actions.EnumerateArray())
    {
        var start = action.GetProperty("startTick").GetInt32();
        var end = action.GetProperty("endTick").GetInt32();
        if (tick < start || tick >= end) continue;
        var moveX = action.TryGetProperty("moveX", out var x) ? x.GetSingle() : 0f;
        var moveY = action.TryGetProperty("moveY", out var y) ? y.GetSingle() : 0f;
        var player = action.TryGetProperty("player", out var playerValue) ? playerValue.GetInt32() : defaultPlayer;
        commands[player] = new PlayerCommand
        {
            Move = new Vector2(moveX, moveY),
            Sprint = ReadBool(action, "sprint"), Pass = ReadBool(action, "pass"),
            Shoot = ReadBool(action, "shoot"), Through = ReadBool(action, "through"),
            Tackle = ReadBool(action, "tackle"), Shield = ReadBool(action, "shield"),
            Dribble = ReadBool(action, "dribble"), Slide = ReadBool(action, "slide"),
            Lob = ReadBool(action, "lob"), Contain = ReadBool(action, "contain"),
            ShootPress = ReadBool(action, "shootPress"), Charge = action.TryGetProperty("charge", out var charge) ? charge.GetSingle() : 0f
        };
    }
    return commands;
}

// #924: one seeded shot decides nothing (the keeper-save fixture's shot went top corner from 16 m at 96 km/h, which
// keepers rarely reach); the same set-up over n seeds gives the keeper's save rate on shots on target.
static (bool Passed, string Summary, int Saves, int Goals, int Other) CheckKeeperSaves(int n = 40)
{
    int saves = 0, goals = 0, other = 0;
    for (int k = 0; k < n; k++)
    {
        var e = new MatchEngine(new MatchOptions { Seed = 78000 + k, TeamSize = 11, TimeSpeed = 15 });
        var fixture = JsonDocument.Parse("{\"setup\":{\"kind\":\"shot-on-target\"}}").RootElement;
        ConfigureScenario(e, fixture);
        int ev0 = e.Events.Count;
        for (int t = 0; t < 180; t++)
        {
            var cmd = new Dictionary<int, PlayerCommand>();
            if (t == 1) cmd[e.State.Controlled] = new PlayerCommand { Shoot = true, Charge = .8f };
            e.StepOneTick(cmd);
        }
        var kinds = e.Events.Skip(ev0).Select(x => x.Kind).ToList();
        if (kinds.Contains(EventKind.Save)) saves++;
        else if (kinds.Contains(EventKind.Goal)) goals++;
        else other++;
    }
    float onTarget = saves + goals;
    float rate = onTarget == 0 ? 0f : saves / onTarget;
    // real football: keepers save ~70 % of shots on target overall, fewer from inside the box; a .95 keeper
    // facing a clean 16 m strike should still stop roughly half
    bool ok = onTarget >= n * .6f && rate >= .35f && rate <= .85f;
    return (ok, $"keeper saves {rate:P0} of {onTarget:0} on target ({other} wide/blocked of {n})", saves, goals, other);
}

static (bool Passed, string Summary, Dictionary<string, int> Standing, Dictionary<string, int> Slide) CheckTackleDuels(int n = 40)
{
    Dictionary<string, int> Run(bool slide)
    {
        var tally = Enum.GetNames(typeof(DuelOutcome)).ToDictionary(x => x, _ => 0);
        for (int k = 0; k < n; k++)
        {
            var e = new MatchEngine(new MatchOptions { Seed = 77000 + k, TeamSize = 11, TimeSpeed = 15 });
            var fixture = JsonDocument.Parse("{\"setup\":{\"kind\":\"defending\",\"controlledPlayer\":3}}").RootElement;
            ConfigureScenario(e, fixture);
            var before = (int[])e.DuelCounts.Clone();
            for (int t = 0; t < 60; t++)
            {
                var cmd = new Dictionary<int, PlayerCommand>();
                if (t == 1) cmd[3] = new PlayerCommand { Tackle = !slide, Slide = slide };
                e.StepOneTick(cmd);
            }
            var names = Enum.GetNames(typeof(DuelOutcome));
            for (int j = 1; j < names.Length; j++) tally[names[j]] += e.DuelCounts[j] - before[j];
        }
        return tally;
    }
    var st = Run(false);
    var sl = Run(true);
    float Rate(Dictionary<string, int> d, params string[] keys)
    {
        float judged = d.Where(kv => kv.Key != "None").Sum(kv => kv.Value);
        return judged == 0 ? 0f : keys.Sum(x => d[x]) / judged;
    }
    float stWin = Rate(st, "Clean", "Deflect"), stFoul = Rate(st, "Foul"), slWin = Rate(sl, "Clean", "Deflect"), slFoul = Rate(sl, "Foul");
    // real football: most front-on challenges that reach the ball win or knock it loose; fouls are the minority
    bool ok = stWin >= .35f && stFoul <= .35f && slWin >= .30f && slFoul <= .45f;
    return (ok, $"standing win {stWin:P0} foul {stFoul:P0}; slide win {slWin:P0} foul {slFoul:P0} ({n} duels each)", st, sl);
}

static void ConfigureScenario(MatchEngine engine, JsonElement fixture)
{
    if (!fixture.TryGetProperty("setup", out var setup)) return;
    var kind = setup.GetProperty("kind").GetString() ?? "";
    var state = engine.State;
    state.Phase = Phase.Play;
    state.PhaseTimer = 0f;
    state.Controlled = setup.TryGetProperty("controlledPlayer", out var cp) ? cp.GetInt32() : 0;
    state.ControlLock = 10f;
    if (state.Controlled < 0 || state.Controlled >= state.Players.Length)
        throw new InvalidDataException($"Invalid controlledPlayer {state.Controlled}.");
    var controlled = state.Players[state.Controlled];
    controlled.DecisionTimer = 10f;
    controlled.PossessionLock = 0f;
    controlled.TackleLock = 0f;
    controlled.Stamina = 1f;
    controlled.Facing = new Vector3(1f, 0f, 0f);
    controlled.Target = controlled.Pos;
    if (kind is "playable" or "restart")
    {
        var receiver = state.Players[Math.Min(state.Controlled + 1, state.Players.Length - 1)];
        receiver.Pos = controlled.Pos + new Vector3(8f, 0f, 2f);
        receiver.Target = receiver.Pos;
        if (kind == "restart")
        {
            var phase = setup.TryGetProperty("phase", out var phaseValue)
                ? Enum.Parse<Phase>(phaseValue.GetString() ?? "FreeKick", ignoreCase: false)
                : Phase.FreeKick;
            if (phase is not (Phase.FreeKick or Phase.ThrowIn or Phase.Corner or Phase.GoalKick or Phase.Penalty))
                throw new InvalidDataException($"Unsupported restart phase '{phase}'.");
            float goalX = engine.GoalPos(controlled.Team).X;
            float sign = MathF.Sign(goalX);
            controlled.Pos = phase switch
            {
                Phase.ThrowIn => new Vector3(0f, 0f, sign * 33.5f),
                Phase.Corner => new Vector3(goalX - sign * .35f, 0f, sign * 33.5f),
                Phase.GoalKick => new Vector3(-goalX + sign * 6f, 0f, 0f),
                Phase.Penalty => new Vector3(goalX - sign * 11f, 0f, 0f),
                _ => new Vector3(0f, 0f, 0f)
            };
            controlled.Target = controlled.Pos;
            controlled.Facing = new Vector3(sign, 0f, 0f);
            controlled.MustPlayBall = true;
            state.Phase = phase;
            state.RestartSide = controlled.Team;
            state.RestartPos = controlled.Pos;
            // (#758: a taker now has to get to the ball; the script presses the button on its first tick, so he is there)
            if (phase != Phase.Penalty) controlled.Pos = controlled.Target = engine.RestartTakerSpot();
        }
        state.Ball.Owner = controlled.Index;
        state.Ball.Pos = new Vector3(controlled.Pos.X + controlled.Facing.X * .4f, .11f, controlled.Pos.Z + controlled.Facing.Z * .4f);
        state.Ball.Vel = Vector3.Zero; state.Ball.Spin = Vector3.Zero;
        state.Ball.FreeTime = .2f; state.Ball.NoPickup = 0f;
        state.Ball.PassFrom = -1; state.Ball.PassReceiver = -1;
    }
    else if (kind is "shot-on-target" or "empty-goal-shot")
    {
        var shooter = state.Players.First(p => p.Team == 0 && p.Role == Role.Forward);
        float goalX = engine.GoalPos(0).X;
        float sign = MathF.Sign(goalX);
        foreach (var teammate in state.Players.Where(p => p.Team == 0 && p != shooter))
        {
            teammate.Pos = new Vector3(goalX - sign * 45f, 0f, teammate.Pos.Z * .25f);
            teammate.Target = teammate.Pos;
        }
        foreach (var defender in state.Players.Where(p => p.Team == 1 && !p.IsKeeper))
        {
            defender.Pos = new Vector3(goalX - sign * 25f, 0f, 25f + defender.Index);
            defender.Target = defender.Pos;
        }
        var keeper = state.Players.First(p => p.Team == 1 && p.IsKeeper);
        keeper.Spec.Goalkeeping = .95f;
        keeper.Spec.Defending = .95f;
        keeper.Pos = kind == "empty-goal-shot"
            ? new Vector3(goalX - sign * 1f, 0f, 12f)
            : new Vector3(goalX - sign * 1f, 0f, 0f);
        keeper.Target = keeper.Pos;
        if (kind == "empty-goal-shot") keeper.SentOff = true;
        shooter.Pos = new Vector3(goalX - sign * (kind == "empty-goal-shot" ? 10f : 16f), 0f, 0f);
        shooter.Facing = new Vector3(sign, 0f, 0f);
        shooter.Target = shooter.Pos;
        shooter.DecisionTimer = 10f;
        state.Controlled = shooter.Index;
        state.ControlLock = 10f;
        state.Ball.Owner = shooter.Index;
        state.Ball.Pos = new Vector3(shooter.Pos.X + sign * .4f, .11f, shooter.Pos.Z);
        state.Ball.Vel = Vector3.Zero;
        state.Ball.FreeTime = .2f;
        state.Ball.NoPickup = 0f;
    }
    else if (kind == "offside-pass")
    {
        var passer = state.Players.First(p => p.Team == 0 && p.Role == Role.Midfielder);
        var runner = state.Players.First(p => p.Team == 0 && p.Role == Role.Forward);
        float goalX = engine.GoalPos(0).X;
        float sign = MathF.Sign(goalX);
        foreach (var teammate in state.Players.Where(p => p.Team == 0 && p != passer && p != runner))
        {
            teammate.Pos = new Vector3(goalX - sign * 45f, 0f, teammate.Pos.Z * .25f);
            teammate.Target = teammate.Pos;
        }
        foreach (var defender in state.Players.Where(p => p.Team == 1))
        {
            defender.Pos = new Vector3(defender.IsKeeper ? goalX - sign : goalX - sign * 20f, 0f, defender.Pos.Z);
            defender.Target = defender.Pos;
        }
        passer.Pos = new Vector3(goalX - sign * 30f, 0f, 0f);
        passer.Facing = new Vector3(sign, 0f, 0f);
        passer.DecisionTimer = 10f;
        passer.Target = passer.Pos;
        runner.Pos = new Vector3(goalX - sign * 15f, 0f, 3f);
        runner.Target = runner.Pos;
        state.Controlled = passer.Index;
        state.ControlLock = 10f;
        state.Ball.Owner = passer.Index;
        state.Ball.Pos = new Vector3(passer.Pos.X, .11f, passer.Pos.Z);
        state.Ball.Vel = Vector3.Zero;
        state.Ball.FreeTime = .2f;
        state.Ball.NoPickup = 0f;
    }
    else if (kind == "keeper-distribution")
    {
        var keeper = state.Players.First(p => p.Team == 0 && p.IsKeeper);
        var receiver = state.Players.Where(p => p.Team == 0 && !p.IsKeeper)
            .OrderBy(p => p.Pos.X).First();
        // his own goal (the one the other side attacks): it was the opponents', and an outfielder took the kick for him
        float goalX = engine.GoalPos(1).X;
        float sign = -MathF.Sign(goalX);       // up the pitch
        keeper.Pos = new Vector3(goalX + sign * 5f, 0f, 0f);
        keeper.Target = keeper.Pos;
        keeper.Facing = new Vector3(sign, 0f, 0f);
        keeper.DecisionTimer = 10f;
        keeper.MustPlayBall = true;
        receiver.Pos = keeper.Pos + new Vector3(sign * 18f, 0f, 4f);
        receiver.Target = receiver.Pos;
        receiver.Facing = keeper.Facing;
        state.Controlled = keeper.Index;
        state.ControlLock = 10f;
        state.Phase = Phase.GoalKick;
        state.RestartSide = 0;
        state.RestartPos = keeper.Pos;
        keeper.Pos = keeper.Target = engine.RestartTakerSpot();     // (#758: at the ball, ready to take it)
        state.Ball.Owner = keeper.Index;
        state.Ball.Pos = keeper.Pos + keeper.Facing * .4f + new Vector3(0f, .11f, 0f);
        state.Ball.Vel = Vector3.Zero;
        state.Ball.Spin = Vector3.Zero;
        state.Ball.FreeTime = .2f;
        state.Ball.NoPickup = 0f;
        state.Ball.PassFrom = -1;
        state.Ball.PassReceiver = -1;
    }
    else if (kind == "defending")
    {
        // an outfield carrier (the other side's last slot, a forward), not their goalkeeper
        int opponentIndex = (controlled.Team == 0 ? engine.Options.TeamSize : 0) + engine.Options.TeamSize - 1;
        var opponent = state.Players[opponentIndex];
        // the carrier runs at the defender with the ball at his feet between them - a challenge from in front, as
        // a defender makes it (the first version put the defender behind him, where the engine rightly holds a
        // challenge off: from behind is a foul, not a tackle)
        // in midfield, so the carrier's choice is to beat his man, not to shoot
        controlled.Pos = new Vector3(0f, 0f, 6f); controlled.Target = controlled.Pos; controlled.Vel = Vector3.Zero;
        opponent.Pos = controlled.Pos + new Vector3(1.2f, 0f, 0f);
        opponent.Facing = new Vector3(-1f, 0f, 0f);
        opponent.Target = opponent.Pos;
        controlled.Facing = new Vector3(1f, 0f, 0f);
        state.Ball.Owner = opponentIndex;
        state.Ball.Pos = new Vector3(opponent.Pos.X - .45f, .11f, opponent.Pos.Z);
        state.Ball.Vel = Vector3.Zero; state.Ball.Spin = Vector3.Zero;
        state.Ball.FreeTime = .2f; state.Ball.NoPickup = 0f;
    }
    else throw new InvalidDataException($"Unknown scenario setup '{kind}'.");
}

static bool CheckOffsideLaw(int seed, int teamSize)
{
    var engine = new MatchEngine(new MatchOptions { Seed = seed, TeamSize = teamSize, TimeSpeed = 7.5f });
    var state = engine.State;
    state.Phase = Phase.Play;
    state.Controlled = -1;
    var method = typeof(MatchEngine).GetMethod("IsOffside", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
    if (method is null) return false;
    float goalX = engine.GoalPos(0).X;
    float sign = MathF.Sign(goalX);
    var passer = state.Players.FirstOrDefault(p => p.Team == 0 && p.Role == Role.Midfielder);
    var runner = state.Players.FirstOrDefault(p => p.Team == 0 && p.Role == Role.Forward);
    if (passer is null || runner is null) return false;
    foreach (var defender in state.Players.Where(p => p.Team == 1))
        defender.Pos = new Vector3(defender.IsKeeper ? goalX - sign : goalX - sign * 20f, 0f, defender.Pos.Z);
    runner.Pos = new Vector3(goalX - sign * 15f, 0f, 3f);
    passer.Pos = new Vector3(goalX - sign * 30f, 0f, 0f);
    state.Ball.Pos = passer.Pos;
    bool beyondBoth = (bool)method.Invoke(engine, new object[] { runner, passer })!;
    passer.Pos = new Vector3(goalX - sign * 8f, 0f, 25f);
    state.Ball.Pos = passer.Pos;
    bool behindBall = (bool)method.Invoke(engine, new object[] { runner, passer })!;
    return beyondBoth && !behindBall;
}

// #924, reworked with the owner's approval (23 Dec): after a save the side without the ball gets back towards its shape.
// The first version judged one save or goal in one match and was close to a coin flip (15 of 24 seeds passed on main), and
// after a goal it compared play with the kick-off line-up.  This pools every save in n matches and skips goals: in the 10 s
// after a save, the mean distance from home of the side without the ball (first four 0.25 s samples against the last four)
// must be no more than 2 m worse on average, and must end within 21 m (owner, 23 Dec): over four batches of 12 matches the
// real side ends 16-18 m out, one frozen on the spot after each save 24-28 m, which the +2 m rule alone lets through.
static (bool Passed, string Summary, int Saves, double FirstM, double LastM) CheckSaveRecovery(int n = 12)
{
    const int Window = 600; const double MaxIncreaseM = 2.0, MaxFinalM = 21.0; const int MinSaves = 10;
    var firsts = new List<double>(); var lasts = new List<double>();
    for (int k = 0; k < n; k++)
    {
        var e = new MatchEngine(new MatchOptions { Seed = 79000 + k, TeamSize = 11, TimeSpeed = 15 });
        var s = e.State; var win = new List<double>(); int end = -1; MatchEvent? seen = null;
        for (int t = 0; t < 21600; t++)
        {
            e.StepOneTick(new Dictionary<int, PlayerCommand>());
            bool save = false, goal = false;
            for (int j = e.Events.Count - 1; j >= 0 && !ReferenceEquals(e.Events[j], seen); j--)
            {
                save |= e.Events[j].Kind == EventKind.Save;
                goal |= e.Events[j].Kind == EventKind.Goal;
            }
            if (e.Events.Count > 0) seen = e.Events[^1];
            if (goal) { end = -1; win.Clear(); }                     // the kick-off line-up is not recovery
            else if (save && end < 0) { end = t + Window; win.Clear(); }
            if (end < 0) continue;
            int own = s.Ball.Owner;
            if (t % 15 == 0 && own >= 0)
                win.Add(s.Players.Where(p => p.Team != s.Players[own].Team && !p.IsKeeper).Average(p => (double)Mx.FlatDist(p.Pos, p.Home)));
            if (t < end) continue;
            if (win.Count >= 8) { firsts.Add(win.Take(4).Average()); lasts.Add(win.TakeLast(4).Average()); }
            end = -1; win.Clear();
        }
    }
    if (firsts.Count < MinSaves) return (false, $"only {firsts.Count} saves with 10 s of play after them in {n} matches (need {MinSaves})", firsts.Count, 0, 0);
    double first = firsts.Average(), last = lasts.Average();
    return (last <= first + MaxIncreaseM && last <= MaxFinalM, $"{firsts.Count} saves in {n} matches: side without the ball {first:0.0} m -> {last:0.0} m from its shape in 10 s (allowed +{MaxIncreaseM:0.0}, at most {MaxFinalM:0} m)", firsts.Count, Math.Round(first, 2), Math.Round(last, 2));
}

static bool ContainsOrderedEventSequence(string[] actual, string[] expected)
{
    int next = 0;
    foreach (var group in expected)
    {
        var accepted = group.Split('|', StringSplitOptions.RemoveEmptyEntries);
        while (next < actual.Length && !accepted.Contains(actual[next], StringComparer.Ordinal)) next++;
        if (next >= actual.Length) return false;
        next++;
    }
    return true;
}

static bool ReadBool(JsonElement element, string name) => element.TryGetProperty(name, out var value) && value.GetBoolean();

static int FirstDifference(string a, string b)
{
    var limit = Math.Min(a.Length, b.Length);
    for (var i = 0; i < limit; i++) if (a[i] != b[i]) return i;
    return a.Length == b.Length ? -1 : limit;
}

static string DifferenceContext(string a, string b, int index)
{
    var start = Math.Max(0, index - 64);
    var aLength = Math.Min(128, a.Length - start);
    var bLength = Math.Min(128, b.Length - start);
    return $"A[{start}]={a.Substring(start, aLength)} | B[{start}]={b.Substring(start, bLength)}";
}

static string StablePlayerId(int seed, int playerIndex)
{
    var bytes = SHA256.HashData(Encoding.UTF8.GetBytes($"arena-fc-scenario-v1:{seed}:{playerIndex}"));
    return Convert.ToHexString(bytes)[..10].ToLowerInvariant();
}

static bool IsFinite(Vector3 v) => float.IsFinite(v.X) && float.IsFinite(v.Y) && float.IsFinite(v.Z);

sealed record InputSample(int Tick, int Player, float MoveX, float MoveY, bool Sprint, bool Pass, bool Shoot, bool Through, bool Tackle, bool Shield, bool Dribble, bool Slide, bool Lob, bool Contain, bool ShootPress, float Charge);
sealed record PlayerTelemetry(int Index, int Team, string Role, float X, float Y, float Z, float VelocityX, float VelocityY, float VelocityZ, float FacingX, float FacingY, float FacingZ, float AnimationPhase, float Stamina, string Action, string TacticalRole, int TacticalRoleHold, bool Pressing, int RunType, float FirstTouchQuality, float DribbleMomentum, bool Dribbling, bool Shielding);
sealed record TelemetrySample(int Tick, float MatchClock, string Phase, int BallOwner, int PossessionTeam, float BallX, float BallY, float BallZ, float BallTouchIn, float BallCarryLead, float BallCarryGap, int PassFrom, int PassReceiver, int LastTouch, bool BallHasPending, int HomeScore, int AwayScore, int HomeShots, int AwayShots, float HomePossessionSeconds, float AwayPossessionSeconds, int HomePasses, int AwayPasses, int HomeFouls, int AwayFouls, PlayerTelemetry[] Players);
sealed record AuthoritativeTick(int Tick, float MatchClock, string Phase, int BallOwner, int PossessionTeam, float BallX, float BallY, float BallZ, int HomeScore, int AwayScore, int PassFrom, int PassReceiver, int LastTouch, float BallTouchIn, float BallCarryLead, float BallCarryGap, bool BallHasPending, PlayerTelemetry[] Players, string[] EventKinds);
sealed record RunResult(int TeamPossessionChanges, string Hash, string Snapshot, int Ticks, int PlayerCount, bool Finite,
    int PossessionAcquisitions, int OwnerChanges, int Passes, int Shots, int Tackles, int Goals, int SuccessfulReceives, float ReceiveQualityMin, int TacticalRoleChanges, int TacticalPressAssignments, int TacticalCoverAssignments, int SupportRunPlayers, int PressingPlayers, string[] EventKinds, List<InputSample> Inputs, List<TelemetrySample> Telemetry, List<AuthoritativeTick> AuthoritativeTicks, string ReplayHash, bool ReplayEqual, bool CheckpointEqual, bool PresentationOptionsEqual, bool OffsideLawPassed, bool Passed);
