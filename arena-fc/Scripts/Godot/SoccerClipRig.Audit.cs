// SoccerClipRig.Audit.cs - automatic pose audit (#758, owner 13 Dec: "where is the player on the right left leg?").
//
// The owner keeps finding odd poses by eye in renders: a forearm through the chest, a leg that vanished behind a
// player running away.  This checks every drawn pose (after clips, IK and the HD drivers) for the kinds of fault
// a camera shows, so they are measured in every CI match instead of found in a render:
//   HandInTorso    a hand or forearm inside the torso (an arm "sticking out of the stomach")
//   LegClash       the shins or thighs passing through each other
//   KneeBackward   a knee bending the wrong way: backwards, or (bent 45+ deg) pointing in or out 60+ deg off the pelvis
//   ElbowBackward  an elbow bent backwards by more than 12 deg
//   HeelTuck       the heel kicked up within 22 cm of the hip joint: from behind, the shin vanishes
//   FootUnderTurf  a boot's sole more than 3 cm into the grass
//   HeadTwist      the head turned more than 85 deg from the chest
// GameplayReport counts them per moving player frame; ARENA_POSE_AUDIT=PATH also writes each flagged pose's bone
// transforms (JSON lines) so Tools/pose_audit_sheet.py can draw it from four camera angles.
using System;
using System.Collections.Generic;
using System.Text;
using Godot;

namespace ArenaFC.GodotGame;

[Flags]
public enum PoseFault
{
    None = 0, HandInTorso = 1, LegClash = 2, KneeBackward = 4, ElbowBackward = 8, HeelTuck = 16, FootUnderTurf = 32,
    HeadTwist = 64,
}

public sealed partial class SoccerClipRig
{
    public static readonly string[] PoseFaultNames =
        { "hand_in_torso", "leg_clash", "knee_backward", "elbow_backward", "heel_tuck", "foot_under_turf", "head_twist" };

    // torso: an elliptical cylinder from the hips to the neck; half-width / half-depth of a footballer's trunk
    // a little inside the skin, so only real penetration counts
    public const float TorsoHalfWidth = .13f, TorsoHalfDepth = .085f;
    public const float ShinClash = .075f, ThighClash = .11f, HeelTuckDist = .22f;

    private Vector3 BoneWorld(string name)
    {
        int b = Skel!.FindBone(name);
        return b < 0 ? Vector3.Zero : Skel.GlobalTransform * Skel.GetBoneGlobalPose(b).Origin;
    }

    private Basis BoneBasisWorld(string name)
    {
        int b = Skel!.FindBone(name);
        return b < 0 ? Basis.Identity : (Skel.GlobalTransform.Basis * Skel.GetBoneGlobalPose(b).Basis).Orthonormalized();
    }

    internal static float SegDist(Vector3 p1, Vector3 q1, Vector3 p2, Vector3 q2)
    {
        Vector3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
        float a = d1.Dot(d1), e = d2.Dot(d2), f = d2.Dot(r);
        float s, t;
        if (a <= 1e-9f && e <= 1e-9f) return r.Length();
        if (a <= 1e-9f) { s = 0; t = Mathf.Clamp(f / e, 0, 1); }
        else
        {
            float c = d1.Dot(r);
            if (e <= 1e-9f) { t = 0; s = Mathf.Clamp(-c / a, 0, 1); }
            else
            {
                float b = d1.Dot(d2), den = a * e - b * b;
                s = den > 1e-9f ? Mathf.Clamp((b * f - c * e) / den, 0, 1) : 0;
                t = (b * s + f) / e;
                if (t < 0) { t = 0; s = Mathf.Clamp(-c / a, 0, 1); }
                else if (t > 1) { t = 1; s = Mathf.Clamp((b - c) / a, 0, 1); }
            }
        }
        return ((p1 + d1 * s) - (p2 + d2 * t)).Length();
    }

    /// <summary>True when point p is inside the torso: an elliptical cylinder along hips->neck, its cross-section
    /// in the chest's side (X) and forward (Z) axes.</summary>
    internal static bool InTorso(Vector3 p, Vector3 hips, Vector3 neck, Basis chest)
    {
        Vector3 ax = neck - hips;
        float len2 = ax.LengthSquared();
        if (len2 < 1e-6f) return false;
        float t = (p - hips).Dot(ax) / len2;
        if (t < .05f || t > .95f) return false;
        Vector3 o = p - (hips + ax * t);
        float ox = o.Dot(chest.X.Normalized()), oz = o.Dot(chest.Z.Normalized());
        return ox * ox / (TorsoHalfWidth * TorsoHalfWidth) + oz * oz / (TorsoHalfDepth * TorsoHalfDepth) < 1f;
    }

    /// <summary>Signed hinge bend (rad): + the natural way (knee: shin back, elbow: forearm forward), - backwards.
    /// side: the hinge axis (the parent bone's world X).</summary>
    internal static float HingeBend(Vector3 a, Vector3 b, Vector3 c, Vector3 side, bool knee)
    {
        Vector3 u = (b - a).Normalized(), v = (c - b).Normalized();
        float ang = Mathf.Acos(Mathf.Clamp(u.Dot(v), -1f, 1f));
        float s = u.Cross(v).Dot(side);
        // a knee flexes the shin backward: rotation about +X (side) is positive for the shin swinging back
        return (knee ? (s >= 0 ? 1 : -1) : (s <= 0 ? 1 : -1)) * ang;
    }

    /// <summary>Audit the pose as drawn now.  detail: per-fault numbers for the log.</summary>
    public PoseFault AuditPose(out string detail)
    {
        detail = "";
        if (Skel == null || Skel.FindBone("Hips") < 0) return PoseFault.None;
        var f = PoseFault.None;
        var sb = new StringBuilder();
        Vector3 hips = BoneWorld("Hips"), neck = BoneWorld("Neck");
        Basis chest = BoneBasisWorld("Chest");
        foreach (var s in new[] { "L", "R" })
        {
            Vector3 sh = BoneWorld(s + "UpperArm"), el = BoneWorld(s + "Forearm"), wr = BoneWorld(s + "Hand");
            Vector3 handMid = Skel.FindBone(s + "Middle1") >= 0 ? (wr + BoneWorld(s + "Middle1")) * .5f
                                                               : wr + (wr - el).Normalized() * .05f;
            if (InTorso(handMid, hips, neck, chest) || InTorso((el + wr) * .5f, hips, neck, chest))
            { f |= PoseFault.HandInTorso; sb.Append($" hand{s}"); }
            float elbow = HingeBend(sh, el, wr, BoneBasisWorld(s + "UpperArm").X, false);
            if (elbow < -Mathf.DegToRad(12f)) { f |= PoseFault.ElbowBackward; sb.Append($" elbow{s}={Mathf.RadToDeg(elbow):F0}"); }
            Vector3 hp = BoneWorld(s + "Thigh"), kn = BoneWorld(s + "Shin"), an = BoneWorld(s + "Foot");
            // the knee bends in the leg's own plane, which turns with the hip a little: measured against the pelvis'
            // side axis, a bend over 20 deg whose plane is more than 60 deg off (a knee pointing in, out or back) or
            // a straight knee bent backwards more than 8 deg is wrong
            Vector3 tu = (kn - hp).Normalized(), sv = (an - kn).Normalized();
            float bendAng = Mathf.Acos(Mathf.Clamp(tu.Dot(sv), -1f, 1f));
            Vector3 hx = BoneBasisWorld("Hips").X.Normalized();
            float plane = bendAng > 1e-3f ? tu.Cross(sv).Normalized().Dot(hx) : 1f;
            if ((bendAng > Mathf.DegToRad(45f) && plane < .5f) || (bendAng > Mathf.DegToRad(8f) && plane < -.5f))
            { f |= PoseFault.KneeBackward; sb.Append($" knee{s}={Mathf.RadToDeg(bendAng):F0}/{plane:F2}"); }
            float tuck = (an - hp).Length();
            if (tuck < HeelTuckDist) { f |= PoseFault.HeelTuck; sb.Append($" tuck{s}={tuck:F2}"); }
        }
        Vector3 lh = BoneWorld("LThigh"), lk = BoneWorld("LShin"), la = BoneWorld("LFoot");
        Vector3 rh = BoneWorld("RThigh"), rk = BoneWorld("RShin"), ra = BoneWorld("RFoot");
        float shins = SegDist(lk, la, rk, ra), thighs = SegDist(lh + (lk - lh) * .25f, lk, rh + (rk - rh) * .25f, rk);
        if (shins < ShinClash || thighs < ThighClash) { f |= PoseFault.LegClash; sb.Append($" shins={shins:F2} thighs={thighs:F2}"); }
        if (BootSegments(out var bh, out var bt, out var ch, out var ct))
        {
            float low = Mathf.Min(Mathf.Min(bh.Y, bt.Y), Mathf.Min(ch.Y, ct.Y)) - .05f;
            if (low < -.03f) { f |= PoseFault.FootUnderTurf; sb.Append($" sole={low:F2}"); }
        }
        // head forward in the chest's frame
        var hf = chest.Inverse() * BoneBasisWorld("Head").Z;
        float yaw = Mathf.Abs(Mathf.Atan2(hf.X, hf.Z));
        if (yaw > Mathf.DegToRad(85f)) { f |= PoseFault.HeadTwist; sb.Append($" head={Mathf.RadToDeg(yaw):F0}"); }
        detail = sb.ToString();
        return f;
    }

    // ---------------------------------------------------------------------------------------------------------
    // Pose guard: corrects, before foot IK, the faults the audit found in clips (seed-2026 match, 13 Dec):
    // knees pointing sideways (soccer_scd_carry_01, every stride), shins passing through each other (cx_jog /
    // cx_walk / vo_run loops), elbows bent backwards (ss_walk_rushed / proud).  Works on local rotations (rest
    // rotations are identity), so it never reads a stale global pose.
    // ---------------------------------------------------------------------------------------------------------
    public const float KneePlaneTolerance = .61f;   // 35 deg: a footballer's hip turns the knee in or out this much
    public const float ShinGap = .085f;             // centre-line gap the guard keeps between the shins
    public const float ElbowBackLimit = .17f;       // 10 deg of elbow hyperextension

    /// <summary>The twist (rad, about the thigh u) that brings the knee's bend plane normal n round to within tol
    /// of the pelvis side axis x; 0 when it is within tol.</summary>
    internal static float KneePlaneCorrection(Vector3 u, Vector3 n, Vector3 x, float tol)
    {
        Vector3 xp = x - u * u.Dot(x);
        if (xp.LengthSquared() < 1e-6f) return 0f;
        xp = xp.Normalized();
        float phi = Mathf.Atan2(u.Dot(n.Cross(xp)), n.Dot(xp));
        float over = Mathf.Abs(phi) - tol;
        return over > 0 ? Mathf.Sign(phi) * over : 0f;
    }

    /// <summary>A bone's rotation in skeleton space from the local pose rotations (rest rotations are identity),
    /// so it reflects this frame's changes even before the skeleton recomputes its global poses.</summary>
    internal Quaternion ChainRotation(int b)
    {
        var q = Quaternion.Identity;
        // (animation keys are not exactly unit length; Godot's quaternion * vector throws on an unnormalised one)
        for (int i = b; i >= 0; i = Skel!.GetBoneParent(i)) q = (Skel.GetBonePoseRotation(i).Normalized() * q).Normalized();
        return q;
    }

    private void KeepFoot(int thigh, int shin, int foot, Quaternion thighNew)
    {
        var qt = Skel!.GetBonePoseRotation(thigh); var qs = Skel.GetBonePoseRotation(shin); var qf = Skel.GetBonePoseRotation(foot);
        var keep = qt * qs * qf;
        Skel.SetBonePoseRotation(thigh, thighNew.Normalized());
        Skel.SetBonePoseRotation(foot, ((thighNew * qs).Inverse() * keep).Normalized());
    }

    /// <summary>Counts of corrections since start, for the report: knee plane, shin gap, elbow.</summary>
    public static long GuardKnee, GuardShins, GuardElbow;

    internal void PoseGuard()
    {
        if (Skel == null) return;
        int[] th = { Skel.FindBone("LThigh"), Skel.FindBone("RThigh") }, sh = { Skel.FindBone("LShin"), Skel.FindBone("RShin") };
        int[] ft = { Skel.FindBone("LFoot"), Skel.FindBone("RFoot") };
        if (th[0] < 0 || th[1] < 0 || sh[0] < 0 || sh[1] < 0 || ft[0] < 0 || ft[1] < 0) return;
        var hipO = new Vector3[2]; var knee = new Vector3[2]; var ank = new Vector3[2];
        for (int i = 0; i < 2; i++)
        {
            Vector3 dt = RestOrigin(sh[i]), ds = RestOrigin(ft[i]);
            var qt = Skel.GetBonePoseRotation(th[i]); var qs = Skel.GetBonePoseRotation(sh[i]);
            Vector3 u = (qt * dt).Normalized(), v = (qt * (qs * ds)).Normalized();
            float bend = Mathf.Acos(Mathf.Clamp(u.Dot(v), -1f, 1f));
            if (bend > Mathf.DegToRad(20f))
            {
                float c = KneePlaneCorrection(u, u.Cross(v).Normalized(), new Vector3(1, 0, 0), KneePlaneTolerance);
                if (c != 0f) { KeepFoot(th[i], sh[i], ft[i], new Quaternion(u, c) * qt); GuardKnee++; }
            }
            qt = Skel.GetBonePoseRotation(th[i]);
            hipO[i] = RestOrigin(th[i]);
            knee[i] = hipO[i] + qt * dt;
            ank[i] = knee[i] + qt * (qs * ds);
        }
        float d = SegDist(knee[0], ank[0], knee[1], ank[1]);
        if (d < ShinGap)
        {
            int sw = ank[0].Y > ank[1].Y ? 0 : 1;                 // the swing leg (higher ankle) moves out
            Vector3 c = ank[sw] - hipO[sw];
            float lever = Mathf.Max(.3f, new Vector2(c.X, c.Y).Length());
            float a = Mathf.Min(.25f, (ShinGap - d) / lever) * (sw == 0 ? -1f : 1f);
            var qt = Skel.GetBonePoseRotation(th[sw]);
            KeepFoot(th[sw], sh[sw], ft[sw], new Quaternion(new Vector3(0, 0, 1), a) * qt);
            GuardShins++;
        }
        foreach (var s in new[] { "L", "R" })
        {
            int ua = Skel.FindBone(s + "UpperArm"), fa = Skel.FindBone(s + "Forearm"), hd = Skel.FindBone(s + "Hand");
            if (ua < 0 || fa < 0 || hd < 0) continue;
            Vector3 u = RestOrigin(fa).Normalized();
            var qe = Skel.GetBonePoseRotation(fa);
            Vector3 v = (qe * RestOrigin(hd)).Normalized();
            float bend = Mathf.Acos(Mathf.Clamp(u.Dot(v), -1f, 1f));
            if (bend <= ElbowBackLimit || u.Cross(v).Dot(new Vector3(1, 0, 0)) <= 0) continue;   // bent the natural way
            Vector3 w = (v - u * u.Dot(v)).Normalized();
            Vector3 target = u * Mathf.Cos(ElbowBackLimit) + w * Mathf.Sin(ElbowBackLimit);
            Skel.SetBonePoseRotation(fa, (new Quaternion(v, target) * qe).Normalized());
            GuardElbow++;
        }
    }

    // ---------------------------------------------------------------------------------------------------------
    // Arm swing tracker (#758, owner 13 Dec: "the players run without their arms moving sometimes it's just their
    // arms stuck out in front").  Per frame, each upper arm's forward pitch in the chest's frame (+ in front) and
    // each elbow's bend; over the last ArmWindow seconds of running a real runner's arms swing 30+ deg each, in
    // opposition (left forward while right back).
    // ---------------------------------------------------------------------------------------------------------
    public const float ArmWindow = .7f;
    private readonly Queue<(float t, float l, float r, float fl, float fr)> _armHist = new();
    private float _armClock;

    /// <summary>Upper arm forward pitch (deg) in the chest's frame, from the local chain (never stale).</summary>
    internal float UpperArmPitch(string side)
    {
        int ch = Skel!.FindBone("Chest"), ua = Skel.FindBone(side + "UpperArm"), fa = Skel.FindBone(side + "Forearm");
        if (ch < 0 || ua < 0 || fa < 0) return 0f;
        var d = ChainRotation(ch).Inverse() * (ChainRotation(ua) * Skel.GetBoneRest(fa).Origin);
        return Mathf.RadToDeg(Mathf.Atan2(d.Z, -d.Y));
    }

    /// <summary>Forearm forward pitch (deg) in the chest's frame: 0 hanging down, 90 level in front.</summary>
    internal float ForearmPitch(string side)
    {
        int ch = Skel!.FindBone("Chest"), fa = Skel.FindBone(side + "Forearm"), hd = Skel.FindBone(side + "Hand");
        if (ch < 0 || fa < 0 || hd < 0) return 0f;
        var d = ChainRotation(ch).Inverse() * (ChainRotation(fa) * Skel.GetBoneRest(hd).Origin);
        return Mathf.RadToDeg(Mathf.Atan2(d.Z, -d.Y));
    }

    /// <summary>Smaller forearm sweep (deg) of the two arms over the last window (see TrackArms).</summary>
    public float LastForearmSweep { get; private set; }

    /// <summary>Feed one frame (only while running); -> (range L, range R, L-R correlation) over the window, or
    /// null until the window is full.</summary>
    public (float rangeL, float rangeR, float corr)? TrackArms(float dt, bool running)
    {
        if (Skel == null) return null;
        if (!running) { _armHist.Clear(); return null; }
        _armClock += dt;
        _armHist.Enqueue((_armClock, UpperArmPitch("L"), UpperArmPitch("R"), ForearmPitch("L"), ForearmPitch("R")));
        while (_armHist.Count > 0 && _armHist.Peek().t < _armClock - ArmWindow) _armHist.Dequeue();
        if (_armHist.Count < 12 || _armClock - _armHist.Peek().t < ArmWindow * .9f) return null;
        float minL = 999, maxL = -999, minR = 999, maxR = -999, sl = 0, sr = 0;
        float fminL = 999, fmaxL = -999, fminR = 999, fmaxR = -999;
        foreach (var (_, l, r, fl, fr) in _armHist)
        {
            minL = Mathf.Min(minL, l); maxL = Mathf.Max(maxL, l); minR = Mathf.Min(minR, r); maxR = Mathf.Max(maxR, r); sl += l; sr += r;
            fminL = Mathf.Min(fminL, fl); fmaxL = Mathf.Max(fmaxL, fl); fminR = Mathf.Min(fminR, fr); fmaxR = Mathf.Max(fmaxR, fr);
        }
        LastForearmSweep = Mathf.Min(fmaxL - fminL, fmaxR - fminR);
        int n = _armHist.Count; sl /= n; sr /= n;
        float cov = 0, vl = 0, vr = 0;
        foreach (var (_, l, r, _, _) in _armHist) { cov += (l - sl) * (r - sr); vl += (l - sl) * (l - sl); vr += (r - sr) * (r - sr); }
        float corr = vl > 1e-3f && vr > 1e-3f ? cov / Mathf.Sqrt(vl * vr) : 1f;
        return (maxL - minL, maxR - minR, corr);
    }

    /// <summary>Every bone's world transform as JSON (name, 12 numbers: basis columns then origin), for drawing a
    /// flagged pose offline.</summary>
    public string PoseJson()
    {
        if (Skel == null) return "[]";
        var sb = new StringBuilder("[");
        var g = Skel.GlobalTransform;
        for (int b = 0; b < Skel.GetBoneCount(); b++)
        {
            var t = g * Skel.GetBoneGlobalPose(b);
            if (b > 0) sb.Append(',');
            sb.Append($"[\"{Skel.GetBoneName(b)}\"");
            foreach (var v in new[] { t.Basis.X, t.Basis.Y, t.Basis.Z, t.Origin })
                sb.Append(System.FormattableString.Invariant($",{v.X:F5},{v.Y:F5},{v.Z:F5}"));
            sb.Append(']');
        }
        return sb.Append(']').ToString();
    }
}
