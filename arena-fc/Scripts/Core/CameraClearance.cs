// Arena FC - keeping a close-up camera out of other players' heads (#758).
// Owner, 13 Dec: the face close-up passed straight through another player's head when one ran between the
// camera and the subject.  A camera operator steps round: this picks the nearest clear orbit angle.
using System;
using System.Collections.Generic;
using System.Numerics;

namespace ArenaFC.Core;

public static class CameraClearance
{
    /// <summary>Head/upper body of a player, as a sphere round a point 0.25 m below the eyes.</summary>
    public const float BodyRadius = .38f;

    /// <summary>Orbit offsets tried, nearest the wanted framing first (radians).</summary>
    public static readonly float[] Orbits = { 0f, .35f, -.35f, .7f, -.7f, 1.05f, -1.05f, 1.4f, -1.4f, 1.9f, -1.9f, 2.5f, -2.5f, MathF.PI };

    /// <summary>Camera position for a shot of <paramref name="at"/> from <paramref name="dir"/> (flat, unit) at
    /// <paramref name="dist"/> m, turned about the vertical through <paramref name="at"/> by <paramref name="orbit"/>.</summary>
    public static Vector3 Place(Vector3 at, Vector3 dir, float dist, float orbit, float rise = 0f)
    {
        float c = MathF.Cos(orbit), s = MathF.Sin(orbit);
        var d = new Vector3(dir.X * c + dir.Z * s, 0, -dir.X * s + dir.Z * c);
        return at + d * dist + new Vector3(0, rise, 0);
    }

    /// <summary>True when no other player's head or shoulders (eye-level points in <paramref name="others"/>)
    /// sits on the line from the camera to the subject, or round the camera itself.</summary>
    public static bool Clear(Vector3 cam, Vector3 at, IEnumerable<Vector3> others, float radius = BodyRadius)
    {
        foreach (var o in others)
        {
            var c = o - new Vector3(0, .25f, 0);
            if (SegmentDistance(cam, at, c) < radius) return false;
            if (Vector3.Distance(cam, c) < radius + .2f) return false;
        }
        return true;
    }

    /// <summary>The orbit offset nearest <paramref name="current"/> whose line of sight is clear (keeps the shot
    /// steady while it stays clear); 0 if nothing is clear.</summary>
    public static float BestOrbit(Vector3 at, Vector3 dir, float dist, float rise, IReadOnlyList<Vector3> others, float current = 0f)
    {
        if (Clear(Place(at, dir, dist, current, rise), at, others)) return current;
        float best = 0f, bestCost = float.MaxValue;
        foreach (var o in Orbits)
        {
            if (!Clear(Place(at, dir, dist, o, rise), at, others)) continue;
            float cost = MathF.Abs(o) + .5f * MathF.Abs(o - current);   // near the framing asked for, and near where it is
            if (cost < bestCost) { bestCost = cost; best = o; }
        }
        return bestCost < float.MaxValue ? best : current;
    }

    /// <summary>Distance from point <paramref name="p"/> to segment a-b; the last 0.2 m at the subject's end is left
    /// out (the subject's own body is there).</summary>
    public static float SegmentDistance(Vector3 a, Vector3 b, Vector3 p)
    {
        var ab = b - a; float len = ab.Length();
        if (len < 1e-5f) return Vector3.Distance(a, p);
        var u = ab / len;
        float t = Math.Clamp(Vector3.Dot(p - a, u), 0f, MathF.Max(0f, len - .2f));
        return Vector3.Distance(a + u * t, p);
    }
}
