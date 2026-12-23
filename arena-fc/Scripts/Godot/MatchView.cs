// Arena FC - ties the pure-C# match simulation to the 3D stadium, rigged players,
// ball, broadcast cameras and HUD. Runs at the physics tick on every platform.
using System;
using System.Collections.Generic;
using ArenaFC.Core;
using ArenaFC.Core.Net;
using Godot;

namespace ArenaFC.GodotGame;

public partial class MatchView : Node3D
{
    // CrowdDensity (P2) drives the noise of the ground: attendance follows the
    // competition, and goals push the excitement up so the stadium reacts.
    private readonly CrowdDensitySystem _crowd = new();
    private int _lastGoals = -1;
    // AmbientBehaviour / FacialExpression: off-ball players gesture and react,
    // and both now show on the nameplates instead of being simulated nowhere.
    private AmbientBehaviour[] _ambient = Array.Empty<AmbientBehaviour>();
    private FacialExpression[] _face = Array.Empty<FacialExpression>();
    // BlendLearner: which movement clip each player is actually using.
    private readonly BlendLearner _blend = new();
    private readonly MotionDriver _motion = new();
    // QA: --gameplay-report PATH (see GameplayReport)
    private readonly GameplayReport? _gameplay = GameplayReport.PathFromArgs() is string gp ? new GameplayReport(gp) : null;
    private int _blendFrame;
    private bool _photoKeyHeld;
    public MatchEngine Engine = null!;
    public InputHub Input = new();
    public Hud Hud = null!;
    public BroadcastCamera Cam = null!;
    public CharacterRig[] Rigs = Array.Empty<CharacterRig>();
    /// <summary>Referee, assistants and fourth official (presentation only; not in State.Players).</summary>
    public OfficialsView? Officials;
    public PitchsideView? Pitchside;
    public MeshInstance3D Ball = null!, BallShadow = null!, Cursor = null!, BallRing = null!,
                          ControlArrow = null!, OwnerArrow = null!, PressureRing = null!;
    /// <summary>Billboarded, always-visible nameplates for the controlled player,
    /// the ball carrier, a loose ball and the nearest opponent.</summary>
    public Label3D ControlName = null!, OwnerName = null!;
    /// <summary>When set, the authoritative server drives the sim instead of the local engine.</summary>
    public OnlineMatch? Online;

    private MatchOptions _opts = new();
    private Action? _onExit;
    public Action<MatchState>? OnMatchEnd;
    private float _time;
    private bool _built;
    /// <summary>One-shot button edges survive physics frames that produce no fixed
    /// engine tick, instead of being silently dropped by the accumulator.</summary>
    private PlayerCommand _pending;
    /// <summary>Training coach and the coach / shootout overlay (Modes 2 and 3).</summary>
    private TrainingCoach? _coach;
    private ModeOverlay? _modeOverlay;

    public void Init(MatchOptions opts, List<CharacterSpec>? customHome, Action onExit)
    {
        _opts = opts ?? new MatchOptions();
        if (customHome != null && customHome.Count > 0) _opts.CustomHome = customHome;
        _onExit = onExit;
    }

    public override void _Ready()
    {
        SetProcessInput(true);
        Build();
    }

    public override void _Input(InputEvent @event)
    {
        // Direct --match boots have no PadMenuNavigator on the Window, so latch
        // quick controller taps here as well.  Duplicate events are deduplicated
        // by InputHub's pending-press set.
        if (@event is InputEventJoypadButton jb)
            InputHub.PushJoyButton(jb.Device, (int)jb.ButtonIndex, jb.Pressed);
    }

    private static Vector3 G(System.Numerics.Vector3 v) => new(v.X, v.Y, v.Z);

    /// <summary>How far the ball's panels smear (0-1) for a spin of <paramref name="radPerSec"/> drawn every
    /// <paramref name="dt"/> s: none below 20 deg a frame, fully smeared from 60 deg (#758).</summary>
    public static float BallSpinBlur(float radPerSec, float dt) =>
        Mathf.SmoothStep(Mathf.DegToRad(20f), Mathf.DegToRad(60f), radPerSec * Mathf.Max(dt, 1f / 120f));
    private Vector3 _ballDrawn, _ballDrawOffset;
    private bool _ballWasCarried;

    private static StandardMaterial3D MarkerMaterial(Color c) => new()
    {
        AlbedoColor = c,
        EmissionEnabled = true,
        Emission = c,
        ShadingMode = BaseMaterial3D.ShadingModeEnum.Unshaded,
    };

    private static MeshInstance3D Marker(string name, Mesh mesh, StandardMaterial3D mat) => new()
    {
        Name = name, Mesh = mesh, MaterialOverride = mat,
        CastShadow = GeometryInstance3D.ShadowCastingSetting.Off,     // #758: the arrows threw a dark blot on the grass
    };

    /// <summary>#758 (owner, 23 Dec: "the throw in doesn't look great"): where a ball held in the hands is, or null when it
    /// is not - over a thrower's head (coming forward through the throw), at a keeper's chest.  The simulation keeps its
    /// own ball at his feet until the release; only the drawing moves.</summary>
    private Vector3? HeldBall(BallState b, out int by)
    {
        by = b.HasPending && b.PendingKind == 1 ? b.PendingFrom : b.Owner;
        if (by < 0 || by >= Rigs.Length || Rigs[by].Soccer == null) return null;
        var p = Engine.State.Players[by];
        var f = new Vector3(p.Facing.X, 0, p.Facing.Z); f = f.LengthSquared() > 1e-4f ? f.Normalized() : Vector3.Back;
        var at = new Vector3(p.Pos.X, 0, p.Pos.Z);
        float h = p.Spec.Height > .5f ? p.Spec.Height : 1.8f;
        bool releasing = b.HasPending && b.PendingKind == 1 && b.PendingFrom == by;
        if (p.Action == "throw_in" ? releasing : Engine.IsThrowInHold(p) && b.Owner == by)
        {
            float t = p.Action == "throw_in" && p.ActionContactAt > 0f
                ? Mathf.Clamp((p.ActionDuration - p.ActionTimer) / p.ActionContactAt, 0f, 1f) : 0f;
            // from behind the head, up and over to in front of it
            float a = Mathf.Lerp(-.55f, .75f, t * t);
            return at + Vector3.Up * (h * .86f + .40f * Mathf.Cos(a)) + f * (.42f * Mathf.Sin(a));
        }
        if (p.IsKeeper && b.Owner == by && !p.MustPlayBall && !releasing) return at + Vector3.Up * (h * .58f) + f * .34f;
        return null;
    }
    private float _holdW; private int _holdBy = -1; private bool _ballWasHeld;

    /// <summary>#758: marker sizes against eFootball 27 at broadcast distance - its arrow is about a quarter of a
    /// player's height, with the name in small text above it.</summary>
    public const float ArrowHeight = 2.16f, NameHeight = 2.50f, BallRingHeight = 1.5f;
    private static readonly Color MarkerYou = new(.25f, .92f, 1f);

    /// <summary>A flat, round ring.  Godot's TorusMesh counts the steps round the circle in Rings and round the tube
    /// in RingSegments; these markers had the two swapped, so every "circle" was an octagon (the ball's a hexagon).</summary>
    public static TorusMesh RingMesh(float inner, float outer) =>
        new() { InnerRadius = inner, OuterRadius = outer, Rings = 48, RingSegments = 6 };

    private static CylinderMesh ArrowMesh() =>
        new() { TopRadius = 0f, BottomRadius = .19f, Height = .28f, RadialSegments = 16, Rings = 1 };

    private static Label3D TrackerLabel(string name, Color color, string text) 
    {
        var l = new Label3D
        {
            Name = name,
            Text = text,
            FontSize = 56,
            PixelSize = .004f,
            OutlineSize = 12,
            Modulate = color,
            DoubleSided = true,
        };
        // Billboard so labels face the camera. No fixed_size/no_depth_test —
        // those made labels render huge and on top of everything.
        l.Set("billboard", 1);
        l.Set("outline_modulate", new Color(0f, 0f, 0f, .92f));
        return l;
    }

    private static void SetText(Label3D label, string text)
    {
        if (label.Text != text) label.Text = text;
    }

    /// <summary>The home club's ground. Clubs.All and Clubs.Stadiums are
    /// index-aligned, which the pure-C# core suite asserts.</summary>
    public static int StadiumIndexFor(int club) =>
        Clubs.Stadiums.Length == 0 ? 0 : ((club % Clubs.Stadiums.Length) + Clubs.Stadiums.Length) % Clubs.Stadiums.Length;

    private void MergePending(PlayerCommand cmd)
    {
        _pending.Move = cmd.Move;
        _pending.Sprint = cmd.Sprint;
        _pending.Shield = cmd.Shield;
        _pending.Dribble = cmd.Dribble;
        _pending.Pass |= cmd.Pass;
        _pending.Shoot |= cmd.Shoot;
        _pending.ShootPress |= cmd.ShootPress;
        _pending.Through |= cmd.Through;
        _pending.Tackle |= cmd.Tackle;
        _pending.Slide |= cmd.Slide;
        _pending.Switch |= cmd.Switch;
        _pending.Lob |= cmd.Lob;
        _pending.CallForBall |= cmd.CallForBall;
        _pending.Punch |= cmd.Punch;
        _pending.Contain = cmd.Contain;
        if (cmd.ShotStyle != ShotStyle.Auto) _pending.ShotStyle = cmd.ShotStyle;
        if (cmd.SwitchDir.LengthSquared() > 0f) _pending.SwitchDir = cmd.SwitchDir;
        _pending.Headbutt |= cmd.Headbutt;
        if (cmd.Skill != SkillMove.None) _pending.Skill = cmd.Skill;
        if (cmd.Charge > _pending.Charge) _pending.Charge = cmd.Charge;
    }

    private void Build()
    {
        if (_built) return;
        _built = true;
        Name = "MatchView";

        // The home club's own ground: World3D used to be built with the default
        // index, so every fixture in the game was played at "Lions Den".
        // Named so the per-frame weather/crowd hooks find it (they looked for a
        // sibling "../Stadium", so rain never showed and the crowd never celebrated).
        var stadium = new Stadium { Name = "Stadium" };
        // ends, crowd and flags in the two clubs' colours (Sprite Forge ground, v11.32)
        stadium.HomeColour = CharacterRig.C(Clubs.All[Math.Clamp(_opts.HomeClub, 0, Clubs.All.Length - 1)].Primary);
        var awayClub = Clubs.All[Math.Clamp(_opts.AwayClub, 0, Clubs.All.Length - 1)];
        var homeClub = Clubs.All[Math.Clamp(_opts.HomeClub, 0, Clubs.All.Length - 1)];
        // the away end wears what its team wears today (away kit on a clash - Clubs.ResolveKitClash)
        bool clash = Clubs.ColourDistance(homeClub.Primary, awayClub.Primary) < Clubs.ClashDistance && awayClub.AwayPrimary != "";
        stadium.AwayColour = CharacterRig.C(clash ? awayClub.AwayPrimary : awayClub.Primary);
        stadium.Lighting = _opts.Lighting;
        _crowd.SetFromMatchType(_opts.Mode == 0 ? "Kickoff" : "Tournament");
        // Empty grounds still get the stadium, just not the crowd.
        stadium.Build(_crowd.GetCrowdCount() > 0, _opts.Quality, StadiumIndexFor(_opts.HomeClub));
        AddChild(stadium);

        // Online: the mirror/predictor engine is authoritative for rendering, but
        // it is still a plain MatchEngine so every HUD/camera/rig path is reused.
        Engine = Online != null ? Online.Engine : new MatchEngine(_opts);
        // Substitutions are not in the wire protocol yet: refuse them online
        // instead of desyncing the room.
        Engine.OnlineLocked = Online != null;
        Rigs = new CharacterRig[Engine.State.Players.Length];
        _motion.EnsureCapacity(Rigs.Length);
        if (Godot.FileAccess.FileExists("res://Data/clips/clip_manifest.json"))
        {
            _motion.LoadManifest(Godot.FileAccess.GetFileAsString("res://Data/clips/clip_manifest.json"));
            // Pose-level motion matching (feature table + the actions that own a clip).
            if (Godot.FileAccess.FileExists("res://Data/clips/motion_features.json"))
                _motion.LoadFeatures(Godot.FileAccess.GetFileAsString("res://Data/clips/motion_features.json"),
                    Godot.FileAccess.FileExists("res://Data/soccer_player_manifest.json")
                        ? Godot.FileAccess.GetFileAsString("res://Data/soccer_player_manifest.json") : "");
        }
        _ambient = new AmbientBehaviour[Rigs.Length];
        _face = new FacialExpression[Rigs.Length];
        for (int i = 0; i < Rigs.Length; i++)
        {
            _ambient[i] = new AmbientBehaviour();
            _face[i] = new FacialExpression();
        }
        for (int i = 0; i < Rigs.Length; i++)
        {
            Rigs[i] = RigFactory.Create(Engine.State.Players[i].Spec);
            Rigs[i].Name = "Player_" + i;
            AddChild(Rigs[i]);
        }

        // Match officials on the pitch (Sprite Forge sforge.officials, v11.31).  Not on the training ground.
        if (_opts.Mode != MatchEngine.ModeTraining && SoccerClipRig.Available)
        {
            Officials = new OfficialsView();
            AddChild(Officials);
            Officials.Init(Engine);
            // the touchline: benches, managers, ball kids, photographers (Sprite Forge sforge.pitchside, v11.38)
            if (stadium.GroundPreset != "")
            {
                Pitchside = new PitchsideView();
                AddChild(Pitchside);
                Pitchside.Init(Engine, _opts, stadium.GroundPreset);
            }
        }

        Ball = BallFactory.Create();
        AddChild(Ball);
        var shadowMat = new StandardMaterial3D
        {
            AlbedoColor = new Color(.015f, .025f, .018f, .36f),
            Transparency = BaseMaterial3D.TransparencyEnum.Alpha,
            ShadingMode = BaseMaterial3D.ShadingModeEnum.Unshaded,
            CullMode = BaseMaterial3D.CullModeEnum.Disabled,
        };
        BallShadow = Marker("BallGroundShadow",
            new CylinderMesh { TopRadius = 1f, BottomRadius = 1f, Height = .02f, RadialSegments = 32 }, shadowMat);
        BallShadow.CastShadow = GeometryInstance3D.ShadowCastingSetting.Off;
        AddChild(BallShadow);

        var cyan = MarkerMaterial(MarkerYou);
        var amber = MarkerMaterial(new Color(1f, .72f, .18f));
        var yellow = MarkerMaterial(new Color(1f, .95f, .55f));
        var blue = MarkerMaterial(new Color(.35f, .65f, 1f));
        Cursor = Marker("ControlledRing",
            RingMesh(.50f, .56f), cyan);
        AddChild(Cursor);
        BallRing = Marker("BallRing",
            RingMesh(.20f, .25f), yellow);
        AddChild(BallRing);
        PressureRing = Marker("PressureRing",
            RingMesh(.50f, .54f), blue);
        AddChild(PressureRing);
        ControlArrow = Marker("ControlledArrow",
            ArrowMesh(), cyan);
        ControlArrow.RotationDegrees = new Vector3(180f, 0f, 0f);
        AddChild(ControlArrow);
        OwnerArrow = Marker("BallOwnerArrow",
            ArrowMesh(), amber);
        OwnerArrow.RotationDegrees = new Vector3(180f, 0f, 0f);
        AddChild(OwnerArrow);

        ControlName = TrackerLabel("ControlledName", MarkerYou, "YOU");
        OwnerName = TrackerLabel("BallOwnerName", new Color(1f, .72f, .18f), "BALL");
        AddChild(ControlName); AddChild(OwnerName);

        RenderProfile.ApplyViewport(GetViewport());
        Cam = new BroadcastCamera { Name = "BroadcastCamera", Fov = 55, Far = 600f };
        AddChild(Cam);
        Cam.MakeCurrent();

        // One shared InputHub: the HUD touch buttons used to drive a different
        // instance from the one MatchView.Read() polls, so touch/pad edges died.
        Hud = new Hud { Input = Input };
        AddChild(Hud);
        Hud.OnQuit = () => _onExit?.Invoke();
        Hud.OnResume = () => Hud.SetPaused(false);
        Hud.OnCamera = () => Cam.Cycle();
        bool touch = DisplayServer.IsTouchscreenAvailable() || OS.HasFeature("mobile") || OS.HasFeature("web");
        Hud.SetTouch(touch);
        if (_opts.Mode == MatchEngine.ModeTraining || _opts.Mode == MatchEngine.ModeShootout)
        {
            if (_opts.Mode == MatchEngine.ModeTraining)
            {
                _coach = new TrainingCoach();
                bool practiceArena = GameApp.Instance?.Mode == GameMode.PracticeArena
                                     || System.Array.IndexOf(OS.GetCmdlineUserArgs(), "--practice") >= 0;
                if (practiceArena) _coach.StartIndex = _coach.Lessons.Count - 1; // straight to free practice
            }
            _modeOverlay = new ModeOverlay();
            _modeOverlay.Setup(_opts.Mode);
            AddChild(_modeOverlay);
            Hud.ShowToast(_opts.Mode == MatchEngine.ModeTraining ? "TRAINING GROUND" : "PENALTY SHOOTOUT", 1.8f);
        }
        else Hud.ShowToast("KICK OFF!", 1.8f);
        Sync(0f);
    }

    public override void _ExitTree()
    {
        if (_gameplay != null && Engine != null) _gameplay.Write(Engine, Rigs, _motion.Metrics);
        base._ExitTree();
    }

    /// <summary>Draw the match without stepping it (see --freeze-sim in Boot).</summary>
    public bool FreezeSim;

    private float _qaPrevSince;
    private int _netHitsSeen;
    private bool _netPushing;

    public override void _PhysicsProcess(double delta)
    {
        if (!_built) return;
        float dt = (float)delta;
        _time += dt;
        var cmd = Input.Read(dt);
        // WASD is camera-relative: W always means "towards the top of the screen",
        // including the behind-the-player and top-down angles.  The pure-C# engine
        // works in world X/Z, so rotate the stick here where the camera basis lives.
        if (cmd.Move.LengthSquared() > 0.0001f)
        {
            var basis = Cam.GlobalTransform.Basis;
            var right = new System.Numerics.Vector2(basis.X.X, basis.X.Z);
            var up = new System.Numerics.Vector2(basis.Y.X, basis.Y.Z);
            if (right.LengthSquared() < 1e-4f || up.LengthSquared() < 1e-4f)
            {
                right = new System.Numerics.Vector2(1f, 0f);
                up = new System.Numerics.Vector2(0f, -1f);
            }
            right = System.Numerics.Vector2.Normalize(right);
            up = System.Numerics.Vector2.Normalize(up);
            var worldMove = right * cmd.Move.X + up * (-cmd.Move.Y);
            cmd.Move = worldMove.LengthSquared() > 1f
                ? System.Numerics.Vector2.Normalize(worldMove) : worldMove;
            if (cmd.SwitchDir.LengthSquared() > 0f)
            {
                var ws = right * cmd.SwitchDir.X + up * (-cmd.SwitchDir.Y);
                cmd.SwitchDir = ws.LengthSquared() > 1e-4f ? System.Numerics.Vector2.Normalize(ws) : System.Numerics.Vector2.Zero;
            }
        }
        if (Input.PausePressed)
        {
            // Esc leaves photo mode before it opens the pause menu.
            if (Hud.PhotoModeActive) { Hud.TogglePhotoMode(); Input.Reset(); return; }
            Hud.SetPaused(!Hud.Paused);
            _pending = PlayerCommand.None;
            Input.Reset();
        }
        if (Input.CameraPressed) Cam.Cycle();
        if (Godot.Input.IsPhysicalKeyPressed(Key.P))
        {
            if (!_photoKeyHeld) { _photoKeyHeld = true; Hud.TogglePhotoMode(); }
        }
        else _photoKeyHeld = false;
        // QA / graphics benchmark (--freeze-sim): the match is held at its kick-off
        // line-up and only drawn, so a shot shows the same scene whatever the gameplay
        // code does (a mid-match frame changed with every change to how the match plays).
        if (FreezeSim)
        {
            Sync(dt);
            Hud.Update(Engine, dt, Input.Charge, Cam.ModeName);
            return;
        }
        if (Hud.Paused)
        {
            // Keep draining authoritative packets even while the local UI is paused.
            Online?.Client.Poll();
            // Sync with dt=0 freezes player animations (prevents running on the spot).
            Sync(0f);
            Hud.Update(Engine, dt, Input.Charge, Cam.ModeName);
            return;
        }
        if (Online != null) Online.Step(dt, cmd);   // send input + predict/reconcile
        else
        {
            // Engine.Step() uses a fixed-tick accumulator.  When a physics frame
            // produces no tick, buffer the one-shot edges until one does.
            MergePending(cmd);
            if (_aiVsAi) { Engine.State.Controlled = -1; _pending = PlayerCommand.None; }
            int before = Engine.CurrentTick;
            var stepped = _pending;
            long gpStep = GameplayReport.Now();
            Engine.Step(dt, _pending);
            _gameplay?.AddStep(GameplayReport.Ms(gpStep));
            bool ticked = Engine.CurrentTick != before;
            if (ticked) _pending = PlayerCommand.None;
            if (_coach != null)
            {
                if (Input.TrainingNextPressed) _coach.Next(Engine);
                else if (Input.TrainingPrevPressed) _coach.Previous(Engine);
                else _coach.Update(Engine, ticked ? stepped : cmd, dt);
            }
        }
        PlayEventSounds();
        long gpSync = GameplayReport.Now();
        Sync(dt);
        if (_gameplay != null) { _gameplay.AddSync(GameplayReport.Ms(gpSync)); _gameplay.Frame(Engine, Rigs, delta); }
        // Crowd reacts to goals and settles back down between them.
        int goals = Engine.State.Score[0] + Engine.State.Score[1];
        if (_lastGoals >= 0 && goals > _lastGoals)
        {
            _crowd.OnGoal();
            for (int i = 0; i < _face.Length && i < Engine.State.Players.Length; i++)
            {
                bool home = Engine.State.Players[i].Team == 0;
                _face[i].ReactToEvent(home ? "goal_scored" : "goal_conceded");
                _ambient[i].OnGoal(home);
            }
        }
        _lastGoals = goals;
        _crowd.Update(dt);
        RecordBlendClips();
        var stadium = GetNodeOrNull<Stadium>("Stadium");
        stadium?.UpdateCrowd(dt);
        stadium?.UpdateWeather();
        UpdateKitWeathering(dt);
        Hud.Update(Engine, dt, Input.Charge, Cam.ModeName);
        _modeOverlay?.UpdateOverlay(Engine, _coach);
        AutoplayReport();
        // Phase 4: Trigger post-match screen on FullTime
        if (Engine.State.Phase == Phase.FullTime && OnMatchEnd != null)
        {
            GameApp.Instance?.RememberHeat(Engine.Heat);
            GameApp.Instance?.RememberBlend(_blend);
            GameApp.Instance?.RememberEvents(Engine.Events);
            OnMatchEnd(Engine.State);
            OnMatchEnd = null; // only once
        }
    }

    // ---- QA: --autoplay plays a whole match/shootout/drill unattended, logging
    // progress every 5 game-minutes and a summary at the end, then quits.
    private readonly bool _autoplay = System.Array.IndexOf(OS.GetCmdlineUserArgs(), "--autoplay") >= 0;
    private int _autoplayBucket = -1;
    private readonly bool _aiVsAi = System.Array.IndexOf(OS.GetCmdlineUserArgs(), "--ai-vs-ai") >= 0;
    private bool _autoplayDone;
    private double _autoplayStart = -1;
    private void AutoplayReport()
    {
        if (!_autoplay || _autoplayDone || Engine == null) return;
        var S = Engine.State;
        double now = Time.GetTicksMsec() / 1000.0;
        if (_autoplayStart < 0) _autoplayStart = now;
        int bucket = S.Clock > 0 ? (int)(S.Clock / 300f) : (int)((now - _autoplayStart) / 30.0);
        if (bucket != _autoplayBucket)
        {
            _autoplayBucket = bucket;
            GD.Print($"[AUTOPLAY] {S.Clock / 60f:0}' half {S.Half} {S.Phase} score {S.Score[0]}-{S.Score[1]} "
                   + $"shots {S.Shots[0]}-{S.Shots[1]} fps {Godot.Engine.GetFramesPerSecond():0} real {now - _autoplayStart:0}s");
        }
        bool trainingDone = _opts.Mode == MatchEngine.ModeTraining && now - _autoplayStart > 90;
        if (S.Phase == Phase.FullTime || trainingDone)
        {
            _autoplayDone = true;
            int K(EventKind k) { int n = 0; foreach (var e in Engine.Events) if (e.Kind == k) n++; return n; }
            int T(string t) { int n = 0; foreach (var e in Engine.Events) if (e.Text.StartsWith(t)) n++; return n; }
            GD.Print($"[AUTOPLAY] END mode {_opts.Mode} score {S.Score[0]}-{S.Score[1]} shots {S.Shots[0]}-{S.Shots[1]} "
                   + $"on target {S.ShotsOnTarget[0]}-{S.ShotsOnTarget[1]} passes {S.Passes[0]}-{S.Passes[1]} "
                   + $"fouls {S.Fouls[0]}-{S.Fouls[1]} corners {S.Corners[0]}-{S.Corners[1]} "
                   + $"(last {Engine.Events.Count} events: throw-ins {T("Throw-in")} goal kicks {T("Goal kick")} saves {K(EventKind.Save)}) "
                   + $"shootout {S.ShootoutKicksHome}/{S.ShootoutKicksAway} real {now - _autoplayStart:0}s");
            int from = Math.Max(0, Engine.Events.Count - 60);
            for (int i = from; i < Engine.Events.Count; i++)
                GD.Print($"[AUTOPLAY]   {Engine.Events[i].Clock:0}' {Engine.Events[i].Kind}: {Engine.Events[i].Text}");
                        GetTree().CreateTimer(3.0).Timeout += () => GetTree().Quit();
        }
    }

    private MatchEvent? _lastSoundEvent;
    private readonly CommentaryAudio _commentary = new();
    private CommentaryContext _commentaryCtx = new();
    public ReplaySystem Replay = new();

    /// <summary>Plays the procedural sound for each match event raised since the last tick.
    /// The "Audio" autoload is Scripts/Core/Audio/ProceduralAudio.gd; without it this does nothing.</summary>
    /// <summary>Sample which movement clip each player is using (BlendLearner).</summary>
    private void RecordBlendClips()
    {
        if (++_blendFrame % 6 != 0 || Engine == null) return;
        int owner = Engine.State.Ball.Owner;
        foreach (var p in Engine.State.Players)
        {
            float speed = Mx.Flat(p.Vel).Length();
            int band = speed < .5f ? 0 : speed < 1.8f ? 1 : speed < 3.2f ? 2 : speed < 5f ? 3 : 4;
            string clip = band switch { 0 => "idle", 1 => "walk", 2 => "jog", 3 => "run", _ => "sprint" };
            int ball = p.Index == owner ? (p.Dribbling ? 2 : 1) : 0;
            _blend.Weights.Record(new BlendCell { SpeedBand = band, TurnBand = 0, BallState = ball }, clip);
        }
        _blend.Weights.Normalise();
    }

    private void PlayEventSounds()
    {
        // #758: the ball has hit the back netting - bulge it there
        if (Engine.State.NetHits != _netHitsSeen)
        {
            _netHitsSeen = Engine.State.NetHits;
            var st = Engine.State;
            GetNodeOrNull<Stadium>("Stadium")?.NetImpactAt(new Vector3(st.NetHitPos.X, st.NetHitPos.Y, st.NetHitPos.Z),
                new Vector3(st.NetHitVel.X, st.NetHitVel.Y, st.NetHitVel.Z), st.NetGive);
        }
        if (Engine.State.NetPush > 0f || _netPushing)
        {
            var bp = Engine.State.Ball.Pos;
            GetNodeOrNull<Stadium>("Stadium")?.NetPush(new Vector3(bp.X, bp.Y, bp.Z), Engine.State.NetPush);
            _netPushing = Engine.State.NetPush > 0f;
        }
        var events = Engine.Events;
        if (events.Count == 0) return;
        var newest = events[events.Count - 1];
        if (ReferenceEquals(newest, _lastSoundEvent)) return;
        int start = events.Count - 1;                       // first call: only the latest event
        if (_lastSoundEvent != null)
        {
            int seen = events.LastIndexOf(_lastSoundEvent);
            start = seen >= 0 ? seen + 1 : Math.Max(0, events.Count - 8);   // trimmed out of the list: catch up a little
        }
        var audio = GetNodeOrNull("/root/Audio");
        if (audio != null)
            for (int i = start; i < events.Count; i++)
                audio.Call("play_for_event", events[i].Kind.ToString());
        // Crowd celebration on goal + commentary + replay.
        for (int i = start; i < events.Count; i++)
        {
            var evt = events[i];
            Replay.RecordEvent(evt, Engine.CurrentTick);
            if (evt.Kind == EventKind.Goal)
            {
                var stadium = GetNodeOrNull<Stadium>("Stadium");
                stadium?.CelebrateCrowd(5f);
                // (#758: the net now bulges when the ball actually reaches it - NetHits, below)
                Pitchside?.OnGoal(evt.Side);
                // Update commentary context with score.
                _commentaryCtx.HomeScore = Engine.State.Score[0];
                _commentaryCtx.AwayScore = Engine.State.Score[1];
                _commentaryCtx.Minute = (int)(Engine.State.Clock / 60f);
                _commentaryCtx.LastScorer = evt.Text;
                _commentaryCtx.LastScorerTeam = evt.Side == 0 ? "Home" : "Away";
                string line = _commentary.Generate(CommentaryEvent.Goal, _commentaryCtx);
                Hud?.AddCommentary(line);
                audio?.Call("play_voice_cue", "goal");
                audio?.Call("play_chant");
            }
            else if (evt.Kind == EventKind.Shot)
            {
                _commentaryCtx.LastScorer = evt.Text;
                string line = _commentary.Generate(CommentaryEvent.Shot, _commentaryCtx);
                Hud?.AddCommentary(line);
                audio?.Call("play_voice_cue", "excited");
            }
            else if (evt.Kind == EventKind.Save)
            {
                string line = _commentary.Generate(CommentaryEvent.Save, _commentaryCtx);
                Hud?.AddCommentary(line);
                audio?.Call("play_voice_cue", "excited");
            }
            else if (evt.Kind == EventKind.Foul)
            {
                string line = _commentary.Generate(CommentaryEvent.Foul, _commentaryCtx);
                Hud?.AddCommentary(line);
                audio?.Call("play_voice_cue", "calm");
            }
            else if (evt.Kind == EventKind.Corner)
            {
                string line = _commentary.Generate(CommentaryEvent.Corner, _commentaryCtx);
                Hud?.AddCommentary(line);
            }
            else if (evt.Kind == EventKind.Offside)
            {
                string line = _commentary.Generate(CommentaryEvent.Offside, _commentaryCtx);
                Hud?.AddCommentary(line);
            }
        }
        _lastSoundEvent = newest;
    }

    private float _kitTimer;
    /// <summary>Kits soak in the rain and pick up grass stains as the match goes on (kit.gdshader wet / dirt).
    /// Players who go to ground (slides, tackles, dives, falls) get dirtier.  Presentation only.</summary>
    private void UpdateKitWeathering(float dt)
    {
        _kitTimer -= dt;
        if (_kitTimer > 0f) return;
        _kitTimer = .5f;
        float wet = ArenaFC.Core.Weather.Raining ? .85f : 0f;
        float played = Math.Clamp(Engine.State.Clock / (Math.Max(1f, _opts.HalfMinutes) * 120f), 0f, 1f);
        for (int i = 0; i < Rigs.Length; i++)
        {
            var rig = Rigs[i].Soccer;
            if (rig?.KitShader == null) continue;
            var p = Engine.State.Players[i];
            if (p.Action is "slide" or "tackle" or "dive" or "fall" or "foul" || p.Action.StartsWith("keeper_dive"))
                _grime[i] = Math.Min(1f, _grime[i] + .12f);
            float dirt = Math.Clamp(played * .35f + _grime[i] * .55f + wet * .2f, 0f, .9f);
            rig.SetKitParam("wet", wet);
            rig.SetKitParam("dirt", dirt);
            rig.SetKitParam("wind", Math.Clamp(_opts.WindSpeed / 14f, 0f, 1f));
        }
    }
    private float[] _grime = new float[64];

    private static readonly bool BallProbeOn = System.Environment.GetEnvironmentVariable("ARENA_BALL_PROBE") == "1";
    private int _bpPrevOwner = -1, _bpFrame, _bpPrevLastTouch = -1;
    private System.Numerics.Vector3 _bpPrevBall; private Vector3 _bpPrevDrawn; private float _bpPrevVel;
    private readonly System.Collections.Generic.Dictionary<int, System.Collections.Generic.List<float>> _bpGap = new();
    private readonly System.Collections.Generic.List<(int player, int frame, string kind, string clip)> _bpEvents = new();

    /// <summary>ARENA_BALL_PROBE=1 (#758, owner: "when the ball is kicked the feet don't touch or strike the ball"):
    /// every frame, the gap between the drawn ball's surface and the nearer boot of each player within 2.5 m; at
    /// each touch (a release from a player's feet, or a first touch taking it) prints BALLTOUCH lines with the gap
    /// from 8 frames before to 6 after, so the strike's distance and timing can both be read.</summary>
    private void ProbeBallContact(BallState b)
    {
        _bpFrame++;
        var players = Engine.State.Players;
        for (int i = 0; i < Rigs.Length && i < players.Length; i++)
        {
            if (!_bpGap.TryGetValue(i, out var hist)) _bpGap[i] = hist = new();
            float gap = 9f;
            if (Rigs[i].Soccer is { } sr && (G(players[i].Pos) - _ballDrawn).Length() < 2.5f
                && sr.BootSegments(out var lh, out var lt, out var rh, out var rt))
            {
                static float Seg(Vector3 p, Vector3 a, Vector3 c)
                {
                    var ab = c - a; float t = Mathf.Clamp((p - a).Dot(ab) / Mathf.Max(1e-6f, ab.LengthSquared()), 0f, 1f);
                    return (p - (a + ab * t)).Length();
                }
                gap = Mathf.Max(0f, Mathf.Min(Seg(_ballDrawn, lh, lt), Seg(_ballDrawn, rh, rt)) - .11f);
            }
            hist.Add(gap);
        }
        bool released = _bpPrevOwner >= 0 && b.Owner < 0 && Mx.Flat(b.Vel).Length() > 2f;
        bool taken = b.Owner >= 0 && _bpPrevOwner != b.Owner;
        if (released) _bpEvents.Add((_bpPrevOwner, _bpFrame, Mx.Flat(b.Vel).Length() > 14f ? "shot" : "pass", players[_bpPrevOwner].Action));
        else if (taken)
        {
            _bpEvents.Add((b.Owner, _bpFrame, "take", players[b.Owner].Action));
            GD.Print(System.FormattableString.Invariant($"TAKEDIST {b.Owner} {players[b.Owner].Action} sim {Mx.FlatDist(players[b.Owner].Pos, _bpPrevBall):F2} drawnPrev {(G(players[b.Owner].Pos) - _bpPrevDrawn).Length():F2} keeper {players[b.Owner].IsKeeper} prevOwner {_bpPrevOwner} ballH {_bpPrevBall.Y:F2} ballV {_bpPrevVel:F1}"));
        }
        _bpPrevOwner = b.Owner; _bpPrevLastTouch = b.LastTouch; _bpPrevBall = b.Pos; _bpPrevDrawn = _ballDrawn; _bpPrevVel = Mx.Flat(b.Vel).Length();
        for (int e = _bpEvents.Count - 1; e >= 0; e--)
        {
            var ev = _bpEvents[e];
            if (_bpFrame - ev.frame < 6) continue;
            var hist = _bpGap[ev.player];
            int end = hist.Count - 1, at = end - (_bpFrame - ev.frame);
            var w = new System.Text.StringBuilder();
            for (int k = at - 8; k <= at + 6; k++) w.Append(k >= 0 && k <= end ? hist[k].ToString("F3", System.Globalization.CultureInfo.InvariantCulture) : "nan").Append(' ');
            GD.Print($"BALLTOUCH {ev.player} {ev.frame} {ev.kind} {ev.clip} {w}");
            _bpEvents.RemoveAt(e);
        }
    }

    /// <summary>Seconds before a kick or first touch over which the drawn ball is drawn onto the boot.</summary>
    public const float StrikeBlendTime = .12f;
    /// <summary>Furthest the drawn ball is drawn to a boot (m): beyond it the miss is left for the clip to fix.</summary>
    public const float MaxStrikePull = .35f;
    /// <summary>The same for a first touch (the ball is already closing on the boot).</summary>
    public const float ReceiveBlendTime = .07f;

    /// <summary>#758 (owner: "when the ball is kicked the feet don't touch or strike the ball"): at the frame the
    /// simulation released a pass or shot the boot was a median 9-11 cm from the drawn ball, and touching it a third
    /// of the time; first touches 31-55 cm.  The simulation's ball is authoritative and untouched; the *drawn* ball
    /// moves onto the striking / receiving boot over the last StrikeBlendTime before the touch, so the ball leaves
    /// (or arrives at) the boot, then eases back onto the simulation's ball.</summary>
    private Vector3 StrikeBlend(BallState b, Vector3 drawn)
    {
        if (!b.HasPending && b.Owner < 0) return PickupBlend(b, drawn);
        if (!b.HasPending && b.Owner >= 0) return DribbleBlend(b, drawn);
        if (!b.HasPending || b.PendingFrom < 0 || b.PendingFrom >= Rigs.Length || (b.PendingKind != 1 && b.PendingKind != 2)) return drawn;
        // (the weight of the last blend stays set through the touch frame, which StrikeBlend no longer sees as pending)
        var actor = Engine.State.Players[b.PendingFrom];
        float until = actor.ActionContactAt - (actor.ActionDuration - actor.ActionTimer);
        // a first touch: the ball is flying in, so its gap to the boot closes by itself - draw it on over the last
        // few frames only, and let it cover the ball's own last-frame travel
        float window = b.PendingKind == 2 ? ReceiveBlendTime : StrikeBlendTime;
        if (until < 0f || until > window || actor.ActionContactAt <= 0f) return drawn;
        if (!BootContact(b.PendingFrom, drawn, out var contact, b.PendingKind == 2 ? MaxStrikePull + Mx.Flat(b.Vel).Length() * window : MaxStrikePull)) return drawn;
        float w = 1f - until / window; w = w * w * (3f - 2f * w);
        _strikeBy = b.PendingFrom; _strikeW = w;
        if (BallProbeOn) GD.Print(System.FormattableString.Invariant($"STRIKEPULL {b.PendingFrom} {b.PendingKind} {w:F2} {(contact - drawn).Length():F3}"));
        return drawn.Lerp(contact, w);
    }

    /// <summary>A loose ball a running player collects takes no action in the simulation: he gets it once he is within
    /// about 1 m (a third of all takes, 12 Dec - and the ball was drawn 0.6-1 m from his boots when he did).  As a
    /// player closes on a low loose ball the drawn ball is drawn onto his nearer boot, fully by PickupNear.</summary>
    public const float PickupFar = 1.7f, PickupNear = 1.0f;
    /// <summary>The simulation hands a loose ball over ~1 m from the body, 0.5-0.8 m from the boots: a pickup may draw it
    /// further than a kick (it is rolling into the stride anyway), and the take then pushes it on to the carry spot.</summary>
    public const float MaxPickupPull = .7f;

    /// <summary>#758 (owner 13 Dec: "not fully convinced on the ball and leg movement in sync"): the simulation plays
    /// a dribble touch when the rolling ball is back at the striking foot (BallState.TouchIn says when), without
    /// knowing where the animated boots are - a boot was on the ball at 18-36% of touches (median gap 13-24 cm).  Over
    /// the last DribbleReachTime the free leg reaches for where the ball will be, and around the touch the drawn ball
    /// meets the boot (at most DribblePull), so every touch is a foot playing the ball.</summary>
    public const float DribbleReachTime = .28f, DribbleAfterTime = .08f, DribblePull = .22f;

    private Vector3 DribbleBlend(BallState b, Vector3 drawn)
    {
        int o = b.Owner;
        if (o >= Rigs.Length || b.TouchIn < 0f || Rigs[o].Soccer is not { } sr) return drawn;
        var p = Engine.State.Players[o];
        float pre = b.TouchIn < DribbleReachTime ? 1f - b.TouchIn / DribbleReachTime : 0f;
        float post = b.SinceTouch < DribbleAfterTime ? 1f - b.SinceTouch / DribbleAfterTime : 0f;
        float w = Mathf.Max(pre * pre * (3f - 2f * pre), post);
        if (w <= 0f) return drawn;
        // where the ball will be at the touch: his spot then, TouchLead along his run
        var dir = Mx.Flat(p.Vel); dir = dir.LengthSquared() > .01f ? Mx.Norm(dir) : Mx.Norm(Mx.Flat(p.Facing));
        var at = p.Pos + p.Vel * Math.Max(0f, b.TouchIn) + dir * b.TouchLead;
        sr.SetFootReach(pre > post ? new Vector3(at.X, .11f, at.Z) : drawn, w);
        float pull = Mathf.Max(b.TouchIn < .08f ? 1f - b.TouchIn / .08f : 0f, post);
        if (pull <= 0f || !BootContact(o, drawn, out var contact, DribblePull)) return drawn;
        return drawn.Lerp(contact, pull);
    }

    private Vector3 PickupBlend(BallState b, Vector3 drawn)
    {
        if (b.Pos.Y > .35f || Mx.Flat(b.Vel).Length() > 9f) { _strikeW = 0f; return drawn; }
        var players = Engine.State.Players;
        int best = -1; float bestD = PickupFar;
        for (int i = 0; i < players.Length && i < Rigs.Length; i++)
        {
            var p = players[i];
            if (p.IsKeeper || p.SentOff) continue;
            float d = Mx.FlatDist(p.Pos, b.Pos);
            if (d >= bestD) continue;
            var to = Mx.FlatDir(p.Pos, b.Pos);
            var rel = Mx.Flat(p.Vel) - Mx.Flat(b.Vel);
            if (rel.X * to.X + rel.Z * to.Z < .5f) continue;      // not closing on it
            best = i; bestD = d;
        }
        if (best < 0) { _strikeW = 0f; return drawn; }
        float w = Mathf.Clamp((PickupFar - bestD) / (PickupFar - PickupNear), 0f, 1f); w = w * w * (3f - 2f * w);
        Rigs[best].Soccer?.SetFootReach(drawn, w);   // the leg reaches for it (from the next frame) ...
        if (!BootContact(best, drawn, out var contact, MaxPickupPull)) { _strikeW = 0f; return drawn; }
        _strikeBy = best; _strikeW = w;               // ... and the ball is drawn onto the boot
        return drawn.Lerp(contact, w);
    }

    private int _strikeBy = -1, _qaPrevOwner = -1;
    private Vector3 _qaPrevDrawn;
    private float _strikeW;

    /// <summary>Where the ball's centre sits touching player i's nearer boot (laces / instep), from the ball's side.</summary>
    private bool BootContact(int i, Vector3 ball, out Vector3 contact, float maxPull = MaxStrikePull)
    {
        contact = ball;
        if (i < 0 || i >= Rigs.Length || Rigs[i].Soccer is not { } sr || !sr.BootSegments(out var lh, out var lt, out var rh, out var rt)) return false;
        static Vector3 Near(Vector3 p, Vector3 a, Vector3 c)
        {
            var ab = c - a; float t = Mathf.Clamp((p - a).Dot(ab) / Mathf.Max(1e-6f, ab.LengthSquared()), 0f, 1f);
            return a + ab * t;
        }
        Vector3 nl = Near(ball, lh, lt), nr = Near(ball, rh, rt);
        Vector3 boot = (nl - ball).LengthSquared() < (nr - ball).LengthSquared() ? nl : nr;
        if ((boot - ball).Length() > maxPull + .11f) return false;   // too far to draw the ball over without it looking magnetised
        var dir = ball - boot; if (dir.LengthSquared() < 1e-6f) dir = Vector3.Up;
        contact = boot + dir.Normalized() * .11f;
        contact.Y = Mathf.Max(contact.Y, .11f);              // never into the grass
        return true;
    }

    private void Sync(float dt)
    {
        var b = Engine.State.Ball;
        int owner = b.Owner;
        int ctrl = Engine.State.Controlled;
        bool hasOwner = owner >= 0 && owner < Rigs.Length;
        var held = HeldBall(b, out int holder);
        if (held != null && holder != _holdBy) { _holdBy = holder; _holdW = 0f; }
        _holdW = held != null ? Mathf.Min(1f, _holdW + dt / .12f) : Mathf.Max(0f, _holdW - dt / .15f);
        for (int i = 0; i < Rigs.Length; i++)
        {
            var p = Engine.State.Players[i];
            var rig = Rigs[i];
            if (rig.Soccer != null)
            {
                rig.Soccer.HoldWeight = i == _holdBy ? _holdW : 0f;
                if (i == holder && held is { } hp) rig.Soccer.HoldPoint = hp;
            }
            rig.Position = new Vector3(p.Pos.X, 0, p.Pos.Z);
            float yaw = MathF.Atan2(p.Facing.X, p.Facing.Z);
            rig.Rotation = new Vector3(0, yaw, 0);
            // M4: consume authoritative sim contracts; do not synthesize local copies.
            Engine.LastActionContracts.TryGetValue(i, out var contract);
            var motion = _motion.UpdatePlayer(i, p, b, owner == i, Engine.CurrentTick, contract);
            if (rig.Soccer != null)
            {
                rig.Soccer.AnimMetrics = _motion.Metrics;
                if (motion != null)
                {
                    rig.Soccer.ApplyMotion(motion);
                    var toBall = new Vector2(p.Pos.X - b.Pos.X, p.Pos.Z - b.Pos.Z);
                    MotionAudio.Play(this, motion, toBall.Length(), new Vector2(p.Vel.X, p.Vel.Z).Length());
                }
            }       
            RigAnimator.Pose(rig, p, dt, _time, b.Owner >= 0 ? b.CarryPos : b.Pos);
            var ambient = _ambient[i].Update(dt, _time, i == owner, i != owner, p.Stamina);
            var (faceYaw, facePitch, faceRoll) = _face[i].Update(dt);
            if (rig.BoneIndex.TryGetValue("Head", out int headBone) && rig.Skeleton != null
                && (MathF.Abs(facePitch) > .001f || MathF.Abs(faceRoll) > .001f))
            {
                // Small readable head reaction without fighting the gait pose.
                var q = rig.Skeleton.GetBonePoseRotation(headBone);
                rig.Skeleton.SetBonePoseRotation(headBone,
                    q * new Quaternion(new Vector3(1f, 0f, 0f), facePitch * .6f)
                      * new Quaternion(new Vector3(0f, 0f, 1f), faceRoll * .6f));
            }
            // The world-space role trackers below carry the useful names; hide
            // the rig's own duplicate label to avoid stacked text over key players.
            rig.NameLabel.Visible = false;
        }
        Officials?.Sync(Engine, dt, _time);
        // A carried ball is drawn where it really is in its touch cycle (CarryPos: pushed
        // ahead, rolling, touched again); the simulation keeps the carrier's control spot
        // in Pos.  When a carry ends (tackle, pass, shot) the drawn ball eases onto the
        // simulation's ball over ~0.1 s instead of jumping the difference.
        var drawTarget = G(b.Owner >= 0 ? b.CarryPos : b.Pos);
        // ... and a ball a player takes eases onto his carry spot the same way (#758: it jumped there).
        bool touchedNow = _ballWasCarried != (b.Owner >= 0);
        if (held is { } heldAt) drawTarget = heldAt;
        if (touchedNow || (held != null) != _ballWasHeld)
        {
            _ballWasHeld = held != null;
            // the touch frame itself: the ball is at the boot that struck / took it (StrikeBlend drew it there), and
            // eases onto the simulation's ball from the next frame
            int who = b.Owner >= 0 ? b.Owner : b.LastTouch;
            // only where the ball was already being drawn onto this player's boot - never a jump for a loose-ball pickup
            Vector3 c = _ballDrawn;
            bool onBoot = who >= 0 && who == _strikeBy && _strikeW > .5f && BootContact(who, _ballDrawn, out c);
            _ballDrawOffset = (onBoot ? c : _ballDrawn) - drawTarget;
            _strikeBy = -1; _strikeW = 0f;
        }
        else _ballDrawOffset *= Mathf.Exp((held != null || _holdW > 0f ? -14f : -30f) * dt);
        _ballWasCarried = b.Owner >= 0;
        if (_ballDrawOffset.LengthSquared() > 4f) _ballDrawOffset = Vector3.Zero; // a restart: snap
        _ballDrawn = drawTarget + _ballDrawOffset;
        if (held == null) _ballDrawn = StrikeBlend(b, _ballDrawn);
        Ball.Position = _ballDrawn;
        if (BallProbeOn) ProbeBallContact(b);
        if (_gameplay != null)
        {
            bool releasedNow = _qaPrevOwner >= 0 && b.Owner < 0 && Mx.Flat(b.Vel).Length() > 2f;
            if (releasedNow && Rigs[_qaPrevOwner].Soccer is { } kr && kr.BootSegments(out var klh, out var klt, out var krh, out var krt))
            {
                static float Seg(Vector3 p, Vector3 a, Vector3 c)
                {
                    var ab = c - a; float t = Mathf.Clamp((p - a).Dot(ab) / Mathf.Max(1e-6f, ab.LengthSquared()), 0f, 1f);
                    return (p - (a + ab * t)).Length();
                }
                _gameplay.Kick(Mathf.Min(Seg(_ballDrawn, klh, klt), Seg(_ballDrawn, krh, krt)) - .11f < .03f);
            }
            bool tookNow = _qaPrevOwner < 0 && b.Owner >= 0 && !b.HasPending && b.Owner < Rigs.Length
                           && Engine.State.Players[b.Owner].Action is "run" or "sprint" or "jog" or "idle" or "walk";
            if (tookNow && Rigs[b.Owner].Soccer is { } pr && pr.BootSegments(out var plh, out var plt, out var prh, out var prt))
            {
                static float Seg2(Vector3 p, Vector3 a, Vector3 c)
                {
                    var ab = c - a; float t = Mathf.Clamp((p - a).Dot(ab) / Mathf.Max(1e-6f, ab.LengthSquared()), 0f, 1f);
                    return (p - (a + ab * t)).Length();
                }
                _gameplay.Pickup(Mathf.Min(Seg2(_qaPrevDrawn, plh, plt), Seg2(_qaPrevDrawn, prh, prt)) - .11f < .03f);
            }
            // #758 (owner 13 Dec: "not fully convinced on the ball and leg movement in sync"): each dribble touch
            // (the carry's touch clock restarting while he runs with it) - is a boot on the ball when it is played?
            bool touchNow = b.Owner >= 0 && b.Owner == _qaPrevOwner && b.SinceTouch + .05f < _qaPrevSince
                            && b.Owner < Rigs.Length && Mx.Flat(Engine.State.Players[b.Owner].Vel).Length() > 1.5f;
            if (touchNow && Rigs[b.Owner].Soccer is { } dr && dr.BootSegments(out var dlh, out var dlt, out var drh, out var drt))
            {
                static float Seg3(Vector3 p, Vector3 a, Vector3 c)
                {
                    var ab = c - a; float t = Mathf.Clamp((p - a).Dot(ab) / Mathf.Max(1e-6f, ab.LengthSquared()), 0f, 1f);
                    return (p - (a + ab * t)).Length();
                }
                _gameplay.DribbleTouch(Mathf.Max(0f, Mathf.Min(Seg3(_ballDrawn, dlh, dlt), Seg3(_ballDrawn, drh, drt)) - .11f));
            }
            _qaPrevSince = b.SinceTouch;
            _qaPrevOwner = b.Owner; _qaPrevDrawn = _ballDrawn;
        }
        // #758: the sun already casts the ball's shadow; this is only the contact shade under it.  It was drawn 40 cm
        // across each way - a black disc four times the ball's size, next to its real shadow.
        float shadowHeight = Math.Clamp(_ballDrawn.Y, 0f, 8f);
        float shadowRadius = (.27f + shadowHeight * .045f) * (BallFactory.VisualRadius / (Mx.BallRadius * 1.6f));   // sized for the real ball
        BallShadow.Position = new Vector3(_ballDrawn.X, .022f, _ballDrawn.Z);
        BallShadow.Scale = new Vector3(shadowRadius, shadowRadius, shadowRadius);
        if (BallShadow.MaterialOverride is StandardMaterial3D shadowMaterial)
            shadowMaterial.AlbedoColor = new Color(.015f, .025f, .018f, Math.Clamp(.38f - shadowHeight * .035f, .08f, .38f));
        // Rotate the ball by its physical angular velocity (rad/s) about that axis.
        // This used to add (v.Z, 0, -v.X) * 190 degrees per second to the Euler angles:
        // about 36% of a true roll (v / r = 521 deg/s per m/s), so the ball looked as if
        // it were sliding, and the Euler sum made the roll axis drift as it turned.
        var w = new Vector3(b.Roll.X, b.Roll.Y, b.Roll.Z);
        float wl = w.Length();
        if (wl > 1e-3f)
        {
            var q = new Quaternion(w / wl, wl * dt) * Ball.Quaternion;
            Ball.Quaternion = q.Normalized();
        }
        // #758: past ~20 deg a frame the eye (and a broadcast camera) sees a smeared ball, not strobing panels
        if (Ball.MaterialOverride is ShaderMaterial bm) bm.SetShaderParameter("spin_blur", BallSpinBlur(wl, dt));

        // #758: eFootball's markers - a small arrow and a name over the man you control (or the carrier), nothing
        // round the ball.  The ring under the ball only shows while it is in the air, where it will read as height.
        BallRing.Visible = b.Owner < 0 && _ballDrawn.Y > BallRingHeight;
        BallRing.Position = new Vector3(_ballDrawn.X, .05f, _ballDrawn.Z);
        BallRing.RotationDegrees = Vector3.Zero;
        OwnerArrow.Visible = hasOwner && owner != ctrl;
        if (hasOwner)
        {
            var o = Engine.State.Players[owner];
            OwnerArrow.Position = new Vector3(o.Pos.X, ArrowHeight, o.Pos.Z);
            SetText(OwnerName, o.Spec.DisplayName);
            OwnerName.Modulate = owner == ctrl ? MarkerYou : new Color(1f, .72f, .18f);
            OwnerName.Position = new Vector3(o.Pos.X, NameHeight, o.Pos.Z);
        }
        OwnerName.Visible = hasOwner;
        if (ctrl >= 0 && ctrl < Rigs.Length)
        {
            var c = Engine.State.Players[ctrl];
            Cursor.Visible = true;
            Cursor.Position = new Vector3(c.Pos.X, .045f, c.Pos.Z);
            ControlArrow.Visible = true;
            ControlArrow.Position = new Vector3(c.Pos.X, ArrowHeight, c.Pos.Z);
            ControlName.Visible = !hasOwner || owner != ctrl;
            if (ControlName.Visible)
            {
                SetText(ControlName, c.Spec.DisplayName);
                ControlName.Position = new Vector3(c.Pos.X, NameHeight, c.Pos.Z);
            }

            // Mark the nearest pressing opponent only while the controlled
            // side has possession; otherwise the ball-carrier marker already
            // identifies the opponent nearest to the ball.
            bool teamHasBall = hasOwner && Engine.State.Players[owner].Team == c.Team;
            int pressure = -1;
            float bd = float.MaxValue;
            if (teamHasBall)
            {
                foreach (var q in Engine.State.Players)
                {
                    if (q.Team == c.Team || q.IsKeeper) continue;
                    float d = Mx.FlatDist(q.Pos, b.Pos);
                    if (d < bd) { bd = d; pressure = q.Index; }
                }
            }
            bool showPressure = teamHasBall && pressure >= 0 && pressure < Rigs.Length && bd < 7f;
            PressureRing.Visible = showPressure;
            if (showPressure)
            {
                var q = Engine.State.Players[pressure];
                PressureRing.Position = new Vector3(q.Pos.X, .05f, q.Pos.Z);
            }
            if (Engine.Celebrant is int sc and >= 0) CameraOnCelebration(sc, dt);
            else Cam.UpdateCamera(G(b.Pos), new Vector3(c.Pos.X, 0, c.Pos.Z), G(c.Facing), dt, G(b.Owner >= 0 ? b.CarryVel : b.Vel));
        }
        else
        {
            Cursor.Visible = false;
            ControlArrow.Visible = false;
            ControlName.Visible = false;
            PressureRing.Visible = false;
            if (Engine.Celebrant is int sc and >= 0) CameraOnCelebration(sc, dt);
            else Cam.UpdateCamera(G(b.Pos), G(b.Pos), new Vector3(1, 0, 0), dt);
        }
    }

    // #758 (13 Dec render review): after a goal the camera stayed on the empty net while the scorer wheeled away out
    // of shot; as in eFootball / FC it now follows the scorer and the team-mates running to him.
    private void CameraOnCelebration(int scorer, float dt)
    {
        var s = Engine.State.Players[scorer];
        var at = new Vector3(s.Pos.X, 0, s.Pos.Z);
        Cam.UpdateCamera(at + new Vector3(0, 1f, 0), at, G(s.Facing), dt, G(s.Vel));
    }

    /// <summary>Used by the headless self-test to drive the whole 3D match pipeline without a render loop.</summary>
    public void SimulateForTest(float seconds)
    {
        if (!_built) Build();
        int steps = (int)(seconds * 60f);
        for (int i = 0; i < steps; i++)
        {
            if (_aiVsAi) Engine.State.Controlled = -1;
            Engine.Step(1f / 60f, PlayerCommand.None);
            Sync(1f / 60f);
        }
        Hud.Update(Engine, 1f / 60f, 0f, Cam.ModeName);
    }
}
