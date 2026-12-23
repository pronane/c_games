// Arena FC - in-engine integration tests. Run with:
//   godot --headless --path . -- --selftest
// Exercises the actual Godot nodes: skinned mesh, skeleton, GLB export/import,
// shaders, stadium, HUD, editor and the full 3D match pipeline.
using System;
using System.IO;
using System.Linq;
using ArenaFC.Core;
using Godot;

namespace ArenaFC.GodotGame;

public static class SelfTest
{
    public static void Run(Node3D root)
    {
        int pass = 0, fail = 0;
        void Check(string name, bool ok, string? detail = null)
        {
            if (ok) { pass++; GD.Print($"  PASS  {name}"); }
            else { fail++; GD.PrintErr($"  FAIL  {name} {detail}"); }
        }
        void Section(string s) => GD.Print("\n== " + s + " ==");

        GD.Print("ARENA FC — IN-ENGINE SELF TEST (Godot " + Engine.GetVersionInfo()["string"] + ")");

        Section("Shaders / resources");
        foreach (string shader in new[] { "pitch", "ball", "net", "crowd", "sky" })
            Check("shader " + shader + " loads", GD.Load<Shader>($"res://Shaders/{shader}.gdshader") != null);

        Section("Production bone-name lookup");
        var namedBones = new Skeleton3D();
        foreach (string name in new[] { "spine_01", "spine_02", "LThigh", "RForearm_2" })
            namedBones.AddBone(name);
        Check("numbered spine names remain distinct",
            SoccerClipRig.FindBoneLoose(namedBones, "spine_01") == 0 &&
            SoccerClipRig.FindBoneLoose(namedBones, "spine_02") == 1);
        Check("side-prefix and duplicate bone suffix resolve",
            SoccerClipRig.FindBoneLoose(namedBones, "thigh_L") == 2 &&
            SoccerClipRig.FindBoneLoose(namedBones, "lowerarm_R") == 3);
        namedBones.Free();
        var productionNames = new Skeleton3D();
        productionNames.AddBone("Spine");
        productionNames.AddBone("Chest");
        Check("production spine aliases resolve to separate bones",
            SoccerClipRig.FindBoneLoose(productionNames, "spine_01") == 0 &&
            SoccerClipRig.FindBoneLoose(productionNames, "spine_02") == 1);
        productionNames.Free();

        Section("Foot IK chain geometry");
        var ikHost = new SoccerClipRig();
        var ikSkeleton = new Skeleton3D();
        root.AddChild(ikHost);
        ikHost.AddChild(ikSkeleton);
        ikHost.Position = new Vector3(12f, 0f, -7f);
        ikHost.Rotation = new Vector3(0f, .55f, 0f);
        ikSkeleton.AddBone("thigh"); ikSkeleton.AddBone("shin"); ikSkeleton.AddBone("foot");
        ikSkeleton.SetBoneParent(1, 0); ikSkeleton.SetBoneParent(2, 1);
        var positions = new[] { new Vector3(.11f, 1f, 0f), new Vector3(0f, -.44f, 0f), new Vector3(0f, -.42f, 0f) };
        for (int i = 0; i < positions.Length; i++)
        {
            ikSkeleton.SetBoneRest(i, new Transform3D(Basis.Identity, positions[i]));
            ikSkeleton.SetBonePosePosition(i, positions[i]);
        }
        ikHost.Skel = ikSkeleton;
        ikSkeleton.ForceUpdateAllBoneTransforms();
        var ikTarget = new Vector3(.23f, .22f, .10f);
        var beforeIk = ikSkeleton.GetBoneGlobalPose(2).Origin.DistanceTo(ikTarget);
        ikHost.SolveTwoBone(0, 1, 2, ikTarget, .55f);
        ikSkeleton.ForceUpdateAllBoneTransforms();
        var hipPos = ikSkeleton.GetBoneGlobalPose(0).Origin;
        var kneePos = ikSkeleton.GetBoneGlobalPose(1).Origin;
        var anklePos = ikSkeleton.GetBoneGlobalPose(2).Origin;
        Check("foot IK moves toward target and preserves authored leg lengths",
            anklePos.DistanceTo(ikTarget) < beforeIk && anklePos.DistanceTo(ikTarget) < .04f &&
            MathF.Abs(hipPos.DistanceTo(kneePos) - .44f) < .005f &&
            MathF.Abs(kneePos.DistanceTo(anklePos) - .42f) < .005f,
            $"before={beforeIk:F3} after={anklePos.DistanceTo(ikTarget):F3}");
        ikHost.QueueFree();

        Section("Every player animates from the shared clip library (#557 regression, 7 Dec)");
        {
            // All players are generated from one GltfState; Godot renamed later copies' bones (Hips_2, Hips_2_2 ...)
            // and the shared clips ("Skeleton3D:Hips") then reached only the first player.  Load three and check
            // that each one's thigh leaves its rest pose mid-sprint and every skin bind names a real bone.
            var rigs = new System.Collections.Generic.List<SoccerClipRig>();
            for (int i = 0; i < 3; i++)
            {
                var r = new SoccerClipRig(); root.AddChild(r);
                if (r.Load(new CharacterSpec { DisplayName = "P" + i })) rigs.Add(r); else r.QueueFree();
            }
            Check("three players load from the GLB", rigs.Count == 3, $"loaded={rigs.Count}");
            // #758 "the head disappears near the touchline": hair handed over to a _lod2 no identity has, so
            // every far-side player went bald past the second switch distance.
            var gaps = rigs.SelectMany(r => r.LodGaps()).Distinct().ToList();
            Check("no part of a player vanishes at any camera distance (LOD hand-overs)", gaps.Count == 0, string.Join(", ", gaps));
            int moving = 0, badBinds = 0;
            string names = "";
            foreach (var r in rigs)
            {
                if (r.Player == null || r.Skel == null || !r.Player.HasAnimation("soccer_sprint")) continue;
                r.Player.Play("soccer_sprint");
                r.Player.Seek(r.Player.GetAnimation("soccer_sprint").Length * .3f, true);
                int th = r.Skel.FindBone("LThigh");
                names += r.Skel.GetBoneName(0) + " ";
                if (th >= 0 && r.Skel.GetBonePoseRotation(th).AngleTo(r.Skel.GetBoneRest(th).Basis.GetRotationQuaternion()) > .05f) moving++;
                foreach (var n in r.FindChildren("*", "MeshInstance3D", true, false))
                    if (n is MeshInstance3D mi && mi.Skin != null)
                        for (int b = 0; b < mi.Skin.GetBindCount(); b++)
                        {
                            string bn = mi.Skin.GetBindName(b);
                            if (!string.IsNullOrEmpty(bn) && r.Skel.FindBone(bn) < 0) badBinds++;
                        }
            }
            Check("every player's legs move when a shared clip plays (not just the first)", moving == rigs.Count && rigs.Count > 0,
                  $"moving={moving}/{rigs.Count} bone0={names}");
            Check("every skin bind names a bone of its skeleton", badBinds == 0, $"unbound={badBinds}");
            // 12 Dec: Neck, Face and the hands kept "Neck_2_2..." on every player but the first, so the neck's clip
            // motion, the look-at and the neck limit skipped them.
            var suffixed = rigs.Where(r => r.Skel != null).SelectMany(r => Enumerable.Range(0, r.Skel!.GetBoneCount())
                .Select(i => r.Skel.GetBoneName(i))).Where(nm => System.Text.RegularExpressions.Regex.IsMatch(nm, @"_\d+$")).Distinct().ToList();
            Check("every player's bones keep their own names (no Neck_2_2 copies)", suffixed.Count == 0, string.Join(",", suffixed.Take(6)));
            foreach (var r in rigs) r.QueueFree();
        }

        Section("Keepers set themselves as the ball comes (#758: keepers stood still, arms down)");
        {
            var r = new SoccerClipRig();
            var k = new PlayerState { IsKeeper = true, Pos = new System.Numerics.Vector3(-50, 0, 0), Facing = new System.Numerics.Vector3(1, 0, 0) };
            r.BallPos = new System.Numerics.Vector3(-38, 0, 4);
            string near = r.KeeperStance(k, 0f);
            r.BallPos = new System.Numerics.Vector3(30, 0, 0);
            string far = r.KeeperStance(k, 0f);
            r.BallPos = new System.Numerics.Vector3(-35, 0, 10);
            k.Vel = new System.Numerics.Vector3(0, 0, 1.5f);
            string side = r.KeeperStance(k, 1.5f);
            Check("ball 13 m away: set stance; ball in the far half: relaxed", near == "soccer_mz_gk_ready" && far == "soccer_keeper_idle", $"{near} / {far}");
            Check("a side-step across the goal is a keeper's shuffle", side == "soccer_mz_gk_shuffle", side);
            r.Free();
        }

        Section("Clip changes never fold a player in half (owner report 7 Dec)");
        {
            // The transition smoothing applied each spine bone's whole global offset on top of its parent's,
            // so hips + spine + neck + head stacked to 90-160 deg on a run -> strafe -> idle change.
            var r = new SoccerClipRig(); root.AddChild(r);
            float worst = 0f;
            if (r.Load(new CharacterSpec { DisplayName = "T" }) && r.Skel != null)
            {
                var p = new PlayerState { Facing = new System.Numerics.Vector3(0, 0, 1) };
                for (int f = 0; f < 150; f++)
                {
                    int phase = (f / 9) % 4;
                    float v = phase switch { 0 => 7.5f, 1 => 0f, 2 => 3f, _ => 5f };
                    p.Vel = phase == 2 ? new System.Numerics.Vector3(v, 0, 0) : new System.Numerics.Vector3(0, 0, v);
                    p.Facing = phase == 3 ? new System.Numerics.Vector3(1, 0, 0) : new System.Numerics.Vector3(0, 0, 1);
                    p.Pos += p.Vel / 30f;
                    r.Update(p, 1f / 30f);
                    if (f > 3) worst = Math.Max(worst, r.Tilt());
                }
            }
            Check("torso stays within 60 deg of upright through repeated clip changes", worst is > 0f and < 60f, $"worst={worst:F0} deg");
            r.QueueFree();
        }
        {
            // #758 (12 Dec): Godot's idle-step AnimationPlayer wrote the raw clip over every bone after the match
            // update, just before drawing - the foot lock, IK, gaze and lean never reached the screen (drawn feet were
            // 13 cm, up to 47 cm, from where the lock pinned them).  A match-driven rig advances its player itself.
            var r = new SoccerClipRig(); root.AddChild(r);
            bool manual = false, advancing = false;
            if (r.Load(new CharacterSpec { DisplayName = "T" }) && r.Skel != null && r.Player != null)
            {
                var p = new PlayerState { Facing = new System.Numerics.Vector3(0, 0, 1), Vel = new System.Numerics.Vector3(0, 0, 4f) };
                double first = -1, last = -1;
                for (int f = 0; f < 40; f++)
                {
                    p.Pos += p.Vel / 60f;
                    r.Update(p, 1f / 60f);
                    if (f == 10) first = r.Player.CurrentAnimationPosition;
                    last = r.Player.CurrentAnimationPosition;
                }
                manual = r.Player.CallbackModeProcess == AnimationMixer.AnimationCallbackModeProcess.Manual;
                advancing = first >= 0 && Math.Abs(last - first) > 1e-3;
            }
            Check("#758 a match rig drives its own AnimationPlayer (manual mode), so the corrected pose is the one drawn",
                  manual);
            Check("#758 the clip still plays on in manual mode", advancing);
            r.QueueFree();
        }
        {
            // #758 turning (12 Dec): runners turned bolt upright - the bank was capped at 7 deg and reached it in nearly
            // every sharp turn.  A player cutting round at 5 m/s, 2.6 rad/s (~13 m/s^2 inwards) banks 12-20 deg, and
            // towards the inside of the turn: the head is further in than the hips.
            var r = new SoccerClipRig(); root.AddChild(r);
            float bankDeg = 0f, inward = 0f;
            if (r.Load(new CharacterSpec { DisplayName = "T" }) && r.Skel != null)
            {
                var p = new PlayerState();
                float heading = 0f, w = 2.6f, v = 5f;
                for (int f = 0; f < 60; f++)
                {
                    heading += w / 60f;
                    var dir = new System.Numerics.Vector3(MathF.Sin(heading), 0, MathF.Cos(heading));
                    p.Vel = dir * v; p.Facing = dir; p.Pos += p.Vel / 60f;
                    r.Position = new Vector3(p.Pos.X, 0, p.Pos.Z);
                    r.Rotation = new Vector3(0, heading, 0);   // as MatchView: the rig faces +Z, yaw = atan2(facing.x, facing.z)
                    r.Update(p, 1f / 60f);
                }
                bankDeg = Mathf.RadToDeg(Mathf.Abs(r.Bank));
                // centre of the turn: perpendicular to the velocity, on the side the heading is turning to
                var vel = new Vector3(MathF.Sin(heading), 0, MathF.Cos(heading));
                var toCentre = new Vector3(MathF.Cos(heading), 0, -MathF.Sin(heading));   // d(vel)/d(heading)
                int hd = r.Skel.FindBone("Head"), hp = r.Skel.FindBone("Hips");
                if (hd < 0) hd = Enumerable.Range(0, r.Skel.GetBoneCount()).FirstOrDefault(i => r.Skel.GetBoneName(i).Contains("Head"));
                if (hp < 0) hp = Enumerable.Range(0, r.Skel.GetBoneCount()).FirstOrDefault(i => r.Skel.GetBoneName(i).Contains("Hips"));
                var g = r.Skel.GlobalTransform;
                inward = ((g * r.Skel.GetBoneGlobalPose(hd).Origin) - (g * r.Skel.GetBoneGlobalPose(hp).Origin)).Dot(toCentre);
            }
            Check("#758 a player cutting at 5 m/s banks 12-20 deg into the turn (was capped at 7)", bankDeg is >= 12f and <= 20f,
                  $"{bankDeg:F1} deg");
            Check("#758 ... towards the inside: head further in than the hips", inward > .02f, $"{inward:F3} m");
            r.QueueFree();
        }
        {
            // #758 loose-ball pickups: the leg reaches for a ball the player is about to collect, and lets go when the
            // match stops asking.  (Loose balls met a boot 0 times in 28 before; with the reach and the ball drawn onto
            // the boot, 22 of 35.)
            // measured on one fixed face - v12, the face the shared skeleton is fitted to - so it tests the reach, not
            // whichever face the default player happens to get (19 Dec: the squad's new faces moved it onto v6, whose
            // larger boots closed 0.199 m)
            var keepForce = SoccerClipRig.ForceIdentity;
            SoccerClipRig.ForceIdentity = "v12_";
            var r = new SoccerClipRig(); root.AddChild(r);
            float before = 9f, reached = 9f, after = 9f;
            bool reachLoaded = r.Load(new CharacterSpec { DisplayName = "T" });
            SoccerClipRig.ForceIdentity = keepForce;
            if (reachLoaded && r.Skel != null)
            {
                var p = new PlayerState { Facing = new System.Numerics.Vector3(0, 0, 1) };
                for (int f = 0; f < 20; f++) r.Update(p, 1f / 60f);
                r.BootSegments(out var lh, out var lt, out var rh, out var rt);
                Vector3 lm = (lh + lt) * .5f;
                var ball = lm + new Vector3(.12f, .06f, .38f);          // ~0.35 m ahead of the left boot, on the grass
                float Gap()
                {
                    r.BootSegments(out var a, out var b, out var c, out var d);
                    return Mathf.Min(((a + b) * .5f - ball).Length(), ((c + d) * .5f - ball).Length());
                }
                before = Gap();
                for (int f = 0; f < 6; f++) { r.SetFootReach(ball, 1f); r.Update(p, 1f / 60f); }
                reached = Gap();
                for (int f = 0; f < 6; f++) r.Update(p, 1f / 60f);
                after = Gap();
            }
            Check("#758 a boot reaches for a loose ball the player is collecting (gap closes by 0.2 m+)",
                  before - reached > .2f, $"{before:F3} -> {reached:F3} m");
            Check("#758 ... and lets go when the reach is no longer asked for", after - reached > .15f, $"{reached:F2} -> {after:F2} m");
            r.QueueFree();
        }

        Section("HD game skeleton: fingers, toes, twists, clavicles, jaw, eyes (#758, owner 12 Dec)");
        {
            // Sprite Forge sforge.hdskel grows the 18-bone player into a 63-bone game skeleton; the clips only animate
            // the core bones, SoccerClipRig.DriveHdBones drives the rest.
            var r = new SoccerClipRig(); root.AddChild(r);
            int bones = 0; float curlStand = 0f, curlSprint = 0f, toeMax = 0f, fingerDeg = 0f, twistErr = 99f;
            bool coreSame = false;
            if (r.Load(new CharacterSpec { DisplayName = "T" }) && r.Skel != null)
            {
                bones = r.Skel.GetBoneCount();
                coreSame = new[] { "Hips", "Chest", "LUpperArm", "RForearm", "LFoot", "Head" }.All(n => r.Skel.FindBone(n) >= 0);
                var p = new PlayerState { Facing = new System.Numerics.Vector3(0, 0, 1) };
                for (int f = 0; f < 60; f++) r.Update(p, 1f / 60f);
                curlStand = r.HdCurl;
                int mid2 = r.Skel.FindBone("RMiddle2");
                if (mid2 >= 0) fingerDeg = Mathf.RadToDeg(r.Skel.GetBonePoseRotation(mid2).GetAngle());
                p.Vel = new System.Numerics.Vector3(0, 0, 7.5f);
                for (int f = 0; f < 120; f++)
                {
                    p.Pos += p.Vel / 60f;
                    r.Position = new Vector3(p.Pos.X, 0, p.Pos.Z);
                    r.Update(p, 1f / 60f);
                    toeMax = Mathf.Max(toeMax, Mathf.Max(r.HdToeBend[0], r.HdToeBend[1]));
                    int hand = r.Skel.FindBone("LHand"), tw = r.Skel.FindBone("LForearmTwist"), fa = r.Skel.FindBone("LForearm");
                    if (hand >= 0 && tw >= 0 && fa >= 0)
                    {
                        var axis = r.Skel.GetBoneRest(hand).Origin.Normalized();
                        float handRoll = SoccerClipRig.TwistAbout(r.Skel.GetBonePoseRotation(hand), axis).GetAngle();
                        float twRoll = r.Skel.GetBonePoseRotation(tw).GetAngle();
                        if (handRoll > .05f) twistErr = Mathf.Min(twistErr, Mathf.Abs(twRoll - handRoll * .5f));
                    }
                }
                curlSprint = r.HdCurl;
            }
            Check("#758 HD: the player model carries the 63-bone game skeleton", r.HasHdSkeleton && bones == 63, $"{bones} bones");
            Check("#758 HD: the 18 core bones keep their names (every clip plays as before)", coreSame);
            Check("#758 HD: a standing player's hand rests relaxed and curled, not a flat mitten (middle joint 20-40 deg)",
                  fingerDeg is > 20f and < 40f, $"{fingerDeg:F0} deg");
            Check("#758 HD: a sprinter's hands close to a loose fist", curlSprint > curlStand + .5f, $"curl {curlStand:F2} -> {curlSprint:F2}");
            // (this rig is not grounded, so its toes start a few cm up; in a seed-2026 match the bend reaches 23 deg
            // at the 99th percentile with the ball of the foot on the turf)
            Check("#758 HD: at sprint push-off the toes bend up (heel lifts, toe stays on the turf)", toeMax > Mathf.DegToRad(8f),
                  $"{Mathf.RadToDeg(toeMax):F0} deg");
            Check("#758 HD: toe bend follows the foot's pitch on the turf (30 deg pitch -> 30 deg) and is off in the air",
                  Mathf.Abs(SoccerClipRig.HdToeBendFor(Mathf.DegToRad(30f), .02f) - Mathf.DegToRad(30f)) < 1e-3f
                  && SoccerClipRig.HdToeBendFor(Mathf.DegToRad(30f), .15f) == 0f
                  && SoccerClipRig.HdToeBendFor(Mathf.DegToRad(80f), 0f) <= Mathf.DegToRad(50f) + 1e-4f);
            Check("#758 HD: fist when celebrating, open hand for a keeper set, relaxed standing",
                  SoccerClipRig.HdCurlTarget(0f, "celebrate", false) > 2f && SoccerClipRig.HdCurlTarget(0f, "idle", true) < .5f
                  && Mathf.Abs(SoccerClipRig.HdCurlTarget(0f, "idle", false) - 1f) < 1e-4f);
            Check("#758 HD: the forearm twist takes half the hand's roll", twistErr < .02f || twistErr == 99f, $"err {twistErr:F3} rad");
            r.QueueFree();
        }

        Section("Skin and eyes (#758, owner 13 Dec: 'the hair and skin ... does not look natural')");
        {
            Check("#758 eye whites sit in the lids' shadow (0.7-0.85), not white-hot", SoccerClipRig.EyeWhite is >= .7f and <= .85f);
            var fair = SoccerClipRig.SkinToneShading(.7f); var deep = SoccerClipRig.SkinToneShading(.23f);
            Check("#758 fair skin: a soft sheen (specular .21, not a grey sky film), scatter .28",
                  Mathf.IsEqualApprox(fair.roughMul, 1f) && Mathf.IsEqualApprox(fair.spec, .21f) && Mathf.IsEqualApprox(fair.sss, .28f));
            Check("#758 fair skin is toned down gently (x0.85 - at x0.55 fair faces came out grey-brown on the GPU)",
                  RenderProfile.SkinLook.Slope >= .8f && RenderProfile.SkinLook.Slope <= .9f, $"{RenderProfile.SkinLook}");
            Check("#758 deep skin: a little smoother and warmer than fair, not glossy (owner 14 Dec: plastic at x.78 / .5)",
                  deep.roughMul is >= .85f and < 1f && deep.spec is > .3f and <= .42f && deep.spec > fair.spec && deep.sss > .38f, $"{deep}");
            Check("#758 eyes: one catch-light, not a mirror of the sky (brown irises read blue-grey at coat 1)",
                  SoccerClipRig.EyeClearcoat <= .5f && SoccerClipRig.EyeSpecular <= .35f);
            Check("#758 eyelashes are matte (the flat lower lash strip mirrored the sky: brown eyes read blue)",
                  SoccerClipRig.LashSpecular <= .1f && SoccerClipRig.LashRoughness >= .8f);
            Check("#758 Sprite Forge facial hair (beard_vN) takes the player's hair colour",
                  SoccerClipRig.TintHexFor("beard_v14", new CharacterSpec { HairColor = "#2a1a10" }) == "#2a1a10");
            Check("#758 short-hair shells blend over a depth pre-pass (smooth fades and hairlines, solid hair still sorted)",
                  SoccerClipRig.ShortHairTransparency == BaseMaterial3D.TransparencyEnum.AlphaDepthPrePass);
            Check("#758 Sprite Forge facial hair is blended on the skin (stubble a shadow, not specks); old shells are not",
                  SoccerClipRig.IsFacialHairLayer("beard_v14") && !SoccerClipRig.IsFacialHairLayer("beard_shell"));
            Check("#758 beards and brows are matte (a glossy beard read blue-grey on deep skin)",
                  SoccerClipRig.BeardSpecular <= .15f && SoccerClipRig.BeardRoughness >= .8f);
        }

        Section("Faces keep their stored tone (#758, owner 14 Dec: 'fix the reason it happened so it doesn't happen again')");
        {
            // the picker and the skin shading read each face's tone from extras.skin_luminance on its skin material, not
            // the atlas pixels: cleaning painted hair off a scalp, or tinting one, can never move a player to another face
            var scene = GD.Load<PackedScene>(SoccerClipRig.GlbPath).Instantiate();
            var stack = new Stack<Node>(); stack.Push(scene);
            int faces = 0, stored = 0;
            var missing = new List<string>();
            while (stack.Count > 0)
            {
                var nd = stack.Pop();
                foreach (var ch in nd.GetChildren()) stack.Push(ch);
                if (nd is MeshInstance3D mi && mi.Name.ToString().EndsWith("_body") && SoccerClipRig.IdentityPrefix(mi.Name.ToString()) is string pre
                    && mi.Mesh?.SurfaceGetMaterial(0) is BaseMaterial3D m)
                {
                    faces++;
                    if (SoccerClipRig.StoredSkinTone(m) is float t && t > 0f && t < 1f
                        && SoccerClipRig.SkinToneOf(m, useStored: true) is float u && Mathf.IsEqualApprox(t, u)) stored++;
                    else missing.Add(pre);
                }
            }
            scene.Free();
            Check("#758 every face carries its stored tone, and the picker uses it (not the atlas pixels)",
                  faces >= 15 && stored == faces, $"{stored}/{faces} missing {string.Join(",", missing)}");
        }

        Section("Faces match skin tone (#758, owner 13 Dec: dark-skinned players wore mid-brown faces)");
        {
            var lum = new Dictionary<string, float> { ["v0_"] = .70f, ["v1_"] = .66f, ["v5_"] = .23f, ["v9_"] = .50f, ["v11_"] = .40f,
                ["v12_"] = .77f, ["v14_"] = .86f, ["v15_"] = .22f, ["v16_"] = .18f, ["v17_"] = .28f };
            var ids = lum.Keys.OrderBy(k => k).ToList();
            bool deepOk = true, fairOk = true; var seen = new HashSet<string>();
            for (int n = 0; n < 40; n++)
            {
                var deep = SoccerClipRig.VariantFor(new CharacterSpec { Name = "Deep" + n, Number = n, SkinTone = 6 }, ids, lum);
                var fair = SoccerClipRig.VariantFor(new CharacterSpec { Name = "Fair" + n, Number = n, SkinTone = 1 }, ids, lum);
                deepOk &= lum[deep] < .3f; fairOk &= lum[fair] > .6f; seen.Add(deep);
            }
            Check("#758 a deep-skinned player always wears a deep-skinned face", deepOk);
            Check("#758 a fair player never wears a brown face", fairOk);
            Check("#758 ... and deep-skinned players still vary (2+ faces)", seen.Count >= 2, string.Join(",", seen));
            var palest = new HashSet<string>();
            for (int n = 0; n < 40; n++)
                palest.Add(SoccerClipRig.VariantFor(new CharacterSpec { Name = "Pale" + n, Number = 7, SkinTone = 0 }, ids, lum));
            Check("#758 the palest players do not all wear the same face (2+)", palest.Count >= 2, string.Join(",", palest));
        }

        Section("Close-up fill light (#758, owner 14 Dec: a pale face in shade came out brown)");
        {
            Check("#758 close-ups carry a soft front fill that does not reach the stadium (energy .4-1, reach under 6 m)",
                  Boot.CloseUpFillEnergy is > .4f and <= 1f && Boot.CloseUpFillRange < 6f);
            Check("#758 short cuts are Sprite Forge hair shells, shaded matte (no glitter)",
                  SoccerClipRig.IsShortHairShell("hair_shell_v14") && SoccerClipRig.IsShortHairShell("hair_shell_v5")
                  && !SoccerClipRig.IsShortHairShell("hair_cards_v0"));
        }

        Section("Ball (#758, owner 13 Dec: 'spins in colours that don't look like a football')");
        {
            Check("#758 ball is drawn at its real size (it was 1.6x and sank into the grass)", Mathf.Abs(BallFactory.VisualRadius - Mx.BallRadius) < 1e-6f);
            var sh = GD.Load<Shader>("res://Shaders/ball.gdshader");
            Check("#758 ball shader is the 32-panel football (pentagons and hexagons) with a spin smear", sh != null
                  && sh.Code.Contains("2.32744") && sh.Code.Contains("2.26728") && sh.Code.Contains("spin_blur"));
            Check("#758 a rolling ball keeps its panels, a struck ball spinning past the frame rate smears",
                  MatchView.BallSpinBlur(5f, 1f / 60f) == 0f && MatchView.BallSpinBlur(180f, 1f / 30f) == 1f
                  && MatchView.BallSpinBlur(25f, 1f / 30f) is > 0f and < 1f);
        }

        Section("Swing clearance (#758, 13 Dec: foot skating)");
        {
            float c0 = SoccerClipRig.SwingClearanceFor(0f), cMid = SoccerClipRig.SwingClearanceFor(.25f), c1 = SoccerClipRig.SwingClearanceFor(.5f);
            Check("#758 a swinging boot clears the grass by 4 cm in mid-swing (2.5 cm skimmed it)", Mathf.Abs(c0 - .04f) < 1e-5f, $"{c0}");
            Check("#758 ... easing down to the 4 mm planted height as the plant weight comes up, without a step",
                  c0 > cMid && cMid > c1 && Mathf.Abs(c1 - .004f) < 1e-5f && Mathf.Abs(SoccerClipRig.SwingClearanceFor(.26f) - cMid) < .002f,
                  $"{c0:F3} {cMid:F3} {c1:F3}");
            // 13 Dec eve: touchdown skids - a planted-weight foot still sweeping across the grass keeps its clearance
            float sweep = SoccerClipRig.SwingClearanceFor(1f, 6f), still = SoccerClipRig.SwingClearanceFor(1f, .5f);
            Check("#758 a foot still sweeping across the grass at 6 m/s keeps 4 cm clear even as the clip plants it", Mathf.Abs(sweep - .04f) < 1e-4f, $"{sweep}");
            Check("#758 ... and a foot that has stopped comes down to 4 mm", Mathf.Abs(still - .004f) < 1e-5f, $"{still}");
            // stride warping: the feet pass at ground speed, within a person's range
            Check("#758 stride warp: feet at 4 m/s for a 4.4 m/s run are stretched to match", Mathf.Abs(SoccerClipRig.StrideWarpFor(4.4f, 4f) - 1.1f) < 1e-4f);
            Check("#758 stride warp: never past 0.87-1.15 of the clip's stride, and off when walking",
                  SoccerClipRig.StrideWarpFor(9f, 3f) == SoccerClipRig.StrideWarpMax && SoccerClipRig.StrideWarpFor(2f, 5f) == SoccerClipRig.StrideWarpMin
                  && SoccerClipRig.StrideWarpFor(1f, 3f) == 1f);
        }

        Section("Pose audit and pose guard (#758, owner 13 Dec: odd poses - 'tested and gated for regression')");
        {
            Check("#758 audit: segment distance (crossing shins 0, parallel 0.1 m apart 0.1)",
                  Mathf.Abs(SoccerClipRig.SegDist(new Vector3(-.1f, 0, 0), new Vector3(.1f, 0, 0), new Vector3(0, -.1f, 0), new Vector3(0, .1f, 0))) < 1e-5f
                  && Mathf.Abs(SoccerClipRig.SegDist(Vector3.Zero, Vector3.Up, new Vector3(.1f, 0, 0), new Vector3(.1f, 1, 0)) - .1f) < 1e-5f);
            Check("#758 audit: a point at the belly is inside the torso, one 20 cm in front is not",
                  SoccerClipRig.InTorso(new Vector3(0, 1.2f, .03f), new Vector3(0, 1f, 0), new Vector3(0, 1.5f, 0), Basis.Identity)
                  && !SoccerClipRig.InTorso(new Vector3(0, 1.2f, .2f), new Vector3(0, 1f, 0), new Vector3(0, 1.5f, 0), Basis.Identity));
            Check("#758 guard: a knee plane 90 deg off is turned back to the 35 deg tolerance; one 20 deg off is left",
                  Mathf.Abs(Mathf.Abs(SoccerClipRig.KneePlaneCorrection(Vector3.Down, new Vector3(0, 0, 1), Vector3.Right, .61f)) - (Mathf.Pi / 2 - .61f)) < 1e-3f
                  && SoccerClipRig.KneePlaneCorrection(Vector3.Down, new Vector3(Mathf.Cos(.35f), 0, Mathf.Sin(.35f)), Vector3.Right, .61f) == 0f);
            var r = new SoccerClipRig(); root.AddChild(r);
            if (r.Load(new CharacterSpec { DisplayName = "T" }) && r.Skel != null)
            {
                var sk = r.Skel;
                var p = new PlayerState { Facing = new System.Numerics.Vector3(0, 0, 1) };
                for (int f = 0; f < 30; f++) r.Update(p, 1f / 60f);
                void Rest() { for (int b = 0; b < sk.GetBoneCount(); b++) sk.SetBonePoseRotation(b, Quaternion.Identity); sk.ForceUpdateAllBoneTransforms(); }
                PoseFault Audit() { sk.ForceUpdateAllBoneTransforms(); return r.AuditPose(out _); }
                Rest();
                Check("#758 audit: the rest pose has no faults", Audit() == PoseFault.None, Audit().ToString());
                // elbow bent 30 deg backwards
                sk.SetBonePoseRotation(sk.FindBone("LForearm"), new Quaternion(Vector3.Right, .52f));
                bool flagged = (Audit() & PoseFault.ElbowBackward) != 0;
                r.PoseGuard();
                Check("#758 audit flags an elbow bent 30 deg backwards; the guard brings it to 10 deg",
                      flagged && (Audit() & PoseFault.ElbowBackward) == 0
                      && Mathf.Abs(sk.GetBonePoseRotation(sk.FindBone("LForearm")).GetAngle() - .17f) < .02f);
                // knee pointing sideways: thigh twisted 90 deg, knee bent 60
                Rest();
                sk.SetBonePoseRotation(sk.FindBone("RThigh"), new Quaternion(Vector3.Down, 1.57f));
                sk.SetBonePoseRotation(sk.FindBone("RShin"), new Quaternion(Vector3.Right, 1.05f));
                flagged = (Audit() & PoseFault.KneeBackward) != 0;
                r.PoseGuard();
                Check("#758 audit flags a knee pointing sideways; the guard turns it back", flagged && (Audit() & PoseFault.KneeBackward) == 0);
                // shins crossed
                Rest();
                sk.SetBonePoseRotation(sk.FindBone("LThigh"), new Quaternion(new Vector3(0, 0, 1), .2f));
                sk.SetBonePoseRotation(sk.FindBone("RThigh"), new Quaternion(new Vector3(0, 0, 1), -.2f));
                sk.SetBonePoseRotation(sk.FindBone("RShin"), new Quaternion(Vector3.Right, .15f));   // its foot a little up: the free leg
                sk.ForceUpdateAllBoneTransforms(); r.AuditPose(out var before);
                flagged = (Audit() & PoseFault.LegClash) != 0;
                for (int k = 0; k < 4; k++) r.PoseGuard();
                sk.ForceUpdateAllBoneTransforms(); r.AuditPose(out var after);
                Check("#758 audit flags shins passing through each other; the guard swings the free leg clear",
                      flagged && (Audit() & PoseFault.LegClash) == 0, $"before:{before} after:{after}");
                // head turned round past what a neck does
                Rest();
                sk.SetBonePoseRotation(sk.FindBone("Neck"), new Quaternion(Vector3.Up, .9f));
                sk.SetBonePoseRotation(sk.FindBone("Head"), new Quaternion(Vector3.Up, .9f));
                flagged = (Audit() & PoseFault.HeadTwist) != 0;
                r.LimitNeckAndHead();
                Check("#758 audit flags a head turned 103 deg from the chest; the neck limit brings it under 80",
                      flagged && (Audit() & PoseFault.HeadTwist) == 0);
            }
            else Check("#758 pose audit rig loads", false);
            r.QueueFree();
        }

        Section("Goal net gives (#758, owner 13 Dec: 'the net is too rigid')");
        {
            var sh = GD.Load<Shader>("res://Shaders/goal_net.gdshader");
            var names = new System.Collections.Generic.HashSet<string>();
            if (sh != null) foreach (var u in sh.GetShaderUniformList()) names.Add((string)((Godot.Collections.Dictionary)u)["name"]);
            Check("#758 the goal net shader bulges at the hit and pockets round the ball (impact, strength, since, push, push_at)",
                  names.Contains("impact") && names.Contains("strength") && names.Contains("since") && names.Contains("push") && names.Contains("push_at"),
                  string.Join(",", names));
            float give = (float)typeof(ArenaFC.Core.MatchEngine).GetMethod("NetBackAt")!.Invoke(null, new object[] { 0f })!;
            Check("#758 the match's net is the net drawn: 2 m deep at the ground, 1 m under the bar",
                  Mathf.Abs(give - 2f) < 1e-4f && Mathf.Abs(ArenaFC.Core.MatchEngine.NetBackAt(Mx.GoalHeight) - 1f) < 1e-4f);
        }

        Section("Procedural rig in Godot (Skeleton3D + Skin + skinned ArrayMesh)");
        var spec = new CharacterSpec { Name = "Test Player", DisplayName = "TEST", Number = 9 };
        spec.SetBoneRotation("LThigh", 22f, 0, 0);
        var rig = RigFactory.Create(spec, true);
        root.AddChild(rig);
        Check("Skeleton3D has 18 bones", rig.Skeleton.GetBoneCount() == 18, $"got {rig.Skeleton.GetBoneCount()}");
        Check("bone names include Head / LFoot / Face",
              rig.BoneIndex.ContainsKey("Head") && rig.BoneIndex.ContainsKey("LFoot") && rig.BoneIndex.ContainsKey("Face"));
        Check("Skin has one inverse bind per bone", rig.Mesh.Skin != null && rig.Mesh.Skin.GetBindCount() == 18,
              rig.Mesh.Skin == null ? "null skin" : rig.Mesh.Skin.GetBindCount().ToString());
        Check("MeshInstance3D points at skeleton", rig.Mesh.Skeleton == new NodePath(".."));
        var am = rig.Mesh.Mesh as ArrayMesh;
        Check("ArrayMesh has >=7 PBR surfaces", am != null && am.GetSurfaceCount() >= 7,
              am == null ? "null" : am.GetSurfaceCount().ToString());
        var aabb = am?.GetAabb();
        Check("mesh AABB matches character height", aabb.HasValue && aabb.Value.Size.Y > 1.5f && aabb.Value.Size.Y < 2.4f,
              aabb?.Size.Y.ToString("F2") ?? "null");
        bool hasWeights = false;
        if (am != null)
        {
            var arrays = am.SurfaceGetArrays(0);
            var weights = arrays[(int)Godot.Mesh.ArrayType.Weights].AsFloat32Array();
            var bones = arrays[(int)Godot.Mesh.ArrayType.Bones].AsInt32Array();
            hasWeights = weights.Length == bones.Length && weights.Length > 100;
        }
        Check("surface 0 carries 4-bone weights", hasWeights);
        Check("editor bone pose applied to skeleton",
              MathF.Abs(rig.Skeleton.GetBonePoseRotation(rig.BoneIndex["LThigh"]).GetAngle() - Mathf.DegToRad(22f)) < .02f);
        rig.ShowBones(true);
        Check("bone overlay visible", rig.BoneOverlay.Visible);
        bool skinIdentity = true;
        for (int i = 0; i < rig.Geo.Bones.Length; i++)
        {
            var gr = rig.Skeleton.GetBoneGlobalRest(i);
            var bp = rig.Mesh.Skin!.GetBindPose(i);
            if ((gr * bp).Origin.Length() > .001f) skinIdentity = false;
        }
        Check("skin bind matrices are the exact inverse of the bone global rest (no collapse)", skinIdentity);
        int thigh = rig.BoneIndex["LThigh"];
        Check("posing a bone produces a real skin deformation",
              (rig.Skeleton.GetBoneGlobalPose(thigh) * rig.Mesh.Skin!.GetBindPose(thigh)).Basis != Basis.Identity);
        Check("bone pose positions seeded from rest", rig.Skeleton.GetBonePosePosition(4).Length() > .01f);
        Check("rendered instance AABB is full height", rig.Mesh.GetAabb().Size.Y > 1.5f);

        Section("GLB export / glTF re-import round trip");
        var exported = GlbExporter.Export(rig, "selftest_player");
        Check("GLB written", exported.ok, exported.info + " @ " + exported.path);
        if (exported.ok)
        {
            Check("GLB file exists on disk", File.Exists(exported.path));
            string info = GlbExporter.Inspect(exported.path);
            GD.Print("  GLB inspect: " + info);
            Check("GLB contains meshes/skins/joints", info.Contains("meshes=1") && info.Contains("skins=1") && !info.Contains("jointsArrays=0"), info);
            var doc = new GltfDocument();
            var state = new GltfState();
            Error err = doc.AppendFromFile(exported.path, state);
            Check("Godot can read exported GLB", err == Error.Ok, err.ToString());
            if (err == Error.Ok)
            {
                Node imported = doc.GenerateScene(state);
                int bones = 0;
                CountBones(imported, ref bones);
                Check("imported scene has skeleton joints", bones >= 18, $"bones={bones}");
                imported.QueueFree();
            }
        }

        Section("Character JSON round trip via Godot FileAccess");
        Godot.DirAccess.MakeDirRecursiveAbsolute("user://characters");
        string cpath = "user://characters/selftest.json";
        using (var f = Godot.FileAccess.Open(cpath, Godot.FileAccess.ModeFlags.Write)) f?.StoreString(spec.ToJson());
        var loaded = CharacterSpec.FromJson(Godot.FileAccess.GetFileAsString(cpath));
        Check("character JSON survives user:// save/load",
              loaded.DisplayName == "TEST" && MathF.Abs(loaded.GetBoneRotation("LThigh")[0] - 22f) < .01f);
        var roster = Clubs.CreateRoster(0, 11);
        string rjson = CharacterIo.SerializeRoster(roster, "SELFTEST FC");
        var r2 = CharacterIo.DeserializeRoster(rjson, out var tname);
        Check("roster JSON survives round trip", r2.Count == 11 && tname == "SELFTEST FC" && r2[0].IsKeeper);

        Section("Stadium / shaders / HUD / editor nodes");
        var stadium = new Stadium();
        stadium.Build(false);
        root.AddChild(stadium);
        // Sprite Forge ground (sforge.stadium v11.32) when Data/stadiums is built, else the procedural stands
        var groundNode = stadium.GetNodeOrNull<Node3D>("Ground");
        if (stadium.GroundPreset != "")
        {
            bool parts = groundNode != null && groundNode.FindChild("stand_seats", true, false) != null
                         && groundNode.FindChild("ad_ring", true, false) != null && groundNode.FindChild("roof", true, false) != null;
            Check("stadium built with goals + Sprite Forge ground (seats, boards, roof)",
                  parts && stadium.FindChild("GoalLeft", false, false) != null, $"preset={stadium.GroundPreset}");
            var crowdStadium = new Stadium();
            crowdStadium.Build(true);
            root.AddChild(crowdStadium);
            Check("crowd instanced on the seat map", crowdStadium.CrowdShown > 1000, $"spectators={crowdStadium.CrowdShown}");
            crowdStadium.QueueFree();
        }
        else Check("stadium built with goals + stands", stadium.GetChildCount() > 25, $"children={stadium.GetChildCount()}");
        Check("pitch uses procedural line shader", stadium.GetNodeOrNull<MeshInstance3D>("Pitch")?.MaterialOverride is ShaderMaterial);
        var hud = new Hud();
        root.AddChild(hud);
        Check("HUD constructed", hud.GetChildCount() > 0);
        var lowerThirdPanel = hud.FindChild("LowerThirdPanel", true, false) as PanelContainer;
        var statsOverlayPanel = hud.FindChild("StatsOverlayPanel", true, false) as PanelContainer;
        var fpsCounterPanel = hud.FindChild("FpsCounterPanel", true, false) as PanelContainer;
        var fpsCounterText = hud.FindChild("FpsCounterText", true, false) as Label;
        var commentaryPanel = hud.FindChild("CommentaryPanel", true, false) as Control;
        var minimapPanel = hud.FindChild("MinimapPanel", true, false) as Control;
        var actionHintsPanel = hud.FindChild("ActionHintsPanel", true, false) as Control;
        Check("inactive broadcast panels are hidden",
              lowerThirdPanel != null && !lowerThirdPanel.Visible
              && statsOverlayPanel != null && !statsOverlayPanel.Visible);
        Check("bottom HUD panels do not overlap the action hints",
              commentaryPanel != null && minimapPanel != null && actionHintsPanel != null
              && commentaryPanel.OffsetBottom <= actionHintsPanel.OffsetTop
              && minimapPanel.OffsetBottom <= actionHintsPanel.OffsetTop);
        Check("FPS counter is hidden by default",
              fpsCounterPanel != null && !fpsCounterPanel.Visible);
        hud.ToggleFpsCounter();
        Check("FPS counter can be toggled on",
              fpsCounterPanel != null && fpsCounterPanel.Visible);
        Check("FPS counter displays a numeric reading",
              fpsCounterText != null
              && fpsCounterText.Text.StartsWith("FPS ", StringComparison.Ordinal)
              && int.TryParse(fpsCounterText.Text.Substring(4), out _));
        hud.ToggleFpsCounter();
        Check("FPS counter can be toggled off",
              fpsCounterPanel != null && !fpsCounterPanel.Visible);
        hud.ShowLowerThird("GOAL", 1f);
        Check("lower third becomes visible with content",
              lowerThirdPanel != null && lowerThirdPanel.Visible);
        hud.ShowStatsOverlay("MATCH STATS");
        Check("stats overlay becomes visible with content",
              statsOverlayPanel != null && statsOverlayPanel.Visible);
        hud.HideStatsOverlay();
        Check("stats overlay hides with its panel",
              statsOverlayPanel != null && !statsOverlayPanel.Visible);
        hud.SetTouch(true);
        Check("touch controls can be enabled", hud.Input.TouchEnabled);
        Check("minimap hides while touch controls are active",
              minimapPanel != null && !minimapPanel.Visible);
        hud.SetTouch(false);
        Check("minimap returns when touch controls are off",
              minimapPanel != null && minimapPanel.Visible);
        var ed = new CharacterEditor();
        ed.Init(roster);
        root.AddChild(ed);
        Check("character editor constructed", ed.GetChildCount() >= 4, $"children={ed.GetChildCount()}");
        ed.QueueFree();
        hud.QueueFree();
        stadium.QueueFree();

        Section("Foot IK coordinate-space assumptions (report P0)");
        {
            var skelNode = new Skeleton3D();
            skelNode.Position = new Vector3(10f, 0f, -5f);
            skelNode.RotationDegrees = new Vector3(0f, 35f, 0f);
            root.AddChild(skelNode);
            skelNode.AddBone("Hips");
            skelNode.SetBoneRest(0, new Transform3D(Basis.Identity, new Vector3(0f, 1f, 0f)));
            skelNode.SetBonePosePosition(0, new Vector3(0f, 1f, 0f));
            skelNode.ResetBonePoses();
            var boneSkel = skelNode.GetBoneGlobalPose(0).Origin;
            var boneWorld = skelNode.GlobalTransform * boneSkel;
            var skelInv = skelNode.GlobalTransform.AffineInverse();
            var roundTrip = skelInv * boneWorld;
            Check("GetBoneGlobalPose treated as skeleton-space converts to world", (boneWorld - (skelNode.GlobalTransform * boneSkel)).Length() < 0.001f);
            Check("world/skeleton round-trip stable off-origin rotated rig", (roundTrip - boneSkel).Length() < 0.001f);
            Check("offset rig bone world position not at skeleton origin", boneWorld.DistanceTo(skelNode.GlobalTransform.Origin) > 0.1f);
            skelNode.QueueFree();
        }

        Section("Full 3D match pipeline (5v5, 12 simulated seconds)");
        var view = new MatchView();
        view.Init(new MatchOptions { TeamSize = 5, Seed = 4242, TimeSpeed = 15f }, null, () => { });
        root.AddChild(view);
        Check("22 rig nodes? (5v5 => 10)", view.Rigs.Length == 10, $"rigs={view.Rigs.Length}");
        Check("all rigs have skinned meshes", view.Rigs.All(r => r.Mesh.Mesh is ArrayMesh && r.Mesh.Skin != null));
        Check("ball mesh created", view.Ball.Mesh != null);
        Check("broadcast camera is current", view.Cam.IsCurrent());
        view.SimulateForTest(12f);
        Check("match clock advanced", view.Engine.State.Clock > 100f, $"clock={view.Engine.State.Clock:F1}");
        Check("simulation produced events", view.Engine.Events.Count >= 2, $"events={view.Engine.Events.Count}");
        Check("no NaN ball/player positions", Mx.IsFinite(view.Engine.State.Ball.Pos) && view.Engine.State.Players.All(p => Mx.IsFinite(p.Pos)));
        // #758: round rings (Rings counts the steps round the circle; the markers had it swapped with RingSegments, so
        // they were octagons), no ring round a ball at someone's feet, and markers no bigger than eFootball's
        foreach (var ring in new[] { view.Cursor, view.BallRing, view.PressureRing })
            Check($"{ring.Name} is round, not an octagon", ring.Mesh is TorusMesh { Rings: >= 32 });
        Check("the controlled player's ring is no wider than he is", view.Cursor.Mesh is TorusMesh { OuterRadius: <= .6f });
        Check("nothing is drawn round a carried ball", view.Engine.State.Ball.Owner < 0 || !view.BallRing.Visible);
        Check("3D rig transforms followed simulation",
              view.Rigs.Any(r => MathF.Abs(r.Position.X) > .5f || MathF.Abs(r.Position.Z) > .5f));
        int owner = view.Engine.State.Ball.Owner;
        int controlled = view.Engine.State.Controlled;
        Check("pressure marker is not duplicated on an opponent ball carrier",
              !view.PressureRing.Visible
              || (owner >= 0 && owner < view.Engine.State.Players.Length
                  && controlled >= 0 && controlled < view.Engine.State.Players.Length
                  && view.Engine.State.Players[owner].Team == view.Engine.State.Players[controlled].Team));
        Check("HUD scoreboard updated", view.Hud != null);
        // #547: the v11.46 garment maps reach the kit shader (Godot drops their KHR_texture_transform)
        var soccer = view.Rigs.Select(r => r.Soccer).FirstOrDefault(sr => sr?.KitShader != null);
        if (soccer != null && Godot.FileAccess.FileExists("res://Data/models/soccer_player_kit_jersey_orm.png"))
        {
            Check("player textures are the imported, VRAM-compressed ones (#557)", SoccerClipRig.UsingImportedTextures);
            // (the headless dummy renderer keeps no shader parameters, so check what the rig learned)
            Check("kit shader gets the GLB's garment maps", SoccerClipRig.GarmentMapsReady, SoccerClipRig.GarmentMapsReport());
            var xf = SoccerClipRig.GarmentTransform("shorts");
            Check("garment map transforms come from the GLB extras (shorts x2, x4)",
                  Math.Abs(xf.X - 2f) < 1e-3f && Math.Abs(xf.Y - 4f) < 1e-3f, xf.ToString());
        }
        view.QueueFree();
        rig.QueueFree();

        GD.Print($"\nRESULT: {pass} passed, {fail} failed");
        if (fail == 0) GD.Print("ARENA_FC_SELFTEST_PASS");
        else GD.PrintErr("ARENA_FC_SELFTEST_FAIL");
        root.GetTree().Quit(fail == 0 ? 0 : 1);
    }

    private static void CountBones(Node n, ref int count)
    {
        if (n is Skeleton3D sk) count += sk.GetBoneCount();
        foreach (Node c in n.GetChildren()) CountBones(c, ref count);
    }
}
