// Arena FC - procedural stadium, goals, nets, crowd, lighting, ball, broadcast
// camera and the skeletal animation driver. No external art assets required.
using System;
using ArenaFC.Core;
using Godot;

namespace ArenaFC.GodotGame;

public partial class Stadium : Node3D
{
    public const float LineY = 0.012f;

    // P1: Grass deformation — pitch wear from player positions.
    private GrassDeformation _grassDeformation;
    private CpuParticles3D? _rain;
    // Phase 10: Visual polish
    private CpuParticles3D? _snow;
    private CpuParticles3D? _confetti;
    private MeshInstance3D? _jumbotron;
    private Label3D? _jumbotronLabel;
    private float _dayNightTime = 0.5f; // 0=midnight, 0.5=noon, 1=midnight
    private bool _isNight;

    /// <summary>Update weather visuals (rain, snow, fog). Call per frame.</summary>
    public void UpdateWeather()
    {
        _turfMat?.SetShaderParameter("wetness", ArenaFC.Core.Weather.Raining ? .8f : 0f);
        if (_rain != null)
            _rain.Emitting = ArenaFC.Core.Weather.Raining;
        if (_snow != null)
            _snow.Emitting = ArenaFC.Core.Weather.Snowing;
        // Fog density based on weather
        var env = GetWorld3D()?.Environment;
        if (env != null)
        {
            env.FogDensity = ArenaFC.Core.Weather.Foggy ? 0.02f : 0.005f;
        }
    }

    /// <summary>Phase 10: Update day/night cycle.</summary>
    public void UpdateDayNight(float dt)
    {
        _dayNightTime += dt * 0.01f; // full cycle in 100 seconds
        if (_dayNightTime > 1f) _dayNightTime -= 1f;
        _isNight = _dayNightTime < 0.25f || _dayNightTime > 0.75f;
        var env = GetWorld3D()?.Environment;
        if (env != null)
        {
            // Sun energy: 0 at night, 1.2 at noon
            float sunEnergy = _isNight ? 0.1f : 1.2f * (1f - MathF.Abs(_dayNightTime - 0.5f) * 2f);
            env.AmbientLightEnergy = sunEnergy * 0.5f;
        }
    }

    /// <summary>Phase 10: Trigger confetti celebration.</summary>
    public void CelebrateConfetti()
    {
        if (_confetti != null)
        {
            _confetti.Emitting = true;
            _confetti.Restart();
        }
    }

    /// <summary>Phase 10: Update jumbotron with score.</summary>
    public void UpdateJumbotron(string home, int homeScore, int awayScore, string away)
    {
        if (_jumbotronLabel != null)
        {
            _jumbotronLabel.Text = $"{home} {homeScore} - {awayScore} {away}";
        }
    }

    /// <summary>Update grass wear from player positions (call per frame).</summary>
    public void UpdateGrassWear(System.Numerics.Vector3[] playerPositions)
    {
        if (_grassDeformation == null) return;
        foreach (var pos in playerPositions)
        {
            _grassDeformation.ApplyWear(new Vector3(pos.X, 0, pos.Z), 0.005f);
        }
        _grassDeformation.UpdateTexture();
    }

    /// <summary>Phase 3.7: auto-detect quality from device capabilities.</summary>
    public static QualityPreset DetectQuality()
    {
        string os = OS.GetName();
        if (os == "Android" || os == "iOS")
            return QualityPreset.Medium;
        return QualityPreset.High;
    }

    public void Build(bool fullCrowd = true, QualityPreset quality = QualityPreset.Auto, int stadiumIndex = 0)
    {
        Name = "Stadium";
        // Phase 3.7: resolve quality preset (auto-detect from device).
        var q = quality == QualityPreset.Auto ? DetectQuality() : quality;
        bool highFx = q >= QualityPreset.High;
        bool medFx = q >= QualityPreset.Medium;
        // Gap 1: Stadium variety
        var stadiumInfo = Clubs.Stadiums[stadiumIndex % Clubs.Stadiums.Length];
        bool hasRoof = stadiumInfo.Roof;
        bool hasFloodlights = stadiumInfo.Floodlights;
        bool hasLED = stadiumInfo.LEDBoards;

        // --- Environment / sky / sun ---
        var skyMat = new ProceduralSkyMaterial
        {
            SkyTopColor = new Color(.045f, .12f, .27f),
            SkyHorizonColor = new Color(.30f, .42f, .56f),
            GroundBottomColor = new Color(.055f, .10f, .07f),
            GroundHorizonColor = new Color(.16f, .24f, .18f),
            SunAngleMax = 12f,
            SunCurve = .12f,
        };
        // Phase 3.1: post FX (desktop High) — ACES tonemap, bloom, vignette.
        var env = new Godot.Environment
        {
            BackgroundMode = Godot.Environment.BGMode.Sky,
            Sky = new Sky { SkyMaterial = skyMat },
            AmbientLightSource = Godot.Environment.AmbientSource.Sky,
            AmbientLightColor = new Color(.55f, .62f, .72f),
            AmbientLightEnergy = .55f,
            TonemapMode = Godot.Environment.ToneMapper.Aces,
            TonemapExposure = 1.12f,
            TonemapWhite = 1.0f,
            GlowEnabled = highFx,
            // Subtle ambient occlusion restores foot-to-pitch contact on the
            // high-quality desktop path without taxing mobile presets.
            SsaoEnabled = highFx,
            SsaoRadius = 1.1f,
            SsaoIntensity = 1.1f,
            GlowIntensity = .22f,
            GlowBloom = .08f,
            FogEnabled = medFx,
            FogLightColor = new Color(.36f, .45f, .55f),
            FogDensity = .0012f,
            // Vignette via adjustment layer (desktop High only).
            AdjustmentEnabled = highFx,
            AdjustmentBrightness = 1.02f,
            AdjustmentContrast = 1.05f,
            AdjustmentSaturation = 1.0f,
        };
        ApplyLighting(env, skyMat);
        var world = new WorldEnvironment { Name = "WorldEnvironment", Environment = env };
        AddChild(world);

        var sun = new DirectionalLight3D
        {
            Name = "Sun",
            LightColor = new Color(1f, .96f, .88f),
            LightEnergy = 1.45f,
            RotationDegrees = new Vector3(-52f, -38f, 0),
            ShadowEnabled = true,
            ShadowBias = .045f,
            ShadowNormalBias = 1f,
            DirectionalShadowMaxDistance = 160f,
        };
        RenderProfile.ApplyEnvironment(env, Lighting, sun);
        if (Lighting == "dusk") { sun.LightColor = new Color(1f, .72f, .48f); sun.LightEnergy = 1.05f; sun.RotationDegrees = new Vector3(-13f, -62f, 0); }
        // night: the "sun" becomes the floodlights' combined key - high, white, casting the players' shadows
        else if (Lighting == "night") { sun.LightColor = new Color(1f, .97f, .92f); sun.LightEnergy = .95f; sun.RotationDegrees = new Vector3(-64f, -38f, 0); }
        AddChild(sun);

        // --- Pitch + outer apron ---
        var apron = Mesh(new BoxMesh { Size = new Vector3(Mx.PitchLength + 34f, .3f, Mx.PitchWidth + 30f) },
            Mat(new Color(.055f, .16f, .085f)), new Vector3(0, -.18f, 0), "Apron");
        AddChild(apron);

        var pitch = BuildTurf(stadiumIndex) ?? new MeshInstance3D
        {
            Name = "Pitch",
            Mesh = new PlaneMesh { Size = new Vector2(Mx.PitchLength, Mx.PitchWidth) },
            MaterialOverride = new ShaderMaterial { Shader = GD.Load<Shader>("res://Shaders/pitch.gdshader") },
            Position = new Vector3(0, LineY, 0),
        };
        AddChild(pitch);

        // --- Goals: Sprite Forge goals with real nets and corner flags (v11.38), else posts and flat nets ---
        bool sfGoals = BuildSpriteForgeGoals();
        foreach (int sign in sfGoals ? Array.Empty<int>() : new[] { -1, 1 })
        {
            var goal = new Node3D { Name = sign < 0 ? "GoalLeft" : "GoalRight" };
            AddChild(goal);
            var white = Mat(new Color(.95f, .97f, 1f), .35f, .15f);
            foreach (float z in new[] { -Mx.GoalHalfWidth, Mx.GoalHalfWidth })
                goal.AddChild(Mesh(new CylinderMesh { TopRadius = .06f, BottomRadius = .06f, Height = Mx.GoalHeight, RadialSegments = 10 },
                    white, new Vector3(sign * Mx.HalfLength, Mx.GoalHeight * .5f, z), "Post"));
            var bar = Mesh(new CylinderMesh { TopRadius = .06f, BottomRadius = .06f, Height = Mx.GoalHalfWidth * 2f, RadialSegments = 10 },
                white, new Vector3(sign * Mx.HalfLength, Mx.GoalHeight, 0), "Crossbar");
            bar.RotationDegrees = new Vector3(90, 0, 0);
            goal.AddChild(bar);

            var netMat = new ShaderMaterial { Shader = GD.Load<Shader>("res://Shaders/net.gdshader") };
            float backX = sign * (Mx.HalfLength + 2.0f);
            var back = Mesh(new QuadMesh { Size = new Vector2(Mx.GoalHalfWidth * 2f, Mx.GoalHeight) },
                netMat, new Vector3(backX, Mx.GoalHeight * .5f, 0), "NetBack");
            back.RotationDegrees = new Vector3(0, 90, 0);
            goal.AddChild(back);
            foreach (float z in new[] { -Mx.GoalHalfWidth, Mx.GoalHalfWidth })
            {
                var side = Mesh(new QuadMesh { Size = new Vector2(2f, Mx.GoalHeight) }, netMat,
                    new Vector3(sign * (Mx.HalfLength + 1f), Mx.GoalHeight * .5f, z), "NetSide");
                goal.AddChild(side);
            }
            var top = Mesh(new QuadMesh { Size = new Vector2(Mx.GoalHalfWidth * 2f, 2f) }, netMat,
                new Vector3(sign * (Mx.HalfLength + 1f), Mx.GoalHeight, 0), "NetTop");
            top.RotationDegrees = new Vector3(90, 0, 0);
            goal.AddChild(top);
        }

        // --- Ground, crowd and boards: Sprite Forge sforge.stadium (v11.32) when built, else the old stands ---
        bool sfGround = BuildSpriteForgeGround(stadiumInfo, q, fullCrowd);
        var concrete = Mat(new Color(.15f, .17f, .20f));
        if (!sfGround)
        {
            // --- Stands + crowd ---
            var seats = new Material[]
            {
                Mat(new Color(.09f, .12f, .17f)),
                Mat(new Color(.10f, .14f, .16f)),
                Mat(new Color(.13f, .11f, .16f)),
            };
            int rows = 9;
            for (int side = 0; side < 4; side++)
            {
                bool alongX = side < 2;
                float s = side % 2 == 0 ? -1f : 1f;
                for (int r = 0; r < rows; r++)
                {
                    float dist = (alongX ? Mx.HalfWidth + 8f : Mx.HalfLength + 8f) + r * 2.1f;
                    float height = .8f + r * 1.25f;
                    Vector3 pos = alongX ? new Vector3(0, height * .5f - .35f, s * dist)
                                         : new Vector3(s * dist, height * .5f - .35f, 0);
                    Vector3 size = alongX ? new Vector3(Mx.PitchLength + 42f + r * 3f, height, 2.1f)
                                          : new Vector3(2.1f, height, Mx.PitchWidth + 42f + r * 3f);
                    Material rowMaterial = r % 2 == 0 ? concrete : seats[(r + side) % seats.Length];
                    AddChild(Mesh(new BoxMesh { Size = size }, rowMaterial, pos, $"Stand{side}_{r}"));
                }
            }
            if (fullCrowd) AddChild(BuildCrowd(2400));

            // --- Roof ring (P4) — thin boxes above the top row of stands ---
            var roofMat = Mat(new Color(.22f, .24f, .28f), .6f);
            float roofY = .8f + 9 * 1.25f + 2f; // Above top stand row
            float roofDistX = Mx.HalfWidth + 8f + 8 * 2.1f + 2f;
            float roofDistZ = Mx.HalfLength + 8f + 8 * 2.1f + 2f;
            // North/South roof (along X)
            AddChild(Mesh(new BoxMesh { Size = new Vector3(Mx.PitchLength + 50f, .4f, 6f) }, roofMat,
                new Vector3(0, roofY, -roofDistX), "RoofNorth"));
            AddChild(Mesh(new BoxMesh { Size = new Vector3(Mx.PitchLength + 50f, .4f, 6f) }, roofMat,
                new Vector3(0, roofY, roofDistX), "RoofSouth"));
            // East/West roof (along Z)
            AddChild(Mesh(new BoxMesh { Size = new Vector3(6f, .4f, Mx.PitchWidth + 50f) }, roofMat,
                new Vector3(-roofDistZ, roofY, 0), "RoofWest"));
            AddChild(Mesh(new BoxMesh { Size = new Vector3(6f, .4f, Mx.PitchWidth + 50f) }, roofMat,
                new Vector3(roofDistZ, roofY, 0), "RoofEast"));

            // --- LED boards (P4) — animated scrolling panels around pitch ---
            var ledShader = GD.Load<Shader>("res://Shaders/led_board.gdshader");
            for (int i = 0; i < 12; i++)
            {
                bool alongX = i < 6;
                float t = (i % 6) / 5f;
                var ledMat = new ShaderMaterial { Shader = ledShader };
                // Alternate colors for variety
                ledMat.SetShaderParameter("color_a", i % 2 == 0
                    ? new Color(.1f, .6f, 1f) : new Color(1f, .3f, .1f));
                var led = new MeshInstance3D
                {
                    Name = $"LED_{i}",
                    Mesh = new PlaneMesh { Size = alongX
                        ? new Vector2(12f, 1f) : new Vector2(1f, 12f) },
                    MaterialOverride = ledMat,
                };
                if (alongX)
                {
                    led.Position = new Vector3(Mx.Lerp(-Mx.HalfLength + 6f, Mx.HalfLength - 6f, t), .5f, -Mx.HalfWidth - .8f);
                }
                else
                {
                    led.Position = new Vector3(-Mx.HalfLength - .8f, .5f, Mx.Lerp(-Mx.HalfWidth + 6f, Mx.HalfWidth - 6f, t));
                    led.RotationDegrees = new Vector3(0, 90, 0);
                }
                AddChild(led);
            }

            // --- Advertising boards ---
            string[] boards = { "ARENA FC", "FAIR PLAY", "GODOT 4.7", "ANY DEVICE", "EST. 2026", "MATCH DAY", "GLB EXPORT", "OPEN RIGS" };
            for (int i = 0; i < 8; i++)
            {
                bool alongX = true;
                float t = i / 7f;
                var label = new Label3D
                {
                    Text = boards[i % boards.Length],
                    FontSize = 56,
                    PixelSize = .016f,
                    Modulate = new Color(.95f, .95f, .95f),
                    OutlineSize = 0,
                    DoubleSided = true,
                };
                if (alongX) { label.Position = new Vector3(Mx.Lerp(-Mx.HalfLength, Mx.HalfLength, t), .9f, -Mx.HalfWidth - 1.1f); }
                else
                {
                    label.Position = new Vector3(Mx.HalfLength + 1.1f, .9f, Mx.Lerp(-Mx.HalfWidth, Mx.HalfWidth, t));
                    label.RotationDegrees = new Vector3(0, -90, 0);
                }
                AddChild(label);
            }
        }

        // --- Rain particles (P5) — visible when Weather.Raining ---
        _rain = new CpuParticles3D
        {
            Name = "Rain",
            Amount = quality == QualityPreset.Low ? 1500 : 5000,
            Lifetime = 1.2f,
            Preprocess = 1.2f,
            EmissionShape = CpuParticles3D.EmissionShapeEnum.Box,
            EmissionBoxExtents = new Vector3(Mx.HalfLength, 0.1f, Mx.HalfWidth),
            Direction = new Vector3(0, -1, 0),
            Spread = 5f,
            InitialVelocityMin = 18f,
            InitialVelocityMax = 22f,
            Gravity = new Vector3(0, -9.8f, 0),
            // A CpuParticles3D with no Mesh draws nothing: rain was "on" but invisible.
            Mesh = new BoxMesh { Size = new Vector3(.025f, .55f, .025f), Material = ParticleMat(new Color(.75f, .82f, .92f, .55f)) },
            ScaleAmountMin = 0.8f,
            ScaleAmountMax = 1.2f,
            Color = new Color(.7f, .8f, .9f, .6f),
            Emitting = false, // Toggled by UpdateWeather()
        };
        _rain.Position = new Vector3(0, 25f, 0);
        AddChild(_rain);

        // Phase 10: Snow particles
        _snow = new CpuParticles3D
        {
            Name = "Snow",
            Amount = 1000,
            Lifetime = 3f,
            Preprocess = 3f,
            EmissionShape = CpuParticles3D.EmissionShapeEnum.Box,
            EmissionBoxExtents = new Vector3(Mx.HalfLength, 0.1f, Mx.HalfWidth),
            Direction = new Vector3(0, -1, 0),
            Spread = 10f,
            InitialVelocityMin = 2f,
            InitialVelocityMax = 4f,
            Gravity = new Vector3(0, -1f, 0),
            Mesh = new SphereMesh { Radius = .045f, Height = .09f, RadialSegments = 4, Rings = 2, Material = ParticleMat(new Color(1f, 1f, 1f, .85f)) },
            ScaleAmountMin = 0.7f,
            ScaleAmountMax = 1.3f,
            Color = new Color(1f, 1f, 1f, 0.8f),
            Emitting = false,
        };
        _snow.Position = new Vector3(0, 20f, 0);
        AddChild(_snow);

        // Phase 10: Confetti particles
        _confetti = new CpuParticles3D
        {
            Name = "Confetti",
            Amount = 500,
            Lifetime = 4f,
            Preprocess = 0f,
            EmissionShape = CpuParticles3D.EmissionShapeEnum.Box,
            EmissionBoxExtents = new Vector3(10f, 0.1f, 10f),
            Direction = new Vector3(0, 1, 0),
            Spread = 30f,
            InitialVelocityMin = 5f,
            InitialVelocityMax = 10f,
            Gravity = new Vector3(0, -2f, 0),
            ScaleAmountMin = 0.05f,
            ScaleAmountMax = 0.1f,
            Color = new Color(1f, 0.8f, 0.2f, 1f),
            Emitting = false,
        };
        _confetti.Position = new Vector3(0, 15f, 0);
        AddChild(_confetti);

        // Phase 10: Jumbotron (big screen)
        _jumbotron = new MeshInstance3D
        {
            Name = "Jumbotron",
        };
        var jumbotronMesh = new BoxMesh
        {
            Size = new Vector3(20f, 8f, 0.5f),
        };
        _jumbotron.Mesh = jumbotronMesh;
        _jumbotron.Position = new Vector3(0, 25f, -Mx.HalfWidth - 15f);
        AddChild(_jumbotron);

        _jumbotronLabel = new Label3D
        {
            Text = "ARENA FC",
            FontSize = 64,
            PixelSize = 0.05f,
            Position = new Vector3(0, 25f, -Mx.HalfWidth - 14.5f),
        };
        AddChild(_jumbotronLabel);

        if (!sfGround)
        {
            // --- Floodlights ---
            for (int i = 0; i < 4; i++)
            {
                float x = (i < 2 ? -1 : 1) * (Mx.HalfLength + 18f);
                float z = (i % 2 == 0 ? -1 : 1) * (Mx.HalfWidth + 14f);
                AddChild(Mesh(new CylinderMesh { TopRadius = .35f, BottomRadius = .6f, Height = 32f, RadialSegments = 8 },
                    concrete, new Vector3(x, 16f, z), "FloodPole"));
                var panel = Mesh(new BoxMesh { Size = new Vector3(6f, 3f, .5f) },
                    Mat(new Color(1f, .97f, .85f), .4f, 0f, new Color(1.6f, 1.5f, 1.2f)),
                    new Vector3(x, 33f, z), "FloodPanel");
                panel.RotationDegrees = new Vector3(0, x > 0 ? -90 : 90, 0);
                AddChild(panel);
                var lamp = new OmniLight3D
                {
                    LightColor = new Color(1f, .95f, .86f),
                    LightEnergy = 2.2f,
                    OmniRange = 95f,
                    Position = new Vector3(x, 31f, z),
                };
                AddChild(lamp);
            }
    
        }
        if (_jumbotronAnchor is Vector3 ja && _jumbotron != null && _jumbotronLabel != null)
        {
            // the scoreline goes up on the ground's own big screen
            _jumbotron.Visible = false;
            _jumbotronLabel.Position = ja;
            _jumbotronLabel.RotationDegrees = new Vector3(0, _jumbotronYaw, 0);
            _jumbotronLabel.PixelSize = .03f;
            _jumbotronLabel.Modulate = new Color(1f, .98f, .9f);
        }
    }

    private Node3D BuildCrowd(int count)
    {
        var mm = new MultiMesh
        {
            TransformFormat = MultiMesh.TransformFormatEnum.Transform3D,
            UseColors = true,
            Mesh = new BoxMesh { Size = new Vector3(.38f, .55f, .32f) },
            InstanceCount = count,
        };
        var rng = new Rng(9182);
        Color[] palette =
        {
            new(.85f,.15f,.2f), new(.12f,.3f,.75f), new(.95f,.95f,.9f), new(.15f,.6f,.35f),
            new(.95f,.7f,.15f), new(.3f,.3f,.35f), new(.6f,.2f,.6f), new(.1f,.1f,.12f),
        };
        for (int i = 0; i < count; i++)
        {
            int side = i % 4;
            bool alongX = side < 2;
            float s = side % 2 == 0 ? -1f : 1f;
            int row = rng.RangeInt(0, 8);
            float spread = alongX ? Mx.PitchLength + 40f : Mx.PitchWidth + 40f;
            float u = rng.Range(-.5f, .5f) * spread;
            float dist = (alongX ? Mx.HalfWidth + 8f : Mx.HalfLength + 8f) + row * 2.1f;
            float y = .8f + row * 1.25f + .35f;
            Vector3 p = alongX ? new Vector3(u, y, s * dist) : new Vector3(s * dist, y, u);
            mm.SetInstanceTransform(i, new Transform3D(Basis.Identity, p));
            mm.SetInstanceColor(i, palette[rng.RangeInt(0, palette.Length - 1)] * rng.Range(.72f, 1.15f));
        }
        var crowd = new MultiMeshInstance3D { Name = "Crowd", Multimesh = mm, MaterialOverride = new ShaderMaterial { Shader = GD.Load<Shader>("res://Shaders/crowd.gdshader") } };
        _crowdMaterial = (ShaderMaterial)crowd.MaterialOverride;
        return crowd;
    }

    private ShaderMaterial? _crowdMaterial;
    private float _celebrateTimer;

    /// <summary>Trigger crowd celebration (jump + arms) for a few seconds.</summary>
    public void CelebrateCrowd(float seconds = 4f)
    {
        _celebrateTimer = seconds;
        _goalFlash = 3f;
        if (_crowdMaterial != null)
            _crowdMaterial.SetShaderParameter("celebrate", 1.0f);
    }

    private float _excite = .12f;
    public void UpdateCrowd(float dt)
    {
        UpdateNets(dt);
        _excite = Mathf.Lerp(_excite, _celebrateTimer > 0f ? 1f : .12f, Math.Min(1f, dt * (_celebrateTimer > 0f ? 4f : .6f)));
        UpdateFigureCrowd(dt, _excite);
        if (_celebrateTimer > 0f)
        {
            _celebrateTimer -= dt;
            if (_celebrateTimer <= 0f && _crowdMaterial != null)
                _crowdMaterial.SetShaderParameter("celebrate", 0.0f);
        }
    }

    private static StandardMaterial3D ParticleMat(Color c) => new()
    {
        AlbedoColor = c, ShadingMode = BaseMaterial3D.ShadingModeEnum.Unshaded,
        Transparency = BaseMaterial3D.TransparencyEnum.Alpha, VertexColorUseAsAlbedo = false,
    };

    public static StandardMaterial3D Mat(Color color, float roughness = .8f, float metallic = 0f, Color? emission = null)
    {
        var m = new StandardMaterial3D { AlbedoColor = color, Roughness = roughness, Metallic = metallic };
        if (emission.HasValue) { m.EmissionEnabled = true; m.Emission = emission.Value; m.EmissionEnergyMultiplier = 1.2f; }
        return m;
    }

    public static MeshInstance3D Mesh(Godot.Mesh mesh, Material mat, Vector3 pos, string name)
        => new() { Name = name, Mesh = mesh, MaterialOverride = mat, Position = pos, CastShadow = GeometryInstance3D.ShadowCastingSetting.On };
}

public static class BallFactory
{
    /// <summary>Drawn radius of the ball (m): the physics ball's.</summary>
    public const float VisualRadius = Mx.BallRadius;
    public static MeshInstance3D Create()
    {
        // Visual size 1.6x physics radius for TV-camera visibility.
        // #758 (owner, 13 Dec: "the ball doesn't look right"): drawn at its real size, as eFootball and FC do -
        // 1.6x it was a beach ball beside the boots, and sank 7 cm into the grass (the physics ball's centre is
        // 0.11 m up).  The ball ring and nameplate keep it easy to find.
        float visualRadius = VisualRadius;
        var mesh = new SphereMesh { Radius = visualRadius, Height = visualRadius * 2f, RadialSegments = 32, Rings = 20 };
        var mat = new ShaderMaterial { Shader = GD.Load<Shader>("res://Shaders/ball.gdshader") };
        return new MeshInstance3D
        {
            Name = "Ball",
            Mesh = mesh,
            MaterialOverride = mat,
            CastShadow = GeometryInstance3D.ShadowCastingSetting.On,
        };
    }
}

public partial class BroadcastCamera : Camera3D
{
    public int Mode;
    private Vector3 _pos, _look, _heading = new(1f, 0f, 0f), _focus;
    private bool _init;

    public const int ModeCount = BroadcastPlan.ModeCount;
    public void Cycle() { Mode = (Mode + 1) % ModeCount; }
    public string ModeName => BroadcastPlan.ModeName(Mode);

    public void UpdateCamera(Vector3 ball, Vector3 player, Vector3 facing, float dt) => UpdateCamera(ball, player, facing, dt, Vector3.Zero);

    public void UpdateCamera(Vector3 ball, Vector3 player, Vector3 facing, float dt, Vector3 ballVel)
    {
        // The recording showed a camera that spun with every stick direction.
        // Damp the heading over ~0.7 s before it is allowed to place the camera.
        var f = Gx(facing);
        if (f.LengthSquared() < 1e-6f) f = Gx(_heading);
        else f = System.Numerics.Vector3.Normalize(f);
        float hk = 1f - Mathf.Exp(-dt * 1.4f);
        var blended = System.Numerics.Vector3.Lerp(Gx(_heading), f, hk);
        if (blended.LengthSquared() > 1e-6f)
            _heading = MxToG(System.Numerics.Vector3.Normalize(blended));

        // Hold a dead-zone focus point: tiny ball/player jitter no longer drags
        // the whole stadium around every frame.  A genuine breakaway still eases
        // the camera across the pitch.
        var desiredFocus = BroadcastPlan.Focus(Gx(ball), Gx(player), Gx(ballVel));
        float urgency = BroadcastPlan.BallUrgency(Gx(ball), Gx(ballVel));
        if (!_init) _focus = MxToG(desiredFocus);
        else _focus = MxToG(BroadcastPlan.AdvanceFocus(Gx(_focus), desiredFocus, dt, Mode, urgency));

        var plan = BroadcastPlan.Compute(Mode, Gx(ball), Gx(player), Gx(_heading), Gx(_focus));
        Vector3 target = MxToG(plan.Target), look = MxToG(plan.Look), up = MxToG(plan.Up);
        // (the lens too: a match opened on a 55 degree view of half the ground and zoomed in over the first second)
        if (!_init) { _pos = target; _look = look; Fov = plan.Fov; _init = true; }
        // Smooth mode changes too: the old Cycle() snapped to a new position.
        float k = 1f - Mathf.Exp(-dt * (2.0f + 2.5f * urgency));    // and the dolly keeps up with it
        _pos = _pos.Lerp(target, k);
        _look = _look.Lerp(look, k);
        Position = _pos;
        LookAtFromPosition(_pos, _look, up);
        Fov = Mathf.Lerp(Fov, plan.Fov, k);
    }

    private static Vector3 MxToG(System.Numerics.Vector3 v) => new(v.X, v.Y, v.Z);
    private static System.Numerics.Vector3 Gx(Vector3 v) => new(v.X, v.Y, v.Z);
}

/// <summary>Procedural skeletal animation: writes quaternions straight into Skeleton3D bone poses.</summary>
public static class RigAnimator
{
    public static void Pose(CharacterRig rig, PlayerState p, float dt, float time, System.Numerics.Vector3 ballPos)
    {
        if (rig.Skeleton == null) return;
        // Sprite Forge soccer player: clips drive the bones, not the gait curve.
        if (rig.Soccer != null) { rig.Soccer.BallPos = ballPos; rig.Soccer.Update(p, dt); return; }
        float speed = Mx.Flat(p.Vel).Length();
        // Close control has visible quick feet even when the player is standing.
        if (p.Dribbling) speed = MathF.Max(speed, 2.4f);
        // Per-player phase offset plus ball-aware head tracking: the squad no
        // longer marches in lockstep and players look toward the play.
        float phase = p.AnimPhase + p.Index * .013f;
        float lookYaw = Gait.LookYaw(p.Facing, ballPos - p.Pos);
        GaitPose raw = Gait.Compute(speed, phase, time + p.Index * .11f,
                                    p.Sprinting, p.Dribbling, lookYaw);
        if (rig.PoseReady) raw = Gait.Lerp(rig.SmoothPose, raw, 1f - Mathf.Exp(-dt * 14f));
        rig.SmoothPose = raw;
        rig.PoseReady = true;
        GaitPose g = raw;

        float ActionEnvelope() =>
            ActionTiming.ContactEnvelope(p.ActionDuration - p.ActionTimer,
                                         p.ActionDuration, p.ActionContactAt);

        Set(rig, "Hips", g.Lean * .25f, g.HipYawL * .5f, g.Roll + g.TurnLean);
        Set(rig, "Spine", g.Lean * .35f, -g.Twist * .6f + g.ShoulderYaw * .3f, -g.Roll * .5f);
        Set(rig, "Chest", g.Lean * .45f, g.Twist + g.ShoulderYaw + g.HeadYaw * .20f, g.Roll * .6f + g.ShoulderRoll);
        Set(rig, "Neck", -g.Lean * .30f, -g.Twist * .4f, 0);
        Set(rig, "Head", -g.Lean * .25f + g.Breathe, -g.Twist * .5f + g.HeadYaw, 0);
        Set(rig, "LThigh", g.HipL, g.HipYawL, .02f + g.HipRollL);
        Set(rig, "RThigh", g.HipR, g.HipYawR, -.02f + g.HipRollR);
        Set(rig, "LShin", g.KneeL, 0, 0);
        Set(rig, "RShin", g.KneeR, 0, 0);
        Set(rig, "LFoot", g.FootL, 0, g.FootRollL);
        Set(rig, "RFoot", g.FootR, 0, g.FootRollR);
        Set(rig, "LUpperArm", g.ArmL, 0, -g.ArmOut);
        Set(rig, "RUpperArm", g.ArmR, 0, g.ArmOut);
        Set(rig, "LForearm", g.ElbowL, 0, -.05f);
        Set(rig, "RForearm", g.ElbowR, 0, .05f);
        Set(rig, "LHand", 0, 0, 0);
        Set(rig, "RHand", 0, 0, 0);

        if (p.Dribbling)
        {
            Set(rig, "Hips", g.Lean * .25f - .10f, 0, g.Roll);
            Set(rig, "Chest", g.Lean * .45f + .10f, g.ShoulderYaw, g.ShoulderRoll);
            Set(rig, "LUpperArm", g.ArmL, 0, -g.ArmOut - .25f);
            Set(rig, "RUpperArm", g.ArmR, 0, g.ArmOut + .25f);
        }
        if (p.Shielding)
        {
            // Strength between challenger and ball: arms spread, shoulders turn
            // and the carrier leans back instead of standing like a mannequin.
            Set(rig, "Chest", g.Lean * .45f - .12f, g.ShoulderYaw + g.HeadYaw * .20f, g.ShoulderRoll);
            Set(rig, "LUpperArm", g.ArmL - .15f, 0, -g.ArmOut - .45f);
            Set(rig, "RUpperArm", g.ArmR - .15f, 0, g.ArmOut + .45f);
        }
        if (p.IsKeeper)
        {
            Set(rig, "LUpperArm", -.25f, 0, -1.15f);
            Set(rig, "RUpperArm", -.25f, 0, 1.15f);
            Set(rig, "LForearm", -.3f, 0, -.2f);
            Set(rig, "RForearm", -.3f, 0, .2f);
        }
        // Action clips are added to the smoothed gait and eased in/out, instead
        // of overwriting every joint with a constant pose for N frames.
        if ((p.Action is "kick" or "volley" or "chip_shot" or "trivela" or "bicycle") && p.ActionTimer > 0f)
        {
            float env = ActionEnvelope();
            float kick = env * 1.25f;
            Set(rig, "RThigh", g.HipR - kick, 0, 0);
            Set(rig, "RShin", g.KneeR + MathF.Max(0f, .4f - kick) * .8f, 0, 0);
            Set(rig, "Chest", g.Lean * .45f - kick * .12f, g.Twist, g.Roll);
        }
        else if (p.Action == "tackle" && p.ActionTimer > 0f)
        {
            float env = ActionEnvelope();
            Set(rig, "Chest", g.Lean * .45f, 0, g.Roll + env * .85f);
            Set(rig, "LThigh", g.HipL - env * 1.1f, 0, 0);
            Set(rig, "RThigh", g.HipR + env * .5f, 0, 0);
        }
        else if (p.Action == "slide" && p.ActionTimer > 0f)
        {
            float env = ActionEnvelope();
            Set(rig, "Hips", g.Lean * .25f - env * .35f, 0, g.Roll + env * .35f);
            Set(rig, "Chest", g.Lean * .45f - env * .55f, 0, g.Roll + env * .25f);
            Set(rig, "LThigh", g.HipL - env * 1.25f, 0, 0);
            Set(rig, "LShin", g.KneeL + env * .12f, 0, 0);
            Set(rig, "LFoot", g.FootL - env * .35f, 0, 0);
            Set(rig, "RThigh", g.HipR + env * .55f, 0, 0);
            Set(rig, "RShin", g.KneeR + env * 1.25f, 0, 0);
            Set(rig, "LUpperArm", g.ArmL - env * .5f, 0, -g.ArmOut - env * 1.1f);
            Set(rig, "RUpperArm", g.ArmR - env * .5f, 0, g.ArmOut + env * 1.1f);
        }
        else if (p.Action == "foul" && p.ActionTimer > 0f)
        {
            float env = ActionEnvelope();
            float fall = MathF.Sin(MathF.Min(1f, env * 1.6f) * MathF.PI * .5f);
            Set(rig, "Hips", g.Lean * .25f, 0, g.Roll + fall * .55f);
            Set(rig, "Chest", g.Lean * .45f + fall * .65f, 0, g.Roll + fall * .35f);
            Set(rig, "Head", -g.Lean * .25f - fall * .35f, 0, 0);
            Set(rig, "LThigh", g.HipL - fall * .8f, 0, 0);
            Set(rig, "RThigh", g.HipR + fall * .45f, 0, 0);
            Set(rig, "LShin", g.KneeL + fall * .9f, 0, 0);
            Set(rig, "LUpperArm", g.ArmL - .8f, 0, -g.ArmOut - 1.4f * fall);
            Set(rig, "RUpperArm", g.ArmR - .6f, 0, g.ArmOut + 1.2f * fall);
        }
        else if (p.Action == "celebrate")
        {
            float w = MathF.Sin(time * 7f);
            Set(rig, "LUpperArm", 0, 0, -2.4f - w * .2f);
            Set(rig, "RUpperArm", 0, 0, 2.4f + w * .2f);
            Set(rig, "LForearm", 0, 0, -.4f);
            Set(rig, "RHand", 0, 0, .4f);
        }
        else if (p.Action == "dive" && p.ActionTimer > 0f)
        {
            float env = ActionEnvelope();
            Set(rig, "Chest", g.Lean * .45f, 0, g.Roll + env * 1.2f);
            Set(rig, "LThigh", g.HipL - env * .7f, 0, 0);
            Set(rig, "RThigh", g.HipR + env * .4f, 0, 0);
        }
        if (rig.EditorMode) return;

        // Two weight-bearing bounces per stride plus a little lateral sway.
        rig.Skeleton.Position = new Vector3(g.BobX, g.BobY, 0);
    }

    private static void Set(CharacterRig rig, string bone, float x, float y, float z)
    {
        if (!rig.BoneIndex.TryGetValue(bone, out int idx)) return;
        var o = rig.Spec.GetBoneRotation(bone);
        var over = Quaternion.FromEuler(new Vector3(Mathf.DegToRad(o[0]), Mathf.DegToRad(o[1]), Mathf.DegToRad(o[2])));
        var anim = Quaternion.FromEuler(new Vector3(x, y, z));
        rig.Skeleton.SetBonePoseRotation(idx, over * anim);
    }

    /// <summary>Editor preview animation (idle / run / kick / celebrate) with no match state.</summary>
    public static void Preview(CharacterRig rig, string clip, float time)
    {
        var dummy = new PlayerState { Action = clip, AnimPhase = time * 3.2f, ActionTimer = 999f };
        dummy.Vel = clip == "run" ? new System.Numerics.Vector3(5, 0, 0) : System.Numerics.Vector3.Zero;
        if (clip == "kick") dummy.ActionTimer = .4f - (time % .4f);
        Pose(rig, dummy, 1f / 60f, time, System.Numerics.Vector3.Zero);
        rig.Skeleton.Position = Vector3.Zero;
    }
}
