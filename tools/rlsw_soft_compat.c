/* rlsw_soft_compat.c — minimal platform glue for running the real C game frontends
 * (Gaelic_Football_3d/src/main.c and Hurling_3d/src/main.c) against raylib's software
 * OpenGL ES 1.1 implementation (rlsw) with PLATFORM_MEMORY + GRAPHICS_API_OPENGL_SOFTWARE.
 *
 * Compiled ONLY by tools/build_match_recorder_c.py for the offscreen software build.
 * NOT linked into desktop OpenGL builds or motion_headless.
 *
 * Honest scope of rlsw 6.2 (src/external/rlsw.h):
 *  - RLSW renders color + depth in memory (swReadPixels reads it back directly).
 *  - RLSW has NO stencil buffer ("GL_STENCIL_ATTACHMENT ... Not implemented" in rlsw.h).
 *    So GL_STENCIL_TEST state changes and glStencilFunc/glStencilOp/glClearStencil are
 *    no-ops here; color/depth clears via glClear(...) forward straight to swClear(mask).
 *    Consequence: the player ground-shadow pass (which on desktop GL uses stencil so
 *    overlapping character meshes darken the pitch only once) still draws normally
 *    with depth writes disabled, just without stencil deduplication on overlapping
 *    shadow parts. No gameplay, sim or camera logic is affected.
 *  - RLSW is built PLATFORM_MEMORY without rglfw.c; the joystick polling glue in
 *    shared/gaa/pad_backend.h calls glfwJoystick* directly, so provide no-gamepad
 *    stubs (no human inputs exist in --record-match anyway: both teams pass NULL).
 */
#include <stdint.h>

extern void swEnable(uint32_t cap);
extern void swDisable(uint32_t cap);
extern void swClear(uint32_t mask);
extern const char *swGetString(uint32_t name);

#define COMPAT_GL_STENCIL_TEST 0x0B90u

void glEnable(unsigned int cap)
{
    if (cap != COMPAT_GL_STENCIL_TEST) swEnable((uint32_t)cap);
}

void glDisable(unsigned int cap)
{
    if (cap != COMPAT_GL_STENCIL_TEST) swDisable((uint32_t)cap);
}

void glStencilFunc(unsigned int func, int ref, unsigned int mask)
{
    (void)func; (void)ref; (void)mask;
}

void glStencilOp(unsigned int fail, unsigned int zfail, unsigned int zpass)
{
    (void)fail; (void)zfail; (void)zpass;
}

void glClearStencil(int s)
{
    (void)s;
}

void glClear(unsigned int mask)
{
    swClear((uint32_t)mask);
}

const unsigned char *glGetString(unsigned int name)
{
    return (const unsigned char *)swGetString((uint32_t)name);
}

int glfwJoystickPresent(int jid)
{
    (void)jid;
    return 0;
}

int glfwJoystickIsGamepad(int jid)
{
    (void)jid;
    return 0;
}

const char *glfwGetJoystickName(int jid)
{
    (void)jid;
    return 0;
}

const char *glfwGetJoystickGUID(int jid)
{
    (void)jid;
    return 0;
}

const float *glfwGetJoystickAxes(int jid, int *count)
{
    (void)jid;
    if (count) *count = 0;
    return 0;
}

const unsigned char *glfwGetJoystickButtons(int jid, int *count)
{
    (void)jid;
    if (count) *count = 0;
    return 0;
}

const unsigned char *glfwGetJoystickHats(int jid, int *count)
{
    (void)jid;
    if (count) *count = 0;
    return 0;
}
