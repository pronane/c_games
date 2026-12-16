// Arena FC - desktop graphics tiers with an automatic fallback for machines that can't carry them.
//
//   Ultra        Forward+ : SSAO + SSIL (bounce light) + SSR (wet pitch, LED reflections), TAA, 4K soft
//                shadows, floodlight beams (volumetric fog) and shadow-casting floodlights at night
//   High         Forward+ : lighter SSAO, FXAA + MSAA 2x, 2K shadows, no SSIL / SSR / beams
//   Performance  Compatibility (GL) renderer - the renderer every build used before; web and mobile stay here
//
// Choice "auto" (the default) runs a short benchmark on the first desktop launch: a few seconds of a real
// 11-a-side match, GPU frame time measured with the viewport's render-time counters (v-sync does not hide
// it).  Too slow for Forward+ -> "Performance" is saved and the game restarts on the GL renderer before the
// player sees a menu, and every later launch goes straight there.  Settings > Graphics overrides it.
// Presentation only: nothing here touches the match simulation.
using System;
using System.Collections.Generic;
using System.Linq;
using Godot;

namespace ArenaFC.GodotGame;

public enum RenderTier { Performance = 0, High = 1, Ultra = 2 }

public static class RenderProfile
{
    private const string FilePath = "user://render_profile.cfg";
    public static readonly string[] Choices = { "auto", "ultra", "high", "performance" };

    /// <summary>What the player picked (auto = benchmark decides).</summary>
    public static string Choice { get; private set; } = "auto";
    /// <summary>Tier the benchmark settled on (auto only).</summary>
    public static RenderTier Measured { get; private set; } = RenderTier.Ultra;
    public static bool Benchmarked { get; private set; }
    public static float MeasuredMs { get; private set; }
    /// <summary>Tier in force this session.</summary>
    public static RenderTier Tier { get; private set; } = RenderTier.Performance;

    // GPU ms per frame the benchmark allows (11v11, full crowd, broadcast camera).  60 fps is 16.7 ms; keep
    // headroom for busier moments (goalmouth scrambles, replays, night games).
    public const float UltraBudgetMs = 11.5f, HighBudgetMs = 16f;
    /// <summary>Ultra's 3D render scale (supersampling, filtered down): crisp player and kit edges.</summary>
    public const float UltraSupersample = 1.5f;

    public static bool ForwardPlus => RenderingServer.GetCurrentRenderingMethod() is "forward_plus" or "mobile";
    public static bool Headless => DisplayServer.GetName() == "headless";
    private static bool Desktop => !OS.HasFeature("web") && !OS.HasFeature("mobile");

    public static void Load()
    {
        var cfg = new ConfigFile();
        if (cfg.Load(FilePath) != Error.Ok) return;
        Choice = (string)cfg.GetValue("render", "choice", "auto");
        if (!Choices.Contains(Choice)) Choice = "auto";
        Benchmarked = (bool)cfg.GetValue("render", "benchmarked", false);
        Measured = (RenderTier)Math.Clamp((int)cfg.GetValue("render", "measured_tier", (int)RenderTier.Ultra), 0, 2);
        MeasuredMs = (float)cfg.GetValue("render", "measured_ms", 0f);
    }

    public static void Save()
    {
        var cfg = new ConfigFile();
        cfg.SetValue("render", "choice", Choice);
        cfg.SetValue("render", "benchmarked", Benchmarked);
        cfg.SetValue("render", "measured_tier", (int)Measured);
        cfg.SetValue("render", "measured_ms", MeasuredMs);
        cfg.SetValue("render", "adapter", RenderingServer.GetVideoAdapterName());
        cfg.Save(FilePath);
        WriteOverride();
    }

    private const string OverridePath = "user://render_override.cfg";
    /// <summary>project.godot points application/config/project_settings_override here: when this machine
    /// runs on the GL renderer the file says so, and later launches start on it directly (no restart).</summary>
    private static void WriteOverride()
    {
        if (!Desktop) return;
        if (Wanted == RenderTier.Performance)
        {
            var o = new ConfigFile();
            o.SetValue("rendering", "renderer/rendering_method", "gl_compatibility");
            o.Save(OverridePath);
        }
        else if (Godot.FileAccess.FileExists(OverridePath)) DirAccess.RemoveAbsolute(ProjectSettings.GlobalizePath(OverridePath));
    }

    /// <summary>The tier a choice means on this machine (before the renderer check).</summary>
    public static RenderTier Wanted => Choice switch
    {
        "ultra" => RenderTier.Ultra,
        "high" => RenderTier.High,
        "performance" => RenderTier.Performance,
        _ => Benchmarked ? Measured : RenderTier.Ultra,
    };

    /// <summary>Call first thing at boot.  Returns true when the game is restarting on another renderer.</summary>
    public static bool EnsureRenderer()
    {
        Load();
        if (!Desktop || Headless) { Tier = RenderTier.Performance; return false; }
        var args = OS.GetCmdlineArgs();
        // Godot consumes --rendering-method itself (it is not in GetCmdlineArgs): a renderer other than the
        // project setting (incl. the user override) means it was forced on the command line.  QA runs that
        // pick a tier with --render-profile are never restarted either.
        string setting = (string)ProjectSettings.GetSetting("rendering/renderer/rendering_method", "forward_plus");
        bool forced = RenderingServer.GetCurrentRenderingMethod() != setting
                      || OS.GetCmdlineUserArgs().Contains("--render-profile")
                      || args.Any(a => a.StartsWith("--rendering-method") || a.StartsWith("--rendering-driver"));
        var want = Wanted;
        if (!forced && want == RenderTier.Performance && ForwardPlus)
        {
            Restart(args.Concat(new[] { "--rendering-method", "gl_compatibility" }).ToArray());
            return true;
        }
        // Forward+ unavailable (no Vulkan / D3D12: Godot fell back to GL) or forced GL: Performance
        Tier = ForwardPlus ? (want == RenderTier.Performance ? RenderTier.High : want) : RenderTier.Performance;
        return false;
    }

    /// <summary>First desktop launch on Auto, on Forward+, not a QA / tool run.</summary>
    public static bool NeedsBenchmark(string[] userArgs)
        => Desktop && !Headless && ForwardPlus && Choice == "auto" && !Benchmarked && userArgs.Length == 0;

    public static void Restart(string[] engineArgs)
    {
        // engine args, then the game's own args after "--" (OS.GetCmdlineArgs does not return those)
        var all = new List<string>(engineArgs);
        var user = OS.GetCmdlineUserArgs();
        if (user.Length > 0) { all.Add("--"); all.AddRange(user); }
        OS.SetRestartOnExit(true, all.ToArray());
        (Engine.GetMainLoop() as SceneTree)?.Quit(0);
    }

    /// <summary>Settings > Graphics.  Returns true when the change needs a restart (renderer switch).</summary>
    public static bool SetChoice(string choice)
    {
        Choice = Choices.Contains(choice) ? choice : "auto";
        Save();
        if (ForwardPlus && Wanted != RenderTier.Performance) Tier = Wanted;
        bool wantGl = Wanted == RenderTier.Performance;
        return wantGl == ForwardPlus;
    }

    /// <summary>Restart now on the renderer the current choice needs.</summary>
    public static void RestartForChoice()
    {
        var args = OS.GetCmdlineArgs().Where(a => a is not ("gl_compatibility" or "forward_plus" or "--rendering-method")).ToList();
        if (Wanted == RenderTier.Performance) { args.Add("--rendering-method"); args.Add("gl_compatibility"); }
        else { args.Add("--rendering-method"); args.Add("forward_plus"); }
        Restart(args.ToArray());
    }

    /// <summary>QA / benchmark: use a tier for this run without saving it.</summary>
    public static void ForceTier(string tier)
    {
        var t = tier switch { "ultra" => RenderTier.Ultra, "high" => RenderTier.High, _ => RenderTier.Performance };
        Tier = ForwardPlus ? (t == RenderTier.Performance ? RenderTier.High : t) : RenderTier.Performance;
    }

    public static void RecordBenchmark(float gpuMs)
    {
        MeasuredMs = gpuMs;
        Measured = gpuMs <= UltraBudgetMs ? RenderTier.Ultra : gpuMs <= HighBudgetMs ? RenderTier.High : RenderTier.Performance;
        Benchmarked = true;
        Save();
    }

    public static string Describe()
    {
        string t = Tier switch { RenderTier.Ultra => "Ultra", RenderTier.High => "High", _ => "Performance" };
        string how = Choice == "auto" ? (Benchmarked ? $"auto, measured {MeasuredMs:0.0} ms" : "auto") : "chosen";
        return $"{t} ({how}) · {RenderingServer.GetCurrentRenderingMethod()} · {RenderingServer.GetVideoAdapterName()}";
    }

    // ------------------------------------------------------------------ applying a tier
    /// <summary>Anti-aliasing and resolution for the match viewport.</summary>
    public static void ApplyViewport(Viewport vp)
    {
        if (!ForwardPlus) return;
        if (MipBias is float mb) vp.TextureMipmapBias = mb;
        if (Aniso is float an) vp.AnisotropicFilteringLevel = (Viewport.AnisotropicFiltering)Math.Clamp((int)an, 0, 4);
        if (RoughLimit is float rl) RenderingServer.ScreenSpaceRoughnessLimiterSetActive(rl > 0f, MathF.Max(rl, .01f), .25f);
        if (AaOverride is string aa)
        {
            vp.UseTaa = aa.StartsWith("taa");
            vp.Msaa3D = aa.Contains("msaa8") ? Viewport.Msaa.Msaa8X : aa.Contains("msaa4") ? Viewport.Msaa.Msaa4X : aa.Contains("msaa2") ? Viewport.Msaa.Msaa2X : Viewport.Msaa.Disabled;
            vp.ScreenSpaceAA = aa.EndsWith("smaa") ? Viewport.ScreenSpaceAAEnum.Smaa : aa.EndsWith("fxaa") ? Viewport.ScreenSpaceAAEnum.Fxaa
                : Viewport.ScreenSpaceAAEnum.Disabled;
            if (aa == "ssaa15") { vp.UseTaa = true; vp.Msaa3D = Viewport.Msaa.Msaa2X; vp.Scaling3DMode = Viewport.Scaling3DModeEnum.Bilinear; vp.Scaling3DScale = 1.5f; }
            // clarity runs (owner, 6 Dec: "like a bad stream" - numbers, feet and boots blur next to eFootball's):
            // FSR 2 at native scale as the AA (sharpened), or 2x supersampling
            if (aa.StartsWith("fsr2")) { vp.UseTaa = false; vp.Msaa3D = Viewport.Msaa.Disabled; vp.Scaling3DMode = Viewport.Scaling3DModeEnum.Fsr2; vp.Scaling3DScale = 1f; vp.FsrSharpness = aa == "fsr2s" ? 0f : .2f; }
            if (aa == "ssaa2") { vp.UseTaa = false; vp.Msaa3D = Viewport.Msaa.Msaa2X; vp.Scaling3DMode = Viewport.Scaling3DModeEnum.Bilinear; vp.Scaling3DScale = 2f; }
            vp.UseDebanding = true;
            RenderingServer.DirectionalShadowAtlasSetSize(4096, true);
            RenderingServer.DirectionalSoftShadowFilterSetQuality(RenderingServer.ShadowQuality.SoftHigh);
            return;
        }
        if (Tier == RenderTier.Ultra)
        {
            // MSAA 4x + SMAA, no TAA (owner, 6 Dec: "like a bad stream" next to eFootball). TAA smeared every moving
            // player - numbers, boots and feet blurred into the kit (A40 side-by-side, seed 2026 frame 400). The
            // pitch-only edge score prefers the blur (.787 TAA, .434 SMAA) because it scores softness, not legibility;
            // the eye test wins. MSAA 4x still resolves the hair cards' alpha-to-coverage (#547).
            vp.UseTaa = false;
            vp.Msaa3D = Viewport.Msaa.Msaa4X;
            vp.ScreenSpaceAA = Viewport.ScreenSpaceAAEnum.Smaa;
            // Ultra also supersamples (#730): the 3D scene at 1.5x, filtered down to the screen - cleaner
            // silhouettes and kit edges without TAA's smear (2.25x the pixels; the first-launch benchmark
            // moves a GPU that can't hold it to High).
            vp.Scaling3DMode = Viewport.Scaling3DModeEnum.Bilinear;
            vp.Scaling3DScale = UltraSupersample;
            vp.UseDebanding = true;
            RenderingServer.DirectionalShadowAtlasSetSize(4096, true);
            RenderingServer.DirectionalSoftShadowFilterSetQuality(RenderingServer.ShadowQuality.SoftHigh);
            RenderingServer.PositionalSoftShadowFilterSetQuality(RenderingServer.ShadowQuality.SoftMedium);
        }
        else
        {
            // #547: MSAA 4x resolves the hair cards' and lashes' alpha-to-coverage and the player silhouettes;
            // SMAA mops up the shading edges without FXAA's blur over the new kit and skin maps
            vp.UseTaa = false;
            vp.Msaa3D = Viewport.Msaa.Msaa4X;
            vp.ScreenSpaceAA = Viewport.ScreenSpaceAAEnum.Smaa;
            RenderingServer.DirectionalShadowAtlasSetSize(2048, true);
            RenderingServer.DirectionalSoftShadowFilterSetQuality(RenderingServer.ShadowQuality.SoftMedium);
        }
    }

    /// <summary>QA: replaces the Forward+ tonemap exposure (--exposure X) for tuning runs.</summary>
    public static float? ExposureOverride;
    // QA overrides for the eFootball look runs (#734 / #735): one GPU session renders every variant and
    // Tools/reference_metrics.py scores it against Tools/reference_targets_efootball27.json.
    /// <summary>--qa-aa taa_msaa2 | taa | taa_msaa4 | msaa4_smaa | msaa8_smaa | msaa4_fxaa | ssaa15 | ssaa2 | fsr2 | fsr2s</summary>
    public static string? AaOverride;
    /// <summary>--qa-tonemap agx | aces | filmic</summary>
    public static string? TonemapOverride;
    /// <summary>--qa-sat X: the grade's saturation adjustment</summary>
    public static float? SaturationOverride;
    /// <summary>--qa-ambient X: scales the sky's ambient light (its blue fill tints the turf teal)</summary>
    public static float? AmbientScale;
    /// <summary>--qa-grass r,g,b: turf base colour (sRGB 0..1)</summary>
    public static Color? GrassOverride;
    /// <summary>--qa-mow X: mowing stripe contrast</summary>
    public static float? MowOverride;
    /// <summary>--qa-turf-noise X, --qa-soft-noise X, --qa-line-soft X: turf.gdshader noise_amount / soft_noise / line_soft</summary>
    public static float? TurfNoise, TurfSoftNoise, TurfLineSoft;
    /// <summary>--qa-fog X: scales the day/night fog density (0 = off); the blue fog over a 100 m pitch is a teal veil</summary>
    public static float? FogScale;
    /// <summary>--qa-lod-scale X: multiplies the player LOD switch distances (#734: at the eFootball camera most players
    /// stand past Ultra's 48 m LOD2 switch - 20% of the triangles, no normal maps)</summary>
    public static float? LodScale;
    /// <summary>--qa-mip-bias X: the viewport's texture mipmap bias (negative = sharper textures at distance)</summary>
    public static float? MipBias;
    /// <summary>--qa-aniso N: anisotropic filtering 0-4 (off, 2x, 4x, 8x, 16x)</summary>
    public static float? Aniso;
    /// <summary>--qa-rough-limit X: screen-space roughness limiter amount (0 = off): calms specular shimmer on far kits</summary>
    public static float? RoughLimit;
    /// <summary>--qa-shadow-blur X: sun shadow blur (hard shadow edges on bright grass are strong, stair-stepped edges)</summary>
    public static float? ShadowBlurOverride;
    /// <summary>--qa-shadow-opacity X: sun shadow opacity (1 = black cut-outs; broadcast shadows are lighter)</summary>
    public static float? ShadowOpacityOverride;
    /// <summary>--qa-kit-vib / --qa-kit-rim / --qa-kit-nrm / --qa-kit-alb: kit.gdshader vibrance, rim_scale, normal_far, albedo_scale</summary>
    public static float? KitVibrance, KitRim, KitNormalFar, KitAlbedo;
    /// <summary>--qa-skin-knee K,S: skin atlases brighter than luminance K are scaled by S (faded in from K - .1)</summary>
    public static (float Knee, float Slope)? SkinKnee;
    /// <summary>--qa-ssao X: SSAO intensity scale (0 = off); --qa-ssil 0: no SSIL; --qa-sss 0: no skin subsurface
    /// (#758 face QA: which part of the Forward+ stack turns a pale face brown and ashy)</summary>
    public static float? SsaoScale;
    public static bool NoSsil, NoSss;
    /// <summary>--qa-skin-spec X: skin specular multiplier (sky reflections on skin read as a grey film)</summary>
    public static float? SkinSpecScale;
    public static (float Knee, float Slope) SkinCompression => SkinKnee ?? SkinLook;
    /// <summary>Kit look on Forward+ (#734 / #735), tuned on the GPU against eFootball 27; QA overrides win.</summary>
    /// A40, 6 Dec: rim 0.3 lifted the pitch edge score .827 -> .837 (bright silhouette pixels); vibrance barely moves
    /// the frame's colour (kits are a small share of it) but keeps them from looking washed out.
    /// 6 Dec (owner: "compare fair with fair", eFootball 27 and FC 25 at the same grass brightness): whites washed out
    /// (p95 253, 10% clipped against 225-240) and the bright rim haloed the silhouettes - albedo .75 (real white cloth
    /// is ~.8), rim .15: clipped kit pixels 10% -> 0%, deeper kit colours. White against white (all-white kit, A40,
    /// owner 6 Dec): at .75 our white shirts sat at 223-234 (p95 247) against eFootball's Real Madrid 213-215 (p95 235)
    /// and FC 25's 198 (p95 225) - .65 puts them between the two.
    public static readonly (float Vibrance, float Rim, float NormalFar, float Albedo) KitLook = (1.15f, .15f, 1f, .65f);
    /// Skin atlases brighter than the knee are scaled by the second value (a scale keeps fair players' differences;
    /// eFootball's fair skin 103, FC 25's 110, ours 186 before #753). Brown and black skin stay as they are. Forward+.
    /// 13 Dec (owner: "the black player ... does not look natural" - he was our palest identity): at .55 the scale,
    /// under AgX and a .9 grade, turned fair faces grey-brown and ashy on the GPU.  A40 face check of every identity
    /// (skin scale x AO x SSIL x subsurface x specular): only the scale mattered; .85 with fair skin's specular at
    /// .6 (SkinToneShading) gives warm, natural fair faces without the chalk of no scale at all.
    public static readonly (float Knee, float Slope) SkinLook = (.55f, .85f);

    public static void ApplyKit(ShaderMaterial m)
    {
        if (!ForwardPlus) return;
        m.SetShaderParameter("vibrance", KitVibrance ?? KitLook.Vibrance);
        m.SetShaderParameter("rim_scale", KitRim ?? KitLook.Rim);
        m.SetShaderParameter("normal_far", KitNormalFar ?? KitLook.NormalFar);
        m.SetShaderParameter("albedo_scale", KitAlbedo ?? KitLook.Albedo);
    }

    /// <summary>The eFootball 27 day look (#734 / #735), Forward+ only: matched on an A40 on 5 Dec against
    /// Tools/reference_targets_efootball27.json (grass G-B 80 / saturation .59 / brightness 108 / colourfulness 47
    /// against 80 / .60 / 109 / 48).  The blue day fog laid over a 100 m pitch was the teal veil; the grass is
    /// lighter and less pure, the grade less saturated.  Sprite Forge keeps the same numbers
    /// (sforge.environments.LOOKS["broadcast_day"]).</summary>
    public static readonly (float Exposure, float Saturation, Color Grass, float Mow, float TurfNoise, float LineSoft) BroadcastDay =
        (2.9f, .9f, new Color(.15f, .32f, .13f), .075f, .6f, 1f);

    /// <summary>Turf parameters for the day look (QA overrides still win).</summary>
    public static void ApplyTurf(ShaderMaterial m, string lighting)
    {
        if (!ForwardPlus || lighting is "night" or "dusk") return;
        m.SetShaderParameter("grass", BroadcastDay.Grass);
        m.SetShaderParameter("mow_contrast", BroadcastDay.Mow);
        m.SetShaderParameter("noise_amount", BroadcastDay.TurfNoise);
        m.SetShaderParameter("line_soft", BroadcastDay.LineSoft);
    }

    /// <summary>Lighting effects and the broadcast colour grade (D3) for the match environment.</summary>
    public static void ApplyEnvironment(Godot.Environment env, string lighting, DirectionalLight3D? sun)
    {
        // Broadcast grade on every tier: a touch more contrast and colour, the look of a TV feed.
        env.AdjustmentEnabled = true;
        env.AdjustmentContrast = 1.07f;
        env.AdjustmentSaturation = 1.08f;
        env.AdjustmentBrightness = 1.0f;
        if (!ForwardPlus) return;
        bool night = lighting == "night";
        // AgX: filmic highlight roll-off (floodlights, white kits in sun) without ACES's hue shifts
        env.TonemapMode = TonemapOverride switch
        {
            "aces" => Godot.Environment.ToneMapper.Aces,
            "filmic" => Godot.Environment.ToneMapper.Filmic,
            _ => Godot.Environment.ToneMapper.Agx,
        };
        // #368: tuned on an RTX 3090 (29 Nov, staged kick-off shot): at 1.15 the pitch came out at
        // brightness 34 against 65 on the GL path (half as bright, and dull); 2.2 gives ~57.
        bool day = !night && lighting != "dusk";
        env.TonemapExposure = ExposureOverride ?? (night ? 2.4f : day ? BroadcastDay.Exposure : 2.2f);
        // AgX is flatter than ACES: give back the TV feed's punch (its colourfulness was ~46
        // against ~65 on GL at the same brightness)
        env.AdjustmentContrast = 1.14f;
        env.AdjustmentSaturation = SaturationOverride ?? (day ? BroadcastDay.Saturation : 1.22f);
        if (AmbientScale is float am) env.AmbientLightEnergy *= am;
        // Forward+ fog is physically based and far heavier than the GL path at the same density: keep only
        // a whisper of aerial perspective across the bowl
        env.FogDensity = night ? .0003f : .00035f;
        env.FogAerialPerspective = .15f;
        env.FogSkyAffect = .2f;
        // #735: no day fog - its blue light over the length of the pitch turned the grass teal and washed it out
        if (day) env.FogEnabled = false;
        if (FogScale is float fs) { env.FogDensity *= fs; env.FogEnabled = fs > 0f; }
        env.SsaoEnabled = true;
        env.SsaoRadius = 1.2f;
        env.SsaoIntensity = Tier == RenderTier.Ultra ? 1.6f : 1.2f;
        env.SsaoPower = 1.5f;
        env.SsaoDetail = .6f;
        env.SsaoLightAffect = .15f;
        if (SsaoScale is float ss) { env.SsaoIntensity *= ss; env.SsaoEnabled = ss > 0f; }
        env.GlowEnabled = true;
        // GPU run 5 Dec: at exposure 2.2 a red shirt or white sock in sunlight passed the 1.1
        // threshold and glowed (a halo round kits and boots in close-ups).  By day only real
        // highlights (sun glints, LED boards) may glow: no bloom floor, a threshold above lit
        // fabric.  Night keeps the floodlight bloom.
        env.GlowIntensity = night ? .55f : .25f;
        env.GlowBloom = night ? .1f : 0f;
        // (the threshold is tested after exposure: a white sock, albedo ~.8, square to the 1.35
        // sun is ~1.1 linear, ~3.1 at the day exposure of 2.8; 3.6 keeps all lit fabric and skin out of the glow)
        env.GlowHdrThreshold = night ? 1.1f : 3.6f;
        if (Tier == RenderTier.Ultra)
        {
            env.SsilEnabled = true;            // grass-green bounce on legs, kit colour on the turf
            env.SsilIntensity = .8f;
            env.SsilRadius = 4f;
            if (NoSsil) env.SsilEnabled = false;
            env.SsrEnabled = true;             // wet pitch, boots, LED boards
            env.SsrMaxSteps = 48;
            env.SsrFadeIn = .2f;
            env.SsrFadeOut = 2f;
            env.SsrDepthTolerance = .3f;
            if (night)
            {
                // floodlight beams through the night air
                env.VolumetricFogEnabled = true;
                env.VolumetricFogDensity = .0012f;
                env.VolumetricFogSkyAffect = 0f;        // a black night sky; the haze hangs round the lights
                env.VolumetricFogAlbedo = new Color(.85f, .88f, .95f);
                env.VolumetricFogAnisotropy = .7f;
                env.VolumetricFogLength = 160f;
                env.FogEnabled = false;
            }
        }
        if (sun != null)
        {
            sun.ShadowBlur = ShadowBlurOverride ?? (Tier == RenderTier.Ultra ? 1.2f : 1f);
            // eFootball 27 day shadows are lighter than full-black (lossless still comparison, 6 Dec): 0.6 on Forward+ day.
            if (ShadowOpacityOverride is float so) sun.ShadowOpacity = so;
            else if (ForwardPlus && day) sun.ShadowOpacity = .6f;
            sun.DirectionalShadowMode = DirectionalLight3D.ShadowMode.Parallel4Splits;
            sun.DirectionalShadowMaxDistance = 140f;
            sun.LightAngularDistance = night ? 0f : .55f;   // sun disc: contact-hardening soft shadows
        }
    }

    /// <summary>Whether a floodlight should cast shadows (night, Ultra: the classic multi-shadow look).</summary>
    public static bool FloodlightShadows(string lighting) => ForwardPlus && Tier == RenderTier.Ultra && lighting == "night";
}
