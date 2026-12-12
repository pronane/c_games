#ifndef GAELIC_CONTACT_IK_H
#define GAELIC_CONTACT_IK_H
/* Presentation-only support-foot hold (#778 S3).
 *
 * The action root path moves the drawn body by up to 0.24 m on a kick and 1.8 m
 * on a kickout while the pose itself is in-place, so a planted support foot
 * travels with the body and slides on the grass. These helpers compute the
 * model-space target that keeps that foot's world position fixed, and report how
 * much of the slide is left. Nothing here touches simulation coordinates. */
int ga_contact_ik_enabled_from(const char *value);   /* GF_NO_CONTACT_IK: "1" disables */
int ga_contact_ik_enabled(void);
/* foot/offset in the body's own basis; yaw rotates model space into world about
 * +Y, matching the drawing transform. Writes the held model-space foot target. */
void ga_contact_ik_target(const float foot[3], const float offset_world[3], float yaw, float out[3]);
/* Remaining XZ travel of the foot in world metres: the distance between the
 * world foot without the offset and the world foot after the correction. */
float ga_contact_ik_drift(const float foot_before[3], const float foot_after[3],
                          const float offset_world[3], float yaw);
/* 1 while the foot is at plant height (<= 0.125 m), fading to 0 by 0.185 m, so an
 * airborne foot is never pulled back to the ground. */
float ga_contact_ik_weight(float foot_height);
#endif
