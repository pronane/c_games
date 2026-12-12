// Arena FC - pure-C# broadcast camera plan.
//
// The 06.11.2026 recording showed the old camera whipping around the pitch: the
// player/shoulder modes were built from the player's INSTANT facing, so every
// stick direction change spun the camera, and near a corner it ended up outside
// the pitch looking at the stands.  The first fix gave the ball-following modes a
// fixed sideline orientation.  The SECOND pass removes the remaining continuous
// drift: a dead-zone focus point only recentres after the ball/player leave the
// inner frame, and camera height no longer breathes with ball-player separation.
// The plan stays Godot-free so the headless core suite can assert the framing.
using System;
using System.Numerics;

namespace ArenaFC.Core;

public struct CameraPlan
{
    public Vector3 Target;
    public Vector3 Look;
    public Vector3 Up;
    public float Fov;
}

public static class BroadcastPlan
{
    /// <summary>Default broadcast camera: metres up, metres back from the play, lens (degrees).  Statics so the
    /// GPU look runs can try eFootball's angle (--qa-cam-h / --qa-cam-back / --qa-cam-fov, #733).</summary>
    /// #733 (A40, 6 Dec): 16.5 m up, 42 m back, 23 degrees - the far touchline at 15% down the frame with the stands
    /// above it (eFootball 27: 15.5%), players 4.0% of the frame (3.6-4.4%), colourfulness 49 (48).  The old 24 m /
    /// 34 m / 26 degree shot looked down at a frame full of grass.
    public static float BroadcastHeight = 16.5f, BroadcastBack = 42f, BroadcastFov = 23f;
    public const int ModeCount = 7;

    public static string ModeName(int mode) => mode switch
    {
        0 => "Broadcast", 1 => "Ball follow", 2 => "Shoulder", 3 => "Sideline",
        4 => "Tactical", 5 => "Goal-line", _ => "Spider"
    };

    private static Vector3 ClampPitch(Vector3 v, float marginX, float marginZ)
    {
        return new Vector3(
            Mx.Clamp(v.X, -Mx.HalfLength - marginX, Mx.HalfLength + marginX),
            v.Y,
            Mx.Clamp(v.Z, -Mx.HalfWidth - marginZ, Mx.HalfWidth + marginZ));
    }

    /// <summary>Weighted midpoint of the ball and the controlled player.  The
    /// renderer keeps this in a dead zone instead of chasing it every frame.</summary>
    public static Vector3 Focus(Vector3 ball, Vector3 player) => Focus(ball, player, Vector3.Zero);

    /// <summary>How much the ball alone should own the shot (0..1, #758 "camera not following the ball into the
    /// goal"): a hard-struck ball (12 -> 22 m/s) or a ball in and around a penalty area (inside 20 m of a goal
    /// line, fully inside 12 m).</summary>
    public static float BallUrgency(Vector3 ball, Vector3 ballVel)
    {
        float speed = new Vector2(ballVel.X, ballVel.Z).Length();
        float struck = Mx.Clamp((speed - 12f) / 10f, 0f, 1f);
        float nearGoal = Mx.Clamp((MathF.Abs(ball.X) - (Mx.HalfLength - 20f)) / 8f, 0f, 1f);
        return MathF.Max(struck, nearGoal);
    }

    /// <summary>Weighted midpoint of the ball and the controlled player (55/45), sliding to the ball itself as
    /// <see cref="BallUrgency"/> rises - a shot and the ball in the net stay in frame.</summary>
    public static Vector3 Focus(Vector3 ball, Vector3 player, Vector3 ballVel)
    {
        float playerW = .45f * (1f - BallUrgency(ball, ballVel));
        Vector3 focus = Vector3.Lerp(new Vector3(ball.X, 0f, ball.Z),
                                     new Vector3(player.X, 0f, player.Z), playerW);
        return ClampPitch(focus, 4f, 4f);
    }

    public static float FocusDeadzone(int mode) => mode == 4 ? 14f : 3.5f;

    /// <summary>Advance the held camera focus.  Small ball/player movement does not
    /// move the camera at all; a breakaway eases toward the desired focus but keeps
    /// it one dead-zone radius behind so the shot never snaps.</summary>
    public static Vector3 AdvanceFocus(Vector3 previous, Vector3 desired, float dt, int mode)
        => AdvanceFocus(previous, desired, dt, mode, 0f);

    /// <summary>As above; with ball urgency the dead zone shrinks (3.5 -> 1.5 m) and the camera catches up
    /// faster (1.8 -> 5/s), so it follows a shot instead of drifting after it.</summary>
    public static Vector3 AdvanceFocus(Vector3 previous, Vector3 desired, float dt, int mode, float urgency)
    {
        urgency = Mx.Clamp(urgency, 0f, 1f);
        float dead = FocusDeadzone(mode) * (1f - .57f * urgency);
        Vector3 delta = desired - previous;
        float d = delta.Length();
        if (d <= dead || d < 1e-5f) return previous;
        Vector3 destination = previous + delta * ((d - dead) / d);
        float rate = (mode == 4 ? 1.1f : 1.8f) + 3.2f * urgency;
        float k = 1f - MathF.Exp(-dt * rate);
        return Vector3.Lerp(previous, destination, k);
    }

    /// <summary>Stable camera framing for one render frame.  `heading` is the
    /// SMOOTHED player direction supplied by BroadcastCamera, never the raw
    /// per-tick facing.  Ball and controlled player are both kept in view.</summary>
    public static CameraPlan Compute(int mode, Vector3 ball, Vector3 player, Vector3 heading)
        => Compute(mode, ball, player, heading, Focus(ball, player));

    public static CameraPlan Compute(int mode, Vector3 ball, Vector3 player, Vector3 heading, Vector3 focus)
    {
        focus = ClampPitch(focus, 4f, 4f);
        float separation = Vector2.Distance(new Vector2(ball.X, ball.Z),
                                           new Vector2(player.X, player.Z));
        // Keep the default broadcast shot close through normal play. Only widen
        // after the ball and controlled player begin to separate substantially.
        float adaptiveWiden = Mx.Clamp((separation - 12f) * .32f, 0f, 14f);
        float widen = Mx.Clamp(separation * .18f, 0f, 9f);
        Vector3 h = heading.LengthSquared() > 1e-6f ? Vector3.Normalize(heading) : new Vector3(1f, 0f, 0f);
        Vector3 side = new(-h.Z, 0f, h.X);
        Vector3 up = new(0f, 1f, 0f);
        Vector3 target, look;
        float fov;

        switch (mode)
        {
            case 1: // closer ball-following sideline shot, like the reference clip
                target = ClampPitch(new Vector3(focus.X - 4f, 20f, focus.Z + 30f), 12f, 20f);
                look = ClampPitch(new Vector3(focus.X, 1.1f, focus.Z), 2f, 2f);
                fov = 56f + widen;
                break;
            case 2: // behind the player, but using a damped heading
                target = ClampPitch(player - h * 12f + new Vector3(0f, 7.5f, 0f) + side * 2.2f, 14f, 20f);
                look = ClampPitch(player + h * 6f + new Vector3(0f, 1.2f, 0f), 2f, 2f);
                fov = 62f + widen * .5f;
                break;
            case 3: // low, wide sideline
                target = ClampPitch(new Vector3(focus.X - 2f, 13f, focus.Z + 24f), 12f, 18f);
                look = ClampPitch(new Vector3(focus.X, 1.1f, focus.Z), 2f, 2f);
                fov = 58f + widen;
                break;
            case 4: // straight-down tactical: -Z is the stable screen-up vector
                target = new Vector3(focus.X * .35f, 62f, focus.Z * .2f + .001f);
                look = new Vector3(focus.X * .35f, 0f, focus.Z * .2f);
                up = new Vector3(0f, 0f, -1f);
                fov = 58f;
                break;
            case 5: // Goal-line: behind the goal, low angle
                float goalX = ball.X > 0 ? Mx.HalfLength + 8f : -Mx.HalfLength - 8f;
                target = new Vector3(goalX, 4f, ball.Z * 0.3f);
                look = new Vector3(ball.X, 1f, ball.Z);
                fov = 50f;
                break;
            case 6: // Spider: high above centre, rotating slowly
                float angle = (ball.X + ball.Z) * 0.01f; // slow rotation based on ball pos
                target = new Vector3(
                    MathF.Cos(angle) * 40f,
                    55f,
                    MathF.Sin(angle) * 40f
                );
                look = new Vector3(ball.X, 0f, ball.Z);
                fov = 45f;
                break;
            default: // default broadcast: closer active-play framing, stable and facing-independent
                // FC-style telephoto broadcast (GPU run 5 Dec): 24 m up and 34 m back (~42 m from
                // the play) on a 28 degree lens.  The old 27.6 m / 45 degree shot drew a focus player
                // ~5% of the frame and the rest at 2.6% (median); the longer lens keeps about the
                // same pitch in view but flattens perspective, so players across the shot are near
                // FC 25's ~8% and far ones no longer shrink to specks.
                // The camera never goes past 20 m beyond the touchline: the Sprite Forge bowls'
                // roofs start ~24 m out (19 m up), so play on the near touchline brings it closer
                // and steeper, as a gantry camera would, instead of looking down through the roof.
                target = ClampPitch(new Vector3(focus.X - 4.5f, BroadcastHeight, focus.Z + BroadcastBack), 14f, 20f);
                look = ClampPitch(new Vector3(focus.X, 1.2f, focus.Z), 2f, 2f);
                // #733: eFootball's players measure 3.6% of frame height (#732, 1280 px, all players on the grass),
                // ours 3.1% on the 28 degree lens; 24 degrees measured 4.2% on the GPU (5 Dec): 26 degrees
                fov = BroadcastFov + adaptiveWiden * .6f;
                break;
        }
        // Looking straight down its own up axis is degenerate; the tactical mode
        // uses -Z and every other mode keeps a large +Z offset from the look point.
        if (mode != 4 && MathF.Abs(target.Z - look.Z) < 8f)
        {
            float dz = target.Z - look.Z;
            target.Z += dz >= 0f ? 8f : -8f;
        }
        return new CameraPlan { Target = target, Look = look, Up = up, Fov = fov };
    }
}
