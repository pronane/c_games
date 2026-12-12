// Presentation-only: edge-triggered motion events -> ProceduralAudio.
// Does not touch MatchState / sim authority.
using ArenaFC.Core.Animation;
using Godot;

namespace ArenaFC.GodotGame;

public static class MotionAudio
{
    /// <summary>Footsteps carry only near the ball (the broadcast microphones follow play).</summary>
    public const float FootstepRange = 14f;

    /// <summary>How loud (0..1) a footstep is: nothing beyond <see cref="FootstepRange"/> m of the ball or below a
    /// jog, louder when closer and faster.  Before 7 Dec every one of the 22 players' steps played at near-kick
    /// volume wherever they were - a continuous thumping the owner heard as kicks.</summary>
    public static float FootstepGain(float distanceToBall, float speed)
    {
        if (distanceToBall >= FootstepRange || speed < 1.5f) return 0f;
        float near = 1f - distanceToBall / FootstepRange;
        return near * near * Mathf.Clamp(speed / 7f, .3f, 1f);
    }

    /// <summary>Play boot plant and soft contact backup sounds from MotionState edges.</summary>
    public static void Play(Node host, MotionState motion, float distanceToBall = 0f, float speed = 0f)
    {
        if (host == null || motion == null) return;
        var audio = host.GetNodeOrNull("/root/Audio");
        if (audio == null) return;

        if (motion.FootstepLeft || motion.FootstepRight)
        {
            float g = FootstepGain(distanceToBall, speed);
            if (g > 0f) audio.Call("play_boot", "grass", g);
        }

        if (!motion.ContactCrossed) return;
        // Soft backup when no MatchEvent raised for this contact frame.
        if (motion.LastIntent is PlayerIntent.Pass or PlayerIntent.ThroughBall)
            audio.Call("play_pass");
        else if (motion.LastIntent is PlayerIntent.Shoot)
            audio.Call("play_kick");
    }
}
