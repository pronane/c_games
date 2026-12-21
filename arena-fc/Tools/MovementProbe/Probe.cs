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
for (int m = 0; m < matches; m++)
{
    var e = new MatchEngine(new MatchOptions
    {
        TeamSize = 11, Seed = 61000 + m, HalfMinutes = 45,
        TimeSpeed = pace == "real" ? 1f : 7.5f,
        Pace = pace == "real" ? PaceProfile.RealFootball : PaceProfile.Fc25,
    });
    var frames = new List<object>();
    double t = 0, nextSample = 0;
    const float dt = 1f / 60f;
    while (t < seconds)
    {
        e.Step(dt, PlayerCommand.None);
        t += dt;
        if (t + 1e-6 < nextSample) continue;
        nextSample += .04;
        var pts = e.State.Players.Select(p => new object[]
        {
            Math.Round(p.Pos.X + Mx.HalfLength, 3), Math.Round(p.Pos.Z + Mx.HalfWidth, 3), p.Team, false,
        }).ToArray();
        frames.Add(new object[] { Math.Round(t, 3), pts, false });
    }
    runs.Add(new { seed = 61000 + m, frames });
}
File.WriteAllText(outPath, JsonSerializer.Serialize(new { pace, hz = 25, runs }));
Console.WriteLine($"wrote {outPath}: {matches} x {seconds} s, pace {pace}");

int Arg(string name, int def)
{
    int i = Array.IndexOf(args, name);
    return i >= 0 && i + 1 < args.Length && int.TryParse(args[i + 1], out var v) ? v : def;
}
