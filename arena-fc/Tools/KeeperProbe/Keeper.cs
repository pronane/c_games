// #758 what a keeper does with the ball in his hands, from engine truth (all 22 AI): how close an opponent is when he
// lets it go, who gets it next, and whether it ends in his own net.
//   dotnet run -c Release --project Tools/KeeperProbe -- [--matches 24] [--seconds 600] [--seed 61000]
using ArenaFC.Core;

int matches = Arg("--matches", 24), seconds = Arg("--seconds", 600), seed0 = Arg("--seed", 61000);
const float dt = 1f / 60f;
var rel = new List<(float Opp, float Hold, string To, bool Conceded)>();
int goals = 0;
for (int m = 0; m < matches; m++)
{
    var e = new MatchEngine(new MatchOptions { TeamSize = 11, Seed = seed0 + m, HalfMinutes = 45, TimeSpeed = 7.5f, Pace = PaceProfile.Fc25 });
    var S = e.State; var b = S.Ball;
    int held = -1, heldFrom = 0; float opp = 0;
    var open = new List<(int Team, int Tick, float Opp, float Hold, string To, int Against)>();
    for (int i = 0; i < seconds * 60; i++)
    {
        S.Controlled = -1;
        e.Step(dt, PlayerCommand.None);
        int own = b.Owner;
        bool inHand = S.Phase == Phase.Play && own >= 0 && S.Players[own].IsKeeper && !S.Players[own].MustPlayBall;
        if (inHand)
        {
            if (held != own) { held = own; heldFrom = i; }
            opp = S.Players.Where(q => q.Team != S.Players[own].Team && !q.SentOff).Min(q => Mx.FlatDist(q.Pos, S.Players[own].Pos));
        }
        else if (held >= 0)
        {
            int team = S.Players[held].Team;
            if (S.Phase == Phase.Play) open.Add((team, i, opp, (i - heldFrom) * dt, "", S.Score[1 - team]));
            held = -1;
        }
        for (int k = open.Count - 1; k >= 0; k--)
        {
            var o = open[k];
            if (o.To == "")
            {
                if (own >= 0) o.To = S.Players[own].Team == o.Team ? "mate" : "opponent";
                else if (S.Shots[1 - o.Team] > 0 && b.LastTouch >= 0 && S.Players[b.LastTouch].Team != o.Team) o.To = "opponent";
                else if (S.Phase != Phase.Play) o.To = "out";
                open[k] = o;
            }
            bool conceded = S.Score[1 - o.Team] > o.Against;
            if (conceded || (i - o.Tick) * dt > 8f) { rel.Add((o.Opp, o.Hold, o.To, conceded)); open.RemoveAt(k); }
        }
    }
    goals += S.Score[0] + S.Score[1];
}
double mins = matches * seconds / 60.0;
Console.WriteLine($"{matches} x {seconds} s: {rel.Count} keeper releases ({rel.Count / mins:0.00}/min), goals {goals}");
Line("all", rel);
foreach (var (lo, hi) in new[] { (0f, 3f), (3f, 6f), (6f, 10f), (10f, 99f) }) Line($"nearest opponent {lo}-{hi} m", rel.Where(r => r.Opp >= lo && r.Opp < hi).ToList());

void Line(string name, List<(float Opp, float Hold, string To, bool Conceded)> r)
{
    if (r.Count == 0) { Console.WriteLine($"  {name,-28} none"); return; }
    var h = r.Select(x => x.Hold).OrderBy(x => x).ToArray();
    Console.WriteLine($"  {name,-28} n {r.Count,4}  to an opponent {r.Count(x => x.To == "opponent") / (double)r.Count,5:P0}  goal against in 8 s {r.Count(x => x.Conceded),3} ({r.Count(x => x.Conceded) / (double)r.Count:P1})  held median {h[h.Length / 2]:0.0} s, max {h[^1]:0.0} s");
}

int Arg(string name, int def)
{
    int i = Array.IndexOf(args, name);
    return i >= 0 && i + 1 < args.Length && int.TryParse(args[i + 1], out var v) ? v : def;
}
