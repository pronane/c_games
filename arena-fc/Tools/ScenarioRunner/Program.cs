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

        var first = Run(name, seed, teamSize, duration, timeSpeed, expectedPlayers);
        var second = Run(name, seed, teamSize, duration, timeSpeed, expectedPlayers);
        var stateEqual = first.Snapshot == second.Snapshot;
        var eventEqual = first.EventKinds.SequenceEqual(second.EventKinds);
        var deterministic = stateEqual && eventEqual;
        var firstDifference = stateEqual ? -1 : FirstDifference(first.Snapshot, second.Snapshot);
        var passed = first.Passed && second.Passed && deterministic;
        failed |= !passed;
        results.Add(new
        {
            name, seed, teamSize, durationSeconds = duration, timeSpeed,
            passed, deterministic, firstDifference,
            firstRun = new { first.Hash, first.Ticks, first.PlayerCount, first.Finite, first.PossessionAcquisitions, first.OwnerChanges, first.EventKinds },
            repeatRun = new { second.Hash, second.Ticks, second.PlayerCount, second.Finite, second.PossessionAcquisitions, second.OwnerChanges, second.EventKinds },
            assertions = new[]
            {
                new { name = "expected-player-count", passed = first.PlayerCount == expectedPlayers },
                new { name = "finite-authoritative-state", passed = first.Finite },
                new { name = "repeat-state-hash", passed = deterministic },
                new { name = "repeat-event-sequence", passed = first.EventKinds.SequenceEqual(second.EventKinds) }
            }
        });
        Console.WriteLine($"{(passed ? "PASS" : "FAIL")} {name}: first={first.Hash[..12]} repeat={second.Hash[..12]} finite={first.Finite}/{second.Finite} players={first.PlayerCount}/{second.PlayerCount} events={first.EventKinds.Length}/{second.EventKinds.Length} firstDiff={firstDifference}");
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

static RunResult Run(string name, int seed, int teamSize, float duration, float timeSpeed, int expectedPlayers)
{
    var engine = new MatchEngine(new MatchOptions { Seed = seed, TeamSize = teamSize, TimeSpeed = timeSpeed });
    var finite = engine.State.Players.Length == expectedPlayers;
    var previousOwner = engine.State.Ball.Owner;
    var acquisitions = 0;
    var ownerChanges = 0;
    var ticks = (int)Math.Ceiling(duration / MatchEngine.Dt);
    for (var i = 0; i < ticks; i++)
    {
        engine.Step(MatchEngine.Dt, PlayerCommand.None);
        finite &= IsFinite(engine.State.Ball.Pos) && IsFinite(engine.State.Ball.Vel)
            && engine.State.Players.All(p => IsFinite(p.Pos) && IsFinite(p.Vel));
        var owner = engine.State.Ball.Owner;
        if (previousOwner < 0 && owner >= 0) acquisitions++;
        if (previousOwner >= 0 && owner >= 0 && previousOwner != owner) ownerChanges++;
        previousOwner = owner;
        if (!finite) break;
    }

    // Include the complete public authoritative state and event stream in the hash.
    // JSON's default number handling rejects NaN/Infinity, so non-finite state fails closed.
    var snapshot = JsonSerializer.Serialize(new { engine.State, Events = engine.Events }, new JsonSerializerOptions { IncludeFields = true });
    var hash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(snapshot))).ToLowerInvariant();
    var eventKinds = engine.Events.Select(e => e.Kind.ToString()).ToArray();
    return new RunResult(hash, snapshot, ticks, engine.State.Players.Length, finite, acquisitions, ownerChanges, eventKinds, finite);
}

static int FirstDifference(string a, string b)
{
    var limit = Math.Min(a.Length, b.Length);
    for (var i = 0; i < limit; i++) if (a[i] != b[i]) return i;
    return a.Length == b.Length ? -1 : limit;
}

static bool IsFinite(Vector3 v) => float.IsFinite(v.X) && float.IsFinite(v.Y) && float.IsFinite(v.Z);

sealed record RunResult(string Hash, string Snapshot, int Ticks, int PlayerCount, bool Finite,
    int PossessionAcquisitions, int OwnerChanges, string[] EventKinds, bool Passed);
