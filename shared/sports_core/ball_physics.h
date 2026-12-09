#ifndef SHARED_SPORTS_CORE_BALL_PHYSICS_H
#define SHARED_SPORTS_CORE_BALL_PHYSICS_H

#include <stddef.h>
#include <stdint.h>

/*
 * One portable ball model for every game that shares sports_core (#781).
 *
 * Pure C99: no engine types, no allocation, no randomness of its own. The
 * caller owns the state and supplies the one random sample the model can use,
 * so a replay is a function of the inputs alone.
 *
 * Units: metres, seconds, m/s, m/s^2. Y is up, the ground is y = 0 and the ball
 * rests with its centre at `radius`.
 *
 * THE MODEL - order of operations inside one step. This is the specification;
 * any second implementation (the TS port, the Python parity test) must follow
 * it in exactly this order to match bit for bit.
 *
 *   1. Snapshot prev_vx, prev_vz.
 *   2. Magnus, only while in flight, only above `magnus_altitude_min`, only
 *      when |spin| > 1e-3 m/s^2 worth of effect and horizontal speed > 1e-3:
 *          hs = sqrt(vx*vx + vz*vz)
 *          a  = spin * magnus                       (m/s^2, lateral)
 *          vx += -prev_vz / hs * a * dt
 *          vz +=  prev_vx / hs * a * dt
 *          spin *= max(0, 1 - spin_decay * dt)
 *   3. Drag, only while in flight, only when `drag` > 0:
 *          speed = |v|                               (3D)
 *          k = drag * speed * dt
 *          v -= v / speed * k                        (quadratic in speed)
 *   4. Horizontal integration with the average of the pre- and post-impulse
 *      velocity (this is the shipped behaviour, which is why drag and Magnus
 *      are applied before it):
 *          x += (prev_vx + vx) * 0.5 * dt
 *          z += (prev_vz + vz) * 0.5 * dt
 *   5. Vertical integration while in flight:
 *          next_y = y + vy*dt - 0.5*gravity*dt*dt
 *      If next_y > radius: y = next_y, vy -= gravity*dt. Done.
 *   6. Ground contact. Solve the landing time inside this step analytically:
 *          disc    = vy*vy + 2*gravity*max(y - radius, 0)
 *          t_land  = (vy + sqrt(disc)) / gravity      clamped to [0, dt]
 *          t_roll  = dt - t_land
 *      advance x/z to the contact point with the average-acceleration form the
 *      shipped code uses:
 *          ax = (vx - prev_vx)/dt, az = (vz - prev_vz)/dt
 *          x  = prev_x + prev_vx*t_land + 0.5*ax*t_land*t_land + vx*roll_factor
 *          (same for z, with roll_factor = t_roll*(1+drag_roll)*0.5,
 *           drag_roll = max(0, 1 - roll_drag*t_roll))
 *      Impact speed is vy at contact: vy_impact = vy - gravity*t_land.
 *   7. Bounce or absorb. Absorb when `restitution[surface]` is 0, when
 *      |vy_impact| < `min_bounce_speed`, or when the extra bounce would be
 *      meaningless - the flight ends, y = radius, vy = 0, in_flight = 0, and the
 *      horizontal velocity is multiplied by drag_roll. Otherwise:
 *          e       = restitution[surface] * (1 + bounce_variation*(2*rng01-1))
 *          vy      = -vy_impact * e
 *          vx     *= friction[surface]
 *          vz     *= friction[surface]
 *          spin   *= spin_bounce
 *          y       = radius
 *      and the ball stays in flight (in_flight = 1). The remainder of the step
 *      after the bounce is deliberately not integrated: at 60 Hz the ball leaves
 *      the surface within a few millimetres, and pretending otherwise is how
 *      bounce models start depending on the frame rate.
 *   8. Grounded (not in flight) steps decay horizontal velocity and do nothing
 *      else:  vx *= max(0, 1 - roll_drag*dt), same for vz.
 *
 * Everything is float32. SPORTS_BALL_MODEL_VERSION changes whenever a step of
 * the specification changes meaning; recorded vectors carry it.
 */

#define SPORTS_BALL_MODEL_VERSION 1u

typedef enum SportsBallSurface {
    SPORTS_BALL_SURFACE_GRASS = 0, /* pitch turf */
    SPORTS_BALL_SURFACE_HARD = 1,  /* boards, car park, synthetic */
    SPORTS_BALL_SURFACE_COUNT = 2
} SportsBallSurface;

typedef struct SportsBallParams {
    uint32_t version;
    float gravity;              /* m/s^2, positive means downward            */
    float radius;               /* m, centre height at rest                  */
    float drag;                 /* 1/m, quadratic; 0 disables                */
    float magnus;               /* m/s^2 per unit spin; 0 disables           */
    float magnus_altitude_min;  /* m; below this the Magnus term is skipped  */
    float spin_decay;           /* 1/s                                       */
    float roll_drag;            /* 1/s                                       */
    float restitution[SPORTS_BALL_SURFACE_COUNT]; /* 0 = absorb, no bounce   */
    float friction[SPORTS_BALL_SURFACE_COUNT];    /* horizontal retention    */
    float spin_bounce;          /* spin retained on a bounce                 */
    float bounce_variation;     /* +/- fraction of restitution, 0 = none     */
    float min_bounce_speed;     /* m/s; slower impacts are absorbed          */
} SportsBallParams;

typedef struct SportsBallState {
    float x;
    float y;
    float z;
    float vx;
    float vy;
    float vz;
    float spin;      /* signed scalar; sign picks the side it curves to */
    int in_flight;
} SportsBallState;

typedef struct SportsBallStepResult {
    int bounced;   /* ground contact this step, ball stayed in flight */
    int landed;    /* ground contact this step, flight ended         */
    int surface;   /* which surface the contact used                 */
} SportsBallStepResult;

/* Model parameters. `sports_ball_params_gaelic()` is the shipped Gaelic/Hurling
 * behaviour (round size-5 ball: no drag, no bounce, curve 6.0, roll 1.8) and is
 * what the S0 golden vectors record. `_aussie()` is the oval Sherrin numbers the
 * TS model used, expressed in this parameter set so the port has a target. */
SportsBallParams sports_ball_params_gaelic(void);
SportsBallParams sports_ball_params_hurling(void);
SportsBallParams sports_ball_params_aussie(void);
/* Copies gravity and radius into a behaviour-identical set: drag 0, Magnus 6.0
 * (the value the inline `curve_acceleration = curve * 6.0f` encoded), decay
 * 0.35, roll drag 1.8, no bounce. Used to prove the shared step reproduces the
 * shipped flight exactly. */
SportsBallParams sports_ball_params_legacy(float gravity, float radius);

/* One fixed step. `rng01` is the caller's uniform sample in [0, 1); it is only
 * read when the ball bounces with bounce_variation > 0. Returns the contacts
 * that happened inside the step. */
SportsBallStepResult sports_ball_step(SportsBallState *ball, const SportsBallParams *params,
                                      SportsBallSurface surface, float dt, float rng01);

/* Where the ball crosses height `target_y` on its way down, ignoring drag and
 * Magnus (the shipped landing predictions do the same). Never writes NaN: if
 * the ball is already below the target or not in flight, writes the current
 * position and t = 0. */
void sports_ball_predict_landing(const SportsBallState *ball, const SportsBallParams *params,
                                 float target_y, float *out_x, float *out_z, float *out_t);

/* Data-driven parameters (issue #781 requirement 6). The format is one
 * `key = value` per line; blank lines and lines starting with '#' are ignored.
 * Unknown keys are an error so a typo cannot silently leave a default in place.
 * Keys: gravity radius drag magnus magnus_altitude_min spin_decay roll_drag
 *       restitution_grass restitution_hard friction_grass friction_hard
 *       spin_bounce bounce_variation min_bounce_speed
 * Returns the number of keys applied, or -1 on a malformed line, unknown key or
 * non-finite value. The parameters are only written on success. */
int sports_ball_params_parse(SportsBallParams *out, const char *text);

#endif
