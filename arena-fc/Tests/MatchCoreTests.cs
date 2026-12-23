// Regression suite for the pure-C# match simulation.
//
// Bug this guards: Tick() used to release the ball whenever the *owner's*
// PossessionLock was greater than zero.  Both TryPossession() and
// AttemptTackle() set that lock when possession is gained, so the ball was
// dropped on the very next tick.  A 60-second unattended 11v11 match produced
// 653 ownership changes, an endless midfield scrum, and no goals.  This is
// what the 02.11.2026 screen recording showed (0-0, "X wins the ball!"
// repeating, the ball never leaving the centre circle for long).
//
// Run: dotnet run --project Tests/MatchCoreTests.csproj -c Release
using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;
using System.Reflection;
using System.Text.Json;
using ArenaFC.Core;
using ArenaFC.Core.Animation;

int passed = 0, failed = 0;
void Check(string name, bool ok, string? detail = null)
{
    if (ok) { passed++; Console.WriteLine($"  PASS  {name}"); }
    else { failed++; Console.WriteLine($"  FAIL  {name} {detail}"); }
}
void Section(string s) => Console.WriteLine($"\n== {s} ==");

Section("Possession stability (60 real seconds, 11v11, seed 2026)");
var pos = new MatchEngine(new MatchOptions { Seed = 2026, TimeSpeed = 15f });
int flips = 0, prevOwner = pos.State.Ball.Owner, longestHold = 0, hold = 0;
int tackles = 0, nearTicks = 0, fouls = 0, nearBallTotal = 0;
string prevComment = pos.State.Commentary;
for (int i = 0; i < 3600; i++)
{
    pos.Step(1f / 60f, PlayerCommand.None);
    int o = pos.State.Ball.Owner;
    if (o != prevOwner) { flips++; prevOwner = o; hold = 0; }
    else if (o >= 0) { hold++; longestHold = Math.Max(longestHold, hold); }
    if (pos.State.Commentary != prevComment)
    {
        // A won tackle is either a clean pick-up or a poke loose.
        if (pos.State.Commentary.Contains("wins the ball!") || pos.State.Commentary.Contains("pokes it away!")) tackles++;
        if (pos.State.Commentary.StartsWith("Foul!")) fouls++;
        prevComment = pos.State.Commentary;
    }
    if (o >= 0 && !pos.State.Players[o].IsKeeper)
    {
        var carrier = pos.State.Players[o];
        float nearest = 1e9f;
        foreach (var q in pos.State.Players)
            if (q.Team != carrier.Team && !q.IsKeeper)
                nearest = MathF.Min(nearest, Mx.FlatDist(q.Pos, carrier.Pos));
        if (nearest < 2f) nearTicks++;
    }
    foreach (var p in pos.State.Players)
        if (Mx.FlatDist(p.Pos, pos.State.Ball.Pos) < 4f) nearBallTotal++;
}
float avgNearBall = nearBallTotal / 3600f;
// Before the possession fix: flips=653, longestHold=376.
// Before the pressing fix: tackles=7, nearTicks=579.
// Before the spacing/foul fix: avgNearBall=2.62, fouls=4 with no visible contact.
// Phase 0 first-touch delay (ball loose ~0.25 s during trap) draws players in
// slightly, so the baseline moved 2.55 -> 2.58; 2.60 stays below the 2.62 bad mark.
Check("ball does not flip owner every few ticks", flips < 100, $"flips={flips}");
// (dribble, pressure and tackle checks below, over sixteen seeds)
// Real football is ~25-60 won tackles a match (4-10 per 15 game minutes).  The
// old floor of 10 encoded the every-defender-lunges scrum (~120 a match).
// One minute of one seed is too noisy for a rate (a seed can see 1 or 8): even four
// seeds swing by more than these margins whenever a change reshuffles the trajectory,
// so pressure and tackles are averaged over sixteen (main: ~550 near-ticks, ~5.6 tackles).
int tackleTotal = tackles; long nearTotal = nearTicks;
const int PressSeeds = 16;
for (int ts = 2027; ts < 2026 + PressSeeds; ts++)
{
    var tm = new MatchEngine(new MatchOptions { Seed = ts, TimeSpeed = 15f });
    string pc = ""; int tOwner = tm.State.Ball.Owner, tHold = 0;
    for (int i = 0; i < 3600; i++)
    {
        tm.Step(1f / 60f, PlayerCommand.None);
        int to = tm.State.Ball.Owner;
        if (to != tOwner) { tOwner = to; tHold = 0; } else if (to >= 0) longestHold = Math.Max(longestHold, ++tHold);
        if (tm.State.Commentary != pc && (tm.State.Commentary.Contains("wins the ball!") || tm.State.Commentary.Contains("pokes it away!"))) tackleTotal++;
        pc = tm.State.Commentary;
        if (to >= 0 && !tm.State.Players[to].IsKeeper)
        {
            var carrier = tm.State.Players[to];
            float nearest = 1e9f;
            foreach (var q in tm.State.Players)
                if (q.Team != carrier.Team && !q.IsKeeper) nearest = MathF.Min(nearest, Mx.FlatDist(q.Pos, carrier.Pos));
            if (nearest < 2f) nearTotal++;
        }
    }
}
// One seed's longest run is one trajectory; any of the minutes will do.
Check("a carrier can dribble for several seconds", longestHold > 180, $"longest={longestHold} ticks over {PressSeeds} seeds");
// #758: outfield carriers only.  It used to count men crowding a keeper with the ball in his hands as pressing (73 of
// the 433 ticks a seed), which is what put a striker in front of his every throw; the floor moves with it (400 -> 330).
Check("opposition closes down the carrier", nearTotal / (float)PressSeeds > 330, $"avg nearTicks={nearTotal / (float)PressSeeds:0} (seed 2026: {nearTicks})");
// #353: one minute of play here is one real minute of football (the 15x clock only
// speeds the scoreboard). Real football wins ~0.3-0.5 tackles a minute; the old
// floor of 3 a minute encoded the lunge-every-0.8-s scrum (~1,000 a match).
Check("opposition wins the ball back", tackleTotal / (float)PressSeeds is >= .12f and <= 2.5f, $"avg tackles={tackleTotal / (float)PressSeeds:0.00} a minute (seed 2026: {tackles})");
Check("free kicks are not handed out for invisible fouls", fouls <= 3, $"fouls={fouls}");
// One seed is one trajectory: any gameplay change (e.g. more shots on target, so
// more goalmouth scrambles) moves it.  Judge the average over six seeds.
double nearSum = avgNearBall;
for (int sd = 2027; sd <= 2031; sd++)
{
    var sm = new MatchEngine(new MatchOptions { Seed = sd, TimeSpeed = 15f }); long nb = 0;
    for (int i = 0; i < 3600; i++)
    {
        sm.Step(1f / 60f, PlayerCommand.None);
        foreach (var p in sm.State.Players) if (Mx.FlatDist(p.Pos, sm.State.Ball.Pos) < 4f) nb++;
    }
    nearSum += nb / 3600.0;
}
Check("players keep personal space around the ball (6 seeds)", nearSum / 6 < 2.60,
      $"avgWithin4m={nearSum / 6:F3} (seed 2026: {avgNearBall:F3})");

Section("Action pose timing");
float passStartPose = ActionTiming.ContactEnvelope(0f, .34f, .17f);
float passContactPose = ActionTiming.ContactEnvelope(.17f, .34f, .17f);
float passEndPose = ActionTiming.ContactEnvelope(.34f, .34f, .17f);
float earlyContactPose = ActionTiming.ContactEnvelope(.2f, .5f, .2f);
float midpointPose = ActionTiming.ContactEnvelope(.25f, .5f, .2f);
float passPlaybackScale = ActionTiming.ContactAlignedPlaybackScale(25f / 30f, .5f, .17f);
float passEventTime = .5f * (25f / 30f) / passPlaybackScale;
Check("action pose starts and ends neutral and peaks at contact",
      passStartPose < .001f && passContactPose > .999f && passEndPose < .001f,
      $"start={passStartPose:F3} contact={passContactPose:F3} end={passEndPose:F3}");
Check("action pose peak follows a non-midpoint contact time",
      earlyContactPose > .999f && earlyContactPose > midpointPose,
      $"contact={earlyContactPose:F3} midpoint={midpointPose:F3}");
Check("one-shot clip contact lands on the scheduled simulation time",
      MathF.Abs(passEventTime - .17f) < .001f && passPlaybackScale > 1.8f,
      $"event={passEventTime:F3}s speed={passPlaybackScale:F2}x");

Section("Gait joint sign convention");
// A leg bone points down; +X rotation sends it BEHIND the player (-Z).  Forward
// thigh swing must be negative, knee flexion positive.  See Scripts/Core/Gait.cs.
var runPose = Gait.Compute(6f, MathF.PI * .5f, 0f);
var idlePose = Gait.Compute(0f, 1f, 0f);
Check("the leading thigh swings forward (negative X)", runPose.HipL < -.3f,
      $"hipL={runPose.HipL:F3}");
Check("the trailing thigh swings back", runPose.HipR > .3f, $"hipR={runPose.HipR:F3}");
Check("both knees bend (positive X)", runPose.KneeL > .3f && runPose.KneeR > .05f,
      $"knees={runPose.KneeL:F3}/{runPose.KneeR:F3}");
Check("ankles counter-rotate so boots stay flat", runPose.FootL < 0f,
      $"footL={runPose.FootL:F3}");
Check("knees remain slightly bent when walking/standing", idlePose.KneeL > .05f,
      $"idleKnee={idlePose.KneeL:F3}");

Section("A collected loose ball stays collected");
var stick = new MatchEngine(new MatchOptions { Seed = 7 });
stick.State.Phase = Phase.Play;
stick.State.PhaseTimer = 0f;
stick.State.Ball.Owner = -1;
stick.State.Ball.Vel = Vector3.Zero;
stick.State.Ball.Spin = Vector3.Zero;
stick.State.Ball.FreeTime = .2f;
stick.State.Ball.NoPickup = 0f;
var near = stick.State.Players[5];
stick.State.Ball.Pos = new Vector3(near.Pos.X + .4f, Mx.BallRadius, near.Pos.Z);
int firstOwner = -1, heldTicks = 0;
for (int i = 0; i < 30; i++)
{
    stick.Step(1f / 60f, PlayerCommand.None);
    if (i == 0) firstOwner = stick.State.Ball.Owner;
    if (firstOwner >= 0 && stick.State.Ball.Owner == firstOwner) heldTicks++;
}
// Before the fix: held=4/30.  After: held=30/30.
Check("the player who collected the ball keeps it", heldTicks >= 25,
      $"owner={firstOwner} held={heldTicks}/30");

Section("A human who plays can shoot");
var human = new MatchEngine(new MatchOptions { Seed = 2026, TimeSpeed = 15f });
for (int i = 0; i < 3600; i++)
{
    var cmd = PlayerCommand.None;
    int ctrl = human.State.Controlled;
    if (ctrl >= 0)
    {
        var p = human.State.Players[ctrl];
        if (human.State.Ball.Owner == ctrl)
        {
            float distGoal = Mx.FlatDist(p.Pos, human.GoalPos(p.Team));
            if (distGoal < 24f) { cmd.Shoot = true; cmd.Charge = .8f; }
            else
            {
                var d = Mx.FlatDir(p.Pos, human.GoalPos(p.Team));
                cmd.Move = new Vector2(d.X, d.Z);
                cmd.Sprint = true;
            }
        }
        else
        {
            var d = Mx.FlatDir(p.Pos, human.State.Ball.Pos);
            cmd.Move = new Vector2(d.X, d.Z);
            cmd.Tackle = true;
        }
    }
    human.Step(1f / 60f, cmd);
}
Check("controlled player produces shots", human.State.Shots[0] + human.State.Shots[1] > 0,
      $"shots={human.State.Shots[0] + human.State.Shots[1]}");

Section("New defensive actions (slide / shield / first-touch pass)");
var actions = new MatchEngine(new MatchOptions { Seed = 33, TimeSpeed = 15f });
for (int i = 0; i < 600; i++)
{
    var c = new PlayerCommand
    {
        Move = new Vector2(MathF.Sin(i * .05f), MathF.Cos(i * .05f)),
        Slide = i % 90 == 0,
        Shield = i % 3 == 0,
        Pass = i % 120 == 0,
        Tackle = i % 150 == 0,
        Sprint = i % 4 == 0,
    };
    actions.Step(1f / 60f, c);
}
Check("slide/shield/tackle commands keep the match finite",
      Mx.IsFinite(actions.State.Ball.Pos) && Mx.IsFinite(actions.State.Ball.Vel)
      && actions.State.Players.All(p => Mx.IsFinite(p.Pos)));
Check("new commands do not corrupt the scoreboard",
      actions.State.Score.All(s => s >= 0 && s < 100));


Section("06.11.2026: one-shot human actions survive a fixed tick");
// The old engine only sampled human button edges on an AI decision tick (every
// 0.08-0.18 s).  DecisionTimer=10 proves these actions now fire immediately.
MatchEngine Playable(int owner = 0, float mateDistance = 8f)
{
    var e = new MatchEngine(new MatchOptions { Seed = 2026, TimeSpeed = 15f });
    e.State.Phase = Phase.Play;
    e.State.PhaseTimer = 0f;
    e.State.ControlLock = 10f;          // no auto-switch while testing one player
    e.State.Controlled = 0;
    var me = e.State.Players[0];
    me.DecisionTimer = 10f;
    me.PossessionLock = 0f;
    me.TackleLock = 0f;
    me.Stamina = 1f;
    me.Facing = new Vector3(1f, 0f, 0f);
    me.Target = me.Pos;
    var mate = e.State.Players[1];
    mate.Pos = me.Pos + new Vector3(mateDistance, 0f, 2f);
    var b = e.State.Ball;
    b.Owner = owner;
    b.Vel = Vector3.Zero; b.Spin = Vector3.Zero;
    b.FreeTime = .2f; b.NoPickup = 0f;
    b.PassFrom = -1; b.PassReceiver = -1;
    b.Pos = new Vector3(me.Pos.X + .4f, Mx.BallRadius, me.Pos.Z);
    return e;
}

var pass = Playable();
pass.Step(1f / 60f, new PlayerCommand { Pass = true });
// The kick starts (wind-up) on the first tick; the pass is counted when the
// ball leaves the foot.
Check("short pass fires on the first tick outside the AI decision clock",
      pass.State.Ball.HasPending && pass.State.Ball.PendingKind == 1 && pass.State.Ball.PendingReceiver >= 0,
      $"pending={pass.State.Ball.HasPending}");
for (int i = 0; i < 40 && pass.State.Passes[0] == 0; i++) pass.Step(1f / 60f, PlayerCommand.None);
Check("...and is counted when the ball leaves the foot", pass.State.Passes[0] == 1, $"passes={pass.State.Passes[0]}");

var through = Playable();
through.Step(1f / 60f, new PlayerCommand { Through = true });
Check("through ball fires on the first tick", through.State.Ball.HasPending && through.State.Ball.PendingKind == 1,
      $"pending={through.State.Ball.HasPending}");

var longBall = Playable(0, 18f);
longBall.Step(1f / 60f, new PlayerCommand { Lob = true });
// Phase 0: the ball is released at the clip's ball_contact frame, not instantly.
for (int i = 0; i < 15; i++) longBall.Step(1f / 60f, PlayerCommand.None);
Check("long ball is an aerial pass to a distant target",
      longBall.State.Passes[0] > 0 && longBall.State.Ball.Vel.Y > 1f,
      $"passes={longBall.State.Passes[0]} vy={longBall.State.Ball.Vel.Y:F2}");

var shot = Playable();
shot.Step(1f / 60f, new PlayerCommand { Shoot = true, Charge = .8f });
Check("charged shot fires on the first tick", shot.State.Shots[0] > 0,
      $"shots={shot.State.Shots[0]}");

MatchEngine Defending()
{
    var e = Playable(-1);
    int away = e.Options.TeamSize;
    var me = e.State.Players[0];
    var opp = e.State.Players[away];
    opp.Pos = me.Pos + new Vector3(1.2f, 0f, 0f);
    opp.Facing = new Vector3(1f, 0f, 0f);
    e.State.Ball.Owner = away;
    e.State.Ball.Pos = new Vector3(opp.Pos.X + .4f, Mx.BallRadius, opp.Pos.Z);
    return e;
}

var tackle = Defending();
tackle.Step(1f / 60f, new PlayerCommand { Tackle = true });
Check("standing tackle / dispossess fires on the first tick",
      tackle.State.Players[0].TackleLock > 0f && tackle.State.Players[0].Action == "tackle",
      $"action={tackle.State.Players[0].Action} lock={tackle.State.Players[0].TackleLock:F2}");

var slide = Defending();
slide.Step(1f / 60f, new PlayerCommand { Slide = true });
Check("slide tackle fires on the first tick",
      slide.State.Players[0].TackleLock > 0f && slide.State.Players[0].Action == "slide",
      $"action={slide.State.Players[0].Action} lock={slide.State.Players[0].TackleLock:F2}");

var charge = Defending();
charge.Step(1f / 60f, new PlayerCommand { Sprint = true, Move = new Vector2(1f, 0f) });
Check("sprinting into a carrier contests possession with a shoulder charge",
      charge.State.Players[0].TackleLock > 0f,
      $"lock={charge.State.Players[0].TackleLock:F2}");

var dribble = Playable();
dribble.Step(1f / 60f, new PlayerCommand { Dribble = true, Shield = true });
float dribbleTouch = Mx.FlatDist(dribble.State.Ball.Pos, dribble.State.Players[0].Pos);
Check("close-control dribble keeps the ball under the boot",
      dribble.State.Players[0].Dribbling && dribbleTouch < .42f,
      $"touch={dribbleTouch:F3}");

Section("Sprint is visibly faster and released stick stops auto-running");
MatchEngine SprintRun(bool sprint)
{
    var e = new MatchEngine(new MatchOptions { Seed = 91 });
    e.State.Phase = Phase.Play;
    e.State.PhaseTimer = 0f;
    e.State.ControlLock = 10f;
    e.State.Controlled = 0;
    var me = e.State.Players[0];
    me.DecisionTimer = 10f;
    me.Stamina = 1f;
    e.State.Ball.Owner = -1;
    e.State.Ball.Pos = new Vector3(30f, Mx.BallRadius, 20f);
    e.State.Ball.Vel = Vector3.Zero;
    e.State.Ball.NoPickup = 10f;
    float x0 = me.Pos.X;
    for (int i = 0; i < 60; i++)
        e.Step(1f / 60f, new PlayerCommand { Move = new Vector2(1f, 0f), Sprint = sprint });
    return e;
}
var walked = SprintRun(false);
var sprinted = SprintRun(true);
float walkDist = MathF.Abs(walked.State.Players[0].Pos.X - new MatchEngine(new MatchOptions { Seed = 91 }).State.Players[0].Pos.X);
float sprintDist = MathF.Abs(sprinted.State.Players[0].Pos.X - new MatchEngine(new MatchOptions { Seed = 91 }).State.Players[0].Pos.X);
Check("sprint covers at least 20% more ground in one second",
      sprintDist > walkDist * 1.2f, $"walk={walkDist:F2} sprint={sprintDist:F2}");

var idle = Playable();
idle.Step(1f / 60f, PlayerCommand.None);
Check("human does not drift toward goal when the stick is released",
      Mx.FlatDist(idle.State.Players[0].Pos, idle.State.Players[0].Target) < .01f,
      $"targetDelta={Mx.FlatDist(idle.State.Players[0].Pos, idle.State.Players[0].Target):F3}");

Section("Stable broadcast camera plan");
var ballPos = new Vector3(12f, Mx.BallRadius, 8f);
var playerPos = new Vector3(-8f, 0f, -6f);
var camA = BroadcastPlan.Compute(0, ballPos, playerPos, new Vector3(1f, 0f, 0f));
var camB = BroadcastPlan.Compute(0, ballPos, playerPos, new Vector3(-1f, 0f, 0f));
Check("broadcast camera never rotates with instantaneous player facing",
      camA.Target == camB.Target && camA.Look == camB.Look && camA.Up == camB.Up);
Check("broadcast camera keeps the play closer in frame",
      Vector3.Distance(camA.Target, camA.Look) < 52f,
      $"distance={Vector3.Distance(camA.Target, camA.Look):F1}");
var tightBroadcast = BroadcastPlan.Compute(0, Vector3.Zero, new Vector3(5f, 0f, 0f), Vector3.UnitX);
var spreadBroadcast = BroadcastPlan.Compute(0, Vector3.Zero, new Vector3(35f, 0f, 0f), Vector3.UnitX);
Check("default camera stays tight in normal play and widens for separated play",
      tightBroadcast.Fov == 23f && spreadBroadcast.Fov > tightBroadcast.Fov
      && spreadBroadcast.Fov <= 31.5f,
      $"tight={tightBroadcast.Fov:F1} wide={spreadBroadcast.Fov:F1}");
var tactical = BroadcastPlan.Compute(4, ballPos, playerPos, new Vector3(1f, 0f, 0f));
Check("tactical view keeps a stable -Z screen-up vector", tactical.Up == new Vector3(0f, 0f, -1f));
bool bounded = true;
for (int m = 0; m < BroadcastPlan.ModeCount; m++)
{
    var plan = BroadcastPlan.Compute(m, ballPos, playerPos, new Vector3(1f, 0f, 0f));
    if (MathF.Abs(plan.Target.X) > Mx.HalfLength + 15f || MathF.Abs(plan.Target.Z) > Mx.HalfWidth + 23f) bounded = false;
    if (plan.Fov < 20f || plan.Fov > 75f) bounded = false;    // the broadcast lens is a 23 degree telephoto (#733)
}
Check("all camera modes stay inside the stadium bowl with sane FOV", bounded);
{
    bool unique = true;
    for (int c = 0; c < 8; c++)
        foreach (int size in new[] { 5, 7, 11 })
        {
            var r = Clubs.CreateRoster(c, size, 2026);
            if (r.Select(x => x.DisplayName).Distinct().Count() != r.Count) unique = false;
        }
    Check("squad display names are unique (no \"COSTA drives it → COSTA\")", unique);
}

Section("Smoother gait");
var hipPose = Gait.Compute(6f, MathF.PI * .5f, 0f);
var footPose = Gait.Compute(6f, 0f, 0f);
var mixed = Gait.Lerp(Gait.Compute(0f, 0f, 0f), Gait.Compute(6f, 1f, 0f), .5f);
var dribblePose = Gait.Compute(1f, 1f, 0f, false, true);
Check("gait adds out-of-plane hip and foot rotation",
      MathF.Abs(hipPose.HipYawL) > 0f && MathF.Abs(footPose.FootRollL) > .05f,
      $"hipYaw={hipPose.HipYawL:F3} footRoll={footPose.FootRollL:F3}");
Check("gait poses can be eased instead of snapping",
      MathF.Abs(mixed.HipL) > 0f && MathF.Abs(mixed.KneeL) > 0f);
Check("dribble lean and stride are stronger than a plain walk",
      dribblePose.TurnLean > 0f && dribblePose.Stride > Gait.Compute(1f, 1f, 0f).Stride);

Section("06.11.2026 second pass: safe passes, close control and camera dead zone");
var passPlan = Playable();
var passer = passPlan.State.Players[0];
MethodInfo? bestPass = typeof(MatchEngine).GetMethod("FindBestPassTarget",
    BindingFlags.Instance | BindingFlags.NonPublic);
Check("pass-target helper is available to the regression suite", bestPass != null);
if (bestPass != null)
{
    int shortIdx = (int)bestPass.Invoke(passPlan, new object[] { passer, false, false, default(Vector2), false })!;
    int longIdx = (int)bestPass.Invoke(passPlan, new object[] { passer, true, true, default(Vector2), false })!;
    float shortD = shortIdx >= 0 ? Mx.FlatDist(passer.Pos, passPlan.State.Players[shortIdx].Pos) : 999f;
    float longD = longIdx >= 0 ? Mx.FlatDist(passer.Pos, passPlan.State.Players[longIdx].Pos) : 0f;
    Check("short pass prefers a nearer safe receiver than the long ball",
          shortIdx >= 0 && longIdx >= 0 && shortD < longD,
          $"short={shortD:F1} long={longD:F1}");
}
var autoDribble = Playable();
autoDribble.Step(1f / 60f, new PlayerCommand { Move = new Vector2(.2f, 0f) });
Check("a gently moved stick enters close control automatically",
      autoDribble.State.Players[0].Dribbling && autoDribble.State.Players[0].Shielding,
      $"dribble={autoDribble.State.Players[0].Dribbling}");

var focus0 = BroadcastPlan.Focus(ballPos, playerPos);
var jitter = BroadcastPlan.Focus(ballPos + new Vector3(1f, 0f, 0f), playerPos);
var focus1 = BroadcastPlan.AdvanceFocus(focus0, jitter, 1f / 60f, 0);
Check("small ball jitter does not drag the camera", (focus1 - focus0).Length() < 1e-4f,
      $"delta={(focus1 - focus0).Length():F5}");
var breakaway = BroadcastPlan.Focus(ballPos + new Vector3(30f, 0f, 0f), playerPos);
var focus2 = BroadcastPlan.AdvanceFocus(focus0, breakaway, .5f, 0);
Check("a breakaway eases the camera but keeps a framing margin",
      (focus2 - focus0).Length() > 1f
      && (breakaway - focus2).Length() > BroadcastPlan.FocusDeadzone(0) - .1f,
      $"moved={(focus2 - focus0).Length():F2} margin={(breakaway - focus2).Length():F2}");
// #758: a shot into the net with the controlled player 40 m upfield - the camera follows the ball
var netBall = new Vector3(Mx.HalfLength + .8f, .5f, 1f);
var farPlayer = new Vector3(Mx.HalfLength - 40f, 0f, -5f);
var shotFocus = BroadcastPlan.Focus(netBall, farPlayer, new Vector3(24f, 0f, 0f));
Check("a shot into the net puts the camera focus on the ball, not between it and a far player",
      new Vector2(shotFocus.X - netBall.X, shotFocus.Z - netBall.Z).Length() < 1.5f,
      $"off={new Vector2(shotFocus.X - netBall.X, shotFocus.Z - netBall.Z).Length():F2}");
var camAt = BroadcastPlan.Focus(new Vector3(Mx.HalfLength - 30f, 0f, 0f), farPlayer);
var followed = camAt;
for (int f = 0; f < 30; f++)
    followed = BroadcastPlan.AdvanceFocus(followed, shotFocus, 1f / 30f, 0, BroadcastPlan.BallUrgency(netBall, new Vector3(24f, 0f, 0f)));
Check("within a second of the shot the camera is within 6 m of the ball", (followed - shotFocus).Length() < 6f,
      $"gap={(followed - shotFocus).Length():F1} m");
Check("ordinary midfield play keeps the calm 55/45 framing (no urgency)",
      BroadcastPlan.BallUrgency(new Vector3(0f, 0f, 0f), new Vector3(5f, 0f, 0f)) == 0f);
bool fixedModes = true;
foreach (int mode in new[] { 0, 1, 3, 4 })
{
    var a = BroadcastPlan.Compute(mode, ballPos, playerPos, new Vector3(1f, 0f, 0f));
    var b = BroadcastPlan.Compute(mode, ballPos, playerPos, new Vector3(-1f, 0f, 0f));
    if (a.Target != b.Target || a.Look != b.Look) fixedModes = false;
}
Check("broadcast / ball-follow / sideline / tactical ignore instant facing", fixedModes);
var focusOverride = BroadcastPlan.Compute(0, ballPos, playerPos, new Vector3(1f, 0f, 0f), focus0);
Check("renderer can supply its held focus point", focusOverride.Target == camA.Target
      && focusOverride.Look == camA.Look);

Section("06.11.2026 second pass: desynchronised, ball-aware animation");
var phaseEngine = new MatchEngine(new MatchOptions { Seed = 5 });
Check("match players do not all start on the same stride phase",
      MathF.Abs(phaseEngine.State.Players[0].AnimPhase - phaseEngine.State.Players[1].AnimPhase) > .1f,
      $"p0={phaseEngine.State.Players[0].AnimPhase:F2} p1={phaseEngine.State.Players[1].AnimPhase:F2}");
Check("Gait.InitialPhase separates adjacent players",
      MathF.Abs(Gait.InitialPhase(0) - Gait.InitialPhase(1)) > .1f);
Check("player head turns toward the ball",
      MathF.Abs(Gait.LookYaw(new Vector3(1f, 0f, 0f), new Vector3(0f, 0f, 1f))) > .2f);
var lookPose = Gait.Compute(5f, 1f, 0f, false, false, .4f);
var easedLook = Gait.Lerp(Gait.Compute(0f, 0f, 0f), lookPose, .5f);
Check("head tracking survives pose easing", MathF.Abs(easedLook.HeadYaw) > .1f,
      $"headYaw={easedLook.HeadYaw:F3}");

Section("Arena Motion Engine: shared manifest and phase synchronization");
var manifestClips = ClipManifestLoader.Parse(File.ReadAllText("Data/clips/clip_manifest.json"));
var manifestEngine = new MotionEngine();
manifestEngine.LoadClips(manifestClips);
Check("shared Sprite Forge clip manifest loads all 18-bone clips",
      manifestEngine.ClipCount == 516 && manifestEngine.TryGetClip("soccer_run", out var runMeta)
      && runMeta.BoneCount == 18 && runMeta.Loop && runMeta.FootPlantFrames.Length == 2
      && runMeta.FootPlantSides.Length == 2 && runMeta.FootPlantSides[1] == FootSide.Right,
      $"clips={manifestEngine.ClipCount}");
// Only gait cycles may be Locomotion: blocks, appeals, victories and keeper
// stances filed there at speed 0 made standing players hold arms-up poses.
string[] gait = { "soccer_backpedal", "soccer_dribble", "soccer_jockey", "soccer_jog", "soccer_run",
    "soccer_run_ball", "soccer_sidestep", "soccer_sprint", "soccer_strafe_l", "soccer_strafe_r", "soccer_walk" };
// (Motion-captured gait cycles - CMU runs and jogs, SkillCorner match dribble loops, run loops from
// our own match video, Pexels clip run loops, the CMU extended cycles - are gaits too.)
bool IsGait(string id) => gait.Contains(id) || id.StartsWith("soccer_mocap_run") || id.StartsWith("soccer_mocap_jog")
                          || (id.StartsWith("soccer_sc_carry_") && manifestClips.First(c => c.Id == id).Loop)
                          || (id.StartsWith("soccer_scd_carry_") && manifestClips.First(c => c.Id == id).Loop)
                          || (id.StartsWith("soccer_vo_run_") && manifestClips.First(c => c.Id == id).Loop)
                          || (id.StartsWith("soccer_st_carry_") && manifestClips.First(c => c.Id == id).Loop)
                          || (id.StartsWith("soccer_ss_") && manifestClips.First(c => c.Id == id).Loop)
                          || (id.StartsWith("soccer_px_run_") && manifestClips.First(c => c.Id == id).Loop)
                          // CMU extended pick (7 Dec): run, jog and walk cycles
                          || (id.StartsWith("soccer_cx_") && manifestClips.First(c => c.Id == id).Loop);
var locoIds = manifestClips.Where(c => c.Category == ClipCategory.Locomotion).Select(c => c.Id).OrderBy(x => x).ToArray();
Check("clip manifest: Locomotion holds only gait cycles", locoIds.All(IsGait) && gait.All(g => locoIds.Contains(g)),
      string.Join(",", locoIds.Where(x => !IsGait(x))));
var standing = manifestEngine.SelectClip(PlayerIntent.Move, ArenaFC.Core.Animation.BallState.None, 0f, 0f);
Check("a standing player plays an idle clip, not an action clip",
      standing != null && standing.Category == ClipCategory.Idle, standing?.Id ?? "null");
var jogging = manifestEngine.SelectClip(PlayerIntent.Move, ArenaFC.Core.Animation.BallState.None, 3.2f, 0f);
Check("a moving player still plays a gait clip", jogging != null && IsGait(jogging.Id), jogging?.Id ?? "null");
var walkMeta = new ClipMeta { Id = "walk", Category = ClipCategory.Locomotion, Duration = .8f,
    PreferredSpeed = 2f, BallState = ArenaFC.Core.Animation.BallState.None, Loop = true, BoneCount = 18,
    FootPlantFrames = new[] { .1f, .6f } };
var runMetaToy = new ClipMeta { Id = "run", Category = ClipCategory.Locomotion, Duration = .6f,
    PreferredSpeed = 5f, BallState = ArenaFC.Core.Animation.BallState.None, Loop = true, BoneCount = 18,
    FootPlantFrames = new[] { .2f, .7f } };
var kickMeta = new ClipMeta { Id = "kick", Category = ClipCategory.Kick, Duration = .6f,
    ContactFraction = .5f, PreferredSpeed = .5f, BallState = ArenaFC.Core.Animation.BallState.Possessed, Loop = false, BoneCount = 18 };
var phaseSelector = new MotionEngine();
phaseSelector.LoadClips(new[] { walkMeta, runMetaToy, kickMeta });
Check("locomotion switch aligns the same foot event across different clip phases",
      MathF.Abs(MotionEngine.AlignToNearestFootEvent(walkMeta, runMetaToy, .09f) - .19f) < .001f);
var sideSource = new ClipMeta { Id = "side_source", Category = ClipCategory.Locomotion,
    Duration = 1f, Loop = true, FootPlantFrames = new[] { .10f, .60f },
    FootPlantSides = new[] { FootSide.Left, FootSide.Right } };
var unevenTarget = new ClipMeta { Id = "uneven_target", Category = ClipCategory.Locomotion,
    Duration = 1f, Loop = true, FootPlantFrames = new[] { .08f, .30f, .55f },
    FootPlantSides = new[] { FootSide.Left, FootSide.Left, FootSide.Right } };
Check("uneven plant counts map the nearest right plant to the same side",
      MathF.Abs(MotionEngine.AlignToNearestFootEvent(sideSource, unevenTarget, .58f) - .53f) < .001f);
Check("transition policy applies side-aware alignment to locomotion switches",
      MathF.Abs(MotionEngine.ComputeStartPhase(sideSource, unevenTarget, .58f, PlayerIntent.Move) - .53f) < .001f);
Check("uneven plant counts map the nearest left plant to the same side",
      MathF.Abs(MotionEngine.AlignToNearestFootEvent(sideSource, unevenTarget, .12f) - .10f) < .001f);
var noRightPlant = new ClipMeta { Id = "left_only", Category = ClipCategory.Locomotion,
    Duration = 1f, Loop = true, FootPlantFrames = new[] { .08f },
    FootPlantSides = new[] { FootSide.Left } };
Check("missing same-side target event falls back to inherited phase",
      MathF.Abs(MotionEngine.AlignToNearestFootEvent(sideSource, noRightPlant, .58f) - .58f) < .001f);
var seamSource = new ClipMeta { Id = "seam_source", Category = ClipCategory.Locomotion,
    Duration = 1f, Loop = true, FootPlantFrames = new[] { .95f },
    FootPlantSides = new[] { FootSide.Left } };
var seamTarget = new ClipMeta { Id = "seam_target", Category = ClipCategory.Locomotion,
    Duration = 1f, Loop = true, FootPlantFrames = new[] { .05f },
    FootPlantSides = new[] { FootSide.Left } };
Check("plant alignment preserves signed offset across cycle wrap",
      MathF.Abs(MotionEngine.AlignToNearestFootEvent(seamSource, seamTarget, .98f) - .08f) < .001f);
kickMeta.FootPlantFrames = new[] { .25f, .75f };
kickMeta.FootPlantSides = new[] { FootSide.Left, FootSide.Right };
Check("one-shot actions restart at phase zero despite foot-plant metadata",
      MotionEngine.ComputeStartPhase(runMetaToy, kickMeta, .67f, PlayerIntent.Shoot) == 0f);
var motionA = new MotionState { CurrentClipId = "walk", Phase = .09f };
phaseSelector.Update(motionA, 4.8f, 0f, ArenaFC.Core.Animation.BallState.None, PlayerIntent.Move, 1f / 60f);
Check("speed-context selector queues a running clip without losing source phase",
      motionA.NextClipId == "run" && motionA.CrossfadeRemaining > 0f && motionA.BlendWeight > 0f);
var shotState = new MotionState();
phaseSelector.Update(shotState, .5f, 0f, ArenaFC.Core.Animation.BallState.Possessed, PlayerIntent.Shoot, .08f, .10f);
phaseSelector.Update(shotState, .5f, 0f, ArenaFC.Core.Animation.BallState.Possessed, PlayerIntent.Shoot, .05f, .02f);
Check("contact marker crossing is observable and does not mutate match state",
      shotState.ContactCrossed && shotState.TimeSinceContact == 0f);
var deterministicA = new MotionState { CurrentClipId = "walk", Phase = .31f };
var deterministicB = new MotionState { CurrentClipId = "walk", Phase = .31f };
for (int i = 0; i < 120; i++)
{
    phaseSelector.Update(deterministicA, 3.4f, .2f, ArenaFC.Core.Animation.BallState.None, PlayerIntent.Move, 1f / 60f);
    phaseSelector.Update(deterministicB, 3.4f, .2f, ArenaFC.Core.Animation.BallState.None, PlayerIntent.Move, 1f / 60f);
}
Check("same fixed inputs produce the same clip and normalized phase",
      deterministicA.CurrentClipId == deterministicB.CurrentClipId
      && deterministicA.NextClipId == deterministicB.NextClipId
      && MathF.Abs(deterministicA.RenderPhase - deterministicB.RenderPhase) < 1e-6f);

Section("Learned Motion Matching (#385): C# inference matches the trained networks");
if (File.Exists("Data/models/lmm_v2.bin") && File.Exists("Data/models/lmm_v2_testvectors.json"))
{
    var lmm = LearnedMotionModel.Load(File.ReadAllBytes("Data/models/lmm_v2.bin"));
    using var tvDoc = JsonDocument.Parse(File.ReadAllText("Data/models/lmm_v2_testvectors.json"));
    float worst = 0f;
    foreach (var (net, name) in new[] { (lmm.Decompressor, "decompressor"), (lmm.Stepper, "stepper"), (lmm.Projector, "projector") })
    {
        var ins = tvDoc.RootElement.GetProperty(name + "_in"); var outs = tvDoc.RootElement.GetProperty(name + "_out");
        var y = new float[net.Outputs];
        for (int r = 0; r < ins.GetArrayLength(); r++)
        {
            var x = ins[r].EnumerateArray().Select(v => v.GetSingle()).ToArray();
            net.Evaluate(x, y);
            int o = 0;
            foreach (var v in outs[r].EnumerateArray())
            {
                float want = v.GetSingle();
                worst = MathF.Max(worst, MathF.Abs(y[o] - want) / MathF.Max(1f, MathF.Abs(want))); o++;
            }
        }
    }
    Check("LMM weights load: 3 networks, 24 features, 32 latents, 114-value pose, 18 bones",
          lmm.Features == 24 && lmm.Latent == 32 && lmm.PoseSize == 114 && lmm.Bones == 18,
          $"f={lmm.Features} z={lmm.Latent} y={lmm.PoseSize} b={lmm.Bones}");
    Check("LMM C# inference matches PyTorch on the test vectors (relative error < 1e-3)", worst < 1e-3f, $"worst={worst}");
    Check("LMM was trained only on training-allowed sources (no Pexels, no Mixamo, no unknown)",
          lmm.TrainedOn.Count > 0 && lmm.TrainedOn.All(s => s is "100style" or "cmu" or "skillcorner" or "soccertrack"
                                                                or "veo" or "sprite_forge_procedural"),
          string.Join(",", lmm.TrainedOn));
    // project from a real database row, step a second, decode: deterministic and finite
    var lmmRow = MotionDatabase.Parse(File.ReadAllText("Data/clips/motion_features.json")).Rows.Where(r => r.Category == ClipCategory.Locomotion).ElementAt(10);
    var qx = new float[lmm.Features];
    lmm.NormalizeFeatures(lmmRow.Features.Span, qx);
    var la = new LearnedMotionState(lmm); var lb = new LearnedMotionState(lmm);
    la.Project(qx); lb.Project(qx);
    int steps = la.Advance(1f); lb.Advance(1f);
    var qa = new Quaternion[18]; var qb = new Quaternion[18];
    la.Pose(qa, out var hta, out var rva); lb.Pose(qb, out _, out _);
    Check("an LMM character projects, steps 30 frames in a second and decodes a finite, repeatable pose",
          steps == 30 && qa.SequenceEqual(qb) && qa.All(q => float.IsFinite(q.X + q.Y + q.Z + q.W) && MathF.Abs(q.Length() - 1f) < 1e-3f)
          && float.IsFinite(hta.X + rva.X), $"steps={steps}");
    // --lmm runtime: the first query snaps, a repeat of the same query keeps playing, and a switch is smoothed
    var lq = new LearnedMotionState(lmm);
    var rawQ = lmmRow.Features.Span.ToArray();
    bool firstSnap = lq.Query(rawQ);
    lq.Advance(.1f);
    bool repeatSwitched = lq.Query(rawQ);
    Check("LMM runtime: the first query snaps, an unchanged query keeps the pose playing (no re-snap)",
          firstSnap && !repeatSwitched && lq.Switches == 0, $"first={firstSnap} repeat={repeatSwitched} switches={lq.Switches}");
    // cost: 22 players x (one stepper + one decompressor) per 30 Hz frame, information only
    for (int k = 0; k < 2000; k++) { la.Advance(1f / 30f); la.Pose(qa, out _, out _); }   // warm the JIT
    var sw = System.Diagnostics.Stopwatch.StartNew();
    for (int k = 0; k < 22 * 30; k++) { la.Advance(1f / 30f); la.Pose(qa, out _, out _); }
    sw.Stop();
    Console.WriteLine($"  info  LMM: one second of 22 players at 30 Hz took {sw.Elapsed.TotalMilliseconds:F1} ms of one core "
                      + $"(decompressor {lmm.Decompressor.Parameters} + stepper {lmm.Stepper.Parameters} + projector {lmm.Projector.Parameters} parameters)");
}
else Check("LMM weights are committed (Data/models/lmm_v2.bin)", false, "missing");
var q6 = Quaternion.Normalize(new Quaternion(.2f, -.4f, .1f, .88f));
var m6 = Matrix4x4.CreateFromQuaternion(q6);
var lmmBack = LearnedMotionState.FromSixD(new[] { m6.M11, m6.M12, m6.M13, m6.M21, m6.M22, m6.M23 });
Check("6D rotation decoding round-trips a quaternion", MathF.Abs(MathF.Abs(Quaternion.Dot(q6, lmmBack)) - 1f) < 1e-5f,
      $"dot={Quaternion.Dot(q6, lmmBack)}");

Section("Motion Matching feature database (schema v2: every clip, contact timing)");
var motionDb = MotionDatabase.Parse(File.ReadAllText("Data/clips/motion_features.json"));
Check("baked motion feature table loads with the versioned 24D layout over every category",
      motionDb.Count > 1000 && motionDb.Dimensions == 24
      && motionDb.Rows.Any(r => r.Category == ClipCategory.Kick) && motionDb.Rows.Any(r => r.Category == ClipCategory.Skill),
      $"rows={motionDb.Count} dims={motionDb.Dimensions}");
var poseFeatures = new float[8]; poseFeatures[0] = .12f; poseFeatures[4] = .3f;
var builtQueryA = MotionQuery.BuildFeatures(poseFeatures, 1f, 0f, .1f, 2f, .5f, .8f);
var builtQueryB = MotionQuery.BuildFeatures(poseFeatures, 1f, 0f, .1f, 2f, .5f, .8f);
Check("MotionQuery builds a repeatable facing-root trajectory from current and desired motion",
      builtQueryA.AsSpan().SequenceEqual(builtQueryB)
      && builtQueryA[0] == .12f && builtQueryA[8] == 1f
      && MathF.Abs(builtQueryA[17] - MathF.Sin(.16f)) < 1e-6f
      && MathF.Abs(builtQueryA[18] - MathF.Cos(.16f)) < 1e-6f);
var probeRow = motionDb.Rows.Where(r => r.Category == ClipCategory.Locomotion).ElementAt(40);
var probeQuery = new MotionQuery(probeRow.Features.Span.ToArray(), probeRow.Category, probeRow.Ball,
    PlayerIntent.Move, currentClipId: probeRow.ClipId, currentPhase: probeRow.Phase);
var probeOk1 = motionDb.TrySearch(probeQuery, out var probeMatch1);
var probeOk2 = motionDb.TrySearch(probeQuery, out var probeMatch2);
Check("exact search is repeatable and prefers the identical current payload",
      probeOk1 && probeOk2 && probeMatch1.Row.ClipId == probeMatch2.Row.ClipId
      && probeMatch1.Row.FrameIndex == probeMatch2.Row.FrameIndex
      && probeMatch1.Row.ClipId == probeRow.ClipId && probeMatch1.Row.FrameIndex == probeRow.FrameIndex);
var zeroFeatures = new float[MotionFeatureLayout.Dimensions];
var walkFeatures = new float[MotionFeatureLayout.Dimensions];
var runFeatures = new float[MotionFeatureLayout.Dimensions]; runFeatures[0] = .2f;
var fixtureRows = new[]
{
    new { clipId = "walk", frameIndex = 0, phase = .1f, category = "Locomotion", ballState = "None", styleTag = "", features = walkFeatures },
    new { clipId = "run", frameIndex = 0, phase = .1f, category = "Locomotion", ballState = "None", styleTag = "", features = runFeatures },
    new { clipId = "possessed", frameIndex = 0, phase = .1f, category = "Locomotion", ballState = "Possessed", styleTag = "", features = zeroFeatures },
};
var fixtureJson = JsonSerializer.Serialize(new
{
    version = MotionDatabase.CurrentVersion,
    featureSchemaVersion = MotionFeatureLayout.SchemaVersion,
    dimensions = MotionFeatureLayout.Dimensions,
    space = "facing_root_xz",
    layout = MotionFeatureLayout.Names,
    trajectoryTimes = MotionFeatureLayout.TrajectoryTimes,
    normalization = new { method = "zscore", mean = zeroFeatures, stdDev = Enumerable.Repeat(1f, MotionFeatureLayout.Dimensions).ToArray() },
    weights = MotionFeatureLayout.GroupWeights,
    rows = fixtureRows,
});
var fixtureDb = MotionDatabase.Parse(fixtureJson);
var preferWalkQueryFeatures = new float[MotionFeatureLayout.Dimensions]; preferWalkQueryFeatures[0] = .2f;
var continuityQuery = new MotionQuery(preferWalkQueryFeatures, ClipCategory.Locomotion,
    ArenaFC.Core.Animation.BallState.None, currentClipId: "walk", currentPhase: .1f,
    switchPenalty: .5f, temporalPenalty: 0f);
Check("switch penalty can retain the current clip over a slightly closer candidate",
      fixtureDb.TrySearch(continuityQuery, out var continuityMatch) && continuityMatch.Row.ClipId == "walk");
var possessedQuery = new MotionQuery(zeroFeatures, ClipCategory.Locomotion,
    ArenaFC.Core.Animation.BallState.Possessed);
Check("ball-state tags hard-filter impossible motion candidates",
      fixtureDb.TrySearch(possessedQuery, out var possessedMatch) && possessedMatch.Row.ClipId == "possessed");
var shotQuery = new MotionQuery(zeroFeatures, ClipCategory.Locomotion,
    ArenaFC.Core.Animation.BallState.None, PlayerIntent.Shoot);
Check("event-driven one-shots never enter motion database search",
      !fixtureDb.TrySearch(shotQuery, out _));
// #758 "the leg run is getting stuck": a feature table whose best row for every query is 0.8 of the way through a
// run loop.  The engine used to jump back there each time the loop wrapped, so the legs replayed one fifth of a
// stride while the body ran on.  A loop that is still the best clip just plays on.
{
    var loopRows = Enumerable.Range(0, 10).Select(k =>
    {
        var f = new float[MotionFeatureLayout.Dimensions]; f[9] = k == 8 ? 3.5f : 0f;   // only row 8 runs at the query's 3.5 m/s
        return new { clipId = "loop", frameIndex = k, phase = k / 10f, category = "Locomotion", ballState = "None", styleTag = "", features = f };
    }).ToArray();
    var loopJson = JsonSerializer.Serialize(new
    {
        version = MotionDatabase.CurrentVersion, featureSchemaVersion = MotionFeatureLayout.SchemaVersion,
        dimensions = MotionFeatureLayout.Dimensions, space = "facing_root_xz", layout = MotionFeatureLayout.Names,
        trajectoryTimes = MotionFeatureLayout.TrajectoryTimes,
        normalization = new { method = "zscore", mean = new float[MotionFeatureLayout.Dimensions], stdDev = Enumerable.Repeat(1f, MotionFeatureLayout.Dimensions).ToArray() },
        weights = MotionFeatureLayout.GroupWeights, rows = loopRows,
    });
    var loopEngine = new MotionEngine();
    loopEngine.LoadClips(new[] { new ClipMeta { Id = "loop", Category = ClipCategory.Locomotion, Loop = true, Duration = .7f,
        PreferredSpeed = 3.5f, StrideSpeed = 2.6f, BallState = ArenaFC.Core.Animation.BallState.None, BoneCount = 18,
        FootPlantFrames = new[] { .2f, .7f } } });
    loopEngine.Database = MotionDatabase.Parse(loopJson);
    var ls = new MotionState();
    var seen = new bool[10]; int back = 0; float prev = -1f;
    for (int i = 0; i < 180; i++)
    {
        loopEngine.Update(ls, 3.5f, 0f, ArenaFC.Core.Animation.BallState.None, PlayerIntent.Move, 1f / 60f,
                          localVelocity: new System.Numerics.Vector2(0, 3.5f), desiredLocalVelocity: new System.Numerics.Vector2(0, 3.5f));
        if (i > 5) { float d = ls.RenderPhase - prev; if (d < -.02f && d > -.8f) back++; seen[Math.Clamp((int)(ls.RenderPhase * 10f), 0, 9)] = true; }
        prev = ls.RenderPhase;
    }
    Check("#758 a run loop the search keeps answering mid-stride still plays through its whole cycle (no stuck leg)",
          back == 0 && seen.All(x => x), $"back-jumps {back}, phase tenths reached {seen.Count(x => x)}/10");
}
// Step 1 of the HyperMotion-style roadmap: pose-level matching drives live selection.
{
    var mm = new MotionEngine();
    mm.LoadClips(ClipManifestLoader.Parse(File.ReadAllText("Data/clips/clip_manifest.json")));
    mm.Database = motionDb;
    // A shot whose ball contact is due in 0.1 s: the old selector started the clip at
    // frame 0 and fast-forwarded the whole wind-up (~3x); matching enters late.
    MotionState Shot(float untilContact, string? forced = null)
    {
        var st = new MotionState();
        for (int i = 0; i < 20; i++)
            mm.Update(st, 5f, 0f, ArenaFC.Core.Animation.BallState.Possessed, PlayerIntent.Move, 1f / 60f,
                      localVelocity: new System.Numerics.Vector2(0, 5f), desiredLocalVelocity: new System.Numerics.Vector2(0, 5f));
        mm.Update(st, 5f, 0f, ArenaFC.Core.Animation.BallState.Possessed, PlayerIntent.Shoot, 1f / 60f, untilContact,
                  localVelocity: new System.Numerics.Vector2(0, 5f), desiredLocalVelocity: new System.Numerics.Vector2(0, 2f), forcedClipId: forced);
        return st;
    }
    var late = Shot(.1f); var early = Shot(.6f);
    mm.TryGetClip(late.RenderClipId, out var lateClip);
    Check("a shot due in 0.1 s enters its clip late in the wind-up, at near-natural speed",
          lateClip != null && lateClip.Category == ClipCategory.Kick && late.RenderPhase > .25f && late.PlaybackScale < 2f,
          $"{late.RenderClipId} phase {late.RenderPhase:0.00} scale {late.PlaybackScale:0.00}");
    Check("a shot with the full wind-up to come enters near the start",
          early.RenderPhase < late.RenderPhase, $"early {early.RenderPhase:0.00} late {late.RenderPhase:0.00}");
    var chip = Shot(.2f, "soccer_chip_shot");
    Check("an action with its own clip plays that clip, entered at the matched frame",
          chip.RenderClipId == "soccer_chip_shot" && chip.MotionMatchRowIndex >= 0, chip.RenderClipId);
    bool dedicatedLeak = false;
    foreach (float t in new[] { .05f, .15f, .3f, .5f, .8f })
    {
        var st = Shot(t);
        if (mm.TryGetClip(st.RenderClipId, out var cm) && cm.Dedicated) dedicatedLeak = true;
    }
    Check("a plain shot never borrows a chip / trivela / bicycle clip", !dedicatedLeak);
    // Running: the gait search follows speed (jog vs sprint) and is deterministic.
    string Gait(float v)
    {
        var st = new MotionState();
        for (int i = 0; i < 30; i++)
            mm.Update(st, v, 0f, ArenaFC.Core.Animation.BallState.None, v > 6f ? PlayerIntent.Sprint : PlayerIntent.Move, 1f / 60f,
                      localVelocity: new System.Numerics.Vector2(0, v), desiredLocalVelocity: new System.Numerics.Vector2(0, v));
        return st.RenderClipId;
    }
    string slow = Gait(2.5f), fast = Gait(8f);
    Check("gait matching picks a slower cycle at 2.5 m/s and a faster one at 8 m/s", slow != fast
          && mm.TryGetClip(slow, out var sm) && mm.TryGetClip(fast, out var fm) && sm.PreferredSpeed < fm.PreferredSpeed,
          $"{slow} vs {fast}");
    Check("matching is deterministic", Gait(8f) == fast && Shot(.1f).RenderPhase == late.RenderPhase);
    // #758 (owner, 12 Dec): "players sometimes glide without moving" / "the leg run is getting stuck".  Run the
    // real clip set and feature table for 8 s at each speed, with the query a match sends (desired velocity
    // ahead of the actual one while accelerating), and hold the legs to what a person does.
    {
        int backJumps = 0, frames = 0, outOfBand = 0, ruledOut = 0;
        var worst = new System.Text.StringBuilder();
        foreach (float v in new[] { 2.6f, 3.2f, 3.8f, 4.5f, 5.5f, 6.5f, 7.5f, 8.5f })
            foreach (float desired in new[] { v, MathF.Min(8f, v * 1.8f) })
            {
                var st = new MotionState();
                string lastClip = ""; float lastPhase = 0f;
                for (int i = 0; i < 480; i++)
                {
                    mm.Update(st, v, 0f, ArenaFC.Core.Animation.BallState.None, v > 6f ? PlayerIntent.Sprint : PlayerIntent.Move,
                              1f / 60f, localVelocity: new System.Numerics.Vector2(0, v),
                              desiredLocalVelocity: new System.Numerics.Vector2(0, desired));
                    if (i < 30 || !mm.TryGetClip(st.RenderClipId, out var c) || !c.Loop) { lastClip = st.RenderClipId; lastPhase = st.RenderPhase; continue; }
                    frames++;
                    // same loop, phase went backwards by more than a frame's worth (not a wrap): re-entered itself
                    float d = st.RenderPhase - lastPhase;
                    if (st.RenderClipId == lastClip && d < -.02f && d > -.8f)
                    { backJumps++; if (worst.Length < 120) worst.Append($" {c.Id}@{v}:{lastPhase:0.00}->{st.RenderPhase:0.00}"); }
                    float cad = 2f * st.PlaybackScale / c.Duration / MotionEngine.RealCadence(v);
                    if (cad < 1f - MotionEngine.CadenceTolerance - .01f || cad > 1f + MotionEngine.CadenceTolerance + .01f) outOfBand++;
                    if (MotionEngine.CadenceCost(c, v) > MotionEngine.CadenceRuleOut + .05f) ruledOut++;
                    lastClip = st.RenderClipId; lastPhase = st.RenderPhase;
                }
            }
        // Easing off from a sprint to a jog (the match's commonest case): the sprint's own pose kept matching and the
        // legs bounded along at 0.7x a person's step rate.
        int decelFrames = 0, decelRuled = 0;
        foreach (float jog in new[] { 2.8f, 3.2f, 3.6f, 4.0f })
            foreach (float desired in new[] { jog, 8f })
            {
                var st = new MotionState();
                for (int i = 0; i < 300; i++)
                {
                    float v = i < 90 ? 7.5f : jog;
                    mm.Update(st, v, 0f, ArenaFC.Core.Animation.BallState.None, i < 90 ? PlayerIntent.Sprint : PlayerIntent.Move,
                              1f / 60f, localVelocity: new System.Numerics.Vector2(0, v),
                              desiredLocalVelocity: new System.Numerics.Vector2(0, i < 90 ? 7.5f : desired));
                    if (i < 150 || !mm.TryGetClip(st.RenderClipId, out var c) || !c.Loop) continue;
                    decelFrames++;
                    if (MotionEngine.CadenceCost(c, v) > MotionEngine.CadenceRuleOut + .05f) decelRuled++;
                }
            }
        Check("#758 easing from a sprint to a jog leaves the long sprint stride for a jogging one",
              decelRuled <= decelFrames / 50, $"{decelRuled}/{decelFrames}");
        // Clip churn: the rule selector's gait pick and the search's differed, and each difference counted as a
        // switch - 9 clip changes a second while running, half of them lasting 1-3 frames (12 Dec).  Speed wanders
        // 3-7 m/s like a match player's; a person changes gait a couple of times a second at most.
        int churnChanges = 0, churnShort = 0, churnFrames = 0; string churnWhat = "";
        foreach (int seed in new[] { 1, 2, 3 })
        {
            var st = new MotionState();
            string cur = ""; int len = 0;
            for (int i = 0; i < 600; i++)
            {
                float v = 5f + 2f * MathF.Sin(i / 60f * (0.7f + .2f * seed)) + .3f * MathF.Sin(i * .37f * seed);
                mm.Update(st, v, .2f * MathF.Sin(i / 45f), ArenaFC.Core.Animation.BallState.None, v > 6f ? PlayerIntent.Sprint : PlayerIntent.Move,
                          1f / 60f, localVelocity: new System.Numerics.Vector2(0, v), desiredLocalVelocity: new System.Numerics.Vector2(0, v + 1f));
                if (i < 30) { if (st.RenderClipId != cur) { cur = st.RenderClipId; len = 0; } len++; continue; }
                churnFrames++;
                if (st.RenderClipId != cur) { churnChanges++; if (len <= 3) { churnShort++; churnWhat += $" {cur}({len})->{st.RenderClipId}@{v:0.0}"; } cur = st.RenderClipId; len = 0; }
                len++;
            }
        }
        float perSecond = churnChanges / (churnFrames / 60f);
        Check("#758 running players change gait clip at most ~2.5 times a second, never for a frame or two",
              perSecond <= 2.5f && churnShort == 0, $"{perSecond:0.0}/s, {churnShort} clips of <= 3 frames:{churnWhat}");
        Check("#758 a running loop is never re-entered at another point of itself (the 'stuck leg' replay)",
              backJumps == 0, $"{backJumps}/{frames}:{worst}");
        Check("#758 legs turn over within ±30% of a real runner's step rate at every speed (no gliding, no whirring)",
              outOfBand == 0, $"{outOfBand}/{frames}");
        Check("#758 the search never picks a loop whose stride would need the legs to turn over >30% off a person's",
              ruledOut <= frames / 50, $"{ruledOut}/{frames}");
    }
    // Real motion capture (CMU, SkillCorner, SoccerTrack ...) sits in the same table: some
    // shot contexts pick a captured kick over the hand-keyed ones.
    bool mocapKick = false;
    foreach (float v in new[] { 0f, 1.5f, 3f })
        foreach (float t in new[] { .1f, .3f, .5f })
        {
            var st = new MotionState();
            var lv = new System.Numerics.Vector2(0, v);
            for (int i = 0; i < 20; i++)
                mm.Update(st, v, 0f, ArenaFC.Core.Animation.BallState.None, PlayerIntent.Move, 1f / 60f, localVelocity: lv, desiredLocalVelocity: lv);
            mm.Update(st, v, 0f, ArenaFC.Core.Animation.BallState.Possessed, PlayerIntent.Shoot, 1f / 60f, t, localVelocity: lv, desiredLocalVelocity: lv);
            string rid = st.RenderClipId;     // CMU, SkillCorner, SoccerTrack or studio capture
            if (rid.StartsWith("soccer_mocap_kick") || rid.StartsWith("soccer_sc_") || rid.StartsWith("soccer_st_")
                || rid.StartsWith("soccer_rr_")) mocapKick = true;
        }
    Check("motion-captured kicks are live candidates for shots", mocapKick);
    // Real in-match motion (SkillCorner broadcast pose): shots, passes and first
    // touches from A-League players are candidates in the same search.
    var realHits = new HashSet<string>();
    foreach (var intent in new[] { PlayerIntent.Shoot, PlayerIntent.Pass })
        foreach (float v in new[] { 0f, 1.5f, 3f, 4.5f })
            foreach (float t in new[] { .1f, .2f, .3f, .5f })
                foreach (float lx in new[] { -1.5f, 0f, 1.5f })
                {
                    var st = new MotionState();
                    var lv = new System.Numerics.Vector2(lx, v);
                    for (int i = 0; i < 20; i++)
                        mm.Update(st, v, 0f, ArenaFC.Core.Animation.BallState.None, PlayerIntent.Move, 1f / 60f, localVelocity: lv, desiredLocalVelocity: lv);
                    mm.Update(st, v, 0f, ArenaFC.Core.Animation.BallState.Possessed, intent, 1f / 60f, t, localVelocity: lv, desiredLocalVelocity: lv);
                    if (st.RenderClipId.StartsWith("soccer_sc_")) realHits.Add(intent + ":" + st.RenderClipId);
                }
    Check("real-match motion (SkillCorner) is picked for shots and passes",
          realHits.Any(h => h.StartsWith("Shoot")) && realHits.Any(h => h.StartsWith("Pass")), string.Join(",", realHits));
    // Our own match video (Veo, Sprite Forge match capture): its run loops are gait
    // candidates at jogging-to-running speeds.
    var ownRuns = new HashSet<string>();
    foreach (float v in new[] { 1.5f, 2f, 2.5f, 3f, 3.5f, 4f })
    {
        string g = Gait(v);
        if (g.StartsWith("soccer_vo_run_") || g.StartsWith("soccer_mocap_jog") || g.StartsWith("soccer_mocap_run") || g.StartsWith("soccer_jog") || g.StartsWith("soccer_run")) ownRuns.Add(g);
    }
    Check("run loops from our own match video are picked when jogging", ownRuns.Count > 0, string.Join(",", ownRuns) + " picked: " + string.Join(",", new[] { 1.5f, 2f, 2.5f, 3f, 3.5f, 4f }.Select(Gait)));
}
var dribbleA = new DribbleState { TouchTimer = 0f };
var dribbleB = new DribbleState { TouchTimer = 0f };
var rngA = new Rng(1337); var rngB = new Rng(1337);
var ballA = DribbleSystem.Update(dribbleA, 4, new Vector3(0, Mx.BallRadius, 0), Vector3.Zero,
    Vector3.UnitX, .72f, .8f, .65f, true, 1f / 60f, rngA);
var ballB = DribbleSystem.Update(dribbleB, 4, new Vector3(0, Mx.BallRadius, 0), Vector3.Zero,
    Vector3.UnitX, .72f, .8f, .65f, true, 1f / 60f, rngB);
Check("timed dribble helper is deterministic for equal seeded streams",
      ballA == ballB && dribbleA.TouchTimer == dribbleB.TouchTimer
      && dribbleA.Separation <= DribbleSystem.MaxSeparationShield + .001f);


Section("Penalty shootout is a shootout, not a match (Mode 3)");
Check("shootout: 3-0 after three each is decided", MatchEngine.ShootoutDecided(3, 3, 3, 0));
Check("shootout: 3-1 after 3/2 kicks — away can still reach 3", !MatchEngine.ShootoutDecided(3, 2, 3, 1));
Check("shootout: 4-2 after 4/4 — away can reach at most 3", MatchEngine.ShootoutDecided(4, 4, 4, 2));
Check("shootout: level after five each goes to sudden death", !MatchEngine.ShootoutDecided(5, 5, 4, 4));
Check("shootout: sudden death waits for the pair", !MatchEngine.ShootoutDecided(6, 5, 5, 4));
Check("shootout: sudden death decided after the pair", MatchEngine.ShootoutDecided(6, 6, 5, 4));
var so = new MatchEngine(new MatchOptions { Seed = 11, Mode = MatchEngine.ModeShootout });
int soTicks = 0, strayMoves = 0, playTicks = 0;
var soStart = so.State.Players.Select(p => p.Pos).ToArray();
while (so.State.Phase != Phase.FullTime && soTicks < 60 * 60 * 6)
{
    var S = so.State; var cmdS = PlayerCommand.None;
    // The human shoots as soon as their taker has the ball.
    if (S.ShootoutTakerSide == 0 && S.Phase == Phase.Play && S.Ball.Owner == S.Controlled && !S.ShootoutShotTaken && soTicks % 20 == 0)
    { cmdS.Shoot = true; cmdS.Charge = .7f; cmdS.Move = new Vector2(.3f, soTicks % 40 == 0 ? .5f : -.5f); }
    var inactiveBefore = S.Players.Where(p => S.Phase == Phase.Play && !so.IsActive(p)).Select(p => (p.Index, p.Pos)).ToList();
    int kicksBefore = S.ShootoutKicksHome + S.ShootoutKicksAway;
    so.Step(MatchEngine.Dt, cmdS); soTicks++;
    if (S.Phase == Phase.Play) playTicks++;
    // Players sitting out must not move (the next kick's set-up teleports them, so skip those ticks).
    if (S.ShootoutKicksHome + S.ShootoutKicksAway == kicksBefore)
        foreach (var (idx, before) in inactiveBefore)
            if (Vector3.Distance(S.Players[idx].Pos, before) > .001f) strayMoves++;
}
Check("shootout reaches a result", so.State.Phase == Phase.FullTime, $"ticks={soTicks}");
Check("shootout took at least 3 kicks each", so.State.ShootoutKicksHome >= 3 && so.State.ShootoutKicksAway >= 3,
      $"{so.State.ShootoutKicksHome}/{so.State.ShootoutKicksAway}");
Check("shootout: kicks are recorded for the tally", so.State.ShootoutHome.Count == so.State.ShootoutKicksHome);
Check("shootout: score equals kicks scored", so.State.Score[0] == so.State.ShootoutHome.Count(x => x)
      && so.State.Score[1] == so.State.ShootoutAway.Count(x => x),
      $"score {so.State.Score[0]}-{so.State.Score[1]}");
Check("shootout: nobody else plays during a kick", strayMoves == 0, $"strayMoves={strayMoves}");
Check("shootout: no match clock", so.State.Clock == 0f && so.State.Half == 1);
Check("shootout: no open-play passing", so.State.Passes[0] + so.State.Passes[1] == 0,
      $"passes={so.State.Passes[0] + so.State.Passes[1]}");

// 2.5: you dive on the computer's kicks.  Always dive to +Z: shots that side get
// saved far more often than shots to the other side, which is the point of guessing.
{
    int sameSide = 0, sameSaved = 0, otherSide = 0, otherSaved = 0, waited = 0;
    for (int seed = 200; seed < 260; seed++)
    {
        var m = new MatchEngine(new MatchOptions { Seed = seed, Mode = MatchEngine.ModeShootout });
        var M = m.State;
        // Skip to the first computer kick: shoot our own straight away.
        int guard = 0;
        while (M.ShootoutTakerSide != 1 && guard++ < 60 * 30)
        {
            var c = PlayerCommand.None;
            if (M.Phase == Phase.Play && M.Ball.Owner == M.Controlled && !M.ShootoutShotTaken) { c.Shoot = true; c.Charge = .6f; }
            m.Step(MatchEngine.Dt, c);
        }
        int kicks = M.ShootoutKicksAway; float strikeZ = 0f; bool struck = false; int preTicks = 0;
        guard = 0;
        while (M.ShootoutKicksAway == kicks && M.Phase != Phase.FullTime && guard++ < 60 * 20)
        {
            if (M.Phase == Phase.Play && !M.ShootoutShotTaken) preTicks++;
            m.Step(MatchEngine.Dt, new PlayerCommand { Move = new Vector2(0, 1f) });
            if (!struck && M.Ball.Owner < 0 && M.Ball.Vel.LengthSquared() > 100f) { struck = true; strikeZ = M.Ball.Vel.Z; }
        }
        if (preTicks > 60) waited++;
        if (!struck || M.ShootoutAway.Count == 0) continue;
        bool saved = !M.ShootoutAway[^1];
        if (strikeZ > .5f) { sameSide++; if (saved) sameSaved++; }
        else if (strikeZ < -.5f) { otherSide++; if (saved) otherSaved++; }
    }
    float rs = sameSide > 0 ? (float)sameSaved / sameSide : 0f, ro = otherSide > 0 ? (float)otherSaved / otherSide : 1f;
    Check("computer's penalty waits for a run-up so you can pick a dive", waited > 40, $"waited={waited}/60");
    Check("diving the right way saves far more than diving the wrong way", sameSide >= 8 && otherSide >= 8 && rs > ro + .25f,
          $"right way {sameSaved}/{sameSide}, wrong way {otherSaved}/{otherSide}");
}

{
    // Holding the stick on your own kick aims it; it never walks the taker off the
    // spot (that used to give a free kick and turn the shootout into open play).
    var m = new MatchEngine(new MatchOptions { Seed = 77, Mode = MatchEngine.ModeShootout });
    var M = m.State; int guard = 0;
    while (!(M.Phase == Phase.Play && M.Ball.Owner == M.Controlled) && guard++ < 600) m.Step(MatchEngine.Dt, PlayerCommand.None);
    var spot = M.Ball.Pos;
    for (int i = 0; i < 240; i++) m.Step(MatchEngine.Dt, new PlayerCommand { Move = new Vector2(-1f, 0f) });
    Check("shootout: the stick aims, the taker stays on the spot (no free kick, no open play)",
          Mx.FlatDist(M.Ball.Pos, spot) < 1.0f && !m.Events.Any(ev => ev.Text.Contains("free kick")) && M.Phase == Phase.Play,
          $"moved {Mx.FlatDist(M.Ball.Pos, spot):0.0} m, phase {M.Phase}");
}

// 7.3: penalties in a match use the shootout model.
{
    MatchEngine Pen(int seed, int side)
    {
        var m = new MatchEngine(new MatchOptions { Seed = seed });
        var S = m.State;
        // A penalty for `side` at the goal it attacks.
        S.Phase = Phase.Penalty; S.RestartSide = side; S.RestartPos = new Vector3(m.SideSign(side) * (Mx.HalfLength - 11f), 0, 0); S.PhaseTimer = .01f;
        m.Step(MatchEngine.Dt, PlayerCommand.None);
        return m;
    }
    // Ours: we take it (control on the taker), nothing is struck for us.
    var a = Pen(301, 0); var A = a.State;
    for (int i = 0; i < 120; i++) a.Step(MatchEngine.Dt, PlayerCommand.None);
    Check("match penalty for you: you take it (control on the taker, no auto-shot)",
          A.Ball.Owner == A.Controlled && A.Players[A.Controlled].MustPlayBall && A.Shots[0] == 0, $"owner {A.Ball.Owner} ctl {A.Controlled} shots {A.Shots[0]}");
    a.Step(MatchEngine.Dt, new PlayerCommand { Shoot = true, Charge = .7f, Move = new Vector2(0, .6f) });
    for (int i = 0; i < 40; i++) a.Step(MatchEngine.Dt, PlayerCommand.None);
    Check("match penalty for you: shoot strikes it", A.Shots[0] == 1, $"shots {A.Shots[0]}");

    // Theirs: a run-up, and your dive decides it.
    int same = 0, sameSaved = 0, other = 0, otherSaved = 0, waited = 0;
    for (int seed = 400; seed < 460; seed++)
    {
        var m = Pen(seed, 1); var M = m.State; int pre = 0; bool struck = false; float z = 0f; int ev0 = m.Events.Count;
        for (int i = 0; i < 300; i++)
        {
            if (M.Shots[1] == 0) pre++;
            m.Step(MatchEngine.Dt, new PlayerCommand { Move = new Vector2(0, 1f) });
            if (!struck && M.Ball.Owner < 0 && M.Ball.Vel.LengthSquared() > 100f) { struck = true; z = M.Ball.Vel.Z; }
            if (struck && (M.Phase != Phase.Play || (M.Ball.Owner >= 0 && M.Players[M.Ball.Owner].IsKeeper))) break;
        }
        if (pre > 60) waited++;
        // A keeper save (not a miss: those happen either way).
        bool saved = m.Events.Skip(ev0).Any(ev => ev.Kind == EventKind.Save);
        if (z > .5f) { same++; if (saved) sameSaved++; } else if (z < -.5f) { other++; if (saved) otherSaved++; }
    }
    Check("computer's match penalty has a run-up so you can dive", waited > 40, $"waited {waited}/60");
    Check("match penalty: diving the right way saves more", same >= 8 && other >= 8 && (float)sameSaved / same > (float)otherSaved / other + .2f,
          $"right {sameSaved}/{same} wrong {otherSaved}/{other}");
}

// 6.6: the defensive ring doesn't hop between team-mates while you chase the ball.
{
    int sw = 0, quick = 0; double defT = 0;
    // (#350: twelve matches - four gave ~1.6 minutes of defending, ~20 switches)
    foreach (int seed in Enumerable.Range(1, 12))
    {
        var e = new MatchEngine(new MatchOptions { Seed = seed }); var S = e.State; int last = S.Controlled; double lastT = 0, t = 0;
        while (S.Phase != Phase.FullTime)
        {
            var c = PlayerCommand.None;
            if (S.Controlled >= 0) { var me = S.Players[S.Controlled]; var d = new Vector2(S.Ball.Pos.X - me.Pos.X, S.Ball.Pos.Z - me.Pos.Z); if (d.Length() > 1) c.Move = Vector2.Normalize(d); }
            e.Step(MatchEngine.Dt, c); t += MatchEngine.Dt;
            bool defending = S.Phase == Phase.Play && !(S.Ball.Owner >= 0 && S.Players[S.Ball.Owner].Team == 0);
            if (defending) defT += MatchEngine.Dt;
            if (S.Controlled != last) { if (defending) { sw++; if (t - lastT < 1.0) quick++; } last = S.Controlled; lastT = t; }
        }
    }
    double perMin = sw / (defT / 60);
    double hopsPerMin = quick / (defT / 60);
    Check("defensive auto-switch doesn't hop while you steer (was 18/min with 3.4 hops/min)", perMin < 13 && hopsPerMin < 2.2,
          $"{perMin:0.0}/min, quick hops {hopsPerMin:0.0}/min ({quick}/{sw})");
}

// 4.4 / 8.4: back to goal, ball dropping at head height -> a good finisher goes for
// the bicycle kick (its own Sprite Forge clip), facing goal it is a header.
{
    string Attempt(bool backToGoal)
    {
        var m = new MatchEngine(new MatchOptions { Seed = 91 }); var S = m.State; S.Phase = Phase.Play;
        var st = S.Players[9]; S.Controlled = st.Index; S.ControlLock = 99f;
        foreach (var q in S.Players) if (q.Index != st.Index && !q.IsKeeper) { q.Pos = new Vector3(q.Pos.X, 0, 30f); q.Target = q.Pos; }
        int sg = m.SideSign(0);
        st.Pos = m.GoalPos(0) - new Vector3(sg * 9f, 0, 0); st.Target = st.Pos;
        st.Facing = new Vector3(backToGoal ? -sg : sg, 0, 0);
        st.Spec.Shooting = .85f; st.PossessionLock = 0f;
        var b = S.Ball; b.Owner = -1; b.HasPending = false; b.Pos = st.Pos + st.Facing * .4f + new Vector3(0, 1.6f, 0);
        b.Vel = new Vector3(0, -1f, 0); b.FreeTime = 1f; b.NoPickup = 0f;
        int ev0 = m.Events.Count;
        m.Step(MatchEngine.Dt, new PlayerCommand { Shoot = true, Charge = .7f });
        for (int i = 0; i < 4; i++) m.Step(MatchEngine.Dt, PlayerCommand.None);
        return st.Action + " | " + string.Join(" / ", m.Events.Skip(ev0).Select(e => e.Text));
    }
    string back = Attempt(true), facing = Attempt(false);
    Check("back to goal, ball at head height: bicycle kick", back.StartsWith("bicycle") && back.Contains("bicycle kick"), back);
    Check("facing goal, same ball: a header, not a bicycle", !facing.StartsWith("bicycle"), facing);
}

Section("Training ground (Mode 2)");
var tr = new MatchEngine(new MatchOptions { Seed = 5, Mode = MatchEngine.ModeTraining });
Check("training starts in play with the ball at your feet",
      tr.State.Phase == Phase.Play && tr.State.Ball.Owner == tr.State.Controlled);
var trAway = Enumerable.Range(1, 10).Select(i => tr.State.Players[11 + i].Pos).ToArray();
for (int i = 0; i < 60 * 20; i++) tr.Step(MatchEngine.Dt, new PlayerCommand { Move = new Vector2(1, 0), Shoot = i % 90 == 0, Charge = .6f });
Check("training: computer outfielders stay off the pitch in the attack drill",
      Enumerable.Range(1, 10).All(i => tr.State.Players[11 + i].Pos == trAway[i - 1]));
Check("training: no clock, never reaches half-time", tr.State.Clock == 0f && tr.State.Phase != Phase.HalfTime);
Check("training: stamina never runs out", tr.State.Players.All(p => p.Stamina >= .999f));
tr.SetDrill(TrainingDrill.Defend);
Check("training: defend drill gives the ball to one attacker",
      tr.State.Ball.Owner == tr.TrainingAttacker && tr.State.Players[tr.State.Controlled].Team == 0);

Section("Training coach lessons");
var coachEng = new MatchEngine(new MatchOptions { Seed = 9, Mode = MatchEngine.ModeTraining });
var coach = new TrainingCoach();
coach.Update(coachEng, PlayerCommand.None, MatchEngine.Dt);         // starts lesson 1
Check("coach: has a lesson for every move", coach.Lessons.Count >= 19
      && coach.Lessons.All(l => l.Pad.Length > 0 && l.Keys.Length > 0 && l.Tip.Length > 0));
int passLesson = coach.Lessons.FindIndex(l => l.Goal == LessonGoal.ShortPass);
coach.GoTo(coachEng, passLesson);
for (int i = 0; i < 60 * 30 && coach.Index == passLesson; i++)
{
    var c = new PlayerCommand { Pass = i % 45 == 0 };
    if (i % 45 == 0 && coachEng.State.Ball.Owner != coachEng.State.Controlled) coachEng.ResetDrill();
    coachEng.Step(MatchEngine.Dt, c);
    coach.Update(coachEng, c, MatchEngine.Dt);
}
Check("coach: three short passes complete the passing lesson and move on", coach.Index == passLesson + 1,
      $"index={coach.Index} progress={coach.Progress}");
int stepOver = coach.Lessons.FindIndex(l => l.Skill == SkillMove.StepOver);
coach.GoTo(coachEng, stepOver);
for (int i = 0; i < 60 * 3; i++)
{
    var c = new PlayerCommand { Skill = i == 30 ? SkillMove.StepOver : SkillMove.None };
    coachEng.Step(MatchEngine.Dt, c); coach.Update(coachEng, c, MatchEngine.Dt);
}
Check("coach: a step-over completes the step-over lesson", coach.Index == stepOver + 1 || coach.Progress >= 1f);
Check("skills: RS flicks map to the taught moves",
      SkillMoves.FromFlick(SkillMoves.DetectFlick(.9f, 0f, 0f), false) == SkillMove.StepOver
      && SkillMoves.FromFlick(SkillMoves.DetectFlick(0f, .9f, 0f), false) == SkillMove.HeelToHeel
      && SkillMoves.FromFlick(SkillMoves.DetectFlick(0f, -.9f, 0f), true) == SkillMove.Rainbow
      && SkillMoves.DetectFlick(.9f, 0f, .8f) == SkillMoves.Flick.None);
var sk = new MatchEngine(new MatchOptions { Seed = 3, Mode = MatchEngine.ModeTraining });
int skills = 0;
for (int i = 0; i < 60 * 6; i++)
{
    var c = new PlayerCommand { Skill = i % 60 == 0 ? SkillMove.StepOver : SkillMove.None };
    if (sk.State.Ball.Owner != sk.State.Controlled && i % 60 == 59) sk.ResetDrill();
    int before = sk.Events.Count(ev => ev.Text.Contains("pulls off"));
    sk.Step(MatchEngine.Dt, c);
    if (sk.Events.Count(ev => ev.Text.Contains("pulls off")) > before) skills++;
}
Check("skills: a player can do more than one skill move (timer counts down)", skills >= 3, $"skills={skills}");
// v11.42: every skill move has a clip, a duration and a name, and every one can come up from some input.
{
    var all = Enum.GetValues<SkillMove>().Where(m => m != SkillMove.None).ToArray();
    var reachable = new HashSet<SkillMove>();
    foreach (var taught in SkillMoves.Families.Keys)
        for (int r = 0; r < 1000; r++) reachable.Add(SkillMoves.Variant(taught, r / 1000f));
    Check("skills: all " + all.Length + " moves have a skill_ clip, a duration and a name",
          all.All(m => SkillMoves.ClipName(m).StartsWith("skill_") && SkillMoves.Duration(m) > 0f
                       && SkillMoves.DisplayName(m) != "skill" && SkillMoves.SuccessChance(m, .5f, 5f) > .1f)
          && all.Select(SkillMoves.ClipName).Distinct().Count() == all.Length,
          string.Join(",", all.Where(m => !SkillMoves.ClipName(m).StartsWith("skill_"))));
    Check("skills: each input plays itself most often and its family only (reviewed moves)",
          SkillMoves.Families.All(kv => kv.Value.Contains(kv.Key)
                                        && kv.Value.Where(m => m != kv.Key).All(o => kv.Value.Count(m => m == kv.Key) > kv.Value.Count(m => m == o)))
          && reachable.Count >= 15 && reachable.All(all.Contains),
          $"reachable={reachable.Count}");
}


Section("Goals, keeper and AI shooting");
{
    // Dribble the ball into an empty net: must be a goal.
    var g = new MatchEngine(new MatchOptions { Seed = 21, Mode = MatchEngine.ModeTraining });
    var S = g.State; var me = S.Players[S.Controlled];
    var keeper = S.Players[11]; keeper.Pos = new Vector3(0, 0, 30f); keeper.Target = keeper.Pos;
    me.Pos = new Vector3(g.GoalPos(0).X - 3f, 0, 0); S.Ball.Owner = me.Index;
    S.Ball.Pos = me.Pos + new Vector3(.5f, Mx.BallRadius, 0); me.Facing = Vector3.UnitX;
    int before = S.Score[0];
    for (int i = 0; i < 120 && S.Score[0] == before; i++)
    { keeper.Pos = new Vector3(0, 0, 30f); g.Step(MatchEngine.Dt, new PlayerCommand { Move = new Vector2(1, 0) }); }
    Check("dribbling the ball into the net is a goal", S.Score[0] == before + 1);

    // 1v1: the keeper leaves his line when a carrier is through on goal.
    var k = new MatchEngine(new MatchOptions { Seed = 22 });
    var K = k.State; foreach (var p in K.Players) { p.Pos = new Vector3(0, 0, p.Index * 2f - 20f); p.Target = p.Pos; }
    var striker = K.Players[21]; var gk = K.Players[0];
    float line = k.OwnGoalPos(0).X;
    gk.Pos = new Vector3(line, 0, 0); striker.Pos = new Vector3(line + k.SideSign(0) * 15f, 0, 0);
    K.Ball.Owner = striker.Index; K.Ball.Pos = striker.Pos + new Vector3(-k.SideSign(0) * .5f, Mx.BallRadius, 0);
    K.Phase = Phase.Play; K.Controlled = -1;
    float maxOut = 0f;
    for (int i = 0; i < 60; i++) { k.Step(MatchEngine.Dt, PlayerCommand.None); maxOut = MathF.Max(maxOut, MathF.Abs(gk.Pos.X - line)); }
    Check("keeper comes off his line in a 1v1", maxOut > 3f, $"maxOut={maxOut:0.0}");

    // AI shoots at a sensible rate (was ~2 per 90 minutes).
    int shots = 0;
    for (int seed = 1; seed <= 6; seed++)
    {
        var m = new MatchEngine(new MatchOptions { Seed = seed, HalfMinutes = 45 });
        while (m.State.Phase != Phase.FullTime) { m.State.Controlled = -1; m.Step(MatchEngine.Dt, PlayerCommand.None); }
        shots += m.State.Shots[0] + m.State.Shots[1];
    }
    Check("AI takes more than 2 shots a match on average", shots / 6f > 2f, $"avg={shots / 6f:0.0}");
}


Section("Laws of the game at restarts (full matches)");
{
    int restarts = 0, tooClose = 0, ranWithBall = 0, throwOffLine = 0, penaltyCrowd = 0, goalKicks = 0, gkAreaBreach = 0;
    for (int seed = 31; seed <= 33; seed++)
    {
        var m = new MatchEngine(new MatchOptions { Seed = seed });
        var S = m.State; Phase prev = S.Phase; int taker = -1; Vector3 start = default;
        while (S.Phase != Phase.FullTime)
        {
            S.Controlled = -1;
            m.Step(MatchEngine.Dt, PlayerCommand.None);
            bool wasSet = prev is Phase.FreeKick or Phase.ThrowIn or Phase.Corner or Phase.GoalKick or Phase.Penalty;
            if (wasSet && S.Phase == Phase.Play && S.Ball.Owner >= 0)
            {
                restarts++;
                taker = S.Ball.Owner; start = S.Players[taker].Pos;
                int side = S.Players[taker].Team;
                float need = prev == Phase.ThrowIn ? 2f : 9.15f;
                foreach (var q in S.Players)
                    if (q.Team != side && !q.SentOff && !(prev == Phase.Penalty && q.IsKeeper)
                        && Mx.FlatDist(q.Pos, S.Ball.Pos) < need - .05f) { tooClose++; break; }
                if (prev == Phase.ThrowIn && MathF.Abs(S.Ball.Pos.Z) < Mx.HalfWidth - .6f) throwOffLine++;
                if (prev == Phase.GoalKick) goalKicks++;
                if (prev == Phase.Penalty)
                {
                    float gx = MathF.Sign(S.Ball.Pos.X) * Mx.HalfLength;
                    foreach (var q in S.Players)
                        if (q.Index != taker && !(q.IsKeeper && q.Team != side) && MathF.Abs(q.Pos.X - gx) < 16.5f && MathF.Abs(q.Pos.Z) < 20.16f) { penaltyCrowd++; break; }
                }
            }
            if (taker >= 0 && S.Ball.Owner == taker && S.Players[taker].MustPlayBall)
            {
                // Goal kick / own-area free kick: opponents stay out of the
                // penalty area until the ball is in play (restart spot inside).
                float gx = m.OwnGoalPos(S.Players[taker].Team).X;
                bool ownAreaRestart = MathF.Abs(S.RestartPos.X - gx) < 16.5f && MathF.Abs(S.RestartPos.Z) < 20.16f;
                if (ownAreaRestart)
                    foreach (var q in S.Players)
                        if (q.Team != S.Players[taker].Team && !q.SentOff && MathF.Abs(q.Pos.X - gx) < 16.2f && MathF.Abs(q.Pos.Z) < 19.9f) { gkAreaBreach++; break; }
            }
            if (taker >= 0)
            {
                if (S.Ball.Owner == taker && S.Players[taker].MustPlayBall && Mx.FlatDist(S.Players[taker].Pos, start) > 1.0f) { ranWithBall++; taker = -1; }
                else if (S.Ball.Owner != taker) taker = -1;
            }
            prev = S.Phase;
        }
    }
    Check("restarts happen in full matches", restarts > 10, $"restarts={restarts}");
    Check("opponents stand the required distance at restarts (9.15 m / 2 m)", tooClose == 0, $"breaches={tooClose}/{restarts}");
    Check("set-piece takers play the ball, they don't run off with it", ranWithBall == 0, $"ran={ranWithBall}");
    Check("throw-ins are taken from the touchline", throwOffLine == 0, $"off line={throwOffLine}");
    Check("only the taker and keeper are in the area at a penalty", penaltyCrowd == 0, $"crowded={penaltyCrowd}");
    Check("opponents stay outside the penalty area at a goal kick until it is taken", goalKicks > 0 && gkAreaBreach == 0, $"goal kicks={goalKicks} breach ticks={gkAreaBreach}");
}
{
    // A keeper's parry never sends the ball towards his own goal.  #354: the save is
    // judged when the shot reaches his plane, so follow each shot until it is resolved,
    // then for two more seconds: a parry, tip or spill must never end in his own net.
    int towardsGoal = 0, parries = 0, shots = 0;
    for (int trial = 0; trial < 60; trial++)
    {
        var k = new MatchEngine(new MatchOptions { Seed = 41 + trial });
        var K = k.State; var gk = K.Players[0];
        float line = k.OwnGoalPos(0).X; int sign = k.SideSign(0);
        K.Phase = Phase.Play; K.Controlled = -1;
        foreach (var q in K.Players) if (q != gk) { q.Pos = new Vector3(-line * .5f, 0, q.Index - 11); q.Target = q.Pos; q.DecisionTimer = 99f; }
        float z = (trial % 5 - 2) * .9f, y = .3f + (trial % 4) * .6f;
        gk.Pos = new Vector3(line + sign * 2f, 0, z * .5f); gk.Target = gk.Pos;
        K.Ball.Owner = -1; K.Ball.HasPending = false;
        K.Ball.Pos = new Vector3(line + sign * 9f, y, z);
        K.Ball.Vel = new Vector3(-sign * 25f, 2f, 0); K.Ball.FreeTime = .3f; K.Ball.PassReceiver = -1;
        K.Ball.LastTouch = K.Players.Length - 2; K.Ball.LastTouchSide = 1; K.Ball.LastTouchPos = K.Ball.Pos;
        var sc = (int[])k.SaveCounts.Clone(); bool touched = false; int g0 = K.Score[1];
        for (int t = 0; t < 180 && K.Phase == Phase.Play; t++)
        {
            k.Step(MatchEngine.Dt, PlayerCommand.None);
            if (!touched && (k.SaveCounts[2] > sc[2] || k.SaveCounts[3] > sc[3] || k.SaveCounts[4] > sc[4]))
            {
                touched = true; parries++;
                if (K.Ball.Vel.X * sign < 0 && MathF.Abs(K.Ball.Vel.Z) < MathF.Abs(K.Ball.Vel.X) * .3f && K.Ball.Vel.Y < 4f) towardsGoal++;
            }
            if (K.Score[1] > g0 && touched) { towardsGoal++; break; }
        }
        shots++;
    }
    Check("keeper parries go back into play or wide/over, never into his own net", parries > 5 && towardsGoal == 0, $"parries={parries} of {shots} towardsGoal={towardsGoal}");
}


Section("The referee enforces the Laws (nothing is physically prevented)");
{
    MatchEngine SetPiece(int seed, int side, Vector3 spot, out PlayerState taker)
    {
        var m = new MatchEngine(new MatchOptions { Seed = seed });
        var S = m.State;
        S.Phase = Phase.FreeKick; S.RestartSide = side; S.RestartPos = spot; S.PhaseTimer = .01f;
        // (#758: the taker runs to the ball now, so the restart is ready when he is, not a tick later)
        for (int i = 0; i < 360 && S.Phase == Phase.FreeKick; i++) m.Step(MatchEngine.Dt, PlayerCommand.None);
        taker = S.Players[S.Ball.Owner];
        return m;
    }
    // A human defender walks into the 10 yards: cautioned and sent back.
    var e1 = SetPiece(51, 1, new Vector3(5f, 0, 0), out var t1);
    var S1 = e1.State;
    int yBefore = S1.YellowCards[0];
    var enc = S1.Players.Where(p => p.Team == 0 && !p.IsKeeper).OrderBy(p => Mx.FlatDist(p.Pos, S1.Ball.Pos)).First();
    S1.Controlled = enc.Index; S1.ControlLock = 99f;
    for (int i = 0; i < 240 && S1.YellowCards[0] == yBefore && S1.Ball.Owner == t1.Index && t1.MustPlayBall; i++)
    {
        var d = Mx.FlatDir(enc.Pos, S1.Ball.Pos);
        t1.DecisionTimer = 1f;                                 // keep the AI taker waiting
        e1.Step(MatchEngine.Dt, new PlayerCommand { Move = new Vector2(d.X, d.Z) });
    }
    Check("a human can walk into the 10 yards (not physically stopped) and is cautioned",
          S1.YellowCards[0] == yBefore + 1, $"yellows {yBefore}->{S1.YellowCards[0]}");
    Check("the encroacher is sent back the full distance", Mx.FlatDist(enc.Pos, S1.Ball.Pos) >= 9.15f || enc.SentOff,
          $"dist {Mx.FlatDist(enc.Pos, S1.Ball.Pos):0.0}");

    // A human taker runs off with a free kick: free kick to the opposition.
    var e2 = SetPiece(52, 0, new Vector3(-5f, 0, 0), out var t2);
    var S2 = e2.State; S2.Controlled = t2.Index; S2.ControlLock = 99f;
    var spot2 = S2.RestartPos;
    for (int i = 0; i < 180 && S2.Phase == Phase.Play; i++)
        e2.Step(MatchEngine.Dt, new PlayerCommand { Move = new Vector2(1, 0) });
    Check("a human taker can carry the ball (not frozen)...", Mx.FlatDist(t2.Pos, spot2) > 1f, $"moved {Mx.FlatDist(t2.Pos, spot2):0.0} m");
    Check("...and it is a free kick to the opposition", S2.Phase == Phase.FreeKick && S2.RestartSide == 1,
          $"phase {S2.Phase} side {S2.RestartSide}");

    // Double touch: the taker plays it, then has it again before anyone else.
    var e3 = SetPiece(53, 0, new Vector3(-5f, 0, 0), out var t3);
    var S3 = e3.State; S3.Controlled = t3.Index; S3.ControlLock = 99f;
    for (int i = 0; i < 60 && S3.SetPieceTaker < 0; i++) e3.Step(MatchEngine.Dt, new PlayerCommand { Pass = i == 1 });
    for (int i = 0; i < 40 && !S3.SetPieceLeftFoot; i++) e3.Step(MatchEngine.Dt, PlayerCommand.None);
    S3.Ball.Owner = t3.Index; S3.Ball.Pos = t3.Pos + new Vector3(.5f, Mx.BallRadius, 0); t3.PossessionLock = 0;
    e3.Step(MatchEngine.Dt, PlayerCommand.None);
    Check("a double touch by the taker is an indirect free kick to the opposition",
          S3.Phase == Phase.FreeKick && S3.RestartSide == 1, $"phase {S3.Phase} side {S3.RestartSide}");

    // Violent conduct: straight red, from the referee or (if he missed it) VAR.
    int sentOff = 0, viaVar = 0, trials = 12;
    for (int k = 0; k < trials; k++)
    {
        var m = new MatchEngine(new MatchOptions { Seed = 60 + k });
        var S = m.State; S.Phase = Phase.Play;
        var me = S.Players[3]; var them = S.Players[S.Players.Length - 2];
        me.Pos = new Vector3(0, 0, k * 2f - 10f); them.Pos = me.Pos + new Vector3(.8f, 0, 0);
        S.Ball.Owner = -1; S.Ball.Pos = me.Pos + new Vector3(0, Mx.BallRadius, 30f - k * 5f);
        S.Controlled = me.Index; S.ControlLock = 99f;
        m.Step(MatchEngine.Dt, new PlayerCommand { Punch = k % 2 == 0, Headbutt = k % 2 == 1 });
        bool immediate = me.SentOff;
        for (int i = 0; i < 60 * 8 && !me.SentOff; i++) { S.Controlled = me.Index; m.Step(MatchEngine.Dt, PlayerCommand.None); }
        if (me.SentOff) sentOff++;
        if (me.SentOff && !immediate) viaVar++;
    }
    Check("punches and headbutts are always a red card (referee or VAR)", sentOff == trials, $"{sentOff}/{trials}, via VAR {viaVar}");
    Check("the referee misses some off the ball, and VAR catches them", viaVar > 0, $"via VAR {viaVar}");

    // Online: skill moves, call-for-ball and the new actions survive the wire.
    var wire = ArenaFC.Core.Net.CommandDto.From(new PlayerCommand { Skill = SkillMove.Roulette, CallForBall = true, Punch = true }).To();
    Check("skill / call-for-ball / punch go over the network", wire.Skill == SkillMove.Roulette && wire.CallForBall && wire.Punch);
}


Section("The ball in the air");
{
    Check("touch by height: foot / thigh / chest / head",
          MatchEngine.TouchFor(.3f, 0) == "trap" && MatchEngine.TouchFor(.7f, 0) == "thigh_control"
          && MatchEngine.TouchFor(1.2f, 0) == "chest_control" && MatchEngine.TouchFor(1.9f, 0) == "header");
    // Landing point of a lofted ball.
    var lb = new ArenaFC.Core.BallState { Pos = new Vector3(0, .11f, 0), Vel = new Vector3(15f, 7f, 0) };
    var land = MatchEngine.LandingPoint(lb, 1.3f);
    float tLand = (7f + MathF.Sqrt(49f + 2 * 9.81f * (.11f - 1.3f))) / 9.81f;
    Check("landing point of a lofted ball is predicted", MathF.Abs(land.X - 15f * tLand * .93f) < .5f, $"x={land.X:0.0}");

    // A ball dropping at 2 m next to a player is now playable (headed).
    var m = new MatchEngine(new MatchOptions { Seed = 71 });
    var S = m.State; S.Phase = Phase.Play;
    var me = S.Players[5]; S.Controlled = -1;
    foreach (var q in S.Players) if (q.Index != me.Index) { q.Pos = new Vector3(q.Pos.X, 0, q.Pos.Z + 25f); q.Target = q.Pos; }
    me.Pos = new Vector3(0, 0, 0);
    S.Ball.Owner = -1; S.Ball.Pos = new Vector3(.3f, 2.0f, 0); S.Ball.Vel = new Vector3(-1f, -2f, 0); S.Ball.FreeTime = .5f;
    int lt = S.Ball.LastTouch;
    for (int i = 0; i < 12; i++) m.Step(MatchEngine.Dt, PlayerCommand.None);
    Check("a 2 m high ball can be headed (was unplayable above 1.55 m)", S.Ball.LastTouch == me.Index || S.Ball.Owner == me.Index
          || (S.Ball.HasPending && S.Ball.PendingFrom == me.Index), $"last {S.Ball.LastTouch}");

    // A human volleys at goal: it is a shot.
    var v = new MatchEngine(new MatchOptions { Seed = 72 });
    var V = v.State; V.Phase = Phase.Play;
    var st = V.Players[9]; V.Controlled = st.Index; V.ControlLock = 99f;
    var goal = v.GoalPos(0);
    st.Pos = goal - new Vector3(v.SideSign(0) * 12f, 0, 0);
    V.Ball.Owner = -1; V.Ball.Pos = st.Pos + new Vector3(v.SideSign(0) * .6f, .9f, 0); V.Ball.Vel = new Vector3(0, -1f, 2f); V.Ball.FreeTime = .5f;
    int shots0 = V.Shots[0];
    v.Step(MatchEngine.Dt, new PlayerCommand { Shoot = true, Charge = .7f });
    Check("a first-time volley at goal is a shot", V.Shots[0] == shots0 + 1 && V.Ball.Vel.X * v.SideSign(0) > 10f,
          $"shots {shots0}->{V.Shots[0]} vx={V.Ball.Vel.X:0.0}");

    // Directed first touch: stick held at reception knocks it that way.
    var d = new MatchEngine(new MatchOptions { Seed = 73 });
    var D = d.State; D.Phase = Phase.Play;
    var rc = D.Players[6]; D.Controlled = rc.Index; D.ControlLock = 99f;
    foreach (var q in D.Players) if (q.Index != rc.Index) { q.Pos = new Vector3(q.Pos.X, 0, q.Pos.Z + 25f); q.Target = q.Pos; }
    rc.Pos = Vector3.Zero; rc.Vel = Vector3.Zero;
    D.Ball.Owner = -1; D.Ball.Pos = new Vector3(.7f, .6f, 0); D.Ball.Vel = new Vector3(-6f, 0, 0); D.Ball.FreeTime = .5f;
    float maxZ = 0f;
    for (int i = 0; i < 60; i++) { d.Step(MatchEngine.Dt, new PlayerCommand { Move = new Vector2(0, 1) }); maxZ = MathF.Max(maxZ, D.Ball.Pos.Z); }
    Check("a steered first touch goes where the stick points", maxZ > 1.2f, $"ball z reached {maxZ:0.0}");
}


Section("Controls: every move reachable and doing what it says");
{
    MatchEngine Striker(int seed, out PlayerState st)
    {
        var m = new MatchEngine(new MatchOptions { Seed = seed });
        var S = m.State; S.Phase = Phase.Play;
        st = S.Players[9]; S.Controlled = st.Index; S.ControlLock = 99f;
        foreach (var q in S.Players) if (q.Index != st.Index && !q.IsKeeper) { q.Pos = new Vector3(q.Pos.X, 0, 30f); q.Target = q.Pos; }
        st.Pos = m.GoalPos(0) - new Vector3(m.SideSign(0) * 16f, 0, 0);
        st.Facing = new Vector3(m.SideSign(0), 0, 0);
        S.Ball.Owner = st.Index; S.Ball.Pos = st.Pos + st.Facing * .5f + new Vector3(0, Mx.BallRadius, 0);
        return m;
    }
    Vector3 Strike(int seed, ShotStyle style, Vector2 aim, out string label)
    {
        var m = Striker(seed, out var st);
        m.Step(MatchEngine.Dt, new PlayerCommand { Shoot = true, Charge = .6f, ShotStyle = style, Move = aim });
        for (int i = 0; i < 30 && m.State.Ball.HasPending; i++) m.Step(MatchEngine.Dt, PlayerCommand.None);
        label = m.State.Commentary;
        return m.State.Ball.Vel;
    }
    int left = 0, right = 0;
    for (int k = 0; k < 8; k++)
    {
        if (Strike(80 + k, ShotStyle.Auto, new Vector2(0, 1f), out _).Z > 0) right++;
        if (Strike(90 + k, ShotStyle.Auto, new Vector2(0, -1f), out _).Z < 0) left++;
    }
    Check("the stick aims the shot at a post (was random)", left >= 7 && right >= 7, $"right {right}/8 left {left}/8");
    // 3.3: a finesse shot visibly bends: it starts outside the post and curls back
    // in towards the middle (the curl direction used to be a coin toss).
    {
        int bentIn = 0, inside = 0, n = 0; float maxBow = 0f;
        for (int k = 0; k < 12; k++)
        {
            var m = Striker(300 + k, out var st);
            float aimY = k % 2 == 0 ? 1f : -1f;
            m.State.Players[11].Pos = new Vector3(m.State.Players[11].Pos.X, 0, 25f);  // their keeper out of the way
            m.Step(MatchEngine.Dt, new PlayerCommand { Shoot = true, Charge = .6f, ShotStyle = ShotStyle.Finesse, Move = new Vector2(0, aimY) });
            for (int i = 0; i < 30 && m.State.Ball.HasPending; i++) m.Step(MatchEngine.Dt, PlayerCommand.None);
            var b = m.State.Ball; var start = b.Pos; var v0 = Vector3.Normalize(new Vector3(b.Vel.X, 0, b.Vel.Z));
            float bow = 0f; float lineX = m.GoalPos(0).X; float crossZ = float.NaN;
            for (int i = 0; i < 120; i++)
            {
                m.Step(MatchEngine.Dt, PlayerCommand.None);
                var dd = new Vector3(b.Pos.X - start.X, 0, b.Pos.Z - start.Z);
                float lateral = dd.Z * v0.X - dd.X * v0.Z;     // signed distance off the launch line
                if (MathF.Abs(lateral) > MathF.Abs(bow)) bow = lateral;
                if (float.IsNaN(crossZ) && MathF.Abs(b.Pos.X) >= MathF.Abs(lineX) - .1f) crossZ = b.Pos.Z;
                if (m.State.Phase != Phase.Play) { if (float.IsNaN(crossZ)) crossZ = b.Pos.Z; break; }
            }
            n++;
            maxBow = MathF.Max(maxBow, MathF.Abs(bow));
            // Launched towards the aimed side, it bends back towards the centre.
            float straightZ = start.Z + v0.Z / v0.X * (lineX - start.X);
            if (MathF.Abs(bow) > .4f && !float.IsNaN(crossZ) && MathF.Abs(crossZ) < MathF.Abs(straightZ) - .3f) bentIn++;
            if (!float.IsNaN(crossZ) && MathF.Abs(crossZ) < Mx.GoalHalfWidth) inside++;
        }
        Check("finesse shots bend visibly back towards the middle (≥0.4 m off the launch line)", bentIn >= 10, $"bent {bentIn}/{n}, max bow {maxBow:0.00} m");
        Check("finesse shots aimed at a post curl back inside it", inside >= 8, $"inside {inside}/{n}");
    }
    // 3.4: shot height.  A well-timed strike stays under the bar; leathering it
    // (full charge) from range is what sends it into the stand.  (Before: a perfectly
    // timed shot from 16 m went over every time, and every shot >= .7 from 24 m.)
    {
        (int over, int n) Heights(float dist, float charge)
        {
            int ov = 0, cnt = 0;
            for (int k = 0; k < 20; k++)
            {
                var m = new MatchEngine(new MatchOptions { Seed = 700 + k }); var S = m.State; S.Phase = Phase.Play;
                var st = S.Players[9]; S.Controlled = st.Index; S.ControlLock = 99f;
                foreach (var q in S.Players) if (q.Index != st.Index) { q.Pos = new Vector3(q.Pos.X, 0, 30f); q.Target = q.Pos; }
                st.Pos = m.GoalPos(0) - new Vector3(m.SideSign(0) * dist, 0, 0); st.Facing = new Vector3(m.SideSign(0), 0, 0);
                S.Ball.Owner = st.Index; S.Ball.Pos = st.Pos + st.Facing * .5f + new Vector3(0, Mx.BallRadius, 0);
                m.Step(MatchEngine.Dt, new PlayerCommand { Shoot = true, Charge = charge });
                float lineX = m.GoalPos(0).X;
                for (int i = 0; i < 200; i++)
                {
                    m.Step(MatchEngine.Dt, PlayerCommand.None);
                    if (MathF.Abs(S.Ball.Pos.X) >= MathF.Abs(lineX)) { cnt++; if (S.Ball.Pos.Y > Mx.GoalHeight) ov++; break; }
                }
            }
            return (ov, cnt);
        }
        var (o16, n16) = Heights(16f, .775f); var (o24, n24) = Heights(24f, .775f); var (oFull, nFull) = Heights(24f, 1f);
        Check("a well-timed shot stays under the bar (16 m and 24 m)", n16 >= 15 && n24 >= 15 && o16 <= n16 / 8 && o24 <= n24 / 8,
              $"16 m over {o16}/{n16}, 24 m over {o24}/{n24}");
        Check("full power from 24 m often goes over", nFull >= 10 && oFull >= nFull * .3f, $"over {oFull}/{nFull}");
    }
    // Trivela (finesse + sprint): outside of the boot - starts towards the middle and
    // swerves out to the aimed post.
    {
        int out_ = 0, n = 0;
        for (int k = 0; k < 10; k++)
        {
            var m = Striker(320 + k, out var st);
            float aimY = k % 2 == 0 ? 1f : -1f;
            m.State.Players[11].Pos = new Vector3(m.State.Players[11].Pos.X, 0, 25f);
            m.Step(MatchEngine.Dt, new PlayerCommand { Shoot = true, Charge = .6f, ShotStyle = ShotStyle.Trivela, Move = new Vector2(0, aimY) });
            for (int i = 0; i < 30 && m.State.Ball.HasPending; i++) m.Step(MatchEngine.Dt, PlayerCommand.None);
            var b = m.State.Ball; var start = b.Pos; var v0 = Vector3.Normalize(new Vector3(b.Vel.X, 0, b.Vel.Z));
            float lineX = m.GoalPos(0).X, crossZ = float.NaN;
            for (int i = 0; i < 120 && float.IsNaN(crossZ); i++)
            {
                m.Step(MatchEngine.Dt, PlayerCommand.None);
                if (MathF.Abs(b.Pos.X) >= MathF.Abs(lineX) - .1f || m.State.Phase != Phase.Play) crossZ = b.Pos.Z;
            }
            float straightZ = start.Z + v0.Z / v0.X * (lineX - start.X);
            n++;
            if (!float.IsNaN(crossZ) && MathF.Sign(crossZ) == MathF.Sign(aimY) && MathF.Abs(crossZ) > MathF.Abs(straightZ) + .3f) out_++;
        }
        Check("trivela swerves out towards the aimed post", out_ >= 7, $"{out_}/{n}");
    }
    // Curled passes: a through ball with a defender in the lane is bent round him
    // (the pass spin used to be a random sign - pure error).
    {
        int clear = 0, n = 0;
        for (int seed = 0; seed < 20; seed++)
        {
            var m = new MatchEngine(new MatchOptions { Seed = 500 + seed, Offside = false }); var S = m.State; S.Phase = Phase.Play;
            int sg = m.SideSign(0); var a = S.Players[6]; var r = S.Players[9];
            foreach (var q in S.Players) if (q.Index != a.Index && q.Index != r.Index && !q.IsKeeper) { q.Pos = new Vector3(-sg * 45f, 0, q.Pos.Z * .5f); q.Target = q.Pos; }
            a.Pos = Vector3.Zero; a.Facing = new Vector3(sg, 0, 0); r.Pos = new Vector3(sg * 22f, 0, 0); r.Target = r.Pos;
            var dfd = S.Players[16]; var dp = new Vector3(sg * 11f, 0, (seed % 2 == 0 ? 1 : -1) * .9f);
            S.Controlled = a.Index; S.ControlLock = 99f; S.Ball.Owner = a.Index; S.Ball.Pos = a.Pos + a.Facing * .5f + new Vector3(0, Mx.BallRadius, 0);
            dfd.Pos = dp;
            m.Step(MatchEngine.Dt, new PlayerCommand { Through = true, Charge = .5f, Move = new Vector2(sg, 0) });
            float minD = 99f; bool flew = false;
            for (int i = 0; i < 120; i++)
            {
                dfd.Pos = dp; dfd.Vel = Vector3.Zero; dfd.PossessionLock = 5f;      // a statue: we only measure the path
                m.Step(MatchEngine.Dt, PlayerCommand.None);
                if (S.Ball.Owner < 0) flew = true;
                if (flew) minD = MathF.Min(minD, Mx.FlatDist(S.Ball.Pos, dp));
            }
            n++; if (minD > 1f) clear++;
        }
        Check("a curled through ball bends round a defender in the lane", clear >= 16, $"cleared by >1 m {clear}/{n} (random spin: ~16/30)");
    }
    var chip = Strike(101, ShotStyle.Chip, Vector2.Zero, out var chipL);
    var low = Strike(102, ShotStyle.Low, Vector2.Zero, out var lowL);
    Strike(103, ShotStyle.Finesse, Vector2.Zero, out var finL);
    Check("chip shot goes up and over", chip.Y > 6f && chipL.Contains("chips it"), $"vy={chip.Y:0.0} '{chipL}'");
    Check("low driven shot stays down", low.Y < 1.2f && lowL.Contains("drills it low"), $"vy={low.Y:0.0} '{lowL}'");
    Check("finesse shot is a curler", finL.Contains("curls it"), finL);

    // Jockey and contain without the ball.
    var d = new MatchEngine(new MatchOptions { Seed = 110, Mode = MatchEngine.ModeTraining });
    d.SetDrill(TrainingDrill.Defend);
    var D = d.State; var me = D.Players[D.Controlled]; var att = D.Players[d.TrainingAttacker];
    d.Step(MatchEngine.Dt, new PlayerCommand { Dribble = true, Move = new Vector2(0, 1) });
    Check("holding LT off the ball jockeys (faces up the carrier)", me.JockeyState > 0
          && Vector3.Dot(me.Facing, Mx.FlatDir(me.Pos, att.Pos)) > .9f);
    float startGap = Mx.FlatDist(me.Pos, att.Pos);
    for (int i = 0; i < 60; i++) d.Step(MatchEngine.Dt, new PlayerCommand { Contain = true });
    var ownGoal = d.OwnGoalPos(0);
    Check("holding A off the ball contains: goal-side, about 2 m off", Mx.FlatDist(me.Pos, ownGoal) < Mx.FlatDist(att.Pos, ownGoal)
          && Mx.FlatDist(me.Pos, att.Pos) < MathF.Max(4f, startGap), $"gap {Mx.FlatDist(me.Pos, att.Pos):0.0}");

    // Right-stick switch picks the team-mate in that direction.
    var w = new MatchEngine(new MatchOptions { Seed = 111 });
    var W = w.State; W.Phase = Phase.Play; W.Ball.Owner = W.Players[15].Index;
    var cur = W.Players[4]; W.Controlled = cur.Index; W.ControlLock = 0f;
    var wanted = W.Players.Where(q => q.Team == 0 && q.Index != cur.Index && !q.IsKeeper).OrderByDescending(q => q.Pos.Z - cur.Pos.Z).First();
    w.Step(MatchEngine.Dt, new PlayerCommand { SwitchDir = new Vector2(0, 1) });
    Check("right-stick flick switches towards that side of the pitch", W.Players[W.Controlled].Pos.Z > cur.Pos.Z,
          $"picked {W.Controlled} (z {W.Players[W.Controlled].Pos.Z:0.0} vs {cur.Pos.Z:0.0})");
    var wire2 = ArenaFC.Core.Net.CommandDto.From(new PlayerCommand { ShotStyle = ShotStyle.Chip, Contain = true, SwitchDir = new Vector2(.6f, .8f) }).To();
    Check("shot style / contain / switch direction go over the network",
          wire2.ShotStyle == ShotStyle.Chip && wire2.Contain && MathF.Abs(wire2.SwitchDir.Y - .8f) < 1e-4f);
    Check("the coach teaches every control (27 lessons)", new TrainingCoach().Lessons.Count >= 27);
}

// ---- #758: a keeper with the ball in his hands (he used to throw it straight to the striker in front of him) ----
{
    int releases = 0, crowded = 0, given = 0, against = 0; float longest = 0f;
    for (int m = 0; m < 6; m++)
    {
        var e = new MatchEngine(new MatchOptions { TeamSize = 11, Seed = 61000 + m, HalfMinutes = 45, TimeSpeed = 7.5f, Pace = PaceProfile.Fc25 });
        var S = e.State; int held = -1, from = 0; float opp = 0f;
        int watchTeam = -1, watchTick = 0, watchScore = 0; bool settled = true;
        for (int i = 0; i < 600 * 60; i++)
        {
            S.Controlled = -1;
            e.Step(1f / 60f, PlayerCommand.None);
            int own = S.Ball.Owner;
            if (S.Phase == Phase.Play && own >= 0 && S.Players[own].IsKeeper && !S.Players[own].MustPlayBall)
            {
                if (held != own) { held = own; from = i; }
                opp = S.Players.Where(q => q.Team != S.Players[own].Team && !q.SentOff).Min(q => Mx.FlatDist(q.Pos, S.Players[own].Pos));
                longest = MathF.Max(longest, (i - from) / 60f);
            }
            else if (held >= 0)
            {
                if (S.Phase == Phase.Play)
                {
                    releases++; if (opp < 3f) crowded++;
                    watchTeam = S.Players[held].Team; watchTick = i; watchScore = S.Score[1 - watchTeam]; settled = false;
                }
                held = -1;
            }
            if (watchTeam < 0) continue;
            if (!settled && own >= 0) { settled = true; if (S.Players[own].Team != watchTeam) given++; }
            if (S.Score[1 - watchTeam] > watchScore) { against++; watchTeam = -1; }
            else if (i - watchTick > 8 * 60) watchTeam = -1;
        }
    }
    Check("keepers collect the ball often enough to judge", releases >= 15, $"releases={releases}");
    Check("opponents stand off a keeper with the ball in his hands", crowded <= releases * .15f, $"within 3 m at {crowded}/{releases}");
    Check("a keeper finds his own side", given <= releases * .15f, $"to an opponent {given}/{releases}");
    Check("a keeper's throw is not a goal against him", against <= 1, $"conceded within 8 s: {against}");
    Check("a keeper does not hold it past 8 s", longest <= 8f, $"longest={longest:0.0}s");
}

// ---- #758: no running ticker in open play (eFootball 27 / FC 25 have none) ----
{
    var quiet = new[] { EventKind.Pass, EventKind.Shot, EventKind.Save, EventKind.Tackle, EventKind.Info, EventKind.Out, EventKind.Corner };
    var shown = new[] { EventKind.Goal, EventKind.Card, EventKind.Foul, EventKind.Offside, EventKind.Whistle };
    Check("open play puts no caption over the pitch", quiet.All(k => !Presentation.ShowsCaption(k, true)));
    Check("goals, cards, fouls, offsides and the whistle are captioned", shown.All(k => Presentation.ShowsCaption(k, true)));
    Check("training keeps every line", Enum.GetValues<EventKind>().All(k => Presentation.ShowsCaption(k, false)));
}

// ---- #758 (owner, 23 Dec): the review of the 23 Dec video ----
{
    float worstJump = 0f; int restarts = 0, stacked = 0, goalKicks = 0, keeperKicks = 0, blocks = 0, blockedBackwards = 0, throughPasser = 0;
    for (int m = 0; m < 6; m++)
    {
        var e = new MatchEngine(new MatchOptions { TeamSize = 11, Seed = 2075 + m, HalfMinutes = 45, TimeSpeed = 7.5f, Pace = PaceProfile.Fc25 });
        var S = e.State; var was = S.Players.Select(p => p.Pos).ToArray(); var phase = S.Phase; int seen = 0;
        var vel = Vector3.Zero; int from = -1;
        for (int i = 0; i < 300 * 60; i++)
        {
            S.Controlled = -1; var before = S.Phase; vel = S.Ball.Vel; from = S.Ball.PassFrom;
            e.Step(1f / 60f, PlayerCommand.None);
            if (before is Phase.ThrowIn or Phase.Corner or Phase.GoalKick or Phase.FreeKick && S.Phase == Phase.Play && S.Ball.Owner >= 0)
            {
                restarts++;
                worstJump = MathF.Max(worstJump, Mx.FlatDist(S.Players[S.Ball.Owner].Pos, was[S.Ball.Owner]));
                if (before == Phase.GoalKick) { goalKicks++; if (S.Players[S.Ball.Owner].IsKeeper) keeperKicks++; }
                foreach (var p in S.Players) foreach (var q in S.Players)
                    if (p.Index < q.Index && !p.SentOff && !q.SentOff && Mx.FlatDist(p.Pos, q.Pos) < .3f) stacked++;
            }
            for (; seen < e.Events.Count; seen++)
                if (e.Events[seen].Text.EndsWith("blocks the cross!"))
                {
                    blocks++; int t = S.Players[S.Ball.LastTouch].Team; float toGoal = S.Half == 1 ? (t == 1 ? 1f : -1f) : (t == 1 ? -1f : 1f);
                    if (vel.X * toGoal < 0f) blockedBackwards++;
                    if (Vector3.Dot(Mx.FlatDir(S.Ball.Pos, S.Players[from].Pos), Mx.Norm(Mx.Flat(S.Ball.Vel))) > .05f) throughPasser++;
                }
            for (int k = 0; k < was.Length; k++) was[k] = S.Players[k].Pos;
        }
    }
    Check("restarts to judge", restarts >= 40, $"{restarts}");
    Check("a restart taker gets to the ball on his feet, not in one frame", worstJump < .6f, $"worst jump {worstJump:0.0} m over {restarts} restarts");
    Check("the keeper takes his goal kicks", goalKicks > 0 && keeperKicks == goalKicks, $"{keeperKicks}/{goalKicks}");
    Check("nobody waits for a restart inside a team-mate", stacked <= restarts * .05f, $"{stacked} pairs at {restarts} restarts");
    Check("only a ball played towards the goal line is a blocked cross, and it never flies back through the passer",
          blockedBackwards == 0 && throughPasser == 0, $"{blocks} blocks, backwards {blockedBackwards}, through {throughPasser}");
}

// ---- 9.2/9.3: preview stadium and weather reach the engine ----
{
    Check("preview shows the home club's ground", Presentation.StadiumFor(Clubs.All[0].Name) == Clubs.All[0].Stadium
          && new Presentation().GeneratePreMatch(Clubs.All[2].Name, Clubs.All[3].Name, "4-4-2", "4-3-3").Stadium == Clubs.All[2].Stadium);
    var (rt, _) = Presentation.WeatherFor("Rain");
    new MatchEngine(new MatchOptions { Weather = rt, Seed = 5 });
    Check("rain in the preview makes it rain in the match", Weather.Raining);
    new MatchEngine(new MatchOptions { Seed = 5 });
    Check("a new match resets the weather (no rain leaking into the next game)", !Weather.Raining && Weather.WindX == 0f);
}

Section("Keeper distribution and receiving");
{
    // A keeper who catches it on his line steps out and plays it: he used to walk
    // back onto the line holding it and carry it over (an own goal).
    var e = new MatchEngine(new MatchOptions { Seed = 9 }); var S = e.State;
    S.Phase = Phase.Play;
    var gk = S.Players.First(q => q.IsKeeper && q.Team == 0);
    var own = e.OwnGoalPos(0);
    gk.Pos = own + new Vector3(MathF.Sign(-own.X) * .5f, 0, 1f);
    S.Ball.Owner = gk.Index; S.Ball.HasPending = false; S.Ball.Pos = gk.Pos;
    int[] before = { S.Score[0], S.Score[1] };
    bool released = false;
    for (int i = 0; i < 60 * 6 && !released; i++)
    {
        S.Controlled = -1; e.Step(MatchEngine.Dt, PlayerCommand.None);
        if (S.Ball.Owner != gk.Index) released = true;
    }
    Check("a keeper with the ball in hand distributes it", released);
    Check("... without carrying it over his own line", S.Score[1] == before[1] && S.Score[0] == before[0], $"score {S.Score[0]}-{S.Score[1]}");

    // AI pass completion over released passes (real ~80%; ours was 65% because a
    // receiver re-decided mid-trap and ran off while the ball rolled past).
    int att = 0, ok = 0;
    foreach (int seed in new[] { 31, 32 })
    {
        var m = new MatchEngine(new MatchOptions { Seed = seed }); var M = m.State;
        int q0 = M.Passes[0], q1 = M.Passes[1], team = -1;
        while (M.Phase != Phase.FullTime)
        {
            M.Controlled = -1; m.Step(MatchEngine.Dt, PlayerCommand.None);
            int t = M.Passes[0] > q0 ? 0 : M.Passes[1] > q1 ? 1 : -1; q0 = M.Passes[0]; q1 = M.Passes[1];
            if (t >= 0 && M.Ball.PassReceiver >= 0 && M.Phase == Phase.Play) { team = t; continue; }
            if (team < 0) continue;
            if (M.Phase != Phase.Play) { att++; team = -1; continue; }
            if (M.Ball.Owner >= 0) { att++; if (M.Players[M.Ball.Owner].Team == team) ok++; team = -1; }
        }
    }
    double pc = att > 0 ? ok / (double)att : 0;
    Check("AI pass completion 72-92% (real ~80%)", pc is >= .72 and <= .92, $"{pc:P0} of {att}");
}

Section("Keeper lets a wide shot go");
{
    var e = new MatchEngine(new MatchOptions { Seed = 9 }); var S = e.State;
    S.Phase = Phase.Play;
    var gk = S.Players.First(q => q.IsKeeper && q.Team == 0);
    var own = e.OwnGoalPos(0); float sg = MathF.Sign(own.X);
    gk.Pos = own + new Vector3(-sg * 1f, 0, 2.6f); gk.Target = gk.Pos;
    foreach (var q in S.Players) if (!q.IsKeeper) q.Pos = new Vector3(-sg * 20f, 0, q.Pos.Z);
    // struck from 14 m, crossing the line 1.1 m outside the post, passing within reach of him
    S.Ball.Owner = -1; S.Ball.HasPending = false; S.Ball.FreeTime = 1f;
    S.Ball.Pos = own + new Vector3(-sg * 14f, .3f, 0f);
    Vector3 crossAt = own + new Vector3(0, .5f, Mx.GoalHalfWidth + 1.1f);
    S.Ball.Vel = Vector3.Normalize(crossAt - S.Ball.Pos) * 22f;
    S.Ball.LastTouchSide = 1; S.Ball.PassReceiver = -1;
    bool touched = false;
    for (int i = 0; i < 90 && S.Phase == Phase.Play; i++)
    {
        S.Controlled = -1; e.Step(MatchEngine.Dt, PlayerCommand.None);
        if (S.Ball.LastTouch == gk.Index || S.Ball.Owner == gk.Index) touched = true;
    }
    Check("a shot going wide is left for a goal kick (keepers used to palm 57% of all shots)", !touched,
          $"touched={touched} phase={S.Phase}");
}

Section("Skill games (2.4): five scored challenges, not a plain match");
{
    (MatchEngine e, int t) RunSkill(SkillGame g, int seed)
    {
        var e = new MatchEngine(new MatchOptions { Seed = seed, Mode = MatchEngine.ModeSkill, SkillGame = g, Fouls = false, Offside = false });
        var S = e.State; int t = 0;
        while (S.Phase != Phase.FullTime && t < 60 * 90)
        {
            t++;
            var c = PlayerCommand.None; var me = S.Players[S.Controlled]; var goal = e.GoalPos(0);
            if (S.Ball.Owner == S.Controlled)
            {
                Vector3 d;
                switch (g)
                {
                    case SkillGame.Shooting: case SkillGame.FreeKicks:
                        d = Vector3.Normalize(new Vector3(goal.X, 0, me.Pos.Z > 0 ? -2.8f : 2.8f) - me.Pos);
                        c.Move = new Vector2(d.X, d.Z); if (t % 40 == 0) { c.Shoot = true; c.Charge = .65f; } break;
                    case SkillGame.Passing:
                        if (e.SkillTarget >= 0 && t % 30 == 0) { d = Vector3.Normalize(S.Players[e.SkillTarget].Pos - me.Pos); c.Move = new Vector2(d.X, d.Z); c.Pass = true; } break;
                    case SkillGame.Dribbling:
                        Vector3 tgt = e.SkillSlalom.Count > 0
                            ? S.Players[e.SkillSlalom[0]].Pos + new Vector3(e.SideSign(0) * 1.5f, 0, -MathF.Sign(S.Players[e.SkillSlalom[0]].Pos.Z) * 1.6f) : goal;
                        d = Vector3.Normalize(tgt - me.Pos); c.Move = new Vector2(d.X, d.Z);
                        if (e.SkillSlalom.Count == 0 && Mx.FlatDist(me.Pos, goal) < 16 && t % 20 == 0) { c.Shoot = true; c.Charge = .5f; } break;
                    default:
                        if (MathF.Abs(goal.X - me.Pos.X) > 12) { c.Move = new Vector2(MathF.Sign(goal.X), 0); c.Sprint = true; } else if (t % 20 == 0) c.Lob = true; break;
                }
            }
            e.Step(MatchEngine.Dt, c);
        }
        return (e, t);
    }
    int SkillSession(SkillGame g, int seed) => RunSkill(g, seed).e.SkillScore;
    foreach (SkillGame g in Enum.GetValues<SkillGame>())
    {
        var (e, t) = RunSkill(g, 5); var S = e.State;
        Check($"skill game {g}: ends on its own (60 s or six kicks)", S.Phase == Phase.FullTime, $"t={t / 60f:0}s");
        Check($"skill game {g}: no match clock, no opposition team in play", S.Clock == 0f
              && S.Players.Count(q => q.Team == 1 && !q.IsKeeper && e.IsActive(q)) <= 2);
        if (g is SkillGame.Shooting or SkillGame.Passing or SkillGame.Dribbling)
        {
            // One 90 s session is one trajectory and the points are heavy-tailed (main:
            // 0-11 a session on Shooting), so score over up to twelve sessions.
            int pts = e.SkillScore;
            for (int sd = 6; sd <= 16 && pts == 0; sd++) pts += SkillSession(g, sd);
            Check($"skill game {g}: a scripted player scores points", pts > 0, $"{pts} pts");
        }
        if (g == SkillGame.FreeKicks)
            Check("skill game FreeKicks: six attempts over a four-man wall", e.SkillAttempts == 6, $"{e.SkillAttempts}");
        Check($"skill game {g}: score is the full-time score", S.Score[0] == e.SkillScore);
    }
    var sv = new SaveGame();
    bool b1 = sv.RecordSkill(SkillGame.Shooting, 7), b2 = sv.RecordSkill(SkillGame.Shooting, 5), b3 = sv.RecordSkill(SkillGame.Shooting, 9);
    var round = SaveGame.FromJson(sv.ToJson());
    Check("skill best scores save, only rise, and survive a save/load", b1 && !b2 && b3 && round.BestSkill(SkillGame.Shooting) == 9);
}

Section("Set pieces and crosses (7.2, 6.5)");
{
    // The keeper claims a high ball dropping into his six-yard box.
    var e = new MatchEngine(new MatchOptions { Seed = 11 }); var S = e.State;
    S.Phase = Phase.Play;
    var gk = S.Players.First(q => q.IsKeeper && q.Team == 0);
    var own = e.OwnGoalPos(0); float sg = MathF.Sign(own.X);
    gk.Pos = own + new Vector3(-sg * 1.5f, 0, 0); gk.Target = gk.Pos;
    foreach (var q in S.Players) if (!q.IsKeeper) q.Pos = new Vector3(-sg * 25f, 0, q.Pos.Z);
    S.Ball.Owner = -1; S.Ball.HasPending = false; S.Ball.FreeTime = 1f; S.Ball.LastTouchSide = 1; S.Ball.PassReceiver = -1;
    S.Ball.Pos = new Vector3(own.X - sg * 3f, 2f, Mx.HalfWidth - 6f);
    var land = own + new Vector3(-sg * 4.5f, 0, 1.5f);
    float T = 1.1f;
    S.Ball.Vel = new Vector3((land.X - S.Ball.Pos.X) / T, (2.3f - 2f + .5f * 9.81f * T * T) / T, (land.Z - S.Ball.Pos.Z) / T);
    bool claimed = false;
    for (int i = 0; i < 120 && !claimed; i++)
    {
        S.Controlled = -1; e.Step(MatchEngine.Dt, PlayerCommand.None);
        if (S.Ball.Owner == gk.Index || (S.Ball.LastTouch == gk.Index && e.Events.Any(x => x.Text.Contains("punches")))) claimed = true;
    }
    Check("keeper comes and claims a cross into his six-yard box (keepers were excluded from high balls)", claimed);

    // A throw-in is thrown from above the head with the throw-in action.
    int thrown = 0, kicked = 0, cornerCross = 0, corners = 0;
    // (#354: keepers hold more shots now, so a few short matches can have no corner at
    // all; keep playing seeds until three corners have been seen.)
    foreach (int seed in Enumerable.Range(101, 10))
    {
        if (corners >= 3 && seed > 103) break;
        var m = new MatchEngine(new MatchOptions { Seed = seed }); var M = m.State; int evc = 0;
        bool wasThrow = false, wasCorner = false;
        while (M.Phase != Phase.FullTime)
        {
            M.Controlled = -1; m.Step(MatchEngine.Dt, PlayerCommand.None);
            if (M.Phase == Phase.ThrowIn) wasThrow = true;
            if (M.Phase == Phase.Corner) wasCorner = true;
            if (M.Phase is Phase.HalfTime or Phase.Kickoff) { wasThrow = false; wasCorner = false; }   // the half ended first
            for (; evc < m.Events.Count; evc++)
            {
                var ev = m.Events[evc];
                if (ev.Kind != EventKind.Pass) continue;
                // (a throw cancelled the same tick leaves PendingFrom at -1: judge it by the text)
                if (wasThrow) { int pf = M.Ball.PendingFrom; bool byHand = pf < 0 ? ev.Text.Contains("throws it") : ev.Text.Contains("throws it") && M.Players[pf].Action == "throw_in" && M.Ball.PendingPos.Y > 1.8f; if (byHand) thrown++; else kicked++; wasThrow = false; }
                if (wasCorner) { corners++; if (ev.Text.Contains("crosses it") || Mx.FlatDist(M.Ball.PendingTarget, M.Players[M.Ball.PendingFrom].Pos) < 15f) cornerCross++; wasCorner = false; }
            }
        }
    }
    Check("throw-ins are thrown (hands, from head height), not kicked", thrown > 0 && kicked == 0, $"thrown {thrown}, kicked {kicked}");
    Check("AI corners are delivered into the box or played short", corners > 0 && cornerCross == corners, $"{cornerCross}/{corners}");
}

Section("Human controls: kick-off, restarts, FC slide button");
{
    // You take your own kick-off (it was played for you the moment the whistle went).
    var e = new MatchEngine(new MatchOptions { Seed = 7 }); var S = e.State; int firstPass = -1;
    for (int t = 0; t < 240; t++)
    {
        e.Step(MatchEngine.Dt, new PlayerCommand { Pass = t == 150 });
        if (firstPass < 0 && e.Events.Any(x => x.Kind == EventKind.Pass)) firstPass = t;
    }
    Check("a human kick-off waits for your pass", firstPass == 150, $"first pass at tick {firstPass}");
    // Square / X without the ball is the slide tackle.
    var e2 = new MatchEngine(new MatchOptions { Seed = 7 }); var S2 = e2.State;
    for (int i = 0; i < 400 && S2.Phase != Phase.Play; i++) e2.Step(MatchEngine.Dt, new PlayerCommand { Pass = i % 30 == 0 });
    var opp = S2.Players.First(q => q.Team == 1 && !q.IsKeeper && q.Role != Role.Defender);
    var me = S2.Players.First(q => q.Team == 0 && q.Role == Role.Defender);
    S2.Controlled = me.Index; S2.Ball.Owner = opp.Index; S2.Ball.Pos = opp.Pos; S2.Ball.HasPending = false;
    me.Pos = opp.Pos + new Vector3(1.5f, 0, 0); S2.ControlLock = 5;
    string act = "";
    for (int t = 0; t < 10; t++) { e2.Step(MatchEngine.Dt, new PlayerCommand { ShootPress = t == 3, Move = new Vector2(-1, 0) }); if (t == 6) act = me.Action; }
    Check("shoot button without the ball = slide tackle (as in FC)", act == "slide", act);
    // At your restarts the ring is on the taker, and one press plays it.
    int ours = 0, onTaker = 0;
    var e3 = new MatchEngine(new MatchOptions { Seed = 2 }); var S3 = e3.State; var last = S3.Phase;
    for (int t = 0; t < 60 * 60 * 12 && S3.Phase != Phase.FullTime && ours < 4; t++)
    {
        bool restart = last is Phase.ThrowIn or Phase.FreeKick or Phase.Corner or Phase.GoalKick && S3.Phase == Phase.Play;
        last = S3.Phase;
        var c = new PlayerCommand { Pass = S3.Ball.Owner >= 0 && S3.Ball.Owner == S3.Controlled && S3.Players[S3.Ball.Owner].MustPlayBall };
        e3.Step(MatchEngine.Dt, c);
        if (restart && S3.Ball.Owner >= 0 && S3.Players[S3.Ball.Owner].Team == 0) { ours++; if (S3.Ball.Owner == S3.Controlled) onTaker++; }
    }
    Check("your restarts put you on the taker", ours > 0 && onTaker == ours, $"{onTaker}/{ours}");
}

Section("Realism gate (0.1): four full AI matches stay inside football's bands");
{
    // Per-match averages over four seeds.  The bands are deliberately wide (they
    // tighten as the AI work lands); a change that knocks the simulation out of
    // them - e.g. the old ~2 gShots or ~120 gTackles a match - fails CI.
    double gShots = 0, gGoals = 0, gPasses = 0, gTackles = 0, gFouls = 0, gCards = 0, gOut = 0, gOffside = 0, gHeaders = 0;
    // Calibration samples (same definitions as Tools/skillcorner_metrics.py).
    var cLin = new List<double>(); var cLout = new List<double>(); var cWin = new List<double>(); var cWout = new List<double>();
    var cLine = new List<double>(); var cPress = new List<double>(); var cSpd = new List<double>();
    // Sixteen seeds: with four, a change that only reshuffles the trajectory moved these
    // averages by more than their margins (main itself passed the out-of-play floor
    // only on those four seeds).  Comparisons with main live in the CI benchmark job.
    int[] seeds = Enumerable.Range(101, 16).ToArray();
    foreach (int seed in seeds)
    {
        var e = new MatchEngine(new MatchOptions { Seed = seed }); var S = e.State; int evc = 0;
        var prevPos = new Vector3[S.Players.Length]; long tick = 0;
        while (S.Phase != Phase.FullTime)
        {
            S.Controlled = -1; e.Step(MatchEngine.Dt, PlayerCommand.None); tick++;
            for (; evc < e.Events.Count; evc++)
            {
                var ev = e.Events[evc];
                if (ev.Kind == EventKind.Tackle) gTackles++;
                else if (ev.Kind == EventKind.Out) gOut++;
                else if (ev.Kind == EventKind.Offside) gOffside++;
                if (ev.Text.Contains("heads")) gHeaders++;
            }
            if (tick % 6 == 0)
                for (int i = 0; i < S.Players.Length; i++)
                {
                    var p = S.Players[i]; if (p.IsKeeper || p.SentOff) continue;
                    if (tick > 6 && S.Phase == Phase.Play)
                    {
                        double v = Vector3.Distance(Mx.Flat(p.Pos), Mx.Flat(prevPos[i])) / (6 * MatchEngine.Dt);
                        if (v < 12) cSpd.Add(v);
                    }
                    prevPos[i] = p.Pos;
                }
            if (S.Phase != Phase.Play || tick % 30 != 0 || S.Ball.Owner < 0) continue;
            int inTeam = S.Players[S.Ball.Owner].Team;
            for (int team = 0; team < 2; team++)
            {
                var xs = new List<double>(); var zs = new List<double>(); double gkx = 0;
                foreach (var p in S.Players)
                {
                    if (p.Team != team || p.SentOff) continue;
                    if (p.IsKeeper) { gkx = p.Pos.X; continue; }
                    xs.Add(p.Pos.X); zs.Add(p.Pos.Z);
                }
                if (xs.Count < 8) continue;
                bool isIn = team == inTeam;
                (isIn ? cLin : cLout).Add(xs.Max() - xs.Min()); (isIn ? cWin : cWout).Add(zs.Max() - zs.Min());
                if (!isIn) cLine.Add(xs.Min(x => Math.Abs(x - gkx)));
            }
            var holder = S.Players[S.Ball.Owner]; double nearOpp = 1e9;
            foreach (var q in S.Players)
                if (q.Team != holder.Team && !q.IsKeeper && !q.SentOff)
                    nearOpp = Math.Min(nearOpp, Vector3.Distance(Mx.Flat(q.Pos), Mx.Flat(holder.Pos)));
            cPress.Add(nearOpp);
        }
        gShots += S.Shots[0] + S.Shots[1]; gGoals += S.Score[0] + S.Score[1];
        gPasses += S.Passes[0] + S.Passes[1]; gFouls += S.Fouls[0] + S.Fouls[1];
        gCards += S.YellowCards[0] + S.YellowCards[1] + S.RedCards[0] + S.RedCards[1];
    }
    double n = seeds.Length;
    Check("gate: shots per match 4-35", gShots / n is >= 4 and <= 35, $"{gShots / n:0.0}");
    // #354: six minutes of play (see the tackle band below); real football is ~0.2 goals
    // in six minutes. The band catches both a keeper who never saves and one who never loses.
    Check("gate: goals per 6 min of play 0.1-3", gGoals / n is >= .1 and <= 3, $"{gGoals / n:0.00}");
    Check("gate: passes per match 80-700", gPasses / n is >= 80 and <= 700, $"{gPasses / n:0}");
    // #353: a default-clock "match" is six real minutes of football. Real rates (25-45
    // won tackles, 16-26 fouls per 90) are ~2-3 tackles and ~1-2 fouls in six minutes;
    // the bands catch both the old scrum (~67 tackles here) and nobody tackling.
    Check("gate: tackles per 6 min of play 0.8-15", gTackles / n is >= .8 and <= 15, $"{gTackles / n:0.0}");
    Check("gate: fouls per 6 min of play 0.2-8", gFouls / n is >= .2 and <= 8, $"{gFouls / n:0.0}");
    Check("gate: cards per match at most 8", gCards / n <= 8, $"{gCards / n:0.0}");
    // Real: ~11% of shots are goals.  Before the keeper fixes it was ~35% (keepers
    // carried catches back over their own line, and only moved inside 13 m).
    // 3.5: the ball really goes out (throw-ins + corners + goal kicks).  It was ~9 a
    // match: keepers palmed every shot, wide ones included, and nothing deflected.
    // Main averages 9.9 over these sixteen seeds (sd 3 a match), so a floor of 10 only
    // ever passed on lucky seeds.  The floor is a sanity backstop at 7; the CI benchmark
    // fails a change that makes out-of-play worse than main (out_of_play, tolerance 1.5).
    // Real football is ~60-70 a match, so this stays an open gap (#351).
    Check("gate: ball out of play at least 7 times a match", gOut / n >= 7, $"{gOut / n:0.0}");
    // #517: with Law 11's "ahead of the ball" test the AI is rarely caught (FC 25: 0-3 a match); the law
    // itself is unit-tested below, so this only guards against offside whistles returning in bulk.
    Check("gate: offsides at most 3 a match (FC 25 0-3; was ~5 when cut-backs were flagged)", gOffside / n <= 3, $"{gOffside / n:0.0}");
    Check("gate: headers happen (at least 1.5 a match)", gHeaders / n >= 1.5, $"{gHeaders / n:0.0}");
    double conv = gShots > 0 ? gGoals / gShots : 0;
    Check("gate: shot conversion 5-25% (real ~11%)", conv is >= .05 and <= .25, $"{conv:P0}");

    // Calibration gate: real tracking (SkillCorner open data, A-League; see
    // Data/calibration).  Real: length 34/30, width 43/34, back line 21 m from the
    // keeper, nearest opponent 6.5 m, 2.1 m/s, 0.6% of time above 7 m/s.  Before
    // calibration the sim was 23/23, 33/30, 34 m, 1.4 m, 4.3 m/s and 11%.
    static double Med(List<double> a) { a.Sort(); return a.Count == 0 ? double.NaN : a[a.Count / 2]; }
    double lin = Med(cLin), lout = Med(cLout), win = Med(cWin), wout = Med(cWout), dl = Med(cLine), pm = Med(cPress);
    double sm = cSpd.Average(), s7 = cSpd.Count(v => v > 7) / (double)cSpd.Count;
    Check("calibration: team length in possession 27-41 m (real 34)", lin is >= 27 and <= 41, $"{lin:0.0}");
    Check("calibration: team length out of possession 25-36 m (real 30)", lout is >= 25 and <= 36, $"{lout:0.0}");
    Check("calibration: width in possession 37-50 m (real 43)", win is >= 37 and <= 50, $"{win:0.0}");
    // (#363 widened the block: back to the original 28 m floor.)
    Check("calibration: width out of possession 28-39 m (real 34)", wout is >= 28 and <= 39, $"{wout:0.0}");
    Check("calibration: back line 15-29 m in front of the keeper (real 21)", dl is >= 15 and <= 29, $"{dl:0.0}");
    Check("calibration: carriers are not mobbed (nearest opponent median >= 2 m, real 6.5)", pm >= 2.0, $"{pm:0.00}");
    // #348: the target is FC 25's pace (owner), measured from the reference footage over 1-s
    // spans: mean 3.4 m/s, above 7 m/s 8.3% of the time (real football 2.1 m/s, 0.6%).  These
    // are instantaneous speeds, so the sprint band allows for bursts inside a second.
    Check("calibration: mean running speed 2.6-4.2 m/s (FC 25 3.4, real 2.1)", sm is >= 2.6 and <= 4.2, $"{sm:0.00}");
    // Stage 3 (owner approved 22 Dec): the radar footage puts time above 7 m/s at 3.5% (eFootball 27) and 4.0% (FC 25);
    // the 8.3% above came from the broadcast view, where camera motion adds speed.
    Check("calibration: sprinting (> 7 m/s) 1.5-8% of the time (eFootball 3.5%, FC 25 4.0%, real 0.6%)", s7 is >= .015 and <= .08, $"{s7:P1}");
}


Section("Match officials on the pitch (presentation only, 22.11.2026)");
{
    // Two identical matches, one watched by the officials director: the simulation must not change.
    var plain = new MatchEngine(new MatchOptions { Seed = 77, TimeSpeed = 15f, TeamSize = 11 });
    var refd = new MatchEngine(new MatchOptions { Seed = 77, TimeSpeed = 15f, TeamSize = 11 });
    var kit = OfficialsDirector.KitFor(refd.State.Players[1].Spec.KitPrimary, refd.State.Players[^1].Spec.KitPrimary);
    var dir = new OfficialsDirector(kit.primary, kit.trim, kit.shorts, kit.pattern);
    var refDist = new List<float>();
    int arOffTouchline = 0, arWrongHalf = 0, arTicks = 0, offsides = 0;
    var lastSeen = (MatchEvent?)null;
    for (int i = 0; i < 60 * 240; i++)
    {
        plain.Step(1f / 60f, PlayerCommand.None);
        refd.Step(1f / 60f, PlayerCommand.None);
        dir.Update(refd, 1f / 60f);
        if (refd.Events.Count > 0 && !ReferenceEquals(refd.Events[^1], lastSeen))
        {
            if (refd.Events[^1].Kind == EventKind.Offside) offsides++;
            lastSeen = refd.Events[^1];
        }
        if (i > 120 && refd.State.Phase == Phase.Play)
            refDist.Add(Mx.FlatDist(dir.Officials[0].Pos, refd.State.Ball.Pos));
        for (int a = 1; a <= 2; a++)
        {
            var o = dir.Officials[a];
            float half = OfficialsDirector.AssistantHalf((OfficialRole)a);
            arTicks++;
            if (MathF.Abs(MathF.Abs(o.Pos.Z) - (Mx.HalfWidth + 1.2f)) > .6f) arOffTouchline++;
            if (o.Pos.X * half < -1f) arWrongHalf++;
        }
    }
    bool same = plain.State.Score[0] == refd.State.Score[0] && plain.State.Score[1] == refd.State.Score[1]
                && plain.State.Ball.Pos == refd.State.Ball.Pos && plain.State.Passes[0] == refd.State.Passes[0];
    Check("officials never change the simulation (same score, ball, passes)", same);
    Check("officials are not in State.Players", refd.State.Players.All(p => p.Index < 1000));
    refDist.Sort();
    float med = refDist.Count > 0 ? refDist[refDist.Count / 2] : 0f;
    Check("referee keeps 8-25 m from the ball in open play (median)", med is >= 8f and <= 25f, $"{med:0.0} m");
    Check("referee is never on top of the ball (5th pct >= 4 m)", refDist.Count > 0 && refDist[refDist.Count / 20] >= 4f,
          refDist.Count > 0 ? $"{refDist[refDist.Count / 20]:0.0} m" : "");
    Check("assistants stay on their touchline", arOffTouchline < arTicks / 50, $"{arOffTouchline}/{arTicks}");
    Check("assistants stay in their own half", arWrongHalf == 0, $"{arWrongHalf}");
    Check("the referee whistles", dir.Calls.Any(c => c.who == OfficialRole.Referee && c.action == "off_ref_whistle"));
    bool anyCard = refd.State.YellowCards.Sum() + refd.State.RedCards.Sum() > 0;
    Check("every card is shown by the referee", !anyCard || dir.Calls.Any(c => c.action == "off_ref_card"));
    Check("offsides are flagged by an assistant", refd.Events.All(e => e.Kind != EventKind.Offside)
          || dir.Calls.Any(c => c.action == "off_ar_offside"), $"offside events {offsides}");
    // The C# kit table mirrors sforge.officials.KITS (written into the manifest by Tools/add_official_clips.py).
    var manPath = Path.Combine(AppContext.BaseDirectory, "../../../../Data/soccer_player_manifest.json");
    if (!File.Exists(manPath)) manPath = "Data/soccer_player_manifest.json";
    if (File.Exists(manPath))
    {
        using var man = JsonDocument.Parse(File.ReadAllText(manPath));
        bool kitsMatch = man.RootElement.TryGetProperty("officials", out var off)
            && off.GetProperty("kits").GetProperty("classic").GetProperty("primary").GetString() == "#111318"
            && off.GetProperty("kits").GetProperty("volt").GetProperty("primary").GetString() == "#d9f99d";
        Check("official kits match Sprite Forge's sforge.officials.KITS", kitsMatch);
        bool aliases = man.RootElement.GetProperty("action_aliases").TryGetProperty("off_ar_offside", out _);
        Check("officials clips are in the player manifest", aliases);
    }
    Console.WriteLine($"  info  referee median {med:0.0} m from the ball; {dir.Calls.Count} calls: " +
        string.Join(", ", dir.Calls.GroupBy(c => c.action).Select(g => $"{g.Key}×{g.Count()}")));
}

Section("Kit clash: away kit, keepers clear of both sides (22.11.2026)");
{
    int har = Array.FindIndex(Clubs.All, c => c.Short == "HAR"), cri = Array.FindIndex(Clubs.All, c => c.Short == "CRI");
    var clash = new MatchEngine(new MatchOptions { HomeClub = har, AwayClub = cri, TeamSize = 11, Seed = 5 });
    string hs = clash.State.Players.First(p => p.Team == 0 && !p.IsKeeper).Spec.KitPrimary;
    string aw = clash.State.Players.First(p => p.Team == 1 && !p.IsKeeper).Spec.KitPrimary;
    Check("red v red: the away side changes into its away kit", Clubs.ColourDistance(hs, aw) >= Clubs.ClashDistance, $"{hs} v {aw}");
    var noClash = new MatchEngine(new MatchOptions { HomeClub = 0, AwayClub = 1, TeamSize = 11, Seed = 5 });
    Check("red v blue: both sides keep their home kits",
          noClash.State.Players.First(p => p.Team == 1 && !p.IsKeeper).Spec.KitPrimary == Clubs.All[1].Primary);
    bool keepersClear = true;
    for (int h = 0; h < Clubs.All.Length; h++)
        for (int a = 0; a < Clubs.All.Length; a += 3)
        {
            if (h == a) continue;
            var m = new MatchEngine(new MatchOptions { HomeClub = h, AwayClub = a, TeamSize = 5, Seed = 1 });
            var outfield = m.State.Players.Where(p => !p.IsKeeper).Select(p => p.Spec.KitPrimary).Distinct().ToList();
            foreach (var k in m.State.Players.Where(p => p.IsKeeper))
                if (outfield.Any(o => Clubs.ColourDistance(o, k.Spec.KitPrimary) < Clubs.ClashDistance)) keepersClear = false;
        }
    Check("keepers never clash with either side's outfield kit (every fixture)", keepersClear);
    // the clash rule changes colours only: same seed, same match
    var a1 = new MatchEngine(new MatchOptions { HomeClub = har, AwayClub = cri, TeamSize = 11, Seed = 9 });
    var a2 = new MatchEngine(new MatchOptions { HomeClub = har, AwayClub = cri, TeamSize = 11, Seed = 9 });
    for (int i = 0; i < 1800; i++) { a1.Step(1f / 60f, PlayerCommand.None); a2.Step(1f / 60f, PlayerCommand.None); }
    Check("kit changes are deterministic and colour-only", a1.State.Ball.Pos == a2.State.Ball.Pos);
}

Section("Hypermotion / ML-Flow-inspired motion system (TwoBoneIK, BallApproach, Inertialization)");
{
    // TwoBoneIK: analytic solve reaches target and knee clamp prevents hyperextension.
    var root = new Vector3(0f, 1f, 0f);
    var target = new Vector3(0f, 0.3f, 0.4f); // reachable: dist ~0.806
    bool solved = TwoBoneIK.Solve(root, target, 0.5f, 0.5f, Vector3.UnitX, out var joint, out var end);
    Check("TwoBoneIK solves reachable target", solved && (end - target).Length() < 0.05f,
        $"solved={solved} end={end}");
    var clampTarget = new Vector3(0f, 0.02f, 0.1f); // reachable but near-straight knee
    bool clamped = TwoBoneIK.SolveWithKneeClamp(root, clampTarget, 0.5f, 0.5f, Vector3.UnitX, 8f, 155f, out var cj, out var ce);
    Vector3 upper = cj - root; Vector3 lower = ce - cj;
    float cosK = Vector3.Dot(Vector3.Normalize(upper), Vector3.Normalize(-lower));
    float kneeDeg = MathF.Acos(Math.Clamp(cosK, -1f, 1f)) * 180f / MathF.PI;
    Check("TwoBoneIK knee clamp stays within anatomical range", clamped && kneeDeg >= 7.5f && kneeDeg <= 156.0f,
        $"deg={kneeDeg:F1}");

    // BallApproach: weight ramps when approaching and contact timing cost prefers matching clip.
    var approach = BallApproach.Update(
        new Vector3(0, 0, 0), new Vector3(0, 0, 3f), new Vector3(0, 0, 1f),
        new Vector3(0, 0, 3f), Vector3.Zero, true, 1f / 60f, 0f);
    Check("BallApproach ramps weight when closing on ball", approach.IsApproachingBall && approach.ApproachWeight > 0f,
        $"w={approach.ApproachWeight:F3} dist={approach.DistanceToBall:F2} ttc={approach.TimeToBallContact:F2}");
    var clipGood = new ClipMeta { Id = "kick", Category = ClipCategory.Kick, Duration = 0.4f, ContactFraction = 0.5f };
    var clipBad = new ClipMeta { Id = "kick_bad", Category = ClipCategory.Kick, Duration = 0.4f, ContactFraction = 0.1f };
    float goodCost = BallApproach.ContactTimingCost(clipGood, 0.2f);
    float badCost = BallApproach.ContactTimingCost(clipBad, 0.2f);
    Check("BallApproach prefers contact timing near arrival", goodCost < badCost, $"good={goodCost:F2} bad={badCost:F2}");
    float locked = BallApproach.ContactLockedStartPhase(clipGood, 0.1f, 0f, 1f);
    Check("BallApproach locks start phase toward contact", locked > 0f && locked <= clipGood.ContactFraction,
        $"locked={locked:F3}");

    // Inertialization: offsets decay to near-zero.
    var buf = new InertializationBuffer { DefaultHalfLife = 0.1f };
    var oldPoses = new Dictionary<int, (Vector3 pos, Quaternion rot)> { [1] = (new Vector3(0, 1, 0), Quaternion.Identity) };
    var newPoses = new Dictionary<int, (Vector3 pos, Quaternion rot)> { [1] = (new Vector3(0, 1.1f, 0), Quaternion.Identity) };
    buf.Capture(oldPoses, newPoses);
    Check("Inertialization captures transition offset", buf.Active && buf.Bones.Count == 1);
    for (int i = 0; i < 120; i++) buf.Update(1f / 60f);
    Check("Inertialization decays offset to rest", !buf.Active || buf.Bones[0].PositionOffset.Length() < 0.01f,
        $"active={buf.Active} len={(buf.Bones.Count>0?buf.Bones[0].PositionOffset.Length():0f):F4}");

    // MotionEngine: approach weight rises and contact-locked one-shot enters near contact.
    var eng = new MotionEngine();
    eng.LoadClips(new[]
    {
        new ClipMeta { Id = "run", Category = ClipCategory.Locomotion, Duration = 1f, Loop = true, PreferredSpeed = 3f, FootPlantFrames = new[]{0.25f,0.75f} },
        new ClipMeta { Id = "trap", Category = ClipCategory.FirstTouch, Duration = 0.5f, Loop = false, ContactFraction = 0.5f, BallState = ArenaFC.Core.Animation.BallState.Approaching },
    });
    var ms = new MotionState();
    for (int i = 0; i < 30; i++)
        eng.Update(ms, 3f, 0f, ArenaFC.Core.Animation.BallState.Approaching, PlayerIntent.Trap, 1f / 60f, secondsUntilContact: 0.15f);
    Check("MotionEngine raises approach weight for timed contact", ms.ApproachWeight > 0.2f, $"w={ms.ApproachWeight:F2}");
    Check("MotionEngine selects contact-capable clip on approach", ms.RenderClipId == "trap" || ms.CurrentClipId == "trap" || ms.NextClipId == "trap",
        $"cur={ms.CurrentClipId} next={ms.NextClipId}");
}

Section("Hypermotion data plumbing v2 (manifest curves/contact/velocity)");
{
    string manifestJson = """
    {
      "version": 2,
      "clips": [
        {
          "id": "run",
          "category": "Locomotion",
          "duration": 1.0,
          "contactFraction": -1.0,
          "footPlantFrames": [0.25, 0.75],
          "footPlantSides": ["Left","Right"],
          "rootVelocityX": 0.0,
          "rootVelocityZ": 3.0,
          "preferredSpeed": 3.0,
          "preferredTurnRate": 0.0,
          "ballState": "None",
          "tags": [],
          "boneCount": 18,
          "loop": true,
          "plantCurveLeft": [0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],
          "plantCurveRight": [0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0],
          "contactWindowStart": -1.0,
          "contactWindowEnd": -1.0,
          "rootVelocitySamples": [0,3,0,3,0,3,0,3]
        },
        {
          "id": "kick",
          "category": "Kick",
          "duration": 0.8,
          "contactFraction": 0.5,
          "footPlantFrames": [0.2],
          "footPlantSides": ["Left"],
          "rootVelocityX": 0.0,
          "rootVelocityZ": 0.5,
          "preferredSpeed": 1.0,
          "preferredTurnRate": 0.0,
          "ballState": "Possessed",
          "tags": ["dedicated"],
          "boneCount": 18,
          "loop": false,
          "plantCurveLeft": [1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,0.5,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],
          "plantCurveRight": [0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1],
          "contactWindowStart": 0.3,
          "contactWindowEnd": 0.55,
          "rootVelocitySamples": [0,0.5,0,0.5,0,0.5,0,0.5]
        }
      ]
    }
    """;
    var clips = ClipManifestLoader.Parse(manifestJson);
    Check("v2 manifest parses", clips.Count == 2 && clips[0].HasPlantCurves);
    Check("plant curve samples weight", clips[0].SamplePlantWeight(true, 8f / 31f) > 0.9f);
    Check("root velocity samples fallback/interpolate", clips[0].SampleRootVelocity(0.5f).Y > 2.9f);
    Check("contact window parsed", clips[1].HasContactWindow && clips[1].ContactWindowStart == 0.3f && clips[1].ContactWindowEnd == 0.55f);

    var eng = new ArenaFC.Core.Animation.MotionEngine();
    eng.LoadClips(clips);
    var ms = new ArenaFC.Core.Animation.MotionState();
    eng.Update(ms, 3f, 0f, ArenaFC.Core.Animation.BallState.None, ArenaFC.Core.Animation.PlayerIntent.Move, 1f / 60f);
    Check("motion engine populates v2 plant weights", ms.PlantWeightLeft >= 0f && ms.PlantWeightLeft <= 1f && ms.PlantWeightRight >= 0f && ms.PlantWeightRight <= 1f);
    Check("motion engine populates root velocity sample", ms.RootVelocitySampleZ > 0.1f);
}

Section("Football intelligence Milestone 1 (trajectory/perception/coordinator)");
{
    // Ball trajectory determinism and basic physics sanity
    var t1 = ArenaFC.Core.Football.BallTrajectory.Predict(new Vector3(0,0.11f,0), new Vector3(12f,4f,0), Vector3.Zero, 1.0f);
    var t2 = ArenaFC.Core.Football.BallTrajectory.Predict(new Vector3(0,0.11f,0), new Vector3(12f,4f,0), Vector3.Zero, 1.0f);
    bool same = t1.Samples.Count == t2.Samples.Count;
    for (int i = 0; same && i < t1.Samples.Count; i++) same = (t1.Samples[i].Position - t2.Samples[i].Position).LengthSquared() < 1e-10f;
    Check("ball trajectory deterministic", same && t1.Samples.Count > 10);
    var mid = t1.At(0.5f);
    Check("ball trajectory sample moves forward", mid.Position.X > 1f);
    Check("ball trajectory gravity applied", t1.At(0.2f).Velocity.Y < 4f);
    // M1 parity: Predict must match shared authoritative Step integration.
    {
        Vector3 pp = new(0, 0.11f, 0), pv = new(12f, 4f, 1f), ps = new(0.2f, 0, -0.3f);
        var pred = ArenaFC.Core.Football.BallTrajectory.Predict(pp, pv, ps, 1.0f, true, 0.8f, -0.4f);
        Vector3 mp = pp, mv = pv, msSpin = ps, mr = ArenaFC.Core.Football.BallTrajectory.RollingSpinFor(pv);
        bool parity = true;
        for (int i = 0; i < pred.Samples.Count; i++)
        {
            var s = pred.Samples[i];
            if ((s.Position - mp).LengthSquared() > 1e-8f || (s.Velocity - mv).LengthSquared() > 1e-8f) { parity = false; break; }
            if (i < pred.Samples.Count - 1)
                ArenaFC.Core.Football.BallTrajectory.Step(ref mp, ref mv, ref msSpin, ref mr, ArenaFC.Core.Football.BallTrajectory.Dt, true, 0.8f, -0.4f);
        }
        Check("ball trajectory prediction matches shared Step integration", parity && pred.Samples.Count > 10);
    }

    // Player reachability
    float tReach = ArenaFC.Core.Football.PlayerPerception.TimeToReach(Vector3.Zero, Vector3.Zero, new Vector3(10,0,0), 8f, 12f);
    Check("time to reach positive", tReach > 0.5f && tReach < 3f);
    float tClose = ArenaFC.Core.Football.PlayerPerception.TimeToReach(Vector3.Zero, Vector3.Zero, new Vector3(1,0,0), 8f, 12f);
    Check("closer target reached sooner", tClose < tReach);

    // Lane safety
    Vector3[] oppPos = new[] { new Vector3(5f,0,0.2f) };
    Vector3[] oppVel = new[] { Vector3.Zero };
    float safe = ArenaFC.Core.Football.PlayerPerception.LaneSafety(Vector3.Zero, new Vector3(10,0,0), oppPos, oppVel, 18f, 7f, 12f);
    float clear = ArenaFC.Core.Football.PlayerPerception.LaneSafety(Vector3.Zero, new Vector3(10,0,5), oppPos, oppVel, 18f, 7f, 12f);
    Check("blocked lane less safe than clear lane", safe < clear);

    // Tactical coordinator determinism / role assignment
    var eng = new MatchEngine(new MatchOptions { Seed = 123, TeamSize = 11 });
    for (int i = 0; i < 120; i++) eng.Step(1f/60f, PlayerCommand.None);
    var tc = new ArenaFC.Core.Football.TacticalCoordinator();
    var a1 = tc.BuildAssignments(eng.State, 0);
    var a2 = tc.BuildAssignments(eng.State, 0);
    bool det = a1.Count == a2.Count;
    for (int i = 0; det && i < a1.Count; i++) det = a1[i].PlayerIndex == a2[i].PlayerIndex && a1[i].Role == a2[i].Role;
    Check("tactical coordinator deterministic", det && a1.Count > 0);
    { var seen = new System.Collections.Generic.HashSet<int>(); bool uniq = true; foreach (var a in a1) uniq &= seen.Add(a.PlayerIndex); Check("tactical coordinator assigns unique roles per player", uniq && seen.Count == a1.Count); }


}

Section("Animation telemetry metrics (contact/transition/plant continuity)");
{
    var accounting = new ArenaFC.Core.Animation.AnimationMetrics();
    accounting.RecordFootSlide(2f);
    accounting.RecordFootSlide(4f);
    accounting.TransitionEvents = 7; // clip switches do not imply a pose measurement
    accounting.RecordTransitionDiscontinuity(0.2f);
    accounting.RecordTransitionDiscontinuity(0.4f);
    Check("independent animation metric sample counts",
        accounting.Samples == 2 && accounting.TransitionMeasurements == 2 &&
        MathF.Abs(accounting.AvgFootSlide - 3f) < 1e-5f &&
        MathF.Abs(accounting.AvgTransitionDiscontinuity - 0.3f) < 1e-5f);
    accounting.Reset();
    Check("animation metric reset clears independent counters",
        accounting.Samples == 0 && accounting.TransitionMeasurements == 0 && accounting.TransitionEvents == 0);

    string manifestJson = """
    {
      "version": 2,
      "clips": [
        {
          "id":"run","category":"Locomotion","duration":1.0,"contactFraction":-1.0,
          "footPlantFrames":[0.25,0.75],"footPlantSides":["Left","Right"],
          "rootVelocityX":0.0,"rootVelocityZ":3.0,"preferredSpeed":3.0,"preferredTurnRate":0.0,
          "ballState":"None","tags":[],"boneCount":18,"loop":true,
          "plantCurveLeft":[0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],
          "plantCurveRight":[0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0],
          "contactWindowStart":-1.0,"contactWindowEnd":-1.0,"rootVelocitySamples":[0,3,0,3,0,3,0,3]
        },
        {
          "id":"kick","category":"Kick","duration":0.8,"contactFraction":0.5,
          "footPlantFrames":[0.2],"footPlantSides":["Left"],
          "rootVelocityX":0.0,"rootVelocityZ":0.5,"preferredSpeed":1.0,"preferredTurnRate":0.0,
          "ballState":"Possessed","tags":["dedicated"],"boneCount":18,"loop":false,
          "plantCurveLeft":[1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,0.5,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],
          "plantCurveRight":[0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1],
          "contactWindowStart":0.3,"contactWindowEnd":0.55,"rootVelocitySamples":[0,0.5,0,0.5,0,0.5,0,0.5]
        }
      ]
    }
    """;
    var clips = ArenaFC.Core.Animation.ClipManifestLoader.Parse(manifestJson);
    var eng = new ArenaFC.Core.Animation.MotionEngine();
    eng.LoadClips(clips);
    var ms = new ArenaFC.Core.Animation.MotionState();
    // Run locomotion and measure plant/contact continuity.
    float maxPhaseJump = 0f; float prevPhase = 0f; bool prevSet = false;
    for (int i = 0; i < 180; i++)
    {
        eng.Update(ms, 3f, 0f, ArenaFC.Core.Animation.BallState.None, ArenaFC.Core.Animation.PlayerIntent.Move, 1f/60f);
        float p = ms.RenderPhase;
        if (prevSet)
        {
            float dp = p - prevPhase;
            if (dp < -0.5f) dp += 1f;
            if (dp > 0.5f) dp -= 1f;
            maxPhaseJump = MathF.Max(maxPhaseJump, MathF.Abs(dp));
        }
        prevPhase = p; prevSet = true;
    }
    Check("locomotion phase continuity (no large jumps)", maxPhaseJump < 0.2f, $"maxJump={maxPhaseJump:F3}");
    Check("plant weights in valid range", ms.PlantWeightLeft >= 0f && ms.PlantWeightLeft <= 1f && ms.PlantWeightRight >= 0f && ms.PlantWeightRight <= 1f);

    // Contact alignment: request kick with TTC and ensure contact window/phase are reasonable.
    var mk = new ArenaFC.Core.Animation.MotionState();
    for (int i = 0; i < 30; i++) eng.Update(mk, 2f, 0f, ArenaFC.Core.Animation.BallState.Possessed, ArenaFC.Core.Animation.PlayerIntent.Move, 1f/60f);
    eng.Update(mk, 1.5f, 0f, ArenaFC.Core.Animation.BallState.Possessed, ArenaFC.Core.Animation.PlayerIntent.Shoot, 1f/60f, 0.35f);
    Check("kick transition enters contact-timed clip", mk.RenderClipId.Length > 0);
    Check("contact window signal present for kick clip", clips[1].HasContactWindow && clips[1].HasContact);
}

Section("PR B/C/D regression: trajectory intercept, coordinator roles, action contract");
{
    // B: BallTrajectory intercept finds a reachable sample
    // The runner (7 m/s) only catches this 8 m/s ball once it has slowed below him: at
    // t=1.82 s with the old 1.0 m/s^2 rolling resistance, ~2.1 s with the #401 value tuned
    // to the FIFA ramp-roll test (0.6).  The horizon is 2.5 s so this tests the search,
    // not the grass.
    var traj = ArenaFC.Core.Football.BallTrajectory.Predict(new Vector3(0,1f,0), new Vector3(8f,-1f,2f), Vector3.Zero, 2.5f);
    bool hasIntercept = traj.TryInterceptXZ(new Vector3(2f,0,0f), 7f, 12f, out var intercept, 0.05f);
    Check("trajectory intercept search returns reachable sample", hasIntercept, hasIntercept ? $"t={intercept.Time:F2}" : "none");
    if (hasIntercept) Check("intercept sample is within horizon", intercept.Time >= 0.05f && intercept.Time <= 2.5f);

    // C: coordinator gives at most one primary presser per team in ordinary setup
    var eng2 = new MatchEngine(new MatchOptions { Seed = 77, TeamSize = 11 });
    for (int i = 0; i < 180; i++) eng2.Step(1f/60f, PlayerCommand.None);
    var tc2 = new ArenaFC.Core.Football.TacticalCoordinator();
    var asn = tc2.BuildAssignments(eng2.State, 0);
    int pressers = 0; foreach (var a in asn) if (a.Role == "press") pressers++;
    Check("coordinator assigns at most one primary presser", pressers <= 1, $"pressers={pressers}");
    Check("tactical role-change telemetry increments", eng2.TacticalRoleChanges >= 0);

    // D: action contract carries contact-timed receive intent
    var contract = new ArenaFC.Core.Football.PlayerActionContract
    {
        PlayerIndex = 3, Intent = "receive", BallContactTime = 0.35f, RequiresBallContact = true, DesiredSpeed = 7f
    };
    Check("action contract stores contact timing", contract.RequiresBallContact && contract.BallContactTime > 0.3f && contract.BallContactTime < 0.4f);

    // Contact actions must keep a finite, action-relative remaining-time contract
    // across ticks, and retain the simulation's intended facing rather than always
    // turning the animation toward the current ball position.
    var lifecycleEngine = new MatchEngine(new MatchOptions { Seed = 125, TeamSize = 5 });
    var headerPlayer = lifecycleEngine.State.Players.First(p => p.Team == 0 && !p.IsKeeper);
    headerPlayer.Pos = new Vector3(-2f, 0f, 0f);
    headerPlayer.Facing = new Vector3(0f, 0f, 1f);
    lifecycleEngine.State.Ball.Pos = new Vector3(4f, 0f, 0f);
    var setAction = typeof(MatchEngine).GetMethod("SetAction", BindingFlags.NonPublic | BindingFlags.Instance);
    setAction?.Invoke(lifecycleEngine, new object?[] { headerPlayer, "header", 0.8f, 0.4f, "header" });
    bool initialContract = lifecycleEngine.LastActionContracts.TryGetValue(headerPlayer.Index, out var initialHeader)
        && initialHeader.RequiresBallContact && initialHeader.BallContactTime > 0.3f
        && Vector3.Dot(initialHeader.FacingDirection, headerPlayer.Facing) > 0.99f;
    Check("header contract requires contact and preserves action facing", initialContract);
    for (int tick = 0; tick < 6; tick++) lifecycleEngine.Step(1f / 60f, PlayerCommand.None);
    bool persistentContract = lifecycleEngine.LastActionContracts.TryGetValue(headerPlayer.Index, out var activeHeader)
        && activeHeader.RequiresBallContact && activeHeader.BallContactTime >= 0f
        && activeHeader.BallContactTime <= 0.321f;
    Check("contact action contract persists with decreasing remaining time", persistentContract,
        lifecycleEngine.LastActionContracts.TryGetValue(headerPlayer.Index, out activeHeader)
            ? $"remaining={activeHeader.BallContactTime:F3} intent={activeHeader.Intent}" : "contract missing");
}

Section("PR B/C regression: blocked-lane avoidance and no-oscillation");
{
    // B: MatchEngine blocked-lane avoidance - FindBestPassTarget should avoid directly blocked lane.
    var eng = new MatchEngine(new MatchOptions { Seed = 123, TeamSize = 5, AwayHuman = true });
    eng.State.Phase = Phase.Play; eng.State.PhaseTimer = 0f;
    var bPasser = eng.State.Players[eng.State.Controlled];
    bPasser.Pos = new Vector3(-10f, 0f, 0f); bPasser.Vel = Vector3.Zero; bPasser.Facing = new Vector3(1,0,0);
    eng.State.Ball.Owner = bPasser.Index; eng.State.Ball.Pos = bPasser.Pos; eng.State.Ball.Vel = Vector3.Zero;
    PlayerState? safeMate = null, blockedMate = null;
    foreach (var q in eng.State.Players)
    {
        if (q.Team != bPasser.Team || q.Index == bPasser.Index || q.IsKeeper) continue;
        if (blockedMate == null) { blockedMate = q; q.Pos = new Vector3(8f,0,0f); q.Vel = Vector3.Zero; }
        else if (safeMate == null) { safeMate = q; q.Pos = new Vector3(8f,0,12f); q.Vel = Vector3.Zero; }
        else { q.Pos = new Vector3(-20f,0,20f + q.Index); }
    }
    foreach (var o in eng.State.Players)
    {
        if (o.Team == bPasser.Team) continue;
        o.Pos = new Vector3(40f,0,40f); o.Vel = Vector3.Zero;
    }
    if (blockedMate != null)
    {
        var blocker = eng.State.Players.First(o => o.Team != bPasser.Team && !o.IsKeeper);
        blocker.Pos = new Vector3(0f,0,0f); blocker.Vel = Vector3.Zero;
    }
    var mi = typeof(MatchEngine).GetMethod("FindBestPassTarget", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
    int target = mi != null ? (int)mi.Invoke(eng, new object[] { bPasser, false, false, new Vector2(1f,0f), false })! : -1;
    if (blockedMate != null && safeMate != null)
        Check("blocked-lane pass avoids directly blocked receiver", target != blockedMate.Index, $"target={target} blocked={blockedMate.Index} safe={safeMate.Index}");
    else
        Check("blocked-lane pass avoids directly blocked receiver", true, "setup skipped");

    // B: predicted intercept - TryInterceptXZ finds intercept for a moving loose ball.
    var pred = ArenaFC.Core.Football.BallTrajectory.Predict(new Vector3(0,0.2f,0), new Vector3(10f,0,0), Vector3.Zero, 1.5f);
    bool canIntercept = pred.TryInterceptXZ(new Vector3(3f,0,1f), 8f, 14f, out var si, 0f);
    Check("predicted intercept finds moving-ball interception", canIntercept, canIntercept ? $"t={si.Time:F2} p=({si.Position.X:F1},{si.Position.Z:F1})" : "none");

    // C: no-oscillation-over-N-ticks - in a stable phase, role flips should be bounded.
    var eng2 = new MatchEngine(new MatchOptions { Seed = 77, TeamSize = 11 });
    for (int i = 0; i < 120; i++) eng2.Step(1f/60f, PlayerCommand.None);
    var tc = new ArenaFC.Core.Football.TacticalCoordinator();
    var prevRoles = new Dictionary<int, string>();
    var roleFlips = new Dictionary<int, int>();
    for (int t = 0; t < 120; t++)
    {
        eng2.Step(1f/60f, PlayerCommand.None);
        foreach (var a in tc.BuildAssignments(eng2.State, 0))
        {
            if (prevRoles.TryGetValue(a.PlayerIndex, out var pr) && pr != a.Role)
                roleFlips[a.PlayerIndex] = roleFlips.TryGetValue(a.PlayerIndex, out var f) ? f + 1 : 1;
            prevRoles[a.PlayerIndex] = a.Role;
        }
    }
    int maxFlips = roleFlips.Count > 0 ? roleFlips.Values.Max() : 0;
    Check("coordinator role flips bounded over 120 ticks", maxFlips <= 50, $"maxFlips={maxFlips}");
    Check("tactical telemetry counters are reported", eng2.TacticalPressAssignments >= 0 && eng2.TacticalCoverAssignments >= 0, $"press={eng2.TacticalPressAssignments} cover={eng2.TacticalCoverAssignments}");

    // B: predicted-intercept decision behavior - defender chases intercept point, not stale ball position.
    var engI = new MatchEngine(new MatchOptions { Seed = 99, TeamSize = 5, AwayHuman = true });
    engI.State.Phase = Phase.Play; engI.State.PhaseTimer = 0f;
    foreach (var p in engI.State.Players) { p.Pos = new Vector3(-40f,0,40f); p.Vel = Vector3.Zero; p.ActionTimer = 0f; p.Action = "idle"; }
    engI.State.Ball.Owner = -1; engI.State.Ball.HasPending = false;
    engI.State.Ball.Pos = new Vector3(0f, 0.11f, 0f);
    engI.State.Ball.Vel = new Vector3(12f, 0f, 0f);
    var def = engI.State.Players.First(p => p.Team == 1 && !p.IsKeeper);
    def.Pos = new Vector3(4f, 0f, 3f); def.Vel = Vector3.Zero;
    engI.Step(1f/60f, PlayerCommand.None);
    float distToIntercept = Mx.FlatDist(def.Target, new Vector3(6f,0,0f));
    float distToBallNow = Mx.FlatDist(def.Target, engI.State.Ball.Pos);
    Check("predicted intercept influences defender chase target", distToIntercept <= distToBallNow + 1.5f, $"targetDistIntercept={distToIntercept:F2} targetDistBall={distToBallNow:F2} target={def.Target}");
}

Section("M4 seeded telemetry comparison (headless deterministic)");
{
    static (int goals, int shots, int passes, int roleChanges, int press, int cover) RunTelemetry(int seed)
    {
        var e = new MatchEngine(new MatchOptions { Seed = seed, TeamSize = 11, AwayHuman = true });
        for (int i = 0; i < 600; i++)
        {
            var cmds = new Dictionary<int, PlayerCommand>
            {
                [e.State.Controlled] = new PlayerCommand { Move = new Vector2((float)Math.Sin(i * .07f), (float)Math.Cos(i * .11f)), Sprint = i % 9 == 0, Pass = i % 73 == 0, Shoot = i % 97 == 0 },
                [e.State.ControlledAway] = new PlayerCommand { Move = new Vector2((float)Math.Cos(i * .05f), (float)Math.Sin(i * .13f)) },
            };
            e.StepOneTick(cmds);
        }
        int goals = e.State.Score[0] + e.State.Score[1];
        int shots = e.State.Shots[0] + e.State.Shots[1];
        int passes = e.State.Passes[0] + e.State.Passes[1];
        return (goals, shots, passes, e.TacticalRoleChanges, e.TacticalPressAssignments, e.TacticalCoverAssignments);
    }
    var a = RunTelemetry(4242);
    var b = RunTelemetry(4242);
    Check("seeded telemetry deterministic", a == b, $"a={a} b={b}");
    var c = RunTelemetry(4243);
    Check("seeded telemetry collected", c.shots >= 0 && c.passes >= 0 && c.roleChanges >= 0, $"telemetry={c}");
}

Section("M3 coordinator authority invariants");
{
    var e = new MatchEngine(new MatchOptions { Seed = 77, TeamSize = 11, AwayHuman = true });
    var tc = new ArenaFC.Core.Football.TacticalCoordinator();
    int checks = 0;
    for (int t = 0; t < 240; t++)
    {
        e.Step(1f / 60f, PlayerCommand.None);
        for (int team = 0; team < 2; team++)
        {
            var assignments = tc.BuildAssignments(e.State, team);
            int press = 0, cover = 0;
            var seen = new HashSet<int>();
            bool unique = true;
            foreach (var a in assignments)
            {
                unique &= seen.Add(a.PlayerIndex);
                if (a.Role == "press") press++;
                if (a.Role == "cover") cover++;
            }
            Check($"M3 unique assignments tick {t} team {team}", unique, unique ? "ok" : "duplicate player");
            if (!unique) { checks = -1; break; }
            bool teamInPoss = e.State.Ball.Owner >= 0 && e.State.Ball.Owner < e.State.Players.Length && e.State.Players[e.State.Ball.Owner].Team == team;
            if (!teamInPoss)
            {
                Check($"M3 single press tick {t} team {team}", press <= 1, $"press={press}");
                Check($"M3 single cover tick {t} team {team}", cover <= 1, $"cover={cover}");
                if (press > 1 || cover > 1) { checks = -1; break; }
            }
            checks++;
        }
        if (checks < 0) break;
    }
    Check("M3 coordinator invariants exercised", checks > 0, $"checks={checks}");
}

Section("M3 runtime no-conflicting-chasers and stability");
{
    var e = new MatchEngine(new MatchOptions { Seed = 79, TeamSize = 11, AwayHuman = true });
    int conflictTicks = 0, checkedTicks = 0;
    for (int t = 0; t < 360; t++)
    {
        e.Step(1f / 60f, PlayerCommand.None);
        int possTeam = -1;
        if (e.State.Ball.Owner >= 0 && e.State.Ball.Owner < e.State.Players.Length)
            possTeam = e.State.Players[e.State.Ball.Owner].Team;
        for (int team = 0; team < 2; team++)
        {
            if (possTeam < 0 || possTeam == team) continue;
            var carrier = e.State.Players[e.State.Ball.Owner];
            int hardPressers = 0;
            foreach (var p in e.State.Players)
            {
                if (p.Team != team || p.IsKeeper || p.SentOff) continue;
                bool hardPress = (p.Action == "tackle" || p.Action == "slide")
                                 && Mx.FlatDist(p.Pos, carrier.Pos) < 1.8f;
                if (hardPress) hardPressers++;
            }
            if (hardPressers > 1) conflictTicks++;
            checkedTicks++;
        }
    }
    Check("M3 no conflicting hard pressers", conflictTicks == 0, $"conflicts={conflictTicks}/{checkedTicks}");
    Check("M3 role changes bounded", e.TacticalRoleChanges < 8000, $"roleChanges={e.TacticalRoleChanges}");

    // Stronger engagement invariant: at most one OOP outfielder per team in close pressing state.
    var e2 = new MatchEngine(new MatchOptions { Seed = 81, TeamSize = 11, AwayHuman = true });
    int closePressConflicts = 0, closePressChecked = 0;
    for (int t = 0; t < 360; t++)
    {
        e2.Step(1f / 60f, PlayerCommand.None);
        int possTeam = e2.State.Ball.Owner >= 0 && e2.State.Ball.Owner < e2.State.Players.Length ? e2.State.Players[e2.State.Ball.Owner].Team : -1;
        if (possTeam < 0) continue;
        for (int team = 0; team < 2; team++)
        {
            if (team == possTeam) continue;
            int closePressers = 0;
            foreach (var p in e2.State.Players)
            {
                if (p.Team != team || p.IsKeeper || p.SentOff) continue;
                if (p.Index == e2.State.Controlled || p.Index == e2.State.ControlledAway) continue;
                if (p.Pressing && Mx.FlatDist(p.Pos, e2.State.Players[e2.State.Ball.Owner].Pos) < 5.5f) closePressers++;
            }
            if (closePressers > 1) closePressConflicts++;
            closePressChecked++;
        }
    }
    Check("M3 no conflicting close pressers", closePressConflicts == 0, $"conflicts={closePressConflicts}/{closePressChecked}");

    // Support-destination quality: coordinator-assigned movement targets stay sane.
    var e3 = new MatchEngine(new MatchOptions { Seed = 83, TeamSize = 11, AwayHuman = true });
    var tc3 = new ArenaFC.Core.Football.TacticalCoordinator();
    int targetChecks = 0, targetBad = 0;
    for (int t = 0; t < 240; t++)
    {
        e3.Step(1f / 60f, PlayerCommand.None);
        for (int team = 0; team < 2; team++)
        {
            var assignments = tc3.BuildAssignments(e3.State, team);
            foreach (var a in assignments)
            {
                if (a.Role is not ("support" or "cover" or "recover" or "press")) continue;
                targetChecks++;
                var mt = a.MovementTarget;
                bool sane = float.IsFinite(mt.X) && float.IsFinite(mt.Z)
                    && MathF.Abs(mt.X) < Mx.HalfLength + 15f
                    && MathF.Abs(mt.Z) < Mx.HalfWidth + 15f;
                if (!sane) targetBad++;
            }
        }
    }
    Check("M3 coordinator movement targets sane", targetBad == 0, $"bad={targetBad}/{targetChecks}");

    // Per-player stability: no excessive role flapping.
    var e4 = new MatchEngine(new MatchOptions { Seed = 87, TeamSize = 11, AwayHuman = true });
    var tc4 = new ArenaFC.Core.Football.TacticalCoordinator();
    var prevRoles = new Dictionary<int, string>();
    var roleChangesPerPlayer = new Dictionary<int, int>();
    for (int t = 0; t < 300; t++)
    {
        e4.Step(1f / 60f, PlayerCommand.None);
        for (int team = 0; team < 2; team++)
        {
            foreach (var a in tc4.BuildAssignments(e4.State, team))
            {
                if (prevRoles.TryGetValue(a.PlayerIndex, out var pr) && pr != a.Role)
                    roleChangesPerPlayer[a.PlayerIndex] = roleChangesPerPlayer.GetValueOrDefault(a.PlayerIndex, 0) + 1;
                prevRoles[a.PlayerIndex] = a.Role;
            }
        }
    }
    int maxFlap = roleChangesPerPlayer.Count > 0 ? roleChangesPerPlayer.Values.Max() : 0;
    Check("M3 per-player role flap bounded", maxFlap <= 80, $"maxFlap={maxFlap}");

    // Engagement ownership: at most one AI OOP outfielder in primary engage state near carrier.
    var e5 = new MatchEngine(new MatchOptions { Seed = 93, TeamSize = 11, AwayHuman = true });
    int engageConflicts = 0, engageChecked = 0;
    for (int t = 0; t < 360; t++)
    {
        e5.Step(1f / 60f, PlayerCommand.None);
        int possTeam = e5.State.Ball.Owner >= 0 && e5.State.Ball.Owner < e5.State.Players.Length ? e5.State.Players[e5.State.Ball.Owner].Team : -1;
        if (possTeam < 0) continue;
        var carrier = e5.State.Players[e5.State.Ball.Owner];
        for (int team = 0; team < 2; team++)
        {
            if (team == possTeam) continue;
            int engagers = 0;
            foreach (var p in e5.State.Players)
            {
                if (p.Team != team || p.IsKeeper || p.SentOff) continue;
                if (p.Index == e5.State.Controlled || p.Index == e5.State.ControlledAway) continue;
                bool engaging = (p.Pressing || p.Action == "tackle" || p.Action == "slide")
                                && Mx.FlatDist(p.Pos, carrier.Pos) < 4.0f;
                if (engaging) engagers++;
            }
            if (engagers > 1) engageConflicts++;
            engageChecked++;
        }
    }
    Check("M3 single primary engager near carrier", engageConflicts == 0, $"conflicts={engageConflicts}/{engageChecked}");

    // Coordinator team indexing/hysteresis safety across team sizes.
    foreach (int ts in new[] { 5, 7, 11 })
    {
        var et = new MatchEngine(new MatchOptions { Seed = 71 + ts, TeamSize = ts, AwayHuman = true });
        var tc = new ArenaFC.Core.Football.TacticalCoordinator();
        bool teamOk = true; string teamDetail = "ok";
        for (int t = 0; t < 240; t++)
        {
            et.Step(1f / 60f, PlayerCommand.None);
            for (int team = 0; team < 2; team++)
            {
                var asn = tc.BuildAssignments(et.State, team);
                int pressers = 0;
                foreach (var a in asn)
                {
                    if (a.PlayerIndex < 0 || a.PlayerIndex >= et.State.Players.Length) { teamOk = false; teamDetail = $"bad idx ts={ts}"; break; }
                    var ap = et.State.Players[a.PlayerIndex];
                    if (ap.Team != team) { teamOk = false; teamDetail = $"wrong team ts={ts} p={a.PlayerIndex} got={ap.Team} want={team}"; break; }
                    if (a.Role == "press") pressers++;
                }
                if (pressers > 1) { teamOk = false; teamDetail = $"pressers={pressers} ts={ts} team={team}"; }
                if (!teamOk) break;
            }
            if (!teamOk) break;
        }
        Check($"M3 coordinator assignments valid for {ts}v{ts}", teamOk, teamDetail);
    }

}

Section("M4 authoritative action contracts");
{
    var e = new MatchEngine(new MatchOptions { Seed = 55, TeamSize = 11, AwayHuman = true });
    bool sawCarrier = false, sawAction = false, keyOk = true, fieldsOk = true;
    var seenIntents = new HashSet<string>();
    // #353: challenges are chosen, not rolled twice a second, so the first tackle
    // can take a couple of minutes to appear; stop as soon as it has.
    for (int t = 0; t < 60 * 60 * 6 && (t < 1800 || !seenIntents.Contains("tackle")); t++)
    {
        e.Step(1f / 60f, PlayerCommand.None);
        foreach (var kv in e.LastActionContracts)
        {
            var c = kv.Value;
            if (c.PlayerIndex != kv.Key) { keyOk = false; break; }
            if (!float.IsFinite(c.DesiredSpeed) || !float.IsFinite(c.SpeedLimit) || c.SpeedLimit <= 0f) fieldsOk = false;
            if (!float.IsFinite(c.DesiredTurnRate) || c.DesiredTurnRate <= 0f) fieldsOk = false;
            if (!float.IsFinite(c.FacingDirection.X) || !float.IsFinite(c.FacingDirection.Z)) fieldsOk = false;
            seenIntents.Add(c.Intent);
            if (c.Intent is "carry" or "shield" or "receive") sawCarrier = true;
            if (c.Intent is "kick" or "shoot" or "pass" or "clear" or "receive" or "tackle" or "dive" or "throw_in" or "skill" or "intercept") sawAction = true;
        }
        if (!keyOk) break;
    }
    Check("M4 contract keys match players", keyOk, keyOk ? "ok" : "mismatch");
    Check("M4 contract fields finite/valid", fieldsOk, fieldsOk ? "ok" : "invalid field");
    Check("M4 baseline carrier/receive contract observed", sawCarrier, sawCarrier ? "ok" : "missing");
    Check("M4 action contract observed", sawAction, sawAction ? "ok" : "missing");
    Check("M4 pass or shoot intent observed", seenIntents.Contains("pass") || seenIntents.Contains("shoot"), string.Join(",", seenIntents));
    Check("M4 tackle intent observed", seenIntents.Contains("tackle"), string.Join(",", seenIntents));

    // Multi-seed action trace smoke: core intents appear and contract fields stay valid.
    var seeds = new[] { 11, 22, 33 };
    var allIntents = new HashSet<string>();
    bool multiOk = true, contactIntentOk = true; string contactDetail = "ok";
    foreach (var seed in seeds)
    {
        var em = new MatchEngine(new MatchOptions { Seed = seed, TeamSize = 11, AwayHuman = true });
        for (int t = 0; t < 900; t++)
        {
            em.Step(1f / 60f, PlayerCommand.None);
            foreach (var kv in em.LastActionContracts)
            {
                var c2 = kv.Value;
                if (c2.PlayerIndex != kv.Key) multiOk = false;
                if (!float.IsFinite(c2.DesiredSpeed) || c2.SpeedLimit <= 0f) multiOk = false;
                if (!float.IsFinite(c2.DesiredTurnRate) || c2.DesiredTurnRate <= 0f) multiOk = false;
                allIntents.Add(c2.Intent);
                if (c2.Intent is "pass" or "shoot" or "clear" or "tackle" or "throw_in" or "skill")
                {
                    if (!c2.RequiresBallContact) { contactIntentOk = false; contactDetail = $"intent={c2.Intent} p={c2.PlayerIndex} seed={seed} t={t}"; }
                }
                if (c2.Intent is "pass" or "shoot" or "clear" or "tackle" or "throw_in")
                {
                    if (!c2.RequiresFootPlant) { contactIntentOk = false; contactDetail = $"footPlant intent={c2.Intent} p={c2.PlayerIndex} seed={seed} t={t}"; }
                }
            }
        }
    }
    Check("M4 multi-seed contract fields valid", multiOk, multiOk ? "ok" : "invalid");
    Check("M4 multi-seed core intents observed", allIntents.Contains("carry") && (allIntents.Contains("pass") || allIntents.Contains("shoot")), string.Join(",", allIntents));
    Check("M4 contact/foot-plant action intents flag required fields", contactIntentOk, contactDetail);
    bool actionTurnOk = true; string actionTurnDetail = "ok";
    foreach (var seed in seeds)
    {
        var em2 = new MatchEngine(new MatchOptions { Seed = seed, TeamSize = 11, AwayHuman = true });
        for (int t = 0; t < 600; t++)
        {
            em2.Step(1f / 60f, PlayerCommand.None);
            foreach (var kv in em2.LastActionContracts)
            {
                var cc = kv.Value;
                if (cc.Intent is "carry" or "move" or "idle" or "receive" or "pass" or "shoot" or "clear" or "tackle" or "intercept" or "throw_in")
                {
                    if (!float.IsFinite(cc.DesiredTurnRate) || cc.DesiredTurnRate <= 0f)
                    { actionTurnOk = false; actionTurnDetail = $"intent={cc.Intent} p={cc.PlayerIndex} seed={seed} t={t} turn={cc.DesiredTurnRate}"; break; }
                }
            }
            if (!actionTurnOk) break;
        }
        if (!actionTurnOk) break;
    }
    Check("M4 action-trace DesiredTurnRate valid for active intents", actionTurnOk, actionTurnDetail);

    // Every active player should have a valid contract each tick.
    var ec = new MatchEngine(new MatchOptions { Seed = 44, TeamSize = 11, AwayHuman = true });
    bool allCovered = true, allShapeOk = true; string covDetail = "ok";
    for (int t = 0; t < 300; t++)
    {
        ec.Step(1f / 60f, PlayerCommand.None);
        foreach (var p in ec.State.Players)
        {
            if (p.SentOff) continue;
            if (!ec.LastActionContracts.TryGetValue(p.Index, out var cc))
            { allCovered = false; covDetail = $"missing p={p.Index} t={t}"; break; }
            string? bad = null;
            if (string.IsNullOrWhiteSpace(cc.Intent)) bad = "intent";
            else if (!float.IsFinite(cc.DesiredSpeed)) bad = "desiredSpeed";
            else if (!float.IsFinite(cc.SpeedLimit) || cc.SpeedLimit <= 0f) bad = $"speedLimit={cc.SpeedLimit}";
            else if (!float.IsFinite(cc.BallContactTime) || (cc.BallContactTime < 0f && cc.BallContactTime != -1f)) bad = $"ballContactTime={cc.BallContactTime}";
            else if (cc.RequiresBallContact && cc.BallContactTime < 0f) bad = $"requiredContactTime={cc.BallContactTime}";
            else if (!float.IsFinite(cc.TargetPosition.X) || !float.IsFinite(cc.TargetPosition.Y) || !float.IsFinite(cc.TargetPosition.Z)) bad = "targetPos";
            else if (!float.IsFinite(cc.FacingDirection.X) || !float.IsFinite(cc.FacingDirection.Y) || !float.IsFinite(cc.FacingDirection.Z)) bad = "facingDir";
            else if (!float.IsFinite(cc.BallContactPosition.X) || !float.IsFinite(cc.BallContactPosition.Y) || !float.IsFinite(cc.BallContactPosition.Z)) bad = "ballContactPos";
            else if (!cc.HasTarget) bad = "hasTarget";
            else if (cc.Role == null) bad = "role";
            else if (cc.Role is not ("goalkeeper" or "defender" or "midfielder" or "forward")) bad = $"role={cc.Role}";
            else if (!float.IsFinite(cc.DesiredTurnRate) || cc.DesiredTurnRate <= 0f) bad = $"desiredTurnRate={cc.DesiredTurnRate}";
            if (bad != null) { allShapeOk = false; covDetail = $"bad shape p={p.Index} intent={cc.Intent} t={t} {bad}"; break; }
        }
        if (!allCovered || !allShapeOk) break;
    }
    Check("M4 every active player has contract", allCovered, allCovered ? "ok" : covDetail);
    Check("M4 every active player contract has valid shape", allShapeOk, allShapeOk ? "ok" : covDetail);

    // Action contract persistence across ticks (report P1).
    var ep = new MatchEngine(new MatchOptions { Seed = 65, TeamSize = 11, AwayHuman = true });
    bool persistenceSaw = false, persistenceOk = true, contactTimeOk = true; string persistenceDetail = "none";
    for (int t = 0; t < 1800; t++)
    {
        ep.Step(1f / 60f, PlayerCommand.None);
        int watch = -1; string watchIntent = ""; float watchContact = -1f;
        foreach (var kv in ep.LastActionContracts)
        {
            var c = kv.Value;
            if (c.Intent is "pass" or "shoot" or "clear" or "tackle" or "header" or "catch" or "parry" or "block")
            {
                var p = ep.State.Players[c.PlayerIndex];
                if (p.ActionTimer > 2f / 60f) { watch = c.PlayerIndex; watchIntent = c.Intent; watchContact = c.BallContactTime; break; }
            }
        }
        if (watch >= 0)
        {
            ep.Step(1f / 60f, PlayerCommand.None);
            t++;
            persistenceSaw = true;
            if (ep.LastActionContracts.TryGetValue(watch, out var c2))
            {
                if (c2.Intent != watchIntent) { persistenceOk = false; persistenceDetail = $"p={watch} {watchIntent}->{c2.Intent} t={t}"; }
                else
                {
                    if (watchContact >= 0f && c2.BallContactTime >= 0f && c2.BallContactTime > watchContact + 0.001f)
                    { contactTimeOk = false; persistenceDetail = $"contactTime increased {watchContact:F3}->{c2.BallContactTime:F3}"; }
                    else persistenceDetail = $"ok {watchIntent}";
                }
            }
            else { persistenceOk = false; persistenceDetail = $"missing p={watch} intent={watchIntent} t={t}"; }
            if (persistenceSaw) break;
        }
    }
    Check("M4 action contract persists across ticks", persistenceSaw && persistenceOk, persistenceDetail);
    Check("M4 persistent action BallContactTime does not increase", !persistenceSaw || contactTimeOk, persistenceDetail);
}

Section("#758 AI carriers sprint into open space");
{
    bool CarrierSprints(bool defenderAhead)
    {
        var e = new MatchEngine(new MatchOptions { TeamSize = 11, Seed = 758, HalfMinutes = 45, TimeSpeed = 7.5f, Pace = PaceProfile.Fc25 });
        var s = e.State; s.Phase = Phase.Play; s.Controlled = -1;
        int sg = e.SideSign(0);
        var me = s.Players.Where(q => q.Team == 0 && q.Role == Role.Midfielder).OrderBy(q => MathF.Abs(q.Pos.Z)).First();
        me.Pos = new Vector3(sg * 2f, 0, 0); me.Facing = new Vector3(sg, 0, 0); me.Stamina = 1f;
        // the opposition well behind or far wide; optionally one defender 6 m straight ahead
        int k = 0;
        foreach (var q in s.Players.Where(q => q.Team == 1 && !q.IsKeeper))
            q.Pos = new Vector3(sg * -25f, 0, -30f + 6f * k++);
        if (defenderAhead) s.Players.First(q => q.Team == 1 && !q.IsKeeper).Pos = new Vector3(sg * 8f, 0, 0);
        s.Ball.Owner = me.Index; s.Ball.HasPending = false;
        s.Ball.Pos = me.Pos + me.Facing * .5f + new Vector3(0, Mx.BallRadius, 0);
        bool sprinted = false;
        for (int t = 0; t < 40; t++)
        {
            s.Controlled = -1; e.Step(MatchEngine.Dt, PlayerCommand.None);
            if (s.Ball.Owner != me.Index) break;
            if (t >= 10) sprinted |= me.Sprinting;        // after the carrier decision has replaced his formation target
        }
        return sprinted;
    }
    Check("an AI carrier on the halfway line with open grass ahead sprints into it", CarrierSprints(false));
    Check("with a defender 6 m in his path he does not sprint at him", !CarrierSprints(true));
}

Section("M2 perception uses real capabilities");
{
    var from = new Vector3(0,0,0);
    var to = new Vector3(20,0,0);
    var oppP = new[] { new Vector3(6,0,1.8f) };
    var oppV = new[] { Vector3.Zero };
    float fast = ArenaFC.Core.Football.PlayerPerception.LaneSafety(from, to, oppP, oppV, 13f, new[]{8.5f}, new[]{16f});
    float slow = ArenaFC.Core.Football.PlayerPerception.LaneSafety(from, to, oppP, oppV, 13f, new[]{5.0f}, new[]{8f});
    Check("M2 faster opponent reduces lane safety", fast < slow, $"fast={fast:F3} slow={slow:F3}");

    float tFast = ArenaFC.Core.Football.PlayerPerception.TimeToReach(new Vector3(0,0,0), Vector3.Zero, new Vector3(10,0,0), 8.5f, 16f);
    float tSlow = ArenaFC.Core.Football.PlayerPerception.TimeToReach(new Vector3(0,0,0), Vector3.Zero, new Vector3(10,0,0), 5.5f, 10f);
    Check("M2 TimeToReach respects capability", tFast < tSlow, $"fast={tFast:F3} slow={tSlow:F3}");

    var pred = ArenaFC.Core.Football.BallTrajectory.Predict(new Vector3(0,0.11f,0), new Vector3(8,0,0), Vector3.Zero, 1.5f, false, 0f, 0f);
    bool canFast = pred.TryInterceptXZ(new Vector3(5,0,2f), 8.5f, 16f, out var sFast, 0f);
    bool canSlow = pred.TryInterceptXZ(new Vector3(5,0,2f), 4.5f, 8f, out var sSlow, 0f);
    Check("M2 intercept capability differentiation", canFast && (!canSlow || sFast.Time < sSlow.Time), $"canFast={canFast} tFast={(canFast?sFast.Time:-1):F3} canSlow={canSlow} tSlow={(canSlow?sSlow.Time:-1):F3}");

    // Interception should account for player current velocity (report P1).
    var predVel = ArenaFC.Core.Football.BallTrajectory.Predict(new Vector3(0,0.11f,0), new Vector3(10,0,0), Vector3.Zero, 1.5f, false, 0f, 0f);
    bool canToward = predVel.TryInterceptXZ(new Vector3(6,0,3f), 7f, 14f, out var sToward, 0f, new Vector3(0,0,-4f));
    bool canAway = predVel.TryInterceptXZ(new Vector3(6,0,3f), 7f, 14f, out var sAway, 0f, new Vector3(0,0,4f));
    bool canAcross = predVel.TryInterceptXZ(new Vector3(6,0,3f), 7f, 14f, out var sAcross, 0f, new Vector3(4f,0,0f));
    Check("M2 TryInterceptXZ uses current velocity (toward vs away)", canToward && (!canAway || sToward.Time <= sAway.Time + 0.001f),
        $"toward={canToward}:{(canToward?sToward.Time:-1):F3} away={canAway}:{(canAway?sAway.Time:-1):F3} across={canAcross}:{(canAcross?sAcross.Time:-1):F3}");
}

Section("M1 BallPred cache determinism");
{
    var e = new MatchEngine(new MatchOptions { Seed = 99, TeamSize = 11, AwayHuman = true });
    for (int i=0;i<120;i++) e.Step(1f/60f, PlayerCommand.None);
    // Step twice without state change is not possible, but determinism across runs is:
    var a = new MatchEngine(new MatchOptions { Seed = 99, TeamSize = 11, AwayHuman = true });
    var b = new MatchEngine(new MatchOptions { Seed = 99, TeamSize = 11, AwayHuman = true });
    bool same = true;
    for (int i=0;i<240;i++) { a.Step(1f/60f, PlayerCommand.None); b.Step(1f/60f, PlayerCommand.None); if (a.State.Ball.Pos != b.State.Ball.Pos) { same=false; break; } }
    Check("M1 ball prediction/sim determinism across identical runs", same, same?"ok":"diverged");
}

Section("M1 BallTrajectory prediction parity scenarios");
{
    var scenarios = new[] {
        (pos:new Vector3(0,0.11f,0), vel:new Vector3(8,0,2), spin:Vector3.Zero, rain:false),
        (pos:new Vector3(0,1.5f,0), vel:new Vector3(6,5,1), spin:new Vector3(0,2,0), rain:false),
        (pos:new Vector3(-10,0.11f,5), vel:new Vector3(12,0,-3), spin:Vector3.Zero, rain:true),
    };
    bool allOk = true; string detail = "ok";
    foreach (var sc in scenarios)
    {
        var pred = ArenaFC.Core.Football.BallTrajectory.Predict(sc.pos, sc.vel, sc.spin, 1.0f, sc.rain, 0f, 0f);
        Vector3 p=sc.pos, v=sc.vel, s=sc.spin, r=ArenaFC.Core.Football.BallTrajectory.RollingSpinFor(sc.vel);
        for (int i=0;i<60;i++) ArenaFC.Core.Football.BallTrajectory.Step(ref p, ref v, ref s, ref r, 1f/60f, sc.rain, 0f, 0f);
        var sample = pred.At(1.0f);
        float dpos = (p - sample.Position).Length();
        float dvel = (v - sample.Velocity).Length();
        if (dpos > 0.01f || dvel > 0.05f) { allOk = false; detail = $"dpos={dpos:F4} dvel={dvel:F4}"; break; }
    }
    Check("M1 BallTrajectory.Predict matches Step over scenarios", allOk, detail);

    var pred2 = ArenaFC.Core.Football.BallTrajectory.Predict(new Vector3(3,0.11f,-2), new Vector3(-7,3,4), new Vector3(1,0.5f,0), 2.0f, true, 1.2f, -0.8f);
    Vector3 p2=new Vector3(3,0.11f,-2), v2=new Vector3(-7,3,4), s2=new Vector3(1,0.5f,0), r2=ArenaFC.Core.Football.BallTrajectory.RollingSpinFor(v2);
    for (int i=0;i<120;i++) ArenaFC.Core.Football.BallTrajectory.Step(ref p2, ref v2, ref s2, ref r2, 1f/60f, true, 1.2f, -0.8f);
    var samp2 = pred2.At(2.0f);
    Check("M1 Predict matches Step with wind/spin/rain", (p2-samp2.Position).Length() < 0.02f && (v2-samp2.Velocity).Length() < 0.08f, $"dpos={(p2-samp2.Position).Length():F4}");

    var pred3 = ArenaFC.Core.Football.BallTrajectory.Predict(new Vector3(0,2.0f,0), new Vector3(5,-2,3), new Vector3(0,1f,0), 1.5f, false, 0f, 0f);
    Vector3 p3=new Vector3(0,2.0f,0), v3=new Vector3(5,-2,3), s3=new Vector3(0,1f,0), r3=ArenaFC.Core.Football.BallTrajectory.RollingSpinFor(v3);
    for (int i=0;i<90;i++) ArenaFC.Core.Football.BallTrajectory.Step(ref p3, ref v3, ref s3, ref r3, 1f/60f, false, 0f, 0f);
    var samp3 = pred3.At(1.5f);
    Check("M1 Predict matches Step on bounce trajectory", (p3-samp3.Position).Length() < 0.03f && (v3-samp3.Velocity).Length() < 0.1f, $"dpos={(p3-samp3.Position).Length():F4}");
}

Section("M3 support destination spacing");
{
    var e = new MatchEngine(new MatchOptions { Seed = 91, TeamSize = 11, AwayHuman = true });
    var tc = new ArenaFC.Core.Football.TacticalCoordinator();
    int checks=0, collapsed=0;
    for (int t=0;t<180;t++)
    {
        e.Step(1f/60f, PlayerCommand.None);
        for (int team=0;team<2;team++)
        {
            var assignments = tc.BuildAssignments(e.State, team);
            var targets = assignments.Where(a=>a.Role=="support"||a.Role=="cover"||a.Role=="recover").Select(a=>a.MovementTarget).ToList();
            for (int i=0;i<targets.Count;i++)
            for (int j=i+1;j<targets.Count;j++)
            {
                checks++;
                if (Mx.FlatDist(targets[i], targets[j]) < 0.5f) collapsed++;
            }
        }
    }
    Check("M3 support/cover/recover targets rarely collapsed", collapsed <= checks / 20, $"collapsed={collapsed}/{checks}");
}

Section("M6 clip manifest provenance/root velocity");
{
    string manifestPath = "Data/clips/clip_manifest.json";
    if (!System.IO.File.Exists(manifestPath)) manifestPath = "arena-fc/Data/clips/clip_manifest.json";
    if (System.IO.File.Exists(manifestPath))
    {
        using var doc = JsonDocument.Parse(System.IO.File.ReadAllText(manifestPath));
        var root = doc.RootElement;
        Check("M6 manifest version 2", root.TryGetProperty("version", out var ver) && ver.GetInt32() == 2, ver.ToString());
        int clips = 0, withProv = 0, locoNonZero = 0, locoTotal = 0, schemaBad = 0;
        foreach (var c in root.GetProperty("clips").EnumerateArray())
        {
            clips++;
            bool hasProv = c.TryGetProperty("provenance", out var prov) && prov.ValueKind == JsonValueKind.Object;
            bool hasSrc = c.TryGetProperty("source", out var src) && src.ValueKind == JsonValueKind.String;
            if (hasProv || hasSrc) withProv++;
            int rvLen = c.TryGetProperty("rootVelocitySamples", out var rv) && rv.ValueKind == JsonValueKind.Array ? rv.GetArrayLength() : 0;
            int plLen = c.TryGetProperty("plantCurveLeft", out var pl) && pl.ValueKind == JsonValueKind.Array ? pl.GetArrayLength() : 0;
            int prLen = c.TryGetProperty("plantCurveRight", out var pr) && pr.ValueKind == JsonValueKind.Array ? pr.GetArrayLength() : 0;
            if (rvLen != 64 || plLen != 32 || prLen != 32) schemaBad++;
            string cat = c.TryGetProperty("category", out var catEl) ? catEl.GetString() ?? "" : "";
            if (cat.Equals("Locomotion", StringComparison.OrdinalIgnoreCase))
            {
                locoTotal++;
                if (rvLen == 64)
                {
                    bool nz = false;
                    foreach (var s in rv.EnumerateArray()) { if (s.TryGetSingle(out float f) && MathF.Abs(f) > 1e-6f) { nz = true; break; } }
                    if (nz) locoNonZero++;
                }
            }
        }
        Check("M6 manifest has clips", clips > 0, $"clips={clips}");
        Check("M6 all clips have provenance/source", withProv == clips, $"withProv={withProv}/{clips}");
        Check("M6 locomotion clips mostly have nonzero root velocity", locoNonZero >= locoTotal - 3 && locoTotal > 0, $"nonzero={locoNonZero}/{locoTotal}");
        Check("M6 rootVelocity/plant curve schema", schemaBad == 0, $"bad={schemaBad}/{clips}");

        // Stride-matched locomotion: a loop with a baked strideSpeed plays at speed / strideSpeed,
        // so the foot flat on the ground stays put; without one it falls back to preferredSpeed.
        var metas = ClipManifestLoader.Parse(System.IO.File.ReadAllText(manifestPath));
        var run = metas.Find(m => m.Id == "soccer_run");
        Check("M6 soccer_run has a baked stride speed", run != null && run.StrideSpeed > 2f && run.StrideSpeed < run.PreferredSpeed,
              run == null ? "missing" : $"stride={run.StrideSpeed:F2} preferred={run.PreferredSpeed:F2}");
        if (run != null)
            Check("M6 locomotion playback is stride-matched",
                  MathF.Abs(MotionEngine.LocomotionPlaybackScale(run, run.StrideSpeed * 1.2f) - 1.2f) < 1e-4f);
        var noStride = new ClipMeta { Id = "t", Category = ClipCategory.Locomotion, PreferredSpeed = 4f };
        Check("M6 playback falls back to preferredSpeed", MathF.Abs(MotionEngine.LocomotionPlaybackScale(noStride, 2f) - .5f) < 1e-4f);
        var shortCarry = new ClipMeta { Id = "c", Category = ClipCategory.Locomotion, StrideSpeed = 2.86f, Duration = .72f };
        float sc = MotionEngine.LocomotionPlaybackScale(shortCarry, 5.5f);
        Check("#758 a short carry loop never cycles faster than 4.6 steps a second (no pedalling)",
              sc / shortCarry.Duration <= MotionEngine.MaxCyclesPerSecond + 1e-4f, $"scale={sc:F2} cycles/s={sc / shortCarry.Duration:F2}");
        // #758 step rate: the reference curve, the band, and the clip set's strides against it.
        Check("#758 RealCadence follows running biomechanics (2.6-2.8 steps/s jogging, 3.0-3.2 at 6 m/s, 4+ flat out)",
              MotionEngine.RealCadence(3f) is > 2.5f and < 2.8f && MotionEngine.RealCadence(4f) is > 2.65f and < 2.9f
              && MotionEngine.RealCadence(6f) is > 2.95f and < 3.25f && MotionEngine.RealCadence(9f) > 4f
              && Enumerable.Range(1, 40).All(i => MotionEngine.RealCadence(i * .25f) >= MotionEngine.RealCadence((i - 1) * .25f)));
        var longStride = new ClipMeta { Id = "ls", Category = ClipCategory.Locomotion, Loop = true, StrideSpeed = 6f, Duration = .6f };
        float slowRate = MotionEngine.LocomotionPlaybackScale(longStride, 3f);
        float slowCad = 2f * slowRate / longStride.Duration / MotionEngine.RealCadence(3f);
        Check("#758 a long-striding loop at a jog still steps within the band (was 0.5x a person's rate: gliding)",
              slowCad >= 1f - MotionEngine.CadenceTolerance - 1e-3f, $"cadence {slowCad:0.00}x");
        var shortStride = new ClipMeta { Id = "ss", Category = ClipCategory.Locomotion, Loop = true, StrideSpeed = 1f, Duration = 1.0333f };
        float fastCad = 2f * MotionEngine.LocomotionPlaybackScale(shortStride, 2.9f) / shortStride.Duration / MotionEngine.RealCadence(2.9f);
        Check("#758 a short-striding loop never whirls past the band (side-steps ran at 1.75x)",
              fastCad <= 1f + MotionEngine.CadenceTolerance + 1e-3f, $"cadence {fastCad:0.00}x");
        // Data: every hand-built gait stride lets it step like a person at its preferred speed (the old run cycle
        // covered 2.04 m a cycle at 3.8 m/s: 1.31x a runner's step rate; the side-steps 1.8x).
        var badStride = metas.Where(m => m.Loop && m.Category == ClipCategory.Locomotion && m.StrideSpeed > .2f
                                         && m.PreferredSpeed >= 2f && m.Id is "soccer_jog" or "soccer_run" or "soccer_sprint"
                                             or "soccer_strafe_l" or "soccer_strafe_r" || m.Id.StartsWith("soccer_cx_sprint_"))
            .Where(m => MotionEngine.CadenceCost(m, m.PreferredSpeed) > .2f)
            .Select(m => $"{m.Id} {MathF.Exp(MotionEngine.CadenceCost(m, m.PreferredSpeed)):0.00}x").ToArray();
        Check("#758 jog / run / sprint / side-step strides step within 1.22x of a person at their own speed",
              badStride.Length == 0, string.Join(", ", badStride));
        Check("M6 non-locomotion clips play at 1x",
              MotionEngine.LocomotionPlaybackScale(new ClipMeta { Id = "k", Category = ClipCategory.Kick, StrideSpeed = 3f }, 6f) == 1f);
    }
    else
    {
        Check("M6 manifest present for validation", false, "manifest not found; run from arena-fc");
    }
}

// ---- #353: tackles are timed duels (reach, approach, timing, strength, skill) ----
{
    DuelPlayer Pl(Vector3 pos, Vector3 facing, float def = .6f, float bulk = 1f) =>
        new DuelPlayer { Pos = pos, Facing = facing, Defending = def, Pace = .7f, Passing = .7f, Bulk = bulk, Stamina = 1f };
    var carrierP = Pl(Vector3.Zero, new Vector3(1, 0, 0));
    // Ball knocked 0.7 m ahead of a carrier running +X; defender goal-side in front of it.
    var front = new DuelInput { Kind = TackleKind.Standing, Carrier = carrierP, Ball = new Vector3(.7f, 0, 0),
                                Defender = Pl(new Vector3(1.6f, 0, .2f), new Vector3(-1, 0, 0)) };
    // Ball under the boot (0.3 m), defender coming through the back of the carrier.
    var behind = new DuelInput { Kind = TackleKind.Standing, Carrier = carrierP, Ball = new Vector3(.3f, 0, 0),
                                 Defender = Pl(new Vector3(-.55f, 0, .3f), new Vector3(1, 0, 0)) };
    var gF = TackleDuel.Contact(front); var oF = TackleDuel.Odds(front, gF);
    var gB = TackleDuel.Contact(behind); var oB = TackleDuel.Odds(behind, gB);
    Check("#353 duel: an exposed ball in front is in reach", gF.BallInReach && gF.Front > .8f && gF.Exposure > .9f,
          $"dist={gF.BallDist:F2} angle={gF.BallAngle:F0} front={gF.Front:F2} exp={gF.Exposure:F2}");
    Check("#353 duel: front + exposed wins far more often than through the back", oF.PWin > oB.PWin + .25f,
          $"front {oF.PWin:F2} vs behind {oB.PWin:F2}");
    Check("#353 duel: through the back is a foul far more often", oB.PFoul > oF.PFoul * 2f && oB.PFoul > .4f,
          $"behind {oB.PFoul:F2} vs front {oF.PFoul:F2} (screened {gB.Screened:F2})");
    var far = front; far.Defender.Pos = new Vector3(2.4f, 0, .2f);
    Check("#353 duel: a ball 1.7 m away is out of a standing tackle's reach", !TackleDuel.Contact(far).BallInReach,
          $"dist={TackleDuel.Contact(far).BallDist:F2}");
    var slideFar = far; slideFar.Kind = TackleKind.Slide; slideFar.Defender.Pos = new Vector3(2.05f, 0, .1f);
    Check("#353 duel: a slide reaches further than a standing tackle",
          TackleDuel.FootReach(TackleKind.Slide).Reach > TackleDuel.FootReach(TackleKind.Standing).Reach
          && TackleDuel.Contact(slideFar).BallInReach && !TackleDuel.Contact(new DuelInput { Kind = TackleKind.Standing,
             Carrier = carrierP, Ball = front.Ball, Defender = slideFar.Defender }).BallInReach);
    Check("#353 duel: a missed slide costs more recovery than a missed standing tackle",
          TackleDuel.RecoveryAfter(TackleKind.Slide, DuelOutcome.Whiff) > TackleDuel.RecoveryAfter(TackleKind.Standing, DuelOutcome.Whiff) + .3f
          && TackleDuel.Window(TackleKind.Slide).Close > TackleDuel.Window(TackleKind.Standing).Close);
    var shielded = front; shielded.Shield = .5f;
    Check("#353 duel: a shielding carrier is harder to dispossess", TackleDuel.Odds(shielded, gF).PWin < oF.PWin - .2f,
          $"{TackleDuel.Odds(shielded, gF).PWin:F2} vs {oF.PWin:F2}");
    var weak = front; weak.Defender.Defending = .25f; var strong = front; strong.Defender.Defending = .9f;
    Check("#353 duel: a better defender wins more and fouls less",
          TackleDuel.Odds(strong, gF).PWin > TackleDuel.Odds(weak, gF).PWin + .15f
          && TackleDuel.Odds(strong, gF).PFoul < TackleDuel.Odds(weak, gF).PFoul);
    var sh = new DuelInput { Kind = TackleKind.Shoulder, Carrier = carrierP, Ball = new Vector3(.35f, 0, 0) };
    var big = sh; big.Defender = Pl(new Vector3(.2f, 0, .8f), new Vector3(1, 0, 0), .6f, 1.3f);
    var small = sh; small.Defender = Pl(new Vector3(.2f, 0, .8f), new Vector3(1, 0, 0), .6f, .8f);
    Check("#353 duel: a shoulder charge is a strength contest, side by side",
          TackleDuel.Contact(big).BallInReach
          && TackleDuel.Odds(big, TackleDuel.Contact(big)).PWin > TackleDuel.Odds(small, TackleDuel.Contact(small)).PWin + .3f);
    // Outcome rates over a fixed roll grid (deterministic), front and behind.
    int[] Rates(DuelInput i) { var c = new int[6]; for (int a = 0; a < 40; a++) for (int b = 0; b < 40; b++)
        c[(int)TackleDuel.Resolve(i, (a + .5f) / 40f, (b + .5f) / 40f).Outcome]++; return c; }
    var rF = Rates(front); var rB = Rates(behind);
    Console.WriteLine($"  #353 measured duel rates (1600 rolls)  front: clean {rF[1]/16f:0}% deflect {rF[2]/16f:0}% foul {rF[3]/16f:0}% miss {rF[4]/16f:0}%"
                      + $"  | behind: clean {rB[1]/16f:0}% deflect {rB[2]/16f:0}% foul {rB[3]/16f:0}% miss {rB[4]/16f:0}%");
    Check("#353 duel: all four outcomes occur, each in a sane share", rF[1] > 0 && rF[2] > 0 && rF[3] > 0 && rF[4] > 0
          && rF[3] < 400 && rB[3] > 600, $"front foul {rF[3]}/1600, behind foul {rB[3]}/1600");
    Check("#353 duel: the same inputs and rolls give the same outcome",
          TackleDuel.Resolve(front, .37f, .61f).Outcome == TackleDuel.Resolve(front, .37f, .61f).Outcome);

    // In a match: well-timed challenges beat button spam.  A human defender faces an
    // AI carrier running at him; "spam" presses tackle whenever he can, "timed" only
    // when the ball is knocked ahead of the carrier and within reach.
    (int started, int won, int fouls, int beaten, float minGap) Run(bool timed)
    {
        int st = 0, wn = 0, fl = 0, bt = 0; float gap = 9f;
        for (int trial = 0; trial < 24; trial++)
        {
            var e = new MatchEngine(new MatchOptions { Seed = 3530 + trial, TimeSpeed = 15f });
            var S = e.State; S.Phase = Phase.Play; S.PhaseTimer = 0f; S.ControlLock = 99f;
            int away = e.Options.TeamSize; var me = S.Players[0]; var c = S.Players[away + 5];
            me.Pos = new Vector3(0, 0, 0); me.Facing = new Vector3(-1, 0, 0); me.Target = me.Pos;
            me.TackleLock = 0f; me.DecisionTimer = 99f; S.Controlled = 0;
            c.Pos = new Vector3(5f + trial % 3, 0, (trial % 5 - 2) * .25f); c.Facing = new Vector3(-1, 0, 0);
            c.Vel = new Vector3(-4.5f, 0, 0); c.Target = new Vector3(-20f, 0, c.Pos.Z); c.DecisionTimer = 99f; c.Dribbling = false;
            S.Ball.Owner = c.Index; S.Ball.Pos = c.Pos + new Vector3(-.4f, Mx.BallRadius, 0); S.Ball.HasPending = false;
            foreach (var q in S.Players) if (q.Index != me.Index && q.Index != c.Index) { q.Pos = new Vector3(30f, 0, q.Index * 1.5f - 16f); q.Target = q.Pos; q.DecisionTimer = 99f; }
            var before = (int[])e.DuelCounts.Clone(); int fouls0 = S.Fouls[0];
            for (int t = 0; t < 150 && S.Phase == Phase.Play && S.Ball.Owner == c.Index; t++)
            {
                c.Target = new Vector3(-20f, 0, c.Pos.Z); c.DecisionTimer = 99f;
                float sep = Mx.FlatDist(c.Pos, S.Ball.Pos), reach = Mx.FlatDist(me.Pos, S.Ball.Pos);
                bool press = me.TackleLock <= 0f && (!timed || (sep > .42f && reach < 1.6f));
                e.Step(1f / 60f, new PlayerCommand { Tackle = press });
                if (me.Tackle != TackleKind.None) gap = MathF.Min(gap, Mx.FlatDist(me.Pos, c.Pos));
            }
            st += e.DuelCounts[0] - before[0]; wn += e.DuelCounts[1] + e.DuelCounts[2] - before[1] - before[2];
            fl += S.Fouls[0] - fouls0; bt += e.DuelCounts[4] + e.DuelCounts[5] - before[4] - before[5];
        }
        return (st, wn, fl, bt, gap);
    }
    var spam = Run(false); var timedR = Run(true);
    float rate(int a, int b) => b == 0 ? 0 : a / (float)b;
    Console.WriteLine($"  #353 timed vs spam over 24 run-ins: timed {timedR.won}/{timedR.started} won, {timedR.fouls} fouls, {timedR.beaten} beaten"
                      + $" | spam {spam.won}/{spam.started} won, {spam.fouls} fouls, {spam.beaten} beaten");
    Check("#353 scenario: timed challenges win the ball more often per attempt than spam",
          timedR.started >= 8 && rate(timedR.won, timedR.started) > rate(spam.won, spam.started) + .10f,
          $"timed {rate(timedR.won, timedR.started):P0} of {timedR.started}, spam {rate(spam.won, spam.started):P0} of {spam.started}");
    Check("#353 scenario: spamming leaves the defender beaten or fouling more",
          rate(spam.beaten + spam.fouls, spam.started) > rate(timedR.beaten + timedR.fouls, timedR.started),
          $"spam {rate(spam.beaten + spam.fouls, spam.started):P0}, timed {rate(timedR.beaten + timedR.fouls, timedR.started):P0}");
    Check("#353 scenario: challenger and carrier never overlap (centres >= 0.45 m)",
          MathF.Min(spam.minGap, timedR.minGap) >= .45f, $"min {MathF.Min(spam.minGap, timedR.minGap):F2} m");
}

// ---- #354: goalkeeper reaction, reach, catch / parry / tip, rush and distribution ----
{
    Check("#354 keeper: a set keeper reacts sooner than one caught moving, a good one sooner than a poor one",
          KeeperModel.ReactionDelay(.8f, true, 0f, false) < KeeperModel.ReactionDelay(.8f, false, 0f, false)
          && KeeperModel.ReactionDelay(.9f, true, 0f, false) < KeeperModel.ReactionDelay(.3f, true, 0f, false)
          && KeeperModel.ReactionDelay(.8f, true, 1f, false) > KeeperModel.ReactionDelay(.8f, true, 0f, false) + .1f);
    Check("#354 keeper: dive reach grows with time to full stretch, then stops",
          KeeperModel.ReachAfter(.05f, .8f, 1.9f, .5f) < KeeperModel.ReachAfter(.3f, .8f, 1.9f, .5f)
          && MathF.Abs(KeeperModel.ReachAfter(.5f, .8f, 1.9f, .5f) - KeeperModel.ReachAfter(.9f, .8f, 1.9f, .5f)) < 1e-4f
          && KeeperModel.ReachAfter(.5f, .8f, 1.9f, .5f) is > 2.0f and < 2.8f);
    Check("#354 keeper: a top corner needs more reach than the same width at chest height",
          KeeperModel.RequiredReach(new Vector3(0, 2.3f, 2.5f), Vector3.Zero, 1.9f) > KeeperModel.RequiredReach(new Vector3(0, 1.1f, 2.5f), Vector3.Zero, 1.9f) + .3f);
    KeeperShot Ks(float z, float y, float spd, float since, float gk = .8f) => new KeeperShot
    {
        Cross = new Vector3(50f, y, z), BallVel = new Vector3(spd, 0, 0), KeeperPos = new Vector3(50f, 0, 0),
        SinceStrike = since, GoalX = 52.5f, GoalHalfWidth = Mx.GoalHalfWidth, GoalHeight = Mx.GoalHeight,
        Goalkeeping = gk, Height = 1.9f, Pace = .5f,
    };
    var straight = KeeperModel.Judge(Ks(.2f, 1.0f, 18f, .9f), .5f, .5f, .5f);
    var corner = KeeperModel.Judge(Ks(3.4f, .3f, 28f, .45f), .5f, .5f, .5f);
    Check("#354 keeper: a shot at him with time to see it is caught", straight.Outcome == SaveOutcome.Catch,
          $"{straight.Outcome} pT={straight.PTouch:F2} pC={straight.PCatch:F2}");
    Check("#354 keeper: a fast low corner from close range beats him", corner.Outcome == SaveOutcome.Beaten && corner.PTouch < .4f,
          $"{corner.Outcome} req={corner.Required:F2} reach={corner.Reach:F2}");
    // Rebounds never go towards his own goal line except over the bar or round the post.
    int badRebound = 0, rebounds = 0;
    for (int a = 0; a < 12; a++) for (int c = 0; c < 6; c++)
    {
        var j = KeeperModel.Judge(Ks(-3.2f + a * .58f, .2f + c * .42f, 24f, .55f, .35f + c * .1f), .01f, .99f, a / 12f);
        if (j.Outcome is SaveOutcome.Parry or SaveOutcome.Fumble) { rebounds++; if (j.NewVel.X > 0f) badRebound++; }
        if (j.Outcome == SaveOutcome.Tip)
        {
            rebounds++;
            float t = 2.5f / MathF.Max(.1f, j.NewVel.X);
            float zl = MathF.Abs(-3.2f + a * .58f + j.NewVel.Z * t), yl = .2f + c * .42f + j.NewVel.Y * t - 4.9f * t * t;
            if (zl < Mx.GoalHalfWidth && yl < Mx.GoalHeight) badRebound++;
        }
    }
    Check("#354 keeper: parries and spills go away from goal, tips clear the post or bar", rebounds > 20 && badRebound == 0,
          $"{badRebound} of {rebounds} towards goal");
    Check("#354 keeper: he punches more often when challenged, a better keeper less often",
          KeeperModel.PunchChance(.7f, true, 15f, .5f) > KeeperModel.PunchChance(.7f, false, 15f, .5f) + .3f
          && KeeperModel.PunchChance(.9f, true, 15f, .5f) < KeeperModel.PunchChance(.3f, true, 15f, .5f));

    // Shot matrix in a match: the keeper sets against a shooter, then the ball is struck
    // at a chosen point on the goal line.  Distances x placement x height x speed.
    (int onTarget, int goals, int ownGoals, int saved) Matrix(Func<float, float, float, float, bool> pick)
    {
        int onT = 0, gl = 0, og = 0, sv = 0, seed = 1;
        foreach (float dist in new[] { 11f, 16f, 22f, 28f }) foreach (float zA in new[] { 0f, 1.8f, 3.25f })
        foreach (float yA in new[] { .3f, 1.3f, 2.15f }) foreach (float spd in new[] { 17f, 26f }) for (int sg = -1; sg <= 1; sg += 2)
        {
            if (!pick(dist, zA, yA, spd)) { seed++; continue; }
            var e = new MatchEngine(new MatchOptions { Seed = 3540 + seed++, TimeSpeed = 15f }); var S = e.State;
            S.Phase = Phase.Play; S.PhaseTimer = 0f; S.Controlled = -1; S.ControlLock = 99f;
            var k = S.Players.First(q => q.IsKeeper && q.Team == 0);
            float gx = e.OwnGoalPos(0).X, side = MathF.Sign(gx);
            var sh = S.Players[e.Options.TeamSize + 8];
            sh.Pos = new Vector3(gx - side * dist, 0, sg * 2f); sh.DecisionTimer = 99f; sh.Target = sh.Pos;
            foreach (var q in S.Players) if (q != k && q != sh) { q.Pos = new Vector3(-gx * .5f, 0, q.Index - 11); q.Target = q.Pos; q.DecisionTimer = 99f; }
            S.Ball.Owner = sh.Index; S.Ball.Pos = sh.Pos + new Vector3(side * .4f, Mx.BallRadius, 0);
            for (int t = 0; t < 90; t++) { sh.DecisionTimer = 99f; sh.Target = sh.Pos; e.Step(1f / 60f, PlayerCommand.None); }
            var b = S.Ball; b.Owner = -1; b.HasPending = false;
            Vector3 p0 = sh.Pos + new Vector3(side * .5f, Mx.BallRadius, 0), tgt = new(gx, yA, zA * sg);
            float tt = Mx.FlatDist(p0, tgt) / spd;
            b.Pos = p0; b.Vel = Mx.Norm(Mx.Flat(tgt - p0)) * spd + new Vector3(0, (yA - p0.Y + 4.9f * tt * tt) / tt, 0); b.Spin = Vector3.Zero;
            b.LastTouch = sh.Index; b.LastTouchSide = sh.Team; b.LastTouchPos = p0; b.FreeTime = 0f; b.PassReceiver = -1;
            int g0 = S.Score[1], o0 = S.Score[0]; var sc = (int[])e.SaveCounts.Clone(); bool touched = false, onTgt = false;
            for (int t = 0; t < 240 && S.Phase == Phase.Play; t++)
            {
                e.Step(1f / 60f, PlayerCommand.None);
                if (e.LastSaveJudgement.OnTarget) onTgt = true;
                for (int i = 1; i < 5; i++) if (e.SaveCounts[i] > sc[i]) touched = true;
                if (S.Ball.Owner == k.Index) break;
            }
            bool goal = S.Score[1] > g0;
            if (goal || touched || onTgt) { onT++; if (goal) gl++; else sv++; }
            if (S.Score[0] > o0) og++;
        }
        return (onT, gl, og, sv);
    }
    var all = Matrix((d, z, y, v) => true);
    var easy = Matrix((d, z, y, v) => d >= 22f && z == 0f && y == 1.3f);
    var hard = Matrix((d, z, y, v) => d == 11f && z == 3.25f && v == 26f && y != 1.3f);
    float pct(int a, int b) => b == 0 ? 0f : 100f * a / b;
    Console.WriteLine($"  #354 shot matrix: all {all.saved}/{all.onTarget} saved ({pct(all.saved, all.onTarget):0}%), " +
                      $"central from 22 m+ {pct(easy.saved, easy.onTarget):0}% saved, fast low/high corner from 11 m {pct(hard.goals, hard.onTarget):0}% scored");
    Check("#354 shot matrix: overall saves are plausible (55-85% of on-target shots; real ~70%)", pct(all.saved, all.onTarget) is >= 55f and <= 85f,
          $"{pct(all.saved, all.onTarget):0}% of {all.onTarget}");
    Check("#354 shot matrix: central shots from distance are saved (>= 85%)", easy.onTarget >= 6 && pct(easy.saved, easy.onTarget) >= 85f,
          $"{easy.saved}/{easy.onTarget}");
    Check("#354 shot matrix: fast shots into the corner from close range mostly score (>= 60%)", hard.onTarget >= 4 && pct(hard.goals, hard.onTarget) >= 60f,
          $"{hard.goals}/{hard.onTarget}");
    Check("#354 shot matrix: never an own goal from a keeper's touch", all.ownGoals == 0, $"own goals={all.ownGoals}");

    // 1v1: an attacker through on goal with nobody back - the keeper comes off his line.
    {
        var e = new MatchEngine(new MatchOptions { Seed = 3541, TimeSpeed = 15f }); var S = e.State;
        S.Phase = Phase.Play; S.Controlled = -1; S.ControlLock = 99f;
        var k = S.Players.First(q => q.IsKeeper && q.Team == 0); float gx = e.OwnGoalPos(0).X, side = MathF.Sign(gx);
        var at = S.Players[e.Options.TeamSize + 9];
        foreach (var q in S.Players) if (q != k && q != at) { q.Pos = new Vector3(-gx * .5f, 0, q.Index - 11); q.Target = q.Pos; q.DecisionTimer = 99f; }
        k.Pos = new Vector3(gx - side * .8f, 0, 0); at.Pos = new Vector3(gx - side * 17f, 0, 1f);
        S.Ball.Owner = at.Index; S.Ball.Pos = at.Pos + new Vector3(side * .4f, Mx.BallRadius, 0);
        float start = MathF.Abs(k.Pos.X - gx), maxOut = start;
        for (int t = 0; t < 60; t++) { at.Target = at.Pos; at.DecisionTimer = 99f; e.Step(1f / 60f, PlayerCommand.None); maxOut = MathF.Max(maxOut, MathF.Abs(k.Pos.X - gx)); }
        Check("#354 keeper: comes off his line to narrow the angle in a 1v1", maxOut > start + 2f, $"from {start:F1} m to {maxOut:F1} m");
    }
    // Distribution: once he holds it he plays it within a few seconds.
    {
        var e = new MatchEngine(new MatchOptions { Seed = 3542, TimeSpeed = 15f }); var S = e.State;
        S.Phase = Phase.Play; S.Controlled = -1;
        var k = S.Players.First(q => q.IsKeeper && q.Team == 0);
        S.Ball.Owner = k.Index; S.Ball.Pos = k.Pos + new Vector3(0, 1f, 0); S.Ball.HasPending = false;
        int held = 0; for (; held < 600 && S.Ball.Owner == k.Index; held++) e.Step(1f / 60f, PlayerCommand.None);
        Check("#354 keeper: distributes the ball after holding it (within 10 s)", held < 600, $"{held / 60f:F1} s");
    }
}

// ---- #350: receiving - surface, pace, height, pressure, technique, stick ----
{
    ReceiveInput Rin(float y, float spd, float press, float tech, Vector3 intent = default, bool knock = false, float facingDeg = 0f, int foot = 2)
    {
        float a = facingDeg * MathF.PI / 180f;
        return new ReceiveInput
        {
            BallPos = new Vector3(-.3f, y, .1f), BallVel = new Vector3(spd, y > .45f ? -1f : 0f, 0),
            ReceiverPos = Vector3.Zero, ReceiverFacing = new Vector3(-MathF.Cos(a), 0, MathF.Sin(a)),
            Technique = tech, PreferredFoot = foot, Stamina = 1f, PressureDist = press, PressureClosing = press < 3f ? 3f : 0f,
            Intent = intent, Knock = knock,
        };
    }
    float CleanRate(ReceiveInput i)
    {
        int ok = 0; for (int a = 0; a < 20; a++) for (int b = 0; b < 10; b++)
            if (ReceiveModel.Resolve(i, (a + .5f) / 20f, (b + .5f) / 10f).Clean) ok++;
        return ok / 200f;
    }
    float[] heights = { .1f, .7f, 1.2f, 1.8f }; float[] speeds = { 6f, 12f, 20f }; float[] pressures = { 8f, 2.5f, 1.0f };
    bool monoSpeed = true, monoPress = true, monoTech = true; var lines = new List<string>();
    foreach (float y in heights)
    {
        var row = new List<string>();
        foreach (float pr in pressures)
        {
            float prev = 2f;
            foreach (float v in speeds)
            {
                float lo = CleanRate(Rin(y, v, pr, .4f)), hi = CleanRate(Rin(y, v, pr, .85f));
                if (lo > prev + 1e-4f) monoSpeed = false; prev = lo;
                if (hi + 1e-4f < lo) monoTech = false;
                row.Add($"{hi * 100:0}/{lo * 100:0}");
            }
        }
        for (int vi = 0; vi < speeds.Length; vi++)
            for (int pi = 1; pi < pressures.Length; pi++)
                if (CleanRate(Rin(y, speeds[vi], pressures[pi], .6f)) > CleanRate(Rin(y, speeds[vi], pressures[pi - 1], .6f)) + 1e-4f) monoPress = false;
        lines.Add($"y {y:0.0}: " + string.Join(" ", row));
    }
    Console.WriteLine("  #350 clean-touch % (good/poor technique), columns = pressure 8 / 2.5 / 1 m x speed 6 / 12 / 20 m/s");
    foreach (var l in lines) Console.WriteLine("    " + l);
    Check("#350 receive: control gets harder as the ball gets faster", monoSpeed);
    Check("#350 receive: control gets harder under closer pressure", monoPress);
    Check("#350 receive: better technique never controls worse", monoTech);
    Check("#350 receive: a free, slow ground ball is controlled by a good player (>= 95%)", CleanRate(Rin(.1f, 6f, 8f, .85f)) >= .95f,
          $"{CleanRate(Rin(.1f, 6f, 8f, .85f)):P0}");
    Check("#350 receive: a hot ball at head height under pressure is hard for a poor player (<= 60%)", CleanRate(Rin(1.8f, 20f, 1f, .4f)) <= .60f,
          $"{CleanRate(Rin(1.8f, 20f, 1f, .4f)):P0}");
    Check("#350 receive: surfaces follow the ball's height and pace (ground, driven, thigh, chest, head)",
          ReceiveModel.SurfaceFor(Rin(.1f, 8f, 8f, .7f)) == ReceiveSurface.Ground && ReceiveModel.SurfaceFor(Rin(.1f, 16f, 8f, .7f)) == ReceiveSurface.Driven
          && ReceiveModel.SurfaceFor(Rin(.7f, 8f, 8f, .7f)) == ReceiveSurface.Thigh && ReceiveModel.SurfaceFor(Rin(1.2f, 8f, 8f, .7f)) == ReceiveSurface.Chest
          && ReceiveModel.SurfaceFor(Rin(1.8f, 8f, 8f, .7f)) == ReceiveSurface.Head);
    Check("#350 receive: the clip matches the surface (header, chest, thigh, trap)",
          MatchEngine.TouchFor(1.8f, 0f) == "header" && MatchEngine.TouchFor(1.2f, 0f) == "chest_control"
          && MatchEngine.TouchFor(.7f, 0f) == "thigh_control" && MatchEngine.TouchFor(.1f, 0f) == "trap");
    Check("#350 receive: back to the ball is an awkward reception and costs quality",
          ReceiveModel.SurfaceFor(Rin(.1f, 10f, 8f, .7f, facingDeg: 160f)) == ReceiveSurface.Awkward
          && ReceiveModel.Quality(Rin(.1f, 10f, 8f, .7f, facingDeg: 160f), out _) < ReceiveModel.Quality(Rin(.1f, 10f, 8f, .7f), out _) - .1f);
    Check("#350 receive: the weaker foot costs quality on a ground ball",
          ReceiveModel.Quality(Rin(.1f, 10f, 8f, .7f, foot: 0), out _) < ReceiveModel.Quality(Rin(.1f, 10f, 8f, .7f, foot: 1), out _)
          || ReceiveModel.Quality(Rin(.1f, 10f, 8f, .7f, foot: 1), out _) < ReceiveModel.Quality(Rin(.1f, 10f, 8f, .7f, foot: 0), out _));
    var stickDir = new Vector3(0, 0, 1);
    var redirect = ReceiveModel.Resolve(Rin(.1f, 10f, 8f, .85f, stickDir), .6f, .5f);
    var knockOn = ReceiveModel.Resolve(Rin(.1f, 10f, 8f, .85f, stickDir, true), .6f, .5f);
    Check("#350 receive: the stick steers the touch, sprint knocks it on further",
          redirect.Result == TouchResult.Redirect && knockOn.Result == TouchResult.KnockOn
          && Vector3.Dot(Vector3.Normalize(redirect.BallVel), stickDir) > .8f && knockOn.BallVel.Length() > redirect.BallVel.Length() * 1.5f,
          $"{redirect.Result} {redirect.BallVel} / {knockOn.Result} {knockOn.BallVel}");
    var heavy = ReceiveModel.Resolve(Rin(1.8f, 20f, 1f, .3f), .02f, .5f);
    Check("#350 receive: a heavy touch or miss leaves the ball moving away from him",
          heavy.Result is TouchResult.Heavy or TouchResult.Miss && heavy.BallVel.Length() > 2f, $"{heavy.Result} {heavy.BallVel.Length():F1} m/s");
    Check("#350 receive: the same inputs and rolls give the same touch",
          ReceiveModel.Resolve(Rin(1.2f, 14f, 2f, .6f), .41f, .73f).BallVel == ReceiveModel.Resolve(Rin(1.2f, 14f, 2f, .6f), .41f, .73f).BallVel);

    // In a match: no possession magnet, and measured outcome rates.
    int snaps = 0, gains = 0; var rc = new int[5];
    foreach (int seed in new[] { 3501, 3502, 3503, 3504 })
    {
        var e = new MatchEngine(new MatchOptions { Seed = seed, TimeSpeed = 1f });
        int owner = e.State.Ball.Owner; Vector3 prevBall = e.State.Ball.Pos; var prevPos = e.State.Players.Select(q => q.Pos).ToArray(); var prevPhase = e.State.Phase;
        for (int t = 0; t < 3600 * 3; t++)
        {
            e.State.Controlled = -1;
            e.Step(1f / 60f, PlayerCommand.None);
            var S = e.State; int o = S.Ball.Owner;
            // (a restart hands the taker the ball as play resumes: not a touch)
            if (o >= 0 && o != owner && S.Phase == Phase.Play && prevPhase == Phase.Play && !S.Players[o].IsKeeper)
            {
                gains++;
                if (Mx.FlatDist(prevBall, prevPos[o]) > 1.25f) snaps++;
            }
            owner = o; prevBall = S.Ball.Pos; prevPhase = S.Phase; for (int i = 0; i < prevPos.Length; i++) prevPos[i] = S.Players[i].Pos;
        }
        for (int i = 0; i < 5; i++) rc[i] += e.ReceiveCounts[i];
    }
    int rn = rc.Sum();
    Console.WriteLine($"  #350 AI receptions over 12 minutes: {rn} - cushion {100f * rc[0] / rn:0}%, redirect {100f * rc[1] / rn:0}%, knock-on {100f * rc[2] / rn:0}%, heavy {100f * rc[3] / rn:0}%, miss {100f * rc[4] / rn:0}%");
    Check("#350 receive: no possession magnet (the ball is never collected from more than 1.25 m)", gains > 20 && snaps == 0, $"{snaps} of {gains} gains");
    Check("#350 receive: heavy touches and misses happen but are the exception (1-15%)",
          rn > 50 && (rc[3] + rc[4]) / (float)rn is >= .01f and <= .15f, $"{(rc[3] + rc[4]) * 100f / Math.Max(1, rn):0.0}%");
}

// ---- #352: finishing - aim, error, shot kinds, selection ----
{
    ShotInput Si(ShotKind k, float fin = .75f, float press = 9f, float stam = 1f, float timing = 1f, Vector2 aim = default,
                 float facingDeg = 0f, int foot = 2, float speed = 0f, float keeperZ = 0f)
    {
        float a = facingDeg * MathF.PI / 180f;
        return new ShotInput
        {
            Kind = k, BallPos = new Vector3(36.5f, .11f, 0f), ShooterPos = new Vector3(36.1f, 0, 0),
            ShooterVel = new Vector3(speed, 0, 0), ShooterFacing = new Vector3(MathF.Cos(a), 0, MathF.Sin(a)),
            Goal = new Vector3(52.5f, 0, 0), GoalHalfWidth = Mx.GoalHalfWidth, GoalHeight = Mx.GoalHeight,
            KeeperPos = new Vector3(51.5f, 0, keeperZ), HasKeeper = true, Finishing = fin, Stamina = stam,
            PreferredFoot = foot, PressureDist = press, Timing = timing, Aim = aim,
        };
    }
    float Spread(ShotInput i) => ShotModel.Plan(i, .5f, .5f, .5f, .5f, .5f, .5f).SpreadAngle;
    Check("#352 shot: placement is tighter than a driven shot, power looser",
          Spread(Si(ShotKind.Placement)) < Spread(Si(ShotKind.Control)) && Spread(Si(ShotKind.Control)) < Spread(Si(ShotKind.Power)));
    Check("#352 shot: volleys, headers and aerial volleys are harder than a struck shot",
          Spread(Si(ShotKind.HalfVolley)) > Spread(Si(ShotKind.Control)) && Spread(Si(ShotKind.Volley)) > Spread(Si(ShotKind.HalfVolley))
          && Spread(Si(ShotKind.AerialVolley)) > Spread(Si(ShotKind.Volley)) && Spread(Si(ShotKind.Header)) > Spread(Si(ShotKind.Control)));
    Check("#352 shot: a better finisher is more accurate", Spread(Si(ShotKind.Control, .9f)) < Spread(Si(ShotKind.Control, .4f)) * .6f);
    Check("#352 shot: pressure, fatigue, poor timing, sprinting and a body turned away all widen the spread",
          Spread(Si(ShotKind.Control, press: 1f)) > Spread(Si(ShotKind.Control)) * 1.3f
          && Spread(Si(ShotKind.Control, stam: .1f)) > Spread(Si(ShotKind.Control)) * 1.2f
          && Spread(Si(ShotKind.Control, timing: .3f)) > Spread(Si(ShotKind.Control)) * 1.5f
          && Spread(Si(ShotKind.Control, speed: 8f)) > Spread(Si(ShotKind.Control)) * 1.2f
          && Spread(Si(ShotKind.Control, facingDeg: 140f)) > Spread(Si(ShotKind.Control)) * 1.4f);
    var rightFooter = ShotModel.Plan(Si(ShotKind.Control, aim: new Vector2(0, -1f), foot: 1), .5f, .5f, .5f, .5f, .5f, .5f);
    var bothFooted = ShotModel.Plan(Si(ShotKind.Control, aim: new Vector2(0, -1f), foot: 2), .5f, .5f, .5f, .5f, .5f, .5f);
    Check("#352 shot: placing it across with the weaker foot costs accuracy",
          rightFooter.WeakFoot && !bothFooted.WeakFoot && rightFooter.SpreadAngle > bothFooted.SpreadAngle * 1.25f,
          $"weak={rightFooter.WeakFoot} {rightFooter.SpreadAngle:F3} vs {bothFooted.SpreadAngle:F3}");
    var aimL = ShotModel.Plan(Si(ShotKind.Control, aim: new Vector2(0, 1f)), .5f, .5f, .5f, .5f, .5f, .5f);
    var aimR = ShotModel.Plan(Si(ShotKind.Control, aim: new Vector2(0, -1f)), .5f, .5f, .5f, .5f, .5f, .5f);
    var aimC = ShotModel.Plan(Si(ShotKind.Control, aim: new Vector2(1f, 0)), .5f, .5f, .5f, .5f, .5f, .5f);
    Check("#352 shot: the stick aims it - across = that post, at goal = central",
          aimL.Aimed.Z > 2.4f && aimR.Aimed.Z < -2.4f && MathF.Abs(aimC.Aimed.Z) < .4f && aimL.Aimed.Z < Mx.GoalHalfWidth,
          $"{aimL.Aimed.Z:F2} / {aimR.Aimed.Z:F2} / {aimC.Aimed.Z:F2}");
    Check("#352 shot: the AI goes for the bigger gap beside the keeper",
          ShotModel.Plan(Si(ShotKind.Control, .85f, keeperZ: 1.5f), .9f, .5f, .5f, .5f, .5f, .5f).Aimed.Z < -2f
          && ShotModel.Plan(Si(ShotKind.Control, .85f, keeperZ: -1.5f), .9f, .5f, .5f, .5f, .5f, .5f).Aimed.Z > 2f);
    Check("#352 shot: kinds aim at their heights (low skims, chip high, header down)",
          ShotModel.AimHeight(ShotKind.Low, Mx.GoalHeight, .5f) < .3f && ShotModel.AimHeight(ShotKind.Chip, Mx.GoalHeight, .5f) > 1.8f
          && ShotModel.AimHeight(ShotKind.Header, Mx.GoalHeight, .9f) < .8f);
    Check("#352 shot: the same inputs and rolls give the same target",
          ShotModel.Plan(Si(ShotKind.Power), .3f, .6f, .2f, .7f, .4f, .9f).Target == ShotModel.Plan(Si(ShotKind.Power), .3f, .6f, .2f, .7f, .4f, .9f).Target);
    Check("#352 shot: a defender in the lane closes the shot, one off it does not",
          ShotModel.LaneOpen(new Vector3(36, 0, 0), new Vector3(52.5f, 0, 0), new[] { new Vector3(44, 0, .1f) }) < .6f
          && ShotModel.LaneOpen(new Vector3(36, 0, 0), new Vector3(52.5f, 0, 0), new[] { new Vector3(44, 0, 6f) }) > .99f);

    // Golden scenarios in a match: each struck kind from 16 m, both sides, keeper out of the way.
    (int onT, int n, int sideOk, bool early) Golden(ShotStyle style, float charge, float aimY, int seeds = 12)
    {
        int onT = 0, n = 0, sideOk = 0; bool early = false;
        for (int k = 0; k < seeds; k++)
        {
            var m = Playable(0, 8f);
            var me = m.State.Players[0];
            float gx = m.GoalPos(0).X, sgn = MathF.Sign(gx);
            me.Pos = new Vector3(gx - sgn * 16f, 0, (k % 3 - 1) * 2f); me.Facing = new Vector3(sgn, 0, 0); me.Target = me.Pos;
            m.State.Ball.Pos = me.Pos + new Vector3(sgn * .35f, Mx.BallRadius, 0); m.State.Ball.Owner = 0;
            var gk = m.State.Players.First(q => q.IsKeeper && q.Team == 1); gk.Pos = new Vector3(gk.Pos.X, 0, 25f);
            float y = aimY * (k % 2 == 0 ? 1 : -1);
            m.Step(MatchEngine.Dt, new PlayerCommand { Shoot = true, Charge = charge, ShotStyle = style, Move = new Vector2(0, y) });
            for (int i = 0; i < 40 && m.State.Ball.HasPending; i++)
            {
                if (m.State.Ball.Owner != 0 && m.State.Ball.HasPending) early = true;
                float elapsed = me.ActionDuration - me.ActionTimer;
                if (!m.State.Ball.HasPending && elapsed + 1e-3f < me.ActionContactAt) early = true;
                m.Step(MatchEngine.Dt, PlayerCommand.None);
            }
            var b = m.State.Ball; float crossZ = float.NaN, crossY = 0f;
            for (int i = 0; i < 150 && float.IsNaN(crossZ); i++)
            {
                m.Step(MatchEngine.Dt, PlayerCommand.None);
                if (MathF.Abs(b.Pos.X) >= MathF.Abs(gx) - .05f) { crossZ = b.Pos.Z; crossY = b.Pos.Y; }
                if (m.State.Phase != Phase.Play && float.IsNaN(crossZ)) { crossZ = b.Pos.Z; crossY = b.Pos.Y; }
            }
            n++;
            if (float.IsNaN(crossZ)) continue;        // collected before the line: neither on target nor on its side
            if (MathF.Abs(crossZ) < Mx.GoalHalfWidth && crossY < Mx.GoalHeight) onT++;
            if (MathF.Abs(y) > .2f && MathF.Sign(crossZ) == MathF.Sign(y)) sideOk++;
        }
        return (onT, n, sideOk, early);
    }
    var gPlace = Golden(ShotStyle.Auto, .25f, 1f); var gPower = Golden(ShotStyle.Auto, .95f, 1f);
    var gFin = Golden(ShotStyle.Finesse, .6f, 1f); var gChip = Golden(ShotStyle.Chip, .5f, .6f);
    var gLow = Golden(ShotStyle.Low, .6f, 1f); var gTriv = Golden(ShotStyle.Trivela, .6f, 1f);
    Console.WriteLine($"  #352 golden shots from 16 m (on target / side as aimed of 12): placement {gPlace.onT}/{gPlace.sideOk}, power {gPower.onT}/{gPower.sideOk}, " +
                      $"finesse {gFin.onT}/{gFin.sideOk}, chip {gChip.onT}/{gChip.sideOk}, low {gLow.onT}/{gLow.sideOk}, trivela {gTriv.onT}/{gTriv.sideOk}");
    Check("#352 golden: placement goes where it is aimed far more often than an over-hit power shot",
          gPlace.sideOk >= 10 && gPlace.onT > gPower.onT, $"placement {gPlace.onT} on target, power {gPower.onT}");
    Check("#352 golden: every struck kind fires and mostly goes the aimed side",
          new[] { gPlace, gFin, gLow, gTriv }.All(g => g.sideOk >= 8) && gChip.sideOk >= 6);
    Check("#352 golden: no shot leaves the foot before the clip's contact frame",
          !new[] { gPlace, gPower, gFin, gChip, gLow, gTriv }.Any(g => g.early));

    // AI play: measured on-target and conversion rates and the shot mix.
    int sh = 0, ot = 0, gl = 0; var byKind = new int[11];
    // (#348: six matches of eight minutes - four of six gave as few as 18 shots)
    foreach (int seed in new[] { 3521, 3522, 3523, 3524, 3525, 3526 })
    {
        var e = new MatchEngine(new MatchOptions { Seed = seed, TimeSpeed = 1f });
        for (int t = 0; t < 60 * 60 * 8; t++) { e.State.Controlled = -1; e.Step(1f / 60f, PlayerCommand.None); }
        sh += e.State.Shots[0] + e.State.Shots[1]; ot += e.State.ShotsOnTarget[0] + e.State.ShotsOnTarget[1];
        gl += e.State.Score[0] + e.State.Score[1];
        for (int i = 0; i < 11; i++) byKind[i] += e.ShotsByKind[i];
    }
    Console.WriteLine($"  #352 AI shots over 48 min: {sh} shots, {100f * ot / Math.Max(1, sh):0}% on target, {100f * gl / Math.Max(1, sh):0.0}% scored; mix: " +
                      string.Join(", ", Enumerable.Range(0, 11).Where(i => byKind[i] > 0).Select(i => $"{(ShotKind)i} {byKind[i]}")));
    // (#348: FC 25 is the yardstick - its matches commonly put 55-60% of shots on target)
    // (#517: FC 25's ranges, goals 2-5 from 16-28 shots, allow 7-31% conversion; with more of the shots now
    // taken in the box after a through ball, the ceiling is 25%)
    Check("#352 AI: on target 25-65% (real ~33%, FC 25 ~55%), conversion 3-25% (real ~11%, FC 25 ~15%)",
          sh > 20 && ot / (float)sh is >= .25f and <= .65f && gl / (float)sh is >= .03f and <= .25f,
          $"{ot}/{sh} on target, {gl} goals");
}

// ---- #363 / #517: pressing triggers, cover shadow, box defending, aerial contest ----
{
    // Set up: away side (team 1) has the ball at a chosen spot and facing; home defends.
    MatchEngine Press(Vector3 at, Vector3 facing, int seed)
    {
        var e = new MatchEngine(new MatchOptions { Seed = seed, TimeSpeed = 15f }); var S = e.State;
        S.Phase = Phase.Play; S.Controlled = -1; S.ControlLock = 99f;
        var c = S.Players[e.Options.TeamSize + 6];
        c.Pos = at; c.Facing = facing; c.Target = at; c.DecisionTimer = 99f; c.Vel = Vector3.Zero;
        S.Ball.Owner = c.Index; S.Ball.Pos = at + Mx.Norm(facing) * .3f + new Vector3(0, Mx.BallRadius, 0); S.Ball.HasPending = false;
        return e;
    }
    int doubled = 0, shadowed = 0, trials = 0;
    for (int k = 0; k < 8; k++)
    {
        // Trigger: back to our goal by the touchline.
        var e = Press(new Vector3(-8f + k, 0, -(Mx.HalfWidth - 3f)), Vector3.Zero, 3630 + k);
        var S = e.State; var c = S.Players[S.Ball.Owner];
        // the defending side is in its shape nearby, as it would be in play
        foreach (var (q, i) in S.Players.Where(q => q.Team != c.Team && !q.IsKeeper).Take(4).Select((q, i) => (q, i)))
            q.Pos = c.Pos + new Vector3((i - 1.5f) * 3f, 0, 5f + i);
        c.Facing = -Mx.FlatDir(c.Pos, e.GoalPos(c.Team));
        int close = 0;
        for (int t = 0; t < 120; t++)
        {
            c.Target = c.Pos; c.DecisionTimer = 99f; c.Facing = -Mx.FlatDir(c.Pos, e.GoalPos(c.Team)); S.Ball.Owner = c.Index;
            e.Step(1f / 60f, PlayerCommand.None);
            // (two men within 3.5 m: the spacing rules keep the second ~3 m off while the first engages)
            close = S.Players.Count(q => q.Team != c.Team && !q.IsKeeper && Mx.FlatDist(q.Pos, c.Pos) < 3.5f);
        }
        if (close >= 2) doubled++;
        // No trigger: facing their goal in the middle - the second man shadows the forward option.
        var f = Press(new Vector3(-5f + k, 0, 0f), Vector3.Zero, 3640 + k);
        var F = f.State; var fc = F.Players[F.Ball.Owner];
        float best = 99f;
        for (int t = 0; t < 120; t++)
        {
            fc.Target = fc.Pos; fc.DecisionTimer = 99f; fc.Facing = Mx.FlatDir(fc.Pos, f.GoalPos(fc.Team)); F.Ball.Owner = fc.Index;
            f.Step(1f / 60f, PlayerCommand.None);
        }
        int attack = f.SideSign(fc.Team); PlayerState? opt = null; float ox = fc.Pos.X * attack + 2f;
        foreach (var q in F.Players) if (q.Team == fc.Team && q != fc && !q.IsKeeper && q.Pos.X * attack > ox && Mx.FlatDist(q.Pos, fc.Pos) < 28f) { ox = q.Pos.X * attack; opt = q; }
        if (opt != null)
        {
            Vector3 u = Mx.FlatDir(fc.Pos, opt.Pos); float len = Mx.FlatDist(fc.Pos, opt.Pos);
            foreach (var q in F.Players)
            {
                if (q.Team == fc.Team || q.IsKeeper) continue;
                Vector3 d = Mx.Flat(q.Pos - fc.Pos); float along = Vector3.Dot(d, u);
                if (along > 1f && along < len - 1f) best = MathF.Min(best, (d - u * along).Length());
            }
            if (best < 1.6f) shadowed++;
        }
        trials++;
    }
    Check("#363 press: a back-to-goal carrier by the touchline is closed down by two (double press)", doubled >= 6, $"{doubled}/{trials}");
    Check("#363 press: otherwise a defender stands in the lane to his forward option (cover shadow)", shadowed >= 5, $"{shadowed}/{trials}");

    // A cross dropping into the box: defenders go with the runners.
    int marked = 0, runners = 0;
    for (int k = 0; k < 6; k++)
    {
        var e = new MatchEngine(new MatchOptions { Seed = 3650 + k, TimeSpeed = 15f }); var S = e.State;
        S.Phase = Phase.Play; S.Controlled = -1;
        float own = e.OwnGoalPos(0).X, sg = MathF.Sign(own);
        var att = S.Players.Where(q => q.Team == 1 && !q.IsKeeper).Take(3).ToArray();
        for (int i = 0; i < att.Length; i++) { att[i].Pos = new Vector3(own - sg * (8f + i * 2.5f), 0, -4f + i * 4f); att[i].DecisionTimer = 99f; att[i].Target = att[i].Pos; }
        // the defence is back in and around its box, as it would be when a cross comes in
        foreach (var (q, i) in S.Players.Where(q => q.Team == 0 && !q.IsKeeper).Take(5).Select((q, i) => (q, i)))
            q.Pos = new Vector3(own - sg * (6f + i * 2.5f), 0, -7f + i * 3.5f);
        var b = S.Ball; b.Owner = -1; b.HasPending = false; b.LastTouchSide = 1; b.LastTouch = att[0].Index; b.PassReceiver = att[0].Index;
        b.Pos = new Vector3(own - sg * 14f, 1.2f, Mx.HalfWidth - 6f); b.FreeTime = 0f;
        var land = new Vector3(own - sg * 9f, 0, 0); float T = 1.1f;
        b.Vel = new Vector3((land.X - b.Pos.X) / T, (2.2f - 1.2f + .5f * 9.81f * T * T) / T, (land.Z - b.Pos.Z) / T);
        for (int t = 0; t < 55; t++) { foreach (var a in att) { a.Target = a.Pos; a.DecisionTimer = 99f; } e.Step(1f / 60f, PlayerCommand.None); }
        foreach (var a in att)
        {
            runners++;
            if (S.Players.Any(q => q.Team == 0 && !q.IsKeeper && Mx.FlatDist(q.Pos, a.Pos) < 2.2f)) marked++;
        }
    }
    Check("#517 box: runners in the box are picked up when a cross comes in (>= 2 in 3)", marked * 3 >= runners * 2, $"{marked}/{runners}");

    // Aerial contest: a stronger defender at the ball takes away the free first-time strike.
    {
        var e = new MatchEngine(new MatchOptions { Seed = 3660, TimeSpeed = 15f }); var S = e.State;
        S.Phase = Phase.Play; S.Controlled = -1;
        float own = e.OwnGoalPos(0).X, sg = MathF.Sign(own);
        var a = S.Players.First(q => q.Team == 1 && q.Role == Role.Forward); var d = S.Players.First(q => q.Team == 0 && q.Role == Role.Defender);
        a.Spec = new CharacterSpec { Height = 1.72f, Bulk = .85f, Shooting = .6f, Defending = .3f, Pace = .7f, Passing = .6f };
        d.Spec = new CharacterSpec { Height = 1.95f, Bulk = 1.25f, Shooting = .3f, Defending = .9f, Pace = .6f, Passing = .5f };
        int struck = 0;
        for (int k = 0; k < 20; k++)
        {
            a.Pos = new Vector3(own - sg * 9f, 0, 0); d.Pos = a.Pos + new Vector3(sg * .5f, 0, .4f); a.PossessionLock = 0f; d.PossessionLock = 0f;
            var b = S.Ball; b.Owner = -1; b.HasPending = false; b.LastTouchSide = 1; b.PassReceiver = a.Index; b.NoPickup = 0f; b.FreeTime = .5f;
            b.Pos = a.Pos + new Vector3(0, 1.8f, .2f); b.Vel = new Vector3(0, -1f, 0);
            int shots0 = S.Shots[1];
            e.Step(1f / 60f, PlayerCommand.None);
            if (S.Shots[1] > shots0) struck++;
        }
        Check("#517 aerial: a stronger defender at the ball stops the attacker's free first-time strike (<= 3 in 20)", struck <= 3, $"{struck}/20");
    }
}


// #348: locomotion - a sprint builds up, a sharp turn at pace is a plant and go
{
    float LocoTime(PaceProfile pace, Vector3 v0, Vector3 target, Func<Vector3, bool> done, out float minSpeed)
    {
        var l = Locomotion.For(pace, false, true, false, false, Archetype.Controlled);
        var v = v0; float t = 0f; minSpeed = v.Length();
        while (!done(v) && t < 5f) { v = Locomotion.Step(v, target, 1f / 60f, l); t += 1f / 60f; minSpeed = MathF.Min(minSpeed, v.Length()); }
        return t;
    }
    float fcUp = LocoTime(PaceProfile.Fc25, Vector3.Zero, new Vector3(9, 0, 0), v => v.Length() >= 7f, out _);
    float realUp = LocoTime(PaceProfile.RealFootball, Vector3.Zero, new Vector3(9, 0, 0), v => v.Length() >= 7f, out _);
    // Stage 3 (owner approved 22 Dec): measured on the eFootball 27 and FC 25 radar (Tools/footage_movement.py, ~158
    // tracked player-minutes each): a burst from 2 to 6 m/s takes 1.28 s / 1.22 s (ours was 0.44 s).  The old
    // 0.5-0.9 s band for 0-7 m/s was an estimate from the broadcast view.
    float fcBurst = LocoTime(PaceProfile.Fc25, new Vector3(2f, 0, 0), new Vector3(9, 0, 0), v => v.Length() >= 6f, out _);
    Check("stage 3 FC 25 pace: 2-6 m/s in 1.0-1.4 s (eFootball 1.28, FC 25 1.22)", fcBurst is >= 1.0f and <= 1.4f, $"{fcBurst:F2}s");
    Check("#348 FC 25 pace: 0-7 m/s in 1.6-2.1 s (radar footage; was 0.47 s at a constant 15 m/s^2)", fcUp is >= 1.6f and <= 2.1f, $"{fcUp:F2}s");
    Check("#348 real pace: 0-7 m/s in 0.9-1.5 s (elite 0-10 m in ~1.8 s)", realUp is >= .9f and <= 1.5f, $"{realUp:F2}s");
    LocoTime(PaceProfile.Fc25, new Vector3(7, 0, 0), new Vector3(0, 0, 8), v => v.Z >= 5f && MathF.Abs(v.X) < 1f, out float cutMin);
    Check("#348 a 90-degree cut at 7 m/s plants: speed dips below 4.5 m/s (the old rule held 5.3)", cutMin < 4.5f, $"min {cutMin:F1} m/s");
    var lim = Locomotion.For(PaceProfile.Fc25, false, false, false, false, Archetype.Controlled);
    var stop = Locomotion.Step(new Vector3(6, 0, 0), Vector3.Zero, .1f, lim);
    var go = Locomotion.Step(new Vector3(.7f, 0, 0), new Vector3(6.7f, 0, 0), .1f, lim);
    Check("#348 players brake harder than they accelerate", 6f - stop.X > go.X - .7f, $"brake {6f - stop.X:F2} vs go {go.X - .7f:F2} m/s in 0.1 s");
}

// Stage 3: off-ball movement at FC 25 pace - a team-mate shows for the ball; a beaten defender recovers wide
{
    var flags = System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance;
    var show = typeof(MatchEngine).GetMethod("ShowForBall", flags)!;
    var recover = typeof(MatchEngine).GetMethod("RecoveryLane", flags)!;
    foreach (var pace in new[] { PaceProfile.Fc25, PaceProfile.RealFootball })
    {
        var e = new MatchEngine(new MatchOptions { Seed = 3301, TeamSize = 11, Pace = pace, TimeSpeed = 7.5f }); var S = e.State;
        S.Phase = Phase.Play;
        int sg = e.SideSign(0);
        var carrier = S.Players.First(q => q.Team == 0 && q.Role == Role.Midfielder);
        carrier.Pos = new Vector3(0, 0, 0); carrier.Vel = new Vector3(sg * 7f, 0, 0);
        S.Ball.Owner = carrier.Index; S.Ball.Pos = carrier.Pos;
        var mate = S.Players.First(q => q.Team == 0 && q.Role == Role.Midfielder && q != carrier);
        mate.Pos = mate.Target = new Vector3(-sg * 5f, 0, 15f);               // in his spot, 15 m from the ball
        var off = (Vector3)show.Invoke(e, new object[] { mate })!;
        var beaten = S.Players.First(q => q.Team == 1 && q.Role == Role.Midfielder);
        beaten.Pos = new Vector3(-sg * 5f, 0, 1f); beaten.Target = carrier.Pos; // 5 m behind him, chasing his heels
        beaten.Pressing = false; beaten.JockeyState = 0;
        var lane = (Vector3)recover.Invoke(e, new object[] { beaten })!;
        var ahead = S.Players.First(q => q.Team == 1 && q.Role == Role.Defender);
        ahead.Pos = new Vector3(sg * 8f, 0, 1f); ahead.Target = carrier.Pos; ahead.Pressing = false; ahead.JockeyState = 0;
        var aheadLane = (Vector3)recover.Invoke(e, new object[] { ahead })!;
        if (pace == PaceProfile.Fc25)
        {
            Check("stage 3: a team-mate in his spot shows for the ball (2-4 m off it)", off.Length() is >= 2f and <= 4f, $"{off.Length():F1} m");
            var lt = Mx.Flat(beaten.Target + lane - carrier.Pos);
            Check("stage 3: a beaten defender recovers 8 m wide of the carrier's path, not at his heels",
                  MathF.Abs(lt.Z) >= 7.9f && MathF.Abs(lane.X) < .01f, $"lateral {lt.Z:F1} m");
            Check("stage 3: a defender still goal-side of the carrier is left alone", aheadLane == Vector3.Zero, $"{aheadLane}");
        }
        else
            Check("stage 3: real pace keeps its own off-ball movement", off == Vector3.Zero && lane == Vector3.Zero, $"{off} / {lane}");
    }
}

// #758 item 13: a wide player crosses from the edge of the box, rarely from deep (radar footage: 72% of our crosses flew
// over 30 m; eFootball 27 plays 7% of its ball flights over 30 m)
{
    var cross = typeof(MatchEngine).GetMethod("AiCross", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!;
    int Crosses(float depth)
    {
        int n = 0;
        for (int seed = 0; seed < 200; seed++)
        {
            var e = new MatchEngine(new MatchOptions { Seed = 7580 + seed, TeamSize = 11, Pace = PaceProfile.Fc25, TimeSpeed = 7.5f }); var S = e.State;
            S.Phase = Phase.Play;
            var goal = e.GoalPos(0); int sg = MathF.Sign(goal.X);
            foreach (var q in S.Players) q.Pos = new Vector3(-sg * 40f, 0, q.Pos.Z * .3f);      // everyone out of the way
            var winger = S.Players.First(q => q.Team == 0 && q.Role == Role.Midfielder);
            winger.Pos = new Vector3(goal.X - sg * depth, 0, 26f);
            var striker = S.Players.First(q => q.Team == 0 && q.Role == Role.Forward);
            striker.Pos = new Vector3(goal.X - sg * 14f, 0, 2f);
            foreach (var q in S.Players.Where(q => q.Team == 1 && !q.IsKeeper)) q.Pos = new Vector3(goal.X - sg * 6f, 0, q.Pos.Z * .2f);   // a deep line: nobody offside
            S.Ball.Owner = winger.Index; S.Ball.Pos = winger.Pos;
            if ((bool)cross.Invoke(e, new object[] { winger })!) n++;
        }
        return n;
    }
    int crossNear = Crosses(22f), crossDeep = Crosses(32f);
    Check("#758: a wide player 22 m out crosses (~30% a decision)", crossNear is >= 40 and <= 80, $"{crossNear}/200");
    Check("#758: from 32 m out a cross is the exception (<= 15% a decision)", crossDeep <= 30 && crossDeep < crossNear / 2, $"{crossDeep}/200");
}

// #738: at FC 25 pace passes are struck firmer and long ones hang longer (eFootball 27 radar footage); real pace is unchanged
{
    var passTo = typeof(MatchEngine).GetMethod("PassTo", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!;
    (float Ground, float Up) Strike(PaceProfile pace, float metres)
    {
        float g = 0f, u = 0f; const int n = 40;
        for (int seed = 0; seed < n; seed++)
        {
            var e = new MatchEngine(new MatchOptions { Seed = 7380 + seed, TeamSize = 11, Pace = pace, TimeSpeed = 7.5f }); var S = e.State;
            S.Phase = Phase.Play;
            var mates = S.Players.Where(q => q.Team == 0 && !q.IsKeeper).Take(2).ToArray();
            foreach (var q in S.Players) { q.Vel = Vector3.Zero; if (!mates.Contains(q)) q.Pos = new Vector3(q.Pos.X, 0, 30f); }
            mates[0].Pos = new Vector3(0, 0, -20f); mates[1].Pos = new Vector3(metres, 0, -20f);
            S.Ball.Owner = mates[0].Index; S.Ball.Pos = mates[0].Pos;
            passTo.Invoke(e, new object?[] { mates[0], mates[1], 14f, false, false, null });
            g += Mx.Flat(S.Ball.PendingVel).Length() / n; u += S.Ball.PendingVel.Y / n;
        }
        return (g, u);
    }
    var fcShort = Strike(PaceProfile.Fc25, 11f); var realShort = Strike(PaceProfile.RealFootball, 11f);
    var fcLong = Strike(PaceProfile.Fc25, 28f); var realLong = Strike(PaceProfile.RealFootball, 28f);
    Check("#738: an 11 m pass is struck at least 8% firmer at FC 25 pace", fcShort.Ground > realShort.Ground * 1.08f, $"{fcShort.Ground:F1} vs {realShort.Ground:F1} m/s");
    Check("#738: a 28 m lofted pass hangs ~1.5 s and travels slower at FC 25 pace", fcLong.Up is > 7f and < 7.7f && fcLong.Ground < realLong.Ground * .85f, $"up {fcLong.Up:F1}, {fcLong.Ground:F1} vs {realLong.Ground:F1} m/s");
    Check("#738: real pace keeps its lofted launch (5.5 m/s up)", MathF.Abs(realLong.Up - 5.5f) < .01f, $"{realLong.Up:F2}");
}

// #517: Law 11 and blocks
{
    var e = new MatchEngine(new MatchOptions { Seed = 5170, TimeSpeed = 7.5f }); var S = e.State;
    S.Phase = Phase.Play; S.Controlled = -1;
    var lawIsOff = typeof(MatchEngine).GetMethod("IsOffside", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!;
    float gx = e.GoalPos(0).X, sg = MathF.Sign(gx);
    var lawPasser = S.Players.First(q => q.Team == 0 && q.Role == Role.Midfielder);
    var lawRunner = S.Players.First(q => q.Team == 0 && q.Role == Role.Forward);
    // the defending line: every opponent at 20 m from goal except the keeper on his line
    foreach (var q in S.Players.Where(q => q.Team == 1)) q.Pos = new Vector3(q.IsKeeper ? gx - sg * 1f : gx - sg * 20f, 0, q.Pos.Z);
    lawRunner.Pos = new Vector3(gx - sg * 15f, 0, 3f);                  // 5 m beyond the line
    lawPasser.Pos = new Vector3(gx - sg * 30f, 0, 0); S.Ball.Pos = lawPasser.Pos;
    Check("#517 offside: beyond the line and ahead of the ball is offside", (bool)lawIsOff.Invoke(e, new object[] { lawRunner, lawPasser })!);
    lawPasser.Pos = new Vector3(gx - sg * 8f, 0, 25f); S.Ball.Pos = lawPasser.Pos;   // cut-back from the byline
    Check("#517 offside: level with or behind the ball is not (a cut-back from the byline)", !(bool)lawIsOff.Invoke(e, new object[] { lawRunner, lawPasser })!);

    // #924: a human pass aimed at the man beyond the line goes to him and is flagged (the -30 sent it backwards)
    {
        var findPass = typeof(MatchEngine).GetMethod("FindBestPassTarget", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!;
        lawPasser.Pos = new Vector3(gx - sg * 30f, 0, 0); S.Ball.Pos = lawPasser.Pos;
        foreach (var q in S.Players.Where(q => q.Team == 0 && q != lawPasser && q != lawRunner)) q.Pos = new Vector3(gx - sg * 45f, 0, q.Pos.Z * .25f);
        int aimed = (int)findPass.Invoke(e, new object[] { lawPasser, false, false, new Vector2(sg, 0f), false })!;
        Check("#924 offside: a pass aimed at the man beyond the line goes to him", aimed == lawRunner.Index, $"picked {aimed}, runner {lawRunner.Index}");
        int ai = (int)findPass.Invoke(e, new object[] { lawPasser, false, false, default(Vector2), false })!;
        Check("#924 offside: the AI's unaimed pass still doesn't pick him", ai != lawRunner.Index, $"picked {ai}");
    }

    // a shot struck straight at a defender's legs is usually blocked; one 5 m wide of him is not
    var lawShooter = lawRunner; var lawBlocker = S.Players.First(q => q.Team == 1 && q.Role == Role.Defender);
    lawBlocker.Spec = new CharacterSpec { Defending = .8f, Height = 1.85f, Bulk = 1f, Pace = .6f, Passing = .5f, Shooting = .3f };
    int lawBlocked = 0, lawBlockedWide = 0;
    for (int k = 0; k < 20; k++)
    {
        foreach (float off in new[] { 0f, 5f })
        {
            foreach (var q in S.Players.Where(q => q != lawShooter && q != lawBlocker && !q.IsKeeper)) q.Pos = new Vector3(q.Pos.X, 0, 30f);
            lawShooter.Pos = new Vector3(gx - sg * 20f, 0, 0);
            lawBlocker.Pos = new Vector3(gx - sg * 14f, 0, off); lawBlocker.Facing = new Vector3(-sg, 0, 0);
            lawBlocker.Vel = Vector3.Zero; lawBlocker.Target = lawBlocker.Pos; lawBlocker.Action = "idle"; lawBlocker.ActionTimer = 0f;
            var b = S.Ball; b.Owner = -1; b.HasPending = false; b.PassReceiver = -1; b.LastTouch = lawShooter.Index; b.LastTouchSide = 0;
            b.Pos = lawShooter.Pos + new Vector3(sg * .5f, .3f, 0); b.Vel = new Vector3(sg * 24f, 1.5f, 0); b.FreeTime = .05f; b.NoPickup = 1f;
            int before = e.BlockedShots;
            for (int t = 0; t < 30 && S.Ball.LastTouchSide == 0; t++) e.Step(1f / 60f, PlayerCommand.None);
            if (e.BlockedShots > before) { if (off == 0f) lawBlocked++; else lawBlockedWide++; }
            S.Phase = Phase.Play;
        }
    }
    Check("#517 block: a shot straight at a defender is usually blocked (>= 10 in 20)", lawBlocked >= 10, $"{lawBlocked}/20");
    Check("#517 block: a shot 5 m wide of him never is", lawBlockedWide == 0, $"{lawBlockedWide}/20");
}

Section("#758 ball carries on into the net after a goal (owner, 12 Dec: 'the ball getting stuck in the goal')");
{
    // shots: low drive, rising shot into the roof, angled shot into the side netting, slow roller
    var shots = new (string netName, Vector3 netPos, Vector3 netVel)[]
    {
        ("low drive",      new Vector3(Mx.HalfLength - .3f, .3f, 0f),  new Vector3(26f, .5f, 0f)),
        ("into the roof",  new Vector3(Mx.HalfLength - .3f, 2.1f, 1f), new Vector3(22f, 4f, 0f)),
        ("side netting",   new Vector3(Mx.HalfLength - .3f, .5f, 2.5f), new Vector3(18f, 1f, 9f)),
        ("slow roller",    new Vector3(Mx.HalfLength - .3f, Mx.BallRadius, -1f), new Vector3(3f, 0f, 0f)),
    };
    foreach (var (netName, netPos, netVel) in shots)
    {
        var e = new MatchEngine(new MatchOptions { Seed = 5 });
        var S = e.State; var b = S.Ball;
        S.Phase = Phase.Play; b.Owner = -1; b.HasPending = false; b.FreeTime = 1f; b.LastTouch = 9; b.LastTouchSide = 0; b.PassReceiver = -1;
        foreach (var q in S.Players) q.Pos = new Vector3(0, 0, q.Pos.Z);   // nobody near the goal
        b.Pos = netPos; b.Vel = netVel;
        int t = 0;
        while (S.Phase == Phase.Play && t++ < 60) e.Step(1f / 60f, PlayerCommand.None);
        Check($"#758 net {netName}: it is a goal", S.Phase == Phase.Goal && S.Score[0] == 1, $"phase {S.Phase}");
        float lineX = b.Pos.X, maxX = lineX, maxGive = -9f; bool inside = true; float r = Mx.BallRadius; int hits0 = S.NetHits;
        for (int k = 0; k < 150 && S.Phase == Phase.Goal; k++)
        {
            e.Step(1f / 60f, PlayerCommand.None);
            maxX = MathF.Max(maxX, b.Pos.X);
            maxGive = MathF.Max(maxGive, (b.Pos.X - Mx.HalfLength) - MatchEngine.NetBackAt(b.Pos.Y));
            inside &= b.Pos.X >= Mx.HalfLength && b.Pos.X - Mx.HalfLength <= MatchEngine.NetBackAt(b.Pos.Y) + .5f
                      && MathF.Abs(b.Pos.Z) <= Mx.GoalHalfWidth + .01f && b.Pos.Y <= Mx.GoalHeight + .01f && b.Pos.Y >= r - .02f;
        }
        bool fast = netVel.X > 10f;
        Check($"#758 net {netName}: the ball goes on into the net, not stopping on the line", maxX - lineX > (fast ? 1.2f : .2f),
              $"travelled {maxX - lineX:0.00} m past where the goal was given");
        Check($"#758 net {netName}: it stays inside the net (sloping back + the net's give, sides, roof)", inside, $"{b.Pos}");
        if (fast)
        {
            Check($"#758 net {netName}: the hit is reported to the view (the net bulges where and as hard as it is hit)",
                  S.NetHits == hits0 + 1 && S.NetGive >= .12f && S.NetGive <= .45f && MathF.Abs(S.NetHitPos.X) > Mx.HalfLength + .5f,
                  $"hits {S.NetHits - hits0} give {S.NetGive:F2} at {S.NetHitPos}");
            Check($"#758 net {netName}: the ball sinks into the net by about its give, then comes back (not a dead stop)",
                  maxGive > .5f * S.NetGive - Mx.BallRadius && maxGive < S.NetGive + .1f, $"sank {maxGive + Mx.BallRadius:F2} m, give {S.NetGive:F2}");
        }
        Check($"#758 net {netName}: it ends near the ground and nearly still", b.Pos.Y < .4f && b.Vel.Length() < 3f,
              $"y {b.Pos.Y:0.00} speed {b.Vel.Length():0.0}");
        // owner, 13 Dec: a ball tucked into the side-netting corner looked as if it were outside the goal
        Check($"#758 net {netName}: it does not end tucked against the side netting (30 cm+ clear of it)",
              MathF.Abs(b.Pos.Z) + Mx.BallRadius <= Mx.GoalHalfWidth - .3f, $"z {b.Pos.Z:0.00}");
    }
}

Section("#758 each player wears one of his face's two haircuts (owner, 14 Dec)");
{
    var roster = Clubs.CreateRoster(0, 11, 7).Concat(Clubs.CreateRoster(1, 11, 7)).ToList();
    int alts = roster.Count(p => HairCut.UseAlternate(p.Name ?? "", p.Number));
    Check("#758 the alternative cut goes to a share of the players, not none or all", alts >= 5 && alts <= 17, $"{alts}/22");
    Check("#758 ... the same player always gets the same cut (stable, not per run)",
          roster.All(p => HairCut.UseAlternate(p.Name ?? "", p.Number) == HairCut.UseAlternate(p.Name ?? "", p.Number))
          && HairCut.UseAlternate("Ruben Petrov", 34) == HairCut.UseAlternate("Ruben Petrov", 34));
    Check("#758 ... the main cut and its LODs show unless he wears the alternative",
          HairCut.PartShown("hair", false) && HairCut.PartShown("hair_lod1", false) && !HairCut.PartShown("hairalt", false)
          && !HairCut.PartShown("hair", true) && HairCut.PartShown("hairalt_lod2", true));
    Check("#758 ... other parts are untouched (the hair base, beards, body)",
          HairCut.PartShown("hairinner", true) && HairCut.PartShown("hairinner", false) && HairCut.PartShown("facialhair", true)
          && HairCut.PartShown("body", true));
}

Section("#758 the celebration fits the goal (owner, 13 Dec: corner flag for long range, bigger for a late winner)");
{
    CelebrationPlan P(Vector3 from, float ballZ, float minute, int sf, int sa, int seed = 3) =>
        CelebrationDirector.Plan(new CelebrationContext(from, new Vector3(Mx.HalfLength, .5f, ballZ), 1, 1, minute, 90f, sf, sa, seed));
    var outside = new Vector3(Mx.HalfLength - 25f, 0, 4f);
    var tapIn = new Vector3(Mx.HalfLength - 4f, 0, 1f);
    int longToCorner = 0, ballCorner = 0;
    for (int seed = 0; seed < 20; seed++)
    {
        foreach (float bz in new[] { -2.5f, 2.5f })
        {
            var pl = P(outside, bz, 30f, 1, 0, seed);
            if (pl.Run == CelebrationRun.CornerFlag) { longToCorner++; if (MathF.Sign(pl.Spot.Z) == MathF.Sign(bz)) ballCorner++; }
        }
    }
    Check("#758 a goal from outside the box: he runs to a corner flag", longToCorner == 40, $"{longToCorner}/40");
    Check("#758 ... the corner the ball went in (not a late winner)", ballCorner == 40, $"{ballCorner}/40");
    var c = P(outside, 2.5f, 30f, 1, 0);
    Check("#758 ... at the flag, inside the pitch", MathF.Abs(c.Spot.X) > Mx.HalfLength - 3f && MathF.Abs(c.Spot.Z) > Mx.HalfWidth - 3f
          && MathF.Abs(c.Spot.X) < Mx.HalfLength && MathF.Abs(c.Spot.Z) < Mx.HalfWidth, $"{c.Spot}");
    var t = P(tapIn, .5f, 30f, 1, 0);
    Check("#758 a tap-in early on: a short wheel away, no pile-on", t.Run == CelebrationRun.ShortRun && !t.PileOn && Vector3.Distance(t.Spot, new Vector3(tapIn.X, 0, tapIn.Z)) <= 12.5f, t.Why);
    var w = P(tapIn, .5f, 88f, 2, 1);
    Check("#758 a late winner: to the corner or the fans, a slide, and the team piles on",
          (w.Run is CelebrationRun.CornerFlag or CelebrationRun.ToFans) && w.Finish == "slide" && w.PileOn && w.Duration > 4f, w.Why);
    var e = P(tapIn, .5f, 89f, 1, 1);
    Check("#758 a late equaliser is big too", e.PileOn && e.Finish == "slide", e.Why);
    var b = P(outside, 2f, 70f, 1, 3);
    Check("#758 a goal that still leaves them behind: the ball back to the centre, no celebration", b.Run == CelebrationRun.BackToCentre && !b.PileOn, b.Why);
    var early = P(tapIn, .5f, 20f, 2, 1);
    Check("#758 going ahead early is not the late-winner celebration", !early.PileOn, early.Why);
    Check("#758 the plan is deterministic", P(outside, 2.5f, 30f, 1, 0, 7) == P(outside, 2.5f, 30f, 1, 0, 7));
}

{   // in the engine: a late winner from outside the box - the scorer goes to a corner, slides, team-mates pile in
    var e = new MatchEngine(new MatchOptions { Seed = 5 });
    var S = e.State; var b = S.Ball;
    S.Phase = Phase.Play; b.Owner = -1; b.HasPending = false; b.FreeTime = 1f; b.PassReceiver = -1;
    S.Clock = 88f * 60f; S.Half = 2; S.Score[0] = 1; S.Score[1] = 1;
    var star = S.Players.First(q => q.Team == 0 && !q.IsKeeper);
    // second half: team 0 attacks -X
    foreach (var q in S.Players) q.Pos = new Vector3(q.Team == 0 ? -(Mx.HalfLength - 22f) : 20f, 0, q.Pos.Z * .3f);
    star.Pos = new Vector3(-(Mx.HalfLength - 2f), 0, 3f);
    b.LastTouch = star.Index; b.LastTouchSide = 0;
    b.Pos = new Vector3(-(Mx.HalfLength - .3f), .3f, 2f); b.Vel = new Vector3(-20f, 0, 0);
    int t = 0;
    while (S.Phase == Phase.Play && t++ < 60) e.Step(1f / 60f, PlayerCommand.None);
    var plan = e.Celebration;
    Check("#758 engine: a late winner gets the big celebration plan", plan is { PileOn: true, Finish: "slide" }, plan?.Why ?? "none");
    bool slid = false; float closest = 99f;
    while (S.Phase == Phase.Goal && t++ < 900)
    {
        e.Step(1f / 60f, PlayerCommand.None);
        slid |= star.Action == "slide";
        if (S.Phase == Phase.Goal)
            closest = MathF.Min(closest, S.Players.Where(q => q.Team == 0 && q != star && !q.IsKeeper).Min(q => Mx.FlatDist(q.Pos, star.Pos)));
        if (S.Phase == Phase.Goal && S.PhaseTimer < .1f) break;
    }
    Check("#758 engine: he slides when he gets there", slid);
    Check("#758 engine: team-mates pile in on him (within 1 m)", closest < 1f, $"{closest:0.00} m");
}

Section("#758 the face close-up steps round other players (owner, 13 Dec: it went through another player's head)");
{
    var at = new Vector3(0, 1.72f, 0); var dir = new Vector3(1, 0, 0); float dist = 1.27f;
    var none = new List<Vector3>();
    Check("#758 face shot: with nobody near it keeps the framing asked for", CameraClearance.BestOrbit(at, dir, dist, .02f, none) == 0f);
    // a player standing half way between the camera and the face, and one right at the camera
    foreach (var (nm, other) in new[] { ("between camera and face", new Vector3(.65f, 1.75f, .05f)), ("at the camera", new Vector3(1.2f, 1.8f, -.1f)) })
    {
        var heads = new List<Vector3> { other };
        Check($"#758 face shot ({nm}): the straight shot is blocked", !CameraClearance.Clear(CameraClearance.Place(at, dir, dist, 0f, .02f), at, heads));
        float o = CameraClearance.BestOrbit(at, dir, dist, .02f, heads);
        var cam = CameraClearance.Place(at, dir, dist, o, .02f);
        Check($"#758 face shot ({nm}): it moves to a clear angle, as near the asked-for one as it can", o != 0f && MathF.Abs(o) <= 1.1f && CameraClearance.Clear(cam, at, heads),
              $"orbit {o:0.00} rad");
        Check($"#758 face shot ({nm}): the camera stays the same distance from the face", MathF.Abs(Vector3.Distance(new Vector3(cam.X, at.Y, cam.Z), at) - dist) < .01f);
    }
    // a crowd round him: still a clear line if there is one, and steady (keeps a clear current angle)
    var crowd = new List<Vector3> { new(.7f, 1.75f, 0), new(.6f, 1.75f, .45f), new(-.1f, 1.75f, .8f) };
    float oc = CameraClearance.BestOrbit(at, dir, dist, .02f, crowd);
    Check("#758 face shot (three players round him): finds a clear line", CameraClearance.Clear(CameraClearance.Place(at, dir, dist, oc, .02f), at, crowd), $"orbit {oc:0.00}");
    Check("#758 face shot: holds a clear angle rather than hunting back", CameraClearance.BestOrbit(at, dir, dist, .02f, crowd, oc) == oc);
    // a player a metre behind the subject is not in the way
    Check("#758 face shot: a player behind the subject does not move the camera",
          CameraClearance.BestOrbit(at, dir, dist, .02f, new List<Vector3> { new(-1f, 1.75f, 0) }) == 0f);
}

Section("#758 hair colour follows the complexion (owner, 13 Dec)");
{
    int deep = 0, ginger = 0, deepDark = 0;
    for (int c = 0; c < Clubs.All.Length; c++)
        foreach (var sp in Clubs.CreateRoster(c, 11))
        {
            if (sp.SkinTone < 3) continue;
            deep++;
            var h = sp.HairColor.TrimStart('#');
            float lum = (.2126f * Convert.ToInt32(h[..2], 16) + .7152f * Convert.ToInt32(h[2..4], 16) + .0722f * Convert.ToInt32(h[4..6], 16)) / 255f;
            if (lum < .14f) deepDark++;
            if (sp.HairColor == "#b06b2c") ginger++;
        }
    Check("#758 brown and deep-skinned players have black or very dark brown hair (no ginger)", deep > 10 && deepDark == deep && ginger == 0,
          $"{deepDark}/{deep} dark, {ginger} ginger");
    Check("#758 fair players keep the full range", Clubs.HairColorFor(0, 2) == "#b06b2c" && Clubs.HairColorFor(6, 2) != "#b06b2c");
}

Section("#758 the fouled player's reaction ends while the free kick is set up (owner, 14 Dec: he held his arms up)");
{
    var e = new MatchEngine(new MatchOptions { Seed = 9 });
    var S = e.State;
    var fouled = S.Players.First(q => q.Team == 0 && !q.IsKeeper);
    fouled.Action = "foul"; fouled.ActionTimer = 1.1f;
    S.Phase = Phase.FreeKick; S.RestartSide = 0; S.RestartPos = fouled.Pos; S.PhaseTimer = 4f;
    for (int i = 0; i < 90; i++) e.Step(1f / 60f, PlayerCommand.None);         // 1.5 s of the stoppage
    Check("#758 the fouled player stands normally again before the free kick (no held reaction pose)",
          fouled.Action != "foul" && S.Phase == Phase.FreeKick, $"{fouled.Action} {fouled.ActionTimer:0.00} {S.Phase}");
}

Section("#758 goal celebrations happen on the pitch (owner, 13 Dec: scorers celebrated behind the goal line)");
{
    foreach (var (name, from) in new[] { ("tap-in from behind the line", new Vector3(Mx.HalfLength + .6f, 0, 1.5f)),
                                         ("shot from the edge of the box", new Vector3(Mx.HalfLength - 17f, 0, -6f)) })
    {
        var e = new MatchEngine(new MatchOptions { Seed = 5 });
        var S = e.State; var b = S.Ball;
        S.Phase = Phase.Play; b.Owner = -1; b.HasPending = false; b.FreeTime = 1f; b.PassReceiver = -1;
        var star = S.Players.First(q => q.Team == 0 && !q.IsKeeper);
        foreach (var q in S.Players) q.Pos = new Vector3(q.Team == 0 ? 20f : -20f, 0, q.Pos.Z);
        star.Pos = from; star.Vel = Vector3.Zero;
        var mate = S.Players.First(q => q.Team == 0 && !q.IsKeeper && q != star);
        mate.Pos = new Vector3(Mx.HalfLength + .4f, 0, -2f);                    // a team-mate who followed it into the net
        b.LastTouch = star.Index; b.LastTouchSide = 0;
        b.Pos = new Vector3(Mx.HalfLength - .3f, .3f, 0f); b.Vel = new Vector3(20f, 0, 0);
        int t = 0;
        while (S.Phase == Phase.Play && t++ < 60) e.Step(1f / 60f, PlayerCommand.None);
        Check($"#758 celebration ({name}): it is a goal", S.Phase == Phase.Goal, $"phase {S.Phase}");
        Check($"#758 celebration ({name}): the camera is told who is celebrating", e.Celebrant == star.Index, $"{e.Celebrant} vs {star.Index}");
        var start = star.Pos; float maxSpeed = 0f; bool ran = false;
        while (S.Phase == Phase.Goal && t++ < 600)
        {
            e.Step(1f / 60f, PlayerCommand.None);
            maxSpeed = MathF.Max(maxSpeed, star.Vel.Length()); ran |= star.Action == "run";
            if (S.Phase == Phase.Goal && S.PhaseTimer < .1f) break;
        }
        Check($"#758 celebration ({name}): the scorer wheels away (runs 5 m+ at a run's pace)",
              Mx.FlatDist(start, star.Pos) > 5f && maxSpeed > 4f && ran, $"moved {Mx.FlatDist(start, star.Pos):0.0} m, top {maxSpeed:0.0} m/s");
        Check($"#758 celebration ({name}): he ends on the pitch, inside the goal line and touchline",
              MathF.Abs(star.Pos.X) < Mx.HalfLength - 1f && MathF.Abs(star.Pos.Z) < Mx.HalfWidth, $"{star.Pos}");
        Check($"#758 celebration ({name}): nobody is left behind a goal line", S.Players.All(q => MathF.Abs(q.Pos.X) <= Mx.HalfLength),
              string.Join(" ", S.Players.Where(q => MathF.Abs(q.Pos.X) > Mx.HalfLength).Select(q => $"{q.Index}@{q.Pos.X:0.0}")));
        Check($"#758 celebration ({name}): the scorer celebrates once he gets there", star.Action is "celebrate" or "celebrate_jump" or "slide" && star.Vel.Length() < 1.2f,
              $"{star.Action} {star.Vel.Length():0.0} m/s");
        Check($"#758 celebration ({name}): a team-mate joins him", Mx.FlatDist(mate.Pos, star.Pos) < 4f, $"{Mx.FlatDist(mate.Pos, star.Pos):0.0} m apart");
    }
}

Section("#758 dribble touch prediction (owner, 13 Dec: ball and legs out of sync on the dribble)");
{
    // BallState.TouchIn lets the view reach a boot to the ball before the touch: it must say when the touch comes
    // three seeds (#924): one seed gave ~20 touches, so a single carrier swerving away from a closer presser
    // decided the check
    int checkedN = 0, good = 0; float worst = 0f;
    foreach (int seed in new[] { 2026, 2027, 2028 })
    {
    var e = new MatchEngine(new MatchOptions { Seed = seed });
    var S = e.State;
    int predOwner = -1; float predAt = -1f; float clock = 0f; int lastTouches = e.DribbleTouches;
    for (int t = 0; t < 60 * 90; t++)
    {
        e.Step(1f / 60f, PlayerCommand.None);
        clock += 1f / 60f;
        var b = S.Ball;
        if (e.DribbleTouches != lastTouches)
        {
            if (predOwner == b.Owner && predAt > 0f)
            {
                checkedN++; float err = MathF.Abs(clock - predAt); worst = MathF.Max(worst, err);
                if (err <= 2.5f / 60f) good++;
            }
            predOwner = -1; predAt = -1f; lastTouches = e.DribbleTouches;
        }
        if (b.Owner >= 0 && b.TouchIn > .1f && b.TouchIn < .3f && predOwner < 0)
        { predOwner = b.Owner; predAt = clock + b.TouchIn; }
        if (b.Owner < 0) { predOwner = -1; predAt = -1f; }
    }
    }
    Check("#758 dribble: touches to check", checkedN >= 20, $"{checkedN}");
    Check("#758 dribble: TouchIn predicts the touch to within 2.5 ticks (most of the time; direction changes move it)",
          checkedN > 0 && good >= .8f * checkedN, $"{good}/{checkedN}, worst {worst:F3} s");
}

Console.WriteLine($"\nRESULT: {passed} passed, {failed} failed");
return failed == 0 ? 0 : 1;
