// Arena FC - Sprite Forge soccer player (sculpted mesh + 18-bone skeleton + 71 clips).
//
// Tools/build_soccer_player.py builds Data/models/soccer_player.glb from the
// latest Sprite Forge pipeline (sforge.footballer + sforge.gamemesh, retargeted
// soccer clips) plus Data/soccer_player_manifest.json (clip list, loop flags,
// action aliases, material order).  This loader plays those clips from the
// match engine's PlayerState, tinting the flat kit materials per CharacterSpec
// exactly like the procedural rig.  When the GLB is absent the game falls back
// to the procedural CharacterRig untouched.
//
// Phase 1 (AME core):
//   1.1 blend space: speed x turnRate x ballState -> clip + phase + weight
//   1.2 foot-planting IK: two-bone analytic IK (port of footlock._ik)
//   1.3 archetypes: Explosive/Lengthy/Controlled style biases
//   1.5 look-at (head tracks ball) + reach (arm extends toward ball)
//   1.6 phase sync: on clip switch, start the new clip at the matching phase
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json;
using ArenaFC.Core;
using ArenaFC.Core.Animation;
using Godot;

namespace ArenaFC.GodotGame;

public sealed partial class SoccerClipRig : Node3D
{
    public const string GlbPath = "res://Data/models/soccer_player.glb";
    /// <summary>The squad's clips as their own file (Sprite Forge clipsplit, #557): the skeleton and every clip,
    /// no meshes.  Its tracks use the same node paths as the player model, so one shared AnimationLibrary drives
    /// every rig and the web and desktop models alike.  Without it the model's own clips are used.</summary>
    public const string ClipsPath = "res://Data/models/soccer_clips.glb";
    private static AnimationLibrary? _clipLibrary;
    private static bool _clipLibraryTried;
    public const string ManifestPath = "res://Data/soccer_player_manifest.json";

    public static bool Available => Godot.FileAccess.FileExists(GlbPath);

    public AnimationPlayer? Player;

    // ---- Learned Motion Matching (#385) ---------------------------------------------------------
    /// <summary>--lmm: the trained networks (Data/models/lmm_v2.bin) drive locomotion poses instead of
    /// clip playback; actions still play their clips.  Foot lock, IK, lean and look-at run on top.</summary>
    public static bool LearnedMotionOn;
    public const string LmmPath = "res://Data/models/lmm_v2.bin";
    private static ArenaFC.Core.Animation.LearnedMotionModel? s_lmmModel;
    private static bool s_lmmTried, s_lmmAnnounced;
    private ArenaFC.Core.Animation.LearnedMotionState? _lmm;
    private int[]? _lmmBones;
    private readonly System.Numerics.Quaternion[] _lmmQ = new System.Numerics.Quaternion[18];
    private float[]? _lmmQueryRef;
    private bool _lmmActive;
    private float _lmmRootSpeed;
    public bool LearnedMotionActive => _lmmActive;
    public int LearnedMotionSwitches => _lmm?.Switches ?? 0;

    private bool EnsureLearnedMotion()
    {
        if (!s_lmmTried)
        {
            s_lmmTried = true;
            try
            {
                if (Godot.FileAccess.FileExists(LmmPath))
                    s_lmmModel = ArenaFC.Core.Animation.LearnedMotionModel.Load(Godot.FileAccess.GetFileAsBytes(LmmPath));
                GD.Print(s_lmmModel != null ? $"ARENA_FC_LMM loaded ({string.Join(",", s_lmmModel.TrainedOn)})"
                                            : "ARENA_FC_LMM missing " + LmmPath);
            }
            catch (Exception e) { GD.PushWarning("LMM: " + e.Message); s_lmmModel = null; }
        }
        if (s_lmmModel == null || Skel == null || s_lmmModel.FeatureMean == null) return false;
        if (_lmm == null)
        {
            string[] names = { "Hips", "Spine", "Chest", "Neck", "Head", "Face", "LUpperArm", "LForearm", "LHand",
                               "RUpperArm", "RForearm", "RHand", "LThigh", "LShin", "LFoot", "RThigh", "RShin", "RFoot" };
            _lmmBones = names.Select(n => Skel.FindBone(n)).ToArray();
            if (_lmmBones.Any(b => b < 0) || s_lmmModel.Bones != names.Length) { s_lmmModel = null; return false; }
            _lmm = new ArenaFC.Core.Animation.LearnedMotionState(s_lmmModel);
        }
        return true;
    }

    /// <summary>Locomotion from the learned networks: query on each new motion search, step, decode, apply.
    /// Entering and leaving are smoothed by the rig's own inertialization.</summary>
    private void UpdateLearnedMotion(bool gait, float speed, float dt)
    {
        if (gait && _motionState?.LastQuery != null && EnsureLearnedMotion())
        {
            if (!_lmmActive)
            {
                _lmm!.Reset();
                _prevBonePoses.Clear();
                foreach (var kv in _inertialPrevFramePoses) _prevBonePoses[kv.Key] = kv.Value;
            }
            if (!_lmm!.Started || !ReferenceEquals(_motionState.LastQuery, _lmmQueryRef))
            {
                _lmm.Query(_motionState.LastQuery);
                _lmmQueryRef = _motionState.LastQuery;
            }
            // play the learned gait at the simulation's ground speed (the clips' playback scale does the same)
            float scale = speed < .2f ? 1f : Math.Clamp(speed / MathF.Max(.3f, _lmmRootSpeed), .7f, 1.6f);
            _lmm.Advance(dt * scale);
            _lmm.Pose(_lmmQ, out var hips, out var rootVel);
            _lmmRootSpeed = MathF.Sqrt(rootVel.X * rootVel.X + rootVel.Y * rootVel.Y);
            for (int i = 0; i < _lmmQ.Length; i++)
            {
                var q = _lmmQ[i];
                Skel!.SetBonePoseRotation(_lmmBones![i], new Quaternion(q.X, q.Y, q.Z, q.W));
            }
            Skel!.SetBonePosePosition(_lmmBones![0], new Vector3(hips.X, hips.Y, hips.Z));
            if (!_lmmActive) CaptureInertialTransition();
            if (!s_lmmAnnounced) { s_lmmAnnounced = true; GD.Print("ARENA_FC_LMM active: learned networks drive locomotion"); }
            _lmmActive = true;
        }
        else if (_lmmActive)
        {
            _lmmActive = false;
            _prevBonePoses.Clear();
            foreach (var kv in _inertialPrevFramePoses) _prevBonePoses[kv.Key] = kv.Value;
            CaptureInertialTransition();
        }
    }
    public Skeleton3D? Skel;
    public MeshInstance3D? Mesh;
    // Realistic GLB: one mesh node per body part per identity ("v0_body", "v5_hair" ...).
    private readonly List<MeshInstance3D> _meshes = new();
    private static GltfDocument? _gltfDoc;
    private static GltfState? _gltfState;

    private readonly Dictionary<string, string> _aliases = new();
    private readonly HashSet<string> _loops = new();
    private readonly Dictionary<string, float> _clipDuration = new();
    private readonly Dictionary<string, float> _contactFrac = new();
    private readonly Dictionary<string, float> _clipFps = new();
    private readonly List<string> _materialOrder = new();
    private float _height = 1.77f;
    private string _current = "";
    /// <summary>The clip this rig is playing (QA reports).</summary>
    public string CurrentClip => _current;
    private bool _oneShotDone = true;
    private MotionState? _motionState;

    /// <summary>Presentation-only motion input; never written back to PlayerState.</summary>
    public void ApplyMotion(MotionState? motion) => _motionState = motion;
    public ArenaFC.Core.Animation.AnimationMetrics? AnimMetrics { get; set; }
    public float MaxAnkleTargetResidual { get; private set; }
    public float MaxPlantedAnchorError { get; private set; }
    public float MeanAnkleTargetResidual { get; private set; }
    private float _ankleResidualAccum;
    private int _ankleResidualSamples;
    public bool HasFootIkBones => _bones.TryGetValue("L", out var l) && _bones.TryGetValue("R", out var r)
        && l.Thigh >= 0 && l.Shin >= 0 && l.Foot >= 0
        && r.Thigh >= 0 && r.Shin >= 0 && r.Foot >= 0;
    public bool HasSoleGeometry => _bones.TryGetValue("L", out var l) && l.HasSoleGeometry
        && _bones.TryGetValue("R", out var r) && r.HasSoleGeometry;

    public Vector3 SoleWorldPosition(string side)
    {
        if (Skel == null || !_bones.TryGetValue(side, out var b)) return Vector3.Zero;
        return Skel.GlobalTransform * (Skel.GetBoneGlobalPose(b.Foot) * (b.HasSoleGeometry ? b.SoleLocal : Vector3.Zero));
    }

    public float AuthoredContactTime(string clip)
        => _clipDuration.TryGetValue(clip, out float duration) && _contactFrac.TryGetValue(clip, out float fraction)
            ? duration * fraction : -1f;
    public float AuthoredClipFps(string clip)
        => _clipFps.TryGetValue(clip, out float fps) ? fps : 0f;

    // FIFA-style locomotion state.
    private Node3D? _sceneRoot;
    private float _speedScale = 1f;
    private float _lean, _roll;
    private float _styleStride = 1f, _styleLean = 1f;
    private System.Numerics.Vector3 _prevVel = System.Numerics.Vector3.Zero;
    private System.Numerics.Vector3 _prevFacing = new(0, 0, 1);
    private float _turnCooldown;

    // Phase 1 blend-space state.
    private float _speed;        // smoothed ground speed (m/s)
    private float _turnRate;     // smoothed yaw rate (rad/s)
    private float _phase;        // 0..1 cycle phase of the current clip
    private bool _hasBall;
    private float _blend;        // 0..1 crossfade progress on clip switch
    private Vector3 _prevPos;
    private float _prevYaw;
    private bool _primed;

    // Phase 1.3 archetype biases.
    private float _archetypeLean = .12f;
    private float _archetypeCadence = 1f;
    private float _archetypeStride = 1f;
    private float _archetypeRoll = .04f;

    // Phase 1.5 look-at / reach state.
    private float _lookYaw;
    private float _lookPitch;
    private float _reach;

    // Phase 1.2 foot-planting IK state.
    private readonly Dictionary<string, BoneData> _bones = new();
    // Latched plant anchors and independent previous corrected poses for velocity measurement.
    /// <summary>Frames a foot was in the clip's plant window, and of those how many it was locked.</summary>
    /// <summary>Whether a foot is locked to its plant anchor this frame (QA, #758 skating breakdown).</summary>
    public bool FootLocked(bool left) => left ? _lockL.Active : _lockR.Active;
    /// <summary>This frame's leg-solve miss (m) per foot: how far the ankle ended from its target (QA).</summary>
    public float AnkleResidual(bool left) => left ? _resL : _resR;
    private float _resL, _resR;
    /// <summary>Where a locked foot's sole is pinned (QA).</summary>
    public Vector3 LockAnchor(bool left) => left ? _lockL.Anchor : _lockR.Anchor;
    public int PlantFrames { get; private set; }
    public int LockedPlantFrames { get; private set; }
    // Diagnostics (reporting only): plant-window frames the lock missed, by clip and by why -
    // "stretch" (body outran the pinned foot), "consumed" (waiting after a stretch release) or
    // "late" (never engaged this window).  Shared across rigs: the gameplay report reads it.
    public static readonly Dictionary<string, int[]> MissedPlantByClip = new();
    public static readonly Dictionary<string, int> PlantFramesByClip = new();
    private static void Bump(Dictionary<string, int> d, string k) => d[k] = d.TryGetValue(k, out int v) ? v + 1 : 1;
    /// <summary>Mean world-space sole speed over every plant-window frame, locked or not (m/s).</summary>
    public float ContractPlantSlide => ContractPlantSlideSamples > 0 ? ContractPlantSlideAccum / ContractPlantSlideSamples : 0f;
    private float ContractPlantSlideAccum;
    private int ContractPlantSlideSamples;
    private struct FootLock
    {
        public bool Active, Consumed, Releasing, HasMeasured, HasContract, Restep;
        public Vector3 Anchor, ReleaseFrom, LastSolved, LastMeasured, LastContract;
        public float ReleaseT;
    }
    private FootLock _lockL, _lockR;
    // Skeleton3D.GetBoneGlobalPose updates only the bones whose pose changed, so the IK
    // reads fresh global poses without ForceUpdateAllBoneTransforms (a full recompute of every
    // bone, which PR 271 called 6+ times per rig per frame).
    /// <summary>Let a locked foot go once the clip's foot is this far (m, ground plane) from the
    /// anchor: past it the leg straightens and the pinned foot lifts.</summary>
    public const float MaxLockStretch = .22f;
    /// <summary>Seconds a released foot takes to ease back onto the clip's foot.</summary>
    public const float LockReleaseTime = .12f;
    /// <summary>A re-planting step (GPU run 5 Dec): when the body outruns a pinned foot inside a
    /// plant window (an idle player drifting or turning on the spot was the worst case, 53% of
    /// its plant frames), the foot takes a short lifted step onto the clip's foot and locks
    /// again, instead of skating on the clip for the rest of the window.</summary>
    public const float RestepTime = .2f, RestepLift = .055f;
    /// <summary>On the move the same catch-up is a quick, low one: a running foot that lifts for a
    /// fifth of a second reads as a hop.  Blended by ground speed between 1 and 3 m/s.</summary>
    public const float RestepTimeMoving = .09f, RestepLiftMoving = .015f;
    private float _groundSpeed;
    private Vector3 _prevPelvisPos;
    private bool _hasPrevPelvisPos;
    private Vector3 _groundNormalL = Vector3.Up;
    private Vector3 _groundNormalR = Vector3.Up;
    private float _lastIkCorrectionL;
    private float _lastIkCorrectionR;
    private float _lastInertialEnergy;
    private Label? _debugLabel;
    private bool _debugOverlayEnabled = !string.IsNullOrEmpty(System.Environment.GetEnvironmentVariable("ARENA_FC_DEBUG_OVERLAY"));

    // Hypermotion-style inertialization (presentation-only).
    private readonly Dictionary<int, Transform3D> _prevBonePoses = new();
    private readonly Dictionary<int, Transform3D> _inertialPrevFramePoses = new();
    private Dictionary<int, Transform3D> _inertialPrev2FramePoses = new();
    private readonly List<(int bone, Vector3 posOff, Quaternion rotOff, Vector3 posVel, Vector3 angVel, float halfLife)> _inertialBones = new();
    private bool _inertialActive;
    private float _inertialTime;
    private float _inertialPrevDt = 1f / 60f;
    private Vector3 _prevPelvisWorld;
    private bool _hasPrevPelvis;

    private sealed class BoneData
    {
        public int Thigh = -1, Shin = -1, Foot = -1, Spine = -1, Neck = -1, Head = -1, UpperArmL = -1, LowerArmL = -1, UpperArmR = -1, LowerArmR = -1;
        public Vector3 ThighRest, ShinRest, FootRest, SpineRest, NeckRest, HeadRest;
        public Vector3 SoleLocal;
        public bool HasSoleGeometry;
        /// <summary>The boot's heel and toe on the underside of the sole, in the foot bone's space.</summary>
        public Vector3 HeelLocal, ToeLocal;
        public bool HasHeelToe;
        public Vector3 UpperArmRestL, LowerArmRestL, UpperArmRestR, LowerArmRestR;
    }

    // Foot travel per 1 s clip cycle, measured from the GLB (metres).  At
    // SpeedScale 1.0 the feet move at this rate, so SpeedScale =
    // ground speed / natural rate keeps foot speed ~= ground speed.
    private static readonly Dictionary<string, float> NaturalRate = new()
    {
        ["soccer_walk"] = 0.74f, ["soccer_jog"] = 1.01f, ["soccer_run"] = 1.01f,
        ["soccer_sprint"] = 1.22f, ["soccer_dribble"] = 0.60f,
        ["soccer_run_ball"] = 0.98f, ["soccer_shield"] = 0.30f,
        ["soccer_turn"] = 0.62f, ["soccer_strafe_l"] = 0.55f,
        ["soccer_strafe_r"] = 0.55f, ["soccer_backpedal"] = 0.58f,
        ["soccer_jockey"] = 0.66f,
    };

    /// <summary>Fastest anyone side-steps or backpedals; past it they turn and run (#758).</summary>
    internal const float SideStepMaxSpeed = 3f;
    /// <summary>The jockey is a short shuffle; a defender moving faster is running (#758: jockeys at 3.6 m/s glided).</summary>
    internal const float JockeyMaxSpeed = 2.2f;
    private bool _runAlongVel;
    private float _yawOff;

    private static Dictionary<string, float>? _strides;
    /// <summary>Ground covered per second of clip at 1x: the clip manifest's GLB-baked stride speed (the one the
    /// motion engine stride-matches with), else the old hand table.  The table read 1/3 of the baked strides, so
    /// players off the motion engine (keepers, fallbacks) cycled their legs ~2-3x too fast for their speed (#758).</summary>
    private static bool StrideFor(string clip, out float stride)
    {
        if (_strides == null)
        {
            _strides = new Dictionary<string, float>();
            try
            {
                const string path = "res://Data/clips/clip_manifest.json";
                if (Godot.FileAccess.FileExists(path))
                    foreach (var m in ClipManifestLoader.Parse(Godot.FileAccess.GetFileAsString(path)))
                        if (m.StrideSpeed > .2f) _strides[m.Id] = m.StrideSpeed;
            }
            catch (Exception e) { GD.PushWarning($"clip strides: {e.Message}"); }
        }
        if (_strides.TryGetValue(clip, out stride)) return true;
        return NaturalRate.TryGetValue(clip, out stride) && stride > 0.01f;
    }

    /// <summary>Fastest a one-shot may play to meet its contact time (#758: traps at 10-14x).</summary>
    internal const float MaxOneShotRate = 1.8f;
    private float _oneShotOffset;

    private static readonly Dictionary<string, float> MaxRate = new()
    {
        ["soccer_walk"] = 2.2f, ["soccer_jog"] = 2.6f, ["soccer_run"] = 2.6f,
        ["soccer_sprint"] = 2.8f, ["soccer_dribble"] = 1.8f,
        ["soccer_run_ball"] = 2.6f, ["soccer_shield"] = 1.2f,
        ["soccer_turn"] = 1.6f, ["soccer_strafe_l"] = 2.3f,             // side-steps and backpedal keep up to
        ["soccer_strafe_r"] = 2.3f, ["soccer_backpedal"] = 2.3f,        // ~2.5 m/s (#758: defenders slid sideways)
        ["soccer_jockey"] = 1.8f,
    };

    private static readonly Dictionary<string, string> FallbackAliases = new()
    {
        ["idle"] = "soccer_idle", ["run"] = "soccer_run", ["kick"] = "soccer_kick_place",
        ["tackle"] = "soccer_tackle", ["slide"] = "soccer_slide_tackle", ["dive"] = "soccer_keeper_dive_left",
        ["catch"] = "soccer_keeper_catch", ["foul"] = "soccer_trip", ["celebrate"] = "soccer_celebrate", ["celebrate_jump"] = "soccer_celebrate_jump",
        ["thigh_control"] = "soccer_thigh_control", ["chest_control"] = "soccer_chest_control", ["volley"] = "soccer_volley",
        ["header"] = "soccer_header",
        ["punch"] = "soccer_punch", ["headbutt"] = "soccer_headbutt", ["knocked_down"] = "soccer_knocked_down",
        ["chip_shot"] = "soccer_chip_shot", ["trivela"] = "soccer_trivela", ["bicycle"] = "soccer_bicycle_kick",
    };

    public bool Load(CharacterSpec spec)
    {
        LoadManifest();
        GD.Print($"[SoccerClipRig] Loading GLB from {GlbPath}, exists={Godot.FileAccess.FileExists(GlbPath)}");
        // The GLB (several realistic identities, ~15 MB) is parsed once and every player's
        // scene generated from the same state.
        if (_gltfState == null)
        {
            _gltfDoc = new GltfDocument();
            var st = new GltfState();
            // #557: at runtime GltfDocument turns every embedded image into an uncompressed texture (about
            // 22 MB of GPU memory per 2K map with mips: 644 MB for one v11.46 player).  Godot's import of the
            // same GLB extracts each image next to it, VRAM-compressed (the committed .import files).  When
            // all of them are there, skip the GLB's own copies and put the imported ones on the materials.
            _imported = ImportedImages(GlbPath);
            if (_imported != null) st.HandleBinaryImageMode = GltfState.HandleBinaryImageModeEnum.DiscardTextures;
            var err = _gltfDoc.AppendFromFile(GlbPath, st);
            if (err != Error.Ok)
            {
                GD.PrintErr($"[SoccerClipRig] AppendFromFile failed: {err}");
                return false;
            }
            _gltfState = st;
            if (_imported != null) UseImportedTextures(st);
        }
        var scene = _gltfDoc!.GenerateScene(_gltfState) as Node3D;
        if (scene == null)
        {
            GD.PrintErr("[SoccerClipRig] GenerateScene returned null");
            return false;
        }
        // Every player is generated from the same GltfState, and Godot keeps generated names unique across
        // generations: the second player's bones come out "Hips_2", the third's "Hips_2_2" ...  The shared clip
        // library (#557) addresses "Skeleton3D:Hips", so all but one player stood in the rest pose.  Give every
        // copy the canonical names back (skin binds too) before it enters the tree.
        CanonicalBoneNames(scene);
        AddChild(scene);
        _sceneRoot = scene;
        int h = 17;
        foreach (char c in (spec.DisplayName ?? "") + (int)spec.Role + spec.Pace.ToString("F2")) h = h * 31 + c;
        _styleStride = 0.93f + (Math.Abs(h) % 100) / 100f * 0.14f;
        _styleLean = 0.8f + (Math.Abs(h / 7) % 100) / 100f * 0.4f;
        Player = FindFirst<AnimationPlayer>(scene);
        Skel = FindFirst<Skeleton3D>(scene);
        var clips = ClipLibrary();
        if (clips != null)
        {
            if (Player == null)
            {
                Player = new AnimationPlayer { Name = "AnimationPlayer" };
                scene.AddChild(Player);                    // root_node ".." = the scene root, as in the clips file
            }
            if (Player.HasAnimationLibrary("")) Player.RemoveAnimationLibrary("");
            Player.AddAnimationLibrary("", clips);
        }
        _meshes.Clear();
        foreach (var n in scene.FindChildren("*", "MeshInstance3D", true, false))
            if (n is MeshInstance3D mi) _meshes.Add(mi);
        Mesh = _meshes.Count > 0 ? _meshes[0] : null;
        if (Player == null || Skel == null || Mesh == null)
        {
            GD.PrintErr($"[SoccerClipRig] Missing nodes: Player={Player != null}, Skel={Skel != null}, Mesh={Mesh != null}");
            return false;
        }
        GD.Print("[SoccerClipRig] GLB loaded OK");
        SetupHd();
        foreach (var name in Player.GetAnimationList())
        {
            var anim = Player.GetAnimation(name);
            if (anim != null)
                anim.LoopMode = _loops.Contains(name)
                    ? Animation.LoopModeEnum.Linear : Animation.LoopModeEnum.None;
        }
        ApplyVariant(spec);
        Tint(spec);
        SetArchetype(spec.Archetype);
        float s = _height > 0.01f ? spec.Height / _height : 1f;
        Scale = new Vector3(s, s, s);
        ApplyBuild(spec);
        CacheBones();
        return true;
    }

    private static readonly System.Text.RegularExpressions.Regex UniqueSuffix = new(@"(_\d+)+$");
    private static HashSet<string>? s_clipBones;

    /// <summary>Bone names the shared clip library animates (the track sub-names), from its first clips.</summary>
    private static HashSet<string> ClipBoneNames()
    {
        if (s_clipBones != null) return s_clipBones;
        var set = new HashSet<string>(StringComparer.Ordinal);
        var lib = ClipLibrary();
        if (lib != null)
            foreach (var name in lib.GetAnimationList().Take(8))
            {
                var a = lib.GetAnimation(name);
                for (int t = 0; t < a.GetTrackCount(); t++)
                {
                    var path = a.TrackGetPath(t);
                    if (path.GetSubNameCount() > 0) set.Add(path.GetSubName(0));
                }
            }
        return s_clipBones = set;
    }

    /// <summary>Renames a generated scene's bones (and its skins' bind names) back to their own names:
    /// "Hips_2_2" -> "Hips" whenever no other bone of that skeleton is called "Hips".  Godot gives every later
    /// GenerateScene copy unique-suffixed bone names; the clips, foot IK, look-at and neck limits all look bones
    /// up by their plain names.  (#767 restored only the bones the first 8 clips animate, so Neck, Face and the
    /// hands stayed "Neck_2_2..." on every player but the first: neck clip motion, look-at and the neck limit
    /// silently skipped them - owner report 12 Dec, head bob.)  Returns how many bones were renamed.</summary>
    public static int CanonicalBoneNames(Node scene)
    {
        int renamed = 0;
        var bones = new HashSet<string>(StringComparer.Ordinal);
        foreach (var n in scene.FindChildren("*", "Skeleton3D", true, false))
        {
            if (n is not Skeleton3D sk) continue;
            var names = new HashSet<string>(StringComparer.Ordinal);
            for (int b = 0; b < sk.GetBoneCount(); b++) names.Add(sk.GetBoneName(b));
            for (int b = 0; b < sk.GetBoneCount(); b++)
            {
                string name = sk.GetBoneName(b);
                string bare = UniqueSuffix.Replace(name, "");
                if (bare == name || bare.Length == 0 || names.Contains(bare)) continue;
                sk.SetBoneName(b, bare);
                names.Remove(name); names.Add(bare);
                renamed++;
            }
            bones.UnionWith(names);
        }
        foreach (var n in scene.FindChildren("*", "MeshInstance3D", true, false))
        {
            if (n is not MeshInstance3D mi || mi.Skin == null) continue;
            var skin = mi.Skin;
            for (int i = 0; i < skin.GetBindCount(); i++)
            {
                string name = skin.GetBindName(i);
                if (string.IsNullOrEmpty(name) || bones.Contains(name)) continue;
                string bare = UniqueSuffix.Replace(name, "");
                if (bare != name && bones.Contains(bare)) skin.SetBindName(i, bare);
            }
        }
        return renamed;
    }

    /// <summary>A real neck and head turn about 70 deg from neutral at most.  Whatever the layers add up to
    /// (clip, look-at, inertialization, face reaction), they are held inside that.</summary>
    public const float MaxNeckHeadTurn = .6f;   // each of neck and head: ~70 deg combined (was 70 each)
    internal void LimitNeckAndHead()
    {
        if (Skel == null) return;
        foreach (var name in new[] { "Neck", "Head" })
        {
            int b = Skel.FindBone(name);
            if (b < 0) continue;
            var rest = Skel.GetBoneRest(b).Basis.GetRotationQuaternion();
            var q = Skel.GetBonePoseRotation(b);
            float ang = rest.AngleTo(q);
            if (ang > MaxNeckHeadTurn) Skel.SetBonePoseRotation(b, rest.Slerp(q, MaxNeckHeadTurn / ang).Normalized());
        }
        // #758 pose audit (13 Dec): a clip's own neck turn plus the look-at could still take the head 92 deg round
        // from the chest (a receive looking over the shoulder).  A neck turns ~80 deg: scale neck and head back.
        int chest = Skel.FindBone("Chest"), head = Skel.FindBone("Head"), neck = Skel.FindBone("Neck");
        if (chest < 0 || head < 0 || neck < 0) return;
        // in the chest's frame (rest rotations are identity): the head's forward under neck x head
        var hz = (Skel.GetBonePoseRotation(neck) * Skel.GetBonePoseRotation(head)) * new Vector3(0, 0, 1);
        float yaw = Mathf.Abs(Mathf.Atan2(hz.X, hz.Z));
        if (yaw > MaxHeadYawFromChest)
        {
            float k = MaxHeadYawFromChest / yaw;
            foreach (int b in new[] { neck, head })
            {
                var rest = Skel.GetBoneRest(b).Basis.GetRotationQuaternion();
                Skel.SetBonePoseRotation(b, rest.Slerp(Skel.GetBonePoseRotation(b), k).Normalized());
            }
        }
    }

    /// <summary>Most the head turns from the chest (neck and head together), rad (~78 deg).</summary>
    public const float MaxHeadYawFromChest = 1.36f;

    private static readonly Dictionary<string, string[]> s_untracked = new(StringComparer.Ordinal);

    /// <summary>Bones a clip does not animate go back to their rest rotation every frame.  Godot drops tracks
    /// that never leave the rest pose (the video-captured clips' Neck and Head), and the look-at, reach, lean and
    /// face reactions are applied on top of the current pose - with nothing resetting those bones they
    /// accumulated frame after frame until heads spun (up to 180 deg, owner report 7 Dec).</summary>
    private void ResetUntrackedBones(string clip)
    {
        if (Skel == null || Player == null || !Player.HasAnimation(clip)) return;
        if (!s_untracked.TryGetValue(clip, out var bones))
        {
            var anim = Player.GetAnimation(clip);
            var list = new List<string>();
            for (int b = 0; b < Skel.GetBoneCount(); b++)
            {
                string name = Skel.GetBoneName(b);
                if (anim.FindTrack(new NodePath("Skeleton3D:" + name), Animation.TrackType.Rotation3D) < 0) list.Add(name);
            }
            s_untracked[clip] = bones = list.ToArray();
        }
        foreach (var name in bones)
        {
            int b = Skel.FindBone(name);
            if (b >= 0) Skel.SetBonePoseRotation(b, Skel.GetBoneRest(b).Basis.GetRotationQuaternion());
        }
    }

    /// <summary>The shared clip library, parsed once from <see cref="ClipsPath"/> (null when the file is absent:
    /// the player model then carries its own clips).</summary>
    public static AnimationLibrary? ClipLibrary()
    {
        if (_clipLibraryTried) return _clipLibrary;
        _clipLibraryTried = true;
        if (!Godot.FileAccess.FileExists(ClipsPath)) return null;
        var doc = new GltfDocument();
        var st = new GltfState();
        if (doc.AppendFromFile(ClipsPath, st) != Error.Ok)
        {
            GD.PrintErr($"[SoccerClipRig] could not read {ClipsPath}");
            return null;
        }
        if (doc.GenerateScene(st) is not Node scene) return null;
        var ap = FindFirst<AnimationPlayer>(scene);
        _clipLibrary = ap != null && ap.HasAnimationLibrary("") ? ap.GetAnimationLibrary("") : null;
        scene.Free();                                       // the library (a Resource) outlives its scene
        GD.Print($"[SoccerClipRig] clip library: {(_clipLibrary?.GetAnimationList().Count ?? 0)} clips from {ClipsPath}");
        return _clipLibrary;
    }

    /// <summary>Body build (gap A7): the identities share one body, so the squad's builds came from height
    /// alone.  Bulk (0.7..1.4) widens the chest and shoulders and thickens the upper arms - a uniform scale
    /// on the bone with its inverse on the children, so heads and hands keep their size and nothing skews.
    /// Clips animate rotations (and the hips' position) only, so the scale persists.</summary>
    public void ApplyBuild(CharacterSpec spec)
    {
        if (Skel == null) return;
        float bulk = Math.Clamp(spec.Bulk, .7f, 1.4f);
        float chest = 1f + (bulk - 1f) * .22f;                       // .93 .. 1.09
        float arm = 1f + (bulk - 1f) * .3f;
        float shoulders = 1f + (spec.ShoulderWidth - 1f) * .25f;
        void Set(string bone, float k)
        {
            int b = FindBoneLoose(Skel, bone);
            if (b >= 0) Skel.SetBonePoseScale(b, new Vector3(k, k, k));
        }
        Set("Chest", chest * shoulders);
        Set("Neck", 1f / (chest * shoulders));
        foreach (var side in new[] { "L", "R" })
        {
            Set(side + "UpperArm", arm / (chest * shoulders));
            Set(side + "Forearm", 1f / arm);
        }
    }

    /// <summary>Resolve common GLTF bone-name variants, including side-prefix names
    /// (LThigh) and side-suffix names (thigh_L), plus Godot duplicate suffixes.</summary>
    // Bone lookups by loose name are cached per skeleton: the inertialization code asks for
    // nine bones every frame on every rig, and an uncached miss scans every bone name twice
    // through Godot interop with string allocations (~8 ms a frame for 22 players).
    private static readonly System.Runtime.CompilerServices.ConditionalWeakTable<Skeleton3D, Dictionary<string, int>> LooseBoneCache = new();

    public static int FindBoneLoose(Skeleton3D skel, string name)
    {
        var cache = LooseBoneCache.GetValue(skel, _ => new Dictionary<string, int>(StringComparer.Ordinal));
        if (cache.TryGetValue(name, out int cached)) return cached;
        int found = FindBoneLooseUncached(skel, name);
        cache[name] = found;
        return found;
    }

    private static int FindBoneLooseUncached(Skeleton3D skel, string name)
    {
        static string Normalize(string value)
            => new string(value.Where(char.IsLetterOrDigit).Select(char.ToLowerInvariant).ToArray());

        // First prefer an exact name: numeric suffixes can be meaningful bone
        // names (spine_01 versus spine_02), not Godot duplicate suffixes.
        int exact = skel.FindBone(name);
        if (exact >= 0) return exact;

        string wanted = Normalize(name);
        string alias = wanted switch
        {
            "spine01" => "spine", "spine02" => "chest", "neck01" => "neck",
            "lowerarml" => "lforearm", "lowerarmr" => "rforearm",
            _ when wanted.EndsWith("l") || wanted.EndsWith("r")
                => wanted[^1] + wanted[..^1],
            _ => wanted
        };
        for (int pass = 0; pass < 2; pass++)
        {
            for (int i = 0; i < skel.GetBoneCount(); i++)
            {
                string actual = skel.GetBoneName(i);
                if (pass == 1)
                {
                    int split = actual.LastIndexOf('_');
                    if (split < 0 || !int.TryParse(actual[(split + 1)..], out _)) continue;
                    actual = actual[..split];
                }
                string normalized = Normalize(actual);
                if (normalized == wanted || normalized == alias) return i;
            }
        }
        return -1;
    }

    private void LoadManifest()
    {
        foreach (var kv in FallbackAliases) _aliases[kv.Key] = kv.Value;
        _materialOrder.AddRange(new[] { "skin", "jersey", "shorts", "socks", "boots", "hair" });
        try
        {
            string text = Godot.FileAccess.GetFileAsString(ManifestPath);
            if (string.IsNullOrEmpty(text)) return;
            using var doc = JsonDocument.Parse(text);
            var root = doc.RootElement;
            if (root.TryGetProperty("action_aliases", out var aliases))
                foreach (var p in aliases.EnumerateObject()) _aliases[p.Name] = p.Value.GetString() ?? p.Name;
            if (root.TryGetProperty("clips", out var clips))
                foreach (var c in clips.EnumerateArray())
                {
                    if (!c.TryGetProperty("name", out var nm)) continue;
                    string clipName = nm.GetString() ?? "";
                    if (c.TryGetProperty("loop", out var loop) && loop.GetBoolean()) _loops.Add(clipName);
                    if (c.TryGetProperty("fps", out var fps) && c.TryGetProperty("frames", out var frames))
                    {
                        float clipFps = Math.Max(1f, fps.GetSingle());
                        _clipFps[clipName] = clipFps;
                        _clipDuration[clipName] = frames.GetSingle() / clipFps;
                    }
                    if (c.TryGetProperty("events", out var ev)
                        && ev.TryGetProperty("ball_contact_frac", out var bc) && bc.ValueKind != JsonValueKind.Null)
                        _contactFrac[clipName] = bc.GetSingle();
                }
            if (root.TryGetProperty("materials", out var mats))
            {
                _materialOrder.Clear();
                foreach (var m in mats.EnumerateArray()) _materialOrder.Add(m.GetString() ?? "");
            }
            if (root.TryGetProperty("stats", out var stats) && stats.TryGetProperty("height_m", out var h))
                _height = h.GetSingle();
            if (_lodParts == null && root.TryGetProperty("lod", out var lod))
            {
                var parts = new Dictionary<string, int[]>();
                if (lod.TryGetProperty("parts", out var lp))
                    foreach (var q in lp.EnumerateObject())
                    {
                        var row = new List<int>();
                        foreach (var x in q.Value.EnumerateArray()) row.Add(x.GetInt32());
                        parts[q.Name] = row.ToArray();
                    }
                var dist = new Dictionary<string, float[]>();
                if (lod.TryGetProperty("distances_m", out var dm))
                    foreach (var q in dm.EnumerateObject())
                    {
                        var d = new List<float>();
                        foreach (var x in q.Value.EnumerateArray()) d.Add(x.GetSingle());
                        dist[q.Name] = d.ToArray();
                    }
                _lodDistances = dist;
                _lodParts = parts;
            }
        }
        catch (Exception) { /* fallback aliases above still cover the core actions */ }
    }

    /// <summary>Which identity prefix ("v0_") a player shows: stable per character Id,
    /// so the same player always has the same face.</summary>
    public static string VariantFor(CharacterSpec spec, IReadOnlyList<string> prefixes)
        => VariantFor(spec, prefixes, null);

    /// <summary>The identity a player wears: deterministic from his name and number (the same face every
    /// launch - the GUID Id changed each run), and, when the identities' skin tones are known, among the
    /// three (a sixth of a bigger squad) whose skin is closest to his SkinTone.</summary>
    public static string VariantFor(CharacterSpec spec, IReadOnlyList<string> prefixes, IReadOnlyDictionary<string, float>? skinLum)
    {
        if (prefixes.Count == 0) return "";
        int h = 7;
        foreach (char c in (spec.Name ?? "") + "#" + spec.Number) h = unchecked(h * 31 + c);
        var pool = prefixes.ToList();
        if (skinLum != null && skinLum.Count == prefixes.Count && prefixes.Count > 3)
        {
            var c = CharacterRig.C(spec.SkinHex);
            float want = .2126f * c.R + .7152f * c.G + .0722f * c.B;
            // #758 (owner, 13 Dec): the three nearest tones were a lottery - the squad's darkest player wore a mid-brown
            // face.  Now only identities within SkinMatchTolerance of the nearest tone are candidates (variety among
            // near tones, never a different complexion)
            // the atlases' luminance runs on its own scale (the palest atlas measures .77, the palette's palest .85):
            // the player's tone is placed on the identities' range first, so the palest player gets the palest faces
            // (not the same balding face every time) and the darkest the darkest
            float pMin = CharacterSpec.SkinPalette.Select(Lum709).Min(), pMax = CharacterSpec.SkinPalette.Select(Lum709).Max();
            float iMin = prefixes.Min(p => skinLum[p]), iMax = prefixes.Max(p => skinLum[p]);
            if (pMax - pMin > .05f && iMax - iMin > .05f)
                want = iMin + (Math.Clamp(want, pMin, pMax) - pMin) / (pMax - pMin) * (iMax - iMin);
            float best = prefixes.Min(p => Math.Abs(skinLum[p] - want));
            pool = prefixes.Where(p => Math.Abs(skinLum[p] - want) <= best + SkinMatchTolerance).OrderBy(p => p, StringComparer.Ordinal).ToList();
        }
        return pool[(int)((uint)h % (uint)pool.Count)];
    }

    // identity -> mean skin luminance (from its skin atlas), measured once
    private static Dictionary<string, float>? _skinLum;

    private Dictionary<string, float>? SkinLuminance(List<string> prefixes)
    {
        if (_skinLum != null && _skinLum.Count == prefixes.Count) return _skinLum;
        var lum = new Dictionary<string, float>();
        foreach (var mi in _meshes)
        {
            string n = mi.Name.ToString();
            string? pre = n.EndsWith("_body") ? IdentityPrefix(n) : null;
            if (pre == null) continue;
            if (SkinToneOf(mi.Mesh?.SurfaceGetMaterial(0) as BaseMaterial3D, useStored: true) is float l) lum[pre] = l;
        }
        _skinLum = lum.Count == prefixes.Count ? lum : null;
        return _skinLum;
    }

    /// <summary>A face's skin tone (mean luminance of the middle of its skin atlas).  The value stored on the skin
    /// material by Sprite Forge (extras.skin_luminance) wins: the tone belongs to the face, not to whatever is painted on
    /// its atlas - a scalp tint (#898) and painted scalp hair cleaned out later moved players onto other faces when
    /// the picker read the pixels (owner, 14 Dec: "fix the reason it happened").  useStored: false measures the pixels
    /// (--dump-skin-lum; faces without a stored tone).</summary>
    public static float? SkinToneOf(BaseMaterial3D? mat, bool useStored)
    {
        if (mat == null) return null;
        if (useStored && StoredSkinTone(mat) is float s) return s;
        var img = mat.AlbedoTexture?.GetImage();
        if (img == null || img.IsEmpty()) return null;
        if (img.IsCompressed()) img.Decompress();
        img.Resize(32, 32, Image.Interpolation.Bilinear);
        float sum = 0; int cnt = 0;
        for (int y = 8; y < 24; y++)
            for (int x = 8; x < 24; x++)
            {
                var c = img.GetPixel(x, y);
                if (c.A < .5f) continue;
                sum += .2126f * c.R + .7152f * c.G + .0722f * c.B; cnt++;
            }
        return cnt > 0 ? sum / cnt : null;
    }

    /// <summary>extras.skin_shading_luminance on a skin material (the shading's own reading of the atlas, stored).</summary>
    public static float? StoredShadingTone(Material mat)
    {
        if (!mat.HasMeta("extras") || mat.GetMeta("extras").VariantType != Variant.Type.Dictionary) return null;
        var ex = mat.GetMeta("extras").AsGodotDictionary();
        return ex.ContainsKey("skin_shading_luminance") ? (float)ex["skin_shading_luminance"].AsDouble() : null;
    }

    /// <summary>extras.skin_luminance on a skin material (Sprite Forge), if any.</summary>
    public static float? StoredSkinTone(Material mat)
    {
        if (!mat.HasMeta("extras") || mat.GetMeta("extras").VariantType != Variant.Type.Dictionary) return null;
        var ex = mat.GetMeta("extras").AsGodotDictionary();
        return ex.ContainsKey("skin_luminance") ? (float)ex["skin_luminance"].AsDouble() : null;
    }

    /// <summary>--dump-skin-lum: every face's measured tone (picker routine) and shading tone, one line each - Sprite
    /// Forge stores them on the skin materials (tools/store_skin_tones.py) so the picks stay exactly as they are.</summary>
    public static void DumpSkinTones()
    {
        var scene = GD.Load<PackedScene>(GlbPath).Instantiate();
        var stack = new Stack<Node>(); stack.Push(scene);
        while (stack.Count > 0)
        {
            var nd = stack.Pop();
            foreach (var ch in nd.GetChildren()) stack.Push(ch);
            if (nd is MeshInstance3D mi && mi.Name.ToString().EndsWith("_body") && IdentityPrefix(mi.Name.ToString()) is string pre
                && mi.Mesh?.SurfaceGetMaterial(0) is BaseMaterial3D m)
                GD.Print($"SKINLUM {pre} {m.ResourceName} {SkinToneOf(m, useStored: false) ?? -1f:R} {AtlasLuminance(m.AlbedoTexture):R}");
        }
        scene.Free();
    }

    /// <summary>"v12_body" -> "v12_": a squad identity's node prefix (v + digits + underscore), else null.
    /// Synthetic people (#736) took the squad past nine identities, so the prefix is no longer three characters.</summary>
    public static string? IdentityPrefix(string node)
    {
        if (node.Length < 3 || node[0] != 'v') return null;
        int i = 1;
        while (i < node.Length && char.IsDigit(node[i])) i++;
        return i > 1 && i < node.Length && node[i] == '_' ? node[..(i + 1)] : null;
    }

    /// <summary>Realistic GLB: show one identity per player (all ship in the file; hidden ones cost nothing).</summary>
    private void ApplyVariant(CharacterSpec spec)
    {
        var prefixes = new List<string>();
        foreach (var mi in _meshes)
        {
            string n = mi.Name.ToString();
            if (IdentityPrefix(n) is string pre && !prefixes.Contains(pre)) prefixes.Add(pre);
        }
        prefixes.Sort((a, b) => int.Parse(a[1..^1]).CompareTo(int.Parse(b[1..^1])));   // v0_ .. v9_, v10_ ..
        string pick = ForceIdentity is string fi && prefixes.Contains(fi) ? fi : VariantFor(spec, prefixes, SkinLuminance(prefixes));
        if (pick == "") return;
        // a face with two haircuts (Sprite Forge "hair" / "hairalt"): each player wears one, stable per player
        bool hasAlt = _meshes.Any(m => m.Name.ToString() == pick + "hairalt");
        bool alt = hasAlt && HairCut.UseAlternate(spec.Name ?? "", spec.Number);
        foreach (var mi in _meshes)
        {
            string n = mi.Name.ToString();
            if (IdentityPrefix(n) is string pre)
                mi.Visible = pre == pick && OptionalLayerShown(n, spec.IsKeeper, spec.IsKeeper || spec.LongSleeves, false)
                             && (!hasAlt || HairCut.PartShown(n[pick.Length..], alt));
        }
        _pick = pick;
        if (System.Environment.GetEnvironmentVariable("ARENA_IDENTITY_DBG") == "1") GD.Print($"IDENTITY {spec.Name}#{spec.Number} skin={spec.SkinHex} -> {pick}{(alt ? " (alternative cut)" : "")}");
        foreach (var mi in _meshes) if (mi.Visible) { Mesh = mi; break; }
        ApplyLods(pick);
    }

    // ---- Levels of detail (Sprite Forge skinlod v11.38, Tools/add_lods.py) ----
    private static Dictionary<string, int[]>? _lodParts;
    private static Dictionary<string, float[]>? _lodDistances;

    /// <summary>Switch distances (m) for the current quality tier: full detail up close and in replays,
    /// then about 45% and 20% of the triangles.</summary>
    public static float[] LodDistances()
    {
        string tier = RenderProfile.Tier switch { RenderTier.Ultra => "ultra", RenderTier.High => "high", _ => "performance" };
        float k = RenderProfile.LodScale ?? 1f;
        if (_lodDistances != null && _lodDistances.TryGetValue(tier, out var d) && d.Length >= 2) return d.Select(x => x * k).ToArray();
        return new[] { 16f * k, 36f * k };
    }

    /// <summary>Visibility ranges on the identity's meshes: each part's base mesh, its _lod1 and _lod2 nodes
    /// hand over at the tier's distances (a part dropped from a level just ends there).</summary>
    private void ApplyLods(string pick)
    {
        if (_lodParts == null || pick == "") return;
        var dist = LodDistances();
        float At(int level) => level <= 0 ? 0f : level - 1 < dist.Length ? dist[level - 1] : float.MaxValue;
        var present = new HashSet<string>(_meshes.Select(m => m.Name.ToString()));
        foreach (var mi in _meshes)
        {
            string n = mi.Name.ToString();
            if (!n.StartsWith(pick)) continue;
            string rest = n[pick.Length..];
            int level = 0;
            int at = rest.LastIndexOf("_lod", StringComparison.Ordinal);
            if (at > 0 && int.TryParse(rest[(at + 4)..], out int k)) { level = k; rest = rest[..at]; }
            if (!_lodParts.TryGetValue(rest, out var row)) continue;
            int next = -1;
            // The next level that this identity actually has a mesh for.  The table says hair has a _lod2, but
            // no identity's GLB carries one: hair_lod1 ended at the second switch and every far-side player's
            // hair vanished (#758: "the head disappears near the touchline").  A level marked dropped (-1)
            // still ends the part there.
            for (int m = level + 1; m <= row.Length; m++)
            {
                if (row[m - 1] < 0) { next = m; break; }
                if (row[m - 1] != 0 && present.Contains($"{pick}{rest}_lod{m}")) { next = m; break; }
            }
            mi.VisibilityRangeBegin = At(level);
            mi.VisibilityRangeBeginMargin = level > 0 ? 1.5f : 0f;
            mi.VisibilityRangeEnd = next > 0 ? At(next) : 0f;          // 0 = no end
            mi.VisibilityRangeEndMargin = next > 0 ? 1.5f : 0f;
        }
        if (!_lodLogged) { _lodLogged = true; GD.Print($"ARENA_FC_LOD tier={RenderProfile.Tier} switch={dist[0]}m/{dist[1]}m parts={_lodParts.Count}"); }
    }
    private static bool _lodLogged;

    /// <summary>Parts of the shown identity that vanish at some camera distance up to 150 m: a level ends
    /// and nothing takes over (dropped levels, -1 in the table, excepted).  Self-test.</summary>
    internal List<string> LodGaps()
    {
        var gaps = new List<string>();
        if (_lodParts == null || _pick == "") return gaps;
        var byPart = new Dictionary<string, List<MeshInstance3D>>();
        foreach (var mi in _meshes)
        {
            string n = mi.Name.ToString();
            if (!n.StartsWith(_pick) || !mi.Visible) continue;
            string rest = n[_pick.Length..];
            int at = rest.LastIndexOf("_lod", StringComparison.Ordinal);
            if (at > 0) rest = rest[..at];
            if (!_lodParts.TryGetValue(rest, out var row) || row.Any(r => r < 0)) continue;
            (byPart.TryGetValue(rest, out var l) ? l : byPart[rest] = new()).Add(mi);
        }
        foreach (var (part, list) in byPart)
            for (float d = 1f; d < 150f; d += 1f)
                if (!list.Any(m => d >= m.VisibilityRangeBegin && (m.VisibilityRangeEnd <= 0f || d < m.VisibilityRangeEnd)))
                { gaps.Add($"{part}@{d:F0}m"); break; }
        return gaps;
    }

    /// <summary>Optional garments (Sprite Forge tailor.keeper_garments / staff_garments): the long-sleeved base
    /// layer, gloves and trousers ride along in every identity, hidden unless the role wears them.</summary>
    private static bool OptionalLayerShown(string node, bool gloves, bool sleeves, bool trousers)
        => node.Contains("_gloves") ? gloves : node.Contains("_sleeves") ? sleeves : !node.Contains("_trousers") || trousers;
    private string _pick = "";

    // ---- Touchline figures (Sprite Forge pitchside v11.39): a role's clothes and a looping clip ----
    /// <summary>Show the identity's optional layers for a pitch-side role (base layer, trousers, gloves).</summary>
    public void Wear(bool sleeves, bool trousers, bool gloves = false)
    {
        foreach (var mi in _meshes)
        {
            string n = mi.Name.ToString();
            if (_pick == "" || !n.StartsWith(_pick)) continue;
            if (n.Contains("_sleeves") || n.Contains("_trousers") || n.Contains("_gloves"))
                mi.Visible = OptionalLayerShown(n, gloves, sleeves, trousers);
        }
    }

    /// <summary>Recolour one non-kit layer of this player (e.g. a sub's sleeves in the team colour under his bib).</summary>
    public void SetLayerColor(string layer, Color c)
    {
        foreach (var mi in _meshes)
        {
            if (mi.Mesh == null) continue;
            for (int i = 0; i < mi.Mesh.GetSurfaceCount(); i++)
                if (mi.GetSurfaceOverrideMaterial(i) is StandardMaterial3D m && m.ResourceName == layer) m.AlbedoColor = c;
        }
    }

    /// <summary>Play a looping clip from `phase` (0..1) at `speed`; no locomotion, no match state.</summary>
    public void PlayLoop(string clip, float phase, float speed = 1f)
    {
        if (Player == null || !Player.HasAnimation(clip)) return;
        var anim = Player.GetAnimation(clip);
        anim.LoopMode = Animation.LoopModeEnum.Linear;
        Player.Play(clip, .3f);
        Player.Seek(phase * anim.Length, true);
        Player.SpeedScale = speed;
        _current = clip;
    }

    /// <summary>Play a one-shot clip once; -> its length in seconds (0 when missing).</summary>
    public float PlayOnce(string clip)
    {
        if (Player == null || !Player.HasAnimation(clip)) return 0f;
        Player.Play(clip, .15f);
        Player.Seek(0, true);
        Player.SpeedScale = 1f;
        _current = clip;
        return (float)Player.GetAnimation(clip).Length;
    }

    /// <summary>World position of the hips (for sitting a figure on a seat).</summary>
    public Vector3 HipsWorld()
    {
        if (Skel == null) return Vector3.Zero;
        int b = FindBoneLoose(Skel, "Hips");
        return b < 0 ? Vector3.Zero : (Skel.GlobalTransform * Skel.GetBoneGlobalPose(b)).Origin;
    }

    /// <summary>Club / character colour for a material name, or null to keep it as authored:
    /// kit slots take the club colours, the hair family the player's hair colour, a flat
    /// sculpt "skin" the skin tone; realistic skin and eye atlases stay natural.</summary>
    public static string? TintHexFor(string layer, CharacterSpec spec)
    {
        switch (layer)
        {
            case "jersey": return spec.KitPrimary;
            case "shorts": return spec.ShortsColor;
            case "socks": return spec.SocksColor;
            case "boots": return spec.BootsColor;
            case "hair": case "beard_shell": case "facial_hair": return spec.HairColor;
            case "skin": return spec.SkinHex;
            case "sleeves": return spec.KitPrimary;      // keeper base layer in the shirt colour
            case "trousers": return spec.ShortsColor;    // staff trousers (pitch-side roles)
            case "gloves": return spec.GlovesColor;
        }
        // beard_vN: Sprite Forge facial hair (sforge.facialhair recipes) - the player's hair colour, like the scalp
        if (layer.StartsWith("hair_") || layer.StartsWith("beard_") || layer.StartsWith("eyebrows_") || layer.StartsWith("eyelashes_")) return spec.HairColor;
        return null;
    }

    // ---- Kit on the Sprite Forge tailor atlas (sforge.tailor / sforge.kitdesign v11.30) ----
    public const string KitDir = "res://Data/textures/kit/";
    private static Shader? _kitShader;
    private static Texture2D? _kitDetail, _kitGlyphs;
    private static readonly Dictionary<string, Texture2D> _kitPatterns = new();
    private const string Glyphs = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ.-' ";

    /// <summary>True when the GLB carries tailored kit (atlas UVs) and the Sprite Forge masks are present.</summary>
    public static bool KitAtlasAvailable => Godot.FileAccess.FileExists(KitDir + "kit_detail.png")
                                            && Godot.FileAccess.FileExists("res://Shaders/kit.gdshader");

    private static Texture2D? KitTex(string file)
    {
        string path = KitDir + file;
        if (!Godot.FileAccess.FileExists(path)) return null;
        return GD.Load<Texture2D>(path);
    }

    /// <summary>The player's name as glyph indices for the shirt (kit_layout.json "glyphs").</summary>
    public static int[] ShirtGlyphs(string name, out int len)
    {
        var g = new int[14];
        string up = (name ?? "").ToUpperInvariant();
        len = Math.Min(up.Length, 14);
        for (int i = 0; i < 14; i++)
        {
            int k = i < len ? Glyphs.IndexOf(up[i]) : -1;
            g[i] = k < 0 ? Glyphs.Length - 1 : k;
        }
        return g;
    }

    /// <summary>One ShaderMaterial for shirt/shorts/socks/boots: every kit surface samples the same atlas.</summary>
    public static ShaderMaterial? KitMaterial(CharacterSpec spec, float wet = 0f)
    {
        if (!KitAtlasAvailable) return null;
        _kitShader ??= GD.Load<Shader>("res://Shaders/kit.gdshader");
        _kitDetail ??= KitTex("kit_detail.png");
        _kitGlyphs ??= KitTex("kit_glyphs.png");
        string style = string.IsNullOrEmpty(spec.KitPattern) ? "plain" : spec.KitPattern;
        if (!_kitPatterns.TryGetValue(style, out var pat))
        {
            pat = KitTex($"kit_pattern_{style}.png") ?? KitTex("kit_pattern_plain.png")!;
            _kitPatterns[style] = pat;
        }
        var m = new ShaderMaterial { Shader = _kitShader };
        m.SetShaderParameter("pattern_tex", pat);
        m.SetShaderParameter("detail_tex", _kitDetail);
        m.SetShaderParameter("glyph_tex", _kitGlyphs);
        var prim = CharacterRig.C(spec.KitPrimary);
        var sec = CharacterRig.C(spec.KitSecondary);
        m.SetShaderParameter("primary", prim);
        m.SetShaderParameter("secondary", sec);
        string trimHex = string.IsNullOrEmpty(spec.KitTrim) ? spec.ShortsColor : spec.KitTrim;
        var trim = CharacterRig.C(trimHex);
        // a trim that vanishes into the shirt reads as no trim: fall back to the secondary
        if (Lum(trim) - Lum(prim) is > -.06f and < .06f) trim = sec;
        m.SetShaderParameter("trim", trim);
        m.SetShaderParameter("shorts", CharacterRig.C(spec.ShortsColor));
        m.SetShaderParameter("socks", CharacterRig.C(spec.SocksColor));
        // clarity (owner, 6 Dec: numbers, feet and boots read in eFootball): a boot the colour of its sock leaves no foot to read (white on white was most of the pitch);
        // under 2:1 contrast the boot goes black, eFootball-style dark-on-white
        var bootCol = CharacterRig.C(spec.BootsColor);
        if (Contrast(bootCol, CharacterRig.C(spec.SocksColor)) < 2f)
            bootCol = Contrast(new Color(.07f, .08f, .1f), CharacterRig.C(spec.SocksColor)) >= 2f ? new Color(.07f, .08f, .1f) : new Color(.96f, .96f, .97f);
        m.SetShaderParameter("boots", bootCol);
        m.SetShaderParameter("boot_detail", Lum(bootCol) > .55f ? new Color(.08f, .09f, .12f) : new Color(.93f, .94f, .96f));
        // clarity (owner, 6 Dec: numbers, feet and boots read in eFootball): the number in whichever colour reads best on the shirt (WCAG contrast; eFootball's backs read
        // at broadcast distance, ours were white on light blue at 1.9:1) - the secondary when it reaches 3:1, so the
        // club's own colours print - outlined in the opposite extreme
        var dark = new Color(.06f, .07f, .1f);
        bool patterned = spec.KitPattern is "stripes" or "hoops" or "halves" or "quarters" or "pinstripes";
        var fill = !patterned && Contrast(sec, prim) >= 3f ? sec
                 : Contrast(Colors.White, prim) >= Contrast(dark, prim) ? Colors.White : dark;
        var edge = Lum(fill) > .5f ? dark : Colors.White;
        m.SetShaderParameter("print_fill", fill);
        m.SetShaderParameter("print_edge", edge);
        m.SetShaderParameter("number", Math.Clamp(spec.Number, 0, 99));   // 0: officials, no number
        var glyphs = ShirtGlyphs(spec.DisplayName, out int len);
        m.SetShaderParameter("name_chars", glyphs);
        m.SetShaderParameter("name_len", len);
        m.SetShaderParameter("wet", wet);
        uint seed = (uint)spec.Number * 31u;
        foreach (char ch in spec.DisplayName ?? "") seed = seed * 131u + ch;
        m.SetShaderParameter("flutter_seed", seed % 1000u / 1000f);
        RenderProfile.ApplyKit(m);
        return m;
    }

    /// <summary>A tailored garment's UVs span the kit atlas panels; the old skin-tight kits used
    /// a small corner of the MakeHuman clothes atlas.  Old GLBs keep the flat tint.</summary>
    private static readonly Dictionary<ulong, bool> _atlasUv = new();
    private static bool HasAtlasUv(MeshInstance3D mi, int surface)
    {
        ulong key = mi.Mesh.GetInstanceId() * 8UL + (ulong)surface;
        if (_atlasUv.TryGetValue(key, out bool known)) return known;
        bool r = AtlasUvScan(mi, surface);
        _atlasUv[key] = r;
        return r;
    }

    private static bool AtlasUvScan(MeshInstance3D mi, int surface)
    {
        var arr = mi.Mesh.SurfaceGetArrays(surface);
        if (arr.Count <= (int)Godot.Mesh.ArrayType.TexUV || arr[(int)Godot.Mesh.ArrayType.TexUV].VariantType == Variant.Type.Nil) return false;
        var uv = arr[(int)Godot.Mesh.ArrayType.TexUV].AsVector2Array();
        float maxU = 0, maxV = 0;
        foreach (var p in uv) { if (p.X > maxU) maxU = p.X; if (p.Y > maxV) maxV = p.Y; }
        return maxU > .55f || maxV > .76f;
    }

    private static float Lum(Color c) => .2126f * c.R + .7152f * c.G + .0722f * c.B;

    /// <summary>WCAG contrast ratio of two sRGB colours (1 .. 21).</summary>
    public static float Contrast(Color a, Color b)
    {
        float la = Lum(a.SrgbToLinear()) + .05f, lb = Lum(b.SrgbToLinear()) + .05f;
        return Math.Max(la, lb) / Math.Min(la, lb);
    }

    private ShaderMaterial? _kit, _kitFar;
    private float _flutter, _flutterSent = -1f;

    // ---- #547: Sprite Forge v11.46 surface maps (sforge.lookmaps), learned once from the GLB's own materials
    private sealed class GarmentMaps { public Texture2D? Normal, Orm, Grey; public Vector4 Xf = new(1, 1, 0, 0); }
    private static readonly Dictionary<string, GarmentMaps> _garmentMaps = new();
    private static readonly string[] Garments = { "jersey", "shorts", "socks", "boots" };

    /// <summary>The garment's normal / ORM / grey detail maps and its atlas transform, read from the imported
    /// material (normal and ORM) and its glTF extras (the grey detail map's KHR_texture_transform, which
    /// Godot's importer doesn't apply).  The grey map sits next to the extracted ORM map.</summary>
    private static void LearnGarmentMaps(string layer, StandardMaterial3D std)
    {
        _garmentMaps.TryGetValue(layer, out var g);
        g ??= new GarmentMaps();
        if (g.Normal == null && std.NormalEnabled && std.NormalTexture != null) g.Normal = std.NormalTexture;
        if (g.Orm == null && std.RoughnessTexture != null) g.Orm = std.RoughnessTexture;
        if (std.HasMeta("extras") && std.GetMeta("extras").VariantType == Variant.Type.Dictionary)
        {
            var ex = std.GetMeta("extras").AsGodotDictionary();
            // the grey detail map is only referenced from the extras: resolve its glTF texture index
            if (g.Grey == null && ex.TryGetValue("kit_detail", out var kd0) && kd0.VariantType == Variant.Type.Dictionary
                && kd0.AsGodotDictionary().TryGetValue("index", out var ti))
                g.Grey = GltfTexture2D((int)ti.AsInt64());
            if (ex.TryGetValue("kit_detail", out var kd) && kd.VariantType == Variant.Type.Dictionary
                && kd.AsGodotDictionary().TryGetValue("KHR_texture_transform", out var tt)
                && tt.VariantType == Variant.Type.Dictionary)
            {
                var t = tt.AsGodotDictionary();
                var sc = t.TryGetValue("scale", out var a) ? a.AsGodotArray() : new Godot.Collections.Array { 1, 1 };
                var of = t.TryGetValue("offset", out var b) ? b.AsGodotArray() : new Godot.Collections.Array { 0, 0 };
                g.Xf = new Vector4((float)sc[0].AsDouble(), (float)sc[1].AsDouble(), (float)of[0].AsDouble(), (float)of[1].AsDouble());
            }
        }
        _garmentMaps[layer] = g;
    }

    // ---- #557: VRAM-compressed textures for the runtime-loaded GLB -------------------------------------
    /// <summary>Imported texture per glTF image index, or null when any is missing (then the GLB's own,
    /// uncompressed copies are used, as before).</summary>
    private static Texture2D?[]? _imported;

    /// <summary>The GLB's JSON chunk (the glTF header), read without loading any of its binary data.</summary>
    public static Godot.Collections.Dictionary? GlbJson(string glbPath)
    {
        using var f = Godot.FileAccess.Open(glbPath, Godot.FileAccess.ModeFlags.Read);
        if (f == null || f.GetLength() < 20) return null;
        f.Seek(12);
        uint len = f.Get32();
        if (f.Get32() != 0x4E4F534A) return null;   // "JSON"
        var text = System.Text.Encoding.UTF8.GetString(f.GetBuffer(len));
        var v = Json.ParseString(text);
        return v.VariantType == Variant.Type.Dictionary ? v.AsGodotDictionary() : null;
    }

    /// <summary>res://Data/models/soccer_player_&lt;image name&gt;.&lt;ext&gt; - where Godot's scene importer extracts a
    /// GLB's images - for every image, or null if one is missing or unnamed.</summary>
    public static Texture2D?[]? ImportedImages(string glbPath)
    {
        var j = GlbJson(glbPath);
        if (j == null || !j.TryGetValue("images", out var imv)) return null;
        string stem = glbPath.Substring(0, glbPath.Length - ".glb".Length) + "_";
        var images = imv.AsGodotArray();
        var paths = new string[images.Count];
        for (int i = 0; i < images.Count; i++)
        {
            var im = images[i].AsGodotDictionary();
            string name = im.TryGetValue("name", out var n) ? n.AsString() : "";
            string mime = im.TryGetValue("mimeType", out var m) ? m.AsString() : "image/png";
            if (name == "") return null;
            paths[i] = stem + name + (mime == "image/jpeg" ? ".jpg" : ".png");
            if (!ResourceLoader.Exists(paths[i])) return null;
        }
        var tex = new Texture2D?[images.Count];
        for (int i = 0; i < paths.Length; i++)
        {
            // an import file without its imported data (a fresh checkout mid-import) loads as null:
            // then use the GLB's own copies for everything rather than leave a material bare
            tex[i] = ResourceLoader.Load<Texture2D>(paths[i], null, ResourceLoader.CacheMode.Reuse);
            if (tex[i] == null) return null;
        }
        _importedJson = j;
        return tex;
    }
    private static Godot.Collections.Dictionary? _importedJson;

    private static Texture2D? ImportedTexture(Godot.Collections.Dictionary texRef)
    {
        if (_imported == null || _importedJson == null || !texRef.TryGetValue("index", out var ti)) return null;
        var texs = _importedJson["textures"].AsGodotArray();
        int t = (int)ti.AsInt64();
        if (t < 0 || t >= texs.Count) return null;
        var td = texs[t].AsGodotDictionary();
        int src = td.TryGetValue("source", out var sv) ? (int)sv.AsInt64() : -1;
        return src >= 0 && src < _imported.Length ? _imported[src] : null;
    }

    /// <summary>Puts the imported (VRAM-compressed) textures on the GLB's materials the way Godot's glTF
    /// importer would: base colour, normal, and the metallic-roughness / occlusion (ORM) channels.</summary>
    private static void UseImportedTextures(GltfState st)
    {
        var mats = st.GetMaterials();
        var jm = _importedJson!.TryGetValue("materials", out var mv) ? mv.AsGodotArray() : new Godot.Collections.Array();
        for (int i = 0; i < mats.Count && i < jm.Count; i++)
        {
            if (mats[i] is not BaseMaterial3D mat) continue;
            var m = jm[i].AsGodotDictionary();
            if (m.TryGetValue("pbrMetallicRoughness", out var pv))
            {
                var pbr = pv.AsGodotDictionary();
                if (pbr.TryGetValue("baseColorTexture", out var bc) && ImportedTexture(bc.AsGodotDictionary()) is { } alb)
                    mat.AlbedoTexture = alb;
                if (pbr.TryGetValue("metallicRoughnessTexture", out var mr) && ImportedTexture(mr.AsGodotDictionary()) is { } orm)
                {
                    mat.RoughnessTexture = orm;
                    mat.RoughnessTextureChannel = BaseMaterial3D.TextureChannel.Green;
                    mat.MetallicTexture = orm;
                    mat.MetallicTextureChannel = BaseMaterial3D.TextureChannel.Blue;
                }
            }
            if (m.TryGetValue("normalTexture", out var nv) && ImportedTexture(nv.AsGodotDictionary()) is { } nrm)
            {
                mat.NormalEnabled = true;
                mat.NormalTexture = nrm;
                var nd = nv.AsGodotDictionary();
                if (nd.TryGetValue("scale", out var sc)) mat.NormalScale = (float)sc.AsDouble();
            }
            if (m.TryGetValue("occlusionTexture", out var ov) && ImportedTexture(ov.AsGodotDictionary()) is { } ao)
            {
                mat.AOEnabled = true;
                mat.AOTexture = ao;
                mat.AOTextureChannel = BaseMaterial3D.TextureChannel.Red;
            }
        }
    }

    /// <summary>True when the player textures are the imported, VRAM-compressed ones (QA).</summary>
    public static bool UsingImportedTextures => _imported != null;

    /// <summary>A glTF texture index of the loaded GLB as a Godot texture (shared, as the state's images are).</summary>
    private static Texture2D? GltfTexture2D(int texIndex)
    {
        if (_imported != null)
            return ImportedTexture(new Godot.Collections.Dictionary { ["index"] = texIndex });
        if (_gltfState == null) return null;
        var texs = _gltfState.GetTextures();
        if (texIndex < 0 || texIndex >= texs.Count) return null;
        int src = texs[texIndex].SrcImage;
        var imgs = _gltfState.GetImages();
        return src >= 0 && src < imgs.Count ? imgs[src] : null;
    }

    /// <summary>True when every garment has its maps (GLBs before v11.46 have none: the kit stays as it was).</summary>
    public static bool GarmentMapsReady
    {
        get
        {
            foreach (var n in Garments)
                if (!_garmentMaps.TryGetValue(n, out var g) || g.Orm == null || g.Grey == null) return false;
            return true;
        }
    }

    /// <summary>Which maps each garment has (QA).</summary>
    public static string GarmentMapsReport()
        => string.Join(" ", Garments.Select(n => _garmentMaps.TryGetValue(n, out var g)
            ? $"{n}:{(g.Normal != null ? "N" : "-")}{(g.Orm != null ? "O" : "-")}{(g.Grey != null ? "G" : "-")}" : n + ":none"));

    /// <summary>The atlas transform learned for a garment (scale.xy, offset.xy); identity when none.</summary>
    public static Vector4 GarmentTransform(string garment)
        => _garmentMaps.TryGetValue(garment, out var g) ? g.Xf : new Vector4(1, 1, 0, 0);

    /// <summary>Hands the learned maps to a kit material.  The far copy (LOD2) keeps the ORM and grey maps but no
    /// normal maps, as the GLB's own LOD2 materials do.</summary>
    public static void ApplyGarmentMaps(ShaderMaterial m, bool far)
    {
        bool ok = GarmentMapsReady;
        m.SetShaderParameter("use_maps", ok);
        if (!ok) return;
        bool normals = !far;
        foreach (var n in Garments)
        {
            var g = _garmentMaps[n];
            if (g.Normal == null) normals = false;
            m.SetShaderParameter(n + "_normal", g.Normal);
            m.SetShaderParameter(n + "_orm", g.Orm);
            m.SetShaderParameter(n + "_grey", g.Grey);
            m.SetShaderParameter(n + "_xf", g.Xf);
        }
        m.SetShaderParameter("use_normal_maps", normals);
    }

    /// <summary>Sets a kit shader parameter on the near and the far (LOD2) kit material.</summary>
    public void SetKitParam(string name, Variant value)
    {
        _kit?.SetShaderParameter(name, value);
        _kitFar?.SetShaderParameter(name, value);
    }

    /// <summary>Sleeve and shorts hems ripple with the player's speed (kit.gdshader, tailor flutter weights).</summary>
    private void UpdateFlutter(float speed, float dt)
    {
        if (_kit == null) return;
        _flutter += (Math.Clamp(speed / 8f, 0f, 1f) - _flutter) * Math.Min(1f, dt * 3f);
        if (Math.Abs(_flutter - _flutterSent) < .03f) return;
        _flutterSent = _flutter;
        _kit.SetShaderParameter("flutter_speed", _flutter);
        _kitFar?.SetShaderParameter("flutter_speed", _flutter);
    }
    /// <summary>The live kit material (weather / dirt are set on it during a match).</summary>
    public ShaderMaterial? KitShader => _kit;

    /// <summary>Retint the GLB materials from the character spec (per club), by material name.</summary>
    public void Tint(CharacterSpec spec)
    {
        _kit = KitMaterial(spec);
        _kitFar = null;
        // learn the v11.46 garment maps from the GLB's own materials before handing out the kit
        foreach (var mi in _meshes)
        {
            if (mi.Mesh == null) continue;
            for (int i = 0; i < mi.Mesh.GetSurfaceCount(); i++)
                if (mi.Mesh.SurfaceGetMaterial(i) is StandardMaterial3D o && Array.IndexOf(Garments, o.ResourceName) >= 0)
                    LearnGarmentMaps(o.ResourceName, o);
        }
        if (_kit != null)
        {
            ApplyGarmentMaps(_kit, far: false);
            _kitFar = (ShaderMaterial)_kit.Duplicate();
            ApplyGarmentMaps(_kitFar, far: true);
        }
        foreach (var mi in _meshes)
        {
            if (mi.Mesh == null) continue;
            for (int i = 0; i < mi.Mesh.GetSurfaceCount(); i++)
            {
                var src = mi.GetSurfaceOverrideMaterial(i) ?? mi.Mesh.SurfaceGetMaterial(i);
                if (src is not BaseMaterial3D && src is not ShaderMaterial) continue;
                string layer = src.ResourceName ?? "";
                if (layer == "" && _materialOrder.Count > i) layer = _materialOrder[i];
                if (_kit != null && layer is "jersey" or "shorts" or "socks" or "boots" && HasAtlasUv(mi, i))
                {
                    // LOD2 copies carry the same material name without a normal map (extras.lod2_of)
                    bool far = mi.Mesh.SurfaceGetMaterial(i) is StandardMaterial3D o2 && IsFarCopy(o2);
                    mi.SetSurfaceOverrideMaterial(i, far && _kitFar != null ? _kitFar : _kit);
                    continue;
                }
                if (src is not StandardMaterial3D std) continue;
                if (layer == "" && _materialOrder.Count > i) layer = _materialOrder[i];   // older sculpt GLBs
                if (CloseUpShading(mi, i, std, layer, TintHexFor(layer, spec))) continue;
                string? hex = TintHexFor(layer, spec);
                if (hex == null) continue;
                var mat = (StandardMaterial3D)std.Duplicate();
                mat.AlbedoColor = CharacterRig.C(hex);
                bool kit = layer is "jersey" or "shorts" or "socks";
                mat.Roughness = layer is "boots" ? .34f : kit ? .68f : mat.Roughness;
                mat.MetallicSpecular = .38f;
                mat.RimEnabled = kit;                     // (not skin: a halo round the head, #758)
                mat.Rim = .22f;
                mat.RimTint = .30f;
                if (kit || layer is "skin" or "boots") mat.CullMode = BaseMaterial3D.CullModeEnum.Disabled;
                mi.SetSurfaceOverrideMaterial(i, mat);
            }
        }
    }

    // ---- Close-up shading (Sprite Forge sforge.skinshade v11.36) ----------------------------------------
    private static Texture2D? _skinDetailN, _skinDetailR;
    private static readonly Dictionary<string, StandardMaterial3D> _shaded = new();

    /// <summary>Skin, hair, eyes, lashes and beards of the realistic identities: pore detail and subsurface
    /// scattering on skin, anisotropic alpha-to-coverage hair, a wet catch-light in the eyes.  Shared per
    /// source material (identities are reused across the squad).  Subsurface / anisotropy / clearcoat
    /// need Forward+; on the GL renderer the same materials just stay simpler.</summary>
    private static bool CloseUpShading(MeshInstance3D mi, int surface, StandardMaterial3D std, string layer, string? tint)
    {
        string kind = layer.StartsWith("skin_") ? "skin" : layer.StartsWith("hair_") ? "hair"
            : layer.StartsWith("eyes_") ? "eyes" : layer.StartsWith("eyelashes") ? "lashes"
            : layer is "beard_shell" or "facial_hair" || layer.StartsWith("beard_") || layer.StartsWith("eyebrows") ? "beard" : "";
        if (kind == "") return false;
        // shared per source material and tint (hair cards are grey, coloured with each player's hair colour)
        string key = std.GetInstanceId() + "|" + (tint ?? "");
        if (!_shaded.TryGetValue(key, out var mat))
        {
            mat = (StandardMaterial3D)std.Duplicate();
            if (tint != null) mat.AlbedoColor = CharacterRig.C(tint);
            bool fp = RenderProfile.ForwardPlus;
            switch (kind)
            {
                case "skin":
                    mat.Roughness = .52f;
                    mat.MetallicSpecular = .35f;
                    // no rim light on skin (owner, 12 Dec: "a glow around the head of the player"): Godot's rim adds a
                    // lit fresnel band all round the silhouette, a halo round faces against the stands; skin keeps
                    // its sheen from specular and subsurface
                    mat.RimEnabled = false;
                    // #547: a v11.46 identity carries its own band-limited 2K normal map (pores >= 3 px), so the
                    // tiling 4 cm pore tile - the per-pixel skin speckle at match distance - is only the fallback
                    // for older GLBs.  LOD2 copies (no normal map, extras.lod2_of) get no pores at all.
                    bool ownNormal = std.NormalEnabled && std.NormalTexture != null;
                    if (ownNormal) mat.NormalScale = .8f;
                    // Godot multiplies the roughness value by the map: with the v11.46 ORM (~.52 already) a
                    // value of .52 made the skin read as wet plastic (.27)
                    if (std.RoughnessTexture != null) mat.Roughness = 1f;
                    _skinDetailN ??= LoadTex("res://Data/textures/skin/skin_detail_normal.png");
                    if (_skinDetailN != null && !ownNormal && !IsFarCopy(std))
                    {
                        // pores: a 4 cm tile projected triplanar in the body's own space (UV2), independent
                        // of the 1-2k colour atlas on UV1
                        mat.DetailEnabled = true;
                        mat.DetailNormal = _skinDetailN;
                        mat.DetailUVLayer = BaseMaterial3D.DetailUV.UV2;
                        mat.UV2Triplanar = true;
                        mat.UV2Scale = new Vector3(25f, 25f, 25f);
                        // the detail layer is a normal map only: multiply leaves the colour atlas untouched
                        mat.DetailBlendMode = BaseMaterial3D.BlendModeEnum.Mul;
                    }
                    // natural skin in sun (#735; owner, 6 Dec: compare fair with fair): fair skin rendered ~1.7x
                    // brighter than eFootball's and FC 25's fair players at the same grass brightness. A knee on the
                    // atlas' own luminance compresses only what is above it - darker skin is left as it is
                    if (fp && RenderProfile.SkinCompression is (float knee, float slope) && slope < 1f && std.AlbedoTexture?.GetImage() is Image sk && !sk.IsEmpty())
                    {
                        if (sk.IsCompressed()) sk.Decompress();
                        sk.Resize(32, 32, Image.Interpolation.Bilinear);
                        float sum = 0; int cnt = 0;
                        for (int y = 8; y < 24; y++)
                            for (int x = 8; x < 24; x++) { var c = sk.GetPixel(x, y); sum += .2126f * c.R + .7152f * c.G + .0722f * c.B; cnt++; }
                        float lum = sum / Math.Max(cnt, 1);
                        // a scale, not a knee: fair skins all come down by the same factor, so a paler player stays
                        // paler than his team-mate (owner, 6 Dec: "some white players will be whiter than others");
                        // it fades in over [knee - .1, knee + .05] so brown and black skin are left as they are
                        float ramp = Math.Clamp((lum - (knee - .1f)) / .15f, 0f, 1f);
                        ramp = ramp * ramp * (3f - 2f * ramp);
                        float f = 1f - (1f - slope) * ramp;
                        if (f < .999f) mat.AlbedoColor = mat.AlbedoColor * new Color(f, f, f, 1f);
                    }
                    // owner, 13 Dec ("the skin of the black player does not look natural"): a broad, dim highlight on
                    // dark skin reads as a grey film (ashy).  Real deep skin has a tighter, brighter sheen on the forehead,
                    // nose and cheekbones and a warm red-brown glow under it: darker tones get a smoother surface and a
                    // stronger, warmer scatter (SkinToneShading)
                    var (roughMul, spec, sss) = SkinToneShading(StoredShadingTone(std) ?? AtlasLuminance(std.AlbedoTexture));
                    mat.Roughness *= roughMul;
                    mat.MetallicSpecular = spec * (RenderProfile.SkinSpecScale ?? 1f);
                    if (fp && RenderProfile.Tier >= RenderTier.High && !RenderProfile.NoSss)
                    {
                        mat.SubsurfScatterEnabled = true;
                        mat.SubsurfScatterStrength = sss;
                        mat.SubsurfScatterSkinMode = true;
                    }
                    break;
                case "hair":
                case "beard":
                    mat.Roughness = kind == "hair" ? .38f : .55f;
                    mat.MetallicSpecular = .5f;
                    // owner, 14 Dec (GPU face clip): close-cropped hair glittered with white sun glints.  Short hair is
                    // matte; long groomed cards keep their sheen.  The crops are Sprite Forge hair shells now
                    // (sforge.hairshell: one textured layer over the scalp - the cards read as ragged flakes)
                    bool shell = IsShortHairShell(layer);
                    if (shell) { mat.Roughness = .75f; mat.MetallicSpecular = .2f; }
                    // the painted beard shells lie flat on the jaw and mirrored the sky the same way (a blue-grey beard on
                    // deep skin, A40 14 Dec): beards are matte too
                    if (kind == "beard") { mat.Roughness = BeardRoughness; mat.MetallicSpecular = BeardSpecular; }
                    // alpha-to-coverage strands: smooth with 4 MSAA samples (High, desktop GL - RenderProfile), and
                    // TAA on Ultra.  (Blending the cards instead lost the strands into a glossy helmet, #547.)
                    mat.Transparency = BaseMaterial3D.TransparencyEnum.AlphaScissor;
                    mat.AlphaScissorThreshold = kind == "hair" ? .45f : .35f;
                    mat.AlphaAntialiasingMode = BaseMaterial3D.AlphaAntiAliasing.AlphaToCoverage;
                    mat.CullMode = BaseMaterial3D.CullModeEnum.Disabled;
                    // Sprite Forge facial hair (beard_vN) lies on the skin: blended, so stubble is a soft shadow of fine
                    // dots and a beard's edge feathers (owner, 14 Dec: alpha-tested stubble read as specks of dirt)
                    // Sprite Forge short-hair shells: blended over a depth pre-pass - solid hair stays solid and sorted,
                    // the fade and hairline blend smoothly (owner, 14 Dec: choppy hairline, abrupt fade)
                    if (shell)
                    {
                        mat.Transparency = ShortHairTransparency;
                        mat.AlphaAntialiasingMode = BaseMaterial3D.AlphaAntiAliasing.Off;
                        mat.CullMode = BaseMaterial3D.CullModeEnum.Back;
                    }
                    if (IsFacialHairLayer(layer))
                    {
                        mat.Transparency = BaseMaterial3D.TransparencyEnum.Alpha;
                        mat.AlphaAntialiasingMode = BaseMaterial3D.AlphaAntiAliasing.Off;
                        mat.CullMode = BaseMaterial3D.CullModeEnum.Back;
                    }
                    // anisotropic highlights run along the cards' strands; a shell's UV runs round the crown, so none
                    if (fp && !shell) { mat.AnisotropyEnabled = true; mat.Anisotropy = kind == "hair" ? .6f : .3f; }
                    break;
                case "eyes":
                    // owner, 13 Dec (face close-up: a staring, glowing look): the whites were drawn at full brightness
                    // with a blue cast (it once kept the broadcast grade from reddening brown irises) and a mirror
                    // specular, so they glowed out of the face - grey-blue irises, white-hot sclera.  A real eye white
                    // sits in the lids' shadow: a neutral 0.78, brown irises left brown, one wet catch-light (clearcoat)
                    mat.AlbedoColor = new Color(EyeWhite, EyeWhite, EyeWhite);
                    // owner, 14 Dec (A40 faces): brown irises read blue-grey - a mirror coat reflected the sky over the
                    // whole iris.  A dimmer, slightly soft coat keeps one catch-light and lets the iris colour through
                    mat.Roughness = .25f;
                    mat.MetallicSpecular = EyeSpecular;
                    if (fp) { mat.ClearcoatEnabled = true; mat.Clearcoat = EyeClearcoat; mat.ClearcoatRoughness = .08f; }
                    break;
                case "lashes":
                    // owner, 14 Dec ("brown eyes read blue"): the irises were brown - the lower lash strip lies almost
                    // flat under the eye and its default specular mirrored the sky, a blue-grey rim that made every eye
                    // read pale blue.  Lashes are matte
                    mat.Roughness = LashRoughness;
                    mat.MetallicSpecular = LashSpecular;
                    mat.Transparency = BaseMaterial3D.TransparencyEnum.AlphaScissor;
                    mat.AlphaScissorThreshold = .4f;
                    // #547: hard-cut lashes were the jagged black outline round the eyes
                    mat.AlphaAntialiasingMode = BaseMaterial3D.AlphaAntiAliasing.AlphaToCoverage;
                    mat.CullMode = BaseMaterial3D.CullModeEnum.Disabled;
                    break;
            }
            _shaded[key] = mat;
        }
        mi.SetSurfaceOverrideMaterial(surface, mat);
        return true;
    }

    private static float Lum709(string hex) { var c = CharacterRig.C(hex); return .2126f * c.R + .7152f * c.G + .0722f * c.B; }

    /// <summary>How much further (atlas luminance) than the nearest identity's skin a candidate may be (#758).</summary>
    public const float SkinMatchTolerance = .1f;

    /// <summary>QA (--rigshot-identity v5_): every rig wears this identity (face and skin checks per identity).</summary>
    public static string? ForceIdentity;

    /// <summary>A short cut drawn as a Sprite Forge hair shell (hair_shell_v4 buzz, _v5/_v16 coils, _v14 crop):
    /// shaded matte, no anisotropy.</summary>
    public static bool IsShortHairShell(string layer) => layer.StartsWith("hair_shell_");

    /// <summary>How the short-hair shells are drawn: blended over a depth pre-pass.</summary>
    public const BaseMaterial3D.TransparencyEnum ShortHairTransparency = BaseMaterial3D.TransparencyEnum.AlphaDepthPrePass;

    /// <summary>A Sprite Forge facial-hair layer (sforge.facialhair: beard_v1, beard_v14 ...), drawn blended on the skin;
    /// not the old painted "beard_shell".</summary>
    public static bool IsFacialHairLayer(string layer) => layer.StartsWith("beard_") && layer != "beard_shell";

    /// <summary>Eyelash roughness and specular: matte, so the flat lower lash strip does not mirror the sky.</summary>
    public const float LashRoughness = .9f, LashSpecular = .05f;

    /// <summary>Beard and brow roughness and specular: matte (a glossy beard mirrored the sky blue-grey).</summary>
    public const float BeardRoughness = .85f, BeardSpecular = .1f;

    /// <summary>Eye specular and clear-coat strength: a catch-light without mirroring the sky over the iris.</summary>
    public const float EyeSpecular = .3f, EyeClearcoat = .35f;

    /// <summary>Eye-white brightness (albedo multiplier) - in the lids' shadow, not white-hot.</summary>
    public const float EyeWhite = .78f;

    /// <summary>(roughness multiplier, specular, subsurface strength) for a skin atlas of mean luminance
    /// <paramref name="lum"/>: fair skin (1, .21, .28) - the sky's reflection at .35 laid a white-grey film on fair
    /// faces (A40 face check, 13 Dec); deep skin (lum .23) a little smoother and warmer (.9, .38, .42), blended in between.</summary>
    public static (float roughMul, float spec, float sss) SkinToneShading(float lum)
    {
        float t = Mathf.SmoothStep(.5f, .25f, lum);      // 0 fair .. 1 deep
        // deep end (owner, 14 Dec: deep skin read slightly plastic on the A40 - forehead and nose too glossy):
        // roughness x.9 and specular .38, was x.78 / .5
        return (Mathf.Lerp(1f, .9f, t), Mathf.Lerp(.21f, .38f, t), Mathf.Lerp(.28f, .42f, t));
    }

    private static readonly Dictionary<ulong, float> _atlasLum = new();
    /// <summary>Mean luminance of the middle of a colour atlas (cached per texture); .6 when unreadable.</summary>
    private static float AtlasLuminance(Texture2D? tex)
    {
        if (tex == null) return .6f;
        if (_atlasLum.TryGetValue(tex.GetInstanceId(), out float l)) return l;
        float lum = .6f;
        if (tex.GetImage() is Image sk && !sk.IsEmpty())
        {
            if (sk.IsCompressed()) sk.Decompress();
            sk.Resize(32, 32, Image.Interpolation.Bilinear);
            float sum = 0; int cnt = 0;
            for (int y = 8; y < 24; y++)
                for (int x = 8; x < 24; x++) { var c = sk.GetPixel(x, y); sum += Lum(c); cnt++; }
            lum = sum / Math.Max(cnt, 1);
        }
        _atlasLum[tex.GetInstanceId()] = lum;
        return lum;
    }

    /// <summary>A GLB LOD2 material: extras.lod2_of set, no normal map.</summary>
    private static bool IsFarCopy(StandardMaterial3D m)
        => !m.NormalEnabled && m.HasMeta("extras") && m.GetMeta("extras").VariantType == Variant.Type.Dictionary
           && m.GetMeta("extras").AsGodotDictionary().ContainsKey("lod2_of");

    private static Texture2D? LoadTex(string path)
        => ResourceLoader.Exists(path) ? GD.Load<Texture2D>(path) : null;

    /// <summary>Set the player's movement archetype (Phase 1.3).</summary>
    public void SetArchetype(Archetype archetype)
    {
        switch (archetype)
        {
            case Archetype.Explosive:
                _archetypeLean = .16f; _archetypeCadence = 1.12f;
                _archetypeStride = .92f; _archetypeRoll = .05f;
                break;
            case Archetype.Lengthy:
                _archetypeLean = .10f; _archetypeCadence = .88f;
                _archetypeStride = 1.14f; _archetypeRoll = .03f;
                break;
            default: // Controlled
                _archetypeLean = .12f; _archetypeCadence = 1f;
                _archetypeStride = 1f; _archetypeRoll = .04f;
                break;
        }
    }

    /// <summary>Drive the clip player from one match-engine player state.
    /// Phase 1: blend space (speed x turnRate x ballState), phase sync on
    /// clip switch, foot-planting IK, look-at/reach, archetype biases.
    /// Phase 0.1: one-shot clips are speed-matched so the ball_contact frame
    /// lands at the sim's contact time.</summary>
    public void Update(PlayerState p, float dt)
    {
        if (Player == null) return;
        // #758 (12 Dec): a match-driven rig advances its AnimationPlayer itself, inside this update and before the
        // foot lock, IK, look-at and lean are layered on.  Left in Godot's idle step, the player advanced *after*
        // this physics-tick update and wrote the raw clip over every bone just before drawing: the drawn feet were up
        // to 25 cm from where the lock had pinned them, and lean, gaze and IK mostly never reached the screen.
        if (Player.CallbackModeProcess != AnimationMixer.AnimationCallbackModeProcess.Manual)
            Player.CallbackModeProcess = AnimationMixer.AnimationCallbackModeProcess.Manual;
        if (_reachAge++ > 0) _reachW = 0f;   // a reach set before the last update and not renewed lapses
        // Paused: freeze animation playback so players don't run on the spot.
        if (dt <= 0f)
        {
            Player.SpeedScale = 0f;
            return;
        }
        // (The foot IK now writes pose rotations, not global-pose overrides, so there is no
        // override to clear before the new authored pose is read.)
        Player.SpeedScale = _speedScale;
        float speed = Mx.Flat(p.Vel).Length();
        bool hasBall = p.Dribbling || p.Shielding;

        // Track measured speed + turn rate for the blend space.
        var worldPos = new Vector3(p.Pos.X, p.Pos.Y, p.Pos.Z);
        float yaw = Mathf.Atan2(-p.Facing.X, -p.Facing.Z);
        if (!_primed) { _prevPos = worldPos; _prevYaw = yaw; _primed = true; _speed = speed; }
        float measured = speed > 0f ? speed : (worldPos - _prevPos).Length() / Mathf.Max(dt, 1e-4f);
        _speed = Mathf.Lerp(_speed, measured, .25f);
        float dyaw = Mathf.AngleDifference(yaw, _prevYaw);
        _turnRate = Mathf.Lerp(_turnRate, dyaw / Mathf.Max(dt, 1e-4f), .2f);
        _prevPos = worldPos; _prevYaw = yaw;
        _hasBall = hasBall;

        // One-shots (actions) take priority over locomotion.
        string clip = SelectClip(p, speed, out bool oneShot);
        _runAlongVel = false;
        bool motionDriven = _motionState != null && _motionState.RenderClipId.Length > 0;
        // An engine one-shot with its own clip (foul -> trip, catch, parry, header,
        // throw-in ...) wins over plain locomotion: the motion engine has no intent
        // for these and used to keep the player running through them.
        if (motionDriven && p.ActionTimer > 0f && _aliases.TryGetValue(p.Action, out var own)
            && (_motionState!.LastIntent is PlayerIntent.Move or PlayerIntent.Sprint
                // A dedicated action the motion engine is not already playing (no
                // feature table loaded): play its own clip directly.
                || (Dedicated(p.Action) && _motionState.RenderClipId != own)))
            motionDriven = false;
        if (motionDriven)
        {
            clip = _motionState!.RenderClipId;
            oneShot = _motionState.LastIntent is PlayerIntent.Pass or PlayerIntent.ThroughBall
                or PlayerIntent.Shoot or PlayerIntent.Trap or PlayerIntent.Tackle
                or PlayerIntent.Dive or PlayerIntent.Celebrate or PlayerIntent.Cut;
        }
        // #758 "sliding": nobody side-steps at 3+ m/s - the feet can't keep up (they covered 40-60% of the
        // ground).  Past that a player or official turns his hips and runs, head still on the play.
        if (!oneShot && ((speed >= SideStepMaxSpeed && (clip.Contains("strafe") || clip.Contains("backpedal")))
                         || (speed >= JockeyMaxSpeed && clip.Contains("jockey"))))
        {
            motionDriven = false;
            clip = SelectLocomotion(p, speed);
        }
        if (p.IsKeeper && !oneShot && p.ActionTimer <= 0f)
        {
            string k = KeeperStance(p, speed);
            if (k.Length > 0 && Player.HasAnimation(k)) { clip = k; motionDriven = false; }
        }
        if (!Player.HasAnimation(clip)) { motionDriven = false; clip = SelectClip(p, speed, out oneShot); }
        if (!Player.HasAnimation(clip)) clip = "soccer_idle";
        if (!motionDriven && oneShot && _oneShotDone)
        {
            clip = SelectLocomotion(p, speed);
            oneShot = false;
        }
        bool justStarted = false;
        bool changedClip = false;
        if (clip != _current)
        {
            CaptureInertialOldPoses();
            // Locomotion clips inherit cycle phase; one-shots must begin at frame zero.
            float startPhase = motionDriven ? _motionState!.RenderPhase : oneShot ? 0f : _phase;
            Player.Play(clip, oneShot ? .08f : .12f);
            Player.Seek(startPhase * Player.GetAnimation(clip).Length, true);
            _current = clip;
            changedClip = true;
            _oneShotDone = false;
            _blend = 0f;
            justStarted = true;
            CaptureInertialTransition();
        }
        _blend = Mathf.Min(_blend + dt / .18f, 1f);
        if (oneShot && !Player.IsPlaying()) _oneShotDone = true;

        if (oneShot)
        {
            float scale = 1f;
            if (justStarted) _oneShotOffset = 0f;
            // Align ball actions to their contact frame. Other one-shots, such as
            // slide tackles, should still finish inside the engine action window.
            if (_clipDuration.TryGetValue(clip, out float clipDur)
                && clipDur > 0f && p.ActionDuration > 0.01f)
            {
                if (_contactFrac.TryGetValue(clip, out float frac) && frac > 0f
                    && p.ActionContactAt > 0f)
                {
                    scale = ActionTiming.ContactAlignedPlaybackScale(clipDur, frac, p.ActionContactAt);
                    // #758 "pedalling": a trap or thigh control squeezed into a short action window played at
                    // 10-14x - the feet whirred.  Cap the speed-up and cut into the clip later instead, so
                    // the contact frame still lands on the touch.
                    if (scale > MaxOneShotRate)
                    {
                        _oneShotOffset = Mathf.Max(0f, frac * clipDur - MaxOneShotRate * p.ActionContactAt);
                        scale = MaxOneShotRate;
                    }
                }
                else
                    scale = Math.Clamp(clipDur / p.ActionDuration, 0.6f, 1.8f);
            }
            Player.SpeedScale = scale;
        }
        else
        {
            float target = 1f;
            if (StrideFor(clip, out float nat))
            {
                float max = MaxRate.TryGetValue(clip, out float mr) ? mr : 2.6f;
                float len = (float)Player.GetAnimation(clip).Length;
                if (len > .05f) max = Mathf.Min(max, MotionEngine.MaxCyclesPerSecond * len);   // no pedalling
                target = Math.Clamp(speed / (nat * _styleStride * _archetypeStride), 0.55f, max);
                target *= _archetypeCadence;
                // #758: off the motion engine too, legs turn over like a person's (±15%, a little wider for archetypes).
                target = MotionEngine.CadenceBand(target, len, speed);
            }
            _speedScale = Math.Abs(target - _speedScale) < 0.001f ? target
                : _speedScale + (target - _speedScale) * Math.Min(1f, dt * 8f);
            Player.SpeedScale = _speedScale;
        }
        float clipLen = (float)Player.GetAnimation(clip).Length;
        if (!motionDriven && oneShot && p.ActionTimer > 0f && p.ActionDuration > 1e-4f)
        {
            // Drive action pose from the authoritative simulation clock. AnimationPlayer
            // process scheduling can otherwise drift a few frames from MatchEngine ticks.
            // With contact-aligned SpeedScale, this lands exactly on the authored
            // ball_contact frame when ActionDuration - ActionTimer == ActionContactAt.
            float actionElapsed = Math.Clamp(p.ActionDuration - p.ActionTimer, 0f, p.ActionDuration);
            Player.Seek(Math.Clamp(_oneShotOffset + actionElapsed * Player.SpeedScale, 0f, clipLen), true);
        }
        if (motionDriven)
        {
            // The shared engine owns normalized phase and contact timing. Seeking here
            // is presentation-only and cannot affect authoritative simulation state.
            Player.Seek(_motionState!.RenderPhase * clipLen, true);
            Player.SpeedScale = _motionState.PlaybackScale;
            _phase = _motionState.RenderPhase;
        }
        else _phase = (_phase + dt * Player.SpeedScale / clipLen) % 1f;
        UpdateStrideWarp(p, clip, oneShot, speed, dt);
        AdvanceAnimation(dt, seeked: motionDriven || changedClip || (!motionDriven && oneShot && p.ActionTimer > 0f && p.ActionDuration > 1e-4f));
        ResetUntrackedBones(clip);
        // The inertialization's velocity estimate compares this pose with the next frame's: take it from the
        // animation alone, before lean, look-at, reach and IK are layered on.  Taken after them, every clip change
        // read those layers as a huge bone velocity and spun heads and arms (owner report 7 Dec).
        StoreInertialPrevPoses(dt);

        if (LearnedMotionOn)
            UpdateLearnedMotion(motionDriven && !oneShot
                                && _motionState!.LastIntent is PlayerIntent.Move or PlayerIntent.Sprint
                                && Player.GetAnimation(clip).LoopMode != Animation.LoopModeEnum.None, speed, dt);

        bool pr = ProbeOn && (_probeN + 1) % 15 == 0;
        string st = pr ? $"anim={Tilt():F0}" : "";
        {
            float target = 0f;
            var v = Mx.Flat(p.Vel);
            if (_runAlongVel && v.Length() > .5f)
                target = Mathf.Clamp(Mathf.AngleDifference(yaw, Mathf.Atan2(-v.X, -v.Z)), -1.7f, 1.7f);
            _yawOff = Mathf.LerpAngle(_yawOff, target, Mathf.Min(1f, dt * 8f));
        }
        UpdateLean(p, dt, speed);
        UpdateFlutter(speed, dt);
        // Head and arms (owner, 12 Dec: "the head bobs up and down", "arms sticking out from their stomachs"):
        // both used a fixed point 0.4 m along world -Z for the ball carrier only - carriers stared at the grass
        // (chin on chest) and the reach layer lifted their right arm 63 deg forward the whole time.  Now everyone
        // watches the real ball; a carrier mostly looks up the pitch and glances down at it; the reach is for a
        // keeper going for a ball in the air.
        Vector3 ballW = new(BallPos.X, BallPos.Y, BallPos.Z);
        bool ballKnown = BallPos != System.Numerics.Vector3.Zero;
        Vector3 lookAt = Vector3.Zero;
        if (ballKnown && Mx.FlatDist(p.Pos, BallPos) < 45f)
        {
            var f3 = new Vector3(p.Facing.X, 0, p.Facing.Z);
            if (f3.LengthSquared() > 1e-4f) f3 = f3.Normalized();
            bool carrying = Mx.FlatDist(p.Pos, BallPos) < 1.3f && speed > .5f;
            lookAt = carrying ? (worldPos + f3 * 8f + Vector3.Up * 1.2f).Lerp(ballW, CarrierGlance(dt)) : ballW;
        }
        UpdateLookAt(worldPos, yaw + _yawOff, lookAt);
        UpdateReach(worldPos, yaw + _yawOff, p.IsKeeper && ballKnown && BallPos.Y > .5f ? ballW : Vector3.Zero);
        if (pr) st += $" look={Tilt():F0}";
        UpdateInertialization(dt);
        if (pr) st += $" inert={Tilt():F0}";
        _groundSpeed = speed;
        PoseGuard();
        UpdateFootIk(worldPos, yaw + _yawOff, dt);
        if (pr) st += $" ik={Tilt():F0}";
        LimitNeckAndHead();
        ApplyHold(yaw + _yawOff);
        DriveHdBones(p, speed, dt);
        if (pr) _probeStages = st;
        _lastMotionDriven = motionDriven;
        if (ProbeOn) Probe(p, clip);
        if (Probe2On) { _probeN2++; if (_probeN2 % 3 == 0) Probe2(p, clip); }
        if (ProbeFeetOn) ProbeFeet(p, clip);
        _probeP = p; _probeClip = clip;
        if (ProbeDrawOn && !_drawHooked) { _drawHooked = true; RenderingServer.FramePreDraw += () => { if (IsInstanceValid(this) && _probeP != null) ProbeFeet(_probeP, "DRAW:" + _probeClip); }; }
        _prevFacing = Mx.Norm(Mx.Flat(p.Facing));
        if (_prevFacing.LengthSquared() < 0.001f) _prevFacing = new System.Numerics.Vector3(0, 0, 1);
    }

    /// <summary>#758 (owner, 23 Dec): a thrower and a keeper with the ball had it at their feet.  Set by the view before
    /// <see cref="Update"/>: where the ball is held this frame (world), and how much the hands go to it (0 = not held).</summary>
    public Vector3 HoldPoint; public float HoldWeight;
    private readonly int[] _armL = { -1, -1, -1 }, _armR = { -1, -1, -1 };

    /// <summary>Both hands on the sides of the held ball: two-bone arms, elbows out and down.</summary>
    private void ApplyHold(float yaw)
    {
        if (HoldWeight <= .01f || Skel == null) return;
        if (_armL[0] < 0)
        {
            _armL[0] = FindBoneLoose(Skel, "LUpperArm"); _armL[1] = FindBoneLoose(Skel, "LForearm"); _armL[2] = FindBoneLoose(Skel, "LHand");
            _armR[0] = FindBoneLoose(Skel, "RUpperArm"); _armR[1] = FindBoneLoose(Skel, "RForearm"); _armR[2] = FindBoneLoose(Skel, "RHand");
        }
        var inv = Skel.GlobalTransform.AffineInverse();
        Vector3 ball = inv * HoldPoint;
        foreach (var arm in new[] { _armL, _armR })
        {
            if (arm[0] < 0 || arm[1] < 0 || arm[2] < 0) continue;
            Vector3 shoulder = Skel.GetBoneGlobalPose(arm[0]).Origin, other = Skel.GetBoneGlobalPose(arm == _armL ? _armR[0] : _armL[0]).Origin;
            Vector3 outward = (shoulder - other).Normalized();
            // the wrist sits a hand's length behind the point where the palm meets the ball
            Vector3 palm = ball + outward * .10f;
            Vector3 wrist = palm + (shoulder - palm).Normalized() * .08f;
            float l1 = Skel.GetBoneGlobalRest(arm[1]).Origin.DistanceTo(Skel.GetBoneGlobalRest(arm[0]).Origin);
            float l2 = Skel.GetBoneGlobalRest(arm[2]).Origin.DistanceTo(Skel.GetBoneGlobalRest(arm[1]).Origin);
            var pole = outward + Vector3.Down * .8f;
            if (!TwoBoneIK.Solve(N(shoulder), N(wrist), l1, l2, N(pole), out var elbow, out var end)) continue;
            Quaternion q0 = Skel.GetBonePoseRotation(arm[0]), q1 = Skel.GetBonePoseRotation(arm[1]);
            RotateSegmentToward(arm[0], arm[1], G(elbow) - shoulder);
            Vector3 e = Skel.GetBoneGlobalPose(arm[1]).Origin;
            RotateSegmentToward(arm[1], arm[2], G(end) - e);
            if (HoldWeight < .99f)
            {
                Skel.SetBonePoseRotation(arm[0], q0.Slerp(Skel.GetBonePoseRotation(arm[0]), HoldWeight));
                Skel.SetBonePoseRotation(arm[1], q1.Slerp(Skel.GetBonePoseRotation(arm[1]), HoldWeight));
            }
        }
        static System.Numerics.Vector3 N(Vector3 v) => new(v.X, v.Y, v.Z);
        static Vector3 G(System.Numerics.Vector3 v) => new(v.X, v.Y, v.Z);
    }

    /// <summary>Ball position (world, metres) for this frame, set by the view before <see cref="Update"/>.</summary>
    public System.Numerics.Vector3 BallPos;

    /// <summary>Keeper stance (#758: keepers stood like outfield players, arms down, whatever the ball did).
    /// Ball far up the pitch: relaxed; ball in his half: ready; ball within 25 m: set, knees bent and hands up,
    /// and side-steps across his goal are a keeper's shuffle, not an outfield strafe.  "" = leave it to
    /// the locomotion / motion matching (running out, recovering).</summary>
    internal string KeeperStance(PlayerState p, float speed)
    {
        float ball = Mx.FlatDist(p.Pos, BallPos);
        if (speed < .6f) return ball < 25f ? "soccer_mz_gk_ready" : ball < 50f ? "soccer_idle_ready" : "soccer_keeper_idle";
        if (speed > 3f || ball > 35f) return "";
        var vel = Mx.Norm(Mx.Flat(p.Vel));
        var facing = Mx.Norm(Mx.Flat(p.Facing));
        return MathF.Abs(vel.X * facing.X + vel.Z * facing.Z) < .6f ? "soccer_mz_gk_shuffle" : "";
    }

    /// <summary>Actions with a clip authored for exactly that action (Sprite Forge
    /// field-sport pack): play it rather than the motion engine's nearest match in
    /// the broad category (every skill move used to come out as a generic cut, a
    /// header as a trap).</summary>
    private static bool Dedicated(string action)
        => action.StartsWith("skill_") || action is "chip_shot" or "trivela" or "bicycle" or "thigh_control"
           or "chest_control" or "header" or "volley" or "punch" or "headbutt" or "keeper_penalty_set"
           or "throw_in";      // #758: a throw played the motion engine's nearest pass - he kicked at it

    private string SelectClip(PlayerState p, float speed, out bool oneShot)
    {
        oneShot = false;
        if (p.ActionTimer > 0f && _aliases.TryGetValue(p.Action, out var aliased))
        {
            oneShot = true;
            return aliased;
        }
        if (p.Dribbling && speed > 0.8f) return "soccer_dribble";
        if (p.Shielding && speed < 2f) return "soccer_shield";
        return SelectLocomotion(p, speed);
    }

    /// <summary>Blend-space locomotion selection (Phase 1.1): speed x
    /// turnRate x ballState -> clip.  Directional clips (strafe/backpedal)
    /// are chosen when the velocity heading differs from facing.</summary>
    public string SelectLocomotion(PlayerState p, float speed)
    {
        // Phase 0.4: sharp turns at speed select the turn clip by turn rate.
        _turnCooldown = Math.Max(0f, _turnCooldown - 1f / 60f);
        if (speed > 1.2f && _turnCooldown <= 0f)
        {
            var fwd = Mx.Norm(Mx.Flat(p.Facing));
            if (fwd.LengthSquared() > 0.001f)
            {
                float dot = Math.Clamp(_prevFacing.X * fwd.X + _prevFacing.Z * fwd.Z, -1f, 1f);
                float turnRate = (float)Math.Acos(dot) * 60f;
                if (turnRate > 2.2f)
                {
                    _turnCooldown = 0.6f;
                    return "soccer_turn";
                }
            }
        }
        // Directional: heading offset from velocity vs facing (Phase 1.4).
        var vel = Mx.Flat(p.Vel);
        var facing = Mx.Norm(Mx.Flat(p.Facing));
        if (vel.Length() > 0.4f && facing.LengthSquared() > 0.001f && !p.Dribbling)
        {
            var vh = Mx.Norm(vel);
            float headingOff = (float)Math.Atan2(vh.X * facing.Z - vh.Z * facing.X,
                                                 vh.X * facing.X + vh.Z * facing.Z);
            float a = Math.Abs(headingOff);
            if (speed < SideStepMaxSpeed)
            {
                if (a > 2.6f) return "soccer_backpedal";
                if (a > 0.5f) return headingOff > 0f ? "soccer_strafe_l" : "soccer_strafe_r";
            }
            else if (a > 0.5f) _runAlongVel = true;   // faster than a side-step: turn the hips and run
        }
        // Hysteresis bands.
        string cur = _current;
        if (cur == "soccer_walk" && speed < 2f) return "soccer_walk";
        if (cur == "soccer_jog" && speed >= 1.4f && speed < 3.3f) return "soccer_jog";
        if (cur == "soccer_run" && speed >= 2.6f && speed < 4.8f) return "soccer_run";
        if (cur == "soccer_sprint" && speed >= 4f) return "soccer_sprint";
        if (speed < 0.5f) return p.IsKeeper ? "soccer_keeper_ready" : "soccer_idle_ready";
        if (speed < 1.7f) return "soccer_walk";
        if (speed < 2.9f) return "soccer_jog";
        if (speed < 4.3f) return "soccer_run";
        return "soccer_sprint";
    }

    /// <summary>Directional clip selection (Phase 1.4): given the velocity
    /// heading relative to facing, pick the matching locomotion clip.</summary>
    public string SelectDirectionalClip(float speed, float headingOffset, bool hasBall)
    {
        float a = Mathf.Abs(Mathf.AngleDifference(headingOffset, 0f));
        if (hasBall) return SelectLocomotion(new PlayerState(), speed);
        if (a < .5f) return SelectLocomotion(new PlayerState(), speed);
        if (a > 2.6f) return "soccer_backpedal";
        if (headingOffset > 0f) return "soccer_strafe_l";
        return "soccer_strafe_r";
    }

    private static readonly bool ProbeOn = System.Environment.GetEnvironmentVariable("ARENA_POSE_PROBE") == "1";
    private static readonly bool Probe2On = System.Environment.GetEnvironmentVariable("ARENA_POSE_PROBE") == "2";
    private int _probeN2;
    private int _probeN;
    private bool _lastMotionDriven;
    private string _probeStages = "";
    internal float Tilt()
    {
        int h = Skel!.FindBone("Hips"), hd = Skel.FindBone("Head");
        var v = (Skel.GetBoneGlobalPose(hd).Origin - Skel.GetBoneGlobalPose(h).Origin).Normalized();
        return Mathf.RadToDeg(Mathf.Acos(Mathf.Clamp(v.Y, -1, 1)));
    }
    private void Probe(PlayerState p, string clip)
    {
        if (Skel == null || (++_probeN % 15) != 0) return;
        int h = Skel.FindBone("Hips"), hd = Skel.FindBone("Head"), lf = Skel.FindBone("LFoot"), rf = Skel.FindBone("RFoot");
        if (h < 0 || hd < 0) return;
        var g = Skel.GlobalTransform;
        Vector3 a = g * Skel.GetBoneGlobalPose(h).Origin, b = g * Skel.GetBoneGlobalPose(hd).Origin;
        Vector3 l = g * Skel.GetBoneGlobalPose(lf).Origin, r = g * Skel.GetBoneGlobalPose(rf).Origin;
        var v = (b - a).Normalized();
        GD.Print($"PROBE {p.Index} {clip} tilt={Mathf.RadToDeg(Mathf.Acos(Mathf.Clamp(v.Y, -1, 1))):F0} hipY={a.Y:F2} feetGap={(l - r).Length():F2} lean={_lean:F2} roll={_roll:F2} spd={_groundSpeed:F1} act={p.Action} drib={(p.Dribbling ? 1 : 0)} ball={Mx.FlatDist(p.Pos, BallPos):F1} md={(_lastMotionDriven ? 1 : 0)} rate={Player.SpeedScale:F2} {_probeStages}");
    }

    /// <summary>ARENA_POSE_PROBE=2: body-mechanics numbers every 3 frames (owner review 12 Dec: head bob, arms out
    /// in front, feet in the grass, falling forward, gliding).  World metres / degrees.</summary>
    /// <summary>Move the (manual-mode) AnimationPlayer on by dt: blends and loops advance; a clip seeked this update
    /// still lands exactly on the seeked time (it is set back one step, then advanced).</summary>
    private void AdvanceAnimation(float dt, bool seeked)
    {
        if (Player == null || Player.CallbackModeProcess != AnimationMixer.AnimationCallbackModeProcess.Manual) return;
        if (seeked && Player.IsPlaying())
        {
            double len = Player.CurrentAnimationLength, pos = Player.CurrentAnimationPosition;
            double back = pos - dt * Player.SpeedScale;
            bool loop = Player.GetAnimation(Player.CurrentAnimation)?.LoopMode != Animation.LoopModeEnum.None;
            if (back < 0) back = loop && len > 1e-4 ? back + len : 0;
            Player.Seek(back, false);
        }
        Player.Advance(dt);
    }

    /// <summary>Each boot as a segment, heel to toe, raised to the height a ball meets it (the instep / laces,
    /// ~5 cm above the sole) - for measuring whether the boot is at the ball when it is struck (#758).</summary>
    public bool BootSegments(out Vector3 lHeel, out Vector3 lToe, out Vector3 rHeel, out Vector3 rToe)
    {
        lHeel = lToe = rHeel = rToe = Vector3.Zero;
        if (Skel == null || !_bones.TryGetValue("L", out var bl) || !_bones.TryGetValue("R", out var br) || !bl.HasHeelToe || !br.HasHeelToe)
            return false;
        var g = Skel.GlobalTransform; var up = new Vector3(0, .05f, 0);
        var lp = Skel.GetBoneGlobalPose(bl.Foot); var rp = Skel.GetBoneGlobalPose(br.Foot);
        lHeel = g * (lp * bl.HeelLocal) + up; lToe = g * (lp * bl.ToeLocal) + up;
        rHeel = g * (rp * br.HeelLocal) + up; rToe = g * (rp * br.ToeLocal) + up;
        return true;
    }

    /// <summary>Furthest a boot is moved off its clip position to reach a ball (m).</summary>
    public const float MaxFootReach = .4f;
    /// <summary>Lowest a swinging boot's sole goes over the grass (m).</summary>
    public const float SwingClearance = .04f;

    /// <summary>#758 (13 Dec, foot skating): the swinging boot's lowest point over the grass for the clip's plant
    /// weight pw - SwingClearance in mid-swing (2.5 cm before: a fifth of all running foot frames near the grass
    /// were swing boots skimming it at 2-10 m/s), easing to the 4 mm planted height as the foot comes down, so it
    /// lands without a drop.</summary>
    public static float SwingClearanceFor(float pw) => Mathf.Lerp(SwingClearance, .004f, Mathf.SmoothStep(0f, .5f, Mathf.Clamp(pw, 0f, 1f)));
    /// <summary>... and a foot still sweeping across the ground keeps clear of it whatever the plant weight says
    /// (#758 13 Dec): a real foot comes down, it does not skim in along the grass.</summary>
    public static float SwingClearanceFor(float pw, float footSpeed) =>
        Mathf.Max(SwingClearanceFor(pw), Mathf.Lerp(.004f, SwingClearance, Mathf.SmoothStep(LockEngageSpeed, LockEngageSpeed + 2f, footSpeed)));
    /// <summary>Fastest (m/s, across the ground) a foot can be going and still lock to its plant.</summary>
    public const float LockEngageSpeed = 1.5f;
    private Vector3 _prevAnimL, _prevAnimR;
    private float _prevPwL, _prevPwR;
    private Vector3 _reachPoint; private float _reachW; private bool _reachLeft; private int _reachAge;

    /// <summary>This frame, reach the nearer boot to where it meets a ball centred at ballWorld (weight 0..1).
    /// Lapses unless called again next frame.</summary>
    public void SetFootReach(Vector3 ballWorld, float weight)
    {
        if (!BootSegments(out var lh, out var lt, out var rh, out var rt)) return;
        Vector3 lm = (lh + lt) * .5f, rm = (rh + rt) * .5f;
        _reachLeft = (lm - ballWorld).LengthSquared() <= (rm - ballWorld).LengthSquared();
        Vector3 boot = _reachLeft ? lm : rm;
        var dir = new Vector3(ballWorld.X - boot.X, 0, ballWorld.Z - boot.Z);
        // the sole point (BootSegments is raised 5 cm to the laces) that puts the instep against the ball
        _reachPoint = ballWorld - (dir.LengthSquared() > 1e-6f ? dir.Normalized() : Vector3.Zero) * .13f - new Vector3(0, .1f, 0);
        _reachW = Mathf.Clamp(weight, 0f, 1f); _reachAge = 0;
    }

    private static readonly bool ProbeFeetOn = System.Environment.GetEnvironmentVariable("ARENA_FEET_PROBE") == "1";
    private static readonly bool ProbeDrawOn = System.Environment.GetEnvironmentVariable("ARENA_FEET_PROBE_DRAW") == "1";
    private PlayerState? _probeP; private string _probeClip = ""; private bool _drawHooked;
    private int _relL, _relR;   // probe: this frame's lock release, 1 = plant window ended, 2 = stretched out
    private long _feetFrame;
    /// <summary>Every frame: each boot's ground-plane position and whether the foot lock holds it (#758 "the leg is
    /// getting stuck": a foot held on one spot while its player runs on).</summary>
    private void ProbeFeet(PlayerState p, string clip)
    {
        if (Skel == null) return;
        int lf = FindBoneLoose(Skel, "LFoot"), rf = FindBoneLoose(Skel, "RFoot");
        if (lf < 0 || rf < 0) return;
        var g = Skel.GlobalTransform;
        // the boot's sole: heel-toe midpoint, at the height of its lowest point; else the ankle
        Vector3 Sole(string side, int bone)
        {
            var pose = g * Skel.GetBoneGlobalPose(bone);
            if (!_bones.TryGetValue(side, out var b) || !b.HasHeelToe) return pose.Origin;
            Vector3 h = g * (Skel.GetBoneGlobalPose(bone) * b.HeelLocal), t = g * (Skel.GetBoneGlobalPose(bone) * b.ToeLocal);
            var mid = (h + t) * .5f; return new Vector3(mid.X, Mathf.Min(h.Y, t.Y), mid.Z);   // ball of the foot, lowest point's height
        }
        Vector3 l = Sole("L", lf), r = Sole("R", rf);
        GD.Print(System.FormattableString.Invariant(
            $"FEET {p.Index} {_feetFrame++} {clip} {_groundSpeed:F2} {l.X:F3} {l.Y:F3} {l.Z:F3} {r.X:F3} {r.Y:F3} {r.Z:F3} {(_lockL.Active ? 1 : 0)} {(_lockR.Active ? 1 : 0)} {(_lastMotionDriven ? 1 : 0)} {(_motionState?.RenderPhase ?? -1f):F3} {(_motionState?.PlantWeightLeft ?? -1f):F2} {(_motionState?.PlaybackScale ?? -1f):F2} {Mathf.RadToDeg(Mathf.Atan2(p.Facing.X, p.Facing.Z)):F1} {p.Vel.X:F2} {p.Vel.Z:F2} {Mathf.RadToDeg(GlobalRotation.Y):F1} {_relL} {_relR} {Mathf.RadToDeg(_roll):F1}")); _relL = _relR = 0;
    }

    private void Probe2(PlayerState p, string clip)
    {
        if (Skel == null) return;
        int B(string n) => FindBoneLoose(Skel, n);
        int hip = B("Hips"), ch = B("Chest"), nk = B("Neck"), hd = B("Head");
        int lh = B("LHand"), rh = B("RHand"), lf = B("LFoot"), rf = B("RFoot");
        if (hip < 0 || hd < 0 || lf < 0 || rf < 0 || lh < 0 || rh < 0 || ch < 0 || nk < 0) { if (_probeN2 < 4) GD.Print($"PROBE2 bones {p.Index} {hip} {ch} {nk} {hd} {lh} {rh} {lf} {rf} :: " + string.Join(",", Enumerable.Range(0, Skel.GetBoneCount()).Select(i => Skel.GetBoneName(i)))); return; }
        var g = Skel.GlobalTransform;
        Vector3 W(int b) => g * Skel.GetBoneGlobalPose(b).Origin;
        // a point fixed on a bone, given in the rest pose's model space
        Vector3 Pt(int b, Vector3 restModel) => g * (Skel.GetBoneGlobalPose(b) * (Skel.GetBoneGlobalRest(b).AffineInverse() * restModel));
        var restFoot = Skel.GetBoneGlobalRest(lf).Origin;
        var restHead = Skel.GetBoneGlobalRest(hd).Origin;
        Vector3 toeL = Pt(lf, restFoot + new Vector3(0, -.081f, .162f));
        Vector3 toeR = Pt(rf, Skel.GetBoneGlobalRest(rf).Origin + new Vector3(0, -.081f, .162f));
        Vector3 heelL = Pt(lf, restFoot + new Vector3(0, -.10f, -.05f));
        Vector3 heelR = Pt(rf, Skel.GetBoneGlobalRest(rf).Origin + new Vector3(0, -.10f, -.05f));
        Vector3 headTop = Pt(hd, restHead + new Vector3(0, .2f, 0));
        Vector3 head = W(hd), hips = W(hip), chest = W(ch), neck = W(nk);
        var ff = Mx.Norm(Mx.Flat(p.Facing));
        var fwd = new Vector3(ff.X, 0, ff.Z);
        var chestUp = (neck - chest).Normalized();
        var headUp = (headTop - head).Normalized();
        float neckFlex = Mathf.RadToDeg(Mathf.Atan2(headUp.Dot(fwd) - chestUp.Dot(fwd), headUp.Y));   // + = chin down
        float torso = Mathf.RadToDeg(Mathf.Atan2((neck - hips).Dot(fwd), (neck - hips).Y));          // + = leaning forward
        float handF = Mathf.Max((W(lh) - hips).Dot(fwd), (W(rh) - hips).Dot(fwd));
        float handY = Mathf.Min(W(lh).Y, W(rh).Y) - hips.Y;
        float handHi = Mathf.Max(W(lh).Y, W(rh).Y) - W(nk).Y;   // > 0: a hand above the neck
        float sole = Mathf.Min(Mathf.Min(toeL.Y, toeR.Y), Mathf.Min(heelL.Y, heelR.Y));
        if (_bones.TryGetValue("L", out var bl) && _bones.TryGetValue("R", out var br) && bl.HasHeelToe && br.HasHeelToe)
            sole = new[] { bl.HeelLocal, bl.ToeLocal }.Select(q => (g * (Skel.GetBoneGlobalPose(bl.Foot) * q)).Y)
                .Concat(new[] { br.HeelLocal, br.ToeLocal }.Select(q => (g * (Skel.GetBoneGlobalPose(br.Foot) * q)).Y)).Min();
        Vector3 gazeF = (Pt(hd, restHead + new Vector3(0, 0, 1)) - head).Normalized();
        Vector3 toB = new Vector3(BallPos.X, BallPos.Y, BallPos.Z) - head;
        float gaze = toB.Length() > .5f ? Mathf.RadToDeg(gazeF.AngleTo(toB.Normalized())) : -1f;
        float gazePitch = Mathf.RadToDeg(Mathf.Asin(Mathf.Clamp(gazeF.Y, -1f, 1f)));
        GD.Print($"PROBE2 {p.Index} {clip} gaze={gaze:F0} gazeP={gazePitch:F0} spd={_groundSpeed:F2} rate={Player.SpeedScale:F2} md={(_lastMotionDriven ? 1 : 0)} headY={head.Y:F3} hipY={hips.Y:F3} neck={neckFlex:F0} torso={torso:F0} handF={handF:F2} handY={handY:F2} handHi={handHi:F2} sole={sole:F3} lean={Mathf.RadToDeg(_lean):F0}");
    }

    /// <summary>Share of the balancing lean (atan(lateral accel / g)) a turning player banks by, and its cap (rad, 19 deg).</summary>
    public const float TurnBankGain = .55f, MaxTurnBank = .33f;
    /// <summary>Body bank (roll, rad) this frame: + leans to the player's right.</summary>
    public float Bank => _roll;

    private void UpdateLean(PlayerState p, float dt, float speed)
    {
        if (_sceneRoot == null || dt <= 0f) return;
        System.Numerics.Vector3 vel = Mx.Flat(p.Vel);
        System.Numerics.Vector3 accel = (vel - _prevVel) / dt;
        _prevVel = vel;
        System.Numerics.Vector3 fwd = Mx.Norm(Mx.Flat(p.Facing));
        if (fwd.LengthSquared() < 0.001f) fwd = new System.Numerics.Vector3(0, 0, 1);
        System.Numerics.Vector3 right = new System.Numerics.Vector3(fwd.Z, 0, -fwd.X);
        float fwdAccel = accel.X * fwd.X + accel.Z * fwd.Z;
        float latAccel = accel.X * right.X + accel.Z * right.Z;
        // This tilts the whole body about the boots, so it is only for acceleration and braking: the clips already
        // carry each gait's forward lean (jog 6, run 9, sprint 12 deg, as the mocap runs).  Leaning for speed on
        // top - up to 20 deg - read as players falling forward (owner, 12 Dec); a body tilted from the feet is
        // capped at 6 deg forward and 3 back.
        float leanT = Math.Clamp(fwdAccel * 0.012f * _styleLean, -0.05f, 0.10f) + _archetypeLean * .25f;
        // Into a turn the body banks towards the inside, as a runner leans to turn (#758 turning, 12 Dec: 7 deg at most,
        // the cap was reached in nearly every sharp turn and players turned bolt upright).  A fraction of the lean that
        // balances the turn (atan(a/g)), capped at MaxTurnBank: ~10 deg in a gentle curve, ~19 in a cut.
        float rollT = Math.Clamp(-MathF.Atan(latAccel / 9.81f) * TurnBankGain, -MaxTurnBank, MaxTurnBank) + _archetypeRoll * .3f;
        float k = Math.Min(1f, dt * 6f);
        _lean += (leanT - _lean) * k;
        _roll += (rollT - _roll) * k;
        _sceneRoot.Rotation = new Vector3(_lean, _yawOff, _roll);
    }


    // ---- Hypermotion-style inertialization (velocity-aware) -------------

    // M5 scope: upper-body only (9 bones). Feet/legs excluded to avoid fighting foot IK/contact.
    private static readonly string[] InertialBoneNames =
    {
        "Hips", "spine_01", "spine_02", "neck_01", "head",
        "upperarm_L", "lowerarm_L", "upperarm_R", "lowerarm_R"
    };

    /// <summary>The bone's pose relative to its parent (what the clip writes).</summary>
    private Transform3D LocalPose(int b)
        => new(new Basis(Skel!.GetBonePoseRotation(b)), Skel.GetBonePosePosition(b));

    /// <summary>The outgoing clip's pose: last frame's animation-only pose, the same kind of pose as the
    /// incoming clip's and as the frame before it (for velocity), so look-at, reach and IK layers - applied
    /// on top every frame anyway - never read as a pose jump or a bone velocity.</summary>
    private void CaptureInertialOldPoses()
    {
        _prevBonePoses.Clear();
        foreach (var kv in _inertialPrevFramePoses) _prevBonePoses[kv.Key] = kv.Value;
    }

    private void CaptureInertialTransition()
    {
        if (Skel == null || _prevBonePoses.Count == 0) return;
        _inertialBones.Clear();
        _inertialActive = true;
        _inertialTime = 0f;
        float dt = Mathf.Max(0.0001f, _inertialPrevDt);
        float transitionDiscontinuity = 0f;
        foreach (var kv in _prevBonePoses)
        {
            int b = kv.Key;
            var oldTx = kv.Value;
            var newTx = LocalPose(b);
            Vector3 posOff = oldTx.Origin - newTx.Origin;
            float rawPositionDiscontinuity = posOff.Length();
            if (posOff.Length() > .12f) posOff = posOff.Normalized() * .12f;
            Quaternion oldRot = oldTx.Basis.GetRotationQuaternion();
            Quaternion newRot = newTx.Basis.GetRotationQuaternion();
            Quaternion rotOff = (oldRot * newRot.Inverse()).Normalized();
            if (rotOff.W < 0f) rotOff = -rotOff;          // the short way round (a sign flip swung bodies backwards)
            // Measure the raw pose discontinuity before inertialization masks it.
            // Translation is metres; angular error is scaled to a comparable small
            // displacement so the aggregate is stable across skeleton proportions.
            transitionDiscontinuity += rawPositionDiscontinuity + rotOff.GetAngle() * 0.1f;

            // Velocity-aware capture: estimate old bone velocity from previous frame.
            Vector3 posVel = Vector3.Zero;
            Vector3 angVel = Vector3.Zero;
            if (_inertialPrev2FramePoses.TryGetValue(b, out var prevTx))
            {
                posVel = (oldTx.Origin - prevTx.Origin) / dt;
                Quaternion prevRot = prevTx.Basis.GetRotationQuaternion();
                Quaternion dq = (oldRot * prevRot.Inverse()).Normalized();
                Vector3 axis = dq.GetAxis();
                float angle = dq.GetAngle();
                if (angle > Mathf.Pi) angle -= Mathf.Tau;
                if (axis.LengthSquared() > 1e-6f) angVel = axis.Normalized() * (angle / dt);
                if (angVel.Length() > MaxInertialAngVel) angVel = angVel.Normalized() * MaxInertialAngVel;
            }

            _inertialBones.Add((b, posOff, rotOff, posVel, angVel, 0.18f));
        }
        if (_inertialBones.Count > 0)
            AnimMetrics?.RecordTransitionDiscontinuity(transitionDiscontinuity / _inertialBones.Count);
    }

    /// <summary>Caps for the transition smoothing: bone angular velocity carried over (rad/s) and the offset
    /// it may build up (rad).  12 rad/s over a 0.18 s half-life integrated to ~180 deg turns.</summary>
    public const float MaxInertialAngVel = 3f, MaxInertialOffset = .6f, MaxInertialTrunkOffset = .25f;
    private bool IsTrunk(int bone)
    {
        if (Skel == null) return false;
        string n = Skel.GetBoneName(bone);
        return n is "Hips" or "Spine" or "Chest";
    }

    private void UpdateInertialization(float dt)
    {
        if (!_inertialActive || Skel == null) return;
        _inertialTime += dt;
        bool any = false;
        for (int i = 0; i < _inertialBones.Count; i++)
        {
            var ib = _inertialBones[i];
            float lambda = 0.69314718056f / Mathf.Max(0.001f, ib.halfLife);
            float decay = Mathf.Exp(-lambda * dt);
            // Velocity-aware integration then decay (Hypermotion-style continuity).
            ib.posOff += ib.posVel * dt;
            ib.posVel *= decay;
            ib.posOff *= decay;
            if (ib.posOff.Length() > .12f) ib.posOff = ib.posOff.Normalized() * .12f;

            float angLen = ib.angVel.Length();
            if (angLen > 1e-6f)
            {
                Quaternion dq = new Quaternion(ib.angVel / angLen, angLen * dt);
                ib.rotOff = (dq * ib.rotOff).Normalized();
            }
            if (ib.rotOff.W < 0f) ib.rotOff = -ib.rotOff;
            ib.rotOff = ib.rotOff.Slerp(Quaternion.Identity, 1f - decay).Normalized();
            // never more than a smoothing nudge - and less on the trunk, where every degree tips the whole upper
            // body (owner, 12 Dec: a backpedal -> run -> sprint change bent a player 60 deg backwards for a second)
            float cap = IsTrunk(ib.bone) ? MaxInertialTrunkOffset : MaxInertialOffset;
            if (ib.rotOff.GetAngle() > cap)
                ib.rotOff = Quaternion.Identity.Slerp(ib.rotOff, cap / ib.rotOff.GetAngle()).Normalized();
            ib.angVel *= decay;
            _inertialBones[i] = ib;

            if (ib.posOff.Length() > 0.0008f || ib.posVel.Length() > 0.001f || ib.angVel.Length() > 0.01f || Mathf.Abs(ib.rotOff.W) < 0.9995f)
            {
                any = true;
                // Offsets are parent-relative (local), so a spine bone's offset is not stacked on top of the
                // hips' again: global offsets applied per bone added up down the chain (hips + spine + neck +
                // head, each up to 0.8 rad) and folded players in half on clip changes (owner report 7 Dec).
                Skel.SetBonePoseRotation(ib.bone, (ib.rotOff * Skel.GetBonePoseRotation(ib.bone)).Normalized());
                if (Skel.GetBoneParent(ib.bone) < 0)
                    Skel.SetBonePosePosition(ib.bone, Skel.GetBonePosePosition(ib.bone) + ib.posOff);
            }
        }
        float energy = 0f;
        for (int i = 0; i < _inertialBones.Count; i++) energy += _inertialBones[i].posOff.LengthSquared() + _inertialBones[i].rotOff.GetAngle() * 0.1f;
        _lastInertialEnergy = energy;
        if (!any || _inertialTime > 0.18f * 7f)
        {
            _inertialActive = false;
            _inertialBones.Clear();
            _lastInertialEnergy = 0f;
        }
    }

    private void StoreInertialPrevPoses(float dt)
    {
        if (Skel == null) return;
        _inertialPrevDt = Mathf.Max(0.0001f, dt);
        _inertialPrev2FramePoses = new Dictionary<int, Transform3D>(_inertialPrevFramePoses);
        _inertialPrevFramePoses.Clear();
        foreach (var name in InertialBoneNames)
        {
            int b = FindBoneLoose(Skel, name);
            if (b >= 0) _inertialPrevFramePoses[b] = LocalPose(b);
        }
    }

    // ---- Phase 1.2 foot-planting IK -------------------------------------

    private void CacheBones()
    {
        if (Skel == null) return;
        _bones.Clear();
        foreach (var side in new[] { "L", "R" })
        {
            var b = new BoneData
            {
                Thigh = FindBoneLoose(Skel, "thigh_" + side),
                Shin = FindBoneLoose(Skel, "shin_" + side),
                Foot = FindBoneLoose(Skel, "foot_" + side),
            };
            if (b.Thigh < 0 || b.Shin < 0 || b.Foot < 0 ||
                Skel.GetBoneParent(b.Shin) != b.Thigh || Skel.GetBoneParent(b.Foot) != b.Shin) continue;
            b.ThighRest = Skel.GetBoneRest(b.Thigh).Origin;
            b.ShinRest = Skel.GetBoneRest(b.Shin).Origin;
            b.FootRest = Skel.GetBoneRest(b.Foot).Origin;
            b.HasSoleGeometry = TryCacheBootSole(side, b.Foot, out b.SoleLocal, out b.HeelLocal, out b.ToeLocal, out b.HasHeelToe);
            _bones[side] = b;
        }
        var spine = FindBoneLoose(Skel, "spine_02");
        var neck = FindBoneLoose(Skel, "neck_01");
        var head = FindBoneLoose(Skel, "head");
        var uaL = FindBoneLoose(Skel, "upperarm_L");
        var laL = FindBoneLoose(Skel, "lowerarm_L");
        var uaR = FindBoneLoose(Skel, "upperarm_R");
        var laR = FindBoneLoose(Skel, "lowerarm_R");
        if (spine >= 0 && neck >= 0 && head >= 0)
        {
            var b = _bones.TryGetValue("L", out var bl) ? bl : new BoneData();
            b.Spine = spine; b.Neck = neck; b.Head = head;
            b.SpineRest = Skel.GetBoneRest(spine).Origin;
            b.NeckRest = Skel.GetBoneRest(neck).Origin;
            b.HeadRest = Skel.GetBoneRest(head).Origin;
            if (uaL >= 0 && laL >= 0)
            {
                b.UpperArmL = uaL; b.LowerArmL = laL;
                b.UpperArmRestL = Skel.GetBoneRest(uaL).Origin;
                b.LowerArmRestL = Skel.GetBoneRest(laL).Origin;
            }
            if (uaR >= 0 && laR >= 0)
            {
                b.UpperArmR = uaR; b.LowerArmR = laR;
                b.UpperArmRestR = Skel.GetBoneRest(uaR).Origin;
                b.LowerArmRestR = Skel.GetBoneRest(laR).Origin;
            }
            _bones["L"] = b;
        }
    }

    // Derive the sole contact point from the selected production boot meshes, in
    // the foot bone's rest-local space. This deliberately fails closed: if the
    // GLB has no boot vertices near a foot, the runner reports missing geometry
    // instead of fabricating an ankle-to-sole offset.
    private bool TryCacheBootSole(string side, int footBone, out Vector3 soleLocal, out Vector3 heelLocal,
                                  out Vector3 toeLocal, out bool hasHeelToe)
    {
        soleLocal = heelLocal = toeLocal = Vector3.Zero;
        hasHeelToe = false;
        if (Skel == null || footBone < 0) return false;
        var footRest = Skel.GetBoneGlobalRest(footBone);
        // Load() runs before the rig is AddChild'd. GlobalTransform is invalid then
        // (!is_inside_tree). Build mesh->skeleton from local transforms instead.
        var skeletonInv = Skel.IsInsideTree()
            ? Skel.GlobalTransform.AffineInverse()
            : Transform3D.Identity;
        var candidates = new List<Vector3>();
        foreach (var mi in _meshes)
        {
            string nodeName = mi.Name.ToString().ToLowerInvariant();
            if (!mi.Visible || mi.Mesh == null) continue;
            for (int surface = 0; surface < mi.Mesh.GetSurfaceCount(); surface++)
            {
                var material = mi.GetSurfaceOverrideMaterial(surface) ?? mi.Mesh.SurfaceGetMaterial(surface);
                string materialName = material?.ResourceName?.ToLowerInvariant() ?? "";
                if (!nodeName.Contains("boot") && materialName != "boots"
                    && !(materialName == "" && surface < _materialOrder.Count
                        && _materialOrder[surface].Equals("boots", StringComparison.OrdinalIgnoreCase)))
                    continue;
                var arrays = mi.Mesh.SurfaceGetArrays(surface);
                if (arrays.Count <= (int)Godot.Mesh.ArrayType.Vertex
                    || arrays[(int)Godot.Mesh.ArrayType.Vertex].VariantType == Variant.Type.Nil) continue;
                var vertices = arrays[(int)Godot.Mesh.ArrayType.Vertex].AsVector3Array();
                Transform3D meshXform = mi.IsInsideTree()
                    ? mi.GlobalTransform
                    : TransformRelativeTo(Skel, mi);
                var meshToSkeleton = skeletonInv * meshXform;
                foreach (var vertex in vertices)
                {
                    var point = meshToSkeleton * vertex;
                    var delta = point - footRest.Origin;
                    // this boot only: the other boot's inner edge lies within 20 cm of the ankle too
                    if (Mathf.Abs(delta.X) <= .08f && delta.Z > -.20f && delta.Z < .30f)
                        candidates.Add(point);
                }
            }
        }
        if (candidates.Count == 0) return false;
        Vector3 soleInSkeleton = candidates.OrderBy(p => p.Y).First();
        soleLocal = footRest.AffineInverse() * soleInSkeleton;
        // heel and toe: the lowest points behind the ankle and well ahead of it (the rig faces +Z).  A single sole
        // point let a toe-down foot put its toe through the grass (owner, 12 Dec: "feet sinking into the pitch").
        float minY = soleInSkeleton.Y;
        var heel = candidates.Where(p => p.Z < footRest.Origin.Z && p.Y < minY + .03f).OrderBy(p => p.Z).FirstOrDefault();
        var toe = candidates.Where(p => p.Z > footRest.Origin.Z + .08f && p.Y < minY + .03f).OrderByDescending(p => p.Z).FirstOrDefault();
        if (heel != default && toe != default)
        {
            heelLocal = footRest.AffineInverse() * heel;
            toeLocal = footRest.AffineInverse() * toe;
            hasHeelToe = true;
        }
        return float.IsFinite(soleLocal.X) && float.IsFinite(soleLocal.Y) && float.IsFinite(soleLocal.Z);
    }

    /// <summary>Compose local transforms from node up to ancestor (exclusive of ancestor).
    /// Used when GlobalTransform is unavailable because the hierarchy is not yet in the tree.</summary>
    private static Transform3D TransformRelativeTo(Node3D ancestor, Node3D node)
    {
        Transform3D t = Transform3D.Identity;
        Node n = node;
        while (n != null && n != ancestor)
        {
            if (n is Node3D n3)
                t = n3.Transform * t;
            n = n.GetParent();
        }
        return t;
    }

    // #758 stride warping (owner, 12-13 Dec: feet that glide): a person's cadence only stretches so far (CadenceBand),
    // so between clips' natural speeds the clip's feet travelled slower or faster than the ground went by - a pinned
    // foot was outrun and re-stepped along the grass (12% of a sprint's plant frames).  As in HyperMotion / Motion
    // Matching stride warping, the feet's fore-aft distance from the body is scaled so they pass at ground speed.
    public const float StrideWarpMin = .87f, StrideWarpMax = 1.15f;
    private float _strideWarp = 1f;
    private Vector3 _strideDir;
    /// <summary>Stride scale (fore-aft) applied to the feet this frame (QA).</summary>
    public float StrideWarp => _strideWarp;

    /// <summary>The fore-aft stride scale that makes the clip's feet pass at ground speed.</summary>
    public static float StrideWarpFor(float groundSpeed, float clipFootSpeed) =>
        groundSpeed < 1.5f || clipFootSpeed < .3f ? 1f : Math.Clamp(groundSpeed / clipFootSpeed, StrideWarpMin, StrideWarpMax);

    private void UpdateStrideWarp(PlayerState p, string clip, bool oneShot, float speed, float dt)
    {
        float want = 1f;
        var v = new Vector3(p.Vel.X, 0, p.Vel.Z);
        if (!oneShot && v.LengthSquared() > 1f && StrideFor(clip, out float nat) && Player.SpeedScale > .05f)
        {
            want = StrideWarpFor(speed, nat * _styleStride * _archetypeStride * Player.SpeedScale);
            _strideDir = v.Normalized();
        }
        _strideWarp += (want - _strideWarp) * (1f - Mathf.Exp(-dt / .15f));
    }

    private void UpdateFootIk(Vector3 worldPos, float yaw, float dt)
    {
        if (Skel == null || _bones.Count == 0) return;
        // P0 fix: GetBoneGlobalPose is skeleton-space; convert to/from world explicitly.
        var skelGlobal = Skel.GlobalTransform;
        var skelInv = skelGlobal.AffineInverse();
        bool leftPlanted = _motionState?.FootPlantedLeft ?? false;
        bool rightPlanted = _motionState?.FootPlantedRight ?? false;
        float leftPlantW = _motionState?.PlantWeightLeft ?? (leftPlanted ? 1f : 0f);
        float rightPlantW = _motionState?.PlantWeightRight ?? (rightPlanted ? 1f : 0f);
        // M4 presentation hint: strengthen plant lock when contract requires foot plant.
        if (_motionState?.ContractRequiresFootPlant == true)
        {
            if (leftPlanted) leftPlantW = MathF.Max(leftPlantW, 0.35f);
            if (rightPlanted) rightPlantW = MathF.Max(rightPlantW, 0.35f);
        }
        _lastIkCorrectionL = 0f; _lastIkCorrectionR = 0f;

        foreach (var side in new[] { "L", "R" })
        {
            if (!_bones.TryGetValue(side, out var b)) continue;
            bool isLeft = side == "L";
            ref FootLock fl = ref (isLeft ? ref _lockL : ref _lockR);
            var footPose = Skel.GetBoneGlobalPose(b.Foot);
            var footWorld = skelGlobal * (footPose * (b.HasSoleGeometry ? b.SoleLocal : Vector3.Zero));
            float height = footWorld.Y - worldPos.Y;
            float lowNow = b.HasHeelToe
                ? Mathf.Min((skelGlobal * (footPose * b.HeelLocal)).Y, (skelGlobal * (footPose * b.ToeLocal)).Y)
                : footWorld.Y;
            bool contractPlanted = isLeft ? leftPlanted : rightPlanted;
            float pw = Mathf.Clamp(isLeft ? leftPlantW : rightPlantW, 0f, 1f);

            var ground = SampleGround(worldPos, footWorld);
            if (isLeft) _groundNormalL = ground.normal; else _groundNormalR = ground.normal;
            float groundY = ground.hit ? ground.y : worldPos.Y;
            bool warped = MathF.Abs(_strideWarp - 1f) > .01f && _strideDir.LengthSquared() > .5f;
            if (warped)
            {
                float along = (footWorld - worldPos).Dot(_strideDir);
                // a longer stride reaches further in front; behind, at push-off, the leg is already near straight -
                // stretched there it lifts the toe off the grass - so the back half is warped by half as much
                float k = along >= 0f || _strideWarp < 1f ? _strideWarp : 1f + (_strideWarp - 1f) * .5f;
                footWorld += _strideDir * along * (k - 1f);
            }
            Vector3 animated = new Vector3(footWorld.X, footWorld.Y, footWorld.Z);
            // how fast the clip's foot is crossing the ground (world, horizontal)
            ref Vector3 prevAnim = ref (isLeft ? ref _prevAnimL : ref _prevAnimR);
            float footSpeed = dt > 1e-4f && prevAnim != Vector3.Zero
                ? new Vector2(animated.X - prevAnim.X, animated.Z - prevAnim.Z).Length() / dt : 0f;
            prevAnim = animated;
            ref float prevPw = ref (isLeft ? ref _prevPwL : ref _prevPwR);
            bool ahead = _strideDir.LengthSquared() > .5f && (animated - worldPos).Dot(_strideDir) > 0f;
            bool landing = (pw >= prevPw - 1e-4f && pw < .999f) || ahead;
            prevPw = pw;

            // Foot lock (HyperMotion-style plant lock):
            //  - it engages when the clip's plant weight crosses MotionEngine.PlantEdgeThreshold
            //    and latches the animated contact point, so touchdown never jumps;
            //  - while engaged the sole is pinned to that point on the ground;
            //  - it lets go when the weight drops, or early when the body has moved so far
            //    that the pinned foot is MaxLockStretch from where the clip has its foot
            //    (holding on past that straightens the leg and lifts the foot off the ground);
            //  - on letting go the foot eases back to the clip over LockReleaseTime instead of
            //    snapping, which is what the slide metric used to count as metres-per-second.
            bool wantLock = contractPlanted && pw >= MotionEngine.PlantEdgeThreshold;
            if (!contractPlanted) fl.Consumed = false;
            // #758 (13 Dec, touchdown skids: 45% of the on-grass sliding frames were feet pinned while still sweeping
            // forward at 3-13 m/s, the clip's plant weight rising before the foot had come down): a foot locks once it
            // has all but stopped crossing the ground, or the clip is fully planted
            bool settled = footSpeed < LockEngageSpeed || pw >= .95f;
            if (wantLock && !fl.Active && !fl.Consumed && !fl.Restep && settled)
            {
                fl.Active = true;
                fl.Anchor = new Vector3(footWorld.X, groundY + 0.006f, footWorld.Z);
                fl.HasMeasured = false;
            }
            if (fl.Active)
            {
                var stretch = new Vector2(animated.X - fl.Anchor.X, animated.Z - fl.Anchor.Z).Length();
                if (!wantLock || stretch > MaxLockStretch)
                {
                    if (isLeft) _relL = wantLock ? 2 : 1; else _relR = wantLock ? 2 : 1;
                    fl.Active = false;
                    fl.Consumed = wantLock;            // stretched out: step, then lock again (below)
                    fl.Restep = wantLock;
                    fl.ReleaseFrom = fl.LastSolved;
                    fl.ReleaseT = 0f;
                    fl.Releasing = true;
                    fl.HasMeasured = false;
                }
            }

            Vector3? target = null;
            if (fl.Active)
                target = new Vector3(fl.Anchor.X, groundY + 0.006f, fl.Anchor.Z);
            else if (fl.Releasing)
            {
                fl.ReleaseT += dt;
                float mv = Mathf.Clamp((_groundSpeed - 1f) / 2f, 0f, 1f);
                float stepT = Mathf.Lerp(RestepTime, RestepTimeMoving, mv), stepLift = Mathf.Lerp(RestepLift, RestepLiftMoving, mv);
                float u = Mathf.Clamp(fl.ReleaseT / (fl.Restep ? stepT : LockReleaseTime), 0f, 1f);
                float lift = fl.Restep ? stepLift * Mathf.Sin(Mathf.Pi * u) : 0f;     // a step, not a slide
                u = u * u * (3f - 2f * u);
                var eased = fl.ReleaseFrom.Lerp(animated, u);
                target = new Vector3(eased.X, Mathf.Max(eased.Y, groundY + 0.006f) + lift, eased.Z);
                if (u >= 1f)
                {
                    fl.Releasing = false;
                    if (fl.Restep && wantLock)
                    {
                        // landed inside the same plant window: plant again where the clip has its foot
                        fl.Active = true;
                        fl.Consumed = false;
                        fl.Anchor = new Vector3(animated.X, groundY + 0.006f, animated.Z);
                        target = fl.Anchor;
                    }
                    fl.Restep = false;
                }
            }
            else if (height < .18f || footWorld.Y < groundY + 0.035f || lowNow < groundY + .02f)
            {
                // Swing foot near the ground: keep the sole on or above the surface.
                target = new Vector3(footWorld.X, Mathf.Max(footWorld.Y, groundY + 0.035f), footWorld.Z);
            }

            // #758 loose-ball pickups: the leg reaches for a ball the player is about to collect (MatchView sets it each
            // frame he closes on one; it lapses unless refreshed).  Never a planted foot, at most MaxFootReach off the clip.
            if (_reachW > 0f && !fl.Active && isLeft == ((_reachLeft ? _lockL.Active : _lockR.Active) ? !_reachLeft : _reachLeft))
            {
                Vector3 from = target ?? animated;
                Vector3 want = _reachPoint - from;
                want.Y = Mathf.Max(groundY + .035f, _reachPoint.Y) - from.Y;
                if (want.Length() > MaxFootReach) want = want.Normalized() * MaxFootReach;
                target = from + want * _reachW;
            }

            bool warpOnly = target == null && warped;
            if (warpOnly) target = footWorld;          // the warped swing foot, too (its own orientation)
            if (target is Vector3 tw)
            {
                Vector3 beforeWorld = skelGlobal * (footPose * (b.HasSoleGeometry ? b.SoleLocal : Vector3.Zero));
                // The foot's final orientation is decided first - the clip's own foot
                // orientation, tilted onto the ground's slope (fully while locked) - so the
                // ankle target that puts the sole on the target is known before the leg is
                // solved.  Orienting the foot before the solve (as this used to) let the
                // shin rotation carry the foot round afterwards and the sole point missed
                // its target, through the ground on slopes.
                Basis footBasis = warpOnly ? footPose.Basis : FootBasisOnGround(footPose.Basis, ground.normal, skelInv, fl.Active ? 1f : .5f);
                Vector3 ankleTarget = (skelInv * tw) - footBasis * (b.HasSoleGeometry ? b.SoleLocal : Vector3.Zero);
                if (b.HasHeelToe)
                {
                    // the whole sole, not one point of it, stays out of the grass
                    float low = Mathf.Min((skelGlobal * (ankleTarget + footBasis * b.HeelLocal)).Y,
                                          (skelGlobal * (ankleTarget + footBasis * b.ToeLocal)).Y);
                    // #758: a foot in mid-swing (not locked, clip plant weight ~0) keeps its toe SwingClearance off the
                    // grass - pressed to 4 mm it dragged along the ground at running speed (12 Dec: a quarter of all
                    // on-grass foot frames were swing feet skimming the turf at 2-9 m/s)
                    // (the sweep rule is for a foot coming down - plant weight rising - not the push-off, whose toe
                    // stays on the grass as the heel lifts)
                    float clearance = !fl.Active && !fl.Restep && _reachW <= 0f ? SwingClearanceFor(pw, landing ? footSpeed : 0f) : .004f;
                    if (low < groundY + clearance)
                        ankleTarget = skelInv * ((skelGlobal * ankleTarget) + new Vector3(0, groundY + clearance - low, 0));
                }
                SolveTwoBone(b.Thigh, b.Shin, b.Foot, ankleTarget, yaw);
                SetFootGlobalBasis(b.Foot, footBasis);
                float ankleResidual = Skel.GetBoneGlobalPose(b.Foot).Origin.DistanceTo(ankleTarget);
                if (isLeft) _resL = ankleResidual; else _resR = ankleResidual;
                _ankleResidualAccum += ankleResidual;
                _ankleResidualSamples++;
                MaxAnkleTargetResidual = Mathf.Max(MaxAnkleTargetResidual, ankleResidual);
                MeanAnkleTargetResidual = _ankleResidualAccum / Mathf.Max(1, _ankleResidualSamples);
                Vector3 afterWorld = skelGlobal * (Skel.GetBoneGlobalPose(b.Foot) * (b.HasSoleGeometry ? b.SoleLocal : Vector3.Zero));
                float corr = beforeWorld.DistanceTo(afterWorld);
                if (isLeft) _lastIkCorrectionL = corr; else _lastIkCorrectionR = corr;
            }

            // Measure the corrected foot, not the pre-IK animation pose: while locked, the
            // world-space slide of the sole and its distance from the latched anchor.
            Vector3 correctedWorld = skelGlobal * (Skel.GetBoneGlobalPose(b.Foot) * (b.HasSoleGeometry ? b.SoleLocal : Vector3.Zero));
            fl.LastSolved = correctedWorld;
            // Coverage of the lock over the clip's own plant windows (honest reporting: a
            // lock that lets go early hides slide from the locked-slide number above).
            if (wantLock)
            {
                PlantFrames++;
                if (fl.Active) LockedPlantFrames++;
                string clipKey = _motionState?.RenderClipId is { Length: > 0 } rc ? rc : "?";
                Bump(PlantFramesByClip, clipKey);
                if (!fl.Active)
                {
                    if (!MissedPlantByClip.TryGetValue(clipKey, out var miss)) MissedPlantByClip[clipKey] = miss = new int[3];
                    miss[fl.Releasing ? 0 : fl.Consumed ? 1 : 2]++;
                }
                if (fl.HasContract && dt > 1e-4f)
                    ContractPlantSlideAccum += new Vector2(correctedWorld.X - fl.LastContract.X, correctedWorld.Z - fl.LastContract.Z).Length() / dt;
                if (fl.HasContract) ContractPlantSlideSamples++;
                fl.LastContract = correctedWorld;
                fl.HasContract = true;
            }
            else fl.HasContract = false;
            if (fl.Active)
            {
                float anchorError = new Vector2(correctedWorld.X - fl.Anchor.X, correctedWorld.Z - fl.Anchor.Z).Length();
                MaxPlantedAnchorError = Mathf.Max(MaxPlantedAnchorError, anchorError);
                if (fl.HasMeasured && dt > 1e-4f)
                {
                    float slide = new Vector2(correctedWorld.X - fl.LastMeasured.X, correctedWorld.Z - fl.LastMeasured.Z).Length();
                    AnimMetrics?.RecordFootSlide(slide / dt);
                }
                fl.LastMeasured = correctedWorld;
                fl.HasMeasured = true;
            }
        }
        // Keep pelvis motion authored by the clip until the leg solve is validated
        // against the production skeleton. The previous secondary pelvis override
        // compounded foot IK and caused large upper-body/hip distortions.
        UpdateDebugOverlay();
        ApplyLookAndReach();
    }

    private (bool hit, float y, Vector3 normal) SampleGround(Vector3 worldPos, Vector3 footWorld)
    {
        // Default to pitch plane at the player's current base.
        Vector3 normal = Vector3.Up;
        float y = worldPos.Y;
        bool hit = false;
        try
        {
            var space = Skel?.GetWorld3D()?.DirectSpaceState;
            if (space != null)
            {
                // Use a sufficiently long vertical probe: a lifted swing foot can
                // be more than 0.8m above the turf, and a short ray silently fell back
                // to the player's root height, producing a false floating ground plane.
                var from = new Vector3(footWorld.X, footWorld.Y + 2.5f, footWorld.Z);
                var to = new Vector3(footWorld.X, footWorld.Y - 2.5f, footWorld.Z);
                var q = PhysicsRayQueryParameters3D.Create(from, to);
                q.CollideWithAreas = false;
                q.CollideWithBodies = true;
                var res = space.IntersectRay(q);
                if (res.Count > 0 && res.ContainsKey("position"))
                {
                    var pos = (Vector3)res["position"];
                    var n = res.ContainsKey("normal") ? (Vector3)res["normal"] : Vector3.Up;
                    if (n.LengthSquared() > 1e-6f) normal = n.Normalized();
                    y = pos.Y;
                    hit = true;
                }
            }
        }
        catch { /* headless / no physics: plane fallback */ }
        return (hit, y, normal);
    }


    private void UpdateDebugOverlay()
    {
        if (!_debugOverlayEnabled) return;
        try
        {
            if (_debugLabel == null || !IsInstanceValid(_debugLabel))
            {
                var canvas = new CanvasLayer { Name = "HypermotionDebugCanvas", Layer = 100 };
                AddChild(canvas);
                _debugLabel = new Label
                {
                    Name = "HypermotionDebugLabel",
                    Position = new Vector2(12, 12),
                    Modulate = new Color(1, 1, 0.6f, 0.95f),
                };
                _debugLabel.AddThemeFontSizeOverride("font_size", 14);
                canvas.AddChild(_debugLabel);
            }
            float approach = _motionState?.ApproachWeight ?? 0f;
            float ttc = _motionState?.TimeToBallContact ?? -1f;
            bool lp = _motionState?.FootPlantedLeft ?? false;
            bool rp = _motionState?.FootPlantedRight ?? false;
            float pwL = _motionState?.PlantWeightLeft ?? 0f;
            float pwR = _motionState?.PlantWeightRight ?? 0f;
            float rvx = _motionState?.RootVelocitySampleX ?? 0f;
            float rvz = _motionState?.RootVelocitySampleZ ?? 0f;
            bool cw = _motionState?.InContactWindow ?? false;
            _debugLabel.Text =
                $"AME dbg\napproach={approach:F2} ttc={ttc:F2} contactWin={cw}\n" +
                $"plant L={lp}({pwL:F2}) R={rp}({pwR:F2})\n" +
                $"rv=({rvx:F2},{rvz:F2})\n" +
                $"ikCorr L={_lastIkCorrectionL:F3} R={_lastIkCorrectionR:F3}\n" +
                $"inertial={(_inertialActive ? _inertialTime : 0f):F2} E={_lastInertialEnergy:F3}";
        }
        catch { /* debug overlay is non-fatal */ }
    }

    private void ApplyPelvisStabilization(Vector3 worldPos, float plantLeft, float plantRight, Transform3D skelGlobal, Transform3D skelInv)
    {
        if (Skel == null) return;
        int pelvisIdx = FindBoneLoose(Skel, "Hips");
        if (pelvisIdx < 0) return;
        var pelvisTx = Skel.GetBoneGlobalPose(pelvisIdx);
        // Work in world space (report P0: avoid skeleton/world mixing).
        Vector3 pelvis = skelGlobal * pelvisTx.Origin;
        float lW = Mathf.Clamp(plantLeft, 0f, 1f);
        float rW = Mathf.Clamp(plantRight, 0f, 1f);

        // Continuous plant-weighted midpoint pull when feet are planted.
        float both = Mathf.Min(lW, rW);
        if (both > 0.01f && _lockL.Active && _lockR.Active)
        {
            Vector3 mid = (_lockL.Anchor * lW + _lockR.Anchor * rW) / Mathf.Max(0.001f, lW + rW);
            mid.Y = pelvis.Y;
            Vector3 err = mid - pelvis; err.Y = 0;
            if (err.Length() > 0.06f) err = err.Normalized() * 0.06f;
            pelvis += err * (0.20f + 0.25f * both);
        }

        // Continuous lateral weight shift toward the more planted foot.
        float diff = lW - rW;
        if (Mathf.Abs(diff) > 0.01f && _lockL.Active && _lockR.Active)
        {
            Vector3 lat = _lockL.Anchor - _lockR.Anchor; lat.Y = 0;
            if (lat.LengthSquared() > 1e-6f)
            {
                lat = lat.Normalized();
                pelvis += lat * (diff * 0.03f);
            }
        }

        // Residual-motion correction: damp sudden pelvis XZ jumps relative to planted feet.
        if (_hasPrevPelvisPos)
        {
            Vector3 vel = pelvis - _prevPelvisPos;
            vel.Y = 0;
            float maxStep = 0.035f + 0.02f * (1f - Mathf.Max(lW, rW));
            if (vel.Length() > maxStep)
                pelvis -= vel.Normalized() * (vel.Length() - maxStep) * 0.5f;
        }

        // Soft vertical clamp to keep pelvis grounded.
        float avgFootY = ((_lockL.Active ? _lockL.Anchor.Y : worldPos.Y) + (_lockR.Active ? _lockR.Anchor.Y : worldPos.Y)) * 0.5f;
        float targetY = avgFootY + _height * 0.52f;
        float yErr = Mathf.Clamp(targetY - pelvis.Y, -0.04f, 0.04f);
        pelvis.Y += yErr * (0.20f + 0.15f * Mathf.Max(lW, rW));

        pelvisTx.Origin = skelInv * pelvis;
        Skel.SetBoneGlobalPoseOverride(pelvisIdx, pelvisTx, 1f, true);
        _prevPelvisPos = pelvis;
        _hasPrevPelvisPos = true;
    }


    /// <summary>The clip's foot orientation (skeleton space) tilted by `amount` of the rotation
    /// that takes world up onto the ground normal.</summary>
    private Basis FootBasisOnGround(Basis animated, Vector3 groundNormalWorld, Transform3D skelInv, float amount)
    {
        if (groundNormalWorld.LengthSquared() < 1e-6f || groundNormalWorld.Normalized().Dot(Vector3.Up) < .65f || amount <= 0f)
            return animated;
        Vector3 up = (skelInv.Basis * Vector3.Up).Normalized();
        Vector3 n = (skelInv.Basis * groundNormalWorld.Normalized()).Normalized();
        var tilt = Quaternion.Identity.Slerp(ShortestArc(up, n), Mathf.Clamp(amount, 0f, 1f));
        return new Basis(tilt) * animated;
    }

    /// <summary>Give a bone a skeleton-space orientation by setting its pose rotation
    /// relative to its (already solved) parent; position and scale are kept.</summary>
    private void SetFootGlobalBasis(int bone, Basis desiredGlobal)
    {
        if (Skel == null) return;
        int parent = Skel.GetBoneParent(bone);
        Basis parentBasis = parent >= 0 ? Skel.GetBoneGlobalPose(parent).Basis.Orthonormalized() : Basis.Identity;
        var q = (parentBasis.Inverse() * desiredGlobal.Orthonormalized()).GetRotationQuaternion().Normalized();
        Skel.SetBonePoseRotation(bone, q);
    }

    internal void SolveTwoBone(int thigh, int shin, int foot, Vector3 targetSkel, float yaw)
    {
        if (Skel == null) return;
        var hip = Skel.GetBoneGlobalPose(thigh).Origin;
        // A bone's rest origin is its offset from its parent. The thigh's
        // length is the shin offset, and the shin's length is the foot offset;
        // the thigh offset itself is hip width, not an upper-leg segment.
        // hip/knee/ankle positions and IK targets are all in skeleton space,
        // so use the corresponding global rest joint distances (not parent-local
        // offsets that omit inherited rest-bone scale).
        float l1 = Skel.GetBoneGlobalRest(shin).Origin.DistanceTo(Skel.GetBoneGlobalRest(thigh).Origin);
        float l2 = Skel.GetBoneGlobalRest(foot).Origin.DistanceTo(Skel.GetBoneGlobalRest(shin).Origin);
        if (l1 < 0.001f || l2 < 0.001f) return;
        var toTarget = targetSkel - hip;
        float targetDist = toTarget.Length();
        float total = l1 + l2;
        float minLen = Mathf.Abs(l1 - l2) + 0.002f;
        float dist = Mathf.Clamp(targetDist, minLen, total * 0.995f);
        var dir = targetDist > 1e-6f ? toTarget / targetDist : Vector3.Up;

        float cosA = (l1 * l1 + dist * dist - l2 * l2) / (2f * l1 * dist);
        cosA = Mathf.Clamp(cosA, -1f, 1f);
        float angA = Mathf.Acos(cosA);

        var fwdWorld = new Vector3(-Mathf.Sin(yaw), 0f, -Mathf.Cos(yaw));
        var fwd = (Skel.GlobalTransform.Basis.Inverse() * fwdWorld).Normalized();
        // #758 pose audit (13 Dec): the knee used to be bent towards the player's facing, whatever the pelvis did -
        // a clip run with the hips turned (soccer_scd_carry_01) came out with its knees pointing sideways.  Bend it
        // the way the clip (after PoseGuard) already bends it; the facing only when the leg is nearly straight.
        // The pelvis' forward, not the facing: a clip may run with its hips turned from where the player faces.
        int hipsBone = Skel.GetBoneParent(thigh);
        if (hipsBone >= 0)
        {
            var pf = ChainRotation(hipsBone) * new Vector3(0, 0, 1);
            pf -= dir * pf.Dot(dir);
            if (pf.LengthSquared() > 1e-4f) fwd = pf.Normalized();
        }
        var kneeNow = ChainRotation(thigh) * Skel.GetBoneRest(shin).Origin;   // from local poses: never stale
        var pole = kneeNow - dir * kneeNow.Dot(dir);
        // (never towards a knee the clip bends backwards: then the pelvis' forward)
        if (pole.LengthSquared() > .0004f && pole.Normalized().Dot(fwd) > .1f)
            fwd = fwd.Slerp(pole.Normalized(), Mathf.Clamp(pole.Length() / .06f, 0f, 1f));
        var axis = dir.Cross(fwd);
        if (axis.LengthSquared() < 1e-6f) axis = Vector3.Right;
        axis = axis.Normalized();
        var kneeDir = dir.Rotated(axis, angA);
        var knee = hip + kneeDir * l1;
        var end = hip + dir * dist;

        // Hypermotion-style knee clamp: prevent hyperextension / impossible folds.
        Vector3 upper = knee - hip;
        Vector3 lower = end - knee;
        if (upper.LengthSquared() > 1e-8f && lower.LengthSquared() > 1e-8f)
        {
            float cosK = Mathf.Clamp(upper.Normalized().Dot((-lower).Normalized()), -1f, 1f);
            float kneeDeg = Mathf.RadToDeg(Mathf.Acos(cosK));
            float clampedDeg = Mathf.Clamp(kneeDeg, 8f, 155f);
            if (Mathf.Abs(clampedDeg - kneeDeg) > 0.5f)
            {
                float targetRad = Mathf.DegToRad(clampedDeg);
                float proj = (l1 * l1 - l2 * l2 + dist * dist) / (2f * dist);
                float h = Mathf.Sqrt(Mathf.Max(0.0001f, l1 * l1 - proj * proj));
                Vector3 bendDir = (knee - (hip + dir * proj));
                if (bendDir.LengthSquared() < 1e-8f) bendDir = axis;
                bendDir = bendDir.Normalized();
                knee = hip + dir * proj + bendDir * h;
                Vector3 nu = knee - hip;
                if (nu.LengthSquared() > 1e-8f) knee = hip + nu.Normalized() * l1;
                Vector3 nl = end - knee;
                if (nl.LengthSquared() > 1e-8f) end = knee + nl.Normalized() * l2;
            }
        }

        // Rotate the currently animated segment toward the solved direction.
        // The delta is computed in the parent's coordinates and composed with
        // the authored local rotation, preserving its twist and bone rest axes.
        RotateSegmentToward(thigh, shin, knee - hip);
        Vector3 solvedKnee = Skel.GetBoneGlobalPose(shin).Origin;
        RotateSegmentToward(shin, foot, end - solvedKnee);
    }

    private void RotateSegmentToward(int bone, int child, Vector3 targetDirection)
    {
        if (Skel == null || targetDirection.LengthSquared() < 1e-8f) return;
        var bonePose = Skel.GetBoneGlobalPose(bone);
        Vector3 current = Skel.GetBoneGlobalPose(child).Origin - bonePose.Origin;
        if (current.LengthSquared() < 1e-8f) return;
        int parent = Skel.GetBoneParent(bone);
        Basis parentBasis = parent >= 0
            ? Skel.GetBoneGlobalPose(parent).Basis.Orthonormalized()
            : Basis.Identity;
        Vector3 from = (parentBasis.Inverse() * current).Normalized();
        Vector3 to = (parentBasis.Inverse() * targetDirection).Normalized();
        Quaternion deltaInParent = ShortestArc(from, to);

        // Godot's pose rotation is already local to this bone with respect
        // to its parent. The swing is expressed in that same parent frame;
        // conjugating it by the rest basis rotates the correction into the
        // wrong frame and prevents the ankle from following the solved target.
        Skel.SetBonePoseRotation(bone,
            (deltaInParent * Skel.GetBonePoseRotation(bone)).Normalized());
    }

    private static Quaternion ShortestArc(Vector3 from, Vector3 to)
    {
        from = from.Normalized(); to = to.Normalized();
        float dot = Mathf.Clamp(from.Dot(to), -1f, 1f);
        if (dot > .999999f) return Quaternion.Identity;
        if (dot < -.999999f)
        {
            var axis = from.Cross(Vector3.Up);
            if (axis.LengthSquared() < 1e-6f) axis = from.Cross(Vector3.Right);
            return new Quaternion(axis.Normalized(), Mathf.Pi);
        }
        var axis2 = from.Cross(to).Normalized();
        float angle = Mathf.Acos(dot);
        return new Quaternion(axis2, angle);
    }

    // ---- Phase 1.5 look-at + reach --------------------------------------

    private float _lookYawS, _lookPitchS, _glanceT, _lookYawRaw, _lookPitchRaw;

    /// <summary>A dribbler looks up the pitch and drops his eyes to the ball for about a third of a second
    /// every 1.2 s.  0 = looking ahead, 1 = at the ball.</summary>
    private float CarrierGlance(float dt)
    {
        _glanceT = (_glanceT + dt) % 1.2f;
        return _glanceT < .35f ? Mathf.Sin(_glanceT / .35f * Mathf.Pi) * .8f : 0f;
    }

    private void UpdateLookAt(Vector3 worldPos, float yaw, Vector3 ballWorld)
    {
        if (ballWorld == Vector3.Zero || Skel == null) { _lookYaw = 0f; _lookPitch = 0f; _lookYawRaw = 0f; _lookPitchRaw = 0f; return; }
        var toBall = ballWorld - (worldPos + Vector3.Up * 1.6f);
        float dist = toBall.Length();
        if (dist < .01f) return;
        float ballYaw = Mathf.Atan2(-toBall.X, -toBall.Z);
        float yawDiff = Mathf.AngleDifference(ballYaw, yaw);
        _lookYawRaw = yawDiff;
        _lookYaw = Mathf.Clamp(yawDiff, -.9f, .9f);
        // a player looks down with his eyes and a nod, not his whole neck: 20 deg down, 15 up from the neck
        _lookPitchRaw = Mathf.Atan2(toBall.Y, new Vector2(toBall.X, toBall.Z).Length());
        _lookPitch = Mathf.Clamp(_lookPitchRaw, -.35f, .26f);
        // eased so the head turns, it does not snap to the ball
        _lookYawS = Mathf.Lerp(_lookYawS, _lookYaw, .15f);
        _lookPitchS = Mathf.Lerp(_lookPitchS, _lookPitch, .15f);
        _lookYaw = _lookYawS; _lookPitch = _lookPitchS;
    }

    private void UpdateReach(Vector3 worldPos, float yaw, Vector3 ballWorld)
    {
        if (ballWorld == Vector3.Zero) { _reach = 0f; return; }
        float dist = (ballWorld - worldPos).Length();
        _reach = Mathf.Clamp(1f - (dist - .4f) / 1.2f, 0f, 1f);
    }

    // The rig faces +Z (glTF), not Godot's -Z, so a turn about the parent's Up / Right axes is mirrored: with
    // +1 players turned their heads *away* from the ball (median 103 deg off it) and nodded up when the ball
    // was below them (owner, 12 Dec: heads looking skywards).  Measured: -1/-1 -> median 29 deg off the ball.
    internal const float LookYawSign = -1f, LookPitchSign = -1f;

    private void ApplyLookAndReach()
    {
        if (!_bones.TryGetValue("L", out var b)) return;
        if (b.Neck >= 0 && b.Head >= 0 && (Mathf.Abs(_lookYaw) > .001f || Mathf.Abs(_lookPitch) > .001f))
        {
            float sy = LookYawSign, sp = LookPitchSign;
            var neckQ = new Quaternion(Vector3.Up, sy * _lookYaw) *
                        new Quaternion(Vector3.Right, sp * _lookPitch);
            Skel.SetBonePoseRotation(b.Neck, (neckQ * Skel.GetBonePoseRotation(b.Neck)).Normalized());
            var headQ = new Quaternion(Vector3.Up, sy * _lookYaw * .5f) *
                        new Quaternion(Vector3.Right, sp * _lookPitch * .5f);
            Skel.SetBonePoseRotation(b.Head, (headQ * Skel.GetBonePoseRotation(b.Head)).Normalized());
        }
        if (_reach > .01f)
        {
            var armQ = new Quaternion(Vector3.Right, -_reach * 1.1f);
            if (b.UpperArmR >= 0) Skel.SetBonePoseRotation(b.UpperArmR, (armQ * Skel.GetBonePoseRotation(b.UpperArmR)).Normalized());
            if (b.LowerArmR >= 0)
                Skel.SetBonePoseRotation(b.LowerArmR,
                    (new Quaternion(Vector3.Right, -_reach * .4f) * Skel.GetBonePoseRotation(b.LowerArmR)).Normalized());
        }
    }

    private static T? FindFirst<T>(Node root) where T : Node
    {
        if (root is T t) return t;
        foreach (var c in root.GetChildren())
        {
            var found = FindFirst<T>(c);
            if (found != null) return found;
        }
        return null;
    }
}
