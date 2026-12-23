// #758 "he floats to the ball without running": drives the real MotionDriver headless over AI matches and counts the
// time a player travels at pace on a pose that is not moving, and what the block of a cross looks like.
//   dotnet run -c Release --project Tools/ReceiverProbe -- [matches 6] [seconds 300]      (run from arena-fc/)
using ArenaFC.Core;
using ArenaFC.GodotGame;

int matches = args.Length > 0 ? int.Parse(args[0]) : 6, seconds = args.Length > 1 ? int.Parse(args[1]) : 300;
long recv = 0, recvFrozen = 0, other = 0, otherFrozen = 0; int passes = 0, floated = 0;
int blocks = 0, corners = 0, blockBackward = 0; var bodyGap = new List<float>(); int through = 0;
for (int m = 0; m < matches; m++)
{
    var e = new MatchEngine(new MatchOptions { TeamSize = 11, Seed = 2075 + m, TimeSpeed = 7.5f, Pace = PaceProfile.Fc25 });
    var S = e.State; var md = new MotionDriver();
    if (!md.LoadManifest(File.ReadAllText("Data/clips/clip_manifest.json"))) throw new Exception("no clips");
    md.LoadFeatures(File.ReadAllText("Data/clips/motion_features.json"), "");
    md.EnsureCapacity(S.Players.Length);
    var last = new (string Clip, float Phase, int Same)[S.Players.Length];
    int recvNow = -1, worst = 0, seen = 0; System.Numerics.Vector3 pre = default;
    for (int i = 0; i < seconds * 60; i++)
    {
        S.Controlled = -1; pre = S.Ball.Vel; e.Step(1f / 60f, PlayerCommand.None);
        var b = S.Ball;
        for (; seen < e.Events.Count; seen++)
            if (e.Events[seen].Text.EndsWith("blocks the cross!"))
            {
                blocks++; var d = S.Players[b.LastTouch]; var f = S.Players[b.PassFrom];
                float gap = Mx.FlatDist(d.Pos, b.Pos); bodyGap.Add(gap);
                if (System.Numerics.Vector3.Dot(Mx.FlatDir(b.Pos, f.Pos), Mx.Norm(Mx.Flat(b.Vel))) > .6f && Mx.FlatDist(f.Pos, b.Pos) < 2.5f) through++;
            }
        if (b.PassReceiver != recvNow) { if (recvNow >= 0) { passes++; if (worst >= 18) floated++; } recvNow = b.PassReceiver; worst = 0; }
        for (int k = 0; k < S.Players.Length; k++)
        {
            var p = S.Players[k]; e.LastActionContracts.TryGetValue(k, out var c);
            var st = md.UpdatePlayer(k, p, b, b.Owner == k, e.CurrentTick, c)!;
            bool same = st.RenderClipId == last[k].Clip && MathF.Abs(st.RenderPhase - last[k].Phase) < 1e-5f;
            last[k] = (st.RenderClipId, st.RenderPhase, same ? last[k].Same + 1 : 0);
            if (S.Phase != Phase.Play || p.SentOff || p.ActionTimer > 0f || Mx.Flat(p.Vel).Length() < 2f) continue;
            bool isR = b.Owner < 0 && b.PassReceiver == k;
            if (isR) { recv++; if (same) { recvFrozen++; worst = Math.Max(worst, last[k].Same); } }
            else { other++; if (same) otherFrozen++; }
        }
    }
    corners += S.Corners[0] + S.Corners[1];
}
Console.WriteLine($"receivers on the move: frozen pose {recvFrozen / (double)Math.Max(1, recv):P1} of the time; everyone else {otherFrozen / (double)other:P2}");
Console.WriteLine($"passes {passes}, receiver floated 0.3 s or more in {floated} ({floated / (double)Math.Max(1, passes):P0})");
bodyGap.Sort();
Console.WriteLine($"blocked crosses {blocks}: defender to ball median {(blocks > 0 ? bodyGap[blocks / 2] : 0):0.00} m, max {(blocks > 0 ? bodyGap[^1] : 0):0.00} m; ball sent back through the passer {through}; corners {corners}");
namespace Godot { static class GD { public static void PushWarning(string s) => Console.WriteLine("warn " + s); } }
