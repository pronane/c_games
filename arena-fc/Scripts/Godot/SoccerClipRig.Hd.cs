// SoccerClipRig.Hd.cs - drives the HD game skeleton's extra bones (#758, owner 12 Dec: "Let's do the proper
// game skeleton use makehuman or whatever you want but feed it back into sprite forge").
//
// Sprite Forge's sforge.hdskel grows the 18-bone player into a 63-bone game skeleton (clavicles, twist bones,
// 15 finger bones a hand, toes, jaw, eyes; joints placed from MakeHuman's CC0 skeleton and fitted to the mesh).
// The clips only animate the 18 core bones, so the new ones rest unless something drives them - this does,
// every frame after IK, the same model as sforge.hdskel (finger_curl, toe_bend, twist_share, clavicle_lift):
//   fingers   relaxed curl standing, a loose fist at sprint pace, a full fist celebrating, open for a keeper set
//   toes      bend up as the heel lifts so the toe stays flat on the turf at push-off
//   twists    forearm twist takes half the hand's roll, the upper arm / thigh twists take back half their own
//   clavicle  lifts above 60 deg of arm raise (the arm itself stays where the clip and IK put it)
//   eyes      pick up the part of the look at the ball the head does not turn
//   jaw       opens on a celebration and a little at a sprint
// A player GLB without the HD bones (an older build) is left exactly as it was.
using System;
using System.Collections.Generic;
using ArenaFC.Core;
using Godot;

namespace ArenaFC.GodotGame;

public sealed partial class SoccerClipRig
{
    private static readonly string[] HdFingers = { "Thumb", "Index", "Middle", "Ring", "Pinky" };

    private sealed class HdSide
    {
        public int Clavicle = -1, UpperArm = -1, Forearm = -1, Hand = -1, Thigh = -1, Shin = -1, Foot = -1, Toe = -1;
        public int UpperArmTwist = -1, ForearmTwist = -1, ThighTwist = -1, ShinTwist = -1;
        public readonly List<(int bone, Vector3 axis, int finger, int joint)> Fingers = new();
        public Vector3 UpperArmAxis, ForearmAxis, ThighAxis, ShinAxis;
        public float Sign;                     // -1 left (-X), +1 right
    }

    private HdSide[]? _hd;
    internal static readonly bool HdProbe = System.Environment.GetEnvironmentVariable("ARENA_HD_PROBE") == "1";
    private int _jaw = -1, _eyeL = -1, _eyeR = -1;
    private float _hdCurl = 1f, _hdJaw;
    private float _eyeYaw, _eyePitch;

    /// <summary>True when the player model carries the HD game skeleton (Sprite Forge sforge.hdskel).</summary>
    public bool HasHdSkeleton => _hd != null;

    /// <summary>Last toe bend (rad) per side, for tests and probes: [0] left, [1] right.</summary>
    public readonly float[] HdToeBend = new float[2];
    /// <summary>Last finger curl multiplier (1 = relaxed hand).</summary>
    public float HdCurl => _hdCurl;

    private Vector3 RestOrigin(int b) => b >= 0 ? Skel!.GetBoneRest(b).Origin : Vector3.Zero;

    private Vector3 RestGlobal(int b)
    {
        var p = Vector3.Zero;
        for (int i = b; i >= 0; i = Skel!.GetBoneParent(i)) p += Skel.GetBoneRest(i).Origin;
        return p;
    }

    private void SetupHd()
    {
        _hd = null;
        if (Skel == null || Skel.FindBone("LIndex1") < 0 || Skel.FindBone("RToe") < 0) return;
        var sides = new HdSide[2];
        for (int si = 0; si < 2; si++)
        {
            string s = si == 0 ? "L" : "R";
            var h = new HdSide
            {
                Sign = si == 0 ? -1f : 1f,
                Clavicle = Skel.FindBone(s + "Clavicle"), UpperArm = Skel.FindBone(s + "UpperArm"),
                Forearm = Skel.FindBone(s + "Forearm"), Hand = Skel.FindBone(s + "Hand"),
                Thigh = Skel.FindBone(s + "Thigh"), Shin = Skel.FindBone(s + "Shin"), Foot = Skel.FindBone(s + "Foot"),
                Toe = Skel.FindBone(s + "Toe"),
                UpperArmTwist = Skel.FindBone(s + "UpperArmTwist"), ForearmTwist = Skel.FindBone(s + "ForearmTwist"),
                ThighTwist = Skel.FindBone(s + "ThighTwist"), ShinTwist = Skel.FindBone(s + "ShinTwist"),
            };
            h.UpperArmAxis = RestOrigin(h.Forearm).Normalized();
            h.ForearmAxis = RestOrigin(h.Hand).Normalized();
            h.ThighAxis = RestOrigin(h.Shin).Normalized();
            h.ShinAxis = RestOrigin(h.Foot).Normalized();
            // palm normal from the rest hand: across the knuckles, pointing to the side the thumb sits (palmar)
            Vector3 wrist = RestGlobal(h.Hand), mid = RestGlobal(Skel.FindBone(s + "Middle1"));
            Vector3 idx = RestGlobal(Skel.FindBone(s + "Index1")), pinky = RestGlobal(Skel.FindBone(s + "Pinky1"));
            Vector3 thumb = RestGlobal(Skel.FindBone(s + "Thumb2"));
            Vector3 u = (mid - wrist).Normalized();
            Vector3 palm = u.Cross(idx - pinky).Normalized();
            Vector3 tOff = thumb - wrist; tOff -= u * tOff.Dot(u);
            if (palm.Dot(tOff) < 0) palm = -palm;
            for (int f = 0; f < HdFingers.Length; f++)
                for (int k = 1; k <= 3; k++)
                {
                    int b = Skel.FindBone($"{s}{HdFingers[f]}{k}");
                    if (b < 0) continue;
                    int child = k < 3 ? Skel.FindBone($"{s}{HdFingers[f]}{k + 1}") : -1;
                    Vector3 d = child >= 0 ? RestOrigin(child) : RestOrigin(b);
                    Vector3 axis = d.Cross(palm);
                    if (axis.LengthSquared() < 1e-10f) continue;
                    h.Fingers.Add((b, axis.Normalized(), f, k));
                }
            sides[si] = h;
        }
        _hd = sides;
        _jaw = Skel.FindBone("Jaw"); _eyeL = Skel.FindBone("LEye"); _eyeR = Skel.FindBone("REye");
    }

    /// <summary>The twist part of q about a unit axis (swing-twist decomposition).</summary>
    internal static Quaternion TwistAbout(Quaternion q, Vector3 axis)
    {
        var v = new Vector3(q.X, q.Y, q.Z);
        var p = axis * v.Dot(axis);
        var t = new Quaternion(p.X, p.Y, p.Z, q.W);
        float len = t.Length();
        return len < 1e-6f ? Quaternion.Identity : t / len;
    }

    private void Pose(int b, Quaternion q) { if (b >= 0) Skel!.SetBonePoseRotation(b, q.Normalized()); }

    /// <summary>Finger curl multiplier for this player now (sforge.hdskel.finger_curl): 1 relaxed, 1.8 a loose
    /// fist at sprint pace, 2.3 a full fist celebrating, 0.35 an open hand for a keeper set for a shot.</summary>
    internal static float HdCurlTarget(float speed, string action, bool keeperSet)
    {
        if (action == "celebrate") return 2.3f;
        if (keeperSet) return .35f;
        return 1f + .8f * Mathf.Clamp((speed - 2f) / 5f, 0f, 1f);
    }

    /// <summary>Toe extension (rad) that keeps the toe flat while the heel lifts (sforge.hdskel.toe_bend):
    /// the foot's toe-down pitch, up to 50 deg, faded out once the ball of the foot is 4-10 cm off the turf.</summary>
    internal static float HdToeBendFor(float footPitchDown, float ballHeight)
    {
        float ground = 1f - Mathf.SmoothStep(.04f, .10f, ballHeight);
        return Mathf.Clamp(footPitchDown, 0f, Mathf.DegToRad(50f)) * ground;
    }

    private void DriveHdBones(PlayerState p, float speed, float dt)
    {
        if (_hd == null || Skel == null) return;
        bool keeperSet = p.IsKeeper && BallPos != System.Numerics.Vector3.Zero && Mx.FlatDist(p.Pos, BallPos) < 18f;
        _hdCurl = Mathf.Lerp(_hdCurl, HdCurlTarget(speed, p.Action, keeperSet), Mathf.Min(1f, dt * 6f));
        var skelGlobal = Skel.GlobalTransform;
        for (int si = 0; si < 2; si++)
        {
            var h = _hd[si];
            // fingers: knuckle 18, middle 28, tip 14 deg (thumb 8 / 12 / 10) times the curl
            foreach (var (b, axis, f, k) in h.Fingers)
            {
                float deg = f == 0 ? (k == 1 ? 8f : k == 2 ? 12f : 10f) : (k == 1 ? 18f : k == 2 ? 28f : 14f);
                Pose(b, new Quaternion(axis, Mathf.DegToRad(deg * _hdCurl)));
            }
            // twist bones
            if (h.ForearmTwist >= 0 && h.Hand >= 0)
                Pose(h.ForearmTwist, Quaternion.Identity.Slerp(TwistAbout(Skel.GetBonePoseRotation(h.Hand), h.ForearmAxis), .5f));
            if (h.UpperArmTwist >= 0 && h.UpperArm >= 0)
                Pose(h.UpperArmTwist, Quaternion.Identity.Slerp(TwistAbout(Skel.GetBonePoseRotation(h.UpperArm), h.UpperArmAxis).Inverse(), .5f));
            if (h.ThighTwist >= 0 && h.Thigh >= 0)
                Pose(h.ThighTwist, Quaternion.Identity.Slerp(TwistAbout(Skel.GetBonePoseRotation(h.Thigh), h.ThighAxis).Inverse(), .5f));
            if (h.ShinTwist >= 0 && h.Foot >= 0)
                Pose(h.ShinTwist, Quaternion.Identity.Slerp(TwistAbout(Skel.GetBonePoseRotation(h.Foot), h.ShinAxis), .4f));
            // clavicle: lift above 60 deg of arm raise, arm kept where it was
            if (h.Clavicle >= 0 && h.UpperArm >= 0 && h.Forearm >= 0)
            {
                var ua = Skel.GetBoneGlobalPose(h.UpperArm);
                var dir = (Skel.GetBoneGlobalPose(h.Forearm).Origin - ua.Origin).Normalized();
                float raise = Mathf.RadToDeg(Mathf.Acos(Mathf.Clamp(-dir.Y, -1f, 1f)));
                float lift = Mathf.DegToRad(Mathf.Clamp((raise - 60f) / 3f, 0f, 25f));
                var cq = new Quaternion(new Vector3(0, 0, 1), h.Sign * lift);
                Pose(h.Clavicle, cq);
                if (lift > 0f) Pose(h.UpperArm, cq.Inverse() * Skel.GetBonePoseRotation(h.UpperArm));
            }
            // toe: flat on the turf as the heel lifts
            if (h.Toe >= 0 && h.Foot >= 0)
            {
                var foot = Skel.GetBoneGlobalPose(h.Foot);
                var fwd = foot.Basis * new Vector3(0, 0, 1);
                float pitchDown = Mathf.Asin(Mathf.Clamp(-fwd.Y / Mathf.Max(fwd.Length(), 1e-5f), -1f, 1f));
                var toeWorld = skelGlobal * (foot * RestOrigin(h.Toe));
                float bend = HdToeBendFor(pitchDown, toeWorld.Y);
                HdToeBend[si] = bend;
                if (HdProbe) GD.Print($"HDTOE {si} pitch={Mathf.RadToDeg(pitchDown):F1} toeY={toeWorld.Y:F3} bend={Mathf.RadToDeg(bend):F1}");
                Pose(h.Toe, new Quaternion(new Vector3(-1, 0, 0), bend));
            }
        }
        // eyes take what the head leaves of the look at the ball; jaw opens on a shout
        float eyeYaw = Mathf.Clamp(_lookYawRaw - _lookYaw, -.35f, .35f);
        float eyePitch = Mathf.Clamp(_lookPitchRaw - _lookPitch, -.3f, .3f);
        _eyeYaw = Mathf.Lerp(_eyeYaw, eyeYaw, Mathf.Min(1f, dt * 15f));
        _eyePitch = Mathf.Lerp(_eyePitch, eyePitch, Mathf.Min(1f, dt * 15f));
        var eq = new Quaternion(Vector3.Up, LookYawSign * _eyeYaw) * new Quaternion(Vector3.Right, LookPitchSign * _eyePitch);
        Pose(_eyeL, eq); Pose(_eyeR, eq);
        float jaw = p.Action == "celebrate" ? .32f : speed > 6f ? .10f : .03f;
        _hdJaw = Mathf.Lerp(_hdJaw, jaw, Mathf.Min(1f, dt * 8f));
        Pose(_jaw, new Quaternion(Vector3.Right, _hdJaw));
    }
}
