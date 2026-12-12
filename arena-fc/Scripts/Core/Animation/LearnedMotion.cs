using System;
using System.Collections.Generic;
using System.IO;
using System.Numerics;
using System.Text;
using System.Text.Json;

namespace ArenaFC.Core.Animation;

/// <summary>
/// Learned Motion Matching (#385): small trained networks that stand in for the pose database
/// (decompressor), clip playback (stepper) and the nearest-neighbour search (projector).
/// An original implementation of Holden et al. 2020; weights come from Tools/lmm/train.py in
/// the "LMM1" format.  Plain C#, no ML runtime, presentation-only: nothing here feeds the
/// simulation, so match state hashes are the same with it on or off.
/// </summary>
public sealed class LearnedMotionModel
{
    public const string Magic = "LMM1";
    public int Features { get; }
    public int Latent { get; }
    public int PoseSize { get; }
    public int Bones { get; }
    public int Fps { get; }
    public Mlp Decompressor { get; }
    public Mlp Stepper { get; }
    public Mlp Projector { get; }
    public IReadOnlyList<string> TrainedOn { get; }
    /// <summary>Optional: raw MotionFeatureLayout values -> the weighted, z-scored X the nets use.</summary>
    public float[]? FeatureMean { get; }
    public float[]? FeatureStd { get; }
    public float[]? FeatureScale { get; }

    private LearnedMotionModel(JsonElement h, float[] w)
    {
        Features = h.GetProperty("features").GetInt32();
        Latent = h.GetProperty("latent").GetInt32();
        PoseSize = h.GetProperty("pose").GetInt32();
        Bones = h.GetProperty("bones").GetInt32();
        Fps = h.TryGetProperty("fps", out var f) ? f.GetInt32() : 30;
        Mlp? dec = null, step = null, proj = null;
        foreach (var n in h.GetProperty("networks").EnumerateArray())
        {
            var m = Mlp.From(n, w);
            switch (n.GetProperty("name").GetString())
            {
                case "decompressor": dec = m; break;
                case "stepper": step = m; break;
                case "projector": proj = m; break;
            }
        }
        Decompressor = dec ?? throw new InvalidDataException("LMM1: no decompressor");
        Stepper = step ?? throw new InvalidDataException("LMM1: no stepper");
        Projector = proj ?? throw new InvalidDataException("LMM1: no projector");
        if (Decompressor.Inputs != Features + Latent || Decompressor.Outputs != PoseSize
            || Stepper.Inputs != Features + Latent || Stepper.Outputs != Features + Latent
            || Projector.Inputs != Features || Projector.Outputs != Features + Latent)
            throw new InvalidDataException("LMM1: network shapes do not match the header");
        var trained = new List<string>();
        if (h.TryGetProperty("trained_on", out var t))
            foreach (var s in t.EnumerateArray()) trained.Add(s.GetString() ?? "");
        TrainedOn = trained;
        if (h.TryGetProperty("feature_norm", out var fn))
        {
            FeatureMean = Floats(fn.GetProperty("mean"));
            FeatureStd = Floats(fn.GetProperty("std"));
            FeatureScale = Floats(fn.GetProperty("scale"));
        }
    }

    private static float[] Floats(JsonElement a)
    {
        var r = new float[a.GetArrayLength()];
        int i = 0;
        foreach (var v in a.EnumerateArray()) r[i++] = v.GetSingle();
        return r;
    }

    public static LearnedMotionModel Load(byte[] bytes)
    {
        if (bytes.Length < 8 || Encoding.ASCII.GetString(bytes, 0, 4) != Magic)
            throw new InvalidDataException("not an LMM1 file");
        int hl = BitConverter.ToInt32(bytes, 4);
        using var doc = JsonDocument.Parse(new ReadOnlyMemory<byte>(bytes, 8, hl));
        int start = 8 + hl, count = (bytes.Length - start) / 4;
        var w = new float[count];
        Buffer.BlockCopy(bytes, start, w, 0, count * 4);
        if (!BitConverter.IsLittleEndian)
            for (int i = 0; i < count; i++)
            {
                var b = BitConverter.GetBytes(w[i]); Array.Reverse(b); w[i] = BitConverter.ToSingle(b, 0);
            }
        return new LearnedMotionModel(doc.RootElement.Clone(), w);
    }

    /// <summary>Raw MotionFeatureLayout values -> X (weighted, z-scored).</summary>
    public void NormalizeFeatures(ReadOnlySpan<float> raw, Span<float> x)
    {
        if (FeatureMean == null || FeatureStd == null || FeatureScale == null)
            throw new InvalidOperationException("LMM1 file carries no feature_norm");
        for (int d = 0; d < Features; d++) x[d] = (raw[d] - FeatureMean[d]) / FeatureStd[d] * FeatureScale[d];
    }
}

/// <summary>A ReLU multilayer perceptron with input and output normalisation:
/// y = net((x - inMean) / inStd) * outStd + outMean.  Weights are row-major (out, in).</summary>
public sealed class Mlp
{
    private readonly float[] _w;
    private readonly (int inN, int outN, int w, int b)[] _layers;
    private readonly int _inMean, _inStd, _outMean, _outStd;
    private readonly float[] _a, _b;
    public int Inputs => _layers[0].inN;
    public int Outputs => _layers[^1].outN;
    public int Parameters { get; }

    private Mlp(float[] w, (int, int, int, int)[] layers, int inMean, int inStd, int outMean, int outStd)
    {
        _w = w; _layers = layers; _inMean = inMean; _inStd = inStd; _outMean = outMean; _outStd = outStd;
        int widest = 0, p = 0;
        foreach (var l in layers) { widest = Math.Max(widest, Math.Max(l.Item1, l.Item2)); p += l.Item1 * l.Item2 + l.Item2; }
        _a = new float[widest]; _b = new float[widest];
        Parameters = p;
    }

    internal static Mlp From(JsonElement n, float[] w)
    {
        if (n.TryGetProperty("activation", out var act) && act.GetString() != "relu")
            throw new InvalidDataException("LMM1: only relu networks are supported");
        var ls = new List<(int, int, int, int)>();
        foreach (var l in n.GetProperty("layers").EnumerateArray())
            ls.Add((l.GetProperty("in").GetInt32(), l.GetProperty("out").GetInt32(),
                    l.GetProperty("w").GetInt32(), l.GetProperty("b").GetInt32()));
        var m = new Mlp(w, ls.ToArray(), n.GetProperty("in_mean").GetInt32(), n.GetProperty("in_std").GetInt32(),
                        n.GetProperty("out_mean").GetInt32(), n.GetProperty("out_std").GetInt32());
        foreach (var l in ls)
            if (l.Item3 + l.Item1 * l.Item2 > w.Length || l.Item4 + l.Item2 > w.Length)
                throw new InvalidDataException("LMM1: weights are truncated");
        return m;
    }

    /// <summary>SIMD dot product (System.Numerics.Vector): the networks are ~0.5 M multiply-adds a frame.</summary>
    private static float Dot(ReadOnlySpan<float> x, ReadOnlySpan<float> y)
    {
        int n = x.Length, i = 0, w = Vector<float>.Count;
        var acc = Vector<float>.Zero;
        for (; i <= n - w; i += w) acc += new Vector<float>(x.Slice(i, w)) * new Vector<float>(y.Slice(i, w));
        float s = Vector.Dot(acc, Vector<float>.One);
        for (; i < n; i++) s += x[i] * y[i];
        return s;
    }

    /// <summary>Not thread-safe (scratch buffers are per network).</summary>
    public void Evaluate(ReadOnlySpan<float> x, Span<float> y)
    {
        var a = _a; var b = _b;
        int n = Inputs;
        for (int i = 0; i < n; i++) a[i] = (x[i] - _w[_inMean + i]) / _w[_inStd + i];
        for (int li = 0; li < _layers.Length; li++)
        {
            var (inN, outN, wo, bo) = _layers[li];
            bool last = li == _layers.Length - 1;
            for (int o = 0; o < outN; o++)
            {
                float s = _w[bo + o] + Dot(_w.AsSpan(wo + o * inN, inN), a.AsSpan(0, inN));
                b[o] = last || s > 0f ? s : 0f;
            }
            (a, b) = (b, a);
        }
        for (int o = 0; o < Outputs; o++) y[o] = a[o] * _w[_outStd + o] + _w[_outMean + o];
    }
}

/// <summary>One character's learned-motion state: the current feature vector X and latent Z.
/// Project() snaps to the best match for a query (like a database search), Advance() moves the
/// pose forward in time (like clip playback), Pose() decodes the current frame.</summary>
public sealed class LearnedMotionState
{
    private readonly LearnedMotionModel _m;
    private readonly float[] _xz, _tmp, _y, _off, _shown, _q, _proj;
    private float _carry;
    private bool _started;
    /// <summary>A new match must cost less than SwitchGain x carrying on, minus SwitchMargin (same rule as
    /// Tools/lmm/ab_eval.py), so the pose keeps playing forward instead of re-snapping on every query.</summary>
    public const float SwitchGain = .9f, SwitchMargin = .05f;
    /// <summary>Half-life (s) of the offset that smooths a switch (inertialization in pose space).</summary>
    public const float SmoothHalfLife = .1f;
    public int Switches { get; private set; }
    public LearnedMotionState(LearnedMotionModel model)
    {
        _m = model;
        _xz = new float[model.Features + model.Latent];
        _tmp = new float[_xz.Length];
        _y = new float[model.PoseSize];
        _off = new float[model.PoseSize];
        _shown = new float[model.PoseSize];
        _q = new float[model.Features];
        _proj = new float[_xz.Length];
    }
    public bool Started => _started;

    /// <summary>Forget the current pose (the character left locomotion); the next Query snaps.</summary>
    public void Reset() { _started = false; Array.Clear(_off); _carry = 0f; }

    /// <summary>The game's motion query (raw MotionFeatureLayout values, MotionState.LastQuery).  Its foot
    /// features are replaced by this character's own current ones (it is where the body is now); the
    /// projector proposes a new spot and it is taken only when clearly better than carrying on.
    /// Returns true when the pose switched (smoothed over SmoothHalfLife).</summary>
    public bool Query(ReadOnlySpan<float> rawQuery)
    {
        _m.NormalizeFeatures(rawQuery, _q);
        if (_started) for (int d = 0; d < 8; d++) _q[d] = _xz[d];
        _m.Projector.Evaluate(_q, _proj);
        float cur = 0f, nw = 0f;
        for (int d = 0; d < _m.Features; d++)
        {
            float a = _xz[d] - _q[d], b = _proj[d] - _q[d];
            cur += a * a; nw += b * b;
        }
        if (_started && !(nw < SwitchGain * cur - SwitchMargin)) return false;
        if (_started)
        {
            // keep showing what was on screen: offset = shown - new, decaying away
            _m.Decompressor.Evaluate(_xz, _y);
            for (int i = 0; i < _y.Length; i++) _off[i] += _y[i];
            Array.Copy(_proj, _xz, _xz.Length);
            _m.Decompressor.Evaluate(_xz, _y);
            for (int i = 0; i < _y.Length; i++) _off[i] -= _y[i];
            Switches++;
        }
        else Array.Copy(_proj, _xz, _xz.Length);
        _started = true; _carry = 0f;
        return true;
    }
    public ReadOnlySpan<float> FeaturesAndLatent => _xz;

    /// <summary>query: normalised X (LearnedMotionModel.NormalizeFeatures).</summary>
    public void Project(ReadOnlySpan<float> query) { _m.Projector.Evaluate(query, _xz); _carry = 0f; }

    /// <summary>Advances by dt seconds in whole stepper frames (1/fps); returns the frames taken.</summary>
    public int Advance(float dt)
    {
        float k = MathF.Exp(-MathF.Log(2f) / SmoothHalfLife * MathF.Max(0f, dt));
        for (int i = 0; i < _off.Length; i++) _off[i] *= k;
        _carry += dt * _m.Fps;
        int n = 0;
        while (_carry >= 1f)
        {
            _m.Stepper.Evaluate(_xz, _tmp);
            for (int i = 0; i < _xz.Length; i++) _xz[i] += _tmp[i];
            _carry -= 1f; n++;
        }
        return n;
    }

    /// <summary>Decodes the current pose: local rotations (bone order of soccer_rig.json), the hips'
    /// local translation and root velocity (facing space: x, z in m/s; yaw rate in rad/s).</summary>
    public void Pose(Span<Quaternion> local, out Vector3 hipsTranslation, out Vector3 rootVelocity)
    {
        _m.Decompressor.Evaluate(_xz, _y);
        for (int i = 0; i < _y.Length; i++) _shown[i] = _y[i] + _off[i];
        int nb = _m.Bones;
        for (int i = 0; i < nb; i++) local[i] = FromSixD(_shown.AsSpan(i * 6, 6));
        hipsTranslation = new Vector3(_shown[nb * 6], _shown[nb * 6 + 1], _shown[nb * 6 + 2]);
        rootVelocity = new Vector3(_y[nb * 6 + 3], _y[nb * 6 + 4], _y[nb * 6 + 5]);
    }

    /// <summary>6D (first two rotation-matrix columns) -> quaternion, Gram-Schmidt orthonormalised.</summary>
    public static Quaternion FromSixD(ReadOnlySpan<float> r)
    {
        var a = Vector3.Normalize(new Vector3(r[0], r[1], r[2]));
        var b = new Vector3(r[3], r[4], r[5]);
        b = Vector3.Normalize(b - Vector3.Dot(a, b) * a);
        var c = Vector3.Cross(a, b);
        // columns a, b, c -> System.Numerics row-vector matrix (rows are the basis vectors)
        var m = new Matrix4x4(a.X, a.Y, a.Z, 0, b.X, b.Y, b.Z, 0, c.X, c.Y, c.Z, 0, 0, 0, 0, 1);
        return Quaternion.Normalize(Quaternion.CreateFromRotationMatrix(m));
    }
}
