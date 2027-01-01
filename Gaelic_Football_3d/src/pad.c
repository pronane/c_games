/*  pad.c - gamepad support. #included from main.c.
 *
 *  #826: the implementation is shared - see shared/gaa/pad_backend.h (device
 *  polling) and shared/gaa/pad_common.h (calibration, remapping, haptics).
 *  Gaelic bindings (default layout - remappable in CONTROLLER TEST):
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
extern const char *gameUserDataFile(const char *name);
#define SaveFileText(name, text) SaveFileText(gameUserDataFile(name), text)
#define LoadFileText(name) LoadFileText(gameUserDataFile(name))
#include "../../shared/gaa/pad_backend.h"
#undef SaveFileText
#undef LoadFileText
