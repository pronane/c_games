/* pad_common.h - shared gamepad processing for Gaelic Football + Hurling (#826).
 *
 * Pure C: no raylib, no platform calls, unit-testable. Each game's pad.c feeds
 * raw device state in and gets processed virtual-button state out. Everything
 * that must be shared or calibrated lives here:
 *
 *   - deadzone / outer-zone / trigger-threshold processing (raw -> processed);
 *   - the button remap table (virtual slot <- physical button, per pad GUID,
 *     conflict detection by swapping, versioned persistence);
 *   - the haptics event table (data, not code branches) with a master
 *     intensity and an off switch, dispatched through a backend callback the
 *     game registers (raylib SetGamepadVibration / XInput / no-op).
 *
 * Presentation-only: nothing here feeds sim state.
 */
#ifndef PAD_COMMON_H
#define PAD_COMMON_H

#include <stddef.h>

#define PAD_COMMON_VERSION 1
#define PAD_COMMON_BTNS 18        /* virtual slots = raylib GamepadButton 0..17 */

/* Physical binding sources: the 18 buttons plus the two trigger axes used as
 * buttons (an axis source "presses" past the trigger threshold). Sticks stay
 * movement / camera; see README for the accepted limitation. */
#define PAD_SRC_LT_AXIS 18
#define PAD_SRC_RT_AXIS 19
#define PAD_SRC_COUNT 20

/* ---- calibration + remap configuration ---------------------------------- */

typedef struct PadStickCal {
    float deadzone;    /* inner radial deadzone (0..0.9), today's default 0.22 */
    float outer;       /* outer radius for full deflection (0.5..1.5), 1.0 = stock */
} PadStickCal;

typedef struct PadConfig {
    int version;
    char guid[40];                 /* profile identity; "" = default profile */
    PadStickCal left, right;
    float trigger_threshold;       /* 0..1; today's default 0.5 */
    float rumble_intensity;        /* 0..1 master */
    int rumble_enabled;
    unsigned char bind[PAD_COMMON_BTNS]; /* virtual slot v <- source bind[v] */
} PadConfig;

void pad_config_default(PadConfig *c);   /* today's behaviour exactly */

/* Rebind one virtual slot. Conflict detection: if another slot already owns
 * the source the two swap, so no source is ever lost. Returns the other slot
 * index that swapped, or -1 when no swap happened, or -2 on invalid args. */
int pad_config_rebind(PadConfig *c, int virtual_btn, int source);
int pad_config_conflicts(const PadConfig *c);   /* duplicate sources, 0 when clean */

/* Versioned key=value text form (per-GUID blocks). Loading starts from
 * defaults and overlays recognized keys, so older or partial blobs migrate. */
int pad_config_save_text(const PadConfig *c, char *buf, size_t cap);
int pad_config_load_text(PadConfig *c, const char *text);

/* ---- raw -> processed processing ---------------------------------------- */

typedef struct PadRawState {
    int present;                     /* a device is connected */
    int mapped;                      /* device has an SDL/GLFW mapping */
    char name[96], guid[40];
    int n_axes;  float axes[16];     /* [0..5] = LX LY RX RY LT RT (triggers -1..1 raw) */
    int n_btns;  unsigned char btns[32];  /* physical, raylib enum order when mapped */
    /* D-pad hat for fallback layouts: bit0 up, bit1 right, bit2 down, bit3 left */
    int n_hats;  unsigned char hats[4];
} PadRawState;

typedef struct PadProcessed {
    int present, mapped;
    float axis[6];                   /* LX LY RX RY LT RT, processed */
    unsigned char btn[PAD_COMMON_BTNS];  /* virtual slots after remap */
    /* raw passthrough for the debug screens */
    int n_raw_axes; float raw_axes[16];
    int n_raw_btns; unsigned char raw_btns[32];
    int n_raw_hats; unsigned char raw_hats[4];
} PadProcessed;

/* Fallback device layout (EasySMX D-mode / generic DirectInput): maps raw
 * button indices and hats into the physical raylib-enum array. Exposed for
 * tests and for pad.c backends that read unmapped joysticks. */
void pad_fallback_layout(const unsigned char *raw_btns, int n_raw_btns,
                         const unsigned char *raw_hats, int n_raw_hats,
                         unsigned char out_btn[PAD_COMMON_BTNS]);

/* Process one frame: fallback layout (if the device is unmapped), remap
 * translation, stick calibration and trigger thresholds. */
void pad_process(const PadRawState *raw, const PadConfig *cfg, PadProcessed *out);

/* Stick axis processing shared by the live test screen and pad_process:
 * radial deadzone + outer zone, in place. */
void pad_apply_stick(float *x, float *y, const PadStickCal *cal);

/* ---- haptics ------------------------------------------------------------ */

typedef enum PadHapticEvent {
    PAD_HAPTIC_KICK_STRIKE = 0,   /* scaled by kick power */
    PAD_HAPTIC_MISTIMED_JUMP,
    PAD_HAPTIC_SPILLED_CATCH,
    PAD_HAPTIC_SHOULDER,
    PAD_HAPTIC_TACKLE,
    PAD_HAPTIC_TACKLED,
    PAD_HAPTIC_GOAL,
    PAD_HAPTIC_POINT,
    PAD_HAPTIC_WHISTLE,
    PAD_HAPTIC_LOW_STAMINA,
    PAD_HAPTIC_EVENT_COUNT
} PadHapticEvent;

typedef struct PadHapticSpec {
    float strong;      /* left motor 0..1 */
    float weak;        /* right motor 0..1 */
    float duration;    /* seconds */
} PadHapticSpec;

const char *pad_haptic_event_name(PadHapticEvent e);
const PadHapticSpec *pad_haptic_spec(PadHapticEvent e);

typedef void (*PadHapticBackend)(void *ctx, int slot, float strong, float weak, float duration);
void pad_haptic_set_backend(PadHapticBackend fn, void *ctx);

/* Play one event on one pad slot. scale 0..1 (kick power, stamina left...).
 * Applies the master intensity and the off switch; with no backend registered
 * this degrades to a silent no-op. */
void pad_haptic_play(const PadConfig *cfg, int slot, PadHapticEvent event, float scale);

/* ---- per-GUID profile store -------------------------------------------- */

#define PAD_MAX_PROFILES 8

typedef struct PadProfileStore {
    int count;
    PadConfig profile[PAD_MAX_PROFILES];
} PadProfileStore;

void pad_profiles_init(PadProfileStore *s);
/* Versioned text form: "pad_cfg_v1=1" then one "profile=GUID" block each. */
int pad_profiles_save_text(const PadProfileStore *s, char *buf, size_t cap);
int pad_profiles_load_text(PadProfileStore *s, const char *text);
/* Returns the profile for guid, or NULL (caller uses defaults). */
const PadConfig *pad_profiles_get(const PadProfileStore *s, const char *guid);
/* Insert or replace by guid; returns the slot index or -1 when full. */
int pad_profiles_put(PadProfileStore *s, const PadConfig *cfg);

#endif /* PAD_COMMON_H */
