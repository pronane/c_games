// Arena FC - deterministic 3D football simulation. Pure C#: no Godot, no Unity.
// 11v11 / 7v7 / 5v5, AI, ball physics with spin, passing, shooting, tackling,
// goalkeepers, offside, fouls, set pieces, match clock, stats and commentary feed.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;

namespace ArenaFC.Core;

public enum Phase { Kickoff, Play, Goal, HalfTime, FullTime, ThrowIn, Corner, GoalKick, FreeKick, Penalty, Paused }
public enum EventKind { Info, Pass, Shot, Save, Goal, Tackle, Foul, Offside, Out, Card, Whistle, Corner }

/// <summary>Phase 2.9 gameplay preset (FC 26-style Authentic/Competitive).
/// Authentic = measured tempo, realistic tackle accuracy, weather on.
/// Competitive = faster pace, more forgiving tackles, arcade feel.</summary>
public enum PaceProfile { Fc25 = 0, RealFootball = 1 }

public enum MatchPreset { Authentic, Competitive }

/// <summary>Phase 3.7 quality preset: Low/Med/High + auto-detect.
/// Controls post FX, shadows, crowd density and shader detail.</summary>
public enum QualityPreset { Low, Medium, High, Auto }

public sealed class MatchOptions
{
    public int TeamSize = 11;                 // 5, 7 or 11 per side
    public float HalfMinutes = 45f;          // *game* minutes
    public float TimeSpeed = 15f;            // game seconds per real second
    /// <summary>#348: how fast players move per real second.  Fc25 (default) matches the
    /// FC 25 reference footage (mean 3.4 m/s, sprinting 8% of the time); RealFootball is
    /// the tracking-data calibration (mean 2.1 m/s, sprinting 0.6%).</summary>
    public PaceProfile Pace = PaceProfile.Fc25;
    public int Difficulty = 1;               // 0 easy .. 3 legendary
    public int Seed = 2026;
    public bool Offside = true;
    public bool Fouls = true;
    public int HomeClub = 0;
    public int AwayClub = 1;
    /// <summary>Kick-off light (presentation only): "day", "dusk" or "night" (floodlit).</summary>
    public string Lighting = "day";
    public string HomeFormation = "4-4-2";
    public string AwayFormation = "4-3-3";
    /// <summary>Optional short labels ("ENG", "BRA"). Clubs fall back to Clubs.All.</summary>
    public string HomeLabel = "";
    public string AwayLabel = "";
    /// <summary>Substitutes available per side (0 disables the bench).</summary>
    public int Bench = 7;
    /// <summary>In-match tactics per side (A5).  Balanced defaults keep the
    /// tuned simulation numbers unchanged.</summary>
    public Tactics HomeTactics = new();
    public Tactics AwayTactics = new();
    public List<CharacterSpec>? CustomHome;
    /// <summary>True when a remote human controls the away side (2-player online).</summary>
    public bool AwayHuman;
    public int CameraMode;
    public float CameraZoom = .68f;
    /// <summary>Phase 2.9: gameplay preset.  Scales pace, tackle accuracy,
    /// stamina effect and first-touch quality.</summary>
    public MatchPreset Preset = MatchPreset.Competitive;
    /// <summary>Phase 3.7: quality preset.  Auto-detects from device.</summary>
    public QualityPreset Quality = QualityPreset.Auto;
    /// <summary>Game mode: 0=Kickoff, 1=Tournament, 2=Training, 3=Shootout, 4=Skill games.</summary>
    public int Mode;
    /// <summary>Which skill game (Mode 4).</summary>
    public SkillGame SkillGame = SkillGame.Shooting;
    /// <summary>Phase 3: player switching mode (0=assisted, 1=manual, 2=directional).</summary>
    public int SwitchMode = 0;
    /// <summary>Phase 3: timed finishing enabled.</summary>
    public bool TimedFinishing = true;
    /// <summary>Phase 3: weak foot penalty enabled.</summary>
    public bool WeakFoot = true;
    /// <summary>Match weather (9.3).  Set on the engine so ball drag/wind and the
    /// rain/snow particles agree; every new match resets it (default Clear).</summary>
    public WeatherType Weather = WeatherType.Clear;
    /// <summary>Wind speed in m/s for Windy/Storm; direction comes from the seed.</summary>
    public float WindSpeed;
}

public struct PlayerCommand
{
    public Vector2 Move;
    public bool Sprint, Pass, Shoot, Through, Tackle, Switch, Lob;
    /// <summary>The shoot button went down this tick (Shoot fires on release, after
    /// charging).  Without the ball it is the FC slide tackle.</summary>
    public bool ShootPress;
    /// <summary>Sprint + tackle = committed slide tackle (longer reach, higher foul risk).</summary>
    public bool Slide;
    /// <summary>Hold to shield the ball / use strength to hold off a challenger.</summary>
    public bool Shield;
    /// <summary>Hold for close-control dribbling: quicker touches, tighter ball, more evade.</summary>
    public bool Dribble;
    /// <summary>M10: Skill move trigger (stick gesture detected).</summary>
    public SkillMove Skill;
    /// <summary>Phase 3: Call for ball (trigger teammate run).</summary>
    public bool CallForBall;
    /// <summary>Violent conduct (human only): straight red if seen, VAR if not.</summary>
    public bool Punch, Headbutt;
    /// <summary>Shot modifier: finesse (LT+X), chip (LB+X), low driven (double-tap X).</summary>
    public ShotStyle ShotStyle;
    /// <summary>Held without the ball: auto goal-side contain of the carrier (A / E).</summary>
    public bool Contain;
    /// <summary>Right-stick flick without the ball: switch to the team-mate that way.</summary>
    public Vector2 SwitchDir;
    public float Charge;
    public static PlayerCommand None => default;
}

public sealed class MatchEvent
{
    public EventKind Kind;
    public string Text = "";
    public float Clock;
    public int Side;
    public override string ToString() => $"[{Clock:000.0}] {Text}";
}

public sealed class PlayerState
{
    public CharacterSpec Spec = new();
    public int Index, Team, Slot;
    public Role Role;
    public Vector3 Pos, Vel, Facing, Home, Target;
    public float Stamina = 1f, AnimPhase, ActionTimer, DecisionTimer, PossessionLock, TackleLock;
    /// <summary>Restart taker (free kick / throw-in / corner / goal kick) must play
    /// the ball immediately — no dribbling away with it.</summary>
    public bool MustPlayBall;
    /// <summary>Seconds this player has stood over a set piece (human auto-take).</summary>
    public float RestartHold;
    /// <summary>Stick direction / sprint held while a first touch is in progress.</summary>
    public Vector2 TouchDir;
    public bool TouchKnock;
    /// <summary>RestartId at which this player was last cautioned for encroaching.</summary>
    public int EncroachedAt = -1;
    public string Action = "idle";
    /// <summary>Authoritative action intent for the active one-shot (pass/shoot/clear/tackle...).
    /// Preserved across ticks while ActionTimer > 0 so animation contracts persist.</summary>
    public string ActionIntent = "";
    /// <summary>TacticalCoordinator hysteresis: the role held last tick and for how many
    /// ticks.  Lives in the state (not the coordinator) so checkpoints, rollback and
    /// CopyFrom carry it - otherwise a resimulated tick can pick a different presser.</summary>
    public string TacticalRole = "";
    public int TacticalRoleHold;
    /// <summary>Phase 0 event sync: total duration of the current one-shot and the
    /// elapsed seconds at which ball contact occurs (ball_contact_frac * duration).
    /// The sim releases/captures the ball at that moment; the animation layer
    /// speeds the clip so visual contact aligns. See BallState pending fields.</summary>
    public float ActionDuration, ActionContactAt;
    public bool ActionReleased = true;
    public bool IsKeeper;
    /// <summary>Actively closing down an opponent who has the ball (extra pace + acceleration).</summary>
    public bool Pressing;
    /// <summary>Holding off a challenger: reduces their tackle success, costs stamina.</summary>
    public bool Shielding;
    /// <summary>Close-control dribbling: ball stays at the feet and is harder to tackle.</summary>
    public bool Dribbling, Sprinting;
    public int Cards;                          // yellow cards shown to this player
    /// <summary>Sent off: stays on the touchline and takes no further part.
    /// Before this existed a booking had no consequence at all - a player could
    /// collect ten yellows and keep playing.</summary>
    public bool SentOff;
    public float MaxSpeed => (3.6f + Spec.Pace * 3.5f) * (IsKeeper ? .94f : 1f);
    // Phase 2.1 first-touch: quality of the current touch (0..1).  Low quality
    // = heavy touch (ball runs away), high = tight control.  Set by
    // TryPossession based on pressure, stamina and skill.
    public float FirstTouchQuality = 1f;
    // Phase 2.2 dribble: touch interval timer, burst cooldown, momentum.
    public float DribbleTouchTimer, DribbleBurstCd, DribbleMomentum;
    // Phase 2.5 defending: jockey state (0=idle, 1=jockeying, 2=contain).
    public int JockeyState;
    /// <summary>#353 challenge in progress: its kind and seconds since it started
    /// (TackleDuel.Window says when the foot can reach).  None when not challenging.</summary>
    public TackleKind Tackle;
    public float TackleClock;
    // Phase 2.7 off-ball: run type (0=none, 1=overlap, 2=underlap, 3=decoy, 4=third-man).
    public int RunType;
    // M9 shielding: visible body lean/rotation when protecting ball.
    public float ShieldLeanX, ShieldLeanZ, ShieldRotY;
    // M10 skill moves: current skill move and timer.
    public SkillMove CurrentSkill = SkillMove.None;
    public float SkillTimer;
    // A5 tactics: AI modifiers from in-match tactics. 1 = the balanced default;
    // MatchEngine refreshes them from Options.HomeTactics / AwayTactics every tick.
    public float TacticsPressMult = 1f, TacticsRunMult = 1f, TacticsPassMult = 1f;
    public float TacticsWidthMult = 1f;
    // Phase 3: weak foot (0=left, 1=right, 2=both), timed finishing, call for ball.
    public int PreferredFoot = 1;
    public float ShotTimingQuality = 1f; // 0..1, 1 = perfect timing
    public bool CalledForBall;
    public float CallForBallTimer;
    // Phase 7: AI depth — personality, morale, injury.
    public Personality Personality = Personality.Balanced;
    public float Morale = 75f;
    public bool IsInjured;
    public int InjurySeverity;
}

public sealed class BallState
{
    public Vector3 Pos, Vel, Spin, PassTarget;
    /// <summary>Physical angular velocity (rad/s, world axes). Ground contact couples it
    /// to Vel (skid-to-roll); the view draws the ball's rotation from it. Spin above is
    /// the separate aerodynamic curve term that drives Magnus.</summary>
    public Vector3 Roll;
    /// <summary>Seconds since the carrier last touched the ball (dribbling).</summary>
    public float SinceTouch;
    /// <summary>While carried, the ball's own rolling velocity between touches. Vel keeps
    /// meaning "moves with the carrier" for everything that reads it (AI, prediction).</summary>
    public Vector3 CarryVel;
    /// <summary>While carried, where the ball really is in its touch cycle (drawn by the
    /// view). Pos holds the carrier's close-control spot for the rest of the simulation.</summary>
    public Vector3 CarryPos;
    /// <summary>#758 (owner 13 Dec: ball and legs out of sync on the dribble): seconds until the carrier's next
    /// touch and where the ball will be then (relative to him, along his run), or -1 when no touch is coming (held,
    /// not carried, or a client that has not simulated it).  The view reaches a boot to the ball for it.  Not
    /// networked.</summary>
    public float TouchIn = -1f;
    public float TouchLead;
    /// <summary>Carry touch cycle: the ball's lead ahead of the carrier at the last touch
    /// (m) and how much faster than him it left his foot (m/s).</summary>
    public float CarryLead, CarryGap;
    /// <summary>#924: when (in <see cref="SinceTouch"/> seconds) the next carry touch is due, fixed at the touch from
    /// his speed then, so <see cref="TouchIn"/> holds even when a presser makes him check his stride.  -1 = not set.</summary>
    public float TouchDue = -1f;
    /// <summary>Player whose carry the fields above belong to (-1 none).</summary>
    public int CarryOwner = -1;
    public int Owner = -1;
    public int LastTouch = -1, LastTouchSide = -1, PassFrom = -1, PassReceiver = -1;
    public Vector3 LastTouchPos;
    public float FreeTime, NoPickup;
    /// <summary>Phase 0 pending ball action (event-synced release or capture).
    /// Kind 1 = release (pass/shoot wind-up), Kind 2 = capture (first-touch trap).
    /// While HasPending, the ball stays with its current owner (release) or
    /// loose (capture) until the actor's ActionContactAt elapses.</summary>
    public bool HasPending;
    public int PendingKind, PendingFrom = -1;
    public Vector3 PendingVel, PendingSpin, PendingPos, PendingTarget;
    public float PendingNoPickup;
    public int PendingReceiver = -1;
}

public sealed class MatchState
{
    public Phase Phase = Phase.Kickoff;
    public float PhaseTimer, Clock;
    public int Half = 1;
    public int[] Score = new int[2];
    /// <summary>TacticalCoordinator hysteresis: each team's presser last tick (-1 none).</summary>
    public int[] TacticalPresser = { -1, -1 };
    /// <summary>#746: the team in possession and since when (sim seconds): a side that has just won the ball
    /// secures it before it risks a pass (AI hysteresis like TacticalPresser; not networked).</summary>
    public int PossTeam = -1;
    public float PossSince;
    public int[] Shots = new int[2], ShotsOnTarget = new int[2], Passes = new int[2], Fouls = new int[2], Corners = new int[2];
    public int[] YellowCards = new int[2], RedCards = new int[2];
    /// <summary>Stoppage time for the current half, in game seconds. Accrued from
    /// goals, cards, treatments and substitutions - the clock used to stop dead on
    /// 45:00 / 90:00, sometimes mid-attack.</summary>
    public float AddedTime;
    public float[] PossessionTime = new float[2];
    /// <summary>Accumulated expected goals per side - shown full-time and in the HUD.</summary>
    public float[] Xg = new float[2];
    public PlayerState[] Players = Array.Empty<PlayerState>();
    public BallState Ball = new();
    public int Controlled = -1, ControlledAway = -1, KickoffSide = 0, RestartSide = 0, AttackSign = 1;
    /// <summary>Grace period after TAB switching before auto-select may move control again.</summary>
    public float ControlLock;
    public Vector3 RestartPos;
    public string Commentary = "Kick off!";
    public int GoalScorer = -1;
    /// <summary>#758 (owner 13 Dec: "the net is too rigid"): counts the ball's hits on the back netting after a
    /// goal; NetHitPos / NetHitVel / NetGive describe the latest (where, how fast, how far the net gives).  The view
    /// bulges the net from them.  Presentation only, not networked.</summary>
    public int NetHits;
    public Vector3 NetHitPos, NetHitVel;
    public float NetGive;
    /// <summary>How far (m) the ball is pressing into the back netting right now (0 when it is not): the view
    /// pushes the net out under the ball so the ball never shows through it.</summary>
    public float NetPush;
    // Penalty shootout state (Mode == 3).
    public int ShootoutKicksHome, ShootoutKicksAway;
    public int ShootoutTakerSide;
    public bool ShootoutShotTaken;
    public float ShootoutTimer;
    /// <summary>2.5: your keeper's dive on the computer's kicks, from the stick held
    /// as the ball is struck (-1 / +1 = world -Z / +Z side, 0 = stay big).</summary>
    public int ShootoutDive;
    /// <summary>Player taking the current shootout kick.</summary>
    public int ShootoutTaker = -1;
    /// <summary>Kick-by-kick shootout results (true = scored) for the HUD tally.</summary>
    public readonly List<bool> ShootoutHome = new(), ShootoutAway = new();
    /// <summary>Set-piece taker being watched for a double touch.</summary>
    public int SetPieceTaker = -1;
    /// <summary>Counts restarts, so an encroacher is cautioned once per restart.</summary>
    public int RestartId;
    public bool SetPieceLeftFoot;
    public float SetPieceTimer;
    /// <summary>Unseen violent conduct waiting for VAR.</summary>
    public int VarOffender = -1, VarVictimTeam = -1;
    public Vector3 VarSpot;
    public float VarTimer;
}

public sealed partial class MatchEngine
{
    public const float Dt = 1f / 60f;
    public readonly MatchOptions Options;
    public readonly MatchState State = new();
    public readonly List<MatchEvent> Events = new();
    public readonly Rng Rng;
    // Phase 7: AI depth
    public readonly AIDepth AI = new();
    private float _acc;
    private float _globalTime;
    private int _tick;
    private readonly (float x, float z, Role role)[] _slots;

    public MatchEngine(MatchOptions? options = null)
    {
        Options = options ?? new MatchOptions();
        Options.TeamSize = new[] { 5, 7, 11 }.Contains(Options.TeamSize) ? Options.TeamSize : 11;
        Rng = new Rng(Options.Seed);
        ArenaFC.Core.Weather.Set(Options.Weather, Options.WindSpeed, (Options.Seed % 628) / 100f);
        _slots = Clubs.Slots(Options.TeamSize == 5 ? "1-2-1 (5s)" : Options.TeamSize == 7 ? "2-3-1 (7s)" : Options.HomeFormation, Options.TeamSize);
        var home = Options.CustomHome ?? Clubs.CreateRoster(Options.HomeClub, Options.TeamSize, Options.Seed);
        var away = Clubs.CreateRoster(Options.AwayClub, Options.TeamSize, Options.Seed + 313);
        // Kit clash (presentation only): the away side changes into its away kit, keepers into one that
        // stands out from both teams.  Colours never feed the simulation.
        away = Clubs.ResolveKitClash(home, away, Options.AwayClub);
        State.Players = new PlayerState[Options.TeamSize * 2];
        for (int s = 0; s < 2; s++)
        {
            var roster = s == 0 ? home : away;
            for (int i = 0; i < Options.TeamSize; i++)
            {
                var spec = (i < roster.Count ? roster[i] : new CharacterSpec()).Clone();
                spec.Sanitize();
                int idx = s * Options.TeamSize + i;
                State.Players[idx] = new PlayerState
                {
                    Spec = spec, Index = idx, Team = s, Slot = i,
                    Role = i == 0 ? Role.Goalkeeper : _slots[Math.Min(i, _slots.Length - 1)].role,
                    IsKeeper = i == 0, Stamina = 1f, Facing = new Vector3(s == 0 ? 1 : -1, 0, 0),
                    AnimPhase = Gait.InitialPhase(idx),
                };
                if (i == 0) State.Players[idx].Spec.Role = Role.Goalkeeper;
            }
        }
        State.AttackSign = 1;
        // LinkUpPlays: a named combination per adjacent pair, so a carrier has a
        // runner waiting on a pattern instead of every team-mate freelancing.
        for (int side = 0; side < 2; side++)
        {
            for (int i = 1; i + 1 < Options.TeamSize; i++)
            {
                _linkUps.AddPlay(new LinkUpPlay
                {
                    Name = $"link-{side}-{i}",
                    PasserIndex = side * Options.TeamSize + i,
                    RunnerIndex = side * Options.TeamSize + i + 1,
                    Type = i % 2 == 0 ? "overlap" : "third_man",
                    TriggerDistance = 22f,
                });
            }
        }
        ResetPositions(true);
        if (Options.Mode == 3) // Shootout: start with a penalty
        {
            State.ShootoutTakerSide = 0;
            SetupShootoutKick();
            State.Phase = Phase.Penalty;
            State.PhaseTimer = 1.5f;
            Add(EventKind.Info, "Penalty shootout — take your first penalty!");
        }
        else if (Options.Mode == ModeTraining)
        {
            SetupDrill(TrainingDrill.Attack);
            Add(EventKind.Info, "Training ground — follow the coach.");
        }
        else
        {
            State.Phase = Phase.Kickoff;
            State.PhaseTimer = 1.2f;
            Add(EventKind.Info, "Welcome to Arena FC — kick off!");
        }
    }

    public void Add(EventKind kind, string text)
    {
        Events.Add(new MatchEvent { Kind = kind, Text = text, Clock = State.Clock / 60f, Side = State.Ball.LastTouchSide });
        if (Events.Count > 250) Events.RemoveAt(0);
        State.Commentary = text;
    }

    /// <summary>Phase 0: start a one-shot action with event-synced contact.
    /// contactFrac is the clip's ball_contact fraction (see soccer_motions.CLIP_EVENTS).
    /// The ball is released/captured when elapsed time reaches ActionContactAt.</summary>
    private void SetAction(PlayerState p, string action, float duration, float contactFrac = 0.5f, string? intentOverride = null)
    {
        p.Action = action;
        p.ActionTimer = duration;
        p.ActionDuration = duration;
        p.ActionContactAt = duration * Mx.Clamp(contactFrac, 0f, 1f);
        p.ActionReleased = false;
        RecordActionContract(p, action, duration, contactFrac, intentOverride);
    }

    private void RecordActionContract(PlayerState p, string action, float duration, float contactFrac, string? intentOverride = null)
    {
        string intent = intentOverride ?? action switch
        {
            "kick" => "kick",
            "volley" => "shoot",
            "throw_in" => "throw_in",
            "slide" or "shoulder_charge" or "tackle" => "tackle",
            "dive" => "dive",
            _ when action.StartsWith("sc_") => "skill",
            _ => action,
        };
        bool requiresBallContact = intent is "kick" or "shoot" or "pass" or "clear" or "throw_in" or "tackle" or "skill"
            or "header" or "catch" or "parry" or "block"
            || action is "kick" or "volley" or "throw_in" or "slide" or "tackle" or "header" or "catch" or "parry" or "block";
        p.ActionIntent = intent;
        // BallContactTime is seconds remaining until contact (-1 if not applicable).
        float contactAt = duration * Mx.Clamp(contactFrac, 0f, 1f);
        float elapsed = (p.ActionTimer > 0f && p.ActionDuration > 1e-6f) ? MathF.Max(0f, p.ActionDuration - p.ActionTimer) : 0f;
        float contactRemaining = requiresBallContact ? MathF.Max(0f, contactAt - elapsed) : -1f;
        bool requiresFootPlant = intent is "kick" or "shoot" or "pass" or "clear" or "tackle" or "dive" or "throw_in" or "header" or "catch" or "parry" or "block";
        float desiredTurnRate = MathF.Min(6f, 1.5f + Mx.Flat(p.Vel).Length() * 0.35f);
        LastActionContracts[p.Index] = new ArenaFC.Core.Football.PlayerActionContract
        {
            PlayerIndex = p.Index,
            Intent = intent,
            TargetPosition = p.Target,
            HasTarget = true,
            // Preserve the simulation's action-facing direction. A generic
            // ball-facing vector is wrong for shots, clearances and directional skills.
            FacingDirection = Mx.Flat(p.Facing).LengthSquared() > 1e-6f
                ? Mx.Norm(Mx.Flat(p.Facing)) : Mx.FlatDir(p.Pos, State.Ball.Pos),
            BallContactPosition = State.Ball.Pos,
            BallContactTime = contactRemaining,
            DesiredSpeed = Mx.Flat(p.Vel).Length(),
            DesiredTurnRate = desiredTurnRate,
            SpeedLimit = p.MaxSpeed,
            RequiresBallContact = requiresBallContact,
            RequiresFootPlant = requiresFootPlant,
            ShouldSprint = p.Sprinting,
            Pressing = p.Pressing,
            Role = RoleName(p.Role),
        };
    }

    // Role names for contracts: enum ToString + ToLowerInvariant allocated two strings per
    // player twice a tick.
    private static readonly string[] RoleNames = Enum.GetNames<Role>().Select(n => n.ToLowerInvariant()).ToArray();
    private static string RoleName(Role r) => (uint)r < (uint)RoleNames.Length ? RoleNames[(int)r] : r.ToString().ToLowerInvariant();

    private void PopulateBaselineContracts()
    {
        var b = State.Ball;
        for (int i = 0; i < State.Players.Length; i++)
        {
            var p = State.Players[i];
            if (p.SentOff) continue;
            if (LastActionContracts.TryGetValue(i, out var existing))
            {
                // Preserve active action contracts set by SetAction/FirePending.
                if (existing.Intent is "kick" or "shoot" or "pass" or "clear" or "tackle" or "dive" or "skill" or "throw_in" or "intercept" or "dribble" or "catch" or "parry" or "header" or "block")
                    continue;
            }
            // Reconstruct persistent one-shot action contract across ticks.
            if (p.ActionTimer > 0f && !string.IsNullOrWhiteSpace(p.ActionIntent)
                && p.ActionIntent is "kick" or "shoot" or "pass" or "clear" or "tackle" or "dive" or "skill" or "throw_in" or "header" or "catch" or "parry" or "block")
            {
                float frac = p.ActionDuration > 1e-6f ? p.ActionContactAt / p.ActionDuration : 0.5f;
                RecordActionContract(p, p.Action, p.ActionDuration, frac, p.ActionIntent);
                continue;
            }
            if (b.Owner == i)
            {
                LastActionContracts[i] = new ArenaFC.Core.Football.PlayerActionContract
                {
                    PlayerIndex = i,
                    Intent = p.Shielding ? "shield" : "carry",
                    TargetPosition = p.Target,
                    HasTarget = true,
                    FacingDirection = p.Facing,
                    DesiredSpeed = Mx.Flat(p.Vel).Length(),
                    DesiredTurnRate = MathF.Min(6f, 1.5f + Mx.Flat(p.Vel).Length() * 0.35f),
                    SpeedLimit = p.MaxSpeed,
                    ShouldSprint = p.Sprinting,
                    Pressing = p.Pressing,
                    Role = RoleName(p.Role),
                };
            }
            else if (b.Owner < 0 && b.PassReceiver == i)
            {
                float dist = Mx.FlatDist(p.Pos, b.Pos);
                float spd = MathF.Max(1f, Mx.Flat(b.Vel).Length());
                float ttc = Math.Clamp(dist / spd, 0.05f, 2.0f);
                Vector3 recvPos = b.Pos + Mx.Flat(b.Vel) * ttc;
                LastActionContracts[i] = new ArenaFC.Core.Football.PlayerActionContract
                {
                    PlayerIndex = i,
                    Intent = "receive",
                    TargetPosition = recvPos,
                    HasTarget = true,
                    FacingDirection = Mx.FlatDir(p.Pos, b.Pos),
                    BallContactPosition = recvPos,
                    BallContactTime = ttc,
                    DesiredSpeed = 7.5f,
                    DesiredTurnRate = 3.0f,
                    SpeedLimit = p.MaxSpeed,
                    RequiresBallContact = true,
                    ShouldSprint = p.Sprinting,
                    Pressing = p.Pressing,
                    Role = RoleName(p.Role),
                };
            }
            else
            {
                float speed = Mx.Flat(p.Vel).Length();
                LastActionContracts[i] = new ArenaFC.Core.Football.PlayerActionContract
                {
                    PlayerIndex = i,
                    Intent = speed > 0.5f ? "move" : "idle",
                    TargetPosition = p.Target,
                    HasTarget = true,
                    FacingDirection = p.Facing.LengthSquared() > 1e-6f ? p.Facing : Mx.FlatDir(p.Pos, b.Pos),
                    DesiredSpeed = speed,
                    DesiredTurnRate = speed > 0.5f ? 2.8f : 1.5f,
                    SpeedLimit = p.MaxSpeed,
                    ShouldSprint = p.Sprinting,
                    Pressing = p.Pressing,
                    Role = RoleName(p.Role),
                };
            }
        }
    }

    /// <summary>Fire a pending ball release/capture whose contact time has elapsed.</summary>
    /// <summary>Diagnostics: receptions by TouchResult. Engine-side, never affects play.</summary>
    public readonly int[] ReceiveCounts = new int[5];
    public ReceiveResult LastReception;

    private ReceiveInput ReceiveInputFor(PlayerState p, Vector3 ballVel, Vector3 intent, bool knock)
    {
        var b = State.Ball;
        var opp = NearestOpponent(p, out float od);
        float closing = opp == null ? 0f : -Vector3.Dot(Mx.Flat(opp.Vel - p.Vel), Mx.FlatDir(p.Pos, opp.Pos));
        return new ReceiveInput
        {
            BallPos = b.Pos, BallVel = ballVel, ReceiverPos = p.Pos, ReceiverVel = p.Vel, ReceiverFacing = p.Facing,
            Technique = ReceiveModel.TechniqueOf(p.Spec), PreferredFoot = p.PreferredFoot, Stamina = p.Stamina,
            PressureDist = opp == null ? 99f : od, PressureClosing = closing, Intent = intent, Knock = knock,
        };
    }

    /// <summary>#350: the first touch at the clip's contact frame.  Returns true when the
    /// ball is not simply killed at his feet (steered, heavy or missed).</summary>
    private bool JudgeReception(PlayerState p)
    {
        var b = State.Ball;
        // The ball ran out of his reach while the touch played: he never touches it
        // (it used to be snapped back to his feet from wherever it had got to).
        if (Mx.FlatDist(p.Pos, b.Pos) > 1.15f || b.Pos.Y > HeaderReach(p))
        {
            p.TouchDir = Vector2.Zero; p.TouchKnock = false;
            ReceiveCounts[(int)TouchResult.Miss]++;
            b.NoPickup = 0f;
            return true;
        }
        if (p.MustPlayBall || State.Phase != Phase.Play) return false;
        Vector3 intent = Vector3.Zero; bool knock = false;
        bool human = p.Index == State.Controlled || (Options.AwayHuman && p.Index == State.ControlledAway);
        if (p.TouchDir.LengthSquared() >= .2f) { intent = new Vector3(p.TouchDir.X, 0, p.TouchDir.Y); knock = p.TouchKnock; }
        else if (!human)
        {
            // The AI takes it away from a defender closing in, towards goal when it can.
            var opp = NearestOpponent(p, out float od);
            if (opp != null && od < 2.6f)
                intent = Mx.Norm(Mx.FlatDir(opp.Pos, p.Pos) * .7f + Mx.FlatDir(p.Pos, GoalPos(p.Team)) * .3f);
        }
        p.TouchDir = Vector2.Zero; p.TouchKnock = false;
        Vector3 incoming = b.PendingVel.LengthSquared() > .01f ? b.PendingVel : b.Vel;
        var res = ReceiveModel.Resolve(ReceiveInputFor(p, incoming, intent, knock), Rng.Next(), Rng.Next());
        LastReception = res;
        ReceiveCounts[(int)res.Result]++;
        p.FirstTouchQuality = res.Quality;
        if (res.Result == TouchResult.Cushion) return false;
        b.Owner = -1;
        b.FreeTime = 0f;
        b.LastTouch = p.Index; b.LastTouchSide = p.Team; b.LastTouchPos = b.Pos;
        if (res.Result is TouchResult.Redirect or TouchResult.KnockOn)
        {
            Vector3 dir = Mx.Norm(Mx.Flat(res.BallVel));
            b.Pos = new Vector3(p.Pos.X, Mx.BallRadius, p.Pos.Z) + dir * .45f;
            b.Vel = res.BallVel;
            b.NoPickup = .14f;
            p.PossessionLock = .14f;
            p.Target = p.Pos + dir * (res.BallVel.Length() * .7f);
            p.Facing = dir;
        }
        else
        {
            b.Vel = res.BallVel;
            b.NoPickup = .20f;
            p.PossessionLock = .30f;
        }
        return true;
    }

    private void FirePending()
    {
        var b = State.Ball;
        if (!b.HasPending || b.PendingFrom < 0 || b.PendingFrom >= State.Players.Length) { b.HasPending = false; return; }
        var actor = State.Players[b.PendingFrom];
        float elapsed = actor.ActionDuration - actor.ActionTimer;
        if (elapsed < actor.ActionContactAt) return;
        if (b.PendingKind == 1)
        {
            // Release: ball leaves the foot now (pass/shoot contact).
            bool isPass = b.PendingReceiver >= 0;
            if (isPass) State.Passes[actor.Team]++;
            b.Owner = -1;
            b.Vel = b.PendingVel;
            b.CarryOwner = -1;
            b.Spin = b.PendingSpin;
            b.Roll = LaunchRoll(b.Vel);
            b.Pos = b.PendingPos;
            b.FreeTime = 0;
            b.NoPickup = b.PendingNoPickup;
            b.LastTouch = b.PendingFrom;
            b.LastTouchSide = actor.Team;
            b.LastTouchPos = b.Pos;
            b.PassFrom = b.PendingFrom;
            b.PassReceiver = b.PendingReceiver;
            b.PassTarget = b.PendingTarget;
            if (LastActionContracts.TryGetValue(actor.Index, out var ac))
            {
                ac.Intent = isPass ? "pass" : "shoot";
                ac.RequiresBallContact = true;
                actor.ActionIntent = ac.Intent;
            }
            if (isPass && b.PendingReceiver < State.Players.Length)
            {
                var recv = State.Players[b.PendingReceiver];
                float dist = Mx.FlatDist(b.Pos, b.PendingTarget);
                float spd = MathF.Max(1f, Mx.Flat(b.Vel).Length());
                LastActionContracts[recv.Index] = new ArenaFC.Core.Football.PlayerActionContract
                {
                    PlayerIndex = recv.Index, Intent = "receive",
                    TargetPosition = b.PendingTarget, HasTarget = true, FacingDirection = Mx.FlatDir(recv.Pos, b.Pos),
                    BallContactTime = Mx.Clamp(dist / spd, 0.05f, 2.0f),
                    RequiresBallContact = true, DesiredSpeed = 7.5f,
                    DesiredTurnRate = 3.0f,
                    ShouldSprint = recv.Sprinting,
                    Pressing = recv.Pressing,
                    Role = RoleName(recv.Role),
                };
            }
        }
        else if (b.PendingKind == 2)
        {
            // Capture: first touch completes (trap/thigh/chest/header).  #350: judged by
            // ReceiveModel with the pace it arrived at - cushioned at his feet, steered into
            // space (stick, or the AI turning away from pressure), heavy, or through him.
            if (JudgeReception(actor)) { actor.ActionReleased = true; b.HasPending = false; b.PendingKind = 0; b.PendingFrom = -1; return; }
            b.Owner = b.PendingFrom;
            b.Vel = Vector3.Zero;
            b.Spin = Vector3.Zero;
            b.FreeTime = 0;
            actor.PossessionLock = .12f;
            b.LastTouch = b.PendingFrom;
            b.LastTouchSide = actor.Team;
            b.LastTouchPos = b.Pos;
            if (actor.Team == 0) State.Controlled = b.PendingFrom;
            if (b.PassFrom >= 0 && b.PassReceiver == b.PendingFrom && b.PassFrom / Options.TeamSize == actor.Team)
                b.PassFrom = -1;
        }
        actor.ActionReleased = true;
        b.HasPending = false;
        b.PendingKind = 0;
        b.PendingFrom = -1;
    }

    private bool RealPace => Options.Pace == PaceProfile.RealFootball;
    /// <summary>#570: real-football pace - scale on the AI's per-second tackle rate.</summary>
    public const float RealTackleRate = 1.35f;
    /// <summary>#924: a presser goal-side of the carrier and this close to the ball challenges at CloseChallengeRate
    /// per second even when the touch is tight.</summary>
    /// <summary>Stage 3: FC 25 off-ball arrival pace multiplier and the jog an outfield player keeps until he is
    /// within 0.8 m of his spot.</summary>
    public const float OffBallPaceFc25 = 1.45f, OffBallJogFloorFc25 = 2.4f;
    public const float CloseChallengeReach = 2.1f;
    public const float CloseChallengeRate = 2.8f;
    /// <summary>#924: how far goal-side the presser holds off the carrier, and the share of the time (cycled per player)
    /// he steps right in.</summary>
    public const float PresserStandOff = 2.6f;
    /// <summary>At real pace (a 90-minute clock) the defenders reach the carrier ~7x as often as in a 12-minute
    /// match, so the same per-second rate would triple the tackles there (41 -> 132 against 25-45).</summary>
    public const float RealCloseChallengeShare = .06f;
    private float CloseChallenge(PlayerState p) =>
        (CloseChallengeRate + (p.Spec.Defending - .5f) * .30f) * (RealPace ? RealCloseChallengeShare : 1f);
    public const float PresserCloseShare = .12f;
    /// <summary>#570: real-football pace - the shooting bar outside the box is this many times higher.</summary>
    public const float RealRangeBar = 1.5f;
    /// <summary>#570: real-football pace - scale on the referee's booking rate (cards per foul).</summary>
    public const float RealCardSeverity = .55f;

    public int SideSign(int side) => (side == 0 ? 1 : -1) * (State.Half == 1 ? 1 : -1);
    public Vector3 GoalPos(int side) => new(SideSign(side) * Mx.HalfLength, 0, 0); // goal being attacked by side
    public Vector3 OwnGoalPos(int side) => new(-SideSign(side) * Mx.HalfLength, 0, 0);

    public void ResetPositions(bool kickoff)
    {
        State.Ball.Pos = new Vector3(0, Mx.BallRadius, 0);
        State.Ball.Vel = Vector3.Zero;
        State.Ball.Spin = Vector3.Zero; State.Ball.Roll = Vector3.Zero;
        State.Ball.Owner = -1;
        State.Ball.HasPending = false; State.Ball.PendingKind = 0; State.Ball.PendingFrom = -1;
        State.Ball.FreeTime = 0;
        State.Ball.NoPickup = 0;
        for (int s = 0; s < 2; s++)
        {
            int sign = SideSign(s);
            var slots = Clubs.Slots(Options.TeamSize == 5 ? "1-2-1 (5s)" : Options.TeamSize == 7 ? "2-3-1 (7s)" : (s == 0 ? Options.HomeFormation : Options.AwayFormation), Options.TeamSize);
            for (int i = 0; i < Options.TeamSize; i++)
            {
                var p = State.Players[s * Options.TeamSize + i];
                var slot = slots[Math.Min(i, slots.Length - 1)];
                p.Home = Clubs.SlotToWorld(slot.x, slot.z, sign);
                p.Pos = p.Home;
                p.Target = p.Home;
                p.Vel = Vector3.Zero;
                p.Facing = Mx.FlatDir(p.Pos, GoalPos(s));
                p.Action = "idle";
                p.DecisionTimer = Rng.Range(0f, .15f);
                if (p.SentOff)
                {
                    p.Pos = TouchlinePos(p);
                    p.Target = p.Pos;
                    p.Vel = Vector3.Zero;
                    p.Action = "sentoff";
                }
            }
        }
        if (kickoff)
        {
            int taker = State.KickoffSide * Options.TeamSize + Math.Min(_slots.Length - 1, Options.TeamSize - 1);
            State.Ball.Owner = taker;
            State.Ball.LastTouch = taker;
            State.Ball.LastTouchSide = State.KickoffSide;
            State.Players[taker].Pos = new Vector3(-SideSign(State.KickoffSide) * .4f, 0, 0);
            int second = State.KickoffSide * Options.TeamSize + Math.Min(Options.TeamSize - 1, 4);
            if (second != taker) State.Players[second].Pos = new Vector3(-SideSign(State.KickoffSide) * 2.4f, 0, 2.2f);
            State.Controlled = FindNearestHome(State.Ball.Pos, true);
            State.ControlledAway = Options.AwayHuman && Options.TeamSize > 1
                ? Options.TeamSize + 1 : -1;
        }
    }

    private int FindNearestHome(Vector3 pos, bool excludeKeeper)
    {
        int best = -1; float bd = float.MaxValue;
        for (int i = 0; i < Options.TeamSize; i++)
        {
            var p = State.Players[i];
            if (excludeKeeper && p.IsKeeper) continue;
            float d = Mx.FlatDist2(p.Pos, pos);
            if (d < bd) { bd = d; best = p.Index; }
        }
        return best;
    }

    /// <summary>Phase 3: Directional switching — find player in stick direction.</summary>
    private int FindDirectionalSwitch(int current, Vector2 aimDir)
    {
        if (aimDir.LengthSquared() < 0.1f)
            return FindNearestHome(State.Ball.Pos, true);
        var from = State.Players[current];
        int best = current;
        float bestScore = -1f;
        for (int i = 0; i < Options.TeamSize; i++)
        {
            var p = State.Players[i];
            if (p.Index == current || p.IsKeeper) continue;
            Vector3 to = p.Pos - from.Pos;
            float dist = to.Length();
            if (dist < 0.5f) continue;
            Vector2 dir2 = Vector2.Normalize(new Vector2(to.X, to.Z));
            float alignment = Vector2.Dot(Vector2.Normalize(aimDir), dir2);
            float score = alignment * 10f - dist * 0.1f;
            if (score > bestScore)
            {
                bestScore = score;
                best = p.Index;
            }
        }
        return best;
    }

    /// <summary>Phase 3: Manual switching — cycle to next player.</summary>
    private int FindNextHome(int current)
    {
        for (int i = 1; i <= Options.TeamSize; i++)
        {
            int idx = (current + i) % Options.TeamSize;
            var p = State.Players[idx];
            if (!p.IsKeeper) return p.Index;
        }
        return current;
    }

    /// <summary>Phase 3: Call for ball — nearest teammate makes a run toward goal.</summary>
    private void CallForBall(int callerIndex)
    {
        var caller = State.Players[callerIndex];
        // Find nearest teammate (not keeper, not caller)
        int best = -1;
        float bd = float.MaxValue;
        for (int i = 0; i < Options.TeamSize; i++)
        {
            var p = State.Players[i];
            if (p.Index == callerIndex || p.IsKeeper) continue;
            float d = Mx.FlatDist(p.Pos, caller.Pos);
            if (d < bd) { bd = d; best = p.Index; }
        }
        if (best >= 0)
        {
            var runner = State.Players[best];
            runner.CalledForBall = true;
            runner.CallForBallTimer = 3f;
            // Set target toward opponent goal
            int attack = SideSign(runner.Team);
            runner.Target = new Vector3(attack * Mx.HalfLength * 0.7f, 0, runner.Pos.Z * 0.5f);
            Add(EventKind.Info, $"{runner.Spec.DisplayName} makes a run!");
        }
    }

    public void Step(float dt, PlayerCommand cmd)
    {
        _acc += Math.Clamp(dt, 0f, .12f);
        bool first = true;
        while (_acc >= Dt)
        {
            Tick(Dt, first ? cmd : PlayerCommand.None);
            _acc -= Dt;
            first = false;
            if (State.Phase == Phase.FullTime) break;
        }
    }

    /// <summary>netCmds is non-null for authoritative/networked ticks: every key is a
    /// human-controlled player with its own command.  Offline play keeps the single
    /// cmd + State.Controlled behaviour unchanged.</summary>
    private void Tick(float dt, PlayerCommand cmd, Dictionary<int, PlayerCommand>? netCmds = null)
    {
        _tick++;
        _globalTime += dt;
        { int pt = PossessionTeam(); if (pt >= 0 && pt != State.PossTeam) { State.PossTeam = pt; State.PossSince = _globalTime; } }
        LastActionContracts.Clear();
        PopulateBaselineContracts();
        var S = State;
        if (S.Phase == Phase.FullTime || S.Phase == Phase.Paused) return;

        // Training and shootouts have no match clock (it used to run on into
        // half-time and full-time in the middle of a shootout).
        if (!IsTraining && !IsShootout && !IsSkill) S.Clock += dt * Options.TimeSpeed;
        if (IsTraining) TrainingTick(dt);
        if (IsSkill) { SkillTick(dt); if (S.Phase == Phase.FullTime) return; }
        if (_tick % 30 == 0) Heat.AddPosition(S.Ball.Pos.X, S.Ball.Pos.Z);
        // Phase 7: AI substitutions (tired players after 60')
        int minute = (int)(S.Clock / 60f);
        if (minute >= 60 && _tick % 600 == 0) // check every 10 seconds
        {
            // Only a computer-managed side: home is the user's, away is human when AwayHuman (incl. online).
            if (!Options.AwayHuman && !OnlineLocked && Options.Bench > 0)
            {
                foreach (var p in S.Players)
                {
                    if (p.Team != 1 || p.IsKeeper || p.SentOff || SubsLeft(1) <= 0) continue;
                    if (!AI.ShouldSubstitute(p.Index, p.Stamina, minute)) continue;
                    // Fresh players first: each sub swaps the tired man onto the bench at
                    // the same index, so the next unused bench slot is SubsUsed.
                    int benchIndex = SubsUsed[1];
                    if (benchIndex >= BenchOf(1).Count) break;
                    int slot = p.Index - Options.TeamSize;
                    string outName = p.Spec.DisplayName;
                    if (Substitute(1, slot, benchIndex))
                        AI.RecordSubstitution(p.Index, p.Index, minute, "Tired: " + outName);
                }
            }
        }
        float halfSeconds = Options.HalfMinutes * 60f;
        // Stoppage time: the half runs until the added minutes are used up.
        float halfEnd = halfSeconds + (Options.Mode == 3 ? 0f : S.AddedTime);
        if (S.Phase == Phase.Play && S.Half == 1 && S.Clock >= halfEnd)
        {
            S.Clock = halfEnd;
            S.Phase = Phase.HalfTime;
            S.PhaseTimer = 3.0f;
            Add(EventKind.Whistle, S.AddedTime > 0f
                ? $"Half time! (+{MathF.Round(S.AddedTime / 60f * 10f) / 10f:0.#} min added)"
                : "Half time!");
            S.AddedTime = 0f;
            return;
        }
        if (S.Phase == Phase.Play && S.Half == 2 && S.Clock >= halfSeconds * 2f + (Options.Mode == 3 ? 0f : S.AddedTime))
        {
            S.Clock = halfSeconds * 2f + S.AddedTime;
            S.Phase = Phase.FullTime;
            Add(EventKind.Whistle, $"Full time! {ScoreText()}");
            foreach (var p in S.Players) p.Action = S.Score[p.Team] > S.Score[1 - p.Team] ? "celebrate" : "idle";
            return;
        }

        if (S.Phase != Phase.Play)
        {
            S.PhaseTimer -= dt;
            UpdateVar(dt);                      // VAR reviews at the stoppage
            if (S.Phase == Phase.Goal && !IsSkill && !IsTraining) BallInNet(dt);
            // #758: a restart waits (up to RestartWait) for its taker to get to the ball
            if (S.PhaseTimer > 0 || (S.PhaseTimer > -RestartWait && !RestartTakerThere())) { AnimateOnly(dt); return; }
            // Training: a goal or the ball going out just resets the drill.
            if (IsTraining) { SetupDrill(Drill); return; }
            if (IsSkill) { SkillNext(); return; }
            switch (S.Phase)
            {
                case Phase.Kickoff:
                    S.Phase = Phase.Play;
                    if (S.Ball.Owner >= 0)
                    {
                        // A human side takes its own kick-off (FC: tap pass); it used to be
                        // played for you the instant the whistle went.  The computer still
                        // kicks off at once; an idle human's is taken for him after 8 s.
                        var ko = S.Players[S.Ball.Owner];
                        bool humanSide = netCmds != null ? netCmds.ContainsKey(ko.Index)
                                                         : ko.Team == 0 ? S.Controlled >= 0 : Options.AwayHuman;
                        if (humanSide)
                        {
                            if (ko.Team == 0 && netCmds == null) { S.Controlled = ko.Index; S.ControlLock = .5f; }
                            ko.MustPlayBall = true;
                            S.RestartPos = S.Ball.Pos;
                        }
                        else KickoffPass(S.Ball.Owner);
                    }
                    break;
                case Phase.Goal:
                    if (Options.Mode == 3) { ShootoutNext(true); break; }
                    ResetPositions(true);
                    S.Phase = Phase.Kickoff;
                    S.PhaseTimer = 1.1f;
                    break;
                case Phase.HalfTime:
                    S.Half = 2;
                    S.AddedTime = 0f;
                    S.KickoffSide = 1;
                    ResetPositions(true);
                    S.Phase = Phase.Kickoff;
                    S.PhaseTimer = 1.1f;
                    Add(EventKind.Info, "Second half under way — ends have been switched.");
                    break;
                case Phase.ThrowIn: case Phase.Corner: case Phase.GoalKick: case Phase.FreeKick: case Phase.Penalty:
                    if (Options.Mode == 3 && S.ShootoutShotTaken && S.Phase != Phase.Penalty) { ShootoutNext(false); break; }
                    Restart(S.RestartSide, S.RestartPos, S.Phase == Phase.Penalty);
                    break;
            }
            return;
        }

        // Shootout, computer's kick: the human keeper picks a side with the stick
        // during the run-up; the kick is struck after ~1.5 s.
        // 7.3: a computer penalty in a match works the same way.
        bool aiShootoutKick = Options.Mode == 3 && !S.ShootoutShotTaken && S.Phase == Phase.Play && S.ShootoutTakerSide == 1
                              && S.ShootoutTaker >= 0 && S.Ball.Owner == S.ShootoutTaker;
        bool aiMatchPenalty = AiPenaltyPending();
        if (aiShootoutKick || aiMatchPenalty)
        {
            if (netCmds == null)
                S.ShootoutDive = MathF.Abs(cmd.Move.Y) > .45f ? MathF.Sign(cmd.Move.Y) : 0;
            S.ShootoutTimer += dt;
            if (S.ShootoutTimer >= 1.5f)
                Shoot(S.Players[aiShootoutKick ? S.ShootoutTaker : S.Ball.Owner], aiShootoutKick ? Rng.Range(.45f, .72f) : Rng.Range(.55f, .85f));
        }
        else if (Options.Mode != 3 && S.ShootoutShotTaken)
        {
            // Match penalty struck: the keeper's dive applies for the next moment only.
            S.ShootoutTimer += dt;
            if (S.ShootoutTimer > 1.5f) S.ShootoutShotTaken = false;
        }

        // Shootout: a saved or dead penalty counts as a miss.
        if (Options.Mode == 3 && S.ShootoutShotTaken && S.Phase == Phase.Play)
        {
            S.ShootoutTimer += dt;
            var b = S.Ball;
            bool keeperSave = b.Owner >= 0 && S.Players[b.Owner].IsKeeper
                              && S.Players[b.Owner].Team != S.ShootoutTakerSide;
            bool deadBall = (b.Owner < 0 && b.Vel.LengthSquared() < 0.05f && S.ShootoutTimer > 1.5f)
                            || S.ShootoutTimer > 5f; // parried and rolling about: it's a miss
            if (keeperSave || deadBall) ShootoutNext(false);
        }

        // ---- Human control ----
        S.ControlLock = MathF.Max(0f, S.ControlLock - dt);
        if (netCmds == null)
        {
            if (IsShootout) cmd.Switch = false;      // you always take your own kick
            if (cmd.Switch && S.Controlled >= 0 && S.Ball.Owner == S.Controlled)
            {
                // With the ball, LB / Tab asks a team-mate to make a run instead.
                CallForBall(S.Controlled);
                cmd.Switch = false;
            }
            if (cmd.SwitchDir.LengthSquared() > .3f && S.Controlled >= 0 && S.Ball.Owner != S.Controlled && !IsShootout)
            {
                // Right-stick switch: the team-mate in the flicked direction.
                var cur = S.Players[S.Controlled];
                var want = Vector3.Normalize(new Vector3(cmd.SwitchDir.X, 0, cmd.SwitchDir.Y));
                int pick = -1; float bestScore = .35f;
                foreach (var q in S.Players)
                {
                    if (q.Team != cur.Team || q.Index == cur.Index || q.SentOff || q.IsKeeper) continue;
                    Vector3 rel = Mx.Flat(q.Pos - cur.Pos); float rd = rel.Length();
                    if (rd < 1f) continue;
                    float score = Vector3.Dot(rel / rd, want) - rd / 120f;
                    if (score > bestScore) { bestScore = score; pick = q.Index; }
                }
                if (pick >= 0) { S.Controlled = pick; S.ControlLock = 1.2f; }
                cmd.Switch = false;
            }
            if (cmd.Switch && S.Controlled >= 0)
            {
                // Phase 3: switching modes.
                if (Options.SwitchMode == 2) // Directional: switch in stick direction
                {
                    S.Controlled = FindDirectionalSwitch(S.Controlled, cmd.Move);
                }
                else if (Options.SwitchMode == 1) // Manual: cycle through players
                {
                    S.Controlled = FindNextHome(S.Controlled);
                }
                else // Assisted (default): nearest to ball
                {
                    S.Controlled = FindNearestHome(S.Ball.Pos, true);
                }
                S.ControlLock = 1.2f;                 // respect a manual switch briefly
            }
            // Phase 3: Call for ball — nearest teammate makes a run.
            if (cmd.CallForBall && S.Controlled >= 0)
            {
                CallForBall(S.Controlled);
            }
            // Auto-select: the ring must be on a player who can actually affect the ball.
            // Without this, the controlled player stayed on whoever last touched it while
            // the opposition walked past, so pass/tackle buttons appeared dead.
            if (!IsShootout && S.ControlLock <= 0f && S.Controlled >= 0 && S.Controlled < S.Players.Length)
            {
                int best = S.Ball.Owner >= 0 && S.Players[S.Ball.Owner].Team == 0
                    ? S.Ball.Owner                                    // attacking: control the carrier
                    : FindNearestHome(S.Ball.Pos, true);             // defending/loose: closest outfielder
                if (best >= 0 && best != S.Controlled)
                {
                    float dCur = Mx.FlatDist(S.Players[S.Controlled].Pos, S.Ball.Pos);
                    float dBest = Mx.FlatDist(S.Players[best].Pos, S.Ball.Pos);
                    // 6.6: while you are steering your defender, only take him off you
                    // when a team-mate is clearly closer (the ring used to hop every
                    // time someone got 1.6 m nearer, ~18 times a minute). #745: the
                    // wider defensive lanes make 'nearest' flip between lane-owners
                    // more often - hold the ring until a team-mate is clearly closer.
                    bool steering = cmd.Move.LengthSquared() > .09f;
                    float margin = steering ? MathF.Max(6f, dCur * .55f) : 1.6f;
                    if (S.Ball.Owner >= 0 && S.Players[S.Ball.Owner].Team == 0) S.Controlled = best;
                    else if (dBest + margin < dCur)
                    {
                        S.Controlled = best;                                  // hysteresis: no flicker
                        // A deflection can send the ball back the other way at once:
                        // keep the new man for a moment rather than hop straight back.
                        if (steering) S.ControlLock = MathF.Max(S.ControlLock, .7f);
                    }
                }
            }
        }
        else
        {
            // Each networked human may request a player switch on its own team.
            foreach (var kv in netCmds)
                if (kv.Value.Switch && kv.Key >= 0 && kv.Key < S.Players.Length)
                {
                    int next = FindNearestForTeam(S.Players[kv.Key].Team, S.Ball.Pos, true);
                    if (next < 0) continue;
                    if (S.Players[kv.Key].Team == 0) S.Controlled = next;
                    else S.ControlledAway = next;
                }
        }
        var humans = new HashSet<int>();
        if (netCmds != null)
        {
            foreach (int idx in netCmds.Keys)
                if (idx >= 0 && idx < S.Players.Length) humans.Add(idx);
        }
        else if (S.Controlled >= 0 && S.Controlled < S.Players.Length
                 && !(IsShootout && S.ShootoutTakerSide == 1) && !AiPenaltyPending()) humans.Add(S.Controlled);

        PlayerCommand For(int idx)
        {
            if (!humans.Contains(idx)) return PlayerCommand.None;
            if (netCmds != null) return netCmds.TryGetValue(idx, out var c) ? c : PlayerCommand.None;
            return cmd;
        }

        // ---- In-match tactics (A5) ----
        // Wire Tactics into the live engine: mentality, pressing, width and tempo
        // scale the AI.  Everything is normalised so the BALANCED default is
        // exactly 1.0 and the tuned regression suite keeps its numbers.
        var hm = Options.HomeTactics.GetModifiers();
        var am = Options.AwayTactics.GetModifiers();

        // ---- Human intent + AI decisions ----
        foreach (var p in S.Players)
        {
            var mod = p.Team == 0 ? hm : am;
            p.TacticsPressMult = mod.pressMultiplier / 0.9f;
            p.TacticsRunMult = mod.runAggression / 0.85f;
            p.TacticsPassMult = mod.passLength / 1.05f;
            p.TacticsWidthMult = mod.widthMultiplier;
            p.DecisionTimer -= dt;
            p.ActionTimer = MathF.Max(0, p.ActionTimer - dt);
            if (p.ActionTimer <= 0f) p.ActionIntent = "";
            p.PossessionLock = MathF.Max(0, p.PossessionLock - dt);
            p.TackleLock = MathF.Max(0, p.TackleLock - dt);
            // Was never counted down: one skill move per player per match.
            p.SkillTimer = MathF.Max(0, p.SkillTimer - dt);
            if (p.MustPlayBall && S.Ball.Owner != p.Index) ReleaseSetPiece(p);
            p.Dribbling = false;
            p.Sprinting = false;
            if (p.SentOff)
            {
                // Off the pitch, frozen on the touchline: no AI, no human input.
                p.Action = "sentoff";
                p.Pressing = false; p.Shielding = false;
                continue;
            }
            if (!IsActive(p)) { HoldStill(p); continue; }
            PlayerCommand pc = For(p.Index);
            bool human = humans.Contains(p.Index);
            // A human who doesn't take a set piece within 8 s has it taken for him;
            // otherwise an idle player stalls the match (opponents must wait 9.15 m off).
            if ((p.MustPlayBall || p.IsKeeper) && S.Ball.Owner == p.Index) p.RestartHold += dt; else p.RestartHold = 0f;
            if (human && p.MustPlayBall && p.RestartHold > 8f) human = false;
            // #758: the same for your keeper with it in his hands - nobody may challenge him, so left alone he throws it out
            if (human && p.IsKeeper && !p.MustPlayBall && p.RestartHold > KeeperHoldMax) human = false;
            // A pad / key press lasts one fixed tick.  It must NOT wait for the
            // 0.08-0.18 s AI decision timer: that used to silently discard most
            // pass / shoot / tackle presses and made the controller look dead.
            if (human) HumanActions(p, pc);
            else if (S.Ball.Owner < 0 && AiAttackHighBall(p)) continue;
            // A player mid first-touch is busy controlling the ball: re-deciding
            // used to send the receiver running off while the ball rolled past him
            // (about half of all failed AI passes).
            bool trapping = S.Ball.HasPending && S.Ball.PendingKind == 2 && S.Ball.PendingFrom == p.Index;

            if (p.DecisionTimer <= 0 && !trapping)
            {
                p.DecisionTimer = Rng.Range(.08f, .18f);
                Decide(p, pc, human);
            }
            RespectRestartDistance(p);          // AI targets, and the human's assist target
        }

        // ---- Movement ----
        foreach (var p in S.Players)
        {
            if (p.SentOff || !IsActive(p)) continue;
            MovePlayer(p, dt, For(p.Index), humans.Contains(p.Index));
        }

        // #353: challenges in their contact window meet the ball or the man (or miss).
        UpdateTackles(dt);
        // ---- Ball ----
        S.Ball.NoPickup = MathF.Max(0, S.Ball.NoPickup - dt);
        // Phase 0: fire event-synced release/capture at ball_contact time.
        FirePending();
        if (S.Ball.Owner >= 0 && S.Ball.Owner < S.Players.Length)
        {
            var owner = S.Players[S.Ball.Owner];
            // PossessionLock means "this player may not pick the ball up again for a moment"
            // (see TryPossession / AttemptTackle / PassTo / Shoot).  It must NOT release the
            // ball: TryPossession and AttemptTackle both set it when possession is *gained*,
            // so the old `owner.PossessionLock > 0` check dropped the ball on the very next
            // tick and produced an endless "X wins the ball!" scrum with no dribbling,
            // shots or goals.
            if (Mx.FlatDist(owner.Pos, S.Ball.Pos) > 2.2f && !S.Ball.HasPending)
            {
                S.Ball.Owner = -1;
            }
            else
            {
                CarryBall(owner, dt);
                // A carried ball that crosses a line is released so BallPhysics can rule
                // on it this tick: dribbling into the net used to be no goal, and
                // dribbling over the touchline was never out of play.
                // A keeper holding the ball only takes it over his line if he goes over
                // himself (a catch on the line put the held ball 0.4 m behind it: own goal).
                Vector3 lineCheck = owner.IsKeeper ? owner.Pos : S.Ball.Pos;
                if (S.Ball.Owner == owner.Index && !owner.MustPlayBall // a throw-in taker stands behind the line by law
                    && (MathF.Abs(lineCheck.X) > Mx.HalfLength + .02f || MathF.Abs(lineCheck.Z) > Mx.HalfWidth + .2f))
                {
                    S.Ball.Owner = -1;
                    S.Ball.Vel = owner.IsKeeper || owner.MustPlayBall ? owner.Vel : S.Ball.CarryVel;
                    S.Ball.CarryOwner = -1;
                    S.Ball.FreeTime = 0f;
                }
                if (S.Ball.Owner == owner.Index)
                {
                    S.Ball.LastTouch = owner.Index;
                    S.Ball.LastTouchSide = owner.Team;
                    S.Ball.LastTouchPos = S.Ball.Pos;
                }
                S.PossessionTime[owner.Team] += dt;
            }
        }
        if (S.Ball.Owner < 0) { S.Ball.CarryOwner = -1; BallPhysics(dt); }
        // While a first-touch capture is pending, nobody else may steal the ball.
        if (!S.Ball.HasPending) TryPossession(dt);
        EnforceRestartLaws(dt);
        UpdateVar(dt);
        PopulateBaselineContracts();
        ClampAll();
    }

    /// <summary>Net depth behind the goal line at the ground (m); the back slopes up to NetDepthTop under the
    /// crossbar (Sprite Forge sforge.goalnet: 2.0 / 1.0 m, the net the game draws).</summary>
    public const float NetDepth = 2.0f, NetDepthTop = 1.0f;

    /// <summary>Distance (m) behind the goal line of the back netting at height y.</summary>
    public static float NetBackAt(float y) =>
        NetDepthTop + (NetDepth - NetDepthTop) * (1f - Math.Clamp(y / Mx.GoalHeight, 0f, 1f));

    // the back netting's give: the ball sinks into the net on a damped spring (stiffness from the hit speed so
    // the net gives NetGive), then the net pushes it back and it drops
    private float _netOmega;
    private bool _inNetBack;

    /// <summary>After a goal the ball carries on into the net: it flies on, the net (back, sides and roof)
    /// soaks up its pace, and it drops and rolls to rest inside the goal.  No random wobble, so the match's
    /// random stream is the same as before.</summary>
    private void BallInNet(float dt)
    {
        var b = State.Ball;
        if (b.Owner >= 0) return;
        float sx = MathF.Sign(b.Pos.X); if (sx == 0) return;
        ArenaFC.Core.Football.BallTrajectory.Step(ref b.Pos, ref b.Vel, ref b.Spin, ref b.Roll, dt,
            Weather.Raining, Weather.WindX, Weather.WindZ, () => 0f);
        float r = Mx.BallRadius;
        // the back netting slopes from NetDepth at the ground to NetDepthTop under the bar: outward normal (x, y)
        float slope = (NetDepth - NetDepthTop) / Mx.GoalHeight;
        var n = new Vector3(sx, slope, 0) / MathF.Sqrt(1 + slope * slope);
        float depth = MathF.Abs(b.Pos.X) - Mx.HalfLength;                     // behind the line
        float pen = (depth - NetBackAt(b.Pos.Y) + r) / MathF.Sqrt(1 + slope * slope);   // into the netting (m)
        float vn = Vector3.Dot(b.Vel, n);
        State.NetPush = Math.Max(0f, pen);
        if (pen > 0f)
        {
            if (!_inNetBack && vn > 0f)
            {
                // first touch: the net gives more the harder it is hit (12-45 cm), a critically damped spring
                _inNetBack = true;
                State.NetGive = Math.Clamp(vn / 40f, .12f, .45f);
                _netOmega = vn / (MathF.E * State.NetGive);
                State.NetHits++; State.NetHitPos = b.Pos; State.NetHitVel = b.Vel;
                b.Spin *= .3f;
            }
            if (_inNetBack)
            {
                // semi-implicit (stable at any hit speed): v' = (v - w^2 pen dt) / (1 + 2 w dt)
                float vn2 = (vn - _netOmega * _netOmega * pen * dt) / (1f + 2f * _netOmega * dt);
                b.Vel += n * (vn2 - vn);
                var tang = b.Vel - n * Vector3.Dot(b.Vel, n);
                b.Vel -= tang * Math.Min(1f, 6f * dt);                        // the mesh grips the ball
            }
            else if (vn > 0f) b.Vel -= n * vn * 1.1f;                          // a slow ball resting against it
        }
        else _inNetBack = false;
        float line = Mx.HalfLength + .02f, vx = b.Vel.X * sx;
        if (MathF.Abs(b.Pos.X) < line && vx < 0) { b.Pos.X = sx * line; b.Vel.X = sx * -vx * .2f; }
        float side = Mx.GoalHalfWidth - r;
        if (MathF.Abs(b.Pos.Z) > side && b.Vel.Z * MathF.Sign(b.Pos.Z) > 0)
        { b.Pos.Z = MathF.Sign(b.Pos.Z) * side; b.Vel.Z *= -.2f; b.Vel.X *= .7f; }
        float roof = Mx.GoalHeight - r;
        if (b.Pos.Y > roof && b.Vel.Y > 0) { b.Pos.Y = roof; b.Vel.Y *= -.2f; b.Vel.X *= .7f; }
        // #758 (owner, 13 Dec: the ball came to rest in the side-netting corner and looked as if it were outside
        // the goal): the net's skirt lies along the ground bar and curls up to the side netting, so a ball on the
        // ground against it rolls back off towards the middle of the goal rather than sitting tucked in the corner.
        float near = MathF.Abs(b.Pos.Z) - (side - NetSkirt);
        if (near > 0f && b.Pos.Y < r + .05f) b.Vel.Z -= MathF.Sign(b.Pos.Z) * NetSkirtPush * (near / NetSkirt) * dt;
    }

    /// <summary>Width (m) of the side net's skirt on the ground, and the push (m/s^2) at the netting.</summary>
    public const float NetSkirt = .45f, NetSkirtPush = 4f;

    private void AnimateOnly(float dt)
    {
        if (State.Phase == Phase.Goal && _goalSide >= 0 && !IsSkill && !IsTraining && Options.Mode != 3) { GoalCelebrationStep(dt); return; }
        if (WalkingRestart) { DeadBallStep(dt); return; }
        foreach (var p in State.Players)
        {
            p.AnimPhase += dt * (p.Action == "run" ? 8f : 2f);
            p.Vel *= .9f;
            // owner, 14 Dec: after a free kick was given the fouled player stood holding his arms up - his reaction
            // was kept through the stoppage with its clock stopped, so the clip's arms-up pose never ended.  It now
            // runs out and he stands normally while the free kick is set up.
            if (p.Action is "foul" or "fall" or "stumble" && p.ActionTimer > 0f)
            {
                p.ActionTimer = MathF.Max(0f, p.ActionTimer - dt);
                if (p.ActionTimer <= 0f) { p.Action = "idle"; p.ActionTimer = 0f; }
            }
        }
    }

    /// <summary>#758 (owner, 23 Dec: "the throw in doesn't look great"): the taker used to stand still for a second and
    /// then appear at the ball, up to 12 m away, in one frame, while everyone else froze.  Now he runs to it and the
    /// rest jog into their places; the restart waits this long for him at most (s).</summary>
    public const float RestartWait = 4f;
    private bool WalkingRestart => State.Phase is Phase.ThrowIn or Phase.Corner or Phase.GoalKick or Phase.FreeKick
                                   && !IsSkill && !IsTraining && !IsShootout;

    private bool RestartTakerThere()
    {
        if (!WalkingRestart) return true;
        int t = RestartTaker(State.RestartSide, State.Phase, RestartSpot(State.RestartPos, State.Phase));
        return t < 0 || Mx.FlatDist(State.Players[t].Pos, TakerSpot(State.RestartSide, State.Phase, RestartSpot(State.RestartPos, State.Phase))) < .25f;
    }

    /// <summary>Where the man taking the current restart stands.</summary>
    public Vector3 RestartTakerSpot() => TakerSpot(State.RestartSide, State.Phase, RestartSpot(State.RestartPos, State.Phase));

    private static Vector3 RestartSpot(Vector3 pos, Phase phase)
    {
        // A throw-in is taken from the touchline itself, not a metre inside it.
        float zLimit = phase == Phase.ThrowIn ? Mx.HalfWidth - .1f : Mx.HalfWidth - 1f;
        return new Vector3(Mx.Clamp(pos.X, -Mx.HalfLength + 1f, Mx.HalfLength - 1f), Mx.BallRadius, Mx.Clamp(pos.Z, -zLimit, zLimit));
    }

    private Vector3 TakerSpot(int side, Phase phase, Vector3 ball) => phase == Phase.ThrowIn
        ? new Vector3(ball.X, 0, MathF.Sign(ball.Z) * (Mx.HalfWidth + .35f))      // feet behind the line
        : new Vector3(ball.X - SideSign(side) * .8f, 0, ball.Z);

    /// <summary>Who takes it: the keeper a goal kick (#758: an outfield player used to), otherwise the nearest man.</summary>
    private int RestartTaker(int side, Phase phase, Vector3 ball)
    {
        int gk = side * Options.TeamSize;
        if (phase == Phase.GoalKick && !IsSkill && !IsTraining && State.Players[gk].IsKeeper && !State.Players[gk].SentOff) return gk;
        int best = -1; float bd = float.MaxValue;
        for (int i = 0; i < Options.TeamSize; i++)
        {
            var p = State.Players[gk + i];
            if (p.SentOff || (p.IsKeeper && phase != Phase.Penalty)) continue;
            float d = Mx.FlatDist2(p.Pos, ball);
            if (d < bd) { bd = d; best = p.Index; }
        }
        return best;
    }

    private void DeadBallStep(float dt)
    {
        var S = State;
        Vector3 ball = RestartSpot(S.RestartPos, S.Phase);
        int taker = RestartTaker(S.RestartSide, S.Phase, ball);
        float keepOff = S.Phase == Phase.ThrowIn ? 3f : 10f;
        foreach (var p in S.Players)
        {
            if (p.Action is "foul" or "fall" or "stumble" && p.ActionTimer > 0f && p.Index != taker)
            {   // (owner, 14 Dec: his reaction runs out and he stands up)
                p.ActionTimer = MathF.Max(0f, p.ActionTimer - dt);
                if (p.ActionTimer <= 0f) { p.Action = "idle"; p.ActionTimer = 0f; }
                p.Vel *= .9f; p.AnimPhase += dt * 2f;
                continue;
            }
            Vector3 to; float speed, stopAt;
            if (p.Index == taker) { to = TakerSpot(S.RestartSide, S.Phase, ball); speed = 6.5f; stopAt = .1f; }
            else if (!IsActive(p)) { p.Vel *= .9f; p.AnimPhase += dt * 2f; continue; }
            else
            {
                to = p.IsKeeper ? OwnGoalPos(p.Team) + new Vector3(SideSign(p.Team) * 2.5f, 0, 0) : FormationPosition(p, SideSign(p.Team), ball);
                if (p.Team != S.RestartSide && Mx.FlatDist(to, ball) < keepOff) to = OutsideCircle(ball, to, keepOff);
                speed = Mx.FlatDist(p.Pos, to) > 8f ? 4.2f : 2.2f; stopAt = 1.2f;
            }
            Vector3 rel = Mx.Flat(to - p.Pos); float d = rel.Length();
            float want = d <= stopAt ? 0f : MathF.Min(speed, MathF.Sqrt(2f * 6f * (d - stopAt)) + .15f);
            p.Vel = Mx.MoveTowards(Mx.Flat(p.Vel), d > 1e-4f ? rel / d * want : Vector3.Zero, 9f * dt);
            // nobody stands inside a team-mate while he waits
            foreach (var q in S.Players)
            {
                if (q.Index == p.Index || q.SentOff || p.Index == taker) continue;
                Vector3 gap = Mx.Flat(p.Pos - q.Pos); float g = gap.Length();
                if (g < .9f) p.Pos += (g > .01f ? gap / g : new Vector3(0, 0, p.Index < q.Index ? -1f : 1f)) * MathF.Min(.9f - g, 1.5f * dt);
            }
            p.Pos += p.Vel * dt; p.Pos.Y = 0f;
            float v = p.Vel.Length();
            Vector3 face = v > .6f ? p.Vel / v
                : p.Index == taker && S.Phase == Phase.ThrowIn ? new Vector3(0, 0, -MathF.Sign(ball.Z)) : Mx.FlatDir(p.Pos, ball);
            if (face.LengthSquared() > .01f) p.Facing = Mx.Norm(Mx.Lerp(p.Facing, face, MathF.Min(1f, dt * 8f)));
            p.Action = v > .4f ? "run" : "idle"; p.ActionTimer = 0f; p.Sprinting = false; p.Target = to;
            p.AnimPhase += dt * (v > 1.2f ? 8f : 2f);
        }
    }

    // #758 (owner, 13 Dec: scorers celebrated behind the goal line, frozen wherever the shot left them).
    // Now, as in eFootball / FC: the scorer wheels away to a spot inside the pitch towards the corner flag,
    // team-mates within 30 m run in to him, and anyone left past a goal line walks back onto the pitch.
    private int _goalSide = -1, _celebrant = -1;
    /// <summary>The player taking the goal celebration while it runs, else -1 (the broadcast camera goes to him).</summary>
    public int Celebrant => State.Phase == Phase.Goal && _goalSide >= 0 ? _celebrant : -1;
    private Vector3 _celebSpot;
    public const float CelebrationRun = 6.0f, CelebrationJoin = 6.8f, CelebrationWalkBack = 2.0f;

    /// <summary>Where the scorer runs to: about 12 m from where he scored, towards the corner flag on his
    /// side, kept 2.5 m inside the goal line and 3 m inside the touchline.</summary>
    public static Vector3 CelebrationSpot(Vector3 from, int attack)
    {
        float cx = attack * (Mx.HalfLength - 6f), cz = (from.Z >= 0 ? 1 : -1) * (Mx.HalfWidth - 3f);
        var to = new Vector3(cx, 0, cz) - new Vector3(from.X, 0, from.Z);
        float d = to.Length();
        var spot = d > 12f ? new Vector3(from.X, 0, from.Z) + to / d * 12f : new Vector3(cx, 0, cz);
        spot.X = Mx.Clamp(spot.X, -(Mx.HalfLength - 2.5f), Mx.HalfLength - 2.5f);
        spot.Z = Mx.Clamp(spot.Z, -(Mx.HalfWidth - 3f), Mx.HalfWidth - 3f);
        return spot;
    }

    private void StartCelebration(int side)
    {
        _goalSide = side;
        int attack = SideSign(side);
        var S = State;
        _celebrant = S.GoalScorer >= 0 && S.Players[S.GoalScorer].Team == side ? S.GoalScorer : -1;
        if (_celebrant < 0)
        {   // own goal: the attacker nearest the ball takes the celebration
            float bd = float.MaxValue;
            foreach (var p in S.Players)
                if (p.Team == side && !p.IsKeeper && IsActive(p) && Mx.FlatDist2(p.Pos, S.Ball.Pos) < bd) { bd = Mx.FlatDist2(p.Pos, S.Ball.Pos); _celebrant = p.Index; }
        }
        if (_celebrant < 0) return;
        // #758 (owner, 13 Dec): the celebration fits the goal - CelebrationDirector scores the options
        var star = S.Players[_celebrant];
        var from = S.GoalScorer == _celebrant && Mx.FlatDist(_lastShotFrom, star.Pos) < 40f ? _lastShotFrom : star.Pos;
        Celebration = CelebrationDirector.Plan(new CelebrationContext(from, S.Ball.Pos, attack, FansSideOf(side),
            S.Clock / 60f, 2f * Options.HalfMinutes, S.Score[side], S.Score[1 - side], _celebrant * 31 + S.Score[0] + S.Score[1]));
        _celebSpot = Celebration.Value.Run == ArenaFC.Core.CelebrationRun.BackToCentre ? Vector3.Zero : Celebration.Value.Spot;
        _celebFinished = false;
        S.PhaseTimer = Celebration.Value.Duration;
    }

    /// <summary>The goal celebration being played (null outside one) - QA and the camera.</summary>
    public CelebrationPlan? Celebration { get; private set; }
    private bool _celebFinished;

    /// <summary>Which touchline a team's supporters fill: the home side's along +Z (the main stand), the visitors'
    /// along -Z.</summary>
    public static int FansSideOf(int team) => team == 0 ? 1 : -1;

    private void GoalCelebrationStep(float dt)
    {
        var S = State;
        var star = _celebrant >= 0 ? S.Players[_celebrant] : null;
        int ring = 0;
        foreach (var p in S.Players)
        {
            Vector3? target = null; float speed = 0f, stopAt = .3f;
            bool active = IsActive(p);
            var plan = Celebration;
            bool backToCentre = plan?.Run == ArenaFC.Core.CelebrationRun.BackToCentre;
            if (active && star != null && p == star) { target = _celebSpot; speed = CelebrationRun; }
            else if (active && star != null && !backToCentre && p.Team == _goalSide && !p.IsKeeper && Mx.FlatDist2(p.Pos, star.Pos) < 30f * 30f)
            {   // a loose ring round the scorer, one slot each - a tight one when they pile on
                float a = 2.4f * ring++;
                float rr = plan?.PileOn == true ? .55f + .15f * (ring % 3) : 1.6f;
                target = star.Pos + new Vector3(MathF.Cos(a), 0, MathF.Sin(a)) * rr; speed = CelebrationJoin; stopAt = plan?.PileOn == true ? .25f : .5f;
            }
            if (MathF.Abs(p.Pos.X) > Mx.HalfLength - .3f && (target == null || MathF.Abs(target.Value.X) > Mx.HalfLength - .3f))
            {   // nobody stays in the net or behind the goal line
                target = new Vector3(MathF.Sign(p.Pos.X) * (Mx.HalfLength - 1.5f), 0, p.Pos.Z); speed = MathF.Max(speed, CelebrationWalkBack);
            }
            if (target is not { } t)
            {
                p.AnimPhase += dt * (p.Action == "run" ? 8f : 2f);
                p.Vel *= .9f;
                continue;
            }
            var to = new Vector3(t.X - p.Pos.X, 0, t.Z - p.Pos.Z);
            float d = to.Length();
            // arrive: slow over the last couple of metres rather than stop dead
            float want = d <= stopAt ? 0f : MathF.Min(speed, MathF.Sqrt(2f * 7f * MathF.Max(0f, d - stopAt)));
            var targetVel = d > 1e-4f ? to / d * want : Vector3.Zero;
            p.Vel = Mx.MoveTowards(Mx.Flat(p.Vel), targetVel, 9f * dt);
            p.Pos += p.Vel * dt; p.Pos.Y = 0f;
            float v = p.Vel.Length();
            if (v > .3f) p.Facing = p.Vel / v;
            else if (star != null && p != star) { var f = Mx.Flat(star.Pos - p.Pos); if (f.LengthSquared() > .01f) p.Facing = Mx.Norm(f); }
            // running to the spot is a run; on arrival the scorer and those with him celebrate
            if (v > 1.2f) { if (p.Action != "run") { p.Action = "run"; p.ActionTimer = 0f; } }
            else if (backToCentre) { if (p.Action != "idle") SetAction(p, "idle", .5f, 0f); }
            else if (p == star && !_celebFinished && plan is { } pl)
            {   // he gets there: the planned finish (on his knees / on the ground for a big goal), then he celebrates
                _celebFinished = true;
                SetAction(p, pl.Finish, pl.Finish == "slide" ? 1.2f : MathF.Max(.8f, S.PhaseTimer), .5f);
            }
            else if (p == star && p.Action == "slide" && (p.ActionTimer = MathF.Max(0f, p.ActionTimer - dt)) > 0f) { }
            else if (p.Team == _goalSide && !p.Action.StartsWith("celebrate"))
                SetAction(p, plan?.PileOn == true && p != star ? "celebrate_jump" : "celebrate", MathF.Max(.8f, S.PhaseTimer), .5f);
            p.AnimPhase += dt * (v > 1.2f ? 8f : 2f);
        }
    }

    private string ScoreText() => $"{ShortFor(0)} {State.Score[0]} - {State.Score[1]} {ShortFor(1)}";

    private void KickoffPass(int from)
    {
        int team = from / Options.TeamSize;
        int mate = FindBestPassTarget(State.Players[from], false);
        if (mate < 0) return;
        PassTo(State.Players[from], State.Players[mate], 10f, false);
    }

    /// <summary>One-shot human actions, evaluated EVERY fixed tick.  Keeping these
    /// inside Decide() meant they were sampled only every 0.08-0.18 s, so a normal
    /// button tap was usually lost.  Continuous states live here too so shield /
    /// dribble do not flicker with the AI decision clock.</summary>
    private void HumanActions(PlayerState p, PlayerCommand cmd)
    {
        if (cmd.Punch || cmd.Headbutt) { ViolentConduct(p, cmd.Headbutt); return; }
        RecordTouchIntent(p, cmd);
        // First-time header / volley: shoot (at goal) or pass as a high ball
        // arrives - also cancels a control touch that had already started.
        if ((cmd.Shoot || cmd.Pass) && State.Ball.Owner != p.Index)
        {
            var bb = State.Ball;
            bool capturing = bb.HasPending && bb.PendingKind == 2 && bb.PendingFrom == p.Index;
            if (capturing) { bb.HasPending = false; bb.PendingKind = 0; bb.PendingFrom = -1; }
            if (capturing || CanStrikeInAir(p))
            {
                if (bb.Pos.Y > .5f || capturing) { FirstTimeStrike(p, cmd.Shoot, MathF.Max(.3f, cmd.Charge), cmd.Move); return; }
            }
        }
        var S = State;
        var ball = S.Ball;
        bool owner = ball.Owner == p.Index;
        // Close control must be reachable even if the pad's LT/L3 is awkward:
        // a carrier moving the stick gently is automatically in close control,
        // while an explicit dribble/shield button still forces it at any speed.
        // This is the "safety / protect the ball" behaviour in the target clip.
        float moveMag = MathF.Sqrt(cmd.Move.X * cmd.Move.X + cmd.Move.Y * cmd.Move.Y);
        bool assistedCloseControl = owner && moveMag > .05f && moveMag < .60f && p.Stamina > .12f;
        bool closeControl = cmd.Dribble || cmd.Shield || assistedCloseControl;
        p.Shielding = owner && closeControl && p.Stamina > .12f;
        p.Dribbling = owner && closeControl && p.Stamina > .08f;
        if (owner)
        {
            // M10: Skill moves — stick gesture triggers animation + evade.
            if (cmd.Skill != SkillMove.None && p.SkillTimer <= 0f)
            {
                var nearestOpp = NearestOpponent(p, out float oppDist);
                float chance = SkillMoves.SuccessChance(cmd.Skill, p.Spec.Pace, oppDist);
                if (IsTraining) chance = 1f; // the training ground teaches the input, not the odds
                if (Rng.Next() < chance)
                {
                    // v11.42: play one of the input's family of moves (the training ground teaches the input itself).
                    var played = IsTraining ? cmd.Skill : SkillMoves.Variant(cmd.Skill, Rng.Next());
                    p.CurrentSkill = played;
                    p.SkillTimer = SkillMoves.Duration(played);
                    SetAction(p, SkillMoves.ClipName(played), p.SkillTimer, 0.5f);
                    // Evade: burst away from opponent
                    if (nearestOpp != null)
                    {
                        Vector3 away = Mx.Flat(p.Pos - nearestOpp.Pos);
                        p.Vel += Mx.Norm(away) * 2.5f;
                    }
                    Add(EventKind.Info, $"{p.Spec.DisplayName} pulls off a {SkillMoves.DisplayName(played)}!");
                }
                else
                {
                    p.SkillTimer = .35f;
                    Add(EventKind.Info, $"{p.Spec.DisplayName} fluffs the {SkillMoves.DisplayName(cmd.Skill)}.");
                }
                return;
            }
            if (cmd.Shoot) { Shoot(p, MathF.Max(.25f, cmd.Charge), false, cmd.ShotStyle, cmd.Move); return; }
            if (cmd.Pass) { int t = FindBestPassTarget(p, false, false, cmd.Move); if (t >= 0) PassTo(p, S.Players[t], 13f, false); return; }
            // Phase 3: Through ball weight — charge affects power (hold longer = heavier through ball).
            if (cmd.Through)
            {
                int t = FindBestPassTarget(p, true, false, cmd.Move);
                if (t >= 0)
                {
                    float throughPower = Mx.Lerp(12f, 22f, MathF.Max(0.2f, cmd.Charge));
                    PassTo(p, S.Players[t], throughPower, true);
                }
                return;
            }
            if (IsCornerKick(p) && (cmd.Lob || cmd.Through)) { CornerDelivery(p, CornerAim(p, cmd.Move)); return; }
            if (cmd.Lob) { int t = FindBestPassTarget(p, true, true, cmd.Move); if (t >= 0) PassTo(p, S.Players[t], 20f, true, true); return; }
        }
        else
        {
            // FC: the shoot button (X / Square) without the ball is a slide tackle,
            // unless the ball is loose at his feet (then it is a first-time strike).
            bool looseNear = ball.Owner < 0 && (Mx.FlatDist(p.Pos, ball.Pos) < 2.2f || ball.PassReceiver == p.Index
                             || (ball.LastTouchSide == p.Team && Mx.FlatDist(p.Pos, ball.Pos) < 10f));   // our ball coming to him
            if (cmd.ShootPress && !looseNear && p.TackleLock <= 0f && !p.IsKeeper) { AttemptSlide(p); return; }
            if (cmd.Slide && p.TackleLock <= 0f) { AttemptSlide(p); return; }
            if (cmd.Tackle && p.TackleLock <= 0f) { AttemptTackle(p, false, cmd.Sprint); return; }
        }
        // First touch: pass / shoot a loose ball before possession is registered.
        if (ball.Owner < 0 && Mx.FlatDist(p.Pos, ball.Pos) < 1.6f && ball.Pos.Y < 1.6f)
        {
            if (cmd.Shoot) { Shoot(p, MathF.Max(.25f, cmd.Charge), true, cmd.ShotStyle, cmd.Move); return; }
            if (cmd.Pass) { int t = FindBestPassTarget(p, false, false, cmd.Move); if (t >= 0) PassTo(p, S.Players[t], 13f, false); return; }
            if (cmd.Through) { int t = FindBestPassTarget(p, true, false, cmd.Move); if (t >= 0) PassTo(p, S.Players[t], 17f, true); return; }
            if (cmd.Lob) { int t = FindBestPassTarget(p, true, true, cmd.Move); if (t >= 0) PassTo(p, S.Players[t], 20f, true, true); return; }
        }
        // Phase 3: Header clearance — defender heads aerial ball.
        if (ball.Pos.Y > 0.8f && ball.Pos.Y < 2.5f && ball.Owner < 0
            && Mx.FlatDist(p.Pos, ball.Pos) < 1.5f && p.TackleLock <= 0f
            && p.PossessionLock <= 0f && ball.NoPickup <= 0f       // not the ball he has just struck
            && !p.IsKeeper && p.Spec.Defending > 0.5f)
        {
            HeaderClearance(p);
            return;
        }
        // Shoulder charge: sprinting into a carrier without pressing tackle still
        // contests possession, so "use your power to dispossess" has an effect.
        if (cmd.Sprint && !cmd.Tackle && !cmd.Slide && ball.Owner >= 0
            && ball.Owner < S.Players.Length && p.TackleLock <= 0f && p.Stamina > .2f)
        {
            var carrier = S.Players[ball.Owner];
            if (carrier.Team != p.Team && Mx.FlatDist(p.Pos, carrier.Pos) < 1.7f)
                AttemptTackle(p, false, true);
        }
        // Jockey: hold LT (X key) without the ball while they have it - face up
        // the carrier, shorter steps, better-timed tackles (was AI-only).
        p.JockeyState = 0;
        if (ball.Owner >= 0 && ball.Owner < S.Players.Length && S.Players[ball.Owner].Team != p.Team
            && (cmd.Dribble || cmd.Shield))
        {
            var c = S.Players[ball.Owner];
            p.JockeyState = Mx.FlatDist(p.Pos, c.Pos) < 3.5f ? 2 : 1;
            p.Facing = Mx.FlatDir(p.Pos, c.Pos);
        }
    }

    private void Decide(PlayerState p, PlayerCommand cmd, bool human)
    {
        var S = State;
        var ball = S.Ball;
        int attack = SideSign(p.Team);
        bool ourBall = ball.Owner >= 0 && S.Players[ball.Owner].Team == p.Team;
        Vector3 goal = GoalPos(p.Team);
        bool keeper = p.IsKeeper;

        if (human)
        {
            // Active stick input always wins.  With the stick released we no longer
            // auto-run toward goal / formation, BUT when the opposition has the ball
            // the selected defender still shadows the carrier so the game keeps its
            // defensive pressure instead of leaving one player frozen.
            bool humanDefending = ball.Owner >= 0 && ball.Owner < S.Players.Length
                                  && S.Players[ball.Owner].Team != p.Team;
            if (cmd.Move.LengthSquared() > .01f)
            {
                p.Target = p.Pos + new Vector3(cmd.Move.X, 0, cmd.Move.Y) * 3f;
                p.Pressing = humanDefending;
                if (p.ActionTimer <= 0f) p.Action = "run";
            }
            else if (p.ActionTimer > 0f && (p.Action == "tackle" || p.Action == "slide"))
            {
                // A standing/slide challenge sets a short lunge target in
                // AttemptTackle().  Do not immediately cancel it with an idle
                // target: that made B / RB+B look like it did nothing.
                p.Pressing = true;
            }
            else if (humanDefending && S.ControlLock <= 0f)
            {
                var carrier = S.Players[ball.Owner];
                // A5: Tactics-based pressing — mentality and pressing intensity affect AI.
                float pressDist = 1.1f * p.TacticsPressMult;
                p.Target = carrier.Pos + Mx.FlatDir(carrier.Pos, GoalPos(carrier.Team)) * pressDist;
                p.Pressing = true;
                if (p.ActionTimer <= 0f) p.Action = "run";
            }
            else
            {
                p.Target = p.Pos;
                p.Pressing = false;
                if (p.ActionTimer <= 0f) p.Action = "idle";
            }
            return;
        }
        p.Shielding = false;

        // --- Positional target (AI only) ---
        Vector3 slotPos = FormationPosition(p, attack, ball.Pos);
        if (keeper && ball.Owner == p.Index && !p.MustPlayBall)
        {
            // Ball in hand: step out to the edge of his area and distribute.  He used
            // to keep walking back to his line holding it and carry it over (most AI
            // goals were these own goals).
            Vector3 own = OwnGoalPos(p.Team);
            float outX = own.X + MathF.Sign(-own.X) * 9f;
            p.Target = new Vector3(outX, 0, Mx.Clamp(p.Pos.Z, -12f, 12f));
            p.Pressing = false;
            if (p.ActionTimer <= 0f) p.Action = "run";
            if (p.PossessionLock <= 0f && p.ActionTimer <= 0f && Rng.Next() < .09f)
            {
                // #758: he looks before he lets it go.  He used to release at random whoever stood in front of him: 72%
                // of releases had an opponent within 3 m and a quarter of all goals came within 8 s of one.
                bool late = p.RestartHold > KeeperHoldMax;
                bool punt = Rng.Next() < .35f;
                int t = FindBestPassTarget(p, false, longPass: punt);
                if (t < 0) t = FindBestPassTarget(p, false);
                // (a ball over 22 m goes over the lane, not along it; and he does not wait more than 2 s for a perfect one)
                bool laneOk = !LastPassTargetBlocked || (t >= 0 && Mx.FlatDist(p.Pos, S.Players[t].Pos) > 22f) || p.RestartHold > 2f;
                if (t >= 0 && (late || (laneOk && ReleaseClear(p, S.Players[t].Pos)))) PassTo(p, S.Players[t], punt ? 24f : 15f, false);
                else if (p.RestartHold > KeeperHoldMax + 1f) GroundClearance(p);     // nobody to find: get rid of it
            }
            return;
        }
        if (keeper && !(ball.Owner == p.Index && p.MustPlayBall))      // (his own goal kick is a set piece, below)
        {
            float gx = OwnGoalPos(p.Team).X;
            // Phase 2.6: angle-cutting — position on the line from ball to
            // goal centre, not just tracking ball Z.  Rush when the ball is
            // close and loose (1v1 positioning).
            Vector3 goalCentre = OwnGoalPos(p.Team);
            Vector3 ballToGoal = Mx.FlatDir(ball.Pos, goalCentre);
            float distToGoal = Mx.FlatDist(ball.Pos, goalCentre);
            // Angle-cut: step toward the ball along the ball->goal line.
            float cutDist = Mx.Clamp((distToGoal - 6f) * .12f, 0f, 2.5f);
            // Sweeper-keeper: with the ball far away he stands well off his line
            // behind his defence (real keepers sit ~20 m behind the back line).
            if (distToGoal > 25f) cutDist = MathF.Max(cutDist, Mx.Clamp((distToGoal - 25f) * .40f, 0f, 16f));
            Vector3 cutPos = goalCentre - ballToGoal * cutDist;
            // Priority 3: angle cover + line depth from GkHeuristics.
            Vector3 gkPos = GkHeuristics.DesiredPosition(goalCentre, Mx.GoalHalfWidth, ball.Pos);
            float tx = (gkPos.X + cutPos.X) * 0.5f;
            float tz = Mx.Clamp(gkPos.Z, -Mx.GoalHalfWidth * .92f, Mx.GoalHalfWidth * .92f);
            // 2.5: on the computer's shootout kicks the human picks the dive.
            bool humanKeeper = (IsShootout || !Options.AwayHuman) && S.ShootoutTakerSide == 1 && p.Team == 0 && S.ShootoutShotTaken;
            // He goes as the ball is struck, not during the wind-up (the taker reads an
            // early keeper and puts it the other way).
            if (humanKeeper) { tz = S.ShootoutDive * Mx.GoalHalfWidth * .8f; tx = gx + MathF.Sign(-gx) * .4f; }
            // Rush: if the ball is loose and close, charge it (1v1).
            bool rush = ball.Owner < 0 && distToGoal < 8f && Mx.FlatDist(p.Pos, ball.Pos) < 6f;
            if (humanKeeper) rush = false;   // he has committed to the dive you picked
            // 1v1: an opponent carrying the ball in on goal with no defender left
            // between him and the goal.  The keeper comes off his line to narrow the
            // angle and, once close, goes down at the attacker's feet.
            bool oneOnOne = false;
            // A set piece against him (penalty, free kick): he holds his line - at a
            // penalty the Law says so, and nobody rushes a dead ball.
            bool setPieceAgainst = ball.Owner >= 0 && S.Players[ball.Owner].MustPlayBall && S.Players[ball.Owner].Team != p.Team;
            if (setPieceAgainst && distToGoal < 13f)
            {
                tx = gx + MathF.Sign(-gx) * .3f;
                // Set on the line for a penalty (Sprite Forge keeper_penalty_set clip).
                if (AtPenaltySpot(S.RestartPos) && p.ActionTimer <= 0f) SetAction(p, "keeper_penalty_set", .5f, 1f);
            }
            if (!setPieceAgainst && ball.Owner >= 0 && S.Players[ball.Owner].Team != p.Team && distToGoal < 20f
                && MathF.Abs(ball.Pos.Z) < 18f)
            {
                oneOnOne = true;
                foreach (var q in S.Players)
                {
                    if (q.Team != p.Team || q.IsKeeper || q.SentOff) continue;
                    float qd = Mx.FlatDist(q.Pos, goalCentre);
                    if (qd < distToGoal - 1f && Mx.FlatDist(q.Pos, ball.Pos) < distToGoal) { oneOnOne = false; break; }
                }
            }
            if (oneOnOne)
            {
                var carrier1 = S.Players[ball.Owner];
                float outDist = Mx.Clamp((distToGoal - 2.5f) * .72f, 1.5f, 11f);
                p.Target = goalCentre - ballToGoal * outDist;
                p.Pressing = true;
                if (p.ActionTimer <= 0f) p.Action = "run";
                if (Mx.FlatDist(p.Pos, carrier1.Pos) < 1.9f && p.TackleLock <= 0f && p.ActionTimer <= 0f)
                {
                    p.TackleLock = 1.1f;
                    SetAction(p, "dive", .65f, .45f);
                    float smother = Mx.Clamp(.42f + p.Spec.Defending * .25f - carrier1.Spec.Pace * .10f, .25f, .7f);
                    if (Rng.Next() < smother)
                    {
                        ball.HasPending = false; ball.PendingKind = 0; ball.PendingFrom = -1;
                        ball.Owner = p.Index;
                        ball.Vel = Vector3.Zero;
                        p.PossessionLock = .2f;
                        carrier1.PossessionLock = .5f;
                        Add(EventKind.Save, $"{p.Spec.DisplayName} smothers it at {carrier1.Spec.DisplayName}'s feet!");
                    }
                }
                return;
            }
            if (rush)
            {
                p.Target = ball.Pos;
                p.Pressing = true;
            }
            else
            {
                p.Target = new Vector3(tx, 0, tz);
                p.Pressing = false;
            }
            if (p.ActionTimer <= 0f) p.Action = "idle";
            float danger = Mx.FlatDist(ball.Pos, OwnGoalPos(p.Team));
            // Shot stopping: read the ball's line and get across to where it will
            // cross his own line, rather than towards where the ball is now.  Shots
            // from 18 m+ went in 36% of the time (real: ~4-6%) because he only moved
            // once the ball was inside 13 m, and then at the ball, not its path.
            if (!humanKeeper && ball.Owner < 0 && TryClaimPoint(p, out Vector3 claim))
            {
                p.Target = claim; p.Pressing = true; p.Action = "run";
                return;
            }
            if (!humanKeeper && ball.Owner < 0 && !ball.HasPending && TryShotCrossing(p, out Vector3 cross, out float tCross))
            {
                // #354: he cannot move before he has read the shot (his reaction delay);
                // he used to start across to the predicted crossing point the instant the
                // ball was struck.  After that he gets across as fast as he can, and the
                // dive covers the rest (KeeperModel.Judge).
                float react = KeeperModel.ReactionDelay(p.Spec.Goalkeeping, Mx.Flat(p.Vel).Length() < 2.2f, 0f, false);
                p.Target = ball.FreeTime < react ? p.Pos : new Vector3(cross.X, 0, cross.Z);
                float lateral = MathF.Abs(cross.Z - p.Pos.Z);
                if (tCross < .55f && lateral > .6f && (p.ActionTimer <= 0 || p.Action == "keeper_penalty_set"))
                    SetAction(p, "dive", .65f, .50f);
                return;
            }
            if (danger < 13f && ball.Owner < 0 && ball.Vel.Length() > 12f
                && (humanKeeper || GkHeuristics.ShouldDive(p.Pos, ball.Pos, ball.Vel))
                && (p.ActionTimer <= 0 || p.Action == "keeper_penalty_set"))
            {
                SetAction(p, "dive", .65f, .50f);
                p.Target += humanKeeper ? new Vector3(0, 0, S.ShootoutDive * 2.2f) : Mx.FlatDir(p.Pos, ball.Pos) * 1.6f;
            }
            return;
        }

        if (ball.Owner == p.Index)
        {
            // Dribble toward goal, evade the nearest opponent.
            Vector3 dir = Mx.FlatDir(p.Pos, goal);
            // A wide player in the opposition half goes down the line to cross
            // rather than cutting straight for goal (carriers spent 0.5% of their
            // time in the crossing zone, so there were ~3 crosses a match, real ~35).
            if (!human && MathF.Abs(p.Pos.Z) > Mx.HalfWidth * .42f && p.Pos.X * attack > -5f
                && MathF.Abs(goal.X - p.Pos.X) > 9f)
                dir = Mx.Norm(new Vector3(attack, 0, -MathF.Sign(p.Pos.Z) * .10f));
            var press = NearestOpponent(p, out float pd);
            if (press != null && pd < 4f)
                dir = Mx.Norm(dir * .75f + Mx.FlatDir(press.Pos, p.Pos) * .55f + new Vector3(0, 0, Mx.Clamp(-press.Pos.Z * .04f, -.5f, .5f)));
            if (p.MustPlayBall)
            {
                p.Target = p.Pos;
                if (p.ActionTimer <= 0f) p.Action = "idle";
            }
            else
            {
                p.Target = p.Pos + dir * 4f;
                if (p.ActionTimer <= 0f) p.Action = "run";
            }
            if (!human)
            {
                // Set piece: play it.  A direct free kick in range is a shot; anything
                // else is a pass (long balls allowed), taken within about a second.
                if (p.MustPlayBall)
                {
                    // The shootout (and a computer penalty against you) strikes the kick after the run-up.
                    if (IsShootout || (p.Team == 1 && !Options.AwayHuman && AtPenaltySpot(S.RestartPos))) return;
                    float dg = Mx.FlatDist(p.Pos, goal);
                    bool throwIn = IsThrowInHold(p);
                    // 7.2: a corner is delivered into the box (near post, penalty spot,
                    // far post) or, now and then, played short.
                    if (IsCornerKick(p) && p.RestartHold > .8f && Rng.Next() < .2f)
                    {
                        if (Rng.Next() < .22f)
                        {
                            PlayerState? sh = null; float sd = 14f;
                            foreach (var q in S.Players)
                                if (q.Team == p.Team && q.Index != p.Index && !q.IsKeeper && !q.SentOff && Mx.FlatDist(q.Pos, p.Pos) < sd)
                                { sd = Mx.FlatDist(q.Pos, p.Pos); sh = q; }
                            if (sh != null) { PassTo(p, sh, 10f, false); return; }
                        }
                        float pick = Rng.Next();
                        CornerDelivery(p, pick < .4f ? -1f : pick < .7f ? 0f : 1f);
                        return;
                    }
                    if (IsCornerKick(p)) return;
                    if (!throwIn && dg < 28f && MathF.Abs(p.Pos.Z) < 18f && XgFrom(p.Pos, p.Team, false) > .03f && Rng.Next() < .5f)
                    { Shoot(p, Rng.Range(.62f, .9f)); return; }
                    if (Rng.Next() < .14f)
                    {
                        int t = FindBestPassTarget(p, false, longPass: !throwIn && Rng.Next() < .35f);
                        if (t < 0) t = FindBestPassTarget(p, false);
                        if (t >= 0 && (!throwIn || Mx.FlatDist(p.Pos, S.Players[t].Pos) < 25f))
                        { PassTo(p, S.Players[t], throwIn ? 11f : 14f, false); return; }
                    }
                    // Nobody in range after a few seconds (5-a-side, everyone upfield):
                    // play it to the nearest team-mate rather than stand there forever.
                    if (p.RestartHold > 3f)
                    {
                        PlayerState? near = null; float nd = float.MaxValue;
                        foreach (var q in S.Players)
                        {
                            if (q.Team != p.Team || q.Index == p.Index || q.SentOff) continue;
                            float qd = Mx.FlatDist(p.Pos, q.Pos);
                            if (qd < nd) { nd = qd; near = q; }
                        }
                        if (near != null) { PassTo(p, near, throwIn ? 11f : 14f, false); return; }
                    }
                    return;
                }
                // Wide in the final third with a team-mate in the box: cross it.
                if (AiCross(p)) return;
                // Shoot when the chance is good: xG of this position, a lower bar under
                // pressure, and the odd speculative long shot.  The old rule (2% per
                // decision inside 26 m) produced ~2 shots a match.
                float distGoal = Mx.FlatDist(p.Pos, goal);
                bool pressed = press != null && pd < 2.6f;
                float xgHere = XgFrom(p.Pos, p.Team, press == null || pd > 8f);
                // Real teams shoot at ~0.10 xG on average and take plenty of
                // 0.03-0.06 chances; the old bar (0.085 / 0.055) left 3.7 shots
                // from ~12 final-third entries a match.
                // (bars lowered again once keepers stopped parrying every shot back
                // into play: rebounds had been half the shots - real teams take ~12 a match)
                float bar = (pressed ? .028f : .042f) / (1f + Options.Difficulty * .08f);
                // #352: shot selection.  What the shot can see of the goal (bodies in the
                // lane), and a rate per second that rises with the chance - not 45% at every
                // 0.13 s decision once the position passed the bar (~3.5 shots a second,
                // ~140 a match against ~25 in real football).
                Span<Vector3> lane = stackalloc Vector3[S.Players.Length]; int nl = 0;
                foreach (var q in S.Players) if (q.Team != p.Team && !q.IsKeeper && !q.SentOff) lane[nl++] = q.Pos;
                float open = ShotModel.LaneOpen(ball.Pos, goal, lane[..nl]);
                float xgEff = xgHere * open;
                // #570: at real pace a player outside the box needs a proper sight of goal - real teams take
                // ~0.27 shots per final-third entry, ours took ~0.8, mostly from 22-32 m
                if (RealPace && distGoal > 17f) bar *= RealRangeBar;
                // #517: FC 25 players pull the trigger more readily than real ones (16-28 shots in a match)
                if (Options.Pace == PaceProfile.Fc25) bar *= .8f;
                float perSec = (xgEff > bar ? .20f + MathF.Min(4f, (xgEff - bar) * 9f) : 0f) * (Options.Pace == PaceProfile.Fc25 ? 1.5f : 1f);
                // #517: in and around the box a forward still pulls the trigger through bodies - FC 25 has
                // about a quarter of its shots blocked, and blocked shots are where most corners come from.
                // Ours only shot at an open goal, so nothing was ever blocked.
                // (FC 25 pace only: the real-football profile already shoots ~4x too often, #351)
                if (Options.Pace == PaceProfile.Fc25 && xgHere > .07f && open < .6f && distGoal < 22f) perSec += .45f * (1f - open);
                bool chance = distGoal < 32f && Rng.Next() < perSec * .13f;
                // #517: FC 25 players have a go from 18-28 m when they can see the goal; the blocks and keeper
                // saves those bring are where corners come from
                bool longSight = Options.Pace == PaceProfile.Fc25 && distGoal > 18f && distGoal < 28f && open > .5f && !pressed;
                bool speculative = distGoal < 30f && xgEff > .02f && Rng.Next() < (RealPace ? .0015f : longSight ? .014f : .006f);
                if (chance || speculative)
                {
                    float power = distGoal < 12f ? Rng.Range(.42f, .72f) : Rng.Range(.58f, .92f);
                    Shoot(p, power);
                    return;
                }
                // #517: a runner on the last defender's shoulder: slip it in behind, into the box
                if (Options.Pace == PaceProfile.Fc25 && distGoal < 36f && TrySlipThrough(p, goal)) return;
                // Carriers with open grass ahead run with it; closed down at 2-9 m they move
                // it on after a couple of touches (real median ~2 s on the ball).
                float passRate = press == null || pd > 9f ? .012f : pd < 2.1f ? .20f : pd < 5f ? .07f : .03f;
                bool secure = JustRegained(p.Team);
                if (Rng.Next() < passRate)
                {
                    bool through = Rng.Next() < .25f && !secure;
                    int t = FindBestPassTarget(p, through, secure: secure);
                    // A defender closed down near his own goal with no clean ball on
                    // gets rid of it: long and towards the touchline.
                    if (Mx.FlatDist(p.Pos, OwnGoalPos(p.Team)) < 40f && press != null && pd < 2.8f
                        && (t < 0 || LastPassTargetBlocked || Mx.FlatDist(p.Pos, OwnGoalPos(p.Team)) < 20f) && Rng.Next() < .75f)
                    {
                        GroundClearance(p);
                        return;
                    }
                    // No clean lane: keep it (dribble, shield) unless closed down hard.
                    bool forced = press != null && pd < (secure ? 1.0f : 1.4f);
                    if (t >= 0 && (!LastPassTargetBlocked || (forced && Rng.Next() < .5f))) { PassTo(p, S.Players[t], 14f, false); return; }
                }
            }
            return;
        }

        // Keep challenges coordinated: one defender engages a loose ball; against
        // a carrier, one engages and two stagger across the passing lanes to contain.
        // The cover defenders jockey instead of all diving into the same scrum.
        // #758: nobody can challenge a keeper with the ball in his hands - they turn away and drop off, as in eFootball
        // and FC 25, instead of three men crowding him.
        if (!human && KeeperHasIt(p.Team))
        {
            Vector3 k = S.Players[ball.Owner].Pos;
            Vector3 spot = slotPos;
            if (Mx.FlatDist(spot, k) < KeeperStandOff || Mx.FlatDist(p.Pos, k) < KeeperStandOff)
            {
                Vector3 away = Mx.FlatDir(k, p.Pos) + new Vector3(-attack * .8f, 0, 0);     // out towards his own half
                spot = p.Pos + Mx.Norm(away) * 6f;
            }
            p.Pressing = false;
            p.Target = spot;
            if (p.ActionTimer <= 0f) p.Action = "run";
            return;
        }
        bool oppOwns = ball.Owner >= 0 && S.Players[ball.Owner].Team != p.Team;
        int chaser1 = PrimaryChaser(p.Team, 0), chaser2 = PrimaryChaser(p.Team, 1);
        int chaser3 = oppOwns ? PrimaryChaser(p.Team, 2) : -1;
        // Their pass in flight: one man goes for the interception, the rest hold shape
        // (the passing side still sends two, so a team-mate can tidy up a loose one).
        if (!oppOwns && PossessionTeam() >= 0 && PossessionTeam() != p.Team) chaser2 = -1;
        p.Pressing = false;
        // The intended receiver of a pass in flight comes to meet it.
        if (ball.Owner < 0 && ball.PassReceiver == p.Index && PossessionTeam() == p.Team)
        {
            p.Target = BallFocus();
            if (p.ActionTimer <= 0f) p.Action = "run";
            return;
        }
        if (ourBall)
        {
            // Phase 2.7: off-ball runs — overlap/underlap/decoy/third-man.
            // Fluid Formations: attack shape differs from defence shape.
            Vector3 carrier = ball.Pos;
            Vector3 support = slotPos + Mx.FlatDir(p.Home, carrier) * 1.6f;
            support.X += attack * 3.5f;
            // Fluid Formations: a link-up pattern can override the role run type.
            _posScratch.Clear();
            foreach (var q in S.Players) _posScratch.Add((q.Pos.X, q.Pos.Z));
            var linkUp = _linkUps.CheckTrigger(ball.Owner, ball.Pos.X, ball.Pos.Z, _posScratch);
            if (linkUp != null && linkUp.RunnerIndex == p.Index)
            {
                p.RunType = RunTypeFor(linkUp.Type);
                p.Target = support + new Vector3(attack * 3f, 0, Mx.Clamp(-carrier.Z * .35f, -10f, 10f));
                if (p.ActionTimer <= 0f) p.Action = "run";
                return;
            }
            // Ball wide in the final third: attack the box (near post, far post,
            // penalty spot) so a cross has someone to find.  The three most advanced
            // forwards / midfielders go; the rest support as usual.
            var cpl = S.Players[ball.Owner];
            Vector3 aGoal = GoalPos(p.Team);
            if ((p.Role == Role.Forward || p.Role == Role.Midfielder) && p.Index != ball.Owner
                && MathF.Abs(cpl.Pos.Z) > Mx.HalfWidth * .35f && Mx.FlatDist(cpl.Pos, aGoal) < 46f)
            {
                float myD = Mx.FlatDist(p.Pos, aGoal); int rank = 0;
                foreach (var q in S.Players)
                    if (q.Team == p.Team && q.Index != p.Index && q.Index != ball.Owner && !q.SentOff
                        && (q.Role == Role.Forward || q.Role == Role.Midfielder) && Mx.FlatDist(q.Pos, aGoal) < myD) rank++;
                if (rank < 3)
                {
                    float near = MathF.Sign(cpl.Pos.Z);
                    Vector3 spot = rank switch
                    {
                        0 => aGoal + new Vector3(-attack * 6f, 0, near * 2.5f),      // near post
                        1 => aGoal + new Vector3(-attack * 8f, 0, -near * 3.5f),     // far post
                        _ => aGoal + new Vector3(-attack * 12f, 0, 0f),              // penalty spot
                    };
                    p.RunType = 5;          // attacking the box
                    p.Target = spot;
                    if (p.ActionTimer <= 0f) p.Action = "run";
                    return;
                }
            }
            // #517: ball in the last 40 m - the most advanced forward / midfielder goes and plays
            // on the last defender's shoulder, level with the line (onside), split across the width of the
            // box, ready for the ball in behind.  Before, with the carrier 22-32 m out there was ~0.6 of a
            // team-mate in the box, so the only options were a shot from range or a pass back.
            if (Options.Pace == PaceProfile.Fc25 && (p.Role == Role.Forward || p.Role == Role.Midfielder) && p.Index != ball.Owner
                && Mx.FlatDist(cpl.Pos, aGoal) < 40f)
            {
                float myD = Mx.FlatDist(p.Pos, aGoal); int rank = 0;
                foreach (var q in S.Players)
                    if (q.Team == p.Team && q.Index != p.Index && q.Index != ball.Owner && !q.SentOff
                        && (q.Role == Role.Forward || q.Role == Role.Midfielder) && Mx.FlatDist(q.Pos, aGoal) < myD) rank++;
                if (rank < 1)
                {
                    float line = SecondLastDefenderX(p.Team);      // along the attack axis
                    float ballX = ball.Pos.X * attack;
                    float onside = MathF.Max(line, ballX) - 1.5f;  // a stride inside the line, ready to spin in behind
                    float lane = (rank == 0 ? 1f : -1f) * (MathF.Abs(cpl.Pos.Z) > 4f ? -MathF.Sign(cpl.Pos.Z) : 1f) * Rng.Range(3f, 7f);
                    float x = MathF.Min(onside, aGoal.X * attack - 6f);
                    p.RunType = 5;
                    p.Target = new Vector3(x * attack, 0, lane);
                    if (p.ActionTimer <= 0f) p.Action = "run";
                    return;
                }
            }
            // Assign run types by role and position.
            if (p.Role == Role.Forward)
            {
                // Overlap: run beyond the carrier toward goal.
                p.RunType = 1;
                p.Target = support + new Vector3(attack * 4f, 0, Mx.Clamp(-carrier.Z * .3f, -8f, 8f));
            }
            else if (p.Role == Role.Defender)
            {
                // Underlap: run inside, behind the carrier.
                p.RunType = 2;
                p.Target = support + new Vector3(attack * 1f, 0, -Mx.Clamp(carrier.Z * .2f, -5f, 5f));
            }
            else if (p.Role == Role.Midfielder)
            {
                // Third-man: run into space behind the play.
                p.RunType = 4;
                p.Target = support + new Vector3(-attack * 2f, 0, 0);
            }
            else
            {
                // Decoy: pull a marker away.
                p.RunType = 3;
                p.Target = support + new Vector3(attack * 2f, 0, Mx.Clamp(carrier.Z * .4f, -10f, 10f));
            }
            if (!IsSkill)
            {
                var tacOff = GetTacticalAssignment(p.Index);
                if (tacOff != null && (tacOff.Role == "support" || tacOff.Role == "recycle"))
                    p.Target = Mx.Lerp(p.Target, tacOff.MovementTarget, 0.22f);
            }
            if (p.ActionTimer <= 0f) p.Action = "run";
        }
        else
        {
            var tacAssign = GetTacticalAssignment(p.Index);
            bool isPresser = tacAssign?.Role == "press";
            bool isCoverRole = tacAssign?.Role == "cover";
            bool isChaser = isPresser || isCoverRole || (tacAssign == null && (p.Index == chaser1 || p.Index == chaser2 || p.Index == chaser3));
            // #517: a cross dropping into our box - the two nearest attack the drop zone,
            // the rest go with the runners in the box, tight and goal-side.  (Marking used
            // to switch off whenever the ball was in the air: nobody owns it.)
            if (!p.IsKeeper && CrossIntoBox(p.Team, out Vector3 drop))
            {
                if (IsNearestToDrop(p, drop, 2)) { p.Target = drop; p.Pressing = true; }
                else if (p.Role != Role.Forward)
                {
                    var own = OwnGoalPos(p.Team);
                    PlayerState? runner = null; float rd = 9f;
                    foreach (var q in S.Players)
                    {
                        if (q.Team == p.Team || q.SentOff || q.IsKeeper || Mx.FlatDist(q.Pos, own) > 22f) continue;
                        float qd = Mx.FlatDist(q.Pos, p.Pos);
                        if (qd < rd) { rd = qd; runner = q; }
                    }
                    if (runner != null)
                        p.Target = runner.Pos + Mx.FlatDir(runner.Pos, own) * .6f + Mx.FlatDir(runner.Pos, drop) * .45f;
                    p.Pressing = runner != null;
                }
                if (p.Target != p.Pos && p.ActionTimer <= 0f) p.Action = "run";
                if (p.Pressing || p.Role != Role.Forward) return;
            }
            if (isChaser)
            {
                if (oppOwns)
                {
                    var carrier = S.Players[ball.Owner];
                    Vector3 goalDir = Mx.FlatDir(carrier.Pos, GoalPos(carrier.Team));
                    // M3: coordinator is authoritative for primary presser/cover.
                    bool primaryPresser = isPresser || (tacAssign == null && p.Index == chaser1);
                    if (!primaryPresser)
                    {
                        p.JockeyState = 1; // jockeying
                        bool nearBox = Mx.FlatDist(carrier.Pos, GoalPos(carrier.Team)) < 30f;
                        if ((p.Index == chaser2 || isCoverRole) && PressTrigger(carrier) && IsNearestToDrop(p, carrier.Pos, 2))
                        {
                            // #363 press trigger: the second man closes the inside lane (trap).
                            Vector3 inside = new(0, 0, carrier.Pos.Z > 0 ? -1f : 1f);
                            p.Target = carrier.Pos + inside * 1.7f + goalDir * -.6f;
                            p.Pressing = true;
                        }
                        else if (tacAssign != null && isCoverRole)
                        {
                            p.Target = tacAssign.MovementTarget;
                        }
                        else if (p.Index == chaser2 && PressTrigger(carrier))
                        {
                            // #363 press trigger: the second man closes the inside lane (trap).
                            Vector3 inside = new(0, 0, carrier.Pos.Z > 0 ? -1f : 1f);
                            p.Target = carrier.Pos + inside * 1.7f + goalDir * -.6f;
                            p.Pressing = true;
                        }
                        else if (p.Index == chaser2 && ForwardOption(carrier) is PlayerState opt)
                        {
                            // #363 cover shadow: stand in the lane to his most dangerous forward option.
                            float od = Mx.FlatDist(carrier.Pos, opt.Pos);
                            p.Target = carrier.Pos + Mx.FlatDir(carrier.Pos, opt.Pos) * MathF.Min(6f, od * .45f);
                        }
                        else
                        {
                            float lane = p.Index == chaser2 ? (nearBox ? -3f : -8f) : (nearBox ? -5f : -11f);
                            float sz = nearBox ? 3f : 7f;
                            Vector3 side = new Vector3(0, 0, p.Index == chaser2 ? sz : -sz);
                            p.Target = carrier.Pos + goalDir * lane + side;
                        }
                        if (Mx.FlatDist(p.Pos, carrier.Pos) < 3f)
                            p.JockeyState = 2; // containing
                        if (!((p.Index == chaser2 || isCoverRole) && PressTrigger(carrier))) p.Pressing = false;
                    }
                    else
                    {
                        p.JockeyState = 0;
                        // #924: the presser holds PresserStandOff goal-side (was 2.6 m: out of a challenge's reach all
                        // match - about 8 challenges and 2 tackles in an FC 25-length match against 8-24)
                        float lane = PresserStandOff / Mx.Clamp(p.TacticsPressMult, .6f, 1.7f);
                        float gap = Mx.FlatDist(p.Pos, carrier.Pos);
                        bool heavy = Mx.FlatDist(carrier.Pos, ball.Pos) > 1.1f || carrier.FirstTouchQuality < .25f;   // #350 scale (ReceiveModel.Quality)
                        bool danger = Mx.FlatDist(carrier.Pos, GoalPos(carrier.Team)) < 28f;
                        float phase = (S.Clock / MathF.Max(1f, Options.TimeSpeed) * .5f + p.Index * .37f) % 1f;
                        if (heavy || danger || phase < PresserCloseShare || PressTrigger(carrier)) lane = .9f;
                        Vector3 pressTarget = carrier.Pos + goalDir * lane + Mx.Flat(carrier.Vel) * .22f;
                        if (tacAssign != null && isPresser)
                            pressTarget = Mx.Lerp(pressTarget, tacAssign.MovementTarget, 0.5f);
                        p.Target = pressTarget;
                        p.Pressing = gap > lane + 1.5f;
                        p.JockeyState = gap <= lane + 1.5f ? 2 : 0;
                    }
                }
                else
                {
                    // #745 loose balls: the nearest one or two go for it. The cover is
                    // not a chaser but he is not parked either: he closes to a
                    // covering spot 4 m goal-side of the ball in open play - inside
                    // contest range for the second ball (the dribble chains live off
                    // that presence) but outside the 3 m targeting radius (the
                    // loose-ball <= 2 gate). At restarts he holds his zone spot so a
                    // throw-in taker is not crowded into kicking.
                    if (tacAssign != null && isCoverRole && !isPresser)
                    {
                        if (S.Phase == Phase.Play)
                        {
                            Vector3 goalDirL = Mx.FlatDir(ball.Pos, OwnGoalPos(p.Team));
                            p.Target = ball.Pos + goalDirL * 4f;
                        }
                        else p.Target = tacAssign.MovementTarget;
                    }
                    else
                    {
                        Vector3 focus = BallFocus();
                        Vector3 intercept = focus != ball.Pos ? focus
                            : ball.Pos + Mx.Flat(ball.Vel) * Mx.Clamp(Mx.FlatDist(p.Pos, ball.Pos) / 14f, 0f, .7f);
                        if (ball.Owner < 0 && !ball.HasPending && !IsSkill)
                        {
                            var pred = _tacticalBallPred ?? BallPred(1.2f);
                            float maxSpd = p.MaxSpeed;
                            float accel = Math.Clamp(9f + p.Spec.Pace * 6f + p.Spec.Defending * 3f, 8f, 18f);
                            if (pred.TryInterceptXZ(p.Pos, maxSpd, accel, out var s, 0f))
                                intercept = new Vector3(s.Position.X, 0f, s.Position.Z);
                        }
                        if (tacAssign != null && isPresser)
                            intercept = Mx.Lerp(intercept, tacAssign.MovementTarget, 0.35f);
                        p.Target = intercept;
                    }
                }
                if (p.ActionTimer <= 0f) p.Action = "run";
            }
            else
            {
                p.Target = slotPos;
                // #745: the rest move back into shape - a shape spot that lands on a
                // loose ball is pushed clear (just outside the 3 m targeting radius),
                // so at most the two goers target it.
                if (ball.Owner < 0)
                {
                    var awayN = p.Target - ball.Pos; awayN.Y = 0;
                    float dN = awayN.Length();
                    if (dN < 3.2f)
                        p.Target = ball.Pos + (dN > 0.5f ? awayN * (3.2f / dN) : Mx.FlatDir(p.Pos, ball.Pos) * -3.2f);
                }
                // Goal-side marking: a defender or midfielder with an attacker in his
                // zone sits between that man and his own goal, never in front of him.
                if (oppOwns && (p.Role == Role.Defender || p.Role == Role.Midfielder))
                {
                    var ownGoal = OwnGoalPos(p.Team);
                    PlayerState? mark = null; float best = 11f;
                    foreach (var q in S.Players)
                    {
                        if (q.Team == p.Team || q.SentOff || q.IsKeeper || q.Index == ball.Owner) continue;
                        // Near the ball the chasers deal with it; markers pick up runners
                        // away from it (tight marking at the ball crowded it).
                        if (Mx.FlatDist(q.Pos, ball.Pos) < 6f) continue;
                        float dz = Mx.FlatDist(q.Pos, slotPos);
                        if (dz < best) { best = dz; mark = q; }
                    }
                    if (mark != null)
                    {
                        Vector3 goalSide = mark.Pos + Mx.FlatDir(mark.Pos, ownGoal) * 1.6f;
                        p.Target = Mx.Lerp(slotPos, goalSide, .65f);
                    }
                }
                if (!IsSkill)
                {
                    if (tacAssign != null)
                    {
                        if (tacAssign.Role == "cover")
                            p.Target = Mx.Lerp(p.Target, tacAssign.MovementTarget, 0.18f);
                        else if (tacAssign.Role == "recover" && tacAssign.Intent.StartsWith("transition", StringComparison.Ordinal))
                            p.Target = Mx.Lerp(p.Target, tacAssign.MovementTarget, 0.12f);
                    }
                }
                if (p.ActionTimer <= 0f) p.Action = "run";
            }
            if (ball.Owner >= 0)
            {
                var carrier = S.Players[ball.Owner];
                float d = Mx.FlatDist(p.Pos, carrier.Pos);
                // One challenger at a time: only the designated presser commits, and
                // mostly when the carrier's touch is loose.  Every defender within
                // 2.2 m used to lunge ~3 times a second (~120 tackles a match).
                var tac = GetTacticalAssignment(p.Index);
                bool presser = tac != null ? tac.Role == "press" : p.Index == PrimaryChaser(p.Team, 0);
                // #353: commit when the challenge can win it - the ball is reachable and
                // exposed (a heavy touch, the ball knocked ahead, a wind-up to block) -
                // otherwise stay on your feet and jockey.  A rate per second, sampled at
                // the ~0.13 s decision clock: it used to be 22% a decision for anyone
                // within 2 m (about two lunges a second, ~1,000 tackles a match).
                if (p.Team != carrier.Team && p.TackleLock <= 0 && p.Tackle == TackleKind.None && d < 2.2f)
                {
                    float sep = Mx.FlatDist(carrier.Pos, ball.Pos);
                    float dBall = Mx.FlatDist(p.Pos, ball.Pos);
                    bool striking = ball.HasPending && ball.PendingKind == 1 && ball.PendingFrom == carrier.Index;
                    bool exposed = sep > .42f || carrier.FirstTouchQuality < .33f || striking;   // #350 scale
                    float front = Vector3.Dot(Mx.Norm(Mx.Flat(carrier.Facing)), Mx.FlatDir(carrier.Pos, p.Pos));
                    float perSec = 0f;
                    if (presser)
                        perSec = dBall < 2.1f && exposed ? .45f + (p.Spec.Defending - .5f) * .40f + Options.Difficulty * .06f
                               // #924: within a stride of the ball and not behind the carrier, a defender puts a
                               // foot in rather than shadowing for ever (FC 25 has 8-24 tackles a match; this
                               // engine had ~2 from ~8 challenges - the presser stood 2.6 m off, and most carriers
                               // receive side-on, which the old in-front-only rule never challenged)
                               : dBall < CloseChallengeReach && front > -.3f ? CloseChallenge(p)
                               : dBall < 1.9f ? .06f                       // impatience
                               : 0f;
                    else if (tac?.Role == "cover" && exposed && dBall < 2.0f) perSec = .14f;
                    if (front < -.3f) perSec *= .15f;                     // from behind: hold off (#772 follow-up: was .30)
                    // A defender still sprinting back alongside or behind the carrier runs on to get goal-side
                    // and jockeys there, rather than lunging at full speed through the back of him (#772:
                    // recovery sprints took real-pace fouls from 16 to 40 a match)
                    if (front < .6f && Mx.Flat(p.Vel).Length() > 3.5f) perSec *= .1f;
                    // #348: at FC 25 pace defenders reach the carrier more often; the same
                    // per-second rate then meant ~46 tackles and ~33 fouls a match.
                    if (Options.Pace == PaceProfile.Fc25) perSec *= .62f;
                    // #570: at real pace defenders go to ground more readily - with the slower #348
                    // locomotion they arrived less often (~18 tackles, ~14 fouls a match against 25-45
                    // and 16-26), and attacks reached the box ~4x as often as real football's
                    else perSec *= RealTackleRate;
                    if (Rng.Next() < perSec * .13f)
                        AttemptTackle(p);
                }
            }
        }
        // Goal celebration / foul reaction
        if (p.ActionTimer > 0 && p.Action == "celebrate") p.Target = p.Pos;
    }

    private Vector3 FormationPosition(PlayerState p, int attack, Vector3 ballPos)
    {
        var slots = Clubs.Slots(Options.TeamSize == 5 ? "1-2-1 (5s)" : Options.TeamSize == 7 ? "2-3-1 (7s)"
            : (p.Team == 0 ? Options.HomeFormation : Options.AwayFormation), Options.TeamSize);
        var slot = slots[Math.Min(p.Slot, slots.Length - 1)];
        // Team shape.  The slots are kick-off shapes (everyone in their own half);
        // the old +-0.15 shift kept forwards within ~7 m of halfway all match, so a
        // carrier was always dribbling on his own.  Now the block moves as a unit:
        //  * in possession it steps up with the ball - back line to halfway when
        //    attacking, forwards into the box, held level with the opposition's
        //    second-last defender so they stay onside;
        //  * out of possession it is compact, shifted across to the ball, and the
        //    defensive line never steps in front of the ball (goal-side).
        float scale = Mx.HalfLength * .94f;
        float bx = Mx.Clamp(ballPos.X * attack / scale, -1f, 1f);        // ball, own frame
        float progress = (bx + 1f) * .5f;                                 // 0 own goal .. 1 their goal
        bool inPossession = PossessionTeam() == p.Team;
        float width = Mx.Clamp(p.TacticsWidthMult, .6f, 1.4f);
        float bz = Mx.Clamp(ballPos.Z / Mx.HalfWidth, -1f, 1f);
        float x, z;
        if (inPossession)
        {
            // Defenders step up less than the rest: real teams in possession are
            // ~34 m long back-to-front (ours were 23 m - the back line pushed up to
            // the forwards). #745: the back line's depth here is load-bearing for
            // the dribble-touch flow (the #758 TouchIn window dies when it drops
            // deeper); the team length reaches the Travassos band via the out-of-
            // possession block scale instead.
            float push = p.Role == Role.Defender ? .10f + .45f * progress : .235f + .68f * progress;
            x = slot.x + push;
            // Wide players and full-backs stretch to the touchline in possession
            // (the ball used to never go wider than ~25 m from the centre line).
            // #745: a touch less - hugging the line fed the out-of-play gap.
            float zs = MathF.Abs(slot.z) > .45f ? slot.z * 1.75f : slot.z * 1.18f;
            z = Mx.Clamp((zs + bz * .12f) * width, -.97f, .97f);
            if (p.Role == Role.Forward || p.Role == Role.Midfielder)
            {
                float onside = OffsideLineFrame(p.Team) - .015f;
                x = MathF.Min(x, MathF.Max(onside, bx));
            }
        }
        else
        {
            // Compact block centred a little goal-side of the ball.
            // Real blocks out of possession: ~30 m long, ~33 m wide (ours: 23 / 39).
            // The previous block sat ~12 m too far upfield relative to its
            // keeper (33 m versus the 21 m tracking reference). Shift the whole
            // defensive block goal-side while preserving its shape, then open the
            // slot scale to keep the match-mean team length inside the #745/#747
            // Travassos band (33-43 m): .79 compressed the block to ~27 m long.
            float centre = bx * .47f - .40f;
            x = centre + (slot.x + .34f) * .955f;
            z = (slot.z * .94f + bz * .12f) * width;      // #363: ~34 m wide (was ~28); #745: lanes hold
            if (p.Role == Role.Defender)
            {
                x = MathF.Min(x, bx - .03f);
            }
            x = MathF.Max(x, -.80f);
        }
        x = Mx.Clamp(x, -.86f, .80f);
        Vector3 world = Clubs.SlotToWorld(x, z, attack);
        // PR C deeper: coordinator shapes cover/recover when out of possession.
        var tac = GetTacticalAssignment(p.Index);
        if (tac != null && !p.IsKeeper)
        {
            if (!inPossession && (tac.Role == "cover" || tac.Role == "recover"))
            {
                float blend = tac.Role == "cover" ? 0.30f : 0.18f;
                world = Mx.Lerp(world, tac.MovementTarget, blend);
            }
            else if (inPossession && tac.Role == "support")
            {
                world = Mx.Lerp(world, tac.MovementTarget, 0.15f);
            }
        }
        return world;
    }

    /// <summary>#363: back-line shift in the defending frame (-1 own goal .. 1): about -0.10
    /// (≈ 5 m deeper) when their carrier is free and facing our goal, +0.04 when he is
    /// pressed or facing back.</summary>
    private float BackLineShift(int team)
    {
        var b = State.Ball;
        if (b.Owner < 0 || b.Owner >= State.Players.Length) return 0f;
        var c = State.Players[b.Owner];
        if (c.Team == team) return 0f;
        Vector3 toGoal = Mx.FlatDir(c.Pos, GoalPos(c.Team));
        float facing = Vector3.Dot(Mx.Norm(Mx.Flat(c.Facing)), toGoal);
        NearestOpponent(c, out float pd);
        if (pd > 4f && facing > .4f) return -.10f;
        if (pd < 2.5f || facing < -.35f) return .04f;
        return 0f;
    }

    /// <summary>#363 pressing triggers: a heavy touch, his back to goal, or the touchline
    /// as an extra defender - the moments to close him down together.</summary>
    private bool PressTrigger(PlayerState carrier)
    {
        var b = State.Ball;
        Vector3 goalDir = Mx.FlatDir(carrier.Pos, GoalPos(carrier.Team));
        bool heavy = Mx.FlatDist(carrier.Pos, b.Pos) > 1.1f || carrier.FirstTouchQuality < .25f;
        bool backToGoal = Vector3.Dot(Mx.Norm(Mx.Flat(carrier.Facing)), goalDir) < -.35f;
        bool touchline = MathF.Abs(carrier.Pos.Z) > Mx.HalfWidth - 6f;
        return heavy || backToGoal || touchline;
    }

    /// <summary>The carrier's most dangerous forward option within 28 m (furthest forward).</summary>
    private PlayerState? ForwardOption(PlayerState carrier)
    {
        int attack = SideSign(carrier.Team); PlayerState? best = null; float bx = carrier.Pos.X * attack + 2f;
        foreach (var q in State.Players)
        {
            if (q.Team != carrier.Team || q.Index == carrier.Index || q.SentOff || q.IsKeeper) continue;
            float qx = q.Pos.X * attack;
            if (qx > bx && Mx.FlatDist(q.Pos, carrier.Pos) < 28f) { bx = qx; best = q; }
        }
        return best;
    }

    /// <summary>#517: an opponent's ball in the air that will drop inside this team's
    /// penalty area within 1.6 s; <paramref name="drop"/> = where it comes down to
    /// head height.</summary>
    private bool CrossIntoBox(int team, out Vector3 drop)
    {
        var b = State.Ball; drop = default;
        if (b.Owner >= 0 || b.LastTouchSide == team || b.LastTouchSide < 0) return false;
        if (b.Pos.Y < .9f && b.Vel.Y < 1.5f) return false;
        float ownX = OwnGoalPos(team).X;
        var pred = _tacticalBallPred ?? BallPred(1.6f);
        for (float t = .1f; t <= 1.6f; t += .1f)
        {
            var at = pred.At(t).Position;
            if (at.Y < 2.3f && (t > .25f || b.Vel.Y < 0f))
            {
                if (!InArea(at, ownX, 0f)) return false;
                drop = new Vector3(at.X, 0f, at.Z);
                return true;
            }
        }
        return false;
    }

    private bool IsNearestToDrop(PlayerState p, Vector3 drop, int n)
    {
        float d = Mx.FlatDist(p.Pos, drop); int closer = 0;
        foreach (var q in State.Players)
            if (q.Team == p.Team && q.Index != p.Index && !q.IsKeeper && !q.SentOff && Mx.FlatDist(q.Pos, drop) < d && ++closer >= n) return false;
        return true;
    }

    /// <summary>The opposition's second-last player (offside line), in
    /// <paramref name="team"/>'s attacking frame (-1 own goal .. 1 their goal).</summary>
    private float OffsideLineFrame(int team)
    {
        int attack = SideSign(team);
        float scale = Mx.HalfLength * .94f;
        float deepest = float.MinValue, second = float.MinValue;
        foreach (var q in State.Players)
        {
            if (q.Team == team || q.SentOff) continue;
            float qx = q.Pos.X * attack / scale;
            if (qx > deepest) { second = deepest; deepest = qx; }
            else if (qx > second) second = qx;
        }
        // Never behind halfway (you can't be offside in your own half).
        return MathF.Max(second == float.MinValue ? 0f : second, 0f);
    }

    /// <summary>The team that has the ball - including a pass on its way to a team-mate
    /// (both teams used to drop into their out-of-possession block, and chase, every
    /// time a pass was in the air).  -1 for a genuinely loose ball.</summary>
    /// <summary>#746 secure window: how long after winning the ball a side keeps it simple (owner, 6 Dec: "the ball
    /// is constantly lost between 3 or 4 players"; 16% of spells ended inside 3 s, 74% of changes were the
    /// new carrier's first pass being cut out).</summary>
    public const float SecureWindow = 2.5f;
    private bool JustRegained(int team) => State.PossTeam == team && _globalTime - State.PossSince < SecureWindow;
    /// <summary>#746: the protected first touch after a regain (seconds), and the recovery of a dispossessed carrier.</summary>
    public const float SecureTouch = .7f, DispossessedRecovery = .9f;
    private bool JustWon(PlayerState carrier) => State.PossTeam == carrier.Team && _globalTime - State.PossSince < SecureTouch;
    private static bool FromFront(PlayerState tackler, PlayerState carrier)
        => Vector3.Dot(Mx.Norm(Mx.Flat(carrier.Facing)), Mx.FlatDir(carrier.Pos, tackler.Pos)) > .25f;

    private int PossessionTeam()
    {
        var b = State.Ball;
        if (b.Owner >= 0) return State.Players[b.Owner].Team;
        if (b.PassReceiver >= 0 && b.PassReceiver < State.Players.Length && b.FreeTime < 3f && b.LastTouchSide >= 0
            && State.Players[b.PassReceiver].Team == b.LastTouchSide)
            return b.LastTouchSide;
        return -1;
    }

    /// <summary>Open grass ahead of a carrier (#758, owner 7 Dec): no outfield opponent within
    /// <see cref="SpaceAheadM"/> m inside a 50 deg cone along his run, nobody within 4 m at all, he is past his own
    /// side of the halfway line (or wide on a wing), and the run is not straight into a packed defence.</summary>
    public const float SpaceAheadM = 10f;
    private bool CarrierHasSpace(PlayerState p, Vector3 dir)
    {
        int attack = SideSign(p.Team);
        bool wide = MathF.Abs(p.Pos.Z) > Mx.HalfWidth * .5f;
        if (p.Pos.X * attack < -8f && !wide) return false;       // deep in his own half, centrally: build up
        Vector3 f = Mx.Norm(Mx.Flat(dir));
        float cone = MathF.Cos(25f * MathF.PI / 180f);
        int ahead = 0;
        foreach (var q in State.Players)
        {
            if (q.Team == p.Team || q.SentOff || q.IsKeeper) continue;
            Vector3 d = Mx.Flat(q.Pos - p.Pos);
            float dist = d.Length();
            if (dist < 4f) return false;                          // somebody is on him
            float along = Vector3.Dot(d, f);
            if (along > 0f && dist < SpaceAheadM && along / dist > cone) return false;
            if (along > 0f && along < 25f && MathF.Abs(Vector3.Dot(d, new Vector3(-f.Z, 0, f.X))) < 12f) ahead++;
        }
        return ahead < 7;                                           // not into a wall of shirts
    }

    private PlayerState? NearestOpponent(PlayerState p, out float dist)
    {
        dist = float.MaxValue; PlayerState? best = null;
        foreach (var q in State.Players)
        {
            if (q.Team == p.Team || q.SentOff) continue;
            float d = Mx.FlatDist(p.Pos, q.Pos);
            if (d < dist) { dist = d; best = q; }
        }
        return best;
    }

    private int PrimaryChaser(int team, int rank)
    {
        // M3: coordinator is authoritative for primary defensive engagement when available.
        // Rank 0 prefers coordinator press, rank 1 prefers cover, rank 2 prefers next defensive role.
        // Fallback to distance/intercept ranking, excluding higher-ranked picks.
        // (Allocation-free: the exclusion set is a bit mask, the candidate list is reused.)
        if (rank < 0) rank = 0;
        ulong exclude = 0;
        for (int r = 0; r <= rank; r++)
        {
            int pick = -1;
            if (r <= 2)
            {
                string? want = r == 0 ? "press" : r == 1 ? "cover" : null;
                if (want != null)
                {
                    foreach (var p in State.Players)
                    {
                        if (p.Team != team || p.IsKeeper || p.SentOff || (exclude & (1UL << p.Index)) != 0) continue;
                        var tac = GetTacticalAssignment(p.Index);
                        if (tac != null && tac.Role == want) { pick = p.Index; break; }
                    }
                }
                else
                {
                    var candidates = _chaserCandidates;
                    candidates.Clear();
                    Vector3 focus = default; bool haveFocus = false;
                    foreach (var p in State.Players)
                    {
                        if (p.Team != team || p.IsKeeper || p.SentOff || (exclude & (1UL << p.Index)) != 0) continue;
                        var tac = GetTacticalAssignment(p.Index);
                        if (tac == null) continue;
                        if (tac.Role == "recover" || tac.Role == "support" || tac.Role == "cover")
                        {
                            if (!haveFocus) { focus = BallFocus(); haveFocus = true; }
                            candidates.Add((p.Index, Mx.FlatDist2(p.Pos, focus)));
                        }
                    }
                    if (candidates.Count > 0)
                    {
                        candidates.Sort(CompareChaserScore);
                        pick = candidates[0].idx;
                    }
                }
            }
            if (pick < 0) pick = ClosestToBall(team, 0, exclude);
            if (pick < 0) return -1;
            if (r == rank) return pick;
            exclude |= 1UL << pick;
        }
        return -1;
    }
    private readonly List<(int idx, float score)> _chaserCandidates = new();
    private static readonly Comparison<(int idx, float score)> CompareChaserScore = (a, b) => a.score.CompareTo(b.score);

    private int ClosestToBall(int team, int rank) => ClosestToBall(team, rank, 0UL);

    private int ClosestToBall(int team, int rank, ulong exclude)
    {
        var b = State.Ball;
        var focus = BallFocus();
        bool looseMoving = b.Owner < 0 && !b.HasPending && !IsSkill && Mx.Flat(b.Vel).LengthSquared() > 4f;
        var pred = looseMoving ? BallPred(1.5f) : null;
        // A player's chase score depends only on his position and speed, the focus point
        // and the (per-tick cached) ball prediction, and every defender's decision asks
        // for it several times a tick: keep it per player and recompute only when one of
        // those inputs changed.  The order is a stable sort on score, as OrderBy was.
        var players = State.Players;
        if (_chaseScore.Length != players.Length)
        {
            _chaseScore = new float[players.Length];
            _chaseKey = new (Vector3 pos, float maxSpeed, Vector3 focus, object? pred)[players.Length];
            _chaseValid = new bool[players.Length];
            _chaseOrder = new int[players.Length];
        }
        int n = 0;
        foreach (var p in players)
        {
            if (p.Team != team || p.IsKeeper || p.SentOff || (exclude & (1UL << p.Index)) != 0) continue;
            int i = p.Index;
            var key = (p.Pos, p.MaxSpeed, focus, (object?)pred);
            if (!_chaseValid[i] || !_chaseKey[i].Equals(key))
            {
                float score = Mx.FlatDist2(p.Pos, focus);
                if (pred != null)
                {
                    float accel = Math.Clamp(9f + p.Spec.Pace * 6f + p.Spec.Defending * 3f, 8f, 18f);
                    if (pred.TryInterceptXZ(p.Pos, p.MaxSpeed, accel, out var smp, 0f))
                        score = smp.Time * smp.Time * 100f + Mx.FlatDist2(p.Pos, new Vector3(smp.Position.X, 0, smp.Position.Z)) * 0.01f;
                }
                _chaseScore[i] = score; _chaseKey[i] = key; _chaseValid[i] = true;
            }
            // stable insertion by score (ties keep player order, like OrderBy)
            int j = n++;
            while (j > 0 && _chaseScore[_chaseOrder[j - 1]] > _chaseScore[i]) { _chaseOrder[j] = _chaseOrder[j - 1]; j--; }
            _chaseOrder[j] = i;
        }
        return rank < n ? _chaseOrder[rank] : (n > 0 ? _chaseOrder[0] : -1);
    }
    private float[] _chaseScore = Array.Empty<float>();
    private (Vector3 pos, float maxSpeed, Vector3 focus, object? pred)[] _chaseKey = Array.Empty<(Vector3, float, Vector3, object?)>();
    private bool[] _chaseValid = Array.Empty<bool>();
    private int[] _chaseOrder = Array.Empty<int>();

    private int FindBestPassTarget(PlayerState from, bool through, bool longPass = false, Vector2 aimDir = default, bool secure = false)
    {
        int best = -1; float bestScore = float.MinValue; bool bestBlocked = false;
        int attack = SideSign(from.Team);
        // FIFA/PES-style: bias target toward stick aim direction.
        // If stick is centered, use facing direction. Aim alignment is the
        // dominant factor so passes go where the player points.
        bool hasAim = aimDir.LengthSquared() > 0.15f;
        Vector2 aim = hasAim ? Vector2.Normalize(aimDir) : new Vector2(from.Facing.X, from.Facing.Z);
        float passSpeed = longPass ? 20f : through ? 17f : 13f;
        int oppCount = 0;
        foreach (var o in State.Players) if (o.Team != from.Team && !o.SentOff) oppCount++;
        var oppP = new Vector3[oppCount];
        var oppV = new Vector3[oppCount];
        var oppSpd = new float[oppCount];
        var oppAcc = new float[oppCount];
        int oi = 0;
        foreach (var o in State.Players)
        {
            if (o.Team == from.Team || o.SentOff) continue;
            oppP[oi] = o.Pos; oppV[oi] = o.Vel;
            oppSpd[oi] = o.MaxSpeed;
            oppAcc[oi] = Math.Clamp(9f + o.Spec.Pace * 6f + o.Spec.Defending * 3f, 8f, 18f);
            oi++;
        }
        foreach (var q in State.Players)
        {
            if (q.Team != from.Team || q.Index == from.Index || q.IsKeeper || q.SentOff) continue;
            float d = Mx.FlatDist(from.Pos, q.Pos);
            if (d < 2.5f || d > 42f) continue;
            if (longPass && d < 12f) continue;
            float forward = (q.Pos.X - from.Pos.X) * attack;
            // Aim alignment: dot product of (teammate direction) with aim.
            // 1.0 = directly where aiming, -1.0 = opposite. Weighted heavily.
            Vector2 toMate = new Vector2(q.Pos.X - from.Pos.X, q.Pos.Z - from.Pos.Z);
            float aimAlign = d > 0.01f ? Vector2.Dot(Vector2.Normalize(toMate), aim) : 0f;
            float openness = NearestOpponent(q, out float od) is null ? 8f : MathF.Min(od, 8f);
            bool laneBlocked = LaneRisk(from, q, d) > 0f;
            float laneSafety = ArenaFC.Core.Football.PlayerPerception.LaneSafety(from.Pos, q.Pos, oppP, oppV, passSpeed, oppSpd, oppAcc);
            float tBall = d / MathF.Max(1f, passSpeed);
            Vector3 recvAim = q.Pos + Mx.Flat(q.Vel) * MathF.Min(tBall, 0.6f) * (through ? 0.8f : 0.45f);
            float recvMax = q.MaxSpeed;
            float recvAcc = Math.Clamp(9f + q.Spec.Pace * 6f + q.Spec.Defending * 3f, 8f, 18f);
            float tRecv = ArenaFC.Core.Football.PlayerPerception.TimeToReach(q.Pos, q.Vel, recvAim, recvMax, recvAcc);
            float recvReachPenalty = MathF.Max(0f, tRecv - tBall - 0.15f) * 3.0f;
            // Aim alignment dominates (weight 8.0) so stick direction controls
            // the pass. AI factors (forward/openness) break ties.
            // An opponent who can step into the lane before the ball passes him
            // turns the pass into an interception (61% of AI passes went past an
            // opponent within 1.5 m of the line; real completion is ~80%).
            float score = aimAlign * 8.0f + forward * .22f + openness * .48f - d * .10f + (through ? forward * .12f : 0f) - (laneBlocked ? (hasAim ? 6f : 14f) : 0f);
            score += (laneSafety - 0.55f) * 5.5f;
            if (laneSafety < 0.20f) score -= 8f;
            score -= recvReachPenalty;
            // #746: just won it - the safe ball first (a clean lane counts double, forward ambition half)
            if (secure) { score += (laneSafety - 0.55f) * 6f - forward * .11f - MathF.Max(0f, d - 15f) * .4f; if (laneSafety < 0.55f) score -= 8f; }
            // A long pass wants a distant, advanced target; a short pass prefers
            // the safe nearby option instead of always hitting the furthest man.
            if (longPass) score += MathF.Min(d, 38f) * .16f + forward * .18f;
            else if (through) score += forward * .10f;
            else
            {
                // A genuine SHORT pass keeps the ball with the nearest safe man.
                // The old scoring still picked an advanced receiver 20+ m away,
                // which made E / pad A feel like an uncontrolled long clearance.
                if (d > 18f) score -= 4f + (d - 18f) * .60f;
                else score += MathF.Max(0f, 12f - d) * .35f;
            }
            // #352 follow-on: an AI passer doesn't pick a team-mate standing offside (it
            // played them in whenever nothing else scored higher: ~42 offsides a match,
            // real 2-6).  A human's aimed pass still goes where it is aimed (#924: the old -30 sent an aimed ball
            // backwards instead, so a human could never be flagged); offside only breaks a near tie between two
            // men in his line.
            if (Options.Offside && IsOffside(q, from)) { if (!hasAim) continue; score -= 2f; }
            // AI build-up looks for the winger in the final 40 m (to get crosses in).
            if (!hasAim && !laneBlocked && MathF.Abs(q.Pos.Z) > Mx.HalfWidth * .45f
                && MathF.Abs(GoalPos(from.Team).X - q.Pos.X) < 40f) score += 2.5f;
            score += Rng.Range(-1.2f, 1.2f);
            if (score > bestScore) { bestScore = score; best = q.Index; bestBlocked = laneBlocked || laneSafety < (secure ? 0.55f : 0.25f); }
        }
        LastPassTargetBlocked = bestBlocked;
        return best;
    }

    /// <summary>A shot (or stray ball) that will miss his goal: he lets it go for a goal
    /// kick instead of palming it round the post.  Keepers used to touch 57% of all
    /// shots, wide ones included, so goal kicks barely happened.</summary>
    private bool GoingWide(PlayerState k)
    {
        var b = State.Ball;
        float gx = OwnGoalPos(k.Team).X;
        // Already over the line outside the posts: out of play, leave it.
        if (MathF.Abs(b.Pos.X) >= MathF.Abs(gx) && (MathF.Abs(b.Pos.Z) > Mx.GoalHalfWidth || b.Pos.Y > Mx.GoalHeight)) return true;
        if (MathF.Abs(b.Vel.X) < 8f || MathF.Sign(b.Vel.X) != MathF.Sign(gx - b.Pos.X)) return false;
        float t = MathF.Max(0f, (gx - b.Pos.X) / b.Vel.X);   // already over: judge it where it is
        if (t > 1.2f) return false;
        float z = b.Pos.Z + b.Vel.Z * t;
        float y = b.Pos.Y + b.Vel.Y * t - .5f * 9.81f * t * t;
        return MathF.Abs(z) > Mx.GoalHalfWidth + .35f || y > Mx.GoalHeight + .3f;
    }

    /// <summary>6.5: a high ball dropping into his area that he can get to first -
    /// where it comes down through catching height (2.3 m).
    /// M2 scope: uses hardcoded reach constants (keeper 6.5, opponent 7.0 m/s);
    /// replacing with real capabilities is calibration-sensitive.</summary>
    private bool TryClaimPoint(PlayerState k, out Vector3 point)
    {
        var b = State.Ball; point = default;
        if (b.Pos.Y < 1.2f && b.Vel.Y <= 0f) return false;
        if (Mx.Flat(b.Vel).Length() < 4f) return false;
        var pred = BallPred(2.2f);
        float t = -1f; Vector3 p = default;
        for (int i = 1; i < pred.Count; i++)
        {
            var s = pred[i];
            if (s.Position.Y <= 2.3f && s.Velocity.Y <= 0f)
            { t = s.Time; p = new Vector3(s.Position.X, 0f, s.Position.Z); break; }
        }
        if (t <= 0f) return false;
        Vector3 own = OwnGoalPos(k.Team);
        if (MathF.Abs(p.X - own.X) > 7f || MathF.Abs(p.Z) > 9f || MathF.Abs(p.X) > Mx.HalfLength) return false;
        float mine = Mx.FlatDist(k.Pos, p) / 6.5f;
        if (mine > t + .25f) return false;
        foreach (var q in State.Players)
            if (q.Team != k.Team && !q.SentOff && Mx.FlatDist(q.Pos, p) / 7f < mine - .35f) return false;
        point = p;
        return true;
    }

    /// <summary>A ball travelling at this keeper's goal: where it crosses the plane he
    /// stands in, and how long until it gets there.</summary>
    private bool TryShotCrossing(PlayerState k, out Vector3 cross, out float t)
    {
        var b = State.Ball; cross = default; t = 0f;
        float gx = OwnGoalPos(k.Team).X;
        float vx = b.Vel.X;
        if (MathF.Abs(vx) < 6f || MathF.Sign(vx) != MathF.Sign(gx - b.Pos.X)) return false;
        float planeX = MathF.Abs(k.Pos.X - gx) < 6f ? k.Pos.X : gx - MathF.Sign(gx) * .6f;
        t = (planeX - b.Pos.X) / vx;
        if (t < 0f || t > 1.6f) return false;
        var pred = BallPred(MathF.Min(1.6f, t + 0.1f));
        var s = pred.At(t);
        float z = s.Position.Z;
        float y = s.Position.Y;
        if (MathF.Abs(z) > Mx.GoalHalfWidth + .3f || y > Mx.GoalHeight + .3f) return false;   // going wide: let it go
        cross = new Vector3(planeX, MathF.Max(Mx.BallRadius, y), z);
        return true;
    }

    /// <summary>#758: the longest a keeper waits for a clear throw (s; the Law gives him 8), how much room he wants in
    /// front of him, and how far opponents back off while he has it in his hands (m).</summary>
    public const float KeeperHoldMax = 5f, KeeperReleaseRoom = 5f, KeeperStandOff = 9f;

    /// <summary>Nobody from the other side stands within <see cref="KeeperReleaseRoom"/> on the side he is releasing to.</summary>
    private bool ReleaseClear(PlayerState k, Vector3 to)
    {
        Vector3 dir = Mx.FlatDir(k.Pos, to);
        foreach (var q in State.Players)
        {
            if (q.Team == k.Team || q.SentOff) continue;
            Vector3 rel = Mx.Flat(q.Pos - k.Pos); float d = rel.Length();
            if (d < 1.5f || (d < KeeperReleaseRoom && Vector3.Dot(rel / d, dir) > .5f)) return false;
        }
        return true;
    }

    /// <summary>The other side's keeper has the ball in his hands in open play.</summary>
    private bool KeeperHasIt(int againstTeam)
    {
        int o = State.Ball.Owner;
        return o >= 0 && State.Players[o].IsKeeper && State.Players[o].Team != againstTeam && !State.Players[o].MustPlayBall
               && State.Phase == Phase.Play;
    }

    /// <summary>Set by FindBestPassTarget: the chosen lane can be cut out.</summary>
    private bool LastPassTargetBlocked;

    /// <summary>How far inside an opponent's interception reach the pass lane passes
    /// (0 = clear).  Reach grows with the time the ball takes to get level with him.
    /// M2 scope: intentional pass-selector heuristic (fixed ball-speed/reach constants),
    /// separate from PlayerPerception.LaneSafety; not a duplicate sim eval but a different layer.</summary>
    private float LaneRisk(PlayerState from, PlayerState to, float d)
    {
        float worst = 0f;
        Vector3 line = Mx.Flat(to.Pos - from.Pos);
        foreach (var o in State.Players)
        {
            if (o.Team == from.Team || o.SentOff) continue;
            float proj = Vector3.Dot(Mx.Flat(o.Pos - from.Pos), line) / MathF.Max(.01f, d * d);
            if (proj < .05f || proj > .97f) continue;
            float perp = Mx.FlatDist(o.Pos, Mx.Lerp(from.Pos, to.Pos, proj));
            float tArrive = proj * d / 13f;
            float reach = .9f + 4.5f * tArrive;
            worst = MathF.Max(worst, reach - perp);
        }
        return worst;
    }

    /// <summary>The second-last opponent of <paramref name="team"/>, as a coordinate along that team's attack.</summary>
    private float SecondLastDefenderX(int team)
    {
        int attack = SideSign(team);
        float a = float.MinValue, b = float.MinValue;
        foreach (var q in State.Players)
        {
            if (q.Team == team || q.SentOff) continue;
            float x = q.Pos.X * attack;
            if (x > a) { b = a; a = x; } else if (x > b) b = x;
        }
        return b == float.MinValue ? 0f : b;
    }

    private bool IsOffside(PlayerState receiver, PlayerState passer)
    {
        int attack = SideSign(receiver.Team);
        if (receiver.Pos.X * attack <= 0f) return false;
        var defenders = State.Players.Where(p => p.Team != receiver.Team)
            .Select(p => p.Pos.X * attack).OrderByDescending(x => x).ToArray();
        if (defenders.Length < 2) return false;
        float secondLast = defenders[1];
        // #517: Law 11 - offside only when nearer the goal line than both the second-last opponent AND the
        // ball.  Without the ball test every cut-back and every cross from the byline to a team-mate level
        // with or behind the ball was given offside.
        // (the ball is at the passer's feet when it is played; Ball.Pos can already be in flight here)
        float ball = passer.Pos.X * attack;
        return receiver.Pos.X * attack > 0f && receiver.Pos.X * attack > secondLast && receiver.Pos.X * attack > ball;
    }

    /// <summary>Phase 2.3 pass type: Driven (fast, low), Lofted (high),
    /// Threaded (through ball), Chip (soft, high, short).</summary>
    private enum PassType { Driven, Lofted, Threaded, Chip }

    private void PassTo(PlayerState from, PlayerState to, float power, bool through, bool lob = false, Vector3? aimAt = null)
    {
        var b = State.Ball;
        if (b.Owner != from.Index && b.Owner >= 0) return;
        if (b.HasPending) return;
        from.PossessionLock = .35f;
        // 7.2: a throw-in is thrown - two hands, from above the head - not kicked.
        bool thrown = IsThrowInHold(from);
        ReleaseSetPiece(from);
        // Phase 0.1: wind-up, then release at ball_contact (0.5 * 0.34s).
        if (thrown)
        {
            SetAction(from, "throw_in", .55f, .55f);
            // In his hands during the wind-up: it was lying over the line, so the
            // out-of-play check gave another throw-in before it was even thrown.
            float zl0 = Mx.HalfWidth - .15f;
            b.Pos = new Vector3(b.Pos.X, b.Pos.Y, Mx.Clamp(b.Pos.Z, -zl0, zl0));
            b.Vel = Vector3.Zero;
        }
        else SetAction(from, "kick", .34f, .50f, "pass");
        Vector3 aim = aimAt ?? to.Pos + Mx.Flat(to.Vel) * (through ? .55f : .22f);
        if (through && aimAt == null) aim += Mx.FlatDir(from.Pos, GoalPos(from.Team)) * 4f;
        float skill = from.Spec.Passing;
        float dist = Mx.FlatDist(b.Pos, aim);
        if (aimAt == null)
        {
            float estSpeed = through ? Mx.Clamp(dist * 0.9f, 10f, 24f) : Mx.Clamp(dist * 1.1f, 8f, 22f);
            float tBall = dist / MathF.Max(1f, estSpeed);
            float leadT = MathF.Min(tBall, through ? 0.85f : 0.35f);
            Vector3 recvLead = to.Pos + Mx.Flat(to.Vel) * leadT;
            if (through)
                recvLead += Mx.FlatDir(from.Pos, GoalPos(from.Team)) * MathF.Min(5f, 2f + tBall * 4f);
            // Only adopt lead if receiver can plausibly reach it around ball arrival.
            float recvMax = to.MaxSpeed;
            float recvAcc = Math.Clamp(9f + to.Spec.Pace * 6f + to.Spec.Defending * 3f, 8f, 18f);
            float tRecv = ArenaFC.Core.Football.PlayerPerception.TimeToReach(to.Pos, to.Vel, recvLead, recvMax, recvAcc);
            if (tRecv <= tBall + 0.30f)
            {
                aim = Vector3.Lerp(aim, recvLead, through ? 0.70f : 0.35f);
                dist = Mx.FlatDist(b.Pos, aim);
            }
        }
        Vector3 dir = Mx.FlatDir(b.Pos, aim);
        // Pass error grows with pressure, distance and difficulty (it was a flat
        // ~4 deg from skill alone, so AI passes almost never strayed - the main
        // source of throw-ins, corners and turnovers in real football).
        NearestOpponent(from, out float pressDist);
        float pressure = Mx.Clamp(1f - pressDist / 3f, 0f, 1f);
        float err = ((1f - skill) * 2.2f + (through ? .8f : 0f) + (lob ? .6f : 0f))
                    * (1f + pressure * .9f) * (1f + MathF.Max(0f, dist - 15f) / 30f);
        dir = Mx.Norm(dir + new Vector3(Rng.Signed() * err * .095f, 0, Rng.Signed() * err * .095f));
        // Weight error: slightly over- or under-hit.
        float weightErr = 1f + Rng.Signed() * ((1f - skill) * .16f + pressure * .07f);
        // Phase 2.3: pass type by context — driven for short, lofted for long,
        // threaded for through, chip for short lob.
        PassType passType = lob ? PassType.Chip
            : through ? PassType.Threaded
            : dist > 22f ? PassType.Lofted
            : PassType.Driven;
        // Speed from the distance to the target: ground passes arrive with a
        // weight that grows with the requested power; lofted/chipped balls
        // carry ~80% of the distance in the air and run on to the receiver.
        // #738: at FC 25 pace a pass is struck firmer and a long one hangs longer, as measured on eFootball 27
        bool fc25Weight = Options.Pace == PaceProfile.Fc25 && !thrown;
        float arrive = Mx.Clamp(power * .4f * (fc25Weight ? Fc25PassWeight : 1f), 3.5f, 9f);
        float speed = passType switch
        {
            PassType.Lofted => Mx.Clamp(dist * .8f / (fc25Weight ? Fc25LoftHang : 1.12f), 10f, 27f),
            PassType.Chip => Mx.Clamp(dist * .8f / .65f, 6f, 20f),
            _ => Mx.Clamp(GroundSpeedFor(dist, arrive), 6f, 27f),
        };
        speed = Mx.Clamp(speed * weightErr, 5f, 28f);
        float loftY = passType switch
        {
            PassType.Driven => .45f,
            PassType.Lofted => fc25Weight ? Fc25LoftHang * 9.81f * .5f : 5.5f,
            PassType.Threaded => .9f,
            PassType.Chip => 3.2f,
            _ => .45f,
        };
        // 3.3 curled passes: the spin used to be a random sign (pure error).  A
        // through ball or a long pass with an opponent in the lane is now bent
        // round him: launched on the far side of the line and curled back onto
        // the target (Magnus: accel = -spin * |v| * n, n = left of the pass line).
        float curve = 0f;
        if ((passType == PassType.Threaded || passType == PassType.Lofted) && skill > .45f && dist > 10f)
        {
            Vector3 n = new(-dir.Z, 0, dir.X);
            PlayerState? blocker = null; float bestPerp = 1.6f, blockSide = 0f;
            foreach (var q in State.Players)
            {
                if (q.Team == from.Team || q.SentOff || q.IsKeeper) continue;
                Vector3 rel = Mx.Flat(q.Pos - b.Pos);
                float along = Vector3.Dot(rel, dir), perp = Vector3.Dot(rel, n);
                if (along < dist * .15f || along > dist * .85f || MathF.Abs(perp) >= bestPerp) continue;
                bestPerp = MathF.Abs(perp); blocker = q; blockSide = perp >= 0f ? 1f : -1f;
            }
            if (blocker != null)
            {
                float launchSide = -blockSide;                        // go round the far side of him
                float spinMag = (passType == PassType.Threaded ? 4.5f : 3.5f) + 3f * skill;
                float t = dist / MathF.Max(6f, speed);
                float bend = MathF.Min(.5f * .055f * spinMag * speed * t * t * .6f, dist * .3f);
                Vector3 offsetAim = aim + n * (launchSide * bend);
                dir = Mx.Norm(Mx.FlatDir(b.Pos, offsetAim) + (dir - Mx.FlatDir(b.Pos, aim)));
                curve = launchSide * spinMag;
            }
        }
        b.HasPending = true; b.PendingKind = 1; b.PendingFrom = from.Index;
        if (aimAt != null && lob)
        {
            // A cross into an area: a real arc that arrives at head height over the
            // spot (it used to be a 3 m/s "chip" that skidded through the box at 17 m/s).
            float T = Mx.Clamp(dist / 17f, .75f, 1.35f);
            speed = dist / T * weightErr;
            loftY = (1.7f - Mx.BallRadius + .5f * 9.81f * T * T) / T;
        }
        if (thrown)
        {
            // Released from head height on a throwing arc: lands at the man's feet.
            float T = Mx.Clamp(dist / 13f, .45f, 1.2f);
            speed = Mx.Clamp(dist / T, 5f, 16f);
            loftY = (.3f - 2.1f + .5f * 9.81f * T * T) / T;
            curve = 0f;
        }
        b.PendingVel = dir * speed + new Vector3(0, loftY, 0);
        b.PendingSpin = new Vector3(0, curve, 0);
        b.PendingPos = from.Pos + dir * (thrown ? .25f : .55f) + new Vector3(0, thrown ? 2.1f : Mx.BallRadius + .03f, 0);
        if (thrown)
        {
            // Released over the line, not behind it (the taker stands just outside):
            // the throw used to start out of play and go straight back out.
            float zl = Mx.HalfWidth - .15f;
            b.PendingPos = new Vector3(b.PendingPos.X, b.PendingPos.Y, Mx.Clamp(b.PendingPos.Z, -zl, zl));
            b.PendingNoPickup = .30f;
        }
        b.PendingNoPickup = thrown ? .30f : .10f;
        b.PendingReceiver = to.Index; b.PendingTarget = aim;
        // Counted when the ball leaves the foot (FirePending), not at the wind-up:
        // a pass challenged mid-kick and tried again was counted two or three times.
        string passLabel = thrown ? "throws it" : aimAt != null && lob ? "crosses it" : passType switch
        {
            PassType.Driven => "drives it",
            PassType.Lofted => "lofts it long",
            PassType.Threaded => "threads it through",
            PassType.Chip => "chips it",
            _ => "passes",
        };
        Add(EventKind.Pass, $"{from.Spec.DisplayName} {passLabel} → {to.Spec.DisplayName}");
        if (Options.Offside && IsOffside(to, from))
        {
            Add(EventKind.Offside, $"Offside! {to.Spec.DisplayName} was in an offside position.");
            AwardFreeKick(1 - from.Team, b.Pos, false);
        }
    }

    /// <summary>Phase 2.4 shot type: Power (full charge), Placement (low
    /// charge, corners), Control (mid, skill-based), Volley (first-time aerial).</summary>
    private enum ShotType { Power, Placement, Control, Volley, Finesse, Chip, Low, Trivela }

    private void Shoot(PlayerState p, float charge, bool volley = false, ShotStyle style = ShotStyle.Auto, Vector2 aim = default)
    {
        var b = State.Ball;
        if (b.Owner != p.Index && !volley) return;
        if (volley && Mx.FlatDist(p.Pos, b.Pos) > 1.6f) return;
        if (b.HasPending) return;
        p.PossessionLock = .55f;
        // (Checked before ReleaseSetPiece clears MustPlayBall.)
        if (Options.Mode == 3 || (p.MustPlayBall && AtPenaltySpot(State.RestartPos))) { State.ShootoutShotTaken = true; State.ShootoutTimer = 0f; }
        ReleaseSetPiece(p);
        // Phase 0.2: volley plays the volley clip; release at ball_contact.
        // Phase 2.4: Dynamic Volley — first-time aerial (eFootball v6.0).
        bool isVolley = volley || (b.Pos.Y > .5f && b.Owner == p.Index);
        SetAction(p, isVolley ? "volley" : "kick", .40f, .50f, "shoot");
        int attack = SideSign(p.Team);
        Vector3 target = new(GoalPos(p.Team).X, Rng.Range(.4f, 2.0f), Rng.Range(-Mx.GoalHalfWidth * .78f, Mx.GoalHalfWidth * .78f));
        State.Xg[p.Team] += ShotXg(p, target);
        // Shot type: an explicit modifier (finesse LT+X, chip LB+X, low double-tap X),
        // otherwise by power.  Finesse used to be a hidden 50-65% power window.
        ShotType shotType = style == ShotStyle.Finesse ? ShotType.Finesse
            : style == ShotStyle.Trivela ? ShotType.Trivela
            : style == ShotStyle.Chip ? ShotType.Chip
            : style == ShotStyle.Low ? ShotType.Low
            : isVolley ? ShotType.Volley
            : charge > .75f ? ShotType.Power
            : charge < .35f ? ShotType.Placement
            : ShotType.Control;
        // Dedicated Sprite Forge clips for the chip and the trivela (same timing as "kick").
        if (shotType == ShotType.Chip) p.Action = "chip_shot";
        else if (shotType == ShotType.Trivela) p.Action = "trivela";
        // Phase 3: timed finishing — perfect timing window (charge 0.7-0.85).
        float timingQuality = 1f;
        if (Options.TimedFinishing)
        {
            float timingCenter = 0.775f;
            float timingDist = MathF.Abs(charge - timingCenter);
            timingQuality = timingDist < 0.075f ? 1f : timingDist < 0.15f ? 0.8f : timingDist < 0.25f ? 0.5f : 0.3f;
            p.ShotTimingQuality = timingQuality;
        }
        // (Phase 3 weak foot: now ShotModel.WeakFoot, applied to the spread.)
        // #352: aim and error from ShotModel - the stick, or for the AI the bigger gap
        // beside the keeper; spread from finishing, kind of finish, weak foot, body shape,
        // balance, pressure, fatigue and timing.  (The side used to be a coin toss and the
        // keeper's position was ignored: a third of AI shots went within 0.5 m of him.)
        NearestOpponent(p, out float shotPress);
        var plan = ShotModel.Plan(ShotInputFor(p, KindOf(shotType), shotPress, timingQuality, aim),
                                  Rng.Next(), Rng.Next(), Rng.Next(), Rng.Next(), Rng.Next(), Rng.Next());
        LastShotPlan = plan;
        ShotsByKind[(int)KindOf(shotType)]++; _lastShotKind = (int)KindOf(shotType); _lastShotFrom = p.Pos;
        target = plan.Target;
        if (shotType == ShotType.Chip) target.Y = MathF.Max(target.Y, Mx.GoalHeight * .7f);
        Vector3 dir = Mx.FlatDir(b.Pos, target);
        float dist = Mx.FlatDist(b.Pos, target);
        float err = 0f;
        float power = Mx.Lerp(17f, 31f, charge) * Mx.Lerp(.82f, 1.12f, p.Spec.Shooting);
        if (shotType == ShotType.Placement) power *= .75f;
        if (shotType == ShotType.Finesse) power *= .8f;
        if (shotType == ShotType.Trivela) power *= .9f;
        if (shotType == ShotType.Volley) power *= 1.05f;
        if (shotType == ShotType.Chip) power = Mx.Lerp(10f, 15f, charge) + dist * .12f;
        if (shotType == ShotType.Low) { power *= .95f; err *= .9f; }
        power *= (0.7f + timingQuality * 0.3f); // perfect timing = full power
        float loft = Mx.Lerp(.08f, .30f, charge) + (dist > 20f ? .06f : 0f);
        if (shotType == ShotType.Placement) loft *= .5f;
        if (shotType == ShotType.Finesse) loft *= .6f;
        if (shotType == ShotType.Trivela) loft *= .7f;
        if (shotType == ShotType.Volley) loft = .35f;
        if (shotType == ShotType.Chip) loft = .62f;                // up and over the keeper
        if (shotType == ShotType.Low) loft = .015f;                // skidding along the turf
        if (shotType is ShotType.Power or ShotType.Placement or ShotType.Control or ShotType.Finesse or ShotType.Trivela)
        {
            // 3.4: the shot is struck at a height at the goal line, not with a fixed
            // launch angle.  The old angle meant a well-timed shot from 16 m (charge
            // .78) cleared the bar every time and anything >=.7 from 24 m went over.
            // Aimed height by shot type, then what goes wrong: over-hitting (charge
            // past .85) leans back and lifts it, bad timing scatters it, sprinting
            // through the shot gets under it, the weak foot is less clean.
            // (#352: aimed height, timing, weak foot and balance are in the ShotModel plan.)
            float hT = target.Y;
            float overHit = MathF.Max(0f, charge - .85f) / .15f;
            hT += overHit * Rng.Range(.5f, 2.4f) * (1f + dist / 30f);   // worse from range
            if (p.Sprinting) hT += .3f;
            hT = MathF.Max(.12f, hT);
            float tFlight = dist / MathF.Max(8f, power) * 1.06f;
            float vy = (hT - b.Pos.Y) / tFlight - .5f * Mx.Gravity * tFlight;
            loft = Mx.Clamp(vy, 0f, power * .5f) / power;
        }
        b.HasPending = true; b.PendingKind = 1; b.PendingFrom = p.Index;
        // On target is judged on the line the shot is meant to finish on (a
        // finesse shot starts outside the post and bends back in).
        bool onTarget = IsOnTarget(b.Pos, dir * power + new Vector3(0, power * loft, 0), GoalPos(p.Team));
        Vector3 spin;
        if (shotType == ShotType.Finesse || shotType == ShotType.Trivela)
        {
            // 3.3: inside-foot curl.  Start the ball outside the far post and let
            // the Magnus force bend it back: a = k * spin * v (BallPhysics), so
            // the bend over the flight is ~0.5 a t^2.  Spin sign makes it curve
            // towards the middle of the goal (Cross(spin, v).Z = -spin * v.X).
            // Trivela (outside of the boot): the opposite shape - it starts on the
            // inside, towards the middle, and swerves out to the aimed post.
            float side = target.Z >= 0f ? 1f : -1f;
            if (shotType == ShotType.Trivela) side = -side;
            float spinMag = shotType == ShotType.Trivela
                ? 5.2f + p.Spec.Shooting * 3.0f
                : 3.2f + p.Spec.Shooting * 2.4f;
            float t = dist / MathF.Max(8f, power);
            // Outside-boot curl must overcome the initial inside-foot aim and
            // remain visible at the goal line; give the trivela its own stronger
            // bend while keeping finesse curl at the calibrated level.
            float bendScale = shotType == ShotType.Trivela ? .9f : .6f;
            float bend = MathF.Min(.5f * .055f * spinMag * power * t * t * bendScale, dist * .2f);
            Vector3 outside = new(target.X, target.Y, target.Z + side * bend);
            dir = Mx.Norm(Mx.FlatDir(b.Pos, outside) + (dir - Mx.FlatDir(b.Pos, target)));
            spin = new Vector3(0, side * MathF.Sign(dir.X) * spinMag, 0);
        }
        else spin = new Vector3(0, Rng.Signed() * (1f + p.Spec.Shooting * 2.2f), 0);
        b.PendingVel = dir * power + new Vector3(0, power * loft, 0);
        if (onTarget) State.ShotsOnTarget[p.Team]++;
        b.PendingSpin = spin;
        b.PendingPos = b.Pos + new Vector3(0, .05f, 0);
        b.PendingNoPickup = .22f;
        b.PendingReceiver = -1; b.PendingTarget = target;
        State.Shots[p.Team]++;
        string shotLabel = shotType switch
        {
            ShotType.Power => "smashes it",
            ShotType.Placement => "places it",
            ShotType.Finesse => "curls it",
            ShotType.Trivela => "goes outside of the boot",
            ShotType.Chip => "chips it",
            ShotType.Low => "drills it low",
            ShotType.Control => "shoots",
            ShotType.Volley => "volleys it",
            _ => "shoots",
        };
        // Timed finishing feedback
        if (Options.TimedFinishing)
        {
            string timingLabel = timingQuality >= 1f ? " (perfect timing!)"
                : timingQuality >= 0.8f ? " (good timing)"
                : timingQuality >= 0.5f ? " (early/late)"
                : " (poor timing)";
            shotLabel += timingLabel;
        }
        Add(EventKind.Shot, $"{p.Spec.DisplayName} {shotLabel}!");
    }

    /// <summary>Diagnostics: challenges started and how they ended, indexed by
    /// <see cref="DuelOutcome"/> (0 = started).  Engine-side counters, not match state:
    /// they are for the benchmark and the scenario tests, and never affect play.</summary>
    public readonly int[] DuelCounts = new int[6];

    /// <summary>#353: start a challenge.  Standing tackle / poke, a committed slide
    /// (longer reach, longer window, more foul risk, longer recovery) or, when sprinting
    /// in close, a shoulder charge.  Nothing is decided here: the challenge has a
    /// contact window (TackleDuel.Window) and is judged when the foot or body actually
    /// reaches the ball or the man (UpdateTackles).  A challenge that reaches nothing is
    /// a whiff and costs recovery time, so well-timed challenges beat button spam.</summary>
    private void AttemptTackle(PlayerState p, bool slide = false, bool powered = false)
    {
        var b = State.Ball;
        PlayerState? carrier = b.Owner >= 0 && b.Owner < State.Players.Length ? State.Players[b.Owner] : null;
        bool shoulder = powered && !slide && carrier != null && Mx.FlatDist(p.Pos, carrier.Pos) < 1.6f;
        var kind = slide ? TackleKind.Slide : shoulder ? TackleKind.Shoulder : TackleKind.Standing;
        p.TackleLock = slide ? 1.35f : .8f;
        // The clip's contact frame sits inside the window, so foot and ball meet on screen
        // when the sim judges them (window open + 40% of its length).
        var (open, close) = TackleDuel.Window(kind);
        float dur = slide ? .60f : shoulder ? .50f : .45f;
        SetAction(p, slide ? "slide" : shoulder ? "shoulder_charge" : "tackle", dur,
                  Mx.Clamp((open + (close - open) * .4f) / dur, .1f, .9f));
        p.Tackle = kind;
        p.TackleClock = 0f;
        DuelCounts[0]++;
        if (carrier == null || carrier.Team == p.Team) return;
        float d = Mx.FlatDist(p.Pos, carrier.Pos);
        Vector3 toBall = Mx.FlatDir(p.Pos, b.Pos);
        // Face the ball: the challenge goes where the defender is looking.
        if (d < 6f) p.Facing = toBall;
        if (slide && d < 6f)
        {
            // A slide is committed: the body travels along the ground towards the ball.
            float v = MathF.Max(Mx.Flat(p.Vel).Length(), 6.2f);
            p.Vel = toBall * v;
            p.Target = p.Pos + toBall * 3.2f;
        }
        // A HUMAN challenge button should visibly close the last couple of
        // metres.  AI already has three pressers, so lunging every AI tackle
        // would drag the whole defence into the carrier and re-create the
        // "players bunched together" scrum from the recording.
        bool humanChallenge = p.Index == State.Controlled
                              || (Options.AwayHuman && p.Index == State.ControlledAway);
        if (!slide && humanChallenge && d > 1.2f && d < 5.2f)
        {
            Vector3 lungeDir = Mx.FlatDir(p.Pos, carrier.Pos);
            p.Target = carrier.Pos - lungeDir * .7f;
            p.Vel += lungeDir * 1.6f;
            p.Pressing = true;
        }
    }

    private DuelInput DuelInputFor(PlayerState p, PlayerState carrier)
    {
        var b = State.Ball;
        float shield = 0f;
        float d = Mx.FlatDist(p.Pos, carrier.Pos);
        if (carrier.Shielding)
        {
            int strengthAttr = (int)(carrier.Spec.Bulk * 50f + carrier.Spec.Pace * 30f);
            shield = Shielding.Effectiveness(d, strengthAttr, carrier.Stamina);
            var (leanX, leanZ, rotY) = Shielding.GetPose(
                (p.Pos.X - carrier.Pos.X) / Math.Max(0.1f, d),
                (p.Pos.Z - carrier.Pos.Z) / Math.Max(0.1f, d), d, strengthAttr);
            carrier.ShieldLeanX = leanX; carrier.ShieldLeanZ = leanZ; carrier.ShieldRotY = rotY;
        }
        static DuelPlayer Of(PlayerState q) => new()
        {
            Pos = q.Pos, Vel = q.Vel, Facing = q.Facing,
            Defending = q.Spec.Defending, Pace = q.Spec.Pace, Passing = q.Spec.Passing,
            Bulk = q.Spec.Bulk, Stamina = q.Stamina,
        };
        return new DuelInput
        {
            Kind = p.Tackle, Defender = Of(p), Carrier = Of(carrier), Ball = b.Pos,
            Jockey = p.JockeyState, Shield = Mx.Clamp(shield, 0f, 1f) * .5f,
            CarrierDribbling = carrier.Dribbling,
            CarrierStriking = b.HasPending && b.PendingKind == 1 && b.PendingFrom == carrier.Index,
        };
    }

    /// <summary>#353: advance every challenge through its window.  The first tick the
    /// defender's foot reaches the ball, or his body the man, the duel is judged once.
    /// A window that closes with nothing reached is a whiff.</summary>
    private void UpdateTackles(float dt)
    {
        var S = State;
        foreach (var p in S.Players)
        {
            if (p.Tackle == TackleKind.None) continue;
            p.TackleClock += dt;
            var b = S.Ball;
            var (open, close) = TackleDuel.Window(p.Tackle);
            bool live = S.Phase == Phase.Play && !p.SentOff && b.Owner >= 0 && b.Owner < S.Players.Length
                        && S.Players[b.Owner].Team != p.Team;
            if (!live)
            {
                // The ball went (pass, shot, loose): nothing to meet. A loose ball is
                // picked up by the normal touch rules.
                if (p.TackleClock >= close || b.Owner >= 0) p.Tackle = TackleKind.None;
                continue;
            }
            var carrier = S.Players[b.Owner];
            // The challenge steps in: the standing foot / shoulder goes to the ball over the
            // wind-up and window (a slide already travels on its own velocity).
            if (p.Tackle != TackleKind.Slide && p.TackleClock < close)
            {
                Vector3 to = Mx.Flat(b.Pos - p.Pos);
                float gap = to.Length() - .55f;
                if (gap > 0f) p.Pos += Mx.Norm(to) * MathF.Min(gap, (p.Tackle == TackleKind.Shoulder ? 3.2f : 4.2f) * dt);
            }
            if (p.TackleClock < open) continue;
            var input = DuelInputFor(p, carrier);
            var g = TackleDuel.Contact(input);
            // #746 secure first touch: for a moment after his side wins the ball the new carrier can only be
            // robbed from in front - a challenge from behind or the side meets body, not ball
            if ((g.BallInReach || g.BodyInReach) && JustWon(carrier) && !FromFront(p, carrier))
                ApplyDuel(p, carrier, new DuelResult { Outcome = DuelOutcome.Miss, Geometry = g });
            else if (g.BallInReach || g.BodyInReach)
                ApplyDuel(p, carrier, TackleDuel.Resolve(input, Rng.Next(), Rng.Next()));
            else if (p.TackleClock >= close)
                ApplyDuel(p, carrier, new DuelResult { Outcome = DuelOutcome.Whiff, Geometry = g });
        }
    }

    private void ApplyDuel(PlayerState p, PlayerState carrier, in DuelResult r)
    {
        var b = State.Ball;
        var kind = p.Tackle;
        bool slide = kind == TackleKind.Slide;
        p.Tackle = TackleKind.None;
        DuelCounts[(int)r.Outcome]++;
        float recover = TackleDuel.RecoveryAfter(kind, r.Outcome);
        p.TackleLock = MathF.Max(p.TackleLock, recover);
        switch (r.Outcome)
        {
            case DuelOutcome.Clean:
            case DuelOutcome.Deflect:
            {
                // A successful tackle cancels any wind-up the carrier had started.
                b.HasPending = false; b.PendingKind = 0; b.PendingFrom = -1;
                carrier.PossessionLock = .45f;
                p.JockeyState = 0;
                // Near the touchline a challenge usually puts it out for a throw.
                float toLine = Mx.HalfWidth - MathF.Abs(carrier.Pos.Z);
                bool byLine = toLine < 7f;
                bool loose = r.Outcome == DuelOutcome.Deflect || (byLine && Rng.Next() < .45f);
                if (loose)
                {
                    Vector3 through = Mx.FlatDir(p.Pos, b.Pos);
                    float ang = Rng.Range(-1.0f, 1.0f);
                    Vector3 dir = new(through.X * MathF.Cos(ang) - through.Z * MathF.Sin(ang), 0,
                                      through.X * MathF.Sin(ang) + through.Z * MathF.Cos(ang));
                    if (byLine && Rng.Next() < .82f)
                        dir = Mx.Norm(dir * .4f + new Vector3(0, 0, MathF.Sign(carrier.Pos.Z)));
                    b.Owner = -1;
                    b.Vel = dir * Rng.Range(4f, slide ? 10f : 7f);
                    b.LastTouch = p.Index; b.LastTouchSide = p.Team;
                    b.NoPickup = .12f; b.FreeTime = 0f;
                    p.PossessionLock = .25f;
                    Add(EventKind.Tackle, $"{p.Spec.DisplayName} pokes it away!");
                }
                else
                {
                    b.Owner = p.Index;
                    p.PossessionLock = .12f;
                    b.Vel = Vector3.Zero;
                    p.TackleLock = MathF.Min(p.TackleLock, .25f);   // he has the ball: no recovery stumble
                    Add(EventKind.Tackle, $"{p.Spec.DisplayName} wins the ball!");
                }
                // The carrier loses his balance a little - and (#746) needs a moment before he can challenge back:
                // the man who has just been dispossessed lunging straight back in was half the ping-pong
                carrier.Vel *= .55f;
                carrier.TackleLock = MathF.Max(carrier.TackleLock, DispossessedRecovery);
                break;
            }
            case DuelOutcome.Foul:
                if (Options.Fouls) CommitFoul(p, carrier, slide);
                break;
            case DuelOutcome.Miss:
            case DuelOutcome.Whiff:
                // Beaten: the defender is off balance and the carrier goes past.
                p.Vel *= slide ? .15f : .40f;
                p.Pressing = false;
                p.JockeyState = 0;
                break;
        }
    }

    /// <summary>A challenge judged a foul: free kick or penalty, and the referee's card.</summary>
    private void CommitFoul(PlayerState p, PlayerState carrier, bool slide)
    {
        var b = State.Ball;
        {
            State.Fouls[p.Team]++;
            SetAction(carrier, "foul", 1.1f, .40f);
            carrier.Vel *= .2f;
            float ownGoalX = OwnGoalPos(p.Team).X;
            bool inBox = MathF.Abs(b.Pos.X - ownGoalX) < 16.5f && MathF.Abs(b.Pos.Z) < 20.16f;
            // Disciplinary rules.  Cards used to be a decorative counter that
            // incremented with no consequence whatsoever; now a booking is a
            // booking, a second yellow is a red, and a professional foul that
            // denies a clear run on goal can be a straight red.
            bool denial = IsDenyingGoal(carrier, p);
            // RefereeSystem (G9) had advantage, penalties, cards and injury all
            // implemented and nothing calling it.  Decisions now go through it,
            // so the referee is a single authority instead of four RNG rolls.
            // #570: real pace - real referees book ~1 foul in 6 (4 cards from ~24 fouls); ours booked ~1 in 3
            var decision = _referee.DecideFoul(inBox, denial, slide, false, slide ? .62f : .30f, RealPace ? .3f * RealCardSeverity : .3f);
            bool straightRed = decision == RefereeDecision.RedCard;
            bool booked = !straightRed && decision == RefereeDecision.YellowCard;
            bool injury = decision == RefereeDecision.Injury;
            if (injury)
            {
                // A dangerous tackle that hurts: booking plus treatment time.
                booked = true;
                AddStoppage(25f);
                Add(EventKind.Foul, $"{p.Spec.DisplayName} is hurt in the challenge.");
            }
            if (straightRed)
            {
                AddStoppage(45f);
                Add(EventKind.Foul, $"Foul! {p.Spec.DisplayName} denies a clear chance.");
                SendOff(p, "Straight red card");
            }
            else if (booked)
            {
                AddStoppage(20f);
                p.Cards++;
                State.YellowCards[p.Team]++;
                if (p.Cards >= 2) SendOff(p, "Second yellow card");
                else
                {
                    Add(EventKind.Card, $"Yellow card - {p.Spec.DisplayName} ({ClubShort(p.Team)})");
                    Add(EventKind.Foul, "Foul! Free kick.");
                }
            }
            else Add(EventKind.Foul, "Foul! Free kick.");
            if (inBox && Rng.Next() < .55f) AwardFreeKick(1 - p.Team, new Vector3(-SideSign(p.Team) * (Mx.HalfLength - 11f), 0, 0), true);
            else AwardFreeKick(1 - p.Team, b.Pos, false);
        }
    }

    private void AttemptSlide(PlayerState p) => AttemptTackle(p, true);

    public string ClubShort(int team) =>
        Clubs.All[team == 0 ? Options.HomeClub % Clubs.All.Length : Options.AwayClub % Clubs.All.Length].Short;

    /// <summary>True when the fouled player had a clear run on goal and this
    /// defender was the last one able to stop it (a red-card offence).</summary>
    private bool IsDenyingGoal(PlayerState carrier, PlayerState fouler)
    {
        Vector3 goal = GoalPos(carrier.Team);
        if (Mx.FlatDist(carrier.Pos, goal) > 30f) return false;
        foreach (var q in State.Players)
        {
            if (q.Team != fouler.Team || q.Index == fouler.Index || q.SentOff || q.IsKeeper) continue;
            if (Mx.FlatDist(q.Pos, carrier.Pos) < 5f) return false;   // cover is there
        }
        return true;
    }

    /// <summary>Where a sent-off player waits for the rest of the match.</summary>
    private static Vector3 TouchlinePos(PlayerState p) => new(
        Mx.Clamp(p.Pos.X, -Mx.HalfLength + 6f, Mx.HalfLength - 6f), 0f,
        p.Pos.Z >= 0 ? Mx.HalfWidth + 3.5f : -(Mx.HalfWidth + 3.5f));

    /// <summary>Dismiss a player: he leaves the pitch and takes no further part.
    /// Guards against reducing a side below two players so a small-sided match
    /// can always be restarted.</summary>
    private bool SendOff(PlayerState p, string reason)
    {
        if (p.SentOff) return false;
        int active = 0;
        int start = p.Team * Options.TeamSize;
        for (int i = start; i < start + Options.TeamSize && i < State.Players.Length; i++)
            if (!State.Players[i].SentOff) active++;
        if (active <= 2)
        {
            Add(EventKind.Card, $"{p.Spec.DisplayName} keeps his place - too few players left.");
            return false;
        }
        p.SentOff = true;
        State.RedCards[p.Team]++;
        if (State.Ball.Owner == p.Index) State.Ball.Owner = -1;
        if (State.Ball.HasPending && State.Ball.PendingFrom == p.Index)
        {
            State.Ball.HasPending = false; State.Ball.PendingFrom = -1;
            State.Ball.PendingKind = 0; State.Ball.PendingReceiver = -1;
        }
        p.Pos = TouchlinePos(p);
        p.Target = p.Pos;
        p.Vel = Vector3.Zero;
        p.Action = "sentoff";
        p.ActionTimer = 0f;
        ReleaseSetPiece(p);
        p.Pressing = false; p.Shielding = false; p.Dribbling = false; p.Sprinting = false;
        Add(EventKind.Card, $"{reason} - {p.Spec.DisplayName} ({ClubShort(p.Team)}) is off. " +
                            $"{active - 1} players left.");
        if (State.Controlled == p.Index) State.Controlled = FindNearestForTeam(p.Team, State.Ball.Pos, true);
        if (State.ControlledAway == p.Index) State.ControlledAway = FindNearestForTeam(p.Team, State.Ball.Pos, true);
        return true;
    }

    /// <summary>Phase 3: Header clearance — defender heads aerial ball away.</summary>
    /// <summary>A defender under pressure near his goal hacks it clear: long, lofted,
    /// towards the near touchline (it often goes out - a throw-in is a fine result).</summary>
    private void GroundClearance(PlayerState p)
    {
        var b = State.Ball;
        if (b.Owner != p.Index || b.HasPending) return;
        p.PossessionLock = .35f;
        ReleaseSetPiece(p);
        SetAction(p, "kick", .34f, .50f, "clear");
        int attack = SideSign(p.Team);
        float side = MathF.Abs(p.Pos.Z) > 4f ? MathF.Sign(p.Pos.Z) : (Rng.Next() < .5f ? -1f : 1f);
        Vector3 target = new(p.Pos.X + attack * Rng.Range(22f, 40f), 0, side * Rng.Range(Mx.HalfWidth * .55f, Mx.HalfWidth + 6f));
        Vector3 dir = Mx.FlatDir(b.Pos, target);
        float power = Rng.Range(17f, 25f) + p.Spec.Defending * 3f;
        b.HasPending = true; b.PendingKind = 1; b.PendingFrom = p.Index;
        b.PendingVel = dir * power + new Vector3(0, power * Rng.Range(.25f, .45f), 0);
        b.PendingSpin = new Vector3(0, Rng.Signed() * 2f, 0);
        b.PendingPos = p.Pos + dir * .55f + new Vector3(0, Mx.BallRadius + .03f, 0);
        b.PendingNoPickup = .3f;
        b.PendingReceiver = -1; b.PendingTarget = target;
        Add(EventKind.Info, $"{p.Spec.DisplayName} clears it!");
    }

    private void HeaderClearance(PlayerState p)
    {
        var b = State.Ball;
        if (b.Pos.Y < 0.8f || b.Pos.Y > 2.5f) return; // must be head-height
        if (Mx.FlatDist(p.Pos, b.Pos) > 1.5f) return;
        if (b.HasPending) return;

        p.PossessionLock = 0.4f;
        SetAction(p, "header", 0.5f, 0.5f);

        // Clear toward the wings (away from goal)
        int attack = SideSign(p.Team);
        Vector3 target = new(
            p.Pos.X + attack * 15f, // up the pitch, away from own goal
            0,
            (p.Pos.Z >= 0 ? 1f : -1f) * (Mx.HalfWidth + 4f) // out towards the near touchline
        );
        float power = 14f + p.Spec.Defending * 6f;
        float loft = 0.25f;
        // #517: close to his own line, with a forward at his back, a defender only gets a glance on it and
        // it skims off behind - the corner a cross usually earns (FC 25 has 3-8 corners a match; we had ~1,
        // every header clearance landing safely upfield).
        var own = OwnGoalPos(p.Team);
        bool contested = false;
        foreach (var q in State.Players)
            if (q.Team != p.Team && !q.SentOff && Mx.FlatDist(q.Pos, p.Pos) < 1.8f) { contested = true; break; }
        bool glance = Options.Pace == PaceProfile.Fc25 && MathF.Abs(own.X - p.Pos.X) < 16f && Rng.Next() < (contested ? .55f : .28f) * (1.2f - .4f * p.Spec.Defending);
        if (glance)
        {
            float zs = MathF.Abs(b.Pos.Z) > 1f ? MathF.Sign(b.Pos.Z) : Rng.Signed() >= 0 ? 1f : -1f;
            target = new Vector3(own.X - attack * 8f, 0, zs * (Mx.GoalHalfWidth + Rng.Range(2f, 16f)));
            power = Rng.Range(10f, 13f) + MathF.Abs(own.X - p.Pos.X) * .5f;
            loft = Rng.Range(.3f, .6f);
        }
        Vector3 dir = Mx.FlatDir(b.Pos, target);

        b.HasPending = true;
        b.PendingKind = 0; // clearance (not a shot)
        b.PendingFrom = p.Index;
        b.PendingVel = dir * power + new Vector3(0, power * loft, 0);
        b.PendingSpin = new Vector3(0, Rng.Signed() * 2f, 0);
        b.PendingPos = b.Pos + new Vector3(0, 0.1f, 0);
        b.PendingNoPickup = 0.3f;
        b.PendingReceiver = -1;
        b.PendingTarget = target;

        Add(EventKind.Info, glance ? $"{p.Spec.DisplayName} glances it behind!" : $"{p.Spec.DisplayName} heads it clear!");
    }

    /// <summary>The set-piece taker has played the ball.  Under the laws he may not
    /// touch it again until another player has (the audit found ~10% double
    /// touches), so he is locked out of possession briefly.</summary>
    private void ReleaseSetPiece(PlayerState p)
    {
        if (p.MustPlayBall)
        {
            // Follow-through only; touching it again before anyone else is an
            // offence the referee punishes (EnforceRestartLaws), not prevented.
            p.PossessionLock = MathF.Max(p.PossessionLock, .35f);
            State.SetPieceTaker = p.Index;
            State.SetPieceLeftFoot = false;
            State.SetPieceTimer = 0f;
        }
        p.MustPlayBall = false;
    }

    /// <summary>On a penalty spot (11 m out, centred).</summary>
    private static bool AtPenaltySpot(Vector3 pos)
        => MathF.Abs(MathF.Abs(pos.X) - (Mx.HalfLength - 11f)) < .4f && MathF.Abs(pos.Z) < .4f;

    /// <summary>A computer penalty in an offline match, waiting to be struck.</summary>
    private bool AiPenaltyPending()
    {
        var S = State;
        if (Options.Mode == 3 || Options.AwayHuman || S.Phase != Phase.Play || S.Ball.Owner < 0 || S.ShootoutShotTaken) return false;
        var o = S.Players[S.Ball.Owner];
        return o.Team == 1 && o.MustPlayBall && AtPenaltySpot(S.RestartPos);
    }

    /// <summary>Is the ball being held for a throw-in (on a touchline)?</summary>
    /// <summary>The taker is standing over a corner kick.</summary>
    private bool IsCornerKick(PlayerState taker)
        => taker.MustPlayBall && MathF.Abs(State.Ball.Pos.X) > Mx.HalfLength - 2.5f
           && MathF.Abs(State.Ball.Pos.Z) > Mx.HalfWidth - 2.5f;

    /// <summary>Stick to corner zone: towards the near post -1, neutral 0 (penalty
    /// spot), across to the far post +1.</summary>
    private float CornerAim(PlayerState p, Vector2 stick)
    {
        if (stick.LengthSquared() < .1f) return 0f;
        float across = -MathF.Sign(State.Ball.Pos.Z) * stick.Y;   // stick.Y is world Z
        return across > .55f ? 1f : across < -.2f ? -1f : 0f;
    }

    /// <summary>7.2: a corner into the box: near post (6 m out), penalty spot (11 m)
    /// or far post (8 m), on a real arc, to the attacker best placed for it.</summary>
    private void CornerDelivery(PlayerState p, float zone)
    {
        var S = State;
        int attack = SideSign(p.Team);
        Vector3 goal = GoalPos(p.Team);
        float near = MathF.Sign(S.Ball.Pos.Z);
        Vector3 spot = zone < 0f ? new Vector3(goal.X - attack * 6f, 0, near * 2.5f)
                     : zone > 0f ? new Vector3(goal.X - attack * 8f, 0, -near * 4f)
                     : new Vector3(goal.X - attack * 11f, 0, near * .5f);
        PlayerState? best = null; float bd = float.MaxValue;
        foreach (var q in S.Players)
        {
            if (q.Team != p.Team || q.Index == p.Index || q.IsKeeper || q.SentOff) continue;
            float d = Mx.FlatDist(q.Pos, spot);
            if (d < bd) { bd = d; best = q; }
        }
        if (best == null) return;
        best.Target = spot;
        PassTo(p, best, 20f, false, true, spot);
    }

    public bool IsThrowInHold(PlayerState taker)
        // Restart() changes Phase to Play as soon as the taker is placed. Keep
        // identifying the restart from the authoritative out-of-bounds restart
        // position, not Phase or Ball.Pos (the latter is clamped inside the line
        // during the thrower's wind-up).
        => taker.MustPlayBall
           && MathF.Abs(State.RestartPos.Z) >= Mx.HalfWidth - .6f
           && MathF.Abs(State.RestartPos.X) < Mx.HalfLength - 1.5f;

    private void AwardFreeKick(int side, Vector3 pos, bool penalty)
    {
        // Play stops: nobody carries on mid-tackle or mid-celebration through the
        // stoppage.  Only the fouled player (in "foul") keeps his reaction.
        foreach (var q in State.Players)
            if (q.Action != "foul") { q.Action = "idle"; q.ActionTimer = 0f; q.Pressing = false; q.JockeyState = 0; }
        State.Ball.Owner = -1;
        State.Ball.HasPending = false; State.Ball.PendingKind = 0; State.Ball.PendingFrom = -1;
        State.Ball.Vel = Vector3.Zero;
        State.RestartSide = side;
        State.RestartPos = pos;
        State.Phase = penalty ? Phase.Penalty : Phase.FreeKick;
        State.PhaseTimer = 1.5f;
    }

    private void Restart(int side, Vector3 pos, bool penalty)
    {
        State.Ball.Pos = RestartSpot(pos, State.Phase);
        State.Ball.Vel = Vector3.Zero;
        State.Ball.Spin = Vector3.Zero; State.Ball.Roll = Vector3.Zero;
        State.Ball.NoPickup = 0;
        int best;
        if (penalty && Options.Mode == 3)
        {
            // Shootout: the taker chosen by SetupShootoutKick (rotates through the outfield).
            best = State.ShootoutTaker >= 0 ? State.ShootoutTaker : ShootoutTakerFor(side);
        }
        else
        {
            best = RestartTaker(side, penalty ? Phase.Penalty : State.Phase, State.Ball.Pos);
            if (best < 0)
            {
                best = side * Options.TeamSize;
                for (int i = 0; i < Options.TeamSize; i++)
                {
                    int idx = side * Options.TeamSize + i;
                    if (idx < State.Players.Length && !State.Players[idx].SentOff) { best = idx; break; }
                }
            }
        }
        var taker = State.Players[best];
        State.RestartId++;
        // Your restart: the ring goes to the taker (it could stay on someone else,
        // so the throw / free kick button "did nothing").
        if (taker.Team == 0 && State.Controlled >= 0 && Options.Mode != ModeShootout) { State.Controlled = best; State.ControlLock = .5f; }
        else if (taker.Team == 1 && Options.AwayHuman && State.ControlledAway >= 0) State.ControlledAway = best;
        State.Ball.Owner = best;
        bool throwIn = State.Phase == Phase.ThrowIn;
        taker.Pos = TakerSpot(side, State.Phase, State.Ball.Pos);
        taker.Vel = Vector3.Zero;
        taker.Target = taker.Pos;
        taker.PossessionLock = 0;
        // Free kick / throw-in / corner / goal kick: taker must play the ball.
        // Penalties too: the taker shoots from the spot (and an idle human's kick is
        // taken for him after 8 s instead of the shootout waiting forever).
        taker.MustPlayBall = State.Phase == Phase.FreeKick || State.Phase == Phase.ThrowIn
                             || State.Phase == Phase.Corner || State.Phase == Phase.GoalKick
                             || penalty;
        taker.Facing = throwIn ? new Vector3(0, 0, -MathF.Sign(State.Ball.Pos.Z)) : Mx.FlatDir(taker.Pos, GoalPos(side));
        // Put AI opponents outside the restart radius before open play resumes.
        // Waiting for the next movement tick caused a one-frame encroachment at
        // some restarts, even though the referee then moved the players back.
        if (taker.MustPlayBall)
        {
            float required = RestartDistance(taker) + .5f;
            bool ownArea = OwnAreaRestart(taker);
            float ownGoalX = OwnGoalPos(side).X;
            foreach (var q in State.Players)
            {
                if (q.Team == side || q.SentOff || (penalty && q.IsKeeper)) continue;
                if (ownArea && InArea(q.Pos, ownGoalX))
                    q.Pos = OutsideArea(q.Pos, ownGoalX);
                if (Mx.FlatDist(q.Pos, State.Ball.Pos) < required)
                    q.Pos = OutsideCircle(State.Ball.Pos, q.Pos, required);
                q.Target = q.Pos;
                q.Vel = Vector3.Zero;
            }
        }
        // Phase 2.8: set-piece routines.
        bool isCorner = MathF.Abs(State.Ball.Pos.X) > Mx.HalfLength - 3f && MathF.Abs(State.Ball.Pos.Z) > Mx.HalfWidth - 3f;
        bool isThrowIn = State.Phase == Phase.ThrowIn;
        if (isCorner)
        {
            // Corner routine: every tall/forward player attacks a zone (near post,
            // penalty spot, far post, edge of the six-yard box); the rest hold.
            {
                int zi = 0; float nearZ = MathF.Sign(State.Ball.Pos.Z); int atk = SideSign(side); float gxa = GoalPos(side).X;
                Vector3[] zones = {
                    new(gxa - atk * 6f, 0, nearZ * 2.5f), new(gxa - atk * 11f, 0, 0f),
                    new(gxa - atk * 8f, 0, -nearZ * 4f), new(gxa - atk * 5.5f, 0, -nearZ * .5f),
                    new(gxa - atk * 15f, 0, nearZ * 5f) };
                foreach (var q in State.Players.Where(q => q.Team == side && q.Index != best && !q.IsKeeper && !q.SentOff)
                                               .OrderByDescending(q => (q.Spec.Height - 1.8f) * 3f + (q.Role == Role.Forward ? .3f : q.Role == Role.Defender ? .15f : 0f)))
                {
                    if (zi >= zones.Length) break;
                    q.Target = zones[zi++];
                }
            }
            int nearPost = -1, farPost = -1;
            foreach (var q in State.Players)
            {
                if (q.Team != side || q.Index == best) continue;
                if (q.Role == Role.Forward && nearPost < 0) nearPost = q.Index;
                else if (q.Role == Role.Defender && farPost < 0) farPost = q.Index;
            }
            if (nearPost >= 0)
            {
                var np = State.Players[nearPost];
                np.Target = new Vector3(GoalPos(side).X - SideSign(side) * 3f, 0, 0);
            }
            if (farPost >= 0)
            {
                var fp = State.Players[farPost];
                fp.Target = new Vector3(GoalPos(side).X - SideSign(side) * 5f, 0, Mx.Clamp(-State.Ball.Pos.Z * .3f, -6f, 6f));
            }
        }
        if (isThrowIn)
        {
            // Throw-in: teammates make runs to receive.
            foreach (var q in State.Players)
            {
                if (q.Team != side || q.Index == best) continue;
                if (q.Role == Role.Midfielder)
                    q.Target = State.Ball.Pos + new Vector3(SideSign(side) * 4f, 0, Mx.Clamp(-State.Ball.Pos.Z * .3f, -8f, 8f));
            }
        }
        // Opponents back the required distance: 9.15 m at free kicks, corners and
        // goal kicks (was 4 m), 2 m at a throw-in.  MovePlayer keeps them there
        // until the ball is played.
        float keepOff = throwIn ? 2f : 9.15f;
        foreach (var q in State.Players)
        {
            if (q.Team == side || q.SentOff || (penalty && q.IsKeeper)) continue;
            float qd = Mx.FlatDist(q.Pos, State.Ball.Pos);
            if (qd < keepOff)
            {
                q.Pos = OutsideCircle(State.Ball.Pos, qd > .05f ? q.Pos : OwnGoalPos(q.Team), keepOff + .3f);
                q.Target = q.Pos;
            }
        }
        // Goal kick / defending free kick in its own area: opponents outside the area.
        if (!penalty && !throwIn && taker.MustPlayBall && OwnAreaRestart(taker))
        {
            float ogx = OwnGoalPos(side).X;
            foreach (var q in State.Players)
                if (q.Team != side && !q.SentOff && InArea(q.Pos, ogx, .5f)) { q.Pos = OutsideArea(q.Pos, ogx); q.Target = q.Pos; }
        }
        // Penalty in a match: everyone except the taker and the keeper outside the
        // area and the arc.
        if (penalty && Options.Mode != ModeShootout)
        {
            float gx = MathF.Sign(State.Ball.Pos.X) * Mx.HalfLength;
            foreach (var q in State.Players)
            {
                if (q.Index == best || q.SentOff || (q.IsKeeper && q.Team != side)) continue;
                bool inArea = MathF.Abs(q.Pos.X - gx) < 16.5f + .5f && MathF.Abs(q.Pos.Z) < 20.16f + .5f;
                bool inArc = Mx.FlatDist(q.Pos, State.Ball.Pos) < 9.15f;
                if (inArea || inArc)
                {
                    q.Pos = new Vector3(gx - MathF.Sign(gx) * 18.5f, 0, Mx.Clamp(q.Pos.Z, -20f, 20f));
                    q.Target = q.Pos;
                }
            }
            var gkDef = State.Players[(1 - side) * Options.TeamSize];
            if (!gkDef.SentOff) { gkDef.Pos = new Vector3(gx - MathF.Sign(gx) * .3f, 0, 0); gkDef.Target = gkDef.Pos; }
        }
        State.Phase = Phase.Play;
        if (penalty)
        {
            // Shootout: the human side takes their own penalties; AI shoots at once.
            if (Options.Mode != 3)
            {
                // 7.3: match penalties use the shootout model - you aim and strike your
                // own (auto-taken after 8 s), and dive with your keeper on theirs.
                State.ShootoutTakerSide = side; State.ShootoutShotTaken = false;
                State.ShootoutTimer = 0f; State.ShootoutDive = 0;
                if (side == 0 || Options.AwayHuman)
                {
                    if (side == 0) { State.Controlled = best; State.ControlLock = .4f; }
                    Add(EventKind.Info, "Your penalty — aim with the stick, hold shoot and release.");
                }
                else Add(EventKind.Info, "Their penalty — hold left or right to dive, centre to stay big.");
            }
            else if (side == 0) Add(EventKind.Info, "Your penalty — aim and shoot!");
            else { State.ShootoutDive = 0; Add(EventKind.Info, "Their penalty — hold left or right to dive, centre to stay big."); }
        }
        Add(EventKind.Info, penalty ? "Penalty!" : "Back under way.");
    }

    /// <summary>Penalty shootout: record the kick, check the result, set up the next.</summary>
    private void ShootoutNext(bool scored)
    {
        var S = State;
        int side = S.ShootoutTakerSide;
        if (side == 0) { S.ShootoutKicksHome++; S.ShootoutHome.Add(scored); }
        else { S.ShootoutKicksAway++; S.ShootoutAway.Add(scored); }
        Add(EventKind.Info, scored
            ? $"Penalty scored! {S.Score[0]}-{S.Score[1]}"
            : $"Penalty missed! {S.Score[0]}-{S.Score[1]}");
        int kh = S.ShootoutKicksHome, ka = S.ShootoutKicksAway;
        int sh = S.Score[0], sa = S.Score[1];
        bool decided = ShootoutDecided(kh, ka, sh, sa);
        if (decided)
        {
            S.Phase = Phase.FullTime;
            S.PhaseTimer = 2f;
            Add(EventKind.Info, sh > sa ? "Shootout won! Champions!" : "Shootout lost.");
            return;
        }
        S.ShootoutTakerSide = 1 - side;
        SetupShootoutKick();
        S.Phase = Phase.Penalty;
        S.PhaseTimer = 1.5f;
    }

    /// <summary>Stage 3 (FC 25 pace): a team-mate of the carrier who is already in his spot keeps showing for the ball
    /// - a few metres either side of his line to it, switching every few seconds - as eFootball 27 / FC 25 players do
    /// (radar footage: outfield players under 2 m/s 27-30% of the time; ours stood on their spot 29% of it).  Off the
    /// spot, attacking the box, at a restart or out of possession: none.  Deterministic: from the match clock and his index.</summary>
    private Vector3 ShowForBall(PlayerState p)
    {
        if (Options.Pace != PaceProfile.Fc25 || p.IsKeeper || State.Phase != Phase.Play) return Vector3.Zero;
        if (Mx.FlatDist(p.Target, GoalPos(p.Team)) < 18f) return Vector3.Zero;   // box runs: near post, far post, spot
        int owner = State.Ball.Owner;
        if (owner < 0 || owner == p.Index || State.Players[owner].Team != p.Team) return Vector3.Zero;
        Vector3 toBall = Mx.Flat(State.Ball.Pos - p.Target);
        float dist = toBall.Length();
        if (dist < 6f || Mx.FlatDist(p.Target, p.Pos) > ShowRadius + 1.5f) return Vector3.Zero;
        Vector3 side = new Vector3(-toBall.Z, 0f, toBall.X) / dist;
        float realT = State.Clock / MathF.Max(1f, Options.TimeSpeed);
        float phase = realT / ShowPeriod + p.Index * .37f;
        float sign = ((int)MathF.Floor(phase) & 1) == 0 ? 1f : -1f;
        // and a step towards or away from the ball to open the angle, alternating on a different beat
        float depth = ((int)MathF.Floor(phase * .7f + .5f) & 1) == 0 ? 1.2f : -1.2f;
        return side * (sign * ShowRadius) + toBall / dist * depth;
    }
    /// <summary>Stage 3 (FC 25 pace): a defender the carrier has already gone past - not the presser or a man containing him - recovers
    /// on a lane RecoveryWidth wide of the carrier's path towards his own goal rather than running at the carrier's heels.
    /// With the footage's slower sprint (7.5 m/s with the ball, was 8.8) the beaten men otherwise trail within 10 m of
    /// him: the #745 sprint-dribble crowding gate (<= 3 opponents within 10 m) went 2.9 -> 3.2.</summary>
    private Vector3 RecoveryLane(PlayerState p)
    {
        if (Options.Pace != PaceProfile.Fc25 || p.IsKeeper || p.Pressing || p.JockeyState == 2 || State.Phase != Phase.Play)
            return Vector3.Zero;
        int owner = State.Ball.Owner;
        if (owner < 0 || State.Players[owner].Team == p.Team) return Vector3.Zero;
        var carrier = State.Players[owner];
        Vector3 toGoal = Mx.FlatDir(carrier.Pos, OwnGoalPos(p.Team));
        Vector3 rel = Mx.Flat(p.Pos - carrier.Pos);
        if (Vector3.Dot(rel, toGoal) > -1f || rel.Length() > 14f) return Vector3.Zero;   // goal-side of him, or well away
        Vector3 tRel = Mx.Flat(p.Target - carrier.Pos);
        Vector3 side = new Vector3(-toGoal.Z, 0f, toGoal.X);
        float lat = Vector3.Dot(tRel, side);
        if (MathF.Abs(lat) >= RecoveryWidth) return Vector3.Zero;
        float sgn = MathF.Abs(lat) > .5f ? MathF.Sign(lat) : (Vector3.Dot(rel, side) >= 0f ? 1f : -1f);
        return side * (sgn * RecoveryWidth - lat);
    }
    public const float RecoveryWidth = 8f;

    public const float ShowRadius = 2.6f, ShowPeriod = 2.8f;
    /// <summary>#758 item 13: a wide player more than DeepCrossDepth m from goal crosses with this per-decision chance
    /// (was the same .3 as from 18-26 m).</summary>
    public const float DeepCrossDepth = 26f, DeepCrossChance = .08f;

    private void MovePlayer(PlayerState p, float dt, PlayerCommand cmd, bool human)
    {
        Vector3 wish = Vector3.Zero;
        bool sprint = false;
        if (human && cmd.Move.LengthSquared() > .01f)
        {
            wish = new Vector3(cmd.Move.X, 0, cmd.Move.Y);
            if (wish.LengthSquared() > 1f) wish = Vector3.Normalize(wish);
            sprint = cmd.Sprint;
            p.Target = p.Pos + wish * 3f;
        }
        else
        {
            Vector3 d = Mx.Flat(p.Target + ShowForBall(p) + RecoveryLane(p) - p.Pos);
            if (d.Length() > .35f) wish = Mx.Norm(d);
            // Assisted dribble/positioning keeps the match flowing when the human lets
            // go of the stick; active stick input always overrides p.Target above.
            // Calibrated against real tracking (SkillCorner open data, A-League): players
            // averaged 2.1 m/s and sprinted (>7 m/s) 0.6% of the time; ours ran 4.3 m/s
            // and sprinted 11%.  Off the ball a player now walks/jogs to a target that is
            // close, runs to one further away, and sprints only to a far target or a duel.
            float dist = d.Length();
            // (a forward attacking the box for a cross - RunType 5 - also goes hard)
            // Close down at a controlled run inside 7 m; only sprint while
            // pressing when there is still ground to cover. This trims the
            // high-speed tail without slowing ordinary recovery runs.
            bool pressingSprint = p.Pressing && dist > 7f;
            bool urgent = pressingSprint || (p.RunType == 5 && State.Ball.Owner >= 0)
                          || (State.Ball.Owner < 0 && Mx.FlatDist(p.Target, BallFocus()) < 3f);
            bool fc25 = Options.Pace == PaceProfile.Fc25;
            sprint = !human && (dist > (urgent ? (fc25 ? 4f : 5f) : (fc25 ? 14f : 24f)) || pressingSprint) && p.Stamina > .25f;
            // #758: an AI carrier with grass in front of him - from the halfway line on, or down a wing - runs
            // into it at full speed, as real players and eFootball / FC 25 carriers do (ours jogged at 3.3 m/s).
            // ... and the defenders it has run past turn and sprint back goal-side: a defender the ball is already
            // behind (nearer his own goal than he is) recovers at full speed, not at a jog (#758).
            if (!human && !p.IsKeeper && State.Ball.Owner >= 0 && State.Players[State.Ball.Owner].Team != p.Team
                && p.Stamina > .3f && (p.Pos.X - State.Ball.Pos.X) * SideSign(p.Team) > 2f)
                sprint = true;
            if (!human && State.Ball.Owner == p.Index && !p.MustPlayBall && wish.LengthSquared() > 0f
                && p.Stamina > .3f && CarrierHasSpace(p, wish))
                sprint = true;
            if (!urgent && !sprint && wish.LengthSquared() > 0f)
            {
                // Arrival in real units: walk (<2 m away), jog (~2.5-3.5 m/s up to 10 m),
                // run (~5 m/s) to 20 m; sprint beyond (above).
                float want = dist < 2f ? 1.0f + dist * .35f : dist < 10f ? 2.2f + (dist - 2f) * .16f : 3.5f + MathF.Min(1f, (dist - 10f) / 10f) * 1.6f;
                if (fc25 && !p.IsKeeper)
                {
                    // #348: FC 25 jogs and runs quicker (keepers still shuffle).  Stage 3 (radar footage, 22 Dec): in
                    // eFootball 27 and FC 25 outfield players are under 2 m/s only 27-30% of the time and cover ~200 m a
                    // minute (ours 56%, 130 m): they keep moving into shape rather than easing up a few metres short.
                    want *= OffBallPaceFc25;
                    if (dist > .8f) want = MathF.Max(want, OffBallJogFloorFc25);
                }
                // #758: a carrier's target is a dribble point a few metres ahead - that is not "arriving", he runs with
                // it: about 4.6 m/s with nobody within 6 m, 3.4 m/s when closed down (real carriers ~4-6 m/s).
                if (State.Ball.Owner == p.Index && !p.MustPlayBall)
                {
                    NearestOpponent(p, out float od);
                    want = MathF.Max(want, od > 6f ? 4.6f : 3.4f);
                }
                float top = p.MaxSpeed * Mx.Lerp(.72f, 1f, p.Stamina);
                wish *= MathF.Min(1f, want / MathF.Max(1f, top));
            }
        }
        // Restart taker must play the ball, not run off with it.
        // An AI taker stands over the ball until he plays it.  A human is free to
        // move: carrying it away is a free kick against him (EnforceRestartLaws),
        // and opponents are free to encroach and be cautioned for it.
        bool stick = human && cmd.Move.LengthSquared() > .01f;
        // Contain: hold A (E) without the ball - the player moves goal-side of the
        // carrier and stays 2 m off him.  The stick still overrides.
        if (human && !stick && cmd.Contain && State.Ball.Owner >= 0 && State.Players[State.Ball.Owner].Team != p.Team)
        {
            var c = State.Players[State.Ball.Owner];
            Vector3 spot = c.Pos + Mx.FlatDir(c.Pos, OwnGoalPos(p.Team)) * 2f;
            wish = Mx.Flat(spot - p.Pos).Length() > .3f ? Mx.Norm(Mx.Flat(spot - p.Pos)) : Vector3.Zero;
            p.Facing = Mx.FlatDir(p.Pos, c.Pos);
        }
        if (human && p.JockeyState > 0) { sprint = false; }
        if (p.MustPlayBall && !stick) { wish = Vector3.Zero; p.Vel = Vector3.Zero; }   // only the stick moves a taker
        // Shootout: the stick aims the kick; the taker stays on the spot.  Walking
        // off with it turned the shootout into a free kick and open play.
        if (IsShootout && p.MustPlayBall) { wish = Vector3.Zero; p.Vel = Vector3.Zero; }
        if (!stick && State.Ball.Owner >= 0 && State.Ball.Owner != p.Index)
        {
            // AI players (and the assist when a human lets go of the stick) go
            // round the restart circle rather than through it - by choice; a human
            // steering into it is free to, and is cautioned.
            var holder = State.Players[State.Ball.Owner];
            if (holder.MustPlayBall && holder.Team != p.Team && wish.LengthSquared() > 0f)
            {
                // Wide margin: players carry momentum (turns are weight-limited), so
                // they must start steering away well before the 9.15 m line.
                float need = RestartDistance(holder) + 1.6f;
                Vector3 next = p.Pos + wish * 2f;
                if (Mx.FlatDist(next, State.Ball.Pos) < need)
                {
                    Vector3 rim = State.Ball.Pos + Mx.FlatDir(State.Ball.Pos, p.Pos) * need;
                    Vector3 tangent = new(-(rim - State.Ball.Pos).Z, 0, (rim - State.Ball.Pos).X);
                    wish = Mx.Norm(Mx.Flat(rim - p.Pos) + Mx.Norm(tangent) * MathF.Sign(Vector3.Dot(tangent, wish) + 1e-4f));
                }
            }
        }
        p.Sprinting = sprint;
        float fatigue = Mx.Lerp(.72f, 1f, p.Stamina);
        // Phase 2.9 preset: Authentic is slightly slower, Competitive faster.
        float presetPace = Options.Preset == MatchPreset.Authentic ? .94f : 1.03f;
        bool fc25Pace = Options.Pace == PaceProfile.Fc25 && !p.IsKeeper;   // stage 3 measured outfield running only
        float speed = p.MaxSpeed * fatigue * presetPace * (sprint ? (fc25Pace ? Locomotion.Fc25SprintBoost : 1.42f) : 1f)
                      * (p.Pressing ? (fc25Pace ? Locomotion.Fc25PressBoost : 1.12f) : 1f);
        if (p.Action == "tackle") speed *= 1.35f;
        if (human && p.JockeyState > 0) speed *= .72f;           // jockeying: short side-on steps
        if (p.Dribbling) speed *= .88f;
        // Phase 0.2: plant feet while trapping/controlling (first touch).
        // Phase 0.2: plant feet while trapping/controlling (first touch).  (#350 times the
        // contact to the ball's closest approach, so he no longer needs to chase it.)
        if (p.ActionTimer > 0f && (p.Action == "trap" || p.Action == "chest_control" || p.Action == "header"))
            speed *= .30f;
        // Phase 2.2: explosive burst (FC-style) — short acceleration spike.
        p.DribbleBurstCd = MathF.Max(0f, p.DribbleBurstCd - dt);
        float burst = 0f;
        if (p.Dribbling && p.DribbleBurstCd <= 0f && sprint && p.Stamina > .4f)
        {
            burst = .35f;
            p.DribbleBurstCd = Rng.Range(1.2f, 2.5f);
            p.Stamina = MathF.Max(.1f, p.Stamina - .06f);
        }
        speed *= (1f + burst);
        Vector3 targetVel = wish * speed;
        // Phase 2.2: momentum-limited turns (eFootball weight) — turning
        // against velocity costs speed; Explosive archetype turns faster.
        float turnCost = 1f;
        if (p.Dribbling && wish.LengthSquared() > .01f)
        {
            Vector3 curDir = Mx.Norm(Mx.Flat(p.Vel));
            Vector3 wishDir = Mx.Norm(wish);
            float dot = Vector3.Dot(curDir, wishDir);
            float archetypeTurn = p.Spec.Archetype == Archetype.Explosive ? .85f
                                : p.Spec.Archetype == Archetype.Lengthy ? 1.1f : 1f;
            turnCost = Mx.Clamp(1f - (1f - dot) * .25f * archetypeTurn, .6f, 1f);
            p.DribbleMomentum = Mx.Lerp(p.DribbleMomentum, dot, dt * 4f);
        }
        // #348: tapering acceleration, harder braking, limited grip across - a sharp turn at pace is a
        // plant and go (Locomotion).  The dribble turn cost above still takes pace off the carrier.
        var lim = Locomotion.For(Options.Pace, human, sprint, p.Pressing, p.Dribbling, p.Spec.Archetype, p.IsKeeper);
        // a tackle is a lunge, all-out from the first step whatever the running build-up (stage 3: FC 25 running
        // acceleration came down from 13 to 5.4 m/s^2 to match the footage; the lunge keeps its old bite)
        if (p.Action == "tackle") { lim.AccelPeak = MathF.Max(lim.AccelPeak * 1.3f, Locomotion.LungeAccel); lim.TaperSpeed = MathF.Max(lim.TaperSpeed, 10.5f); lim.Grip *= 1.2f; }
        if (p.Dribbling) lim.AccelPeak *= turnCost;
        if (p.IsKeeper)
        {
            // keepers shuffle, set and spring within a few metres: the keeper model (#354) was tuned on the
            // old responsive rule, which is kept for them
            float ka = (human ? 18f : p.Pressing ? 16f : 12f) * dt * (sprint ? 1.25f : 1f);
            p.Vel = Mx.MoveTowards(p.Vel, targetVel, ka);
        }
        else p.Vel = Locomotion.Step(p.Vel, targetVel, dt, lim);
        p.Pos += p.Vel * dt;
        p.Pos.Y = 0;
        // Engine badge: a bigger tank, so the same sprints cost less.
        float drain = p.Spec.Badges.Contains(Badge.Engine) ? .7f : 1f;
        if (p.Shielding) p.Stamina = MathF.Max(.08f, p.Stamina - dt * .12f * drain);
        else if (sprint) p.Stamina = MathF.Max(.08f, p.Stamina - dt * .055f * drain);
        else p.Stamina = MathF.Min(1f, p.Stamina + dt * .022f);
        float planar = Mx.Flat(p.Vel).Length();
        if (planar > .15f) p.Facing = Mx.Norm(Mx.Lerp(p.Facing, Mx.Flat(p.Vel), MathF.Min(1f, dt * 7f)));
        else if (State.Ball.Owner == p.Index || p.IsKeeper) p.Facing = Mx.Norm(Mx.Lerp(p.Facing, Mx.FlatDir(p.Pos, GoalPos(p.Team)), MathF.Min(1f, dt * 5f)));
        p.AnimPhase += dt * (2.2f + planar * (p.Sprinting ? 1.9f : 1.5f) + (p.Dribbling ? 3.2f : 0f));
        if (p.ActionTimer <= 0) p.Action = planar > 1.2f ? "run" : "idle";
        // Personal space prevents target convergence from turning into a stack.
        // The coordinated press assignment above leaves more players on shape.
        foreach (var q in State.Players)
        {
            if (q.Index == p.Index) continue;
            Vector3 diff = Mx.Flat(p.Pos - q.Pos);
            float dd = diff.Length();
            if (dd <= .001f || dd >= 1.2f) continue;
            // #353: a challenge is body on body - the challenger and the carrier may close
            // to shoulder to shoulder (0.6 m between centres), never through each other.
            float space = (p.Tackle != TackleKind.None && q.Index == State.Ball.Owner)
                          || (q.Tackle != TackleKind.None && p.Index == State.Ball.Owner) ? .60f : 1.2f;
            if (dd < space) p.Pos += Mx.Norm(diff) * (space - dd) * .65f;
        }
        // Only the carrier and the nearest presser should be right on top of the ball.
        // IMPORTANT: only while the ball is OWNED.  Around a loose ball everybody
        // must be allowed to converge, or nobody ever reaches pickup range.
        if (State.Ball.Owner >= 0 && p.Index != State.Ball.Owner && !p.Pressing && p.Tackle == TackleKind.None)
        {
            Vector3 away = Mx.Flat(p.Pos - State.Ball.Pos);
            float bd = away.Length();
            if (bd > .001f && bd < 1.8f) p.Pos += Mx.Norm(away) * (1.8f - bd) * .42f;
        }
        p.Pos.X = Mx.Clamp(p.Pos.X, -Mx.HalfLength - 2.5f, Mx.HalfLength + 2.5f);
        p.Pos.Z = Mx.Clamp(p.Pos.Z, -Mx.HalfWidth - 2.5f, Mx.HalfWidth + 2.5f);
    }

    /// <summary>Speed-proportional rolling drag (1/s) on grass.</summary>
    public const float RollDrag = .30f;
    /// <summary>Constant rolling resistance (m/s²) on dry grass. Tuned to the FIFA
    /// Quality ball-roll test: released from a 1 m ramp (about 3.4 m/s) a ball rolls
    /// 4-10 m. 0.6 gives about 4.8 m (1.0 gave 3.6 m: the ball died too soon).</summary>
    public const float RollResistance = 0.6f;

    /// <summary>A ball's angular velocity as it leaves the foot. Ground passes are
    /// struck through the top half and roll at once; driven low balls carry some
    /// forward roll; lofted balls leave with little, so they skid and lose pace on
    /// landing until friction spins them up.</summary>
    public static Vector3 LaunchRoll(Vector3 vel)
    {
        Vector3 rolling = ArenaFC.Core.Football.BallTrajectory.RollingSpinFor(new Vector3(vel.X, 0f, vel.Z));
        if (vel.Y < .5f) return rolling;
        return vel.Y > 3f ? rolling * LoftedLaunchRoll : rolling * .5f;
    }
    /// <summary>Forward roll a lofted ball leaves the foot with, as a fraction of rolling.</summary>
    public const float LoftedLaunchRoll = .5f;
    /// <summary>#738, FC 25 pace: how much firmer a ground pass arrives, and a lofted pass's time in the air (s).  Through the
    /// radar tracker eFootball 27's 6-10 / 10-15 / 15-20 / 20-30 m balls average 11.0 / 11.5 / 13.4 / 12.8 m/s; ours were
    /// 9.7 / 10.5 / 15.1 / 18.0 (weight 1, hang 1.12) and are 10.7 / 11.6 / 12.5 / 15.7 with these.</summary>
    public const float Fc25PassWeight = 1.3f, Fc25LoftHang = 1.5f;

    /// <summary>Launch speed for a ground ball to cover <paramref name="dist"/> metres
    /// and still be travelling at <paramref name="arrive"/> m/s when it gets there,
    /// under the rolling model in <see cref="BallPhysics"/>. Deterministic bisection.</summary>
    public static float GroundSpeedFor(float dist, float arrive)
    {
        const float K = RollDrag, A = RollResistance;
        float lo = arrive, hi = 40f;
        for (int i = 0; i < 24; i++)
        {
            float m = (lo + hi) * .5f;
            float d = (m - arrive) / K - A / (K * K) * MathF.Log((K * m + A) / (K * arrive + A));
            if (d < dist) lo = m; else hi = m;
        }
        return lo;
    }

    // ---- #349 Dribbling: real touches, the ball rolls free in between ----
    /// <summary>Touches taken while carrying the ball (telemetry, not match state).</summary>
    public int DribbleTouches;
    /// <summary>Carries that ended because a touch ran too far or an opponent reached
    /// the ball between touches (telemetry).</summary>
    public int HeavyTouchLosses;
    /// <summary>Ball-to-carrier distances (m) sampled while carrying above 5.5 m/s, for the
    /// dribble benchmark. Only recorded when <see cref="RecordDribbleSamples"/> is set.</summary>
    public readonly List<float> SprintCarryDistances = new();
    public bool RecordDribbleSamples;

    /// <summary>Time between touches (s) when carrying at <paramref name="speedT"/> of
    /// top speed: close control ~0.4 s, jog ~0.7 s, sprint ~1.1 s (a touch every 3-5
    /// strides), and a knock-on sprint longer still.</summary>
    internal static float TouchInterval(float speedT, bool closeControl, bool knockOn)
    {
        float t = closeControl ? Mx.Lerp(.28f, .48f, speedT) : Mx.Lerp(.36f, .88f, speedT);
        return knockOn ? t * 1.45f : t;
    }

    /// <summary>The carrier's ball.  It used to be re-placed a fixed 0.15-0.68 m in front
    /// of him every tick, moving at exactly his speed, so it looked glued on.  Now he
    /// touches it on every few strides: each touch sends it ahead faster than he is
    /// running, it slows at the #401 rolling rate (closed form, along his line) and he
    /// catches it for the next touch.  Its true speed drives the spin the view draws.
    /// Held at the foot instead for a keeper's hands, a set piece, standing still,
    /// shielding, or the wind-up of a pass or shot.  A heavy touch can be lost.</summary>
    private void CarryBall(PlayerState owner, float dt)
    {
        var b = State.Ball;
        Vector3 f = Mx.Norm(Mx.Flat(owner.Facing));
        if (f.LengthSquared() < .1f) f = new Vector3(1, 0, 0);
        float planar = Mx.Flat(owner.Vel).Length();
        float speedT = Mx.Clamp(planar / 7f, 0f, 1f);
        Vector3 dir = planar > .3f ? Mx.Norm(Mx.Flat(owner.Vel)) : f;
        bool releasing = b.HasPending && b.PendingKind == 1 && b.PendingFrom == owner.Index;
        bool held = owner.IsKeeper || owner.MustPlayBall || owner.Shielding || releasing || planar < .9f;
        b.Spin = Vector3.Zero;
        if (b.CarryOwner != owner.Index)
        {
            // New carry: start from wherever the ball is relative to him.
            b.CarryOwner = owner.Index;
            b.CarryPos = b.Pos;
            b.CarryLead = Mx.Clamp(Vector3.Dot(Mx.Flat(b.Pos - owner.Pos), dir), .25f, 1.2f);
            b.CarryGap = 0f;
            b.SinceTouch = 0f;
            b.TouchDue = -1f;
        }
        b.SinceTouch += dt;
        float lead;
        Vector3 relVel;
        if (held)
        {
            float footLead = owner.IsKeeper ? .4f : Vector3.Dot(Mx.Flat(FootBallSpot(owner) - owner.Pos), dir);
            // Drawn in to the foot over a few frames (a set-up touch), never teleported.
            b.CarryLead += (footLead - b.CarryLead) * (owner.IsKeeper || owner.MustPlayBall ? 1f : 1f - MathF.Exp(-12f * dt));
            b.CarryGap = 0f; b.SinceTouch = 0f;
            lead = b.CarryLead;
            relVel = Vector3.Zero;
            b.TouchIn = -1f;
            b.TouchDue = -1f;
        }
        else
        {
            // Rolling deceleration at his speed (#401: resistance + drag + air).
            float decel = RollResistance + RollDrag * planar + .0035f * planar * planar;
            float t = b.SinceTouch;
            float gNow = b.CarryGap - decel * t;          // ball speed relative to him
            lead = b.CarryLead + b.CarryGap * t - .5f * decel * t * t;
            float touchAt = .38f + .1f * speedT;           // ball back at the striking foot
            // #924: the touch comes when it was due (TouchIn told the view), not when a change of stride since
            // moves the roll; a ball that has dropped well behind his foot is still played at once
            bool due = b.TouchDue >= 0f ? t >= b.TouchDue : lead <= touchAt && gNow <= 0f && t > .12f;
            if (due || lead < .08f)
            {
                // Touch: lengths shrink under pressure; a knock-on needs space ahead.
                float nearestOpp = 99f;
                foreach (var q in State.Players)
                    if (q.Team != owner.Team && !q.SentOff) nearestOpp = MathF.Min(nearestOpp, Mx.FlatDist(q.Pos, owner.Pos));
                float pressure = Mx.Clamp((5f - nearestOpp) / 3.5f, 0f, 1f);
                bool close = owner.Dribbling || pressure > .6f;
                bool knock = planar > 5.5f && pressure < .2f;
                float interval = TouchInterval(speedT, close, knock) * (1f - .55f * pressure);
                // Touch quality: technique and archetype set the error; pressure adds to it.
                float skill = Mx.Clamp(owner.Spec.Passing * .7f + (owner.Spec.Archetype == Archetype.Controlled ? .25f : .1f), .2f, 1f);
                float paceNoise = 1f + TouchNoise(owner.Index) * ((1f - skill) * .3f + (nearestOpp < 2.5f ? .12f : 0f)) * speedT;
                // A ball sent g faster than him opens a gap of g^2/2a and is caught after 2g/a.
                b.CarryLead = MathF.Max(lead, touchAt);
                b.CarryGap = decel * interval * .5f * MathF.Max(.5f, paceNoise);
                b.SinceTouch = 0f;
                lead = b.CarryLead;
                gNow = b.CarryGap;
                DribbleTouches++;
            }
            relVel = dir * gNow;
            // when the ball, rolling ahead and slowing, is back at the striking foot: the later root of
            // lead(t) = touchAt (or now, if it is already there)
            {
                if (b.TouchDue < 0f || b.SinceTouch == 0f)
                {
                    float c = b.CarryLead - touchAt, disc = b.CarryGap * b.CarryGap + 2f * decel * c;
                    b.TouchDue = MathF.Max(.12f, decel > 1e-4f && disc >= 0f ? (b.CarryGap + MathF.Sqrt(disc)) / decel : 9f);
                }
                b.TouchIn = MathF.Max(0f, b.TouchDue - b.SinceTouch);
                b.TouchLead = touchAt;
            }
            if (RecordDribbleSamples && planar > 5.5f) SprintCarryDistances.Add(Mx.FlatDist(b.CarryPos, owner.Pos));
            // Lost it: a heavy touch ran too far, or an opponent got to the ball first.
            if (lead > 4.2f) { PlaceCarried(owner, dir, lead, relVel); LoseCarry(owner); return; }
            // (a normal knock-on stays under ~1.3 m; 1.6 m is a genuinely heavy touch)
            if (lead > 1.6f)
            {
                Vector3 ballAt = owner.Pos + dir * lead;
                foreach (var q in State.Players)
                {
                    if (q.Team == owner.Team || q.SentOff || !IsActive(q) || q.TackleLock > 0f) continue;
                    if (Mx.FlatDist(q.Pos, ballAt) < .6f) { PlaceCarried(owner, dir, lead, relVel); LoseCarry(owner); return; }
                }
            }
        }
        PlaceCarried(owner, dir, lead, relVel);
    }

    /// <summary>Put the carried ball <paramref name="lead"/> m along his line, eased so a
    /// change of direction swings it round over a few frames instead of snapping.</summary>
    private void PlaceCarried(PlayerState owner, Vector3 dir, float lead, Vector3 relVel)
    {
        var b = State.Ball;
        // The real ball (drawn, spun, and lost on a heavy touch): ease its offset from him
        // (not its absolute position, which would make it trail at running pace), so a
        // turn swings it round over a few frames.
        Vector3 prevOffset = Mx.Flat(b.CarryPos - (owner.Pos - owner.Vel * Dt));
        Vector3 wantOffset = dir * lead;
        float k = owner.IsKeeper || owner.MustPlayBall ? 1f : 1f - MathF.Exp(-20f * Dt);
        Vector3 offset = prevOffset + (wantOffset - prevOffset) * k;
        b.CarryPos = owner.Pos + offset + new Vector3(0, Mx.BallRadius, 0);
        b.CarryVel = Mx.Flat(owner.Vel) + relVel; // what it is really doing on the grass
        b.Roll = ArenaFC.Core.Football.BallTrajectory.RollingSpinFor(b.CarryVel);
        // What the rest of the simulation reads while he has it: his close-control spot,
        // exactly where the glued ball used to be, moving with him.  The AI's pressing,
        // spacing, prediction and law checks are tuned to it, so possession plays out as
        // before while the ball you see is touched on and rolls (#349).
        b.Pos = FootBallSpot(owner);
        b.Vel = owner.Sprinting && Mx.Flat(owner.Vel).Length() > 4.5f ? owner.Vel * 1.12f : owner.Vel;
    }

    /// <summary>The carrier's close-control spot: 0.15-0.6 m along his facing by speed,
    /// with the stride's touch rhythm (and a dribbler's side to side) - where the old glued
    /// ball was drawn.  Ball.Pos holds it while he has the ball (see PlaceCarried).</summary>
    internal Vector3 FootBallSpot(PlayerState owner)
    {
        Vector3 f = Mx.Norm(Mx.Flat(owner.Facing));
        if (f.LengthSquared() < .1f) f = new Vector3(1, 0, 0);
        float planar = Mx.Flat(owner.Vel).Length();
        float speedT = Mx.Clamp(planar / 6f, 0f, 1f);
        float touch = MathF.Sin(owner.AnimPhase * 2f) * (0.03f + speedT * 0.05f);
        float lead = owner.Dribbling ? Mx.Lerp(0.12f, 0.35f, speedT) + touch * 0.6f : Mx.Lerp(0.15f, 0.60f, speedT) + touch;
        if (owner.Sprinting && planar > 4.5f) lead += 0.08f;
        Vector3 side = owner.Dribbling ? new Vector3(-f.Z, 0, f.X) * MathF.Sin(owner.AnimPhase) * .14f : Vector3.Zero;
        float bob = MathF.Sin(_globalTime * 13f) * .012f;
        return owner.Pos + f * lead + side + new Vector3(0, Mx.BallRadius + bob, 0);
    }

    /// <summary>Deterministic touch-quality noise in [-1, 1] from the tick and the player,
    /// so dribbling does not draw from (and reshuffle) the match's random stream.</summary>
    private float TouchNoise(int player)
    {
        uint h = (uint)_tick * 2654435761u ^ (uint)(player + 1) * 2246822519u ^ (uint)Options.Seed * 3266489917u;
        h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
        return (h & 0xFFFFFF) / (float)0x800000 - 1f;
    }

    /// <summary>The carrier no longer has the ball: it is loose, and the normal pickup
    /// decides who gets it next (often the opponent who reached it).</summary>
    private void LoseCarry(PlayerState owner)
    {
        var b = State.Ball;
        b.TouchIn = -1f;
        b.Owner = -1;
        b.Pos = b.CarryPos;
        b.Vel = b.CarryVel;
        b.CarryOwner = -1;
        b.FreeTime = 0f;
        b.NoPickup = 0f;
        b.LastTouch = owner.Index;
        b.LastTouchSide = owner.Team;
        b.PassFrom = -1; b.PassReceiver = -1;
        owner.PossessionLock = MathF.Max(owner.PossessionLock, .15f);
        HeavyTouchLosses++;
    }


    /// <summary>Diagnostics for the shot matrix and benchmark: saves by outcome
    /// (index = SaveOutcome; 0 = beaten on target).  Engine-side, never affects play.</summary>
    public readonly int[] SaveCounts = new int[5];
    /// <summary>The last shot judged: what he needed and what he had.</summary>
    public SaveJudgement LastSaveJudgement;

    /// <summary>#354: a ball moving towards his goal crosses the keeper's plane this tick.
    /// Judge it once, where his feet are now (his footwork already happened in Decide),
    /// from the time since it was struck.  Returns true when he touched it.</summary>
    /// <summary>Each keeper's velocity when the ball was last struck: whether he was set.</summary>
    private readonly Vector3[] _keeperVelAtStrike = new Vector3[2];

    private bool JudgeKeeperShots(Vector3 prev, float dt)
    {
        var b = State.Ball;
        if (b.FreeTime <= dt * 1.01f)
            foreach (var q in State.Players) if (q.IsKeeper && q.Team is 0 or 1) _keeperVelAtStrike[q.Team] = q.Vel;
        foreach (var k in State.Players)
        {
            if (!k.IsKeeper || k.SentOff) continue;
            float gx = OwnGoalPos(k.Team).X, side = MathF.Sign(gx);
            if (MathF.Abs(k.Pos.X - gx) > 16.5f || b.Vel.X * side < 4f) continue;
            // His own side's ball: only a deflection or a fast misplaced ball is a "shot".
            bool ownTouch = b.LastTouchSide == k.Team;
            if (ownTouch && (b.PassReceiver >= 0 || b.Vel.Length() < 10f)) continue;
            float a0 = (prev.X - k.Pos.X) * side, a1 = (b.Pos.X - k.Pos.X) * side;
            if (!(a0 < 0f && a1 >= 0f)) continue;
            float frac = a0 / (a0 - a1);
            Vector3 cross = prev + (b.Pos - prev) * frac; cross.X = k.Pos.X;
            if (MathF.Abs(cross.Z - k.Pos.Z) > 4.5f || cross.Y > 4f) continue;
            // Bodies between the strike and him when it was hit: a screened shot is seen late.
            float screen = 0f;
            Vector3 from = Mx.Flat(b.LastTouchPos), to = Mx.Flat(k.Pos);
            Vector3 line = to - from; float len = line.Length();
            if (len > 2f)
                foreach (var q in State.Players)
                {
                    if (q.IsKeeper || q.SentOff || q.Index == b.LastTouch) continue;
                    float along = Vector3.Dot(Mx.Flat(q.Pos) - from, line / len);
                    if (along < 1.5f || along > len - 1.5f) continue;
                    float off = (Mx.Flat(q.Pos) - from - line / len * along).Length();
                    if (off < .6f) screen = MathF.Min(1f, screen + .5f);
                }
            // On target? Ask the match's own flight prediction (drag, dip, spin) at the line.
            int onTargetKnown = 0;
            if (MathF.Abs(b.Vel.X) > 1f)
            {
                float tl = (gx - b.Pos.X) / b.Vel.X;
                if (tl > 0f && tl < 3f)
                {
                    var at = BallPred(tl + .05f).At(tl).Position;
                    onTargetKnown = MathF.Abs(at.Z) < Mx.GoalHalfWidth - .05f && at.Y < Mx.GoalHeight ? 1 : -1;
                }
            }
            int committed = State.ShootoutShotTaken && State.ShootoutTakerSide == 1 && k.Team == 0 && !Options.AwayHuman
                            ? State.ShootoutDive : 0;
            var shot = new KeeperShot
            {
                Cross = cross, BallVel = b.Vel, KeeperPos = k.Pos, KeeperVel = _keeperVelAtStrike[k.Team & 1],
                SinceStrike = b.FreeTime - (1f - frac) * dt,
                GoalX = gx, GoalHalfWidth = Mx.GoalHalfWidth, GoalHeight = Mx.GoalHeight,
                Goalkeeping = k.Spec.Goalkeeping, Height = k.Spec.Height, Pace = k.Spec.Pace,
                Screen = screen, Deflected = ownTouch, CommittedSide = committed, OnTargetKnown = onTargetKnown,
                ProfileReaction = Options.Pace == PaceProfile.Fc25 && !IsShootout ? FcKeeperReaction : 0f,
            };
            var j = KeeperModel.Judge(shot, Rng.Next(), Rng.Next(), Rng.Next());
            LastSaveJudgement = j;
            // A wide one he lets go unless he can simply take it.
            if (!j.OnTarget && j.Outcome != SaveOutcome.Catch) continue;
            if (j.Outcome == SaveOutcome.Beaten)
            {
                SaveCounts[0]++;
                if (j.Required < j.Reach + 1.2f && k.ActionTimer <= 0f) SetAction(k, "dive", .65f, .30f);
                continue;
            }
            SaveCounts[(int)j.Outcome]++;
            b.Pos = cross + new Vector3(-side * .05f, 0f, 0f);
            b.LastTouch = k.Index; b.LastTouchSide = k.Team; b.LastTouchPos = b.Pos;
            b.PassReceiver = -1; b.PassFrom = -1; b.FreeTime = 0f;
            bool stretching = j.Required > 1.1f;
            if (j.Outcome == SaveOutcome.Catch)
            {
                b.Owner = k.Index; b.Vel = Vector3.Zero; b.HasPending = false;
                k.PossessionLock = .15f;
                SetAction(k, stretching ? "dive" : "catch", stretching ? .65f : .40f, stretching ? .30f : .50f);
                Add(EventKind.Save, $"{k.Spec.DisplayName} makes the save!");
                return true;
            }
            b.Vel = j.NewVel;
            b.NoPickup = j.Outcome == SaveOutcome.Fumble ? .25f : .15f;
            SetAction(k, stretching ? "dive" : "parry", stretching ? .65f : .60f, stretching ? .30f : .50f);
            Add(EventKind.Save, j.Outcome switch
            {
                SaveOutcome.Tip => cross.Y > Mx.GoalHeight - .65f ? $"{k.Spec.DisplayName} tips it over the bar!" : $"{k.Spec.DisplayName} turns it round the post!",
                SaveOutcome.Fumble => $"{k.Spec.DisplayName} spills it!",
                _ => $"{k.Spec.DisplayName} parries it away!",
            });
            return true;
        }
        return false;
    }

    /// <summary>#354: an opponent's fast ball travelling more towards his goal than across
    /// it - a shot, which JudgeKeeperShots judges.  Crosses and passes are still claimed
    /// or collected through the normal touch rules.</summary>
    /// <summary>#517: outfield players block shots.  Shots used to pass through bodies, so none were blocked
    /// (FC 25 blocks roughly a quarter of them) and almost no corners came from open play (~0.9 a match).
    /// Stateless: a shot is a fast free ball the shooting side last touched, heading at goal, with no pass
    /// receiver; once blocked, the blocker's side has the last touch and the ball is no longer a shot.</summary>
    private void TryBlockShot(Vector3 prevPos)
    {
        var b = State.Ball;
        if (b.Owner >= 0 || b.HasPending || b.LastTouchSide < 0) return;
        if (b.PassReceiver >= 0) { TryBlockCross(prevPos); return; }
        if (b.FreeTime < .04f || b.FreeTime > .7f || b.Pos.Y > 2.0f) return;
        int shooterTeam = b.LastTouchSide;
        int attack = SideSign(shooterTeam);
        float speed = b.Vel.Length();
        if (speed < 9f || b.Vel.X * attack < MathF.Abs(b.Vel.Z)) return;
        var seg = b.Pos - prevPos;
        float segLen2 = Vector3.Dot(seg, seg);
        foreach (var d in State.Players)
        {
            if (d.Team == shooterTeam || d.IsKeeper || d.SentOff) continue;
            // the body (legs, trunk) as a vertical line; the ball path segment of this tick against it
            var foot = new Vector3(d.Pos.X, Mx.Clamp(b.Pos.Y, .1f, 1.7f), d.Pos.Z);
            float t = segLen2 > 1e-6f ? Mx.Clamp(Vector3.Dot(foot - prevPos, seg) / segLen2, 0f, 1f) : 0f;
            var near = prevPos + seg * t;
            float miss = Mx.FlatDist(near, foot);
            // a defender facing the ball spreads himself (leg out, body turned): more reach
            var toBall = Mx.FlatDir(d.Pos, near);
            float facing = Vector3.Dot(new Vector3(d.Facing.X, 0, d.Facing.Z), toBall);
            float reach = .6f + .25f * MathF.Max(0f, facing) + .15f * d.Spec.Defending;
            if (miss > reach) continue;
            // closer to the line and a better defender: more likely to get something on it
            float pBlock = (.65f + .25f * d.Spec.Defending) * (1f - .4f * miss / reach);
            if (Rng.Next() > pBlock) continue;
            bool wasOnTarget = IsOnTarget(prevPos, b.Vel, GoalPos(shooterTeam));
            if (wasOnTarget && State.ShotsOnTarget[shooterTeam] > 0) State.ShotsOnTarget[shooterTeam]--;
            // the deflection: most of the pace gone; back out, wide, looping up - or on towards the
            // goal line, which is where the corners come from
            bool onwards = Rng.Next() < .42f;
            float keep = (onwards ? Rng.Range(.45f, .8f) : Rng.Range(.25f, .55f)) * speed;
            float fwd = onwards ? Rng.Range(.5f, 1f) : Rng.Range(-.8f, .2f);
            var dir = new Vector3(attack * fwd, 0, Rng.Signed() * Rng.Range(.35f, 1f) + b.Vel.Z / speed * .4f);
            dir = Vector3.Normalize(dir);
            b.Vel = dir * keep + new Vector3(0, Rng.Range(1f, 6.5f), 0);
            b.Spin = new Vector3(0, Rng.Signed() * 3f, 0);
            b.Pos = near;
            b.LastTouch = d.Index; b.LastTouchSide = d.Team; b.LastTouchPos = b.Pos;
            b.FreeTime = 0f;
            b.NoPickup = .15f;
            SetAction(d, "block", .45f, .2f);
            Add(EventKind.Info, $"{d.Spec.DisplayName} blocks it!");
            BlockedShots++;
            return;
        }
    }

    /// <summary>#517: the full-back closing down a crosser gets a leg in the way and the ball spins off
    /// behind - in real football the commonest way a corner is won.  A pass just played from wide in the
    /// final third, still low, against a defender within reach of its path.</summary>
    private void TryBlockCross(Vector3 prevPos)
    {
        var b = State.Ball;
        if (b.FreeTime < .03f || b.FreeTime > .3f || b.Pos.Y > 1.4f || b.PassFrom < 0) return;
        var from = State.Players[b.PassFrom];
        if (from.Team != b.LastTouchSide) return;
        int attack = SideSign(from.Team);
        var goal = GoalPos(from.Team);
        if (MathF.Abs(from.Pos.Z) < Mx.HalfWidth * .36f || MathF.Abs(goal.X - from.Pos.X) > 38f) return;
        foreach (var d in State.Players)
        {
            if (d.Team == from.Team || d.IsKeeper || d.SentOff) continue;
            float miss = Mx.FlatDist(new Vector3(d.Pos.X, 0, d.Pos.Z), new Vector3(b.Pos.X, 0, b.Pos.Z));
            float reach = .55f + .25f * d.Spec.Defending;
            if (miss > reach || Rng.Next() > .55f + .25f * d.Spec.Defending) continue;
            // #758 (owner, 23 Dec: "tackled without the ball or player being near"): only a ball played towards the goal
            // line is a cross.  A pass back infield was "blocked" too, and flew off through the passer.
            if (b.Vel.X * attack < .25f * Mx.Flat(b.Vel).Length()) continue;
            float speed = b.Vel.Length();
            // off the shin: on towards the goal line and out, with a loop on it
            float toLine = MathF.Abs(goal.X - b.Pos.X);
            var dir = Vector3.Normalize(new Vector3(attack * Rng.Range(.6f, 1f), 0, MathF.Sign(from.Pos.Z) * Rng.Range(.05f, .6f)));
            // it comes off the defender, so never back through the man who hit it
            Vector3 back = Mx.FlatDir(b.Pos, from.Pos);
            float towards = Vector3.Dot(dir, back);
            if (towards > -.1f) dir = Mx.Norm(dir - back * (towards + .1f));
            float v = MathF.Min(speed * .95f, MathF.Max(speed * Rng.Range(.55f, .9f), 7f + toLine * Rng.Range(.35f, .6f)));
            b.Vel = dir * v + new Vector3(0, Rng.Range(2f, 6f), 0);
            b.Spin = new Vector3(0, Rng.Signed() * 3f, 0);
            b.LastTouch = d.Index; b.LastTouchSide = d.Team; b.LastTouchPos = b.Pos;
            b.PassReceiver = -1; b.FreeTime = 0f; b.NoPickup = .2f;
            SetAction(d, "block", .45f, .2f);
            Add(EventKind.Info, $"{d.Spec.DisplayName} blocks the cross!");
            BlockedCrosses++;
            return;
        }
    }

    /// <summary>#517: the through ball into the box.  A team-mate attacking the box (RunType 5), onside, within
    /// 25 m, with a clean lane to a spot 4-8 m beyond him - played now and then (per decision), more readily
    /// when the carrier is being closed down.</summary>
    private bool TrySlipThrough(PlayerState p, Vector3 goal)
    {
        int attack = SideSign(p.Team);
        PlayerState? best = null; Vector3 bestSpot = default; float bestScore = 0f;
        foreach (var q in State.Players)
        {
            if (q.Team != p.Team || q.Index == p.Index || q.IsKeeper || q.SentOff || q.RunType != 5) continue;
            if (Options.Offside && IsOffside(q, p)) continue;
            float d = Mx.FlatDist(p.Pos, q.Pos);
            if (d < 6f || d > 25f) continue;
            var spot = q.Pos + new Vector3(attack * Rng.Range(4f, 8f), 0, -q.Pos.Z * .15f);
            spot.X = attack * MathF.Min(spot.X * attack, goal.X * attack - 4f);
            if (Mx.FlatDist(spot, goal) > 18f) continue;
            // the lane from the ball to the spot: no defender within reach of it
            float risk = 0f; var a = p.Pos; var ab = Mx.Flat(spot - a); float len2 = Vector3.Dot(ab, ab);
            foreach (var r in State.Players)
            {
                if (r.Team == p.Team || r.SentOff) continue;
                float t = Mx.Clamp(Vector3.Dot(Mx.Flat(r.Pos - a), ab) / MathF.Max(1e-3f, len2), 0f, 1f);
                float off = Mx.FlatDist(r.Pos, a + ab * t);
                if (off < 2.2f + 1.2f * t) { risk = 1f; break; }
            }
            if (risk > 0f) continue;
            float score = 1f / (1f + Mx.FlatDist(spot, goal) * .05f);
            if (score > bestScore) { bestScore = score; best = q; bestSpot = spot; }
        }
        if (best == null) return false;
        var press = NearestOpponent(p, out float pd);
        float rate = press != null && pd < 3f ? .15f : .05f;
        if (Rng.Next() > rate) return false;
        PassTo(p, best, 17f, true, false, bestSpot);
        return true;
    }

    private bool IsShotAtKeeper(PlayerState k)
    {
        var b = State.Ball;
        float side = MathF.Sign(OwnGoalPos(k.Team).X);
        return b.LastTouchSide != k.Team && b.PassReceiver < 0 && b.Vel.Length() > 9f
               && b.Vel.X * side > MathF.Abs(b.Vel.Z);
    }

    private void BallPhysics(float dt)
    {
        var b = State.Ball;
        b.FreeTime += dt;
        Vector3 prevPos = b.Pos;
        // Shared authoritative core integration (gravity, Magnus, knuckleball,
        // drag, wind, air/ground friction, bounce). Collisions/outcomes below.
        ArenaFC.Core.Football.BallTrajectory.Step(ref b.Pos, ref b.Vel, ref b.Spin, ref b.Roll, dt,
            Weather.Raining, Weather.WindX, Weather.WindZ, Rng.Signed);

        TryBlockShot(prevPos);

        // --- Posts and crossbar ---
        foreach (int side in new[] { -1, 1 })
        {
            float gx = side * Mx.HalfLength;
            if (MathF.Abs(b.Pos.X - gx) < Mx.BallRadius + .09f)
            {
                foreach (float pz in new[] { -Mx.GoalHalfWidth, Mx.GoalHalfWidth })
                    if (MathF.Abs(b.Pos.Z - pz) < Mx.BallRadius + .09f && b.Pos.Y < Mx.GoalHeight + .1f)
                    {
                        b.Pos.X = gx - side * (Mx.BallRadius + .1f);
                        b.Vel.X *= -.45f; b.Vel.Z += Rng.Signed() * 1.5f;
                        Add(EventKind.Info, "Off the post!");
                    }
                if (MathF.Abs(b.Pos.Y - Mx.GoalHeight) < Mx.BallRadius + .08f && MathF.Abs(b.Pos.Z) < Mx.GoalHalfWidth)
                {
                    b.Pos.X = gx - side * (Mx.BallRadius + .1f);
                    b.Vel.X *= -.4f; b.Vel.Y *= -.5f;
                    Add(EventKind.Info, "Off the crossbar!");
                }
            }
        }

        // --- Goalkeeper: the shot reaches his plane (#354) ---
        if (b.Owner < 0 && JudgeKeeperShots(prevPos, dt)) return;

        // --- Goal ---
        if (MathF.Abs(b.Pos.X) > Mx.HalfLength + .02f && MathF.Abs(b.Pos.X) < Mx.HalfLength + 2f
            && MathF.Abs(b.Pos.Z) < Mx.GoalHalfWidth - .05f && b.Pos.Y < Mx.GoalHeight)
        {
            int scoringSide = b.Pos.X > 0 ? 0 : 1; // home attacks +X in first half
            if (State.Half == 2) scoringSide = 1 - scoringSide;
            Goal(scoringSide);
            return;
        }

        // --- Goalkeeper gathers a loose, slow ball at his feet or chest ---
        // (Shots are judged by JudgeKeeperShots above, from reaction, stance and reach.)
        foreach (var p in State.Players)
        {
            if (!p.IsKeeper || p.SentOff) continue;
            float d = (p.Pos + new Vector3(0, .9f, 0) - b.Pos).Length();
            if (d < 1.2f && b.Pos.Y < 2.5f && b.FreeTime > .1f && b.Vel.Length() < 9f && !GoingWide(p)
                && InArea(p.Pos, OwnGoalPos(p.Team).X, 0f))
            {
                b.Owner = p.Index; b.Vel = Vector3.Zero;
                b.LastTouch = p.Index; b.LastTouchSide = p.Team;
                p.PossessionLock = .15f;
                SetAction(p, "catch", .40f, .50f);
                return;
            }
        }

        // --- Out of play ---
        // (Not while a throw-in is being thrown: the ball is in the taker's hands,
        // over the line - it used to give another throw-in before it left them.)
        bool throwing = b.HasPending && b.PendingKind == 1 && b.PendingPos.Y > 1.5f;   // only a throw starts at head height
        if (MathF.Abs(b.Pos.Z) > Mx.HalfWidth + .2f && !throwing)
        {
            int side = b.LastTouchSide >= 0 ? 1 - b.LastTouchSide : 0;
            State.RestartSide = side;
            State.RestartPos = new Vector3(Mx.Clamp(b.Pos.X, -Mx.HalfLength + 2f, Mx.HalfLength - 2f), 0,
                                           MathF.Sign(b.Pos.Z) * (Mx.HalfWidth - .5f));
            State.Phase = Phase.ThrowIn; State.PhaseTimer = 1.1f;
            Add(EventKind.Out, "Throw-in.");
            b.Vel = Vector3.Zero;
            return;
        }
        if (MathF.Abs(b.Pos.X) > Mx.HalfLength + .2f)
        {
            int last = b.LastTouchSide >= 0 ? b.LastTouchSide : 0;
            int defending = b.Pos.X > 0 ? (State.Half == 1 ? 1 : 0) : (State.Half == 1 ? 0 : 1);
            if (last == defending)
            {
                State.Corners[1 - defending]++;
                State.RestartSide = 1 - defending;
                State.RestartPos = new Vector3(MathF.Sign(b.Pos.X) * (Mx.HalfLength - .6f), 0,
                                               MathF.Sign(b.Pos.Z) * (Mx.HalfWidth - .6f));
                State.Phase = Phase.Corner; State.PhaseTimer = 1.3f;
                Add(EventKind.Out, "Corner kick.");
            }
            else
            {
                State.RestartSide = defending;
                State.RestartPos = new Vector3(MathF.Sign(b.Pos.X) * (Mx.HalfLength - 5.5f), 0, 0);
                State.Phase = Phase.GoalKick; State.PhaseTimer = 1.2f;
                Add(EventKind.Out, "Goal kick.");
            }
            b.Vel = Vector3.Zero;
        }
    }

    private void Goal(int side)
    {
        if (_lastShotKind >= 0) GoalsByKind[_lastShotKind]++;
        AddStoppage(30f);
        State.Score[side]++;
        State.GoalScorer = State.Ball.LastTouch;
        var scorer = State.GoalScorer >= 0 ? State.Players[State.GoalScorer].Spec.DisplayName : "Own goal";
        Add(EventKind.Goal, $"GOAL! {scorer} — {ScoreText()}");
        State.KickoffSide = 1 - side;
        State.Phase = Phase.Goal;
        State.PhaseTimer = 3.4f;
        if (IsSkill) { SkillGoal(side); State.PhaseTimer = 1.4f; }
        // #758 (owner, 12 Dec: "the ball getting stuck in the goal after a shot"): the ball used to stop dead
        // on the goal line for the whole celebration.  It now carries on into the net (BallInNet).
        if (IsSkill || IsTraining) State.Ball.Vel = Vector3.Zero;
        _inNetBack = false; State.NetPush = 0f;
        State.Ball.Owner = -1;
        State.Ball.HasPending = false; State.Ball.PendingKind = 0; State.Ball.PendingFrom = -1;
        foreach (var p in State.Players)
        {
            SetAction(p, p.Team == side ? "celebrate" : "idle", 2.5f, .50f);
        }
        if (!IsSkill && !IsTraining && Options.Mode != 3) StartCelebration(side); else _goalSide = -1;
    }

    private void TryPossession(float dt)
    {
        var b = State.Ball;
        if (b.Owner >= 0) { b.FreeTime = 0; return; }
        // High balls (above 1.55 m) used to be unplayable by anyone: now they can be
        // headed up to each player's jumping reach, and contested in the air.
        if (b.FreeTime < .08f || b.NoPickup > 0f || b.Pos.Y > 3.2f) return;   // (3.2: a keeper's hands)
        bool high = b.Pos.Y > 1.55f;
        int best = -1; float bd = 1.05f * 1.05f, bestAir = float.MinValue;
        foreach (var p in State.Players)
        {
            if (!IsActive(p)) continue;
            if (p.PossessionLock > 0f) continue;
            if (b.PassReceiver == p.Index && b.FreeTime < .05f) continue;
            float d = Mx.FlatDist2(p.Pos, b.Pos);
            if (high)
            {
                // 6.5: a keeper in his own area claims high balls with his hands -
                // he used to be excluded from every ball above 1.55 m.
                if (p.IsKeeper)
                {
                    if (!InArea(p.Pos, OwnGoalPos(p.Team).X, 0f) || b.Pos.Y > p.Spec.Height + 1.3f || d > 1.6f * 1.6f) continue;
                    // #354: a cross is claimed here; an opponent's shot is judged by JudgeKeeperShots.
                    if (IsShotAtKeeper(p)) continue;
                    float kAir = AerialScore(p, b.Pos) + 2.5f;
                    if (kAir > bestAir) { bestAir = kAir; best = p.Index; }
                    continue;
                }
                if (b.Pos.Y > HeaderReach(p) || d > 1.4f * 1.4f) continue;
                float air = AerialScore(p, b.Pos);
                if (air > bestAir) { bestAir = air; best = p.Index; }
                continue;
            }
            if (p.IsKeeper && GoingWide(p)) continue;    // he lets a wide one go
            // #354: an opponent's shot is judged by JudgeKeeperShots (reaction, reach),
            // not collected because it passed within 1.5 m of him.
            if (p.IsKeeper && IsShotAtKeeper(p)) continue;
            float radius = p.IsKeeper ? 1.5f : 1.0f;
            // #517/#363: a defender reading an opponent's pass gets a foot to it a little
            // further out (anticipation) - interceptions end attacks the way offside
            // whistles used to.
            if (!p.IsKeeper && b.PassReceiver >= 0 && b.LastTouchSide >= 0 && b.LastTouchSide != p.Team)
                radius = 1.0f + .45f * p.Spec.Defending;
            if (d < radius * radius && d < bd) { bd = d; best = p.Index; }
        }
        if (high && best >= 0 && State.Players[best].IsKeeper)
        {
            var k = State.Players[best];
            // Catch it, or punch it clear when an attacker is challenging him.
            bool challenged = State.Players.Any(q => q.Team != k.Team && !q.SentOff && Mx.FlatDist(q.Pos, b.Pos) < 1.3f);
            float stretchK = Mx.Clamp(Mx.FlatDist(k.Pos, b.Pos) / 1.6f, 0f, 1f);
            if (Rng.Next() < KeeperModel.PunchChance(k.Spec.Goalkeeping, challenged, b.Vel.Length(), stretchK))
            {
                Vector3 away = Mx.Norm(Mx.Flat(b.Pos - OwnGoalPos(k.Team)) + new Vector3(0, 0, Rng.Signed() * .4f));
                b.Vel = away * Rng.Range(12f, 17f) + new Vector3(0, Rng.Range(4f, 7f), 0);
                b.NoPickup = .25f; b.FreeTime = 0f; b.PassReceiver = -1;
                b.LastTouch = k.Index; b.LastTouchSide = k.Team; b.LastTouchPos = b.Pos;
                SetAction(k, "parry", .5f, .4f);
                Add(EventKind.Save, $"{k.Spec.DisplayName} punches it clear!");
            }
            else
            {
                b.Owner = k.Index; b.Vel = Vector3.Zero; b.HasPending = false; b.PassReceiver = -1;
                b.LastTouch = k.Index; b.LastTouchSide = k.Team;
                k.PossessionLock = .4f;
                SetAction(k, "catch", .6f, .3f);
                Add(EventKind.Save, $"{k.Spec.DisplayName} comes and claims it.");
            }
            return;
        }
        if (high && best >= 0)
        {
            var w = State.Players[best];
            foreach (var q in State.Players)       // the loser of the duel jumps too
                if (q.Index != best && !q.SentOff && q.Team != w.Team && Mx.FlatDist(q.Pos, b.Pos) < 1.6f)
                    SetAction(q, "header", .5f, .5f);
            bool human = w.Index == State.Controlled || (Options.AwayHuman && w.Index == State.ControlledAway);
            if (!human)
            {
                // AI winners don't try to cushion a high ball: attackers go for goal,
                // defenders head it clear, everyone else heads it on.
                // #352: shoot first time only when it is worth it (xG after bodies in the lane),
                // not from anywhere inside 18 m (~54 headers and volleys a match, real ~6).
                if (Mx.FlatDist(w.Pos, GoalPos(w.Team)) < 18f)
                {
                    Span<Vector3> lane = stackalloc Vector3[State.Players.Length]; int nl = 0;
                    foreach (var q in State.Players) if (q.Team != w.Team && !q.IsKeeper && !q.SentOff) lane[nl++] = q.Pos;
                    float xgFt = XgFrom(w.Pos, w.Team, false) * ShotModel.LaneOpen(b.Pos, GoalPos(w.Team), lane[..nl]) * (b.Pos.Y > 1.25f ? .55f : .8f);
                    if (xgFt > .12f || Rng.Next() < .10f) { FirstTimeStrike(w, true, Rng.Range(.45f, .9f), Vector2.Zero); return; }
                }
                if (Mx.FlatDist(w.Pos, OwnGoalPos(w.Team)) < Mx.HalfLength) { HeaderClearance(w); if (b.HasPending) return; }
                FirstTimeStrike(w, false, .5f, Vector2.Zero);
                return;
            }
        }
        if (best >= 0)
        {
            var p = State.Players[best];
            // Phase 0.2 first touch: aerial/fast balls play a trap/chest/header
            // clip and possession completes at ball_contact. Slow ground balls
            // are collected instantly so the game keeps flowing.
            // Phase 2.1: first-touch quality from pressure, stamina, skill.
            float ballSpeed = b.Vel.Length();
            // A fast ball from the other side (a pass cut out, a shot or clearance
            // blocked) often comes off him rather than sticking: deflections are
            // where most real throw-ins and corners come from (we had ~2 and ~3 a match).
            if (!p.IsKeeper && b.LastTouchSide >= 0 && b.LastTouchSide != p.Team && ballSpeed > 6.5f && !b.HasPending)
            {
                bool strike = b.PassReceiver < 0;            // shot or clearance
                bool crossIn = b.Pos.Y > .6f && Mx.FlatDist(p.Pos, OwnGoalPos(p.Team)) < 20f;
                if (crossIn) strike = true;                  // a cross into his box: block / head it away
                float deflect = Mx.Clamp((ballSpeed - 6.5f) / 12f, 0f, 1f) * (strike ? .85f : .50f) * (1.2f - p.Spec.Defending * .4f);
                if (Rng.Next() < deflect)
                {
                    Vector3 hv = Mx.Flat(b.Vel);
                    // A shot or cross blocked near his own goal mostly carries on, off
                    // line - often behind for a corner; a pass cut out in midfield
                    // squirts sideways.
                    bool nearOwnGoal = Mx.FlatDist(p.Pos, OwnGoalPos(p.Team)) < 25f;
                    float ang = (nearOwnGoal ? Rng.Range(.15f, .8f) : Rng.Range(.45f, 1.4f)) * (Rng.Next() < .5f ? -1f : 1f);
                    float c = MathF.Cos(ang), sn = MathF.Sin(ang);
                    Vector3 nd = Mx.Norm(new Vector3(hv.X * c - hv.Z * sn, 0, hv.X * sn + hv.Z * c));
                    float keep = Rng.Range(.35f, .65f);
                    b.Vel = nd * (ballSpeed * keep) + new Vector3(0, Rng.Range(.8f, 3f), 0);
                    b.NoPickup = .18f; b.FreeTime = 0f;
                    b.LastTouch = p.Index; b.LastTouchSide = p.Team; b.LastTouchPos = b.Pos;
                    b.PassReceiver = -1; b.PassFrom = -1;
                    p.PossessionLock = .2f;
                    if (p.ActionTimer <= 0f) SetAction(p, "block", .4f, .3f);
                    Add(EventKind.Info, strike ? $"Blocked by {p.Spec.DisplayName}!" : $"{p.Spec.DisplayName} gets a touch - it's loose!");
                    return;
                }
            }
            bool needsTouch = !p.IsKeeper && (b.Pos.Y > 0.35f || ballSpeed > 4f);
            // #350: touch quality from technique, surface, pace, orientation, weak foot,
            // fatigue and pressure (ReceiveModel).
            var nearestOpp = NearestOpponent(p, out float oppDist);
            var rin = ReceiveInputFor(p, b.Vel, Vector3.Zero, false);
            float skillFactor = ReceiveModel.TechniqueOf(p.Spec);
            float quality = ReceiveModel.Quality(rin, out _) * (Options.Preset == MatchPreset.Authentic ? .96f : 1f);
            p.FirstTouchQuality = quality;
            if (needsTouch)
            {
                string touchAction;
                float contactFrac;
                // Foot below 0.45 m, thigh/knee to 0.95 m, chest to 1.55 m, head above.
                touchAction = TouchFor(b.Pos.Y, b.Vel.Y);
                // Priority 2: first-touch family from approach speed / height / pressure.
                var ft = FirstTouch.Select(ballSpeed, b.Pos.Y, oppDist, skillFactor);
                if (ft == FirstTouchKind.Clear)
                    touchAction = "clear";
                else if (ft == FirstTouchKind.Cushion && touchAction == "trap")
                    touchAction = FirstTouch.ActionToken(ft); // thigh_control
                else if (ft == FirstTouchKind.Redirect)
                    touchAction = "trap";
                // #350: contact when the ball is at its closest to him - not a fixed 0.2 s
                // later, by which time a pass had rolled a metre past him (and the ball was
                // damped before he touched it, then snapped back to his feet).  The clip is
                // played so its contact frame lands then (ActionContactAt).
                Vector3 rel = Mx.Flat(b.Pos - p.Pos), hvel = Mx.Flat(b.Vel);
                float tca = hvel.LengthSquared() > .01f ? -Vector3.Dot(rel, hvel) / hvel.LengthSquared() : 0f;
                contactFrac = Mx.Clamp(tca, .03f, .25f) / .50f;
                SetAction(p, touchAction, .50f, contactFrac);
                p.Target = b.Pos + hvel * Mx.Clamp(tca, 0f, .25f);
                b.HasPending = true; b.PendingKind = 2; b.PendingFrom = best;
                b.PendingReceiver = b.PassReceiver; b.PendingTarget = b.PassTarget;
                b.PendingVel = rin.BallVel;            // #350: judged at contact with the pace it arrived at
                return;
            }
            // #350: a slow ground ball - judged at once.  A heavy touch or a miss gets away
            // from him; otherwise it is his (no stick on this path: it is killed at his feet).
            if (!p.IsKeeper && !p.MustPlayBall && State.Phase == Phase.Play)
            {
                var res = ReceiveModel.Resolve(rin, Rng.Next(), Rng.Next());
                ReceiveCounts[(int)res.Result]++;
                if (res.Result is TouchResult.Heavy or TouchResult.Miss)
                {
                    b.Vel = res.BallVel;
                    b.NoPickup = .14f;
                    b.LastTouch = p.Index; b.LastTouchSide = p.Team; b.LastTouchPos = b.Pos;
                    p.PossessionLock = .25f;
                    return;
                }
            }
            bool intercepted = b.LastTouchSide >= 0 && b.LastTouchSide != p.Team;
            b.Owner = best;
            b.Vel = Vector3.Zero;
            b.Spin = Vector3.Zero;
            b.Roll = Vector3.Zero;
            b.FreeTime = 0;
            p.PossessionLock = .12f;
            b.LastTouch = best; b.LastTouchSide = p.Team; b.LastTouchPos = b.Pos;
            if (p.Team == 0) State.Controlled = best;
            if (intercepted)
            {
                RecordActionContract(p, "intercept", 0.35f, 0.5f, "intercept");
            }
            if (b.PassFrom >= 0 && b.PassReceiver == best && b.PassFrom / Options.TeamSize == p.Team)
                b.PassFrom = -1;
        }
    }

    private void ClampAll()
    {
        var b = State.Ball;
        if (!Mx.IsFinite(b.Pos) || !Mx.IsFinite(b.Vel))
        {
            b.Pos = new Vector3(0, Mx.BallRadius, 0); b.Vel = Vector3.Zero; b.Owner = -1;
        }
        b.Pos.X = Mx.Clamp(b.Pos.X, -Mx.HalfLength - 3f, Mx.HalfLength + 3f);
        b.Pos.Z = Mx.Clamp(b.Pos.Z, -Mx.HalfWidth - 3f, Mx.HalfWidth + 3f);
        b.Pos.Y = Mx.Clamp(b.Pos.Y, Mx.BallRadius, 25f);
        foreach (var p in State.Players)
            if (!Mx.IsFinite(p.Pos) || !Mx.IsFinite(p.Vel)) { p.Pos = p.Home; p.Vel = Vector3.Zero; }
    }

    // ---- Read-only helpers for the front end ----
    // ---- Substitutions -------------------------------------------------------
    public const int MaxSubstitutions = 5;
    /// <summary>Bench for each side. Built lazily from the club squads so that
    /// headless tests and the server pay nothing unless a sub is actually made.</summary>
    public readonly List<CharacterSpec>[] Bench = { new(), new() };
    public readonly int[] SubsUsed = new int[2];
    /// <summary>Set by the online client: substitutions are local-only until the
    /// protocol carries them, so they are refused rather than desyncing clients.</summary>
    public bool OnlineLocked;

    public int SubsLeft(int side) => MaxSubstitutions - SubsUsed[side];
    public bool HasBench => Bench[0].Count > 0 || Bench[1].Count > 0;
    public List<CharacterSpec> BenchOf(int side) { EnsureBench(side); return Bench[side]; }

    public void EnsureBench(int side, int count = 7)
    {
        if (Bench[side].Count > 0) return;
        int club = side == 0 ? Options.HomeClub : Options.AwayClub;
        Bench[side].AddRange(Clubs.CreateBench(club, Math.Max(1, count), Options.Seed + side * 31));
    }

    /// <summary>Replace an on-pitch player with a substitute.  The outgoing player
    /// swaps onto the bench, keeps his cards with him, and the incoming player
    /// starts fresh (full stamina, no bookings).</summary>
    public bool Substitute(int side, int slot, int benchIndex)
    {
        if (OnlineLocked) return false;
        if (side is < 0 or > 1) return false;
        if (SubsUsed[side] >= MaxSubstitutions) return false;
        slot = Math.Clamp(slot, 0, Options.TeamSize - 1);
        int index = side * Options.TeamSize + slot;
        if (index < 0 || index >= State.Players.Length) return false;
        var p = State.Players[index];
        if (p.SentOff) return false;
        EnsureBench(side, Math.Max(1, Options.Bench));
        if (benchIndex < 0 || benchIndex >= Bench[side].Count) return false;

        var incoming = Bench[side][benchIndex];
        var outgoing = p.Spec;
        Bench[side][benchIndex] = outgoing;

        p.Spec = incoming;
        p.Stamina = 1f;
        p.Cards = 0;
        p.ActionTimer = 0f;
        p.PossessionLock = 0f;
        p.Action = "idle";
        p.IsInjured = false;
        p.FirstTouchQuality = 1f;
        SubsUsed[side]++;
        AddStoppage(15f);
        if (State.Ball.Owner == index) State.Ball.Owner = -1;
        Add(EventKind.Info, $"Substitution ({ClubShort(side)}): {incoming.DisplayName} on for {outgoing.DisplayName}");
        return true;
    }

    /// <summary>Short label for a side: an explicit tournament label, else the club code.</summary>
    public string ShortFor(int side)
    {
        string label = side == 0 ? Options.HomeLabel : Options.AwayLabel;
        if (!string.IsNullOrWhiteSpace(label)) return label;
        int club = side == 0 ? Options.HomeClub : Options.AwayClub;
        return Clubs.All[Math.Clamp(club, 0, Clubs.All.Length - 1)].Short;
    }

    /// <summary>Territory map of the match, sampled 2x/second from the ball.</summary>
    public HeatMap Heat { get; } = new();
    private readonly ExpectedGoals _xgModel = new();

    /// <summary>xG for one shot, from distance, angle and defensive pressure.</summary>
    private readonly RefereeSystem _referee = new();
    // LinkUpPlays (FluidFormations): named combinations between a carrier and a
    // runner.  Built from the naming order so indices are stable for both sides.
    private readonly LinkUpPlays _linkUps = new();
    private readonly List<(float x, float z)> _posScratch = new();
    // PR C: tactical coordinator cache + hysteresis
    private readonly ArenaFC.Core.Football.TacticalCoordinator _tactical = new();
    private int _tacticalTick = -1;
    private ArenaFC.Core.Football.TacticalCoordinator.Assignment?[] _tacByIndex = Array.Empty<ArenaFC.Core.Football.TacticalCoordinator.Assignment?>();
    private string?[] _tacPrevRole = Array.Empty<string?>();

    private ArenaFC.Core.Football.BallTrajectory PredictBall(float horizonSeconds)
        => ArenaFC.Core.Football.BallTrajectory.Predict(State.Ball.Pos, State.Ball.Vel, State.Ball.Spin, horizonSeconds,
            Weather.Raining, Weather.WindX, Weather.WindZ, State.Ball.Roll);
    public int TacticalRoleChanges;
    public int TacticalPressAssignments;
    public int TacticalCoverAssignments;
    public readonly Dictionary<int, ArenaFC.Core.Football.PlayerActionContract> LastActionContracts = new();

    private ArenaFC.Core.Football.BallTrajectory? _tacticalBallPred;
    private ArenaFC.Core.Football.BallTrajectory? _ballPredLong;
    private int _ballPredLongTick = -1;
    private float _ballPredLongHorizon;

    private ArenaFC.Core.Football.BallTrajectory BallPred(float horizonSeconds)
    {
        float h = Math.Clamp(horizonSeconds, 0.1f, 3.0f);
        if (_tacticalTick == _tick && _tacticalBallPred != null && h <= 0.8f) return _tacticalBallPred;
        if (_ballPredLongTick == _tick && _ballPredLong != null && _ballPredLongHorizon >= h - 0.001f)
            return _ballPredLong;
        _ballPredLongHorizon = MathF.Max(h, 2.5f);
        _ballPredLong = PredictBall(_ballPredLongHorizon);
        _ballPredLongTick = _tick;
        return _ballPredLong;
    }

    private ArenaFC.Core.Football.TacticalCoordinator.Assignment? GetTacticalAssignment(int playerIndex)
    {
        if (_tacticalTick != _tick)
        {
            int np = State.Players.Length;
            if (_tacByIndex.Length != np) { _tacByIndex = new ArenaFC.Core.Football.TacticalCoordinator.Assignment?[np]; _tacPrevRole = new string?[np]; }
            for (int k = 0; k < np; k++) { _tacPrevRole[k] = _tacByIndex[k]?.Role; _tacByIndex[k] = null; }
            _tacticalTick = _tick;
            // M3: coordinator sees predicted ball trajectory (same physics rules).
            _tacticalBallPred = PredictBall(0.8f);
            var t0 = _tactical.BuildAssignments(State, 0, _tacticalBallPred);
            var t1 = _tactical.BuildAssignments(State, 1, _tacticalBallPred);
            void Add(ArenaFC.Core.Football.TacticalCoordinator.Assignment a)
            {
                var oldRole = (uint)a.PlayerIndex < (uint)np ? _tacPrevRole[a.PlayerIndex] : null;
                if (oldRole != null && oldRole != a.Role) TacticalRoleChanges++;
                if (a.Role == "press") TacticalPressAssignments++;
                else if (a.Role == "cover") TacticalCoverAssignments++;
                if ((uint)a.PlayerIndex < (uint)np) _tacByIndex[a.PlayerIndex] = a;
            }
            foreach (var a in t0) Add(a);
            foreach (var a in t1) Add(a);
        }
        return (uint)playerIndex < (uint)_tacByIndex.Length ? _tacByIndex[playerIndex] : null;
    }

    internal void ResetTacticalCache()
    {
        _tacticalTick = -1;
        Array.Clear(_tacByIndex);
        _tacticalBallPred = null;
        _ballPredLong = null;
        _ballPredLongTick = -1;
        _ballPredLongHorizon = 0f;
        // The coordinator's hysteresis is part of MatchState (TacticalRole / TacticalPresser),
        // so a restore keeps it: clearing it here made resimulated ticks pick a different
        // presser than the peer that never rolled back (netplay desync).  Only per-tick
        // caches are dropped; the telemetry counters keep counting.
        LastActionContracts.Clear();
    }

    private static int RunTypeFor(string type) => type switch
    {
        "overlap" => 1, "underlap" => 2, "decoy" => 3, _ => 4,
    };

    /// <summary>The last shot's plan (aim, error spread): diagnostics for tests.</summary>
    public ShotPlan LastShotPlan;
    /// <summary>Diagnostics: shots and goals by ShotKind (engine-side, never affects play).</summary>
    public readonly int[] ShotsByKind = new int[11], GoalsByKind = new int[11];
    /// <summary>Diagnostics: shots blocked by outfield players this match (#517).</summary>
    public int BlockedShots, BlockedCrosses;
    /// <summary>#517: FC 25 pace - keepers react this much later (s) than at real pace.</summary>
    public const float FcKeeperReaction = .045f;
    /// <summary>#517: FC 25 pace - scale on the shot error spread (cleaner strikes, more on target).</summary>
    public const float FcShotSpread = .6f;
    private int _lastShotKind = -1;
    private Vector3 _lastShotFrom;

    private static ShotKind KindOf(ShotType t) => t switch
    {
        ShotType.Placement => ShotKind.Placement,
        ShotType.Power => ShotKind.Power,
        ShotType.Finesse => ShotKind.Finesse,
        ShotType.Trivela => ShotKind.Trivela,
        ShotType.Chip => ShotKind.Chip,
        ShotType.Low => ShotKind.Low,
        ShotType.Volley => ShotKind.Volley,
        _ => ShotKind.Control,
    };

    private ShotInput ShotInputFor(PlayerState p, ShotKind kind, float pressDist, float timing, Vector2 aim)
    {
        var keeper = State.Players.FirstOrDefault(q => q.IsKeeper && !q.SentOff && q.Team != p.Team);
        return new ShotInput
        {
            Kind = kind, BallPos = State.Ball.Pos, ShooterPos = p.Pos, ShooterVel = p.Vel, ShooterFacing = p.Facing,
            Goal = GoalPos(p.Team), GoalHalfWidth = Mx.GoalHalfWidth, GoalHeight = Mx.GoalHeight,
            KeeperPos = keeper?.Pos ?? Vector3.Zero, HasKeeper = keeper != null,
            Finishing = p.Spec.Shooting, Stamina = p.Stamina, PreferredFoot = Options.WeakFoot ? p.PreferredFoot : 2,
            PressureDist = pressDist, Timing = timing, Aim = aim,
            ProfileSpread = Options.Pace == PaceProfile.Fc25 ? FcShotSpread : 1f,
        };
    }

    private float ShotXg(PlayerState p, Vector3 target)
    {
        var goal = GoalPos(p.Team);
        var ball = State.Ball.Pos;
        float distance = Mx.FlatDist(ball, goal);
        // Visible goal-mouth angle: the angle between the two posts seen from the ball.
        float dx = MathF.Max(.1f, MathF.Abs(goal.X - ball.X));
        float a1 = MathF.Atan2(Mx.GoalHalfWidth - ball.Z, dx);
        float a2 = MathF.Atan2(-Mx.GoalHalfWidth - ball.Z, dx);
        float goalAngle = MathF.Abs(a1 - a2);
        var nearest = NearestOpponent(p, out float oppDist);
        bool oneOnOne = nearest == null || oppDist > 8f;
        return _xgModel.CalculateXG(distance, goalAngle, oneOnOne);
    }

    /// <summary>xG of a shot from <paramref name="from"/> by <paramref name="team"/>.</summary>
    public float XgFrom(Vector3 from, int team, bool oneOnOne)
    {
        var goal = GoalPos(team);
        float distance = Mx.FlatDist(from, goal);
        float dx = MathF.Max(.1f, MathF.Abs(goal.X - from.X));
        float goalAngle = MathF.Abs(MathF.Atan2(Mx.GoalHalfWidth - from.Z, dx) - MathF.Atan2(-Mx.GoalHalfWidth - from.Z, dx));
        return _xgModel.CalculateXG(distance, goalAngle, oneOnOne);
    }

    /// <summary>Shot on target: would the launched ball cross the goal line inside
    /// the frame (straight line in plan, ballistic in height, ignoring curve/drag)?
    /// M1 scope: simplified ballistic heuristic, not BallTrajectory.Step parity.</summary>
    public static bool IsOnTarget(Vector3 pos, Vector3 vel, Vector3 goal)
    {
        float dx = goal.X - pos.X;
        if (MathF.Abs(vel.X) < .5f || MathF.Sign(vel.X) != MathF.Sign(dx)) return false;
        float t = dx / vel.X;
        float z = pos.Z + vel.Z * t;
        float y = pos.Y + vel.Y * t - .5f * 9.81f * t * t;
        return MathF.Abs(z) < Mx.GoalHalfWidth && y < Mx.GoalHeight;
    }

    /// <summary>Accrue stoppage time for the current half (game seconds).</summary>
    public void AddStoppage(float gameSeconds)
    {
        if (Options.Mode == 3) return;
        State.AddedTime = MathF.Min(State.AddedTime + MathF.Max(0f, gameSeconds), 420f);
    }

    /// <summary>Minutes of added time signalled for the current half (rounded up,
    /// as the fourth official would show it).</summary>
    public int AddedMinutesShown => (int)MathF.Ceiling(State.AddedTime / 60f);

    /// <summary>True once the clock is inside the added time of the half.</summary>
    public bool InStoppageTime
    {
        get
        {
            if (Options.Mode == 3 || State.Phase != Phase.Play) return false;
            float halfSeconds = Options.HalfMinutes * 60f;
            return State.Half == 1
                ? State.Clock >= halfSeconds
                : State.Clock >= halfSeconds * 2f;
        }
    }

    public string ClockString()
    {
        float minutes = State.Clock / 60f;
        int m = (int)minutes;
        int s = (int)((minutes - m) * 60f);
        return $"{m:00}:{s:00}";
    }
    public float PossessionPct(int side)
    {
        float total = State.PossessionTime[0] + State.PossessionTime[1];
        return total < .1f ? 50f : State.PossessionTime[side] / total * 100f;
    }
    public int PlayerWithBall => State.Ball.Owner;
    public bool IsHomeAttackingRight => SideSign(0) > 0;
}
