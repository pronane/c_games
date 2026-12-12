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
 *   1a. Orientation, only for an oval (`axis_ratio > 1`), only while in flight:
 *          tumble += tumble_rate * |v_horizontal| * dt        (wrapped to [0, 2pi))
 *          area   = sqrt(cos^2(tumble) + axis_ratio^2 * sin^2(tumble))
 *      `tumble` is the angle between the long axis and the vertical; `area` is the
 *      projected frontal area as a fraction of the ball's end-on area, so it runs
 *      from 1 (nose first, least drag) to `axis_ratio` (side on, most). The angle
 *      advances with distance travelled rather than with time, because a tumbling
 *      oval turns once per so many metres, not once per so many seconds. Wrapped
 *      by subtraction, not by fmod, so all three implementations agree exactly.
 *      With `axis_ratio` 1 this whole step and its consequences are skipped: a
 *      sphere has no orientation, and the v2 arithmetic has to stay reproducible.
 *   2. Magnus, only while in flight, only above `magnus_altitude_min`, only
 *      when |spin| > 1e-3 and horizontal speed > 1e-3:
 *          hs = sqrt(vx*vx + vz*vz)
 *          a  = spin * magnus * (magnus_speed_gain > 0 ? |v| : 1)
 *          vx += -prev_vz / hs * a * dt
 *          vz +=  prev_vx / hs * a * dt
 *          spin *= max(0, 1 - spin_decay * dt)
 *      With `magnus_speed_gain` 0 the acceleration is constant (the shipped
 *      term); with it 1 the acceleration scales with speed, which is what a
 *      spinning sphere actually does (F ~ omega*v, so a ~ omega*|v|).
 *   3. Drag, only while in flight. Two terms, applied in this order, each only
 *      when its coefficient is positive:
 *          speed = |v|                                        (3D)
 *          v -= v * drag_linear * dt                          (linear, 1/s)
 *          v -= v * (drag_quadratic * speed * dt)             (quadratic, 1/m)
 *      Linear is what both games shipped (the TS model's `AIR_DRAG * speed`
 *      reduces to the same thing); quadratic is the aerodynamic form, and
 *      `sports_ball_params_physical()` computes it from the ball rather than
 *      from a guess. The order matters only when both are non-zero.
 *      An oval scales only the quadratic term, by `area` from step 1a:
 *          drag_quadratic_eff = drag_quadratic * area
 *      The linear term is the legacy feel knob, not aerodynamics, so it is left
 *      alone - no shipped ball uses both.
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
 *      and the ball stays in flight (in_flight = 1).
 *      An oval that lands off its point peels. The ground still supplies the
 *      same normal impulse it would have supplied to a point landing, but an
 *      off-centre contact tilts the direction that impulse acts in by
 *      `phi = point_bounce * sin(2*tumble)`, so some of it goes along the ground
 *      instead of all of it going up: the ball kicks on when one end catches and
 *      checks back when the other does, and peels by nothing at all when it
 *      lands flat (tumble 0 or pi) or nose-first (pi/2). With `J` the unpeeled
 *      normal rebound and `u` the horizontal unit vector along travel:
 *          J    = -vy_impact * e
 *          vy   = J * cos(phi)
 *          vx  += J * sin(phi) * ux
 *          vz  += J * sin(phi) * uz
 *      The vertical rebound is therefore never greater than the unpeeled one and
 *      never negative for |phi| < pi/2, and the ball still comes to rest: the
 *      peel moves momentum between directions, it does not manufacture it.
 *      Only when axis_ratio > 1 and the horizontal speed is above 1e-3. The remainder of the step
 *      after the bounce is deliberately not integrated: at 60 Hz the ball leaves
 *      the surface within a few millimetres, and pretending otherwise is how
 *      bounce models start depending on the frame rate.
 *   8. Grounded (not in flight) steps decay horizontal velocity and do nothing
 *      else:  vx *= max(0, 1 - roll_drag*dt), same for vz.
 *
 * Everything is float32. SPORTS_BALL_MODEL_VERSION changes whenever a step of
 * the specification changes meaning; recorded vectors carry it. v2 split the
 * drag term into linear and quadratic and added the speed-coupled Magnus; the
 * v1 behaviour is exactly v2 with drag_quadratic = 0 and magnus_speed_gain = 0,
 * which the golden vectors still record frame for frame. v3 added step 1a (the
 * oval); its twelve sphere cases reproduce the v2 frames to the bit with a zero
 * tumble column, so v2 is exactly v3 with axis_ratio = 1.
 */

#define SPORTS_BALL_MODEL_VERSION 3u

typedef enum SportsBallSurface {
    SPORTS_BALL_SURFACE_GRASS = 0, /* pitch turf */
    SPORTS_BALL_SURFACE_HARD = 1,  /* boards, car park, synthetic */
    SPORTS_BALL_SURFACE_COUNT = 2
} SportsBallSurface;

typedef struct SportsBallParams {
    uint32_t version;
    float gravity;              /* m/s^2, positive means downward            */
    float radius;               /* m, centre height at rest                  */
    float drag_linear;          /* 1/s, applied as v -= v*k*dt; 0 disables   */
    float drag_quadratic;       /* 1/m, applied as v -= v*(k*|v|)*dt; 0 off  */
    float magnus;               /* m/s^2 per unit spin (times |v| when the
                                 * speed gain is on); 0 disables             */
    float magnus_speed_gain;    /* 0: constant lateral accel (shipped term),
                                 * 1: a = magnus*spin*|v|                    */
    float magnus_altitude_min;  /* m; below this the Magnus term is skipped  */
    float spin_decay;           /* 1/s                                       */
    float roll_drag;            /* 1/s                                       */
    float restitution[SPORTS_BALL_SURFACE_COUNT]; /* 0 = absorb, no bounce   */
    float friction[SPORTS_BALL_SURFACE_COUNT];    /* horizontal retention    */
    float spin_bounce;          /* spin retained on a bounce                 */
    float bounce_variation;     /* +/- fraction of restitution, 0 = none     */
    float min_bounce_speed;     /* m/s; slower impacts are absorbed          */
    /* The oval (#694). All three are inert at their defaults, so every ball that
     * shipped before they existed is bit-for-bit unchanged. */
    float axis_ratio;           /* long:short semi-axis; 1 = a sphere         */
    float tumble_rate;          /* rad of tumble per metre travelled; 0 = none */
    float point_bounce;         /* rad of peel at a shoulder-first landing    */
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
    float tumble;    /* rad, angle between the long axis and the vertical;
                      * the orientation the renderer needs to draw an oval, and
                      * what the drag and bounce rules above are functions of     */
} SportsBallState;

typedef struct SportsBallStepResult {
    int bounced;   /* ground contact this step, ball stayed in flight */
    int landed;    /* ground contact this step, flight ended         */
    int surface;   /* which surface the contact used                 */
} SportsBallStepResult;

/* The physical properties a ball has, as opposed to the coefficients the
 * integrator wants. Units: kg, m, kg/m^3, radians. `drag_coefficient` is the
 * usual Cd (about 0.25 in the turbulent regime a kicked ball lives in, nearer
 * 0.5 laminar); `lift_slope` is dC_L/d(omega*r/v), about 0.2-0.3 for a football.
 * `sports_ball_params_physical()` turns these into coefficients, so a change of
 * ball is a change of data, not of magic numbers:
 *   A = pi*r^2
 *   drag_quadratic = 0.5*rho*Cd*A/m          (1/m)
 *   magnus         = 0.5*rho*A*r*C_L'/m      (a = magnus*spin*|v|)
 * The flight model has no spin decay or bounce of its own to derive, so those
 * keep their shipped values and the caller overrides them if it wants to. */
typedef struct SportsBallShape {
    float mass_kg;
    float radius_m;
    float drag_coefficient;
    float lift_slope;
    float air_density;
} SportsBallShape;

/* Model parameters. `sports_ball_params_gaelic()` is the shipped Gaelic
 * behaviour (round size-5 ball: Cd 0.20 drag, a 0.5/0.65 bounce, curve 6.0 on
 * the game's normalised scale, roll 1.8) and is what the golden vectors record.
 * `_hurling()` is still the shipped legacy flight (no drag, no bounce) - the
 * sliotar as a small football; `_hurling_sliotar()` is the physical ball #704
 * proposes, and nothing reads it yet.
 * `_aussie()` is the oval Sherrin numbers the TS model used, expressed in this
 * parameter set so the port has a target. */
SportsBallParams sports_ball_params_gaelic(void);
SportsBallParams sports_ball_params_hurling(void);
SportsBallParams sports_ball_params_aussie(void);

/* #694: the same oval with its real measurements (280 x 175 mm) and the tumble
 * and shoulder-peel rules switched on. Not the shipped game's profile yet: the
 * shipped one is pinned and switching would move every bounce height, so it is a
 * capture-first change. See "The oval itself" in BALL_PHYSICS.md. */
SportsBallParams sports_ball_params_aussie_oval(void);

/* #704: the sliotar's physical properties - 110 g, 72 mm, Cd 0.35 - and the
 * candidate flight that follows from them. A candidate, not the shipped ball:
 * `sports_ball_params_hurling()` is still what ball_hurling.txt describes, and
 * switching is an owner decision made against the `--hurling` report rather than
 * a number edit. See "The sliotar" in BALL_PHYSICS.md. */
SportsBallShape sports_ball_shape_hurling(void);
SportsBallParams sports_ball_params_hurling_sliotar(void);
/* Copies gravity and radius into a behaviour-identical set: drag 0, Magnus 6.0
 * (the value the inline `curve_acceleration = curve * 6.0f` encoded), decay
 * 0.35, roll drag 1.8, no bounce. Used to prove the shared step reproduces the
 * shipped flight exactly. */
SportsBallParams sports_ball_params_legacy(float gravity, float radius);
/* Coefficients derived from the ball's physical properties, with the shipped
 * gravity, spin decay, roll drag and bounce behaviour. The circle is assumed to
 * present its full frontal area; an oval's projected area changes as it tumbles,
 * and step 1a is what handles that. */
SportsBallParams sports_ball_params_physical(const SportsBallShape *shape);
/* A round size-5 football: 0.44 kg, 0.11 m radius, Cd 0.25, C_L' 0.25, sea-level
 * air. Convenience for tests and for the Gaelic data file. */
SportsBallShape sports_ball_shape_gaelic(void);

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

/* Vertical launch speed that makes a ball, struck at `horizontal_speed` from
 * `from_height`, cross `distance` metres downrange at `cross_height`.
 *
 * This is the shot solver the AI aims with. It steps the same integrator the ball
 * will actually fly in, so drag, the Magnus term and a bounce short of the target
 * are all accounted for, and it is deterministic (fixed 1/120 s step, fixed
 * bisection). The pre-#781 closed form `(h - h0 + g t^2 / 2) / t` with `t = d / v`
 * assumes the horizontal speed is constant, which is exactly the assumption a
 * dragged ball breaks: it asks for the loft a vacuum needs, so the ball lands
 * short by the amount the air took.
 *
 * Returns 0.0f when no launch at that speed reaches the target - too far, or the
 * ball lands first. The caller decides what to do about it rather than being
 * handed a number that cannot work. */
float sports_ball_launch_speed_for(const SportsBallParams *params, float distance,
                                   float horizontal_speed, float from_height,
                                   float cross_height, SportsBallSurface surface);

/* Data-driven parameters (issue #781 requirement 6). The format is one
 * `key = value` per line; blank lines and lines starting with '#' are ignored.
 * Unknown keys are an error so a typo cannot silently leave a default in place.
 * Keys: gravity radius drag_linear drag_quadratic magnus magnus_speed_gain
 *       magnus_altitude_min spin_decay roll_drag restitution_grass
 *       restitution_hard friction_grass friction_hard spin_bounce
 *       bounce_variation min_bounce_speed axis_ratio tumble_rate point_bounce
 * Returns the number of keys applied, or -1 on a malformed line, unknown key or
 * non-finite value. The parameters are only written on success. */
int sports_ball_params_parse(SportsBallParams *out, const char *text);

#endif
