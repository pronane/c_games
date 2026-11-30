// Arena FC - application shell: main menu, match settings, character editor, match.
using System;
using System.Collections.Generic;
using System.Linq;
using ArenaFC.Core;
using ArenaFC.Core.Input;
using ArenaFC.Core.Net;
using Godot;

namespace ArenaFC.GodotGame;

/// <summary>Phase 3.6 game mode.</summary>
public enum GameMode { Kickoff, Tournament, Training, Shootout, SkillGames, PracticeArena }

public partial class GameApp : Node3D
{
    public static GameApp? Instance;
    public MatchOptions Options = new();
    public List<CharacterSpec>? CustomHome;
    public GameMode Mode = GameMode.Kickoff;

    // P3: AI Control — delegate hard moments to AI (accessibility).
    public AIControl AIControl = new();
    public bool AIControlEnabled
    {
        get => AIControl.IsActive;
        set => AIControl.Mode = value ? AIControlMode.Situational : AIControlMode.Off;
    }

    private Node3D _menuWorld = null!;
    private Camera3D _menuCam = null!;
    private MeshInstance3D _menuBall = null!;
    private CharacterRig _menuRig = null!;
    private float _t;
    private bool _menu;

    // ---- PLAY WITH FRIENDS (protocol v2 desktop client) ----
    private OnlineMatch? _online;
    private CanvasLayer? _onlineLayer;
    private Label? _onlineStatus;
    private LineEdit? _urlEdit, _roomEdit, _nameEdit;
    private Button? _createBtn, _joinBtn, _readyBtn, _startBtn;
    private bool _onlineReady;
    private string _resumeToken = "";

    public static void Create(Node3D root)
    {
        var app = new GameApp { Name = "GameApp" };
        root.AddChild(app);
        app.Boot();
    }

    private void Boot()
    {
        Instance = this;
        // Lives on the Window, outside Clear(), so it survives every menu/match swap.
        if (GetTree().Root.GetNodeOrNull<PadMenuNavigator>("PadMenuNavigator") == null)
            GetTree().Root.CallDeferred("add_child", new PadMenuNavigator());
        LoadSave();
        ShowMenu();
    }

    private void Clear()
    {
        _menu = false;
        foreach (Node c in GetChildren()) { RemoveChild(c); c.QueueFree(); }
    }

    private static void Place(Control c, float ax, float ay, float x, float y, float w, float h)
    {
        c.AnchorLeft = c.AnchorRight = ax; c.AnchorTop = c.AnchorBottom = ay;
        c.OffsetLeft = x; c.OffsetTop = y; c.OffsetRight = x + w; c.OffsetBottom = y + h;
    }

    /// <summary>Phase 10: Pro Clubs (11v11 fixed positions, generated squad).</summary>
    public void StartProClubs()
    {
        Mode = GameMode.Kickoff;
        StartProClubsMode();
    }

    /// <summary>Phase 9: Ultimate Team screen.</summary>
    public void ShowUltimateTeam()
    {
        Clear();
        _ultimate ??= new UltimateTeam();
        var ut = _ultimate;
        if (ut.SBCs.Count == 0) ut.GenerateSBCs();

        var root = new Control { Name = "UltimateTeam" };
        root.SetAnchorsAndOffsetsPreset(Control.LayoutPreset.FullRect);
        AddChild(root);

        var box = Ui.VBox(10);
        box.AddChild(Ui.Lbl("ULTIMATE TEAM", 32, Ui.Accent));
        box.AddChild(Ui.Lbl($"Coins: {ut.Coins}", 18));
        box.AddChild(Ui.Lbl($"Club: {ut.Club.Count} players | Squad: {ut.Squad.Count}/11", 16, Ui.Sub));
        box.AddChild(Ui.Lbl($"Rating: {ut.CalculateRating()} | Chemistry: {ut.CalculateChemistry()}", 16, Ui.Sub));
        box.AddChild(Ui.Lbl($"Division: {ut.CurrentDivision} ({ut.DivisionPoints} pts)", 16, Ui.Sub));
        box.AddChild(Ui.Lbl($"Squad Battles: {ut.SquadBattlesPoints} pts", 16, Ui.Sub));
        box.AddChild(Ui.Lbl("", 10));
        box.AddChild(Ui.Btn("OPEN BRONZE PACK (500)", () => { ut.OpenPack(0); SaveGameNow(); ShowUltimateTeam(); }));
        box.AddChild(Ui.Btn("OPEN GOLD PACK (5000)", () => { ut.OpenPack(2); SaveGameNow(); ShowUltimateTeam(); }));
        box.AddChild(Ui.Btn("SQUAD BATTLES", () => { ut.PlaySquadBattles(SquadBattlesDifficulty.Pro, true, 2, 1); SaveGameNow(); ShowUltimateTeam(); }));
        box.AddChild(Ui.Btn("DIVISION RIVALS", () => { ut.PlayDivisionRivals(true, false); SaveGameNow(); ShowUltimateTeam(); }));
        box.AddChild(Ui.Btn("BACK", ShowMenu));

        var panel = Ui.PanelC(box);
        panel.SetAnchorsAndOffsetsPreset(Control.LayoutPreset.Center);
        panel.CustomMinimumSize = new Vector2(600, 500);
        root.AddChild(panel);
        PadMenuNavigator.Active = true;
        Ui.FocusFirst(box);
    }

    public void ShowMenu()
    {
        // Leaving a match (or the lobby) always disconnects cleanly.
        if (_online != null) { _online.Close(); _online = null; }
        _onlineLayer = null;
        _onlineStatus = null;
        _onlineReady = false;
        Clear();
        _menu = true;
        PadMenuNavigator.Active = true;
        _menuWorld = new Node3D { Name = "MenuWorld" };
        AddChild(_menuWorld);
        var stadium = new Stadium();
        stadium.Build(true);
        _menuWorld.AddChild(stadium);

        _menuRig = RigFactory.Create(Clubs.CreateRoster(0, 11)[^1]);
        _menuRig.EditorMode = false;
        _menuRig.Position = new Vector3(-2.4f, 0, -.4f);
        _menuWorld.AddChild(_menuRig);
        _menuBall = BallFactory.Create();
        _menuBall.Position = new Vector3(2.1f, .11f, -.2f);
        _menuWorld.AddChild(_menuBall);
        _menuCam = new Camera3D { Name = "MenuCamera", Position = new Vector3(0, 2.4f, 7.4f), Fov = 48 };
        _menuCam.LookAtFromPosition(_menuCam.Position, new Vector3(0, 1.1f, 0), Vector3.Up);
        _menuWorld.AddChild(_menuCam);
        _menuCam.MakeCurrent();

        var layer = new CanvasLayer { Layer = 30 };
        AddChild(layer);
        var root = new Control { MouseFilter = Control.MouseFilterEnum.Ignore };
        root.SetAnchorsAndOffsetsPreset(Control.LayoutPreset.FullRect);
        layer.AddChild(root);

        var title = Ui.Lbl("ARENA  FC", 62, Ui.Accent);
        title.HorizontalAlignment = HorizontalAlignment.Center;
        Place(title, 0, 0, 60, 60, 460, 90);
        root.AddChild(title);
        var sub = Ui.Lbl("3D FOOTBALL  ·  RIGGED CHARACTER STUDIO  ·  BUILD FOR ANY DEVICE", 16, Ui.Sub);
        Place(sub, 0, 0, 66, 146, 900, 28);
        sub.AutowrapMode = TextServer.AutowrapMode.Off;
        root.AddChild(sub);

        var menu = Ui.VBox(10);
        menu.AddChild(Ui.Btn("PLAY MATCH", StartMatch, true));
        menu.AddChild(Ui.Btn("CAREER", StartCareer));
        menu.AddChild(Ui.Btn("RANKED", ShowRanked));
        menu.AddChild(Ui.Btn("PRO CLUBS", StartProClubs));
        menu.AddChild(Ui.Btn("ULTIMATE TEAM", ShowUltimateTeam));
        menu.AddChild(Ui.Btn("TOURNAMENT", () => StartTournament()));
        menu.AddChild(Ui.Btn("WORLD CUP", StartWorldCup));
        menu.AddChild(Ui.Btn("EUROS", StartEuros));
        menu.AddChild(Ui.Btn("COPA AMERICA", StartCopaAmerica));
        menu.AddChild(Ui.Btn("CHAMPIONS LEAGUE", StartChampionsLeague));
        menu.AddChild(Ui.Btn("TRAINING", () => StartTraining()));
        menu.AddChild(Ui.Btn("SKILL GAMES", StartSkillGames));
        menu.AddChild(Ui.Btn("PRACTICE ARENA", StartPracticeArena));
        menu.AddChild(Ui.Btn("PENALTY SHOOTOUT", () => StartShootout()));
        menu.AddChild(Ui.Btn("PLAY WITH FRIENDS", ShowOnline));
        menu.AddChild(Ui.Btn("CHARACTER EDITOR", ShowEditor));
        menu.AddChild(Ui.Btn("EXTRAS", ShowExtras));
        menu.AddChild(Ui.Btn("MATCH SETTINGS", ShowSettings));
        menu.AddChild(Ui.Btn("CONTROLS", ShowControls));
        menu.AddChild(Ui.Btn("CONTROLLER SETUP", ShowPadSetup));
        menu.AddChild(Ui.Btn("QUIT", () => GetTree().Quit()));
        menu.SizeFlagsHorizontal = Control.SizeFlags.ExpandFill;
        var scroll = new ScrollContainer();
        scroll.AddChild(menu);
        var panel = Ui.PanelC(scroll, Ui.Panel);
        // 9.1: anchored below the subtitle (ends at y=174) and stretched to the
        // bottom, so it never overlaps the title at 720p.
        panel.AnchorLeft = panel.AnchorRight = 0; panel.AnchorTop = 0; panel.AnchorBottom = 1;
        panel.OffsetLeft = 60; panel.OffsetRight = 390; panel.OffsetTop = 188; panel.OffsetBottom = -24;
        root.AddChild(panel);
        // Seed GUI focus: arrow keys / Enter / the pad d-pad all act on the focused Control.
        Ui.FocusFirst(root);

        string custom = CustomHome == null ? "default" : "CUSTOM SQUAD";
        var info = Ui.Lbl(
            $"Godot 4.7 · C# · procedural rigged meshes\n" +
            $"18-bone skeleton · 4-weight skinning · glTF export\n" +
            $"{Options.TeamSize}v{Options.TeamSize} · {Clubs.All[Options.HomeClub].Short} vs {Clubs.All[Options.AwayClub].Short} · home squad: {custom}\n" +
            $"Platform: {OS.GetName()} / {OS.GetProcessorName()}\n" +
            $"v{ProjectSettings.GetSetting("application/config/version", "1.0")} · user data: {ProjectSettings.GlobalizePath("user://")}", 13, Ui.Sub);
        var infoPanel = Ui.PanelC(info, Ui.Panel);
        Place(infoPanel, 1f, 1f, -520, -160, 500, 144);
        root.AddChild(infoPanel);
    }

    public override void _Process(double delta)
    {
        if (_online != null && _onlineLayer != null && _menu)
        {
            // The socket pump is drained on the main thread; no Godot signals needed.
            _online.Client.Poll();
            if (_online.Client.Token.Length >= 32) _resumeToken = _online.Client.Token;
            RefreshOnlineUi();
            if (_online.Started) { StartOnlineMatch(); return; }
        }
        if (!_menu) return;
        _t += (float)delta;
        if (_menuCam != null)
        {
            _menuCam.Position = new Vector3(MathF.Sin(_t * .12f) * 1.5f, 2.4f + MathF.Sin(_t * .22f) * .3f, 7.4f);
            _menuCam.LookAtFromPosition(_menuCam.Position, new Vector3(0, 1.1f, 0), Vector3.Up);
        }
        if (_menuBall != null) _menuBall.RotationDegrees += new Vector3(0, (float)delta * 45f, (float)delta * 12f);
        if (_menuRig != null)
        {
            _menuRig.Rotation = new Vector3(0, MathF.Sin(_t * .35f) * .5f, 0);
            var d = new PlayerState { AnimPhase = _t * 0.5f, Vel = System.Numerics.Vector3.Zero };
            RigAnimator.Pose(_menuRig, d, (float)delta, _t, System.Numerics.Vector3.Zero);
        }
    }

    public void StartMatch()
    {
        _context = MatchContext.Friendly;
        Mode = GameMode.Kickoff;
        ShowPreMatch();
    }

    /// <summary>Phase 4: Pre-match screen with lineups and head-to-head.</summary>
    private void ShowPreMatch()
    {
        Clear();
        var presentation = new Presentation();
        string homeName = Clubs.All[Options.HomeClub].Name;
        string awayName = Clubs.All[Options.AwayClub].Name;
        var pre = presentation.GeneratePreMatch(homeName, awayName, Options.HomeFormation, Options.AwayFormation);

        (_weather, _wind) = Presentation.WeatherFor(pre.Weather);
        var root = new Control { Name = "PreMatch" };
        root.SetAnchorsAndOffsetsPreset(Control.LayoutPreset.FullRect);
        AddChild(root);
        // 9.2: a dark pitch-green backdrop instead of the blank grey clear colour.
        var bgRect = new ColorRect { Color = new Color(.03f, .09f, .06f), MouseFilter = Control.MouseFilterEnum.Ignore };
        bgRect.SetAnchorsAndOffsetsPreset(Control.LayoutPreset.FullRect);
        root.AddChild(bgRect);

        var box = Ui.VBox(10);
        box.AddChild(Ui.Lbl("MATCH PREVIEW", 32, Ui.Accent));
        box.AddChild(Ui.Lbl($"{pre.HomeTeam} ({pre.HomeFormation}) vs {pre.AwayTeam} ({pre.AwayFormation})", 20));
        box.AddChild(Ui.Lbl($"Strength: {pre.HomeStrength} vs {pre.AwayStrength}", 16, Ui.Sub));
        box.AddChild(Ui.Lbl($"Form: {Presentation.FormatForm(pre.HomeForm)} vs {Presentation.FormatForm(pre.AwayForm)}", 16, Ui.Sub));
        box.AddChild(Ui.Lbl(pre.HeadToHead, 14, Ui.Sub));
        box.AddChild(Ui.Lbl($"Weather: {pre.Weather} | Stadium: {pre.Stadium}", 14, Ui.Sub));
        box.AddChild(Ui.Lbl("", 10));
        box.AddChild(Ui.Btn("KICK OFF", StartMatchInternal, true));
        box.AddChild(Ui.Btn("BACK", ShowMenu));

        var panel = Ui.PanelC(box);
        // Grow both ways from the centre anchor; the default grew right/down only,
        // which left the preview off-centre (9.2).
        panel.CustomMinimumSize = new Vector2(600, 400);
        panel.GrowHorizontal = Control.GrowDirection.Both;
        panel.GrowVertical = Control.GrowDirection.Both;
        panel.SetAnchorsAndOffsetsPreset(Control.LayoutPreset.Center, Control.LayoutPresetMode.Minsize);
        root.AddChild(panel);
        PadMenuNavigator.Active = true;
        Ui.FocusFirst(box);
    }

    /// <summary>Phase 3.6: tournament mode (up to 8 teams, single elimination).</summary>
    public void StartTournament()
    {
        Mode = GameMode.Tournament;
        StartTournamentFlow(TournamentType.DomesticCup);
    }

    /// <summary>Phase 8: World Cup tournament (24 nations, groups then a seeded bracket).</summary>
    public void StartWorldCup()
    {
        Mode = GameMode.Tournament;
        StartTournamentFlow(TournamentType.WorldCup);
    }

    /// <summary>Phase 8: Euros tournament.</summary>
    public void StartEuros()
    {
        Mode = GameMode.Tournament;
        StartTournamentFlow(TournamentType.Euros);
    }

    /// <summary>Phase 8: Copa America.</summary>
    public void StartCopaAmerica()
    {
        Mode = GameMode.Tournament;
        StartTournamentFlow(TournamentType.CopaAmerica);
    }

    /// <summary>Phase 8: Champions League.</summary>
    public void StartChampionsLeague()
    {
        Mode = GameMode.Tournament;
        StartTournamentFlow(TournamentType.ChampionsLeague);
    }

    /// <summary>Phase 3.6: training mode (no fouls, no offside, infinite stamina).</summary>
    public void StartTraining()
    {
        _context = MatchContext.Friendly;
        Mode = GameMode.Training;
        // Fouls/offside are switched off per match in StartMatchInternal.  Setting
        // them on the shared Options here turned them off for every later match.
        StartMatchInternal();
    }

    /// <summary>2.4: the skill-game picker (it used to start a plain friendly).</summary>
    public void StartSkillGames() => ShowSkillGames();

    private SkillGame _skillGame = SkillGame.Shooting;

    public void StartSkillGame(SkillGame g)
    {
        _context = MatchContext.Friendly; Mode = GameMode.SkillGames; _skillGame = g; StartMatchInternal();
    }
    public void StartPracticeArena() {
        _context = MatchContext.Friendly; Mode = GameMode.PracticeArena; StartMatchInternal(); }

    /// <summary>Phase 3.6: penalty shootout (alternating penalties).</summary>
    public void StartShootout()
    {
        _context = MatchContext.Friendly;
        Mode = GameMode.Shootout;
        StartMatchInternal();
    }

    /// <summary>Phase 4: Post-match screen with ratings and MOTM.</summary>
    public void ShowPostMatch(MatchState state)
    {
        Clear();
        var presentation = new Presentation();
        string homeName = Clubs.All[Options.HomeClub].Name;
        string awayName = Clubs.All[Options.AwayClub].Name;
        var post = presentation.GeneratePostMatch(state, homeName, awayName);

        var root = new Control { Name = "PostMatch" };
        root.SetAnchorsAndOffsetsPreset(Control.LayoutPreset.FullRect);
        AddChild(root);

        var box = Ui.VBox(10);
        box.AddChild(Ui.Lbl("FULL TIME", 32, Ui.Accent));
        box.AddChild(Ui.Lbl(post.ResultSummary, 24));
        // Real full-time statistics. The state tracked all of this already; the
        // screen used to show three lines of prose.
        float possTotal = MathF.Max(1f, state.PossessionTime[0] + state.PossessionTime[1]);
        int possHome = (int)MathF.Round(state.PossessionTime[0] / possTotal * 100f);
        var stats = new[]
        {
            $"Possession      {possHome}%  -  {100 - possHome}%",
            $"Shots           {state.Shots[0]}  -  {state.Shots[1]}   (on target {state.ShotsOnTarget[0]}-{state.ShotsOnTarget[1]})",
            $"Passes          {state.Passes[0]}  -  {state.Passes[1]}",
            $"Fouls           {state.Fouls[0]}  -  {state.Fouls[1]}",
            $"Yellow / red    {state.YellowCards[0]}/{state.RedCards[0]}  -  {state.YellowCards[1]}/{state.RedCards[1]}",
            $"Corners         {state.Corners[0]}  -  {state.Corners[1]}",
            $"Expected goals  {state.Xg[0]:0.00}  -  {state.Xg[1]:0.00}",
        };
        box.AddChild(Ui.Lbl("", 8));
        foreach (var line in stats) box.AddChild(Ui.Lbl(line, 15, Ui.Sub));
        box.AddChild(Ui.Lbl("", 8));
        box.AddChild(Ui.Lbl($"Man of the Match: {post.ManOfTheMatch} ({post.MotMRating / 10.0:0.0})", 18, Ui.Accent));
        box.AddChild(Ui.Lbl("", 10));
        box.AddChild(Ui.Lbl("Highlights:", 16));
        foreach (var h in post.Highlights.Take(3))
        {
            box.AddChild(Ui.Lbl($"• {h}", 14, Ui.Sub));
        }
        box.AddChild(Ui.Lbl("", 10));
        box.AddChild(Ui.Btn("MATCH ANALYSIS", () => ShowMatchAnalysis(state), true));
        box.AddChild(Ui.Btn("BACK TO MENU", ShowMenu));
        box.AddChild(Ui.Btn("PLAY AGAIN", StartMatch));

        var panel = Ui.PanelC(box);
        panel.SetAnchorsAndOffsetsPreset(Control.LayoutPreset.Center);
        panel.CustomMinimumSize = new Vector2(600, 450);
        root.AddChild(panel);
        PadMenuNavigator.Active = true;
        Ui.FocusFirst(box);
    }

    private WeatherType _weather = WeatherType.Clear;
    private float _wind;

    private void StartMatchInternal()
    {
        Clear();
        PadMenuNavigator.Active = false;
        var view = new MatchView();
        bool isTraining = Mode == GameMode.Training || Mode == GameMode.PracticeArena || Mode == GameMode.SkillGames;
        var opts = new MatchOptions
        {
            TeamSize = Options.TeamSize, HalfMinutes = Options.HalfMinutes, TimeSpeed = Options.TimeSpeed, Pace = Options.Pace,
            Difficulty = Options.Difficulty,
            Offside = isTraining ? false : Options.Offside,
            Fouls = isTraining ? false : Options.Fouls,
            HomeClub = Options.HomeClub, AwayClub = Options.AwayClub, Seed = Options.Seed,
            HomeFormation = Options.HomeFormation, AwayFormation = Options.AwayFormation,
            HomeTactics = _tactics, Bench = Options.Bench,
            CustomHome = CustomHome?.Select(x => x.Clone()).ToList(),
            Preset = Options.Preset,
            Quality = Options.Quality,
            Lighting = isTraining ? "day" : Options.Lighting,
            // Practice Arena runs on the training ground (free practice); it used to
            // be a normal match with fouls switched off.
            Mode = Mode == GameMode.PracticeArena ? (int)GameMode.Training : (int)Mode,
            SkillGame = _skillGame,
            // Only the friendly preview picks weather; other modes play in the clear.
            Weather = Mode == GameMode.Kickoff ? _weather : WeatherType.Clear,
            WindSpeed = Mode == GameMode.Kickoff ? _wind : 0f,
        };
        view.Init(opts, CustomHome, ShowMenu);
        view.OnMatchEnd = HandleMatchEnd;
        AddChild(view);
    }

    // ---------------------------------------------------------------- online UI

    /// <summary>PLAY WITH FRIENDS: room-code lobby for the authoritative v2 hub.
    /// Everything network-facing lives in ArenaFC.Core.Net (Godot-free); this is
    /// only the widgets plus a once-per-frame Poll().</summary>
    public void ShowOnline()
    {
        ShowMenu();                       // 3D stadium backdrop + base menu
        _onlineReady = false;
        _onlineLayer = new CanvasLayer { Layer = 40, Name = "OnlineLayer" };
        AddChild(_onlineLayer);

        var dim = new ColorRect { Color = new Color(.015f, .035f, .04f, .90f), MouseFilter = Control.MouseFilterEnum.Ignore };
        dim.SetAnchorsAndOffsetsPreset(Control.LayoutPreset.FullRect);
        _onlineLayer.AddChild(dim);

        var root = new Control { MouseFilter = Control.MouseFilterEnum.Ignore };
        root.SetAnchorsAndOffsetsPreset(Control.LayoutPreset.FullRect);
        _onlineLayer.AddChild(root);

        var box = Ui.VBox(8);
        box.AddChild(Ui.Lbl("PLAY WITH FRIENDS", 30, Ui.Accent));
        box.AddChild(Ui.Lbl("Protocol v2  ·  server-authoritative  ·  reconnect + rollback", 13, Ui.Sub));
        box.AddChild(Ui.Lbl(
            "One friend starts the .NET server (run-server.sh / .bat), then everyone\n" +
            "enters ws://HOST-IP:7777 and shares the 6-letter room code.", 13, Ui.Sub));

        var urlEdit = Edit("ws://127.0.0.1:7777", "Server URL (ws:// or wss://)");
        var roomEdit = Edit("", "Room code (blank = create a new one)");
        var nameEdit = Edit("Player", "Your name");
        _urlEdit = urlEdit; _roomEdit = roomEdit; _nameEdit = nameEdit;
        box.AddChild(urlEdit); box.AddChild(roomEdit); box.AddChild(nameEdit);

        var row = new HBoxContainer();
        row.AddThemeConstantOverride("separation", 8);
        var createBtn = Ui.Btn("CREATE MATCH", () => ConnectOnline(true), true);
        var joinBtn = Ui.Btn("JOIN MATCH", () => ConnectOnline(false));
        _createBtn = createBtn; _joinBtn = joinBtn;
        row.AddChild(createBtn); row.AddChild(joinBtn);
        box.AddChild(row);

        var row2 = new HBoxContainer();
        row2.AddThemeConstantOverride("separation", 8);
        var readyBtn = Ui.Btn("READY", () =>
        {
            _onlineReady = !_onlineReady;
            _online?.Client.SendReady(_onlineReady);
        });
        var startBtn = Ui.Btn("START MATCH (HOST)", () => _online?.Client.SendStart());
        _readyBtn = readyBtn; _startBtn = startBtn;
        row2.AddChild(readyBtn); row2.AddChild(startBtn);
        box.AddChild(row2);

        var statusLbl = Ui.Lbl("Offline", 14, Ui.Text);
        _onlineStatus = statusLbl;
        box.AddChild(Ui.PanelC(statusLbl, Ui.Panel));
        box.AddChild(Ui.Btn("BACK", ShowMenu));

        var panel = Ui.PanelC(box, Ui.Bg);
        Place(panel, .5f, .5f, -300, -280, 600, 560);
        root.AddChild(panel);
        Ui.FocusFirst(root);
        RefreshOnlineUi();
    }

    private static LineEdit Edit(string text, string placeholder) => new()
    {
        Text = text,
        PlaceholderText = placeholder,
        CustomMinimumSize = new Vector2(560, 38),
        FocusMode = Control.FocusModeEnum.All,
    };

    private void ConnectOnline(bool create)
    {
        if (_urlEdit == null || _roomEdit == null || _nameEdit == null) return;
        _online?.Close();
        _online = new OnlineMatch(new MatchOptions
        {
            TeamSize = Options.TeamSize, Seed = Options.Seed, TimeSpeed = Options.TimeSpeed, Pace = Options.Pace,
            HalfMinutes = Options.HalfMinutes, Difficulty = Options.Difficulty,
            HomeClub = Options.HomeClub, AwayClub = Options.AwayClub,
            HomeFormation = Options.HomeFormation, AwayFormation = Options.AwayFormation,
        });
        string? token = _resumeToken.Length >= 32 ? _resumeToken : null;
        _online.Connect(_urlEdit.Text, _roomEdit.Text, _nameEdit.Text, token, create);
        _onlineReady = false;
        RefreshOnlineUi();
    }

    private void RefreshOnlineUi()
    {
        var c = _online?.Client;
        if (_onlineStatus != null)
        {
            string s = c?.Status ?? "Offline";
            if (c != null && c.Names.Length > 0) s += "\nPlayers: " + string.Join(", ", c.Names);
            if (c != null && c.Room.Length > 0) s += $"\nRoom {c.Room}  ·  slot {c.Slot}  ·  host {c.HostSlot}";
            if (c != null && c.LastError.Length > 0) s += "\nError: " + c.LastError;
            if (_online != null && _online.Corrections > 0)
                s += $"\nRollback: {_online.Corrections} corrections · replay {_online.LastReplayed}t · err {_online.LastError:F2}m";
            _onlineStatus.Text = s;
        }
        bool joined = c != null && c.Slot >= 0;
        if (_createBtn != null) _createBtn.Disabled = joined;
        if (_joinBtn != null) _joinBtn.Disabled = joined;
        if (_readyBtn != null) _readyBtn.Disabled = !joined;
        if (_startBtn != null) _startBtn.Disabled = !joined || (c != null && (!c.IsHost || c.Started));
    }

    /// <summary>`begin`/`resume` arrived: swap the lobby for the normal MatchView,
    /// but hand it the online driver so no local simulation runs.</summary>
    private void StartOnlineMatch()
    {
        var online = _online;
        if (online == null || !online.Started) return;
        _onlineLayer = null;
        _onlineStatus = null;
        _createBtn = _joinBtn = _readyBtn = _startBtn = null;
        _urlEdit = _roomEdit = _nameEdit = null;
        Clear();                          // removes the lobby + 3D menu backdrop
        PadMenuNavigator.Active = false;
        var view = new MatchView();
        var o = online.Options;
        view.Init(new MatchOptions
        {
            TeamSize = o.TeamSize, HalfMinutes = o.HalfMinutes, TimeSpeed = o.TimeSpeed, Pace = o.Pace,
            Difficulty = o.Difficulty, Offside = true, Fouls = true,
            HomeClub = o.HomeClub, AwayClub = o.AwayClub, Seed = o.Seed,
            HomeFormation = o.HomeFormation, AwayFormation = o.AwayFormation,
            AwayHuman = o.AwayHuman, CameraMode = o.CameraMode, CameraZoom = o.CameraZoom,
        }, null, ShowMenu);
        view.Online = online;
        AddChild(view);
    }

    public void ShowEditor()
    {
        Clear();
        PadMenuNavigator.Active = true;
        var ed = new CharacterEditor();
        var roster = CustomHome?.Select(x => x.Clone()).ToList() ?? Clubs.CreateRoster(Options.HomeClub, Options.TeamSize);
        ed.Init(roster);
        ed.OnExit = ShowMenu;
        ed.OnPlay = list => { CustomHome = list; StartMatch(); };
        ed.OnApplyRoster = list => { CustomHome = list; };
        AddChild(ed);
    }

    private void Overlay(string title, Control body, Action onBack)
    {
        var layer = new CanvasLayer { Layer = 40 };
        AddChild(layer);
        var dim = new ColorRect { Color = new Color(0, 0, 0, .45f) };
        dim.SetAnchorsAndOffsetsPreset(Control.LayoutPreset.FullRect);
        layer.AddChild(dim);
        var v = Ui.VBox(10);
        v.AddChild(Ui.Lbl(title, 28, Ui.Accent));
        // Scroll long setting/control lists so the Back button stays reachable
        // on small screens instead of being pushed off the bottom of the panel.
        var scroll = new ScrollContainer
        {
            CustomMinimumSize = new Vector2(560, 300),
            SizeFlagsHorizontal = Control.SizeFlags.ExpandFill,
            SizeFlagsVertical = Control.SizeFlags.ExpandFill,
        };
        body.SizeFlagsHorizontal = Control.SizeFlags.ExpandFill;
        scroll.AddChild(body);
        v.AddChild(scroll);
        v.AddChild(Ui.Btn("Back", () =>
        {
            layer.QueueFree();
            onBack?.Invoke();
            PadMenuNavigator.Active = _menu;
            Callable.From(() => Ui.FocusFirst(this)).CallDeferred();
        }, true));
        var panel = Ui.PanelC(v, Ui.Panel);
        Place(panel, .5f, .5f, -300, -260, 600, 520);
        layer.AddChild(panel);
        PadMenuNavigator.Active = true;
        Ui.FocusFirst(panel);
    }

    public void ShowSettings()
    {
        var v = Ui.VBox(10);
        v.AddChild(Ui.Lbl("GRAPHICS", 15, Ui.Sub));
        var gfxInfo = Ui.Lbl(RenderProfile.Describe(), 13, Ui.Sub);
        v.AddChild(Ui.Combo(new[] { "Auto (tuned for this device)", "Ultra", "High", "Performance (older / integrated GPUs)" },
            Math.Max(0, Array.IndexOf(RenderProfile.Choices, RenderProfile.Choice)), i =>
            {
                // Ultra / High run on Forward+, Performance on the GL renderer: switching between them restarts
                if (RenderProfile.SetChoice(RenderProfile.Choices[i])) RenderProfile.RestartForChoice();
                else gfxInfo.Text = "Applies from the next match · " + RenderProfile.Describe();
            }));
        v.AddChild(gfxInfo);
        v.AddChild(Ui.Lbl("KICK-OFF", 15, Ui.Sub));
        v.AddChild(Ui.Combo(new[] { "Afternoon", "Evening (sunset)", "Night (floodlit)" },
            Math.Max(0, Array.IndexOf(new[] { "day", "dusk", "night" }, Options.Lighting)),
            i => Options.Lighting = new[] { "day", "dusk", "night" }[i]));
        v.AddChild(Ui.Lbl("TEAM SIZE", 15, Ui.Sub));
        v.AddChild(Ui.Combo(new[] { "5-a-side", "7-a-side", "11v11" }, Options.TeamSize == 5 ? 0 : Options.TeamSize == 7 ? 1 : 2,
            i => Options.TeamSize = i == 0 ? 5 : i == 1 ? 7 : 11));
        v.AddChild(Ui.Lbl("MATCH LENGTH (REAL TIME)", 15, Ui.Sub));
        // #348: FC 25 plays 6-minute halves (7.5 match seconds a real second) - the default.
        v.AddChild(Ui.Combo(new[] { "Short · 6 min", "Standard · 12 min (FC 25)", "Long · 20 min" },
            Options.TimeSpeed >= 12f ? 0 : Options.TimeSpeed >= 6f ? 1 : 2,
            i => Options.TimeSpeed = i == 0 ? 15f : i == 1 ? 7.5f : 4.5f));
        v.AddChild(Ui.Lbl("GAME PACE", 15, Ui.Sub));
        // Pace profiles side by side: FC 25's quicker movement, or real football's.
        v.AddChild(Ui.Combo(new[] { "FC 25", "Real football" }, (int)Options.Pace,
            i => Options.Pace = (PaceProfile)i));
        v.AddChild(Ui.Lbl("AI DIFFICULTY", 15, Ui.Sub));
        v.AddChild(Ui.Combo(new[] { "Amateur", "Professional", "World class", "Legendary" }, Options.Difficulty, i => Options.Difficulty = i));
        v.AddChild(Ui.Lbl("HOME / AWAY CLUB", 15, Ui.Sub));
        v.AddChild(Ui.Combo(Clubs.All.Select(c => c.Name).ToArray(), Options.HomeClub, i => Options.HomeClub = i));
        v.AddChild(Ui.Combo(Clubs.All.Select(c => c.Name).ToArray(), Options.AwayClub, i => Options.AwayClub = i));
        v.AddChild(Ui.Lbl("HOME FORMATION", 15, Ui.Sub));
        v.AddChild(Ui.Combo(Clubs.Formations, 0, i => Options.HomeFormation = Clubs.Formations[i]));
        v.AddChild(Ui.Check("Offside rule", Options.Offside, on => Options.Offside = on));
        v.AddChild(Ui.Check("Fouls & free kicks", Options.Fouls, on => Options.Fouls = on));
        v.AddChild(Ui.Lbl("BENCH", 15, Ui.Sub));
        v.AddChild(Ui.Combo(new[] { "No bench", "5 substitutes", "7 substitutes", "9 substitutes" },
            Options.Bench <= 0 ? 0 : Options.Bench <= 5 ? 1 : Options.Bench <= 7 ? 2 : 3,
            i => Options.Bench = i == 0 ? 0 : i == 1 ? 5 : i == 2 ? 7 : 9));
        v.AddChild(Ui.Lbl("PLAYSTYLE (FLUID FORMATION)", 15, Ui.Sub));
        v.AddChild(Ui.Combo(new[] { "Balanced", "Overload", "Counter", "Possession", "Direct", "Gegenpress" },
            (int)_shape.Playstyle, i => { _shape.Playstyle = (TeamPlaystyle)i; _tactics.Shape = _shape; }));
        v.AddChild(Ui.Lbl("TACTICS", 15, Ui.Sub));
        v.AddChild(Ui.Combo(new[] { "Very defensive", "Defensive", "Balanced", "Attacking", "Very attacking" },
            (int)_tactics.Mentality, i => _tactics.Mentality = (Mentality)i));
        v.AddChild(Ui.SliderRow("Width", .2f, .8f, .05f, _tactics.Width, d => _tactics.Width = (float)d, out _, out _, "0.00"));
        v.AddChild(Ui.SliderRow("Pressing", 0f, 1f, .05f, _tactics.PressingIntensity, d => _tactics.PressingIntensity = (float)d, out _, out _, "0.00"));
        v.AddChild(Ui.SliderRow("Tempo", 0f, 1f, .05f, _tactics.Tempo, d => _tactics.Tempo = (float)d, out _, out _, "0.00"));
        v.AddChild(Ui.Btn("Reset custom squad", () => { CustomHome = null; }));
        Overlay("MATCH SETTINGS", v, SaveGameNow);
    }

    private void ShowControls()
    {
        var v = Ui.VBox(8);
        foreach (var line in new[]
        {
            "KEYBOARD", "WASD / Arrows — move", "SHIFT — sprint (clearly faster)",
            "E — short pass", "Q — through ball", "R — long ball / cross",
            "SPACE (hold then release) — charged shot",
            "F — standing tackle / press", "SPACE (without the ball) or SHIFT+F — slide tackle",
            "X (hold) — close-control dribble + shield: use strength between challenger and ball",
            "TAB / middle mouse — switch player (auto-select also keeps you near the ball)",
            "C — cycle camera (Broadcast · Ball follow · Shoulder · Sideline · Tactical)",
            "ESC — pause", "",
            "GAMEPAD (mapped / XInput)", "Left stick / D-pad — move",
            "A — short pass · X — shoot (hold) · Y — through ball",
            "B — standing tackle · X (without the ball) or RB+B — slide tackle",
            "RB / RT — sprint · LB — switch player",
            "Back / Select — long ball / cross · LT or L3 — close-control dribble + shield",
            "Start — pause · R3 — camera", "",
            "GAMEPAD (raw EasySMX D-input / PC mode)", "A=b2 B=b1 X=b3 Y=b0 LB=b4 RB=b5",
            "Back=b8 long ball · Start=b9 pause · L3=b10 dribble · R3=b11 camera", "",
            "GAMEPAD MENUS", "D-pad / left stick — move the highlighted item",
            "ANY face button (A/B/X/Y), START or SELECT — activate the highlighted item",
            "On overlays Back / Select goes back; on the main menu it also activates", "",
            "USB / EASYSMX PADS", "XInput mode uses the standard layout. D-input / PC mode uses the raw",
            "EasySMX order (Y B A X, LB, RB, LT, RT) automatically. CONTROLLER SETUP lists",
            "every connected pad and lets you remap any button per pad.",
            "Quick button taps are event-latched, so a press shorter than one frame is not lost.", "",
            "CAMERA / POSSESSION (06.11.2026 second pass)", "Broadcast camera holds a dead-zone focus; it no longer drifts with every touch.",
            "YOU / BALL / OPP nameplates, larger rings and a contextual action bar show who has the ball.",
            "A carrier moving the stick gently enters CLOSE CONTROL automatically; LT/L3 forces it.",
            "B / RB+B now lunge into the challenge so dispossession is visible.", "",
            "TOUCH (Android / iOS / browser)", "Virtual stick on the left, eight action buttons on the right.",
            "Hold SHOOT to charge; release to strike.", "",
            "All three input paths produce the same commands — the match simulation is platform independent."
        }) v.AddChild(Ui.Lbl(line, line is "KEYBOARD" or "GAMEPAD" or "USB / EASYSMX PADS" or "TOUCH (Android / iOS / browser)" ? 19 : 14,
                               line is "KEYBOARD" or "GAMEPAD" or "USB / EASYSMX PADS" or "TOUCH (Android / iOS / browser)" ? Ui.Accent : Ui.Sub));
        Overlay("CONTROLS", v, () => { });
    }

    // ---- Controller setup / USB & EasySMX remapping --------------------------------------------

    private int _remapDevice = -1;
    private int _remapStep = -1;
    private Label? _remapLabel;

    private void ShowPadSetup()
    {
        var v = Ui.VBox(8);
        var info = Ui.Lbl(InputHub.DescribePads(), 14, Ui.Sub);
        v.AddChild(info);
        v.AddChild(Ui.Btn("REMAP PAD 1 (press each button when asked)", () => BeginRemap(0, info)));
        v.AddChild(Ui.Btn("REMAP PAD 2", () => BeginRemap(1, info)));
        v.AddChild(Ui.Btn("RESET PADS TO DEFAULT", () => { InputHub.ResetBindings(); info.Text = InputHub.DescribePads(); }));
        // Live button test: press each button and check the game reads the right action.
        v.AddChild(Ui.Lbl("BUTTON TEST - press any button:", 15, Ui.Accent));
        var live = Ui.Lbl(InputHub.DescribeLive(), 14, Ui.Text);
        v.AddChild(live);
        var tick = new Godot.Timer { WaitTime = .05, Autostart = true };
        tick.Timeout += () => { if (GodotObject.IsInstanceValid(live)) live.Text = InputHub.DescribeLive(); };
        live.AddChild(tick);
        v.AddChild(Ui.Lbl("Plug in a USB / EasySMX pad and press a button once so the OS exposes it. " +
                          "Unmapped pads are read with the EasySMX D-input layout; remapping is saved per pad name.", 13, Ui.Sub));
        Overlay("CONTROLLER SETUP", v, () => { _remapDevice = -1; _remapStep = -1; _remapLabel = null; });
    }

    private void BeginRemap(int slot, Label info)
    {
        int[] pads = InputHub.ConnectedDevices();
        if (slot >= pads.Length)
        {
            info.Text = $"Pad {slot + 1} is not connected.\n\n" + InputHub.DescribePads();
            return;
        }
        _remapDevice = pads[slot];
        _remapStep = 0;
        _remapLabel = info;
        UpdateRemapLabel(RemapAsk(slot + 1));
    }

    private string RemapAsk(int pad)
        => $"Pad {pad} - step {_remapStep + 1}/{PadLayout.RemapOrder.Length}: press the button for\n" +
           $"{PadLayout.RemapPrompt(PadLayout.RemapOrder[_remapStep])}\n(Space on the keyboard keeps the default for this one)";

    private void UpdateRemapLabel(string prompt)
    {
        if (_remapLabel == null) return;
        _remapLabel.Text = prompt + "\n\n" + InputHub.DescribePads();
    }

    public override void _Input(InputEvent @event)
    {
        if (_remapStep < 0) return;
        // 5.7: every action is remappable (it was the first six only).  Space keeps
        // the default for a step - LT/RT are axes on many pads and can't be "pressed".
        bool skip = @event is InputEventKey k && k.Pressed && !k.Echo && k.PhysicalKeycode == Key.Space;
        if (!skip)
        {
            if (@event is not InputEventJoypadButton jb || !jb.Pressed || jb.Device != _remapDevice) return;
            InputHub.SetBinding(Input.GetJoyName(_remapDevice), PadLayout.RemapOrder[_remapStep], (int)jb.ButtonIndex);
        }
        else
        {
            // Keep the default: core actions need a value, so store it explicitly.
            string a = PadLayout.RemapOrder[_remapStep];
            bool known = Input.IsJoyKnown(_remapDevice);
            var def = PadLayout.Bindings("", known, null!);
            if (def.ContainsKey(a)) InputHub.SetBinding(Input.GetJoyName(_remapDevice), a, def[a]);
        }
        _remapStep++;
        if (_remapStep >= PadLayout.RemapOrder.Length)
        {
            _remapStep = -1;
            _remapDevice = -1;
            InputHub.SaveBindings();
            UpdateRemapLabel("Saved. Bindings are remembered for this pad.");
        }
        else
        {
            UpdateRemapLabel(RemapAsk(System.Array.IndexOf(InputHub.ConnectedDevices(), _remapDevice) + 1));
        }
        GetViewport().SetInputAsHandled();
    }
}
