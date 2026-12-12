// Deterministic, engine-free clip selection and phase policy for the Arena Motion Engine.
// This class never mutates PlayerState or MatchState; callers supply sampled inputs.
using System;
using System.Collections.Generic;
using System.Numerics;
using ArenaFC.Core;

namespace ArenaFC.Core.Animation;

public sealed class MotionEngine
{
    public const float DefaultCrossfadeSeconds = .12f;
    private readonly Dictionary<string, ClipMeta> _clips = new(StringComparer.Ordinal);
    private readonly List<ClipMeta> _ordered = new();

    public int ClipCount => _ordered.Count;
    public AnimationMetrics Metrics { get; } = new();

    public MotionDatabase? Database { get; set; }
    public const float LocomotionQueryInterval = .1f;
    /// <summary>Shortest time a gait loop shows before the search may swap it for another (about one step).</summary>
    public const float MinGaitDwell = .3f;

    public void LoadClips(IEnumerable<ClipMeta> clips)
    {
        _clips.Clear();
        _ordered.Clear();
        foreach (var clip in clips)
        {
            if (clip == null || string.IsNullOrWhiteSpace(clip.Id) || clip.Duration <= 0f)
                throw new ArgumentException("Motion clips require a non-empty id and positive duration.", nameof(clips));
            if (clip.BoneCount != 18)
                throw new ArgumentException($"Clip '{clip.Id}' has {clip.BoneCount} bones; Arena rigs require 18.", nameof(clips));
            if (_clips.ContainsKey(clip.Id))
                throw new ArgumentException($"Duplicate motion clip id '{clip.Id}'.", nameof(clips));
            _clips.Add(clip.Id, clip);
            _ordered.Add(clip);
        }
        _ordered.Sort((a, b) => string.CompareOrdinal(a.Id, b.Id));
    }

    public bool TryGetClip(string id, out ClipMeta meta) => _clips.TryGetValue(id, out meta!);

    public static float InitialPhase(int playerIndex)
    {
        uint x = unchecked((uint)(playerIndex + 1) * 0x9E3779B9u);
        x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15;
        return (x & 0x00FFFFFFu) / (float)0x01000000u;
    }

    public void Update(MotionState motion, float speed, float turnRate, BallState ball,
        PlayerIntent intent, float dt, float secondsUntilContact = -1f,
        float bodyTypeFactor = 1f, string? styleTag = null,
        Vector2 localVelocity = default, Vector2 desiredLocalVelocity = default, string? forcedClipId = null)
    {
        if (motion == null) throw new ArgumentNullException(nameof(motion));
        dt = Math.Max(0f, dt);
        motion.ContactCrossed = false;
        motion.FootstepLeft = false;
        motion.FootstepRight = false;
        motion.Speed = Math.Max(0f, speed);
        motion.TurnRate = turnRate;
        motion.Ball = ball;
        motion.LastIntent = intent;
        motion.TimeSinceContact += dt;

        float ttc = secondsUntilContact > 0f ? secondsUntilContact : -1f;
        bool approaching = (ball == BallState.Approaching || ttc > 0f) && (ttc < 1.5f || ball == BallState.Approaching);
        float targetApproach = approaching ? 1f : 0f;
        motion.ApproachWeight = MoveToward(motion.ApproachWeight, targetApproach, 3.5f * dt);
        motion.IsApproachingBall = motion.ApproachWeight > 0.05f;
        motion.TimeToBallContact = ttc;
        motion.DistanceToBall = ttc > 0f ? ttc * Math.Max(0.1f, speed) : (ball == BallState.Approaching ? 3f : float.MaxValue);

        ClipMeta? selected = SelectClip(intent, ball, speed, turnRate, bodyTypeFactor, styleTag, motion.ApproachWeight, ttc);
        if (forcedClipId != null && _clips.TryGetValue(forcedClipId, out var forcedClip)) selected = forcedClip;
        float? matchedPhase = null;
        motion.SinceQuery += dt;
        if (selected != null && Database != null)
        {
            bool gait = selected.Loop && IsLocomotion(selected.Category);
            // #758 (12 Dec, 9 clip changes a second while running, half of them lasting 1-3 frames): the rule
            // selector's gait pick and the search's gait pick differ most of the time, and the old test treated that
            // difference as a switch - so the engine searched every frame and flipped between the two picks.  While
            // a gait loop is showing, another gait loop is the same motion: keep it, search on the interval, and
            // change loops no sooner than MinGaitDwell.
            ClipMeta rule = selected;
            ClipMeta? showing = _clips.TryGetValue(motion.RenderClipId, out var rc) && rc.Loop && IsLocomotion(rc.Category) ? rc : null;
            bool gaitShowing = gait && showing != null && showing.Category == rule.Category;
            bool switching = !gaitShowing && !string.Equals(rule.Id, motion.RenderClipId, StringComparison.Ordinal);
            if (gaitShowing) selected = showing!;
            if (switching || (gait && motion.SinceQuery >= LocomotionQueryInterval))
            {
                motion.SinceQuery = 0f;
                var m = Match(motion, rule, ball, intent, turnRate, styleTag, localVelocity,
                              desiredLocalVelocity, secondsUntilContact, forcedClipId);
                if (m != null && _clips.TryGetValue(m.Value.Row.ClipId, out var mc))
                {
                    bool sameClip = string.Equals(mc.Id, motion.RenderClipId, StringComparison.Ordinal);
                    // #758 "the leg run is getting stuck" (owner, 12 Dec): a locomotion loop must never be re-entered
                    // at another point of itself.  The search kept answering phase ~0.81 of a sprint, so every wrap
                    // past 1.0 jumped back to 0.81 - the legs replayed the same fifth of a stride, both boots in the
                    // air, while the body ran on (6% of running frames).  A loop that still matches just plays on.
                    bool sameSpot = sameClip && (mc.Loop && IsLocomotion(mc.Category)
                                                 || CircularDistance(motion.RenderPhase, m.Value.Row.Phase) < .15f);
                    bool dwell = gaitShowing && !sameClip && motion.TimeInRenderClip < MinGaitDwell;
                    if ((!sameSpot || switching) && !dwell) { selected = mc; matchedPhase = m.Value.Row.Phase; }
                    motion.MotionMatchRowIndex = m.Value.RowIndex;
                }
            }
        }
        bool switchingToSelected = selected != null && !string.Equals(selected.Id, motion.RenderClipId, StringComparison.Ordinal);
        if (selected != null && selected.HasContact && ttc > 0f && motion.IsApproachingBall)
        {
            if (switchingToSelected || motion.CurrentClipId.Length == 0)
            {
                float phaseMatched = selected.Loop ? Wrap01(motion.Phase) : 0f;
                matchedPhase = BallApproach.ContactLockedStartPhase(selected, ttc, phaseMatched, motion.ApproachWeight);
            }
        }
        if (selected == null)
        {
            if (motion.NextClipId.Length > 0) CommitTransition(motion);
            motion.PlaybackScale = 1f;
            UpdateFootPlants(motion, null, motion.Phase);
            return;
        }

        if (motion.CurrentClipId.Length == 0 && motion.NextClipId.Length == 0)
        {
            motion.CurrentClipId = selected.Id;
            motion.Phase = matchedPhase ?? (selected.Loop ? Wrap01(motion.Phase) : 0f);
            motion.BlendWeight = 1f;
        }
        else if (switchingToSelected || (matchedPhase != null && switchingToSelected))
        {
            if (motion.NextClipId.Length > 0) CommitTransition(motion);
            if (!_clips.TryGetValue(motion.CurrentClipId, out var from)) from = selected;
            float start = matchedPhase ?? ComputeStartPhase(from, selected, motion.Phase, intent, motion.ApproachWeight, ttc);
            if (selected.HasContact && ttc > 0f)
            {
                float contactPhase = selected.ContactFraction;
                float predPhase = Wrap01(start + ttc / MathF.Max(0.001f, selected.Duration));
                Metrics.RecordContact(CircularDistance(predPhase, contactPhase));
            }
            motion.NextClipId = selected.Id;
            motion.NextPhase = selected.Loop ? Wrap01(start) : Clamp01(start);
            motion.CrossfadeDuration = DefaultCrossfadeSeconds;
            motion.CrossfadeRemaining = motion.CrossfadeDuration;
            motion.BlendWeight = 0f;
        }
        else if (matchedPhase != null && string.Equals(selected.Id, motion.RenderClipId, StringComparison.Ordinal))
        {
            float currentP = motion.RenderPhase;
            if (CircularDistance(currentP, matchedPhase.Value) > 0.20f)
            {
                if (motion.NextClipId.Length > 0) CommitTransition(motion);
                motion.Phase = selected.Loop ? Wrap01(matchedPhase.Value) : Clamp01(matchedPhase.Value);
            }
        }

        var current = _clips.TryGetValue(motion.CurrentClipId, out var c) ? c : selected;
        float scale = PlaybackScale(selected, speed, intent, secondsUntilContact,
            motion.NextClipId.Length > 0 ? motion.NextPhase : motion.Phase);
        motion.PlaybackScale = scale;
        float oldPhase = motion.NextClipId.Length > 0 ? motion.NextPhase : motion.Phase;
        if (motion.NextClipId.Length > 0)
        {
            if (_clips.TryGetValue(motion.NextClipId, out var next))
                motion.NextPhase = AdvancePhase(next, motion.NextPhase, dt, scale);
            motion.Phase = AdvancePhase(current, motion.Phase, dt, PlaybackScale(current, speed, intent, secondsUntilContact, motion.Phase));
            motion.CrossfadeRemaining = Math.Max(0f, motion.CrossfadeRemaining - dt);
            motion.BlendWeight = motion.CrossfadeDuration <= 0f ? 1f
                : Mx.Clamp(1f - motion.CrossfadeRemaining / motion.CrossfadeDuration, 0f, 1f);
            if (motion.CrossfadeRemaining <= 0f) CommitTransition(motion);
        }
        else
        {
            motion.Phase = AdvancePhase(current, motion.Phase, dt, scale);
        }

        var visible = _clips.TryGetValue(motion.RenderClipId, out var visibleClip) ? visibleClip : selected;
        float visiblePhase = motion.RenderPhase;
        if (visible.HasContact && Crossed(oldPhase, visiblePhase, visible.ContactFraction, visible.Loop))
        {
            motion.ContactCrossed = true;
            motion.TimeSinceContact = 0f;
        }
        UpdateFootPlants(motion, visible, visiblePhase);
        var rv = visible.SampleRootVelocity(visiblePhase);
        motion.RootVelocitySampleX = rv.X;
        motion.RootVelocitySampleZ = rv.Y;
        motion.InContactWindow = visible.HasContactWindow
            ? (visiblePhase >= visible.ContactWindowStart && visiblePhase <= visible.ContactWindowEnd)
            : (visible.HasContact && CircularDistance(visiblePhase, visible.ContactFraction) < 0.08f);
        if (string.Equals(motion.RenderClipId, motion.LastPoseClipId, StringComparison.Ordinal)) motion.TimeInRenderClip += dt;
        else motion.TimeInRenderClip = 0f;
        motion.LastPoseClipId = motion.RenderClipId;
        motion.LastPosePhase = motion.RenderPhase;
    }

    private MotionMatch? Match(MotionState motion, ClipMeta selected, BallState ball, PlayerIntent intent,
        float turnRate, string? styleTag, Vector2 localVel, Vector2 desiredVel, float secondsUntilContact,
        string? forcedClipId)
    {
        Span<float> pose = stackalloc float[8];
        string poseClip = motion.RenderClipId.Length > 0 ? motion.RenderClipId : motion.LastPoseClipId;
        float posePhase = motion.RenderClipId.Length > 0 ? motion.RenderPhase : motion.LastPosePhase;
        if (poseClip.Length == 0 || !Database!.TryGetPoseFeatures(poseClip, posePhase, pose)) pose.Clear();
        float ttc = secondsUntilContact > 0f ? secondsUntilContact : MotionFeatureLayout.NoContact;
        var features = MotionQuery.BuildFeatures(pose, localVel.X, localVel.Y, turnRate,
            desiredVel.X, desiredVel.Y, turnRate, ttc);
        motion.LastQuery = features;
        string? forced = forcedClipId != null && _clips.ContainsKey(forcedClipId) ? forcedClipId
                       : selected.Dedicated ? selected.Id : null;
        float speed = motion.Speed;
        var query = new MotionQuery(features, selected.Category, ball, intent, styleTag,
            selected.Loop ? motion.RenderClipId : null, motion.RenderPhase, forcedClipId: forced)
        {
            ClipCost = forced == null && IsLocomotion(selected.Category) && speed >= .8f
                ? id => _clips.TryGetValue(id, out var c) ? SearchCadencePenalty(CadenceCost(c, speed)) : 0f
                : null,
        };
        return Database!.TrySearch(query, out var m) ? m : null;
    }

    public ClipMeta? SelectClip(PlayerIntent intent, BallState ball, float speed, float turnRate,
        float bodyTypeFactor = 1f, string? styleTag = null, float approachWeight = 0f, float timeToBallContact = -1f)
    {
        ClipCategory category = SelectCategory(intent, ball);
        if (category == ClipCategory.Locomotion && ball != BallState.Possessed && speed < .35f)
        {
            ClipMeta? idle = SelectBest(ClipCategory.Idle, BallState.None, 0f, 0f, 1f, styleTag, 0f, -1f);
            if (idle != null) return idle;
        }
        ClipMeta? best = SelectBest(category, ball, speed, turnRate, bodyTypeFactor, styleTag, approachWeight, timeToBallContact);
        if (best != null) return best;
        if (category != ClipCategory.Locomotion)
        {
            best = SelectBest(ClipCategory.Locomotion, ball, speed, turnRate, bodyTypeFactor, styleTag, approachWeight, timeToBallContact);
            if (best != null) return best;
        }
        return SelectBest(ClipCategory.Idle, BallState.None, 0f, 0f, 1f, null, 0f, -1f);
    }

    public static ClipCategory SelectCategory(PlayerIntent intent, BallState ball) => intent switch
    {
        PlayerIntent.Pass or PlayerIntent.ThroughBall => ClipCategory.Pass,
        PlayerIntent.Shoot => ClipCategory.Kick,
        PlayerIntent.Trap => ClipCategory.FirstTouch,
        PlayerIntent.Shield => ClipCategory.Shield,
        PlayerIntent.Cut => ClipCategory.Cut,
        PlayerIntent.Tackle => ClipCategory.Tackle,
        PlayerIntent.Dive => ClipCategory.KeeperDive,
        PlayerIntent.Celebrate => ClipCategory.Celebrate,
        PlayerIntent.SprintStop => ClipCategory.Recovery,
        _ when ball == BallState.Approaching => ClipCategory.Approach,
        _ when ball == BallState.Possessed => ClipCategory.Locomotion,
        _ => ClipCategory.Locomotion,
    };

    public static float ComputeStartPhase(ClipMeta from, ClipMeta to, float currentPhase, PlayerIntent intent,
        float approachWeight = 0f, float timeToBallContact = -1f)
    {
        if (!to.Loop || IsOneShot(to.Category) || intent is PlayerIntent.Pass or PlayerIntent.ThroughBall
            or PlayerIntent.Shoot or PlayerIntent.Trap or PlayerIntent.Tackle or PlayerIntent.Dive
            or PlayerIntent.Celebrate)
        {
            float start = 0f;
            if (to.HasContact && timeToBallContact > 0f && approachWeight > 0.05f)
                start = BallApproach.ContactLockedStartPhase(to, timeToBallContact, 0f, approachWeight);
            return start;
        }
        if (from.Loop && IsLocomotion(from.Category) && IsLocomotion(to.Category))
        {
            float phase = AlignToNearestFootEvent(from, to, currentPhase);
            if (to.HasContact && timeToBallContact > 0f && approachWeight > 0.05f)
                phase = BallApproach.ContactLockedStartPhase(to, timeToBallContact, phase, approachWeight);
            return phase;
        }
        float basePhase = Clamp01(currentPhase);
        if (to.HasContact && timeToBallContact > 0f && approachWeight > 0.05f)
            basePhase = BallApproach.ContactLockedStartPhase(to, timeToBallContact, basePhase, approachWeight);
        return basePhase;
    }

    public static float AlignToNearestFootEvent(ClipMeta from, ClipMeta to, float phase)
    {
        if (from.FootPlantFrames.Length == 0 || to.FootPlantFrames.Length == 0)
            return Wrap01(phase);
        int nearest = 0;
        float bestDistance = float.MaxValue;
        for (int i = 0; i < from.FootPlantFrames.Length; i++)
        {
            float d = CircularDistance(phase, from.FootPlantFrames[i]);
            if (d < bestDistance) { bestDistance = d; nearest = i; }
        }
        float sourcePlant = from.FootPlantFrames[nearest];
        FootSide side = from.FootPlantSideAt(nearest);
        int targetIndex = -1;
        bestDistance = float.MaxValue;
        for (int i = 0; i < to.FootPlantFrames.Length; i++)
        {
            if (to.FootPlantSideAt(i) != side) continue;
            float d = CircularDistance(sourcePlant, to.FootPlantFrames[i]);
            if (d < bestDistance) { bestDistance = d; targetIndex = i; }
        }
        if (targetIndex < 0) return Wrap01(phase);
        return Wrap01(to.FootPlantFrames[targetIndex] + CircularDifference(phase, sourcePlant));
    }

    public static float AdvancePhase(ClipMeta clip, float phase, float dt, float playbackScale)
    {
        if (clip.Duration <= 1e-6f || dt <= 0f) return clip.Loop ? Wrap01(phase) : Clamp01(phase);
        float advanced = phase + dt * Math.Max(0f, playbackScale) / clip.Duration;
        return clip.Loop ? Wrap01(advanced) : Clamp01(advanced);
    }

    public static float ContactAlignedPlaybackScale(ClipMeta clip, float secondsUntilContact)
    {
        if (!clip.HasContact || clip.ContactFraction <= 0f || secondsUntilContact <= .001f) return 1f;
        return ActionTiming.ContactAlignedPlaybackScale(clip.Duration, clip.ContactFraction, secondsUntilContact);
    }

    private ClipMeta? SelectBest(ClipCategory category, BallState ball, float speed,
        float turnRate, float bodyTypeFactor, string? styleTag,
        float approachWeight = 0f, float timeToBallContact = -1f)
    {
        ClipMeta? best = null;
        float bestScore = float.MaxValue;
        bool exactBallStateExists = false;
        bool neutralBallStateExists = false;
        foreach (var c in _ordered)
        {
            if (c.Category != category) continue;
            if (c.BallState == ball) exactBallStateExists = true;
            if (c.BallState == BallState.None) neutralBallStateExists = true;
        }
        foreach (var c in _ordered)
        {
            if (c.Dedicated) continue;
            if (c.Category != category || (exactBallStateExists && c.BallState != ball)
                || (!exactBallStateExists && neutralBallStateExists && c.BallState != BallState.None)) continue;
            float speedError = MathF.Abs(c.PreferredSpeed - speed) * Math.Clamp(bodyTypeFactor, .5f, 1.5f);
            float turnError = MathF.Abs(c.PreferredTurnRate - turnRate) * .35f;
            float rootError = MathF.Abs(c.RootVelocityAvg.Length() - speed) * .15f;
            float tagBonus = styleTag != null && Array.Exists(c.Tags, t =>
                string.Equals(t, styleTag, StringComparison.OrdinalIgnoreCase)) ? -.1f : 0f;
            float score = speedError + turnError + rootError + tagBonus
                + (IsLocomotion(c.Category) ? CadenceCost(c, speed) * CadenceWeight : 0f);
            if (approachWeight > 0.05f)
            {
                score += BallApproach.ContactTimingCost(c, timeToBallContact) * approachWeight;
                score += BallApproach.StrideShorteningCost(c, speed, approachWeight);
            }
            if (score < bestScore) { bestScore = score; best = c; }
        }
        return best;
    }

    private static float PlaybackScale(ClipMeta clip, float speed, PlayerIntent intent, float secondsUntilContact,
        float phase = 0f)
    {
        if (clip.HasContact && secondsUntilContact > .001f)
        {
            float remaining = (clip.ContactFraction - Clamp01(phase)) * clip.Duration;
            if (remaining > .01f) return Math.Clamp(remaining / secondsUntilContact, .4f, 3f);
            return 1f;
        }
        return LocomotionPlaybackScale(clip, speed);
    }

    /// <summary>Playback rate of a locomotion loop at a ground speed: stride-matched when the
    /// clip's stride speed is baked (planted feet stay put), else relative to PreferredSpeed.</summary>
    /// <summary>Fastest a locomotion loop may cycle (two steps a cycle): 2.3 = 4.6 steps a second.</summary>
    public const float MaxCyclesPerSecond = 2.3f;
    /// <summary>Weight of CadenceCost in clip selection (1.0 ~ a 1 m/s preferred-speed miss per e-fold of cadence error).</summary>
    public const float CadenceWeight = 2.5f;
    /// <summary>Weight of CadenceCost in the motion-database search (its costs are normalised feature distances).</summary>
    public const float SearchCadenceWeight = 1f;

    public static float LocomotionPlaybackScale(ClipMeta clip, float speed)
    {
        if (!IsLocomotion(clip.Category)) return 1f;
        float basis = clip.StrideSpeed > .2f ? clip.StrideSpeed : clip.PreferredSpeed;
        // #758 "pedalling": a short close-control carry loop (0.64-0.72 s) stride-matched to a 5.5 m/s run
        // cycled 2.7 times a second - 5.4 steps a second, faster than a sprinter's legs turn over.  No loop
        // plays faster than MaxCyclesPerSecond (4.6 steps/s); past that the stride is too short for the speed
        // and the database should be choosing a longer-striding clip.
        float max = clip.Duration > .05f ? MathF.Min(2.8f, MaxCyclesPerSecond * clip.Duration) : 2.8f;
        if (basis <= .1f) return 1f;
        float rate = Math.Clamp(speed / basis, .45f, MathF.Max(.45f, max));
        return CadenceBand(rate, clip.Duration, speed);
    }

    /// <summary>Steps a second a real footballer takes at a ground speed (m/s): ~1.8 walking, ~2.7 jogging,
    /// ~3.1 at 6 m/s, ~4.3 flat out (Cavanagh &amp; Kram 1989; Weyand et al. 2000; Nummela et al. 2007).</summary>
    public static float RealCadence(float speed)
    {
        ReadOnlySpan<float> v = stackalloc float[] { 0f, 1f, 1.5f, 2.2f, 3f, 4f, 5f, 6f, 7f, 8f, 9f, 10f };
        ReadOnlySpan<float> c = stackalloc float[] { 1.5f, 1.8f, 1.95f, 2.45f, 2.65f, 2.78f, 2.92f, 3.1f, 3.38f, 3.75f, 4.25f, 4.6f };
        if (speed <= v[0]) return c[0];
        for (int i = 1; i < v.Length; i++)
            if (speed <= v[i]) return c[i - 1] + (c[i] - c[i - 1]) * (speed - v[i - 1]) / (v[i] - v[i - 1]);
        return c[^1];
    }

    /// <summary>How far a loop's leg turnover may stray from a real runner's at that speed (±).</summary>
    public const float CadenceTolerance = .30f;

    /// <summary>#758 (owner, 12 Dec: "players sometimes glide without moving"): stride-matching alone let a long-striding
    /// clip at a jog step at 0.7x a real runner's rate (gliding) and a short-striding one at 1.3-1.8x (whirling legs).
    /// A loop (two steps a cycle) now turns over within ±CadenceTolerance of RealCadence(speed); the clip choice
    /// (see CadenceCost) keeps the stride that is left to make up small.</summary>
    public static float CadenceBand(float rate, float duration, float speed)
    {
        if (duration <= .05f || speed < .8f) return rate;
        float real = RealCadence(speed) * .5f * duration;   // playback rate at which the loop steps like a person
        return Math.Clamp(rate, real * (1f - CadenceTolerance), real * (1f + CadenceTolerance));
    }

    /// <summary>Stride-matched turnover further than this from a real runner's (as |ln ratio|: ln 1.3) rules a loop
    /// out of the search whenever another loop fits: its features (a sprint's long trajectory) can otherwise beat
    /// every jog row at 3.5 m/s, and the legs bound along at 0.7x a person's step rate (#758 "gliding").</summary>
    public const float CadenceRuleOut = .2624f;

    private static float SearchCadencePenalty(float cadenceCost) =>
        cadenceCost * SearchCadenceWeight + (cadenceCost > CadenceRuleOut ? 100f : 0f);

    /// <summary>Selection cost of a loop whose stride-matched turnover differs from a real runner's: |ln ratio|.</summary>
    public static float CadenceCost(ClipMeta clip, float speed)
    {
        if (!clip.Loop || clip.Duration <= .05f || clip.StrideSpeed <= .2f || speed < .8f) return 0f;
        float real = RealCadence(speed) * .5f * clip.Duration;
        return MathF.Abs(MathF.Log(speed / clip.StrideSpeed / real));
    }

    private void CommitTransition(MotionState state)
    {
        if (state.NextClipId.Length == 0) return;
        state.CurrentClipId = state.NextClipId;
        state.Phase = state.NextPhase;
        state.NextClipId = "";
        state.NextPhase = state.Phase;
        state.CrossfadeRemaining = 0f;
        state.BlendWeight = 1f;
        Metrics.TransitionEvents++;
    }

    public const float PlantEdgeThreshold = 0.5f;

    private void UpdateFootPlants(MotionState state, ClipMeta? clip, float phase)
    {
        float prevL = state.PlantWeightLeft;
        float prevR = state.PlantWeightRight;
        state.PrevPlantWeightLeft = prevL;
        state.PrevPlantWeightRight = prevR;
        state.FootPlantedLeft = state.FootPlantedRight = false;
        state.PlantWeightLeft = 0f;
        state.PlantWeightRight = 0f;
        if (clip == null) return;

        state.PlantWeightLeft = clip.SamplePlantWeight(true, phase);
        state.PlantWeightRight = clip.SamplePlantWeight(false, phase);

        if (clip.HasPlantCurves || clip.FootPlantFrames.Length == 0)
        {
            state.FootPlantedLeft = state.PlantWeightLeft >= PlantEdgeThreshold;
            state.FootPlantedRight = state.PlantWeightRight >= PlantEdgeThreshold;
        }
        else
        {
            for (int i = 0; i < clip.FootPlantFrames.Length; i++)
            {
                if (!NearPlant(phase, clip.FootPlantFrames[i])) continue;
                if (clip.FootPlantSideAt(i) == FootSide.Left) state.FootPlantedLeft = true;
                else state.FootPlantedRight = true;
            }
            if (state.FootPlantedLeft) state.PlantWeightLeft = MathF.Max(state.PlantWeightLeft, 1f);
            if (state.FootPlantedRight) state.PlantWeightRight = MathF.Max(state.PlantWeightRight, 1f);
        }

        if (state.PlantWeightLeft >= PlantEdgeThreshold && prevL < PlantEdgeThreshold)
        {
            state.FootstepLeft = true;
            Metrics.RecordFootstep();
        }
        if (state.PlantWeightRight >= PlantEdgeThreshold && prevR < PlantEdgeThreshold)
        {
            state.FootstepRight = true;
            Metrics.RecordFootstep();
        }
    }

    private static bool NearPlant(float phase, float plant) => CircularDistance(phase, plant) <= .035f;
    private static bool Crossed(float before, float after, float eventPhase, bool loop) =>
        loop ? (before <= after ? before < eventPhase && after >= eventPhase
                                : eventPhase > before || eventPhase <= after)
             : before < eventPhase && after >= eventPhase;
    private static float CircularDistance(float a, float b) => MathF.Abs(CircularDifference(a, b));
    private static float CircularDifference(float a, float b)
    {
        float d = (a - b) % 1f;
        if (d > .5f) d -= 1f;
        if (d < -.5f) d += 1f;
        return d;
    }
    private static float MoveToward(float current, float target, float maxDelta)
    {
        if (MathF.Abs(target - current) <= maxDelta) return target;
        return current + MathF.Sign(target - current) * maxDelta;
    }
    private static float Wrap01(float v) => v - MathF.Floor(v);
    private static float Clamp01(float v) => Math.Clamp(v, 0f, 1f);
    private static bool IsOneShot(ClipCategory c) => c is ClipCategory.FirstTouch or ClipCategory.Cut
        or ClipCategory.Kick or ClipCategory.Pass or ClipCategory.Tackle or ClipCategory.KeeperDive
        or ClipCategory.Celebrate or ClipCategory.Recovery;
    private static bool IsLocomotion(ClipCategory c) => c is ClipCategory.Locomotion or ClipCategory.Idle;
}
