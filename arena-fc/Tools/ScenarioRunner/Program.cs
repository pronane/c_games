// Deterministic, headless scenario runner for Arena FC MatchCore (#924).
// Phase 1: manifest-driven fixed-step simulation, replay hash comparison and JSON evidence.
// Godot rendering and presentation parity are deliberately separate follow-on work.
using System.Numerics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using ArenaFC.Core;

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
        var minimumAcquisitions = fixture.TryGetProperty("minimumPossessionAcquisitions", out var minAcq) ? minAcq.GetInt32() : 0;
        var minimumOwnerChanges = fixture.TryGetProperty("minimumOwnerChanges", out var minChanges) ? minChanges.GetInt32() : 0;
        if (minimumAcquisitions < 0 || minimumOwnerChanges < 0) throw new InvalidDataException($"{name}: possession thresholds cannot be negative.");
        ValidateActions(name, actions, (int)Math.Ceiling(duration / MatchEngine.Dt));
        foreach (var kind in requiredEvents)
            if (!Enum.TryParse<EventKind>(kind, ignoreCase: false, out _)) throw new InvalidDataException($"{name}: unknown EventKind '{kind}'.");
        var first = Run(name, seed, teamSize, duration, timeSpeed, expectedPlayers, actions, requiredEvents);
        var second = Run(name, seed, teamSize, duration, timeSpeed, expectedPlayers, actions, requiredEvents);
        var stateEqual = first.Snapshot == second.Snapshot;
        var eventEqual = first.EventKinds.SequenceEqual(second.EventKinds);
        var inputEqual = first.Inputs.SequenceEqual(second.Inputs);
        var telemetryEqual = JsonSerializer.Serialize(first.Telemetry) == JsonSerializer.Serialize(second.Telemetry);
        var authoritativeTicksEqual = JsonSerializer.Serialize(first.AuthoritativeTicks) == JsonSerializer.Serialize(second.AuthoritativeTicks);
        var deterministic = stateEqual && eventEqual && inputEqual && telemetryEqual && authoritativeTicksEqual;
        var firstDifference = stateEqual ? -1 : FirstDifference(first.Snapshot, second.Snapshot);
        var firstDifferenceContext = stateEqual ? "" : DifferenceContext(first.Snapshot, second.Snapshot, firstDifference);
        var acquisitionAssertion = first.PossessionAcquisitions >= minimumAcquisitions && second.PossessionAcquisitions >= minimumAcquisitions;
        var ownerChangeAssertion = first.OwnerChanges >= minimumOwnerChanges && second.OwnerChanges >= minimumOwnerChanges;
        var passed = first.Passed && second.Passed && deterministic && acquisitionAssertion && ownerChangeAssertion;
        failed |= !passed;
        results.Add(new
        {
            name, seed, teamSize, durationSeconds = duration, timeSpeed, minimumPossessionAcquisitions = minimumAcquisitions, minimumOwnerChanges,
            passed, deterministic, firstDifference, firstDifferenceContext,
            firstRun = new { first.Hash, first.Ticks, first.PlayerCount, first.Finite, first.PossessionAcquisitions, first.OwnerChanges, first.EventKinds, first.Inputs, first.Telemetry, first.AuthoritativeTicks },
            repeatRun = new { second.Hash, second.Ticks, second.PlayerCount, second.Finite, second.PossessionAcquisitions, second.OwnerChanges, second.EventKinds, second.Inputs, second.Telemetry, second.AuthoritativeTicks },
            assertions = new[]
            {
                new { name = "expected-player-count", passed = first.PlayerCount == expectedPlayers },
                new { name = "finite-authoritative-state", passed = first.Finite },
                new { name = "repeat-state-hash", passed = deterministic },
                new { name = "repeat-event-sequence", passed = eventEqual },
                new { name = "repeat-input-log", passed = inputEqual },
                new { name = "repeat-telemetry", passed = telemetryEqual },
                new { name = "repeat-authoritative-ticks", passed = authoritativeTicksEqual },
                new { name = "required-event-kinds", passed = requiredEvents.All(k => first.EventKinds.Contains(k)) },
                new { name = "minimum-possession-acquisitions", passed = acquisitionAssertion },
                new { name = "minimum-possession-owner-changes", passed = ownerChangeAssertion }
            }
        });
        Console.WriteLine($"{(passed ? "PASS" : "FAIL")} {name}: first={first.Hash[..12]} repeat={second.Hash[..12]} finite={first.Finite}/{second.Finite} players={first.PlayerCount}/{second.PlayerCount} events={first.EventKinds.Length}/{second.EventKinds.Length} acquisitions={first.PossessionAcquisitions}/{second.PossessionAcquisitions} ownerChanges={first.OwnerChanges}/{second.OwnerChanges} firstDiff={firstDifference} diffContext={firstDifferenceContext}");
    }

    var report = new
    {
        schemaVersion = SchemaVersion,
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

static RunResult Run(string name, int seed, int teamSize, float duration, float timeSpeed, int expectedPlayers, JsonElement actions, string[] requiredEvents)
{
    var engine = new MatchEngine(new MatchOptions { Seed = seed, TeamSize = teamSize, TimeSpeed = timeSpeed });
    // CharacterSpec defaults Id to Guid.NewGuid(). Stable IDs are fixture metadata, not match RNG;
    // normalize them before the first tick so repeat-run state hashes compare simulation state.
    foreach (var player in engine.State.Players) player.Spec.Id = StablePlayerId(seed, player.Index);
    var finite = engine.State.Players.Length == expectedPlayers;
    var previousOwner = engine.State.Ball.Owner;
    var acquisitions = 0;
    var ownerChanges = 0;
    var inputs = new List<InputSample>();
    var telemetry = new List<TelemetrySample>();
    var authoritativeTicks = new List<AuthoritativeTick>();
    var ticks = (int)Math.Ceiling(duration / MatchEngine.Dt);
    for (var i = 0; i < ticks; i++)
    {
        var command = CommandAt(actions, i);
        inputs.Add(new InputSample(i, engine.State.Controlled, command.Move.X, command.Move.Y, command.Sprint, command.Pass, command.Shoot, command.Through, command.Tackle, command.Shield, command.Dribble));
        var eventStart = engine.Events.Count;
        engine.Step(MatchEngine.Dt, command);
        var tickEvents = engine.Events.Skip(eventStart).Select(e => e.Kind.ToString()).ToArray();
        if (i % 6 == 0) telemetry.Add(new TelemetrySample(i, engine.State.Clock, engine.State.Phase.ToString(), engine.State.Ball.Owner, engine.State.PossTeam, engine.State.Ball.Pos.X, engine.State.Ball.Pos.Y, engine.State.Ball.Pos.Z, engine.State.Score[0], engine.State.Score[1], engine.State.Shots[0], engine.State.Shots[1], engine.State.PossessionTime[0], engine.State.PossessionTime[1], engine.State.Passes[0], engine.State.Passes[1], engine.State.Fouls[0], engine.State.Fouls[1], engine.State.Players.Select(p => new PlayerTelemetry(p.Index, p.Team, p.Role.ToString(), p.Pos.X, p.Pos.Y, p.Pos.Z, p.Vel.X, p.Vel.Y, p.Vel.Z, p.Facing.X, p.Facing.Y, p.Facing.Z, p.AnimPhase, p.Stamina, p.Action)).ToArray()));
        finite &= IsFinite(engine.State.Ball.Pos) && IsFinite(engine.State.Ball.Vel)
            && engine.State.Players.All(p => IsFinite(p.Pos) && IsFinite(p.Vel));
        var owner = engine.State.Ball.Owner;
        if (previousOwner < 0 && owner >= 0) acquisitions++;
        if (previousOwner >= 0 && owner >= 0 && previousOwner != owner) ownerChanges++;
        previousOwner = owner;
        authoritativeTicks.Add(new AuthoritativeTick(i, engine.State.Clock, engine.State.Phase.ToString(),
            engine.State.Ball.Owner, engine.State.PossTeam, engine.State.Ball.Pos.X, engine.State.Ball.Pos.Y,
            engine.State.Ball.Pos.Z, engine.State.Score[0], engine.State.Score[1], engine.State.Players
                .Select(p => new PlayerTelemetry(p.Index, p.Team, p.Role.ToString(), p.Pos.X, p.Pos.Y, p.Pos.Z, p.Vel.X, p.Vel.Y, p.Vel.Z, p.Facing.X, p.Facing.Y, p.Facing.Z, p.AnimPhase, p.Stamina, p.Action)).ToArray(),
            tickEvents));
        if (!finite) break;
    }

    // Include the complete public authoritative state and event stream in the hash.
    // JSON's default number handling rejects NaN/Infinity, so non-finite state fails closed.
    var snapshot = JsonSerializer.Serialize(new { engine.State, Events = engine.Events }, new JsonSerializerOptions { IncludeFields = true });
    var hash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(snapshot))).ToLowerInvariant();
    var eventKinds = engine.Events.Select(e => e.Kind.ToString()).ToArray();
    var requiredEventsPresent = requiredEvents.All(k => eventKinds.Contains(k));
    return new RunResult(hash, snapshot, ticks, engine.State.Players.Length, finite, acquisitions, ownerChanges, eventKinds, inputs, telemetry, authoritativeTicks, finite && requiredEventsPresent);
}

static void ValidateActions(string name, JsonElement actions, int totalTicks)
{
    if (actions.ValueKind == JsonValueKind.Undefined || actions.ValueKind == JsonValueKind.Null) return;
    if (actions.ValueKind != JsonValueKind.Array) throw new InvalidDataException($"{name}: actions must be an array.");
    var intervals = new List<(int Start, int End)>();
    foreach (var action in actions.EnumerateArray())
    {
        var start = action.GetProperty("startTick").GetInt32();
        var end = action.GetProperty("endTick").GetInt32();
        if (start < 0 || end <= start || end > totalTicks) throw new InvalidDataException($"{name}: invalid action interval [{start},{end}).");
        foreach (var interval in intervals)
            if (start < interval.End && end > interval.Start) throw new InvalidDataException($"{name}: overlapping action intervals [{start},{end}) and [{interval.Start},{interval.End}).");
        intervals.Add((start, end));
        foreach (var key in new[] { "moveX", "moveY" })
        {
            if (!action.TryGetProperty(key, out var value)) continue;
            var component = value.GetSingle();
            if (!float.IsFinite(component) || component < -1f || component > 1f) throw new InvalidDataException($"{name}: {key} must be finite and in [-1,1].");
        }
    }
}

static PlayerCommand CommandAt(JsonElement actions, int tick)
{
    if (actions.ValueKind != JsonValueKind.Array) return PlayerCommand.None;
    foreach (var action in actions.EnumerateArray())
    {
        var start = action.GetProperty("startTick").GetInt32();
        var end = action.GetProperty("endTick").GetInt32();
        if (tick < start || tick >= end) continue;
        var moveX = action.TryGetProperty("moveX", out var x) ? x.GetSingle() : 0f;
        var moveY = action.TryGetProperty("moveY", out var y) ? y.GetSingle() : 0f;
        return new PlayerCommand
        {
            Move = new Vector2(moveX, moveY),
            Sprint = ReadBool(action, "sprint"), Pass = ReadBool(action, "pass"),
            Shoot = ReadBool(action, "shoot"), Through = ReadBool(action, "through"),
            Tackle = ReadBool(action, "tackle"), Shield = ReadBool(action, "shield"),
            Dribble = ReadBool(action, "dribble"), Charge = action.TryGetProperty("charge", out var charge) ? charge.GetSingle() : 0f
        };
    }
    return PlayerCommand.None;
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

sealed record InputSample(int Tick, int ControlledPlayer, float MoveX, float MoveY, bool Sprint, bool Pass, bool Shoot, bool Through, bool Tackle, bool Shield, bool Dribble);
sealed record PlayerTelemetry(int Index, int Team, string Role, float X, float Y, float Z, float VelocityX, float VelocityY, float VelocityZ, float FacingX, float FacingY, float FacingZ, float AnimationPhase, float Stamina, string Action);
sealed record TelemetrySample(int Tick, float MatchClock, string Phase, int BallOwner, int PossessionTeam, float BallX, float BallY, float BallZ, int HomeScore, int AwayScore, int HomeShots, int AwayShots, float HomePossessionSeconds, float AwayPossessionSeconds, int HomePasses, int AwayPasses, int HomeFouls, int AwayFouls, PlayerTelemetry[] Players);
sealed record AuthoritativeTick(int Tick, float MatchClock, string Phase, int BallOwner, int PossessionTeam, float BallX, float BallY, float BallZ, int HomeScore, int AwayScore, PlayerTelemetry[] Players, string[] EventKinds);
sealed record RunResult(string Hash, string Snapshot, int Ticks, int PlayerCount, bool Finite,
    int PossessionAcquisitions, int OwnerChanges, string[] EventKinds, List<InputSample> Inputs, List<TelemetrySample> Telemetry, List<AuthoritativeTick> AuthoritativeTicks, bool Passed);
