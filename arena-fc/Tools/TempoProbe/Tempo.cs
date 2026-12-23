// #738 tempo: where a match's time goes and what every ball release really was, from engine truth (all 22 AI).
//   dotnet run -c Release --project Tools/TempoProbe -- [--matches 6] [--seconds 600] [--seed 61000]
//   --set Name=value overrides a public static (non-const) float on MatchEngine while tuning
using System.Numerics;
using ArenaFC.Core;

int matches = Arg("--matches", 6), seconds = Arg("--seconds", 600), seed0 = Arg("--seed", 61000);
const float dt = 1f / 60f;
for (int i = 0; i + 1 < args.Length; i++)
    if (args[i] == "--set") { var kv = args[i + 1].Split('='); typeof(MatchEngine).GetField(kv[0])!.SetValue(null, float.Parse(kv[1], System.Globalization.CultureInfo.InvariantCulture)); }
var speeds = new List<(float Dist, float Secs)>(); int shots = 0, goals = 0, passesT = 0, tackles = 0;
var budget = new Dictionary<string, int>();
var rel = new List<(string Kind, string End, float Dist, float Air)>();
var holds = new List<(float Secs, string How, bool Restart)>();
int flightsPlay = 0, flightsDead = 0, flightsCarried = 0, ticks = 0, playTicks = 0;
for (int m = 0; m < matches; m++)
{
    var e = new MatchEngine(new MatchOptions { TeamSize = 11, Seed = seed0 + m, HalfMinutes = 45, TimeSpeed = 7.5f, Pace = PaceProfile.Fc25 });
    var S = e.State; var b = S.Ball;
    int prevOwn = b.Owner, relBy = -1, relTeam = -1; string relKind = ""; Vector3 relPos = default; int relTick = 0, holdStart = 0; bool holdRestart = false;
    Vector3 last = b.Pos, fStart = default; int fTicks = 0, fOwned = 0; bool fPlay = false;
    for (int i = 0; i < seconds * 60; i++)
    {
        S.Controlled = -1;
        int heavy0 = e.HeavyTouchLosses, pass0 = S.Passes[0] + S.Passes[1], shot0 = S.Shots[0] + S.Shots[1], ev0 = e.Events.Count;
        var evLast = ev0 > 0 ? e.Events[^1] : null;
        e.Step(dt, PlayerCommand.None);
        ticks++;
        bool play = S.Phase == Phase.Play; if (play) playTicks++;
        int own = b.Owner;
        string st = !play ? "dead: " + S.Phase
            : own >= 0 ? (S.Players[own].MustPlayBall ? "restart taker on ball" : S.Players[own].IsKeeper ? "keeper holding" : "carried")
            : b.PassReceiver >= 0 ? "pass travelling" : "loose";
        budget[st] = budget.GetValueOrDefault(st) + 1;

        // ball flights, the footage tool's definition: > 7 m/s for >= .24 s over > 6 m
        var d = b.Pos - last; d.Y = 0; float v = d.Length() / dt; last = b.Pos;
        if (v > 7f && v < 60f) { if (fTicks == 0) { fStart = b.Pos; fOwned = 0; fPlay = play; } fTicks++; if (own >= 0) fOwned++; }
        else if (fTicks > 0)
        {
            var fd = b.Pos - fStart; fd.Y = 0;
            if (fTicks * dt >= .24f && fd.Length() > 6f && fOwned <= fTicks / 2) speeds.Add((fd.Length(), fTicks * dt));
            if (fTicks * dt >= .24f && fd.Length() > 6f) { if (fOwned > fTicks / 2) flightsCarried++; else if (fPlay) flightsPlay++; else flightsDead++; }
            fTicks = 0;
        }

        if (own != prevOwn)
        {
            if (prevOwn >= 0)
            {
                var pl = S.Players[prevOwn];
                string how = e.HeavyTouchLosses > heavy0 ? "heavy touch" : S.Passes[0] + S.Passes[1] > pass0 ? "pass"
                    : S.Shots[0] + S.Shots[1] > shot0 || (b.PassFrom == prevOwn && own < 0 && b.PassReceiver < 0) ? "shot/clear" : "";
                if (how == "")
                {
                    var ev = e.Events.Count > 0 ? e.Events[^1] : null;
                    how = ev != null && !ReferenceEquals(ev, evLast) ? "event " + ev.Kind : own >= 0 ? "direct swap" : "other";
                }
                if (play) holds.Add(((i - holdStart) * dt, how, holdRestart));
                relBy = prevOwn; relTeam = pl.Team; relKind = holdRestart && how == "pass" ? "restart pass" : how; relPos = b.Pos; relTick = i;
            }
            if (own >= 0)
            {
                if (relBy >= 0 && play)
                    rel.Add((relKind, own == relBy ? "self" : S.Players[own].Team == relTeam ? "mate" : "opponent", Mx.FlatDist(relPos, b.Pos), (i - relTick) * dt));
                holdStart = i; holdRestart = S.Players[own].MustPlayBall; relBy = -1;
            }
            prevOwn = own;
        }
        if (own >= 0 && S.Players[own].MustPlayBall) holdRestart = true;
        if (!play) relBy = -1;
    }
    passesT += S.Passes[0] + S.Passes[1]; shots += S.Shots[0] + S.Shots[1]; goals += S.Score[0] + S.Score[1];
}
foreach (var (lo, hi) in new[] { (6f, 10f), (10f, 15f), (15f, 20f), (20f, 30f), (30f, 99f) })
{
    var v = speeds.Where(x => x.Dist >= lo && x.Dist < hi).Select(x => x.Dist / x.Secs).OrderBy(x => x).ToArray();
    if (v.Length > 0) Console.WriteLine($"SPEED {lo}-{hi} m: {v[v.Length / 2]:0.0} m/s  ({v.Length / (double)speeds.Count:P0})");
}
{
    var g = rel.Where(r => r.Kind == "pass" && r.End != "self").ToArray();
    Console.WriteLine($"PASS completed {g.Count(r => r.End == "mate") / (double)g.Length:P1} of {g.Length}; passes {passesT} shots {shots} goals {goals}");
}
double mins = ticks * dt / 60, pmins = playTicks * dt / 60;
Console.WriteLine($"{matches} x {seconds} s: {mins:0.0} min, Phase.Play {pmins:0.0} min");
foreach (var kv in budget.OrderByDescending(k => k.Value)) Console.WriteLine($"  {kv.Value / (double)ticks,6:P1}  {kv.Key}");
Console.WriteLine($"flights/min: {(flightsPlay + flightsDead + flightsCarried) / mins:0.0} of all time; struck in play {flightsPlay / pmins:0.0} per play minute; carried at pace {flightsCarried / pmins:0.0}; dead {flightsDead}");
Console.WriteLine("releases by kind -> who gets it (n, median m, share < 3 m, < 6 m, median s in flight)");
foreach (var g in rel.GroupBy(r => (r.Kind, r.End)).OrderByDescending(g => g.Count()).Take(18))
{
    var ds = g.Select(x => x.Dist).OrderBy(x => x).ToArray(); var a = g.Select(x => x.Air).OrderBy(x => x).ToArray();
    Console.WriteLine($"  {g.Count(),5}  {g.Key.Kind,-16} -> {g.Key.End,-9} {ds[ds.Length / 2],5:0.0} m  {ds.Count(x => x < 3) / (double)ds.Length,5:P0} {ds.Count(x => x < 6) / (double)ds.Length,5:P0}  {a[a.Length / 2]:0.00} s");
}
Console.WriteLine("holds by how they ended (n, median s, p75, mean, total share of play)");
foreach (var g in holds.GroupBy(h => (h.Restart ? "restart " : "open ") + h.How).OrderByDescending(g => g.Count()).Take(12))
{
    var s = g.Select(x => x.Secs).OrderBy(x => x).ToArray();
    Console.WriteLine($"  {s.Length,5}  {g.Key,-22} {s[s.Length / 2]:0.00}  {s[s.Length * 3 / 4]:0.00}  {s.Average():0.00}  {s.Sum() / 60 / pmins:P1}");
}

int Arg(string name, int def)
{
    int i = Array.IndexOf(args, name);
    return i >= 0 && i + 1 < args.Length && int.TryParse(args[i + 1], out var v) ? v : def;
}
