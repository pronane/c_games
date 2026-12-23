#ifndef ARENA_MOTION_H
#define ARENA_MOTION_H

/* Engine- and sport-independent motion matching. Coordinates are supplied by
 * the caller in its own consistent facing-root XZ basis, metres and seconds.
 * Caller owns all structs and buffers; the core does not allocate or free them.
 * Concurrent searches of a finalized, unchanged database are safe; synchronize
 * writes, finalization, lifetime, and stateful helpers with other accesses.
 * Most int-returning validators return 1 on success and 0 on invalid input;
 * search returns a row index or -1. Consult each function's documented contract.
 * Public structs are concrete C layouts, not an independently versioned wire
 * format. Bindings must use the matching header and compatible C ABI. For an
 * opaque, separately versioned database FFI see arena_motion_abi.h. */
#define AM_API_VERSION 2u
#define AM_FEATURE_SCHEMA_VERSION 1u
/* Version of the bytes a client cache stores for this core: the row layout, the feature layout it
 * embeds and the action-row fields. Bump it whenever any of those change, so a cache written by an
 * older core is rejected and rebuilt instead of being read with the wrong meaning. A client's own
 * container revision is separate and must bump when its framing changes. */
#define AM_CACHE_VERSION 1u
#define AM_DIMENSIONS 24
#define AM_MAX_ROWS 4096
#define AM_ANY (-1)
#define AM_NO_CONTACT 1.5f

typedef struct {
    int clip, category, ball, action;
    float time;
    float feature[AM_DIMENSIONS];
} AMRow;

typedef struct {
    AMRow rows[AM_MAX_ROWS];
    int count, ready;
    float scale[AM_DIMENSIONS], weight[AM_DIMENSIONS];
} AMDatabase;

typedef struct {
    int clip, category, ball, action; /* AM_ANY disables a filter */
    float feature[AM_DIMENSIONS];
} AMQuery;

/* Initialize caller-owned storage, clearing rows and setting default weights;
 * a NULL pointer is a no-op. Reinitializing discards all existing rows. */
void am_init(AMDatabase *db);
/* Copy one row into the database. Returns 1 on success, 0 on invalid input or
 * capacity exhaustion. IDs and time must be nonnegative; time and features
 * must be finite. Success invalidates finalization; failure leaves db intact. */
int am_add(AMDatabase *db, const AMRow *row);
/* Compute per-dimension normalization scales for a nonempty database.
 * Returns 1 on success. Returns 0 for invalid input, weights or scales; a
 * failure after validation begins can clear ready and modify some scales. */
int am_finalize(AMDatabase *db);
/* Returns an index or -1; equal costs resolve in insertion order. All specified
 * filters are hard constraints. No game simulation or renderer state is touched. */
int am_search(const AMDatabase *db, const AMQuery *query);
/* Optional predicate for additional candidate constraints; nonzero accepts the
 * row. The row pointer is borrowed for the call and must not be mutated. A
 * NULL predicate accepts every candidate that passes the query filters. The
 * caller must synchronize any predicate context used across threads. */
typedef int (*AMRowPredicate)(const AMRow *row, void *context);
int am_search_if(const AMDatabase *db, const AMQuery *query, AMRowPredicate predicate, void *context);
/* Initialize features to zero and all four filters to AM_ANY; NULL is a no-op. */
void am_query_init(AMQuery *query);
/* Event-synced release selection (#692): among rows passing the query
 * filters, choose the lowest-cost row under the am_search metric (equal costs
 * resolve in insertion order) whose declared contact can meet `deadline_s` at
 * a playback rate within [rate_min, rate_max]. A row is viable only when its
 * time-to-contact (feature [23]) is nonnegative and below AM_NO_CONTACT and
 * rate = ttc / deadline_s lies within the bounds. Writes the entry pose time,
 * expected contact time (entry + ttc) and required rate. On a valid call with
 * no viable row, writes row = -1 and zeroes the remaining fields — callers
 * fall back to am_search and keep the simulation-authoritative release.
 * Returns 1 on a valid call (row may be -1), 0 on invalid input (NULL
 * pointers, unready or oversized database, nonfinite query features or
 * scales, deadline_s <= 0, or rate_min <= 0 / rate_min > rate_max), leaving
 * match unchanged. This only selects presentation entry and rate; the caller
 * owns simulation release timing. */
typedef struct {
    int row;
    float entry_s, contact_s, rate;
} AMContactMatch;
int am_search_contact_deadline(const AMDatabase *db, const AMQuery *q,
                               float deadline_s, float rate_min, float rate_max,
                               AMContactMatch *match);
/* Foot positions/velocities in the first 8 values; root velocity, yaw rate,
 * damped-pursuit future positions/facings, then time to contact. Inputs must
 * be finite and time_to_contact nonnegative. Returns 1 on success, 0 on
 * invalid or nonfinite result; out may have been modified on failure. */
int am_build_features(float out[AM_DIMENSIONS], const float foot[8],
                      float vx, float vz, float yaw_rate,
                      float desired_vx, float desired_vz, float desired_yaw_rate,
                      float time_to_contact);
/* Map elapsed simulation seconds to clip seconds. Before deadline, linearly
 * interpolate entry to contact; at deadline use contact; afterward advance at
 * rate_after until clip_end. All inputs must be finite, elapsed >= 0, deadline
 * > 0, 0 <= entry <= contact <= clip_end, and rate_after >= 0. Returns 1 on
 * success, 0 for invalid input; invalid arguments leave clip_time unchanged.
 * This only computes presentation time: the caller owns simulation events. */
int am_action_time(float elapsed, float deadline, float entry, float contact,
                   float rate_after, float clip_end, float *clip_time);
/* Diagnostic for a monotonic sampled action clock. Sets AM_STEP_EVENT when
 * before < event <= after and AM_STEP_END when before < end <= after; both
 * may be set. A threshold equal to before is not crossed, including event=0.
 * Finite inputs must satisfy 0 <= before <= after, 0 <= event <= end, end > 0.
 * Returns 1 on success or 0 on invalid input, leaving events unchanged on error.
 * This does not trigger simulation events or imply a rendered pose. */
#define AM_STEP_EVENT 1
#define AM_STEP_END 2
int am_action_step_events(float before, float after, float event, float end, int *events);
/* Infer which time direction moves low feet backwards relative to a forward
 * travelling root. Samples are cyclic [height, forward] pairs, in metres.
 * Return -1 for ambiguous/invalid, 0 for forward time, 1 for reverse time.
 * Use only on a clip known to represent forward locomotion. */
int am_gait_reverse(const float *left, const float *right, int frames);
/* Profile a weak but coordinated arm swing relative to the opposite leg.
 * Input samples are forward offsets in metres. Returns a 0..1 assist gain;
 * ambiguous, uncoordinated and already-strong motion returns zero. On success
 * writes the leg mean and normalization radius. */
float am_arm_swing_profile(const float *arm, const float *leg, int n, float *centre, float *radius);
/* Profile relative local joint quaternions (xyzw, four floats per sample).
 * Returns 0..1 when motion is nearly static, zero for moving/invalid data. */
float am_rotation_stillness(const float *samples, int n);
/* Blend fraction that limits a proposed angular correction in radians. */
float am_bounded_rotation_weight(float angle, float limit, float blend);
/* Angle in radians between finite 3D directions. Returns 0 for null,
 * nonfinite or near-zero vectors, leaving out unchanged on failure. Useful
 * for bone-segment diagnostics; it does not infer anatomy or contact. */
int am_direction_angle(const float a[3], const float b[3], float *out);
/* Reflect a local xyzw rotation across the coordinate system's X plane.
 * Caller must establish that the left/right local bases actually mirror.
 * Returns 0 on invalid input, leaving out unchanged; in-place is supported. */
int am_mirror_rotation_x(const float input[4], float out[4]);
/* Compose a local axis-angle offset after an xyzw rotation. Normalizes both
 * inputs, rejects degenerate/nonfinite values, allows in-place output. The
 * caller owns anatomical axes, limits and collision checks. */
int am_rotation_compose_local(const float rotation[4], const float axis[3], float radians, float out[4]);
/* Shortest angular separation (radians) of two xyzw rotations. Normalizes
 * inputs; quaternion signs are equivalent. Returns 0 on invalid input. */
int am_rotation_distance(const float a[4], const float b[4], float *out);
/* Rebase a model/world-space child rigid pose from an old parent pose to a
 * new parent pose, preserving relative position and rotation. xyzw rotations
 * are normalized; no scale, collision or anatomical constraints are applied.
 * Failure leaves outputs untouched; inputs may alias their matching outputs. */
int am_rebase_rigid_pose(const float old_pos[3], const float old_rot[4],
                         const float new_pos[3], const float new_rot[4],
                         const float child_pos[3], const float child_rot[4],
                         float out_pos[3], float out_rot[4]);
/* Accumulate horizontal world-space drift while the caller's contact proxy is
 * true in consecutive samples. One independent instance per foot and stream.
 * Distance / seconds is mean path speed, not a sole-contact detector. Invalid
 * samples break continuity. Initialize/reset with am_contact_drift_reset. */
typedef struct {
    double distance, seconds;
    float previous_x, previous_z;
    unsigned long intervals;
    int previous_contact;
} AMContactDrift;
void am_contact_drift_reset(AMContactDrift *drift);
void am_contact_drift_sample(AMContactDrift *drift, float x, float z, float dt, int contact);

/* #692 event-synced release: authored window for a clip (all times clip-local
 * seconds, rate is authored playback speed at 1×). Used to test whether a row's
 * entry can reach its contact at the caller's deadline within allowed rate. */
typedef struct {
    float start_s;
    float contact_s;
    float end_s;
    float authored_rate;
} AMAuthoredWindow;

/* Returns 1 and writes playback rate if row_time's wind-up can meet remaining
 * time at 0.5–1.8× authored_rate (15 ms minimum wind-up, no fabricated speed).
 * Returns 0 for invalid/nonfinite inputs or outside rate window without writes.
 * Pure math — no game types, no allocation. */
int am_viable_playback_rate(const AMAuthoredWindow *win, float row_time, float remaining_s, float *out_rate);

/* Hard-reset to zero while forbidden, otherwise linearly reintroduce a
 * presentation weight over attack_seconds. Invalid inputs fail closed.
 * The caller supplies guards and must update even while the effect is blocked. */
float am_guarded_fade(float current, int permitted, float dt, float attack_seconds);
/* Advance a looping animation clock in seconds. Invalid inputs leave it unchanged. */
float am_loop_advance(float time, float dt, float rate, float length);
/* Clamped cubic easing for smoothly introducing a bounded correction. */
float am_smoothstep(float x);
/* Frame-rate-independent exponential approach. dt and response are seconds;
 * invalid inputs, negative dt or nonpositive response leave current unchanged. */
float am_smooth(float current, float target, float dt, float response);
/* Smooth, bounded axial counter-rotation in radians from forward leg lead
 * (e.g. left thigh minus right thigh forward offset). Returns 0 on invalid input. */
float am_gait_counter_twist(float leg_lead_m, float leg_span_m, float max_radians);
/* #692 polish: weight-transfer and look-at helpers (pure math, no game types).
 * weight_transfer returns lateral hip shift in metres for ball-carry side bias;
 * look_at_weight returns 0..1 blend for head turn toward target direction.
 * Both return 0 on invalid input and are safe to call per frame. */
float am_polish_weight_transfer(float ball_hand_bias, float max_shift_m);
float am_polish_look_at_weight(const float viewer_fwd[3], const float to_target[3], float limit_rad, float blend);

/* #297: Versioned database diagnostics (row count, finalized flag, scale bounds, bytes). */
typedef struct {
    unsigned int api_version;
    unsigned int schema_version;
    int count;
    int ready;
    float min_scale;
    float max_scale;
    unsigned long memory_bytes;
} AMDatabaseStats;
/* Copy diagnostic fields to caller storage. Returns 0 for NULL pointers, an
 * invalid count, or a nonfinite scale in a ready database. On a late failure
 * (invalid scale), out has already been partially written. An unready or empty
 * database reports zero scale bounds. memory_bytes is sizeof(AMDatabase). */
int am_database_stats(const AMDatabase *db, AMDatabaseStats *out);

/* #300: Critically-damped spring inertialisation. State and outputs are
 * caller-owned, mutable, and require external synchronization. Callers must
 * bound magnitudes and validate state; finite inputs can still overflow. */
typedef struct {
    float offset;
    float velocity;
    int active;
} AMInertialState;

typedef struct {
    float axis[3];
    float angle;
    float angular_velocity;
    int active;
} AMInertialQuat;

/* Set offset=src_val-dst_val and velocity=src_vel-dst_vel, mark active.
 * Returns 0 for NULL state or nonfinite inputs without writing the state.
 * Finite subtraction can overflow; success does not guarantee finite state. */
int am_inertial_start(AMInertialState *state, float src_val, float src_vel,
                      float dst_val, float dst_vel);
/* Advance against dst_val; dt >= 0 and half_life_s > 1e-5 are required.
 * Inactive or nonfinite offset/velocity reset state and return dst_val.
 * Invalid arguments return 0 without writes. In the positive-dt path, a
 * nonfinite output returns 0 after state/output writes; dt=0 returns 1 after
 * adding offset even if that sum overflows. Check output for finiteness. */
int am_inertial_advance(AMInertialState *state, float dst_val, float dt,
                        float half_life_s, float *out_val);
/* Normalize xyzw input rotations and initialize angular error. ang_vel is an
 * optional 3-vector (NULL means zero); if it contains nonfinite values the
 * function returns 0 after writing axis/angle. A failure does not guarantee
 * state is unchanged. Do not reuse failed state without reinitializing it. */
int am_inertial_quat_start(AMInertialQuat *state, const float src_rot[4],
                           const float dst_rot[4], const float ang_vel[3]);
/* Advance angular error and output an xyzw quaternion. dt >= 0 and
 * half_life_s > 1e-5; destination must be finite and nondegenerate. An
 * inactive state, or nonfinite angle/velocity, resets to the destination.
 * State can be changed before failure; callers must keep the axis valid and
 * check output finiteness. This function does not validate every state field. */
int am_inertial_quat_advance(AMInertialQuat *state, const float dst_rot[4],
                             float dt, float half_life_s, float out_rot[4]);

/* #301: Analytic two-bone limb IK with reach clamp and pole-vector plane.
 * Coordinates are in a consistent meter space. Returns 0 on invalid/degenerate inputs. */
int am_solve_two_bone_ik(const float root[3], const float target[3],
                         const float pole[3], float upper_len, float lower_len,
                         float max_reach_ratio, float out_mid[3], float out_end[3]);

/* #302: Paired interaction shared-anchor timing & relative-space pose transform. */
typedef struct {
    int active;
    int partner_ready;
    float anchor[3];
    float anchor_yaw_rad;
    float start_s;
    float contact_s;
    float duration_s;
} AMPairedContact;

/* Evaluate normalized phase and contact flag. NULL required pointers return 0
 * without writes. Otherwise invalid/inactive timing clears both outputs and
 * returns 0; valid input returns 1. The caller owns synchronization and event
 * dispatch; this helper does not modify the paired-contact structure. */
int am_paired_sync_eval(const AMPairedContact *pair, float elapsed_s,
                        float *out_phase, int *out_in_contact);
/* Transform a local offset/yaw into the shared anchor space. Returns 0 for
 * NULL pointers, inactive/unready pair or nonfinite inputs without writes.
 * Returns 1 after writing outputs; callers must bound magnitudes and verify
 * output finiteness because finite inputs can overflow. */
int am_paired_participant_pose(const AMPairedContact *pair,
                               const float local_offset[3], float local_yaw_rad,
                               float out_pos[3], float *out_yaw_rad);

/* #303: Animation LOD & culling re-entry contract with hysteresis. */
typedef enum {
    AM_LOD_FULL = 0,
    AM_LOD_REDUCED = 1,
    AM_LOD_CULLED = 2
} AMLodTier;

typedef struct {
    float full_enter_m;
    float full_exit_m;
    float reduced_enter_m;
    float reduced_exit_m;
    int max_full_rigs;
} AMLodConfig;

/* Fill caller-owned thresholds (22/26 m full, 68/74 m reduced, 14 full rigs);
 * NULL is a no-op. */
void am_lod_config_default(AMLodConfig *cfg);
/* Invisible, negative or nonfinite distance returns CULLED. NULL cfg uses
 * defaults; nonpositive max_full_rigs means no capacity limit. The previous
 * tier controls entry/exit thresholds. Custom cfg values are not validated. */
AMLodTier am_lod_select(const AMLodConfig *cfg, AMLodTier prev,
                        float dist_m, int visible, int full_used);
/* Returns 1 only when transitioning from CULLED to a non-CULLED tier. */
int am_lod_needs_reentry_blend(AMLodTier prev, AMLodTier next);

/* #645: Production root-trajectory extraction in facing_root_xz basis.
 * Given per-frame root (pos_x, pos_z, yaw_rad) samples, classifies the clip
 * as authored_planar (>= 0.05 m total excursion/displacement) or in_place
 * (< 0.05 m; never fabricated). Populates out_traj[15] matching dims 8..22:
 *   [0..2]  local root velocity (vx, vz, yaw_rate)
 *   [3..8]  facing-root (dx, dz) at t = +0.2s, +0.4s, +0.6s
 *   [9..14] unit facing (sin(dyaw), cos(dyaw)) at t = +0.2s, +0.4s, +0.6s
 * Returns 0 without mutating outputs on invalid/non-finite inputs or when
 * finite inputs yield an unrepresentable sampling position or result. */
int am_extract_root_trajectory(float out_traj[15],
                               const float *pos_x, const float *pos_z,
                               const float *yaw_rad, int frame_count,
                               int frame_idx, float fps, int loop,
                               int *out_is_authored_planar);
int am_build_clip_features(float out[AM_DIMENSIONS], const float foot[8],
                           const float *pos_x, const float *pos_z,
                           const float *yaw_rad, int frame_count,
                           int frame_idx, float fps, int loop,
                           float time_to_contact, int *out_is_authored_planar);
/* ---- Rig helpers (#830) -----------------------------------------------------
 * Clips drive a small set of main bones. A detailed player mesh also needs collarbones, twist bones, joint-volume
 * bones, toes and fingers. These are worked out from the finished main pose every frame, after IK, so they follow any
 * clip and any runtime correction and no clip has to be authored for them. Presentation only.
 *
 * Bones are found by name, with L_ / R_ in front:
 *   clav       collarbone: follows part of the upper arm's swing
 *   elbow knee glute  sit on the joint at half its bend, so the mesh keeps its volume
 *   arm_tw     shoulder cap: about two thirds of the arm's swing and twist, so the shoulder does not balloon
 *   fore_tw    spreads the wrist's twist along the forearm
 *   toe        stays flat while the heel lifts
 *   f0_0..f4_2 fingers (0 = thumb), three joints each; bind-pose local X is the curl axis
 * Poses are model-space arrays: `stride` floats per bone, translation at 0..2 and quaternion xyzw at 3..6
 * (raylib's Transform is stride 10). */
#define AM_RIG_MAX_BONES 64
typedef struct { int bone, parent, source, kind, side, digit, segment; float amount; } AMRigHelper;
typedef struct {
    AMRigHelper helper[AM_RIG_MAX_BONES];
    int count, bones;
    float bind[AM_RIG_MAX_BONES][7];
} AMRig;
typedef struct {
    float curl[2][5];      /* left/right, thumb..little: 0 open, 1 closed round a stick */
    float ground_y;        /* model-space height of the turf */
} AMRigDrive;
typedef const char *(*AMBoneName)(const void *context, int bone);
/* Returns the number of helper bones found (0 is fine: the rig has none), or -1 on bad input. */
int am_rig_init(AMRig *rig, int bones, const float *bind, int stride, AMBoneName name, const void *context);
void am_rig_drive_default(AMRigDrive *drive);
void am_rig_apply(const AMRig *rig, float *pose, int stride, const AMRigDrive *drive);

#endif
