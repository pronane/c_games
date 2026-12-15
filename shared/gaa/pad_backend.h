/* pad_backend.h - gamepad backend, #included from each game's pad.c (#826).
 *
 * Single source for both games: raw device polling through raylib/GLFW and
 * the SDL gamecontrollerdb, then all processing (fallback layout, deadzone /
 * outer zone, trigger threshold, remap translation) delegated to pad_common.
 * Presentation-only: nothing here feeds sim state.
 *
 * Works with XInput pads (EasySMX in X-mode, Xbox, etc.) and with DirectInput
 * pads (EasySMX in D-mode/PC mode, generic USB pads) through the bundled SDL
 * assets/input/gamecontrollerdb.txt, loaded with SetGamepadMappings() at start.
 * A joystick that is present but still has no mapping is read raw with the
 * common DirectInput layout (the EasySMX D-mode one) so it still plays.
 * All four slots are scanned every frame; slots 0 and 1 are tracked for 1P/2P.
 * The keyboard keeps working; the two are merged every frame.
 *
 * Calibration and remaps live in pad_common and persist per pad GUID in
 * pad_settings.txt (pad_profiles_v1 blocks). Rumble goes through
 * pad_haptic_play() -> SetGamepadVibration, silent when unsupported.
 */
#include "pad_common.h"

#define PAD_BTNS PAD_COMMON_BTNS   /* raylib GamepadButton enum 0..17 */

int glfwJoystickPresent(int jid);
int glfwJoystickIsGamepad(int jid);
const char *glfwGetJoystickName(int jid);
const char *glfwGetJoystickGUID(int jid);
const float *glfwGetJoystickAxes(int jid, int *count);
const unsigned char *glfwGetJoystickButtons(int jid, int *count);
const unsigned char *glfwGetJoystickHats(int jid, int *count);

typedef struct {
    int id;                          /* slot 0-3, -1 = none */
    int mapped;                      /* 1 = SDL/GLFW mapping, 0 = raw fallback layout */
    int simulated;                   /* scripted input for screenshots/tests */
    char name[96], guid[40];
    PadConfig cfg;                   /* #826: this pad's calibration + remap profile */
    float axis[6];                   /* LX LY RX RY LT RT (processed) */
    int axisLive[4];                 /* v3.2: a stick axis counts once it has been seen centred */
    unsigned char btn[PAD_BTNS], prev[PAD_BTNS];
    int nRawAxes, nRawBtns, nRawHats;
    float rawAxes[16];
    unsigned char rawBtns[32], rawHats[4];
} PadState;

static PadState pad = { .id = -1 };
static PadState pads[2] = { { .id = -1 }, { .id = -1 } };
static int padId = -1;               /* mirror of pad.id for older code */
static float camOrbit = 0.0f, camZoom = 1.0f;
static int padMappingsLoaded = 0;

static PadProfileStore padProfiles;
#define PAD_SETTINGS_FILE "pad_settings.txt"
/* main.c draws the live deadzone circle from the active profile */
#define PAD_DEADZONE (pad.cfg.left.deadzone)

static void padSaveProfile(PadState *p)
{
    char buf[4096];
    if (!p || p->id < 0) return;
    snprintf(p->cfg.guid, sizeof p->cfg.guid, "%s", p->guid);
    pad_profiles_put(&padProfiles, &p->cfg);
    if (pad_profiles_save_text(&padProfiles, buf, sizeof buf) > 0)
        SaveFileText(PAD_SETTINGS_FILE, buf);
}

static void padLoadProfileFor(PadState *p, const char *guid)
{
    const PadConfig *c = guid && guid[0] ? pad_profiles_get(&padProfiles, guid) : NULL;
    if (c) p->cfg = *c;
    else pad_config_default(&p->cfg);
}

/* Haptics backend: raylib 5.5+ exposes SetGamepadVibration; unsupported
 * platform/driver combinations simply do nothing (degrade silently). */
static void padHapticBackend(void *ctx, int slot, float strong, float weak, float duration)
{
    const PadState *p = (slot == 1) ? &pads[1] : &pad;
    (void)ctx;
    if (p->id < 0 || p->simulated) return;
    SetGamepadVibration(p->id, strong, weak, duration);
}

static void padHaptic(PadHapticEvent event, float scale)
{
    pad_haptic_play(&pad.cfg, 0, event, scale);
}
static void padHapticSlot(int slot, PadHapticEvent event, float scale)
{
    pad_haptic_play(slot == 1 ? &pads[1].cfg : &pad.cfg, slot, event, scale);
}

static void padLoadMappings(void)
{
    const char *paths[] = { "assets/input/gamecontrollerdb.txt", "gamecontrollerdb.txt" };
    char *st;
    pad_config_default(&pad.cfg);
    pad_config_default(&pads[0].cfg);
    pad_config_default(&pads[1].cfg);
    pad_profiles_init(&padProfiles);
    pad_haptic_set_backend(padHapticBackend, NULL);
    st = FileExists(PAD_SETTINGS_FILE) ? LoadFileText(PAD_SETTINGS_FILE) : NULL;
    if (st) { pad_profiles_load_text(&padProfiles, st); UnloadFileText(st); }
    for (int i = 0; i < 2; i++) {
        if (!FileExists(paths[i])) continue;
        char *db = LoadFileText(paths[i]);
        if (!db) continue;
        int r = SetGamepadMappings(db);
        UnloadFileText(db);
        padMappingsLoaded = r > 0 ? 1 : -1;
        TraceLog(LOG_INFO, "GAME: gamepad mappings %s (%s)", r > 0 ? "loaded" : "FAILED", paths[i]);
        return;
    }
    TraceLog(LOG_WARNING, "GAME: gamecontrollerdb.txt not found");
}

static void padPollSlot(PadState *p, int excludeId)
{
    memcpy(p->prev, p->btn, sizeof p->btn);
    if (p->simulated) return;
    int id = -1;
    if (p->id >= 0 && p->id != excludeId && glfwJoystickPresent(p->id)) id = p->id;
    for (int i = 0; i < 4 && id < 0; i++) if (i != excludeId && glfwJoystickPresent(i)) id = i;
    if (id != p->id) {
        p->id = id;
        memset(p->prev, 0, sizeof p->prev);
        memset(p->axisLive, 0, sizeof p->axisLive);
        if (id >= 0) {
            const char *n = glfwGetJoystickName(id), *g = glfwGetJoystickGUID(id);
            snprintf(p->name, sizeof p->name, "%s", n ? n : "Gamepad");
            snprintf(p->guid, sizeof p->guid, "%s", g ? g : "?");
            padLoadProfileFor(p, p->guid);              /* #826: per-GUID profile */
            TraceLog(LOG_INFO, "GAME: gamepad slot %d: %s [%s] %s", id, p->name, p->guid,
                     glfwJoystickIsGamepad(id) ? "mapped" : "NO MAPPING - using generic DirectInput layout");
        }
    }
    memset(p->btn, 0, sizeof p->btn);
    memset(p->axis, 0, sizeof p->axis);
    p->axis[4] = p->axis[5] = -1.0f;
    p->nRawAxes = p->nRawBtns = p->nRawHats = 0;
    if (id < 0) return;

    PadRawState raw;
    memset(&raw, 0, sizeof raw);
    raw.present = 1;
    raw.mapped = glfwJoystickIsGamepad(id);

    const float *ra = glfwGetJoystickAxes(id, &p->nRawAxes);
    const unsigned char *rb = glfwGetJoystickButtons(id, &p->nRawBtns);
    const unsigned char *rh = glfwGetJoystickHats(id, &p->nRawHats);
    if (p->nRawAxes > 16) p->nRawAxes = 16;
    if (p->nRawBtns > 32) p->nRawBtns = 32;
    if (p->nRawHats > 4) p->nRawHats = 4;
    if (ra) memcpy(p->rawAxes, ra, sizeof(float) * p->nRawAxes);
    if (rb) memcpy(p->rawBtns, rb, sizeof p->rawBtns);
    if (rh) memcpy(p->rawHats, rh, sizeof p->rawHats);

    if (raw.mapped) {
        /* raylib gives buttons in GamepadButton order and axes 0..5 */
        for (int b = 1; b < PAD_BTNS; b++) raw.btns[b] = IsGamepadButtonDown(id, b) ? 1 : 0;
        for (int a = 0; a < 6; a++) raw.axes[a] = GetGamepadAxisMovement(id, a);
        raw.n_btns = PAD_BTNS;
        raw.n_axes = 6;
    } else {
        /* raw DirectInput pass-through; pad_common applies the fallback layout */
        raw.n_btns = p->nRawBtns;
        for (int i = 0; i < p->nRawBtns; i++) raw.btns[i] = p->rawBtns[i];
        raw.n_hats = p->nRawHats;
        for (int i = 0; i < p->nRawHats; i++) raw.hats[i] = p->rawHats[i];
        raw.n_axes = p->nRawAxes > 4 ? 4 : p->nRawAxes;
        for (int a = 0; a < raw.n_axes; a++) raw.axes[a] = p->rawAxes[a];
        /* digital triggers arrive as raw buttons 6/7 on the D-mode layout */
        raw.axes[4] = (p->nRawBtns > 6 && p->rawBtns[6]) ? 1.0f : -1.0f;
        raw.axes[5] = (p->nRawBtns > 7 && p->rawBtns[7]) ? 1.0f : -1.0f;
        raw.n_axes = 6;
    }

    /* a stick axis must be seen centred once before it counts (v3.2) */
    for (int a = 0; a < 4; a++) {
        if (!p->axisLive[a] && fabsf(raw.axes[a]) < 0.4f) p->axisLive[a] = 1;
        if (!p->axisLive[a]) raw.axes[a] = 0.0f;
    }

    PadProcessed proc;
    pad_process(&raw, &p->cfg, &proc);
    memcpy(p->btn, proc.btn, sizeof p->btn);
    for (int a = 0; a < 6; a++) p->axis[a] = proc.axis[a];
    p->mapped = proc.mapped;
}

/* Fill pad.btn/axis for this frame (plus optional second pad in pads[1]). Call once per frame. */
static void padUpdate(void)
{
    if (pad.simulated) {
        memcpy(pad.prev, pad.btn, sizeof pad.btn);
        pads[0] = pad;
        padId = pad.id;
        return;
    }
    padPollSlot(&pads[0], -1);
    padPollSlot(&pads[1], pads[0].id);
    pad = pads[0];
    padId = pad.id;
}

static float padSlotAxis(int slot, int axis)
{
    const PadState *p = (slot == 1) ? &pads[1] : &pad;
    if (p->id < 0) return 0.0f;
    return p->axis[axis];      /* processing (deadzone/outer) already applied */
}
static int padSlotDown(int slot, int b) { const PadState *p = (slot == 1) ? &pads[1] : &pad; return p->id >= 0 && p->btn[b]; }
static int padSlotPressed(int slot, int b) { const PadState *p = (slot == 1) ? &pads[1] : &pad; return p->id >= 0 && p->btn[b] && !p->prev[b]; }
static int padSlotReleased(int slot, int b) { const PadState *p = (slot == 1) ? &pads[1] : &pad; return p->id >= 0 && !p->btn[b] && p->prev[b]; }

static float padAxis(int axis) { return padSlotAxis(0, axis); }
static int padDown(int b) { return padSlotDown(0, b); }
static int padPressed(int b) { return padSlotPressed(0, b); }
static int padReleased(int b) { return padSlotReleased(0, b); }

static int padAnyConfirm(void)
{
    return padPressed(GAMEPAD_BUTTON_MIDDLE_RIGHT) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
}

static const char *padStatusText(void)
{
    static char buf[256];
    if (padId < 0) return "No controller detected - plug in a pad (XInput or DirectInput)";
    if (pads[1].id >= 0) {
        snprintf(buf, sizeof buf, "2 Pads ready: P1 %.80s | P2 %.80s", pad.name, pads[1].name);
        return buf;
    }
    snprintf(buf, sizeof buf, "Controller: %.96s%s", pad.name, pad.simulated ? " (simulated)" : pad.mapped ? "" : "  [no mapping - generic layout]");
    return buf;
}

/* ==========================================================================
 * #826 settings pages (shared by both games; opened from each game's MATCH
 * SETTINGS screen): calibration (live raw->processed test) + button remap.
 * Haptics rows (on/off, master intensity, test) live in the game's screen and
 * drive pad.cfg.rumble_* + padHapticSlot directly.
 * ========================================================================== */

static const char *padVirtualName(int v)
{
    static const char *n[18] = {
        "?", "A (Cross)", "X (Square)", "B (Circle)", "Y (Triangle)",
        "D-pad Up", "D-pad Down", "D-pad Left", "D-pad Right",
        "L2", "R2", "Back / Select", "Start", "L3", "R3",
        "Pad 16", "Pad 17", "Pad 18"
    };
    return (v >= 0 && v < 18) ? n[v] : "?";
}

static const char *padSourceName(int s)
{
    /* Source numbering = raylib GamepadButton 0..17 (identity with the
     * virtual slots by default) plus the two trigger axes. */
    static const char *n[20] = {
        "?", "Btn: Cross/A", "Btn: Square/X", "Btn: Circle/B", "Btn: Triangle/Y",
        "Btn: D-pad Up", "Btn: D-pad Down", "Btn: D-pad Left", "Btn: D-pad Right",
        "Btn: L2", "Btn: R2", "Btn: Back/Select", "Btn: Start", "Btn: L3", "Btn: R3",
        "Btn: 15", "Btn: 16", "Btn: 17",
        "Trigger L axis", "Trigger R axis"
    };
    return (s >= 0 && s < 20) ? n[s] : "?";
}

/* ---- calibration sub-page: live raw + processed test ------------------- */
static int padCalSel = 0;
#define PAD_CAL_N 6

static void padDrawCalibrationPage(int sw, int sh)
{
    PadConfig *c = &pads[0].cfg;
    float rlx = padAxis(GAMEPAD_AXIS_LEFT_X), rly = padAxis(GAMEPAD_AXIS_LEFT_Y);
    float rrx = padAxis(GAMEPAD_AXIS_RIGHT_X), rry = padAxis(GAMEPAD_AXIS_RIGHT_Y);
    float rlt = (GetGamepadAxisMovement(padId, GAMEPAD_AXIS_LEFT_TRIGGER) + 1.0f) * 0.5f;
    float rrt = (GetGamepadAxisMovement(padId, GAMEPAD_AXIS_RIGHT_TRIGGER) + 1.0f) * 0.5f;
    float lx = rlx, ly = rly, rx = rrx, ry = rry;
    pad_apply_stick(&lx, &ly, &c->left);
    pad_apply_stick(&rx, &ry, &c->right);
    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.45f));
    DrawText("PAD CALIBRATION", sw / 2 - MeasureText("PAD CALIBRATION", 44) / 2, 40, 44, GOLD);
    char line[192];
    snprintf(line, sizeof line, "LEFT  raw %+.3f %+.3f  ->  processed %+.3f %+.3f   (mag %.2f -> %.2f)",
             rlx, rly, lx, ly, sqrtf(rlx * rlx + rly * rly), sqrtf(lx * lx + ly * ly));
    DrawText(line, sw / 2 - 470, 120, 20, SKYBLUE);
    snprintf(line, sizeof line, "RIGHT raw %+.3f %+.3f  ->  processed %+.3f %+.3f   (mag %.2f -> %.2f)",
             rrx, rry, rx, ry, sqrtf(rrx * rrx + rry * rry), sqrtf(rx * rx + ry * ry));
    DrawText(line, sw / 2 - 470, 148, 20, SKYBLUE);
    snprintf(line, sizeof line, "TRIGGERS raw L %.2f R %.2f  ->  L2 %s  R2 %s   (threshold %.2f)",
             rlt, rrt, rlt >= c->trigger_threshold ? "HELD" : "off",
             rrt >= c->trigger_threshold ? "HELD" : "off", c->trigger_threshold);
    DrawText(line, sw / 2 - 470, 176, 20, SKYBLUE);
    DrawText("raw = device axes after platform mapping; processed = after your calibration. "
             "Move sticks and triggers to test them live.", sw / 2 - 470, 206, 17, GRAY);
    const char *rowName[PAD_CAL_N] = { "LEFT DEADZONE", "LEFT OUTER", "RIGHT DEADZONE", "RIGHT OUTER",
                                       "TRIGGER THRESHOLD", "RESET TO DEFAULTS" };
    float rowVal[PAD_CAL_N] = { c->left.deadzone, c->left.outer, c->right.deadzone, c->right.outer,
                                c->trigger_threshold, 0.0f };
    for (int i = 0; i < PAD_CAL_N; i++) {
        int y = 280 + i * 52;
        if (i == padCalSel) DrawRectangle(sw / 2 - 320, y - 8, 640, 42, Fade((Color){ 30, 66, 150, 255 }, 0.9f));
        DrawText(rowName[i], sw / 2 - 292, y, 24, i == padCalSel ? GOLD : RAYWHITE);
        if (i < PAD_CAL_N - 1) {
            snprintf(line, sizeof line, "%.2f", rowVal[i]);
            DrawText(line, sw / 2 + 200, y, 24, i == padCalSel ? GOLD : LIGHTGRAY);
        } else {
            DrawText("press A", sw / 2 + 200, y, 24, i == padCalSel ? GOLD : LIGHTGRAY);
        }
    }
    const char *hint = "D-pad Up/Down rows, Left/Right adjust (sticks work too).  B / Esc back (saves per-pad)";
    DrawText(hint, sw / 2 - MeasureText(hint, 17) / 2, 626, 17, GRAY);
}

/* ---- remap sub-page: any action to any button, swap on conflict --------- */
static int padRemapSel = 0;
static int padRemapCapture = 0;
static int padRemapMsgT = 0;
static char padRemapMsg[64];
#define PAD_REMAP_N (PAD_COMMON_BTNS - 1)   /* slots 1..17 (0 = unknown) */

static void padDrawRemapPage(int sw, int sh)
{
    PadConfig *c = &pads[0].cfg;
    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.45f));
    DrawText("BUTTON REMAP", sw / 2 - MeasureText("BUTTON REMAP", 44) / 2, 40, 44, GOLD);
    DrawText("ACTION", sw / 2 - 312, 92, 18, GRAY);
    DrawText("INPUT", sw / 2 + 120, 92, 18, GRAY);
    int shown = PAD_REMAP_N < 13 ? PAD_REMAP_N : 13;   /* 13 rows fit the screen */
    int first = padRemapSel < 13 ? 0 : padRemapSel - 12;
    for (int r = 0; r < shown; r++) {
        int i = first + r;
        if (i > PAD_REMAP_N) break;
        int y = 116 + r * 36;
        if (i == padRemapSel) DrawRectangle(sw / 2 - 340, y - 5, 680, 32, Fade((Color){ 30, 66, 150, 255 }, 0.9f));
        if (i == PAD_REMAP_N) {
            DrawText("RESET TO DEFAULTS", sw / 2 - 312, y, 21, i == padRemapSel ? GOLD : RAYWHITE);
        } else {
            DrawText(padVirtualName(i), sw / 2 - 312, y, 21, i == padRemapSel ? GOLD : RAYWHITE);
            DrawText(padSourceName(c->bind[i]), sw / 2 + 120, y, 21, i == padRemapSel ? GOLD : LIGHTGRAY);
        }
    }
    if (padRemapCapture) {
        const char *cap = "Press the new button...   (Esc / B cancels)";
        DrawText(cap, sw / 2 - MeasureText(cap, 24) / 2, 560, 24, GOLD);
    } else if (padRemapMsgT > 0) {
        DrawText(padRemapMsg, sw / 2 - MeasureText(padRemapMsg, 22) / 2, 560, 22, SKYBLUE);
    }
    const char *hint = "D-pad Up/Down rows, A captures a new button (swaps so nothing conflicts).  B / Esc back";
    DrawText(hint, sw / 2 - MeasureText(hint, 17) / 2, 626, 17, GRAY);
}

/* ---- shared sub-page input. Returns 1 when the user wants to go back. --- */
static int padSettingsSubInput(int sub, float dt)
{
    static float stickHeld = 0;
    float sy = padAxis(GAMEPAD_AXIS_LEFT_Y), sx = padAxis(GAMEPAD_AXIS_LEFT_X);
    int stickUp = 0, stickDown = 0, stickL = 0, stickR = 0;
    if (fabsf(sy) > 0.6f || fabsf(sx) > 0.6f) {
        if (stickHeld <= 0) { stickUp = sy < -0.6f; stickDown = sy > 0.6f; stickL = sx < -0.6f; stickR = sx > 0.6f; stickHeld = 0.28f; }
        else stickHeld -= dt;
    } else stickHeld = 0;
    int upP = IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_UP) || stickUp;
    int downP = IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_DOWN) || stickDown;
    int leftP = IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_LEFT) || stickL;
    int rightP = IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || stickR;
    int confirmP = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
    int backP = IsKeyPressed(KEY_ESCAPE) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
    if (padRemapMsgT > 0) padRemapMsgT--;
    if (sub == 1) { /* calibration */
        if (backP) { padSaveProfile(&pad); return 1; }
        if (upP) padCalSel = (padCalSel + PAD_CAL_N - 1) % PAD_CAL_N;
        if (downP) padCalSel = (padCalSel + 1) % PAD_CAL_N;
        if (leftP || rightP || confirmP) {
            float d = rightP ? 1.0f : -1.0f;
            PadConfig *c = &pads[0].cfg;
            switch (padCalSel) {
            case 0: c->left.deadzone = Clamp(c->left.deadzone + d * 0.02f, 0.0f, 0.9f); break;
            case 1: c->left.outer = Clamp(c->left.outer + d * 0.02f, 0.5f, 1.5f); break;
            case 2: c->right.deadzone = Clamp(c->right.deadzone + d * 0.02f, 0.0f, 0.9f); break;
            case 3: c->right.outer = Clamp(c->right.outer + d * 0.02f, 0.5f, 1.5f); break;
            case 4: c->trigger_threshold = Clamp(c->trigger_threshold + d * 0.05f, 0.1f, 0.9f); break;
            case 5: pad_config_default(c); break;
            default: break;
            }
            pad.cfg = pads[0].cfg;
            padSaveProfile(&pad);
        }
        return 0;
    }
    /* remap */
    if (padRemapCapture) {
        int b = GetGamepadButtonPressed();
        if (backP) {
            padRemapCapture = 0;
        } else if (padId >= 0 && b >= 1 && b < PAD_COMMON_BTNS) {
            int q = pad_config_rebind(&pads[0].cfg, padRemapSel, (int)b);
            padRemapCapture = 0;
            if (q > 0) snprintf(padRemapMsg, sizeof padRemapMsg, "Swapped with %s", padVirtualName(q));
            else if (q == -2) snprintf(padRemapMsg, sizeof padRemapMsg, "Cannot bind that input");
            else snprintf(padRemapMsg, sizeof padRemapMsg, "Bound to %s", padSourceName(b));
            padRemapMsgT = 180;
            pad.cfg = pads[0].cfg;
            padSaveProfile(&pad);
        }
        return 0;
    }
    if (backP) { padSaveProfile(&pad); return 1; }
    if (upP) padRemapSel = (padRemapSel + PAD_REMAP_N) % (PAD_REMAP_N + 1);
    if (downP) padRemapSel = (padRemapSel + 1) % (PAD_REMAP_N + 1);
    if (confirmP && padRemapSel < PAD_REMAP_N) padRemapCapture = 1;
    if (confirmP && padRemapSel == PAD_REMAP_N) {
        pad_config_default(&pads[0].cfg);
        pad.cfg = pads[0].cfg;
        padSaveProfile(&pad);
        snprintf(padRemapMsg, sizeof padRemapMsg, "Defaults restored");
        padRemapMsgT = 180;
    }
    return 0;
}
