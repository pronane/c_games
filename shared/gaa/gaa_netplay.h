#ifndef SHARED_GAA_NETPLAY_H
#define SHARED_GAA_NETPLAY_H

#include <math.h>
#include <stdint.h>

/*
 * Shared 16-bit lockstep input bitmask & FNV-1a deterministic state hash helpers
 * for Hurling 3D (#598) and Gaelic Football 3D (#603) over shared/netplay.
 * Pure portable C99 — zero raylib or OS dependencies.
 */

enum {
    GAA_NP_BIT_UP         = 1u << 0,
    GAA_NP_BIT_DOWN       = 1u << 1,
    GAA_NP_BIT_LEFT       = 1u << 2,
    GAA_NP_BIT_RIGHT      = 1u << 3,
    GAA_NP_BIT_SPRINT     = 1u << 4,
    GAA_NP_BIT_HANDPASS   = 1u << 5,
    GAA_NP_BIT_KICK       = 1u << 6,
    GAA_NP_BIT_KICK_LOW   = 1u << 7,
    GAA_NP_BIT_KICK_LONG  = 1u << 8,
    GAA_NP_BIT_SOLO       = 1u << 9,
    GAA_NP_BIT_PICKUP     = 1u << 10,
    GAA_NP_BIT_TACKLE     = 1u << 11,
    GAA_NP_BIT_JOCKEY     = 1u << 12,
    GAA_NP_BIT_SWITCH     = 1u << 13,
    GAA_NP_BIT_HIGH_FIELD = 1u << 14,
    GAA_NP_BIT_SPECIAL    = 1u << 15
};

static inline uint16_t gaa_net_pack_fields(
    float move_x, float move_z, int sprint, int handpass, int kick,
    int kick_low, int kick_long, int solo, int pickup, int tackle,
    int jockey, int switch_player, int high_field, int special)
{
    uint16_t bits = 0u;
    if (move_x > 0.25f)  bits |= GAA_NP_BIT_UP;
    if (move_x < -0.25f) bits |= GAA_NP_BIT_DOWN;
    if (move_z < -0.25f) bits |= GAA_NP_BIT_LEFT;
    if (move_z > 0.25f)  bits |= GAA_NP_BIT_RIGHT;
    if (sprint)        bits |= GAA_NP_BIT_SPRINT;
    if (handpass)      bits |= GAA_NP_BIT_HANDPASS;
    if (kick)          bits |= GAA_NP_BIT_KICK;
    if (kick_low)      bits |= GAA_NP_BIT_KICK_LOW;
    if (kick_long)     bits |= GAA_NP_BIT_KICK_LONG;
    if (solo)          bits |= GAA_NP_BIT_SOLO;
    if (pickup)        bits |= GAA_NP_BIT_PICKUP;
    if (tackle)        bits |= GAA_NP_BIT_TACKLE;
    if (jockey)        bits |= GAA_NP_BIT_JOCKEY;
    if (switch_player) bits |= GAA_NP_BIT_SWITCH;
    if (high_field)    bits |= GAA_NP_BIT_HIGH_FIELD;
    if (special)       bits |= GAA_NP_BIT_SPECIAL;
    return bits;
}

static inline void gaa_net_unpack_fields(
    uint16_t bits,
    float *move_x, float *move_z, float *power,
    int *sprint, int *handpass, int *kick, int *kick_low, int *kick_long,
    int *solo, int *pickup, int *tackle, int *jockey,
    int *switch_player, int *high_field, int *special)
{
    float mx = 0.0f, mz = 0.0f;
    if (bits & GAA_NP_BIT_UP)    mx += 1.0f;
    if (bits & GAA_NP_BIT_DOWN)  mx -= 1.0f;
    if (bits & GAA_NP_BIT_LEFT)  mz -= 1.0f;
    if (bits & GAA_NP_BIT_RIGHT) mz += 1.0f;
    if (mx != 0.0f && mz != 0.0f) {
        const float inv = 0.70710678f;
        mx *= inv;
        mz *= inv;
    }
    if (move_x) *move_x = mx;
    if (move_z) *move_z = mz;
    if (sprint) *sprint = (bits & GAA_NP_BIT_SPRINT) ? 1 : 0;
    if (handpass) *handpass = (bits & GAA_NP_BIT_HANDPASS) ? 1 : 0;
    if (kick) *kick = (bits & GAA_NP_BIT_KICK) ? 1 : 0;
    if (kick_low) *kick_low = (bits & GAA_NP_BIT_KICK_LOW) ? 1 : 0;
    if (kick_long) *kick_long = (bits & GAA_NP_BIT_KICK_LONG) ? 1 : 0;
    if (solo) *solo = (bits & GAA_NP_BIT_SOLO) ? 1 : 0;
    if (pickup) *pickup = (bits & GAA_NP_BIT_PICKUP) ? 1 : 0;
    if (tackle) *tackle = (bits & GAA_NP_BIT_TACKLE) ? 1 : 0;
    if (jockey) *jockey = (bits & GAA_NP_BIT_JOCKEY) ? 1 : 0;
    if (switch_player) *switch_player = (bits & GAA_NP_BIT_SWITCH) ? 1 : 0;
    if (high_field) *high_field = (bits & GAA_NP_BIT_HIGH_FIELD) ? 1 : 0;
    if (special) *special = (bits & GAA_NP_BIT_SPECIAL) ? 1 : 0;
    if (power) {
        *power = (bits & GAA_NP_BIT_KICK_LONG) ? 0.92f :
                 (bits & GAA_NP_BIT_KICK_LOW)  ? 0.78f :
                 (bits & GAA_NP_BIT_KICK)      ? 0.72f : 0.0f;
    }
}

static inline uint32_t gaa_fnv_u32(uint32_t h, uint32_t v)
{
    for (int i = 0; i < 4; i++) {
        h ^= (v & 0xffu);
        h *= 16777619u;
        v >>= 8;
    }
    return h;
}

static inline uint32_t gaa_fnv_i32(uint32_t h, int v)
{
    return gaa_fnv_u32(h, (uint32_t)v);
}

static inline uint32_t gaa_fnv_f32(uint32_t h, float f)
{
    /* Quantise to 1e-4 to absorb tiny IEEE-754 rounding differences if any. */
    if (!isfinite(f)) return gaa_fnv_u32(h, 0x7f800000u);
    int32_t q = (int32_t)llround((double)f * 10000.0);
    return gaa_fnv_u32(h, (uint32_t)q);
}

#endif
