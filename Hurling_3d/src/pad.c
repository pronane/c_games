/*  pad.c - gamepad support. #included from main.c.
 *
 *  #826: the implementation is shared - see shared/gaa/pad_backend.h (device
 *  polling) and shared/gaa/pad_common.h (calibration, remapping, haptics).
 *  Hurling bindings (default layout - remappable in CONTROLLER TEST):
 *
 *  Left stick  move              Right stick  camera orbit / zoom
 *  A           hurley lift / hand pass   B    balance sliotar on hurley
 *  X (hold)    strike, hold = power   Y   shoot (auto power, low when close)
 *  R1          sprint            R2           full-power strike
 *  L1          switch player     L2 hold      jockey (goal-side shadow)
 *                        L2 tap       tackle / shoulder
 *  Without the ball: A = hurley lift, X = jump to field a high ball.
 *  Start       pause / skip intro / confirm    Back   controller test screen
 *  D-pad       menu navigation, d-pad up/down cycles cameras in play
 */
#include "../../shared/gaa/pad_backend.h"
