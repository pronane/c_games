// Stage 3 (movement): every player's position at 25 Hz of real time from AI v AI matches, in the shape the
// footage radar tracker reads (Tools/footage_movement.py --arena), so Arena FC and the FC 25 / eFootball
// references go through identical measurement code.
//
//   dotnet run -c Release --project Tools/MovementProbe -- out.json [--matches 3] [--seconds 300] [--pace fc25|real]
using System.Text.Json;
using ArenaFC.Core;

string outPath = args.Length > 0 && !args[0].StartsWith("--") ? args[0] : "movement_probe.json";
int matches = Arg("--matches", 3), seconds = Arg("--seconds", 300);
int pi = Array.IndexOf(args, "--pace");
string pace = pi >= 0 && pi + 1 < args.Length ? args[pi + 1] : "fc25";
var runs = new List<object>();
bool why = args.Contains("--why");
var whyCount = new Dictionary<string, double>();
for (int m = 0; m < matches; m++)
{
    var e = new MatchEngine(new MatchOptions
    {
        TeamSize = 11, Seed = 61000 + m, HalfMinutes = 45,
        TimeSpeed = pace == "real" ? 1f : 7.5f,
        Pace = pace == "real" ? PaceProfile.RealFootball : PaceProfile.Fc25,
    });
    var frames = new List<object>();
    int prevOwn = e.State.Ball.Owner; System.Numerics.Vector3 rel = default; string relKind = ""; MatchEvent? lastSeen = null;
    double t = 0, nextSample = 0;
    const float dt = 1f / 60f;
    while (t < seconds)
    {
        e.State.Controlled = -1;             // all 22 AI, as the gameplay benchmark runs (a human slot left idle stands still)
        e.Step(dt, PlayerCommand.None);
        t += dt;
        if (why)
        {
            var ev = e.Events.Count > 0 ? e.Events[^1] : null;
            if (ev != null && !ReferenceEquals(ev, lastSeen)) { lastSeen = ev; if (ev.Kind != EventKind.Info) relKind = ev.Kind + ": " + System.Text.RegularExpressions.Regex.Replace(ev.Text, "[A-Z][A-Z.'-]+ ?", "").Trim(); }
            int ownNow = e.State.Ball.Owner;
            if (prevOwn >= 0 && ownNow < 0) rel = e.State.Ball.Pos;
            if (prevOwn < 0 && ownNow >= 0 && rel != default)
            {
                float dd = Mx.FlatDist(rel, e.State.Ball.Pos);
                string band = dd > 30f ? ">30" : dd > 15f ? "15-30" : "<15";
                string key = band + "  " + relKind;
                whyCount[key] = whyCount.GetValueOrDefault(key) + 1;
                rel = default;
            }
            prevOwn = ownNow;
        }
        if (t + 1e-6 < nextSample) continue;
        nextSample += .04;
        var pts = e.State.Players.Select(p => new object[]
        {
            Math.Round(p.Pos.X + Mx.HalfLength, 3), Math.Round(p.Pos.Z + Mx.HalfWidth, 3), p.Team, false,
        }).ToList();
        // the ball, as the radar draws it, and who really has it (for checking the radar's possession read)
        pts.Add(new object[] { Math.Round(e.State.Ball.Pos.X + Mx.HalfLength, 3), Math.Round(e.State.Ball.Pos.Z + Mx.HalfWidth, 3), -1, true });
        int own = e.State.Ball.Owner;
        int ownerTeam = own >= 0 && e.State.Phase == Phase.Play ? e.State.Players[own].Team : -1;
        frames.Add(new object[] { Math.Round(t, 3), pts.ToArray(), false, ownerTeam });
    }
    int passes = e.Events.Count(ev => ev.Kind == EventKind.Pass), shots = e.Events.Count(ev => ev.Kind == EventKind.Shot);
    Console.WriteLine($"run {m}: {passes} pass events, State.Passes {e.State.Passes[0] + e.State.Passes[1]}, {shots} shots in {seconds} s real ({e.State.Clock / 60f:0.0} match minutes)");
    runs.Add(new { seed = 61000 + m, frames, passes, shots });
}
File.WriteAllText(outPath, JsonSerializer.Serialize(new { pace, hz = 25, runs }));
if (why)
{
    double tot = whyCount.Values.Sum();
    foreach (var kv in whyCount.OrderByDescending(k => k.Value).Take(30)) Console.WriteLine($"  {kv.Value,5} {kv.Value / tot,6:P1}  {kv.Key}");
}
Console.WriteLine($"wrote {outPath}: {matches} x {seconds} s, pace {pace}");

int Arg(string name, int def)
{
    int i = Array.IndexOf(args, name);
    return i >= 0 && i + 1 < args.Length && int.TryParse(args[i + 1], out var v) ? v : def;
}
