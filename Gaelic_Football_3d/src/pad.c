/*  pad.c - gamepad support. #included from main.c.
 *
 *  Works with XInput pads (EasySMX in X-mode, Xbox, etc.) and with DirectInput
 *  pads (EasySMX in D-mode/PC mode, generic USB pads) through the bundled SDL
 *  assets/input/gamecontrollerdb.txt, loaded with SetGamepadMappings() at start.
 *  A joystick that is present but still has no mapping is read raw with the
 *  common DirectInput layout (the EasySMX D-mode one) so it still plays.
 *  All four slots are scanned every frame; slots 0 and 1 are tracked for 1P/2P.
 *  The keyboard keeps working; the two are merged every frame.
 *
 *  Left stick  move              Right stick  camera orbit / zoom
 *  A           hand pass         B            solo / bounce (auto picks legal one)
 *  X (hold)    kick, hold = power   Y         shoot (auto power, low when close)
 *  R1          sprint            R2           power kick / two-point attempt
 *  L1          switch player     L2 hold      jockey (goal-side shadow)
 *                        L2 tap       tackle / shoulder. B with no ball is the tackle too
 *  L2 + Y      hook / head hit (special - a straight RED card)
 *  Without the ball: A = toe-lift pick-up, X = jump to field a high ball.
 *  Start       pause / skip intro / confirm    Back   controller test screen
 *  D-pad       menu navigation, d-pad up/down cycles cameras in play
 */
#define PAD_DEADZONE 0.22f
#define PAD_BTNS 18                 /* raylib GamepadButton enum 0..17 */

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
    float axis[6];                   /* LX LY RX RY LT RT (raw, triggers -1..1) */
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

static void padLoadMappings(void)
{
    const char *paths[] = { "assets/input/gamecontrollerdb.txt", "gamecontrollerdb.txt" };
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
            TraceLog(LOG_INFO, "GAME: gamepad slot %d: %s [%s] %s", id, p->name, p->guid,
                     glfwJoystickIsGamepad(id) ? "mapped" : "NO MAPPING - using generic DirectInput layout");
        }
    }
    memset(p->btn, 0, sizeof p->btn);
    memset(p->axis, 0, sizeof p->axis);
    p->axis[4] = p->axis[5] = -1.0f;
    p->nRawAxes = p->nRawBtns = p->nRawHats = 0;
    if (id < 0) return;

    const float *ra = glfwGetJoystickAxes(id, &p->nRawAxes);
    const unsigned char *rb = glfwGetJoystickButtons(id, &p->nRawBtns);
    const unsigned char *rh = glfwGetJoystickHats(id, &p->nRawHats);
    if (p->nRawAxes > 16) p->nRawAxes = 16;
    if (p->nRawBtns > 32) p->nRawBtns = 32;
    if (p->nRawHats > 4) p->nRawHats = 4;
    if (ra) memcpy(p->rawAxes, ra, sizeof(float) * p->nRawAxes);
    if (rb) memcpy(p->rawBtns, rb, sizeof p->rawBtns);
    if (rh) memcpy(p->rawHats, rh, sizeof p->rawHats);

    p->mapped = glfwJoystickIsGamepad(id);
    if (p->mapped) {
        for (int b = 1; b < PAD_BTNS; b++) p->btn[b] = IsGamepadButtonDown(id, b);
        for (int a = 0; a < 6; a++) p->axis[a] = GetGamepadAxisMovement(id, a);
    } else {
        static const int map[12] = { GAMEPAD_BUTTON_RIGHT_FACE_UP, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, GAMEPAD_BUTTON_RIGHT_FACE_DOWN,
            GAMEPAD_BUTTON_RIGHT_FACE_LEFT, GAMEPAD_BUTTON_LEFT_TRIGGER_1, GAMEPAD_BUTTON_RIGHT_TRIGGER_1, GAMEPAD_BUTTON_LEFT_TRIGGER_2,
            GAMEPAD_BUTTON_RIGHT_TRIGGER_2, GAMEPAD_BUTTON_MIDDLE_LEFT, GAMEPAD_BUTTON_MIDDLE_RIGHT, GAMEPAD_BUTTON_LEFT_THUMB, GAMEPAD_BUTTON_RIGHT_THUMB };
        for (int i = 0; i < 12 && i < p->nRawBtns; i++) if (rb[i]) p->btn[map[i]] = 1;
        for (int a = 0; a < 4 && a < p->nRawAxes; a++) p->axis[a] = ra[a];
        if (p->nRawHats > 0) {
            unsigned char h = rh[0];
            if (h & 1) p->btn[GAMEPAD_BUTTON_LEFT_FACE_UP] = 1;
            if (h & 2) p->btn[GAMEPAD_BUTTON_LEFT_FACE_RIGHT] = 1;
            if (h & 4) p->btn[GAMEPAD_BUTTON_LEFT_FACE_DOWN] = 1;
            if (h & 8) p->btn[GAMEPAD_BUTTON_LEFT_FACE_LEFT] = 1;
        }
        p->axis[4] = p->btn[GAMEPAD_BUTTON_LEFT_TRIGGER_2] ? 1.0f : -1.0f;
        p->axis[5] = p->btn[GAMEPAD_BUTTON_RIGHT_TRIGGER_2] ? 1.0f : -1.0f;
    }
    for (int a = 0; a < 4; a++) {
        if (!p->axisLive[a] && fabsf(p->axis[a]) < 0.4f) p->axisLive[a] = 1;
        if (!p->axisLive[a]) p->axis[a] = 0.0f;
    }
    if (p->axis[GAMEPAD_AXIS_LEFT_TRIGGER] > 0.5f) p->btn[GAMEPAD_BUTTON_LEFT_TRIGGER_2] = 1;
    if (p->axis[GAMEPAD_AXIS_RIGHT_TRIGGER] > 0.5f) p->btn[GAMEPAD_BUTTON_RIGHT_TRIGGER_2] = 1;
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
    float v = p->axis[axis];
    if (axis <= GAMEPAD_AXIS_RIGHT_Y) {
        int ox = axis & ~1, oy = ox + 1;
        float x = p->axis[ox], y = p->axis[oy], m = sqrtf(x * x + y * y);
        if (m < PAD_DEADZONE) return 0.0f;
        float k = fminf(1.0f, (m - PAD_DEADZONE) / (1.0f - PAD_DEADZONE)) / m;
        return v * k;
    }
    return v;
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
