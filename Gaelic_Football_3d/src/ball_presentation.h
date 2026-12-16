#ifndef GAELIC_BALL_PRESENTATION_H
#define GAELIC_BALL_PRESENTATION_H

/* Gaelic ball readability — presentation only (#694).
 *
 * The sim owns the ball (shared/sports_core/ball_physics). This owns how big
 * the ball is drawn and when a locator is shown, so a 0.22 m ball stays readable
 * at the gameplay camera's typical 18–28 m distance. The law is the same one
 * aussies_rules_3d/src/render/ballReadability.ts uses: the ball's minor diameter
 * (0.22 m for a size-5 round ball) divided by metres-per-pixel at its depth,
 * clamped to [1, 2.5] so a close ball is not enlarged. No sim type, no RNG,
 * no allocation — a pure function of camera geometry.
 */

typedef struct GaelicBallPresentation {
    float scale;          /* draw scale to apply to the model/sphere */
    float minor_pixels;   /* ball's screen size after scaling, px */
    float locator_metres; /* world radius of the 14 px locator ring */
} GaelicBallPresentation;

#define GAELIC_BALL_MINOR_DIAMETER 0.22f
#define GAELIC_BALL_LOCATOR_PX     5.5f

GaelicBallPresentation gaelic_ball_presentation(float depth_m, float fov_deg, float viewport_h_px);

#endif
