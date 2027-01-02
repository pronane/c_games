/*  Sunday League: Gaelic Football - 3D raylib frontend (raylib 5.5 or 6.x)
 *
 *  Gameplay and rules live in game.c / game.h (the original rules engine,
 *  extended for the 2025/26 rules). This file renders that state with the
 *  skinned GLB players, drives the animation state machine (with cross-fades),
 *  attaches the carried ball to hand/foot bones; the rules engine releases it.
 */
#include "raylib.h"
#include "raymath.h"
#include "game.h"
#include "tactical_camera.h"   /* #1031/#1033 pure spectator map+camera (presentation only) */
#include "gaa_kernel.h"
#include "ball_physics.h"
#include "sports_contracts.h"
#include "sim_hash_dump.h"
#include "broadcast_director.h"
#include "lower_third.h"
#include "set_piece.h"
#include "period_break.h"
#include "motion_match.h"
#include "motion_cache.h"
#include "action_motion.h"
#include "ai_adapter.h"
#include "../../shared/arena_motion/run_gait.h"
#include "../../shared/arena_motion/ball_spin.h"
#include "../../shared/arena_motion/jump_arc.h"
#include "../../shared/arena_motion/strike_moves.h"   /* and body_pose.h */

/* All lettering on screen: Barlow Semi Condensed (SIL Open Font Licence, assets/OFL-Barlow.txt) in place of
 * raylib's pixel font, which it matches in height and width. Without the file the pixel font still works. */
static Font uiFont;
#define UI_TEXT_SCALE 1.28f
static int uiFontReady(void)
{
    static int tried;
    if (!tried) {
        tried = 1;
        if (FileExists("assets/BarlowSemiCondensed-Bold.ttf")) {
            uiFont = LoadFontEx("assets/BarlowSemiCondensed-Bold.ttf", 64, NULL, 0);
            if (uiFont.texture.id == GetFontDefault().texture.id) uiFont.texture.id = 0;
            if (uiFont.texture.id) {
                GenTextureMipmaps(&uiFont.texture);
                SetTextureFilter(uiFont.texture, TEXTURE_FILTER_TRILINEAR);
            }
        }
    }
    return uiFont.texture.id != 0;
}
static float hudWidth(const char *text, float size)
{
    return uiFontReady() ? MeasureTextEx(uiFont, text, size, size * 0.02f).x : (float)MeasureText(text, (int)(size / UI_TEXT_SCALE));
}
static void hudText(const char *text, float x, float y, float size, Color col)
{
    if (uiFontReady()) DrawTextEx(uiFont, text, (Vector2){ x, y }, size, size * 0.02f, col);
    else DrawText(text, (int)x, (int)y, (int)(size / UI_TEXT_SCALE), col);
}
static void uiText(const char *text, int x, int y, int size, Color col)
{
    hudText(text, (float)x, (float)y - (uiFontReady() ? 0.14f * (float)size : 0.0f), (float)size * UI_TEXT_SCALE, col);
}
static int uiMeasure(const char *text, int size) { return (int)ceilf(hudWidth(text, (float)size * UI_TEXT_SCALE)); }
#define DrawText uiText
#define MeasureText uiMeasure
#include "../../shared/sports_core/ai_acceptance.h"
#include "release_visual.h"
#include "contact_ik.h"
#include "grip_contact.h"
#include "capture_harness.h"
#include "meshy_clips.h"
#include "gaelic_motion_traj.h"
#include "gaelic_action_path.h"
#include "netplay.h"
#include "gaa_netplay.h"
#include "gaa_season.h"
#include "frame_governor.h"   /* #828 frame-time governor (presentation only) */
#include "motion_sidecar.h"
#include "ball_presentation.h"  /* #694 ball readability: presentation scale from camera geometry */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

static char gameUserDataDirectory[1024];
static char gameUserDataPathBuffer[1200];

const char *gameUserDataFile(const char *name)
{
#if defined(_WIN32)
    snprintf(gameUserDataPathBuffer, sizeof gameUserDataPathBuffer,
             "%s\\%s", gameUserDataDirectory, name);
#else
    snprintf(gameUserDataPathBuffer, sizeof gameUserDataPathBuffer,
             "%s/%s", gameUserDataDirectory, name);
#endif
    return gameUserDataPathBuffer;
}

static int gameEnsureDirectory(const char *path)
{
    return DirectoryExists(path) || (MakeDirectory(path) == 0 && DirectoryExists(path));
}

static int gameInitUserDataDirectory(void)
{
    const char *override = getenv("GAELIC_FOOTBALL_HOME");
    const char *base = NULL;
    if (override && *override) {
        snprintf(gameUserDataDirectory, sizeof gameUserDataDirectory, "%s", override);
    } else {
#if defined(_WIN32)
        base = getenv("LOCALAPPDATA");
        if (base && *base)
            snprintf(gameUserDataDirectory, sizeof gameUserDataDirectory,
                     "%s\\GaelicFootball3D", base);
        else {
            base = getenv("USERPROFILE");
            if (!base || !*base) return 0;
            snprintf(gameUserDataDirectory, sizeof gameUserDataDirectory,
                     "%s\\GaelicFootball3D", base);
        }
#else
        base = getenv("XDG_DATA_HOME");
        if (base && *base) {
            if (!gameEnsureDirectory(base)) return 0;
            snprintf(gameUserDataDirectory, sizeof gameUserDataDirectory,
                     "%s/gaelic-football-3d", base);
        } else {
            base = getenv("HOME");
            if (!base || !*base) return 0;
            char local[1024], share[1024];
            snprintf(local, sizeof local, "%s/.local", base);
            snprintf(share, sizeof share, "%s/.local/share", base);
            if (!gameEnsureDirectory(local) || !gameEnsureDirectory(share)) return 0;
            snprintf(gameUserDataDirectory, sizeof gameUserDataDirectory,
                     "%s/gaelic-football-3d", share);
        }
#endif
    }
    if (!gameEnsureDirectory(gameUserDataDirectory)) return 0;

    /* Preserve settings and season data written next to older portable builds. */
    const char *legacyFiles[] = { "settings.txt", "pad_settings.txt", "gaelic_season.sav" };
    for (int i = 0; i < (int)(sizeof legacyFiles / sizeof legacyFiles[0]); i++) {
        const char *target = gameUserDataFile(legacyFiles[i]);
        if (FileExists(legacyFiles[i]) && !FileExists(target)) {
            char *text = LoadFileText(legacyFiles[i]);
            if (text) {
                SaveFileText(target, text);
                UnloadFileText(text);
            }
        }
    }
    return 1;
}

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#endif
#include "glmin.h"
#if !defined(_WIN32)
extern FILE *popen(const char *cmd, const char *mode);
extern int pclose(FILE *stream);
#endif

/* ---- raylib 5.5 / 6.x compatibility ------------------------------------ */
#if RAYLIB_VERSION_MAJOR >= 6
#define ANIM_FRAMES(a) ((a).keyframeCount)
#define ANIM_POSES(a) ((a).keyframePoses)
#define MODEL_BONES(m) ((m).skeleton.bones)
#define MODEL_BONECOUNT(m) ((int)(m).skeleton.boneCount)
#define ANIM_UPDATE(m, a, f) UpdateModelAnimation((m), (a), (float)(f))
#else
#define ANIM_FRAMES(a) ((a).frameCount)
#define ANIM_POSES(a) ((a).framePoses)
#define MODEL_BONES(m) ((m).bones)
#define MODEL_BONECOUNT(m) ((int)(m).boneCount)
#define ANIM_UPDATE(m, a, f) UpdateModelAnimation((m), (a), (int)(f))
#endif

static const char *playerGlb = "assets/models/gaelic_player.glb";
#define HL (GAME_PITCH_LENGTH * 0.5f)
#define HW (GAME_PITCH_WIDTH * 0.5f)
#define ANIM_FPS 60.0f
#define BALL_R GAME_BALL_REST        /* 0.11 m radius: size-5 ball, ~70 cm round */
/* Presentation-only procedural leg extension limits. */
#define GA_LEG_MAX_REACH 0.95f
#define GA_LEG_MAX_STRIDE_SCALE 1.75f
#define MAX_BONES 64
#define BLEND_TIME 0.15f
/* Match clock and the 10-minute sin bin live in shared/gaa/gaa_kernel.c (#824). */

/* ---- clips ------------------------------------------------------------- */
enum { C_RUN, C_DROP_KICK, C_CATCH, C_IDLE, C_KICK_RUN, C_HAND_PASS, C_KICK_OUT,
       C_SOLO, C_DIVE_ROLL, C_KEEPER_READY, C_DIVE_HIGH, C_GET_UP, C_RUN_BALL,
       C_DIVE_SAVE, C_PICKUP,
       /* v3 clips */
       C_KICK_PLACE, C_HOOK, C_HEAD_HIT, C_HIT_REACT, C_KNOCKED_DOWN, C_TRIP, C_STUMBLE,
       C_PUSHED, C_TACKLE_REACH, C_CELEBRATE, C_JOG, C_SIDESTEP, C_TOE_LIFT, C_SOLO_LEFT,
       C_KEEPER_HIGH_CATCH, C_KEEPER_SCOOP, C_KEEPER_IDLE,
       /* v11.42: optional slots for the Meshy clips in meshy_clips.h (names filled by initClipNames) */
       C_MZ_0, C_MZ_SHOOT_POINT = C_MZ_0 + 9, C_MZ_LOW_KICK = C_MZ_0 + 10, C_MZ_LEAP_CATCH = C_MZ_0 + 11,
       C_MZ_LAST = C_MZ_0 + 15,
       C_MZ_SPRINT, C_MZ_CARRY, C_MZ_SIDESTEP, C_MZ_STOP, C_MZ_CHANGE_DIR, C_MZ_HOOK_KICK, C_MZ_OUTSIDE_KICK,
       C_MZ_BACKPEDAL,
       /* the same kicks off the left foot, mirrored from the clips above when the player loads */
       C_LEFT_KICK_0, C_LEFT_KICK_LAST = C_LEFT_KICK_0 + 4,
       C_SAVE_OTHER, C_DIVE_OTHER,    /* the keeper's dives to the other side, mirrored */
       C_RISE,                /* getting up off the side he falls on: mirrored like the kicks */
       C_MZ_GET_UP, C_MZ_CATCH_GROUND,
       C_RE_POINT, C_RE_GOAL, C_RE_HEAD, C_RE_APPLAUD, C_RE_APPEAL, C_RE_CALL,       /* what he makes of it: reactBody() */
       C_COUNT };
#define C_REQUIRED C_MZ_0     /* clips the player must have; the Meshy slots are optional */
static const char *CLIP_NAMES[C_COUNT] = {
    "run", "drop_kick", "catch", "idle", "kick_run", "hand_pass", "kick_out", "solo",
    "dive_roll", "keeper_ready", "dive_high", "get_up", "run_ball", "dive_save", "pickup",
    "kick_place", "hook", "head_hit", "hit_react", "knocked_down", "trip", "stumble",
    "pushed", "tackle_reach", "celebrate_jump", "jog", "sidestep", "toe_lift", "solo_left",
    "keeper_high_catch", "keeper_scoop", "keeper_idle"
};

/* Kicks from the hand in open play (drawing only: the simulation decides when, where and how hard). */
#define KICK_SHORT 22.0f     /* m/s off the boot: about one pass in five is shorter, one in three longer */
#define KICK_FAR 26.0f
enum { KICK_RUN, KICK_JAB, KICK_LONG, KICK_SHOT, KICK_HOOK, KICK_OUTSIDE, KICK_TAKES };
typedef struct { int clip, left; float start, contact, end; } KickTake;
static const KickTake KICK_CLIPS[KICK_TAKES] = {
    [KICK_RUN]     = { C_KICK_RUN,        C_LEFT_KICK_0,     0.10f, 0.43f, 1.15f },   /* the everyday drop punt */
    [KICK_JAB]     = { C_KICK_RUN,        C_LEFT_KICK_0,     0.16f, 0.43f, 0.50f },   /* short pass: stabbed, the leg recoils */
    [KICK_LONG]    = { C_MZ_0 + 1,        C_LEFT_KICK_0 + 1, 1.05f, 1.42f, 2.00f },   /* big punt, leg right up */
    [KICK_SHOT]    = { C_MZ_SHOOT_POINT,  C_LEFT_KICK_0 + 2, 0.44f, 0.80f, 1.35f },   /* measured, over the bar */
    [KICK_HOOK]    = { C_MZ_HOOK_KICK,    C_LEFT_KICK_0 + 3, 0.90f, 1.27f, 1.78f },   /* swung across the body */
    [KICK_OUTSIDE] = { C_MZ_OUTSIDE_KICK, C_LEFT_KICK_0 + 4, 0.80f, 1.16f, 1.68f },   /* off the outside of the boot */
};

/* How each game action is played: clip, segment [start,end] (clip seconds),
 * playback rate. Contact frame is detected from the bones at load time. */
/* contactBy: 0 none, 1 kicking foot (frame of peak foot speed = true contact),
 * 2 hand (peak height, passes), 3 hand reach (hook), 4 head reach (head hit) */
typedef struct { int clip; float start, end, rate; int contactBy; } ActionClip;
static ActionClip ACTION_CLIPS[GAME_ACT_COUNT] = {
    [GAME_ACT_NONE]        = { C_IDLE, 0, 0, 1, 0 },
    [GAME_ACT_KICK]        = { C_KICK_RUN, 0.10f, 1.15f, 1.12f, 1 },   /* drop onto the instep, not a flick */
    [GAME_ACT_FREE_KICK]   = { C_KICK_PLACE, 0.05f, 1.55f, 1.12f, 1 },   /* plant, swing, follow-through */
    [GAME_ACT_KICKOUT]     = { C_KICK_OUT, 5.00f, 7.20f, 1.15f, 1 },
    [GAME_ACT_GROUND_KICK] = { C_KICK_PLACE, 0.05f, 1.55f, 1.15f, 1 },
    [GAME_ACT_HANDPASS]    = { C_HAND_PASS, 0.15f, 1.05f, 1.15f, 2 },    /* step in, strike with the hand */
    [GAME_ACT_SOLO]        = { C_SOLO, 0.00f, 0.50f, 1.08f, 1 },         /* soft toe-tap, not a double-time */
    [GAME_ACT_BOUNCE]      = { C_RUN_BALL, 0.00f, 0.79f, 1.25f, 0 },     /* the bounce clip is not in the GLB */
    [GAME_ACT_PICKUP]      = { C_TOE_LIFT, 0.00f, 0.62f, 1.08f, 0 },     /* toe-lift (keepers: scoop) */
    [GAME_ACT_TACKLE]      = { C_TACKLE_REACH, 0.45f, 1.15f, 1.20f, 0 }, /* block / shoulder / push */
    [GAME_ACT_DIVE]        = { C_DIVE_SAVE, 0.30f, 1.80f, 1.15f, 0 },
    [GAME_ACT_CATCH]       = { C_CATCH, 0.82f, 1.70f, 1.08f, 0 },        /* at the top, then into the chest */
    [GAME_ACT_HOOK]        = { C_HOOK, 0.00f, 1.29f, 1.25f, 3 },
    [GAME_ACT_HEAD_HIT]    = { C_HEAD_HIT, 0.00f, 0.92f, 1.10f, 4 },
    [GAME_ACT_TRIP]        = { C_TRIP, 0.00f, 0.90f, 1.00f, 0 },
    [GAME_ACT_FALL]        = { C_KNOCKED_DOWN, 0.00f, 1.50f, 1.15f, 0 },
};

static MMDatabase motionDb;
static AMDatabase actionDb;
static GAActionMeta actionMeta[GAME_ACT_COUNT];
static int actionReady, actionCacheLoaded;
static const int motionActions[] = {
    GAME_ACT_HANDPASS, GAME_ACT_SOLO,
    GAME_ACT_KICK, GAME_ACT_FREE_KICK, GAME_ACT_KICKOUT, GAME_ACT_GROUND_KICK
};
static int motionMatching = 1, trajectoryMatch = 1, motionReady = 0;
/* #831 shared learned matcher (default database = legacy behaviour). */
static ALMModel matchModel;
static int matchModelLoaded = 0;
static AMMatchMode matchMode = AM_MATCH_DATABASE;
static const char *matchModelPath = NULL;
/* #831 shared learned tactical scorer (default rule = legacy behaviour). */
static AiMlModel aiModel;
static int aiModelLoaded = 0;
static AiMlMode aiMode = AI_ML_MODE_RULE;
static const char *aiModelPath = NULL;
static int reverseJog = 0;
static int jogArmAssist = 0;    /* experimental opt-in, never simulation authority */
static int jogHandRelax = 0;
static float jogFingerGain[MAX_BONES];
static Quaternion jogFingerTarget[MAX_BONES], jogFingerMirrorTarget[MAX_BONES];
static unsigned char jogFingerMirrorValid[MAX_BONES];
static float jogArmGain[2], jogLegCentre[2], jogLegRadius[2];

static Model model;
static ModelAnimation *anims;
static int animCount;
static int clipIdx[C_COUNT];
static ModelAnimation leftKick[C_RISE - C_LEFT_KICK_0 + 1];
static int useMeshy = 1;      /* --no-meshy: keep the original clips for every action */
static int lowKickReview, kickShiftReview;
static void initClipNames(void)
{
    for (int k = C_MZ_0; k < C_COUNT; k++) {
        int i = k - C_MZ_0;
        CLIP_NAMES[k] = (i < MESHY_ACTION_COUNT) ? MESHY_ACTIONS[i].clip : "";
        if (k == C_MZ_SHOOT_POINT && i >= MESHY_ACTION_COUNT) CLIP_NAMES[k] = "mz_shoot_point";
        else if (k == C_MZ_LOW_KICK && i >= MESHY_ACTION_COUNT) CLIP_NAMES[k] = "mz_low_kick_pass";
        else if (k == C_MZ_LEAP_CATCH && i >= MESHY_ACTION_COUNT) CLIP_NAMES[k] = "mz_leap_catch";
        else if (k == C_MZ_SPRINT) CLIP_NAMES[k] = "mz_sprint";
        else if (k == C_MZ_CARRY) CLIP_NAMES[k] = "mz_carry";
        else if (k == C_MZ_SIDESTEP) CLIP_NAMES[k] = "mz_sidestep";
        else if (k == C_MZ_STOP) CLIP_NAMES[k] = "mz_stop";
        else if (k == C_MZ_CHANGE_DIR) CLIP_NAMES[k] = "mz_change_direction";
        else if (k == C_MZ_BACKPEDAL) CLIP_NAMES[k] = "mz_backpedal";
        else if (k == C_MZ_HOOK_KICK) CLIP_NAMES[k] = "mz_hook_kick";
        else if (k == C_MZ_OUTSIDE_KICK) CLIP_NAMES[k] = "mz_outside_boot_kick";
        else if (k == C_MZ_GET_UP) CLIP_NAMES[k] = "mz_get_up";
        else if (k == C_MZ_CATCH_GROUND) CLIP_NAMES[k] = "mz_catch_ground";
        else if (k >= C_RE_POINT && k <= C_RE_CALL) {
            static const char *react[] = { "mz_celebrate_point", "mz_celebrate_goal", "mz_hands_on_head", "mz_applaud", "mz_appeal", "mz_call_for_ball" };
            CLIP_NAMES[k] = react[k - C_RE_POINT];
        }
        if (k == C_MZ_LAST && i >= MESHY_ACTION_COUNT && lowKickReview)
            CLIP_NAMES[k] = "mz_low_kick_pass";
    }
}
/* The shipped kick selection, snapshotted before Meshy mappings can replace it. */
static ActionClip runningKickDefault;
static int runningKickSaved;
/* Point each action in meshy_clips.h at its Meshy clip when the player has it (else keep the original). */
static int applyMeshyActions(void)
{
    int n = 0;
    /* Snapshot the shipped selection before any Meshy mapping overwrites it. */
    if (!runningKickSaved) { runningKickDefault = ACTION_CLIPS[GAME_ACT_KICK]; runningKickSaved = 1; }
    if (!useMeshy) return 0;
    for (int i = 0; i < MESHY_ACTION_COUNT && C_MZ_0 + i < C_COUNT; i++) {
        const MeshyAction *m = &MESHY_ACTIONS[i];
        if (clipIdx[C_MZ_0 + i] < 0 || m->action <= GAME_ACT_NONE || m->action >= GAME_ACT_COUNT) continue;
        /* #646: the take mapped to the kick is now mz_low_kick_pass, a low driven strike (boot
         * ~5.3 m/s through contact, follow-through to 0.46 m). The old mz_high_kick_pass had the
         * boot flat at 0.09 m through contact and then scythed up to 1.07 m, which reads as kicking
         * out rather than through. The shipped kick is still the running clip (applyKickTakePolicy)
         * until a review signs the Meshy take off. Decided here, not at one call site, so the
         * headless motion cache bakes exactly what the renderer plays. */

        ACTION_CLIPS[m->action] = (ActionClip){ C_MZ_0 + i, m->start, m->end, m->rate, m->contactBy };
        n++;
    }
    /* Review window around the provenance contact at 1.70 clip seconds. */
    /* Review-only: play the same clip from 0.334 s earlier so the ground strike, not the follow-through,
     * lands on the canonical release at 0.367 s. Span and rate are unchanged. */
    if (kickShiftReview && ACTION_CLIPS[GAME_ACT_KICK].clip >= C_MZ_0) {
        ACTION_CLIPS[GAME_ACT_KICK].start -= 0.334f;
        if (ACTION_CLIPS[GAME_ACT_KICK].start < 0.0f) ACTION_CLIPS[GAME_ACT_KICK].start = 0.0f;
        ACTION_CLIPS[GAME_ACT_KICK].end -= 0.334f;
    }
    if (lowKickReview && C_MZ_LAST - C_MZ_0 >= MESHY_ACTION_COUNT && clipIdx[C_MZ_LAST] >= 0)
        ACTION_CLIPS[GAME_ACT_KICK] = (ActionClip){ C_MZ_LAST, 1.20f, 2.20f, 1.0f, 1 };
    return n;
}
/* #1046: the running-kick clip is the shipped kick. The Meshy take (#646, mz_low_kick_pass) was tried
 * and shipped for a while, but its foot moves too slowly and barely draws back; GF_KICK_MESHY_KICK=1
 * plays it for comparison captures. Both the renderer and the headless cache call this, so the baked
 * motion cache and the played motion stay identical. */
static int kickMeshyTake(void)
{
    const char *review = getenv("GF_KICK_REVIEW_MESHY_KICK");      /* kick-review CI captures */
    return getenv("GF_KICK_MESHY_KICK") != NULL || (review && strcmp(review, "1") == 0);
}
static void applyKickTakePolicy(void)
{
    if (!runningKickSaved) return;
    if (!kickMeshyTake()) ACTION_CLIPS[GAME_ACT_KICK] = runningKickDefault;
}
static int boneFootL = -1, boneFootR = -1, boneHandL = -1, boneHandR = -1, boneHead = -1, boneNeck = -1;
static int boneSpine = -1, boneSpine1 = -1, boneArmUL = -1, boneArmUR = -1, boneArmLL = -1, boneArmLR = -1;
static int boneMidL = -1, boneMidR = -1, boneThumbL = -1, boneThumbR = -1;
static int boneThighL = -1, boneThighR = -1, boneCalfL = -1, boneCalfR = -1, boneToeL = -1, boneToeR = -1;
static int clipBounce = -1;       /* dedicated bounce clip ("bounce" or "mz_bounce") */
static int actionFoot[GAME_ACT_COUNT];      /* bone index of the kicking foot */
static float actionContactClip[GAME_ACT_COUNT];
static Vector3 actionContactPos[GAME_ACT_COUNT];   /* model-space contact bone position */
static int bonePelvis = -1;
static int haveModel;
enum { KIT_HOME, KIT_AWAY, KIT_GK_HOME, KIT_GK_AWAY, KIT_REF, KIT_UMP, KIT_COUNT };
static const char *KIT_FILES[KIT_COUNT] = { "home", "away", "gk_home", "gk_away", "referee", "umpire" };
static Texture2D kits[KIT_COUNT];
typedef struct { Color primary, trim; } CountyColors;
/* Shirt = primary, collar/cuff/sock hoop/shorts = trim (see applyCountyKit). The default home
 * county wears the owner-supplied white jersey and red trim/shorts off the Meshy reference set. */
static const CountyColors COUNTY_COLORS[GAME_TEAM_COUNT] = {
    { { 246, 247, 250, 255 }, { 186, 32, 44, 255 } },   /* North Coast: white & red */
    { { 26, 108, 214, 255 }, { 244, 244, 248, 255 } },  /* River County: royal & white */
    { { 196, 26, 38, 255 },  { 244, 244, 248, 255 } },  /* Red Valley: red & white */
    { { 24, 134, 58, 255 },  { 238, 198, 38, 255 } }    /* Highland: green & gold */
};
static int homeCounty = 0, awayCounty = 1;
static int passAssistMode = 0;   /* 0 = Assisted, 1 = Semi, 2 = Manual */
/* #825 the per-match settings the pre-match screen edits; applied at newMatch
 * and echoed on the pause screen and in match summaries. */
static GaaMatchSettings matchSettings;
static float simAccum = 0.0f;
static float halfTimeBanner = 0.0f;
static int local2P = 0;
static float scorebugAnim = 0.0f;
static float scoreFlashT[2] = { 0.0f, 0.0f };
static int seasonActive = 0, seasonRecorded = 0;
static GaaSeasonState seasonState;
static int seasonViewTab = 0;
static Netplay *npClient = NULL;
static int onlineActive = 0;
static int onlineRole = -1;
static int onlineStarted = 0;
static char onlineServerUrl[256] = "ws://localhost:3000/gaelic";
static char onlineRoomCode[16] = "1234";
static char onlineUserId[32] = "gaelic-1";
static int onlineEditingCode = 0;
static char onlineStatus[160] = "Press H to host, Q for quick match, or J to join code";
static float p2Charge = -1.0f;
static int p2ChargeLow = 0;
static float p2L2Hold = 0.0f;
static float p2BallL2 = 0.0f;
static int p2MvSel = -1;
static Vector2 p2MvSmooth = { 0, 0 };
static float p2SprintRamp = 0.0f;
static float p2SwitchFlash = 0.0f;
#define REPLAY_CAP 210
static GameState replayBuf[REPLAY_CAP];
static int replayHead = 0, replayCount = 0;
static int replayActive = 0, replayStartIdx = 0, replayPending = 0, replayAutoAllowed = 1;
static float replayClock = 0.0f, replayDelay = 0.0f;
static GameState replaySavedGame;
static GameState simPrevGame;
static int simPrevValid = 0;
static float simRenderAlpha = 1.0f;
static ModelAnimation scratch;
static Transform scratchPose[MAX_BONES];
static Transform *scratchPosePtr[1];

/* ---- per-character animation state (cross-fade) -------------------------- */
typedef struct {
    int clip; float t;             /* current clip + clip time (s) */
    int prevClip; float prevT;
    float blend;                   /* 0..1, 1 = fully current */
    Transform pose[MAX_BONES];     /* last rendered pose (model space) */
    float lastX, lastZ, speed;     /* measured ground speed */
    float prevSpeed, accel;        /* m/s^2, for shorter strides while speeding up */
    float faceYaw, bodyYaw;        /* facing, and the hips which trail it through a turn */
    int yawInit;
    float turnRate;                /* |delta facing| / dt, rad/s */
    float signedTurnRate;          /* signed delta facing / dt, rad/s (for turn banking) */
    float localVx, localVz;        /* facing-space planar velocity, m/s */
    float desiredVx, desiredVz;    /* facing-space desired planar velocity, m/s */
    float turnBank;                /* smoothed lateral torso/pelvis bank angle, rad */
    int apartOn, apartSeen;
    float apartWant;                /* how far he had to be last frame, to see it coming */
    float apartX, apartZ;           /* drawn this far from where the game has him, so that two bodies touch and do not share the same space */
    int turnedOn;                   /* turned in the air: he comes down on his back */
    float turnedT, turnedY;         /* s since, and how high his hips were */
    float bowled;                   /* hit as he bent for the ball */
    float shoulderOn, shoulderSide; /* shoulder to shoulder: how far into it, and +1 when the other man is on his left */
    float contactWeight;           /* smoothed shoulder-barge / stumble brace blend */
    float leanX, leanZ;            /* GAA-1102: lean into or away from a contest, radians in the body's frame */
    float shieldWeight;            /* smoothed ball-shielding stance blend */
    float fendWeight;              /* smoothed single-hand hold + fend-off arm blend */
    float fendSide;                /* +1 left arm fends, -1 right arm fends */
    float runPhase;
    float strideScale;             /* >1 lengthens the clip's short stride up to a human maximum */
    ArenaFootGrip grip[2];          /* the boot that is down while he runs */
    ArenaSmallSteps steps;          /* and both of them while he stands */
    float leapHas; int leapDown[2];     /* how much of his legs is the leap, and which boots it has on the grass */
    float plantX[2], plantZ[2];
    int plantOn[2];
    float plantWeight[2];
    int sideOn;                     /* a dead ball he takes from standing: a sideline kick, or a short free */
    float watchOn, watchRound, watchUp, watchT;     /* his eyes: how much, which way as he is standing, and his own clock */
    float houndOn, houndCrouch, houndT; int houndHand;       /* closing on the man with the ball: how much, how low, and which hand is the near one (1 left, 2 right) */
    float lineOn, lineHold, lineT;         /* arms up in the line of a free, 0..1; and how long he keeps them there once it is gone */
    float freeX, freeZ;            /* where he is drawn from the ball while he takes a free: back, then on to it */
    int freeOn, groundOn;           /* any dead-ball kick drawn by strikeFromHands; and one off the grass or a tee */
    float setOn;                    /* the keeper, set for a shot */
    int reactClip;                  /* arms up, hands on his head, an appeal: over whatever his legs are doing */
    float reactT;                   /* seconds into it; less than nothing while he takes it in */
    float blockOn;                  /* down in front of a kick with both hands */
    Vector3 blockAt;                /* where his palms meet it, world */
    float blockT;                   /* seconds since the boot struck it */
    int blockStand;                 /* standing in at a free: upright, arms up, and it comes off him */
    int blockStep;                  /* from the side of the kicker: game_kick_stretcher() with dive_step */
    int blockLead, blockGot;        /* the side the ball is on, 0 his left; and whether he gets it */
    int saveOn, saveSide, saveGot;  /* and going for one: KeeperSave, 1 to his left or -1, 1 once he holds it */
    float saveAt;                   /* the moment in a dive that his hands meet it */
    float saveT, saveLead;          /* seconds from the ball reaching him: less than nothing until it does */
    float saveX, saveZ, saveHigh;   /* where it reaches him, along the pitch, across the goal and up */
    float saveFace;                 /* the way he is turned for it: an outfield man throwing himself at a kick */
    Vector3 saveCame;               /* how fast it was coming, world */
    float saveStepX[2], saveStepZ[2], saveFromX, saveFromZ;     /* where his feet were, and he was drawn, as he went */
    Vector3 saveBall;               /* model space: the ball in his hands */
    int runOn;
    float runX, runZ;               /* where the run-up began */
    float gait;                    /* running cycle, 0..1, left foot lands at 0 (#1045) */
    float gaitWeight;              /* how much of the drawn legs is the gait */
    int squared, unwinding;        /* GAA-1101: facing the ball while he moves another way */
    float drawFace, headTurn;
    float gaitDirX, gaitDirZ;      /* which way he travels, in his own frame */
    int soloFoot;                  /* foot this solo comes off: 0 none, else bone + 1 */
    ArenaLeap leap;                /* the jump he is in, drawn from take-off to landing */
    float leapT, leapPeak;         /* seconds since it began; when his hands are highest */
    int leapOn, leapFoot;
    int palmOn, palmRight;         /* one hand up for this one, to palm it in: which */
    float palmT;                   /* seconds since it met the ball, or -1 */
    Vector3 palmFrom, palmOff;     /* where his hand was then, in his own frame; and the ball off it, on the pitch */
    float fightOn, fightClock;     /* down fighting for the ball on the ground, 0..1; and how long he has been at it */
    int liftKind;                  /* LIFT_*: getting a loose ball up into his hands */
    float liftT, liftBend, liftHands, ringOn;  /* seconds since he began, or -1 while he is only bent over it; how far down he is; how much of the arms it has; standing over a man who is bent over it */
    Vector3 liftFrom, liftBall;    /* where it lay, on the pitch; and where it is, in his own frame */
    int liftClock, chipLeft;
    float chipIn;                  /* seconds until his toe gets to a ball he is running on to, or less than nothing */
    int fightRole, fightLeft;      /* FIGHT_*; and he is on the left of the man who is down */
    int kickPlantOn;               /* standing foot fixed for this kick (#1046) */
    float kickPlantX, kickPlantZ, kickPlantWeight;
    float handRelaxEnvelope;       /* visual-only, hard reset when guarded or culled */
    AMInertialState hipInertialY;  /* C1 vertical pelvis transition smoothing */
    float lastPelvisY;
    AMPairedContact pairSync;      /* paired shoulder/tackle/contest timing anchor */
    int lastAction;
    float lastActionTime;
    GAActionState matchedAction;
    double poseTime;
    int poseValid, poseClip;
    unsigned int poseDrawSerial; /* only current world draw, for release anchors */
    int useBounce;
    Vector3 cradleCenter;           /* model-space ball used to place the hands */
    Vector3 passBall, passFrom;     /* model space: the ball on his palm for a hand-pass, and where it was before */
    float passTime;
    int passOn, passLeft;           /* struck with the left hand */
    Vector3 kickBall, kickFrom;     /* model space: the ball on its way from his hands to his boot */
    float kickIn, kickTime;
    ArenaAnkle ankle;               /* the kicking foot swings on its ankle */
    ArenaWrist wrist[2];            /* and his hands trail on their wrists */
    int kickOn;
    int cradleValid;
    float grassStain;
} AnimState;

#define N_CHAR (2 * GAME_TEAM_SIZE + 5)   /* players, referee, 4 umpires */
static AnimState as[N_CHAR];

/* How tall each man is drawn, against the 1.80 m of the model: full-back, midfield and full-forward tall, corner-backs
 * and corner-forwards smaller. Drawing only: the rules know nothing of it. His strides and jumps are worked out
 * for his own legs, so nobody's feet slide. */
static float bodySize(const AnimState *s)
{
    static const float shirt[GAME_TEAM_SIZE] = { 1.030f, 0.970f, 1.050f, 0.980f, 1.000f, 1.030f, 0.985f, 1.055f,
                                                 1.035f, 1.000f, 1.020f, 0.975f, 0.955f, 1.045f, 0.965f };
    static const float official[N_CHAR - 2 * GAME_TEAM_SIZE] = { 0.980f, 1.000f, 0.965f, 1.020f, 0.950f };
    int idx = (int)(s - as);
    if (idx < 0 || idx >= N_CHAR) return 1.0f;
    if (idx >= 2 * GAME_TEAM_SIZE) return official[idx - 2 * GAME_TEAM_SIZE];
    /* the two sides are not copies of each other */
    return shirt[idx % GAME_TEAM_SIZE] + (idx < GAME_TEAM_SIZE ? 0.0f : 0.010f * (float)((idx * 7) % 5 - 2));
}
static unsigned int worldDrawSerial;
static int poseDrawnThisFrame(const AnimState *s)
{
    return s && s->poseValid && worldDrawSerial != 0 && s->poseDrawSerial == worldDrawSerial;
}

static GameState game;
static int camMode = 0;
static int radarMode = GAME_RADAR_FULL;
static int shotsScriptMode = 0;      /* --screenshots family owns the camera; set in main() */
static int spectatorMatchMode(void); /* defined after the script-mode statics below */
static const char *CAM_NAMES[] = { "Broadcast (side)", "TV close (side)", "Chase", "Behind goal", "Tactical", "Player close-up" };
#define CAM_COUNT 6
static float charge = -1.0f;
static int chargeLow = 0;
static float shotCurve = 0;      /* right stick while a kick is held: hook / screw */
static float l2Hold = 0;         /* short tap = tackle, hold = jockey */
static float ballL2 = 0;         /* and with the ball: short tap = push him off, hold = shield; <0 once it is spoken for */
static int lockReceiver = -1;    /* late pass-receiver lock until the contact frame */
static int paused = 0;
static float clockT = 0.0f;
static int fullTime = 0;
static int demo = 0;
static int broadcastDemoMode = 0;   /* --broadcast-demo: a recorded passage hides the legend */
static int releaseFlash = 0;     /* frames since the last release (for screenshots) */
static int lastReleaseAction = 0;
static int celebTeam = -1, celebIdx = -1; static float celebT = 0;
static int showControls = 0;
static int forceCpuSkin = 0;
static int skinBanner = 0;          /* big GPU/CPU label on the motion recordings */
static int probeMeshI = -1, probeVert = -1, probeLook = -1;
static float probeWeight = 0.0f;
#if RAYLIB_VERSION_MAJOR >= 6
#define MESH_BONE_IDS(m) ((m).boneIndices)
#else
#define MESH_BONE_IDS(m) ((m).boneIds)
#endif
static int cmdDemo = 0;          /* --demo: CPU plays the human team in matches */
static int training = 0;         /* training mode (free play, keeper only) */
static int trainPoints = 0, trainGoals = 0, trainShots = 0, trainWides = 0;
/* profiling (F3) */
static double tSkin, tUpdate, tWorld, tHud, tSwap, tFrame;
static double tMatch, benchMatchSum;   /* presentation matcher cost: per frame and summed */
static double pSkin, pUpdate, pWorld, pHud, pSwap, pFrame;  /* smoothed, ms */
static int showPerf = 0;
static int benchSkip = 0;        /* --bench-skip N: 1 stadium, 2 characters (profiling) */
static int benchMode = 0;        /* --bench active: preserve fixed 2-half benchmark timing */
static int benchNoDraw = 0;      /* --bench-nodraw: sim only, no scene draw (clock/what-if baselines) */
static int skinnedThisFrame = 0;
static Camera3D cam;

static Vector3 W(float x, float y, float z) { return (Vector3){ x - HL, y, z - HW }; }

/* Two men shoulder to shoulder, as the solid things they are: trunk, shoulders, upper arms, hips and head, each a rounded bar
 * between two joints. From the last frame's poses, how far apart they have to stand for sleeve to meet sleeve. */
typedef struct { Vector3 a, b; float r; } BodyBar;
#define BODY_BARS 8
static int bodyBars(const AnimState *s, float x, float z, BodyBar *out)
{
    const int ends[BODY_BARS][2] = { { bonePelvis, boneSpine }, { boneArmUL, boneArmUR }, { boneArmUL, boneArmLL }, { boneArmUR, boneArmLR },
                                     { boneHead, boneHead }, { boneThighL, boneThighR }, { boneThighL, boneCalfL }, { boneThighR, boneCalfR } };
    static const float thick[BODY_BARS] = { 0.150f, 0.070f, 0.055f, 0.055f, 0.100f, 0.090f, 0.080f, 0.080f };
    for (int i = 0; i < BODY_BARS; i++) {
        Vector3 *to[2] = { &out[i].a, &out[i].b };
        for (int k = 0; k < 2; k++) {
            if (ends[i][k] < 0) return 0;
            *to[k] = Vector3Add(Vector3RotateByAxisAngle(s->pose[ends[i][k]].translation, (Vector3){ 0, 1, 0 }, s->bodyYaw), (Vector3){ x, 0, z });
        }
        if (i == 4) out[i].b.y += 0.10f;        /* the head goes on up from its joint */
        out[i].r = thick[i] * bodySize(s);
    }
    return BODY_BARS;
}
static float barsApart(const BodyBar *p, const BodyBar *q)
{
    Vector3 u = Vector3Subtract(p->b, p->a), v = Vector3Subtract(q->b, q->a), w = Vector3Subtract(p->a, q->a);
    float a = Vector3DotProduct(u, u), b = Vector3DotProduct(u, v), c = Vector3DotProduct(v, v), d = Vector3DotProduct(u, w), e = Vector3DotProduct(v, w);
    float den = a * c - b * b, k = den > 1e-6f ? Clamp((b * e - c * d) / den, 0.0f, 1.0f) : 0.0f, t = c > 1e-6f ? Clamp((b * k + e) / c, 0.0f, 1.0f) : 0.0f;
    if (a > 1e-6f) k = Clamp((b * t - d) / a, 0.0f, 1.0f);
    return Vector3Distance(Vector3Add(p->a, Vector3Scale(u, k)), Vector3Add(q->a, Vector3Scale(v, t))) - p->r - q->r;
}

/* ---- #828 frame-time governor (presentation only; never touches the sim) -- */
static FrameGovernor fgov;
static GaaRenderConfig govBaseCfg;      /* tier config before the ladder overlay */
static int govForce = 0;                /* --gov-on: run even in bench/shots */
static int govOff = 0;                  /* --gov-off */
static int govPin = -1;                 /* --gov-pin N */
static float skinMs[2] = { 0, 0 };      /* skin EMA ms: [0]=GPU [1]=CPU */
static int skinProbe = 0;               /* probe frames remaining */
static int skinProbed = 0;
static int skinBeforeProbe = 1;

/* ---- #828 --bench-report: per-stage p50/p95/max + CI-parsable line -------- */
static int benchReport = 0;
#define BENCH_RPT_CAP 65536
static float brFrame[BENCH_RPT_CAP], brUpdate[BENCH_RPT_CAP], brSkin[BENCH_RPT_CAP],
             brWorld[BENCH_RPT_CAP], brHud[BENCH_RPT_CAP], brSwap[BENCH_RPT_CAP];
static int brN = 0, brStride = 1, brSkip = 0;

static int brCmp(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}
static float brPct(float *sorted, int n, float q)
{
    if (n <= 0) return 0.0f;
    int idx = (int)((float)(n - 1) * q + 0.5f);
    return sorted[idx];
}

#include "stadium.c"
#include "sfx.c"
#include "pad.c"

/* ------------------------------------------------------------------------ */
static int findBone(const char *name)
{
    for (int i = 0; i < MODEL_BONECOUNT(model); i++)
        if (strcmp(MODEL_BONES(model)[i].name, name) == 0) return i;
    return -1;
}

static int poseOverride = -1;   /* anims[] index, or -1 to use the clip enum */
static ModelAnimation *animFor(int clip)
{
    if (poseOverride >= 0) return &anims[poseOverride];
    if (clip >= C_LEFT_KICK_0 && clip <= C_RISE) return &leftKick[clip - C_LEFT_KICK_0];
    return &anims[clipIdx[clip]];
}
static Transform *clipPose(int clip, float t)
{
    ModelAnimation *a = animFor(clip);
    int n = ANIM_FRAMES(*a);
    int f = (int)(t * ANIM_FPS);
    if (f < 0) f = 0;
    if (f >= n) f = n - 1;
    return ANIM_POSES(*a)[f];
}

static float clipLen(int clip)
{
    int n = ANIM_FRAMES(*animFor(clip));
    if (n <= 1) return 1.0f / ANIM_FPS;
    return (float)(n - 1) / ANIM_FPS;   /* raylib bakes keyframes at ANIM_FPS; the last frame is the clip end */
}

/* Reverse only an observed backwards forward-jog cycle. Simulation and
 * matcher clocks still progress forwards; map them to the clip here. */
static float clipPlaybackTime(int clip, float t)
{
    if (clip == C_JOG && reverseJog && poseOverride < 0) {
        float len = clipLen(clip), p = fmodf(t, len);
        if (p < 0) p += len;
        return fmodf(len - p, len);
    }
    return t;
}

#if RAYLIB_VERSION_MAJOR < 6
/* Pose at a time in seconds, interpolated between baked frames so a sparse cycle does not step.
 * raylib 6 does this inside UpdateModelAnimation (float frame). */
static void sampleClip(int clip, float t, Transform *out)
{
    ModelAnimation *a = animFor(clip);
    int n = ANIM_FRAMES(*a);
    int nb = MODEL_BONECOUNT(model);
    float frame, w;
    int i0, i1;
    Transform *A, *B;
    if (n <= 0) return;
    frame = clipPlaybackTime(clip, t) * ANIM_FPS;
    if (frame < 0.0f) frame = 0.0f;
    if (frame > (float)(n - 1)) frame = (float)(n - 1);
    i0 = (int)frame;
    i1 = i0 + 1 < n ? i0 + 1 : i0;
    w = frame - (float)i0;
    A = ANIM_POSES(*a)[i0];
    if (w < 0.001f || i1 == i0) { memcpy(out, A, sizeof(Transform) * (size_t)nb); return; }
    B = ANIM_POSES(*a)[i1];
    for (int b = 0; b < nb; b++) {
        out[b].translation = Vector3Lerp(A[b].translation, B[b].translation, w);
        out[b].rotation = QuaternionSlerp(A[b].rotation, B[b].rotation, w);
        out[b].scale = Vector3Lerp(A[b].scale, B[b].scale, w);
    }
}
#endif

#if RAYLIB_VERSION_MAJOR >= 6
static float clipFrame(int clip, float t)
{
    int n = ANIM_FRAMES(*animFor(clip));
    float f = clipPlaybackTime(clip, t) * ANIM_FPS;
    if (f < 0.0f) f = 0.0f;
    if (n > 1 && f > (float)(n - 1) - 0.001f) f = (float)(n - 1) - 0.001f;
    return f;
}
#endif

/* Bake from the actual loaded model. Its horizontal root motion is stripped,
 * so only foot pose and velocity are used; no artificial trajectory is added. */
static int motionLocomotion(int clip)
{
    return clip == C_IDLE || clip == C_JOG || clip == C_RUN || clip == C_SIDESTEP || clip == C_RUN_BALL ||
           (clip == C_MZ_BACKPEDAL && C_MZ_BACKPEDAL < C_COUNT);
}
/* The standing clip has one foot turned out to the side, and everything that stands or runs him takes its feet from it: bring
 * them round to where a man's feet point, a little outwards. */
#define STAND_TOE_OUT 0.38f
#define RUN_TOE_OUT 0.09f
static int boneUnder(int b, int anc);
static float footHeading(const Transform *pose, int foot, int toe)
{
    return atan2f(pose[toe].translation.x - pose[foot].translation.x, pose[toe].translation.z - pose[foot].translation.z);
}
static void standFeetForward(void)
{
    int side, b, nb = MODEL_BONECOUNT(model);
    if (clipIdx[C_IDLE] < 0) return;
    for (side = 0; side < 2; side++) {
        int foot = findBone(side ? "foot_r" : "foot_l"), toe = findBone(side ? "ball_r" : "ball_l");
        ModelAnimation *a = &anims[clipIdx[C_IDLE]];
        if (foot < 0 || toe < 0) continue;
        for (int f = 0; f < ANIM_FRAMES(*a); f++) {
            Transform *pose = ANIM_POSES(*a)[f];
            float is = footHeading(pose, foot, toe), want = side ? Clamp(is, -STAND_TOE_OUT, 0.0f) : Clamp(is, 0.0f, STAND_TOE_OUT);
            Quaternion turn = QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, want - is);
            Vector3 at = pose[foot].translation;
            for (b = 0; b < nb; b++) {
                if (!boneUnder(b, foot)) continue;
                pose[b].translation = Vector3Add(at, Vector3RotateByQuaternion(Vector3Subtract(pose[b].translation, at), turn));
                pose[b].rotation = QuaternionNormalize(QuaternionMultiply(turn, pose[b].rotation));
            }
        }
    }
}

/* Detect direction only for the forward-jog slot, not for idle, sidestepping,
 * actions or arbitrary backwards clips. Ambiguous data is left untouched. */
static void detectJogDirection(void)
{
    standFeetForward();
    ModelAnimation *a; float *left, *right; int n, direction;
    reverseJog = 0;
    if (clipIdx[C_JOG] < 0 || boneFootL < 0 || boneFootR < 0) return;
    a = animFor(C_JOG); n = ANIM_FRAMES(*a) - 1;
    if (n < 8 || n > 1000000) return;
    left = malloc((size_t)n * 2 * sizeof(float)); right = malloc((size_t)n * 2 * sizeof(float));
    if (!left || !right) { free(left); free(right); return; }
    for (int f = 0; f < n; ++f) {
        Transform *p = ANIM_POSES(*a)[f];
        if (!p) { free(left); free(right); return; }
        left[2*f] = p[boneFootL].translation.y; left[2*f+1] = p[boneFootL].translation.z;
        right[2*f] = p[boneFootR].translation.y; right[2*f+1] = p[boneFootR].translation.z;
    }
    direction = am_gait_reverse(left, right, n);
    reverseJog = direction == 1;
    free(left); free(right);
    TraceLog(LOG_INFO, "GAME: forward jog playback %s", reverseJog ? "reversed" : direction == 0 ? "authored" : "ambiguous, authored");
}

/* Profile the clip, not a specific filename: only small, already coordinated
 * opposite-leg/arm motion is eligible for the optional presentation assist. */
static void detectJogArmProfile(void)
{
    ModelAnimation *a; int n, arms[2] = {boneArmUL, boneArmUR};
    int hands[2] = {boneHandL, boneHandR}, hips[2] = {boneThighR, boneThighL};
    int knees[2] = {boneCalfR, boneCalfL}; float *arm, *leg;
    jogArmGain[0] = jogArmGain[1] = 0;
    if (clipIdx[C_JOG] < 0 || arms[0] < 0 || arms[1] < 0 || hands[0] < 0 || hands[1] < 0 ||
        hips[0] < 0 || hips[1] < 0 || knees[0] < 0 || knees[1] < 0) return;
    a = animFor(C_JOG); n = ANIM_FRAMES(*a)-1;
    if (n < 8 || n > 1000000) return;
    arm = malloc((size_t)n * sizeof(float)); leg = malloc((size_t)n * sizeof(float));
    if (!arm || !leg) { free(arm); free(leg); return; }
    for (int side = 0; side < 2; ++side) {
        for (int f = 0; f < n; ++f) {
            Transform *p = ANIM_POSES(*a)[f];
            if (!p) { free(arm); free(leg); jogArmGain[0] = jogArmGain[1] = 0; return; }
            arm[f] = p[hands[side]].translation.z - p[arms[side]].translation.z;
            leg[f] = p[knees[side]].translation.z - p[hips[side]].translation.z;
        }
        jogArmGain[side] = am_arm_swing_profile(arm, leg, n, &jogLegCentre[side], &jogLegRadius[side]);
    }
    free(arm); free(leg);
    TraceLog(LOG_INFO, "GAME: experimental jog arm gains %.3f %.3f", jogArmGain[0], jogArmGain[1]);
}

static int motionFeatures(int clip, int frame, float out[MM_DIMS])
{
    ModelAnimation *a;
    Transform *p, *before, *after;
    int n, prev, next, bones[2] = { boneFootL, boneFootR };
    if (clip < 0 || clip >= C_COUNT || clipIdx[clip] < 0 || boneFootL < 0 || boneFootR < 0) return 0;
    a = animFor(clip); n = ANIM_FRAMES(*a) - 1;
    if (n < 3) return 0;
    if (motionLocomotion(clip)) {
        frame = ((frame % n) + n) % n;
        if (clip == C_JOG && reverseJog) {
            frame = (n - frame) % n; prev = (frame + 1) % n; next = (frame + n - 1) % n;
        } else { prev = (frame + n - 1) % n; next = (frame + 1) % n; }
    } else {
        if (frame < 0) frame = 0;
        if (frame > n) frame = n;
        prev = frame > 0 ? frame - 1 : frame;
        next = frame < n ? frame + 1 : frame;
    }
    p = ANIM_POSES(*a)[frame]; before = ANIM_POSES(*a)[prev]; after = ANIM_POSES(*a)[next];
    if (!p || !before || !after) return 0;
    for (int side = 0; side < 2; ++side) {
        int b = bones[side];
        out[side * 2] = p[b].translation.x;
        out[side * 2 + 1] = p[b].translation.z;
        out[4 + side * 2] = (after[b].translation.x - before[b].translation.x) * ANIM_FPS * 0.5f;
        out[5 + side * 2] = (after[b].translation.z - before[b].translation.z) * ANIM_FPS * 0.5f;
    }
    return 1;
}

static const int motionClips[] = { C_IDLE, C_JOG, C_RUN, C_SIDESTEP, C_RUN_BALL };
static const int extraMotionClips[] = { C_MZ_SPRINT, C_MZ_CARRY, C_MZ_SIDESTEP, C_MZ_STOP, C_MZ_CHANGE_DIR, C_MZ_BACKPEDAL };
#define MOTION_RAYLIB_VERSION ((RAYLIB_VERSION_MAJOR << 16) | (RAYLIB_VERSION_MINOR << 8) | RAYLIB_VERSION_PATCH)

static int motionFeaturesFull(int clip, int frame, float out[AM_DIMENSIONS])
{
    ModelAnimation *a;
    int n;
    float u;
    if (!motionFeatures(clip, frame, out)) return 0;
    a = animFor(clip);
    n = ANIM_FRAMES(*a) - 1;
    u = n > 0 ? (float)frame / (float)n : 0.0f;
    gaelic_fill_authored_trajectory(CLIP_NAMES[clip], u, out + MM_DIMS);
    return 1;
}

/* Reject structurally valid but incompatible row layouts before they can be used. */
static int motionCacheMatchesModel(void)
{
    int row = 0;
    for (unsigned i = 0; i < sizeof(motionClips)/sizeof(motionClips[0]); ++i) {
        int clip = motionClips[i], n = ANIM_FRAMES(*animFor(clip)) - 1;
        if (n < 3) return 0;
        for (int frame = 0; frame < n; frame += 3) {
            if (row >= motionDb.count || motionDb.rows[row].clip != clip ||
                fabsf(motionDb.rows[row].time - frame / ANIM_FPS) > 1e-5f) return 0;
            ++row;
        }
    }
    if (useMeshy) {
        for (unsigned i = 0; i < sizeof(extraMotionClips)/sizeof(extraMotionClips[0]); ++i) {
            int clip = extraMotionClips[i];
            if (clipIdx[clip] < 0) continue;
            int n = ANIM_FRAMES(*animFor(clip)) - 1;
            if (n < 3) continue;
            for (int frame = 0; frame < n; frame += 3) {
                if (row >= motionDb.count || motionDb.rows[row].clip != clip ||
                    fabsf(motionDb.rows[row].time - frame / ANIM_FPS) > 1e-5f) return 0;
                ++row;
            }
        }
    }
    if (row != motionDb.count) return 0;
    row = 0;
    for (unsigned i = 0; i < sizeof(motionActions)/sizeof(motionActions[0]); ++i) {
        GAActionMeta *m = &actionMeta[motionActions[i]];
        if (!m->action) continue;
        for (int frame = (int)ceilf(m->start * ANIM_FPS); frame / ANIM_FPS < m->contact; frame += 3) {
            const AMRow *r;
            float time = frame / ANIM_FPS;
            if (row >= actionDb.count) return 0;
            r = &actionDb.rows[row++];
            if (r->clip != m->clip || r->action != m->action || r->category != m->limb ||
                r->ball != GA_BALL_CARRIED || fabsf(r->time-time) > 1e-5f ||
                fabsf(r->feature[23] - (m->contact-time)) > 1e-5f) return 0;
        }
    }
    return row == actionDb.count;
}

static void buildMotionDatabase(const char *cachePath)
{
    int authoredTrajRows = 0;
    mm_init(&motionDb); ga_action_db_init(&actionDb); motionReady = 0; actionReady = 0; actionCacheLoaded = 0;
    if (!motionMatching || boneFootL < 0 || boneFootR < 0) return;
    if (cachePath && mm_cache_load(cachePath, playerGlb, MOTION_RAYLIB_VERSION, &motionDb, &actionDb) && motionCacheMatchesModel()) {
        mm_set_trajectory_matching(&motionDb, trajectoryMatch);
        motionReady = 1; actionReady = actionDb.ready; actionCacheLoaded = 1;
        TraceLog(LOG_INFO, "GAME: loaded motion cache (%d frames, trajectory=%s)",
                 motionDb.count, trajectoryMatch ? "on" : "off");
        return;
    }
    if (cachePath) TraceLog(LOG_WARNING, "GAME: motion cache missing or incompatible; sampling model");
    mm_init(&motionDb);
    mm_set_trajectory_matching(&motionDb, trajectoryMatch);
    for (unsigned i = 0; i < sizeof(motionClips)/sizeof(motionClips[0]); ++i) {
        int clip = motionClips[i], n = ANIM_FRAMES(*animFor(clip)) - 1;
        if (n < 3) { TraceLog(LOG_WARNING, "GAME: short motion clip; using original selector"); return; }
        for (int frame = 0; frame < n; frame += 3) {
            float full[AM_DIMENSIONS];
            if (!motionFeaturesFull(clip, frame, full) || !mm_add_trajectory(&motionDb, clip, frame / ANIM_FPS, full)) {
                TraceLog(LOG_WARNING, "GAME: invalid motion poses; using original selector"); return;
            }
        }
    }
    if (useMeshy) {
        for (unsigned i = 0; i < sizeof(extraMotionClips)/sizeof(extraMotionClips[0]); ++i) {
            int clip = extraMotionClips[i];
            if (clipIdx[clip] < 0) continue;
            int n = ANIM_FRAMES(*animFor(clip)) - 1;
            if (n < 3) continue;
            for (int frame = 0; frame < n; frame += 3) {
                float full[AM_DIMENSIONS];
                if (!motionFeaturesFull(clip, frame, full) || !mm_add_trajectory(&motionDb, clip, frame / ANIM_FPS, full)) {
                    TraceLog(LOG_WARNING, "GAME: invalid authored-trajectory motion poses; skipping %s", CLIP_NAMES[clip]);
                    break;
                }
                ++authoredTrajRows;
            }
        }
    }
    motionReady = mm_finalize(&motionDb);
    /* #831: shared learned matcher. Default DATABASE keeps legacy behaviour;
     * learned/hybrid load the model and fall back to database if absent. */
    {
        const char *mp = matchModelPath ? matchModelPath : "../shared/arena_motion/models/gait_v1.amlm";
        static const char *const modeNames[3] = { "database", "learned", "hybrid" };
        if (matchMode != AM_MATCH_DATABASE) {
            matchModelLoaded = am_match_load(mp, &matchModel);
            if (!matchModelLoaded)
                TraceLog(LOG_WARNING, "GAME: match model missing/refused (%s); %s matching falls back to database",
                         mp, modeNames[matchMode]);
        }
        mm_matcher(matchModelLoaded ? &matchModel : NULL, matchMode);
        ga_action_matcher(matchModelLoaded ? &matchModel : NULL, matchMode);
        if (matchMode != AM_MATCH_DATABASE)
            TraceLog(LOG_INFO, "GAME: motion matching mode %s%s", modeNames[matchMode],
                     matchModelLoaded ? "" : " (database fallback)");
    }
    /* #831: shared learned tactical scorer. Default RULE keeps legacy
     * behaviour; learned/hybrid use the gate-accepted model (models/acceptance.json,
     * owner decision on the 16-seed-family evidence) and fall back to rule when
     * the sport has no accepted model or the mode is not accepted. An explicit
     * --ai-model path overrides the registry (runtime switch). */
    {
        static const char *const aiModeNames[3] = { "rule", "learned", "hybrid" };
        const char *dec = NULL;
        const char *ap = aiModelPath;
        ai_acceptance_load("../shared/sports_core/models/acceptance.json");
        dec = ai_acceptance_decision("gaelic");
        if (!ap) {
            const char *acc = ai_acceptance_model("gaelic");
            if (acc) {
                static char accPath[256];
                snprintf(accPath, sizeof accPath, "../shared/sports_core/models/%s", acc);
                ap = accPath;
            }
        }
        if (aiMode != AI_ML_MODE_RULE && !aiModelPath && !ai_acceptance_mode_ok("gaelic", aiMode)) {
            TraceLog(LOG_WARNING, "GAME: tactical AI mode %s not accepted for gaelic after gate review (%s); staying on rule",
                     aiModeNames[aiMode], dec ? dec : "no decision");
            aiMode = AI_ML_MODE_RULE;
        }
        if (aiMode != AI_ML_MODE_RULE) {
            if (!ap) {
                TraceLog(LOG_WARNING, "GAME: no accepted tactical model for gaelic (%s); staying on rule",
                         dec ? dec : "no decision");
            } else {
                aiModelLoaded = ai_ml_load(ap, &aiModel);
                if (!aiModelLoaded)
                    TraceLog(LOG_WARNING, "GAME: AI model missing/refused (%s); %s tactical AI falls back to rule",
                             ap, aiModeNames[aiMode]);
            }
        }
        ga_ai_matcher(aiModelLoaded ? &aiModel : NULL, aiMode);
        if (aiMode != AI_ML_MODE_RULE)
            TraceLog(LOG_INFO, "GAME: tactical AI mode %s%s (model %s)", aiModeNames[aiMode],
                     aiModelLoaded ? "" : " (rule fallback)", ap ? ap : "none accepted");
    }
    if (motionReady) TraceLog(LOG_INFO, "GAME: pose matching ready (%d frames, authored_traj=%d, trajectory=%s)",
                              motionDb.count, authoredTrajRows, trajectoryMatch ? "on" : "off");
}

/* Choose an entry frame of the already-legal gait on transition. */
static void matchGaitTransition(AnimState *s, int clip, float *time)
{
    float f[MM_DIMS], full[AM_DIMENSIONS]; int row;
    if (!motionReady || clip == s->clip || !motionLocomotion(clip) || !motionLocomotion(s->clip)) return;
    if (!motionFeatures(s->clip, (int)(s->t * ANIM_FPS), f)) return;
    if (trajectoryMatch) {
        float vx = isfinite(s->localVx) ? s->localVx : 0.0f;
        float vz = isfinite(s->localVz) ? s->localVz : 0.0f;
        float dvx = isfinite(s->desiredVx) ? s->desiredVx : 0.0f;
        float dvz = isfinite(s->desiredVz) ? s->desiredVz : 0.0f;
        float yr = isfinite(s->signedTurnRate) ? s->signedTurnRate : 0.0f;
        if (!am_build_features(full, f, vx, vz, yr, dvx, dvz, yr, AM_NO_CONTACT)) return;
        row = mm_search_trajectory(&motionDb, clip, full);
    } else {
        row = mm_search(&motionDb, clip, f);
    }
    if (row < 0) return;
    *time = motionDb.rows[row].time;
    s->runPhase = *time;
}

/* Estimate a presentation contact moment inside an action segment from bones:
 * kicks - fastest qualifying foot, passes - highest hand, hook - hand furthest
 * from pelvis, head hit - head furthest forward. These are proxies, not proof
 * of ball contact; the rules use canonical simulation deadlines. */
static void detectContacts(void)
{
    const float df = 1.0f / ANIM_FPS;
    for (int a = 1; a < GAME_ACT_COUNT; a++) {
        ActionClip *ac = &ACTION_CLIPS[a];
        float best = -1.0f, bestT = ac->start;
        float fallbackBest = -1.0f, fallbackT = ac->start;
        int bestBone = boneFootR, fallbackBone = boneFootR;
        int isKick = a == GAME_ACT_KICK || a == GAME_ACT_FREE_KICK ||
                     a == GAME_ACT_KICKOUT || a == GAME_ACT_GROUND_KICK;
        float maxY = a == GAME_ACT_GROUND_KICK ? 0.50f : 0.82f;
        if (!ac->contactBy) continue;
        for (float t = ac->start; t <= ac->end - df; t += df) {
            Transform *p = clipPose(ac->clip, t), *q = clipPose(ac->clip, t + df);
            int cands[2];
            if (ac->contactBy == 1) { cands[0] = boneFootL; cands[1] = boneFootR; }
            else if (ac->contactBy == 4) { cands[0] = cands[1] = boneHead; }
            else { cands[0] = boneHandL; cands[1] = boneHandR; }
            for (int k = 0; k < 2; k++) {
                Vector3 b = p[cands[k]].translation, pel = p[bonePelvis].translation;
                float v;
                if (ac->contactBy == 1) v = Vector3Distance(b, q[cands[k]].translation) / df;
                else if (ac->contactBy == 2) v = b.y;
                else v = sqrtf((b.x - pel.x) * (b.x - pel.x) + (b.z - pel.z) * (b.z - pel.z));
                if (v > fallbackBest) { fallbackBest = v; fallbackT = t; fallbackBone = cands[k]; }
                if (isKick && (b.z - pel.z <= 0.08f || b.y > maxY)) continue;
                if (v > best) { best = v; bestT = t; bestBone = cands[k]; }
            }
        }
        if (best < 0.0f) { best = fallbackBest; bestT = fallbackT; bestBone = fallbackBone; }
        actionContactClip[a] = ac->contactBy == 2 ? bestT - 2.0f / ANIM_FPS : bestT;
        actionFoot[a] = bestBone;
        actionContactPos[a] = clipPose(ac->clip, actionContactClip[a])[bestBone].translation;
        TraceLog(LOG_INFO, "GAME: action %d clip '%s' contact at %.2fs (bone %s, metric %.2f)", a,
                 CLIP_NAMES[ac->clip], actionContactClip[a], MODEL_BONES(model)[bestBone].name, best);
    }
    game_apply_canonical_action_timing();
    for (int a = 1; a < GAME_ACT_COUNT; a++) {
        ActionClip *ac = &ACTION_CLIPS[a];
        if (!ac->contactBy) game_set_action_timing(a, 0.0f, (ac->end - ac->start) / ac->rate);
    }
}

/* Build action-only entry rows. The detection above supplies the presentation
 * clip contact and limb; simulation deadlines remain canonical in game.c. */
static void initActionMetadata(void)
{
    memset(actionMeta, 0, sizeof actionMeta);
    for (unsigned i = 0; i < sizeof(motionActions)/sizeof(motionActions[0]); ++i) {
        int a = motionActions[i], bone = actionFoot[a]; ActionClip *ac = &ACTION_CLIPS[a];
        GAActionMeta *m = &actionMeta[a];
        int limb = bone == boneFootL ? GA_LIMB_FOOT_L : bone == boneFootR ? GA_LIMB_FOOT_R :
                   bone == boneHandL ? GA_LIMB_HAND_L : bone == boneHandR ? GA_LIMB_HAND_R : 0;
        if (!limb || bone < 0 || (a == GAME_ACT_SOLO && limb > GA_LIMB_FOOT_R) ||
            (a == GAME_ACT_HANDPASS && limb < GA_LIMB_HAND_L)) continue;
        m->action = a; m->clip = ac->clip; m->limb = limb;
        m->start = ac->start; m->end = fminf(ac->end, clipLen(ac->clip));
        m->contact = actionContactClip[a]; m->rate = ac->rate;
        if (m->contact <= m->start || m->contact > m->end) memset(m, 0, sizeof *m);
    }
}

static void buildActionDatabase(void)
{
    ga_action_db_init(&actionDb); actionReady = 0;
    if (!motionMatching || boneFootL < 0 || boneFootR < 0) return;
    for (unsigned i = 0; i < sizeof(motionActions)/sizeof(motionActions[0]); ++i) {
        GAActionMeta *m = &actionMeta[motionActions[i]];
        if (!m->action) continue;
        for (int frame = (int)ceilf(m->start * ANIM_FPS); frame / ANIM_FPS < m->contact; frame += 3) {
            float f[8];
            if (!motionFeatures(m->clip, frame, f) || !ga_action_add(&actionDb, m, frame / ANIM_FPS, f)) {
                TraceLog(LOG_WARNING, "GAME: invalid action poses; action matching disabled");
                ga_action_db_init(&actionDb); return;
            }
        }
    }
    actionReady = am_finalize(&actionDb);
    if (actionReady) TraceLog(LOG_INFO, "GAME: action matching ready (%d entries)", actionDb.count);
}

static void matchAction(AnimState *s, const GamePlayer *p, int carrying, int *clip, float *time)
{
    int act = p->action;
    int fresh = act != s->lastAction || p->action_time + .0001f < s->lastActionTime;
    int is_matched = (act == GAME_ACT_HANDPASS || act == GAME_ACT_SOLO ||
                      act == GAME_ACT_KICK || act == GAME_ACT_FREE_KICK ||
                      act == GAME_ACT_KICKOUT || act == GAME_ACT_GROUND_KICK);
    if (fresh) memset(&s->matchedAction, 0, sizeof s->matchedAction);
    if (fresh && actionReady && carrying && is_matched &&
        actionMeta[act].clip == ACTION_CLIPS[act].clip &&
        (act != GAME_ACT_KICK || (*clip == ACTION_CLIPS[act].clip && p->release_speed >= KICK_SHORT)) &&
        (act != GAME_ACT_HANDPASS || !p->action_released)) {
        float feet[8], fallback[8];
        if (motionFeatures(s->clip, (int)(s->t * ANIM_FPS), feet) &&
            motionFeatures(*clip, (int)(*time * ANIM_FPS), fallback))
            ga_action_begin(&s->matchedAction, &actionDb, &actionMeta[act], p->action_time,
                            game_action_contact(act), feet, fallback);
    }
    /* If possession is lost before contact, discard the presentation plan.
     * A handpass after release keeps its already-selected follow-through. */
    if (s->matchedAction.active && !carrying && p->action_time < s->matchedAction.deadline)
        memset(&s->matchedAction, 0, sizeof s->matchedAction);
    if (s->matchedAction.active && s->matchedAction.action == act &&
        ga_action_time(&s->matchedAction, p->action_time, time)) *clip = s->matchedAction.clip;
    s->lastAction = act; s->lastActionTime = p->action_time;
}

/* Keep low-speed jogging close to the captured pose, allowing extra stride
 * only as speed rises. Gameplay movement is not modified. */
static float msStrideScaleMax = GA_LEG_MAX_STRIDE_SCALE, msStrideSpeedMin = 1.0f, msStrideSpeedRef = 6.0f;
static float strideLimit(float speed)
{
    /* Curve parameters come from the #829 motion sidecar when present; the
     * compiled-in values are today's GA_LEG_MAX_STRIDE_SCALE fallback. */
    return 1.0f + (msStrideScaleMax - 1.0f) *
           Clamp((speed - msStrideSpeedMin) / msStrideSpeedRef, 0.0f, 1.0f);
}

/* Shared cadence for the active locomotion clip and the outgoing clip during
 * a cross-fade. Continuing the outgoing cycle avoids freezing its arms and
 * legs for up to 0.4 seconds whenever movement state changes. */
/* #1045: measured per-loop foot travel (m) of the shipped locomotion clips,
 * FK-measured from the GLB by shared/arena_motion/locomotion_audit.py
 * (root-relative forward range x steps/loop). 0 = unmeasured (no cap). */
static float locoCycleDist(int clip)
{
    if (clip == C_JOG) return 1.44f;
    if (clip == C_RUN) return 2.08f;
    if (clip == C_RUN_BALL) return 1.65f;
    if (clip == C_SIDESTEP) return 1.96f;
    if (clip == C_MZ_BACKPEDAL) return 0.7728f;
    return 0.0f;
}
static float locomotionRate(const AnimState *s, int clip)
{
    float prefer;
    int turning;
    if (clip == C_IDLE) return .35f;
    turning = s->turnRate > 2.0f && s->speed > .9f && s->speed < 6.2f;
    prefer = clip == C_JOG ? Clamp(1.05f + .16f * s->speed, 1.05f, 2.15f)
                           : Clamp(.90f + .13f * s->speed, .90f, 2.15f);
    if (s->accel > 2.2f) prefer = fminf(prefer * 1.08f, 2.3f);
    if (s->accel < -2.2f) prefer *= .84f;
    if (turning) prefer = fminf(prefer * 1.06f, 2.3f);
    {   /* #1045: never cycle faster than the clip's authored ground speed:
         * faster playback is backward skating, not speed (measured by
         * locomotion_audit.py). The floor keeps slow gait alive. */
        float cd = locoCycleDist(clip);
        if (cd > 0.01f && s->speed > 0.05f)
            prefer = fminf(prefer, fmaxf(s->speed / cd, 0.45f));
    }
    return Clamp(prefer * clipLen(clip), .30f, 1.70f);
}
static void advancePreviousLocomotion(AnimState *s, int clip, float dt)
{
    if (s->blend < 1.0f && !s->useBounce && motionLocomotion(s->prevClip) && motionLocomotion(clip))
        s->prevT = am_loop_advance(s->prevT, dt, locomotionRate(s, s->prevClip), clipLen(s->prevClip));
}

/* Clip time that matches a point of the running cycle: find where the clip's left foot lands. */
static float gaitClipTime(int clip, float phase)
{
    static float landing[C_COUNT];      /* 0 not looked at, else time + 1 */
    float len = clipLen(clip);
    if (landing[clip] == 0.0f && boneToeL >= 0) {
        float low = 1e9f, t, before = 1e9f;
        int pass;
        for (t = 0.0f; t < len; t += 1.0f / 60.0f) low = fminf(low, clipPose(clip, t)[boneToeL].translation.y);
        landing[clip] = 1.0f;
        before = clipPose(clip, len - 0.02f)[boneToeL].translation.y;
        for (pass = 0, t = 0.0f; t < len; t += 1.0f / 60.0f, ++pass) {
            float y = clipPose(clip, t)[boneToeL].translation.y;
            if (y < low + 0.025f && before >= low + 0.025f) { landing[clip] = 1.0f + t; break; }
            before = y;
        }
        (void)pass;
    }
    return fmodf(landing[clip] - 1.0f + phase * len, len);
}

static int worryingHeldMan(const GamePlayer *p, int team)
{
    const GamePlayer *c;
    if (game.ball_team != 1 - team || game.ball_player < 0) return 0;
    c = &game.players[1 - team][game.ball_player];
    return c->held_time > 0.0f && (c->x - p->x) * (c->x - p->x) + (c->z - p->z) * (c->z - p->z) < 1.7f * 1.7f;
}

/* How much he is in on a ball being fought for on the ground: 0 none, 1 over it. */
static float fightingForIt(const GamePlayer *p)
{
    float dx = p->x - game.ball.x, dz = p->z - game.ball.z;
    if (game.scramble_time <= 0.0f || !game.scramble_held || p->off || p->action != GAME_ACT_NONE) return 0.0f;     /* with nobody down on it liftBody() has them */
    return 1.0f - am_smoothstep((sqrtf(dx * dx + dz * dz) - 0.95f) / 0.35f);
}

/* ---- choose clip for a player from the game state ---------------------- */
/* Which kick this is: how far it goes, and for a shot which side of the posts he is on. One man in four is
 * left-footed. *left is set when the mirrored clip plays. */
static int kickTakeFor(int team, int idx, const GamePlayer *p, int *left)
{
    static int review = -1;
    int foot = game_left_footed(idx), take = KICK_RUN;
    float dir = team == 0 ? 1.0f : -1.0f, ahead = team == 0 ? GAME_PITCH_LENGTH - p->x : p->x, side, wide;
    if (review < 0) review = getenv("GF_KICK_REVIEW") != NULL || getenv("GF_KICK_ONE") != NULL;
    *left = 0;
    if (!useMeshy || review || lowKickReview || kickShiftReview || kickMeshyTake() || p->release_speed < 1.0f) return KICK_RUN;
    side = (p->z - HW) * dir * (foot ? -1.0f : 1.0f);          /* metres to his kicking-foot side of the posts */
    wide = p->release_dx * dir > 0.2f ? fabsf(p->z + p->release_dz / fabsf(p->release_dx) * ahead - HW) : 99.0f;
    if (ahead < 48.0f && wide < 7.0f && p->release_speed > 14.0f)
        take = side > 7.0f ? KICK_HOOK : side < -9.0f ? KICK_OUTSIDE : KICK_SHOT;
    else if (p->release_speed < KICK_SHORT) take = KICK_JAB;
    else if (p->release_speed > KICK_FAR) take = KICK_LONG;
    /* the everyday kick was captured on the run: from a stand its standing foot would skate */
    if (take == KICK_RUN && p->vel_x * p->vel_x + p->vel_z * p->vel_z < 1.0f) take = KICK_SHOT;
    if (clipIdx[KICK_CLIPS[take].clip] < 0) take = KICK_RUN;
    *left = foot && clipIdx[KICK_CLIPS[take].left] >= 0;
    return take;
}

/* ---- Taking a free out of the hands (drawing only). He stands off the ball at an angle with it at his chest,
 * looks at the posts, runs on to it and swings through: a right-footed man from his left, a left-footed one from
 * his right. The whole of the captured kick is played at its own pace, timed back from the moment of contact. */
#define FREE_BACK ARENA_FREE_BACK              /* metres off the ball */
#define FREE_BACK_PLAYED 1.1f       /* when a person is kicking nobody knows when he will */
#define FREE_ANGLE ARENA_FREE_ANGLE            /* radians to the side of straight back */
#define FREE_COMES_IN ARENA_FREE_COMES_IN      /* the same on his last stride: he starts further round and bends his run */
#define FREE_BEND ARENA_FREE_BEND
#define FREE_RUN_UP ARENA_FREE_RUN_UP           /* seconds from the first step to the ball */
#define GROUND_RUN_UP ARENA_GROUND_RUN_UP         /* the same for a free off the ground */
static int ballOnTheGrass(int team, int idx);
static float yawOf(float dx, float dz);
/* Some men take their frees off the ground (drawing only). Not a mark: that is kicked from where he stands. */
static int freeOnGround(int team, int idx)
{
    return useMeshy && haveModel && idx > 0 && idx % 5 == 2 && clipIdx[KICK_CLIPS[KICK_HOOK].clip] >= 0 && game.restart_pending &&
           game.restart_type == GAME_RESTART_FREE && !game.mark_play_on && game.ball_team == team && game.ball_player == idx && game_free_at_posts(&game);
}
static int groundKick(int team, int idx)
{
    int action = game.players[team][idx].action;
    if (!useMeshy || !haveModel || clipIdx[KICK_CLIPS[KICK_HOOK].clip] < 0) return 0;
    return action == GAME_ACT_KICKOUT || action == GAME_ACT_GROUND_KICK || ballOnTheGrass(team, idx) ||
           (action == GAME_ACT_FREE_KICK && as[team * GAME_TEAM_SIZE + idx].groundOn);      /* he had it on the ground */
}
/* One keeper kicks out off a tee, the other off the grass. */
#define TEE_HIGH 0.045f
static int keeperTee(int team, int idx) { return idx == 0 && team == 0; }
static int freeAction(int team, int idx)
{
    int action = game.players[team][idx].action;
    if (action == GAME_ACT_KICKOUT || action == GAME_ACT_GROUND_KICK || action == GAME_ACT_FREE_KICK) return action;
    if (!groundKick(team, idx) || game.restart_type == GAME_RESTART_FREE) return GAME_ACT_FREE_KICK;
    return game.restart_type == GAME_RESTART_KICKOUT ? GAME_ACT_KICKOUT : GAME_ACT_GROUND_KICK;
}
/* Kicks he takes from standing, with a step or two: over the sideline, and a free to a man. */
#define SIDE_RUN_UP ARENA_SIDE_RUN_UP
#define SIDE_BACK ARENA_SIDE_BACK
static int fromStanding(int team, int idx)
{
    if (!useMeshy || !haveModel || idx == 0 || clipIdx[KICK_CLIPS[KICK_LONG].clip] < 0) return 0;
    return game.restart_pending && game.ball_team == team && game.ball_player == idx && !game.shootout_active && !game.mark_play_on && !ballOnTheGrass(team, idx) &&
           (game.restart_type == GAME_RESTART_SIDELINE || (game.restart_type == GAME_RESTART_FREE && !game_free_at_posts(&game)));
}
static float runUpOf(int team, int idx) { return as[team * GAME_TEAM_SIZE + idx].sideOn ? SIDE_RUN_UP : FREE_RUN_UP; }
static int freeFromHands(int team, int idx)
{
    const GamePlayer *p = &game.players[team][idx];
    if (!useMeshy || !haveModel || idx == 0 || clipIdx[KICK_CLIPS[KICK_LONG].clip] < 0) return 0;
    if (p->action == GAME_ACT_FREE_KICK) return 1;
    if (p->action == GAME_ACT_NONE && fromStanding(team, idx)) return 1;
    return p->action == GAME_ACT_NONE && game.restart_pending && game.restart_type == GAME_RESTART_FREE &&
           game.ball_team == team && game.ball_player == idx && !ballOnTheGrass(team, idx) &&
           !(game.mark_play_on && game.mark_clock > 13.4f);     /* arm still up for the mark */
}
/* Seconds until his boot meets the ball; less than nothing once it has. */
static float freeCountdown(int team, int idx)
{
    const GamePlayer *p = &game.players[team][idx];
    int action = freeAction(team, idx);
    float contact = game_action_contact(action);
    if (p->action == action) return contact - p->action_time;
    if (action != GAME_ACT_FREE_KICK) return 9.0f;      /* he goes when the kick is called */
    return game.human_team[team] ? 9.0f : fmaxf(game_free_wait(&game) - game.restart_time, 0.0f) + contact;
}
/* The run-up comes from the big punt; the strike itself is the instep brought round the ball, which is how a free
 * is curled in at the posts from the hands. Both clips are on the same foot when one hands over to the other. */
#define FREE_STRIKE 0.34f           /* seconds before the ball */
static const KickTake *freeTake(float left)
{
    return left < FREE_STRIKE && clipIdx[KICK_CLIPS[KICK_HOOK].clip] >= 0 && clipIdx[KICK_CLIPS[KICK_HOOK].left] >= 0 ?
           &KICK_CLIPS[KICK_HOOK] : &KICK_CLIPS[KICK_LONG];
}
static int freeLeftFoot(int idx) { return game_left_footed(idx) && clipIdx[KICK_CLIPS[KICK_LONG].left] >= 0; }
/* The way he is looking: at the posts, opened a little towards the side he comes from. */
static float freeYaw(int team, int idx)
{
    const GamePlayer *p = &game.players[team][idx];
    float gx = (team == 0 ? GAME_PITCH_LENGTH : 0.0f) - p->x, gz = HW - p->z;
    if (p->action == freeAction(team, idx) && fabsf(p->release_dx) + fabsf(p->release_dz) > 0.2f) { gx = p->release_dx; gz = p->release_dz; }
    if (as[team * GAME_TEAM_SIZE + idx].sideOn && p->action != GAME_ACT_FREE_KICK) {     /* standing with it, looking up the field and in for a man */
        float up = team == 0 ? 1.0f : -1.0f, in = game.restart_type == GAME_RESTART_SIDELINE ? (game.ball.z < HW ? 0.8f : -0.8f) : 0.0f;
        return yawOf(up, in) + 0.42f * sinf(game.restart_time * 2.3f + (float)idx);
    }
    if (!as[team * GAME_TEAM_SIZE + idx].sideOn && !game.human_team[team] && as[team * GAME_TEAM_SIZE + idx].freeOn && !as[team * GAME_TEAM_SIZE + idx].groundOn && freeCountdown(team, idx) > 0.0f) {
        /* the way he is running: across at first, and round to face the posts as he gets to it */
        float left = freeCountdown(team, idx), v = powf(Clamp(left / FREE_RUN_UP, 0.0f, 1.0f), 1.25f), way = FREE_COMES_IN + FREE_BEND * v + atanf(FREE_BEND * v);
        float runs = am_smoothstep((FREE_RUN_UP - left + 0.10f) / 0.46f), open = 0.48f * am_smoothstep((left + 0.26f) / 0.40f);
        way = Lerp(Lerp(0.10f, way, runs), open, 1.0f - am_smoothstep((left - 0.12f) / 0.38f));     /* he stands looking at them; and opens up for the strike */
        return yawOf(gx, gz) - (freeLeftFoot(idx) ? -1.0f : 1.0f) * way;
    }
    /* side on to it, still open when he meets the ball, and round to the posts as the leg comes through */
    return yawOf(gx, gz) + (freeLeftFoot(idx) ? 0.48f : -0.48f) * am_smoothstep((freeCountdown(team, idx) + 0.26f) / 0.40f) -
           (freeLeftFoot(idx) ? 0.80f : -0.80f) * am_smoothstep((-freeCountdown(team, idx) - 0.02f) / 0.26f);       /* the leg takes him round */
}
/* No two men kick it quite the same. Numbers from -1 to 1 that belong to the player, not to the kick. */
typedef struct { float high, back, across, lean, arm, wide, angle, run, loose; } KickStyle;
static KickStyle kickStyle(int team, int idx)
{
    KickStyle k;
    float *v = &k.high;
    unsigned h = (unsigned)(team * 97 + idx * 31 + 11) * 2654435761u;
    for (int i = 0; i < (int)(sizeof k / sizeof *v); i++) {
        h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
        v[i] = (float)(h % 2001u) / 1000.0f - 1.0f;
    }
    return k;
}
#define GROUND_BACK ARENA_GROUND_BACK            /* metres back for a kick off the grass or a tee */
#define GROUND_BACK_FREE ARENA_GROUND_BACK_FREE       /* and for a free, a longer, slower run */
#define GROUND_WIDE ARENA_GROUND_WIDE           /* his hips pass this far to the side of the ball */
static void freeStance(AnimState *s, int team, int idx, float dt)
{
    float left = 0.0f, back = 0.0f, wx = 0.0f, wz = 0.0f, dx, dz, d, most;
    if (s->saveOn || s->blockOn > 0.0f) return;     /* keeperGoes() or blockGoes() moves him */
    s->groundOn = groundKick(team, idx);
    s->freeOn = s->groundOn || freeFromHands(team, idx);
    if (!s->groundOn) s->runOn = 0;
    if (!s->freeOn || s->groundOn) s->sideOn = 0;
    else if (game.players[team][idx].action != GAME_ACT_FREE_KICK) s->sideOn = fromStanding(team, idx);
    if (s->groundOn) {
        const GamePlayer *p = &game.players[team][idx];
        int action = freeAction(team, idx), kicking = p->action == action;
        float runs = game_action_contact(action);
        float gx = (team == 0 ? GAME_PITCH_LENGTH : 0.0f) - p->x, gz = HW - p->z, l, side = freeLeftFoot(idx) ? -1.0f : 1.0f;
        KickStyle own = kickStyle(team, idx);
        float a = side * (0.62f + 0.14f * own.angle), far = (action == GAME_ACT_KICKOUT || game.human_team[team] ? GROUND_BACK : GROUND_BACK_FREE) * (1.0f + 0.12f * own.run);
        float tx, tz;       /* where his hips are as he strikes it: beside the ball and a little behind */
        left = freeCountdown(team, idx);
        if (action == GAME_ACT_FREE_KICK && !game.human_team[team] && !kicking && left < GROUND_RUN_UP) kicking = 1;
        if (action == GAME_ACT_FREE_KICK && !game.human_team[team]) runs = GROUND_RUN_UP;
        if (p->action == action && fabsf(p->release_dx) + fabsf(p->release_dz) > 0.2f) { gx = p->release_dx; gz = p->release_dz; }
        l = fmaxf(sqrtf(gx * gx + gz * gz), 0.1f);
        gx /= l; gz /= l;
        tx = gz * GROUND_WIDE * side - gx * 0.18f;
        tz = -gx * GROUND_WIDE * side - gz * 0.18f;
        if (!kicking) {
            s->runOn = 0;
            wx = tx - (gx * cosf(a) - gz * sinf(a)) * far;
            wz = tz - (gx * sinf(a) + gz * cosf(a)) * far;
        } else {
            if (!s->runOn) { s->runOn = 1; s->runX = s->freeX; s->runZ = s->freeZ; }
            if (left > 0.0f) {
                float u = runs == GROUND_RUN_UP ? 1.0f - powf(1.0f - Clamp(left / runs, 0.0f, 1.0f), 1.35f)      /* leans into it, and builds */
                                                : powf(Clamp(left / runs, 0.0f, 1.0f), 1.12f);
                s->freeX = tx + (s->runX - tx) * u;
                s->freeZ = tz + (s->runZ - tz) * u;
            } else {        /* and on through it */
                float on = (action == GAME_ACT_KICKOUT ? 1.15f : 0.85f) * sinf(Clamp(-left / 0.60f, 0.0f, 1.0f) * PI * 0.5f);
                s->freeX = tx + gx * on;
                s->freeZ = tz + gz * on;
            }
            return;
        }
    } else if (s->sideOn) {
        const GamePlayer *p = &game.players[team][idx];
        float run = game.human_team[team] ? game_action_contact(GAME_ACT_FREE_KICK) : SIDE_RUN_UP;
        left = freeCountdown(team, idx);
        back = SIDE_BACK * powf(Clamp(left / run, 0.0f, 1.0f), 1.15f);
        if (left > 0.0f) {      /* off the pitch behind the line, or behind the ball for a free */
            if (fabsf(game.ball.z - HW) > HW) wz = game.ball.z < HW ? -back : back;
            else wx = team == 0 ? -back : back;
        } else {
            float on = 0.80f * am_smoothstep(-left / 0.60f), l = fmaxf(hypotf(p->release_dx, p->release_dz), 0.1f);
            wx = p->release_dx / l * on;
            wz = p->release_dz / l * on;
        }
        if (left < run && hypotf(s->freeX, s->freeZ) > back * 0.6f) { s->freeX = wx; s->freeZ = wz; return; }
    } else if (s->freeOn) {
        const GamePlayer *p = &game.players[team][idx];
        float gx = (team == 0 ? GAME_PITCH_LENGTH : 0.0f) - p->x, gz = HW - p->z, l = fmaxf(sqrtf(gx * gx + gz * gz), 0.1f);
        KickStyle own = kickStyle(team, idx);
        float a = (freeLeftFoot(idx) ? -1.0f : 1.0f) * (FREE_ANGLE + 0.12f * own.angle), ux, uz;
        int person = game.human_team[team];
        left = freeCountdown(team, idx);
        back = left > 0.0f ? (person ? FREE_BACK_PLAYED : FREE_BACK * (1.0f + 0.12f * own.run)) *
                             powf(Clamp(left / (person ? game_action_contact(GAME_ACT_FREE_KICK) : FREE_RUN_UP), 0.0f, 1.0f), 1.25f) : 0.0f;
        if (!person) a = (freeLeftFoot(idx) ? -1.0f : 1.0f) * (FREE_COMES_IN + 0.10f * own.angle + FREE_BEND * powf(Clamp(left / FREE_RUN_UP, 0.0f, 1.0f), 1.25f));
        gx /= l; gz /= l;
        ux = gx * cosf(a) - gz * sinf(a);
        uz = gx * sinf(a) + gz * cosf(a);
        wx = -ux * back;
        wz = -uz * back;
        if (left < 0.0f) { float on = 0.95f * am_smoothstep(-left / 0.60f); wx = gx * on; wz = gz * on; }    /* carried on by the kick */
        if (left < FREE_RUN_UP && hypotf(s->freeX, s->freeZ) > back * 0.6f) { s->freeX = wx; s->freeZ = wz; return; }
    }
    /* he walks back to his mark, and drifts back into play afterwards */
    dx = wx - s->freeX; dz = wz - s->freeZ;
    d = sqrtf(dx * dx + dz * dz);
    most = (s->groundOn ? 3.4f : s->freeOn ? 2.9f : 1.6f) * dt;
    if (d <= most || dt <= 0.0f) { s->freeX = wx; s->freeZ = wz; }
    else { s->freeX += dx / d * most; s->freeZ += dz / d * most; }
}
/* ---- A save -----------------------------------------------------------------------------------------------
 * The rules settle a save at the instant the ball reaches the goalkeeper. A man has to be on his way before that, so
 * the drawing reads the shot as he does: a tall set, then across with his feet and both hands to it, up off the
 * grass for a high one, down behind a low one, and full length for one he cannot step to. */
enum { SAVE_NONE, SAVE_STAND, SAVE_HIGH, SAVE_LOW, SAVE_DIVE_LOW, SAVE_DIVE_HIGH };
#define SAVE_FRONT 0.42f            /* he takes it this far out in front */
static int saveDives(const AnimState *s) { return s->saveOn >= SAVE_DIVE_LOW; }
#define SAVE_LENGTH 1.26f           /* the rules keep him busy this long after it */
static int saveDiveClip(const AnimState *s)
{
    return s->saveOn == SAVE_DIVE_HIGH ? (s->saveSide > 0 ? C_DIVE_OTHER : C_DIVE_HIGH) : s->saveSide > 0 ? C_DIVE_SAVE : C_SAVE_OTHER;
}
/* The moment in the dive when his hands are stretched out at the height of the ball. */
static float saveDiveAt(const AnimState *s, float high)
{
    float from = s->saveOn == SAVE_DIVE_HIGH ? 0.26f : 1.02f, to = s->saveOn == SAVE_DIVE_HIGH ? 0.56f : 1.26f, best = from, least = 1e9f;
    for (float t = from; t <= to; t += 0.02f) {
        const Transform *at = clipPose(saveDiveClip(s), t);
        Vector3 hands = Vector3Lerp(at[boneHandL].translation, at[boneHandR].translation, 0.5f);
        float off = fabsf(hands.y - high) - 0.25f * fabsf(hands.x);
        if (off < least) { least = off; best = t; }
    }
    return best;
}
static void saveClip(const AnimState *s, int *clip, float *t)
{
    float T = s->saveT;
    int down = s->saveSide > 0 ? C_DIVE_SAVE : C_SAVE_OTHER;
    if (!saveDives(s)) { *clip = C_IDLE; *t = 0.4f; return; }
    if (T > 0.50f) { *clip = down; *t = fminf(2.00f + (T - 0.50f) * 1.75f, 3.35f); return; }        /* and up again */
    *clip = saveDiveClip(s);
    if (s->saveOn == SAVE_DIVE_HIGH) *t = fmaxf(s->saveAt + T * 0.95f, 0.0f);
    else *t = s->saveAt + T * (T < 0.0f ? 1.25f : (2.00f - s->saveAt) / 0.50f);
}
/* Which way the ball reaches him, as model x to his left, for a keeper drawn facing `yaw`. */
static float saveAcross(float yaw, float dz) { return -sinf(yaw) * dz; }
/* Where he has to be, off where the rules have him, to meet it at full stretch with both arms out straight. */
static void divePlace(const AnimState *s, const GamePlayer *p, float face, float *tx, float *tz)
{
    const Transform *full = clipPose(saveDiveClip(s), s->saveAt);
    Vector3 chest = Vector3Lerp(full[boneArmUL].translation, full[boneArmUR].translation, 0.5f), hands;
    float arm = Vector3Distance(full[boneArmUL].translation, full[boneArmLL].translation) + Vector3Distance(full[boneArmLL].translation, full[boneHandL].translation);
    float up = Clamp(s->saveHigh / bodySize(s) - chest.y, -0.40f, 0.40f), out = arm * (s->saveOn == SAVE_DIVE_LOW ? 0.93f : 0.97f) + 0.09f;
    hands = Vector3Scale(Vector3Add(chest, (Vector3){ (float)s->saveSide * sqrtf(out * out - up * up - 0.12f * 0.12f), up, 0.12f }), bodySize(s));
    hands = Vector3RotateByAxisAngle(hands, (Vector3){ 0, 1, 0 }, face);
    *tx = s->saveX - hands.x - p->x;
    *tz = s->saveZ - hands.z - p->z;
}
/* A defender beside the kicker throws himself across at the boot, full length, side on to where he is going. The rules
 * say who, at which kick, and whether he gets it (game_kick_stretcher()); the body is the goalkeeper's low dive. */
static float wrapAngle(float a);
static void stretchGoes(AnimState *s, int team, int idx, float dt)
{
    const GamePlayer *p = &game.players[team][idx], *k;
    float left, tx, tz, u, d;
    if (p->action != GAME_ACT_DIVE || !p->dive_at || p->dive_step || p->off || dt > 0.25f) { s->saveOn = 0; return; }
    k = &game.players[1 - team][p->dive_at - 1];
    left = game_action_contact(GAME_ACT_KICK) - k->action_time;
    if (!s->saveOn) {
        float a = atan2f(-p->release_dz, p->release_dx), b = atan2f(p->release_dz, -p->release_dx);     /* it is on his left, or on his right */
        if (k->action != GAME_ACT_KICK || left <= 0.0f) return;
        s->saveOn = SAVE_DIVE_LOW;
        s->saveSide = sinf(a) * (k->x - p->x) + cosf(a) * (k->z - p->z) >= 0.0f ? 1 : -1;       /* facing the kicker, to see the ball and what he is doing */
        s->saveFace = s->saveSide > 0 ? a : b;
        s->saveLead = fmaxf(left, 0.12f);
        s->saveGot = 0;
        s->saveHigh = 0.42f;
        s->saveAt = saveDiveAt(s, s->saveHigh / bodySize(s));
        s->saveFromX = s->freeX; s->saveFromZ = s->freeZ;
        s->saveCame = (Vector3){ 0, 0, 0 };
        s->saveT = -left;
    }
    if (s->saveT < 0.0f && k->action == GAME_ACT_KICK && left > 0.0f) {
        s->saveT = -left;
        game_stretch_point(&game, 1 - team, p->dive_at - 1, &s->saveX, &s->saveZ);
        if (!game_stretch_gets_it(&game, 1 - team, p->dive_at - 1, idx)) { s->saveX -= p->release_dx * 0.34f; s->saveZ -= p->release_dz * 0.34f; }     /* not quite */
    } else s->saveT = s->saveT < 0.0f ? Clamp(-left, 0.0f, dt) : s->saveT + dt;
    if (s->saveT > SAVE_LENGTH) { s->saveOn = 0; return; }
    if (s->saveT < 0.80f) {
        divePlace(s, p, s->saveFace, &tx, &tz);
        d = hypotf(tx, tz);
        if (d > 1.7f) { tx *= 1.7f / d; tz *= 1.7f / d; }
        u = Clamp((s->saveT + s->saveLead) / s->saveLead, 0.0f, 1.0f);
        u = Lerp(u, am_smoothstep(u), 0.45f);
        s->freeX = Lerp(s->saveFromX, tx, u); s->freeZ = Lerp(s->saveFromZ, tz, u);
    } else {
        float by;
        d = hypotf(s->freeX, s->freeZ);
        by = d > 1e-4f ? fmaxf(0.0f, 1.0f - 1.6f * dt / d) : 0.0f;
        s->freeX *= by; s->freeZ *= by;
    }
}
static void keeperGoes(AnimState *s, int team, int idx, float dt)
{
    const GamePlayer *p = &game.players[team][idx];
    float t, z, high, face = team == 0 ? PI / 2 : -PI / 2, dir = team == 0 ? 1.0f : -1.0f, tx, tz, u;
    int coming, side;
    if (!useMeshy || !haveModel || clipIdx[C_SAVE_OTHER] < 0 || clipIdx[C_DIVE_OTHER] < 0 || boneSpine1 < 0) return;
    if (idx != 0) { stretchGoes(s, team, idx, dt); return; }
    s->saveX = p->x;
    if (s->saveOn && (p->off || p->action == GAME_ACT_FALL || dt > 0.25f)) { s->saveOn = 0; return; }
    coming = game_shot_at_keeper(&game, team, &t, &z, &high);
    if (!s->saveOn) {
        float gap, left;
        int guess = p->action == GAME_ACT_DIVE && game.penalty_active, kind;
        if (p->action != GAME_ACT_NONE && p->action != GAME_ACT_DIVE) return;
        if (guess) { z = HW + (float)game.keeper_guess * 1.9f; if (!coming) t = 0.45f; high = 0.70f; }     /* he has gone, right or wrong */
        else if (!coming || p->jump_time > 0.0f) return;
        gap = fabsf(z - p->z);
        left = gap - 3.0f * fmaxf(t - 0.25f, 0.0f);      /* he has time to shuffle across first */
        kind = guess || left > 0.95f ? (high > 1.25f ? SAVE_DIVE_HIGH : SAVE_DIVE_LOW) : high > 2.05f ? SAVE_HIGH : high < 0.75f ? SAVE_LOW : SAVE_STAND;
        s->saveLead = kind >= SAVE_DIVE_LOW ? 0.52f : 0.46f;
        if (t > s->saveLead) return;
        s->saveOn = kind;
        s->saveT = -t;
        s->saveLead = fmaxf(t, 0.12f);
        s->saveGot = 0;
        s->saveZ = z; s->saveHigh = high;
        s->saveSide = saveAcross(face, z - p->z) >= 0.0f ? 1 : -1;
        if (saveDives(s)) s->saveAt = saveDiveAt(s, high / bodySize(s));
        s->saveFromX = s->freeX; s->saveFromZ = s->freeZ;
        for (side = 0; side < 2; side++) {
            float across = side ? -0.16f : 0.16f;
            s->saveStepX[side] = p->x + s->freeX + cosf(face) * across;
            s->saveStepZ[side] = p->z + s->freeZ - sinf(face) * across;
        }
    } else if (s->saveT < 0.0f) {
        int his = game.ball_team == team && game.ball_player == idx;
        s->saveT += dt;
        if (his) s->saveGot = 1;        /* the rules can give it to him a yard early: the drawn ball still comes all the way */
        else if (p->action == GAME_ACT_DIVE && !game.penalty_active && p->action_time < 0.15f) s->saveT = fmaxf(s->saveT, 0.0f);
        else if (coming) { s->saveT = fminf(-t, -0.001f); if (!saveDives(s) || !game.penalty_active) { s->saveZ = z; s->saveHigh = high; } }
        else if (game.ball.in_flight && (game.ball.x - p->x) * dir > 0.3f && s->saveT < -0.12f && !saveDives(s)) { s->saveOn = 0; return; }        /* somebody got to it first */
    } else {
        s->saveT += dt;
        s->saveGot = game.ball_team == team && game.ball_player == idx;
        if (s->saveT > SAVE_LENGTH || (p->action != GAME_ACT_NONE && p->action != GAME_ACT_DIVE && p->action != GAME_ACT_CATCH)) { s->saveOn = 0; return; }
    }
    if (game.ball.in_flight && game.ball_team < 0 && s->saveT < 0.0f) s->saveCame = (Vector3){ game.ball.velocity_x, game.ball.velocity_y, game.ball.velocity_z };
    /* his place for it: behind the ball, or as far as he can throw himself */
    if (saveDives(s)) {
        /* at full stretch: his chest an arm's length short of the ball, so both arms are out straight when he meets it */
        divePlace(s, p, face, &tx, &tz);
        tx = Clamp(tx, -0.9f, 0.9f);
        tz = Clamp(tz, -1.7f, 1.7f);
        u = Clamp((s->saveT + s->saveLead) / s->saveLead, 0.0f, 1.0f);
        u = Lerp(u, am_smoothstep(u), 0.45f);       /* off at once, and nobody covers ground faster than he can push */
    } else {
        tx = -dir * SAVE_FRONT;
        tz = Clamp(s->saveZ - p->z, -1.15f, 1.15f);
        u = am_smoothstep((s->saveT + s->saveLead) / (s->saveLead * 0.95f));
    }
    t = saveDives(s) ? 0.80f : 0.45f;
    if (s->saveT < t) { s->freeX = Lerp(s->saveFromX, tx, u); s->freeZ = Lerp(s->saveFromZ, tz, u); }
    else {      /* and back to where the game has him */
        float far = hypotf(s->freeX, s->freeZ), by = far > 1e-4f ? fmaxf(0.0f, 1.0f - 1.6f * dt / far) : 0.0f;
        s->freeX *= by; s->freeZ *= by;
    }
}
/* ---- Two men fighting for it on the ground. The man who went down with it is on his knees and elbows, curled round the
 * ball; the nearest of the other side is down on one knee against his side, an arm across his back and a hand in at the
 * ball. They rock and twist together, one clock for both, so neither goes through the other. The rules only say who
 * is in and for how long; this is where they are drawn. ---- */
enum { FIGHT_NONE, FIGHT_UNDER, FIGHT_OVER, FIGHT_ROUND };
#define FIGHT_HIPS 0.44f            /* metres his hips are behind the ball */
#define FIGHT_BESIDE 0.52f          /* and the other man's are out to the side of it */
#define FIGHT_ROCKS 1.25f           /* times a second */
static float fightRock(float lag) { return sinf(2.0f * PI * FIGHT_ROCKS * (game.scramble_time + lag)) * am_smoothstep(game.scramble_time / 0.25f); }
/* Where the ball is drawn while they fight. The man who went down with it has it in his arms, clear of the grass: a hand may
 * not touch it on the ground (Rule 1.2). */
#define FIGHT_CARRIED 0.19f         /* metres it is off the grass */
static Vector3 fightBall(int under)
{
    Vector3 at = W(game.ball.x, fmaxf(game.ball.height, BALL_R), game.ball.z);
    if (under < 0) return at;
    return Vector3Add(at, Vector3RotateByAxisAngle((Vector3){ 0.06f * fightRock(0.0f) * am_smoothstep(as[under].fightOn), FIGHT_CARRIED * am_smoothstep(as[under].fightOn / 0.6f), -0.04f },
                                                   (Vector3){ 0, 1, 0 }, as[under].bodyYaw));
}
/* Who is down on it, and who has hold of him; as numbers in as[], or -1. */
static int fightMen(int *over)
{
    int under = -1, i;
    float best = 1.6f;
    *over = -1;
    if (game.scramble_time <= 0.0f || game.ball_team >= 0) return -1;
    for (i = 0; i < 2 * GAME_TEAM_SIZE; i++) {
        const GamePlayer *p = &game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE];
        if (!p->off && p->action == GAME_ACT_FALL && hypotf(p->x - game.ball.x, p->z - game.ball.z) < 1.2f) { under = i; break; }
    }
    if (under < 0) return -1;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        int k = (1 - under / GAME_TEAM_SIZE) * GAME_TEAM_SIZE + i;
        const GamePlayer *p = &game.players[1 - under / GAME_TEAM_SIZE][i];
        float d = hypotf(p->x - game.ball.x, p->z - game.ball.z) - (as[k].fightRole == FIGHT_OVER ? 1.2f : 0.0f);     /* once he has hold of him he keeps it */
        if (p->off || p->action != GAME_ACT_NONE || d >= best) continue;
        best = d;
        *over = k;
    }
    return under;
}
static void fightGoes(AnimState *s, int team, int idx, float dt)
{
    const GamePlayer *p = &game.players[team][idx];
    int me = team * GAME_TEAM_SIZE + idx, over, under, role = FIGHT_NONE;
    float tx, tz, by, d;
    if (idx == 0 || !useMeshy || !haveModel || boneSpine1 < 0) return;
    under = fightMen(&over);
    if (me == under && p->action_time > 0.30f) role = FIGHT_UNDER;
    else if (me == over && as[under].fightOn > 0.25f) role = FIGHT_OVER;
    else if (under >= 0 && fightingForIt(p) > 0.0f) role = FIGHT_ROUND;
    if (role != FIGHT_NONE && role != s->fightRole) {
        s->fightRole = role;
        s->fightClock = 0.0f;
        if (role == FIGHT_OVER) {
            float yaw = as[under].bodyYaw;      /* whichever side of him he came from */
            s->fightLeft = cosf(yaw) * (p->x - game.ball.x) - sinf(yaw) * (p->z - game.ball.z) >= 0.0f;
        }
    }
    s->fightOn = Clamp(s->fightOn + (role != FIGHT_NONE ? dt / 0.30f : -dt / 0.40f), 0.0f, 1.0f);
    if (role == FIGHT_NONE) {
        if (s->fightOn <= 0.0f) { s->fightRole = FIGHT_NONE; return; }
        d = hypotf(s->freeX, s->freeZ);         /* back to where the game has him */
        by = d > 1e-4f ? fmaxf(0.0f, 1.0f - 1.8f * dt / d) : 0.0f;
        s->freeX *= by; s->freeZ *= by;
        return;
    }
    s->fightClock += dt;
    {
        const AnimState *u = &as[under];
        float yaw = u->bodyYaw, fx = sinf(yaw), fz = cosf(yaw), lx = cosf(yaw), lz = -sinf(yaw), rock = fightRock(0.0f);
        if (role == FIGHT_UNDER) {
            tx = game.ball.x - fx * FIGHT_HIPS + lx * 0.08f * rock;
            tz = game.ball.z - fz * FIGHT_HIPS + lz * 0.08f * rock;
        } else if (role == FIGHT_OVER) {
            float side = s->fightLeft ? 1.0f : -1.0f;
            tx = game.ball.x + lx * (side * FIGHT_BESIDE + 0.10f * fightRock(0.05f)) - fx * 0.12f;
            tz = game.ball.z + lz * (side * FIGHT_BESIDE + 0.10f * fightRock(0.05f)) - fz * 0.12f;
        } else {        /* no room for him: round the outside, looking for it to come out */
            float ox = p->x - game.ball.x, oz = p->z - game.ball.z;
            d = fmaxf(hypotf(ox, oz), 0.05f);
            tx = game.ball.x + ox / d * 1.15f;
            tz = game.ball.z + oz / d * 1.15f;
        }
    }
    tx -= p->x; tz -= p->z;
    d = hypotf(tx - s->freeX, tz - s->freeZ);
    if (d > 1e-4f) { by = fminf(1.0f, fmaxf(2.4f * dt / d, dt / 0.12f * am_smoothstep(s->fightOn))); s->freeX += (tx - s->freeX) * by; s->freeZ += (tz - s->freeZ) * by; }
}
/* Which way he is turned for it: the man on top is square to the side of him, a little up along his back. */
static int fightFace(const AnimState *s, float *face)
{
    int over, under;
    if (s->fightRole != FIGHT_OVER || s->fightOn < 0.05f) return 0;
    under = fightMen(&over);
    if (under < 0) return 0;
    *face = as[under].bodyYaw + (s->fightLeft ? -1.0f : 1.0f) * 1.25f;
    return 1;
}
/* ---- Getting a loose ball up. Off the grass it is his boot that does it: he bends over it with his body round it, gets his
 * toe under it and flicks it up into his hands (Rule 1.2). Off a bounce he just bends and takes it in his hands. The rules
 * say who and when; this is how it is drawn. ---- */
enum { LIFT_NONE, LIFT_TOE, LIFT_HANDS, LIFT_CHIP };        /* LIFT_CHIP: on the run, a short sharp dig of the toe and it pops up to his waist */
#define LIFT_FLICK 0.17f            /* his toe is under it and it starts to come up: PICKUP_TOE in the rules */
#define LIFT_MEETS 0.31f            /* it is in his hands */
#define LIFT_RISES 0.38f            /* and he starts to straighten */
#define LIFT_ENDS 0.80f
#define CHIP_MEETS 0.34f            /* chipped up on the run it comes to his hands at his waist */
#define GATHER_LOW 1.55f            /* metres: a ball lower than this he takes in front of him, bending for it if it is low */
#define GATHER_MEETS 0.13f
#define SHIELD_SWAY (2.0f * PI / 5.0f)      /* seconds: he shifts from foot to foot over it, and the man at his back with him */
static Vector3 ballDrawPos;
static int shieldingIt(int team, int idx)
{
    return game.scramble_time > 0.0f && !game.scramble_held && game.ball_team < 0 && game.scramble_team == team && game.scramble_shield == idx + 1;
}
static void liftGoes(AnimState *s, int team, int idx, float dt)
{
    if (game.players[team][idx].bowled_time > 0.0f) {      /* hit before he had it up: no more of that */
        s->liftKind = LIFT_NONE; s->liftT = s->liftHands = 0.0f;
        return;
    }
    const GamePlayer *p = &game.players[team][idx];
    int shield = shieldingIt(team, idx) && p->action == GAME_ACT_NONE;
    int picking = p->action == GAME_ACT_PICKUP && !(idx == 0 && game_hand_on_ground_ball_allowed(&game, team, 0));
    int gather = p->action == GAME_ACT_CATCH && game.ball_team == team && game.ball_player == idx && !s->leapOn && p->jump_time <= 0.0f;
    float want = 0.0f, d;
    if (!useMeshy || !haveModel || boneSpine1 < 0 || p->off) { s->liftKind = LIFT_NONE; s->liftBend = s->ringOn = 0.0f; return; }
    if (shield && s->liftKind == LIFT_NONE) { s->liftKind = LIFT_TOE; s->liftT = -1.0f; s->liftHands = 0.0f; }
    if (picking && !s->liftClock) {
        if (s->liftKind == LIFT_NONE) s->liftHands = 0.0f;
        if (game.pickup_running && s->liftKind == LIFT_NONE) { s->liftKind = LIFT_CHIP; s->chipLeft = s->soloFoot ? s->soloFoot == boneFootL + 1 : arena_gait_wrap(s->gait + 0.30f) > 0.5f; }
        else s->liftKind = LIFT_TOE;
        s->liftT = p->action_time;
        s->liftFrom = W(game.ball.x, BALL_R, game.ball.z);
    }
    if (gather && !s->liftClock && ballDrawPos.y < GATHER_LOW && hypotf(ballDrawPos.x + HL - p->x, ballDrawPos.z + HW - p->z) < 1.8f) {
        s->liftKind = LIFT_HANDS; s->liftT = 0.0f; s->liftHands = 0.0f; s->liftFrom = ballDrawPos;
    }
    if (s->liftKind == LIFT_TOE && s->liftT < 0.0f && game.ball_team == team && game.ball_player == idx) {     /* the whistle has gone: he takes it up in his hands */
        s->liftKind = LIFT_HANDS; s->liftT = 0.0f; s->liftFrom = ballDrawPos;
    }
    s->liftClock = picking || gather;
    /* running on to one: his steps are timed so that a foot is coming through when he gets there */
    s->chipIn = -1.0f;
    if (s->liftKind == LIFT_CHIP) s->chipIn = LIFT_FLICK - s->liftT;
    else if (game.ball_team < 0 && !game.ball.in_flight && !game.restart_pending && game.scramble_time <= 0.0f && p->action == GAME_ACT_NONE && s->speed > 4.0f) {
        float dx = game.ball.x - p->x, dz = game.ball.z - p->z, far = hypotf(dx, dz);
        if (far > 0.5f && far < 6.0f && dx * p->vel_x + dz * p->vel_z > 0.9f * far * hypotf(p->vel_x, p->vel_z)) s->chipIn = (far - 0.44f) / s->speed;
    }
    if (s->liftKind != LIFT_NONE) {
        int mine = shield || picking || gather || p->action == GAME_ACT_NONE;
        if (s->liftT >= 0.0f) s->liftT += dt;
        if (shield) want = 1.0f;
        else if (s->liftT >= 0.0f && s->liftT < (s->liftKind == LIFT_TOE ? LIFT_RISES : s->liftKind == LIFT_CHIP ? 0.26f : 0.17f)) want = 1.0f;
        if (!mine) want = 0.0f;
        s->liftBend = Clamp(s->liftBend + (want > 0.5f ? dt / (s->liftT < 0.0f ? 0.30f : 0.16f) : -dt / (mine ? 0.42f : 0.14f)), 0.0f, 1.0f);
        if (s->liftBend <= 0.0f && want < 0.5f && (!mine || s->liftT < 0.0f || s->liftT > LIFT_ENDS)) s->liftKind = LIFT_NONE;
    }
    d = hypotf(p->x - game.ball.x, p->z - game.ball.z);
    want = game.scramble_time > 0.0f && !game.scramble_held && game.ball_team < 0 && !shield && idx > 0 && p->action == GAME_ACT_NONE && s->liftKind == LIFT_NONE ?
           1.0f - am_smoothstep((d - 1.55f) / 0.6f) : 0.0f;
    s->ringOn += Clamp(want - s->ringOn, -3.5f * dt, 3.5f * dt);
}
static void desiredClip(int team, int idx, const GamePlayer *p, AnimState *s, float dt, int *clip, float *t)
{
    int carrying = game.ball_team == team && game.ball_player == idx && !ballOnTheGrass(team, idx);
    int keeper = idx == 0;
    s->useBounce = 0;
    if (s->saveOn) { saveClip(s, clip, t); return; }
    if (p->action == GAME_ACT_DIVE && p->dive_step) { *clip = C_IDLE; *t = 0.4f; return; }      /* blockKick() has the rest */
    if (s->groundOn && (p->action != GAME_ACT_NONE || freeCountdown(team, idx) < GROUND_RUN_UP)) {       /* he runs up, and the strike is laid over the hook kick */
        float left = freeCountdown(team, idx);
        const KickTake *k = &KICK_CLIPS[KICK_HOOK];
        if (left > FREE_STRIKE) { *clip = C_RUN; *t = gaitClipTime(C_RUN, s->gait); s->runPhase = *t; }
        else if (left < -0.38f) { *clip = C_IDLE; *t = 0.4f; }
        else { *clip = freeLeftFoot(idx) ? k->left : k->clip; *t = k->contact - left; }
        return;
    }
    if (s->freeOn && !s->groundOn) {
        float left = freeCountdown(team, idx);
        const KickTake *k = freeTake(left);
        if (left < runUpOf(team, idx) && left > FREE_STRIKE) { *clip = C_RUN_BALL; *t = gaitClipTime(C_RUN_BALL, s->gait); s->runPhase = *t; return; }
        if (left < -0.38f) { *clip = C_IDLE; *t = 0.4f; return; }       /* leg down, arms down, watching it */
        if (left < runUpOf(team, idx) || s->speed < 0.5f) {
            *clip = freeLeftFoot(idx) ? k->left : k->clip;
            if (left >= runUpOf(team, idx)) *t = 0.16f + 0.12f * sinf((float)GetTime() * 1.7f);    /* ball at his chest, settling himself */
            else if (left > 0.0f) *t = k->contact - left;
            else *t = fminf(k->contact - left * 1.05f, 2.15f);
            return;
        }
    }
    if (p->action == GAME_ACT_BOUNCE && clipBounce >= 0 && (useMeshy || s->speed < 1.15f)) {
        /* Dedicated GAA bounce clip (running mz_bounce or stationary bounce take). */
        float n = (float)(ANIM_FRAMES(anims[clipBounce]) - 1) / ANIM_FPS;
        float dur = game_action_duration(GAME_ACT_BOUNCE);
        float u = dur > 0.05f ? Clamp(p->action_time / dur, 0.0f, 1.0f) : 0.0f;
        float s0 = 0.0f, s1 = n > 0.02f ? n - 0.02f : 0.0f;
        if (useMeshy && ACTION_CLIPS[GAME_ACT_BOUNCE].clip >= C_MZ_0 && clipIdx[ACTION_CLIPS[GAME_ACT_BOUNCE].clip] == clipBounce) {
            s0 = ACTION_CLIPS[GAME_ACT_BOUNCE].start;
            s1 = fminf(n > 0.02f ? n - 0.02f : 0.0f,
                       fmaxf(ACTION_CLIPS[GAME_ACT_BOUNCE].end * 1.35f, s0 + 0.55f));
            *clip = ACTION_CLIPS[GAME_ACT_BOUNCE].clip;
        } else {
            *clip = C_IDLE;
        }
        *t = fminf(s0 + u * fmaxf(0.05f, s1 - s0), n > 0.02f ? n - 0.02f : 0.0f);
        s->useBounce = 1;
        return;
    }
    if (p->action == GAME_ACT_TACKLE && p->tackle_style == GAME_TACKLE_CHARGE && s->speed > 2.0f) {
        /* Shoulder to shoulder on the run: he keeps his stride and leans in (contestLean). */
        *clip = C_RUN;
        *t = gaitClipTime(*clip, s->gait);
        s->runPhase = *t;
        return;
    }
    if (p->action != GAME_ACT_NONE && !(p->action == GAME_ACT_DIVE && useMeshy) &&
        !(s->liftKind != LIFT_NONE && (p->action == GAME_ACT_PICKUP || p->action == GAME_ACT_CATCH))) {      /* a save is keeperGoes()'s */
        ActionClip *ac = &ACTION_CLIPS[p->action];
        float simContact = game_action_contact(p->action);
        float simDur = game_action_duration(p->action);
        float clipContact = actionContactClip[p->action];
        float segStart = ac->start, segEnd = ac->end;
        *clip = ac->clip;
        if (p->action == GAME_ACT_PICKUP && keeper && game_hand_on_ground_ball_allowed(&game, team, 0)) {      /* only there may he use his hands: anywhere else it is his boot, like the rest */ *clip = C_KEEPER_SCOOP; *t = fminf(0.20f + p->action_time * 1.3f, 1.6f); return; }
        if (p->action == GAME_ACT_CATCH && keeper && !useMeshy) { *clip = C_KEEPER_HIGH_CATCH; *t = fminf(0.55f + p->action_time * 1.05f, 1.7f); return; }
        if (p->action == GAME_ACT_FALL && s->turnedOn && clipIdx[C_RISE] >= 0) {       /* landOnBack() has him until he gets up */
            *clip = C_RISE; *t = 0.95f + (2.55f - 0.95f) * Clamp((p->action_time / simDur - 0.50f) / 0.50f, 0.0f, 1.0f);
            return;
        }
        if (p->action == GAME_ACT_FALL && clipIdx[C_RISE] >= 0 && ac->clip != C_KNOCKED_DOWN) {
            /* down, flat on the grass, and up again */
            float u = p->action_time / simDur;
            *clip = u < 0.52f ? ac->clip : C_RISE;
            *t = u < 0.40f ? 0.36f + (1.75f - 0.36f) * (u / 0.40f) : u < 0.52f ? 1.75f : 0.95f + (2.55f - 0.95f) * ((u - 0.52f) / 0.48f);
            return;
        }
        if (p->action == GAME_ACT_CATCH) {
            /* He has it: from overhead into the chest, or gathered in stride. Past 1.22 s the clip squats. */
            *clip = C_CATCH;
            *t = fminf(s->leapOn ? 0.86f + p->action_time : 1.10f + 0.3f * p->action_time, 1.22f);
            return;
        }
        if (p->action == GAME_ACT_KICK && useMeshy && !lowKickReview && kickMeshyTake()) {
            if (p->release_speed > 1.0f && p->release_lift > 9.5f && clipIdx[C_MZ_SHOOT_POINT] >= 0) {
                *clip = C_MZ_SHOOT_POINT;
                segStart = 0.320f; segEnd = 1.900f; clipContact = 0.799f;
            } else if (p->release_speed > 1.0f && p->release_lift < 5.2f && clipIdx[C_MZ_LOW_KICK] >= 0) {
                *clip = C_MZ_LOW_KICK;
                segStart = 1.150f; segEnd = 2.250f; clipContact = 1.700f;
            }
        }
        if (p->action == GAME_ACT_KICK) {
            int left, take = kickTakeFor(team, idx, p, &left);
            if (take != KICK_RUN || left) {
                const KickTake *k = &KICK_CLIPS[take];
                float u = (p->action_time - simContact) / fmaxf(0.05f, simDur - simContact);
                *clip = left ? k->left : k->clip;
                float in = Clamp(p->action_time / simContact, 0.0f, 1.0f), rate = 1.35f * (k->contact - k->start) / simContact;
                /* the leg gathers speed all the way to the ball, then eases out of the follow-through */
                if (u <= 0.0f) *t = k->start + (k->contact - k->start) * in * (0.65f + 0.35f * in);
                else if (take == KICK_JAB) *t = k->contact + (k->end - k->contact) * sinf(fminf(u * 1.5f, 1.0f) * PI);
                else {
                    float ease = Clamp(rate * (simDur - simContact) / (k->end - k->contact), 1.0f, 1.6f);
                    *t = k->contact + (k->end - k->contact) * (1.0f - powf(1.0f - fminf(u, 1.0f), ease));
                }
                return;
            }
        }
        if (ac->contactBy != 0 && simContact > 0.01f && clipContact > segStart && clipContact < segEnd) {
            if (p->action_time <= simContact)
                *t = segStart + (p->action_time / simContact) * (clipContact - segStart);
            else {
                float followDur = fmaxf(0.05f, simDur - simContact);
                *t = fminf(clipContact + ((p->action_time - simContact) / followDur) * (segEnd - clipContact), segEnd);
            }
            return;
        }
        *t = fminf(segStart + p->action_time * ac->rate, segEnd);
        return;
    }
    if (game.mark_play_on && game.restart_pending && game.ball_team == team && game.ball_player == idx && game.mark_clock > 13.4f) {
        *clip = keeper && !useMeshy ? C_KEEPER_HIGH_CATCH : C_CATCH;   /* arm up: the mark has been claimed */
        *t = keeper && !useMeshy ? 0.95f : 1.05f;
        return;
    }
    if (p->jump_time > 0.0f) {
        /* plant, rise to the catch at the highest point, then start to come down */
        float u = s->leapOn ? 0.5f * s->leapT / s->leapPeak : 1.0f - p->jump_time / 0.75f;
        if (u < 0.0f) u = 0.0f;
        if (u > 1.0f) u = 1.0f;
        if (useMeshy && clipIdx[C_MZ_LEAP_CATCH] >= 0) {
            *clip = C_MZ_LEAP_CATCH;
            *t = u < 0.5f ? 0.92f + (1.36f - 0.92f) * (u / 0.5f) : 1.36f + (1.95f - 1.36f) * ((u - 0.5f) / 0.5f);
            return;
        }
        *clip = keeper ? C_KEEPER_HIGH_CATCH : C_CATCH;
        if (keeper) *t = u < 0.5f ? 0.15f + (0.79f - 0.15f) * (u / 0.5f) : 0.79f + (1.35f - 0.79f) * ((u - 0.5f) / 0.5f);
        else        *t = u < 0.5f ? 0.15f + (0.88f - 0.15f) * (u / 0.5f) : 0.88f + (1.45f - 0.88f) * ((u - 0.5f) / 0.5f);
        return;
    }
    if (!carrying && !keeper && s->speed < 2.8f && p->stumble_time <= 0.0f && worryingHeldMan(p, team)) {
        /* In on a held man: low, hands working at the ball. Shirt numbers keep them out of step. */
        ActionClip *ac = &ACTION_CLIPS[GAME_ACT_TACKLE];
        float mid = 0.5f * (ac->start + ac->end);
        *clip = ac->clip;
        *t = mid + 0.16f * sinf(5.0f * game.players[1 - team][game.ball_player].held_time + 1.9f * (float)idx);
        return;
    }
    if (!carrying && s->speed < 2.2f && clipIdx[C_MZ_CATCH_GROUND] >= 0 && fightingForIt(p) > 0.0f) {
        /* bent down over a ball on the ground, pulling at it; leapBody() puts his hands on it */
        *clip = C_MZ_CATCH_GROUND;
        *t = 1.10f + 0.10f * sinf(6.0f * game.scramble_time + 1.9f * (float)(idx + 3 * team));
        return;
    }
    if (p->stumble_time > 0.0f && !carrying && s->speed < 2.5f) {
        int stClip = (C_STUMBLE < C_COUNT && clipIdx[C_STUMBLE] >= 0) ? C_STUMBLE : C_SIDESTEP;
        float sl = clipLen(stClip);
        *clip = stClip;
        *t = fmodf(0.25f + p->stumble_time * 1.4f, sl > 0.05f ? sl : 0.5f);
        return;
    }
    if (celebT > 0 && team == celebTeam && idx == celebIdx && !carrying) {
        *clip = C_CELEBRATE; *t = fminf(2.6f - celebT, clipLen(C_CELEBRATE) - 0.02f);
        return;
    }
    if (!carrying && !keeper && s->speed > 0.55f && s->localVz < -1.0f &&
        clipIdx[C_MZ_BACKPEDAL] >= 0) {
        /* The clipped backpedal is an explicit authored fallback. It never
         * rewrites the authoritative velocity or facing. */
        *clip = C_MZ_BACKPEDAL;
        s->strideScale = 1.0f;
        s->runPhase = am_loop_advance(s->runPhase, dt,
                                     locomotionRate(s, C_MZ_BACKPEDAL),
                                     clipLen(C_MZ_BACKPEDAL));
        *t = fmodf(s->runPhase, clipLen(C_MZ_BACKPEDAL));
        return;
    }
    if (s->speed > 0.55f) {
        /* The clip supplies the arms and trunk; runGait() below draws the legs from the speed.
         * Both follow the same cycle, so the arms swing against the legs. */
        *clip = carrying ? C_RUN_BALL : s->speed < 4.0f ? C_JOG : C_RUN;
        s->strideScale = 1.0f;
        *t = gaitClipTime(*clip, s->gait);
        s->runPhase = *t;
        return;
    }
    s->strideScale = 1.0f;
    s->runPhase += dt * 0.35f;                 /* a quiet idle, not a sped-up loop */
    /* Outfield players stand up and cradle the ball. keeper_ready is a low
     * set stance and reads as a crouch once the ball is in the hands. */
    if (carrying) {
        *clip = keeper ? C_KEEPER_READY : C_IDLE;
        *t = fmodf(s->runPhase, clipLen(*clip));
        return;
    }
    *clip = keeper && !useMeshy ? C_KEEPER_IDLE : C_IDLE;      /* keeperSet() gets him ready */
    *t = fmodf(s->runPhase, clipLen(*clip));
}

static Transform bindOf(int i);
/* The kicks again off the other foot: swap the sides and reflect each bone's turn away from its bind pose. */
static void buildLeftKicks(void)
{
    int nb = MODEL_BONECOUNT(model), swap[MAX_BONES];
    for (int b = 0; b < nb; b++) {
        char name[sizeof(MODEL_BONES(model)[0].name) + 1];
        size_t n = strlen(MODEL_BONES(model)[b].name);
        swap[b] = b;
        if (n < 3 || n >= sizeof name || MODEL_BONES(model)[b].name[n - 2] != '_') continue;
        memcpy(name, MODEL_BONES(model)[b].name, n + 1);
        if (name[n - 1] == 'l') name[n - 1] = 'r'; else if (name[n - 1] == 'r') name[n - 1] = 'l'; else continue;
        for (int c = 0; c < nb; c++) if (!strcmp(MODEL_BONES(model)[c].name, name)) swap[b] = c;
    }
    for (int k = 0; k < KICK_TAKES + 3; k++) {
        static const int others[3][2] = { { C_RISE, C_MZ_GET_UP }, { C_SAVE_OTHER, C_DIVE_SAVE }, { C_DIVE_OTHER, C_DIVE_HIGH } };
        int made = k < KICK_TAKES ? KICK_CLIPS[k].left : others[k - KICK_TAKES][0];
        int slot = made - C_LEFT_KICK_0, src = clipIdx[k < KICK_TAKES ? KICK_CLIPS[k].clip : others[k - KICK_TAKES][1]];
        ModelAnimation *to = &leftKick[slot];
        if (src < 0 || clipIdx[made] >= 0) continue;
        *to = anims[src];
        ANIM_POSES(*to) = MemAlloc((unsigned int)(ANIM_FRAMES(*to) * (int)sizeof(Transform *)));
        for (int f = 0; f < ANIM_FRAMES(*to); f++) {
            const Transform *from = ANIM_POSES(anims[src])[f];
            Transform *out = MemAlloc((unsigned int)(nb * (int)sizeof(Transform)));
            for (int b = 0; b < nb; b++) {
                Transform a = from[swap[b]];
                Quaternion q = QuaternionMultiply(a.rotation, QuaternionInvert(bindOf(swap[b]).rotation));
                q.y = -q.y; q.z = -q.z;
                out[b] = a;
                out[b].translation.x = -a.translation.x;
                out[b].rotation = QuaternionNormalize(QuaternionMultiply(q, bindOf(b).rotation));
            }
            ANIM_POSES(*to)[f] = out;
        }
        clipIdx[made] = src;       /* marks it as there; animFor() returns the mirrored one */
    }
}
static void freeLeftKicks(void)
{
    for (int k = 0; k <= C_RISE - C_LEFT_KICK_0; k++) {
        if (clipIdx[C_LEFT_KICK_0 + k] < 0 || !ANIM_POSES(leftKick[k])) continue;
        for (int f = 0; f < ANIM_FRAMES(leftKick[k]); f++) MemFree(ANIM_POSES(leftKick[k])[f]);
        MemFree(ANIM_POSES(leftKick[k]));
    }
}

/* ---- squad looks (v3.3): gaelic_player.parts lists, per mesh, which look (variant) it belongs to and its role
 * (body / kit / boots / hair / brows / lashes / eyes).  Each player draws only his look's meshes; the kit texture goes on the
 * kit garments.  Without a .parts file the model is one look (mesh 0 takes the kit), as before. */
enum { ROLE_BODY, ROLE_KIT, ROLE_HAIR, ROLE_BROWS, ROLE_LASHES, ROLE_EYES, ROLE_BOOTS };
#define MAX_PARTS 512
#define MAX_LOOKS 32
static int partRole[MAX_PARTS], partLook[MAX_PARTS], partKitType[MAX_PARTS], nParts = 0, nLooks = 1;
static int lookFirst[MAX_LOOKS], lookCount[MAX_LOOKS];
static int nCoatLooks = 0;   /* the last looks of the file: men in the umpire's long coat, never players */

/* Put every look's meshes side by side, keeping their order. Two looks have hair that was added at the end
 * of the file; taking everything between their first and last mesh drew five players in one. */
static void groupLooks(void)
{
    static Mesh mesh[MAX_PARTS];
    static int mat[MAX_PARTS], role[MAX_PARTS];
    int n = 0, v, i;
    for (v = 0; v < nLooks; v++) {
        lookFirst[v] = n;
        for (i = 0; i < nParts; i++) {
            if (partLook[i] != v) continue;
            mesh[n] = model.meshes[i];
            mat[n] = model.meshMaterial[i];
            role[n++] = partRole[i];
        }
        lookCount[v] = n - lookFirst[v];
    }
    if (n != nParts) { TraceLog(LOG_WARNING, "GAME: %d of %d meshes have no look", nParts - n, nParts); nParts = n; }
    memcpy(model.meshes, mesh, sizeof(Mesh) * (size_t)n);
    memcpy(model.meshMaterial, mat, sizeof(int) * (size_t)n);
    memcpy(partRole, role, sizeof(int) * (size_t)n);
}

static void loadParts(const char *glb)
{
    char path[512]; snprintf(path, sizeof path, "%.*s.parts", (int)(strlen(glb) - 4), glb);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[256], role[32]; int i, v, maxv = -1, coats = 0;
    for (int k = 0; k < MAX_LOOKS; k++) { lookFirst[k] = -1; lookCount[k] = 0; }
    memset(partKitType, 0, sizeof partKitType);
    for (int k = 0; k < MAX_PARTS; k++) partLook[k] = -1;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || sscanf(line, "%d %d %31s", &i, &v, role) != 3) continue;
        if (i < 0 || i >= MAX_PARTS || v < 0 || v >= MAX_LOOKS) continue;
        partRole[i] = !strcmp(role, "kit") || !strcmp(role, "coat") ? ROLE_KIT : !strcmp(role, "hair") ? ROLE_HAIR : !strcmp(role, "brows") ? ROLE_BROWS :
                      !strcmp(role, "lashes") ? ROLE_LASHES : !strcmp(role, "eyes") ? ROLE_EYES :
                      !strcmp(role, "boots") ? ROLE_BOOTS : ROLE_BODY;
        if (!strcmp(role, "coat")) coats++;
        partLook[i] = v;
        if (v > maxv) maxv = v;
        if (i + 1 > nParts) nParts = i + 1;
    }
    fclose(f);
    nCoatLooks = 0;
    if (nParts > model.meshCount || maxv < 0) { nParts = 0; nLooks = 1; return; }
    nLooks = maxv + 1;
    nCoatLooks = coats < nLooks ? coats : 0;
    groupLooks();
    for (i = 0; i < nParts; i++) {
        if (partRole[i] == ROLE_BOOTS) partKitType[i] = 4;
        if (partRole[i] != ROLE_KIT || !model.meshes[i].vertices || model.meshes[i].vertexCount <= 0) continue;
        float minY = model.meshes[i].vertices[1], maxY = minY;
        for (int k = 1; k < model.meshes[i].vertexCount; k++) {
            float y = model.meshes[i].vertices[k * 3 + 1];
            if (y < minY) minY = y;
            if (y > maxY) maxY = y;
        }
        partKitType[i] = maxY > 1.15f ? 1 : (minY > 0.55f ? 2 : (maxY > 0.20f ? 3 : 4));
    }
    TraceLog(LOG_INFO, "GAME: %d squad looks in %d meshes", nLooks, nParts);
}

/* A view of the model holding only one look's meshes (groupLooks put them side by side). */
static Model lookModel(int look)
{
    Model m = model;
    if (!nParts) return m;
    look = ((look % nLooks) + nLooks) % nLooks;
    m.meshes = &model.meshes[lookFirst[look]];
    m.meshMaterial = &model.meshMaterial[lookFirst[look]];
    m.meshCount = lookCount[look];
    return m;
}

/* Players get looks in a fixed shuffle so team-mates differ; officials take their own. */
static int lookOf(const AnimState *s)
{
    int i = (int)(s - as);
    if (nCoatLooks > 0 && i > 2 * GAME_TEAM_SIZE) return nLooks - nCoatLooks + i % nCoatLooks;   /* umpires */
    return (i * 7 + 3) % (nLooks - nCoatLooks > 0 ? nLooks - nCoatLooks : 1);
}

static int poseFar = 0;   /* skip the cross-fade on players the camera can barely read */
#if RAYLIB_VERSION_MAJOR < 6
static Transform sampleA[MAX_BONES], sampleB[MAX_BONES];
#endif

/* Push the posed bone matrices into the skinning shader. DrawMesh does not do this;
 * without it a GPU-skinned squad look stays in the bind pose. */
static void uploadSkin(Shader sh, const Model *lm)
{
    int loc, nb = 0;
    Matrix *mats = NULL;
    if (!gpuSkin) return;
    loc = sh.locs[GF_LOC_BONES];
    if (loc < 0) return;
#if RAYLIB_VERSION_MAJOR >= 6
    mats = model.boneMatrices;
    nb = (int)model.skeleton.boneCount;
    (void)lm;
#else
    if (lm && lm->meshCount > 0) { mats = lm->meshes[0].boneMatrices; nb = lm->meshes[0].boneCount; }
#endif
    if (!mats || nb <= 0) return;
    rlEnableShader(sh.id);
    rlSetUniformMatrices(loc, mats, nb);
}

/* Both hands close on a ball in front of the chest. The idle and run clips
 * leave the hands about 60 cm apart, so a ball at their midpoint sat beside
 * the hip. This bends the upper arm, forearm and hand (and the fingers with
 * them) onto the ball, on top of whatever clip is playing. */
static int boneChild(int b)
{
    if (b < 0 || b >= MODEL_BONECOUNT(model)) return -1;
    return MODEL_BONES(model)[b].parent;
}
static int boneUnder(int b, int anc)
{
    int guard = 0;
    while (b >= 0 && guard++ < 16) {
        if (b == anc) return 1;
        b = boneChild(b);
    }
    return 0;
}
/* Compare local finger rotations over the actual jog and use the existing
 * idle clip as an experimental relaxed-hand reference. A moving finger is
 * never overwritten. This is not motion-captured finger data. */
static void detectJogHandProfile(void)
{
    ModelAnimation *jog, *idle; Transform *ref; float *samples; int n, refFrame;
    memset(jogFingerGain, 0, sizeof jogFingerGain);
    memset(jogFingerMirrorValid, 0, sizeof jogFingerMirrorValid);
    if (boneHandL < 0 || boneHandR < 0 || clipIdx[C_JOG] < 0 || clipIdx[C_IDLE] < 0) return;
    jog = animFor(C_JOG); idle = animFor(C_IDLE); n = ANIM_FRAMES(*jog)-1;
    if (n < 8 || n > 1000000 || ANIM_FRAMES(*idle) < 1) return;
    refFrame = (int)(.2f*ANIM_FPS); if (refFrame >= ANIM_FRAMES(*idle)) refFrame = ANIM_FRAMES(*idle)-1;
    ref = ANIM_POSES(*idle)[refFrame]; if (!ref) return;
    samples = malloc((size_t)n * 4 * sizeof(float)); if (!samples) return;
    for (int b = 0; b < MODEL_BONECOUNT(model); ++b) {
        int parent = boneChild(b);
        Quaternion q;
        if (parent < 0 || b == boneHandL || b == boneHandR ||
            (!boneUnder(b, boneHandL) && !boneUnder(b, boneHandR))) continue;
        for (int f = 0; f < n; ++f) {
            Transform *p = ANIM_POSES(*jog)[f];
            if (!p) { free(samples); memset(jogFingerGain, 0, sizeof jogFingerGain); return; }
            q = QuaternionNormalize(QuaternionMultiply(QuaternionInvert(p[parent].rotation), p[b].rotation));
            samples[4*f] = q.x; samples[4*f+1] = q.y; samples[4*f+2] = q.z; samples[4*f+3] = q.w;
        }
        jogFingerGain[b] = am_rotation_stillness(samples, n);
        jogFingerTarget[b] = QuaternionNormalize(QuaternionMultiply(QuaternionInvert(ref[parent].rotation), ref[b].rotation));
    }
    /* Reflect the left reference into matching right-hand local bases only
     * when names, hierarchy, near-static profiles and source rotations agree.
     * This is an experiment, not an anatomical calibration. */
    for (int b=0; b<MODEL_BONECOUNT(model); ++b) if (boneUnder(b,boneHandR) && b!=boneHandR) {
        const char *name=MODEL_BONES(model)[b].name; size_t len=strlen(name);
        char leftName[64]; int l, lp, rp=boneChild(b); Quaternion lq,rq; float in[4],out[4],dot;
        if (len < 3 || len >= sizeof leftName || strcmp(name+len-2,"_r")) continue;
        memcpy(leftName,name,len+1); leftName[len-1]='l'; l=findBone(leftName);
        if (l<0 || !boneUnder(l,boneHandL) || l==boneHandL || rp<0 || jogFingerGain[b]<.99f || jogFingerGain[l]<.99f) continue;
        lp=boneChild(l); if (lp<0 || ((rp==boneHandR)!=(lp==boneHandL))) continue;
        if (rp!=boneHandR) {
            const char *rn=MODEL_BONES(model)[rp].name, *ln=MODEL_BONES(model)[lp].name;
            size_t rlen=strlen(rn), llen=strlen(ln);
            if (rlen != llen || rlen<3 || strcmp(rn+rlen-2,"_r") || strcmp(ln+llen-2,"_l") || strncmp(rn,ln,rlen-1)) continue;
        }
        Transform *first=ANIM_POSES(*jog)[0]; if (!first) continue;
        lq=QuaternionNormalize(QuaternionMultiply(QuaternionInvert(first[lp].rotation),first[l].rotation));
        rq=QuaternionNormalize(QuaternionMultiply(QuaternionInvert(first[rp].rotation),first[b].rotation));
        in[0]=lq.x; in[1]=lq.y; in[2]=lq.z; in[3]=lq.w;
        if (!am_mirror_rotation_x(in,out)) continue;
        dot=fabsf(out[0]*rq.x+out[1]*rq.y+out[2]*rq.z+out[3]*rq.w);
        if (2.0f*acosf(Clamp(dot,0,1))>.08f) continue;
        lq=jogFingerTarget[l]; in[0]=lq.x; in[1]=lq.y; in[2]=lq.z; in[3]=lq.w;
        if (!am_mirror_rotation_x(in,out)) continue;
        jogFingerMirrorTarget[b]=(Quaternion){out[0],out[1],out[2],out[3]};
        jogFingerMirrorValid[b]=1;
    }
    free(samples);
}

static Quaternion quatFromTo(Vector3 from, Vector3 to) { return arena_quat_between(from, to); }
static void aimBone(Transform *bone, Vector3 fromDir, Vector3 toDir) { arena_aim_bone(bone, fromDir, toDir); }
/* Two-bone IK (body_pose.h). The shoulder stays put; the elbow uses `pole` so it points out to the side. */
static void solveArm(Transform *pose, int upper, int lower, int hand, int mid, Vector3 target, Vector3 pole, Vector3 curlAt)
{
    (void)mid; (void)curlAt;
    arena_solve_limb(pose, upper, lower, hand, target, pole);
}
/* solveArm swings the arm bones from wherever the clip had them, and can leave the forearm wrung round on the upper arm:
 * the elbow pinches. Lay both the way they hang from his shoulder at rest, pointing where they point now. */
static Transform bindOf(int i);
static void unwindArm(Transform *pose, int upper, int lower, int hand, float w)
{
    int chain[4] = { upper >= 0 ? MODEL_BONES(model)[upper].parent : -1, upper, lower, hand }, i;
    if (chain[0] < 0 || lower < 0 || hand < 0 || w <= 0.0f) return;
    for (i = 1; i < 3; i++) {
        Quaternion turn = QuaternionMultiply(pose[chain[i - 1]].rotation, QuaternionInvert(bindOf(chain[i - 1]).rotation));
        Vector3 rest = Vector3RotateByQuaternion(Vector3Subtract(bindOf(chain[i + 1]).translation, bindOf(chain[i]).translation), turn);
        Vector3 now = Vector3Subtract(pose[chain[i + 1]].translation, pose[chain[i]].translation);
        Quaternion to = QuaternionMultiply(quatFromTo(rest, now), QuaternionMultiply(turn, bindOf(chain[i]).rotation));
        pose[chain[i]].rotation = QuaternionSlerp(pose[chain[i]].rotation, QuaternionNormalize(to), w);
    }
}
/* Put the three knuckles of one finger on the ball so the hand closes around it. */
static void plantFinger(Transform *pose, int b1, int b2, int b3, Vector3 p1, Vector3 p2, Vector3 p3)
{
    if (b1 < 0 || b2 < 0 || b3 < 0) return;
    aimBone(&pose[b1], Vector3Subtract(pose[b2].translation, pose[b1].translation), Vector3Subtract(p2, p1));
    aimBone(&pose[b2], Vector3Subtract(pose[b3].translation, pose[b2].translation), Vector3Subtract(p3, p2));
    pose[b1].translation = p1;
    pose[b2].translation = p2;
    pose[b3].translation = p3;
}
/* Turn the whole hand so the palm faces the ball and the fingers lie across it.
 * Finger vertices are mostly hung off the hand bone, so the bone origins alone
 * do not close the hand. */
static Transform bindOf(int i)
{
#if RAYLIB_VERSION_MAJOR >= 6
    return model.skeleton.bindPose[i];
#else
    return model.bindPose[i];
#endif
}
/* The skinned hand points along these bind-space directions (measured from the
 * mesh: fingertips are +Z and a little down, the back of the hand is +X). */
static void orientHand(Transform *pose, int hand, float side, Vector3 wrist,
                       Vector3 wantFinger, Vector3 wantOut)
{
    Vector3 bf = { 0.16f * side, -0.42f, 0.89f };
    Vector3 bo = { 0.86f * side, 0.08f, -0.50f };
    Vector3 nt;
    Quaternion q, twist;
    if (hand < 0) return;
    q = quatFromTo(bf, wantFinger);
    nt = Vector3RotateByQuaternion(bo, q);
    twist = quatFromTo(nt, wantOut);
    pose[hand].rotation = QuaternionNormalize(QuaternionMultiply(twist, QuaternionMultiply(q, bindOf(hand).rotation)));
    pose[hand].translation = wrist;
}
/* solveArm and orientHand move the hand bone only. Bring its fingers with it, or the mesh between
 * them stretches into long spikes. Hands that wrap a ball place their fingers themselves. */
static void fingersFollowHand(Transform *pose, int hand, Transform before)
{
    Quaternion turn = QuaternionNormalize(QuaternionMultiply(pose[hand].rotation, QuaternionInvert(before.rotation)));
    int b;
    for (b = 0; b < MODEL_BONECOUNT(model); b++) {
        if (b == hand || !boneUnder(b, hand)) continue;
        pose[b].translation = Vector3Add(pose[hand].translation,
            Vector3RotateByQuaternion(Vector3Subtract(pose[b].translation, before.translation), turn));
        pose[b].rotation = QuaternionNormalize(QuaternionMultiply(turn, pose[b].rotation));
    }
}
/* 1.2 cm off the leather unless a sibling <model>.grip says otherwise.
 * gaelic-fit writes clearance_m so the fingertip mesh, which sticks past the
 * last finger bone, still clears a 0.11 m ball. No file: this stays 0.012. */
static float ballClear = 0.012f;
/* Finger bases for wrapHand: sidecar named map when loaded (#829), else the
 * shipped skin order (index, middle, ring, pinky, thumb; chains +10 / +20). */
static int msFingerBase[2][5] = { { 22, 23, 25, 24, 26 }, { 27, 28, 30, 29, 31 } };
static void loadGrip(const char *glb)
{
    char path[512];
    FILE *f;
    float c = 0;
    if (!glb || strlen(glb) < 5) return;
    snprintf(path, sizeof path, "%.*s.grip", (int)(strlen(glb) - 4), glb);
    f = fopen(path, "r");
    if (!f) return;
    if (fscanf(f, "clearance_m %f", &c) == 1 && c >= 0.012f && c <= 0.06f) ballClear = c;
    fclose(f);
    TraceLog(LOG_INFO, "GAME: ball clearance %.3f m (%s)", ballClear, path);
}

/* #829: load <model>.motion.json when present and adopt its data: stride curve,
 * finger bases and the ACTION_CLIPS rows (a sibling .grip still overrides the
 * ball clearance afterwards). For the shipped sidecar every value equals the
 * compiled-in constants (tests/motion_sidecar_tests.c), so behaviour is
 * identical; the C tables remain the fallback for models without one. */
static MotionSidecar gMotionSidecar;
static int hasMotionSidecar = 0;
static void loadMotionSidecar(const char *glb)
{
    static const char *actNames[GAME_ACT_COUNT] = {
        NULL, "kick", "free_kick", "kickout", "ground_kick", "handpass", "solo",
        "bounce", "pickup", "tackle", "dive", "catch", "hook", "head_hit", "trip", "fall"
    };
    char path[512];
    const char *dot = strrchr(glb, '.');
    size_t n = dot ? (size_t)(dot - glb) : strlen(glb);
    if (n == 0 || n >= sizeof path - 32) return;
    memcpy(path, glb, n);
    path[n] = 0;
    strcat(path, ".motion.json");
    if (!motion_sidecar_load(path, &gMotionSidecar) ||
        strcmp(gMotionSidecar.sport, "gaelic") != 0 ||
        !motion_sidecar_source_matches(&gMotionSidecar, glb)) return;
    hasMotionSidecar = 1;
    msStrideScaleMax = gMotionSidecar.stride_scale_max;
    msStrideSpeedMin = gMotionSidecar.stride_speed_min;
    msStrideSpeedRef = gMotionSidecar.stride_speed_ref;
    for (int h = 0; h < 2; h++)
        for (int g = 0; g < 5; g++) msFingerBase[h][g] = gMotionSidecar.fingers[h][g][0];
    int applied = 0;
    for (int i = 0; i < gMotionSidecar.n_actions; i++) {
        int a = -1, c = -1;
        for (int k = 1; k < GAME_ACT_COUNT; k++)
            if (actNames[k] && strcmp(gMotionSidecar.action_name[i], actNames[k]) == 0) { a = k; break; }
        if (a < 0) continue;
        for (int k = 0; k < C_COUNT; k++)
            if (strncmp(CLIP_NAMES[k], gMotionSidecar.action_clip[i], sizeof CLIP_NAMES[0]) == 0) { c = k; break; }
        if (c < 0) continue;
        ACTION_CLIPS[a] = (ActionClip){ c, gMotionSidecar.action_start[i], gMotionSidecar.action_end[i],
                                       gMotionSidecar.action_rate[i], gMotionSidecar.action_contact[i] };
        applied++;
    }
    TraceLog(LOG_INFO, "GAME: motion sidecar %s (%d actions, stride %.2f, clearance %.3f)",
             path, applied, msStrideScaleMax, gMotionSidecar.ball_clearance);
}
static Vector3 outsideBall(Vector3 ball, Vector3 p)
{
    Vector3 d = Vector3Subtract(p, ball);
    float len = Vector3Length(d);
    if (len < 1e-4f) return Vector3Add(ball, (Vector3){ 0, BALL_R + ballClear, 0 });
    if (len < BALL_R + ballClear) return Vector3Add(ball, Vector3Scale(d, (BALL_R + ballClear + 0.002f) / len));
    return p;
}
/* Knuckle endpoints outside a sphere are not enough: the straight segment
 * between them can still cut through it. Move this finger chain outward as a
 * unit until both bone segments clear an expanded ball. Mesh collision still
 * requires visual/vertex verification. */
static float gripSegmentDistance(Vector3 ball, Vector3 a, Vector3 b)
{
    Vector3 ab = Vector3Subtract(b, a), rel = Vector3Subtract(ball, a);
    float d = Vector3DotProduct(ab, ab);
    float t = d > 1e-10f ? Clamp(Vector3DotProduct(rel, ab) / d, 0, 1) : 0;
    return Vector3Distance(ball, Vector3Add(a, Vector3Scale(ab, t)));
}
static void plantFingerClear(Transform *pose, int b1, int b2, int b3,
                             Vector3 ball, Vector3 p1, Vector3 p2, Vector3 p3)
{
    float nearest = fminf(gripSegmentDistance(ball, p1, p2), gripSegmentDistance(ball, p2, p3));
    float radius = BALL_R + ballClear + .012f;
    if (nearest > 1e-4f && nearest < radius) {
        float scale = fminf(radius / nearest, 1.5f);
        p1 = Vector3Add(ball, Vector3Scale(Vector3Subtract(p1, ball), scale));
        p2 = Vector3Add(ball, Vector3Scale(Vector3Subtract(p2, ball), scale));
        p3 = Vector3Add(ball, Vector3Scale(Vector3Subtract(p3, ball), scale));
    }
    plantFinger(pose, b1, b2, b3, p1, p2, p3);
}
/* Shut a hand: each finger rolls in towards the palm. `back` is the way the back of the hand faces. */
static void makeFist(Transform *pose, int left, int hand, Vector3 finger, Vector3 back, float shut)
{
    static const float roll[3] = { 1.25f, 1.60f, 0.90f };
    Vector3 axis = Vector3Normalize(Vector3CrossProduct(back, finger));
    if (hand < 0) return;
    {       /* the thumb comes down across the folded fingers */
        int b = msFingerBase[left ? 0 : 1][4], little = msFingerBase[left ? 0 : 1][3];
        if (b + 20 < MODEL_BONECOUNT(model) && little < MODEL_BONECOUNT(model)) {
            Vector3 a0 = pose[b].translation, a1 = pose[b + 10].translation, a2 = pose[b + 20].translation;
            Vector3 over = Vector3Normalize(Vector3Subtract(pose[little].translation, a0)), palm = Vector3Negate(Vector3Normalize(back));
            Vector3 d1 = Vector3Normalize(Vector3Add(Vector3Add(Vector3Scale(finger, 0.75f), Vector3Scale(palm, 0.60f)), Vector3Scale(over, 0.30f)));
            Vector3 d2 = Vector3Normalize(Vector3Add(Vector3Add(Vector3Scale(finger, 0.15f), Vector3Scale(palm, 0.35f)), over));
            d1 = Vector3Normalize(Vector3Lerp(Vector3Normalize(Vector3Subtract(a1, a0)), d1, shut));
            d2 = Vector3Normalize(Vector3Lerp(Vector3Normalize(Vector3Subtract(a2, a1)), d2, shut));
            d1 = Vector3Add(a0, Vector3Scale(d1, Vector3Distance(a0, a1)));
            plantFinger(pose, b, b + 10, b + 20, a0, d1, Vector3Add(d1, Vector3Scale(d2, Vector3Distance(a1, a2))));
        }
    }
    for (int i = 0; i < 4; i++) {
        int b = msFingerBase[left ? 0 : 1][i];
        for (int k = 0; k < 3; k++) {
            int joint = b + 10 * k;
            Quaternion q = QuaternionFromAxisAngle(axis, roll[k] * shut);
            Vector3 at;
            if (joint >= MODEL_BONECOUNT(model)) break;
            at = pose[joint].translation;
            for (int j = k; j < 3 && b + 10 * j < MODEL_BONECOUNT(model); j++) {
                Transform *t = &pose[b + 10 * j];
                t->translation = Vector3Add(at, Vector3RotateByQuaternion(Vector3Subtract(t->translation, at), q));
                t->rotation = QuaternionNormalize(QuaternionMultiply(q, t->rotation));
            }
        }
    }
}

/* Fingers as they grow on the hand, whatever the clip had them doing. */
static void openHand(Transform *pose, int hand)
{
    Transform bind = bindOf(hand);
    Quaternion turn = QuaternionNormalize(QuaternionMultiply(pose[hand].rotation, QuaternionInvert(bind.rotation)));
    for (int b = 0; b < MODEL_BONECOUNT(model); b++) {
        if (b == hand || !boneUnder(b, hand)) continue;
        pose[b].translation = Vector3Add(pose[hand].translation, Vector3RotateByQuaternion(Vector3Subtract(bindOf(b).translation, bind.translation), turn));
        pose[b].rotation = QuaternionNormalize(QuaternionMultiply(turn, bindOf(b).rotation));
    }
}
/* Close a hand that has been put against the ball: the fingers keep their length, bend round it and stop at the leather. */
static void wrapHand(Transform *pose, int side, Vector3 ball)
{
    const int *base = msFingerBase[side > 0 ? 0 : 1];
    int hand = side > 0 ? boneHandL : boneHandR;
    float sx = side > 0 ? 1.0f : -1.0f;
    Quaternion turn;
    if (hand < 0) return;
    turn = QuaternionNormalize(QuaternionMultiply(pose[hand].rotation, QuaternionInvert(bindOf(hand).rotation)));
    openHand(pose, hand);
    makeFist(pose, side > 0, hand, Vector3RotateByQuaternion((Vector3){ 0.16f * sx, -0.42f, 0.89f }, turn),
             Vector3RotateByQuaternion((Vector3){ 0.86f * sx, 0.08f, -0.50f }, turn), 0.20f);
    for (int i = 0; i < 5; i++) {
        int b = base[i];
        if (b < 0 || b + 20 >= MODEL_BONECOUNT(model)) continue;
        plantFinger(pose, b, b + 10, b + 20, outsideBall(ball, pose[b].translation), outsideBall(ball, pose[b + 10].translation),
                    outsideBall(ball, pose[b + 20].translation));
        plantFingerClear(pose, b, b + 10, b + 20, ball, pose[b].translation, pose[b + 10].translation, pose[b + 20].translation);
    }
}
/* Lay a palm on the ball where `n` points out from its centre, the fingers running forward round it. */
static Vector3 palmOn(Vector3 ball, Vector3 n, Vector3 *finger)
{
    n = Vector3Normalize(n);
    *finger = Vector3Normalize(Vector3Subtract((Vector3){ 0, 0, 1 }, Vector3Scale(n, n.z)));
    return Vector3Subtract(Vector3Add(ball, Vector3Scale(n, BALL_R + 0.034f)), Vector3Scale(*finger, 0.080f));
}
/* Both hands on it: round the sides and behind, the front of the ball showing. */
#define GRIP_SIDE(sx) ((Vector3){ (sx) * 0.90f, -0.22f, -0.38f })
/* Finger joints in the grip solver's layout: 10 chains × base, middle, tip. */
static int gripCollect(const Transform *pose, float *joints, int maxFingers)
{
    int n = 0, h, g, k;
    for (h = 0; h < 2; h++) {
        for (g = 0; g < 5; g++) {
            int b = msFingerBase[h][g];
            if (b < 0 || b + 20 >= MODEL_BONECOUNT(model) || n >= maxFingers) continue;
            for (k = 0; k < 3; k++) {
                Vector3 p = pose[b + k * 10].translation;
                joints[n * 9 + k * 3 + 0] = p.x;
                joints[n * 9 + k * 3 + 1] = p.y;
                joints[n * 9 + k * 3 + 2] = p.z;
            }
            n++;
        }
    }
    return n;
}
static void gripPalmNormal(const Transform *pose, Vector3 ball, float palm[3], float normal[3])
{
    Vector3 wl = pose[boneHandL].translation, wr = pose[boneHandR].translation;
    Vector3 chest = boneSpine >= 0 ? pose[boneSpine].translation : wl;
    Vector3 n = Vector3Subtract(ball, chest);
    float len;
    palm[0] = (wl.x + wr.x) * 0.5f;
    palm[1] = (wl.y + wr.y) * 0.5f;
    palm[2] = (wl.z + wr.z) * 0.5f;
    len = Vector3Length(n);
    if (len < 1e-4f) n = (Vector3){ 0.0f, 0.0f, 1.0f };
    else n = Vector3Scale(n, 1.0f / len);
    normal[0] = n.x; normal[1] = n.y; normal[2] = n.z;
}
/* Open fingers that curl through the leather and, if a joint is still inside,
 * push the ball out. A cradle that already clears is left where it is. */
/* Fingertip skin sticks about 3 cm past the last bone on the squad mesh. */
#define GRIP_SKIN_M 0.030f
/* Ball only: the pose is already drawn, so the leather moves off the joints. */
static Vector3 gripSeatBall(const Transform *pose, Vector3 ball)
{
    float joints[10 * 9];
    float b[3], palm[3], normal[3];
    int n;
    if (boneHandL < 0 || boneHandR < 0) return ball;
    n = gripCollect(pose, joints, 10);
    if (n <= 0) return ball;
    b[0] = ball.x; b[1] = ball.y; b[2] = ball.z;
    gripPalmNormal(pose, ball, palm, normal);
    grip_contact_place_ball(b, BALL_R, ballClear + GRIP_SKIN_M, palm, normal, joints, n * 3, 1);
    return (Vector3){ b[0], b[1], b[2] };
}
/* Open curled fingers, then keep the ball on the leather. */
static Vector3 gripSettlePose(Transform *pose, Vector3 ball)
{
    float joints[10 * 9];
    float b[3], palm[3], normal[3];
    float skin = ballClear + GRIP_SKIN_M;
    int n, i, h, g;
    if (boneHandL < 0 || boneHandR < 0) return ball;
    n = gripCollect(pose, joints, 10);
    if (n <= 0) return ball;
    b[0] = ball.x; b[1] = ball.y; b[2] = ball.z;
    gripPalmNormal(pose, ball, palm, normal);
    grip_contact_solve(b, BALL_R, skin, palm, normal, joints, n, 1);
    i = 0;
    for (h = 0; h < 2; h++) {
        for (g = 0; g < 5 && i < n; g++) {
            int bone = msFingerBase[h][g];
            Vector3 p1, p2, p3;
            if (bone < 0 || bone + 20 >= MODEL_BONECOUNT(model)) continue;
            p1 = (Vector3){ joints[i * 9 + 0], joints[i * 9 + 1], joints[i * 9 + 2] };
            p2 = (Vector3){ joints[i * 9 + 3], joints[i * 9 + 4], joints[i * 9 + 5] };
            p3 = (Vector3){ joints[i * 9 + 6], joints[i * 9 + 7], joints[i * 9 + 8] };
            plantFinger(pose, bone, bone + 10, bone + 20, p1, p2, p3);
            i++;
        }
    }
    return (Vector3){ b[0], b[1], b[2] };
}
static float carrierFendTarget(const AnimState *s, float *outSide)
{
    int idx = (int)(s - as), team, pi, oppTeam;
    const GamePlayer *p;
    float target, bestThreat = 0.0f, side = 1.0f, yaw, c, sn;
    if (outSide) *outSide = 1.0f;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE) return 0.0f;
    team = idx / GAME_TEAM_SIZE;
    pi = idx % GAME_TEAM_SIZE;
    if (game.ball_team != team || game.ball_player != pi) return 0.0f;
    p = &game.players[team][pi];
    if (p->stop_time > 0.0f) return 0.0f;           /* both hands on it */
    if (p->push_time > 0.0f && p->push_with) {      /* the near hand goes to him, the ball into the other arm */
        const GamePlayer *o = &game.players[1 - team][p->push_with - 1];
        if (outSide) *outSide = (o->x - p->x) * cosf(s->bodyYaw) - (o->z - p->z) * sinf(s->bodyYaw) >= 0.0f ? 1.0f : -1.0f;
        return 1.0f;
    }
    if (p->shoulder_time > 0.0f) return 0.0f;       /* shoulder to shoulder: the arm is in, not out */
    target = fmaxf(s->shieldWeight, s->contactWeight);
    if (p->shielding) target = fmaxf(target, 1.0f);
    yaw = s->yawInit ? s->bodyYaw : ((p->facing_x * p->facing_x + p->facing_z * p->facing_z > 1e-4f)
                                     ? atan2f(p->facing_x, p->facing_z) : 0.0f);
    c = cosf(yaw);
    sn = sinf(yaw);
    oppTeam = 1 - team;
    for (int j = 0; j < GAME_TEAM_SIZE; ++j) {
        const GamePlayer *opp = &game.players[oppTeam][j];
        float dx = opp->x - p->x, dz = opp->z - p->z;
        float dist = hypotf(dx, dz), threat = 0.0f;
        if (opp->action == GAME_ACT_TACKLE || opp->action == GAME_ACT_TRIP) {
            if (dist < 2.15f) threat = Clamp((2.15f - dist) / 0.65f, 0.0f, 1.0f);
        } else if (dist < 1.55f) {
            threat = Clamp((1.55f - dist) / 0.45f, 0.0f, 1.0f);
        }
        if (threat > bestThreat) {
            float localX = dx * c - dz * sn;
            bestThreat = threat;
            if (fabsf(localX) > 0.08f) side = (localX >= 0.0f) ? 1.0f : -1.0f;
        }
    }
    if (outSide) *outSide = side;
    return fmaxf(target, bestThreat);
}
/* Kicks that must come off the ground: the ball lies on the grass while he gets ready, not in his arms. */
static int ballOnTheGrass(int team, int idx)
{
    return game.restart_pending && game.ball_team == team && game.ball_player == idx &&
           game.players[team][idx].action == GAME_ACT_NONE && haveModel &&
           (game.restart_type == GAME_RESTART_KICKOUT || game.restart_type == GAME_RESTART_PENALTY ||
            game.restart_type == GAME_RESTART_FORTY_FIVE || freeOnGround(team, idx));
}
static float cradleWeight(const AnimState *s)
{
    int idx = (int)(s - as), team, pi;
    const GamePlayer *p;
    float dur, u;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE) return 0.0f;
    team = idx / GAME_TEAM_SIZE;
    pi = idx % GAME_TEAM_SIZE;
    if (game.ball_team != team || game.ball_player != pi) return 0.0f;
    p = &game.players[team][pi];
    if (p->action == GAME_ACT_SOLO || p->action == GAME_ACT_BOUNCE) {
        /* Hands let go while the ball is on the foot or the ground, then close again. */
        float dur = game_action_duration(p->action);
        float u = dur > 0.05f ? p->action_time / dur : 0.0f;
        if (p->action == GAME_ACT_SOLO) {
            if (u < 0.28f) return 1.0f;
            if (u < 0.62f) return 0.0f;
            return Clamp((u - 0.62f) / 0.25f, 0.0f, 1.0f);
        }
        if (u < 0.12f) return 1.0f;
        if (u < 0.72f) return 0.0f;
        return Clamp((u - 0.72f) / 0.28f, 0.0f, 1.0f);
    }
    if (p->action == GAME_ACT_NONE) return ballOnTheGrass(team, pi) ? 0.0f : 1.0f;
    if ((p->action == GAME_ACT_DIVE && useMeshy) || s->saveOn) return 1.0f;       /* he has caught it: keeperSave() brings it into his chest */
    /* a hand-pass or a kick starts from the way he was holding it: strikeHandpass() and strikeFromHands() take the
     * hands from here, or they would jump to the clip's for a frame or two */
    if (p->action == GAME_ACT_HANDPASS || (p->action == GAME_ACT_KICK && useMeshy))
        return p->action_time < game_action_contact(p->action) * 0.6f ? 1.0f : 0.0f;
    if (p->action != GAME_ACT_CATCH && p->action != GAME_ACT_PICKUP) return 0.0f;
    dur = game_action_duration(p->action);
    u = dur > 0.05f ? p->action_time / dur : 1.0f;
    if (u < 0.50f) return 0.0f;
    return Clamp((u - 0.50f) / 0.50f, 0.0f, 1.0f);
}
/* Pulling up dead and turning back with a man at his shoulder (carry_stop() in game.c): how deep in it he is. */
static float stopAt(const AnimState *s)
{
    int idx = (int)(s - as);
    return idx < 0 || idx >= 2 * GAME_TEAM_SIZE ? 0.0f : fmaxf(game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE].stop_time, 0.0f);
}
static float stopShare(const AnimState *s)
{
    float t = stopAt(s);
    return am_smoothstep((t - 0.04f) / 0.14f) * (1.0f - am_smoothstep((t - 0.74f) / 0.24f));
}
static float stopSink(const AnimState *s)
{
    float t = stopAt(s);
    return am_smoothstep((t - 0.10f) / 0.30f) * (1.0f - am_smoothstep((t - 0.66f) / 0.32f));
}
/* Offset is used only by offline experiments; gameplay passes zero. */
static void cradleBallWithSprintOffset(AnimState *s, int clip, Vector3 sprintOffset)
{
    float w = cradleWeight(s);
    Transform saved[MAX_BONES];
    Vector3 chest, ball, curl;
    float tuck, fend, fendSide = 1.0f, fendBlend = 0.0f;
    int hasSprintOffset = (sprintOffset.x != 0 || sprintOffset.y != 0 || sprintOffset.z != 0);
    int nb, i;
    (void)clip;
    s->cradleValid = 0;
    if (w <= 0.0f || boneArmUL < 0 || boneHandL < 0 || boneSpine < 0) return;
    nb = MODEL_BONECOUNT(model);
    memcpy(saved, s->pose, sizeof(Transform) * (size_t)nb);
    tuck = Clamp((s->speed - 4.2f) / 3.2f, 0.0f, 1.0f);   /* walk: out front, run: slightly tighter in front */
    chest = s->pose[boneSpine].translation;

    /* Uncontested running holds the ball in both hands in front; when a tackler
     * closes in or the carrier shields, secure in one hand and fend with the other. */
    fend = hasSprintOffset ? 0.0f : fmaxf(s->fendWeight, carrierFendTarget(s, &fendSide));
    if (!hasSprintOffset && s->fendWeight > 0.05f && fabsf(s->fendSide) > 0.5f)
        fendSide = s->fendSide >= 0.0f ? 1.0f : -1.0f;
    fendBlend = hasSprintOffset ? 0.0f : Clamp((fend - 0.15f) / 0.50f, 0.0f, 1.0f);

    /* Two-handed front carry (used at all speeds when uncontested). */
    ball = (Vector3){
        chest.x + Lerp(0.0f, -0.02f, tuck),
        chest.y - Lerp(0.10f, 0.03f, tuck),
        chest.z + Lerp(0.20f, 0.17f, tuck)
    };
    {
        int sIdx = (int)(s - as);
        if (sIdx >= 0 && sIdx < 2 * GAME_TEAM_SIZE) {
            const GamePlayer *sp = &game.players[sIdx / GAME_TEAM_SIZE][sIdx % GAME_TEAM_SIZE];
            if (sp->action == GAME_ACT_SOLO) {
                float sd = game_action_duration(GAME_ACT_SOLO);
                float soloU = sd > 0.05f ? Clamp(sp->action_time / sd, 0.0f, 1.0f) : 0.0f;
                float dropPhase = soloU < 0.28f ? Clamp(soloU / 0.28f, 0.0f, 1.0f)
                                                : 1.0f - Clamp((soloU - 0.62f) / 0.25f, 0.0f, 1.0f);
                ball.y -= 0.22f * dropPhase;
                ball.z += 0.14f * dropPhase;
            }
        }
    }
    ball.y -= 0.17f * stopSink(s);      /* he comes round and up with it low */
    ball.z += 0.05f * stopSink(s);
    curl = (Vector3){ ball.x, ball.y + 0.05f, ball.z + 0.03f };
    {
        Vector3 fL, fR;
        Vector3 wL = palmOn(ball, GRIP_SIDE(1.0f), &fL), wR = palmOn(ball, GRIP_SIDE(-1.0f), &fR);
        if (hasSprintOffset && tuck >= 0.55f)
            wR = Vector3Add(wR, sprintOffset);
        solveArm(s->pose, boneArmUL, boneArmLL, boneHandL, boneMidL, wL,
                 (Vector3){ 1.0f, -0.45f, -0.15f }, curl);
        solveArm(s->pose, boneArmUR, boneArmLR, boneHandR, boneMidR, wR,
                 (Vector3){ -1.0f, -0.45f, -0.15f }, curl);
        orientHand(s->pose, boneHandL, 1.0f, s->pose[boneHandL].translation, fL, Vector3Normalize(GRIP_SIDE(1.0f)));
        orientHand(s->pose, boneHandR, -1.0f, s->pose[boneHandR].translation, fR, Vector3Normalize(GRIP_SIDE(-1.0f)));
    }
    wrapHand(s->pose, 1, ball);
    wrapHand(s->pose, -1, ball);

    if (fendBlend > 0.01f) {
        Transform twoHandPose[MAX_BONES];
        Vector3 twoBall = ball;
        float ballSide = -fendSide;
        Vector3 fendBall = {
            chest.x + ballSide * 0.12f,
            chest.y - 0.03f,
            chest.z + 0.16f
        };
        Vector3 fendCurl = { fendBall.x, fendBall.y + 0.04f, fendBall.z + 0.02f };
        Vector3 holdWrist = outsideBall(fendBall, (Vector3){ fendBall.x + ballSide * 0.165f, fendBall.y - 0.02f, fendBall.z - 0.01f });
        Vector3 fendWrist = {
            chest.x + fendSide * 0.36f,
            chest.y + 0.13f,
            chest.z + 0.36f
        };
        Vector3 fendOut = { -fendSide * 0.65f, -0.25f, -0.70f };
        Vector3 fendFinger = { fendSide * 0.25f, 0.85f, 0.45f };

        memcpy(twoHandPose, s->pose, sizeof(Transform) * (size_t)nb);
        memcpy(s->pose, saved, sizeof(Transform) * (size_t)nb);

        if (ballSide > 0.0f) {
            solveArm(s->pose, boneArmUL, boneArmLL, boneHandL, boneMidL, holdWrist,
                     (Vector3){ 0.7f, -0.35f, 0.15f }, fendCurl);
            orientHand(s->pose, boneHandL, 1.0f, s->pose[boneHandL].translation,
                       (Vector3){ -0.20f, 0.40f, 0.90f }, (Vector3){ 1.0f, 0.15f, -0.1f });
            wrapHand(s->pose, 1, fendBall);

            solveArm(s->pose, boneArmUR, boneArmLR, boneHandR, boneMidR, fendWrist,
                     (Vector3){ -0.75f, -0.25f, -0.35f }, fendWrist);
            orientHand(s->pose, boneHandR, -1.0f, s->pose[boneHandR].translation, fendFinger, fendOut);
            fingersFollowHand(s->pose, boneHandR, saved[boneHandR]);
        } else {
            solveArm(s->pose, boneArmUR, boneArmLR, boneHandR, boneMidR, holdWrist,
                     (Vector3){ -0.7f, -0.35f, 0.15f }, fendCurl);
            orientHand(s->pose, boneHandR, -1.0f, s->pose[boneHandR].translation,
                       (Vector3){ 0.20f, 0.40f, 0.90f }, (Vector3){ -1.0f, 0.15f, -0.1f });
            wrapHand(s->pose, -1, fendBall);

            solveArm(s->pose, boneArmUL, boneArmLL, boneHandL, boneMidL, fendWrist,
                     (Vector3){ 0.75f, -0.25f, -0.35f }, fendWrist);
            orientHand(s->pose, boneHandL, 1.0f, s->pose[boneHandL].translation, fendFinger, fendOut);
            fingersFollowHand(s->pose, boneHandL, saved[boneHandL]);
        }

        if (fendBlend < 0.999f) {
            for (i = 0; i < nb; i++) {
                if (!boneUnder(i, boneArmUL) && !boneUnder(i, boneArmUR)) continue;
                s->pose[i].translation = Vector3Lerp(twoHandPose[i].translation, s->pose[i].translation, fendBlend);
                s->pose[i].rotation = QuaternionSlerp(twoHandPose[i].rotation, s->pose[i].rotation, fendBlend);
            }
        }
        ball = Vector3Lerp(twoBall, fendBall, fendBlend);
    }

    if (w < 0.999f) {
        for (i = 0; i < nb; i++) {
            if (!boneUnder(i, boneArmUL) && !boneUnder(i, boneArmUR)) continue;
            s->pose[i].translation = Vector3Lerp(saved[i].translation, s->pose[i].translation, w);
            s->pose[i].rotation = QuaternionSlerp(saved[i].rotation, s->pose[i].rotation, w);
        }
    }
    /* The blend can pull a fingertip back through the leather. Seat it on the
     * ball, and keep the drawn centre on that same point. */
    ball = gripSettlePose(s->pose, ball);
    s->cradleCenter = ball;
    s->cradleValid = 1;
}
static int gripReviewProbe;
/* Scripted and headless comparison only; never enabled by normal gameplay. */
static void diagnosticGrip(AnimState *s, int clip, Vector3 offset, float follow, int replant)
{
    /* The fingers go with the wrist since they are laid on the ball from the hand; `follow` is what allows the re-plant. */
    cradleBallWithSprintOffset(s,clip,offset);
    if (follow <= 0) return;
    if (replant && s->cradleValid) {
        const int fingers[]={27,28,30,29,31};
        for (int i=0;i<5;++i) {
            int b=fingers[i];
            plantFingerClear(s->pose,b,b+10,b+20,s->cradleCenter,
                             s->pose[b].translation,s->pose[b+10].translation,s->pose[b+20].translation);
        }
    }
}

static Vector3 handpassBallLocal(const AnimState *s)
{
    if (s->passOn) return s->passBall;
    Vector3 hl = s->pose[boneHandL].translation;
    Vector3 hr = s->pose[boneHandR].translation;
    return (Vector3){ (hl.x + hr.x) * 0.5f, (hl.y + hr.y) * 0.5f + 0.05f, (hl.z + hr.z) * 0.5f + 0.11f };
}

/* The hand-pass as it is coached: the ball sits still on the palm of one hand, the other swings back past the
 * hip and comes through underneath to strike it with the closed fist, and follows on after the pass. The legs
 * and trunk stay with whatever he is doing. Both hands pushing it from the chest is a throw, and a free. */
#define PASS_HOLD_HIGH 0.10f        /* metres above the hips */
#define PASS_HOLD_FRONT 0.38f
#define PASS_FIST 0.085f            /* wrist to the face of the fist */
static void strikeHandpass(AnimState *s)
{
    int idx = (int)(s - as), side, b, nb = MODEL_BONECOUNT(model), left;
    const int upper[2] = { boneArmUL, boneArmUR }, lower[2] = { boneArmLL, boneArmLR }, hand[2] = { boneHandL, boneHandR };
    const GamePlayer *p;
    float t, contact, end, in, out, sx;
    Vector3 dir, away, ball, rest, shoulder, back, hit, through, wrist, finger, face;
    Transform was[MAX_BONES], before;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    if (p->action != GAME_ACT_HANDPASS || bonePelvis < 0) { s->passOn = 0; return; }
    for (side = 0; side < 2; side++) if (upper[side] < 0 || lower[side] < 0 || hand[side] < 0) return;
    t = p->action_time;
    contact = game_action_contact(GAME_ACT_HANDPASS);
    end = game_action_duration(GAME_ACT_HANDPASS);
    /* the way it is going, as he sees it: never more than square across him */
    dir = Vector3RotateByAxisAngle((Vector3){ p->release_dx, 0, p->release_dz }, (Vector3){ 0, 1, 0 }, -s->bodyYaw);
    if (dir.x * dir.x + dir.z * dir.z < 1e-4f) dir = (Vector3){ 0, 0, 1 };
    { float a = Clamp(atan2f(dir.x, dir.z), -1.25f, 1.25f); dir = (Vector3){ sinf(a), 0, cosf(a) }; }
    if (!s->passOn || t < s->passTime) {
        Vector3 mid = Vector3Lerp(s->pose[boneHandL].translation, s->pose[boneHandR].translation, 0.5f);
        s->passOn = 1;
        s->passFrom = s->cradleValid ? s->cradleCenter : (Vector3){ mid.x, mid.y + 0.05f, mid.z + 0.08f };
        s->passLeft = dir.x < -0.35f || (dir.x < 0.35f && game_left_footed(idx % GAME_TEAM_SIZE));     /* across his body */
    }
    s->passTime = t;
    left = s->passLeft;
    side = left ? 0 : 1;
    sx = left ? 1.0f : -1.0f;       /* model +x is his left */
    memcpy(was, s->pose, sizeof(Transform) * (size_t)nb);
    in = am_smoothstep(t / (contact * 0.55f));
    out = 1.0f - am_smoothstep((t - contact - 0.24f) / fmaxf(end - contact - 0.24f, 0.05f));

    rest = s->pose[bonePelvis].translation;
    rest = Vector3Add(rest, (Vector3){ -sx * 0.07f + dir.x * 0.10f, PASS_HOLD_HIGH, PASS_HOLD_FRONT });
    ball = Vector3Lerp(s->passFrom, rest, in);
    s->passBall = ball;

    /* the hand it sits on: palm up under it, and it does not move */
    away = Vector3Add(ball, (Vector3){ -sx * 0.045f, -(BALL_R + 0.045f), -0.085f });
    if (t > contact) away.y -= 0.10f * am_smoothstep((t - contact) / 0.30f);
    before = s->pose[hand[1 - side]];
    solveArm(s->pose, upper[1 - side], lower[1 - side], hand[1 - side], -1, away, (Vector3){ -sx * 0.55f, -0.75f, -0.35f }, away);
    finger = (Vector3){ sx * 0.30f, 0.10f, 0.95f };
    orientHand(s->pose, hand[1 - side], -sx, s->pose[hand[1 - side]].translation, finger, (Vector3){ -sx * 0.12f, -1.0f, 0.10f });
    fingersFollowHand(s->pose, hand[1 - side], before);

    /* the hand that strikes: back past the hip, through the ball from underneath, and on after it */
    shoulder = s->pose[upper[side]].translation;
    back = (Vector3){ shoulder.x + sx * 0.13f - dir.x * 0.12f, shoulder.y - 0.36f, shoulder.z - 0.40f };
    hit = Vector3Add(ball, Vector3Scale(Vector3Normalize((Vector3){ dir.x, 0.42f, dir.z }), -(BALL_R + PASS_FIST)));
    through = Vector3Add(hit, (Vector3){ dir.x * 0.30f, 0.30f, dir.z * 0.30f });
    if (t < contact * 0.5f) {
        float u = am_smoothstep(t / (contact * 0.5f));
        wrist = Vector3Lerp(was[hand[side]].translation, back, u);
        wrist.y -= 0.10f * sinf(u * PI);
    } else if (t < contact) {       /* gathers speed all the way to the ball, under the elbow */
        float u = (t - contact * 0.5f) / (contact * 0.5f);
        u *= 0.35f + 0.65f * u;
        wrist = Vector3Lerp(back, hit, u);
        wrist.y -= 0.13f * sinf(u * PI);
    } else {
        float u = 1.0f - powf(1.0f - Clamp((t - contact) / 0.20f, 0.0f, 1.0f), 2.0f);
        wrist = Vector3Lerp(hit, through, u);
    }
    before = s->pose[hand[side]];
    solveArm(s->pose, upper[side], lower[side], hand[side], -1, wrist, (Vector3){ sx * 0.45f, -0.35f, -0.80f }, wrist);
    /* knuckles on in line with the forearm, the heel and folded fingers towards the ball */
    finger = Vector3Normalize(Vector3Subtract(s->pose[hand[side]].translation, s->pose[lower[side]].translation));
    face = (Vector3){ dir.x, 0.55f, dir.z };
    face = Vector3Normalize(Vector3Subtract(face, Vector3Scale(finger, Vector3DotProduct(face, finger))));
    orientHand(s->pose, hand[side], sx, s->pose[hand[side]].translation, finger, Vector3Negate(face));
    fingersFollowHand(s->pose, hand[side], before);
    makeFist(s->pose, left, hand[side], finger, Vector3Negate(face), in);

    in *= out;
    if (in < 0.999f)
        for (b = 0; b < nb; b++) {
            if (!boneUnder(b, boneArmUL) && !boneUnder(b, boneArmUR)) continue;
            s->pose[b].translation = Vector3Lerp(was[b].translation, s->pose[b].translation, in);
            s->pose[b].rotation = QuaternionSlerp(was[b].rotation, s->pose[b].rotation, in);
        }
}

static void clearHandpassFingers(AnimState *s)
{
    static const int fingers[2][5] = {
        { 22, 23, 25, 24, 26 },
        { 27, 28, 30, 29, 31 }
    };
    int idx = (int)(s - as), team, pi;
    const GamePlayer *p;
    Vector3 ball;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || boneHandL < 0 || boneHandR < 0) return;
    team = idx / GAME_TEAM_SIZE;
    pi = idx % GAME_TEAM_SIZE;
    if (game.ball_team != team || game.ball_player != pi) return;
    p = &game.players[team][pi];
    if (p->action != GAME_ACT_HANDPASS || p->action_released ||
        p->action_time > game_action_contact(GAME_ACT_HANDPASS) + 1e-4f) return;
    ball = handpassBallLocal(s);
    for (int side = 0; side < 2; ++side) {
        for (int i = 0; i < 5; ++i) {
            int b = fingers[side][i];
            if (b + 20 >= MODEL_BONECOUNT(model)) continue;
            Vector3 p1 = s->pose[b].translation;
            Vector3 p2 = s->pose[b + 10].translation;
            Vector3 p3 = s->pose[b + 20].translation;
            float d = fminf(gripSegmentDistance(ball, p1, p2), gripSegmentDistance(ball, p2, p3));
            float minR = BALL_R + ballClear + 0.012f;
            if (d < minR) {
                if (d < minR / 1.45f) {
                    float scale = fminf((minR + 0.008f) / fmaxf(d, 0.025f), 2.4f);
                    p1 = Vector3Add(ball, Vector3Scale(Vector3Subtract(p1, ball), scale));
                    p2 = Vector3Add(ball, Vector3Scale(Vector3Subtract(p2, ball), scale));
                    p3 = Vector3Add(ball, Vector3Scale(Vector3Subtract(p3, ball), scale));
                    plantFinger(s->pose, b, b + 10, b + 20, p1, p2, p3);
                } else {
                    plantFingerClear(s->pose, b, b + 10, b + 20, ball, p1, p2, p3);
                }
            }
        }
    }
}

static void cradleBall(AnimState *s, int clip)
{
    if (gripReviewProbe && s == &as[9] && s->speed >= 5.96f &&
        game.ball_team == 0 && game.ball_player == 9 && game.players[0][9].action == GAME_ACT_NONE)
        diagnosticGrip(s, clip, (Vector3){-.08f, 0, -.08f}, 1, 1);
    else
        cradleBallWithSprintOffset(s, clip, (Vector3){0, 0, 0});
}

#if RAYLIB_VERSION_MAJOR >= 6
static Matrix invBind[MAX_BONES];
static int invBindReady;
static Matrix trsOf(Transform t)
{
    return MatrixMultiply(MatrixMultiply(
               MatrixScale(t.scale.x, t.scale.y, t.scale.z),
               QuaternionToMatrix(t.rotation)),
           MatrixTranslate(t.translation.x, t.translation.y, t.translation.z));
}
static void cacheInvBind(void)
{
    int i, n;
    if (invBindReady) return;
    n = MODEL_BONECOUNT(model);
    for (i = 0; i < n; i++) invBind[i] = MatrixInvert(trsOf(model.skeleton.bindPose[i]));
    invBindReady = 1;
}
#endif
static void uploadPose(AnimState *s, Model *lm)
{
    int nb = MODEL_BONECOUNT(model);
#if RAYLIB_VERSION_MAJOR >= 6
    int i;
    cacheInvBind();
    if (gpuSkin) {
        for (i = 0; i < nb; i++)
            model.boneMatrices[i] = MatrixMultiply(invBind[i], trsOf(s->pose[i]));
    } else {
        static Transform *one[1];
        static ModelAnimation poseAnim;
        static int poseAnimReady;
        if (!poseAnimReady) { poseAnim = anims[clipIdx[C_IDLE]]; poseAnimReady = 1; }
        one[0] = s->pose;
        poseAnim.keyframeCount = 1;
        poseAnim.keyframePoses = one;
        UpdateModelAnimation(*lm, poseAnim, 0.0f);
    }
#else
    memcpy(scratchPose, s->pose, sizeof(Transform) * (size_t)nb);
    if (gpuSkin) UpdateModelAnimationBones(*lm, scratch, 0);
    else ANIM_UPDATE(*lm, scratch, 0);
#endif
}

static float wrapAngle(float a);
/* Stance foot stays on the ground point where it landed. The swing foot is the clip's.
 * Released when the leg cannot reach, which is the push-off, or when the clip lifts it.
 * Kicks, the solo and the toe-lift keep the authored foot. */
static int legBusy(const AnimState *s)
{
    int idx = (int)(s - as), act;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE) return 0;
    act = game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE].action;
    return stopShare(s) > 0.0f || act == GAME_ACT_KICK || act == GAME_ACT_FREE_KICK || act == GAME_ACT_KICKOUT ||
           act == GAME_ACT_GROUND_KICK || act == GAME_ACT_SOLO || act == GAME_ACT_PICKUP ||
           act == GAME_ACT_DIVE || act == GAME_ACT_FALL || act == GAME_ACT_TRIP || act == GAME_ACT_HOOK;
}
static int finite3(Vector3 v)
{
    return v.x == v.x && v.y == v.y && v.z == v.z && fabsf(v.x) < 80.0f && fabsf(v.y) < 80.0f && fabsf(v.z) < 80.0f;
}
/* Preserve the authored knee direction whenever it is forward of the
 * hip-to-ankle line. If a new IK target would flip it, use model-forward as a
 * stable pole instead. The imported player's forward axis is +Z. */
static Vector3 legPole(Vector3 hip, Vector3 knee, Vector3 target)
{
    Vector3 d = Vector3Subtract(target, hip), pole = Vector3Subtract(knee, hip);
    float length = Vector3Length(d);
    if (length < 1e-4f) return pole;
    d = Vector3Scale(d, 1.0f / length);
    pole = Vector3Subtract(pole, Vector3Scale(d, Vector3DotProduct(pole, d)));
    if (pole.z < 0.0f || Vector3Length(pole) < 1e-4f) {
        Vector3 forward = {0, 0, 1};
        Vector3 projected = Vector3Subtract(forward, Vector3Scale(d, d.z));
        if (Vector3Length(projected) >= 1e-4f) pole = projected;
    }
    return pole;
}
static void plantOne(AnimState *s, int side, int thigh, int calf, int foot, int toe, float dt)
{
    Vector3 hip, oldFoot, model, pole, worldFoot, wp, rel;
    float L1, L2, yaw, lift;
    Transform keepT, keepC, keepF, keepToe;
    if (thigh < 0 || calf < 0 || foot < 0) return;
    lift = s->pose[foot].translation.y;
    yaw = s->bodyYaw;
    worldFoot = Vector3Add(W(s->lastX, 0, s->lastZ),
                           Vector3RotateByAxisAngle(Vector3Scale(s->pose[foot].translation, bodySize(s)), (Vector3){ 0, 1, 0 }, yaw));
    if (lift > 0.185f) s->plantOn[side] = 0;
    if (!s->plantOn[side] && s->plantWeight[side] < .08f && lift <= 0.125f) {
        s->plantX[side] = worldFoot.x;
        s->plantZ[side] = worldFoot.z;
        s->plantOn[side] = 1;
    }
    if (!s->plantOn[side] && s->plantWeight[side] < .001f) { s->plantWeight[side] = 0; return; }
    wp = W(s->lastX, 0, s->lastZ);
    rel = (Vector3){ s->plantX[side] - wp.x, 0.08f, s->plantZ[side] - wp.z };
    model = Vector3Scale(Vector3RotateByAxisAngle(rel, (Vector3){ 0, 1, 0 }, -yaw), 1.0f / bodySize(s));
    model.y = 0.08f;
    hip = s->pose[thigh].translation;
    L1 = Vector3Distance(hip, s->pose[calf].translation);
    L2 = Vector3Distance(s->pose[calf].translation, s->pose[foot].translation);
    if (L1 < 0.05f || L2 < 0.05f) { s->plantOn[side] = 0; s->plantWeight[side] = 0; return; }
    if (Vector3Distance(hip, model) > (L1 + L2) * GA_LEG_MAX_REACH) s->plantOn[side] = 0;
    s->plantWeight[side] = am_smooth(s->plantWeight[side], s->plantOn[side] ? 1.f : 0.f, dt,
                                     s->plantOn[side] ? .025f : .040f);
    oldFoot = s->pose[foot].translation;
    model = Vector3Lerp(oldFoot, model, s->plantWeight[side]);
    { float distance = Vector3Distance(hip, model), reach = (L1 + L2) * GA_LEG_MAX_REACH;
      if (distance > reach) model = Vector3Add(hip, Vector3Scale(Vector3Subtract(model, hip), reach / distance)); }
    keepT = s->pose[thigh]; keepC = s->pose[calf]; keepF = s->pose[foot];
    keepToe = toe >= 0 ? s->pose[toe] : keepF;
    pole = legPole(hip, s->pose[calf].translation, model);
    {
        float root3[3] = { hip.x, hip.y, hip.z };
        float tgt3[3]  = { model.x, model.y, model.z };
        float pole3[3] = { pole.x, pole.y, pole.z };
        float mid3[3], end3[3];
        if (am_solve_two_bone_ik(root3, tgt3, pole3, L1, L2, GA_LEG_MAX_REACH, mid3, end3))
            model = (Vector3){ end3[0], end3[1], end3[2] };
    }
    oldFoot = s->pose[foot].translation;
    solveArm(s->pose, thigh, calf, foot, -1, model, pole, model);
    if (!finite3(s->pose[foot].translation) || !finite3(s->pose[calf].translation) ||
        Vector3Distance(hip, s->pose[foot].translation) > L1 + L2 + 0.02f) {
        s->pose[thigh] = keepT; s->pose[calf] = keepC; s->pose[foot] = keepF;
        if (toe >= 0) s->pose[toe] = keepToe;
        s->plantOn[side] = 0; s->plantWeight[side] = 0;
        return;
    }
    if (toe >= 0)
        s->pose[toe].translation = Vector3Add(s->pose[toe].translation, Vector3Subtract(s->pose[foot].translation, oldFoot));
}
static void stretchLeg(AnimState *s, int thigh, int calf, int foot, int toe, float scale)
{
    Vector3 hip, footP, delta, target, old;
    float L1, L2, reach, dist;
    if (thigh < 0 || calf < 0 || foot < 0 || scale < 1.04f) return;
    scale = fminf(scale, strideLimit(s->speed));
    if (scale < 1.04f) return;
    hip = s->pose[thigh].translation;
    footP = s->pose[foot].translation;
    delta = Vector3Subtract(footP, hip);
    delta.z *= scale;                 /* model +Z is the way he runs */
    target = Vector3Add(hip, delta);
    {   /* #1045: cap horizontal excursion at 45 deg from vertical (hip height
         * in pose space) so stride stretching cannot rotate the leg toward a
         * split. The reach clamp below preserves length but not direction,
         * which is how the near-horizontal legs in the Dec recordings arose. */
        float hx = target.x - hip.x, hz = target.z - hip.z;
        float horiz = hypotf(hx, hz), maxHoriz = fmaxf(hip.y, 0.05f);
        if (horiz > maxHoriz && horiz > 1e-4f) {
            float k = maxHoriz / horiz;
            target.x = hip.x + hx * k; target.z = hip.z + hz * k;
        }
    }
    L1 = Vector3Distance(hip, s->pose[calf].translation);
    L2 = Vector3Distance(s->pose[calf].translation, footP);
    reach = (L1 + L2) * GA_LEG_MAX_REACH;
    dist = Vector3Distance(hip, target);
    if (L1 < 0.05f || L2 < 0.05f || reach < 0.1f) return;
    if (dist > reach) target = Vector3Add(hip, Vector3Scale(Vector3Subtract(target, hip), reach / dist));
    old = footP;
    solveArm(s->pose, thigh, calf, foot, -1, target,
             legPole(hip, s->pose[calf].translation, target), target);
    if (toe >= 0)
        s->pose[toe].translation = Vector3Add(s->pose[toe].translation, Vector3Subtract(s->pose[foot].translation, old));
}
static void lengthenStride(AnimState *s)
{
    if (s->gaitWeight > 0.0f || s->strideScale < 1.04f || s->speed < 0.7f || legBusy(s)) return;
    stretchLeg(s, boneThighL, boneCalfL, boneFootL, boneToeL, s->strideScale);
    stretchLeg(s, boneThighR, boneCalfR, boneFootR, boneToeR, s->strideScale);
}
/* ---- support-foot hold (presentation only, #778 S3) --------------------- */
static float contactIkDriftBefore, contactIkDriftAfter, contactIkWorstBefore, contactIkWorstAfter;
static int contactIkSamples;

/* Which leg is planted while an action swings the other one. Hand actions use
 * both feet, so only the four kicks have an unambiguous support side. */
static int contactIkSupportSide(int action)
{
    int bone;
    if (action != GAME_ACT_KICK && action != GAME_ACT_FREE_KICK &&
        action != GAME_ACT_KICKOUT && action != GAME_ACT_GROUND_KICK) return -1;
    bone = actionFoot[action];
    if (bone == boneFootL && boneCalfR >= 0) return 1;   /* kicking left: hold right */
    if (bone == boneFootR && boneCalfL >= 0) return 0;
    return -1;
}

/* The drawn root gains the action path offset while the pose stays in-place, so
 * a planted support foot travels with the body. Pull it back by the same offset
 * (model space), fading out as the foot leaves plant height, and record how much
 * slide is left. The kicking leg is never touched. */
static void holdSupportFoot(Transform *pose, int thigh, int calf, int foot, int toe,
                            float yaw, Vector3 offset)
{
    float before[3], target[3], off[3] = { offset.x, 0.0f, offset.z };
    float weight, L1, L2, reach, dist;
    Vector3 aim, old, hip;
    if (thigh < 0 || calf < 0 || foot < 0) return;
    before[0] = pose[foot].translation.x;
    before[1] = pose[foot].translation.y;
    before[2] = pose[foot].translation.z;
    contactIkDriftBefore = ga_contact_ik_drift(before, before, off, yaw);
    if (contactIkDriftBefore > contactIkWorstBefore) contactIkWorstBefore = contactIkDriftBefore;
    if (contactIkDriftBefore < 1e-4f) { contactIkDriftAfter = 0.0f; return; }   /* nothing to hold */
    weight = ga_contact_ik_weight(before[1]);
    if (weight <= 0.0f) { contactIkDriftAfter = contactIkDriftBefore; return; }
    ga_contact_ik_target(before, off, yaw, target);
    target[0] = before[0] + (target[0] - before[0]) * weight;
    target[1] = before[1];
    target[2] = before[2] + (target[2] - before[2]) * weight;
    hip = pose[thigh].translation;
    L1 = Vector3Distance(hip, pose[calf].translation);
    L2 = Vector3Distance(pose[calf].translation, pose[foot].translation);
    if (L1 < 0.05f || L2 < 0.05f) { contactIkDriftAfter = contactIkDriftBefore; return; }
    reach = (L1 + L2) * GA_LEG_MAX_REACH;
    aim = (Vector3){ target[0], target[1], target[2] };
    dist = Vector3Distance(hip, aim);
    if (dist > reach) aim = Vector3Add(hip, Vector3Scale(Vector3Subtract(aim, hip), reach / dist));
    old = pose[foot].translation;
    solveArm(pose, thigh, calf, foot, -1, aim, legPole(hip, pose[calf].translation, aim), aim);
    if (toe >= 0)
        pose[toe].translation = Vector3Add(pose[toe].translation, Vector3Subtract(pose[foot].translation, old));
    { float after[3] = { pose[foot].translation.x, pose[foot].translation.y, pose[foot].translation.z };
      contactIkDriftAfter = ga_contact_ik_drift(before, after, off, yaw); }
    if (contactIkDriftAfter > contactIkWorstAfter) contactIkWorstAfter = contactIkDriftAfter;
    ++contactIkSamples;
}

/* A kick off the deck (kick-out, free, sideline). The clips were captured without a ball, and their boot passes
 * 20 cm or so over one lying on the grass. The striking leg is brought to it for the moment of contact: how far is
 * read once from the contact pose, and it eases in over the downswing and out again in the follow-through. The
 * ball, the standing leg and the release are not touched. */
#define PLACED_BOOT_GAP 0.14f   /* metres from the middle of the ball to the line of the boot when they touch */
#define PLACED_EASE_IN 0.16f    /* seconds of downswing over which the leg comes to the ball */
#define PLACED_EASE_OUT 0.12f
static void meetPlacedBall(AnimState *s, int action, float actionTime)
{
    int foot = actionFoot[action], left = foot == boneFootL;
    int thigh = left ? boneThighL : boneThighR, calf = left ? boneCalfL : boneCalfR, toe = left ? boneToeL : boneToeR;
    float t = actionTime - game_action_contact(action), w, gap, along, reach, L1, L2, low;
    Vector3 ball, ankle, tip, line, near, move, hip, target, old;
    Transform *at;
    if (foot < 0 || thigh < 0 || calf < 0 || toe < 0 || s->poseClip != ACTION_CLIPS[action].clip) return;
    w = t < 0.0f ? 1.0f + t / PLACED_EASE_IN : 1.0f - t / PLACED_EASE_OUT;
    if (w <= 0.0f) return;
    w = w * w * (3.0f - 2.0f * w);
    at = clipPose(s->poseClip, actionContactClip[action]);
    ankle = at[foot].translation;
    tip = at[toe].translation;
    ball = (Vector3){ actionContactPos[action].x, BALL_R, actionContactPos[action].z + 0.08f };
    line = Vector3Subtract(tip, ankle);
    along = Clamp(Vector3DotProduct(Vector3Subtract(ball, ankle), line) / fmaxf(Vector3DotProduct(line, line), 1e-5f), 0.0f, 1.0f);
    near = Vector3Add(ankle, Vector3Scale(line, along));
    move = Vector3Subtract(ball, near);
    gap = Vector3Length(move);
    if (gap <= PLACED_BOOT_GAP) return;
    move = Vector3Scale(move, (1.0f - PLACED_BOOT_GAP / gap) * w);
    low = fminf(s->pose[foot].translation.y - 0.07f, s->pose[toe].translation.y - 0.02f);   /* never into the grass */
    if (move.y < -low) move.y = fminf(-low, 0.0f);
    hip = s->pose[thigh].translation;
    L1 = Vector3Distance(hip, s->pose[calf].translation);
    L2 = Vector3Distance(s->pose[calf].translation, s->pose[foot].translation);
    if (L1 < 0.05f || L2 < 0.05f) return;
    old = s->pose[foot].translation;
    target = Vector3Add(old, move);
    reach = (L1 + L2) * GA_LEG_MAX_REACH;
    if (Vector3Distance(hip, target) > reach)
        target = Vector3Add(hip, Vector3Scale(Vector3Subtract(target, hip), reach / Vector3Distance(hip, target)));
    solveArm(s->pose, thigh, calf, foot, -1, target, legPole(hip, s->pose[calf].translation, target), target);
    s->pose[toe].translation = Vector3Add(s->pose[toe].translation, Vector3Subtract(s->pose[foot].translation, old));
}

static void plantFeet(AnimState *s, float dt)
{
    if (s->speed < 0.45f || s->gaitWeight > 0.0f || legBusy(s) || boneThighL < 0) {
        s->plantOn[0] = s->plantOn[1] = 0;
        s->plantWeight[0] = s->plantWeight[1] = 0;
        return;
    }
    plantOne(s, 0, boneThighL, boneCalfL, boneFootL, boneToeL, dt);
    plantOne(s, 1, boneThighR, boneCalfR, boneFootR, boneToeR, dt);
}
/* #1046: a running kick needs a planted standing foot. The clip was captured in place, so with
 * the body moving at about 4 m/s that foot skated through the strike. Put it down where the body
 * will be at contact, hold it there while the hips pass over it, then let it go. The body dips
 * a little so the leg can reach. The striking leg, the ball and the release are not touched. */
/* Which foot swings in the clip that is really playing (the kick picks its clip by loft), found
 * from the foot that travels further through contact. 0 left, 1 right. */
static int kickStandingSide(int clip)
{
    static signed char known[C_COUNT];      /* 0 not looked at, else side + 1 */
    if (clip < 0 || clip >= C_COUNT || clipIdx[clip] < 0) return -1;
    if (!known[clip]) {
        float at = clip == C_MZ_LOW_KICK ? 1.700f : actionContactClip[GAME_ACT_KICK];
        for (int k = 1; k < KICK_TAKES; k++) if (clip == KICK_CLIPS[k].clip || clip == KICK_CLIPS[k].left) at = KICK_CLIPS[k].contact;
        Transform *a = clipPose(clip, at - 0.10f), *b = clipPose(clip, at + 0.02f);
        float left = Vector3Distance(a[boneFootL].translation, b[boneFootL].translation);
        float right = Vector3Distance(a[boneFootR].translation, b[boneFootR].translation);
        known[clip] = left > right ? 2 : 1;     /* the other one stands */
    }
    return known[clip] - 1;
}
#define KICK_PLANT_HALF 0.10f   /* s held each side of contact */
#define KICK_PLANT_EASE 0.05f
#define KICK_PLANT_DIP 0.092f
/* Running: the boot that is down does not move or turn on the grass until it leaves it. runGait() has it right for a man
 * going straight at a steady speed; this is for the rest of the time. */
static ArenaGaitParams gaitFor(const AnimState *s, float leg);
#define GRIP_SLOW 0.12f             /* and this much more at a walk: his legs are not at full stretch */
#define GRIP_MOST 0.20f             /* metres */
static void shiftBoot(AnimState *s, int side, float dx, float dz, float up, float round, float w)
{
    const int thigh = side ? boneThighR : boneThighL, calf = side ? boneCalfR : boneCalfL, foot = side ? boneFootR : boneFootL, toe = side ? boneToeR : boneToeL;
    Vector3 old = s->pose[foot].translation, hip = s->pose[thigh].translation, by, to;
    float reach, drop, flat, d;
    Quaternion turn;
    if (fabsf(dx) + fabsf(dz) + fabsf(up) + fabsf(round) < 1e-4f) return;
    by = Vector3RotateByAxisAngle((Vector3){ dx, 0, dz }, (Vector3){ 0, 1, 0 }, -s->bodyYaw);
    by.y = up;
    to = Vector3Add(old, Vector3Scale(by, w / bodySize(s)));
    reach = (Vector3Distance(hip, s->pose[calf].translation) + Vector3Distance(s->pose[calf].translation, old)) * GA_LEG_MAX_REACH;
    drop = hip.y - to.y; flat = sqrtf(fmaxf(reach * reach - drop * drop, 0.0f));
    dx = to.x - hip.x; dz = to.z - hip.z; d = sqrtf(dx * dx + dz * dz);
    if (d > flat && d > 1e-4f) { to.x = hip.x + dx / d * flat; to.z = hip.z + dz / d * flat; }      /* along the grass, not up off it */
    solveArm(s->pose, thigh, calf, foot, -1, to, legPole(hip, s->pose[calf].translation, to), to);
    turn = QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, round * w);
    s->pose[foot].rotation = QuaternionNormalize(QuaternionMultiply(turn, s->pose[foot].rotation));
    if (toe >= 0) {
        s->pose[toe].translation = Vector3Add(s->pose[foot].translation, Vector3RotateByQuaternion(Vector3Subtract(s->pose[toe].translation, old), turn));
        s->pose[toe].rotation = QuaternionNormalize(QuaternionMultiply(turn, s->pose[toe].rotation));
    }
}
static Vector3 bootAt(const AnimState *s, int foot)
{
    Vector3 at = Vector3RotateByAxisAngle(Vector3Scale(s->pose[foot].translation, bodySize(s)), (Vector3){ 0, 1, 0 }, s->bodyYaw);
    return (Vector3){ s->lastX + at.x, at.y, s->lastZ + at.z };
}
static void gripTheGrass(AnimState *s, float dt)
{
    int idx = (int)(s - as), side;
    const int foot[2] = { boneFootL, boneFootR };
    float w = am_smoothstep((s->gaitWeight - 0.45f) / 0.40f);
    ArenaGaitParams g;
    if (boneThighL < 0 || boneThighR < 0 || boneCalfL < 0 || boneCalfR < 0 || foot[0] < 0 || foot[1] < 0) return;
    if (s->leapOn) w = 1.0f;        /* up and coming down: he lands on boots that stay where they land */
    if (w <= 0.0f || (idx < 2 * GAME_TEAM_SIZE && game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE].action == GAME_ACT_KICK)) {
        memset(s->grip, 0, sizeof s->grip);
        return;
    }
    g = gaitFor(s, 0.863f);
    for (side = 0; side < 2; side++) {
        Vector3 at = bootAt(s, foot[side]);
        int down = s->leapOn && s->leapHas > 0.5f ? s->leapDown[side] :
                   arena_gait_foot(&g, s->gait + (side ? 0.5f : 0.0f)).down && s->soloFoot != foot[side] + 1;
        arena_foot_grip(&s->grip[side], down, at.x, at.z, s->bodyYaw, GRIP_MOST + GRIP_SLOW * (1.0f - am_smoothstep((s->speed - 1.6f) / 1.8f)), dt);
        shiftBoot(s, side, s->grip[side].dx, s->grip[side].dz, 0.0f, s->grip[side].turn, w);
    }
}
/* Standing: he turns and shuffles by picking his feet up, not by spinning on the grass. */
static void smallSteps(AnimState *s, float dt)
{
    int idx = (int)(s - as), side, off[2], own = idx < 2 * GAME_TEAM_SIZE;
    const GamePlayer *p = own ? &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE] : NULL;
    const int foot[2] = { boneFootL, boneFootR };
    float w = 1.0f - am_smoothstep((s->gaitWeight - 0.10f) / 0.45f), x[2], z[2];
    int busy = s->leapOn || s->turnedOn || s->bowled > 0.0f || s->liftKind != LIFT_NONE || legBusy(s) || s->clip == C_STUMBLE || (p && (p->jump_time > 0.0f || p->stumble_time > 0.0f));
    if (busy) plantFeet(s, dt);         /* the move has his legs: hold only what it puts down */
    else s->plantOn[0] = s->plantOn[1] = 0, s->plantWeight[0] = s->plantWeight[1] = 0.0f;
    if (boneThighL < 0 || boneThighR < 0 || boneCalfL < 0 || boneCalfR < 0 || foot[0] < 0 || foot[1] < 0) return;
    if (w <= 0.0f) { memset(&s->steps, 0, sizeof s->steps); return; }
    for (side = 0; side < 2; side++) {
        Vector3 at = bootAt(s, foot[side]);
        x[side] = at.x; z[side] = at.z;
        off[side] = busy || at.y > 0.14f;
    }
    arena_small_steps(&s->steps, x, z, off, s->bodyYaw, s->localVx * cosf(s->bodyYaw) + s->localVz * sinf(s->bodyYaw),
                      s->localVz * cosf(s->bodyYaw) - s->localVx * sinf(s->bodyYaw), dt);
    for (side = 0; side < 2; side++) shiftBoot(s, side, s->steps.foot[side].dx, s->steps.foot[side].dz, s->steps.foot[side].up, s->steps.foot[side].turn, w);
}
static void plantKickingBase(AnimState *s, int clip)
{
    int idx = (int)(s - as), side, thigh, calf, foot, toe, b;
    const GamePlayer *p;
    float contact, t, w, L1, L2, reach, distance;
    Vector3 root, local, hip, old;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    side = p->action == GAME_ACT_KICK && boneFootL >= 0 && boneFootR >= 0 ? kickStandingSide(clip) : -1;
    contact = game_action_contact(GAME_ACT_KICK);
    t = p->action_time;
    if (p->action != GAME_ACT_KICK || side < 0 || t < contact - KICK_PLANT_HALF - KICK_PLANT_EASE ||
        t > contact + KICK_PLANT_HALF + KICK_PLANT_EASE) {
        s->kickPlantOn = 0;
        return;
    }
    thigh = side ? boneThighR : boneThighL; calf = side ? boneCalfR : boneCalfL;
    foot = side ? boneFootR : boneFootL; toe = side ? boneToeR : boneToeL;
    if (thigh < 0 || calf < 0 || foot < 0 || bonePelvis < 0) return;
    root = W(s->lastX, 0, s->lastZ);
    if (!s->kickPlantOn) {
        /* beside where the ball will be struck, under where that hip will be */
        float left = fmaxf(contact - t, 0.0f);
        Vector3 at = Vector3RotateByAxisAngle((Vector3){ s->pose[foot].translation.x, 0, s->pose[thigh].translation.z },
                                              (Vector3){ 0, 1, 0 }, s->bodyYaw);
        at = Vector3Scale(at, bodySize(s));
        s->kickPlantX = root.x + at.x + p->vel_x * left * 0.94f;
        s->kickPlantZ = root.z + at.z + p->vel_z * left * 0.94f;
        s->kickPlantOn = 1;
    }
    w = am_smoothstep((t - (contact - KICK_PLANT_HALF - KICK_PLANT_EASE)) / KICK_PLANT_EASE) *
        (1.0f - am_smoothstep((t - contact - KICK_PLANT_HALF) / KICK_PLANT_EASE));
    if (w <= 0.0f) return;
    for (b = 0; b < MODEL_BONECOUNT(model); b++) s->pose[b].translation.y -= KICK_PLANT_DIP * w;
    local = Vector3RotateByAxisAngle((Vector3){ s->kickPlantX - root.x, 0, s->kickPlantZ - root.z },
                                     (Vector3){ 0, 1, 0 }, -s->bodyYaw);
    local = Vector3Scale(local, 1.0f / bodySize(s));
    local.y = 0.085f;
    old = s->pose[foot].translation;
    local = Vector3Lerp((Vector3){ old.x, old.y + KICK_PLANT_DIP * w, old.z }, local, w);      /* the hips dip, not the boot */
    hip = s->pose[thigh].translation;
    L1 = Vector3Distance(hip, s->pose[calf].translation);
    L2 = Vector3Distance(s->pose[calf].translation, old);
    if (L1 < 0.05f || L2 < 0.05f) return;
    reach = (L1 + L2) * GA_LEG_MAX_REACH;
    distance = Vector3Distance(hip, local);
    if (distance > reach) {      /* keep it on the grass: shorten along the ground, not up the leg */
        float drop = hip.y - local.y, flat = sqrtf(fmaxf(reach * reach - drop * drop, 0.0f));
        float dx = local.x - hip.x, dz = local.z - hip.z, d = sqrtf(dx * dx + dz * dz);
        if (d > 1e-4f && flat > 0.0f) { local.x = hip.x + dx / d * flat; local.z = hip.z + dz / d * flat; }
    }
    solveArm(s->pose, thigh, calf, foot, -1, local, legPole(hip, s->pose[calf].translation, local), local);
    if (toe >= 0)
        s->pose[toe].translation = Vector3Add(s->pose[toe].translation, Vector3Subtract(s->pose[foot].translation, old));
    /* nor does the boot swinging through dip into the grass */
    thigh = side ? boneThighL : boneThighR; calf = side ? boneCalfL : boneCalfR;
    foot = side ? boneFootL : boneFootR; toe = side ? boneToeL : boneToeR;
    if (thigh < 0 || calf < 0 || foot < 0 || s->pose[foot].translation.y >= 0.085f) return;
    old = s->pose[foot].translation;
    local = (Vector3){ old.x, 0.085f, old.z };
    solveArm(s->pose, thigh, calf, foot, -1, local, legPole(s->pose[thigh].translation, s->pose[calf].translation, local), local);
    if (toe >= 0)
        s->pose[toe].translation = Vector3Add(s->pose[toe].translation, Vector3Subtract(s->pose[foot].translation, old));
}
/* Small extra swing about each shoulder, phase-linked to the opposite knee.
 * Rotate the whole arm subtree rigidly, retaining elbow/hand/finger shape.
 * Excluded from ball carrying, actions, jumping and ambiguous source clips. */
static int jogPresentationBlocked(AnimState *s)
{
    int idx = (int)(s - as);
    return idx < 0 || idx >= 2*GAME_TEAM_SIZE || s->useBounce ||
        game.players[idx/GAME_TEAM_SIZE][idx%GAME_TEAM_SIZE].action != GAME_ACT_NONE ||
        game.players[idx/GAME_TEAM_SIZE][idx%GAME_TEAM_SIZE].jump_time > 0 ||
        (game.ball_team == idx/GAME_TEAM_SIZE && game.ball_player == idx%GAME_TEAM_SIZE);
}
static float jogPresentationWeight(AnimState *s, int clip)
{
    float weight;
    if (jogPresentationBlocked(s)) return 0;
    weight = clip == C_JOG ? (s->prevClip == C_JOG ? 1.0f : am_smoothstep(s->blend)) :
             (s->prevClip == C_JOG && s->blend < 1.0f ? 1.0f-am_smoothstep(s->blend) : 0.0f);
    return weight * am_smoothstep((s->speed-.55f)/.9f);
}
static void assistJogArms(AnimState *s, int clip)
{
    int arms[2] = {boneArmUL, boneArmUR};
    int hips[2] = {boneThighR, boneThighL}, knees[2] = {boneCalfR, boneCalfL};
    float weight;
    if (!jogArmAssist) return;
    weight = jogPresentationWeight(s, clip);
    if (weight <= 0) return;
    for (int side = 0; side < 2; ++side) {
        float x, angle; Vector3 pivot; Quaternion q;
        if (arms[side] < 0 || hips[side] < 0 || knees[side] < 0 || jogArmGain[side] <= 0 || jogLegRadius[side] <= 0) continue;
        x = s->pose[knees[side]].translation.z - s->pose[hips[side]].translation.z;
        angle = -.13f * jogArmGain[side] * weight * Clamp((x-jogLegCentre[side])/jogLegRadius[side], -1, 1);
        pivot = s->pose[arms[side]].translation;
        q = QuaternionFromAxisAngle((Vector3){1,0,0}, angle);
        for (int b = 0; b < MODEL_BONECOUNT(model); ++b) if (boneUnder(b, arms[side])) {
            s->pose[b].translation = Vector3Add(pivot, Vector3RotateByQuaternion(Vector3Subtract(s->pose[b].translation, pivot), q));
            s->pose[b].rotation = QuaternionNormalize(QuaternionMultiply(q, s->pose[b].rotation));
        }
    }
}

/* Rebuild child transforms parent-first so finger joints remain connected.
 * Per-joint correction is bounded (.25 normally, .5 for the strong test,
 * .35 for authored curl) and fades with locomotion transitions. */
static void relaxJogHands(AnimState *s, int clip, float dt)
{
    Transform before[MAX_BONES]; unsigned char finger[MAX_BONES] = {0}, done[MAX_BONES] = {0};
    int nb = MODEL_BONECOUNT(model), remaining = 0; float weight;
    if (!jogHandRelax || boneHandL < 0 || boneHandR < 0) { s->handRelaxEnvelope=0; return; }
    if (jogHandRelax == 4)
        s->handRelaxEnvelope = am_guarded_fade(s->handRelaxEnvelope, !jogPresentationBlocked(s), dt, .20f);
    else s->handRelaxEnvelope=0;
    weight = jogPresentationWeight(s, clip);
    if (jogHandRelax == 4) weight *= am_smoothstep(s->handRelaxEnvelope);
    if (weight <= 0) return;
    memcpy(before, s->pose, sizeof(Transform)*(size_t)nb);
    for (int b = 0; b < nb; ++b) {
        finger[b] = b != boneHandL && b != boneHandR && (boneUnder(b, boneHandL) || boneUnder(b, boneHandR));
        if (finger[b]) ++remaining; else done[b] = 1;
    }
    for (int pass = 0; pass < nb && remaining; ++pass) for (int b = 0; b < nb; ++b) {
        int parent = boneChild(b); Quaternion local, target; Vector3 offset; float dot, angle, blend;
        if (!finger[b] || done[b] || parent < 0 || parent >= nb || !done[parent]) continue;
        offset = Vector3RotateByQuaternion(Vector3Subtract(before[b].translation, before[parent].translation), QuaternionInvert(before[parent].rotation));
        local = QuaternionNormalize(QuaternionMultiply(QuaternionInvert(before[parent].rotation), before[b].rotation));
        target = jogFingerTarget[b];
        if ((jogHandRelax == 3 || jogHandRelax == 4) && boneUnder(b,boneHandR)) {
            if (jogFingerMirrorValid[b]) target = jogFingerMirrorTarget[b];
            else target = local; /* still inherit parent movement; no local correction */
        }
        /* Authored curl is specific to this rig's local X finger axis. Only
         * paired, near-static fingers with verified source symmetry qualify. */
        if (jogHandRelax == 4) {
            const char *name=MODEL_BONES(model)[b].name;
            int paired=-1, right=boneUnder(b,boneHandR); size_t len=strlen(name);
            char other[64]; float degrees=0, axis[3]={1,0,0}, in[4],out[4];
            if (right) paired=b;
            else if (len>=3 && len<sizeof other && !strcmp(name+len-2,"_l")) {
                memcpy(other,name,len+1); other[len-1]='r'; paired=findBone(other);
            }
            if (paired>=0 && jogFingerMirrorValid[paired] &&
                (!strncmp(name,"index_",6) || !strncmp(name,"middle_",7) ||
                 !strncmp(name,"ring_",5) || !strncmp(name,"pinky_",6))) {
                if (strstr(name,"_01_")) degrees=.20f;
                else if (strstr(name,"_02_")) degrees=.35f;
                else if (strstr(name,"_03_")) degrees=.20f;
                in[0]=target.x; in[1]=target.y; in[2]=target.z; in[3]=target.w;
                if (degrees>0 && am_rotation_compose_local(in,axis,degrees,out))
                    target=(Quaternion){out[0],out[1],out[2],out[3]};
            }
        }
        dot = fabsf(local.x*target.x + local.y*target.y + local.z*target.z + local.w*target.w);
        angle = 2.0f*acosf(Clamp(dot, 0, 1));
        blend = am_bounded_rotation_weight(angle, jogHandRelax == 2 ? .5f : jogHandRelax == 4 ? .35f : .25f, weight*jogFingerGain[b]);
        if (blend > 0) local = QuaternionSlerp(local, target, blend);
        s->pose[b].translation = Vector3Add(s->pose[parent].translation, Vector3RotateByQuaternion(offset, s->pose[parent].rotation));
        s->pose[b].rotation = QuaternionNormalize(QuaternionMultiply(s->pose[parent].rotation, local));
        done[b] = 1; --remaining;
    }
}

/* Chest leads the hips through a turn; the head stays closer to the facing. Small, and only while turning. */
static void twistBone(Transform *bone, float ang)
{
    Quaternion q = QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, ang);
    bone->rotation = QuaternionNormalize(QuaternionMultiply(q, bone->rotation));
}
/* Ease excessive forward pitch in the imported standing/running clips while
 * retaining a modest athletic lean. Rotate only the upper-body subtree about
 * its spine pivot; do this before placing the carrying arms. */
static void balanceTorso(AnimState *s, int clip)
{
    int idx = (int)(s - as);
    Vector3 pivot, axis = {1, 0, 0};
    float excess, height, angle, allowed;
    Quaternion q;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || !motionLocomotion(clip) ||
        game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE].action != GAME_ACT_NONE ||
        boneSpine1 < 0 || boneHead < 0 || bonePelvis < 0) return;
    pivot = s->pose[boneSpine1].translation;
    height = s->pose[boneHead].translation.y - pivot.y;
    if (height < .2f) return;
    allowed = .10f + .012f * Clamp(s->speed, 0.0f, 8.0f);
    excess = s->pose[boneHead].translation.z - s->pose[bonePelvis].translation.z - allowed;
    if (excess <= 0) return;
    angle = -Clamp(atan2f(excess, height), 0, .14f);
    q = QuaternionFromAxisAngle(axis, angle);
    for (int b = 0; b < MODEL_BONECOUNT(model); ++b) {
        if (!boneUnder(b, boneSpine1)) continue;
        s->pose[b].translation = Vector3Add(pivot, Vector3RotateByQuaternion(Vector3Subtract(s->pose[b].translation, pivot), q));
        s->pose[b].rotation = QuaternionNormalize(QuaternionMultiply(q, s->pose[b].rotation));
    }
}
static void rotateSubtreeAboutBone(Transform *pose, int root, Quaternion q)
{
    Vector3 pivot = pose[root].translation;
    int nb = MODEL_BONECOUNT(model);
    for (int b = 0; b < nb; ++b) {
        if (!boneUnder(b, root)) continue;
        pose[b].translation = Vector3Add(pivot, Vector3RotateByQuaternion(Vector3Subtract(pose[b].translation, pivot), q));
        pose[b].rotation = QuaternionNormalize(QuaternionMultiply(q, pose[b].rotation));
    }
}
static void shapeRunningTorso(AnimState *s, int clip, float dt)
{
    int idx = (int)(s - as), team, pi, carrying;
    const GamePlayer *p;
    float speedW, lead, twist, targetBank, accelPitch;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || s->useBounce ||
        (clip != C_JOG && clip != C_RUN && clip != C_RUN_BALL && clip != C_SIDESTEP) ||
        boneSpine1 < 0 || boneSpine < 0 || boneHead < 0 || bonePelvis < 0 ||
        boneCalfL < 0 || boneCalfR < 0) {
        if (s) s->turnBank = am_smooth(s->turnBank, 0.0f, dt, 0.10f);
        return;
    }
    team = idx / GAME_TEAM_SIZE;
    pi = idx % GAME_TEAM_SIZE;
    p = &game.players[team][pi];
    if (p->action != GAME_ACT_NONE || p->jump_time > 0.0f) {
        s->turnBank = am_smooth(s->turnBank, 0.0f, dt, 0.08f);
        return;
    }
    carrying = game.ball_team == team && game.ball_player == pi;
    speedW = am_smoothstep((s->speed - 0.8f) / 1.4f);
    if (speedW <= 0.0f) {
        s->turnBank = am_smooth(s->turnBank, 0.0f, dt, 0.10f);
        return;
    }
    /* Dynamic turn lean & sprint acceleration pitch. */
    targetBank = Clamp(-s->signedTurnRate * speedW * 0.048f, -0.22f, 0.22f);
    s->turnBank = am_smooth(s->turnBank, targetBank, dt, 0.08f);
    if (fabsf(s->turnBank) > 1e-4f) {
        rotateSubtreeAboutBone(s->pose, bonePelvis, QuaternionFromAxisAngle((Vector3){ 0, 0, 1 }, s->turnBank * 0.30f));
        rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ 0, 0, 1 }, s->turnBank * 0.70f));
        rotateSubtreeAboutBone(s->pose, boneHead, QuaternionFromAxisAngle((Vector3){ 0, 0, 1 }, -s->turnBank * 0.45f));
    }
    accelPitch = Clamp(s->accel * 0.014f, -0.06f, 0.08f) * speedW;
    if (fabsf(accelPitch) > 1e-4f)
        rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, accelPitch));
    if (clip == C_SIDESTEP) return;
    if (clip == C_JOG) {
        float currentLean = s->pose[boneHead].translation.z - s->pose[bonePelvis].translation.z;
        if (currentLean < 0.22f) {
            float pitch = 0.09f * speedW * am_smoothstep((0.22f - currentLean) / 0.12f);
            if (pitch > 1e-4f)
                rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, pitch));
        }
    }
    lead = s->pose[boneCalfL].translation.z - s->pose[boneCalfR].translation.z;
    twist = am_gait_counter_twist(lead, 0.35f, carrying ? 0.04f : 0.14f) * speedW;
    if (fabsf(twist) > 1e-4f) {
        rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, twist * 0.40f));
        rotateSubtreeAboutBone(s->pose, boneSpine, QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, twist * 0.60f));
        rotateSubtreeAboutBone(s->pose, boneHead, QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, -twist * 0.85f));
    }
    if (!carrying && clip == C_JOG && boneArmUL >= 0 && boneArmUR >= 0) {
        float armAng = am_gait_counter_twist(lead, 0.35f, 0.22f) * speedW;
        if (fabsf(armAng) > 1e-4f) {
            rotateSubtreeAboutBone(s->pose, boneArmUL, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, armAng));
            rotateSubtreeAboutBone(s->pose, boneArmUR, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, -armAng));
        }
    }
}
/* Shoulder to shoulder: how far into it he is, by how near they are, and which side of him the other man is on. */
static float shoulderIn(const AnimState *s, const GamePlayer *p, int team, float *side)
{
    const GamePlayer *q;
    float dx, dz, d;
    if (p->shoulder_time <= 0.0f || p->shoulder_with < 1 || p->jump_time > 0.0f || (p->action != GAME_ACT_NONE && p->action != GAME_ACT_TACKLE &&
        p->action != GAME_ACT_SOLO && p->action != GAME_ACT_BOUNCE)) return 0.0f;
    q = &game.players[1 - team][p->shoulder_with - 1];
    dx = q->x - p->x;
    dz = q->z - p->z;
    d = hypotf(dx, dz);
    if (side) *side = dx * cosf(s->bodyYaw) - dz * sinf(s->bodyYaw) >= 0.0f ? 1.0f : -1.0f;
    return (1.0f - am_smoothstep((d - 0.66f) / 0.42f)) * am_smoothstep(p->shoulder_time / 0.14f);
}
/* GAA-1102: a man going in with the shoulder leans on his opponent, and a man who is hit rocks away. */
static void contestLean(AnimState *s, const GamePlayer *p, int team, float dt)
{
    float wx = 0.0f, wz = 0.0f, c = cosf(s->bodyYaw), sn = sinf(s->bodyYaw), lx, lz, side = 0.0f;
    float in = shoulderIn(s, p, team, &side);
    s->shoulderOn = am_smooth(s->shoulderOn, in, dt, in > s->shoulderOn ? 0.045f : 0.10f);
    if (side != 0.0f) s->shoulderSide = side;
    if (in > 0.0f && p->stumble_time <= 0.0f) {        /* he goes in as they come together, and stays on him; the one who is beaten is thrown off by the shove */
        const GamePlayer *q = &game.players[1 - team][p->shoulder_with - 1];
        float dx = q->x - p->x, dz = q->z - p->z, d = fmaxf(hypotf(dx, dz), 0.05f);
        float lean = (p->shoulder_due || p->tackle_due || p->action == GAME_ACT_TACKLE ? 0.19f : 0.16f) * in;
        wx = dx / d * lean;
        wz = dz / d * lean;
    } else {
        wx = Clamp(p->shove_x * 0.15f, -0.34f, 0.34f);
        wz = Clamp(p->shove_z * 0.15f, -0.34f, 0.34f);
    }
    lx = wx * c - wz * sn;
    lz = wx * sn + wz * c;
    s->leanX = am_smooth(s->leanX, lx, dt, 0.045f);
    s->leanZ = am_smooth(s->leanZ, lz, dt, 0.045f);
    if (fabsf(s->leanX) + fabsf(s->leanZ) < 0.005f || bonePelvis < 0) return;
    rotateSubtreeAboutBone(s->pose, bonePelvis, QuaternionFromAxisAngle((Vector3){ 0, 0, 1 }, -s->leanX * 0.35f));
    rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ 0, 0, 1 }, -s->leanX * 0.85f));
    rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, s->leanZ * 0.60f));
    rotateSubtreeAboutBone(s->pose, boneHead, QuaternionFromAxisAngle((Vector3){ 0, 0, 1 }, s->leanX * 0.55f));
}
static void applyContactAndShieldPose(AnimState *s, float dt)
{
    int idx = (int)(s - as), team, pi;
    const GamePlayer *p;
    float stumbleTarget;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || boneSpine1 < 0 || boneSpine < 0 || boneHead < 0) return;
    team = idx / GAME_TEAM_SIZE;
    pi = idx % GAME_TEAM_SIZE;
    p = &game.players[team][pi];
    stumbleTarget = (p->stumble_time > 0.0f) ? Clamp(p->stumble_time / 0.30f, 0.25f, 1.0f) : 0.0f;
    s->contactWeight = am_smooth(s->contactWeight, stumbleTarget, dt, 0.055f);
    contestLean(s, p, team, dt);
    s->shieldWeight = am_smooth(s->shieldWeight, p->shielding || p->held_time > 0.0f ? 1.0f : 0.0f, dt, 0.065f);
    {
        float targetFendSide = 1.0f;
        float targetFend = carrierFendTarget(s, &targetFendSide);
        s->fendWeight = am_smooth(s->fendWeight, targetFend, dt, 0.060f);
        if (targetFend > 0.05f) s->fendSide = targetFendSide;
        else if (s->fendWeight <= 0.01f) s->fendSide = 1.0f;
    }
    if (s->contactWeight > 0.01f) {
        float sideSign = (s->pairSync.active && wrapAngle(s->pairSync.anchor_yaw_rad - s->bodyYaw) >= 0.0f) ? -1.0f : 1.0f;
        float roll = sideSign * 0.24f * s->contactWeight * (1.0f - Clamp((fabsf(s->leanX) + fabsf(s->leanZ)) / 0.06f, 0.0f, 1.0f));
        float pitch = -0.14f * s->contactWeight;
        float yaw = sideSign * 0.18f * s->contactWeight;
        rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ 0, 0, 1 }, roll));
        rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, pitch));
        rotateSubtreeAboutBone(s->pose, boneSpine, QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, yaw));
        rotateSubtreeAboutBone(s->pose, boneHead, QuaternionFromAxisAngle((Vector3){ 0, 0, 1 }, -roll * 0.55f));
    }
    if (s->shieldWeight > 0.01f && p->held_time > 0.0f)     /* held up: down over the ball */
        rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, 0.34f * s->shieldWeight));
    if (s->shieldWeight > 0.01f) {
        rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, 0.28f * s->shieldWeight));
        rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, 0.14f * s->shieldWeight));
        rotateSubtreeAboutBone(s->pose, boneSpine, QuaternionFromAxisAngle((Vector3){ 0, 0, 1 }, -0.14f * s->shieldWeight));
        rotateSubtreeAboutBone(s->pose, boneHead, QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, -0.22f * s->shieldWeight));
    }
    if ((p->action == GAME_ACT_TACKLE || p->action == GAME_ACT_TRIP) && s->pairSync.active) {
        float relYaw = Clamp(wrapAngle(s->pairSync.anchor_yaw_rad - s->bodyYaw), -0.35f, 0.35f);
        rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, 0.16f));
        if (fabsf(relYaw) > 0.02f)
            rotateSubtreeAboutBone(s->pose, boneSpine, QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, relYaw * 0.45f));
    }
}
static void coordinateTurn(AnimState *s)
{
    float lead;
    if (!s->yawInit) return;
    if (fabsf(s->headTurn) > 0.02f) {       /* GAA-1101: eyes on the ball, whichever way he is going */
        if (boneSpine >= 0) twistBone(&s->pose[boneSpine], s->headTurn * 0.15f);
        if (boneHead >= 0) twistBone(&s->pose[boneHead], s->headTurn * 0.70f);
    }
    lead = Clamp(wrapAngle(s->faceYaw - s->bodyYaw), -0.45f, 0.45f);
    if (fabsf(lead) < 0.04f) return;
    if (boneSpine1 >= 0) twistBone(&s->pose[boneSpine1], lead * 0.55f);
    if (boneSpine >= 0) twistBone(&s->pose[boneSpine], lead * 0.25f);
    if (boneHead >= 0) twistBone(&s->pose[boneHead], -lead * 0.35f);
}

/* Keep blend bookkeeping common to rendering and headless motion diagnostics. */
static float updatePoseBlend(AnimState *s, int clip, float t, float dt)
{
    int loco = (clip == C_RUN || clip == C_JOG || clip == C_IDLE || clip == C_RUN_BALL ||
                clip == C_KEEPER_IDLE || clip == C_KEEPER_READY || clip == C_SIDESTEP ||
                clip == C_MZ_BACKPEDAL);
    float blendTime = loco ? ((s->prevClip == C_IDLE || clip == C_IDLE) ? 0.40f : 0.24f) : 0.12f;
    if (saveDives(s) && s->saveT < 0.0f) blendTime = 0.34f;      /* down into the dive, not dropped there */
    int clipChanged = (clip != s->clip);
    if (clipChanged) {
        s->prevClip = s->clip; s->prevT = s->t; s->blend = 0.0f;
        s->clip = clip;
        if (s->poseValid && bonePelvis >= 0) {
            float dstY = s->pose[bonePelvis].translation.y / bodySize(s);
            am_inertial_start(&s->hipInertialY, s->lastPelvisY, 0.0f, dstY, 0.0f);
        }
    } else {
        advancePreviousLocomotion(s, clip, dt);
    }
    s->t = t;
    if (poseFar) s->blend = 1.0f;
    else if (s->blend < 1.0f) s->blend = fminf(1.0f, s->blend + dt / blendTime);
    return s->blend * s->blend * (3.0f - 2.0f * s->blend);
}
#if RAYLIB_VERSION_MAJOR < 6
static void sampleBlendedPose(AnimState *s, int clip, float t, float w)
{
    int nb = MODEL_BONECOUNT(model);
    sampleClip(clip, t, sampleA);
    if (s->blend < 1.0f && s->prevClip >= 0) {
        sampleClip(s->prevClip, s->prevT, sampleB);
        for (int b = 0; b < nb; b++) {
            s->pose[b].translation = Vector3Lerp(sampleB[b].translation, sampleA[b].translation, w);
            s->pose[b].rotation = QuaternionSlerp(sampleB[b].rotation, sampleA[b].rotation, w);
            s->pose[b].scale = Vector3Lerp(sampleB[b].scale, sampleA[b].scale, w);
        }
    } else memcpy(s->pose, sampleA, sizeof(Transform) * (size_t)nb);
}
#endif

/* How much of the legs the running gait owns. Clips captured standing keep only what they need:
 * a jump, a strike or a scoop has its own legs, everything else is done on the run. */
static float gaitShare(const AnimState *s, int clip)
{
    int idx = (int)(s - as);
    const GamePlayer *p;
    float w = am_smoothstep((s->speed - 0.35f) / 0.60f);
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE) return motionLocomotion(clip) ? w : 0.0f;    /* officials */
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    if (s->saveOn) return 0.0f;     /* keeperSave() has his legs */
    if (s->leapOn) return w;        /* leapBody lays the jump over it and hands back on landing */
    switch (p->action) {
    case GAME_ACT_NONE:
        return p->jump_time > 0.0f || clip == C_STUMBLE ? 0.0f : w;
    case GAME_ACT_HANDPASS: case GAME_ACT_SOLO: case GAME_ACT_BOUNCE: case GAME_ACT_TACKLE: return w;
    case GAME_ACT_CATCH:  if (s->liftKind != LIFT_NONE) return w; return w * am_smoothstep((p->action_time - 0.02f) / 0.16f);
    case GAME_ACT_PICKUP: if (s->liftKind != LIFT_NONE) return w; return w * am_smoothstep((p->action_time - 0.40f) / 0.15f);
    case GAME_ACT_KICK:     /* run up, strike, then run on */
        return w * (p->action_time < game_action_contact(GAME_ACT_KICK) ?
                    1.0f - am_smoothstep((p->action_time - 0.10f) / 0.13f) :
                    am_smoothstep((p->action_time - 0.62f) / 0.22f));
    case GAME_ACT_KICKOUT: case GAME_ACT_GROUND_KICK: case GAME_ACT_FREE_KICK:
        if (!s->freeOn) return 0.0f;
        else {
            float t = p->action_time - game_action_contact(p->action);
            return w * (t < 0.0f ? 1.0f - am_smoothstep((t + 0.36f) / 0.12f) : am_smoothstep((t - 0.34f) / 0.16f));
        }
    default: return 0.0f;
    }
}

static float yawOf(float fx, float fz);

/* GAA-1101: side-stepping or going backwards he takes shorter, quicker steps, sits lower and leans in. */
static ArenaGaitParams gaitFor(const AnimState *s, float leg)
{
    ArenaGaitParams g = arena_gait_params(s->speed / bodySize(s), leg);
    float off = Clamp(1.0f - s->gaitDirZ, 0.0f, 1.0f), k = 1.0f - 0.40f * off, mean = 0.5f * (g.ahead + g.behind);
    if (off < 0.02f || (s->gaitDirX == 0.0f && s->gaitDirZ == 0.0f)) return g;
    g.ahead = Lerp(g.ahead, mean, off) * k;
    g.behind = Lerp(g.behind, mean, off) * k;
    g.cadence /= k;                 /* same ground covered, so a planted foot still does not slide */
    g.hip -= 0.045f * off;
    g.drive *= 1.0f - 0.7f * off;
    g.lean += 0.10f * off;
    return g;
}

#define TURN_REST 4.5f              /* rad/s on top of his ordinary turn when he has been left well behind */
/* Which way to draw him. At speed he faces where he runs; slower, and off the ball, he squares up to it
 * and side-steps or backpedals. Drawing only: the simulation's facing is untouched. */
static float watchfulFace(AnimState *s, const GamePlayer *p, int team, int i, float px, float pz, float face, float dt)
{
    float dx = game.ball.x - px, dz = game.ball.z - pz, d = sqrtf(dx * dx + dz * dz), fast, err, want;
    int free = !p->off && p->action == GAME_ACT_NONE && p->jump_time <= 0.0f && p->stumble_time <= 0.0f && d > 1.2f &&
               !(game.ball_team == team && game.ball_player == i) && !(p->shove_x != 0.0f || p->shove_z != 0.0f);
    if (s->saveOn) free = 0;        /* going for one he stays square to the shot: turning after the ball would swing his hands away from it */
    if (game.human_team[team] && i == (team ? game.team_selected[1] : game.selected_player)) free = 0;       /* he goes where the stick points him */
    want = wrapAngle(yawOf(dx, dz) - s->bodyYaw);
    want = p->off || p->action != GAME_ACT_NONE || (game.ball_team == team && game.ball_player == i) || fabsf(want) > 2.6f ?
           0.0f : Clamp(want, -1.15f, 1.15f);       /* he does not look over his own shoulder */
    s->headTurn += (want - s->headTurn) * (1.0f - expf(-7.0f * dt));
    fast = i == 0 ? 4.6f : d < 16.0f ? 3.9f : 2.7f;
    if (s->squared) s->squared = free && s->speed < fast + 0.9f;
    else s->squared = free && s->speed < fast;
    if (s->squared) s->unwinding = 1;
    if (!s->unwinding) { s->drawFace = face; return face; }
    want = s->squared ? yawOf(dx, dz) : face;
    err = wrapAngle(want - s->drawFace);
    s->drawFace = wrapAngle(s->drawFace + Clamp(err, -6.5f * dt, 6.5f * dt));
    if (!s->squared && fabsf(err) < 0.10f) s->unwinding = 0;
    return s->drawFace;
}

/* #1045: draw the legs, hips and trunk of a running player from his speed. */
static void runGait(AnimState *s, int clip)
{
    int idx = (int)(s - as), side, b, nb = MODEL_BONECOUNT(model);
    const int thigh[2] = { boneThighL, boneThighR }, calf[2] = { boneCalfL, boneCalfR };
    const int foot[2] = { boneFootL, boneFootR }, toe[2] = { boneToeL, boneToeR };
    const GamePlayer *p = idx >= 0 && idx < 2 * GAME_TEAM_SIZE ? &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE] : NULL;
    const Transform *flat;
    ArenaGaitParams g;
    Vector3 shift, chest, pelvis;
    float w = gaitShare(s, clip), leg, ankle, trunk, lean, soloU = 0.0f;
    s->gaitWeight = w;
    if (idx >= 2 * GAME_TEAM_SIZE && (clip == C_CATCH || (s->prevClip == C_CATCH && s->blend < 1.0f)) && boneSpine1 >= 0 && clipIdx[C_IDLE] >= 0) {
        /* Officials borrow their raised arms from a leaping catch: keep the feet on the grass. */
        const Transform *stand = clipPose(C_IDLE, 0.0f);
        float in = clip != C_CATCH ? 1.0f - am_smoothstep(s->blend) : s->prevClip == C_CATCH ? 1.0f : am_smoothstep(s->blend);
        Vector3 up = Vector3Scale(Vector3Subtract(stand[boneSpine1].translation, s->pose[boneSpine1].translation), in);
        for (b = 0; b < nb; b++) {
            if (boneUnder(b, boneSpine1)) { s->pose[b].translation = Vector3Add(s->pose[b].translation, up); continue; }
            s->pose[b].translation = Vector3Lerp(s->pose[b].translation, stand[b].translation, in);
            s->pose[b].rotation = QuaternionSlerp(s->pose[b].rotation, stand[b].rotation, in);
        }
        if (clip == C_CATCH) { s->gaitWeight = 0.0f; return; }
    }
    if (w <= 0.001f || bonePelvis < 0 || boneThighL < 0 || boneThighR < 0 || boneCalfL < 0 || boneCalfR < 0 ||
        boneFootL < 0 || boneFootR < 0 || boneSpine < 0 || clipIdx[C_IDLE] < 0) { s->gaitWeight = 0.0f; return; }
    flat = clipPose(C_IDLE, 0.0f);
    leg = Vector3Distance(flat[boneThighL].translation, flat[boneCalfL].translation) +
          Vector3Distance(flat[boneCalfL].translation, flat[boneFootL].translation);
    ankle = 0.085f;
    g = gaitFor(s, leg);

    /* trunk: a run leans a little, more when he is speeding up, and never folds at the waist */
    pelvis = s->pose[bonePelvis].translation;
    chest = Vector3Subtract(s->pose[boneSpine].translation, pelvis);
    trunk = atan2f(chest.z, chest.y);
    lean = g.lean + Clamp(s->accel * 0.012f, -0.10f, 0.12f);
    if (p && p->action != GAME_ACT_NONE && p->action != GAME_ACT_SOLO && p->action != GAME_ACT_BOUNCE)
        lean = trunk + (lean - trunk) * 0.6f;       /* leave most of a catch or a pass its own shape */
    rotateSubtreeAboutBone(s->pose, bonePelvis, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, (lean - trunk) * w));

    /* hips over the root, at the height the gait asks for */
    pelvis = s->pose[bonePelvis].translation;
    shift = (Vector3){ -pelvis.x * w,
                       (ankle + arena_gait_hip(&g, s->gait) * leg -
                        0.5f * (s->pose[boneThighL].translation.y + s->pose[boneThighR].translation.y)) * w,
                       -pelvis.z * w };
    for (b = 0; b < nb; b++) s->pose[b].translation = Vector3Add(s->pose[b].translation, shift);

    if (p && p->action == GAME_ACT_SOLO) {
        float contact = game_action_contact(GAME_ACT_SOLO);
        soloU = p->action_time < contact ? am_smoothstep((p->action_time - contact + 0.17f) / 0.15f) :
                1.0f - am_smoothstep((p->action_time - contact) / 0.10f);
    }
    for (side = 0; side < 2; side++) {
        ArenaGaitFoot f = arena_gait_foot(&g, s->gait + (side ? 0.5f : 0.0f));
        Vector3 hip = s->pose[thigh[side]].translation, target, old = s->pose[foot[side]].translation;
        Quaternion turn, footWant, toeWant, on = QuaternionIdentity();       /* running, his feet point where he is going */
        float pitch = f.pitch, tuck = 0.25f + 0.35f * g.drive;
        if (soloU > 0.0f && s->soloFoot == foot[side] + 1) {    /* a short straight swing, toe up */
            f.along += (0.52f - f.along) * soloU;
            f.up += (0.36f - f.up) * soloU;
            pitch += (-0.35f - pitch) * soloU;
        }
        /* measured from the hips' centre, not the turning hip joint, so a planted foot stays put */
        target.x = (flat[thigh[side]].translation.x - flat[bonePelvis].translation.x) * (1.0f - tuck + 1.1f * fabsf(s->gaitDirX)) + f.along * leg * s->gaitDirX;
        target.y = ankle + f.up * leg;
        target.z = f.along * leg * s->gaitDirZ;
        target = Vector3Lerp(old, target, w);
        {
            float reach = leg * 0.985f, distance = Vector3Distance(hip, target);
            if (distance > reach) target = Vector3Add(hip, Vector3Scale(Vector3Subtract(target, hip), reach / distance));
        }
        solveArm(s->pose, thigh[side], calf[side], foot[side], -1, target,
                 (Vector3){ 0.06f * (side ? -1.0f : 1.0f), 0.10f, 1.0f }, target);
        if (s->gaitDirZ > 0.3f && toe[side] >= 0) {     /* a loose ankle: the toe trails behind him */
            Vector3 shin = Vector3Subtract(s->pose[foot[side]].translation, s->pose[calf[side]].translation);
            float length = Vector3Distance(flat[toe[side]].translation, flat[foot[side]].translation) + 0.07f;      /* to the end of the boot */
            float loose = arena_gait_loose_pitch(&g, s->gait + (side ? 0.5f : 0.0f), atan2f(-shin.z, -shin.y), target.y / length);
            pitch += fmaxf(loose - f.pitch, 0.0f) * am_smoothstep((s->gaitDirZ - 0.3f) / 0.4f) * (s->soloFoot == foot[side] + 1 ? 1.0f - soloU : 1.0f);
        }
        if (toe[side] >= 0) on = QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, (side ? -RUN_TOE_OUT : RUN_TOE_OUT) - footHeading(flat, foot[side], toe[side]));
        turn = QuaternionMultiply(QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, pitch * (s->gaitDirZ >= -0.2f ? 1.0f : 0.4f)), on);
        footWant = QuaternionNormalize(QuaternionMultiply(turn, flat[foot[side]].rotation));
        s->pose[foot[side]].rotation = QuaternionSlerp(s->pose[foot[side]].rotation, footWant, w);
        if (toe[side] >= 0) {
            Vector3 along = Vector3Subtract(flat[toe[side]].translation, flat[foot[side]].translation);
            /* toes bend at push-off: the ball of the foot stays on the grass */
            toeWant = f.down ? QuaternionNormalize(QuaternionMultiply(on, flat[toe[side]].rotation)) :
                      QuaternionNormalize(QuaternionMultiply(turn, flat[toe[side]].rotation));
            s->pose[toe[side]].translation = Vector3Lerp(Vector3Add(s->pose[toe[side]].translation, Vector3Subtract(target, old)),
                                                         Vector3Add(target, Vector3RotateByQuaternion(along, turn)), w);
            s->pose[toe[side]].rotation = QuaternionSlerp(s->pose[toe[side]].rotation, toeWant, w);
        }
    }
}

/* #1046: bring the captured running kick down to the grass and shape the trunk to the kick. The
 * clip hops high and folds forward after the strike; TV reference has the standing foot on or just
 * off the ground and the trunk leaning back, further the longer the kick. */
static void shapeKick(AnimState *s)
{
    int idx = (int)(s - as), b, nb = MODEL_BONECOUNT(model);
    const GamePlayer *p;
    float contact = game_action_contact(GAME_ACT_KICK), t, env, power, want, trunk, low;
    Vector3 chest;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || bonePelvis < 0 || boneSpine < 0 || boneSpine1 < 0 || boneFootL < 0 || boneFootR < 0) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    if (s->groundOn) return;
    if (s->freeOn && (s->poseClip >= C_MZ_0 || freeCountdown(idx / GAME_TEAM_SIZE, idx % GAME_TEAM_SIZE) < 0.0f)) {
        return;     /* strikeFromHands() has his back and head */
    }
    if (p->action != GAME_ACT_KICK) return;
    t = p->action_time;
    low = fminf(s->pose[boneFootL].translation.y, s->pose[boneFootR].translation.y);
    env = am_smoothstep((t - 0.10f) / 0.10f) * (1.0f - s->gaitWeight);
    if (low > 0.115f && env > 0.0f)
        for (b = 0; b < nb; b++) s->pose[b].translation.y -= (low - 0.115f) * 0.8f * env;
    if (boneHead >= 0 && clipIdx[C_IDLE] >= 0) {     /* he watches the ball onto his boot, then looks up after it */
        Quaternion level = clipPose(C_IDLE, 0.0f)[boneHead].rotation;
        Vector3 look = Vector3RotateByQuaternion((Vector3){ 0, 0, 1 }, QuaternionMultiply(s->pose[boneHead].rotation, QuaternionInvert(level)));
        float up = asinf(Clamp(look.y, -1.0f, 1.0f)), most = Lerp(-0.45f, 0.10f, am_smoothstep((t - contact - 0.06f) / 0.22f));
        env = am_smoothstep(t / 0.12f) * (1.0f - am_smoothstep((t - contact - 0.40f) / 0.20f));
        if (up > most)
            rotateSubtreeAboutBone(s->pose, boneNeck >= 0 ? boneNeck : boneHead,
                                   QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, fminf(up - most, 1.1f) * env));
    }
    env = am_smoothstep((t - contact + 0.16f) / 0.16f) * (1.0f - am_smoothstep((t - contact - 0.24f) / 0.24f));
    if (env <= 0.0f) return;
    power = Clamp((p->release_speed - 17.0f) / 10.0f, 0.0f, 1.0f);      /* short pass .. long kick */
    want = 0.10f - 0.40f * power;
    chest = Vector3Subtract(s->pose[boneSpine].translation, s->pose[bonePelvis].translation);
    trunk = atan2f(chest.z, chest.y);
    rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, (want - trunk) * 0.8f * env));
    if (boneHead >= 0)      /* eyes stay on the ball */
        rotateSubtreeAboutBone(s->pose, boneNeck >= 0 ? boneNeck : boneHead,
                               QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, -(want - trunk) * 0.45f * env));
}

/* A jump. The rules only say when he goes up; how high and how quickly come from the ball, so that his
 * hands are at the top when it reaches him. Followed to the landing, whether he gets the ball or not. */
static void advanceLeap(AnimState *s, const GamePlayer *p, float dt)
{
    if (p->jump_time > 0.0f && !s->leapOn && s->leapT == 0.0f) {
        float t, best = 1e9f, at = 0.36f, high = 2.55f;
        for (t = 0.16f; t <= 0.56f; t += 0.02f) {
            float x = game.ball.x + game.ball.velocity_x * t - (p->x + p->vel_x * t);
            float z = game.ball.z + game.ball.velocity_z * t - (p->z + p->vel_z * t);
            float y = game.ball.height + game.ball.velocity_y * t - 0.5f * GAME_BALL_GRAVITY * t * t;
            float d = sqrtf(x * x + z * z) + fmaxf(0.0f, y - 2.75f) * 2.0f + fmaxf(0.0f, 2.2f - y);
            if (d < best) { best = d; at = t; high = y; }
        }
        s->leapPeak = at;
        s->leap = arena_leap(at, Clamp(high - 2.15f, 0.20f, 0.52f));
        s->leapFoot = s->gait < 0.5f ? 0 : 1;       /* off whichever foot is under him */
        s->leapOn = 1;
    }
    if (s->leapOn) {
        s->leapT += dt;
        if (s->leapT >= arena_leap_length(&s->leap) || p->action == GAME_ACT_FALL || p->action == GAME_ACT_DIVE) s->leapOn = 0;
    }
    if (!s->leapOn) s->palmOn = 0;
    if (!s->leapOn && p->jump_time <= 0.0f) s->leapT = 0.0f;       /* one drawn leap for one jump */
}

/* Take a hand somewhere with its fingers, elbow out to the side. */
static void moveHand(Transform *pose, int upper, int lower, int hand, Vector3 to, int right)
{
    Vector3 from = pose[hand].translation;
    int b, nb = MODEL_BONECOUNT(model);
    solveArm(pose, upper, lower, hand, -1, to, (Vector3){ right ? -0.7f : 0.7f, -0.35f, 0.25f }, to);
    from = Vector3Subtract(pose[hand].translation, from);
    for (b = 0; b < nb; b++)
        if (b != hand && boneUnder(b, hand)) pose[b].translation = Vector3Add(pose[b].translation, from);
}

/* Up at the posts with one open hand: it goes up over and behind the ball, meets it at the top, and comes on down
 * through it towards goal. The other arm drops out to the side to balance him. */
static void palmIt(AnimState *s, const GamePlayer *p, int team, Vector3 ball)
{
    const int upper[2] = { boneArmUL, boneArmUR }, lower[2] = { boneArmLL, boneArmLR }, hand[2] = { boneHandL, boneHandR };
    int away = p->up_for || p->punch_time > 0.0f;       /* out of a crowd, not at goal */
    float follows = away ? GAME_PUNCH_FOLLOWS : GAME_PALM_FOLLOWS, after = 0.0f;
    float hit = away ? (p->punch_time > 0.0f ? GAME_PUNCH_FOLLOWS - p->punch_time : -1.0f) : p->palm_time > 0.0f ? GAME_PALM_FOLLOWS - p->palm_time : -1.0f, left = fmaxf(s->leapPeak - s->leapT, 0.0f), w, arm, len, dl;
    Vector3 goal = W(team == 0 ? GAME_PITCH_LENGTH : 0.0f, 0, GAME_PITCH_WIDTH * 0.5f), to, S, was, want, d;
    int h, o, punch = away ? (p->punch_time > 0.0f ? !p->punch_down : p->up_for == 1) : game_punches((int)(s - as) % GAME_TEAM_SIZE);
    if (away) goal = Vector3Add(W(s->lastX, 0, s->lastZ), (Vector3){ p->punch_x, 0, p->punch_z });
    to = Vector3RotateByAxisAngle(Vector3Subtract(goal, W(s->lastX, 0, s->lastZ)), (Vector3){ 0, 1, 0 }, -s->bodyYaw);
    dl = fmaxf(sqrtf(to.x * to.x + to.z * to.z), 0.1f);
    to = (Vector3){ to.x / dl, 0, to.z / dl };
    if (!s->palmOn) {
        s->palmOn = 1;
        s->palmT = -1.0f;
        float t = fmaxf(left, 0.05f);       /* the side of him it will be on when it gets there */
        Vector3 on = Vector3RotateByAxisAngle(Vector3Subtract(W(game.ball.x + (game.ball.velocity_x - p->vel_x) * t, 0, game.ball.z + (game.ball.velocity_z - p->vel_z) * t), W(p->x, 0, p->z)),
                                              (Vector3){ 0, 1, 0 }, -s->bodyYaw);
        s->palmRight = on.x < 0.0f;
    }
    h = s->palmRight; o = !h;
    if (boneSpine1 >= 0) {      /* back a little as he goes up, and his whole body over it as he brings it down */
        float fold = hit < 0.0f ? -0.16f * am_smoothstep((s->leapT - 0.05f) / 0.20f) * am_smoothstep(left / 0.12f + 0.25f)
                                : (-0.03f + 0.36f * am_smoothstep(hit / 0.18f)) * (away ? 0.45f : 1.0f) * (1.0f - am_smoothstep((hit - 0.20f) / (follows - 0.20f)));
        rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionFromAxisAngle((Vector3){ to.z, 0, -to.x }, fold));
        if (boneHead >= 0) rotateSubtreeAboutBone(s->pose, boneNeck >= 0 ? boneNeck : boneHead, QuaternionFromAxisAngle((Vector3){ to.z, 0, -to.x }, -0.5f * fold));
    }
    if (away) {     /* at full stretch the shoulder goes up with the arm (shouldersFollow() brings the collar up under it) */
        float past = hit >= 0.0f ? hit : fmaxf(s->leapT - s->leapPeak - 0.02f, 0.0f);
        float up = 0.115f * (1.0f - am_smoothstep((left - 0.03f) / 0.12f)) * (1.0f - am_smoothstep((past - 0.13f) / 0.20f));
        for (int b = 0; b < MODEL_BONECOUNT(model); b++) if (b == upper[h] || boneUnder(b, upper[h])) s->pose[b].translation.y += up;
    }
    S = s->pose[upper[h]].translation;
    was = s->pose[hand[h]].translation;
    arm = Vector3Distance(S, s->pose[lower[h]].translation) + Vector3Distance(s->pose[lower[h]].translation, was);
    if (hit < 0.0f) {
        float cock = am_smoothstep(left / 0.20f), back = (punch ? 0.13f + 0.24f * cock : 0.07f + 0.20f * cock);       /* cocked, and coming through */
        w = am_smoothstep((s->leapT - 0.04f) / 0.16f);
        want = Vector3Add(ball, (Vector3){ -to.x * back, punch ? 0.02f - 0.20f * cock : 0.02f + 0.05f * cock, -to.z * back });
        if (away) {
            if (punch) {        /* cocked at his ear, then up at it from underneath */
                float sx = h ? -1.0f : 1.0f;
                Vector3 ear = Vector3Add(S, (Vector3){ sx * 0.20f, 0.16f, 0.10f });
                want = Vector3Lerp(Vector3Add(ball, (Vector3){ -to.x * (BALL_R + 0.02f), -0.5f * BALL_R, -to.z * (BALL_R + 0.02f) }), ear, am_smoothstep((left - 0.03f) / 0.12f));
            }
            after = s->leapT - s->leapPeak - 0.02f;     /* somebody else got to it */
            if (after > 0.0f) want = Vector3Add(S, Vector3Scale(Vector3Normalize((Vector3){ to.x * 0.30f + (h ? -0.12f : 0.12f), 1.0f, to.z * 0.30f + 0.10f }), arm * 0.965f));
        }
    } else {
        float go = am_smoothstep(hit / 0.17f);
        if (s->palmT < 0.0f) {      /* he was as near to it as he would be */
            ball = Vector3Subtract(ball, Vector3Scale(Vector3RotateByAxisAngle(W(game.ball.velocity_x, game.ball.velocity_y, game.ball.velocity_z), (Vector3){ 0, 1, 0 }, -s->bodyYaw), hit));
            want = Vector3Add(ball, (Vector3){ -to.x * (punch ? BALL_R + 0.03f : BALL_R), punch ? 0.02f : -0.04f, -to.z * (punch ? BALL_R + 0.03f : BALL_R) });
            d = Vector3Subtract(want, S);
            len = Vector3Length(d);
            if (len > arm * 0.97f) want = Vector3Add(S, Vector3Scale(d, arm * 0.97f / len));
            s->palmFrom = want;
            s->palmOff = Vector3RotateByAxisAngle((Vector3){ to.x * (BALL_R + (punch ? 0.06f : 0.03f)), punch ? 0.0f : 0.06f, to.z * (BALL_R + (punch ? 0.06f : 0.03f)) }, (Vector3){ 0, 1, 0 }, s->bodyYaw);
        }
        s->palmT = hit;
        w = 1.0f - am_smoothstep((hit - 0.20f) / (follows - 0.20f));
        after = hit;
        if (away && punch)      /* straight up through it, the way it is going */
            want = Vector3Lerp(s->palmFrom, Vector3Add(S, Vector3Scale(Vector3Normalize((Vector3){ to.x * 0.34f + (h ? -0.10f : 0.10f), 1.0f, to.z * 0.34f + 0.05f }), arm * 0.965f)), am_smoothstep(hit / 0.07f));
        else
        want = Vector3Add(s->palmFrom, (Vector3){ to.x * 0.42f * go, (punch ? away ? 0.06f : -0.20f : -0.42f) * go, to.z * 0.42f * go });     /* up and away, or down */
    }
    if (away && after > 0.0f) {     /* and the arm comes down round the outside, never across his face */
        float sx = h ? -1.0f : 1.0f, down = am_smoothstep((after - 0.13f) / 0.26f);
        want = Vector3Lerp(want, Vector3Add(S, Vector3Scale(Vector3Normalize((Vector3){ sx * 0.60f, -0.62f, 0.50f }), arm * 0.84f)), down);
        want.x += sx * 0.26f * sinf(PI * down);
        w = 1.0f;
    }
    d = Vector3Subtract(want, S);
    len = Vector3Length(d);
    if (len > arm * 0.97f) want = Vector3Add(S, Vector3Scale(d, arm * 0.97f / len));
    {
        Transform before;
        float hx = h ? -1.0f : 1.0f, tip = hit < 0.0f ? 0.0f : 0.9f * am_smoothstep(hit / 0.17f);
        moveHand(s->pose, upper[h], lower[h], hand[h], Vector3Lerp(was, want, w), h);
        before = s->pose[hand[h]];
        {       /* a fist with the knuckles to it; or fingers up and spread behind the ball, and the wrist over it as it goes */
            Vector3 fingers = punch ? (Vector3){ to.x, 0.25f - 0.6f * tip, to.z } : (Vector3){ to.x * (0.15f + tip), 1.0f - 0.7f * tip, to.z * (0.15f + tip) };
            Vector3 back = punch ? (Vector3){ -hx * 0.2f * to.z, 0.95f, hx * 0.2f * to.x } : (Vector3){ -to.x, 0.15f + tip, -to.z };
            fingers = Vector3Normalize(fingers);
            back = Vector3Normalize(Vector3Subtract(back, Vector3Scale(fingers, Vector3DotProduct(back, fingers))));
            orientHand(s->pose, hand[h], hx, before.translation, fingers, back);
            s->pose[hand[h]].rotation = QuaternionSlerp(before.rotation, s->pose[hand[h]].rotation, w);
            if (punch || w > 0.5f) openHand(s->pose, hand[h]);
            else fingersFollowHand(s->pose, hand[h], before);
            if (punch) makeFist(s->pose, h == 0, hand[h], fingers, back, w);
        }
    }
    S = s->pose[upper[o]].translation;
    was = s->pose[hand[o]].translation;
    want = Vector3Add(S, (Vector3){ o ? -0.36f : 0.36f, -0.16f, 0.22f });
    moveHand(s->pose, upper[o], lower[o], hand[o], Vector3Lerp(was, want, am_smoothstep((s->leapT - 0.04f) / 0.20f) * (hit < 0.0f ? 1.0f : w)), o);
}

static void squareUp(AnimState *s, float high, float w);
static void uprightBody(AnimState *s, float over, float roll, float twist, float eyes, float w);
static void moveFoot(AnimState *s, int left, Vector3 to, float down, float turned, float out, float roll, const ArenaAnkleHold *ankle, float w);
static void leapBody(AnimState *s)
{
    int idx = (int)(s - as), side, b, nb = MODEL_BONECOUNT(model);
    const int thigh[2] = { boneThighL, boneThighR }, calf[2] = { boneCalfL, boneCalfR };
    const int foot[2] = { boneFootL, boneFootR }, toe[2] = { boneToeL, boneToeR };
    const Transform *flat;
    const float ankle = 0.085f;
    ArenaLeapPose l;
    Vector3 pelvis, chest, shift;
    float leg, trunk, w, fwd, dx, dz;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || bonePelvis < 0 || boneSpine < 0 || clipIdx[C_IDLE] < 0) return;
    for (side = 0; side < 2; side++) if (thigh[side] < 0 || calf[side] < 0 || foot[side] < 0) return;
    flat = clipPose(C_IDLE, 0.0f);
    {
        const GamePlayer *p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
        float in = s->clip == C_MZ_CATCH_GROUND ? fightingForIt(p) * am_smoothstep(s->blend) : 0.0f;
        if (in > 0.01f && boneArmUL >= 0 && boneArmUR >= 0 && boneArmLL >= 0 && boneArmLR >= 0 && boneHandL >= 0 && boneHandR >= 0) {
            const int upper[2] = { boneArmUL, boneArmUR }, lower[2] = { boneArmLL, boneArmLR }, hand[2] = { boneHandL, boneHandR };
            Vector3 ball = Vector3RotateByAxisAngle(Vector3Subtract(W(game.ball.x, BALL_R, game.ball.z), W(s->lastX, 0, s->lastZ)),
                                                    (Vector3){ 0, 1, 0 }, -s->bodyYaw);
            ball = Vector3Scale(ball, 1.0f / bodySize(s));
            squareUp(s, 0.88f, in);     /* knees bent and bodies in, up off his hunkers */
            for (side = 0; side < 2; side++) moveFoot(s, side == 0, (Vector3){ side ? -0.20f : 0.20f, 0.095f, side ? -0.16f : 0.02f }, 0.0f, side ? -0.15f : 0.15f, side ? -0.12f : 0.12f, 0.0f, NULL, in);
            uprightBody(s, 0.42f, 0.10f * sinf(5.5f * game.scramble_time + 1.7f * (float)idx), 0.0f, 0.55f, in);
            for (side = 0; side < 2; side++) {
                Vector3 S = s->pose[upper[side]].translation, was = s->pose[hand[side]].translation, want, d;
                float arm = Vector3Distance(S, s->pose[lower[side]].translation) + Vector3Distance(s->pose[lower[side]].translation, was), len;
                float tug = 0.05f * sinf(9.0f * game.scramble_time + 2.3f * (float)idx + (side ? 1.4f : 0.0f));
                /* his hands are out to hold them off, never on a ball that is on the grass */
                want = Vector3Add(ball, (Vector3){ (side ? -0.44f : 0.44f) + tug, 0.80f + tug, -0.16f });
                d = Vector3Subtract(want, S);
                len = Vector3Length(d);
                if (len > arm * 0.97f) want = Vector3Add(S, Vector3Scale(d, arm * 0.97f / len));
                moveHand(s->pose, upper[side], lower[side], hand[side], Vector3Lerp(was, want, in), side);
            }
            return;
        }
    }
    if (!s->leapOn) {
        /* A catch taken in stride borrows its arms from a leaping one: keep him on the grass. */
        float low = fminf(s->pose[foot[0]].translation.y, s->pose[foot[1]].translation.y);
        int high = s->clip == C_CATCH || s->clip == C_KEEPER_HIGH_CATCH ||
                   (s->blend < 1.0f && (s->prevClip == C_CATCH || s->prevClip == C_KEEPER_HIGH_CATCH));
        if (high && s->gaitWeight < 0.5f && low > 0.10f)
            for (b = 0; b < nb; b++) s->pose[b].translation.y -= low - 0.10f;
        return;
    }
    leg = Vector3Distance(flat[boneThighL].translation, flat[boneCalfL].translation) +
          Vector3Distance(flat[boneCalfL].translation, flat[boneFootL].translation);
    l = arena_leap_pose(&s->leap, s->leapT, s->speed / bodySize(s), s->leapFoot, leg);
    w = s->leapHas = l.weight;
    s->leapDown[0] = l.foot[0].down; s->leapDown[1] = l.foot[1].down;
    if (w <= 0.001f) return;
    fwd = am_smoothstep((s->speed - 0.8f) / 0.8f);
    dx = s->gaitDirX * fwd;
    dz = 1.0f + (s->gaitDirZ - 1.0f) * fwd;

    /* the clip keeps his arms and most of his trunk; he folds a little to load and to land */
    pelvis = s->pose[bonePelvis].translation;
    chest = Vector3Subtract(s->pose[boneSpine].translation, pelvis);
    trunk = atan2f(chest.z, chest.y);
    rotateSubtreeAboutBone(s->pose, bonePelvis, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, (l.lean - trunk) * 0.75f * w));
    pelvis = s->pose[bonePelvis].translation;
    shift = (Vector3){ -pelvis.x * w, (ankle + l.hip * leg - 0.5f * (s->pose[boneThighL].translation.y + s->pose[boneThighR].translation.y)) * w, -pelvis.z * w };
    for (b = 0; b < nb; b++) s->pose[b].translation = Vector3Add(s->pose[b].translation, shift);
    for (side = 0; side < 2; side++) {
        const ArenaLeapFoot *f = &l.foot[side];
        Vector3 hip = s->pose[thigh[side]].translation, old = s->pose[foot[side]].translation, target;
        Quaternion turn = QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, f->pitch);
        float reach = leg * 0.99f, distance;
        target.x = (flat[thigh[side]].translation.x - flat[bonePelvis].translation.x) * 1.15f + f->along * leg * dx;
        target.y = ankle + f->up * leg;
        target.z = f->along * leg * dz;
        target = Vector3Lerp(old, target, w);
        distance = Vector3Distance(hip, target);
        if (distance > reach) target = Vector3Add(hip, Vector3Scale(Vector3Subtract(target, hip), reach / distance));
        solveArm(s->pose, thigh[side], calf[side], foot[side], -1, target, (Vector3){ side ? -0.12f : 0.12f, 0.10f, 1.0f }, target);
        s->pose[foot[side]].rotation = QuaternionSlerp(s->pose[foot[side]].rotation, QuaternionNormalize(QuaternionMultiply(turn, flat[foot[side]].rotation)), w);
        if (toe[side] >= 0) {
            Vector3 along = Vector3Subtract(flat[toe[side]].translation, flat[foot[side]].translation);
            s->pose[toe[side]].translation = Vector3Lerp(Vector3Add(s->pose[toe[side]].translation, Vector3Subtract(target, old)),
                                                         Vector3Add(target, Vector3RotateByQuaternion(along, turn)), w);
            s->pose[toe[side]].rotation = QuaternionSlerp(s->pose[toe[side]].rotation, f->down ? flat[toe[side]].rotation :
                                                          QuaternionNormalize(QuaternionMultiply(turn, flat[toe[side]].rotation)), w);
        }
    }
    {
        int team = idx / GAME_TEAM_SIZE, k = idx % GAME_TEAM_SIZE;
        const GamePlayer *p = &game.players[team][k];
        if ((p->palm_time > 0.0f || p->punch_time > 0.0f || p->up_for || game_palms(&game, team, k)) &&
            boneArmUL >= 0 && boneArmUR >= 0 && boneArmLL >= 0 && boneArmLR >= 0 && boneHandL >= 0 && boneHandR >= 0) {
            Vector3 ball = Vector3RotateByAxisAngle(Vector3Subtract(W(game.ball.x, game.ball.height, game.ball.z), W(s->lastX, 0, s->lastZ)),
                                                    (Vector3){ 0, 1, 0 }, -s->bodyYaw);
            palmIt(s, p, team, Vector3Scale(ball, 1.0f / bodySize(s)));
            if (s->gaitWeight < 0.51f) s->gaitWeight = 0.51f;
            return;
        }
    }
    /* going up for it, his hands go to the ball */
    if (game.ball_team < 0 && game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE].jump_time > 0.0f &&
        boneArmUL >= 0 && boneArmUR >= 0 && boneArmLL >= 0 && boneArmLR >= 0 && boneHandL >= 0 && boneHandR >= 0) {
        const int upper[2] = { boneArmUL, boneArmUR }, lower[2] = { boneArmLL, boneArmLR }, hand[2] = { boneHandL, boneHandR };
        Vector3 ball = Vector3RotateByAxisAngle(Vector3Subtract(W(game.ball.x, game.ball.height, game.ball.z), W(s->lastX, 0, s->lastZ)),
                                                (Vector3){ 0, 1, 0 }, -s->bodyYaw);
        ball = Vector3Scale(ball, 1.0f / bodySize(s));
        float near = Vector3Distance(ball, s->pose[boneSpine1 >= 0 ? boneSpine1 : boneSpine].translation);
        float u = am_smoothstep((s->leapT - 0.10f) / 0.16f) * (1.0f - am_smoothstep((near - 2.2f) / 1.6f)) *
                  am_smoothstep((ball.z + 0.45f) / 0.45f) * am_smoothstep((ball.y - 1.5f) / 0.5f) *
                  (1.0f - am_smoothstep((s->leapT - s->leapPeak - 0.06f) / 0.14f));
        if (u > 0.001f)
            for (side = 0; side < 2; side++) {
                Vector3 S = s->pose[upper[side]].translation, was = s->pose[hand[side]].translation, want, d;
                Vector3 E = s->pose[lower[side]].translation;
                float arm = Vector3Distance(S, E) + Vector3Distance(E, was), len;
                want = Vector3Add(ball, (Vector3){ side ? -0.10f : 0.10f, -0.06f, -0.06f });
                d = Vector3Subtract(want, S);
                len = Vector3Length(d);
                if (len > arm * 0.965f) want = Vector3Add(S, Vector3Scale(d, arm * 0.965f / len));
                moveHand(s->pose, upper[side], lower[side], hand[side], Vector3Lerp(was, want, u), side);
            }
    }
    if (s->gaitWeight < 0.51f) s->gaitWeight = 0.51f;      /* the legs are settled: no clip-foot planting on top */
}

/* Advance the cycle once a frame, drawn or not. A solo comes off whichever foot is coming through,
 * and the cycle is nudged so that foot is in front when the ball reaches it. */
static void advanceGait(AnimState *s, const GamePlayer *p, float dt)
{
    float rate, vx = s->localVx, vz = s->localVz, v = sqrtf(vx * vx + vz * vz);
    if (dt <= 0.0f) return;
    if (p) advanceLeap(s, p, dt);
    rate = s->speed > 0.3f ? gaitFor(s, 0.863f).cadence : 0.0f;
    if (p && (p->action == GAME_ACT_SOLO || s->chipIn > 0.0f)) {
        float left = p->action == GAME_ACT_SOLO ? game_action_contact(GAME_ACT_SOLO) - p->action_time : s->chipIn;
        if (left > 0.0f) {
            const float front = 0.84f;      /* share of the cycle where a swinging foot is furthest forward */
            float due = s->gait + rate * left, errL = front - arena_gait_wrap(due), errR = front - arena_gait_wrap(due + 0.5f), err;
            errL -= roundf(errL);
            errR -= roundf(errR);
            if (!s->soloFoot) s->soloFoot = (fabsf(errL) < fabsf(errR) ? boneFootL : boneFootR) + 1;
            err = s->soloFoot == boneFootL + 1 ? errL : errR;
            if (left > 0.05f) rate += Clamp(err / left, -0.45f * rate, 0.45f * rate);
        }
    } else s->soloFoot = 0;
    s->gait = arena_gait_wrap(s->gait + rate * dt);
    if (v > 0.8f) {
        float a = am_smooth(0.0f, 1.0f, dt, 0.06f);
        s->gaitDirX += (vx / v - s->gaitDirX) * a;
        s->gaitDirZ += (vz / v - s->gaitDirZ) * a;
    } else if (s->gaitDirX == 0.0f && s->gaitDirZ == 0.0f) s->gaitDirZ = 1.0f;
}

/* ---- A kick out of the hands ------------------------------------------------------------------------------
 * As the GAA coaches it: the ball held out in front in both hands, given to the hand on the kicking side, dropped
 * from there on to the instep, struck out in front of him with the toe pointed and the leg nearly straight, and
 * the leg on through towards the target; the other arm goes out wide to balance him, and he keeps his head and
 * chest over it. The clips give the run-up and the standing leg. Times are seconds from the moment of contact;
 * places are metres from his hips, x out to the side of the kicking foot, z towards the target. */
/* The timings and places are Sprite Forge's (motion_recipes/gaelic_strikes.json, by way of strike_moves.h). */
#define FREE_DROP ARENA_FREE_DROP
#define STRIKE_DROP ARENA_KICK_DROP          /* it leaves his hand, low, with time to fall */
/* Where it sits on the instep. */
static Vector3 strikeInstep(const AnimState *s, int left)
{
    Vector3 foot = s->pose[left ? boneFootL : boneFootR].translation, along, up;
    int toe = left ? boneToeL : boneToeR;
    along = toe >= 0 ? Vector3Normalize(Vector3Subtract(s->pose[toe].translation, foot)) : (Vector3){ 0, -0.5f, 0.85f };
    up = Vector3Normalize(Vector3Subtract((Vector3){ 0, 1, 0.05f }, Vector3Scale(along, along.y)));
    return Vector3Add(foot, Vector3Add(Vector3Scale(along, 0.11f), Vector3Scale(up, BALL_R + 0.045f)));
}
/* Standing up straight. The model's own rest pose and the idle are both a crouch. */
static const Transform *tallPose(void)
{
    return clipPose(clipIdx[C_MZ_SHOOT_POINT] >= 0 ? C_MZ_SHOOT_POINT : C_IDLE, 0.0f);
}
/* This player's skeleton as body_pose.h wants it. */
static const ArenaRig *bodyRig(void)
{
    static ArenaRig r;
    static const void *of;
    if (of != (const void *)MODEL_BONES(model) || r.count != MODEL_BONECOUNT(model)) {
        of = MODEL_BONES(model);
        r.count = MODEL_BONECOUNT(model);
        for (int b = 0; b < r.count; b++) r.parent[b] = MODEL_BONES(model)[b].parent;
    }
    r.waist = boneSpine1; r.neck = boneNeck; r.head = boneHead;
    r.thigh[0] = boneThighL; r.thigh[1] = boneThighR; r.calf[0] = boneCalfL; r.calf[1] = boneCalfR;
    r.foot[0] = boneFootL; r.foot[1] = boneFootR; r.toe[0] = boneToeL; r.toe[1] = boneToeR;
    r.tall = tallPose();
    r.head_level = clipPose(C_IDLE, 0.0f)[boneHead].rotation;
    return &r;
}
/* For where he is looking: the face is straight out in front of the head bone. In the idle he stands turned thirty degrees to
 * his right, head and all, and measured from that every man who watched the play looked thirty degrees past it. */
static const ArenaRig *eyesRig(void)
{
    static ArenaRig r;
    r = *bodyRig();
    r.head_level = QuaternionIdentity();
    return &r;
}
static void moveFoot(AnimState *s, int left, Vector3 to, float down, float turned, float out, float roll, const ArenaAnkleHold *ankle, float w)
{
    arena_place_foot(bodyRig(), s->pose, !left, to, down, turned, out, roll, &s->ankle, ankle, w);
}
static void uprightBody(AnimState *s, float over, float roll, float twist, float eyes, float w)
{
    if (boneSpine1 >= 0 && boneHead >= 0) arena_upright_body(bodyRig(), s->pose, over, roll, twist, eyes, w);
}
/* What he does before a free: goes back to his mark, hops the ball or does not, looks at the posts and breathes, and
 * shifts from foot to foot before he goes. How much of it depends on the man and on the free. */
#define HOP_TIME ARENA_FREE_HOP
#define LOOK_TIME ARENA_FREE_LOOK
#define SHIMMY_TIME ARENA_FREE_SHIMMY
typedef struct { float hop, look, shimmy; } FreeRoutine;       /* hop 0..1 through one hop, or less than nothing */
static FreeRoutine freeRoutine(int team, int idx, float t)
{
    FreeRoutine f = { -1.0f, 0.0f, 0.0f };
    unsigned h = ((unsigned)idx * 73u + (unsigned)(game.ball.x * 5.0f) * 19u + (unsigned)(game.ball.z * 5.0f) * 37u) * 2654435761u >> 9;
    int hops = (int)(h % 7u), person = game.human_team[team];
    float left;
    if (as[team * GAME_TEAM_SIZE + idx].sideOn) { f.look = 1.0f - am_smoothstep((t + SIDE_RUN_UP + 0.15f) / 0.30f); return f; }     /* only looks */
    hops = hops < 1 ? 0 : hops < 5 ? 1 : 2;
    if (person) {       /* nobody knows when he will go: hop it once he is back, then wait, shifting now and again */
        float on = game.restart_time - 1.2f;
        if (on >= 0.0f && on < (float)hops * HOP_TIME) f.hop = fmodf(on, HOP_TIME) / HOP_TIME;
        else if (on >= 0.0f) { f.look = 1.0f; f.shimmy = fmodf(on, 2.6f) > 1.7f ? 1.0f : 0.0f; }
        return f;
    }
    left = -t - FREE_RUN_UP;
    if (left <= 0.0f) return f;
    if (left < SHIMMY_TIME) { f.shimmy = h % 5u ? am_smoothstep(left / 0.12f) * am_smoothstep((SHIMMY_TIME - left) / 0.12f) : 0.0f; f.look = 0.6f; }
    else if (left < SHIMMY_TIME + LOOK_TIME) f.look = 1.0f;
    else if (left < SHIMMY_TIME + LOOK_TIME + (float)hops * HOP_TIME) f.hop = 1.0f - fmodf(left - SHIMMY_TIME - LOOK_TIME, HOP_TIME) / HOP_TIME;
    return f;
}
static void strikeFromHands(AnimState *s, int clip, float dt)
{
    int idx = (int)(s - as), team, pi, left, b, nb = MODEL_BONECOUNT(model), free_kick, side;
    const GamePlayer *p;
    float t, k, w, aim, through = 1.0f, size = bodySize(s);
    Vector3 hips, ball, to, rest, moved;
    Transform was[MAX_BONES];
    int ground = s->groundOn, tee, placed, folds;        /* folds: a free off the grass, he folds down over the kick */
    float fold = 0.0f, stands = 0.0f;
    float drop, low = 0.0f, run = s->sideOn ? SIDE_RUN_UP : FREE_RUN_UP;
    FreeRoutine routine = { -1.0f, 0.0f, 0.0f };
    KickStyle own;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE) return;
    team = idx / GAME_TEAM_SIZE; pi = idx % GAME_TEAM_SIZE;
    p = &game.players[team][pi];
    free_kick = s->freeOn;
    tee = ground && keeperTee(team, pi);
    if (!s->kickOn && s->cradleValid) s->kickFrom = s->cradleCenter;
    folds = ground && freeAction(team, pi) != GAME_ACT_KICKOUT;
    if (s->groundOn && p->action == GAME_ACT_NONE && freeCountdown(team, pi) > (folds && !game.human_team[team] ? GROUND_RUN_UP + 1.6f : 0.60f)) { s->kickOn = 0; return; }
    if ((!free_kick && p->action != GAME_ACT_KICK) || !useMeshy || lowKickReview || kickShiftReview || bonePelvis < 0 || boneSpine < 0 ||
        boneArmUL < 0 || boneArmUR < 0 || boneArmLL < 0 || boneArmLR < 0 || boneHandL < 0 || boneHandR < 0 || boneThighL < 0 || boneThighR < 0 ||
        boneCalfL < 0 || boneCalfR < 0 || boneFootL < 0 || boneFootR < 0 || boneSpine1 < 0 || boneHead < 0 || clipIdx[C_IDLE] < 0) { s->kickOn = 0; return; }
    if (free_kick) {
        t = -freeCountdown(team, pi);
        left = freeLeftFoot(pi);
    } else {
        side = kickStandingSide(clip);
        t = p->action_time - game_action_contact(GAME_ACT_KICK);
        if (side < 0) { s->kickOn = 0; return; }
        left = side == 1;
        through = Clamp((p->release_speed - 13.0f) / 11.0f, 0.35f, 1.0f);       /* a short pass is stabbed */
        if (t > 0.0f && game.event == GAME_EVENT_KICK_BLOCKED && game.last_release_team == team && game.last_release_player == pi)
        {   /* it is stopped on his boot, and so is the boot: more so with a man in on top of it */
            int by = game_kick_stretcher(&game, team, pi);
            through = fminf(through, by >= 0 && game.players[1 - team][by].dive_step ? 0.10f : 0.30f);
        }
        low = p->release_speed > 23.0f ? Clamp((5.6f - p->release_lift) / 1.4f, 0.0f, 1.0f) : 0.0f;    /* along the ground, for a goal */
    }
    placed = free_kick && !ground;
    drop = placed ? FREE_DROP : STRIKE_DROP;
    if (placed && t < 0.0f) routine = freeRoutine(team, pi, t);
    k = left ? 1.0f : -1.0f;                                                    /* model +x is his left */
    own = kickStyle(team, pi);
    if (!s->kickOn || t < s->kickTime - 0.2f) {
        Vector3 mid = Vector3Lerp(s->pose[boneHandL].translation, s->pose[boneHandR].translation, 0.5f);
        s->kickOn = 1;
        s->kickIn = 0.0f;
        s->ankle.on = 0;
        arena_wrist_start(&s->wrist[0], s->pose[boneHandL].translation); arena_wrist_start(&s->wrist[1], s->pose[boneHandR].translation);
        if (s->kickFrom.y < 0.3f) s->kickFrom = (Vector3){ mid.x, mid.y + 0.03f, mid.z + 0.08f };
    }
    s->kickTime = t;
    s->kickIn = fminf(1.0f, s->kickIn + dt / (free_kick ? 0.25f : 0.12f));
    w = am_smoothstep(s->kickIn) * (1.0f - am_smoothstep((t - 0.36f) / 0.16f));
    if (ground) w = am_smoothstep((t + 0.52f) / 0.14f) * (1.0f - am_smoothstep((t - 0.34f) / 0.18f));
    if (folds) {
        fold = am_smoothstep((t - 0.03f) / 0.17f) * (1.0f - am_smoothstep((t - 0.27f) / 0.38f));
        stands = am_smoothstep(s->kickIn) * (1.0f - am_smoothstep((t + GROUND_RUN_UP) / 0.30f));       /* waiting, bent forward, arms hanging */
        w = fmaxf(w, stands);
    }
    aim = atan2f(p->release_dx, p->release_dz);
    if (p->action == GAME_ACT_NONE) aim = atan2f((team == 0 ? GAME_PITCH_LENGTH : 0.0f) - p->x, HW - p->z);
    aim = Clamp(wrapAngle(aim - s->bodyYaw), -0.65f, 0.65f);
    memcpy(was, s->pose, sizeof(Transform) * (size_t)nb);

    moved = Vector3RotateByAxisAngle((Vector3){ s->freeX / size, 0, s->freeZ / size }, (Vector3){ 0, 1, 0 }, -s->bodyYaw);
    /* standing foot: beside the ball, and still, while his body goes on over it */
    if (free_kick && t > -0.22f) {
        float hold = am_smoothstep((t + 0.22f) / 0.14f) * (1.0f - am_smoothstep((t - (ground ? 0.14f : 0.26f)) / 0.14f));
        Vector3 at = Vector3RotateByAxisAngle(ground ? (Vector3){ -k * 0.35f, 0, -0.06f } : (Vector3){ -k * 0.10f, 0, 0.16f }, (Vector3){ 0, 1, 0 }, aim);
        for (b = 0; b < nb; b++) s->pose[b].translation.y -= (ground ? 0.125f : 0.05f) * hold + 0.07f * fold;
        at = Vector3Subtract(at, moved);
        {   /* down on the heel with the toe up, it slaps flat, rolls with his lean, and he comes up over the toe */
            float land = 1.0f - am_smoothstep((t + 0.17f) / 0.075f), lift = am_smoothstep((t - (ground ? 0.10f : 0.17f)) / 0.18f);
            float slap = 0.07f * sinf(Clamp((t + 0.095f) / 0.09f, 0.0f, 1.0f) * PI);
            float over = (ground ? 0.34f : 0.08f) * -k * am_smoothstep((t + 0.12f) / 0.12f) * (1.0f - lift);
            at.y = 0.085f + 0.03f * land + 0.055f * lift;
            moveFoot(s, !left, at, -0.52f * land + slap + 0.55f * lift, aim + k * 0.30f * lift, 0.0f, over, NULL, hold);
        }
    }
    if (routine.shimmy > 0.0f) {
        float swing = sinf(t * 9.5f), side_by = 0.055f * swing * routine.shimmy;
        Vector3 feet[2] = { s->pose[boneFootL].translation, s->pose[boneFootR].translation };
        for (b = 0; b < nb; b++) s->pose[b].translation.x += side_by;
        for (side = 0; side < 2; side++) {
            float off_it = fmaxf(0.0f, side ? swing : -swing) * routine.shimmy;
            feet[side].y += 0.055f * off_it;
            moveFoot(s, side == 0, feet[side], 0.30f * off_it, side ? -0.25f : 0.25f, 0.0f, 0.0f, NULL, 1.0f);
        }
    }
    hips = s->pose[bonePelvis].translation;

    {       /* his own back, straight, with the head tilted down over the ball */
        float body = am_smoothstep(s->kickIn) * (1.0f - am_smoothstep((t - (folds ? 0.50f : free_kick ? 0.38f : 0.28f)) / (folds ? 0.28f : 0.18f)));
        float over = ground ? Lerp(0.32f, 0.06f, am_smoothstep((t + 0.30f) / 0.28f)) - 0.08f * am_smoothstep(t / 0.18f)
                            : Lerp(0.30f, -0.08f, am_smoothstep((t + 0.34f) / 0.34f)) + 0.12f * am_smoothstep((t - 0.12f) / 0.22f);
        if (placed) over = 0.10f + (s->sideOn ? 0.34f : 0.48f) * am_smoothstep((t + run) / 0.40f) - (s->sideOn ? 0.48f : 0.62f) * am_smoothstep((t + 0.42f) / 0.42f) + 0.10f * am_smoothstep((t - 0.12f) / 0.22f)
                           - 0.05f * routine.look * (s->sideOn ? 0.0f : sinf(Clamp(-t - FREE_RUN_UP - SHIMMY_TIME, 0.0f, LOOK_TIME) / LOOK_TIME * PI));        /* a breath */
        if (folds) over = 0.40f + 0.38f * am_smoothstep((t + GROUND_RUN_UP) / 0.35f) - 0.76f * am_smoothstep((t + 0.45f) / 0.40f) + 0.66f * fold;
        if (low > 0.0f) over = Lerp(over, 0.72f - 0.34f * am_smoothstep((t + 0.16f) / 0.16f) - 0.10f * am_smoothstep((t - 0.10f) / 0.25f), low);
        float away = (ground ? 0.52f : placed ? 0.20f : 0.12f) * k * am_smoothstep((t + 0.20f) / 0.20f) * (1.0f - am_smoothstep((t - 0.20f) / 0.25f));
        float twist = 0.26f * k * am_smoothstep((t + 0.30f) / 0.22f);
        float eyes = Lerp(0.02f, 0.66f, am_smoothstep((t + 0.85f) / 0.40f)) * (1.0f - 0.85f * am_smoothstep((t - 0.20f) / 0.28f));
        if (ground && t < -0.5f) eyes = 0.42f;
        if (folds) {        /* up at the posts, down at the ball, and down over it as he follows through */
            float look = am_smoothstep((t + GROUND_RUN_UP + 1.25f) / 0.20f) * (1.0f - am_smoothstep((t + GROUND_RUN_UP + 0.45f) / 0.25f));
            eyes = Lerp(0.50f - 0.46f * look, 0.66f, am_smoothstep((t + 0.60f) / 0.30f)) * (1.0f - 0.90f * am_smoothstep((t - 0.34f) / 0.20f));
        }
        if (placed && t < -0.45f) eyes = Lerp(0.34f, 0.62f, am_smoothstep((t + run) / 0.30f)) * (1.0f - routine.look) - 0.06f * routine.look;
        Transform chest = s->pose[boneSpine];
        uprightBody(s, over + 0.05f * own.lean, away * (1.0f + 0.22f * own.lean), twist * (1.0f + 0.25f * own.wide), eyes, body);
        if (folds) {        /* the arms of his run stay on his shoulders as he bends */
            Quaternion by = QuaternionMultiply(s->pose[boneSpine].rotation, QuaternionInvert(chest.rotation));
            for (b = 0; b < nb; b++) {
                if (!boneUnder(b, boneArmUL) && !boneUnder(b, boneArmUR)) continue;
                was[b].translation = Vector3Add(s->pose[boneSpine].translation, Vector3RotateByQuaternion(Vector3Subtract(was[b].translation, chest.translation), by));
                was[b].rotation = QuaternionNormalize(QuaternionMultiply(by, was[b].rotation));
            }
        }
    }

    /* the leg that kicks */
    {
        float leg = am_smoothstep((t + 0.34f) / 0.12f) * (1.0f - am_smoothstep(ground ? (t - 0.53f) / 0.07f : free_kick ? (t - 0.49f) / 0.06f : (t - 0.38f) / 0.14f));
        if (leg > 0.0f) {
            Vector3 f = ground ? (tee ? ARENA_TRACK_AT(ARENA_TEE_FOOT, t) : ARENA_TRACK_AT(ARENA_GROUND_FOOT, t)) : placed ? ARENA_TRACK_AT(ARENA_FREE_FOOT, t) : ARENA_TRACK_AT(ARENA_KICK_FOOT, t);
            Vector3 e = ground ? ARENA_TRACK_AT(ARENA_GROUND_TOE, t) : placed ? ARENA_TRACK_AT(ARENA_FREE_TOE, t) : ARENA_TRACK_AT(ARENA_KICK_TOE, t);
            if (low > 0.0f) f = Vector3Lerp(f, ARENA_TRACK_AT(ARENA_LOW_FOOT, t), low);
            if (folds && !tee) f.y -= 0.16f * fold;
            {       /* his own way of doing it; the strike itself is where the ball is */
                float after = am_smoothstep((t - 0.03f) / 0.12f) * (1.0f - am_smoothstep((t - 0.28f) / 0.16f));
                float before = am_smoothstep((t + 0.33f) / 0.08f) * (1.0f - am_smoothstep((t + 0.17f) / 0.12f));
                f.y += 0.13f * own.high * after * (1.0f - low) + 0.09f * own.back * before;
                f.z += (-0.05f * own.high) * after;
                f.x += -0.08f * own.across * after;
            }
            if (t > 0.0f) f.y = Lerp(fminf(f.y, -0.52f + 0.4f * fminf(t, 0.2f)), f.y, through);
            to = Vector3Add(hips, Vector3RotateByAxisAngle((Vector3){ k * f.x, f.y, f.z }, (Vector3){ 0, 1, 0 }, aim));
            if (ground) {       /* and it does meet the ball, wherever the run has left him */
                float meet = am_smoothstep((t + 0.16f) / 0.16f) * (1.0f - am_smoothstep(t / 0.10f));
                Vector3 want = Vector3RotateByAxisAngle((Vector3){ k * 0.05f, 0, -0.22f }, (Vector3){ 0, 1, 0 }, aim);
                Vector3 at = tee ? ARENA_TRACK_AT(ARENA_TEE_FOOT, 0.0f) : ARENA_TRACK_AT(ARENA_GROUND_FOOT, 0.0f);
                want = Vector3Subtract(want, moved);
                want.y = 0.125f + (tee ? TEE_HIGH : 0.0f);
                at = Vector3Add(hips, Vector3RotateByAxisAngle((Vector3){ k * at.x, at.y, at.z }, (Vector3){ 0, 1, 0 }, aim));
                to = Vector3Add(to, Vector3Scale(Vector3Subtract(want, at), meet));
            }
            to.y = fmaxf(to.y, 0.10f);
            {
                /* loose behind him, locked for the ball, then let go: it flicks up and flops as he brings it down */
                float locked = am_smoothstep((t + 0.10f) / 0.07f) * (1.0f - am_smoothstep((t - 0.015f) / 0.05f));
                ArenaAnkleHold ankle;
                locked = fmaxf(locked, am_smoothstep((t - 0.40f) / 0.09f));
                locked = fmaxf(locked, 1.0f - am_smoothstep((t + 0.34f) / 0.06f));
                ankle.want = t < 0.0f ? 0.34f : ground ? Lerp(0.75f, 1.10f, am_smoothstep((t - 0.02f) / 0.10f)) : Lerp(0.55f - 0.30f * low, 0.92f - 0.50f * low, am_smoothstep((t - 0.05f) / 0.16f));
                ankle.hold = locked;
                ankle.loose = 1.0f + 0.30f * own.loose;
                ankle.dt = dt;
                moveFoot(s, left, to, e.x, aim + k * e.y, k * 0.12f, (ground ? -0.18f : -0.08f) * k * am_smoothstep((t + 0.12f) / 0.10f) * (1.0f - am_smoothstep((t - 0.05f) / 0.20f)), &ankle, leg);
            }
        }
    }

    /* the ball: out in front in both hands, across to the one, and down on to the instep */
    rest = Vector3Add(hips, (Vector3){ 0.0f, 0.15f, 0.38f });
    to = Vector3Add(hips, Vector3RotateByAxisAngle((Vector3){ k * 0.12f, free_kick ? 0.05f : 0.08f, free_kick ? 0.45f : 0.40f }, (Vector3){ 0, 1, 0 }, aim));
    ball = Vector3Lerp(rest, to, am_smoothstep((t + 0.40f) / 0.15f));
    if (placed) {       /* waist high while he stands, down at his thighs as he runs, and out in front to let it go */
        rest = Vector3Add(hips, (Vector3){ 0.0f, Lerp(s->sideOn ? 0.06f : 0.12f, -0.04f, am_smoothstep((t + run) / 0.35f)), 0.40f });
        to = Vector3Add(hips, Vector3RotateByAxisAngle((Vector3){ k * 0.15f, 0.00f, 0.50f }, (Vector3){ 0, 1, 0 }, aim));
        ball = Vector3Lerp(rest, to, am_smoothstep((t + 0.60f) / 0.24f));
    }
    if (low > 0.0f) ball.y -= 0.16f * low;
    if (routine.hop >= 0.0f) {      /* hopped off the grass and taken again */
        float u = routine.hop, grass = BALL_R / size;
        ball.y = u < 0.44f ? Lerp(ball.y, grass, powf(u / 0.44f, 1.7f)) : Lerp(grass, ball.y + 0.10f * sinf((u - 0.44f) / 0.56f * PI), 1.0f - powf(1.0f - (u - 0.44f) / 0.56f, 2.0f));
    }
    ball = Vector3Lerp(s->kickFrom, ball, am_smoothstep(s->kickIn));
    s->kickBall = ball;

    /* hands */
    for (side = 0; side < 2; side++) {
        int lh = side == 0, upper = lh ? boneArmUL : boneArmUR, lower = lh ? boneArmLL : boneArmLR, hand = lh ? boneHandL : boneHandR;
        int drops = lh == left;
        float sx = lh ? 1.0f : -1.0f, off = ground ? 1.0f : am_smoothstep(drops ? (t - drop) / 0.05f : placed ? (t + 0.72f) / 0.09f : (t + (free_kick ? 0.38f : 0.34f)) / (free_kick ? 0.08f : 0.11f));
        Vector3 grip, n = Vector3Normalize(drops ? Vector3Lerp(GRIP_SIDE(sx), (Vector3){ sx * 0.30f, -0.88f, -0.34f }, am_smoothstep(placed ? (t + 0.74f) / 0.14f : (t + 0.44f) / 0.14f)) : GRIP_SIDE(sx));
        Vector3 on = palmOn(ball, n, &grip), away, finger, back;        /* the hand that is left with it is under and behind it */
        away = ground ? (drops ? ARENA_TRACK_AT(ARENA_GROUND_HAND, t) : ARENA_TRACK_AT(ARENA_GROUND_ARM, t))
                      : placed ? (drops ? ARENA_TRACK_AT(ARENA_FREE_HAND, t) : ARENA_TRACK_AT(ARENA_FREE_ARM, t))
                      : (drops ? ARENA_TRACK_AT(ARENA_KICK_HAND, t) : ARENA_TRACK_AT(ARENA_KICK_ARM, t));
        if (routine.hop >= 0.0f) {      /* pushed down, hands open over it, and up it comes into them */
            off = am_smoothstep((routine.hop - 0.10f) / 0.10f) * (1.0f - am_smoothstep((routine.hop - 0.80f) / 0.16f));
            away = (Vector3){ (drops ? 1.0f : -1.0f) * 0.17f, -0.02f, 0.40f };
        }
        if (stands > 0.0f) away = Vector3Lerp(away, (Vector3){ (drops ? 1.0f : -1.0f) * 0.23f, -0.16f, 0.24f }, stands);
        if (!drops) { away.y += 0.10f * own.arm * (1.0f - stands); away.x -= 0.06f * own.wide; }
        away = Vector3Add(hips, Vector3RotateByAxisAngle((Vector3){ k * away.x, away.y, away.z }, (Vector3){ 0, 1, 0 }, aim * 0.5f));
        solveArm(s->pose, upper, lower, hand, -1, Vector3Lerp(on, away, off), (Vector3){ sx * 0.55f, -0.75f, -0.45f }, ball);
        if (!ground && !drops) unwindArm(s->pose, upper, lower, hand, off);
        finger = Vector3Normalize(Vector3Subtract(s->pose[hand].translation, s->pose[lower].translation));
        finger = arena_wrist_trail(&s->wrist[side], s->pose[hand].translation, finger, (drops || ground ? 1.0f : 0.45f) + 0.30f * own.loose, dt);
        finger = Vector3Normalize(Vector3Lerp(grip, finger, off));
        back = Vector3Normalize(Vector3Lerp(n, Vector3Lerp((Vector3){ sx * 0.35f, 0.85f, -0.20f }, (Vector3){ sx * 0.90f, 0.05f, 0.35f }, stands), off));
        orientHand(s->pose, hand, sx, s->pose[hand].translation, finger, back);
        if (off < 0.5f) wrapHand(s->pose, lh ? 1 : -1, ball);
        else openHand(s->pose, hand);
    }
    if (w < 0.999f)
        for (b = 0; b < nb; b++) {
            if (!boneUnder(b, boneArmUL) && !boneUnder(b, boneArmUR)) continue;
            s->pose[b].translation = Vector3Lerp(was[b].translation, s->pose[b].translation, w);
            s->pose[b].rotation = QuaternionSlerp(was[b].rotation, s->pose[b].rotation, w);
        }
}
/* Hips level, square and over his feet, at this height: the idle stands with one hip turned away. */
static void squareUp(AnimState *s, float high, float w)
{
    int side, b, nb = MODEL_BONECOUNT(model);
    Vector3 hips;
    hips = s->pose[bonePelvis].translation;
    for (b = 0; b < nb; b++) {      /* over his feet */
        s->pose[b].translation.x -= hips.x * w;
        s->pose[b].translation.z -= hips.z * w;
        s->pose[b].translation.y += (high - hips.y) * w;
    }
    hips = s->pose[bonePelvis].translation;
    {
        const Transform *tall = tallPose();
        s->pose[bonePelvis].rotation = QuaternionSlerp(s->pose[bonePelvis].rotation, tall[bonePelvis].rotation, w);
        for (side = 0; side < 2; side++) {
            int thigh = side ? boneThighR : boneThighL, calf = side ? boneCalfR : boneCalfL, foot = side ? boneFootR : boneFootL, toe = side ? boneToeR : boneToeL;
            Vector3 by = Vector3Scale(Vector3Subtract(Vector3Add(hips, Vector3Subtract(tall[thigh].translation, tall[bonePelvis].translation)), s->pose[thigh].translation), w);
            s->pose[thigh].translation = Vector3Add(s->pose[thigh].translation, by);
            s->pose[calf].translation = Vector3Add(s->pose[calf].translation, by);
            s->pose[foot].translation = Vector3Add(s->pose[foot].translation, by);
            if (toe >= 0) s->pose[toe].translation = Vector3Add(s->pose[toe].translation, by);
        }
        if (boneSpine1 >= 0) {
            Vector3 by = Vector3Scale(Vector3Subtract(Vector3Add(hips, Vector3Subtract(tall[boneSpine1].translation, tall[bonePelvis].translation)), s->pose[boneSpine1].translation), w);
            for (b = 0; b < nb; b++) if (b == boneSpine1 || boneUnder(b, boneSpine1)) s->pose[b].translation = Vector3Add(s->pose[b].translation, by);
        }
    }
}
/* A goalkeeper ready for a shot: tall, feet narrow and up on his toes, hands at his waist, head forward. Tall
 * because the ball is kicked from the hand and can come in high. With the ball far away he just stands. */
static void keeperSet(AnimState *s, float dt)
{
    int idx = (int)(s - as), team, side;
    const int upper[2] = { boneArmUL, boneArmUR }, lower[2] = { boneArmLL, boneArmLR }, hand[2] = { boneHandL, boneHandR };
    const GamePlayer *p;
    float want = 0.0f, w, bob;
    Vector3 hips;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || idx % GAME_TEAM_SIZE != 0 || boneSpine1 < 0) return;
    team = idx / GAME_TEAM_SIZE;
    p = &game.players[team][0];
    if (useMeshy && p->action == GAME_ACT_NONE && p->jump_time <= 0.0f && !s->leapOn && !s->freeOn && !saveDives(s) && !(game.ball_team == team && game.ball_player == 0) &&
        !(game.restart_pending && game.ball_team == team))
        want = 1.0f - am_smoothstep((hypotf(game.ball.x - p->x, game.ball.z - p->z) - 48.0f) / 14.0f);
    else if (p->action != GAME_ACT_NONE || s->leapOn) s->setOn = 0.0f;
    s->setOn += Clamp(want - s->setOn, -2.5f * dt, 2.5f * dt);
    w = s->setOn * (1.0f - am_smoothstep((s->speed - 0.35f) / 0.7f));
    if (w <= 0.001f || clipIdx[C_IDLE] < 0 || bonePelvis < 0 || boneSpine < 0 || boneFootL < 0 || boneFootR < 0 || boneThighL < 0 || boneThighR < 0 || boneCalfL < 0 || boneCalfR < 0) return;
    for (side = 0; side < 2; side++) if (upper[side] < 0 || lower[side] < 0 || hand[side] < 0) return;
    w = am_smoothstep(w);
    bob = 0.012f * sinf((float)GetTime() * 6.5f + (float)team);
    squareUp(s, 0.895f + bob, w);
    hips = s->pose[bonePelvis].translation;
    for (side = 0; side < 2; side++) {
        float sx = side ? -1.0f : 1.0f;
        moveFoot(s, side == 0, (Vector3){ sx * 0.14f, 0.107f, -0.02f }, 0.19f, sx * 0.20f, sx * 0.06f, 0.0f, NULL, w);
    }
    uprightBody(s, 0.22f, 0.0f, 0.0f, 0.04f, w);
    for (side = 0; side < 2; side++) {
        float sx = side ? -1.0f : 1.0f;
        Vector3 to = Vector3Add(hips, (Vector3){ sx * 0.31f, 0.08f - bob, 0.27f });
        Transform before = s->pose[hand[side]];
        to = Vector3Lerp(before.translation, to, w);
        solveArm(s->pose, upper[side], lower[side], hand[side], -1, to, (Vector3){ sx * 0.6f, -0.35f, -0.70f }, to);
        orientHand(s->pose, hand[side], sx, s->pose[hand[side]].translation, (Vector3){ sx * 0.12f, -0.45f, 0.88f }, Vector3Normalize((Vector3){ sx * 0.85f, 0.45f, -0.10f }));
        s->pose[hand[side]].rotation = QuaternionSlerp(before.rotation, s->pose[hand[side]].rotation, w);
        fingersFollowHand(s->pose, hand[side], before);
    }
}
/* In the line of a free, the full distance back: both arms straight up and apart, to put him off. */
#define ARMS_UP_SWAY 2.4f           /* seconds, there and back */
static void armsUp(AnimState *s, float dt)
{
    const int upper[2] = { boneArmUL, boneArmUR }, lower[2] = { boneArmLL, boneArmLR }, hand[2] = { boneHandL, boneHandR };
    int idx = (int)(s - as), team, side;
    float w, sway;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || idx % GAME_TEAM_SIZE == 0 || !useMeshy || boneSpine1 < 0 || boneHead < 0) return;
    team = idx / GAME_TEAM_SIZE;
    if (game.ball_team == 1 - team && game_in_the_line(&game) == idx % GAME_TEAM_SIZE && s->speed < 1.2f) s->lineHold = 0.70f;
    else s->lineHold = fmaxf(0.0f, s->lineHold - dt);
    if (game.players[team][idx % GAME_TEAM_SIZE].action != GAME_ACT_NONE || s->leapOn) s->lineHold = 0.0f;
    s->lineOn = Clamp(s->lineOn + (s->lineHold > 0.0f ? dt / 0.45f : -dt / 0.35f), 0.0f, 1.0f);
    w = am_smoothstep(s->lineOn);
    if (w <= 0.001f || clipIdx[C_IDLE] < 0) return;
    for (side = 0; side < 2; side++) if (upper[side] < 0 || lower[side] < 0 || hand[side] < 0) return;
    s->lineT += dt;
    sway = sinf(s->lineT * 2.0f * PI / ARMS_UP_SWAY + (float)idx);
    uprightBody(s, 0.02f, 0.03f * sway, 0.0f, -0.05f, w);
    for (side = 0; side < 2; side++) {
        float sx = side ? -1.0f : 1.0f;
        Transform before = s->pose[hand[side]];
        Vector3 at = s->pose[upper[side]].translation, to, along;
        float arm = 0.97f * (Vector3Distance(at, s->pose[lower[side]].translation) + Vector3Distance(s->pose[lower[side]].translation, before.translation));
        along = Vector3Normalize((Vector3){ sx * 0.46f + 0.05f * sway, 0.90f, 0.14f });
        arena_raise_collar(bodyRig(), s->pose, boneSpine, MODEL_BONES(model)[upper[side]].parent, upper[side], along, w);
        at = s->pose[upper[side]].translation;
        to = Vector3Add(at, Vector3Scale(along, arm));
        /* round by the side on the way up, never through his head */
        to = Vector3Lerp(before.translation, to, w);
        to.x += sx * 0.34f * sinf(w * PI);
        solveArm(s->pose, upper[side], lower[side], hand[side], -1, to, (Vector3){ sx * 0.9f, -0.2f, -0.3f }, to);
        unwindArm(s->pose, upper[side], lower[side], hand[side], w);
        orientHand(s->pose, hand[side], sx, s->pose[hand[side]].translation, Vector3Normalize((Vector3){ sx * 0.30f, 0.95f, 0.05f }), (Vector3){ 0.0f, 0.05f, -1.0f });
        s->pose[hand[side]].rotation = QuaternionSlerp(before.rotation, s->pose[hand[side]].rotation, w);
        if (w > 0.5f) openHand(s->pose, hand[side]);
        else fingersFollowHand(s->pose, hand[side], before);
    }
}
/* He watches the game. Off the ball his head follows it, and a man marking somebody looks across at him now and then; the
 * man who has it looks up the field and picks out a team-mate. Not while a move has his head for itself. */
#define WATCH_RUNNING 0.75f         /* rad he turns his head at a run */
#define WATCH_TURN 5.5f             /* radians a second, at most */
static void watchPlay(AnimState *s, float dt)
{
    int idx = (int)(s - as), team = idx / GAME_TEAM_SIZE, me = idx % GAME_TEAM_SIZE, i, official = idx >= 2 * GAME_TEAM_SIZE, on = 1;
    float x = game.ball.x, z = game.ball.z, y = fmaxf(game.ball.height, 0.2f), dx, dz, d, round, up, most, turn;
    float beat = fmodf(s->watchT + 1.7f * (float)idx, 3.4f);
    if (!useMeshy || !haveModel || boneNeck < 0 || boneHead < 0 || boneSpine < 0 || clipIdx[C_IDLE] < 0) return;
    s->watchT += dt;
    if (!official) {
        const GamePlayer *p = &game.players[team][me];
        int carries = game.ball_team == team && game.ball_player == me;
        on = p->action == GAME_ACT_NONE && p->jump_time <= 0.0f && p->stumble_time <= 0.0f && !s->freeOn && !s->kickOn && !s->saveOn && !s->leapOn &&
             s->blockOn <= 0.0f && s->fightOn <= 0.0f && s->liftKind == 0 && !(s->reactClip && s->reactT > 0.0f);
        if (carries) {      /* up the field, and across at the nearest man in front of him for a moment */
            float dir = team == 0 ? 1.0f : -1.0f, best = 26.0f;
            x = p->x + 12.0f * p->facing_x; z = p->z + 12.0f * p->facing_z; y = 1.5f;
            if (beat < 1.1f)
                for (i = 1; i < GAME_TEAM_SIZE; i++) {
                    const GamePlayer *m = &game.players[team][i];
                    float ox = m->x - p->x, oz = m->z - p->z, od = hypotf(ox, oz);
                    if (i == me || m->off || od < 4.0f || od > best || ox * dir < -3.0f) continue;
                    best = od; x = m->x; z = m->z; y = 1.5f;
                }
        } else {
            if (game.ball_team >= 0) y = 1.2f;
            if (game.ball_team == 1 - team && me > 0 && beat < 0.9f && hypotf(x - p->x, z - p->z) > 9.0f) {      /* where has his man gone? */
                float best = 7.0f;
                for (i = 1; i < GAME_TEAM_SIZE; i++) {
                    const GamePlayer *m = &game.players[1 - team][i];
                    float od = hypotf(m->x - p->x, m->z - p->z);
                    if (m->off || od >= best) continue;
                    best = od; x = m->x; z = m->z; y = 1.4f;
                }
            }
        }
    }
    dx = x - s->lastX; dz = z - s->lastZ;
    d = hypotf(dx, dz);
    if (d < 0.6f) on = 0;
    s->watchOn = Clamp(s->watchOn + (on ? dt / 0.30f : -dt / 0.16f), 0.0f, 1.0f);
    if (s->watchOn <= 0.0f) { arena_look_now(eyesRig(), s->pose, &s->watchRound, &s->watchUp); return; }
    if (on) {
        round = Clamp(wrapAngle(yawOf(dx, dz) - s->bodyYaw), -PI, PI);
        /* right behind him he would have to choose a shoulder: he keeps the one he has */
        if (fabsf(round) > 2.5f && round * s->watchRound < 0.0f) round = -round;
        /* Running, a man looks out of the corner of his eye: his head does not go right round, nor down at a ball beside him. */
        most = Lerp(1.45f, WATCH_RUNNING, am_smoothstep((s->speed - 1.5f) / 3.0f));
        round = Clamp(round, -most, most);
        up = Clamp(atan2f(y - 1.62f, d), Lerp(-0.45f, -0.18f, am_smoothstep((s->speed - 1.5f) / 3.0f)), 0.60f);
        most = WATCH_TURN * dt;
        turn = round - s->watchRound;
        s->watchRound += Clamp(turn * fminf(1.0f, 9.0f * dt), -most, most);
        s->watchUp += Clamp((up - s->watchUp) * fminf(1.0f, 9.0f * dt), -most, most);
    }
    arena_look_toward(eyesRig(), s->pose, boneSpine, s->watchRound, s->watchUp, am_smoothstep(s->watchOn));
}
/* Whatever has put his arms up, his shoulders come up under them. */
static void shouldersFollow(AnimState *s)
{
    if (!useMeshy || boneArmUL < 0 || boneArmUR < 0 || boneSpine < 0) return;
    arena_shoulder_follows(bodyRig(), s->pose, boneSpine, MODEL_BONES(model)[boneArmUL].parent, boneArmUL, boneArmLL, boneHandL);
    arena_shoulder_follows(bodyRig(), s->pose, boneSpine, MODEL_BONES(model)[boneArmUR].parent, boneArmUR, boneArmLR, boneHandR);
}
/* The save itself, over the idle or the dive: keeperGoes() has put him where he can reach it. */
static void keeperSave(AnimState *s)
{
    const int upper[2] = { boneArmUL, boneArmUR }, lower[2] = { boneArmLL, boneArmLR }, hand[2] = { boneHandL, boneHandR };
    int idx = (int)(s - as), team, side, b, nb = MODEL_BONECOUNT(model), lead;
    float T = s->saveT, size = bodySize(s), in, out, w, rise = 0.0f, high, reach, got, yaw = s->bodyYaw;
    const GamePlayer *p;
    Transform was[MAX_BONES];
    Vector3 ball, hips, chest, held;
    if (!s->saveOn || idx < 0 || idx >= 2 * GAME_TEAM_SIZE) return;
    team = idx / GAME_TEAM_SIZE;
    p = &game.players[team][idx % GAME_TEAM_SIZE];
    memcpy(was, s->pose, sizeof(Transform) * (size_t)nb);
    ball = Vector3RotateByAxisAngle((Vector3){ s->saveX - p->x - s->freeX, 0, s->saveZ - p->z - s->freeZ }, (Vector3){ 0, 1, 0 }, -yaw);
    ball = Vector3Scale((Vector3){ ball.x, s->saveHigh, ball.z }, 1.0f / size);
    lead = s->saveSide > 0 ? 0 : 1;
    in = am_smoothstep((T + s->saveLead) / fminf(0.20f, s->saveLead));
    out = 1.0f - am_smoothstep((T - (s->saveGot ? 0.98f : 0.50f)) / 0.27f);
    w = in * out;
    if (!saveDives(s)) {
        float down = am_smoothstep((T + 0.34f) / 0.30f) * (s->saveOn == SAVE_LOW ? 1.0f - am_smoothstep((T - 0.26f) / 0.46f) : 1.0f), step[2], over, eyes, roll;
        high = 0.86f;
        if (s->saveOn == SAVE_LOW) high = Lerp(0.90f, 0.50f, down);
        if (s->saveOn == SAVE_HIGH) {       /* dips, pushes off and is at the top as it comes */
            float top = Clamp(ball.y - 1.84f, 0.08f, 0.62f), up = sqrtf(2.0f * top / 9.81f), off = Clamp((T + up + 0.24f) / 0.24f, 0.0f, 1.0f), on = Clamp((T - up) / 0.24f, 0.0f, 1.0f);
            rise = fmaxf(0.0f, top - 0.5f * 9.81f * T * T);
            high = 0.92f - 0.13f * sinf(off * PI) * (T < 0.0f ? 1.0f : 0.0f) - 0.12f * sinf(on * PI) + rise;
        }
        squareUp(s, high, w);
        hips = s->pose[bonePelvis].translation;
        step[lead] = am_smoothstep((T + 0.38f) / 0.20f);
        step[1 - lead] = am_smoothstep((T + 0.20f) / 0.18f);
        for (side = 0; side < 2; side++) {
            float sx = side ? -1.0f : 1.0f, behind = s->saveOn == SAVE_LOW ? (side == lead ? 0.10f : -0.34f) * down : 0.0f, toe = s->saveOn == SAVE_LOW && side != lead ? 0.75f * down : 0.12f;
            Vector3 from = Vector3RotateByAxisAngle((Vector3){ s->saveStepX[side] - p->x - s->freeX, 0, s->saveStepZ[side] - p->z - s->freeZ }, (Vector3){ 0, 1, 0 }, -yaw);
            Vector3 to = Vector3Lerp(Vector3Scale(from, 1.0f / size), (Vector3){ sx * 0.17f, 0, behind - 0.02f }, step[side]);
            to.y = 0.095f + 0.07f * sinf(step[side] * PI) + (toe > 0.2f ? 0.07f * down : 0.0f) + rise * (side == lead ? 1.0f : 1.12f);
            moveFoot(s, side == 0, to, toe + Clamp(rise * 2.6f, 0.0f, 0.75f), sx * 0.22f, sx * (s->saveOn == SAVE_LOW ? 0.45f : 0.08f), 0.0f, NULL, w);
        }
        over = s->saveOn == SAVE_LOW ? Lerp(0.15f, 0.85f, down) : s->saveOn == SAVE_HIGH ? Lerp(0.16f, -0.04f, down) : 0.14f;
        over += 0.12f * am_smoothstep(T / 0.18f) * (1.0f - am_smoothstep((T - 0.35f) / 0.25f));      /* gives with it, and over it */
        roll = -Clamp(ball.x * 0.55f, -0.40f, 0.40f) * down * (1.0f - am_smoothstep((T - 0.15f) / 0.25f));
        eyes = Clamp((hips.y + 0.66f - ball.y) * 0.80f, -0.65f, 0.75f);
        uprightBody(s, over, roll, 0.0f, eyes * in, w);
    }
    if (saveDives(s)) {     /* a little higher or lower off the grass, so that he meets it */
        float over = ball.y - 0.5f * (s->pose[boneArmUL].translation.y + s->pose[boneArmUR].translation.y);
        float by = Clamp(over - Clamp(over, -0.40f, 0.40f), s->saveOn == SAVE_DIVE_HIGH ? -0.12f : -0.03f, 0.28f);
        by *= am_smoothstep((T + 0.34f) / 0.32f) * (1.0f - am_smoothstep((T - 0.04f) / 0.26f));
        for (b = 0; b < nb; b++) s->pose[b].translation.y += by;
    }
    hips = s->pose[bonePelvis].translation;
    chest = Vector3Lerp(s->pose[boneArmUL].translation, s->pose[boneArmUR].translation, 0.5f);
    held = Vector3Add(chest, (Vector3){ 0.0f, -0.27f, 0.25f });      /* hugged into his chest */
    got = s->saveGot ? am_smoothstep((T - 0.10f) / 0.34f) : 0.0f;
    ball.z -= 0.09f * am_smoothstep(T / 0.12f);
    ball = Vector3Lerp(ball, held, got);
    s->saveBall = T >= 0.0f ? ball : Vector3Add(ball, Vector3Scale(Vector3RotateByAxisAngle(s->saveCame, (Vector3){ 0, 1, 0 }, -yaw), T / size));
    reach = saveDives(s) ? am_smoothstep((T + 0.42f) / 0.40f) * (1.0f - am_smoothstep((T - 0.05f) / 0.20f)) :
            am_smoothstep((T + 0.36f) / 0.28f) * (s->saveGot || T < 0.0f ? 1.0f : 1.0f - am_smoothstep((T - 0.08f) / 0.30f));
    for (side = 0; side < 2; side++) {
        float sx = side ? -1.0f : 1.0f;
        Vector3 at = ball, finger, back, to, n, grip;
        Transform before = s->pose[hand[side]];
        at.z += 0.10f * (1.0f - am_smoothstep((T + 0.10f) / 0.10f));       /* the hands go out to it */
        n = Vector3Normalize(Vector3Lerp((Vector3){ sx * 0.62f, 0.02f, -0.72f }, (Vector3){ sx * 0.90f, -0.25f, -0.35f }, got));
        finger = saveDives(s) ? Vector3Normalize((Vector3){ at.x - chest.x, (s->saveOn == SAVE_DIVE_LOW ? 0.35f : 1.0f) * (at.y - chest.y), at.z - chest.z }) :      /* along the grass, whatever way his chest is turned */
                 Vector3Normalize(Vector3Lerp((Vector3){ sx * 0.10f, -0.85f, 0.35f }, (Vector3){ -sx * 0.22f, 0.92f, 0.22f }, am_smoothstep((at.y - hips.y + 0.10f) / 0.45f)));
        if (saveDives(s)) n = Vector3Normalize(Vector3Add((Vector3){ 0, 0, -0.80f }, Vector3Scale(Vector3CrossProduct(finger, (Vector3){ 0, 0, 1 }), sx * (s->saveOn == SAVE_DIVE_LOW && side != lead ? 0.95f : 0.60f))));      /* the top arm over it, the other under it */
        palmOn(at, n, &grip);
        finger = Vector3Normalize(Vector3Lerp(finger, grip, got));
        finger = Vector3Normalize(Vector3Subtract(finger, Vector3Scale(n, Vector3DotProduct(finger, n))));
        to = Vector3Subtract(Vector3Add(at, Vector3Scale(n, BALL_R + 0.034f)), Vector3Scale(finger, s->saveOn == SAVE_DIVE_LOW && side != lead ? 0.045f : 0.080f));
        if (saveDives(s)) {     /* at full stretch the shoulder goes with the arm */
            Vector3 S = s->pose[upper[side]].translation, d = Vector3Subtract(to, S);
            float arm = 0.97f * (Vector3Distance(S, s->pose[lower[side]].translation) + Vector3Distance(s->pose[lower[side]].translation, before.translation));
            float far = Vector3Length(d), more = Clamp(far - arm, 0.0f, 0.06f) * reach;
            for (b = 0; b < nb && more > 0.0f; b++) if (b == upper[side] || boneUnder(b, upper[side])) s->pose[b].translation = Vector3Add(s->pose[b].translation, Vector3Scale(d, more / far));
        }
        to = Vector3Lerp(before.translation, to, reach);
        solveArm(s->pose, upper[side], lower[side], hand[side], -1, to, saveDives(s) ? (Vector3){ 0.0f, side == lead ? -0.35f : 0.80f, 0.55f } : (Vector3){ sx * 0.65f, -0.60f, -0.25f }, at);
        back = n;
        orientHand(s->pose, hand[side], sx, s->pose[hand[side]].translation, finger, back);
        s->pose[hand[side]].rotation = QuaternionSlerp(before.rotation, s->pose[hand[side]].rotation, reach);
        if (s->saveGot && T >= 0.0f) wrapHand(s->pose, side ? -1 : 1, ball);
        else if (reach > 0.5f) openHand(s->pose, hand[side]);
        else fingersFollowHand(s->pose, hand[side], before);
    }
    if (saveDives(s) || w > 0.999f) return;
    for (b = 0; b < nb; b++) {
        s->pose[b].translation = Vector3Lerp(was[b].translation, s->pose[b].translation, w);
        s->pose[b].rotation = QuaternionSlerp(was[b].rotation, s->pose[b].rotation, w);
    }
    if (s->saveGot && s->cradleValid && out < 1.0f) s->saveBall = Vector3Lerp(s->cradleCenter, s->saveBall, out);
}
/* ---- What he makes of it: both arms up for a goal, one for a two-pointer, hands on his head for a miss, an appeal
 * against a free, a hand up for the ball. From the waist up only, so he goes on running. */
static float reactFrom(int clip) { return clip == C_RE_CALL ? 0.85f : 0.20f; }
static float reactLong(int clip) { return clip == C_RE_CALL ? 0.95f : clip == C_RE_APPEAL ? 1.30f : clip == C_RE_HEAD ? 1.55f : clip == C_RE_POINT ? 1.60f : 1.75f; }
static void react(int team, int idx, int clip, float wait)
{
    AnimState *s;
    if (team < 0 || team > 1 || idx < 0 || idx >= GAME_TEAM_SIZE || !useMeshy || clipIdx[clip] < 0 || game.players[team][idx].off) return;
    s = &as[team * GAME_TEAM_SIZE + idx];
    s->reactClip = clip;
    s->reactT = -wait;
}
/* The men of a side nearest a place, nearest first; returns how many. */
static int nearestMen(int team, float x, float z, int except, int *who, int most)
{
    int n = 0;
    for (int k = 0; k < most; k++) {
        float best = 1e9f;
        int at = -1;
        for (int i = 1; i < GAME_TEAM_SIZE; i++) {
            const GamePlayer *p = &game.players[team][i];
            float d = hypotf(p->x - x, p->z - z);
            int had = i == except || p->off;
            for (int j = 0; j < n; j++) had |= who[j] == i;
            if (!had && d < best) { best = d; at = i; }
        }
        if (at < 0) break;
        who[n++] = at;
    }
    return n;
}
static void reactTo(GameEvent ev, int by, int kicker)
{
    int who[3], n;
    if (by < 0 || by > 1 || kicker < 0 || kicker >= GAME_TEAM_SIZE) return;
    switch (ev) {
    case GAME_EVENT_GOAL:
        react(by, kicker, C_RE_GOAL, 0.15f);
        n = nearestMen(by, game.players[by][kicker].x, game.players[by][kicker].z, kicker, who, 3);
        for (int k = 0; k < n; k++) react(by, who[k], k == 1 ? C_RE_APPLAUD : C_RE_GOAL, 0.35f + 0.22f * (float)k);
        react(1 - by, 0, C_RE_HEAD, 0.9f);
        break;
    case GAME_EVENT_TWO_POINT: react(by, kicker, C_RE_POINT, 0.2f); break;
    case GAME_EVENT_WIDE: case GAME_EVENT_POST_HIT: case GAME_EVENT_KEEPER_SAVE:
        if (game_distance_to_goal(by, game.players[by][kicker].x, game.players[by][kicker].z) < 42.0f) react(by, kicker, C_RE_HEAD, 0.25f);
        break;
    case GAME_EVENT_TACKLE_BEHIND: case GAME_EVENT_TACKLE_SHOULDER: case GAME_EVENT_FOUL_TACKLE:       /* never me, referee */
        n = nearestMen(1 - game.event_team, game.ball.x, game.ball.z, -1, who, 1);
        if (n) react(1 - game.event_team, who[0], C_RE_APPEAL, 0.35f);
        break;
    default: break;
    }
}
/* Once a frame: whatever has just happened; and now and again a forward with nobody near him puts his hand up for it. */
static void reactions(float dt)
{
    static float wait = 4.0f, seen;
    static GameEvent last = GAME_EVENT_NONE;
    if (game.event != GAME_EVENT_NONE && (game.event != last || game.event_time > seen + 0.05f)) reactTo(game.event, game.last_release_team, game.last_release_player);
    last = game.event; seen = game.event_time;
    int team = game.ball_team, from = game.ball_player, best = -1;
    float most = 7.0f;
    wait -= dt;
    if (wait > 0.0f || team < 0 || from < 0 || game.restart_pending) return;
    for (int i = 8; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *p = &game.players[team][i];
        float d = hypotf(p->x - game.ball.x, p->z - game.ball.z), room = 99.0f;
        if (i == from || p->off || p->action != GAME_ACT_NONE || d < 9.0f || d > 34.0f) continue;
        for (int j = 0; j < GAME_TEAM_SIZE; j++) if (!game.players[1 - team][j].off) room = fminf(room, hypotf(game.players[1 - team][j].x - p->x, game.players[1 - team][j].z - p->z));
        if (room > most) { most = room; best = i; }
    }
    if (best < 0) { wait = 0.5f; return; }
    react(team, best, C_RE_CALL, 0.0f);
    wait = 5.0f + (float)(best % 4);
}
static void reactBody(AnimState *s, float dt)
{
    int idx = (int)(s - as), nb = MODEL_BONECOUNT(model);
    const GamePlayer *p;
    const Transform *at;
    float w;
    if (!s->reactClip || idx < 0 || idx >= 2 * GAME_TEAM_SIZE || boneSpine1 < 0) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    s->reactT += dt;
    if (s->reactT >= reactLong(s->reactClip) || p->action != GAME_ACT_NONE || p->jump_time > 0.0f || p->stumble_time > 0.0f || s->freeOn || s->saveOn ||
        (game.ball_team == idx / GAME_TEAM_SIZE && game.ball_player == idx % GAME_TEAM_SIZE)) { s->reactClip = 0; return; }
    if (s->reactT <= 0.0f) return;
    w = am_smoothstep(s->reactT / 0.28f) * (1.0f - am_smoothstep((s->reactT - reactLong(s->reactClip) + 0.35f) / 0.35f));
    at = clipPose(s->reactClip, reactFrom(s->reactClip) + s->reactT);
    {
        Vector3 waist = s->pose[boneSpine1].translation;
        int neck = boneNeck >= 0 ? boneNeck : boneHead;
        Vector3 was = s->pose[neck].translation, up = Vector3Subtract(Vector3Lerp(was, Vector3Add(waist, Vector3Subtract(at[neck].translation, at[boneSpine1].translation)), w), was);
        for (int b = 0; b < nb; b++) {
            if (!boneUnder(b, boneSpine1)) continue;
            if (boneUnder(b, neck)) { s->pose[b].translation = Vector3Add(s->pose[b].translation, up); continue; }     /* his head stays his own: the clips look at the sky */
            s->pose[b].translation = Vector3Lerp(s->pose[b].translation, Vector3Add(waist, Vector3Subtract(at[b].translation, at[boneSpine1].translation)), w);
            s->pose[b].rotation = QuaternionSlerp(s->pose[b].rotation, at[b].rotation, w);
        }
    }
}
/* Blocking a kick, as it is coached: he goes for the boot from beside the line of the kick, not with his body in front
 * of it. Both arms out straight and level with each other, the hands a little apart, and the ball comes off the palms at
 * arm's length. He goes for every kick he is near enough to; when he does not get it he is a touch late and low. */
#define BLOCK_BESIDE 0.38f          /* the ball passes this far to the side of his chest */
#define BLOCK_REACHES 0.62f         /* and his palms are this far out in front of his hips */
static void blockGoes(AnimState *s, int team, int idx, float dt)
{
    const GamePlayer *p = &game.players[team][idx];
    int on = 0;
    float most = 3.6f * dt, d;
    if (idx == 0 || !useMeshy || !haveModel || boneSpine1 < 0) return;
    if (game_stands_in(&game) == idx && 1 - team == (game.restart_pending ? game_restart_team(&game) : game.last_release_team)) {
        const GamePlayer *o = &game.players[1 - team][game.restart_pending && game.ball_team == 1 - team ? game.ball_player : game.last_release_player];
        float left = game_action_contact(GAME_ACT_FREE_KICK) - o->action_time;
        if (game.restart_pending && o->action == GAME_ACT_FREE_KICK && left < 0.30f) {      /* hands up as he kicks */
            float d = fmaxf(hypotf(p->x - o->x, p->z - o->z) - 0.45f, 0.5f), l = fmaxf(hypotf(o->release_dx, o->release_dz), 0.1f), t = d / fmaxf(o->release_speed, 5.0f);
            s->blockStand = 1; s->blockT = 0.0f; s->blockLead = 0;
            s->blockAt = W(o->x + o->release_dx / l * d, Clamp(GAME_BALL_REST + 0.17f + o->release_lift * t - 0.5f * GAME_BALL_GRAVITY * t * t, 0.7f, 2.45f), o->z + o->release_dz / l * d);
            on = 1;
        } else if (!game.restart_pending && s->blockStand) {
            s->blockGot = game.too_close_call > 0.0f;
            if (s->blockGot) s->blockT += dt;
            on = game.too_close_call <= 0.0f || s->blockT < 0.30f;
        }
        s->blockOn = Clamp(s->blockOn + (on ? dt / 0.20f : -dt / 0.36f), 0.0f, 1.0f);
        return;
    }
    if (s->blockStand && s->blockOn > 0.0f) { s->blockOn = fmaxf(0.0f, s->blockOn - dt / 0.36f); return; }
    s->blockStand = 0;
    if (p->action == GAME_ACT_DIVE && p->dive_step && p->dive_at) {       /* across from the side of him, and down to it with both hands */
        const GamePlayer *o = &game.players[1 - team][p->dive_at - 1];
        float left = game_action_contact(GAME_ACT_KICK) - o->action_time, x, z, l = fmaxf(hypotf(o->release_dx, o->release_dz), 0.1f), dx = p->release_dx, dz = p->release_dz, tx, tz;
        s->blockStep = 1;
        if (o->action == GAME_ACT_KICK && left > 0.0f) {
            game_stretch_point(&game, 1 - team, p->dive_at - 1, &x, &z);
            s->blockT = 0.0f;
            s->blockAt = W(x, 0.50f, z);
            s->blockGot = game_stretch_gets_it(&game, 1 - team, p->dive_at - 1, idx);
            /* off to the side the kick is going, so that he is not in on top of the kicker */
            s->blockLead = dz * o->release_dx - dx * o->release_dz > 0.0f;
            {
                float kx = o->release_dx / l, kz = o->release_dz / l, along = kx * dx + kz * dz, off;
                kx -= along * dx; kz -= along * dz;
                off = 0.36f / fmaxf(hypotf(kx, kz), 0.35f);
                tx = x - dx * 0.62f + kx * off - p->x;
                tz = z - dz * 0.62f + kz * off - p->z;
            }
            d = hypotf(tx, tz);
            if (d > 1.2f) { tx *= 1.2f / d; tz *= 1.2f / d; }
            d = Clamp(dt / fmaxf(left, dt), 0.0f, 1.0f);         /* there as it is struck */
            s->freeX += (tx - s->freeX) * d; s->freeZ += (tz - s->freeZ) * d;
        } else s->blockT = fmaxf(s->blockT, 1e-4f) + dt;
        s->blockOn = Clamp(s->blockOn + (s->blockT < 0.26f ? dt / 0.24f : -dt / 0.36f), 0.0f, 1.0f);
        return;
    }
    if (s->blockStep && s->blockOn > 0.0f) { s->blockOn = fmaxf(0.0f, s->blockOn - dt / 0.36f); return; }
    s->blockStep = 0;
    for (int k = 1; k < GAME_TEAM_SIZE; k++) {
        const GamePlayer *o = &game.players[1 - team][k];
        float left = game_action_contact(GAME_ACT_KICK) - o->action_time, l, ahead, dx, dz, fx, fz, side, tx, tz;
        if (o->action != GAME_ACT_KICK || left < -0.16f || left > 0.32f || (left > 0.0f && game.restart_pending)) continue;
        if (left > 0.0f ? game_kick_blocker(&game, 1 - team, k) != idx : s->blockOn < 0.3f) continue;
        on = 1;
        if (left <= 0.0f) { s->blockT = fmaxf(-left, 1e-4f); continue; }        /* it is struck: his hands stay where they were */
        s->blockT = 0.0f;
        l = fmaxf(hypotf(o->release_dx, o->release_dz), 0.1f);
        dx = o->release_dx / l; dz = o->release_dz / l;
        ahead = game_block_ahead(&game, 1 - team, k, idx);
        s->blockAt = W(o->x + dx * ahead, 0.55f, o->z + dz * ahead);
        s->blockGot = game_kick_is_blocked(&game, 1 - team, k, idx);
        /* his own side of the line; facing back along it, his left is (-dz, dx) turned about */
        side = (p->x - o->x) * dz - (p->z - o->z) * dx;
        if (s->blockOn <= 0.0f) s->blockLead = fabsf(side) > 0.05f ? side < 0.0f : idx & 1;
        fx = dz * (s->blockLead ? -1.0f : 1.0f); fz = -dx * (s->blockLead ? -1.0f : 1.0f);
        tx = o->x + dx * (ahead + BLOCK_REACHES) + fx * BLOCK_BESIDE - p->x;
        tz = o->z + dz * (ahead + BLOCK_REACHES) + fz * BLOCK_BESIDE - p->z;
        d = hypotf(tx, tz);
        if (d > 0.75f) { tx *= 0.75f / d; tz *= 0.75f / d; }
        d = hypotf(tx - s->freeX, tz - s->freeZ);
        if (d > 1e-4f) { float by = fminf(1.0f, most / d); s->freeX += (tx - s->freeX) * by; s->freeZ += (tz - s->freeZ) * by; }
    }
    if (p->action != GAME_ACT_NONE && p->action != GAME_ACT_TACKLE) on = 0;
    s->blockOn = Clamp(s->blockOn + (on ? dt / 0.20f : -dt / 0.36f), 0.0f, 1.0f);
}
static void blockKick(AnimState *s)
{
    const int upper[2] = { boneArmUL, boneArmUR }, lower[2] = { boneArmLL, boneArmLR }, hand[2] = { boneHandL, boneHandR };
    int idx = (int)(s - as), side;
    float w, still, size = bodySize(s), sx = s->blockLead ? -1.0f : 1.0f;
    const GamePlayer *p;
    Vector3 ball, chest, out, across;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || s->blockOn <= 0.0f) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    w = am_smoothstep(s->blockOn);
    still = w * (1.0f - 0.6f * am_smoothstep((s->speed - 3.0f) / 2.5f));      /* flat out, his legs keep going */
    ball = Vector3Subtract(s->blockAt, W(p->x + s->freeX, 0, p->z + s->freeZ));
    ball = Vector3Scale(Vector3RotateByAxisAngle(ball, (Vector3){ 0, 1, 0 }, -s->bodyYaw), 1.0f / size);
    if (!s->blockGot && !s->blockStand) ball = Vector3Add(ball, (Vector3){ -sx * 0.20f, -0.16f, -0.06f });
    squareUp(s, s->blockStand ? 0.86f : 0.66f, w);
    for (side = 0; side < 2; side++) {      /* a long step to the side the ball is on */
        float fx = side ? -1.0f : 1.0f;
        Vector3 foot = side == s->blockLead ? (Vector3){ fx * 0.24f, 0.095f, 0.38f } : (Vector3){ fx * 0.14f, 0.16f, -0.46f };
        if (s->blockStand) foot = (Vector3){ fx * 0.20f, 0.095f, side ? -0.10f : 0.10f };
        moveFoot(s, side == 0, foot, s->blockStand ? 0.0f : side == s->blockLead ? 0.05f : 0.70f, fx * 0.18f, fx * 0.12f, 0.0f, NULL, still);
    }
    if (s->blockStand) uprightBody(s, 0.10f, 0.0f, 0.0f, 0.05f, w);
    else uprightBody(s, 0.82f, -sx * 0.22f, sx * 0.60f, 0.10f, w);
    chest = Vector3Lerp(s->pose[boneArmUL].translation, s->pose[boneArmUR].translation, 0.5f);
    out = Vector3Normalize(Vector3Subtract(ball, chest));       /* both arms go this way, side by side */
    across = Vector3Normalize(Vector3CrossProduct((Vector3){ 0, 1, 0 }, out));
    for (side = 0; side < 2; side++) {
        float hx = side ? -1.0f : 1.0f;
        Transform before = s->pose[hand[side]];
        Vector3 shoulder = s->pose[upper[side]].translation, to, fingers, back;
        float arm = 0.985f * (Vector3Distance(shoulder, s->pose[lower[side]].translation) + Vector3Distance(s->pose[lower[side]].translation, before.translation));
        /* palms to the ball: fingers up and spread, the backs of the hands towards him */
        fingers = Vector3Normalize(Vector3Add(Vector3Scale(out, 0.25f), Vector3Add((Vector3){ 0, 0.95f, 0 }, Vector3Scale(across, hx * 0.18f))));
        back = Vector3Normalize(Vector3Negate(Vector3Subtract(out, Vector3Scale(fingers, Vector3DotProduct(out, fingers)))));
        /* the wrist: the palm behind the ball, half a ball to its own side */
        to = Vector3Add(Vector3Subtract(ball, Vector3Scale(out, BALL_R + 0.034f)), Vector3Scale(across, hx * 0.085f));
        to = Vector3Subtract(to, Vector3Scale(fingers, 0.080f));
        if (Vector3Distance(shoulder, to) < arm)        /* and the arm straight, whatever is left over */
            to = Vector3Add(shoulder, Vector3Scale(Vector3Normalize(Vector3Subtract(to, shoulder)), Lerp(Vector3Distance(shoulder, to), arm, s->blockGot || s->blockStand ? 0.0f : 0.7f)));
        solveArm(s->pose, upper[side], lower[side], hand[side], -1, Vector3Lerp(before.translation, to, w), (Vector3){ hx * 0.5f, -0.6f, -0.2f }, to);
        orientHand(s->pose, hand[side], hx, s->pose[hand[side]].translation, fingers, back);
        s->pose[hand[side]].rotation = QuaternionSlerp(before.rotation, s->pose[hand[side]].rotation, w);
        if (w > 0.5f) openHand(s->pose, hand[side]);
        else fingersFollowHand(s->pose, hand[side], before);
    }
}
/* His free hand on the man beside him, arm out straight, and then away as he drops the ball. */
#define PUSH_HIGH 0.12f         /* m over the middle of his chest */
#define PUSH_AHEAD 0.24f        /* m in front of his own shoulder, at least */
#define PUSH_TURNS 0.25f        /* rad his chest turns to him */
#define PUSH_LEANS 0.10f
static void holdOff(AnimState *s)
{
    int idx = (int)(s - as), right, up, lo, ha, pushing;
    const GamePlayer *p, *o;
    const AnimState *os;
    Vector3 to, shoulder, was, way, fingers, back;
    Transform before;
    float w, size = bodySize(s), arm;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || !useMeshy) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    pushing = p->push_time > 0.0f && p->push_with && p->action != GAME_ACT_KICK;
    if (!pushing && (p->action != GAME_ACT_KICK || !p->hand_off)) return;
    w = pushing ? am_smoothstep(p->push_time / 0.12f) * (1.0f - am_smoothstep((p->push_time - 0.28f) / (GAME_PUSH_LASTS - 0.28f))) :
        am_smoothstep(p->action_time / 0.08f) * (1.0f - am_smoothstep((p->action_time - 0.22f) / 0.16f));
    if (w <= 0.0f) return;
    right = pushing ? 0 : game_left_footed(idx % GAME_TEAM_SIZE);
    o = &game.players[1 - idx / GAME_TEAM_SIZE][(pushing ? p->push_with : p->hand_off) - 1];
    os = &as[(1 - idx / GAME_TEAM_SIZE) * GAME_TEAM_SIZE + (pushing ? p->push_with : p->hand_off) - 1];
    if (pushing) right = (o->x - p->x) * cosf(s->bodyYaw) - (o->z - p->z) * sinf(s->bodyYaw) < 0.0f;        /* the near hand; or, kicking, the one on the side of his standing foot */
    up = right ? boneArmUR : boneArmUL; lo = right ? boneArmLR : boneArmLL; ha = right ? boneHandR : boneHandL;
    to = W(o->x + os->freeX, 1.26f, o->z + os->freeZ);
    if (pushing && os->poseValid && boneSpine >= 0) {      /* where his chest is, leaning as he is, and not over his boots */
        to = Vector3RotateByAxisAngle(os->pose[boneSpine].translation, (Vector3){ 0, 1, 0 }, os->bodyYaw);
        to = Vector3Add(to, W(o->x + os->freeX, PUSH_HIGH, o->z + os->freeZ));
    }
    to = Vector3Subtract(to, W(p->x + s->freeX, 0, p->z + s->freeZ));
    to = Vector3Scale(Vector3RotateByAxisAngle(to, (Vector3){ 0, 1, 0 }, -s->bodyYaw), 1.0f / size);
    if (pushing) {      /* his chest comes round behind the hand, and he leans on it: the arm is out in front of his shoulder, not hung off the side of him */
        float sx = right ? -1.0f : 1.0f;
        rotateSubtreeAboutBone(s->pose, boneSpine1, QuaternionMultiply(QuaternionFromAxisAngle((Vector3){ 0, 0, 1 }, -sx * PUSH_LEANS * w), QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, sx * PUSH_TURNS * w)));
        to.z = fmaxf(to.z, s->pose[up].translation.z + PUSH_AHEAD);        /* never back past his own shoulder: it would hang out of its socket */
        to.y = Clamp(to.y, s->pose[up].translation.y - 0.03f, s->pose[up].translation.y + 0.10f);       /* and level: a man who dips is met on the shoulder */
    }
    before = s->pose[ha];
    shoulder = s->pose[up].translation;
    way = Vector3Normalize(Vector3Subtract(to, shoulder));
    to = Vector3Subtract(to, Vector3Scale(way, 0.20f));     /* his chest, not the middle of him */
    arm = 0.98f * (Vector3Distance(shoulder, s->pose[lo].translation) + Vector3Distance(s->pose[lo].translation, before.translation));
    if (Vector3Distance(shoulder, to) > arm) to = Vector3Add(shoulder, Vector3Scale(way, arm));
    was = before.translation;
    solveArm(s->pose, up, lo, ha, -1, Vector3Lerp(was, to, w), pushing ? (Vector3){ right ? -0.25f : 0.25f, -0.45f, -0.75f } : (Vector3){ right ? -0.4f : 0.4f, -0.7f, -0.2f }, to);
    fingers = Vector3Normalize(Vector3Subtract((Vector3){ 0, 1, 0 }, Vector3Scale(way, way.y)));       /* an open palm */
    back = Vector3Negate(way);
    orientHand(s->pose, ha, right ? -1.0f : 1.0f, s->pose[ha].translation, fingers, back);
    s->pose[ha].rotation = QuaternionSlerp(before.rotation, s->pose[ha].rotation, w);
    if (w > 0.5f) openHand(s->pose, ha);
    else fingersFollowHand(s->pose, ha, before);
}
/* Last, when the feet are where they will be drawn: the ball falls from his hand on to the boot. */
static void strikeBall(AnimState *s, int clip)
{
    int idx = (int)(s - as), left;
    float u, drop = s->freeOn ? FREE_DROP : STRIKE_DROP;
    if (!s->kickOn || s->groundOn || idx < 0 || idx >= 2 * GAME_TEAM_SIZE) return;
    left = s->freeOn ? freeLeftFoot(idx % GAME_TEAM_SIZE) : kickStandingSide(clip) == 1;
    u = Clamp((s->kickTime - drop) / (-0.015f - drop), 0.0f, 1.0f);
    if (u <= 0.0f) return;
    {
        Vector3 to = strikeInstep(s, left), at = Vector3Lerp(s->kickBall, to, u);
        /* falls, and does not chase the boot round behind him */
        at.y = Lerp(s->kickBall.y, to.y, 0.45f * u + 0.55f * u * u);
        if (u < 1.0f) {
            Vector3 meet = Vector3Add(s->pose[bonePelvis].translation, Vector3RotateByAxisAngle((Vector3){ (left ? 1.0f : -1.0f) * (s->freeOn ? 0.19f : 0.14f), 0, 0.62f }, (Vector3){ 0, 1, 0 },
                                      Clamp(wrapAngle(atan2f(game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE].release_dx,
                                                             game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE].release_dz) - s->bodyYaw), -0.65f, 0.65f)));
            float on = am_smoothstep((u - 0.84f) / 0.16f), y = Lerp(0.44f, to.y, on);
            meet = Vector3Lerp((Vector3){ meet.x, 0, meet.z }, to, on);
            at.x = Lerp(s->kickBall.x, meet.x, u);
            at.z = Lerp(s->kickBall.z, meet.z, u);
            at.y = Lerp(s->kickBall.y, y, s->freeOn ? u * u : 0.20f * u + 0.80f * u * u);
        }
        s->kickBall = at;
    }
}

/* Blend and upload the pose for one character, keeping a copy for bone queries. */
static int poseLodReuse = 0;
static void measureCarrierFoot(void);
static Vector3 boneWorld(const AnimState *s, int bone, float x, float z, float yaw);
/* A hand somewhere, fingers and the back of it as asked, blended in. */
static void putHand(AnimState *s, int side, Vector3 to, Vector3 fingers, Vector3 back, Vector3 elbow, float w)
{
    const int upper = side ? boneArmUR : boneArmUL, lower = side ? boneArmLR : boneArmLL, hand = side ? boneHandR : boneHandL;
    Transform before = s->pose[hand];
    Vector3 S = s->pose[upper].translation, d;
    float arm = 0.98f * (Vector3Distance(S, s->pose[lower].translation) + Vector3Distance(s->pose[lower].translation, before.translation)), len;
    to = Vector3Lerp(before.translation, to, w);
    d = Vector3Subtract(to, S);
    len = Vector3Length(d);
    if (len > arm) to = Vector3Add(S, Vector3Scale(d, arm / len));
    solveArm(s->pose, upper, lower, hand, -1, to, elbow, to);
    back = Vector3Normalize(Vector3Subtract(back, Vector3Scale(fingers, Vector3DotProduct(back, fingers))));
    orientHand(s->pose, hand, side ? -1.0f : 1.0f, s->pose[hand].translation, Vector3Normalize(fingers), back);
    s->pose[hand].rotation = QuaternionSlerp(before.rotation, s->pose[hand].rotation, w);
    fingersFollowHand(s->pose, hand, before);
}
static void fightBody(AnimState *s)
{
    int idx = (int)(s - as), side, over, under;
    float w = am_smoothstep(s->fightOn), size = bodySize(s), rock = fightRock(0.0f), lag = fightRock(0.05f);
    const GamePlayer *p;
    Vector3 ball;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || w <= 0.0f || (s->fightRole != FIGHT_UNDER && s->fightRole != FIGHT_OVER)) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    under = fightMen(&over);
    ball = Vector3Subtract(fightBall(under), W(p->x + s->freeX, 0, p->z + s->freeZ));
    ball = Vector3Scale(Vector3RotateByAxisAngle(ball, (Vector3){ 0, 1, 0 }, -s->bodyYaw), 1.0f / size);
    if (s->fightRole == FIGHT_UNDER) {
        squareUp(s, 0.48f + 0.025f * rock, w);
        for (side = 0; side < 2; side++) {      /* on his knees, his boots behind him */
            float fx = side ? -1.0f : 1.0f;
            moveFoot(s, side == 0, (Vector3){ fx * 0.17f, 0.075f, -0.52f }, 2.3f, fx * 0.10f, fx * 0.22f, 0.0f, NULL, w);
        }
        uprightBody(s, 1.40f + 0.05f * lag, 0.20f * rock, 0.30f * rock, 1.05f, w);
        for (side = 0; side < 2; side++) {      /* both arms round it */
            float hx = side ? -1.0f : 1.0f;
            putHand(s, side, Vector3Add(ball, (Vector3){ hx * 0.125f, 0.03f, 0.02f }), (Vector3){ -hx * 0.35f, -0.45f, 0.80f }, (Vector3){ hx * 0.9f, 0.4f, 0 },
                    (Vector3){ hx * 0.8f, -0.15f, -0.3f }, w);
        }
    } else {
        int in = s->fightLeft ? 0 : 1;      /* the hand nearer his head goes in at the ball, the other over his back */
        Vector3 on;
        squareUp(s, 0.56f, w);
        for (side = 0; side < 2; side++) {      /* one knee down */
            float fx = side ? -1.0f : 1.0f;
            Vector3 foot = side == in ? (Vector3){ fx * 0.27f, 0.095f, 0.16f } : (Vector3){ fx * 0.18f, 0.075f, -0.50f };
            moveFoot(s, side == 0, foot, side == in ? 0.0f : 2.3f, fx * 0.25f, fx * 0.25f, 0.0f, NULL, w);
        }
        uprightBody(s, 1.10f + 0.07f * lag, (s->fightLeft ? -1.0f : 1.0f) * 0.14f * lag, (s->fightLeft ? -1.0f : 1.0f) * (0.15f + 0.26f * lag), 0.55f, w);
        side = in;
        {
            float hx = side ? -1.0f : 1.0f;
            putHand(s, side, Vector3Add(ball, (Vector3){ hx * 0.02f, 0.05f, -0.13f }), (Vector3){ 0.0f, -0.6f, 0.7f }, (Vector3){ 0.0f, 0.6f, -0.7f },
                    (Vector3){ hx * 0.6f, 0.2f, -0.5f }, w);
        }
        if (under >= 0) {       /* across his shoulders */
            const AnimState *u = &as[under];
            const GamePlayer *q = &game.players[under / GAME_TEAM_SIZE][under % GAME_TEAM_SIZE];
            float hx = in ? 1.0f : -1.0f;
            on = boneWorld(u, boneSpine1, q->x + u->freeX, q->z + u->freeZ, u->bodyYaw);
            on = Vector3Add(on, Vector3RotateByAxisAngle((Vector3){ s->fightLeft ? -0.10f : 0.10f, 0.17f, 0.06f }, (Vector3){ 0, 1, 0 }, u->bodyYaw));
            on = Vector3Subtract(on, W(p->x + s->freeX, 0, p->z + s->freeZ));
            on = Vector3Scale(Vector3RotateByAxisAngle(on, (Vector3){ 0, 1, 0 }, -s->bodyYaw), 1.0f / size);
            putHand(s, !in, on, (Vector3){ hx * 0.1f, -0.25f, 0.95f }, (Vector3){ 0, 1, 0 }, (Vector3){ hx * 0.7f, 0.5f, -0.1f }, w * am_smoothstep((as[under].fightOn - 0.3f) / 0.5f));
        }
    }
    if (s->gaitWeight > 0.0f) s->gaitWeight *= 1.0f - w;
}
/* Bent over it, his back to the man behind him; the toe, the hands, and up. */
static void liftBody(AnimState *s)
{
    int idx = (int)(s - as), side, b, nb = MODEL_BONECOUNT(model), team, pi, kick;
    float w = am_smoothstep(s->liftBend), size = bodySize(s), T = s->liftT, deep = 1.0f, up, flick, sway, take, meets, cx;
    const int foot[2] = { boneFootL, boneFootR };
    const GamePlayer *p;
    Vector3 at, meet, chest, from;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE) return;
    team = idx / GAME_TEAM_SIZE; pi = idx % GAME_TEAM_SIZE;
    p = &game.players[team][pi];
    if (s->liftKind == LIFT_NONE) {
        w = am_smoothstep(s->ringOn);
        if (w <= 0.001f || boneFootL < 0 || boneFootR < 0) return;
        at = Vector3Scale(Vector3RotateByAxisAngle(Vector3Subtract(W(game.ball.x, BALL_R, game.ball.z), W(s->lastX, 0, s->lastZ)), (Vector3){ 0, 1, 0 }, -s->bodyYaw), 1.0f / size);
        sway = sinf(2.0f * PI / SHIELD_SWAY * game.scramble_time + 1.9f * (float)idx);
        float shoves = game.scramble_pushed ? am_smoothstep((0.36f - game.scramble_time) / 0.20f) : 0.0f;
        int back = game.scramble_rival == pi + 1 && team == 1 - game.scramble_team && game.scramble_shield > 0;
        squareUp(s, 0.85f + 0.01f * sway, w);
        for (side = 0; side < 2; side++) {
            float fx = side ? -1.0f : 1.0f;
            moveFoot(s, side == 0, (Vector3){ fx * 0.22f, 0.095f, side ? 0.16f : -0.18f }, 0.05f, fx * 0.18f, fx * 0.14f, 0.0f, NULL, w * (1.0f - am_smoothstep((s->speed - 0.5f) / 1.2f)));
        }
        uprightBody(s, back ? 0.52f + 0.05f * sway + 0.22f * shoves : 0.34f, 0.05f * sway, 0.12f * sway, 0.45f, w);
        if (back) {     /* leaning on him: a forearm on his back, the other hand going round him for it */
            const AnimState *u = &as[game.scramble_team * GAME_TEAM_SIZE + game.scramble_shield - 1];
            int round = at.x < 0.0f;        /* round the side the ball is on */
            float hx = round ? -1.0f : 1.0f;
            Vector3 on = boneWorld(u, boneSpine1, u->lastX, u->lastZ, u->bodyYaw);
            on = Vector3Add(on, Vector3RotateByAxisAngle((Vector3){ 0, 0.06f, -0.16f }, (Vector3){ 0, 1, 0 }, u->bodyYaw));
            on = Vector3Scale(Vector3RotateByAxisAngle(Vector3Subtract(on, W(s->lastX, 0, s->lastZ)), (Vector3){ 0, 1, 0 }, -s->bodyYaw), 1.0f / size);
            putHand(s, !round, on, (Vector3){ hx * 0.5f, 0.35f, 0.6f }, (Vector3){ 0, 0.5f, -0.8f }, (Vector3){ -hx * 0.7f, -0.3f, -0.2f }, w);
            /* pushed: that hand comes on to his back as well, and both go through him */
            putHand(s, round, Vector3Lerp((Vector3){ hx * 0.42f, 0.72f + 0.05f * sway, 0.50f }, Vector3Add(on, (Vector3){ hx * 0.20f, 0, 0.02f }), shoves), (Vector3){ -hx * 0.25f, -0.55f, 0.75f }, (Vector3){ hx * 0.7f, 0.5f, 0.2f }, (Vector3){ hx * 0.8f, 0.2f, -0.4f }, w);
        } else
            for (side = 0; side < 2; side++) {
                float hx = side ? -1.0f : 1.0f;
                putHand(s, side, (Vector3){ hx * 0.36f, 0.92f + 0.03f * sway * hx, 0.34f }, (Vector3){ hx * 0.25f, -0.25f, 0.85f }, (Vector3){ hx * 0.6f, 0.7f, 0.0f }, (Vector3){ hx * 0.8f, -0.3f, -0.4f }, w);
            }
        return;
    }
    if (boneFootL < 0 || boneFootR < 0) return;
    kick = s->liftKind == LIFT_CHIP ? !s->chipLeft : !game_left_footed(pi);       /* the foot he lifts it with: on the run, whichever is coming through */
    cx = kick ? -1.0f : 1.0f;
    from = T < 0.0f ? W(game.ball.x, BALL_R, game.ball.z) : s->liftFrom;
    at = Vector3Scale(Vector3RotateByAxisAngle(Vector3Subtract(from, W(s->lastX, 0, s->lastZ)), (Vector3){ 0, 1, 0 }, -s->bodyYaw), 1.0f / size);
    at.z = fminf(at.z, 1.1f);
    if (s->liftKind == LIFT_HANDS) deep = Clamp((1.00f - at.y) / 0.70f, 0.0f, 0.95f);
    if (s->liftKind == LIFT_HANDS) w *= fminf(1.0f, 3.0f * deep);
    meets = s->liftKind == LIFT_TOE ? LIFT_MEETS : GATHER_MEETS;
    sway = T < 0.0f ? sinf(2.0f * PI / SHIELD_SWAY * game.scramble_time) : 0.0f;
    chest = s->cradleValid && T > 0.45f ? s->cradleCenter : (Vector3){ 0.0f, 1.10f, 0.27f };
    if (s->liftKind == LIFT_CHIP) {     /* he never stops and hardly bends: down with the toe behind it, in under it, up a little, and away */
        float in = am_smoothstep((T - 0.03f) / (LIFT_FLICK - 0.05f)), pop = am_smoothstep((T - LIFT_FLICK + 0.01f) / 0.07f), done = am_smoothstep((T - 0.23f) / 0.12f);
        Vector3 under = { at.x + cx * 0.02f, 0.070f, at.z - 0.21f }, high = { at.x + cx * 0.02f, 0.25f, 0.44f };
        moveFoot(s, kick == 0, Vector3Lerp(under, high, pop), 0.42f * (1.0f - pop) - 0.35f * pop, cx * 0.04f, cx * 0.04f, 0.0f, NULL, in * (1.0f - done));
        uprightBody(s, 0.40f, 0.0f, 0.0f, 0.70f, 0.85f * w);
        meets = CHIP_MEETS;
    } else if (w > 0.001f) {
        float still = 1.0f - am_smoothstep((s->speed - 2.6f) / 2.4f), plant = T < 0.0f ? w : w * (s->liftKind == LIFT_TOE ? 1.0f - am_smoothstep((T - 0.30f) / 0.16f) : 0.0f);
        squareUp(s, 0.905f - 0.17f * deep, w * (T < 0.0f || s->liftKind == LIFT_TOE ? 1.0f : 0.8f));
        for (b = 0; b < nb; b++) s->pose[b].translation.z -= 0.13f * deep * w;       /* seat back, so he does not fall on his face */
        if (s->liftKind == LIFT_TOE) {
            Vector3 was, by = { -cx * 0.21f, 0.095f, Clamp(at.z - 0.16f, -0.30f, 0.42f) }, under = { at.x + cx * 0.03f, 0.075f, at.z - 0.23f }, high = { at.x * 0.5f + cx * 0.04f, 0.30f, at.z - 0.10f };
            float in = T < 0.0f ? 0.0f : am_smoothstep((T - 0.03f) / (LIFT_FLICK - 0.05f)), go = T < 0.0f ? 0.0f : am_smoothstep((T - LIFT_FLICK + 0.02f) / 0.11f), down = am_smoothstep((T - 0.31f) / 0.16f);
            (void)still;
            if (T < 0.0f) by = (Vector3){ -cx * 0.27f, 0.095f, 0.10f };
            moveFoot(s, kick != 0, by, 0.0f, -cx * 0.22f, -cx * 0.16f, 0.0f, NULL, plant);
            was = T < 0.0f ? (Vector3){ cx * 0.27f, 0.095f, -0.06f + 0.05f * sway } : Vector3Lerp((Vector3){ cx * 0.20f, 0.13f, -0.16f }, (Vector3){ cx * 0.17f, 0.095f, 0.02f }, down);
            was = Vector3Lerp(was, Vector3Lerp(under, high, go), in * (1.0f - down));
            moveFoot(s, kick == 0, was, T < 0.0f ? 0.05f : 0.22f * in * (1.0f - go) - 0.30f * go * (1.0f - down), cx * (T < 0.0f ? 0.22f : 0.05f), cx * 0.08f, 0.0f, NULL, plant);
        }
        uprightBody(s, 1.06f * deep + (T < 0.0f ? 0.04f * sway + (game.scramble_pushed ? 0.30f * am_smoothstep((0.30f - game.scramble_time) / 0.25f) : 0.0f) : 0.0f), 0.05f * sway, 0.0f, 0.80f, w);
    }
    meet = s->liftKind == LIFT_TOE ? (Vector3){ at.x * 0.3f, 0.46f, Clamp(at.z, 0.30f, 0.44f) } : (Vector3){ at.x * 0.5f, Clamp(at.y, 0.34f, 1.30f), 0.42f };
    if (s->liftKind == LIFT_CHIP) meet = (Vector3){ at.x * 0.3f, 0.92f, 0.44f };
    if (T < 0.0f) { s->liftHands = 0.0f; s->liftBall = Vector3Scale(at, size); }
    else {
        /* off the toe and up; he has it; and in to his chest as he straightens */
        up = am_smoothstep((T - meets - 0.02f) / 0.30f);
        if (s->liftKind == LIFT_TOE) {
            flick = Clamp((T - LIFT_FLICK) / (LIFT_MEETS - LIFT_FLICK), 0.0f, 1.0f);
            at = Vector3Lerp(at, meet, flick * (2.0f - flick));
        } else if (s->liftKind == LIFT_CHIP) {
            flick = Clamp((T - LIFT_FLICK) / (CHIP_MEETS - LIFT_FLICK), 0.0f, 1.0f);
            if (flick > 0.0f) at.z = fmaxf(at.z, 0.30f);        /* it goes with him */
            at = (Vector3){ Lerp(at.x, meet.x, flick), Lerp(at.y, meet.y, flick * (2.0f - flick)), Lerp(at.z, meet.z, flick) };
        } else at = Vector3Lerp(at, meet, Clamp(T / GATHER_MEETS, 0.0f, 1.0f));
        at = Vector3Lerp(at, chest, up);
        s->liftBall = Vector3Scale(at, size);
        s->liftHands = 1.0f - am_smoothstep((T - 0.60f) / (LIFT_ENDS - 0.60f));
        if (p->action != GAME_ACT_PICKUP && p->action != GAME_ACT_CATCH && p->action != GAME_ACT_NONE) s->liftHands = 0.0f;
    }
    take = T < 0.0f ? 0.0f : am_smoothstep((T - meets + 0.12f) / 0.12f);        /* hands closing on it */
    for (side = 0; side < 2; side++) {
        float hx = side ? -1.0f : 1.0f, arms = T < 0.0f ? w : s->liftHands * am_smoothstep(fmaxf(T / 0.12f, s->liftBend));
        Vector3 ready = T < 0.0f ? (Vector3){ hx * (0.34f + 0.02f * sway), 0.56f, 0.30f } : Vector3Add(meet, (Vector3){ hx * 0.23f, 0.02f, -0.02f });
        Vector3 n = Vector3Normalize((Vector3){ hx * 0.92f, -0.30f, -0.25f }), finger, palm = palmOn(at, n, &finger), fingers, back;
        if (arms <= 0.001f) continue;
        fingers = Vector3Normalize(Vector3Lerp((Vector3){ -hx * 0.15f, -0.75f, 0.60f }, finger, take));
        back = Vector3Normalize(Vector3Lerp((Vector3){ hx * 0.9f, 0.25f, 0.15f }, n, take));
        putHand(s, side, Vector3Lerp(ready, palm, take), fingers, back, (Vector3){ hx * 0.75f, 0.05f, -0.50f }, arms);
        if (take > 0.8f && arms > 0.8f) wrapHand(s->pose, side ? -1 : 1, at);
    }
    (void)foot;
}
/* A ball on its way up, or in the hands that have just got it: where it is on the pitch. */
static int liftedBall(const AnimState *s, Vector3 *at)
{
    if (s->liftKind == LIFT_NONE || s->liftT < 0.0f || !s->poseValid) return 0;
    if (s->liftKind != LIFT_HANDS && s->liftT < LIFT_FLICK) *at = s->liftFrom;
    else *at = Vector3Add(W(s->lastX, 0, s->lastZ), Vector3RotateByAxisAngle(s->liftBall, (Vector3){ 0, 1, 0 }, s->bodyYaw));
    return 1;
}
/* The arm on that side is in against his ribs, elbow down and bent, never out: with the elbow out it is a foul. */
static void shoulderArm(AnimState *s)
{
    int idx = (int)(s - as), side = s->shoulderSide > 0.0f ? 0 : 1;
    const int upper = side ? boneArmUR : boneArmUL, lower = side ? boneArmLR : boneArmLL, hand = side ? boneHandR : boneHandL;
    float w = am_smoothstep(s->shoulderOn), sx = side ? -1.0f : 1.0f;
    Vector3 hips, chest;
    if (w <= 0.01f || !useMeshy || idx < 0 || idx >= 2 * GAME_TEAM_SIZE || bonePelvis < 0 || boneSpine < 0 || upper < 0 || lower < 0 || hand < 0) return;
    if (game.ball_team == idx / GAME_TEAM_SIZE && game.ball_player == idx % GAME_TEAM_SIZE) {      /* the hand with the ball in it stays with the ball */
        Vector3 ball = Vector3Subtract(ballDrawPos, W(s->lastX, 0, s->lastZ));
        ball = Vector3Scale(Vector3RotateByAxisAngle(ball, (Vector3){ 0, 1, 0 }, -s->bodyYaw), 1.0f / bodySize(s));
        if (Vector3Distance(ball, s->pose[hand].translation) < 0.30f) return;
    }
    hips = s->pose[bonePelvis].translation;
    chest = s->pose[boneSpine].translation;
    putHand(s, side, Vector3Add(Vector3Lerp(hips, chest, 0.35f), (Vector3){ sx * 0.10f, 0.0f, 0.24f }), (Vector3){ -sx * 0.55f, 0.35f, 0.75f }, (Vector3){ sx * 0.70f, 0.30f, 0.60f },
            (Vector3){ sx * 0.25f, -0.90f, -0.35f }, w);
    if (game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE].stumble_time > 0.0f && !(game.ball_team == idx / GAME_TEAM_SIZE && game.ball_player == idx % GAME_TEAM_SIZE))
        putHand(s, 1 - side, Vector3Add(hips, (Vector3){ -sx * 0.60f, 0.40f, 0.10f }), (Vector3){ -sx * 0.80f, 0.10f, 0.45f }, (Vector3){ 0.0f, 0.95f, -0.10f },      /* and the other goes out to keep him up */
                (Vector3){ -sx * 0.30f, -0.70f, -0.60f }, w * Clamp(s->contactWeight, 0.0f, 1.0f));
}
/* Closing on the man with the ball: low, on bent knees, his near hand half out and in at the ball when he goes for it, with the
 * elbow never locked, and the other out for balance. The clip held a stiff arm out in front of him for a second. */
#define HOUND_FROM 2.4f             /* metres */
#define HOUND_ARM 0.88f             /* of his arm's length: as far as he puts it out */
static void nearHand(AnimState *s, float dt)
{
    int idx = (int)(s - as), team, side, going;
    const GamePlayer *p, *c;
    Vector3 ball, hips;
    float want = 0.0f, w, low, jab = 0.0f, gap = 99.0f, at = game_action_contact(GAME_ACT_TACKLE);
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || !useMeshy || idx % GAME_TEAM_SIZE == 0 || boneSpine1 < 0 || boneHead < 0 || bonePelvis < 0 || clipIdx[C_IDLE] < 0) return;
    if (boneArmUL < 0 || boneArmUR < 0 || boneArmLL < 0 || boneArmLR < 0 || boneHandL < 0 || boneHandR < 0 || boneFootL < 0 || boneFootR < 0) return;
    team = idx / GAME_TEAM_SIZE;
    p = &game.players[team][idx % GAME_TEAM_SIZE];
    going = p->action == GAME_ACT_TACKLE && p->tackle_style != GAME_TACKLE_CHARGE;
    if (game.ball_team == 1 - team && !game.restart_pending) {
        c = &game.players[1 - team][game.ball_player];
        gap = hypotf(c->x - p->x, c->z - p->z);
    }
    if ((going || p->action == GAME_ACT_NONE) && p->jump_time <= 0.0f && p->stumble_time <= 0.0f && !s->leapOn && !p->off && s->liftKind == LIFT_NONE)
        want = going ? 1.0f : 0.85f * (1.0f - am_smoothstep((gap - 1.5f) / (HOUND_FROM - 1.5f)));
    s->houndOn += Clamp(want - s->houndOn, -4.0f * dt, 6.0f * dt);
    if (p->action != GAME_ACT_NONE && !going) s->houndOn = fmaxf(0.0f, s->houndOn - 8.0f * dt);
    w = am_smoothstep(s->houndOn);
    s->houndT += dt;
    if (w <= 0.001f) { s->houndHand = 0; s->houndCrouch = 0.0f; return; }
    ball = Vector3Subtract(ballDrawPos, W(s->lastX, 0, s->lastZ));
    ball = Vector3Scale(Vector3RotateByAxisAngle(ball, (Vector3){ 0, 1, 0 }, -s->bodyYaw), 1.0f / bodySize(s));
    if (!s->houndHand || (!going && fabsf(ball.x) > 0.25f)) s->houndHand = ball.x >= 0.0f ? 1 : 2;
    if (going) jab = am_smoothstep((p->action_time - at + 0.17f) / 0.15f) * (1.0f - am_smoothstep((p->action_time - at - 0.05f) / 0.20f)) +
                     0.7f * am_smoothstep((p->action_time - at - 0.30f) / 0.13f) * (1.0f - am_smoothstep((p->action_time - at - 0.46f) / 0.18f));
    low = 1.0f - am_smoothstep((s->speed - 0.9f) / 1.3f);
    s->houndCrouch += Clamp(low - s->houndCrouch, -4.0f * dt, 3.0f * dt);
    low = w * am_smoothstep(s->houndCrouch);
    if (low > 0.001f) {
        squareUp(s, 0.87f - 0.03f * jab, low);
        for (side = 0; side < 2; side++) {
            float sx = side ? -1.0f : 1.0f, front = side == s->houndHand - 1 ? 0.13f : -0.15f;
            moveFoot(s, side == 0, (Vector3){ sx * 0.21f, 0.095f, front }, front > 0.0f ? 0.0f : 0.12f, sx * 0.22f, sx * 0.10f, 0.0f, NULL, low);
        }
    }
    uprightBody(s, 0.30f + 0.12f * jab, 0.0f, (s->houndHand == 1 ? -1.0f : 1.0f) * (0.10f + 0.22f * jab), 0.10f, 0.75f * w);
    hips = s->pose[bonePelvis].translation;
    for (side = 0; side < 2; side++) {
        float sx = side ? -1.0f : 1.0f;
        const int upper = side ? boneArmUR : boneArmUL, lower = side ? boneArmLR : boneArmLL, hand = side ? boneHandR : boneHandL;
        Vector3 S = s->pose[upper].translation, to = Vector3Add(hips, (Vector3){ sx * 0.44f, 0.13f, 0.16f }), way, fingers = { sx * 0.35f, -0.25f, 0.90f }, back = { sx * 0.55f, 0.80f, 0.10f };
        float arm = Vector3Distance(S, s->pose[lower].translation) + Vector3Distance(s->pose[lower].translation, s->pose[hand].translation), len;
        if (side == s->houndHand - 1) {
            float feel = sinf(s->houndT * 5.2f + (float)idx) + 0.6f * sinf(s->houndT * 8.3f + 2.0f * (float)idx);       /* never still: feeling for it */
            Vector3 half = Vector3Add(hips, (Vector3){ sx * (0.27f + 0.02f * feel) + 0.10f * Clamp(ball.x, -1.0f, 1.0f), 0.20f + 0.03f * feel, 0.42f + 0.05f * feel }), in = ball;
            in.y = Clamp(in.y, 0.70f, 1.35f);
            way = Vector3Subtract(in, S);
            len = fmaxf(Vector3Length(way), 0.01f);
            in = Vector3Add(S, Vector3Scale(way, fminf(len - 0.13f, arm * HOUND_ARM) / len));       /* his palm to the side of it */
            to = Vector3Lerp(half, in, jab);
            fingers = Vector3Lerp((Vector3){ sx * 0.10f, 0.05f, 1.0f }, Vector3Scale(way, 1.0f / len), jab);
            back = (Vector3){ sx * 0.75f, 0.60f, -0.10f };
        }
        putHand(s, side, to, fingers, back, (Vector3){ sx * 0.70f, -0.55f, -0.35f }, w);
    }
}
/* The far foot goes down out in front and stops him, the near one comes in under him, his hips drop between them, and he
 * pushes off the far foot the other way. Both boots stay where they land. */
static void stopBody(AnimState *s)
{
    int idx = (int)(s - as);
    const GamePlayer *p;
    float t = stopAt(s), w = stopShare(s), sink = stopSink(s), size = bodySize(s), turned, px, pz, back;
    if (w <= 0.0f || !useMeshy || bonePelvis < 0 || boneThighL < 0 || boneThighR < 0 || boneCalfL < 0 || boneCalfR < 0 || boneFootL < 0 || boneFootR < 0) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    if (hypotf(p->stop_at_x - s->lastX, p->stop_at_z - s->lastZ) > 2.2f) return;        /* he has been put somewhere else */
    px = -p->stop_in_z; pz = p->stop_in_x;                                  /* across the way he was running, */
    if (px * p->stop_out_x + pz * p->stop_out_z < 0.0f) { px = -px; pz = -pz; }     /* on the side he will go */
    turned = wrapAngle(atan2f(p->stop_out_x, p->stop_out_z) - atan2f(p->stop_in_x, p->stop_in_z));
    squareUp(s, 0.90f - 0.25f * sink, w);
    back = am_smoothstep((t - 0.06f) / 0.12f) * (1.0f - am_smoothstep((t - 0.24f) / 0.16f));
    for (int k = 0; k < 2; k++) {
        int left = (turned > 0.0f) == (k == 1);      /* k = 0 is the far foot: his right when he turns to his left */
        float lands = k ? 0.38f : 0.20f, lifts = k ? 0.20f : 0.04f, u = am_smoothstep((t - lifts) / (lands - lifts));
        float ahead = k ? -0.13f : 0.27f, wide = k ? 0.19f : -0.19f;
        float fx = p->stop_at_x + p->stop_in_x * ahead + px * wide, fz = p->stop_at_z + p->stop_in_z * ahead + pz * wide;
        float round = turned * (k ? 0.15f + 0.85f * am_smoothstep((t - 0.40f) / 0.26f) : 0.30f + 0.55f * am_smoothstep((t - 0.46f) / 0.26f));
        float head = atan2f(p->stop_in_x, p->stop_in_z) + round - s->bodyYaw;
        Vector3 to = Vector3RotateByAxisAngle((Vector3){ fx - s->lastX, 0.0f, fz - s->lastZ }, (Vector3){ 0, 1, 0 }, -s->bodyYaw);
        to = Vector3Scale(to, 1.0f / size);
        to.y = 0.095f + 0.10f * sinf(PI * u) * (1.0f - u);
        moveFoot(s, left, to, -0.22f * (1.0f - u), wrapAngle(head), left ? 0.22f : -0.22f, 0.0f, NULL, u * w);
    }
    uprightBody(s, 0.05f - 0.16f * back + 0.42f * sink, (turned > 0.0f ? -1.0f : 1.0f) * 0.12f * sink, 0.25f * turned * sink * (1.0f - am_smoothstep((t - 0.50f) / 0.24f)), 0.10f, w);
    s->gaitWeight *= 1.0f - w;
}
/* Hit as he bent for the ball: still doubled over, one foot out to save himself, both hands out low after it. */
static void bowledOver(AnimState *s, float dt)
{
    int idx = (int)(s - as), side;
    const GamePlayer *p;
    float t, w, low;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || !useMeshy || bonePelvis < 0 || boneThighL < 0 || boneFootL < 0 || boneFootR < 0) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    if (p->bowled_time <= 0.0f) { s->bowled += Clamp(-s->bowled, -5.0f * dt, 0.0f); if (s->bowled <= 0.0f) return; }
    else s->bowled = fminf(s->bowled + 12.0f * dt, 1.0f);
    t = 0.95f - p->bowled_time;
    w = am_smoothstep(s->bowled) * (1.0f - am_smoothstep((t - 0.62f) / 0.33f));
    if (w <= 0.0f) return;
    low = 1.0f - am_smoothstep((t - 0.40f) / 0.45f);
    squareUp(s, 0.88f - 0.20f * low, w);
    for (side = 0; side < 2; side++) {
        float sx = side ? -1.0f : 1.0f, lead = sx * s->shoulderSide < 0.0f ? 1.0f : 0.0f;      /* away from the man who hit him */
        moveFoot(s, side == 0, (Vector3){ sx * (0.20f + 0.16f * lead * low), 0.095f, lead ? 0.14f : -0.14f }, lead ? 0.0f : 0.25f, sx * 0.25f, sx * 0.20f, 0.0f, NULL, w);
    }
    uprightBody(s, 0.15f + 0.85f * low, (s->shoulderSide > 0.0f ? 1.0f : -1.0f) * 0.20f * low, 0.0f, 0.25f, w);
    for (side = 0; side < 2; side++) {
        float sx = side ? -1.0f : 1.0f;
        Vector3 hips = s->pose[bonePelvis].translation;
        putHand(s, side, Vector3Add(hips, (Vector3){ sx * 0.26f, 0.10f - 0.42f * low, 0.50f }), (Vector3){ -sx * 0.10f, -0.55f * low, 0.85f }, (Vector3){ sx * 0.55f, 0.75f, 0.25f }, (Vector3){ sx * 0.75f, -0.10f, -0.45f }, w);
    }
}
/* Three up for the ball and he is turned over in the air: his feet go out from under him, he comes down flat on his back with
 * his arms out to break it, lies there a moment with his knees up, and then rolls over and gets up. */
#define TURNED_LANDS 0.30f
static void landOnBack(AnimState *s, float dt)
{
    int idx = (int)(s - as), side;
    const GamePlayer *p;
    float w, a, t, fall, down, high, up;
    Vector3 hips;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || !useMeshy || bonePelvis < 0 || boneSpine1 < 0 || boneThighL < 0 || boneThighR < 0 || boneFootL < 0 || boneFootR < 0 || boneHandL < 0 || boneHandR < 0) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    if (!s->turnedOn && p->comes_down) { s->turnedOn = 1; s->turnedT = 0.0f; s->turnedY = s->pose[bonePelvis].translation.y; }
    if (!s->turnedOn) return;
    if (!p->comes_down && p->action != GAME_ACT_FALL) { s->turnedOn = 0; return; }
    t = s->turnedT += dt;
    up = p->action == GAME_ACT_FALL ? p->action_time / game_action_duration(GAME_ACT_FALL) : 0.0f;
    w = am_smoothstep(t / 0.09f) * (1.0f - am_smoothstep((up - 0.44f) / 0.18f));
    if (w <= 0.0f) return;
    fall = Clamp(t / TURNED_LANDS, 0.0f, 1.0f);
    down = am_smoothstep((t - TURNED_LANDS + 0.04f) / 0.14f);
    a = 1.52f * am_smoothstep(t / (TURNED_LANDS + 0.03f));
    high = Lerp(s->turnedY, 0.14f, fall * fall) + 0.035f * sinf(PI * Clamp((t - TURNED_LANDS) / 0.16f, 0.0f, 1.0f));
    squareUp(s, high, w);
    uprightBody(s, 0.0f, 0.0f, 0.0f, 0.0f, w);
    rotateSubtreeAboutBone(s->pose, bonePelvis, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, -a * w));
    if (boneNeck >= 0) rotateSubtreeAboutBone(s->pose, boneNeck, QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, (0.55f - 0.35f * down) * w));       /* chin tucked in */
    hips = s->pose[bonePelvis].translation;
    for (side = 0; side < 2; side++) {
        float sx = side ? -1.0f : 1.0f, late = side ? 0.06f : 0.0f, set = am_smoothstep((t - TURNED_LANDS - 0.02f - late) / 0.26f);
        Vector3 air = { sx * 0.15f, hips.y + 0.10f + 0.30f * am_smoothstep(t / 0.24f), 0.74f - 0.10f * (float)side }, grass = { sx * (0.17f + 0.05f * (float)side), 0.095f, 0.46f + 0.16f * (float)side };
        moveFoot(s, side == 0, Vector3Lerp(air, grass, set), -0.75f * (1.0f - set), sx * 0.15f, sx * 0.18f, 0.0f, NULL, w);
    }
    for (side = 0; side < 2; side++) {
        float sx = side ? -1.0f : 1.0f;
        Vector3 S = s->pose[side ? boneArmUR : boneArmUL].translation;
        Vector3 flung = Vector3Add(S, (Vector3){ sx * 0.34f, 0.12f, 0.24f }), flat = { S.x + sx * 0.40f, 0.06f, S.z + 0.14f };
        putHand(s, side, Vector3Lerp(flung, flat, down), (Vector3){ sx * 0.75f, 0.0f, 0.60f }, (Vector3){ 0.0f, 0.95f, 0.0f }, (Vector3){ sx * 0.5f, 0.10f, 0.70f }, w);
    }
}
static void poseCharacter(AnimState *s, int clip, float t, float dt)
{
#if RAYLIB_VERSION_MAJOR >= 6
    int nb = MODEL_BONECOUNT(model);
#endif
    double t0 = GetTime();
    Model lm = lookModel(lookOf(s));
    if (poseLodReuse && s->poseValid) {
        uploadPose(s, &lm);
        s->poseTime = GetTime();
        s->poseDrawSerial = worldDrawSerial;
        tSkin += GetTime() - t0;
        return;
    }
    poseOverride = (s->useBounce && clipBounce >= 0 && clip == C_IDLE) ? clipBounce : -1;
    float w = updatePoseBlend(s, clip, t, dt);
#if RAYLIB_VERSION_MAJOR >= 6
    /* Raylib 6's UpdateModelAnimation writes CPU-skinned vertices into the
     * mesh VBOs. The GPU shader then skins those vertices again, so any clip
     * that leaves the bind pose (run, run-with-ball, the standing carry)
     * folds the body onto the grass. Jog stays near the bind pose, which is
     * why only that cycle looked upright. Hold the CPU buffers aside so the
     * upload is skipped and the shader skins the bind pose once. */
    float *holdV[MAX_PARTS], *holdN[MAX_PARTS];
    int held = 0;
    if (gpuSkin) {
        held = lm.meshCount < MAX_PARTS ? lm.meshCount : MAX_PARTS;
        for (int i = 0; i < held; i++) {
            holdV[i] = lm.meshes[i].animVertices;
            holdN[i] = lm.meshes[i].animNormals;
            lm.meshes[i].animVertices = NULL;
            lm.meshes[i].animNormals = NULL;
        }
    }
    if (s->blend < 0.999f && s->prevClip >= 0 && !poseFar)
        UpdateModelAnimationEx(lm, *animFor(s->prevClip), clipFrame(s->prevClip, s->prevT),
                               *animFor(clip), clipFrame(clip, t), w);
    else
        UpdateModelAnimation(lm, *animFor(clip), clipFrame(clip, t));
    if (gpuSkin)
        for (int i = 0; i < held; i++) {
            lm.meshes[i].animVertices = holdV[i];
            lm.meshes[i].animNormals = holdN[i];
        }
    if (model.currentPose) memcpy(s->pose, model.currentPose, sizeof(Transform) * (size_t)nb);
#else
    sampleBlendedPose(s, clip, t, w);
#endif
    runGait(s, clip);
    shapeKick(s);
    leapBody(s);
    if (s->gaitWeight > 0.5f) s->hipInertialY.active = 0;
    balanceTorso(s, clip);
    if (bonePelvis >= 0) {
        float targetY = s->pose[bonePelvis].translation.y;
        float smoothY = targetY;
        if (!poseFar && dt > 0.0f && s->hipInertialY.active &&
            am_inertial_advance(&s->hipInertialY, targetY, dt, 0.08f, &smoothY)) {
            float dy = Clamp(smoothY - targetY, -0.05f, 0.05f);
            for (int b = 0; b < MODEL_BONECOUNT(model); b++)
                s->pose[b].translation.y += dy;
        }
        s->lastPelvisY = s->pose[bonePelvis].translation.y;
    }
    shapeRunningTorso(s, clip, dt);
    applyContactAndShieldPose(s, dt);
    assistJogArms(s, clip);
    relaxJogHands(s, clip, dt);
    stopBody(s);
    cradleBall(s, clip);
    strikeHandpass(s);
    clearHandpassFingers(s);
    strikeFromHands(s, clip, dt);
    keeperSet(s, dt);
    armsUp(s, dt);
    nearHand(s, dt);
    shoulderArm(s);
    bowledOver(s, dt);
    reactBody(s, dt);
    if (s->saveOn) keeperSave(s);
    else {
        lengthenStride(s);
        gripTheGrass(s, dt);
        smallSteps(s, dt);
        plantKickingBase(s, clip);
        strikeBall(s, clip);
        coordinateTurn(s);
        blockKick(s);
        holdOff(s);
        fightBody(s);
        liftBody(s);
    }
    landOnBack(s, dt);
    if (!s->turnedOn) watchPlay(s, dt);
    shouldersFollow(s);
    if (bodySize(s) != 1.0f) {      /* last of all: everything above is in the model's own size */
        float size = bodySize(s);
        for (int b = 0; b < MODEL_BONECOUNT(model); b++) {
            s->pose[b].translation = Vector3Scale(s->pose[b].translation, size);
            s->pose[b].scale = Vector3Scale(s->pose[b].scale, size);
        }
        s->cradleCenter = Vector3Scale(s->cradleCenter, size);
        s->passBall = Vector3Scale(s->passBall, size);
        s->kickBall = Vector3Scale(s->kickBall, size);
        s->saveBall = Vector3Scale(s->saveBall, size);
    }
    uploadPose(s, &lm);
    if ((int)(s - as) == 9) measureCarrierFoot();
    s->poseTime = GetTime(); s->poseValid = 1; s->poseClip = clip;
    s->poseDrawSerial = worldDrawSerial;
    poseOverride = -1;
    tSkin += GetTime() - t0;
    skinnedThisFrame++;
}

static float yawOf(float fx, float fz) { return (fx * fx + fz * fz < 1e-4f) ? 0.0f : atan2f(fx, fz); }

/* One foot vertex, skinned the same way the shader does, plus the CPU buffer if it was uploaded.
 * Bone origins moving do not prove this vertex moved. */
static void pickFootProbe(void)
{
    int mi, v, k, best = -1, bestMesh = -1, first, last;
    float bestW = 0.0f, bestY = 0.0f;
    if (!haveModel || boneFootL < 0) return;
    /* Character 9 is the motion-test carrier. Probe his look, not look 0: CPU skinning writes only
     * the posed look's vertex buffer. Search every mesh of that look, because the foot is not in
     * the body part: in gaelic_player.glb the body mesh carries foot_l at weight 0.035 while the
     * boot mesh carries it at 1.000. Looking only at the look's first mesh found nothing above the
     * old 0.2 threshold and the probe reported "never sampled a posed mesh" on every run. */
    probeLook = nParts ? lookOf(&as[9]) : 0;
    first = nParts ? lookFirst[probeLook] : 0;
    last = nParts ? first + lookCount[probeLook] : model.meshCount;
    if (first < 0) { first = 0; last = model.meshCount; }
    if (last > model.meshCount) last = model.meshCount;
    for (mi = first; mi < last; mi++) {
        Mesh mesh = model.meshes[mi];
        if (!MESH_BONE_IDS(mesh) || !mesh.boneWeights || !mesh.vertices || mesh.vertexCount <= 0) continue;
        for (v = 0; v < mesh.vertexCount; v++) {
            float y = mesh.vertices[v * 3 + 1];
            for (k = 0; k < 4; k++) {
                float w;
                if (MESH_BONE_IDS(mesh)[v * 4 + k] != (unsigned char)boneFootL) continue;
                w = mesh.boneWeights[v * 4 + k];
                if (w <= 0.0f) continue;
                /* Most foot-weighted vertex; between equals take the lower one, i.e. the sole. */
                if (bestMesh < 0 || w > bestW + 1e-4f || (w > bestW - 1e-4f && y < bestY)) {
                    bestW = w; best = v; bestMesh = mi; bestY = y;
                }
            }
        }
    }
    probeMeshI = bestMesh;
    probeVert = best;
    probeWeight = bestW;
    TraceLog(LOG_INFO, "GAME: foot probe look %d mesh %d vert %d weight %.3f", probeLook, bestMesh, best, bestW);
}
/* Raylib leaves SUPPORT_GPU_SKINNING off by default, so UploadMesh never puts bone
 * indices or weights in the VAO. The skin shader then reads the default attribute
 * (0,0,0,1) and the whole body is drawn with one bone: a rigid bind pose. */
static void attachBoneAttributes(void)
{
    int i, n = 0;
    for (i = 0; i < model.meshCount; i++) {
        Mesh *mesh = &model.meshes[i];
        unsigned char *ids = MESH_BONE_IDS(*mesh);
        if (!ids || !mesh->boneWeights || mesh->vaoId == 0 || mesh->vertexCount <= 0) continue;
        rlEnableVertexArray(mesh->vaoId);
        rlLoadVertexBuffer(ids, mesh->vertexCount * 4 * (int)sizeof(unsigned char), false);
        rlSetVertexAttribute(7, 4, RL_UNSIGNED_BYTE, false, 0, 0);
        rlEnableVertexAttribute(7);
        rlLoadVertexBuffer(mesh->boneWeights, mesh->vertexCount * 4 * (int)sizeof(float), false);
        rlSetVertexAttribute(8, 4, RL_FLOAT, false, 0, 0);
        rlEnableVertexAttribute(8);
        rlDisableVertexArray();
        n++;
    }
    TraceLog(LOG_INFO, "GAME: bone index/weight buffers attached to %d mesh VAOs at locations 7 and 8", n);
    printf("DRAW bone-vbos %d meshes (raylib did not upload these; GPU skinning needs them)\n", n);
    fflush(stdout);
}
static Matrix *skinMatrices(void)
{
#if RAYLIB_VERSION_MAJOR >= 6
    return model.boneMatrices;
#else
    if (probeMeshI >= 0 && probeMeshI < model.meshCount) return model.meshes[probeMeshI].boneMatrices;
    return NULL;
#endif
}
static float probeSkinnedY, probeBufferY;   /* last value measured inside the carrier's own pose */
static int probeSamples;                    /* poses the probe sampled; 0 means it never read a posed mesh */
static void measureCarrierFoot(void)
{
    Mesh mesh;
    Matrix *mats;
    Vector3 p, out;
    int k;
    if (probeVert < 0) return;
    mesh = model.meshes[probeMeshI];
    mats = skinMatrices();
    p = (Vector3){ mesh.vertices[probeVert * 3], mesh.vertices[probeVert * 3 + 1], mesh.vertices[probeVert * 3 + 2] };
    out = (Vector3){ 0, 0, 0 };
    for (k = 0; k < 4; k++) {
        int b = MESH_BONE_IDS(mesh)[probeVert * 4 + k];
        float w = mesh.boneWeights[probeVert * 4 + k];
        if (w <= 0.0f || !mats || b < 0 || b >= MODEL_BONECOUNT(model)) continue;
        out = Vector3Add(out, Vector3Scale(Vector3Transform(p, mats[b]), w));
    }
    probeSamples++;
    probeSkinnedY = out.y;
    probeBufferY = mesh.animVertices ? mesh.animVertices[probeVert * 3 + 1] : -1.0f;
}
static void probeFoot(const char *tag)
{
    printf("MESH %s skinned-y %.3f cpu-buffer-y %.3f\n", tag, probeSkinnedY, probeBufferY);
    fflush(stdout);
}

/* World position of a bone in a character's last pose. */
static Vector3 boneWorld(const AnimState *s, int bone, float x, float z, float yaw)
{
    Vector3 p = Vector3RotateByAxisAngle(s->pose[bone].translation, (Vector3){ 0, 1, 0 }, yaw);
    return Vector3Add(W(x, 0, z), p);
}

/* Presentation-only root path (#692). The Meshy takes are retargeted in place, so the clip reports
 * 0.00 m of pelvis travel while the source record walked 0.6-2 m through the action. These offsets
 * walk the drawn model along that path without touching the simulation: possession, ball flight and
 * the rules engine still read the sim position. Offsets are metres in the character frame, relative
 * to the root at the contact frame, and fade to zero at both ends so nothing snaps. */
static int actionPathEnabled = 1;   /* GF_NO_ACTION_PATH=1 disables it for A/B captures */

static const GaelicActionPath *actionPathForClip(int clip)
{
    const char *name;
    int i;
    if (clip < 0 || clip >= C_COUNT) return NULL;
    name = CLIP_NAMES[clip];
    if (!name || !*name) return NULL;
    for (i = 0; i < GAELIC_ACTION_PATH_COUNT; ++i) {
        if (GAELIC_ACTION_PATHS[i].clip_name && strcmp(GAELIC_ACTION_PATHS[i].clip_name, name) == 0)
            return &GAELIC_ACTION_PATHS[i];
    }
    return NULL;
}

static Vector3 actionPathSample(const GaelicActionPath *path, float u)
{
    Vector3 out = { 0, 0, 0 };
    float slot, a;
    int i, j;
    if (!path || path->sample_count < 2) return out;
    if (!(u > 0.0f)) u = 0.0f;
    if (u > 1.0f) u = 1.0f;
    slot = u * (float)(path->sample_count - 1);
    i = (int)slot;
    if (i >= path->sample_count - 1) i = path->sample_count - 2;
    j = i + 1;
    a = slot - (float)i;
    out.x = path->off_xz[i][0] + (path->off_xz[j][0] - path->off_xz[i][0]) * a;
    out.z = path->off_xz[i][1] + (path->off_xz[j][1] - path->off_xz[i][1]) * a;
    return out;
}

/* `at` is the moment of the action, in seconds. */
static Vector3 actionVisualOffsetFor(const AnimState *s, int clip, float yaw, int action, float at)
{
    const GaelicActionPath *path;
    Vector3 local;
    float span, u, env;
    int idx;
    if (!actionPathEnabled || !s) return (Vector3){ 0, 0, 0 };
    idx = (int)(s - as);
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE) return (Vector3){ 0, 0, 0 };
    if (action == GAME_ACT_NONE) return (Vector3){ 0, 0, 0 };
    if (s->freeOn && (s->groundOn || action == GAME_ACT_FREE_KICK)) return (Vector3){ 0, 0, 0 };     /* freeStance() moves him */
    if (action == GAME_ACT_FALL) return (Vector3){ 0, 0, 0 };       /* he gets up where he fell, on top of the ball */
    path = actionPathForClip(clip);
    if (!path) return (Vector3){ 0, 0, 0 };
    span = game_action_duration(action);
    if (!(span > 1e-4f)) return (Vector3){ 0, 0, 0 };
    u = Clamp(at / span, 0.0f, 1.0f);
    env = am_smoothstep(Clamp(u / 0.15f, 0.0f, 1.0f)) *
          am_smoothstep(Clamp((1.0f - u) / 0.15f, 0.0f, 1.0f));
    if (env <= 0.0f) return (Vector3){ 0, 0, 0 };
    local = actionPathSample(path, u);
    /* The path stands in for travel the simulation used to leave out. A player who is really
     * running already has it (#1046). */
    if (action == GAME_ACT_KICK) env *= 1.0f - am_smoothstep((s->speed - 0.8f) / 1.6f);
    local.x *= env; local.z *= env;
    return Vector3RotateByAxisAngle(local, (Vector3){ 0, 1, 0 }, yaw);
}
static Vector3 actionVisualOffset(const AnimState *s, int clip, float yaw)
{
    int idx = s ? (int)(s - as) : -1;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || s->saveOn) return (Vector3){ 0, 0, 0 };
    { const GamePlayer *p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
      return actionVisualOffsetFor(s, clip, yaw, p->action, p->action_time); }
}

/* A ball turned away by hand: the rules send it off at once from about where he is. Drawn, it comes on to his palms,
 * is there long enough to be seen, and goes from them. */
#define TOUCH_STAYS 0.05f
#define TOUCH_GOES 0.20f
#define PALM_STAYS 0.03f
#define PALM_GOES 0.10f
static Vector3 touchedBall(Vector3 at)
{
    if (game.pickup_team >= 0 && game.pickup_player >= 0 && liftedBall(&as[game.pickup_team * GAME_TEAM_SIZE + game.pickup_player], &at)) return at;
    if (game.scramble_time > 0.0f && game.ball_team < 0) {      /* it goes with the two who have hold of it */
        int over, under = fightMen(&over);
        return under >= 0 ? fightBall(under) : at;
    }
    for (int i = 0; i < 2 * GAME_TEAM_SIZE; i++) {
        const AnimState *s = &as[i];
        if (s->saveOn && !s->saveGot && s->poseValid && s->saveT >= 0.0f && s->saveT < TOUCH_STAYS + TOUCH_GOES &&
            (i % GAME_TEAM_SIZE ? game.event == GAME_EVENT_KICK_BLOCKED && game.event_team == i / GAME_TEAM_SIZE :
                                  game.event == GAME_EVENT_KEEPER_SAVE || game.event == GAME_EVENT_PENALTY_SAVED)) {
            const GamePlayer *p = &game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE];
            Vector3 palms = Vector3Add(W(p->x + s->freeX, 0, p->z + s->freeZ), Vector3RotateByAxisAngle(Vector3Scale(s->saveBall, bodySize(s)), (Vector3){ 0, 1, 0 }, s->bodyYaw));
            return Vector3Lerp(palms, at, am_smoothstep((s->saveT - TOUCH_STAYS) / TOUCH_GOES));
        }
        if (s->palmOn && s->palmT < 0.0f && s->poseValid && s->leapT > 0.20f &&
            (game_palms(&game, i / GAME_TEAM_SIZE, i % GAME_TEAM_SIZE) || game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE].up_for)) {     /* the last of its way is on to his palm */
            const GamePlayer *p = &game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE];
            Vector3 palm = boneWorld(s, s->palmRight ? boneHandR : boneHandL, p->x, p->z, s->bodyYaw);
            float d = Vector3Distance(palm, at);
            if (d < 1.7f) return Vector3Lerp(at, palm, 0.45f * am_smoothstep((1.7f - d) / 1.3f));
        }
        if (s->palmOn && s->palmT >= 0.0f && s->palmT < PALM_STAYS + PALM_GOES && s->poseValid &&
            (game.event == GAME_EVENT_PALMED || game.event == GAME_EVENT_PUNCHED || game.event == GAME_EVENT_PALMED_DOWN)) {     /* it goes with his hand, which is going its way */
            const GamePlayer *p = &game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE];
            Vector3 palm = Vector3Add(boneWorld(s, s->palmRight ? boneHandR : boneHandL, p->x, p->z, s->bodyYaw), s->palmOff);
            return Vector3Lerp(palm, at, am_smoothstep((s->palmT - PALM_STAYS) / PALM_GOES));
        }
        if (s->blockOn > 0.0f && s->blockGot && s->blockT > 0.0f && game.event == GAME_EVENT_KICK_BLOCKED && s->blockT < TOUCH_STAYS + TOUCH_GOES)
            return Vector3Lerp(s->blockAt, at, am_smoothstep((s->blockT - TOUCH_STAYS) / TOUCH_GOES));
    }
    return at;
}
static void drawCharacter(AnimState *s, float x, float z, float yaw, int kit, float dt, int clip, float t)
{
    if (!haveModel) {
        Color capCol = kit == KIT_HOME ? COUNTY_COLORS[game.home_team].primary :
                       kit == KIT_AWAY ? COUNTY_COLORS[game.away_team].primary : DARKGRAY;
        DrawCapsule(W(x, 0.3f, z), W(x, 1.5f, z), 0.3f, 8, 4, capCol);
        return;
    }
    Vector3 wp = W(x, 0, z);
    wp = Vector3Add(wp, actionVisualOffset(s, clip, yaw));
    float dist = Vector3Distance(wp, cam.position);
    int charIdx = (int)(s - as);
    int isPlayer = charIdx >= 0 && charIdx < 2 * GAME_TEAM_SIZE;
    int isCarrier = game.ball_team >= 0 && game.ball_player >= 0 &&
                    charIdx == game.ball_team * GAME_TEAM_SIZE + game.ball_player;
    int forceLod0 = replayActive || camMode == 4 || camMode == 5;
    int lod = gaa_render_lod_for_dist(&renderCfg, dist, forceLod0);
    poseFar = (lod >= 1) || dist > (renderCfg.pose_far_dist > 0.0f ? renderCfg.pose_far_dist : 32.0f);
    poseLodReuse = (lod >= 2 || dist > (renderCfg.pose_lod_reuse_dist > 0.0f ? renderCfg.pose_lod_reuse_dist : 46.0f)) &&
                   s->poseValid && !isCarrier && charIdx != 9 &&
                   ((worldDrawSerial + (unsigned)charIdx) & 1u) != 0;
    poseCharacter(s, clip, t, dt);
    poseLodReuse = 0;
    if (ga_contact_ik_enabled() && isPlayer) {
        Vector3 visual = Vector3Subtract(wp, W(x, 0, z));
        if (fabsf(visual.x) + fabsf(visual.z) > 1e-4f) {
            int support = contactIkSupportSide(game.players[charIdx / GAME_TEAM_SIZE][charIdx % GAME_TEAM_SIZE].action);
            if (support >= 0 && s->poseClip >= C_LEFT_KICK_0 && s->poseClip <= C_LEFT_KICK_LAST) support = 1;
            if (support == 0) holdSupportFoot(s->pose, boneThighL, boneCalfL, boneFootL, boneToeL, yaw, visual);
            else if (support == 1) holdSupportFoot(s->pose, boneThighR, boneCalfR, boneFootR, boneToeR, yaw, visual);
        }
        {
            const GamePlayer *kp = &game.players[charIdx / GAME_TEAM_SIZE][charIdx % GAME_TEAM_SIZE];
            if (kp->action == GAME_ACT_KICKOUT || kp->action == GAME_ACT_GROUND_KICK || kp->action == GAME_ACT_FREE_KICK)
                meetPlacedBall(s, kp->action, kp->action_time);
        }
    }
    Model lm = lookModel(lookOf(s));
    int shirtNum = isPlayer ? (charIdx % GAME_TEAM_SIZE) + 1 : 0;
    int countyId = isPlayer ? ((kit == KIT_AWAY || kit == KIT_GK_AWAY) ? game.away_team : game.home_team) : -1;
    CountyColors cc = (kit == KIT_AWAY || kit == KIT_GK_AWAY) ? COUNTY_COLORS[game.away_team] :
                      (kit == KIT_HOME || kit == KIT_GK_HOME) ? COUNTY_COLORS[game.home_team] :
                      (CountyColors){ { 42, 46, 54, 255 }, { 220, 224, 232, 255 } };
    float flutter = (replayAutoAllowed && lod < 2) ? Clamp(0.18f + s->speed / 8.5f, 0.0f, 1.0f) : 0.0f;
    int pbrTier = lod >= 2 ? 0 : renderCfg.pbr_detail;
    int gloveMode = isPlayer ? ((charIdx % GAME_TEAM_SIZE == 0) ? 2 : 1) : 0;
    if (nParts) {
        float hairCut = renderCfg.hair_cull_dist > 0.0f ? renderCfg.hair_cull_dist : 36.0f;
        Matrix tr = MatrixMultiply(model.transform, MatrixMultiply(MatrixRotateY(yaw), MatrixTranslate(wp.x, wp.y, wp.z)));
        int first = lookFirst[((lookOf(s) % nLooks) + nLooks) % nLooks];
        uploadSkin(skinShader, &lm);
        for (int i = 0; i < lm.meshCount; i++) {
            int role = partRole[first + i];
            Material mat;
            if (lod >= 1 && (role == ROLE_BROWS || role == ROLE_LASHES)) continue;
            if ((lod >= 2 || dist > hairCut) && role == ROLE_HAIR) continue;
            if (lod >= 2 && role == ROLE_EYES) continue;
            int shRole = role == ROLE_KIT || role == ROLE_BOOTS ? 1 : role == ROLE_BODY ? 2 : role == ROLE_HAIR ? 3 : role == ROLE_EYES ? 4 : 0;
            setCharacterShaderUniforms(shRole, pbrTier, role == ROLE_KIT ? shirtNum : 0,
                                       role == ROLE_KIT ? s->grassStain : 0.0f,
                                       role == ROLE_KIT ? flutter : 0.0f, cc.primary, cc.trim,
                                       role == ROLE_KIT ? countyId : -1);
            setCharacterKitPart(partKitType[first + i]);
            setCharacterGloveMode(role == ROLE_BODY ? gloveMode : 0);
            mat = model.materials[lm.meshMaterial[i]];
            if (role == ROLE_KIT) mat.maps[MATERIAL_MAP_DIFFUSE].texture = kits[kit];
            DrawMesh(lm.meshes[i], mat, tr);
        }
        resetCharacterShaderUniforms();
    } else {
        setCharacterShaderUniforms(1, pbrTier, shirtNum, s->grassStain, flutter, cc.primary, cc.trim, countyId);
        setCharacterGloveMode(gloveMode);
        model.materials[model.meshMaterial[0]].maps[MATERIAL_MAP_DIFFUSE].texture = kits[kit];
        uploadSkin(skinShader, &model);
        DrawModelEx(model, wp, (Vector3){ 0, 1, 0 }, yaw * RAD2DEG, (Vector3){ 1, 1, 1 }, WHITE);
        resetCharacterShaderUniforms();
    }
    /* A long lens brings a far player near: judge by how big he looks, against the usual 45 degree view. */
    float seenDist = dist * tanf(cam.fovy * 0.5f * DEG2RAD) / 0.4142f;
    if (haveLit && seenDist <= (renderCfg.planar_shadow_dist > 0.0f ? renderCfg.planar_shadow_dist : 40.0f)) drawPlanarShadow(&lm, wp, yaw * RAD2DEG, seenDist);
    else DrawCylinder(W(x, 0.01f, z), 0.42f, 0.42f, 0.005f, 12, (Color){ 0, 0, 0, 70 });
}

/* ---- ball ---------------------------------------------------------------- */
static Vector3 ballDrawPos, lastCarriedBall;
static Matrix ballSpinRot = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
static int lastCarriedTeam = -1, lastCarriedPlayer = -1, kickReleaseAssist = 1;
static ArenaBallSpin ballSpin;
/* Struck, bounced or rolling: read off how its velocity has changed since the last frame. */
static void turnBall(float dt)
{
    static float was[3];
    static int loose;
    float v[3] = { game.ball.velocity_x, game.ball.velocity_y, game.ball.velocity_z }, rate;
    int now = game.ball_team < 0, bounced = 0;
    if (dt <= 0.0f) return;
    if (now) {
        float dx = v[0] - was[0], dz = v[2] - was[2], change = sqrtf(dx * dx + dz * dz), flat = sqrtf(was[0] * was[0] + was[2] * was[2]);
        float share = flat > 0.5f ? (v[0] * was[0] + v[2] * was[2]) / (flat * flat) : 1.0f;
        bounced = loose && was[1] < -0.3f && v[1] > was[1] + 0.5f && share > 0.4f && share < 1.05f && game.ball.height < 0.8f;
        if (!loose || (!bounced && change + fabsf(v[1] - was[1]) > 3.0f + 20.0f * dt)) arena_ball_struck(&ballSpin, v[0], v[1], v[2], game.ball.curve, game.release_by_hand);
        arena_ball_spin_step(&ballSpin, v[0], v[2], BALL_R, bounced, game.ball.in_flight, dt);
        rate = sqrtf(ballSpin.x * ballSpin.x + ballSpin.y * ballSpin.y + ballSpin.z * ballSpin.z);
        if (rate > 0.05f) ballSpinRot = MatrixMultiply(ballSpinRot, MatrixRotate((Vector3){ ballSpin.x / rate, ballSpin.y / rate, ballSpin.z / rate }, rate * dt));
    }
    loose = now;
    memcpy(was, v, sizeof was);
}
static double lastCarriedTime;
static GAReleaseVisual releaseVisual;
/* Active only in the explicitly requested real-input carry review fixture. */
static void motionBad(const char *msg);
static int bounceReview, bouncePoseSamples, bounceActionSamples;
static int carryReviewActive, carryReviewFrame, carryReviewSamples, carryReviewReleases;
static AMSyncTraceWriter captureTrace;
static int capturePrevAction = GAME_ACT_NONE;

static int kickingFootForState(const GamePlayer *p, const AnimState *s)
{
    int fallback = (p && p->action > GAME_ACT_NONE && p->action < GAME_ACT_COUNT && actionFoot[p->action] >= 0)
                   ? actionFoot[p->action] : (boneFootR >= 0 ? boneFootR : boneFootL);
    if (!s || !s->poseValid || boneFootL < 0 || boneFootR < 0) return fallback;
    if (p && p->action == GAME_ACT_SOLO && s->soloFoot && s->gaitWeight > 0.5f) return s->soloFoot - 1;
    if (p && (p->action == GAME_ACT_KICK || (p->action == GAME_ACT_FREE_KICK && s->freeOn)) && s->poseClip != C_KICK_RUN && s->poseClip >= C_MZ_0 && kickStandingSide(s->poseClip) >= 0)
        return kickStandingSide(s->poseClip) ? boneFootL : boneFootR;
    if (s->poseClip == C_SOLO_LEFT) return boneFootL;
    if (s->poseClip == C_SOLO) return boneFootR;
    {
        float pelZ = bonePelvis >= 0 ? s->pose[bonePelvis].translation.z : 0.0f;
        Vector3 fL = s->pose[boneFootL].translation;
        Vector3 fR = s->pose[boneFootR].translation;
        float scoreL = fL.y + fmaxf(0.0f, fL.z - pelZ) * 0.65f;
        float scoreR = fR.y + fmaxf(0.0f, fR.z - pelZ) * 0.65f;
        if (scoreL > scoreR + 0.045f) return boneFootL;
        if (scoreR > scoreL + 0.045f) return boneFootR;
    }
    return fallback;
}
static float poseYaw(const AnimState *s, const GamePlayer *p)
{
    return s->yawInit ? s->bodyYaw : yawOf(p->facing_x, p->facing_z);
}

/* The release-contact target is 0.20 m for every action group, and the drawn game
 * meets it: meetPlacedBall() brings the boot down to a ball on the deck (0.17 m
 * kick-out, 0.16 m ground kick). The two placed kicks keep a 0.25 m ceiling for the
 * headless proxy, which measures the bare clip without that step. */
static float releaseContactCeiling(int action)
{
    return (action == GAME_ACT_KICKOUT || action == GAME_ACT_GROUND_KICK) ? 0.25f : 0.200f;
}

/* Release-contact gap: how far the ball the renderer draws sits from the limb
 * that is meant to be striking it. This is the numeric half of the per-action
 * A/B captures (#778 S5) - the recordings show the moment, this measures it.
 * `handLimb` selects hands (handpass, catch) instead of the kicking foot. */
/* limb: 0 = the kicking boot, 1 = the hands, 2 = whichever of the four the ball
 * is nearest (a toe-lift is played by one foot, and which one is the clip's
 * business, not the gate's). */
static float drawnContactGap(const AnimState *s, const GamePlayer *p, Vector3 ballWorld, int limb)
{
    float yaw = poseYaw(s, p);
    if (!s->poseValid) return -1.0f;
    if (limb == 2) {
        float best = -1.0f;
        for (int side = 0; side < 2; ++side) {
            int foot = side ? boneFootR : boneFootL;
            int toe = side ? boneToeR : boneToeL;
            float d;
            if (foot < 0) continue;
            d = toe >= 0 ? gripSegmentDistance(ballWorld, boneWorld(s, foot, p->x, p->z, yaw),
                                               boneWorld(s, toe, p->x, p->z, yaw))
                         : Vector3Distance(boneWorld(s, foot, p->x, p->z, yaw), ballWorld);
            if (best < 0.0f || d < best) best = d;
        }
        for (int side = 0; side < 2; ++side) {
            int hand = side ? boneHandR : boneHandL;
            float d;
            if (hand < 0) continue;
            d = Vector3Distance(boneWorld(s, hand, p->x, p->z, yaw), ballWorld);
            if (best < 0.0f || d < best) best = d;
        }
        return best;
    }
    if (limb == 1) {
        if (boneHandL < 0 || boneHandR < 0) return -1.0f;
        return fminf(Vector3Distance(boneWorld(s, boneHandL, p->x, p->z, yaw), ballWorld),
                     Vector3Distance(boneWorld(s, boneHandR, p->x, p->z, yaw), ballWorld));
    }
    /* The boot strikes the ball, not the ankle: measure against the ankle-to-toe
     * segment so a ball on the deck is not scored as far away as it looks from
     * the ankle joint alone. */
    { int foot = kickingFootForState(p, s);
      int toe = foot == boneFootL ? boneToeL : boneToeR;
      Vector3 a;
      if (foot < 0) return -1.0f;
      a = boneWorld(s, foot, p->x, p->z, yaw);
      if (toe < 0) return Vector3Distance(a, ballWorld);
      return gripSegmentDistance(ballWorld, a, boneWorld(s, toe, p->x, p->z, yaw)); }
}
static Vector3 handsMid(const AnimState *s, const GamePlayer *p)
{
    float yaw = poseYaw(s, p);
    Vector3 l = boneWorld(s, boneHandL, p->x, p->z, yaw), r = boneWorld(s, boneHandR, p->x, p->z, yaw);
    /* Sprint tucks the ball into the right hand. The left arm is the clip's swing, so the midpoint would hang in space. */
    Vector3 m = s->speed > 5.9f ? r : Vector3Lerp(l, r, 0.5f);
    return Vector3Add(m, (Vector3){ sinf(yaw) * 0.03f, 0.015f, cosf(yaw) * 0.03f });
}

static Vector3 carriedBallRaw(int team, int idx);
/* The little rubber ring he kicks off. It stays there after the ball has gone, until play has moved on. */
static void drawTee(float dt)
{
    static Vector3 at;
    static float seen;
    int team;
    if (!haveModel || !useMeshy) return;
    for (team = 0; team < 2; team++) {
        const GamePlayer *p = &game.players[team][0];
        if (!keeperTee(team, 0) || !as[team * GAME_TEAM_SIZE].groundOn || freeAction(team, 0) != GAME_ACT_KICKOUT ||
            (p->action == GAME_ACT_NONE && game.restart_type != GAME_RESTART_KICKOUT)) continue;
        at = W(p->x, 0.0f, p->z);
        seen = 6.0f;
    }
    if (seen <= 0.0f || Vector3Distance(at, cam.position) > 90.0f) { seen -= dt; return; }
    seen -= dt;
    DrawCylinder(at, 0.062f, 0.085f, TEE_HIGH, 14, (Color){ 226, 74, 28, 255 });
}
/* A dead ball stays where it is until it is struck: on the grass where the kicker's boot will meet it. */
static Vector3 placedBall(const AnimState *s, const GamePlayer *p, int action)
{
    float yaw = poseYaw(s, p);
    Vector3 c = Vector3Scale(actionContactPos[action], bodySize(s));
    if (s->groundOn) return W(p->x, BALL_R + (keeperTee((int)(s - as) / GAME_TEAM_SIZE, (int)(s - as) % GAME_TEAM_SIZE) && action == GAME_ACT_KICKOUT ? TEE_HIGH : 0.0f), p->z);
    c.z += 0.08f;
    c = Vector3Add(Vector3RotateByAxisAngle((Vector3){ c.x, 0, c.z }, (Vector3){ 0, 1, 0 }, yaw),
                   actionVisualOffsetFor(s, ACTION_CLIPS[action].clip, yaw, action, game_action_contact(action)));
    return W(p->x + c.x, BALL_R, p->z + c.z);
}
/* The carried ball rides the same presentation offset as the body, so holding the ball through an
 * action does not detach it from the hands. Flight uses the sim position and is untouched. */
static Vector3 carriedBall(int team, int idx)
{
    if (ballOnTheGrass(team, idx)) {        /* where he will strike it */
        int action = game.restart_type == GAME_RESTART_KICKOUT ? GAME_ACT_KICKOUT : GAME_ACT_GROUND_KICK;
        return placedBall(&as[team * GAME_TEAM_SIZE + idx], &game.players[team][idx], action);
    }
    Vector3 base = carriedBallRaw(team, idx), lifted;
    const AnimState *s = &as[team * GAME_TEAM_SIZE + idx];
    const GamePlayer *p = &game.players[team][idx];
    base.x += s->apartX; base.z += s->apartZ;
    if (s->liftHands > 0.0f && liftedBall(s, &lifted)) {
        base.x += s->freeX; base.z += s->freeZ;
        return Vector3Lerp(base, lifted, s->liftHands);
    }
    if (p->action == GAME_ACT_KICKOUT || p->action == GAME_ACT_GROUND_KICK || (s->groundOn && p->action == GAME_ACT_FREE_KICK) ||
        (p->action == GAME_ACT_FREE_KICK && ACTION_CLIPS[GAME_ACT_FREE_KICK].clip == C_KICK_PLACE))
        return placedBall(s, p, p->action);
    base.x += s->freeX;
    base.z += s->freeZ;
    return Vector3Add(base, actionVisualOffset(s, s->poseClip, poseYaw(s, p)));
}
static Vector3 carriedBallRaw(int team, int idx)
{
    const GamePlayer *p = &game.players[team][idx];
    const AnimState *s = &as[team * GAME_TEAM_SIZE + idx];
    float yaw = poseYaw(s, p);
    Vector3 f = { sinf(yaw), 0, cosf(yaw) };
    Vector3 hands = handsMid(s, p);
    Vector3 hold = hands;
    float u;
    if (s->saveOn && s->saveGot && s->poseValid)
        return Vector3Add(W(p->x, 0, p->z), Vector3RotateByAxisAngle(s->saveBall, (Vector3){ 0, 1, 0 }, yaw));
    /* Use the same centre the procedural grip was built around. Reconstructing
     * it from the wrists puts the ball inside the hand, especially in sprint. */
    if (p->action == GAME_ACT_NONE && s->poseValid && s->cradleValid)
        hold = Vector3Add(W(p->x, 0, p->z), Vector3RotateByAxisAngle(s->cradleCenter, (Vector3){0, 1, 0}, yaw));
    else if (p->action == GAME_ACT_CATCH && s->poseValid && boneHandL >= 0 && boneHandR >= 0) {
        /* The catch clip still has the hands on the way in. The old hold was the
         * wrist midpoint, which put the thumbs through the ball. */
        Vector3 local = Vector3RotateByAxisAngle(Vector3Subtract(hold, W(p->x, 0, p->z)), (Vector3){ 0, 1, 0 }, -yaw);
        /* down into the chest with the hands, not ahead of them */
        if (s->cradleValid && cradleWeight(s) >= 0.99f) local = s->cradleCenter;
        else local = gripSeatBall(s->pose, s->cradleValid ? Vector3Lerp(local, s->cradleCenter, cradleWeight(s)) : local);
        hold = Vector3Add(W(p->x, 0, p->z), Vector3RotateByAxisAngle(local, (Vector3){ 0, 1, 0 }, yaw));
    }
    if (s->kickOn && s->poseValid && (p->action == GAME_ACT_KICK || p->action == GAME_ACT_FREE_KICK || (s->freeOn && p->action == GAME_ACT_NONE)))
        return Vector3Add(W(p->x, 0, p->z), Vector3RotateByAxisAngle(s->kickBall, (Vector3){ 0, 1, 0 }, yaw));
    switch (p->action) {
    case GAME_ACT_SOLO: {          /* onto the toe, not the ankle or the thigh */
        float d = game_action_duration(GAME_ACT_SOLO);
        int fb = kickingFootForState(p, s);
        int toe = fb == boneFootL ? boneToeL : boneToeR;
        Vector3 at = boneWorld(s, toe >= 0 ? toe : fb, p->x, p->z, yaw);
        at = Vector3Add(at, Vector3Scale(f, 0.04f));
        at.y = fmaxf(at.y + 0.025f, BALL_R);
        float contact = game_action_contact(GAME_ACT_SOLO);
        if (contact > .01f && contact < d - .01f) {
            if (p->action_time <= contact) {
                float k = Clamp(p->action_time / contact, 0.0f, 1.0f);
                return Vector3Lerp(hold, at, k * k);
            }
            float k = Clamp((p->action_time - contact) / (d - contact), 0.0f, 1.0f);
            return Vector3Lerp(at, hold, 1.0f - (1.0f - k) * (1.0f - k));
        }
        u = p->action_time / d;
        if (u < 0.30f) return Vector3Lerp(hold, at, u / 0.30f);
        if (u < 0.68f) return at;
        return Vector3Lerp(at, hold, (u - 0.68f) / 0.32f);
    }
    case GAME_ACT_BOUNCE: {        /* driven down under the bouncing hand, returns cleanly to the chest */
        float d = game_action_duration(GAME_ACT_BOUNCE);
        Vector3 bounceHand = boneHandR >= 0 ? boneWorld(s, boneHandR, p->x, p->z, yaw) : hold;
        Vector3 right = { f.z, 0.0f, -f.x };
        Vector3 ground = Vector3Add(W(p->x, BALL_R, p->z), Vector3Add(Vector3Scale(f, 0.55f), Vector3Scale(right, -0.14f)));
        if (s->poseValid && boneHandR >= 0) {
            ground.x = Lerp(ground.x, bounceHand.x + f.x * 0.22f, 0.65f);
            ground.z = Lerp(ground.z, bounceHand.z + f.z * 0.22f, 0.65f);
        }
        u = d > 0.05f ? Clamp(p->action_time / d, 0.0f, 1.0f) : 0.0f;
        if (u < 0.4f) return Vector3Lerp(bounceHand, ground, (u / 0.4f) * (u / 0.4f));
        return Vector3Lerp(ground, hands, sqrtf((u - 0.4f) / 0.6f));
    }
    case GAME_ACT_FREE_KICK:
    case GAME_ACT_KICK: {
        /* drop punt: held in the hand on the kicking side, then dropped cleanly onto the toe/instep */
        float contact = game_action_contact(p->action);
        float dropT = 0.15f;
        int fb = kickingFootForState(p, s);
        int toe = fb == boneFootL ? boneToeL : boneToeR;
        Vector3 hl = boneWorld(s, boneHandL >= 0 ? boneHandL : bonePelvis, p->x, p->z, yaw);
        Vector3 hr = boneWorld(s, boneHandR >= 0 ? boneHandR : bonePelvis, p->x, p->z, yaw);
        Vector3 base = W(p->x, 0, p->z);
        Vector3 guideRaw = (boneHandL >= 0 && boneHandR >= 0) ? (fb == boneFootL ? hl : hr)      /* off the hand on his kicking side */
                                                             : ((Vector3DotProduct(Vector3Subtract(hl, base), f) >= Vector3DotProduct(Vector3Subtract(hr, base), f)) ? hl : hr);
        Vector3 foot = boneWorld(s, toe >= 0 ? toe : fb, p->x, p->z, yaw);
        foot = Vector3Add(foot, Vector3Add(Vector3Scale(f, 0.08f), (Vector3){ 0, 0.06f, 0 }));
        foot.y = fmaxf(foot.y, BALL_R + 0.02f);
        float fwd = Vector3DotProduct(Vector3Subtract(guideRaw, base), f);
        Vector3 dropHand = Vector3Add(guideRaw, Vector3Scale(f, fwd < 0.22f ? (0.28f - fwd) : 0.08f));
        dropHand.x = Lerp(dropHand.x, foot.x, 0.35f);
        dropHand.z = Lerp(dropHand.z, foot.z, 0.35f);
        dropHand.y = Clamp(dropHand.y - 0.04f, 0.95f, 1.32f);
        /* #692: land the ball on the instep slightly BEFORE the contact frame. The drop
         * used to finish exactly on contact, and because the drawn pose and ball are one
         * frame behind the update, the release frame always caught the ball still in the
         * air (0.42 m, 0.29 m from the boot). Finishing the drop 60 ms early puts the ball
         * on the boot for the last frames before the sim launches it. */
        const float dropLead = 0.06f;
        float dropEnd = contact - dropLead;
        if (dropEnd < contact - dropT + 0.02f) dropEnd = contact - dropT + 0.02f;
        if (p->action_time < contact - dropT) {
            float prep = Clamp(p->action_time / fmaxf(contact - dropT, 0.05f), 0.0f, 1.0f);
            return Vector3Lerp(hold, dropHand, prep);
        }
        if (p->action_time >= dropEnd) return foot;
        u = Clamp((p->action_time - (contact - dropT)) / (dropEnd - (contact - dropT)), 0.0f, 1.0f);
        return Vector3Lerp(dropHand, foot, u * u);
    }
    case GAME_ACT_PICKUP: {    /* toe-lift off the ground, then into the cradle */
        float d = game_action_duration(GAME_ACT_PICKUP);
        Vector3 foot = boneWorld(s, boneFootR >= 0 ? boneFootR : boneFootL, p->x, p->z, yaw);
        foot = Vector3Add(foot, Vector3Add(Vector3Scale(f, 0.16f), (Vector3){ 0, BALL_R, 0 }));
        u = d > 0.05f ? p->action_time / d : 1.0f;
        if (u < 0.40f) return foot;
        return Vector3Lerp(foot, hands, (u - 0.40f) / 0.60f);
    }
    case GAME_ACT_HANDPASS: {
        if (s->poseValid && boneHandL >= 0 && boneHandR >= 0) {
            Vector3 local = handpassBallLocal(s);
            return Vector3Add(W(p->x, 0, p->z), Vector3RotateByAxisAngle(local, (Vector3){ 0, 1, 0 }, yaw));
        }
        return hands;
    }
    default:
        return hold;
    }
}

/* Called by the rules engine after the authoritative release. */
/* ==========================================================================
 * Gamepad haptics (#826): map game events to the pad_common rumble table.
 * Presentation-only: no rule, physics, scoring or timing behaviour changes.
 * One pair for local 2P (team -> slot); refuses to run in demo/training.
 * ========================================================================== */
static float hapticLowStaminaTimer = 0.0f;
static int hapticLastEvent = -1;
static int hapticLastContestGrade = 0;

static void hapticsTick(float dt)
{
    if (demo || training) return;
    int twoP = local2P;
    if ((int)game.event != hapticLastEvent) {
        hapticLastEvent = (int)game.event;
        int slot = (twoP && game.event_team == 1) ? 1 : 0;
        switch (game.event) {
        case GAME_EVENT_GOAL:
            padHapticSlot(slot, PAD_HAPTIC_GOAL, 1.0f); break;
        case GAME_EVENT_POINT:
        case GAME_EVENT_TWO_POINT:
            padHapticSlot(slot, PAD_HAPTIC_POINT, 1.0f); break;
        case GAME_EVENT_WIDE:
            padHapticSlot(slot, PAD_HAPTIC_MISTIMED_JUMP, 0.6f); break;
        case GAME_EVENT_BREAKING_BALL:
            padHapticSlot(slot, PAD_HAPTIC_SPILLED_CATCH, 1.0f); break;
        case GAME_EVENT_KEEPER_SAVE: case GAME_EVENT_KICK_BLOCKED:
            padHapticSlot(slot, PAD_HAPTIC_SPILLED_CATCH, 0.5f); break;
        case GAME_EVENT_SHOULDER_BARGE:
            padHapticSlot(slot, PAD_HAPTIC_SHOULDER, 1.0f); break;
        case GAME_EVENT_POST_HIT:
            padHapticSlot(slot, PAD_HAPTIC_SHOULDER, 0.5f); break;
        case GAME_EVENT_TACKLE:
            padHapticSlot(slot, PAD_HAPTIC_TACKLE, 1.0f); break;
        case GAME_EVENT_TACKLE_BEHIND:
        case GAME_EVENT_TACKLE_SHOULDER:
        case GAME_EVENT_FOUL_TACKLE:
            padHapticSlot(slot, PAD_HAPTIC_TACKLED, 1.0f); break;
        case GAME_EVENT_FREE:
        case GAME_EVENT_KICKOUT:
        case GAME_EVENT_KICKOUT_SHORT:
        case GAME_EVENT_KICKOUT_TOUCHED:
        case GAME_EVENT_THROW_IN:
        case GAME_EVENT_SIDELINE:
        case GAME_EVENT_FORTY_FIVE:
        case GAME_EVENT_PENALTY:
        case GAME_EVENT_PENALTY_SAVED:
        case GAME_EVENT_ADVANTAGE_CALLBACK:
        case GAME_EVENT_BLACK_PENALTY:
            padHapticSlot(0, PAD_HAPTIC_WHISTLE, 1.0f);
            if (twoP) padHapticSlot(1, PAD_HAPTIC_WHISTLE, 1.0f);
            break;
        default: break;
        }
    }
    /* Mistimed jump: contest grade 3 (late) / 4 (broke). */
    if ((int)game.contest_grade != hapticLastContestGrade) {
        int g = (int)game.contest_grade;
        hapticLastContestGrade = g;
        if (g == 3 || g == 4) padHaptic(PAD_HAPTIC_MISTIMED_JUMP, 0.8f);
    }
    /* Low stamina: throttled pulse when your player is on the ball. */
    hapticLowStaminaTimer -= dt;
    if (hapticLowStaminaTimer <= 0.0f) {
        int slot = 0;
        const GamePlayer *p = &game.players[slot][game.selected_player];
        if (!fullTime && !paused && p->stamina < 0.18f && game.ball_team == 0) {
            padHaptic(PAD_HAPTIC_LOW_STAMINA, 0.8f);
            hapticLowStaminaTimer = 4.0f;
        } else {
            hapticLowStaminaTimer = 0.5f;
        }
    }
}

static void onRelease(const GameState *g, int team, int idx, int action, void *user)
{
    /* Notification only. The rules engine already created the authoritative
     * flight. A stale/off-screen/blended renderer pose must never move it. */
    (void)user;
    /* #826 haptics: kick strike scaled by power (0.25..1.0). */
    if (!demo && !training && action == GAME_ACT_KICK &&
        team >= 0 && team < 2 && idx >= 0 && idx < GAME_TEAM_SIZE) {
        /* Scale by launch speed: driven kicks rattle harder than taps. */
        float speed = sqrtf(g->ball.velocity_x * g->ball.velocity_x +
                            g->ball.velocity_y * g->ball.velocity_y +
                            g->ball.velocity_z * g->ball.velocity_z);
        float scale = speed / 30.0f;
        if (scale < 0.25f) scale = 0.25f;
        if (scale > 1.0f) scale = 1.0f;
        padHapticSlot((local2P && team == 1) ? 1 : 0,
                      PAD_HAPTIC_KICK_STRIKE, scale);
    }
    ga_visual_reset(&releaseVisual);
    if (carryReviewActive && action == GAME_ACT_HANDPASS && team == 0 && idx == 9) {
        ++carryReviewReleases;
        printf("CARRY_REVIEW launch frame=%d x=%.4f y=%.4f z=%.4f vx=%.4f vy=%.4f vz=%.4f\n",
               carryReviewFrame, g->ball.x, g->ball.height, g->ball.z,
               g->ball.velocity_x, g->ball.velocity_y, g->ball.velocity_z);
    }
    if (captureTrace.active && team == 0 && idx == 9) {
        char meta[192];
        snprintf(meta, sizeof meta, "{\"holder_team\": %d, \"holder_player\": %d, \"in_flight\": %d}",
                 g->ball_team, g->ball_player, g->ball.in_flight);
        am_sync_trace_add_event(&captureTrace, carryReviewFrame, (double)carryReviewFrame / 30.0,
                                "release", action == GAME_ACT_HANDPASS ? "handpass" : "kick", team, idx, meta);
    }    if (getenv("GF_KICK_REVIEW") && action == GAME_ACT_KICK && haveModel &&
        team >= 0 && team < 2 && idx >= 0 && idx < GAME_TEAM_SIZE) {
        const GamePlayer *p = &g->players[team][idx];
        const AnimState *s = &as[team * GAME_TEAM_SIZE + idx];
        int foot = actionFoot[action];
        printf("KICK_REVIEW launch x=%.4f y=%.4f z=%.4f vx=%.4f vy=%.4f vz=%.4f\n",
               g->ball.x, g->ball.height, g->ball.z, g->ball.velocity_x, g->ball.velocity_y, g->ball.velocity_z);
        if (s->poseValid && foot >= 0) {
            Vector3 at = boneWorld(s, foot, p->x, p->z, poseYaw(s, p));
            Vector3 launch = { g->ball.x - HL, g->ball.height, g->ball.z - HW };
            printf("KICK_REVIEW previous_pose clip=%d foot_to_carried_m=%.4f foot_to_launch_m=%.4f (previous_frame_proxy)\n",
                   s->poseClip, Vector3Distance(at, ballDrawPos), Vector3Distance(at, launch));
        } else printf("KICK_REVIEW previous_pose unavailable\n");
        fflush(stdout);
    }
    /* Visual-only kick handoff across kick types. Use only the immediately prior
     * drawn ball of this actor and a matching kick pose; stale/culled cases fall back. */
    if ((action == GAME_ACT_KICK || action == GAME_ACT_FREE_KICK ||
         action == GAME_ACT_KICKOUT || action == GAME_ACT_GROUND_KICK) &&
        kickReleaseAssist && haveModel &&        team >= 0 && team < 2 && idx >= 0 && idx < GAME_TEAM_SIZE) {
        const AnimState *s = &as[team * GAME_TEAM_SIZE + idx];
        double now = GetTime();
        float age = (float)(now - lastCarriedTime), poseAge = (float)(now - s->poseTime);
        float previous[3] = { lastCarriedBall.x, lastCarriedBall.y, lastCarriedBall.z };
        int clipMatches = (s->poseClip == ACTION_CLIPS[action].clip ||
                           s->poseClip == C_MZ_SHOOT_POINT || s->poseClip == C_MZ_LOW_KICK ||
                           (action == GAME_ACT_KICK && kickStandingSide(s->poseClip) >= 0) ||
                           s->kickOn || (s->matchedAction.active && s->matchedAction.action == action));
        int valid = lastCarriedTeam == team && lastCarriedPlayer == idx && s->poseValid &&
                    clipMatches && s->blend >= .999f &&                    isfinite(poseAge) && poseAge >= 0 && poseAge <= .12f;
        int accepted = ga_visual_start_fresh(&releaseVisual, previous, valid, age, .12f, .15f, 1.25f);
        if (getenv("GF_KICK_REVIEW")) {
            printf("KICK_REVIEW assist pending=%d valid=%d age=%.4f pose_age=%.4f blend=%.3f\n", accepted, valid, age, poseAge, s->blend);
            fflush(stdout);
        }
    }
    if (action == GAME_ACT_HANDPASS && haveModel && team >= 0 && team < 2 && idx >= 0 && idx < GAME_TEAM_SIZE) {
        const GamePlayer *p = &g->players[team][idx];
        const AnimState *s = &as[team * GAME_TEAM_SIZE + idx];
        if (boneHandL >= 0 && boneHandR >= 0 && s->poseValid && s->poseClip == C_HAND_PASS && GetTime() - s->poseTime <= .12) {
            float yaw = poseYaw(s, p);
            Vector3 hand = Vector3Add(W(p->x, 0, p->z), Vector3RotateByAxisAngle(handpassBallLocal(s), (Vector3){ 0, 1, 0 }, yaw));
            float launch[3] = {g->ball.x - HL, g->ball.height, g->ball.z - HW};
            float contact[3] = {hand.x, hand.y, hand.z};
            ga_visual_start(&releaseVisual, launch, contact, .15f, 1.5f);
        }
    }
    releaseFlash = 0;
    lastReleaseAction = action;
    sfxPlay(action == GAME_ACT_HANDPASS ? SND_HANDPASS : SND_KICK, action == GAME_ACT_HANDPASS ? 0.5f : 0.8f);
    if (getenv("GF_DEBUG")) fprintf(stderr, "release t%d p%d act %d restart %d\n", team, idx, action, g->restart_type);
}

/* ---- pitch overlays (restart helpers; the markings are baked into the grass) ---- */
static void drawArc(float gx, float r, float maxDeg, float width, Color c)
{
    float s = gx < HL ? 1.0f : -1.0f;
    for (float a = -maxDeg; a < maxDeg; a += 2.0f) {
        float a0 = a * DEG2RAD, a1 = (a + 2.0f) * DEG2RAD;
        Vector3 p0 = W(gx + s * r * cosf(a0), 0.03f, HW + r * sinf(a0));
        Vector3 p1 = W(gx + s * r * cosf(a1), 0.03f, HW + r * sinf(a1));
        DrawCylinderEx(p0, p1, width, width, 3, c);
    }
}

/* ---- officials --------------------------------------------------------- */
static Color cardColor(int c) { return c == GAME_CARD_YELLOW ? (Color){ 250, 215, 20, 255 } : c == GAME_CARD_RED ? (Color){ 220, 20, 30, 255 } : (Color){ 15, 15, 15, 255 }; }

static void drawOfficials(float dt)
{
    GameOfficial *r = &game.referee;
    AnimState *rs = &as[2 * GAME_TEAM_SIZE];
    static float rx, rz;            /* where he is drawn: the simulation starts and stops him dead */
    float ryaw, dx, dz, sp, face, err, cy, sy, bx, bz, want;
    int clip = C_IDLE; float t = fmodf(GetTime(), clipLen(C_IDLE));
    int showingCard = r->signal == GAME_SIGNAL_CARD && game.card_time > 0.0f;
    if (!rs->yawInit || fabsf(r->x - rx) + fabsf(r->z - rz) > 6.0f) { rx = rs->lastX = r->x; rz = rs->lastZ = r->z; }
    rx += (r->x - rx) * (1.0f - expf(-4.0f * dt));
    rz += (r->z - rz) * (1.0f - expf(-4.0f * dt));
    dx = rx - rs->lastX; dz = rz - rs->lastZ;
    sp = dt > 0 ? sqrtf(dx * dx + dz * dz) / dt : 0;
    if (sp > 15.0f) sp = 0;
    rs->lastX = rx; rs->lastZ = rz;
    rs->prevSpeed = rs->speed;
    rs->speed = Lerp(rs->speed, sp, 0.35f);
    rs->accel = dt > 0 ? (rs->speed - rs->prevSpeed) / dt : 0;
    /* He runs where he is going; slower, he squares up to the ball and side-steps or backs away. */
    bx = game.ball.x - rx; bz = game.ball.z - rz;
    if (rs->squared ? rs->speed > 4.4f : rs->speed < 3.4f) rs->squared = !rs->squared;
    face = showingCard || (bx * bx + bz * bz < 1.0f) ? yawOf(r->facing_x, r->facing_z) :
           rs->squared ? yawOf(bx, bz) : sp > 0.5f ? yawOf(dx, dz) : rs->faceYaw;
    if (!rs->yawInit) { rs->bodyYaw = rs->faceYaw = face; rs->yawInit = 1; }
    rs->turnRate = dt > 0 ? fabsf(wrapAngle(face - rs->faceYaw)) / dt : 0;
    rs->faceYaw = face;
    err = wrapAngle(face - rs->bodyYaw);
    rs->bodyYaw += Clamp(err, -5.0f * dt, 5.0f * dt);
    ryaw = rs->bodyYaw;
    want = wrapAngle(yawOf(bx, bz) - ryaw);
    want = showingCard || fabsf(want) > 2.6f ? 0.0f : Clamp(want, -1.15f, 1.15f);
    rs->headTurn += (want - rs->headTurn) * (1.0f - expf(-7.0f * dt));
    cy = cosf(ryaw); sy = sinf(ryaw);
    rs->localVx = sp > 0 ? (dx * cy - dz * sy) / dt : 0;
    rs->localVz = sp > 0 ? (dx * sy + dz * cy) / dt : 0;
    advanceGait(rs, NULL, dt);
    if (showingCard && rs->speed < 1.0f) {
        clip = C_CATCH; t = 0.75f;                                   /* card held high */
    } else if (r->signal == GAME_SIGNAL_POINT || r->signal == GAME_SIGNAL_TWO_POINT || r->signal == GAME_SIGNAL_GOAL ||
               r->signal == GAME_SIGNAL_THROW || r->signal == GAME_SIGNAL_MARK) {
        clip = C_CATCH; t = 0.75f;                                   /* arm(s) raised */
    } else if (r->signal == GAME_SIGNAL_FREE || r->signal == GAME_SIGNAL_WIDE) {
        clip = C_HAND_PASS; t = 0.40f;                               /* arms out toward the free */
        ryaw = r->signal_dir > 0 ? PI / 2 : -PI / 2;
    } else if (rs->speed > 0.6f) {
        clip = rs->speed < 4.6f ? C_JOG : C_RUN;
        /* Use the same measured-cycle cadence as the in-match player path.
         * This keeps referee/replay presentation from reintroducing backward
         * skating through stale authored constants. */
        rs->runPhase += dt * locomotionRate(rs, clip);
        t = fmodf(rs->runPhase, clipLen(clip));
    }
    if (r->signal == GAME_SIGNAL_FREE || r->signal == GAME_SIGNAL_WIDE) {
        rs->bodyYaw = ryaw; rs->faceYaw = ryaw;
    }
    drawCharacter(rs, rx, rz, ryaw, KIT_REF, dt, clip, t);
    if (showingCard && haveModel) {
        Vector3 h = boneWorld(rs, boneHandR, rx, rz, ryaw);
        Vector3 c = Vector3Add(h, (Vector3){ 0, 0.12f, 0 });
        Vector3 f = { sinf(ryaw), 0, cosf(ryaw) };
        DrawCube(Vector3Add(c, Vector3Scale(f, 0.03f)), 0.075f + fabsf(f.z) * 0.02f, 0.11f, 0.075f + fabsf(f.x) * 0.02f, cardColor(game.card_type));
    }

    /* umpires in white coats beside each post; flags after a score at their end */
    for (int u = 0; u < 4; u++) {
        int end = u / 2;                 /* 0: x=0 goal (home defends), 1: x=140 */
        float gx = end ? GAME_PITCH_LENGTH + 0.8f : -0.8f;
        float z = HW + (u % 2 ? 1 : -1) * (GAME_GOAL_WIDTH * 0.5f + 1.3f);
        float yaw = end ? -PI / 2 : PI / 2;
        AnimState *us = &as[2 * GAME_TEAM_SIZE + 1 + u];
        int scoredHere = game.event_time > 0.0f &&
            (game.event == GAME_EVENT_POINT || game.event == GAME_EVENT_TWO_POINT || game.event == GAME_EVENT_GOAL) &&
            ((game.event_team == 0) == (end == 1));
        Color flag = game.event == GAME_EVENT_GOAL ? GREEN : game.event == GAME_EVENT_TWO_POINT ? ORANGE : RAYWHITE;
        int wave = scoredHere && (game.event != GAME_EVENT_GOAL || u % 2 == 0);
        us->lastX = gx; us->lastZ = z; us->speed = 0; us->bodyYaw = us->faceYaw = yaw; us->yawInit = 1;
        drawCharacter(us, gx, z, yaw, KIT_UMP, dt, wave ? C_CATCH : C_IDLE, wave ? 0.70f + 0.06f * sinf((float)GetTime() * 9) : fmodf((float)GetTime() + u, clipLen(C_IDLE)));
        if (haveModel) {
            Vector3 h = boneWorld(us, boneHandR, gx, z, yaw);
            Vector3 top = Vector3Add(h, wave ? (Vector3){ 0, 0.9f, 0 } : (Vector3){ 0, -0.6f, 0.0f });
            DrawCylinderEx(h, top, 0.015f, 0.015f, 4, DARKBROWN);
            if (wave) {
                Vector3 c = Vector3Add(top, (Vector3){ 0, -0.2f, 0.25f * sinf((float)GetTime() * 9) });
                DrawCube(c, 0.04f, 0.35f, 0.5f, flag);
            }
        }
    }
}

/* ---- input ----------------------------------------------------------------- */
/* Screen-relative stick/keys -> pitch direction for the current camera. */
static Vector2 camRelative(float fwd, float right)
{
    switch (camMode) {
    case 2: return (Vector2){ fwd, right };                     /* chase: forward = +x */
    case 3: { float s = game.ball.x > HL ? -1.0f : 1.0f; return (Vector2){ fwd * s, right * s }; }
    default: {   /* side cameras look toward -z, rotated by the right-stick orbit */
        float c = cosf(camOrbit), sn = sinf(camOrbit);
        return (Vector2){ right * c - fwd * sn, -right * sn - fwd * c };
    }
    }
}

static void aimAtGoal(GamePlayer *p)
{
    float gx = GAME_PITCH_LENGTH, dx = gx - p->x, dz = HW - p->z, d = sqrtf(dx * dx + dz * dz);
    if (d > 0.01f) { p->facing_x = dx / d; p->facing_z = dz / d; game.facing_x = p->facing_x; game.facing_z = p->facing_z; }
}

/* ---- v3.2: player switching, pass assist, movement feel -------------------- */
static float switchHold = 0;      /* after a manual switch the auto-switch waits */
static float switchCool = 9;      /* time since the last auto switch */
static float switchFlash = 0;     /* ring pulse after any switch */
static int lastBT = -2, lastBP = -2, lastFlight = -1;
static float manualT = 9; static int manualStep = 0;
static int assistHand = -1, assistKick = -1;    /* shown as rings */
static Vector2 mvSmooth = { 0, 0 }; static int mvSel = -1; static float sprintRamp = 0;
static int autoSwitchOn = 1;
static int passIntent = -1; static float passIntentT = 9;   /* the assisted pass's receiver */

static void landingPoint(float *x, float *z, float *t)
{
    float vy = game.ball.velocity_y, h = fmaxf(game.ball.height - GAME_BALL_REST, 0.0f);
    float tt = (vy + sqrtf(vy * vy + 2.0f * GAME_BALL_GRAVITY * h)) / GAME_BALL_GRAVITY;
    tt = Clamp(tt, 0.0f, 3.0f);
    *x = Clamp(game.ball.x + game.ball.velocity_x * tt, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    *z = Clamp(game.ball.z + game.ball.velocity_z * tt, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    if (t) *t = tt;
}
/* where a dropping ball comes down to catching height (~2 m); the landing spot if it never gets that high */
static void catchPoint(float *x, float *z, float *t)
{
    float vy = game.ball.velocity_y, h = game.ball.height - 2.0f, disc = vy * vy + 2.0f * GAME_BALL_GRAVITY * h;
    if (disc < 0.0f || (game.ball.height < 2.0f && vy < 0.0f)) { landingPoint(x, z, t); return; }
    float tt = Clamp((vy + sqrtf(disc)) / GAME_BALL_GRAVITY, 0.0f, 3.0f);
    *x = Clamp(game.ball.x + game.ball.velocity_x * tt, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    *z = Clamp(game.ball.z + game.ball.velocity_z * tt, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    if (t) *t = tt;
}
/* where play is: the carrier (either team), the landing spot of a ball in the air, or the ball */
static void playPoint(float *x, float *z)
{
    if (game.ball_team >= 0 && game.ball_player >= 0) {
        GamePlayer *c = &game.players[game.ball_team][game.ball_player];
        *x = c->x; *z = c->z;
    } else if (game.ball.in_flight) landingPoint(x, z, NULL);
    else { *x = game.ball.x; *z = game.ball.z; }
}
static float distTo(int i, float x, float z) { GamePlayer *p = &game.players[0][i]; return sqrtf((p->x - x) * (p->x - x) + (p->z - z) * (p->z - z)); }
static void doSelect(int i)
{
    if (i < 0 || i == game.selected_player || game.players[0][i].off) return;
    game_select_player(&game, i);
    switchFlash = 0.7f;
}
/* the best home player for where play is: goal-side of an opposing carrier, or first to a loose / dropping ball */
static int bestSwitchTarget(float *outScore)
{
    float tx, tz, tl = 0;
    playPoint(&tx, &tz);
    if (game.ball_team < 0 && game.ball.in_flight) catchPoint(&tx, &tz, &tl);
    const float ownGoal = 0.0f;           /* home always defends x = 0 (attacks +x) */
    int justKicked = game.ball_team < 0 && game.ball.in_flight && game.last_release_team == 0;
    int best = -1; float bs = 1e9f;
    for (int i = 0; i < GAME_TEAM_SIZE; i++) {
        GamePlayer *p = &game.players[0][i];
        if (p->off) continue;
        if (i == 0 && fabsf(tx - ownGoal) > 22.0f) continue;               /* keeper only near his goal */
        if (justKicked && i == game.last_release_player) continue;          /* not the kicker */
        float s;
        if (game.ball_team == 1) {           /* a point 2 m goal-side of the carrier */
            float gx = ownGoal - tx, gz = HW - tz, gl = fmaxf(0.01f, sqrtf(gx * gx + gz * gz));
            float px = tx + gx / gl * 2.0f, pz = tz + gz / gl * 2.0f;
            s = distTo(i, px, pz);
            if ((p->x - tx) * gx + (p->z - tz) * gz < 0) s += 4.0f;            /* beaten (wrong side): less useful */
        } else {
            s = distTo(i, tx, tz) / 9.0f - tl;                         /* seconds late to the ball */
            s = fmaxf(s, 0.0f) * 9.0f + distTo(i, tx, tz) * 0.15f;
        }
        if (s < bs) { bs = s; best = i; }
    }
    if (outScore) *outScore = bs;
    return best;
}
static float switchScoreOf(int i)
{
    /* the same score as bestSwitchTarget for one player (for hysteresis) */
    float keep = 0; int b = bestSwitchTarget(&keep);
    if (b == i) return keep;
    GamePlayer *p = &game.players[0][i];
    if (p->off) return 1e9f;
    float tx, tz, tl = 0; playPoint(&tx, &tz);
    if (game.ball_team < 0 && game.ball.in_flight) catchPoint(&tx, &tz, &tl);
    if (game.ball_team == 1) return distTo(i, tx, tz) + 2.0f;
    return fmaxf(distTo(i, tx, tz) / 9.0f - tl, 0.0f) * 9.0f + distTo(i, tx, tz) * 0.15f;
}
/* FIFA-style auto switching: instant to your carrier; on a turnover or a new
 * opposing carrier, to the defender best placed; for a loose or dropping ball,
 * to whoever gets there first.  A manual switch (L1/Tab) holds for 2 s. */
static void autoSwitch(float dt)
{
    switchHold -= dt; switchCool += dt; manualT += dt; passIntentT += dt;
    int bt = game.ball_team, bp = game.ball_player, fl = game.ball.in_flight;
    int changed = bt != lastBT || bp != lastBP || fl != lastFlight;
    lastBT = bt; lastBP = bp; lastFlight = fl;
    if (!autoSwitchOn || game.card_time > 0) return;
    if (bt == 0 && bp >= 0) { if (bp != game.selected_player) doSelect(bp); return; }
    if (game.restart_pending && bt != 1) return;
    if (bt >= 0 && passIntentT > 1.0f) passIntent = -1;
    if (bt < 0 && fl && game.last_release_team == 0 && passIntent >= 0 && passIntentT < 3.0f && !game.players[0][passIntent].off) {
        if (passIntent != game.selected_player) { doSelect(passIntent); switchCool = 0; }   /* you become the intended receiver */
        return;
    }
    if (switchHold > 0) return;
    float bs; int cand = bestSwitchTarget(&bs);
    if (cand < 0 || cand == game.selected_player) return;
    if (game.pickup_team == 0 && game.pickup_player == game.selected_player) return;
    if (game.players[0][game.selected_player].action == GAME_ACT_TACKLE) return;
    float cur = switchScoreOf(game.selected_player);
    float margin = bt == 1 ? 5.0f : 3.0f;
    if (changed || (switchCool > 0.8f && cur - bs > margin)) { doSelect(cand); switchCool = 0; }
}
/* L1 / Tab: nearest to play, pressing again quickly walks through the next nearest */
static void manualSwitch(void)
{
    if (game.has_ball) return;
    float tx, tz; playPoint(&tx, &tz);
    int order[GAME_TEAM_SIZE], n = 0;
    for (int i = 1; i < GAME_TEAM_SIZE; i++) if (!game.players[0][i].off) order[n++] = i;
    for (int a = 1; a < n; a++) for (int b = a; b > 0 && distTo(order[b], tx, tz) < distTo(order[b - 1], tx, tz); b--) { int t = order[b]; order[b] = order[b - 1]; order[b - 1] = t; }
    if (n == 0) return;
    static int snap[GAME_TEAM_SIZE], snapN = 0;      /* quick repeat presses walk a fixed list */
    if (manualT < 1.2f && snapN > 0) manualStep++;
    else { memcpy(snap, order, sizeof order); snapN = n < 4 ? n : 4; manualStep = order[0] == game.selected_player ? 1 : 0; }
    int pick = snap[manualStep % snapN];
    if (pick == game.selected_player) pick = snap[++manualStep % snapN];
    doSelect(pick);
    manualT = 0; switchHold = 2.0f;
}

/* pass assist: the best team-mate in the aim direction (stick, or facing) */
static int assistTarget(int kick, float ax, float az)
{
    GamePlayer *me = &game.players[0][game.selected_player];
    float l = sqrtf(ax * ax + az * az);
    if (l < 1e-3f) return -1;
    ax /= l; az /= l;
    int best = -1; float bs = -1e9f;
    for (int m = 1; m < GAME_TEAM_SIZE; m++) {
        GamePlayer *o = &game.players[0][m];
        if (o->off || m == game.selected_player) continue;
        float dx = o->x - me->x, dz = o->z - me->z, d = sqrtf(dx * dx + dz * dz);
        if (kick ? (d < 10.0f || d > 55.0f) : (d < 2.5f || d > 22.0f)) continue;
        float c = (dx * ax + dz * az) / d;
        if (c < (kick ? 0.9f : 0.5f)) continue;
        float nd = 1e9f;
        for (int k = 0; k < GAME_TEAM_SIZE; k++) {
            GamePlayer *e = &game.players[1][k];
            if (e->off) continue;
            nd = fminf(nd, sqrtf((e->x - o->x) * (e->x - o->x) + (e->z - o->z) * (e->z - o->z)));
        }
        float s = c * 14.0f - d * (kick ? 0.06f : 0.22f) + fminf(nd, 8.0f) * 0.45f;
        if (s > bs) { bs = s; best = m; }
    }
    return best;
}
/* kick power that carries the ball about d metres (engine: speed 20+14p, lift 3.5+5p) */
static float powerForDistance(float d)
{
    float lo = 0, hi = 1;
    for (int i = 0; i < 20; i++) {
        float p = (lo + hi) * 0.5f, sp = 20 + 14 * p, li = 3.5f + 5 * p;
        if (sp * (2.0f * li / GAME_BALL_GRAVITY) < d) lo = p; else hi = p;
    }
    return (lo + hi) * 0.5f;
}
static float wrapAngle(float a) { while (a > PI) a -= 2 * PI; while (a < -PI) a += 2 * PI; return a; }
/* acceleration / turning curve: quick to start, a plant before a hard cut, slower turns at speed */
static Vector2 smoothMove(Vector2 cur, Vector2 tgt, float dt)
{
    float tl = sqrtf(tgt.x * tgt.x + tgt.y * tgt.y), cl = sqrtf(cur.x * cur.x + cur.y * cur.y);
    if (tl < 0.05f) {
        cl = fmaxf(0.0f, cl - dt * 7.0f);
        return cl > 0.0f ? Vector2Scale(Vector2Normalize(cur), cl) : (Vector2){ 0, 0 };
    }
    if (cl < 0.08f) return Vector2Scale(Vector2Normalize(tgt), fminf(tl, cl + dt * 3.2f));
    float ca = atan2f(cur.y, cur.x), ta = atan2f(tgt.y, tgt.x), da = wrapAngle(ta - ca);
    float rate = Lerp(11.0f, 4.0f, Clamp(cl, 0, 1));                    /* rad/s: slower at pace */
    if (fabsf(da) > 0.85f && cl > 0.35f) cl -= dt * 5.5f;                 /* ease off into a turn, then push */
    else {
        ca += Clamp(da, -rate * dt, rate * dt);
        cl += Clamp(tl - cl, -dt * 4.0f, dt * 2.5f);                      /* weight on the way up, carry it on the way down */
    }
    return (Vector2){ cosf(ca) * cl, sinf(ca) * cl };
}

static GameInput readInput(float dt)
{
    GameInput in = { 0 };
    float fwd = 0, right = 0;
    int splitKeys = local2P;
    if (IsKeyDown(KEY_W) || (!splitKeys && IsKeyDown(KEY_UP))) fwd += 1;
    if (IsKeyDown(KEY_S) || (!splitKeys && IsKeyDown(KEY_DOWN))) fwd -= 1;
    if (IsKeyDown(KEY_A) || (!splitKeys && IsKeyDown(KEY_LEFT))) right -= 1;
    if (IsKeyDown(KEY_D) || (!splitKeys && IsKeyDown(KEY_RIGHT))) right += 1;
    fwd -= padAxis(GAMEPAD_AXIS_LEFT_Y);
    right += padAxis(GAMEPAD_AXIS_LEFT_X);
    float len = sqrtf(fwd * fwd + right * right);
    if (len > 1.0f) { fwd /= len; right /= len; }
    Vector2 m = camRelative(fwd, right);
    Vector2 raw = m;                                   /* the stick as pushed (aim) */
    in.sprint = IsKeyDown(KEY_LEFT_SHIFT) || (!splitKeys && IsKeyDown(KEY_RIGHT_SHIFT)) || padDown(GAMEPAD_BUTTON_RIGHT_TRIGGER_1);
    /* right stick orbits the camera, unless a kick is charging: then it bends the kick */
    {
        static float camIdle = 0;
        float rx = padAxis(GAMEPAD_AXIS_RIGHT_X), ry = padAxis(GAMEPAD_AXIS_RIGHT_Y);
        if (!splitKeys && IsKeyDown(KEY_COMMA)) rx -= 1.0f;
        if (!splitKeys && IsKeyDown(KEY_PERIOD)) rx += 1.0f;
        if (charge >= 0) {
            shotCurve = Clamp(shotCurve + rx * dt * 1.8f, -1.0f, 1.0f);
        } else {
            shotCurve = 0;
            camOrbit = Clamp(camOrbit + rx * dt * 1.4f, -1.2f, 1.2f);
            camZoom = Clamp(camZoom + ry * dt * 0.9f, 0.55f, 1.7f);
            if (IsKeyDown(KEY_Z)) { camOrbit -= dt; rx = 1; }
            if (IsKeyDown(KEY_X)) { camOrbit += dt; rx = 1; }
            camIdle = (rx != 0 || ry != 0) ? 0 : camIdle + dt;
            if (camIdle > 3.0f) { camOrbit = Lerp(camOrbit, 0, fminf(1, dt * 0.8f)); camZoom = Lerp(camZoom, 1, fminf(1, dt * 0.8f)); }
        }
    }
    if (padPressed(GAMEPAD_BUTTON_RIGHT_THUMB) || IsKeyPressed(KEY_V)) { camOrbit = 0; camZoom = 1; }
    int l2 = padDown(GAMEPAD_BUTTON_LEFT_TRIGGER_2);
    int yPress = padPressed(GAMEPAD_BUTTON_RIGHT_FACE_UP);
    GamePlayer *me = &game.players[0][game.selected_player];
    float rawLen = sqrtf(raw.x * raw.x + raw.y * raw.y);
    int aimedGoal = 0;
    float aimX = rawLen > 0.3f ? raw.x : me->facing_x, aimZ = rawLen > 0.3f ? raw.y : me->facing_z;

    /* without the ball: pickup magnetism, first touch, catching and running onto a dropping ball */
    if (!game.has_ball && game.ball_team < 0 && !game.restart_pending) {
        float bx = game.ball.x - me->x, bz = game.ball.z - me->z, bd = sqrtf(bx * bx + bz * bz);
        if (!game.ball.in_flight && game.ball.height <= 0.4f && bd < 7.0f && bd > 0.05f) {
            Vector2 toBall = { bx / bd, bz / bd };
            if (bd < 3.0f) in.pickup = 1;                               /* toe-lift when it is at your feet */
            if (rawLen < 0.2f) m = Vector2Scale(toBall, bd > 1.2f ? 1.0f : 0.5f);
            else if (Vector2DotProduct(Vector2Scale(raw, 1.0f / rawLen), toBall) > 0.6f)
                m = Vector2Scale(Vector2Normalize(Vector2Lerp(Vector2Scale(raw, 1.0f / rawLen), toBall, bd < 3.0f ? 0.9f : 0.6f)), rawLen);
        } else if (game.ball.in_flight) {
            float lx, lz, lt; catchPoint(&lx, &lz, &lt);
            float dx = lx - me->x, dz = lz - me->z, dl = sqrtf(dx * dx + dz * dz);
            if (rawLen < 0.2f && dl > 0.8f && dl < 30.0f && !(game.last_release_team == 0 && game.last_release_player == game.selected_player)) {
                m = (Vector2){ dx / dl, dz / dl };
                if (dl > 8.0f) in.sprint = 1;
            }
            float hx = game.ball.x - me->x, hz = game.ball.z - me->z;
            if (sqrtf(hx * hx + hz * hz) < 3.2f && game.ball.height > 1.0f && game.ball.height < 4.6f && (game.ball.velocity_y < 0 || game.ball.height < 2.6f))
                in.high_field = 1;                                       /* catch assist */
        }
    }
    /* acceleration / turning curve (the free taker aims with the raw stick) */
    if (mvSel != game.selected_player) { mvSel = game.selected_player; mvSmooth = (Vector2){ me->facing_x * me->movement, me->facing_z * me->movement }; sprintRamp = me->movement > 0.8f ? 1.0f : 0.0f; }
    if (game.restart_pending && game.has_ball) mvSmooth = m;
    else mvSmooth = smoothMove(mvSmooth, m, dt);
    in.move_x = mvSmooth.x; in.move_z = mvSmooth.y;
    {
        float ml = Vector2Length(mvSmooth);
        sprintRamp = Clamp(sprintRamp + ((in.sprint && ml > 0.3f) ? dt * 1.35f : -dt * 2.4f), 0, 1);
        if (in.sprint) { float k = (7.0f + 2.0f * sprintRamp) / 9.0f; in.move_x *= k; in.move_z *= k; }
    }
    /* pass-assist rings: hand pass (cyan) and, while the kick charges, the kick pass (orange) */
    assistHand = (game.has_ball && passAssistMode < 2) ? assistTarget(0, aimX, aimZ) : -1;
    assistKick = (game.has_ball && passAssistMode < 2) ? assistTarget(1, aimX, aimZ) : -1;
    if (assistKick >= 0) {      /* a stick pointed at the posts in range means a shot, not a pass */
        float gx = GAME_PITCH_LENGTH - me->x, gz = HW - me->z, gd = sqrtf(gx * gx + gz * gz);
        GamePlayer *o = &game.players[0][assistKick];
        float al = fmaxf(1e-3f, sqrtf(aimX * aimX + aimZ * aimZ));
        float cg = (gx * aimX + gz * aimZ) / (gd * al), co = ((o->x - me->x) * aimX + (o->z - me->z) * aimZ) / (al * sqrtf((o->x - me->x) * (o->x - me->x) + (o->z - me->z) * (o->z - me->z)));
        if (gd < 45.0f && cg > co) assistKick = -1;
    }
    if (assistHand >= 0) {      /* inside 15.5m pointing squarely at the posts -> fisted point over the bar */
        float gx = GAME_PITCH_LENGTH - me->x, gz = HW - me->z, gd = sqrtf(gx * gx + gz * gz);
        GamePlayer *o = &game.players[0][assistHand];
        float al = fmaxf(1e-3f, sqrtf(aimX * aimX + aimZ * aimZ));
        float cg = (gx * aimX + gz * aimZ) / (fmaxf(gd, 0.1f) * al);
        float od = sqrtf((o->x - me->x) * (o->x - me->x) + (o->z - me->z) * (o->z - me->z));
        float co = od > 0.1f ? ((o->x - me->x) * aimX + (o->z - me->z) * aimZ) / (al * od) : -1.0f;
        if (gd < 15.5f && fabsf(me->z - HW) < 12.5f && cg > 0.88f && cg > co) assistHand = -1;
    }
    if (game.restart_type == GAME_RESTART_PENALTY && game.restart_pending) assistHand = assistKick = -1;
    if (game.has_ball) {
        int altHeld = IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT);
        int ctrlHeld = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
        int l1Held = padDown(GAMEPAD_BUTTON_LEFT_TRIGGER_1);
        /* X / SPACE: hold to charge, release to kick (power = hold time) */
        if (IsKeyPressed(KEY_SPACE) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_LEFT)) { charge = 0; chargeLow = 0; }
        if (IsKeyPressed(KEY_F)) { charge = 0; chargeLow = 1; }
        if (charge >= 0) charge = fminf(1.0f, charge + dt * 1.5f);
        if (charge >= 0 && (IsKeyReleased(KEY_SPACE) || IsKeyReleased(KEY_F) || padReleased(GAMEPAD_BUTTON_RIGHT_FACE_LEFT))) {
            if (chargeLow) { in.kick_low = 1; in.kick_type = 1; }
            else { in.kick = 1; in.kick_type = (altHeld || l2) ? 2 : 0; }
            in.power = fmaxf(charge, 0.05f);
            if (assistKick >= 0 && !chargeLow && in.kick_type != 2) {      /* kick-pass assist: aim at the runner, power nudged to the distance */
                GamePlayer *o = &game.players[0][assistKick];
                float d = distTo(assistKick, me->x, me->z) + fminf(o->movement * 7.0f * 0.6f, 4.0f);
                in.pass_target = assistKick + 1; passIntent = assistKick; passIntentT = 0;
                lockReceiver = assistKick;
                /* assisted: the distance sets most of the power, a longer hold still adds a little */
                float wDist = passAssistMode == 1 ? 0.50f : 0.85f;
                in.power = Clamp(powerForDistance(d + 2.0f) * wDist + in.power * (1.0f - wDist), 0.05f, 1.0f);
            }
            in.curve = shotCurve;
            charge = -1;
        }
        if (charge >= 0 && (padPressed(GAMEPAD_BUTTON_LEFT_TRIGGER_1) || IsKeyPressed(KEY_Q))) charge = -1; /* cancel the charge */
        /* Y / G: shoot - aim at the posts, power from the distance; low and driven when close */
        if (IsKeyPressed(KEY_G) || (yPress && !l2)) {
            float d = game_distance_to_goal(0, me->x, me->z);
            aimAtGoal(me); aimedGoal = 1;
            if (d < 21.0f && fabsf(me->z - HW) < 12.0f && !game.restart_pending) { in.kick_low = 1; in.kick_type = 1; }
            else { in.kick = 1; in.kick_type = altHeld ? 2 : 0; }
            in.power = Clamp(d / 46.0f, 0.45f, 1.0f);
            in.curve = shotCurve;
            charge = -1;
        }
        /* R2 / L: power kick - full-power long kick; aimed at goal it is a two-point attempt */
        if ((IsKeyPressed(KEY_L) || padPressed(GAMEPAD_BUTTON_RIGHT_TRIGGER_2)) && !in.kick && !in.kick_low) {
            if (game_distance_to_goal(0, me->x, me->z) < 52.0f) { aimAtGoal(me); aimedGoal = 1; }
            in.kick = 1; in.kick_type = 1; in.power = 1.0f; in.curve = shotCurve; charge = -1;
        }
        in.handpass = IsKeyPressed(KEY_E) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
        if (in.handpass && assistHand >= 0) { in.pass_target = assistHand + 1; passIntent = assistHand; passIntentT = 0; lockReceiver = assistHand; }
        /* Give-and-go (1-2): Ctrl/L1 held while passing sends the passer on a forward overlap sprint. */
        if ((in.handpass || in.kick || in.kick_low) && (ctrlHeld || l1Held)) in.one_two = 1;
        /* Shielding: hold Ctrl or L2 while carrying to protect the ball from front/side tackles. */
        in.shield = !in.handpass && !in.kick && !in.kick_low && (ctrlHeld || l2);
        if (in.shield) in.sprint = 0;
        /* the engine turns the player to the move direction before the strike:
         * make that the aim (goal / raw stick), not the smoothed run */
        if (in.kick || in.kick_low || in.handpass) {
            float ml = fmaxf(Vector2Length((Vector2){ in.move_x, in.move_z }), 0.02f);
            if (aimedGoal) { in.move_x = me->facing_x * ml; in.move_z = me->facing_z * ml; }
            else if (rawLen > 0.3f) { in.move_x = raw.x / rawLen * ml; in.move_z = raw.y / rawLen * ml; }
        }
        in.solo = IsKeyPressed(KEY_R);
        in.bounce = IsKeyPressed(KEY_B) && !ctrlHeld;
        /* L2 with the ball: a tap is the free hand to the man beside him, a hold shields it. L2 + B stops dead and turns back. */
        in.stop_turn = (l2 && padPressed(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT)) || (ctrlHeld && IsKeyPressed(KEY_B));
        if (in.stop_turn) { in.shield = 0; ballL2 = -1.0f; }
        if (l2) { if (ballL2 >= 0.0f) ballL2 += dt; }
        else { in.push_off = ballL2 > 0.0f && ballL2 < 0.18f; ballL2 = 0.0f; }
        if (l2 && ballL2 >= 0.0f && ballL2 < 0.14f && !ctrlHeld) in.shield = 0;
        in.push_off = in.push_off || IsKeyPressed(KEY_I);
        if (padPressed(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT) && !in.stop_turn) {     /* B: legal one of bounce / solo */
            if (game.restart_pending) in.solo = 1;
            else if (!game.last_was_bounce) in.bounce = 1; else in.solo = 1;
        }
    } else {
        charge = -1;
        ballL2 = l2 ? -1.0f : 0.0f;
        /* L2: a tap is the tackle, a hold is the jockey. B (without the ball) is the tackle too. */
        if (l2) l2Hold += dt;
        else {
            if (l2Hold > 0.0f && l2Hold < 0.18f) in.tackle = 1;
            l2Hold = 0;
        }
        in.jockey = (l2 && l2Hold >= 0.16f) || IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
        if (in.jockey) in.sprint = 0;
        in.tackle = in.tackle || IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_K) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
        in.pickup = in.pickup || IsKeyDown(KEY_E) || IsKeyDown(KEY_SPACE) || IsKeyDown(KEY_F) || padDown(GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
        in.high_field = in.high_field || IsKeyPressed(KEY_J) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_LEFT);
        /* a high ball in a crowd: B puts a fist to it the way the stick points, A palms it down to a man in space */
        if (game.ball_team < 0 && game.ball.in_flight && game.ball.height > 1.6f) {
            if (IsKeyPressed(KEY_K) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT)) in.punch = 1;
            else if (me->jump_time > 0.0f && (IsKeyPressed(KEY_E) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_DOWN))) in.punch = 2;
        }
        /* special move: H, or L2 + Y on the pad (deliberately a two-button combo) */
        in.special = IsKeyPressed(KEY_H) || (l2 && yPress);
        if (in.special) { in.tackle = 0; in.jockey = 0; }
    }
    /* kick-out: d-pad (and 7/8/9) picks short, long or wing; U cycles how high the other team presses */
    if (game.restart_pending && game.restart_type == GAME_RESTART_KICKOUT && game.card_time <= 0.0f) {
        if (game.ball_team == 0) {
            if (padPressed(GAMEPAD_BUTTON_LEFT_FACE_LEFT) || IsKeyPressed(KEY_SEVEN)) in.kickout_plan = 1;
            if (padPressed(GAMEPAD_BUTTON_LEFT_FACE_UP) || IsKeyPressed(KEY_EIGHT)) in.kickout_plan = 2;
            if (padPressed(GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || IsKeyPressed(KEY_NINE)) in.kickout_plan = 3;
        } else {
            if (padPressed(GAMEPAD_BUTTON_LEFT_FACE_UP)) in.press_height = 3;
            if (padPressed(GAMEPAD_BUTTON_LEFT_FACE_DOWN)) in.press_height = 1;
            if (padPressed(GAMEPAD_BUTTON_LEFT_FACE_LEFT) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_RIGHT)) in.press_height = 2;
        }
    }
    if (IsKeyPressed(KEY_U)) in.press_height = (game.press_height + 1) % 3 + 1;
    if (IsKeyPressed(KEY_Y)) in.tactical_shape = (game.tactical_shape[0] + 1) % 3 + 1;
    /* late lock: keep sending the receiver until the ball leaves the hand or foot */
    if (me->action == GAME_ACT_HANDPASS || me->action == GAME_ACT_KICK) {
        if (lockReceiver >= 0) in.pass_target = lockReceiver + 1;
    } else lockReceiver = -1;
    if (charge < 0 && (IsKeyPressed(KEY_Q) || IsKeyPressed(KEY_TAB) || padPressed(GAMEPAD_BUTTON_LEFT_TRIGGER_1))) manualSwitch();
    return in;
}

static void manualSwitchTeam(int team)
{
    int cur = game.team_selected[team];
    int best = -1; float bd = 1e9f;
    for (int i = 0; i < GAME_TEAM_SIZE; i++) {
        GamePlayer *p = &game.players[team][i];
        float d;
        if (i == cur || p->off) continue;
        d = (p->x - game.ball.x) * (p->x - game.ball.x) + (p->z - game.ball.z) * (p->z - game.ball.z);
        if (d < bd) { bd = d; best = i; }
    }
    if (best >= 0) {
        game.team_selected[team] = best;
        if (team == 0) game.selected_player = best;
        if (team == 1) p2SwitchFlash = 0.7f;
    }
}

static GameInput readInputP2(float dt)
{
    GameInput in = { 0 };
    float fwd = 0, right = 0;
    if (IsKeyDown(KEY_UP)) fwd += 1.0f;
    if (IsKeyDown(KEY_DOWN)) fwd -= 1.0f;
    if (IsKeyDown(KEY_LEFT)) right -= 1.0f;
    if (IsKeyDown(KEY_RIGHT)) right += 1.0f;
    fwd -= padSlotAxis(1, GAMEPAD_AXIS_LEFT_Y);
    right += padSlotAxis(1, GAMEPAD_AXIS_LEFT_X);
    float len = sqrtf(fwd * fwd + right * right);
    if (len > 1.0f) { fwd /= len; right /= len; }
    Vector2 m = camRelative(fwd, right);
    in.sprint = IsKeyDown(KEY_RIGHT_SHIFT) || padSlotDown(1, GAMEPAD_BUTTON_RIGHT_TRIGGER_1);
    int sp = game.team_selected[1];
    GamePlayer *me = &game.players[1][sp];
    if (p2MvSel != sp) {
        p2MvSel = sp;
        p2MvSmooth = (Vector2){ me->facing_x * me->movement, me->facing_z * me->movement };
        p2SprintRamp = me->movement > 0.8f ? 1.0f : 0.0f;
    }
    p2MvSmooth = smoothMove(p2MvSmooth, m, dt);
    in.move_x = p2MvSmooth.x;
    in.move_z = p2MvSmooth.y;
    {
        float ml = Vector2Length(p2MvSmooth);
        p2SprintRamp = Clamp(p2SprintRamp + ((in.sprint && ml > 0.3f) ? dt * 1.35f : -dt * 2.4f), 0, 1);
        if (in.sprint) { float k = (7.0f + 2.0f * p2SprintRamp) / 9.0f; in.move_x *= k; in.move_z *= k; }
    }
    int hasBall = (game.ball_team == 1 && game.ball_player == sp);
    int l2 = padSlotDown(1, GAMEPAD_BUTTON_LEFT_TRIGGER_2);
    if (hasBall) {
        if (IsKeyPressed(KEY_SLASH) || IsKeyPressed(KEY_KP_0) || padSlotPressed(1, GAMEPAD_BUTTON_RIGHT_FACE_LEFT)) { p2Charge = 0; p2ChargeLow = 0; }
        if (p2Charge >= 0) p2Charge = fminf(1.0f, p2Charge + dt * 1.5f);
        if (p2Charge >= 0 && (IsKeyReleased(KEY_SLASH) || IsKeyReleased(KEY_KP_0) || padSlotReleased(1, GAMEPAD_BUTTON_RIGHT_FACE_LEFT))) {
            if (p2ChargeLow) in.kick_low = 1; else in.kick = 1;
            in.power = fmaxf(p2Charge, 0.05f);
            p2Charge = -1.0f;
        }
        if (IsKeyPressed(KEY_PERIOD) || (padSlotPressed(1, GAMEPAD_BUTTON_RIGHT_FACE_UP) && !l2)) {
            float gx = 0.0f - me->x, gz = HW - me->z;
            float d = sqrtf(gx * gx + gz * gz);
            float gl = fmaxf(d, 0.01f);
            in.move_x = gx / gl; in.move_z = gz / gl;
            if (d < 21.0f && fabsf(me->z - HW) < 12.0f && !game.restart_pending) in.kick_low = 1; else in.kick = 1;
            in.power = Clamp(d / 46.0f, 0.45f, 1.0f);
            p2Charge = -1.0f;
        }
        if (padSlotPressed(1, GAMEPAD_BUTTON_RIGHT_TRIGGER_2) && !in.kick && !in.kick_low) {
            in.kick = 1; in.power = 1.0f; p2Charge = -1.0f;
        }
        in.handpass = IsKeyPressed(KEY_COMMA) || padSlotPressed(1, GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
        in.stop_turn = (l2 && padSlotPressed(1, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT)) || (IsKeyDown(KEY_RIGHT_CONTROL) && IsKeyPressed(KEY_APOSTROPHE));
        if (in.stop_turn) p2BallL2 = -1.0f;
        if (l2) { if (p2BallL2 >= 0.0f) p2BallL2 += dt; }
        else { in.push_off = p2BallL2 > 0.0f && p2BallL2 < 0.18f; p2BallL2 = 0.0f; }
        in.push_off = in.push_off || IsKeyPressed(KEY_RIGHT_ALT);
        if (!in.stop_turn && (IsKeyPressed(KEY_APOSTROPHE) || padSlotPressed(1, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT))) {
            if (!game.last_was_bounce) in.bounce = 1; else in.solo = 1;
        }
    } else {
        p2Charge = -1.0f;
        p2BallL2 = l2 ? -1.0f : 0.0f;
        if (l2) p2L2Hold += dt;
        else { if (p2L2Hold > 0.0f && p2L2Hold < 0.18f) in.tackle = 1; p2L2Hold = 0.0f; }
        in.jockey = (l2 && p2L2Hold >= 0.16f) || IsKeyDown(KEY_RIGHT_CONTROL);
        if (in.jockey) in.sprint = 0;
        in.tackle = in.tackle || IsKeyPressed(KEY_SLASH) || IsKeyPressed(KEY_APOSTROPHE) ||
                    padSlotPressed(1, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
        in.pickup = IsKeyDown(KEY_COMMA) || IsKeyDown(KEY_SLASH) || padSlotDown(1, GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
        in.high_field = IsKeyPressed(KEY_SEMICOLON) || padSlotPressed(1, GAMEPAD_BUTTON_RIGHT_FACE_LEFT);
        if (game.ball_team < 0 && game.ball.in_flight && game.ball.height > 1.6f) {
            if (IsKeyPressed(KEY_APOSTROPHE) || padSlotPressed(1, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT)) in.punch = 1;
            else if (me->jump_time > 0.0f && (IsKeyPressed(KEY_COMMA) || padSlotPressed(1, GAMEPAD_BUTTON_RIGHT_FACE_DOWN))) in.punch = 2;
        }
    }
    if (p2Charge < 0 && (IsKeyPressed(KEY_O) || IsKeyPressed(KEY_BACKSLASH) || padSlotPressed(1, GAMEPAD_BUTTON_LEFT_TRIGGER_1)))
        manualSwitchTeam(1);
    return in;
}

static uint16_t readOnlineLocalInputMask(int *outSwitch)
{
    GameInput in = { 0 };
    float fwd = 0.0f, right = 0.0f;
    if (IsKeyDown(KEY_W) || IsKeyDown(KEY_UP)) fwd += 1.0f;
    if (IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN)) fwd -= 1.0f;
    if (IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT)) right -= 1.0f;
    if (IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) right += 1.0f;
    fwd -= padAxis(GAMEPAD_AXIS_LEFT_Y);
    right += padAxis(GAMEPAD_AXIS_LEFT_X);
    in.move_x = Clamp(right, -1.0f, 1.0f);
    in.move_z = Clamp(-fwd, -1.0f, 1.0f);
    in.sprint = IsKeyDown(KEY_LEFT_SHIFT) || padDown(GAMEPAD_BUTTON_RIGHT_TRIGGER_1);
    in.jockey = IsKeyDown(KEY_LEFT_CONTROL) || padDown(GAMEPAD_BUTTON_LEFT_TRIGGER_2);
    in.kick = IsKeyDown(KEY_SPACE) || IsKeyDown(KEY_G) ||
              padDown(GAMEPAD_BUTTON_RIGHT_FACE_LEFT) || padDown(GAMEPAD_BUTTON_RIGHT_FACE_UP);
    in.kick_low = IsKeyDown(KEY_F);
    int kickLong = IsKeyDown(KEY_L) || padDown(GAMEPAD_BUTTON_RIGHT_TRIGGER_2);
    in.handpass = IsKeyDown(KEY_E) || padDown(GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
    in.solo = IsKeyDown(KEY_R) || IsKeyDown(KEY_B) || padDown(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
    in.tackle = in.solo || IsKeyDown(KEY_K);
    in.pickup = in.handpass || IsKeyDown(KEY_SPACE);
    in.high_field = IsKeyDown(KEY_J) || padDown(GAMEPAD_BUTTON_RIGHT_FACE_LEFT);
    int swBtn = IsKeyPressed(KEY_Q) || IsKeyPressed(KEY_TAB) || padPressed(GAMEPAD_BUTTON_LEFT_TRIGGER_1);
    if (outSwitch) *outSwitch = swBtn;
    return gaa_net_pack_fields(in.move_x, in.move_z, in.sprint, in.handpass, in.kick || kickLong,
                               in.kick_low, kickLong, in.solo, in.pickup, in.tackle,
                               in.jockey, swBtn, in.high_field, 0);
}

static void unpackOnlineMask(uint16_t bits, int team, GameInput *outIn, int *outSwitch)
{
    memset(outIn, 0, sizeof *outIn);
    int kickLong = 0;
    gaa_net_unpack_fields(bits, &outIn->move_x, &outIn->move_z, &outIn->power,
                          &outIn->sprint, &outIn->handpass, &outIn->kick, &outIn->kick_low,
                          &kickLong, &outIn->solo, &outIn->pickup, &outIn->tackle,
                          &outIn->jockey, outSwitch, &outIn->high_field, &outIn->special);
    if (kickLong) outIn->kick = 1;
    {
        const int me = team == 0 ? game.selected_player : game.team_selected[1];
        const int has = game.ball_team == team && game.ball_player == me;
        if (has && outIn->jockey && outIn->solo) { outIn->stop_turn = 1; outIn->solo = 0; }        /* L2 + B */
        else if (has && outIn->tackle && !outIn->solo) outIn->push_off = 1;      /* K: B sends both bits */
        if (!has && game.ball_team < 0 && game.ball.in_flight && game.ball.height > 1.6f) {
            if (outIn->tackle) outIn->punch = 1;
            else if (outIn->pickup && game.players[team][me].jump_time > 0.0f) outIn->punch = 2;
        }
    }
    if (outIn->solo && !game.last_was_bounce) { outIn->bounce = 1; outIn->solo = 0; }
}

/* Demo / attract-mode brain for the home player (also used for screenshots). */
static GameInput demoInput(void)
{
    GameInput in = { 0 };
    GamePlayer *p = &game.players[0][game.selected_player];
    if (game.has_ball) {
        float d = game_distance_to_goal(0, p->x, p->z);
        if (game.restart_pending) {
            if (game.restart_time > 1.0f) { in.kick = 1; in.power = 0.8f; in.move_x = 1; }
            return in;
        }
        in.move_x = 1.0f; in.move_z = (HW - p->z) * 0.03f; in.sprint = 1;
        if (d < 34.0f && fabsf(p->z - HW) < 18.0f) { aimAtGoal(p); in.kick = 1; in.power = Clamp(d / 46.0f, 0.5f, 0.9f); }
        else {
            float press = 1e9f;
            for (int i = 0; i < GAME_TEAM_SIZE; i++) {
                float dx = game.players[1][i].x - p->x, dz = game.players[1][i].z - p->z;
                press = fminf(press, sqrtf(dx * dx + dz * dz));
            }
            if (press < 3.0f && GetRandomValue(0, 100) < 8) in.handpass = 1;
        }
    } else {
        float dx = game.ball.x - p->x, dz = game.ball.z - p->z;
        float l = sqrtf(dx * dx + dz * dz);
        if (l > 1.0f) { in.move_x = dx / l; in.move_z = dz / l; in.sprint = l > 6; }
        in.pickup = 1;
        in.tackle = l < 2.0f && game.ball_team == 1 && GetRandomValue(0, 100) < 5;
        in.high_field = game.ball.in_flight && game.ball.velocity_y < 0.0f && game.ball.height > 1.6f && game.ball.height < 3.8f && l < 2.5f;
        if (l > 15.0f && GetRandomValue(0, 100) < 3) game_select_nearest_player(&game);
    }
    return in;
}

/* Holding B still toe-taps on step 4. The T helper is game.solo_rhythm,
 * off until you turn it on, and the rules engine does that one. */
static void applyAssist(GameInput *in)
{
    GamePlayer *p = &game.players[0][game.selected_player];
    int held = IsKeyDown(KEY_B) || padDown(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
    if (game.solo_rhythm || !held || !game.has_ball || game.restart_pending || p->action != GAME_ACT_NONE) return;
    if ((in->move_x != 0 || in->move_z != 0) && game_solo_rhythm_due(&game) && !in->kick && !in->kick_low && !in->handpass) {
        if (!game.last_was_bounce) in->bounce = 1; else in->solo = 1;
    }
}

/* ---- camera ---------------------------------------------------------------- */
static Vector3 camFocus;
static int camOverride = 0;       /* 1 stadium orbit, 2 referee close-up, 3 fixed motion-test side */
static Vector3 camMotionFixed;
static int camMotionDetail; /* scripted fixed-world close pass only */
static int camHardSnap = 0;       /* motion test: jump the camera instead of flying through the stand */
static int camSide = 0;            /* motion test: side-on, so the feet can be judged against the lines */
static float camOverrideT = 0;

/* v3.2 framing: how wide the shot should be (0 tight .. 1 wide) and where play is.
 * Follows the carrier of either team, leads a ball in the air toward where it
 * will land, widens for long kicks, kick-outs and restarts, tightens for
 * close contests (as the original prototype camera did, plus spread). */
static float camOpen = 0.3f;
static Vector3 camFocusVel;
static float framingTarget(Vector3 *focus)
{
    float open = 0.22f;
    Vector3 b = W(game.ball.x, 0, game.ball.z), f = b;
    if (game.ball_team >= 0 && game.ball_player >= 0) {
        GamePlayer *c = &game.players[game.ball_team][game.ball_player];
        f = W(c->x + c->facing_x * c->movement * 4.0f, 0, c->z + c->facing_z * c->movement * 3.0f);
        open += c->movement > 0.9f ? 0.08f : 0.0f;
    } else if (game.ball.in_flight) {
        float lx, lz; landingPoint(&lx, &lz, NULL);
        Vector3 l = W(lx, 0, lz);
        float fd = Vector3Distance(b, l);
        f = Vector3Lerp(b, l, 0.45f);
        open += Clamp((fd - 10.0f) / 45.0f, 0, 1) * 0.75f + Clamp(game.ball.height / 25.0f, 0, 0.3f);
    }
    /* spread of the nearest players around play */
    float near[4] = { 1e9f, 1e9f, 1e9f, 1e9f };
    for (int t = 0; t < 2; t++) for (int i = 0; i < GAME_TEAM_SIZE; i++) {
        GamePlayer *p = &game.players[t][i];
        if (p->off || (t == game.ball_team && i == game.ball_player)) continue;
        float d = Vector3Distance(W(p->x, 0, p->z), f);
        for (int k = 0; k < 4; k++) if (d < near[k]) { for (int j = 3; j > k; j--) near[j] = near[j - 1]; near[k] = d; break; }
    }
    float spread = (near[0] + near[1] + near[2] + near[3]) * 0.25f;
    open += Clamp((spread - 5.0f) / 25.0f, 0, 0.3f);
    if (game.restart_pending) {
        if (game.restart_type == GAME_RESTART_KICKOUT) open = fmaxf(open, 0.85f);
        else if (game.restart_type == GAME_RESTART_PENALTY) open = fminf(open, 0.3f);
        else open = fmaxf(open, 0.5f);
    }
    if (game.kickout_in_progress || game.from_kickout) open = fmaxf(open, 0.8f);
    /* keep your player in the picture when he is close to play */
    GamePlayer *h = &game.players[0][game.selected_player];
    Vector3 hp = W(h->x, 0, h->z);
    float hd = Vector3Distance(hp, f);
    if (hd < 28.0f) { f = Vector3Lerp(f, hp, 0.15f); open += Clamp((hd - 10.0f) / 60.0f, 0, 0.2f); }
    *focus = f;
    return Clamp(open, 0, 1);
}
static Vector3 smoothDamp3(Vector3 cur, Vector3 tgt, Vector3 *vel, float smoothTime, float dt)
{
    float omega = 2.0f / smoothTime, x = omega * dt, e = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
    Vector3 ch = Vector3Subtract(cur, tgt);
    Vector3 tmp = Vector3Scale(Vector3Add(*vel, Vector3Scale(ch, omega)), dt);
    *vel = Vector3Scale(Vector3Subtract(*vel, Vector3Scale(tmp, omega)), e);
    return Vector3Add(tgt, Vector3Scale(Vector3Add(ch, tmp), e));
}

static int camHands;   /* tight shot on the carrier's hands */
static int camJogCloseup; /* scripted motion test only */
static int camGripReview; /* opposite side of the carrier, scripted review only */
/* ---- broadcast director (#695) -------------------------------------------------
 * Television cuts on the event, not on the clock: a goal from behind the posts, a
 * card beside the referee, a high catch tight on the player who won it. The decision
 * table lives in shared/sports_core/broadcast_director.c with its own tests; this is
 * the camera and the wiring. See shared/sports_core/BROADCAST.md. */
static BcDirector director;
static int directorOn;            /* F8; on by default for a demo match */
static int directorLock;          /* a capture script owns the camera */
static BcShot directorShot = BC_SHOT_PLAY;

static int directorAllowCut(void)
{
    return directorOn && !training && !replayActive && !onlineActive && !directorLock;
}

/* The mapping from the gaelic football vocabulary onto the shared neutral one. Where
 * each event lands is a per-sport decision - a two-pointer from outside the arc earns
 * the goal shot, a kick-out earns the set-piece shot - and the policy that reacts to
 * the mapping lives in shared/sports_core with its own tests. */
static BcEventKind directorKind(GameEvent ev)
{
    switch (ev) {
    case GAME_EVENT_GOAL:            return BC_EVENT_GOAL;
    case GAME_EVENT_TWO_POINT:       return BC_EVENT_GOAL;   /* outside the arc: the score that changes the game */
    case GAME_EVENT_POINT:           return BC_EVENT_SCORE;
    case GAME_EVENT_WIDE:
    case GAME_EVENT_POST_HIT:        return BC_EVENT_WIDE;
    case GAME_EVENT_KEEPER_SAVE:
    case GAME_EVENT_PENALTY_SAVED:   return BC_EVENT_SAVE;
    case GAME_EVENT_YELLOW_CARD:
    case GAME_EVENT_BLACK_CARD:
    case GAME_EVENT_RED_CARD:
    case GAME_EVENT_SECOND_YELLOW:
    case GAME_EVENT_BLACK_PENALTY:   return BC_EVENT_CARD;
    case GAME_EVENT_FREE:
    case GAME_EVENT_FOUL_TACKLE:
    case GAME_EVENT_SIDELINE:
    case GAME_EVENT_FORTY_FIVE:
    case GAME_EVENT_KICKOUT:
    case GAME_EVENT_SHORT_KICKOUT:
    case GAME_EVENT_KICKOUT_SHORT:
    case GAME_EVENT_KICKOUT_TOUCHED:
    case GAME_EVENT_PENALTY:
    case GAME_EVENT_THROW_IN:
    case GAME_EVENT_SQUARE_BALL:
    case GAME_EVENT_HAND_GOAL:
    case GAME_EVENT_GROUND_HAND:
    case GAME_EVENT_PUSHED:
    case GAME_EVENT_OVERHELD:
    case GAME_EVENT_MARK_EXPIRED:
    case GAME_EVENT_TACKLE_BEHIND:
    case GAME_EVENT_TACKLE_SHOULDER:
    case GAME_EVENT_FOUR_STEPS:
    case GAME_EVENT_ILLEGAL_BOUNCE:
    case GAME_EVENT_ADVANTAGE_CALLBACK:
    case GAME_EVENT_DISSENT:         return BC_EVENT_SET_PIECE;
    case GAME_EVENT_TOO_CLOSE:       return BC_EVENT_SET_PIECE;
    case GAME_EVENT_HIGH_FIELD:
    case GAME_EVENT_ADVANCED_MARK:
    case GAME_EVENT_KICKOUT_MARK:
    case GAME_EVENT_BREAKING_BALL:
    case GAME_EVENT_TACKLE:          return BC_EVENT_CONTEST;
    default:                         return BC_EVENT_NONE;
    }
}

/* Offer an event to the director now and log what it decided. A refusal is logged
 * too: "the director chose not to cut" is a decision, not an absence. */
static void directorEvent(GameEvent ev)
{
    BcEventKind kind = directorKind(ev);
    if (kind == BC_EVENT_NONE) return;
    BcShot was = director.shot;
    bc_director_update(&director, kind, 0.0f, directorAllowCut());
    directorShot = director.shot;
    if (director.shot != was)
        TraceLog(LOG_INFO, "DIRECTOR cut shot=%s event=%s hold=%.1f cuts=%u",
                 bc_shot_name(director.shot), bc_event_name(kind), director.holdGiven, director.cuts);
    else
        TraceLog(LOG_INFO, "DIRECTOR keep shot=%s event=%s refused=%u",
                 bc_shot_name(director.shot), bc_event_name(kind), director.refused);
}

/* Where each shot the director can choose puts the camera. The pitch is 140 x 85,
 * the goal mouth is 6.5 m, and the placements are tuned so the mouth subtends its
 * angle at the lens that frames it: six metres behind the line and 4.2 m up holds the
 * goal and the ball in one 48 degree frame. Every cut is a hard cut - a cut that
 * eases in is a pan. */
static int directorCamera(Vector3 *pos, Vector3 *target, float *fovy)
{
    if (directorShot == BC_SHOT_PLAY) return 0;
    Vector3 b = W(game.ball.x, fmaxf(game.ball.height, 0.4f), game.ball.z);
    *fovy = 40.0f;
    switch (directorShot) {
    case BC_SHOT_WIDE:
        /* High and side-on: the shape of the passage, not the ball. */
        *pos = (Vector3){ b.x * 0.55f, 13.0f, b.z + 22.0f };
        *target = (Vector3){ b.x, 1.2f, b.z };
        *fovy = 46.0f;
        return 1;
    case BC_SHOT_CLOSE: {
        /* Tight on whoever won it. Framing the ball alone is a shot of grass; the
           nearest player within twenty metres is the subject, and when nobody is
           there the ball is - a camera that invents a subject is worse than one that
           admits there is none. */
        GamePlayer *nearest = NULL;
        float best = 20.0f * 20.0f;
        for (int t = 0; t < 2; ++t)
            for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
                GamePlayer *p = &game.players[t][i];
                float dx = p->x - game.ball.x, dz = p->z - game.ball.z;
                float d2 = dx * dx + dz * dz;
                if (d2 < best) { best = d2; nearest = p; }
            }
        if (nearest) {
            Vector3 chest = W(nearest->x, 1.15f, nearest->z);
            *pos = (Vector3){ chest.x + 1.7f, 1.85f, chest.z + 2.9f };
            *target = chest;
            *fovy = 34.0f;
        } else {
            *pos = (Vector3){ b.x + 1.2f, 1.5f, b.z + 2.6f };
            *target = b;
        }
        return 1;
    }
    case BC_SHOT_GOAL_LINE: {
        /* The low reverse: just behind the goal line at 1.9 m, looking up the pitch
           at the play - the goal is behind this camera, so a shot and a save are read
           from how the players stand, not from the posts. */
        float s = b.x >= 0.0f ? 1.0f : -1.0f;
        *pos = (Vector3){ s * (HL + 1.5f), 1.9f, b.z + 7.5f };
        *target = (Vector3){ b.x, 1.0f, b.z };
        *fovy = 40.0f;
        return 1;
    }
    case BC_SHOT_BEHIND_GOAL: {
        /* Behind the posts, looking through the goal at the ball. */
        float s = b.x >= 0.0f ? 1.0f : -1.0f;
        *pos = (Vector3){ s * (HL + 6.0f), 4.2f, b.z * 0.3f };
        *target = (Vector3){ b.x, 1.0f, b.z };
        *fovy = 48.0f;
        return 1;
    }
    case BC_SHOT_REFEREE: {
        /* Beside the referee, on the player they are talking to. */
        Vector3 r = W(game.referee.x, 1.3f, game.referee.z);
        if (game.card_team >= 0 && game.card_player >= 0)
            r = Vector3Lerp(r, W(game.players[game.card_team][game.card_player].x, 1.3f,
                                 game.players[game.card_team][game.card_player].z), 0.5f);
        *pos = (Vector3){ r.x + 1.7f, 2.3f, r.z + 4.8f };
        *target = r;
        *fovy = 34.0f;
        return 1;
    }
    default:
        return 0;
    }
}

/* ---- #1031/#1033 spectator context camera (AI-vs-AI demo only) ------------- */
static TcsCamState specCam;
static int specCamPref = TCS_PREF_AUTO;   /* auto/broadcast/tactical/close action (C key) */
static TcsCard specCard;                    /* #695 lower-third score card */
static int specPrevGoals[2], specPrevPoints[2];
static int specCardReady;

static TcsCloseUp specClose = { .team = -1 };
static void updateSpectatorCamera(float dt)
{
    /* #695: raise/step the lower-third score card from sim score data. */
    if (!specCardReady) {
        tcs_card_init(&specCard);
        specPrevGoals[0] = game.team_goals[0]; specPrevGoals[1] = game.team_goals[1];
        specPrevPoints[0] = game.team_points[0]; specPrevPoints[1] = game.team_points[1];
        specCardReady = 1;
    } else {
        tcs_card_on_scores(&specCard, specPrevGoals, specPrevPoints,
                           game.team_goals, game.team_points,
                           game_team_name(game.home_team), game_team_name(game.away_team));
        specPrevGoals[0] = game.team_goals[0]; specPrevGoals[1] = game.team_goals[1];
        specPrevPoints[0] = game.team_points[0]; specPrevPoints[1] = game.team_points[1];
    }
    tcs_card_step(&specCard, dt);
    if (!specCam.inited) {
        /* One-shot seed on entry (before anything of this mode is drawn): clamp the
           current pose into the safe spectator box so the damped integrator starts
           inside it; every later frame is eased by tcs_step_camera with no snaps. */
        specCam.pos = (TcsVec3){ tm_clampf(cam.position.x, -48.0f, 48.0f),
                                 tm_clampf(cam.position.y, 22.0f, 26.0f),
                                 tm_clampf(cam.position.z, 34.0f, 41.0f) };
        specCam.tgt = (TcsVec3){ tm_clampf(cam.target.x, -68.0f, 68.0f),
                                 tm_clampf(cam.target.y, 0.9f, 3.5f),
                                 tm_clampf(cam.target.z, -37.5f, 38.0f) };
        specCam.softFovy = cam.fovy > 5.0f ? cam.fovy : 40.0f;
        specCam.fovy = specCam.softFovy;
        specCam.mode = TCS_BROADCAST_FOLLOW;
        specCam.modeAge = 0.0f;
        specCam.inited = 1;
    }
    tcs_step_camera(&specCam, &game, specCamPref, dt);
    cam.position = (Vector3){ specCam.pos.x, specCam.pos.y, specCam.pos.z };
    cam.target = (Vector3){ specCam.tgt.x, specCam.tgt.y, specCam.tgt.z };
    cam.fovy = specCam.fovy;
    /* The gantry goes on following the play underneath, so coming back is a plain cut. */
    if (specCamPref == TCS_PREF_AUTO && tcs_close_step(&specClose, &game, dt)) {
        cam.position = (Vector3){ specClose.pos.x, specClose.pos.y, specClose.pos.z };
        cam.target = (Vector3){ specClose.tgt.x, specClose.tgt.y, specClose.tgt.z };
        cam.fovy = specClose.fovy;
    }
}

/* Playing with the broadcast view: the television gantry, with a lens wide enough to pick a pass. */
static TcsCamState playCam;
static TcsPlayLens playLens;
static int playCamLive(void)
{
    return camMode == 0 && !demo && !training && !benchMode && !shotsScriptMode && !camOverride && !camSide;
}
static void updatePlayCamera(float dt)
{
    const GamePlayer *h = &game.players[0][game.selected_player];
    TcsVec3 you = tcs_world_of(h->x, 1.0f, h->z);
    Vector3 off;
    tcs_step_camera(&playCam, &game, TCS_PREF_AUTO, dt);
    cam.fovy = tcs_play_lens(&playLens, &playCam, &game, you, charge >= 0.0f, camZoom, dt);
    cam.target = (Vector3){ playCam.tgt.x, playCam.tgt.y, playCam.tgt.z };
    off = (Vector3){ playCam.pos.x - playCam.tgt.x, playCam.pos.y - playCam.tgt.y, playCam.pos.z - playCam.tgt.z };
    cam.position = Vector3Add(cam.target, Vector3RotateByAxisAngle(off, (Vector3){ 0, 1, 0 }, camOrbit));
    cam.position.x = Clamp(cam.position.x, -66.0f, 66.0f);      /* right stick: round towards an end, never into it */
}

static void updateCamera(float dt)
{
    Vector3 b = W(game.ball.x, 0, game.ball.z);
    if (camJogCloseup) {
        GamePlayer *p = &game.players[0][game.selected_player];
        Vector3 target = W(p->x, 1.05f, p->z);
        cam.position = Vector3Add(target, (Vector3){.35f, .22f, 3.65f});
        cam.target = target; cam.fovy = 29;
        return;
    }
    if (camHands && game.ball_team >= 0 && game.ball_player >= 0) {
        GamePlayer *c = &game.players[game.ball_team][game.ball_player];
        float yaw = yawOf(c->facing_x, c->facing_z);
        Vector3 f = { sinf(yaw), 0, cosf(yaw) }, right = { f.z, 0, -f.x };
        Vector3 chest = W(c->x, 0.98f, c->z);
        cam.position = Vector3Add(chest, Vector3Add(Vector3Scale(right, camGripReview ? -1.35f : 1.35f), Vector3Scale(f, 1.15f)));
        cam.position.y += 0.05f;
        cam.target = Vector3Add(chest, Vector3Scale(f, 0.12f));
        cam.fovy = 36;
        return;
    }
    if (replayActive) {
        Vector3 bPos = W(game.ball.x, fmaxf(game.ball.height, 0.4f), game.ball.z);
        int cut = (int)(replayClock / 1.8f) % 3;
        Vector3 rp;
        float fovy = 34.0f;
        if (cut == 0) {
            float side = bPos.x >= 0.0f ? 1.0f : -1.0f;
            rp = (Vector3){ bPos.x - side * 12.0f, 3.8f + game.ball.height * 0.25f, bPos.z + 11.5f };
            fovy = 34.0f;
        } else if (cut == 1) {
            float ang = 0.45f + replayClock * 0.45f;
            rp = (Vector3){ bPos.x + sinf(ang) * 9.5f, 4.2f, bPos.z + cosf(ang) * 9.5f };
            fovy = 30.0f;
        } else {
            rp = (Vector3){ bPos.x * 0.85f, 15.5f, bPos.z - 21.0f };
            fovy = 36.0f;
        }
        cam.position = Vector3Lerp(cam.position, rp, fminf(1.0f, dt * 8.0f));
        cam.target = Vector3Lerp(cam.target, (Vector3){ bPos.x, 0.8f + game.ball.height * 0.35f, bPos.z }, fminf(1.0f, dt * 10.0f));
        cam.fovy = fovy;
        return;
    }
    if (spectatorMatchMode()) {
        updateSpectatorCamera(dt);
        return;
    }
    {
        Vector3 dpos, dtgt;
        float dfovy;
        if (!replayActive && !spectatorMatchMode() && directorCamera(&dpos, &dtgt, &dfovy)) {
            cam.position = dpos;
            cam.target = dtgt;
            cam.fovy = dfovy;
            return;
        }
    }
    if (playCamLive()) {
        updatePlayCamera(dt);
        return;
    }
    playCam.inited = playLens.inited = 0;       /* coming back to it later is a cut, not a flight */
    GamePlayer *h = &game.players[0][game.selected_player];
    Vector3 hp = W(h->x, 0, h->z);
    Vector3 focus;
    float openT = framingTarget(&focus);
    if (camMode == 2 || camMode == 5) focus = Vector3Lerp(b, hp, 0.8f);
    if (camMode == 3) focus = b;
    camOpen += (openT - camOpen) * fminf(1.0f, dt * (openT > camOpen ? 1.6f : 0.9f));
    if (dt > 0.0f) camFocus = smoothDamp3(camFocus, focus, &camFocusVel, game.ball.in_flight ? 0.45f : 0.6f, dt);
    float o = camOpen;
    Vector3 pos, tgt = camFocus;
    float snap = camHardSnap ? 1.0f : dt * 4.0f;
    cam.fovy = 40;
    camOverrideT += dt;
    if (camSide) {
        pos = (Vector3){ hp.x, 1.25f, hp.z + 6.4f };
        tgt = (Vector3){ hp.x, 0.85f, hp.z };
        cam.fovy = 30; snap = 1.0f;
    } else if (camOverride == 1) {
        float a = 0.35f + camOverrideT * 0.12f;
        pos = (Vector3){ sinf(a) * 150.0f, 62.0f, cosf(a) * 120.0f }; tgt = (Vector3){ 0, 4, 0 }; cam.fovy = 50; snap = 1.0f;
    } else if (camOverride == 3) {
        /* Fixed world-space camera for the scripted jog comparison only. */
        tgt = camMotionFixed;
        pos = Vector3Add(tgt, camMotionDetail == 2 ? (Vector3){ 0, .20f, 5.0f } : camMotionDetail ? (Vector3){ 0, .5f, 8.0f } : (Vector3){ 0, 1.4f, 18.0f });
        cam.fovy = camMotionDetail == 2 ? 23 : camMotionDetail ? 30 : 38; snap = 1.0f;
    } else if (camOverride == 2) {
        Vector3 r = W(game.referee.x, 0, game.referee.z);
        Vector3 ob = r;
        if (game.card_team >= 0 && game.card_player >= 0) ob = W(game.players[game.card_team][game.card_player].x, 0, game.players[game.card_team][game.card_player].z);
        Vector3 mid = Vector3Lerp(r, ob, 0.5f);
        pos = (Vector3){ mid.x + 2.5f, 2.6f, mid.z + 7.5f }; tgt = (Vector3){ mid.x, 1.3f, mid.z }; cam.fovy = 38; snap = 1.0f;
    } else {
        switch (camMode) {
        case 0:   /* broadcast: dynamic zoom - close for contests, wide for long kicks / kick-outs */
            pos = (Vector3){ camFocus.x, 9.0f + 18.0f * o, camFocus.z * 0.35f + 22.0f + 36.0f * o };
            tgt.z = camFocus.z * 0.6f; tgt.y = 0.5f + game.ball.height * o * 0.15f; cam.fovy = 38.0f + 8.0f * o; break;
        case 1:   /* TV close */
            pos = (Vector3){ camFocus.x, 4.0f + 7.0f * o, camFocus.z + 9.0f + 14.0f * o }; tgt.y = 1.0f; cam.fovy = 36.0f + 6.0f * o; break;
        case 5: pos = (Vector3){ hp.x + 1.5f, 1.9f, hp.z + 5.2f }; tgt = (Vector3){ hp.x, 1.0f, hp.z }; cam.fovy = 38; break;
        case 2: pos = (Vector3){ hp.x - 8.0f, 3.6f, hp.z }; tgt = (Vector3){ hp.x + 6.0f, 1.2f, hp.z }; break;
        case 3: { float s = b.x > 0 ? 1.0f : -1.0f; pos = (Vector3){ s * (HL + 9.0f), 4.5f, 0.0f }; tgt = (Vector3){ b.x, 1.2f, b.z * 0.8f }; cam.fovy = 45; } break;
        default: pos = (Vector3){ camFocus.x, 55.0f + 30.0f * o, camFocus.z + 22.0f }; cam.fovy = 45; break;
        }
        /* right stick orbit / zoom around the look-at point */
        Vector3 off = Vector3Subtract(pos, tgt);
        if (camMode != 2 && camMode != 3) off = Vector3RotateByAxisAngle(off, (Vector3){ 0, 1, 0 }, camOrbit);
        pos = Vector3Add(tgt, Vector3Scale(off, camZoom));
    }
    cam.position = Vector3Lerp(cam.position, pos, fminf(1.0f, snap));
    cam.target = tgt;
}

/* Broadcast shot list for the 20 s attract demo. */
static const char *introCamera(float t, float dt)
{
    Vector3 b = W(game.ball.x, 0, game.ball.z);
    camFocus = Vector3Lerp(camFocus, b, fminf(1.0f, dt * 2.5f));
    if (t < 5.0f) {                       /* sweeping aerial of the bowl */
        float a = -0.9f + t * 0.16f;
        cam.position = (Vector3){ sinf(a) * 165.0f, 70.0f - t * 4.0f, cosf(a) * 130.0f };
        cam.target = (Vector3){ 0, 6, -8 }; cam.fovy = 48;
        return "AERIAL";
    } else if (t < 9.0f) {                /* main broadcast camera */
        cam.position = Vector3Lerp(cam.position, (Vector3){ camFocus.x, 15.0f, camFocus.z * 0.35f + 30.0f }, t < 5.05f ? 1.0f : fminf(1.0f, dt * 3));
        cam.target = (Vector3){ camFocus.x, 0, camFocus.z * 0.6f }; cam.fovy = 40;
        return "BROADCAST";
    } else if (t < 13.0f) {               /* low behind-the-goal at the Hill end */
        cam.position = (Vector3){ HL + 10.0f, 3.2f, 6.0f - (t - 9.0f) * 2.0f };
        cam.target = (Vector3){ b.x * 0.6f + 10, 1.5f, b.z * 0.7f }; cam.fovy = 44;
        return "HILL 16 END";
    } else if (t < 16.5f) {               /* tight tracking on the ball */
        cam.position = Vector3Lerp(cam.position, (Vector3){ camFocus.x - 3, 3.0f, camFocus.z + 9.0f }, t < 13.05f ? 1.0f : fminf(1.0f, dt * 3));
        cam.target = (Vector3){ camFocus.x, 1.1f, camFocus.z }; cam.fovy = 34;
        return "TRACKING";
    }
    float a = (t - 16.5f) * 0.25f;        /* rising crane over the far stand */
    cam.position = (Vector3){ -40.0f + (t - 16.5f) * 12.0f, 9.0f + (t - 16.5f) * 9.0f, 52.0f - a * 20 };
    cam.target = (Vector3){ 0, 10, -60 }; cam.fovy = 52;
    return "CRANE";
}

/* ---- HUD --------------------------------------------------------------------- */
static void drawCardIcon(int x, int y, int c, float s)
{
    DrawRectangle(x, y, (int)(10 * s), (int)(14 * s), cardColor(c));
    DrawRectangleLines(x, y, (int)(10 * s), (int)(14 * s), (Color){ 255, 255, 255, 120 });
}

static void drawTeamDiscipline(int team, int x, int y)
{
    int cx = x;
    for (int c = GAME_CARD_YELLOW; c <= GAME_CARD_RED; c++)
        for (int k = 0; k < game.cards_given[team][c] && k < 4; k++) { drawCardIcon(cx, y, c, 1.0f); cx += 13; }
    int on = game_players_on(&game, team);
    if (on < GAME_TEAM_SIZE) DrawText(TextFormat("%d men", on), cx + 6, y, 16, ORANGE);
}

static void drawSinBins(int sw)
{
    int y = 82;
    for (int t = 0; t < 2; t++)
        for (int i = 0; i < GAME_TEAM_SIZE; i++) {
            GamePlayer *p = &game.players[t][i];
            if (p->off != 1) continue;
            float gameSecs = gaa_sin_bin_match_seconds(gaa_profile_gaelic(), p->sin_bin);
            int m = (int)(gameSecs / 60), s = (int)gameSecs % 60;
            DrawRectangle(sw - 230, y, 220, 26, (Color){ 0, 0, 0, 170 });
            DrawRectangle(sw - 226, y + 4, 12, 18, t ? (Color){ 200, 20, 40, 255 } : (Color){ 40, 70, 200, 255 });
            drawCardIcon(sw - 208, y + 5, GAME_CARD_BLACK, 1.15f);
            DrawText(TextFormat("#%d SIN BIN  %d:%02d", i + 1, m, s), sw - 190, y + 4, 18, RAYWHITE);
            float frac = p->sin_bin / fmaxf(1.0f, game.sin_bin_seconds);
            DrawRectangle(sw - 226, y + 23, (int)(212 * frac), 3, ORANGE);
            y += 30;
        }
}

/* ---- controller test screen (Controls menu / F1 / Back) -------------------- */
static void padButtonGlyph(int x, int y, int r, const char *label, Color on, int b)
{
    int down = padDown(b);
    DrawCircle(x, y, (float)r + (down ? 3 : 0), down ? on : (Color){ on.r / 3, on.g / 3, on.b / 3, 255 });
    if (down) DrawCircleLines(x, y, (float)r + 6, RAYWHITE);
    DrawText(label, x - MeasureText(label, 18) / 2, y - 9, 18, down ? BLACK : RAYWHITE);
}

static void padBumper(int x, int y, int w, int h, const char *label, int b, float analog)
{
    int down = padDown(b);
    Color base = (Color){ 80, 85, 98, 255 }, lit = (Color){ 255, 200, 40, 255 };
    DrawRectangleRounded((Rectangle){ (float)x, (float)y, (float)w, (float)h }, 0.5f, 8, down ? lit : base);
    if (analog > -1.5f) {               /* trigger travel bar */
        float k = Clamp((analog + 1.0f) * 0.5f, 0, 1);
        DrawRectangle(x + 6, y + h - 6, (int)((w - 12) * k), 3, down ? BLACK : ORANGE);
    }
    DrawText(label, x + w / 2 - MeasureText(label, 16) / 2, y + h / 2 - 9, 16, down ? BLACK : RAYWHITE);
}

static void padStick(int cx, int cy, float ax, float ay, int click, const char *label)
{
    DrawCircle(cx, cy, 40, (Color){ 25, 26, 32, 255 });
    DrawCircleLines(cx, cy, 40, GRAY);
    DrawCircleLines(cx, cy, 40 * PAD_DEADZONE, (Color){ 90, 90, 90, 255 });
    float m = sqrtf(ax * ax + ay * ay);
    Color c = m > PAD_DEADZONE ? LIME : (Color){ 150, 150, 160, 255 };
    DrawLine(cx, cy, cx + (int)(ax * 32), cy + (int)(ay * 32), Fade(c, 0.6f));
    DrawCircle(cx + (int)(ax * 32), cy + (int)(ay * 32), click ? 15 : 12, click ? GOLD : c);
    DrawText(TextFormat("%s %+.2f %+.2f", label, ax, ay), cx - 62, cy + 46, 14, LIGHTGRAY);
}

static void drawControls(int sw, int sh)
{
    int w = 1000, h = 560, x = sw / 2 - w / 2, y = sh / 2 - h / 2;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    DrawRectangle(x, y, w, h, (Color){ 10, 16, 30, 240 });
    DrawRectangleLines(x, y, w, h, (Color){ 120, 160, 220, 255 });
    DrawText("CONTROLLER TEST & CONTROLS", x + 20, y + 14, 28, GOLD);
    DrawText(padStatusText(), x + 20, y + 48, 18, padId >= 0 ? (pad.mapped || pad.simulated ? LIME : ORANGE) : (Color){ 255, 110, 90, 255 });
    if (padId >= 0) DrawText(TextFormat("slot %d   GUID %s   mappings: %s", padId, pad.guid, padMappingsLoaded > 0 ? "gamecontrollerdb loaded" : "not loaded"), x + 20, y + 70, 14, GRAY);
    else DrawText("EasySMX: X-mode (XInput) or D-mode both work. Try another USB port, then check the pad's mode LED.", x + 20, y + 70, 14, GRAY);

    /* live pad diagram */
    int px = x + 30, py = y + 110;
    padBumper(px + 20, py, 120, 30, "L2", GAMEPAD_BUTTON_LEFT_TRIGGER_2, pad.axis[GAMEPAD_AXIS_LEFT_TRIGGER]);
    padBumper(px + 300, py, 120, 30, "R2", GAMEPAD_BUTTON_RIGHT_TRIGGER_2, pad.axis[GAMEPAD_AXIS_RIGHT_TRIGGER]);
    padBumper(px + 20, py + 36, 120, 26, "L1", GAMEPAD_BUTTON_LEFT_TRIGGER_1, -2);
    padBumper(px + 300, py + 36, 120, 26, "R1", GAMEPAD_BUTTON_RIGHT_TRIGGER_1, -2);
    DrawRectangleRounded((Rectangle){ (float)px, (float)py + 68, 440, 210 }, 0.45f, 12, (Color){ 55, 60, 72, 255 });
    padStick(px + 95, py + 128, pad.axis[0], pad.axis[1], padDown(GAMEPAD_BUTTON_LEFT_THUMB), "L");
    padStick(px + 290, py + 210, pad.axis[2], pad.axis[3], padDown(GAMEPAD_BUTTON_RIGHT_THUMB), "R");
    {   /* d-pad */
        int dx = px + 150, dy = py + 210;
        struct { int b, ox, oy; } d[4] = { { GAMEPAD_BUTTON_LEFT_FACE_UP, 0, -22 }, { GAMEPAD_BUTTON_LEFT_FACE_DOWN, 0, 22 },
                                           { GAMEPAD_BUTTON_LEFT_FACE_LEFT, -22, 0 }, { GAMEPAD_BUTTON_LEFT_FACE_RIGHT, 22, 0 } };
        DrawRectangle(dx - 8, dy - 8, 16, 16, (Color){ 30, 30, 36, 255 });
        for (int i = 0; i < 4; i++) {
            Vector2 c = { (float)(dx + d[i].ox), (float)(dy + d[i].oy) };
            int on = padDown(d[i].b);
            DrawRectangle((int)c.x - 11, (int)c.y - 11, 22, 22, on ? GOLD : (Color){ 30, 30, 36, 255 });
            Vector2 dir = { (float)d[i].ox / 22.0f, (float)d[i].oy / 22.0f }, perp = { -dir.y, dir.x };
            Vector2 tip = { c.x + dir.x * 7, c.y + dir.y * 7 }, b1 = { c.x - dir.x * 5 + perp.x * 6, c.y - dir.y * 5 + perp.y * 6 }, b2 = { c.x - dir.x * 5 - perp.x * 6, c.y - dir.y * 5 - perp.y * 6 };
            DrawTriangle(tip, b2, b1, on ? BLACK : GRAY);
            DrawTriangle(tip, b1, b2, on ? BLACK : GRAY);
        }
    }
    padButtonGlyph(px + 360, py + 160, 16, "A", (Color){ 60, 200, 70, 255 }, GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
    padButtonGlyph(px + 394, py + 126, 16, "B", (Color){ 230, 60, 60, 255 }, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
    padButtonGlyph(px + 326, py + 126, 16, "X", (Color){ 60, 120, 240, 255 }, GAMEPAD_BUTTON_RIGHT_FACE_LEFT);
    padButtonGlyph(px + 360, py + 92, 16, "Y", (Color){ 240, 200, 40, 255 }, GAMEPAD_BUTTON_RIGHT_FACE_UP);
    padBumper(px + 165, py + 100, 52, 22, "Back", GAMEPAD_BUTTON_MIDDLE_LEFT, -2);
    padBumper(px + 228, py + 100, 52, 22, "Start", GAMEPAD_BUTTON_MIDDLE_RIGHT, -2);

    /* raw values for unmapped pads */
    int ry = py + 290;
    DrawText("RAW (for debugging)", px, ry, 16, SKYBLUE);
    char line[256]; int n = 0;
    n += snprintf(line + n, sizeof line - n, "axes:");
    for (int i = 0; i < pad.nRawAxes && n < 200; i++) n += snprintf(line + n, sizeof line - n, " %d:%+.2f", i, pad.rawAxes[i]);
    if (!pad.nRawAxes) n += snprintf(line + n, sizeof line - n, " -");
    DrawText(line, px, ry + 20, 14, RAYWHITE);
    n = snprintf(line, sizeof line, "raw buttons down:");
    int any = 0;
    for (int i = 0; i < pad.nRawBtns && n < 200; i++) if (pad.rawBtns[i]) { n += snprintf(line + n, sizeof line - n, " b%d", i); any = 1; }
    for (int i = 0; i < pad.nRawHats && n < 200; i++) if (pad.rawHats[i]) { n += snprintf(line + n, sizeof line - n, " hat%d=%d", i, pad.rawHats[i]); any = 1; }
    if (!any) snprintf(line + n, sizeof line - n, " none");
    DrawText(line, px, ry + 38, 14, RAYWHITE);
    static const char *BN[PAD_BTNS] = { "?", "Up", "Right", "Down", "Left", "Y", "B", "A", "X", "L1", "L2", "R1", "R2", "Back", "Guide", "Start", "L3", "R3" };
    n = snprintf(line, sizeof line, "mapped buttons down:");
    any = 0;
    for (int b = 1; b < PAD_BTNS; b++) if (padDown(b)) { n += snprintf(line + n, sizeof line - n, " %s", BN[b]); any = 1; }
    if (!any) snprintf(line + n, sizeof line - n, " none");
    DrawText(line, px, ry + 56, 14, LIME);
    DrawText(TextFormat("triggers: L %+.2f  R %+.2f   (an axis above 0.5 = pressed)", pad.axis[4], pad.axis[5]), px, ry + 74, 14, RAYWHITE);

    /* mapping lists */
    const char *padLines[] = {
        "PAD", "A  hand pass  |  no ball: pick up", "B  solo / bounce (legal one)", "X  kick - hold for power", "    no ball: jump / high catch",
        "Y  shoot at the posts", "R2 power kick / 2-point try", "L2 hold jockey, tap tackle", "B no ball: tackle / shoulder", "L2+Y hook/head hit = RED", "L1 switch   R1 sprint",
        "L2 tap with ball: push him off", "L2+B with ball: stop and turn", "B high ball: punch (stick aims)", "A high ball: palm it down",
        "R stick camera, R3 reset", "Start pause   Back this screen", "D-pad cameras / menus" };
    for (int i = 0; i < 18; i++) DrawText(padLines[i], x + 490, y + 110 + i * 19, i == 0 ? 18 : 15, i == 0 ? GOLD : RAYWHITE);
    const char *keys[] = {
        "KEYBOARD", "WASD / arrows  move", "Shift  sprint", "Space (hold)  kick / tackle", "F  low / ground shot", "G  shoot at goal",
        "L  power kick", "E  hand pass / pick up", "R / B  solo / bounce", "I  push him off   Ctrl+B  stop and turn", "J  jump   K  punch   E  palm down", "H  hook (RED!)", "Q / Tab  switch player",
        "C, 1-6  cameras", "Z / X, V  orbit, reset", "T  auto-solo on step 4 (starts off)", "P  pause   F2 quality", "F3  FPS / profiler" };
    for (int i = 0; i < 18; i++) DrawText(keys[i], x + 760, y + 110 + i * 19, i == 0 ? 18 : 15, i == 0 ? GOLD : RAYWHITE);
    DrawText("Press F1 / Back / Esc to close", x + w - 300, y + h - 26, 16, GRAY);
}

/* ---- set-piece presentation (#695) -----------------------------------------------
 * The caption names the restart and the taker for as long as the game's own restart
 * delay lasts, and leaves when the ball is struck. It reads the sim; it never gates it:
 * `sp_end` is called from the simulator's state, not the other way round. The timing is
 * `set_piece.c`'s; what a restart is *called* is the sport's, so the screen titles live
 * here (a football caption says KICK-OUT and 45, not PUCK-OUT and 65). */
static SpCeremony setPiece;
static int lastRestartType = GAME_RESTART_NONE;
static const char *COUNTY_SURNAMES[GAME_TEAM_COUNT][GAME_TEAM_SIZE];   /* defined below */

static SpKind spKindForRestart(int type)
{
    switch (type) {
    case GAME_RESTART_KICKOUT:  return SP_PUCK_OUT;
    case GAME_RESTART_FREE:     return SP_FREE;
    case GAME_RESTART_SIDELINE: return SP_SIDELINE;
    case GAME_RESTART_FORTY_FIVE: return SP_65;
    case GAME_RESTART_PENALTY:  return SP_PENALTY;
    case GAME_RESTART_THROW_IN: return SP_THROW_IN;
    default:                    return SP_NONE;
    }
}

static const char *spTitleFor(SpKind kind)
{
    switch (kind) {
    case SP_PUCK_OUT: return "KICK-OUT";
    case SP_65:       return "45";
    default:          return sp_title(kind);   /* FREE, SIDELINE BALL, PENALTY, THROW-IN */
    }
}

static void setPieceWatch(float dt)
{
    int type = game.restart_pending ? game.restart_type : GAME_RESTART_NONE;
    if (type != lastRestartType) {
        lastRestartType = type;
        if (type == GAME_RESTART_NONE) {
            sp_end(&setPiece);          /* struck, or the referee waved it on */
        } else {
            int team = game.ball_team >= 0 ? game.ball_team : game.event_team;
            int player = game.ball_player;
            char taker[SP_TAKER_MAX];
            if (team >= 0 && team < GAME_TEAM_COUNT && player >= 0 && player < GAME_TEAM_SIZE)
                snprintf(taker, sizeof taker, "#%d %s", player + 1, COUNTY_SURNAMES[team][player]);
            else
                taker[0] = '\0';
            sp_begin(&setPiece, spKindForRestart(type), team, taker);
            TraceLog(LOG_INFO, "SETPIECE kind=%s team=%d taker=\"%s\" hold=%.1f",
                     sp_name(setPiece.kind), team, taker, setPiece.hold);
        }
    }
    sp_update(&setPiece, dt);
}

/* ---- half-time and full-time sequences (#695) ------------------------------------
 * The schedule (in, hold, out; when each line arrives) and the sentences are in
 * shared/sports_core/period_break.c with their own tests. This fills the snapshot from
 * the match and draws what the schedule says is due. */
static PbSequence periodSeq;

static void periodSnapshot(PbSnapshot *s)
{
    memset(s, 0, sizeof *s);
    snprintf(s->home_name, sizeof s->home_name, "%s", game_team_name(game.home_team));
    snprintf(s->away_name, sizeof s->away_name, "%s", game_team_name(game.away_team));
    s->home_goals = game.team_goals[0]; s->home_points = game.team_points[0];
    s->away_goals = game.team_goals[1]; s->away_points = game.team_points[1];
    s->home_cards[0] = game.cards_given[0][GAME_CARD_YELLOW];
    s->home_cards[1] = game.cards_given[0][GAME_CARD_BLACK];
    s->home_cards[2] = game.cards_given[0][GAME_CARD_RED];
    s->away_cards[0] = game.cards_given[1][GAME_CARD_YELLOW];
    s->away_cards[1] = game.cards_given[1][GAME_CARD_BLACK];
    s->away_cards[2] = game.cards_given[1][GAME_CARD_RED];
    s->extra_time = game.extra_time_enabled && game.half > 2;
    s->shootout = game.shootout_active;
}

static void startPeriodBreak(PbKind kind)
{
    PbSnapshot snap;
    periodSnapshot(&snap);
    pb_begin(&periodSeq, kind, &snap);
    TraceLog(LOG_INFO, "PERIOD %s shown=%u lines=\"%s\" / \"%s\" / \"%s\"",
             pb_kind_name(kind), periodSeq.shown, periodSeq.headline, periodSeq.note,
             periodSeq.cards_line);
}

static void drawSetPiece(int sw, int sh)
{
    (void)sh;
    /* A break sequence owns the screen: a restart caption printed across the half-time
       panel is the kind of thing that reads as a bug rather than as a broadcast. */
    if (pb_active(&periodSeq) || !sp_active(&setPiece)) return;
    float a = Clamp(sp_alpha(&setPiece), 0.0f, 1.0f);
    const char *title = spTitleFor(setPiece.kind);
    Color accent = setPiece.team == game.away_team ? COUNTY_COLORS[game.away_team].primary :
                   setPiece.team == game.home_team ? COUNTY_COLORS[game.home_team].primary :
                                                    (Color){ 220, 190, 90, 255 };
    int tw = MeasureText(title, 34);
    int w = tw + 40;
    if (setPiece.taker[0]) {
        int nw = MeasureText(setPiece.taker, 20);
        if (nw + 30 > w) w = nw + 30;
    }
    const int h = 74;
    int x = sw / 2 - w / 2;
    int y = 86;
    DrawRectangle(x, y, w, h, Fade((Color){ 8, 12, 20, 235 }, a));
    DrawRectangle(x, y, w, 4, Fade(accent, a));
    DrawRectangleLines(x, y, w, h, Fade((Color){ 120, 140, 180, 170 }, a));
    DrawText(title, x + w / 2 - tw / 2, y + 10, 34, Fade(RAYWHITE, a));
    if (setPiece.taker[0]) {
        int nw = MeasureText(setPiece.taker, 20);
        DrawText(setPiece.taker, x + w / 2 - nw / 2, y + 48, 20, Fade((Color){ 236, 226, 176, 255 }, a));
    }
    /* How long the caption has left, so it does not vanish without warning. */
    DrawRectangle(x, y + h - 5, (int)(w * (1.0f - sp_progress(&setPiece))), 3, Fade(accent, a * 0.85f));
}

static void drawPeriodBreak(int sw, int sh)
{
    if (!pb_active(&periodSeq)) return;
    float a = Clamp(pb_alpha(&periodSeq), 0.0f, 1.0f);
    /* Dim the pitch rather than cover it: the break is a caption over the game, and a
       black screen would say the game had stopped. */
    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.38f * a));
    const int w = 620, h = 250;
    int x = sw / 2 - w / 2, y = sh / 2 - h / 2;
    DrawRectangle(x, y, w, h, Fade((Color){ 8, 12, 22, 232 }, a));
    DrawRectangleLines(x, y, w, h, Fade(GOLD, a));
    DrawRectangle(x, y, w, 4, Fade(GOLD, a));

    static const int sizes[PB_BEATS] = { 30, 24, 24, 22, 18, 20 };
    static const int ys[PB_BEATS] = { 16, 62, 92, 130, 168, 208 };
    for (int i = 0; i < PB_BEATS; ++i) {
        const char *line = pb_line(&periodSeq, i);
        float la = Clamp(pb_beat_alpha(&periodSeq, i), 0.0f, 1.0f);
        if (!line || la <= 0.0f) continue;
        Color col = i == 0 ? GOLD : i == 5 ? LIME : i == 3 ? (Color){ 236, 226, 176, 255 } : RAYWHITE;
        if (i == 1 || i == 2) {
            /* The county's colour against its own score line, as on the scorebug. */
            Color bar = i == 1 ? COUNTY_COLORS[game.home_team].primary : COUNTY_COLORS[game.away_team].primary;
            DrawRectangle(x + 22, y + ys[i], 10, sizes[i], Fade(bar, la));
        }
        DrawText(line, x + (i <= 2 ? 40 : 22), y + ys[i], sizes[i], Fade(col, la));
    }
}

/* ---- lower-thirds (#695) --------------------------------------------------------
 * A broadcast names people. The envelope and the text buffers are in
 * shared/sports_core/lower_third.c with their own tests; this decides whose name and
 * what the card says, and draws it. The scorer of a score is the last player who
 * released the ball - event_team is the kick-out side, as the commentary knows -
 * while a card names the player the referee is holding it up to. */
static LtCard lowerThird;
static const char *COUNTY_SURNAMES[GAME_TEAM_COUNT][GAME_TEAM_SIZE];   /* defined below */

static void lowerThirdEvent(GameEvent ev)
{
    int team = -1, player = -1;
    const char *what = NULL;
    int t = game.event_team >= 0 ? game.event_team : 0;
    int kt = game.last_release_team >= 0 ? game.last_release_team : t, kp = game.last_release_player;
    switch (ev) {
    case GAME_EVENT_GOAL:            team = kt; player = kp; what = "GOAL"; break;
    case GAME_EVENT_TWO_POINT:       team = kt; player = kp; what = "TWO POINTS - OUTSIDE THE ARC"; break;
    case GAME_EVENT_POINT:           team = kt; player = kp; what = "POINT"; break;
    case GAME_EVENT_YELLOW_CARD:     team = game.card_team; player = game.card_player; what = "YELLOW CARD"; break;
    case GAME_EVENT_BLACK_CARD:      team = game.card_team; player = game.card_player; what = "BLACK CARD - SIN BIN"; break;
    case GAME_EVENT_BLACK_PENALTY:   team = game.card_team; player = game.card_player; what = "BLACK CARD + PENALTY"; break;
    case GAME_EVENT_RED_CARD:        team = game.card_team; player = game.card_player; what = "RED CARD"; break;
    case GAME_EVENT_SECOND_YELLOW:   team = game.card_team; player = game.card_player; what = "SECOND YELLOW - OFF"; break;
    case GAME_EVENT_SUBSTITUTION:    team = game.event_team; player = game.ball_player; what = "SUBSTITUTION"; break;
    case GAME_EVENT_BLOOD_SUB:       team = game.event_team; player = game.ball_player; what = "BLOOD SUB"; break;
    default: return;
    }
    if (team < 0 || team >= GAME_TEAM_COUNT) return;
    char title[LT_TITLE_MAX], subtitle[LT_SUBTITLE_MAX], footer[LT_FOOTER_MAX];
    if (player >= 0 && player < GAME_TEAM_SIZE)
        snprintf(title, sizeof title, "#%d %s", player + 1, COUNTY_SURNAMES[team][player]);
    else
        snprintf(title, sizeof title, "%s", game_team_name(team));
    snprintf(subtitle, sizeof subtitle, "%s  -  %s", what, game_team_name(team));
    snprintf(footer, sizeof footer, "%d-%02d (%d)", game.team_goals[team], game.team_points[team],
             game.team_goals[team] * 3 + game.team_points[team]);
    int accent = team == game.home_team ? 0 : team == game.away_team ? 1 : 2;
    lt_show(&lowerThird, LT_KIND_EVENT, title, subtitle, footer, accent);
    TraceLog(LOG_INFO, "LOWER title=\"%s\" sub=\"%s\" shown=%u", title, subtitle, lowerThird.shown);
}

static void drawLowerThird(int sw, int sh)
{
    (void)sw;
    /* A break sequence owns the screen (#883): a card printed across the half-time
       panel reads as a bug, not as a broadcast. */
    if (pb_active(&periodSeq) || !lt_visible(&lowerThird)) return;
    float e = Clamp(lt_envelope(&lowerThird), 0.0f, 1.0f);
    float slide = 1.0f - (1.0f - e) * (1.0f - e);          /* ease out of the slide */
    const int w = 470, h = 84;
    int x = (int)Lerp(-(float)w - 24.0f, 24.0f, slide);
    int y = sh - h - 96;
    Color accent = lowerThird.accent == 1 ? COUNTY_COLORS[game.away_team].primary :
                   lowerThird.accent == 0 ? COUNTY_COLORS[game.home_team].primary :
                                           (Color){ 200, 205, 215, 255 };
    DrawRectangle(x, y, w, h, (Color){ 8, 12, 20, 228 });
    DrawRectangle(x, y, 6, h, accent);
    DrawRectangleLines(x, y, w, h, (Color){ 120, 140, 180, 165 });
    DrawText(lowerThird.title, x + 18, y + 10, 28, RAYWHITE);
    DrawText(lowerThird.subtitle, x + 18, y + 46, 18, (Color){ 236, 226, 176, 255 });
    if (lowerThird.footer[0]) {
        int fw = MeasureText(lowerThird.footer, 16);
        DrawText(lowerThird.footer, x + w - fw - 16, y + 12, 16, (Color){ 190, 205, 225, 235 });
    }
}

static void drawCommentary(int sw, int sh)
{
    (void)sw;
    /* A lower-third owns the bottom-left corner. Rather than print one over the other,
       the captions step above the card while it is up. */
    int bottom = sh - 120 - (lt_visible(&lowerThird) ? 96 : 0);
    for (int i = 0; i < COMM_LINES; i++) {
        if (commAge[i] > 7.0f || !commLine[i][0]) continue;
        float a = Clamp(7.0f - commAge[i], 0, 1) * (i == 0 ? 1.0f : 0.7f);
        int y = bottom - i * 26;
        int w = MeasureText(commLine[i], 19);
        DrawRectangle(12, y - 3, w + 16, 25, Fade(BLACK, 0.55f * a));
        DrawText(commLine[i], 20, y, 19, Fade(i == 0 ? RAYWHITE : LIGHTGRAY, a));
    }
}

static int passTarget(void);
static const char *COUNTY_SURNAMES[GAME_TEAM_COUNT][GAME_TEAM_SIZE];
static void drawTrainingHUD(int sw, int sh);

static void radarToScreen(float x, float z, int rx, int ry, int rw, int rh, int *sx, int *sy, int *inside)
{
    float u, v;
    int in = game_radar_point(x, z, 0, radarMode, &u, &v);
    if (sx) *sx = rx + (int)(u * (float)rw + 0.5f);
    if (sy) *sy = ry + (int)(v * (float)rh + 0.5f);
    if (inside) *inside = in;
}

static void drawTacticalRadar(int sw, int sh)
{
    int rw = 224, rh = 136;
    int rx = sw - rw - 14, ry = sh - rh - 56;
    int pad = 6;
    Color lineCol = (Color){ 235, 245, 235, 135 };
    Color attTint = (Color){ 48, 128, 56, 75 };
    int x0, y0, x1, y1, mx, gy0, gy1;
    if (radarMode == GAME_RADAR_OFF || training || showControls || camHands || camSide || camJogCloseup)
        return;
    DrawRectangle(rx - pad, ry - 20, rw + pad * 2, rh + pad + 22, (Color){ 0, 0, 0, 165 });
    DrawRectangleLines(rx - pad, ry - 20, rw + pad * 2, rh + pad + 22, (Color){ 255, 255, 255, 70 });
    DrawRectangle(rx, ry, rw, rh, (Color){ 24, 72, 34, 215 });
    /* Highlight attacking half / 40m zone on the right toward the target goal */
    if (radarMode == GAME_RADAR_FULL) {
        radarToScreen(GAME_PITCH_LENGTH * 0.5f, 0.0f, rx, ry, rw, rh, &mx, &y0, NULL);
        DrawRectangle(mx, ry, rx + rw - mx, rh, attTint);
        DrawLine(mx, ry, mx, ry + rh, lineCol);
    } else {
        radarToScreen(GAME_PITCH_LENGTH - GAME_SCORING_ARC, 0.0f, rx, ry, rw, rh, &mx, &y0, NULL);
        DrawRectangle(mx, ry, rx + rw - mx, rh, attTint);
    }
    DrawRectangleLines(rx, ry, rw, rh, lineCol);
    /* Key tactical pitch lines: 45m, 20m, 13m and 40m scoring arc */
    {
        static const float marks_full[] = { 13.0f, 20.0f, 45.0f, 95.0f, 120.0f, 127.0f };
        for (int i = 0; i < 6; i++) {
            float x = marks_full[i];
            if (radarMode == GAME_RADAR_ATTACKING && x < GAME_PITCH_LENGTH * 0.5f) continue;
            radarToScreen(x, 0.0f, rx, ry, rw, rh, &x0, &y0, NULL);
            DrawLine(x0, ry, x0, ry + rh, (Color){ 235, 245, 235, 75 });
        }
        /* Attacking 40m scoring arc (centered on home attacking goal at x=140, z=42.5) */
        for (int s = 0; s < 16; s++) {
            float a0 = -PI * 0.5f + PI * (float)s / 16.0f;
            float a1 = -PI * 0.5f + PI * (float)(s + 1) / 16.0f;
            float ax0 = GAME_PITCH_LENGTH - cosf(a0) * GAME_SCORING_ARC;
            float az0 = GAME_PITCH_WIDTH * 0.5f + sinf(a0) * GAME_SCORING_ARC;
            float ax1 = GAME_PITCH_LENGTH - cosf(a1) * GAME_SCORING_ARC;
            float az1 = GAME_PITCH_WIDTH * 0.5f + sinf(a1) * GAME_SCORING_ARC;
            if (az0 < 0 || az0 > GAME_PITCH_WIDTH || az1 < 0 || az1 > GAME_PITCH_WIDTH) continue;
            radarToScreen(ax0, az0, rx, ry, rw, rh, &x0, &y0, NULL);
            radarToScreen(ax1, az1, rx, ry, rw, rh, &x1, &y1, NULL);
            DrawLine(x0, y0, x1, y1, (Color){ 255, 220, 110, 150 });
        }
        /* Attacking goalposts */
        radarToScreen(GAME_PITCH_LENGTH, GAME_PITCH_WIDTH * 0.5f - 3.25f, rx, ry, rw, rh, &x0, &gy0, NULL);
        radarToScreen(GAME_PITCH_LENGTH, GAME_PITCH_WIDTH * 0.5f + 3.25f, rx, ry, rw, rh, &x1, &gy1, NULL);
        DrawRectangle(x0 - 2, gy0, 4, gy1 - gy0 > 2 ? gy1 - gy0 : 2, GOLD);
    }
    /* Camera focus footprint relative to the attacking zone */
    {
        float cx = cam.target.x + HL, cz = cam.target.z + HW;
        float spanX = radarMode == GAME_RADAR_ATTACKING ? 18.0f : 22.0f;
        float spanZ = 14.0f;
        int inCam;
        radarToScreen(cx - spanX, cz - spanZ, rx, ry, rw, rh, &x0, &y0, &inCam);
        radarToScreen(cx + spanX, cz + spanZ, rx, ry, rw, rh, &x1, &y1, NULL);
        if (x1 > x0 + 2 && y1 > y0 + 2)
            DrawRectangleLines(x0, y0, x1 - x0, y1 - y0, (Color){ 255, 255, 255, 95 });
    }
    /* Players (away then home, selected & pass target highlighted) */
    int target = passTarget();
    for (int t = 1; t >= 0; t--) {
        for (int i = 0; i < GAME_TEAM_SIZE; i++) {
            const GamePlayer *p = &game.players[t][i];
            int px, py, inside;
            if (p->off) continue;
            radarToScreen(p->x, p->z, rx, ry, rw, rh, &px, &py, &inside);
            Color col = t == 0 ? (Color){ 80, 150, 255, inside ? 255 : 130 }
                               : (Color){ 235, 65, 75, inside ? 255 : 130 };
            float r = inside ? (i == 0 ? 2.6f : 3.1f) : 2.2f;
            if (t == 0 && i == target) DrawCircleLines(px, py, 5.5f, (Color){ 120, 235, 255, 235 });
            if (t == 0 && i == game.selected_player) DrawCircleLines(px, py, 5.8f, GOLD);
            DrawCircle(px, py, r, col);
        }
    }
    /* Ball */
    {
        int bx, by, inside;
        radarToScreen(game.ball.x, game.ball.z, rx, ry, rw, rh, &bx, &by, &inside);
        if (game.ball.height > 1.2f) DrawCircleLines(bx, by, 5.5f, RAYWHITE);
        DrawCircle(bx, by, 3.2f, (Color){ 255, 240, 120, 255 });
    }
    DrawText(radarMode == GAME_RADAR_ATTACKING ? "RADAR [M]: ATTACK HALF ->" : "RADAR [M]: FULL PITCH  ATT ->",
             rx, ry - 16, 12, (Color){ 235, 240, 210, 235 });
}

static void drawWindCompass(int cx, int cy, float wx, float wz)
{
    float spd = sqrtf(wx * wx + wz * wz);
    DrawCircle(cx, cy, 20.0f, (Color){ 10, 16, 28, 215 });
    DrawCircleLines(cx, cy, 20.0f, (Color){ 110, 150, 210, 220 });
    if (spd > 0.1f) {
        float dx = wx / spd, dz = wz / spd;
        Vector2 tip = { cx + dx * 14.0f, cy + dz * 14.0f };
        Vector2 base = { cx - dx * 10.0f, cy - dz * 10.0f };
        Vector2 perp = { -dz * 5.0f, dx * 5.0f };
        DrawTriangle(tip, (Vector2){ base.x + perp.x, base.y + perp.y },
                     (Vector2){ base.x - perp.x, base.y - perp.y }, SKYBLUE);
        DrawTriangle(tip, (Vector2){ base.x - perp.x, base.y - perp.y },
                     (Vector2){ base.x + perp.x, base.y + perp.y }, SKYBLUE);
    } else {
        DrawCircle(cx, cy, 3.0f, LIGHTGRAY);
    }
    DrawText(TextFormat("%.0fm/s", spd), cx - 16, cy + 22, 12, SKYBLUE);
}

/* ---- #1031/#1033 spectator HUD: compact scorebug, tactical map, one line -- */
static void drawSpecMapRect(float rx, float ry, float rw, float rh, int side, int smallRect, Color col)
{
    float x0, x1, z0, z1, ax, ay, bx2, by2;
    if (smallRect) tm_small_rect_bounds(side, &x0, &x1, &z0, &z1);
    else tm_large_rect_bounds(side, &x0, &x1, &z0, &z1);
    tm_point(x0, z0, rx, ry, rw, rh, &ax, &ay);
    tm_point(x1, z1, rx, ry, rw, rh, &bx2, &by2);
    DrawRectangleLines((int)ax, (int)ay, (int)(bx2 - ax), (int)(by2 - ay), col);
}

static void drawSpectatorMap(int sw, int sh)
{
    TmMapModel m;
    float rx, ry, rw, rh;
    int i, side;
    Color lineCol = { 235, 245, 235, 110 };
    tm_default_rect((float)sw, (float)sh, &rx, &ry, &rw, &rh);
    tm_build_model(&game, rx, ry, rw, rh, 1, -1, -1, &m);
    DrawRectangleRounded((Rectangle){ rx - 4, ry - 4, rw + 8, rh + 8 }, 0.08f, 4, (Color){ 6, 20, 12, 190 });
    DrawRectangleLines((int)(rx - 4), (int)(ry - 4), (int)(rw + 8), (int)(rh + 8), (Color){ 235, 245, 235, 90 });
    DrawRectangle((int)rx, (int)ry, (int)rw, (int)rh, (Color){ 18, 64, 32, 200 });
    for (i = 0; i < m.lawLineCount; i++) {
        float lx, ly;
        tm_point(m.lawLines[i], 0.0f, rx, ry, rw, rh, &lx, &ly);
        DrawLine((int)lx, (int)ry, (int)lx, (int)(ry + rh), lineCol);
    }
    {
        float hx, hy;
        tm_point(tm_halfway_x(), 0.0f, rx, ry, rw, rh, &hx, &hy);
        DrawLine((int)hx, (int)ry, (int)hx, (int)(ry + rh), (Color){ 235, 245, 235, 150 });
    }
    for (side = 0; side < 2; side++) {
        float px, py, dist = tm_penalty_spot_dist();
        drawSpecMapRect(rx, ry, rw, rh, side, 1, lineCol);
        drawSpecMapRect(rx, ry, rw, rh, side, 0, lineCol);
        tm_point(side == 0 ? dist : GAME_PITCH_LENGTH - dist, GAME_PITCH_WIDTH * 0.5f,
                 rx, ry, rw, rh, &px, &py);
        DrawCircle((int)px, (int)py, 1.6f, (Color){ 235, 245, 235, 180 });
    }
    if (tm_scoring_arc_radius() > 0.0f) {
        for (side = 0; side < 2; side++) {
            float px0 = 0.0f, py0 = 0.0f;
            int have = 0, sg;
            for (sg = 0; sg <= 24; sg++) {
                float a = -1.35f + 2.7f * (float)sg / 24.0f;
                float ax, az, qx, qy;
                tm_scoring_arc_point(side, a, &ax, &az);
                if (az < 0.0f || az > GAME_PITCH_WIDTH) { have = 0; continue; }
                tm_point(ax, az, rx, ry, rw, rh, &qx, &qy);
                if (have) DrawLine((int)px0, (int)py0, (int)qx, (int)qy, (Color){ 255, 220, 110, 140 });
                px0 = qx; py0 = qy; have = 1;
            }
        }
    }
    {
        int team;
        for (team = 0; team < 2; team++) {
            float ax, ay;
            int dir;
            Color col = team == 0 ? COUNTY_COLORS[game.home_team].primary
                                  : COUNTY_COLORS[game.away_team].primary;
            tm_attack_arrow(team, rx, ry, rw, rh, &ax, &ay, &dir);
            if (dir > 0) {
                DrawTriangle((Vector2){ ax + 3.0f, ay }, (Vector2){ ax - 2.0f, ay - 3.0f },
                             (Vector2){ ax - 2.0f, ay + 3.0f }, col);
            } else {
                DrawTriangle((Vector2){ ax - 3.0f, ay }, (Vector2){ ax + 2.0f, ay - 3.0f },
                             (Vector2){ ax + 2.0f, ay + 3.0f }, col);
            }
        }
    }
    for (i = 0; i < m.playerCount; i++) {
        const TmPlayerDot *d = &m.players[i];
        if (d->team == 0) {
            DrawCircle((int)d->sx, (int)d->sy, 3.0f, COUNTY_COLORS[game.home_team].primary);
        } else {
            DrawTriangle((Vector2){ d->sx, d->sy - 4.0f }, (Vector2){ d->sx - 3.5f, d->sy + 3.0f },
                         (Vector2){ d->sx + 3.5f, d->sy + 3.0f }, COUNTY_COLORS[game.away_team].primary);
        }
    }
    if (m.carrierDotIdx >= 0) {
        const TmPlayerDot *d = &m.players[m.carrierDotIdx];
        DrawCircleLines((int)d->sx, (int)d->sy, 5.5f, RAYWHITE);
    }
    if (m.restartPending) {
        DrawCircleLines((int)m.restartPxX, (int)m.restartPxY, 6.0f, YELLOW);
    }
    if (m.landingVisible) {
        int lx = (int)m.landPxX, ly = (int)m.landPxY;
        DrawLine(lx - 4, ly - 4, lx + 4, ly + 4, GOLD);
        DrawLine(lx - 4, ly + 4, lx + 4, ly - 4, GOLD);
    }
    DrawCircle((int)m.ballPxX, (int)m.ballPxY, 3.2f, (Color){ 255, 240, 120, 255 });
    DrawCircleLines((int)m.ballPxX, (int)m.ballPxY, 3.2f, (Color){ 20, 20, 20, 255 });
}

/* Two rows with the full names, the score and the total, and the clock beside them. */
static float drawScoreBug(int sh)
{
    const float k = fmaxf(0.62f, (float)sh / 720.0f), x = 22.0f * k, y = 18.0f * k, h = 31.0f * k, size = 24.0f * k, pad = 10.0f * k;
    float nameW = 0.0f, scoreW = 0.0f, w;
    char score[2][16], total[2][8], clk[16];
    int t, i, mins, binned[2] = { 0, 0 }, away[2] = { 0, 0 };
    for (t = 0; t < 2; t++) {
        snprintf(score[t], sizeof score[t], "%d-%02d", game.team_goals[t], game.team_points[t]);
        snprintf(total[t], sizeof total[t], "%d", game_total_score(&game, t));
        nameW = fmaxf(nameW, hudWidth(game_team_name(t ? game.away_team : game.home_team), size));
        scoreW = fmaxf(scoreW, hudWidth(score[t], size));
        for (i = 0; i < GAME_TEAM_SIZE; i++) { binned[t] += game.players[t][i].off == 1; away[t] += game.players[t][i].off != 0; }
    }
    w = 7.0f * k + pad + nameW + 1.6f * pad + scoreW + pad;
    for (t = 0; t < 2; t++) {
        CountyColors cc = COUNTY_COLORS[t ? game.away_team : game.home_team];
        float ry = y + (h + 2.0f * k) * (float)t;
        DrawRectangleRec((Rectangle){ x, ry, w, h }, (Color){ 13, 18, 30, 228 });
        DrawRectangleRec((Rectangle){ x, ry, 7.0f * k, h }, cc.primary);
        hudText(game_team_name(t ? game.away_team : game.home_team), x + 7.0f * k + pad, ry + 3.5f * k, size, (Color){ 226, 231, 240, 255 });
        hudText(score[t], x + w - pad - hudWidth(score[t], size), ry + 3.5f * k, size, WHITE);
        /* the total, for anybody who does not add goals and points in his head */
        DrawRectangleRec((Rectangle){ x + w, ry, 34.0f * k, h }, (Color){ 38, 49, 74, 228 });
        hudText(total[t], x + w + 17.0f * k - 0.5f * hudWidth(total[t], 20.0f * k), ry + 5.5f * k, 20.0f * k, (Color){ 176, 190, 216, 255 });
    }
    w += 34.0f * k;
    mins = gaa_match_minute(gaa_profile_gaelic(), game.half, clockT);
    if (game.shootout_active) snprintf(clk, sizeof clk, "%d-%d", game.shootout_score[0], game.shootout_score[1]);
    else snprintf(clk, sizeof clk, "%02d'", mins);
    {
        const char *half = game.shootout_active ? "PENS" : game.half == 1 ? "1ST HALF" : game.half == 2 ? "2ND HALF" : "EXTRA TIME";
        float cw = fmaxf(hudWidth(clk, 27.0f * k), hudWidth(half, 13.0f * k)) + 2.0f * pad, cx = x + w + 2.0f * k;
        DrawRectangleRec((Rectangle){ cx, y, cw, 2.0f * h + 2.0f * k }, (Color){ 238, 240, 244, 236 });
        hudText(clk, cx + 0.5f * (cw - hudWidth(clk, 27.0f * k)), y + 10.0f * k, 27.0f * k, (Color){ 15, 20, 32, 255 });
        hudText(half, cx + 0.5f * (cw - hudWidth(half, 13.0f * k)), y + 40.0f * k, 13.0f * k, (Color){ 74, 84, 104, 255 });
        w += cw + 2.0f * k;
    }
    if (game.wind_enabled) {
        float spd = sqrtf(game.wind_x * game.wind_x + game.wind_z * game.wind_z), r = 9.0f * k;
        float cx = x + w + 26.0f * k, cy = y + 21.0f * k;
        const char *ms = TextFormat("%.0f m/s", spd);
        DrawRectangleRec((Rectangle){ x + w + 2.0f * k, y, 48.0f * k, 2.0f * h + 2.0f * k }, (Color){ 13, 18, 30, 200 });
        if (spd > 0.1f) {
            Vector2 d = { game.wind_x / spd, game.wind_z / spd }, tip = { cx + d.x * r, cy + d.y * r };
            DrawLineEx((Vector2){ cx - d.x * r, cy - d.y * r }, tip, 2.0f * k, (Color){ 158, 205, 255, 255 });
            DrawLineEx(tip, (Vector2){ tip.x - (d.x * 0.7f - d.y * 0.7f) * 7.0f * k, tip.y - (d.y * 0.7f + d.x * 0.7f) * 7.0f * k }, 2.0f * k, (Color){ 158, 205, 255, 255 });
            DrawLineEx(tip, (Vector2){ tip.x - (d.x * 0.7f + d.y * 0.7f) * 7.0f * k, tip.y - (d.y * 0.7f - d.x * 0.7f) * 7.0f * k }, 2.0f * k, (Color){ 158, 205, 255, 255 });
        }
        hudText(ms, cx - 0.5f * hudWidth(ms, 13.0f * k), y + 40.0f * k, 13.0f * k, (Color){ 158, 205, 255, 255 });
        w += 50.0f * k;
    }
    for (t = 0; t < 2; t++) if (away[t]) {      /* a man down: beside his own side's row, with the card that did it */
        const char *men = TextFormat("%d MEN", GAME_TEAM_SIZE - away[t]);
        float ry = y + (h + 2.0f * k) * (float)t, bx = x + w + 2.0f * k;
        Rectangle card = { bx + pad, ry + 7.0f * k, 12.0f * k, 17.0f * k };
        DrawRectangleRec((Rectangle){ bx, ry, 3.0f * pad + card.width + hudWidth(men, 18.0f * k), h }, (Color){ 13, 18, 30, 228 });
        DrawRectangleRec(card, RAYWHITE);
        DrawRectangleRec((Rectangle){ card.x + 1.5f * k, card.y + 1.5f * k, card.width - 3.0f * k, card.height - 3.0f * k },
                         binned[t] ? BLACK : (Color){ 214, 40, 40, 255 });
        hudText(men, card.x + card.width + pad, ry + 6.5f * k, 18.0f * k, GOLD);
    }
    return k;
}

static void drawSpectatorHUD(int sw, int sh)
{
    const float k = drawScoreBug(sh);

    if (radarMode != GAME_RADAR_OFF) drawSpectatorMap(sw, sh);

    {
        int isFull = fullTime || (pb_active(&periodSeq) && periodSeq.kind == PB_FULL_TIME);
        int isHalf = !isFull && ((pb_active(&periodSeq) && periodSeq.kind != PB_FULL_TIME) || halfTimeBanner > 0.0f);
        if (tcs_card_active(&specCard)) {
            /* #695 lower-third score card supersedes the context line. */
            Color bar = COUNTY_COLORS[specCard.team == 0 ? game.home_team : game.away_team].primary;
            float cw = fmaxf(hudWidth(specCard.sub, 21.0f * k), hudWidth(specCard.title, 30.0f * k)) + 40.0f * k, cy = (float)sh - 92.0f * k;
            DrawRectangleRec((Rectangle){ 22.0f * k, cy, cw, 68.0f * k }, (Color){ 13, 18, 30, 228 });
            DrawRectangleRec((Rectangle){ 22.0f * k, cy, 7.0f * k, 68.0f * k }, bar);
            hudText(specCard.title, 42.0f * k, cy + 6.0f * k, 30.0f * k, WHITE);
            hudText(specCard.sub, 42.0f * k, cy + 38.0f * k, 21.0f * k, (Color){ 206, 216, 234, 255 });
        } else {
            const char *label = tcs_context_label(&game, replayActive, isHalf, isFull);
            if (label && label[0]) {
                float w = hudWidth(label, 21.0f * k) + 24.0f * k, y = (float)sh - 54.0f * k;
                DrawRectangleRec((Rectangle){ 22.0f * k, y, w, 30.0f * k }, (Color){ 13, 18, 30, 214 });
                hudText(label, 34.0f * k, y + 4.0f * k, 21.0f * k, WHITE);
            }
        }
    }
    (void)sw;
}

#define HUD_LEGEND_FOR 20.0f    /* seconds of the first half the key list stays up */
static float hudLegendT;

/* Things that happen every few seconds and that you did yourself: the picture shows them. */
static int hudRoutineEvent(GameEvent ev)
{
    return ev == GAME_EVENT_KICKED || ev == GAME_EVENT_HANDPASSED || ev == GAME_EVENT_SOLOED ||
           ev == GAME_EVENT_BOUNCED || ev == GAME_EVENT_PICKUP || ev == GAME_EVENT_KICKOUT ||
           ev == GAME_EVENT_FREE || ev == GAME_EVENT_SIDELINE || ev == GAME_EVENT_THROW_IN;
}

static void drawHUD(int sw, int sh)
{
    if (spectatorMatchMode()) { drawSpectatorHUD(sw, sh); return; }
    char a[32], b[32];
    snprintf(a, sizeof a, "%d-%02d (%d)", game.team_goals[0], game.team_points[0], game.team_goals[0] * 3 + game.team_points[0]);
    snprintf(b, sizeof b, "%d-%02d (%d)", game.team_goals[1], game.team_points[1], game.team_goals[1] * 3 + game.team_points[1]);
    float slide = 1.0f - (1.0f - Clamp(scorebugAnim, 0.0f, 1.0f)) * (1.0f - Clamp(scorebugAnim, 0.0f, 1.0f));
    int sx = (int)Lerp(-260.0f, 10.0f, slide);
    DrawRectangle(sx, 10, 646, 66, (Color){ 10, 14, 24, 215 });
    DrawRectangle(sx, 10, 5, 66, GOLD);
    DrawRectangleLines(sx, 10, 646, 66, (Color){ 80, 110, 160, 180 });
    if (scoreFlashT[0] > 0.0f) DrawRectangle(sx + 5, 11, 315, 31, Fade(GOLD, 0.35f * Clamp(scoreFlashT[0], 0.0f, 1.0f)));
    if (scoreFlashT[1] > 0.0f) DrawRectangle(sx + 5, 42, 315, 31, Fade(GOLD, 0.35f * Clamp(scoreFlashT[1], 0.0f, 1.0f)));
    DrawRectangle(sx + 12, 17, 14, 20, COUNTY_COLORS[game.home_team].primary);
    DrawRectangleLines(sx + 12, 17, 14, 20, COUNTY_COLORS[game.home_team].trim);
    DrawText(TextFormat("%-10s %s", game_team_name(game.home_team), a), sx + 34, 17, 22, RAYWHITE);
    DrawRectangle(sx + 12, 44, 14, 20, COUNTY_COLORS[game.away_team].primary);
    DrawRectangleLines(sx + 12, 44, 14, 20, COUNTY_COLORS[game.away_team].trim);
    DrawText(TextFormat("%-10s %s", game_team_name(game.away_team), b), sx + 34, 44, 22, RAYWHITE);
    if (game.team_two_pointers[0] > 0) DrawText(TextFormat("2pt:%d", game.team_two_pointers[0]), sx + 306, 21, 14, GOLD);
    if (game.team_two_pointers[1] > 0) DrawText(TextFormat("2pt:%d", game.team_two_pointers[1]), sx + 306, 48, 14, GOLD);
    if (game.wind_enabled) drawWindCompass(sx + 676, 36, game.wind_x, game.wind_z);
    if (replayActive) {
        static const char *REPLAY_CUT_NAMES[3] = { "BEHIND GOAL", "TIGHT FOLLOW", "REVERSE" };
        int cut = ((int)(replayClock / 1.8f)) % 3;
        if (cut < 0 || cut > 2) cut = 0;
        DrawRectangle(10, 82, 430, 32, (Color){ 170, 24, 24, 225 });
        DrawText(TextFormat("INSTANT REPLAY 0.55x [%s] (Space: skip)", REPLAY_CUT_NAMES[cut]), 20, 89, 17, RAYWHITE);
    }
    /* #695: name the shot the director has taken. Only ever visible when direction is
     * on (a demo match, F8, or the director capture), never in a played match - and
     * never under the replay banner, which owns the same row. */
    if (directorOn && !replayActive && directorShot != BC_SHOT_PLAY) {
        const char *lbl = TextFormat("DIRECTOR  %s", bc_shot_name(directorShot));
        int w = MeasureText(lbl, 17);
        DrawRectangle(10, 82, w + 30, 26, (Color){ 24, 12, 34, 210 });
        DrawRectangleLines(10, 82, w + 30, 26, (Color){ 200, 170, 255, 200 });
        DrawText(lbl, 25, 86, 17, (Color){ 230, 220, 255, 255 });
    }
    if (!training) { drawTeamDiscipline(0, sx + 354, 23); drawTeamDiscipline(1, sx + 354, 49); }
    {
        int mins = gaa_match_minute(gaa_profile_gaelic(), game.half, clockT);
        const char *halfLbl = game.half == 1 ? "1st" : game.half == 2 ? "2nd" :
                              game.half == 3 ? "ET1" : "ET2";
        if (game.shootout_active)
            DrawText(TextFormat("SO %d-%d", game.shootout_score[0], game.shootout_score[1]), sx + 546, 19, 20, GOLD);
        else
            DrawText(TextFormat("%s %02d'", halfLbl, mins), sx + 550, 19, 20, YELLOW);
        if (!training)
        {
            const char *sub = TextFormat("Subs %d/%d %s", GAME_MAX_SUBS - game.subs_used[0], GAME_MAX_SUBS,
                                         game_tactical_shape_name(game.tactical_shape[0]));
            DrawText(sub, sx + 638 - MeasureText(sub, 14), 46, 14, (Color){ 190, 225, 195, 255 });   /* inside the box (#1031) */
        }
    }
    if (onlineActive && npClient) {
        const NpState *nst = Np_State(npClient);
        int rtt = (int)nst->rttMs;
        const char *flag = nst->peerHeld ? " HOLD" : nst->slow ? " SLOW" : nst->waiting ? " WAIT" : "";
        DrawRectangle(sw - 228, 10, 218, 28, (Color){ 12, 36, 62, 220 });
        DrawRectangleLines(sw - 228, 10, 218, 28, (nst->slow || nst->peerHeld) ? ORANGE : SKYBLUE);
        DrawText(TextFormat("ONLINE P%d %dms d%d%s", onlineRole + 1, rtt >= 0 ? rtt : 0, nst->delay, flag),
                 sw - 218, 16, 16, (nst->slow || nst->peerHeld) ? ORANGE : SKYBLUE);
    } else if (local2P) {
        DrawRectangle(sw - 156, 10, 146, 28, (Color){ 36, 24, 62, 220 });
        DrawRectangleLines(sw - 156, 10, 146, 28, GOLD);
        DrawText("2P LOCAL VS", sw - 144, 16, 17, GOLD);
    } else if (seasonActive) {
        const char *mLbl = seasonState.active_mode == GAA_SEASON_CHAMPIONSHIP ? "CHAMPIONSHIP" : "NAT. LEAGUE";
        DrawRectangle(sw - 186, 10, 176, 28, (Color){ 16, 56, 28, 220 });
        DrawRectangleLines(sw - 186, 10, 176, 28, LIME);
        DrawText(mLbl, sw - 174, 16, 17, LIME);
    }
    if ((local2P || onlineActive) && !demo) {
        int p2s = game.team_selected[1];
        const char *nm2 = TextFormat("P2 #%d %s", p2s + 1, COUNTY_SURNAMES[game.away_team][p2s]);
        int w2 = MeasureText(nm2, 18);
        int x2 = sw - w2 - 48;
        DrawRectangle(x2, 44, w2 + 38, 26, (Color){ 0, 0, 0, 175 });
        DrawCircle(x2 + 14, 57, 7, (Color){ 80, 210, 255, 255 });
        DrawText(nm2, x2 + 28, 48, 18, (Color){ 150, 235, 255, 255 });
    }
    if (game.shootout_active) {
        const char *soMsg = TextFormat("11m PENALTY SHOOTOUT  %s %d - %d %s  (Kicks %d/%d)",
                                       game_team_name(game.home_team), game.shootout_score[0],
                                       game.shootout_score[1], game_team_name(game.away_team),
                                       game.shootout_kicks[0], game.shootout_kicks[1]);
        int sw2 = MeasureText(soMsg, 19);
        DrawRectangle(10, 82, sw2 + 24, 28, (Color){ 16, 48, 96, 215 });
        DrawRectangleLines(10, 82, sw2 + 24, 28, GOLD);
        DrawText(soMsg, 22, 87, 19, GOLD);
    }
    if (!training) drawSinBins(sw);
    if (!demo) {   /* controlled player */
        int sp = game.selected_player;
        const char *nm = TextFormat("#%d %s  -  %s", sp + 1, COUNTY_SURNAMES[game.home_team][sp], game_player_role(sp));
        int w = MeasureText(nm, 20);
        DrawRectangle(660, 10, w + 46, 30, (Color){ 0, 0, 0, 170 });
        DrawCircle(676, 25, 8, (Color){ 255, 220, 0, 255 });
        DrawText(nm, 692, 15, 20, (Color){ 255, 230, 120, 255 });
        /* the pass and stamina lines sit over the crowd, so they get the same dark panel as the name */
        DrawRectangle(660, 40, w + 46 > 240 ? w + 46 : 240, 38, (Color){ 0, 0, 0, 170 });
        {
            float st = game.players[0][sp].stamina;
            Color sc = st > 0.55f ? (Color){ 80, 200, 90, 255 } : st > 0.28f ? (Color){ 230, 180, 40, 255 } : (Color){ 210, 50, 40, 255 };
            DrawRectangle(662, 64, 120, 8, (Color){ 0, 0, 0, 160 });
            DrawRectangle(662, 64, (int)(120 * Clamp(st, 0, 1)), 8, sc);
            DrawText("stamina", 788, 60, 14, RAYWHITE);
        }
        if (game.has_ball) { int t = passTarget(); if (t >= 0) DrawText(TextFormat("hand pass -> #%d %s", t + 1, COUNTY_SURNAMES[game.home_team][t]), 662, 44, 16, (Color){ 120, 235, 255, 255 }); }
        /* v3.2: your player is off screen -> an arrow at the edge pointing to him */
        GamePlayer *me = &game.players[0][sp];
        Vector3 wp = W(me->x, 1.0f, me->z);
        Vector3 fw = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
        Vector2 s = GetWorldToScreenEx(wp, cam, sw, sh);
        int behind = Vector3DotProduct(Vector3Subtract(wp, cam.position), fw) < 0;
        if (behind || s.x < 0 || s.y < 0 || s.x > sw || s.y > sh) {
            Vector2 cc = { sw * 0.5f, sh * 0.5f }, d = Vector2Subtract(s, cc);
            if (behind) d = Vector2Scale(d, -1);
            float k = fminf((sw * 0.5f - 40) / fmaxf(fabsf(d.x), 1e-3f), (sh * 0.5f - 40) / fmaxf(fabsf(d.y), 1e-3f));
            Vector2 e = Vector2Add(cc, Vector2Scale(d, k)), n = Vector2Normalize(d), q = { -n.y, n.x };
            DrawTriangle(Vector2Add(e, Vector2Scale(n, 22)), Vector2Add(e, Vector2Scale(q, -12)), Vector2Add(e, Vector2Scale(q, 12)), (Color){ 255, 220, 0, 255 });
            DrawTriangle(Vector2Add(e, Vector2Scale(n, 22)), Vector2Add(e, Vector2Scale(q, 12)), Vector2Add(e, Vector2Scale(q, -12)), (Color){ 255, 220, 0, 255 });
            DrawText(TextFormat("%d", sp + 1), (int)(e.x - n.x * 26) - 8, (int)(e.y - n.y * 26) - 9, 18, (Color){ 255, 230, 120, 255 });
        }
    }

    /* The middle of the screen is one column, filled from the top: restart card, what you can do,
     * why the whistle went, how your jump was. Nothing is printed over anything else (#1031). */
    int row = 86 + (sp_active(&setPiece) && !pb_active(&periodSeq) ? 80 : 0);

    /* carrier status: steps and bounce legality */
    if (game.has_ball && !game.restart_pending) {
        int st = game_carrier_steps(&game);
        int band = game_step_ring(&game);
        Color pip = band == GAME_RING_RED ? (Color){ 220, 40, 30, 255 } :
                    band == GAME_RING_ORANGE ? (Color){ 255, 150, 30, 255 } :
                    (Color){ 190, 235, 190, 255 };
        DrawRectangle(10, 82, 390, 30, (Color){ 0, 0, 0, 185 });
        DrawText("steps", 18, 89, 18, RAYWHITE);
        for (int i = 0; i < GAME_CARRY_STEPS; i++)
            DrawRectangle(78 + i * 18, 90, 14, 14, i < st ? pip : DARKGRAY);
        DrawText(game.last_was_bounce ? "next: SOLO (R/B)" : "bounce ok (B)", 176, 89, 18, game.last_was_bounce ? ORANGE : (Color){ 150, 255, 150, 255 });
    }
    if (game.restart_pending && game.card_time <= 0.0f) {
        const char *planName = game.kickout_plan == 1 ? "SHORT" : game.kickout_plan == 3 ? "WING" : "LONG";
        const char *pressName = game.press_height == 0 ? "DROP" : game.press_height == 2 ? "PRESS" : "ZONAL";
        char kickLine[96];
        const char *r;
        if (game.restart_type == GAME_RESTART_KICKOUT) {
            snprintf(kickLine, sizeof kickLine, "KICK-OUT %s   press %s   (d-pad / 7 8 9, U)", planName, pressName);
            r = kickLine;
        } else r = game.restart_type == GAME_RESTART_FREE ? (game.mark_play_on ?
                        TextFormat("MARK  %.0fs   kick, or play on (R)   opponents 13m", game.mark_clock) : "FREE KICK  (R = Solo & Go)") :
                        game.restart_type == GAME_RESTART_SIDELINE ? "SIDELINE KICK" :
                        game.restart_type == GAME_RESTART_FORTY_FIVE ? "45m FREE (1 point)" :
                        game.restart_type == GAME_RESTART_PENALTY ?
                        TextFormat("PENALTY: aim, F / Y shoot  |  Keeper %s", game.penalty_keeper_rush ? "SET TO SPRING" : "HOLDING") : "RESTART";
        int w = MeasureText(r, 24);
        DrawRectangle(sw / 2 - w / 2 - 10, row, w + 20, 34, (Color){ 0, 0, 0, 160 });
        DrawText(r, sw / 2 - w / 2, row + 6, 24, game.ball_team == 0 ? SKYBLUE : PINK);
        row += 40;
    }
    if (game.advantage_team >= 0 && game.advantage_time > 0.0f) {
        const char *adv = TextFormat("ADVANTAGE: %s (%.1fs)",
                                     game_team_name(game.advantage_team == 0 ? game.home_team : game.away_team),
                                     game.advantage_time);
        int aw = MeasureText(adv, 20);
        DrawRectangle(sw / 2 - aw / 2 - 12, row, aw + 24, 28, (Color){ 20, 118, 52, 225 });
        DrawRectangleLines(sw / 2 - aw / 2 - 12, row, aw + 24, 28, GOLD);
        DrawText(adv, sw / 2 - aw / 2, row + 4, 20, RAYWHITE);
        row += 34;
    }
    /* referee showing a card: big card + who */
    if (game.card_time > 0.0f && game.card_team >= 0) {
        float k = Clamp((3.0f - game.card_time) * 4.0f, 0, 1);
        int cw = (int)(70 * k), ch = (int)(100 * k), cx = sw / 2 - 210, cy = 128;
        DrawRectangle(cx + 4, cy + 4, cw, ch, Fade(BLACK, 0.5f));
        DrawRectangle(cx, cy, cw, ch, cardColor(game.card_type));
        DrawRectangleLines(cx, cy, cw, ch, RAYWHITE);
        const char *what = game.card_type == GAME_CARD_YELLOW ? "YELLOW CARD" : game.card_type == GAME_CARD_BLACK ? "BLACK CARD - 10 MIN SIN BIN" :
                           game.card_second_yellow ? "SECOND CARD - RED, SENT OFF" : "RED CARD - SENT OFF";
        DrawText(what, cx + 90, cy + 16, 28, cardColor(game.card_type).r > 100 || game.card_type == GAME_CARD_BLACK ? RAYWHITE : RAYWHITE);
        DrawText(TextFormat("%s  #%d  %s", game_team_name(game.card_team ? game.away_team : game.home_team), game.card_player + 1, game_player_role(game.card_player)),
                 cx + 90, cy + 52, 20, LIGHTGRAY);
        if (game.card_type != GAME_CARD_YELLOW) DrawText(TextFormat("%s down to %d", game_team_name(game.card_team ? game.away_team : game.home_team), game_players_on(&game, game.card_team)), cx + 90, cy + 78, 18, ORANGE);
    }
    if (charge >= 0) {
        DrawRectangle(sw / 2 - 100, sh - 60, 200, 18, (Color){ 0, 0, 0, 160 });
        DrawRectangle(sw / 2 - 100, sh - 60, (int)(200 * charge), 18, chargeLow ? ORANGE : GOLD);
        DrawText(chargeLow ? "LOW / GROUND SHOT" : "KICK (drop punt)", sw / 2 - 100, sh - 82, 18, RAYWHITE);
    }
    const char *ev = fullTime ? "" : game_event_text(game.event);
    if (game.event_time > 0 && ev[0] && !hudRoutineEvent(game.event) && !fullTime && halfTimeBanner <= 0.0f && game.card_time <= 0.0f) {
        int w = MeasureText(ev, 28);
        DrawText(ev, sw / 2 - w / 2 + 2, row + 6, 28, BLACK);
        DrawText(ev, sw / 2 - w / 2, row + 4, 28, RAYWHITE);
        row += 38;
    }
    if ((halfTimeBanner > 0.0f || fullTime) && !training && !pb_active(&periodSeq)) {
        int cw = 520, ch = 176, cx = sw / 2 - cw / 2, cy = sh / 4 - 24;
        int ht = game.team_goals[0] * 3 + game.team_points[0];
        int at = game.team_goals[1] * 3 + game.team_points[1];
        const char *hdr = fullTime ? "FULL TIME - GAA MATCH SUMMARY" : "HALF TIME";
        const char *ft = fullTime ? "Press Enter / Start for new match" : "2nd half underway";
        DrawRectangle(cx, cy, cw, ch, (Color){ 10, 14, 22, 232 });
        DrawRectangleLines(cx, cy, cw, ch, GOLD);
        DrawText(hdr, cx + cw / 2 - MeasureText(hdr, 22) / 2, cy + 12, 22, GOLD);
        DrawRectangle(cx + 24, cy + 50, 12, 26, COUNTY_COLORS[game.home_team].primary);
        DrawText(TextFormat("%-13s %d-%02d (%2d)   2pt:%d  Y:%d B:%d R:%d",
                            game_team_name(game.home_team), game.team_goals[0], game.team_points[0], ht,
                            game.team_two_pointers[0], game.cards_given[0][GAME_CARD_YELLOW],
                            game.cards_given[0][GAME_CARD_BLACK], game.cards_given[0][GAME_CARD_RED]),
                 cx + 44, cy + 54, 18, RAYWHITE);
        DrawRectangle(cx + 24, cy + 88, 12, 26, COUNTY_COLORS[game.away_team].primary);
        DrawText(TextFormat("%-13s %d-%02d (%2d)   2pt:%d  Y:%d B:%d R:%d",
                            game_team_name(game.away_team), game.team_goals[1], game.team_points[1], at,
                            game.team_two_pointers[1], game.cards_given[1][GAME_CARD_YELLOW],
                            game.cards_given[1][GAME_CARD_BLACK], game.cards_given[1][GAME_CARD_RED]),
                 cx + 44, cy + 92, 18, RAYWHITE);
        if (fullTime) {
            /* #825: the saved match summary echoes the settings used. */
            char settingsLine[160];
            gaa_match_settings_summary(&matchSettings, settingsLine, sizeof settingsLine);
            DrawText(settingsLine, cx + cw / 2 - MeasureText(settingsLine, 13) / 2, cy + 118, 13, GOLD);
        }
        DrawText(ft, cx + cw / 2 - MeasureText(ft, 17) / 2, cy + 136, 17, LIGHTGRAY);
    }
    drawCommentary(sw, sh);
    drawLowerThird(sw, sh);
    drawSetPiece(sw, sh);
    drawPeriodBreak(sw, sh);
    drawTacticalRadar(sw, sh);
    /* The key list and the view settings are for the first moments, or when a setting has just changed. F1 has it all. */
    {
        static int was = -1;
        int now = camMode + 10 * radarMode + 100 * passAssistMode;
        if (game.half == 1 && clockT < HUD_LEGEND_FOR) hudLegendT = 0.1f;
        else if (was >= 0 && now != was) hudLegendT = 4.0f;
        else hudLegendT = fmaxf(0.0f, hudLegendT - GetFrameTime());
        was = now;
    }
    if (hudLegendT > 0.0f || training) {
        static const char *PASS_MODES[3] = { "Assist", "Semi", "Manual" };
        DrawText(TextFormat("Cam %d: %s   Radar(M): %s   Pass(F5): %s   F7 %s   F2 %s",
                            camMode + 1, CAM_NAMES[camMode],
                            radarMode == GAME_RADAR_FULL ? "full" : radarMode == GAME_RADAR_ATTACKING ? "att" : "off",
                            PASS_MODES[passAssistMode], weatherCfg.name, renderCfg.short_name),
                 sw - 860, sh - 46, 16, RAYWHITE);
    }
    if (game.has_ball && game.players[0][game.selected_player].shielding)
        DrawText("SHIELDING", 412, 89, 18, SKYBLUE);
    if (training) return;
    if (game.contest_time > 0.0f && game.contest_grade > 0) {
        const char *g = game.contest_grade == 2 ? "JUMP: PERFECT" : game.contest_grade == 1 ? "JUMP: EARLY" :
                        game.contest_grade == 3 ? "JUMP: LATE" : "BROKE IN THE AIR";
        int gw = MeasureText(g, 22);
        DrawText(g, sw / 2 - gw / 2, row + 4, 22, game.contest_grade == 2 ? LIME : game.contest_grade == 4 ? ORANGE : YELLOW);
    }
    if (hudLegendT > 0.0f && !broadcastDemoMode) {
        if (padId >= 0)
            DrawText("PAD: A pass/pickup  B solo/tackle  X kick  L2+X chip  L1+pass 1-2  L2 shield/jockey, tap push off  L2+B stop-turn  High ball: B punch A palm  F5 pass-assist  F6 replay",
                     10, sh - 22, 15, RAYWHITE);
        else
            DrawText("WASD move  Shift sprint  Ctrl shield/jockey/1-2  SPACE/F/Alt+SPACE kick/low/chip  E pass  R/B solo/bounce  I push off  Ctrl+B stop-turn  High ball: K punch E palm  F5 assist  F6 replay  F1 help",
                     10, sh - 22, 15, RAYWHITE);
    }
}

/* ---- per-frame render of everything ---------------------------------------- */
/* cheap view-cone test (sphere vs the camera's frustum cone) */
static int inView(Vector3 p, float r)
{
    Vector3 f = Vector3Normalize(Vector3Subtract(cam.target, cam.position)), d = Vector3Subtract(p, cam.position);
    float dist = Vector3Length(d);
    if (dist < r + 0.5f) return 1;
    float aspect = (float)GetRenderWidth() / (float)(GetRenderHeight() > 0 ? GetRenderHeight() : 1);
    float halfV = cam.fovy * DEG2RAD * 0.5f, halfH = atanf(tanf(halfV) * aspect);
    float halfDiag = atanf(sqrtf(tanf(halfV) * tanf(halfV) + tanf(halfH) * tanf(halfH)));
    float ang = acosf(Clamp(Vector3DotProduct(f, d) / dist, -1, 1));
    return ang < halfDiag + asinf(fminf(1.0f, r / dist)) + 0.05f;
}

/* ---- who am I? selection ring, head marker and pass-target ring ------------- */
static int showMarkers = 0;
static const char *COUNTY_SURNAMES[GAME_TEAM_COUNT][GAME_TEAM_SIZE] = {
    { "Gallagher", "Doherty", "McGee", "Boyle", "Sweeney", "Bonner", "O'Donnell", "McHugh", "Gildea", "McFadden", "Brennan", "Kelly", "Mulreany", "Breslin", "Coyle" },
    { "Walsh", "Murphy", "Ryan", "Byrne", "O'Brien", "Kavanagh", "Dunne", "Nolan", "Doyle", "Keane", "Brady", "Lynch", "Quinn", "Fitzgerald", "Moran" },
    { "Clifford", "O'Shea", "Geaney", "Foley", "Morley", "Begley", "O'Connor", "Barry", "Casey", "Brosnan", "Moynihan", "Spillane", "Lyne", "Sheehan", "Crowley" },
    { "Comer", "Conroy", "Daly", "Silke", "Molloy", "Kelly", "McDaid", "Tierney", "Finnerty", "Cooke", "Heaney", "Glynn", "Faherty", "Mulkerrin", "Burke" }
};

static int passTarget(void)
{
    return game.has_ball ? assistHand : -1;      /* v3.2: stick-direction pass assist */
}

static void groundRing(Vector3 c, float r0, float r1, Color col)
{
    const int N = 40;
    rlBegin(RL_TRIANGLES);
    rlColor4ub(col.r, col.g, col.b, col.a);
    for (int k = 0; k < N; k++) {
        float a0 = (float)k / N * 2 * PI, a1 = (float)(k + 1) / N * 2 * PI;
        Vector3 i0 = { c.x + cosf(a0) * r0, c.y, c.z + sinf(a0) * r0 }, o0 = { c.x + cosf(a0) * r1, c.y, c.z + sinf(a0) * r1 };
        Vector3 i1 = { c.x + cosf(a1) * r0, c.y, c.z + sinf(a1) * r0 }, o1 = { c.x + cosf(a1) * r1, c.y, c.z + sinf(a1) * r1 };
        rlVertex3f(i0.x, i0.y, i0.z); rlVertex3f(o1.x, o1.y, o1.z); rlVertex3f(o0.x, o0.y, o0.z);
        rlVertex3f(i0.x, i0.y, i0.z); rlVertex3f(i1.x, i1.y, i1.z); rlVertex3f(o1.x, o1.y, o1.z);
    }
    rlEnd();
}

static void drawAimCone(void)
{
    GamePlayer *me;
    float gx, gz, gd, fx, fz, fl, dot, press, half, yaw, len, px, pz;
    Vector3 a, b, c;
    int i;
    if (charge < 0 || !game.has_ball) return;
    me = &game.players[0][game.selected_player];
    gx = GAME_PITCH_LENGTH - me->x;
    gz = HW - me->z;
    gd = sqrtf(gx * gx + gz * gz);
    if (gd < 2.0f || gd > 72.0f) return;
    fx = me->facing_x; fz = me->facing_z;
    fl = sqrtf(fx * fx + fz * fz);
    if (fl < 0.05f) return;
    dot = (gx * fx + gz * fz) / (gd * fl);
    if (dot < 0.45f) return;
    press = 1e9f;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        float dx = game.players[1][i].x - me->x, dz = game.players[1][i].z - me->z;
        press = fminf(press, sqrtf(dx * dx + dz * dz));
    }
    half = 0.8f + charge * 2.4f + fmaxf(0.0f, 8.0f - press) * 0.4f + (1.0f - dot) * 5.0f;
    half *= 1.0f + (1.0f - me->stamina) * 0.45f;
    yaw = atan2f(gx, gz) + shotCurve * 0.42f;
    len = fminf(gd, 26.0f);
    fx = sinf(yaw); fz = cosf(yaw);
    px = cosf(yaw); pz = -sinf(yaw);
    a = W(me->x, 0.08f, me->z);
    b = (Vector3){ a.x + fx * len + px * half, 0.08f, a.z + fz * len + pz * half };
    c = (Vector3){ a.x + fx * len - px * half, 0.08f, a.z + fz * len - pz * half };
    DrawTriangle3D(a, b, c, (Color){ 255, 196, 40, 80 });
    DrawTriangle3D(a, c, b, (Color){ 255, 196, 40, 80 });
}

static void drawStepRing(Vector3 c)
{
    float prog, a0, a1;
    int N = 40, n, k, band;
    Color col;
    if (!game.has_ball) return;
    band = game_step_ring(&game);
    if (band == GAME_RING_NONE) return;
    prog = Clamp((game.steps_carried + game.step_time / GAME_STEP_LENGTH) / (float)GAME_CARRY_STEPS, 0.0f, 1.0f);
    n = (int)(prog * N + 0.5f);
    if (n < 1) n = 1;
    col = band == GAME_RING_RED ? (Color){ 220, 40, 30, 230 } :
          band == GAME_RING_ORANGE ? (Color){ 255, 150, 30, 220 } :
          (Color){ 210, 245, 210, 220 };
    rlBegin(RL_TRIANGLES);
    rlColor4ub(col.r, col.g, col.b, col.a);
    for (k = 0; k < n; k++) {
        Vector3 i0, o0, i1, o1;
        a0 = -PI * 0.5f + (float)k / N * 2.0f * PI;
        a1 = -PI * 0.5f + (float)(k + 1) / N * 2.0f * PI;
        i0 = (Vector3){ c.x + cosf(a0) * 1.05f, c.y, c.z + sinf(a0) * 1.05f };
        o0 = (Vector3){ c.x + cosf(a0) * 1.28f, c.y, c.z + sinf(a0) * 1.28f };
        i1 = (Vector3){ c.x + cosf(a1) * 1.05f, c.y, c.z + sinf(a1) * 1.05f };
        o1 = (Vector3){ c.x + cosf(a1) * 1.28f, c.y, c.z + sinf(a1) * 1.28f };
        rlVertex3f(i0.x, i0.y, i0.z); rlVertex3f(o1.x, o1.y, o1.z); rlVertex3f(o0.x, o0.y, o0.z);
        rlVertex3f(i0.x, i0.y, i0.z); rlVertex3f(i1.x, i1.y, i1.z); rlVertex3f(o1.x, o1.y, o1.z);
    }
    rlEnd();
}

static void drawSelectionMarkers(void)
{
    GamePlayer *me = &game.players[0][game.selected_player];
    if (me->off) return;
    float pulse = 0.5f + 0.5f * sinf((float)GetTime() * 6.0f);
    Vector3 c = W(me->x, 0.05f, me->z);
    rlDisableBackfaceCulling();
    groundRing(c, 0.62f, 0.86f, (Color){ 255, 220, 0, 235 });
    drawStepRing(c);
    if (!game.has_ball && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL) || l2Hold >= 0.16f))
        groundRing(c, 1.35f, 1.55f, (Color){ 80, 180, 255, 180 });   /* jockey ring */
    groundRing(c, 0.86f, 0.98f + 0.08f * pulse, (Color){ 20, 20, 20, 150 });
    /* facing tick on the ring */
    Vector3 f = { me->facing_x, 0, me->facing_z };
    if (Vector3Length(f) > 0.01f) {
        f = Vector3Normalize(f);
        Vector3 tip = Vector3Add(c, Vector3Scale(f, 1.35f)), base = Vector3Add(c, Vector3Scale(f, 0.95f)), side = { -f.z * 0.28f, 0, f.x * 0.28f };
        DrawTriangle3D(tip, Vector3Add(base, side), Vector3Subtract(base, side), (Color){ 255, 220, 0, 235 });
    }
    /* marker above the head: a downward arrow that bobs */
    Vector3 hd = W(me->x, 2.35f + 0.08f * pulse, me->z);
    if (haveModel && boneHead >= 0) {
        AnimState *s = &as[game.selected_player];
        hd = boneWorld(s, boneHead, me->x, me->z, yawOf(me->facing_x, me->facing_z));
        hd.y += 0.42f + 0.06f * pulse;
    }
    DrawCylinderEx(Vector3Add(hd, (Vector3){ 0, 0.42f, 0 }), hd, 0.17f, 0.0f, 4, (Color){ 255, 220, 0, 255 });
    DrawCylinderWiresEx(Vector3Add(hd, (Vector3){ 0, 0.42f, 0 }), hd, 0.17f, 0.0f, 4, (Color){ 90, 60, 0, 255 });
    /* switch flash: a wide ring that closes in on the new player */
    if (switchFlash > 0) {
        float k = switchFlash / 0.7f;
        groundRing(c, 0.9f + 2.2f * k, 1.05f + 2.4f * k, Fade((Color){ 255, 220, 0, 255 }, 0.9f * k));
    }
    /* pass targets: hand pass (cyan); kick pass while the kick charges (orange) */
    int t = passTarget();
    if (t >= 0 && charge < 0) {
        GamePlayer *o = &game.players[0][t];
        groundRing(W(o->x, 0.05f, o->z), 0.55f, 0.72f + 0.05f * pulse, (Color){ 80, 230, 255, 220 });
    }
    if (game.has_ball && charge >= 0 && !chargeLow && assistKick >= 0) {
        GamePlayer *o = &game.players[0][assistKick];
        groundRing(W(o->x, 0.05f, o->z), 0.6f, 0.85f + 0.06f * pulse, (Color){ 255, 150, 30, 230 });
    }
    drawAimCone();
    if (local2P || onlineActive) {
        int p2i = game.team_selected[1];
        GamePlayer *p2 = &game.players[1][p2i];
        if (!p2->off) {
            Vector3 c2 = W(p2->x, 0.05f, p2->z);
            groundRing(c2, 0.62f, 0.86f, (Color){ 80, 210, 255, 235 });
            Vector3 hd2 = W(p2->x, 2.35f + 0.08f * pulse, p2->z);
            DrawCylinderEx(Vector3Add(hd2, (Vector3){ 0, 0.42f, 0 }), hd2, 0.17f, 0.0f, 4, (Color){ 80, 210, 255, 255 });
        }
    }
    rlEnableBackfaceCulling();
}

static int hiddenOff(int team, int i)
{
    GamePlayer *p = &game.players[team][i];
    if (p->off != 2) return 0;
    float bx = GAME_PITCH_LENGTH * 0.5f + (team == 0 ? -1.0f : 1.0f) * (7.0f + (float)i * 0.9f);
    return fabsf(p->x - bx) < 0.8f && fabsf(p->z - (-6.5f)) < 0.8f;   /* reached the tunnel */
}

static void interpPlayerPos(int team, int i, float *ox, float *oz)
{
    const GamePlayer *p = &game.players[team][i];
    *ox = p->x;
    *oz = p->z;
    if (simPrevValid && simRenderAlpha < 0.999f) {
        const GamePlayer *pp = &simPrevGame.players[team][i];
        if (fabsf(p->x - pp->x) < 3.0f && fabsf(p->z - pp->z) < 3.0f) {
            *ox = Lerp(pp->x, p->x, simRenderAlpha);
            *oz = Lerp(pp->z, p->z, simRenderAlpha);
        }
    }
    *ox += as[team * GAME_TEAM_SIZE + i].apartX;
    *oz += as[team * GAME_TEAM_SIZE + i].apartZ;
}

#define SLEEVES 0.0f        /* metres of cloth that may give */
static void keepBodiesApart(float dt)
{
    for (int i = 0; i < GAME_TEAM_SIZE; i++) {
        AnimState *s = &as[i];
        const GamePlayer *p = &game.players[0][i], *q;
        AnimState *o;
        BodyBar mine[BODY_BARS], his[BODY_BARS];
        float px, pz, qx, qz, nx, nz, d, want = 0.0f, was;
        int with = p->shoulder_with - 1;
        if (with < 0 || p->shoulder_time <= 0.0f || p->off || !s->poseValid || !haveModel) continue;
        q = &game.players[1][with];
        o = &as[GAME_TEAM_SIZE + with];
        if (q->off || !o->poseValid) continue;
        interpPlayerPos(0, i, &px, &pz); interpPlayerPos(1, with, &qx, &qz);
        px -= s->apartX; pz -= s->apartZ; qx -= o->apartX; qz -= o->apartZ;
        nx = qx - px; nz = qz - pz;
        d = hypotf(nx, nz);
        if (d > 1.2f || d < 0.05f) continue;
        nx /= d; nz /= d;
        if (bodyBars(s, px, pz, mine) && bodyBars(o, qx, qz, his)) {
            float low = -0.20f, high = 0.36f;
            for (int step = 0; step < 8; step++) {      /* slide him away until the nearest two bars just meet */
                float mid = 0.5f * (low + high), least = 9.0f;
                for (int a = 0; a < BODY_BARS; a++) for (int b = 0; b < BODY_BARS; b++) {
                    BodyBar h = his[b];
                    h.a.x += nx * mid; h.b.x += nx * mid; h.a.z += nz * mid; h.b.z += nz * mid;
                    least = fminf(least, barsApart(&mine[a], &h));
                }
                if (least < -SLEEVES) low = mid; else high = mid;
            }
            /* the poses are a frame old: allow for how fast the two are coming together */
            want = high + (s->apartSeen ? Clamp(high - s->apartWant, 0.0f, 0.10f) : 0.0f);
            s->apartWant = high;
            want = fmaxf(want, p->shoulder_end || q->shoulder_end ? -0.05f : 0.0f);      /* only while they push are they drawn together */
        }
        was = (o->apartX - s->apartX) * nx + (o->apartZ - s->apartZ) * nz;
        want = was + (want - was) * (1.0f - expf(-dt / (want > was ? 0.014f : 0.040f)));       /* quick to part, slower to close */
        s->apartX = -0.5f * want * nx; s->apartZ = -0.5f * want * nz;
        o->apartX = 0.5f * want * nx; o->apartZ = 0.5f * want * nz;
        s->apartOn = o->apartOn = 1;
    }
    for (int i = 0; i < 2 * GAME_TEAM_SIZE; i++) {
        if (!as[i].apartOn) { float k = expf(-dt / 0.16f); as[i].apartX *= k; as[i].apartZ *= k; }
        as[i].apartSeen = as[i].apartOn;
        as[i].apartOn = 0;
    }
}

static void interpBallPos(float *ox, float *oh, float *oz)
{
    *ox = game.ball.x;
    *oh = game.ball.height;
    *oz = game.ball.z;
    if (simPrevValid && simRenderAlpha < 0.999f &&
        fabsf(game.ball.x - simPrevGame.ball.x) < 3.0f &&
        fabsf(game.ball.z - simPrevGame.ball.z) < 3.0f) {
        *ox = Lerp(simPrevGame.ball.x, game.ball.x, simRenderAlpha);
        *oh = Lerp(simPrevGame.ball.height, game.ball.height, simRenderAlpha);
        *oz = Lerp(simPrevGame.ball.z, game.ball.z, simRenderAlpha);
    }
}

static void syncPairedContact(AnimState *s, int team, int i, float *px, float *pz, float *yaw)
{
    const GamePlayer *p = &game.players[team][i];
    int other = 1 - team, partner = -1;
    float bd = 2.2f * 2.2f;
    if (p->action != GAME_ACT_TACKLE && p->action != GAME_ACT_TRIP && p->stumble_time <= 0.0f) {
        s->pairSync.active = 0;
        return;
    }
    for (int k = 0; k < GAME_TEAM_SIZE; k++) {
        const GamePlayer *q = &game.players[other][k];
        float d;
        if (q->off) continue;
        d = (*px - q->x) * (*px - q->x) + (*pz - q->z) * (*pz - q->z);
        if (d < bd) { bd = d; partner = k; }
    }
    if (partner < 0) { s->pairSync.active = 0; return; }
    {
        const GamePlayer *q = &game.players[other][partner];
        float phase = 0.0f;
        int in_contact = 0;
        float rel[3] = { -0.45f, 0.0f, 0.0f };
        float outPos[3], outYaw = *yaw;
        s->pairSync.active = 1;
        s->pairSync.partner_ready = 1;
        s->pairSync.anchor[0] = (*px + q->x) * 0.5f;
        s->pairSync.anchor[1] = 0.0f;
        s->pairSync.anchor[2] = (*pz + q->z) * 0.5f;
        s->pairSync.anchor_yaw_rad = yawOf(q->x - *px, q->z - *pz);
        s->pairSync.start_s = 0.0f;
        s->pairSync.contact_s = 0.18f;
        s->pairSync.duration_s = 0.45f;
        if (am_paired_sync_eval(&s->pairSync, p->action_time > 0.0f ? p->action_time : 0.18f,
                                &phase, &in_contact) &&
            in_contact &&
            am_paired_participant_pose(&s->pairSync, rel, 0.0f, outPos, &outYaw)) {
            if (p->shoulder_time <= 0.0f) *yaw = Lerp(*yaw, outYaw, 0.25f);        /* a shoulder is side on: he does not turn his chest to him */
        }
    }
}

static void drawWorld(float dt)
{
    if (++worldDrawSerial == 0) ++worldDrawSerial;
    drawSky(cam);
    lightingBegin(cam, (float)GetTime());
    if (!(benchSkip & 1)) drawStadium();
    /* Aiming aids for whoever is playing. A match being watched shows the grass (#1031). */
    int aids = !spectatorMatchMode();
    if (aids && game.restart_pending && game.restart_type == GAME_RESTART_KICKOUT) {
        float gx = game.ball_team == 0 ? 0.0f : GAME_PITCH_LENGTH;
        drawArc(gx, GAME_SCORING_ARC, 90.0f, 0.12f, YELLOW);        /* highlight the 40m arc */
        DrawCircle3D(W(game.ball.x, 0.04f, game.ball.z), GAME_KICKOUT_ARC_RADIUS, (Vector3){ 1, 0, 0 }, 90, GOLD);
    }
    if (aids && game.restart_pending && game.restart_type != GAME_RESTART_KICKOUT)
        DrawCircle3D(W(game.ball.x, 0.04f, game.ball.z), GAME_KICKOUT_ARC_RADIUS, (Vector3){ 1, 0, 0 }, 90, (Color){ 255, 255, 255, 120 });
    if (aids && game.ball_team < 0 && game.ball.in_flight && game.ball.height > 1.3f) {
        float lx, lz;
        landingPoint(&lx, &lz, NULL);
        groundRing(W(lx, 0.05f, lz), 0.35f, 1.15f + 0.25f * (0.5f + 0.5f * sinf((float)GetTime() * 6.0f)), (Color){ 255, 220, 50, 200 });
        if (showMarkers) {
            for (int ct = 0; ct < 2; ct++) {
                int best = -1; float bd = 16.0f * 16.0f;
                for (int ci = 0; ci < GAME_TEAM_SIZE; ci++) {
                    const GamePlayer *cp = &game.players[ct][ci];
                    float cd;
                    if (cp->off) continue;
                    cd = (cp->x - lx) * (cp->x - lx) + (cp->z - lz) * (cp->z - lz);
                    if (cd < bd) { bd = cd; best = ci; }
                }
                if (best >= 0) {
                    const GamePlayer *cp = &game.players[ct][best];
                    Color rc = ct == 0 ? (Color){ 80, 220, 255, 190 } : (Color){ 255, 95, 95, 190 };
                    groundRing(W(cp->x, 0.045f, cp->z), 0.75f, 0.95f, rc);
                }
            }
        }
    }

    reactions(dt);
    keepBodiesApart(dt);
    for (int team = 0; team < 2; team++)
        for (int i = 0; i < GAME_TEAM_SIZE; i++) {
            GamePlayer *p = &game.players[team][i];
            AnimState *s = &as[team * GAME_TEAM_SIZE + i];
            float px, pz;
            interpPlayerPos(team, i, &px, &pz);
            freeStance(s, team, i, dt);
            keeperGoes(s, team, i, dt);
            blockGoes(s, team, i, dt);
            fightGoes(s, team, i, dt);
            liftGoes(s, team, i, dt);
            px += s->freeX;
            pz += s->freeZ;
            float dx = px - s->lastX, dz = pz - s->lastZ;
            float sp = dt > 0 ? sqrtf(dx * dx + dz * dz) / dt : 0;
            float face, err, maxw;
            if (sp > 15.0f) sp = 0;          /* teleport (restart) */
            s->prevSpeed = s->speed;
            s->speed = Lerp(s->speed, sp, 0.35f);
            s->accel = dt > 0 ? (s->speed - s->prevSpeed) / dt : 0;
            s->lastX = px; s->lastZ = pz;
            if (hiddenOff(team, i) || (benchSkip & 2)) { s->handRelaxEnvelope=0; continue; }
            face = yawOf(p->facing_x, p->facing_z);
            if (p->off && s->speed > 0.6f && (dx * dx + dz * dz) > 1e-6f) face = yawOf(dx, dz);
            if (s->freeOn) face = freeYaw(team, i);
            fightFace(s, &face);
            if (p->action == GAME_ACT_DIVE && p->dive_step) face = yawOf(p->release_dx, p->release_dz);
            if (s->saveOn) face = i ? s->saveFace : team == 0 ? PI / 2 : -PI / 2;
            else if (p->action == GAME_ACT_DIVE && !useMeshy) face += (float)game.keeper_guess * PI / 2 * (team == 0 ? 1.0f : -1.0f);
            if (!s->yawInit) { s->bodyYaw = s->faceYaw = s->drawFace = face; s->yawInit = 1; }
            face = watchfulFace(s, p, team, i, px, pz, face, dt);
            s->signedTurnRate = dt > 0 ? wrapAngle(face - s->faceYaw) / dt : 0;
            s->turnRate = fabsf(s->signedTurnRate);
            s->faceYaw = face;
            err = wrapAngle(face - s->bodyYaw);
            maxw = (s->turnRate > 2.0f ? 4.0f : 7.5f) * dt;
            s->bodyYaw += Clamp(err, -maxw, maxw);
            err = wrapAngle(face - s->bodyYaw);
            if (i && p->action == GAME_ACT_DIVE) s->bodyYaw += Clamp(err, -6.0f * dt, 6.0f * dt);       /* round to face it as he goes */
            else if (s->leapOn || p->action == GAME_ACT_CATCH) s->bodyYaw += Clamp(err, -4.0f * dt, 4.0f * dt);  /* a man in the air cannot spin round */
            else if (fabsf(err) > 0.45f && (p->action == GAME_ACT_NONE || p->action == GAME_ACT_TACKLE))
                s->bodyYaw += (err > 0.0f ? 1.0f : -1.0f) * fminf(fabsf(err) - 0.45f, TURN_REST * dt);    /* he comes round; he does not flick round */
            else if (err > 0.45f) s->bodyYaw = face - 0.45f;
            else if (err < -0.45f) s->bodyYaw = face + 0.45f;
            float yaw = s->bodyYaw;
            {
                float vxw = (dt > 0.0f && sp > 0.0f) ? dx / dt : 0.0f;
                float vzw = (dt > 0.0f && sp > 0.0f) ? dz / dt : 0.0f;
                float desiredSpeed = Clamp(p->movement, 0.0f, 1.5f) * 7.0f;
                float dwx = p->facing_x * desiredSpeed, dwz = p->facing_z * desiredSpeed;
                float cy = cosf(yaw), sy = sinf(yaw);
                s->localVx = vxw * cy - vzw * sy;
                s->localVz = vxw * sy + vzw * cy;
                s->desiredVx = dwx * cy - dwz * sy;
                s->desiredVz = dwx * sy + dwz * cy;
            }
            advanceGait(s, p, dt);
            if (replayAutoAllowed && (p->action == GAME_ACT_DIVE || p->action == GAME_ACT_TACKLE || p->action == GAME_ACT_PICKUP || p->action == GAME_ACT_FALL || p->stumble_time > 0.0f))
                s->grassStain = fminf(1.0f, s->grassStain + dt * (weatherCfg.wetness > 0.4f ? 0.65f : 0.40f));
            syncPairedContact(s, team, i, &px, &pz, &yaw);
            int clip; float t;
            desiredClip(team, i, p, s, dt, &clip, &t);
            { double matchT0 = benchMode ? GetTime() : 0.0;
              if (!s->freeOn && !s->saveOn && !(p->action == GAME_ACT_DIVE && p->dive_step)) matchAction(s, p, game.ball_team == team && game.ball_player == i, &clip, &t);
              if (benchMode) tMatch += GetTime() - matchT0; }
            if (p->action == GAME_ACT_NONE && p->jump_time <= 0.0f &&
                !(game.mark_play_on && game.restart_pending && game.ball_team == team && game.ball_player == i))
                if (s->speed <= 0.55f) matchGaitTransition(s, clip, &t);
            int kit = i == 0 ? (team ? KIT_GK_AWAY : KIT_GK_HOME) : (team ? KIT_AWAY : KIT_HOME);
            Vector3 at = W(px, 0, pz);
            if (Vector3Distance(at, cam.target) > 95.0f && camMode != 4 && !camOverride) { s->clip = clip; s->t = t; s->handRelaxEnvelope=0; continue; }
            if (!inView(Vector3Add(at, (Vector3){ 0, 1.0f, 0 }), 1.6f)) { s->clip = clip; s->t = t; s->handRelaxEnvelope=0; continue; }   /* off-screen: skip pose + draw */
            drawCharacter(s, px, pz, yaw, kit, dt, clip, t);
        }
    drawOfficials(dt);
    drawTee(dt);
    /* Keep scripted sole-review captures free of the selection ring, which
     * otherwise overlays the ground. Normal gameplay markers are unchanged. */
    if (showMarkers && camMotionDetail != 2) drawSelectionMarkers();

    /* ball: in the carrier's hands / on the foot, otherwise physics position */
    if (game.ball_team >= 0 && game.ball_player >= 0 && haveModel) {
        ballDrawPos = carriedBall(game.ball_team, game.ball_player);
        if (as[game.ball_team * GAME_TEAM_SIZE + game.ball_player].bowled > 0.0f && boneHandL >= 0 && boneHandR >= 0) {
            /* the free is his, and he is still bent over it: it is on the grass until his hands are down to it, and he comes up with it */
            const AnimState *b = &as[game.ball_team * GAME_TEAM_SIZE + game.ball_player];
            float t = 0.95f - game.players[game.ball_team][game.ball_player].bowled_time;
            Vector3 low = W(b->lastX + 0.50f * sinf(b->bodyYaw), BALL_R, b->lastZ + 0.50f * cosf(b->bodyYaw)), held = Vector3Lerp(b->pose[boneHandL].translation, b->pose[boneHandR].translation, 0.5f);
            held = Vector3Add(Vector3RotateByAxisAngle(Vector3Add(held, (Vector3){ 0, -0.03f, 0.07f }), (Vector3){ 0, 1, 0 }, b->bodyYaw), W(b->lastX, 0, b->lastZ));
            held = Vector3Lerp(low, held, am_smoothstep((t - 0.14f) / 0.22f));
            ballDrawPos = Vector3Lerp(ballDrawPos, held, am_smoothstep(b->bowled));
        }
        if (game.ball_team < 2 && game.ball_player < GAME_TEAM_SIZE &&
            poseDrawnThisFrame(&as[game.ball_team * GAME_TEAM_SIZE + game.ball_player])) {
            lastCarriedBall = ballDrawPos; lastCarriedTeam = game.ball_team; lastCarriedPlayer = game.ball_player;
            lastCarriedTime = GetTime();
        } else lastCarriedTeam = lastCarriedPlayer = -1;
    } else {
        float bx, bh, bz;
        interpBallPos(&bx, &bh, &bz);
        float simulated[3] = {bx - HL, fmaxf(bh, BALL_R), bz - HW};        float visual[3];
        int pending = releaseVisual.pending;
        ga_visual_position(&releaseVisual, simulated, dt, game.ball.in_flight && game.ball_team < 0, visual);
        ballDrawPos = touchedBall((Vector3){visual[0], fmaxf(visual[1], BALL_R), visual[2]});
        if (getenv("GF_KICK_REVIEW") && kickReleaseAssist && releaseFlash == 0) {
            printf("KICK_REVIEW first_draw pending=%d applied=%d visual_to_previous_m=%.4f visual_to_sim_m=%.4f\n",
                   pending, pending && releaseVisual.remaining > 0,
                   Vector3Distance(ballDrawPos, lastCarriedBall),
                   Vector3Distance(ballDrawPos, (Vector3){simulated[0], simulated[1], simulated[2]}));
            fflush(stdout);
        }
        lastCarriedTeam = lastCarriedPlayer = -1;
    }
    if (game.ball_team >= 0) ga_visual_reset(&releaseVisual);
    /* Current drawn pose and ball, not the previous-frame checkHold proxy.
     * Finger joint centres are not skinned surfaces or collision detection. */
    if (carryReviewActive && (carryReviewFrame == 30 || carryReviewFrame == 55 ||
        carryReviewFrame == 72 || carryReviewFrame == 75 ||
        (carryReviewFrame >= 80 && carryReviewFrame <= 120 && carryReviewFrame % 10 == 0)) &&
        game.ball_team == 0 && game.ball_player == 9) {
        const GamePlayer *p = &game.players[0][9];
        const AnimState *s = &as[9];
        if (poseDrawnThisFrame(s) && boneHandL >= 0 && boneHandR >= 0) {
            float yaw = poseYaw(s, p), fingerGap = 1e9f;
            const char *names[] = {"index_03_l", "middle_03_l", "ring_03_l", "pinky_03_l", "thumb_03_l",
                                   "index_03_r", "middle_03_r", "ring_03_r", "pinky_03_r", "thumb_03_r"};
            int fingerCount = 0;
            for (int n = 0; n < 10; ++n) {
                int b = findBone(names[n]);
                if (b < 0) continue;
                fingerGap = fminf(fingerGap, Vector3Distance(boneWorld(s, b, p->x, p->z, yaw), ballDrawPos) - BALL_R);
                ++fingerCount;
            }
            printf("CARRY_REVIEW sample frame=%d action=%d time=%.4f speed=%.3f cradle=%d left_wrist_m=%.4f right_wrist_m=%.4f finger_joint_sphere_gap_m=%.4f fingers=%d (joint_proxy_only)\n",
                   carryReviewFrame, p->action, p->action_time, s->speed, s->cradleValid,
                   Vector3Distance(boneWorld(s, boneHandL, p->x, p->z, yaw), ballDrawPos),
                   Vector3Distance(boneWorld(s, boneHandR, p->x, p->z, yaw), ballDrawPos),
                   fingerCount ? fingerGap : 0.0f, fingerCount);
            ++carryReviewSamples;
        }
    }
    if (bounceReview && carryReviewFrame >= 74 && carryReviewFrame <= 125) {
        const GamePlayer *p = &game.players[0][9];
        const AnimState *s = &as[9];
        int drawn = poseDrawnThisFrame(s) && boneHandL >= 0 && boneHandR >= 0;
        printf("BOUNCE_REVIEW state frame=%d action=%d time=%.4f holder=%d/%d flight=%d steps=%d\n",
               carryReviewFrame, p->action, p->action_time, game.ball_team, game.ball_player,
               game.ball.in_flight, game.steps_carried);
        if (p->action == GAME_ACT_BOUNCE) {
            ++bounceActionSamples;
            if (game.ball_team != 0 || game.ball_player != 9 || game.ball.in_flight)
                motionBad("bounce fixture did not retain authoritative possession");
        }
        if (drawn) {
            float yaw = poseYaw(s, p);
            Vector3 l = boneWorld(s, boneHandL, p->x, p->z, yaw);
            Vector3 r = boneWorld(s, boneHandR, p->x, p->z, yaw);
            printf("BOUNCE_REVIEW pose frame=%d clip=%d ball=%.4f,%.4f,%.4f left_wrist=%.4f,%.4f,%.4f right_wrist=%.4f,%.4f,%.4f (render_only)\n",
                   carryReviewFrame, s->poseClip, ballDrawPos.x, ballDrawPos.y, ballDrawPos.z,
                   l.x, l.y, l.z, r.x, r.y, r.z);
            if (p->action == GAME_ACT_BOUNCE) ++bouncePoseSamples;
        }
    }
    if (captureTrace.active && carryReviewFrame >= 1) {
        const GamePlayer *p = &game.players[0][9];
        const AnimState *s = &as[9];
        int drawn = poseDrawnThisFrame(s) && boneHandL >= 0 && boneHandR >= 0;
        float yaw = poseYaw(s, p);
        Vector3 actorWorld = W(p->x, 0.0f, p->z);
        float ap[3] = { actorWorld.x, actorWorld.y, actorWorld.z };
        float pp[3] = { ballDrawPos.x, ballDrawPos.y, ballDrawPos.z };
        char jbuf[320] = "{}";
        if (drawn) {
            Vector3 l = boneWorld(s, boneHandL, p->x, p->z, yaw);
            Vector3 r = boneWorld(s, boneHandR, p->x, p->z, yaw);
            snprintf(jbuf, sizeof jbuf,
                     "{\"left_wrist\": [%.4f, %.4f, %.4f], \"right_wrist\": [%.4f, %.4f, %.4f]}",
                     l.x, l.y, l.z, r.x, r.y, r.z);
        }
        am_sync_trace_add_sample(&captureTrace, carryReviewFrame, (double)carryReviewFrame / 30.0,
                                 drawn, s->poseClip, s->t, ap, pp, jbuf);
    }
    turnBall(dt);
    {
        float dist = Vector3Distance(cam.position, ballDrawPos);
        GaelicBallPresentation pres = gaelic_ball_presentation(dist, cam.fovy, (float)GetScreenHeight());
        drawBallLit(ballDrawPos, ballSpinRot, pres.scale);
        if (pres.minor_pixels < GAELIC_BALL_LOCATOR_PX) {
            DrawCircle3D(ballDrawPos, pres.locator_metres, (Vector3){0,1,0}, 90.0f, (Color){255,255,255,90});
            DrawCircle3D(ballDrawPos, pres.locator_metres * 0.92f, (Vector3){0,1,0}, 90.0f, (Color){0,0,0,50});
        }
    }
    drawWeatherFX(cam, (float)GetTime());}

/* ---- match events -> sound + commentary --------------------------------------- */
static const char *teamName(int t) { return game_team_name(t == 0 ? game.home_team : game.away_team); }

static void onGameEvent(GameEvent ev)
{
    directorEvent(ev);
    if (!training) lowerThirdEvent(ev);
    if (training) {
        if (ev == GAME_EVENT_POINT) trainPoints++, trainShots++;
        else if (ev == GAME_EVENT_TWO_POINT) trainPoints += 2, trainShots++;
        else if (ev == GAME_EVENT_GOAL) trainGoals++, trainShots++;
        else if (ev == GAME_EVENT_WIDE || ev == GAME_EVENT_PENALTY_SAVED) trainWides++, trainShots++;
    }
    int t = game.event_team >= 0 ? game.event_team : 0;
    int kt = game.last_release_team >= 0 ? game.last_release_team : t, kp = game.last_release_player;
    if ((ev == GAME_EVENT_POINT || ev == GAME_EVENT_TWO_POINT || ev == GAME_EVENT_GOAL) && game.last_release_team >= 0) t = kt;   /* event_team is the kick-out side */
    const char *T = teamName(t), *O = teamName(1 - t);
    switch (ev) {
    case GAME_EVENT_POINT: {
        const char *o[] = { "%s split the posts - a lovely point from #%d.", "Over the bar! #%d with the point for %s.", "Point for %s, and the Hill is on its feet." };
        int k = GetRandomValue(0, 2);
        if (k == 0) commentarySay(ev, o[0], T, kp + 1); else if (k == 1) commentarySay(ev, o[1], kp + 1, T); else commentarySay(ev, o[2], T);
        scoreFlashT[t & 1] = 1.6f;
        sfxPlay(SND_CHEER, 0.9f); crowdSurge(0.6f, 3.0f);     /* no dance for a point: he turns and jogs out */
        break; }
    case GAME_EVENT_TWO_POINT:
        commentarySay(ev, "From outside the arc! Two points for %s - what a strike from #%d!", T, kp + 1);
        scoreFlashT[t & 1] = 2.0f;
        sfxPlay(SND_ROAR, 1.0f); crowdSurge(0.8f, 4.0f); if (!useMeshy || clipIdx[C_RE_GOAL] < 0) { celebTeam = kt; celebIdx = kp; celebT = 2.6f; }
        if (!training && replayAutoAllowed && replayCount >= 30 && !replayActive && !onlineActive) { replayPending = 1; replayDelay = 0.9f; }
        break;
    case GAME_EVENT_GOAL:
        commentarySay(ev, "GOAL! %s have the green flag waving - #%d buries it!", T, kp + 1);
        scoreFlashT[t & 1] = 2.4f;
        sfxPlay(SND_NET_RATTLE, 1.0f); sfxPlay(SND_ROAR, 1.2f); crowdSurge(1.0f, 5.0f); if (!useMeshy || clipIdx[C_RE_GOAL] < 0) { celebTeam = kt; celebIdx = kp; celebT = 2.6f; }
        if (!training && replayAutoAllowed && replayCount >= 30 && !replayActive && !onlineActive) { replayPending = 1; replayDelay = 0.9f; }
        break;
    case GAME_EVENT_WIDE: commentarySay(ev, "Wide. %s will be disappointed with that one.", O); sfxPlay(SND_GROAN, 0.7f); break;
    case GAME_EVENT_FREE: case GAME_EVENT_FOUL_TACKLE:
        commentarySay(ev, "The referee blows for a free to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_TACKLE_BEHIND:
        commentarySay(ev, "Tackle from behind - free out to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_TACKLE_SHOULDER:
        commentarySay(ev, "Over the shoulder - free out to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_FOUR_STEPS:
        commentarySay(ev, "Overcarried - too many steps, free out to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_ILLEGAL_BOUNCE:
        commentarySay(ev, "Double bounce - free out to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_YELLOW_CARD:
        commentarySay(ev, "Yellow card. #%d of %s goes in the book.", game.card_player + 1, teamName(game.card_team));
        sfxPlay(SND_WHISTLE, 0.8f); sfxPlay(SND_OOH, 0.5f); break;
    case GAME_EVENT_BLACK_CARD:
        commentarySay(ev, "Black card! Cynical from #%d - ten minutes in the bin, %s down to %d.", game.card_player + 1, teamName(game.card_team), game_players_on(&game, game.card_team));
        sfxPlay(SND_WHISTLE, 0.9f); sfxPlay(SND_OOH, 0.8f); crowdSurge(0.5f, 2.0f); break;
    case GAME_EVENT_BLACK_PENALTY:
        commentarySay(ev, "Black card AND a penalty - that pull-down denied a clear goal chance!");
        sfxPlay(SND_WHISTLE, 0.9f); sfxPlay(SND_ROAR, 0.7f); crowdSurge(0.7f, 3.0f); break;
    case GAME_EVENT_RED_CARD: case GAME_EVENT_SECOND_YELLOW:
        commentarySay(ev, ev == GAME_EVENT_RED_CARD ? "Red card! #%d of %s is sent off - you cannot do that." : "That's a second card for #%d of %s - he's off.",
                      game.card_player + 1, teamName(game.card_team));
        sfxPlay(SND_WHISTLE_DOUBLE, 1.0f); sfxPlay(SND_ROAR, 0.6f); crowdSurge(0.7f, 3.0f); break;
    case GAME_EVENT_SIN_BIN_OVER: commentarySay(ev, "The sin bin is over - %s back to full strength.", T); break;
    case GAME_EVENT_ADVANCED_MARK: commentarySay(ev, "Clean catch inside the twenty - advanced mark to %s.", T); sfxPlay(SND_WHISTLE, 0.6f); break;
    case GAME_EVENT_KICKOUT_MARK: commentarySay(ev, "Caught clean from the kick-out - that's a mark for %s.", T); sfxPlay(SND_WHISTLE, 0.6f); break;
    case GAME_EVENT_DISSENT: commentarySay(ev, "Dissent! The free is brought forward fifty metres."); sfxPlay(SND_WHISTLE_DOUBLE, 0.8f); sfxPlay(SND_OOH, 0.6f); break;
    case GAME_EVENT_BACK_PASS: commentarySay(ev, "Back-pass to the keeper - that's a free to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_PUSHED: commentarySay(ev, "Pushed as he bent down for it. Free to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_OVERHELD: commentarySay(ev, "They were all round him and he held on too long. Free to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_GROUND_HAND: commentarySay(ev, "He put his hand on it on the ground. Free to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_HAND_GOAL: commentarySay(ev, "It's in the net, but from the hand - no goal. Free out to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_MARK_EXPIRED: commentarySay(ev, "Fifteen seconds gone on the mark - free to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_SQUARE_BALL: commentarySay(ev, "Square ball - attacker inside the small rectangle, free out to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_TOO_CLOSE: commentarySay(ev, "He never went back from it! The free is brought forward fifty metres."); sfxPlay(SND_WHISTLE_DOUBLE, 0.8f); sfxPlay(SND_OOH, 0.6f); break;
    case GAME_EVENT_PUNCHED: commentarySay(ev, "No room to catch it, so he puts a fist to it!"); sfxPlay(SND_THUD, 0.5f); break;
    case GAME_EVENT_PALMED_DOWN: commentarySay(ev, "Palmed down, and there's a man there for it!"); sfxPlay(SND_OOH, 0.4f); break;
    case GAME_EVENT_PALMED: commentarySay(ev, game_punches(game.last_release_player) ? "Up he goes, and punches it at goal!" : "Up he goes, and palms it at goal!"); sfxPlay(SND_OOH, 0.6f); break;
    case GAME_EVENT_KICK_BLOCKED: if (game.too_close_call > 0.0f) { commentarySay(ev, "Straight into the man in front of him!"); break; }
        commentarySay(ev, "Blocked! Brilliant defending from %s, down on the boot.", T); sfxPlay(SND_CHEER, 0.7f); break;
    case GAME_EVENT_KEEPER_SAVE: commentarySay(ev, "What a save by the %s goalkeeper!", T); sfxPlay(SND_ROAR, 0.55f); crowdSurge(0.5f, 2.0f); break;
    case GAME_EVENT_POST_HIT: commentarySay(ev, "Off the woodwork! Back out into play."); sfxPlay(SND_OOH, 0.65f); break;
    case GAME_EVENT_PENALTY: commentarySay(ev, "Penalty to %s!", T); sfxPlay(SND_WHISTLE_DOUBLE, 0.9f); crowdSurge(0.7f, 4.0f); break;
    case GAME_EVENT_PENALTY_SAVED: commentarySay(ev, "Saved! The keeper guesses right!"); sfxPlay(SND_ROAR, 0.8f); crowdSurge(0.8f, 3.0f); break;
    case GAME_EVENT_HIGH_FIELD: commentarySay(ev, "Great high fielding by %s.", T); sfxPlay(SND_CHEER, 0.4f); break;
    case GAME_EVENT_BREAKING_BALL: commentarySay(ev, "It broke in the air - scramble!"); sfxPlay(SND_OOH, 0.5f); break;
    case GAME_EVENT_TACKLE: commentarySay(ev, "Turnover! %s win it back with a great tackle.", T); sfxPlay(SND_THUD, 0.6f); sfxPlay(SND_CHEER, 0.3f); break;
    case GAME_EVENT_SHOULDER_BARGE: commentarySay(ev, "Fair shoulder from %s - the ball spills loose!", T); sfxPlay(SND_THUD, 0.85f); sfxPlay(SND_OOH, 0.45f); break;
    case GAME_EVENT_ADVANTAGE: commentarySay(ev, "Advantage %s - play on!", T); break;
    case GAME_EVENT_ADVANTAGE_CALLBACK: commentarySay(ev, "No advantage - called back for the free to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_KICKOUT: commentarySay(ev, "Kick-out for %s.", T); break;
    case GAME_EVENT_FORTY_FIVE: commentarySay(ev, "Off a defender - 45 to %s.", T); sfxPlay(SND_WHISTLE, 0.6f); break;
    case GAME_EVENT_SIDELINE: commentarySay(ev, "Out over the sideline, %s ball.", T); break;
    case GAME_EVENT_THROW_IN: commentarySay(ev, "The referee throws it in and we're under way!"); sfxPlay(SND_WHISTLE, 0.9f); crowdSurge(0.5f, 2.0f); break;
    case GAME_EVENT_SOLO_AND_GO: commentarySay(ev, "Quick free taken - solo and go by %s.", T); break;
    case GAME_EVENT_THREE_V_THREE: commentarySay(ev, "Not enough men in each half - free to %s.", T); sfxPlay(SND_WHISTLE, 0.7f); break;
    case GAME_EVENT_THROW_IN_FOUL: commentarySay(ev, "Early entry at the throw-in - free to %s.", T); sfxPlay(SND_WHISTLE, 0.7f); break;
    case GAME_EVENT_SUBSTITUTION: commentarySay(ev, "Fresh legs on for %s!", T); break;
    case GAME_EVENT_BLOOD_SUB: commentarySay(ev, "Temporary blood replacement for %s.", T); break;
    case GAME_EVENT_EXTRA_TIME: commentarySay(ev, "Extra time underway - two ten-minute periods!"); sfxPlay(SND_WHISTLE_LONG, 0.9f); break;
    case GAME_EVENT_SHOOTOUT: commentarySay(ev, "Still level! 11-metre penalty shootout!"); sfxPlay(SND_WHISTLE_LONG, 1.0f); crowdSurge(0.75f, 3.0f); break;
    case GAME_EVENT_SHOOTOUT_WIN: commentarySay(ev, "%s win the penalty shootout!", T); sfxPlay(SND_ROAR, 0.9f); crowdSurge(0.95f, 4.0f); break;
    default: break;
    }
}

/* ---- scripted verification run (--screenshots) ------------------------------ */
static void scenarioCarry(int team, int idx, float x, float z)
{
    GamePlayer *p = &game.players[team][idx];
    game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
    game.card_time = 0;
    p->x = x; p->z = z; p->facing_x = team == 0 ? 1.0f : -1.0f; p->facing_z = 0;
    game.ball_team = team; game.ball_player = idx; game.ball.in_flight = 0;
    game.kickout_in_progress = 0;
    if (team == 0) game_select_player(&game, idx);
    for (int t = 0; t < 2; t++) for (int i = 0; i < GAME_TEAM_SIZE; i++) {
        GamePlayer *q = &game.players[t][i];
        q->action = GAME_ACT_NONE;
        if (!(t == team && i == idx) && fabsf(q->x - x) < 9 && fabsf(q->z - z) < 9) q->z += 12;
    }
}

static void applyCountyKit(int kitSlot, const char *baseFile, CountyColors cc)
{
    Image img = LoadImage(baseFile);
    if (!img.data) {
        kits[kitSlot] = LoadTexture(baseFile);
        return;
    }
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    if (renderCfg.tier == GAA_RENDER_TIER_LAPTOP && img.width > 1024)
        ImageResize(&img, img.width / 2, img.height / 2);
    unsigned char *px = (unsigned char *)img.data;
    int w = img.width, h = img.height;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int i = y * w + x;
            unsigned char r = px[i * 4 + 0], g = px[i * 4 + 1], b = px[i * 4 + 2];
            int weave = ((x + y) & 1) ? 3 : -3;
            if (b > r + 24 && b > g + 10) {
                float lum = (0.299f * r + 0.587f * g + 0.114f * b) / 145.0f;
                float scale = Clamp(lum, 0.35f, 1.35f);
                px[i * 4 + 0] = (unsigned char)Clamp(cc.primary.r * scale + weave, 0.0f, 255.0f);
                px[i * 4 + 1] = (unsigned char)Clamp(cc.primary.g * scale + weave, 0.0f, 255.0f);
                px[i * 4 + 2] = (unsigned char)Clamp(cc.primary.b * scale + weave, 0.0f, 255.0f);
            } else if (r > 170 && g > 130 && b < 110) {
                float lum = (0.299f * r + 0.587f * g + 0.114f * b) / 215.0f;
                float scale = Clamp(lum, 0.45f, 1.25f);
                px[i * 4 + 0] = (unsigned char)Clamp(cc.trim.r * scale + weave, 0.0f, 255.0f);
                px[i * 4 + 1] = (unsigned char)Clamp(cc.trim.g * scale + weave, 0.0f, 255.0f);
                px[i * 4 + 2] = (unsigned char)Clamp(cc.trim.b * scale + weave, 0.0f, 255.0f);
            }
        }
    }
    if (kits[kitSlot].id != 0) UnloadTexture(kits[kitSlot]);
    kits[kitSlot] = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&kits[kitSlot]);
    SetTextureFilter(kits[kitSlot], TEXTURE_FILTER_TRILINEAR);
}

static void rebuildTeamKits(void)
{
    applyCountyKit(KIT_HOME, "assets/textures/kit_home.png", COUNTY_COLORS[homeCounty]);
    applyCountyKit(KIT_AWAY, "assets/textures/kit_home.png", COUNTY_COLORS[awayCounty]);
}

static void replayPush(void)
{
    replayBuf[replayHead] = game;
    replayHead = (replayHead + 1) % REPLAY_CAP;
    if (replayCount < REPLAY_CAP) replayCount++;
}

static void replayStart(void)
{
    if (replayCount < 15 || replayActive) return;
    replaySavedGame = game;
    replayActive = 1;
    replayPending = 0;
    replayClock = 0.0f;
    replayStartIdx = (replayHead - replayCount + REPLAY_CAP) % REPLAY_CAP;
    TraceLog(LOG_INFO, "REPLAY start idx=%d count=%d", replayStartIdx, replayCount);
}

static void replayStop(void)
{
    if (!replayActive) return;
    game = replaySavedGame;
    replayActive = 0;
}

static void newMatch(void)
{
    ga_visual_reset(&releaseVisual);
    lastCarriedTeam = lastCarriedPlayer = -1;
    game_init(&game);
    game_set_teams(&game, homeCounty, awayCounty, 9);
    game.enforce_three_v_three = 1;
    training = 0;
    game.ai_support = 1;                  /* v3.2 support runs + marking */
    game.tactical_ai = 1;                 /* #601 FRC 2025 12-screen, 12v11 & 2pt arc AI */
    game_set_tactical_shape(&game, 0, (homeCounty == 2 || homeCounty == 3) ? GAME_TACTIC_ZONAL_12 :
                            homeCounty == 1 ? GAME_TACTIC_HIGH_PRESS : GAME_TACTIC_TRADITIONAL);
    game_set_tactical_shape(&game, 1, (awayCounty == 2 || awayCounty == 3) ? GAME_TACTIC_ZONAL_12 :
                            awayCounty == 1 ? GAME_TACTIC_HIGH_PRESS : GAME_TACTIC_TRADITIONAL);
    game.use_role_profiles = 1;           /* #584/#585 per-role attributes */
    game.two_v_two_throw_in = 0;          /* Rule 2.1: one from each side, the second men on the sidelines */
    game.keeper_sweeper = 1;              /* #585 sweeper keeper inside 20m */
    game.shoulder_barge = 1;              /* #585 shoulder barge & stumble physics */
    game.advantage_enabled = 1;           /* #586 referee advantage window + call-back */
    game.throw_in_enforce = !benchMode;   /* #602 throw-in early-entry infringement */
    game.extra_time_enabled = !benchMode; /* #602 2x10 min extra time + 11m shootout */
    game.auto_subs_enabled = !benchMode;  /* #602 fresh-legs tactical bench subs */
    /* #825 per-match settings: CPU difficulty + assist profile from the
     * pre-match screen (both games read the same GaaMatchSettings). The
     * frontend's pass-assist choice (F5 / menu) then refines the profile. */
    game_apply_match_settings(&game, &matchSettings);
    game.pass_assist_mode = passAssistMode;
    {
        float wx = weatherMode == GAA_WEATHER_RAIN ? 5.2f : weatherMode == GAA_WEATHER_FLOODLIGHT ? 3.2f :
                   weatherMode == GAA_WEATHER_OVERCAST ? 2.6f : weatherMode == GAA_WEATHER_DUSK ? 2.4f : 1.6f;
        float wz = weatherMode == GAA_WEATHER_RAIN ? 2.8f : weatherMode == GAA_WEATHER_OVERCAST ? 1.4f : 1.1f;
        if (!matchSettings.wind) { wx = 0.0f; wz = 0.0f; }   /* #825 wind off = calm */
        if (!benchMode) game_set_wind(&game, wx, wz);
        else { game.wind_enabled = 0; game.wind_x = 0.0f; game.wind_z = 0.0f; }
        stadiumWindX = game.wind_enabled ? game.wind_x : 1.6f;
        stadiumWindZ = game.wind_enabled ? game.wind_z : 0.7f;
    }
    simAccum = 0.0f;
    simPrevValid = 0;
    simRenderAlpha = 1.0f;
    halfTimeBanner = 0.0f;
    scorebugAnim = 0.0f;
    scoreFlashT[0] = scoreFlashT[1] = 0.0f;
    seasonRecorded = 0;
    replayHead = replayCount = replayActive = replayPending = 0;
    game.on_release = onRelease;
    game.sin_bin_seconds = gaa_sin_bin_real_seconds(gaa_profile_gaelic());
    /* #825 referee strictness: how often dissent adds 50m (normal = today's 5%). */
    game.dissent_chance = matchSettings.referee_strictness == 0 ? 0.02f :
                          matchSettings.referee_strictness == 2 ? 0.12f : 0.05f;
    camMode = Clamp(matchSettings.camera_preset, 0, (int)sizeof(CAM_NAMES) / (int)sizeof(CAM_NAMES[0]) - 1);
    game_start_half(&game, 1);
    clockT = 0; fullTime = 0; celebT = 0;
    for (int i = 0; i < 2 * GAME_TEAM_SIZE; i++) {
        as[i].lastX = game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE].x;
        as[i].lastZ = game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE].z;
        as[i].lastAction = GAME_ACT_NONE;
        as[i].lastActionTime = 0;
        as[i].poseValid = 0;
        as[i].handRelaxEnvelope = 0;
        as[i].grassStain = 0.0f;
        memset(&as[i].matchedAction, 0, sizeof as[i].matchedAction);
        memset(&as[i].hipInertialY, 0, sizeof as[i].hipInertialY);
        memset(&as[i].pairSync, 0, sizeof as[i].pairSync);
    }
}

/* ---- training: you, two team-mates to pass to, and their keeper ---------- */
#define TRAIN_ME 10
static float trainResetT = 0;
static void trainingPlace(void)
{
    scenarioCarry(0, TRAIN_ME, 100.0f, HW);
    game.players[0][8].x = 108; game.players[0][8].z = HW - 14;    /* wide left  */
    game.players[0][12].x = 112; game.players[0][12].z = HW + 12;  /* wide right */
    GamePlayer *k = &game.players[1][0]; k->x = GAME_PITCH_LENGTH - 1.5f; k->z = HW;
    trainResetT = 0;
}
static void newTraining(void)
{
    ga_visual_reset(&releaseVisual);
    newMatch();
    training = 1;
    game.enforce_three_v_three = 0;
    trainPoints = trainGoals = trainShots = trainWides = 0;
    for (int t = 0; t < 2; t++)
        for (int i = 0; i < GAME_TEAM_SIZE; i++) {
            int keep = t == 0 ? (i == TRAIN_ME || i == 8 || i == 12) : (i == 0);
            if (keep) continue;
            GamePlayer *p = &game.players[t][i];
            p->off = 2; p->sin_bin = 0;
            p->x = GAME_PITCH_LENGTH * 0.5f + (t == 0 ? -1.0f : 1.0f) * (7.0f + (float)i * 0.9f);
            p->z = -6.5f;
        }
    for (int i = 0; i < 2 * GAME_TEAM_SIZE; i++) { as[i].lastX = game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE].x; as[i].lastZ = game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE].z; as[i].lastAction = GAME_ACT_NONE; as[i].lastActionTime = 0; as[i].poseValid = 0; as[i].handRelaxEnvelope = 0; memset(&as[i].matchedAction, 0, sizeof as[i].matchedAction); }
    trainingPlace();
    camMode = 2;
}
static void trainingTick(float dt)
{
    /* ball dead, scored, out, with the keeper, or loose for a while -> back to you */
    int lost = game.restart_pending || game.ball_team == 1 || game.card_time > 0;
    int loose = game.ball_team < 0 && !game.ball.in_flight;
    if (lost || loose) trainResetT += dt; else trainResetT = 0;
    if ((lost && trainResetT > 1.6f) || (loose && trainResetT > 5.0f)) {
        GamePlayer *me = &game.players[0][TRAIN_ME];
        float x = Clamp(me->x, 60.0f, GAME_PITCH_LENGTH - 25.0f), z = Clamp(me->z, 8.0f, GAME_PITCH_WIDTH - 8.0f);
        if (game.restart_pending || game.ball_team == 1) { x = 100.0f; z = HW; }
        trainingPlace();
        me->x = x; me->z = z;
    }
    game_select_player(&game, TRAIN_ME);
}
static void drawTrainingHUD(int sw, int sh)
{
    int ty = 66;
    DrawRectangle(sw - 330, ty, 320, 112, (Color){ 0, 0, 0, 170 });
    DrawText("TRAINING", sw - 318, ty + 6, 24, GOLD);
    DrawText(TextFormat("Points %d   Goals %d", trainPoints, trainGoals), sw - 318, ty + 36, 20, RAYWHITE);
    DrawText(TextFormat("Shots %d   Wides/saved %d", trainShots, trainWides), sw - 318, ty + 60, 18, LIGHTGRAY);
    DrawText("Esc: menu   Back/F1: controller test", sw - 318, ty + 86, 15, GRAY);
    int pd = padId >= 0;
    const char *with[] = { pd ? "B" : "R/B", "solo / bounce", pd ? "A" : "E", "hand pass (cyan ring)", pd ? "X hold" : "Space hold", "kick: release for power",
                           pd ? "Y" : "G", "shoot at the posts", pd ? "R2" : "L", "power kick", pd ? "R1" : "Shift", "sprint" };
    const char *without[] = { pd ? "A" : "E/F", "pick up the ball", pd ? "X" : "J", "jump / high catch", pd ? "L1" : "Q", "switch player", pd ? "L-stick" : "WASD", "move" };
    int y = sh - 60 - 6 * 22, px = sw - 340;
    DrawRectangle(px, y - 34, 330, 6 * 22 + 40, (Color){ 0, 0, 0, 160 });
    DrawText(game.has_ball ? "WITH THE BALL" : "WITHOUT THE BALL", px + 10, y - 28, 18, SKYBLUE);
    const char **L = game.has_ball ? with : without;
    int n = game.has_ball ? 6 : 4;
    for (int i = 0; i < n; i++) {
        int bw = MeasureText(L[i * 2], 16) + 14;
        DrawRectangleRounded((Rectangle){ (float)px + 10, (float)(y + i * 22), (float)bw, 19 }, 0.4f, 6, (Color){ 230, 230, 235, 255 });
        DrawText(L[i * 2], px + 17, y + i * 22 + 2, 16, BLACK);
        DrawText(L[i * 2 + 1], px + 20 + bw, y + i * 22 + 2, 16, RAYWHITE);
    }
}

enum { ST_INTRO, ST_MENU, ST_ONLINE, ST_SEASON, ST_PLAY, ST_SETTINGS };
#define INTRO_SECONDS 20.0f

static void drawTitle(int sw, int sh, float t, const char *shot)
{
    float a = Clamp(t * 0.8f, 0, 1);
    if (t < 1.0f) DrawRectangle(0, 0, sw, sh, Fade(BLACK, 1.0f - t));
    DrawRectangle(0, sh - 150, sw, 110, Fade(BLACK, 0.45f * a));
    DrawText("SUNDAY LEAGUE", 60, sh - 142, 56, Fade(GOLD, a));
    DrawText("GAELIC FOOTBALL", 64, sh - 86, 34, Fade(RAYWHITE, a));
    DrawText(TextFormat("%s  v  %s   -   live from HQ", game_team_name(game.home_team), game_team_name(game.away_team)), 470, sh - 78, 20, Fade(LIGHTGRAY, a));
    if (((int)(t * 2)) % 2 == 0) DrawText("Press ENTER / START / A", sw - 330, sh - 132, 22, Fade(RAYWHITE, a));
    DrawRectangle(sw - 150, 16, 134, 26, Fade((Color){ 200, 20, 30, 255 }, 0.9f));
    DrawText(TextFormat("LIVE  %s", shot), sw - 142, 21, 16, RAYWHITE);
}

static void onlineDisconnect(void)
{
    if (npClient) { Np_Leave(npClient); Np_Free(npClient); npClient = NULL; }
    onlineActive = 0;
    onlineStarted = 0;
    onlineRole = -1;
}

static void onlineBeginSession(int mode)
{
    onlineDisconnect();
    snprintf(onlineUserId, sizeof onlineUserId, "gaelic-%d-%d", (int)GetRandomValue(100, 999), homeCounty);
    npClient = Np_New(onlineServerUrl, onlineUserId);
    if (!npClient) {
        snprintf(onlineStatus, sizeof onlineStatus, "Failed to initialise netplay client");
        return;
    }
    if (mode == 1) {
        Np_Create(npClient);
        snprintf(onlineStatus, sizeof onlineStatus, "Creating room on %.120s...", onlineServerUrl);
    } else if (mode == 2) {
        Np_Quick(npClient);
        snprintf(onlineStatus, sizeof onlineStatus, "Searching quick match on %.120s...", onlineServerUrl);
    } else {
        Np_Join(npClient, onlineRoomCode);
        snprintf(onlineStatus, sizeof onlineStatus, "Joining room %s...", onlineRoomCode);
    }
}

static void seasonSaveNow(void)
{
    gaa_season_save_file(&seasonState, gameUserDataFile("gaelic_season.sav"));
}

static void seasonOpenMode(GaaSeasonMode mode)
{
    if (!gaa_season_load_file(&seasonState, gameUserDataFile("gaelic_season.sav")) || seasonState.sport != 1) {
        gaa_season_init(&seasonState, 1, homeCounty, 2026u);
    }
    seasonState.active_mode = mode;
    seasonSaveNow();
    seasonViewTab = 0;
}

static void seasonRecordCompletedMatch(void)
{
    int nh = 0, na = 0;
    if (!seasonActive || seasonRecorded) return;
    if (!gaa_season_next_fixture(&seasonState, &nh, &na, NULL, 0)) return;
    int pg[2][GAA_TEAM_SIZE], pp[2][GAA_TEAM_SIZE], p2[2][GAA_TEAM_SIZE];
    int userIsHome = (nh == seasonState.user_county);
    for (int i = 0; i < GAA_TEAM_SIZE; i++) {
        int hs = userIsHome ? 0 : 1, as = userIsHome ? 1 : 0;
        pg[0][i] = game.player_goals[hs][i];
        pp[0][i] = game.player_points[hs][i];
        p2[0][i] = game.player_two_pointers[hs][i];
        pg[1][i] = game.player_goals[as][i];
        pp[1][i] = game.player_points[as][i];
        p2[1][i] = game.player_two_pointers[as][i];
    }
    int gh = userIsHome ? game.team_goals[0] : game.team_goals[1];
    int ph = userIsHome ? game.team_points[0] : game.team_points[1];
    int t2h = userIsHome ? game.team_two_pointers[0] : game.team_two_pointers[1];
    int ga = userIsHome ? game.team_goals[1] : game.team_goals[0];
    int pa = userIsHome ? game.team_points[1] : game.team_points[0];
    int t2a = userIsHome ? game.team_two_pointers[1] : game.team_two_pointers[0];
    gaa_season_record_match(&seasonState, nh, na, gh, ph, t2h, ga, pa, t2a, pg, pp, p2);
    seasonState.match_settings = matchSettings;     /* #825: saved match summary carries the settings */
    seasonSaveNow();
    seasonRecorded = 1;
}

static void drawOnlineLobby(int sw, int sh)
{
    int cw = 720, ch = 420, cx = sw / 2 - cw / 2, cy = sh / 2 - ch / 2;
    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.55f));
    DrawRectangle(cx, cy, cw, ch, (Color){ 12, 18, 32, 235 });
    DrawRectangleLines(cx, cy, cw, ch, GOLD);
    DrawText("ONLINE LOCKSTEP VS (GAELIC FOOTBALL)", cx + 24, cy + 20, 26, GOLD);
    DrawText(TextFormat("Relay server: %s", onlineServerUrl), cx + 24, cy + 60, 16, LIGHTGRAY);
    DrawText(TextFormat("Your County: %s   (Left/Right to cycle)", game_team_name(homeCounty)), cx + 24, cy + 88, 19, RAYWHITE);
    DrawText(TextFormat("Room Code: [%s]  %s", onlineRoomCode, onlineEditingCode ? "(typing...)" : "(type code or C to edit)"),
             cx + 24, cy + 124, 22, onlineEditingCode ? GOLD : SKYBLUE);

    const NpState *nst = npClient ? Np_State(npClient) : NULL;
    NpPhase ph = nst ? nst->phase : NP_OFFLINE;
    const char *stName = ph == NP_OFFLINE ? "OFFLINE" : ph == NP_CONNECTING ? "CONNECTING" :
                         ph == NP_IDLE ? "IDLE" : ph == NP_QUEUED ? "QUEUED" :
                         ph == NP_LOBBY ? "IN LOBBY" : ph == NP_COUNTDOWN ? "STARTING" : "IN MATCH";
    DrawText(TextFormat("Status: %s", stName), cx + 24, cy + 172, 20, ph == NP_OFFLINE ? LIGHTGRAY : LIME);
    DrawText(nst && nst->status[0] ? nst->status : onlineStatus, cx + 24, cy + 204, 18, RAYWHITE);
    if (nst && nst->room[0]) {
        DrawText(TextFormat("SHARE ROOM CODE: %s   (Slot %d)", nst->room, nst->slot + 1), cx + 24, cy + 240, 28, GOLD);
    }
    DrawText("[H] Host Room   [Q] Quick Match   [J] Join Code   [Esc] Back", cx + 24, cy + 328, 19, YELLOW);
    DrawText("Tip: pass --server ws://host:3000/gaelic to connect to a LAN/remote relay.", cx + 24, cy + 364, 15, GRAY);
}

static void drawSeasonHub(int sw, int sh)
{
    int cw = 840, ch = 530, cx = sw / 2 - cw / 2, cy = sh / 2 - ch / 2;
    const char *title = seasonState.active_mode == GAA_SEASON_CHAMPIONSHIP ? "ALL-IRELAND FOOTBALL CHAMPIONSHIP" : "NATIONAL FOOTBALL LEAGUE - DIV 1";
    int nextH = -1, nextA = -1;
    char nextLbl[64] = "";
    int hasNext = gaa_season_next_fixture(&seasonState, &nextH, &nextA, nextLbl, sizeof nextLbl);

    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.55f));
    DrawRectangle(cx, cy, cw, ch, (Color){ 10, 18, 28, 240 });
    DrawRectangleLines(cx, cy, cw, ch, GOLD);
    DrawText(title, cx + 24, cy + 18, 26, GOLD);
    DrawText(TextFormat("Managing: %s   |   W:%d D:%d L:%d   |   [1] Fixtures  [2] Table  [3] Top Scorers",
                        game_team_name(seasonState.user_county), seasonState.wins, seasonState.draws, seasonState.losses),
             cx + 24, cy + 54, 18, SKYBLUE);

    int champ = seasonState.active_mode == GAA_SEASON_CHAMPIONSHIP ? seasonState.champ_champion : seasonState.league_champion;
    if (champ >= 0) {
        DrawRectangle(cx + 24, cy + 88, cw - 48, 48, (Color){ 28, 72, 34, 230 });
        DrawRectangleLines(cx + 24, cy + 88, cw - 48, 48, GOLD);
        DrawText(TextFormat("SAM MAGUIRE / LEAGUE CHAMPIONS: %s!   (Press N for new season)",
                            game_team_name(champ)),
                 cx + 36, cy + 101, 20, GOLD);
    }

    int y0 = cy + 150;
    if (seasonViewTab == 0) {
        if (seasonState.active_mode == GAA_SEASON_CHAMPIONSHIP) {
            DrawText(TextFormat("CHAMPIONSHIP BRACKET - %s", gaa_season_champ_round_name(seasonState.champ_round)), cx + 24, y0, 20, GOLD);
            int row = 0;
            for (int r = 0; r < GAA_CHAMP_ROUNDS && row < 8; r++) {
                for (int k = 0; k < 2 && row < 8; k++) {
                    const GaaBracketTie *t = &seasonState.champ_ties[r][k];
                    if (t->home < 0 || t->away < 0) continue;
                    char score[32] = "vs";
                    if (t->played) snprintf(score, sizeof score, "%d-%02d - %d-%02d", t->home_goals, t->home_points, t->away_goals, t->away_points);
                    int isUser = (t->home == seasonState.user_county || t->away == seasonState.user_county);
                    DrawText(TextFormat("%-18s %-13s %-14s %s", gaa_season_champ_round_name(r), game_team_name(t->home), score, game_team_name(t->away)),
                             cx + 24, y0 + 28 + row * 30, 18, isUser ? YELLOW : RAYWHITE);
                    row++;
                }
            }
        } else {
            DrawText(TextFormat("NATIONAL LEAGUE - ROUND %d / %d", seasonState.league_round + 1, GAA_SEASON_LEAGUE_ROUNDS + 1), cx + 24, y0, 20, GOLD);
            if (hasNext) DrawText(TextFormat("Next Fixture: %s  (%s v %s)", nextLbl, game_team_name(nextH), game_team_name(nextA)), cx + 24, y0 + 36, 22, YELLOW);
            if (seasonState.league_final.home >= 0 && seasonState.league_final.away >= 0) {
                const GaaBracketTie *lf = &seasonState.league_final;
                DrawText(TextFormat("League Final: %s v %s%s", game_team_name(lf->home), game_team_name(lf->away),
                                    lf->played ? TextFormat("  (%d-%02d - %d-%02d)", lf->home_goals, lf->home_points, lf->away_goals, lf->away_points) : ""),
                         cx + 24, y0 + 76, 20, GOLD);
            }
        }
    } else if (seasonViewTab == 1) {
        GaaLeagueRow st[GAA_TEAM_COUNT];
        gaa_season_league_table(&seasonState, st);
        DrawText("COUNTY          P   W   D   L    SD   PTS", cx + 24, y0, 20, GOLD);
        for (int i = 0; i < GAA_TEAM_COUNT; i++) {
            DrawText(TextFormat("%-13s  %2d  %2d  %2d  %2d  %+4d   %2d",
                                game_team_name(st[i].county), st[i].played, st[i].won, st[i].drawn, st[i].lost,
                                st[i].score_diff, st[i].league_points),
                     cx + 24, y0 + 30 + i * 34, 20, st[i].county == seasonState.user_county ? GOLD : RAYWHITE);
        }
    } else {
        GaaScorerStat top[8];
        int n = gaa_season_top_scorers(&seasonState, top, 8);
        DrawText("TOP SCORERS (incl. 2-Pointers)", cx + 24, y0, 20, GOLD);
        for (int i = 0; i < n; i++) {
            int tot = top[i].goals * 3 + top[i].points;
            int pi = top[i].jersey - 1;
            if (pi < 0 || pi >= GAME_TEAM_SIZE) pi = 0;
            DrawText(TextFormat("%d. %-12s #%-2d %-12s   %d-%02d (%d pts, %d 2pt)",
                                i + 1, game_team_name(top[i].county), top[i].jersey,
                                COUNTY_SURNAMES[top[i].county][pi],
                                top[i].goals, top[i].points, tot, top[i].two_pointers),
                     cx + 24, y0 + 30 + i * 30, 18, RAYWHITE);
        }
        if (n == 0) DrawText("No scores recorded yet - play a match!", cx + 24, y0 + 34, 19, GRAY);
    }

    if (hasNext) {
        DrawText(TextFormat("[Enter/Space] Play: %s v %s    [S] Sim AI Round    [N] Reset    [Esc] Menu",
                            game_team_name(nextH), game_team_name(nextA)),
                 cx + 24, cy + ch - 42, 17, LIME);
    } else {
        DrawText("[S] Sim AI Round    [N] New Season    [Esc] Menu", cx + 24, cy + ch - 42, 18, LIME);
    }
}

static int menuSel = 0;
#define MENU_N 13
static void drawMenu(int sw, int sh)
{
    const char *items[MENU_N] = {
        "PLAY MATCH (1P VS AI)",
        "2P LOCAL MATCH",
        "ONLINE VS (NETPLAY)",
        "ALL-IRELAND CHAMPIONSHIP",
        "NATIONAL LEAGUE",
        "TRAINING",
        TextFormat("HOME: %s", game_team_name(homeCounty)),
        TextFormat("AWAY: %s", game_team_name(awayCounty)),
        "CONTROLLER TEST",
        TextFormat("GRAPHICS: %s", renderCfg.name),
        TextFormat("WEATHER: %s", weatherCfg.name),
        "MATCH SETTINGS",
        "QUIT"
    };
    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.35f));
    DrawText("SUNDAY LEAGUE", sw / 2 - MeasureText("SUNDAY LEAGUE", 56) / 2, 30, 56, GOLD);
    DrawText("GAELIC FOOTBALL", sw / 2 - MeasureText("GAELIC FOOTBALL", 28) / 2, 90, 28, RAYWHITE);
    for (int i = 0; i < MENU_N; i++) {
        int w = MeasureText(items[i], 24), y = 132 + i * 35;
        if (i == menuSel) DrawRectangle(sw / 2 - 260, y - 5, 520, 34, Fade((Color){ 30, 66, 150, 255 }, 0.9f));
        if (i == 6 || i == 7) {
            CountyColors cc = COUNTY_COLORS[i == 6 ? homeCounty : awayCounty];
            DrawRectangle(sw / 2 - 246, y + 2, 16, 20, cc.primary);
            DrawRectangleLines(sw / 2 - 246, y + 2, 16, 20, cc.trim);
        }
        DrawText(items[i], sw / 2 - w / 2, y, 24, i == menuSel ? GOLD : RAYWHITE);
    }
    const char *st = padStatusText();
    DrawText(st, sw / 2 - MeasureText(st, 17) / 2, 600, 17, padId >= 0 ? LIME : (Color){ 255, 140, 110, 255 });
    const char *hint = menuSel == 9 ? "Left/Right, A or F2: Laptop (60fps iGPU) <-> Broadcast (HDR + soft shadows)." :
                       menuSel == 10 ? "Left/Right, A or F7: Day / Dusk / Floodlit Night / Rain." :
                       menuSel == 11 ? "Match length, difficulty, assists, wind, referee, camera. D-pad and A are enough." :
                       (menuSel == 6 || menuSel == 7) ? "Left/Right or A to pick county kit & colours." :
                       "Up/Down or D-pad, Enter / A to select.  F2 graphics  F3 FPS  F5 pass  F6 replay  F7 weather";
    DrawText(hint, sw / 2 - MeasureText(hint, 17) / 2, 626, 17, GRAY);
}

/* ---- #825 pre-match settings screen (keyboard + pad; pad alone suffices) ---- */
static int settingsSel = 0;
static int settingsSub = 0;   /* #826: 0 = rows, 1 = calibration, 2 = remap */
#define SETTINGS_N 11
static void drawSettings(int sw, int sh)
{
    /* #826: the pad rows (6..10) drive pads[0].cfg; every change persists
     * to the per-GUID pad_settings.txt via padSaveProfile. */
    PadConfig *pc = &pads[0].cfg;
    if (settingsSub == 1) { padDrawCalibrationPage(sw, sh); return; }
    if (settingsSub == 2) { padDrawRemapPage(sw, sh); return; }
    static const char *rowName[SETTINGS_N] = {
        "DIFFICULTY", "ASSISTS", "MATCH LENGTH", "WIND", "REFEREE", "CAMERA",
        "RUMBLE", "RUMBLE INTENSITY", "TEST RUMBLE", "PAD CALIBRATION", "BUTTON REMAP"
    };
    char val[SETTINGS_N][48];
    const char *refName[3] = { "Lenient", "Normal (today)", "Strict" };
    const char *lenName[3] = { "10 min/half", "20 min/half", "35 min/half (today)" };
    int li = matchSettings.match_minutes <= 10 ? 0 : matchSettings.match_minutes <= 20 ? 1 : 2;
    snprintf(val[0], sizeof val[0], "%s%s", gaa_difficulty_name(matchSettings.difficulty),
             matchSettings.difficulty == GAA_DIFFICULTY_AFL ? " (today)" : "");
    snprintf(val[1], sizeof val[1], "%s%s", gaa_assist_profile_name(matchSettings.assists),
             matchSettings.assists == GAA_ASSISTS_STANDARD ? " (today)" : "");
    snprintf(val[2], sizeof val[2], "%s", lenName[li]);
    snprintf(val[3], sizeof val[3], "%s", matchSettings.wind ? "On (today)" : "Off");
    snprintf(val[4], sizeof val[4], "%s", refName[matchSettings.referee_strictness]);
    snprintf(val[5], sizeof val[5], "%s", CAM_NAMES[matchSettings.camera_preset >= 0 && matchSettings.camera_preset <= 5 ? matchSettings.camera_preset : 0]);
    snprintf(val[6], sizeof val[6], "%s", pc->rumble_enabled ? "On (today)" : "Off");
    snprintf(val[7], sizeof val[7], "%d%%", (int)(pc->rumble_intensity * 100.0f + 0.5f));
    snprintf(val[8], sizeof val[8], "%s", padId >= 0 ? "Press A to fire GOAL" : "no pad");
    snprintf(val[9], sizeof val[9], "%s", "Open >");
    snprintf(val[10], sizeof val[10], "%s", "Open >");
    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.45f));
    DrawText("MATCH SETTINGS", sw / 2 - MeasureText("MATCH SETTINGS", 44) / 2, 30, 44, GOLD);
    for (int i = 0; i < SETTINGS_N; i++) {
        int y = 106 + i * 46;
        if (i == settingsSel) DrawRectangle(sw / 2 - 320, y - 8, 640, 40, Fade((Color){ 30, 66, 150, 255 }, 0.9f));
        DrawText(rowName[i], sw / 2 - 292, y, 23, i == settingsSel ? GOLD : RAYWHITE);
        DrawText(val[i], sw / 2 + 40, y, 23, i == settingsSel ? GOLD : LIGHTGRAY);
    }
    char settingsLine[160];
    gaa_match_settings_summary(&matchSettings, settingsLine, sizeof settingsLine);
    DrawText(settingsLine, sw / 2 - MeasureText(settingsLine, 18) / 2, 624, 18, SKYBLUE);
    const char *hint = "D-pad Up/Down rows, Left/Right values (keyboard arrows/WASD too).  A / Enter / B / Esc back";
    DrawText(hint, sw / 2 - MeasureText(hint, 17) / 2, 652, 17, GRAY);
    const char *st = padStatusText();
    DrawText(st, sw / 2 - MeasureText(st, 17) / 2, 674, 17, padId >= 0 ? LIME : (Color){ 255, 140, 110, 255 });
}

/* ---- settings / dual-tier graphics --------------------------------------------- */
static void loadSettings(void)
{
    applyRenderTier(GAA_RENDER_TIER_LAPTOP, 0);
    weatherMode = GAA_WEATHER_DAY;
    weatherCfg = gaa_weather_config_for_mode(weatherMode);
    tierAutoMode = 1;
    tierUserLocked = 0;
    gaa_match_settings_default(&matchSettings);     /* #825 today's defaults */
    const char *settingsPath = gameUserDataFile("settings.txt");
    char *t = FileExists(settingsPath) ? LoadFileText(settingsPath) : NULL;
    if (t) {
        const char *rt = strstr(t, "render_tier=");
        if (rt) {
            char buf[32] = { 0 };
            int bi = 0;
            rt += 12;
            while (rt[bi] && rt[bi] != '\n' && rt[bi] != '\r' && bi < 30) { buf[bi] = rt[bi]; bi++; }
            GaaRenderTier parsed = GAA_RENDER_TIER_LAPTOP;
            if (gaa_render_tier_parse(buf, &parsed)) applyRenderTier(parsed, 1);
        } else {
            const char *q = strstr(t, "quality=");
            if (q) {
                int lq = Clamp(atoi(q + 8), 0, 2);
                applyRenderTier(gaa_render_tier_from_quality(lq), 0);
                gfxQuality = lq;
            }
        }
        const char *wm = strstr(t, "weather=");
        if (wm) {
            char buf[32] = { 0 };
            int bi = 0;
            wm += 8;
            while (wm[bi] && wm[bi] != '\n' && wm[bi] != '\r' && bi < 30) { buf[bi] = wm[bi]; bi++; }
            GaaWeatherMode pw = GAA_WEATHER_DAY;
            if (gaa_weather_parse(buf, &pw)) {
                weatherMode = pw;
                weatherCfg = gaa_weather_config_for_mode(pw);
            }
        }
        const char *ta = strstr(t, "tier_auto=");
        if (ta && atoi(ta + 10) == 1) { tierAutoMode = 1; tierUserLocked = 0; }
        const char *hc = strstr(t, "home="); if (hc) homeCounty = ((atoi(hc + 5) % GAME_TEAM_COUNT) + GAME_TEAM_COUNT) % GAME_TEAM_COUNT;
        const char *ac = strstr(t, "away="); if (ac) awayCounty = ((atoi(ac + 5) % GAME_TEAM_COUNT) + GAME_TEAM_COUNT) % GAME_TEAM_COUNT;
        const char *pa = strstr(t, "pass_assist="); if (pa) passAssistMode = Clamp(atoi(pa + 12), 0, 2);
        /* #825 match settings (missing keys keep today's defaults). */
        {
            const char *p;
            if ((p = strstr(t, "diff="))) matchSettings.difficulty = (GaaDifficulty)Clamp(atoi(p + 5), 0, GAA_DIFFICULTY_COUNT - 1);
            if ((p = strstr(t, "assists="))) { matchSettings.assists = (GaaAssistProfile)Clamp(atoi(p + 8), 0, GAA_ASSISTS_COUNT - 1);
                passAssistMode = matchSettings.assists == GAA_ASSISTS_SIMULATION ? 2 : 0; }
            if ((p = strstr(t, "halflen="))) matchSettings.match_minutes = Clamp(atoi(p + 8), 5, 35);
            if ((p = strstr(t, "wind="))) matchSettings.wind = Clamp(atoi(p + 5), 0, 1);
            if ((p = strstr(t, "ref="))) matchSettings.referee_strictness = Clamp(atoi(p + 4), 0, 2);
            if ((p = strstr(t, "cam="))) matchSettings.camera_preset = Clamp(atoi(p + 4), 0, 5);
        }
        if (strstr(t, "skin=cpu")) forceCpuSkin = 1;
        UnloadFileText(t);
    }
}
static void saveSettings(void)
{
    SaveFileText(gameUserDataFile("settings.txt"),
                 (char *)TextFormat("render_tier=%s\ntier_auto=%d\nquality=%d\nweather=%s\nskin=%s\nhome=%d\naway=%d\npass_assist=%d\ndiff=%d\nassists=%d\nhalflen=%d\nwind=%d\nref=%d\ncam=%d\n",
                                    gaa_render_tier_id(renderTier), tierAutoMode ? 1 : 0,
                                    gfxQuality, gaa_weather_id(weatherMode), forceCpuSkin ? "cpu" : "gpu",
                                    homeCounty, awayCounty, passAssistMode,
                                    (int)matchSettings.difficulty, (int)matchSettings.assists,
                                    matchSettings.match_minutes, matchSettings.wind,
                                    matchSettings.referee_strictness, matchSettings.camera_preset));
}
/* F4: switch character skinning GPU <-> CPU at runtime (whichever is faster on this PC) */
static void setSkinMode(int gpu, int save)
{
    if (!haveModel || !haveLit) return;
    if (gpu && !gpuSkinAvailable) { commentarySay(0, "GPU skinning is not available here"); return; }
    gpuSkin = gpu; forceCpuSkin = !gpu;
    for (int m = 0; m < model.materialCount; m++) model.materials[m].shader = gpuSkin ? skinShader : litShader;
    if (gpuSkin)   /* the CPU path wrote posed vertices into the VBOs: restore the bind pose */
        for (int i = 0; i < model.meshCount; i++) {
            Mesh *me = &model.meshes[i];
            rlUpdateVertexBuffer(me->vboId[0], me->vertices, me->vertexCount * 3 * sizeof(float), 0);
            if (me->normals) rlUpdateVertexBuffer(me->vboId[2], me->normals, me->vertexCount * 3 * sizeof(float), 0);
        }
    if (save) saveSettings();
    commentarySay(0, "Character skinning: %s (F4 to switch, F3 to compare FPS)", gpuSkin ? "GPU" : "CPU");
}
static void setRenderTier(GaaRenderTier tier, int save)
{
    GaaRenderTier prev = renderTier;
    applyRenderTier(tier, save);
    if (haveModel && prev != tier) rebuildTeamKits();
    if (save) saveSettings();
    commentarySay(0, "Graphics: %s (%s)", renderCfg.name,
                  tier == GAA_RENDER_TIER_BROADCAST ? "HDR Bloom + Soft Shadows" : "60fps iGPU + AgX + FXAA");
}
static void toggleRenderTier(int save)
{
    setRenderTier(renderTier == GAA_RENDER_TIER_LAPTOP ? GAA_RENDER_TIER_BROADCAST : GAA_RENDER_TIER_LAPTOP, save);
}
static void cycleWeather(int dir, int save)
{
    int next = ((int)weatherMode + dir + GAA_WEATHER_COUNT) % GAA_WEATHER_COUNT;
    applyWeatherMode((GaaWeatherMode)next);
    float wx = weatherMode == GAA_WEATHER_RAIN ? 5.2f : weatherMode == GAA_WEATHER_FLOODLIGHT ? 3.2f :
               weatherMode == GAA_WEATHER_OVERCAST ? 2.6f : weatherMode == GAA_WEATHER_DUSK ? 2.4f : 1.6f;
    float wz = weatherMode == GAA_WEATHER_RAIN ? 2.8f : weatherMode == GAA_WEATHER_OVERCAST ? 1.4f : 1.1f;
    if (!onlineActive && !benchMode) game_set_wind(&game, wx, wz);
    stadiumWindX = game.wind_enabled ? game.wind_x : wx;
    stadiumWindZ = game.wind_enabled ? game.wind_z : wz;
    if (save) saveSettings();
    commentarySay(0, "Weather: %s (F7 to change)", weatherCfg.name);
}

static void renderDynamicPlayerShadows(Vector3 focus)
{
    if (!beginPlayerShadowPass(focus)) return;
    float halfSpan = (renderCfg.player_shadow_span > 1.0f ? renderCfg.player_shadow_span : 96.0f) * 0.56f;
    for (int team = 0; team < 2; team++) {
        for (int i = 0; i < GAME_TEAM_SIZE; i++) {
            const GamePlayer *p = &game.players[team][i];
            if (p->off) continue;
            float px, pz;
            interpPlayerPos(team, i, &px, &pz);
            if (fabsf(px - focus.x) > halfSpan || fabsf(pz - focus.z) > halfSpan) continue;
            const AnimState *s = &as[team * GAME_TEAM_SIZE + i];
            float yaw = s->yawInit ? s->bodyYaw : yawOf(p->facing_x, p->facing_z);
            float stride = fminf(s->speed / 6.0f, 1.0f) * 0.24f * sinf(s->t * 9.0f);
            float fx = sinf(yaw), fz = cosf(yaw), rx = cosf(yaw), rz = -sinf(yaw);
            Vector3 wp = W(px, 0.0f, pz);
            DrawCylinder((Vector3){ wp.x + rx * 0.14f + fx * stride, 0.05f, wp.z + rz * 0.14f + fz * stride }, 0.11f, 0.12f, 0.85f, 6, BLACK);
            DrawCylinder((Vector3){ wp.x - rx * 0.14f - fx * stride, 0.05f, wp.z - rz * 0.14f - fz * stride }, 0.11f, 0.12f, 0.85f, 6, BLACK);
            DrawCylinder((Vector3){ wp.x, 0.85f, wp.z }, 0.24f, 0.20f, 0.72f, 8, BLACK);
            DrawSphere((Vector3){ wp.x, 1.70f, wp.z }, 0.14f, BLACK);
        }
    }
    if (!game.ball.in_flight || game.ball.height < 8.0f) {
        DrawSphere(W(game.ball.x, BALL_R + game.ball.height, game.ball.z), BALL_R * 1.4f, BLACK);
    }
    endPlayerShadowPass();
}

static void drawPerf(int sw)
{
    int x = sw - 320, y = 186;
    int h = (onlineActive && npClient) ? 236 : 196;
    DrawRectangle(x, y, 310, h, (Color){ 0, 0, 0, 195 });
    int fps = GetFPS();
    DrawText(TextFormat("%d FPS  (%.1f ms)", fps, pFrame), x + 10, y + 8, 24, fps >= 55 ? LIME : fps >= 30 ? YELLOW : RED);
    DrawText(TextFormat("tier %s (F2)  %s (F7)  skin %s (F4)", renderCfg.short_name, weatherCfg.name, gpuSkin ? "GPU" : "CPU"), x + 10, y + 38, 15, RAYWHITE);
    DrawText(TextFormat("scale %.0f%%  %s%s%s", renderCfg.render_scale * 100.0f, renderCfg.agx_tonemap ? "AgX+FXAA" : "Raw",
                        renderCfg.bloom ? "+Bloom" : "", (renderCfg.ssao && postDepthTexOk) ? "+SSAO" : ""), x + 10, y + 56, 14, SKYBLUE);
    if (skinBanner) {
        const char *lab = gpuSkin ? "GPU SKIN" : "CPU SKIN";
        DrawRectangle(12, 78, 220, 36, (Color){ 0, 0, 0, 180 });
        DrawText(lab, 22, 86, 28, gpuSkin ? (Color){ 120, 255, 160, 255 } : (Color){ 255, 210, 80, 255 });
    }
    DrawText(TextFormat("game update  %5.2f ms", pUpdate), x + 10, y + 78, 15, LIGHTGRAY);
    DrawText(TextFormat("skin/pose    %5.2f ms  (%d chars)", pSkin, skinnedThisFrame), x + 10, y + 96, 15, LIGHTGRAY);
    DrawText(TextFormat("3D submit    %5.2f ms", pWorld), x + 10, y + 114, 15, LIGHTGRAY);
    DrawText(TextFormat("HUD          %5.2f ms", pHud), x + 10, y + 132, 15, LIGHTGRAY);
    DrawText(TextFormat("GPU+swap     %5.2f ms", pSwap), x + 10, y + 150, 15, LIGHTGRAY);
    DrawText(TextFormat("%dx%d  drop %d/%.2fs  F3", GetRenderWidth(), GetRenderHeight(),
                        game.sim_dropped_steps, game.sim_dropped_seconds),
             x + 10, y + 170, 13, game.sim_dropped_steps ? ORANGE : GRAY);
    if (onlineActive && npClient) {
        const NpState *nst = Np_State(npClient);
        DrawText(TextFormat("net: rtt %.0fms jit %.0fms delay %df", nst->rttMs, nst->jitterMs, nst->delay),
                 x + 10, y + 190, 14, SKYBLUE);
        DrawText(TextFormat("sim frame %d  %s", nst->frame,
                            nst->peerHeld ? "PEER HOLD" : nst->slow ? "SLOW PEER" : nst->waiting ? "WAIT INPUT" : "LOCKED 60Hz"),
                 x + 10, y + 208, 14, (nst->slow || nst->peerHeld) ? ORANGE : LIME);
    }
}

/* ---- --broadcast-demo: one continuous passage, for the video --------------------- *
 *
 * #695's acceptance asks for a continuous passage showing the cuts, a replay and the
 * overlays in sequence. None of that can be proved by a still, so this mode just plays
 * gaelic football: a real match, the director cutting on the events the match produces,
 * automatic replays after scores, the lower-thirds and the restart and break captions,
 * with the control legend hidden because this is a broadcast and not a screenshot. The
 * recording itself is ffmpeg over an X server in CI; the game only has to be watchable
 * and to say, at the end, what it showed.
 */
#define BROADCAST_DEMO_SECONDS 45.0

static void shotScriptBroadcastDemo(int frame, double sinceStart, int *state, float *stateT, int *introDemo)
{
    (void)stateT;
    if (frame == 2) {
        newMatch(); *state = ST_PLAY; *introDemo = 1; demo = 1;
        showPerf = 0; gfxQuality = 1; camMode = 0; directorOn = 1;
        TraceLog(LOG_INFO, "BROADCAST demo start seconds=%.0f", BROADCAST_DEMO_SECONDS);
    }
    /* A 45-second passage may contain no goal, and the replay is half of what this
       video exists to show, so the demo asks for one at 20 s and 36 s if the match has
       not given it one. That is a presentation choice about a recording, not a rule of
       the game: it starts a replay, it does not change the match. */
    {
        static int asked;
        double at = asked == 0 ? 20.0 : asked == 1 ? 36.0 : 1e9;
        if (sinceStart >= at && !replayActive) {
            replayStart();
            TraceLog(LOG_INFO, "BROADCAST demo asks for replay %d at t=%.1f", asked + 1, sinceStart);
            asked++;
        }
    }
    if (frame % 120 == 0 && frame) {
        TraceLog(LOG_INFO, "BROADCAST demo t=%.1f half=%d score=%d-%02d v %d-%02d cuts=%u",
                 sinceStart, game.half, game.team_goals[0], game.team_points[0],
                 game.team_goals[1], game.team_points[1], director.cuts);
    }
    if (sinceStart >= BROADCAST_DEMO_SECONDS) {
        TraceLog(LOG_INFO, "BROADCAST demo end t=%.1f cuts=%u shown_cards=%u shown_restarts=%u shown_breaks=%u",
                 sinceStart, director.cuts, lowerThird.shown, setPiece.shown, periodSeq.shown);
        TraceLog(LOG_INFO, "BROADCAST demo fulltime=%d", fullTime);
        CloseWindow();
        exit(0);
    }
}

/* ---- --shot-director: what the director puts on screen for each kind of event -- *
 *
 * The shots are taken two frames after the event, because TakeScreenshot reads the
 * frame that was drawn. The events are fired through onGameEvent - the same call the
 * match makes when the sim emits one - so what is being photographed is the real
 * presentation path, not a mock of it. They are spaced further apart than the
 * director's holds, so each cut is a new decision rather than a refusal, and the
 * scene is re-asserted every frame so a real score cannot land between two scripted
 * ones.
 */
#define DIRECTOR_SHOT_COUNT 4
static int directorShotMode;
static const char *directorShotDir;
static void shotScriptDirector(int frame, int *state, float *stateT, int *introDemo)
{
    static const GameEvent events[ DIRECTOR_SHOT_COUNT ] = {
        GAME_EVENT_GOAL, GAME_EVENT_BLACK_CARD, GAME_EVENT_HIGH_FIELD, GAME_EVENT_POINT
    };
    static const int at[ DIRECTOR_SHOT_COUNT ] = { 10, 270, 500, 640 };
    static int shot;
    (void)stateT;
    if (frame == 2) {
        newMatch(); *state = ST_PLAY; *introDemo = 1; demo = 1;
        showPerf = 0; gfxQuality = 1; camMode = 0;
        directorOn = 1; directorLock = 0; bc_director_init(&director); directorShot = BC_SHOT_PLAY;
        MakeDirectory(directorShotDir);
        if (!ChangeDirectory(directorShotDir))
            TraceLog(LOG_WARNING, "DIRECTOR cannot enter %s, frames go beside the binary", directorShotDir);
        TraceLog(LOG_INFO, "DIRECTOR shots -> %s", GetWorkingDirectory());
    }
    /* The scene, held every frame. The match tick keeps writing the ball, so the
       layout the shots frame is re-asserted here, after the tick and before the
       camera is computed. Game coordinates run 0..2HL across the pitch and W()
       subtracts HL to reach the world, so the goal line is game x = 2HL. */
    game.ball.x = 2.0f * HL - 12.0f; game.ball.z = HW; game.ball.height = BALL_R;
    game.ball.velocity_x = game.ball.velocity_y = game.ball.velocity_z = 0.0f;
    game.ball.in_flight = 0; game.ball_team = -1; game.ball_player = -1;
    game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
    game.players[0][9].x = game.ball.x - 0.9f;  game.players[0][9].z = game.ball.z + 0.7f;
    game.players[0][10].x = game.ball.x - 3.2f; game.players[0][10].z = game.ball.z - 1.6f;
    game.players[1][4].x = game.ball.x + 1.2f;  game.players[1][4].z = game.ball.z - 0.9f;
    game.players[1][5].x = game.ball.x + 2.6f;  game.players[1][5].z = game.ball.z + 2.4f;
    game.referee.x = game.ball.x - 1.8f; game.referee.z = game.ball.z - 1.3f;
    game.card_team = 0; game.card_player = 9;
    /* The renderer interpolates between the last two ticks, and the last tick ran
       before this script did. Making the snapshot agree is what puts the subject
       where the camera looks. */
    simPrevGame = game;

    if (shot < DIRECTOR_SHOT_COUNT) {
        if (frame == at[shot]) {
            TraceLog(LOG_INFO, "DIRECTOR fire event=%s", bc_event_name(directorKind(events[shot])));
            onGameEvent(events[shot]);
        }
        if (frame == at[shot] + 2) {
            char path[64];
            snprintf(path, sizeof path, "shot-%03d.png", shot);
            TakeScreenshot(path);
            TraceLog(LOG_INFO, "DIRECTOR shot %s shot=%s cuts=%u refused=%u cam %.1f %.1f %.1f -> %.1f %.1f %.1f fovy %.0f",
                      path, bc_shot_name(director.shot), director.cuts, director.refused,
                      cam.position.x, cam.position.y, cam.position.z,
                      cam.target.x, cam.target.y, cam.target.z, cam.fovy);
            shot++;
        }
    }
    if (frame > at[DIRECTOR_SHOT_COUNT - 1] + 40) { CloseWindow(); exit(0); }
}

#define LOWER_SHOT_COUNT 4

/* ---- --shot-lower: the lower-third cards ----------------------------------------- *
 *
 * Two frames of one card (mid-slide and settled) and two more events: a yellow card
 * after the goal card has gone, and a substitution fired *while* the yellow card is
 * still on screen - the takeover is a rule of the module, so it gets a picture rather
 * than a sentence in a commit message.
 */
static int lowerShotMode;
static const char *lowerShotDir;
static void lowerShotTake(int idx)
{
    char path[64];
    snprintf(path, sizeof path, "shot-%03d.png", idx);
    TakeScreenshot(path);
    TraceLog(LOG_INFO, "LOWER shot %s title=\"%s\" sub=\"%s\" env=%.2f shown=%u interrupted=%u",
              path, lowerThird.title, lowerThird.subtitle, lt_envelope(&lowerThird),
              lowerThird.shown, lowerThird.interrupted);
}
static void shotScriptLower(int frame, int *state, float *stateT, int *introDemo)
{
    /* The cards and the shots are timed against the module's own envelope, not against
       frame numbers: under software GL the renderer does not run at sixty frames a
       second, and a card whose evidence depends on the frame rate is not evidence. */
    static int phase, wait;
    (void)stateT;
    if (frame == 2) {
        newMatch(); *state = ST_PLAY; *introDemo = 1; demo = 1;
        showPerf = 0; gfxQuality = 1; camMode = 0; directorOn = 0;
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        MakeDirectory(lowerShotDir);
        if (!ChangeDirectory(lowerShotDir))
            TraceLog(LOG_WARNING, "LOWER cannot enter %s, frames go beside the binary", lowerShotDir);
        TraceLog(LOG_INFO, "LOWER shots -> %s", GetWorkingDirectory());
        phase = 0; wait = 0;
    }
    /* Hold the scene: the tick moves the carrier, and a card is evidence either way,
       but a stable frame makes the two shots of one card comparable. Positions go into
       simPrevGame as well, because that is what the renderer interpolates from. */
    game.sim_paused = 1;
    game.ball_team = 0; game.ball_player = 9;
    game.last_release_team = 0; game.last_release_player = 9;
    /* At midfield, because the capture camera is the broadcast side view and it looks
       at the middle of the pitch: play at the goal line would be off the bottom of the
       frame and the card would hang over empty grass. */
    game.ball.x = HL + 5.0f; game.ball.z = HW + 1.0f; game.ball.height = BALL_R;
    game.ball.in_flight = 0;
    game.players[0][9].x = game.ball.x - 0.5f; game.players[0][9].z = game.ball.z;
    simPrevGame.players[0][9].x = game.players[0][9].x; simPrevGame.players[0][9].z = game.players[0][9].z;
    for (int team = 0; team < GAME_MATCH_SIDE_COUNT; ++team)
        for (int slot = 0; slot < GAME_TEAM_SIZE; ++slot) {
            if (team == 0 && slot == 9) continue;
            simPrevGame.players[team][slot].x = game.players[team][slot].x;
            simPrevGame.players[team][slot].z = game.players[team][slot].z;
        }
    simPrevGame.ball.x = game.ball.x; simPrevGame.ball.z = game.ball.z;
    simPrevGame.ball.height = game.ball.height;
    game.card_team = 1; game.card_player = 4;
    game.event_team = 0;
    switch (phase) {
    case 0:                        /* the goal card */
        if (++wait >= 12) {
            TraceLog(LOG_INFO, "LOWER fire event=%s", bc_event_name(directorKind(GAME_EVENT_GOAL)));
            onGameEvent(GAME_EVENT_GOAL); phase = 1; wait = 0;
        }
        break;
    case 1:                        /* shot 0: mid-slide, leaving the left edge */
        if (lt_envelope(&lowerThird) >= 0.45f) { lowerShotTake(0); phase = 2; wait = 0; }
        break;
    case 2:                        /* shot 1: the same card settled */
        if (lt_envelope(&lowerThird) >= 1.0f && ++wait >= 6) { lowerShotTake(1); phase = 3; wait = 0; }
        break;
    case 3:                        /* a yellow card, once the goal card has gone */
        if (!lt_visible(&lowerThird) && ++wait >= 20) {
            TraceLog(LOG_INFO, "LOWER fire event=%s", bc_event_name(directorKind(GAME_EVENT_YELLOW_CARD)));
            onGameEvent(GAME_EVENT_YELLOW_CARD); phase = 4; wait = 0;
        }
        break;
    case 4:                        /* shot 2: the yellow card settled */
        if (lt_envelope(&lowerThird) >= 1.0f && ++wait >= 6) { lowerShotTake(2); phase = 5; wait = 0; }
        break;
    case 5:                        /* the takeover: a substitution while the yellow is up */
        if (lt_visible(&lowerThird) && ++wait >= 2) {
            TraceLog(LOG_INFO, "LOWER fire event=%s", bc_event_name(directorKind(GAME_EVENT_SUBSTITUTION)));
            onGameEvent(GAME_EVENT_SUBSTITUTION); phase = 6; wait = 0;
        }
        break;
    case 6:                        /* shot 3: the replacement card, still arriving */
        if (lt_envelope(&lowerThird) >= 0.35f || ++wait >= 10) { lowerShotTake(3); phase = 7; wait = 0; }
        break;
    default:
        if (++wait >= 20) { CloseWindow(); exit(0); }
        break;
    }
}

/* ---- --shot-setpiece: the six restarts, one frame each --------------------------- *
 *
 * Each caption is photographed when it is fully up and the run waits for it to leave
 * before the next one begins: a picture of a caption that is still up proves it was
 * shown, not that it goes away. The capture drives the restart state the game would
 * set and lets setPieceWatch do the rest - it never calls the caption directly.
 */
static int setPieceShotMode;
static const char *setPieceShotDir;
static void shotScriptSetPiece(int frame, int *state, float *stateT, int *introDemo)
{
    static const int types[6] = { GAME_RESTART_FREE, GAME_RESTART_FORTY_FIVE, GAME_RESTART_SIDELINE,
                                  GAME_RESTART_PENALTY, GAME_RESTART_KICKOUT, GAME_RESTART_THROW_IN };
    static int idx, phase, shot;
    (void)stateT;
    if (frame == 2) {
        newMatch(); *state = ST_PLAY; *introDemo = 1; demo = 1;
        showPerf = 0; gfxQuality = 1; camMode = 0; directorOn = 0;
        game.sim_paused = 1;
        game.ball.x = HL + 5.0f; game.ball.z = HW + 1.0f; game.ball.height = BALL_R;
        game.ball.in_flight = 0; game.ball_team = -1; game.ball_player = -1;
        simPrevGame.ball.x = game.ball.x; simPrevGame.ball.z = game.ball.z;
        MakeDirectory(setPieceShotDir);
        if (!ChangeDirectory(setPieceShotDir))
            TraceLog(LOG_WARNING, "SETPIECE cannot enter %s, frames go beside the binary", setPieceShotDir);
        TraceLog(LOG_INFO, "SETPIECE shots -> %s", GetWorkingDirectory());
        idx = 0; phase = 0; shot = 0;
    }
    game.sim_paused = 1;
    switch (phase) {
    case 0:                        /* the restart the game reports is what the caption follows */
        if (++shot >= 12) {
            game.restart_pending = 1;
            game.restart_type = types[idx];
            game.ball_team = 0; game.ball_player = 5;
            phase = 1; shot = 0;
        }
        break;
    case 1:                        /* fully up */
        if (sp_active(&setPiece) && setPiece.kind == spKindForRestart(types[idx]) &&
            sp_alpha(&setPiece) >= 0.9f) {
            char path[64];
            snprintf(path, sizeof path, "shot-%03d.png", idx);
            TakeScreenshot(path);
            TraceLog(LOG_INFO, "SETPIECE shot %s exists=%d kind=%s title=%s taker=\"%s\" alpha=%.2f shown=%u",
                      path, (int)FileExists(path), sp_name(setPiece.kind), spTitleFor(setPiece.kind),
                      setPiece.taker, sp_alpha(&setPiece), setPiece.shown);
            phase = 2; shot = 0;
        }
        break;
    default:                       /* struck: the caption leaves before the next begins */
        if (phase == 2) { game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE; phase = 3; shot = 0; }
        else if (phase == 3 && !sp_active(&setPiece) && ++shot >= 6) {
            if (++idx >= 6) { phase = 4; shot = 0; }
            else { phase = 0; shot = 0; }
        }
        break;
    }
    if (phase == 4 && ++shot >= 20) { CloseWindow(); exit(0); }
    if (frame > 2000) { CloseWindow(); exit(0); }   /* never hang a CI leg */
}

/* ---- --shot-breaks: the half-time and full-time sequences ------------------------ *
 *
 * Four frames: a break with only its first line up, the same break with every line,
 * then the full-time sequence twice over. The first frame is the one that matters -
 * the point of a sequence is that it arrives, not that it is a block of text. The
 * shots fire on the schedule's own beats rather than on frame numbers.
 */
static int breakShotMode;

/* AI-vs-AI spectator (demo) presentation gate: true only for a watched demo match
   that no capture script owns. Recorder runs (demo=1, directorLock=0) qualify;
   --screenshots/shot scripts/bench/training/human modes never do. */
static int spectatorMatchMode(void)
{
    return demo && !training && !local2P && !onlineActive && !benchMode &&
           !shotsScriptMode && !directorShotMode && !lowerShotMode &&
           !setPieceShotMode && !breakShotMode && !broadcastDemoMode && !showControls;
}
static const char *breakShotDir;
static void shotScriptBreaks(int frame, int *state, float *stateT, int *introDemo)
{
    static int stage, shot;
    (void)stateT;
    if (frame == 2) {
        newMatch(); *state = ST_PLAY; *introDemo = 1; demo = 1;
        showPerf = 0; gfxQuality = 1; camMode = 0; directorOn = 0;
        game.team_goals[0] = 1; game.team_points[0] = 4;
        game.team_goals[1] = 0; game.team_points[1] = 7;
        game.cards_given[0][GAME_CARD_YELLOW] = 2;
        game.cards_given[0][GAME_CARD_BLACK] = 1;
        game.cards_given[1][GAME_CARD_YELLOW] = 1;
        game.ball.x = HL + 5.0f; game.ball.z = HW + 1.0f;
        simPrevGame.ball.x = game.ball.x; simPrevGame.ball.z = game.ball.z;
        MakeDirectory(breakShotDir);
        if (!ChangeDirectory(breakShotDir))
            TraceLog(LOG_WARNING, "PERIOD cannot enter %s, frames go beside the binary", breakShotDir);
        TraceLog(LOG_INFO, "PERIOD shots -> %s", GetWorkingDirectory());
        stage = 0; shot = 0;
    }
    game.sim_paused = 1;
    if (stage == 0 && frame >= 10) { startPeriodBreak(PB_HALF_TIME); stage = 1; }
    if (stage == 2 && !pb_active(&periodSeq)) { startPeriodBreak(PB_FULL_TIME); stage = 3; }
    /* shot 0 and 2: the first line up and the second not started. The window is the
       gap between two beats - wide enough to observe at any frame rate, unlike "the
       first line is fully faded in and the second has not begun", which is narrower
       than one frame of a software renderer and never fires at all. shot 1 and 3:
       every line up. */
    {
        int firstAlone = pb_beat_started(&periodSeq, 0) && !pb_beat_started(&periodSeq, 1);
        int allUp = pb_beat_started(&periodSeq, PB_BEATS - 1) &&
                    pb_beat_alpha(&periodSeq, PB_BEATS - 1) >= 0.9f;
        if ((stage == 1 || stage == 3) && ((shot % 2 == 0 && firstAlone) || (shot % 2 == 1 && allUp))) {
            char path[64];
            snprintf(path, sizeof path, "shot-%03d.png", shot);
            TakeScreenshot(path);
            TraceLog(LOG_INFO, "PERIOD shot %s exists=%d kind=%s t=%.2f alpha=%.2f headline=\"%s\"",
                      path, (int)FileExists(path), pb_kind_name(periodSeq.kind), periodSeq.t,
                      pb_alpha(&periodSeq), periodSeq.headline);
            if (++shot == 2) stage = 2;
            else if (shot >= 4) stage = 4;
        }
    }
    if (stage == 4 && ++shot >= 24) { CloseWindow(); exit(0); }
    if (frame > 2000) { CloseWindow(); exit(0); }   /* never hang a CI leg */
}

/* ---- --shots31: scripted v3.1 checks with a simulated pad ------------------- */
static void simPad(int on)
{
    pad.simulated = on; pad.id = on ? 0 : -1; padId = pad.id; pad.mapped = 1;
    snprintf(pad.name, sizeof pad.name, "EasySMX Controller");
    snprintf(pad.guid, sizeof pad.guid, "03000000bc2000000091000000000000");
    memset(pad.btn, 0, sizeof pad.btn); memset(pad.axis, 0, sizeof pad.axis);
    pad.axis[4] = pad.axis[5] = -1;
}
static void simButtons(const int *b, int n) { memset(pad.btn, 0, sizeof pad.btn); for (int i = 0; i < n; i++) pad.btn[b[i]] = 1; }
static void shotScript31(int frame, int *state, float *stateT, int *introDemo)
{
    static const char *pending = NULL; static int pendingAt = -1;
    static GameEvent lastLogged = GAME_EVENT_NONE; static float lastT = -1;
    #define SHOT(name) do { pending = name; pendingAt = frame + 2; } while (0)
    if (frame == pendingAt && pending) { TakeScreenshot(pending); TraceLog(LOG_WARNING, "SHOTS31: %s", pending); pending = NULL; }
    if (game.event != GAME_EVENT_NONE && (game.event != lastLogged || game.event_time > lastT + 0.05f)) {
        TraceLog(LOG_WARNING, "SHOTS31: frame %d event %d (%s) team %d", frame, game.event, game_event_text(game.event), game.event_team);
    }
    lastLogged = game.event; lastT = game.event_time;
    if (frame == 2) { *state = ST_MENU; *stateT = 0; *introDemo = 1; gfxQuality = 0; simPad(1); }
    if (frame == 40) SHOT("v31_01_menu.png");
    if (frame == 50) {               /* controller test screen with live simulated input */
        showControls = 1;
        int b[] = { GAMEPAD_BUTTON_RIGHT_FACE_DOWN, GAMEPAD_BUTTON_LEFT_TRIGGER_1, GAMEPAD_BUTTON_LEFT_FACE_UP, GAMEPAD_BUTTON_MIDDLE_RIGHT };
        simButtons(b, 4);
        pad.axis[0] = 0.72f; pad.axis[1] = -0.55f; pad.axis[2] = -0.35f; pad.axis[3] = 0.10f; pad.axis[4] = -1.0f; pad.axis[5] = 0.86f;
        pad.btn[GAMEPAD_BUTTON_RIGHT_TRIGGER_2] = 1;
        pad.nRawAxes = 6; pad.nRawBtns = 12; pad.nRawHats = 1;
        float ra[6] = { 0.72f, -0.55f, -0.35f, 0.10f, -1.0f, 0.86f }; memcpy(pad.rawAxes, ra, sizeof ra);
        memset(pad.rawBtns, 0, sizeof pad.rawBtns); pad.rawBtns[2] = pad.rawBtns[4] = pad.rawBtns[7] = pad.rawBtns[9] = 1; pad.rawHats[0] = 1;
    }
    if (frame == 60) SHOT("v31_02_controller_test.png");
    if (frame == 70) { showControls = 0; simButtons(NULL, 0); memset(pad.axis, 0, sizeof pad.axis); pad.axis[4] = pad.axis[5] = -1; pad.nRawAxes = pad.nRawBtns = pad.nRawHats = 0; }
    /* training, driven only by the simulated pad */
    if (frame == 80) { newTraining(); demo = 0; *state = ST_PLAY; *introDemo = 0; gfxQuality = 1; }
    if (frame > 80 && frame < 300) pad.axis[1] = -0.8f;                     /* run forward */
    if (frame == 120) { int b[] = { GAMEPAD_BUTTON_RIGHT_FACE_RIGHT }; simButtons(b, 1); TraceLog(LOG_WARNING, "SHOTS31: press B (expect bounce)"); }
    if (frame == 122) simButtons(NULL, 0);
    if (frame == 150) SHOT("v31_03_training_ring_prompts.png");
    if (frame == 190) { int b[] = { GAMEPAD_BUTTON_RIGHT_FACE_RIGHT }; simButtons(b, 1); TraceLog(LOG_WARNING, "SHOTS31: press B (expect solo)"); }
    if (frame == 192) simButtons(NULL, 0);
    if (frame == 230) { int b[] = { GAMEPAD_BUTTON_RIGHT_FACE_DOWN }; simButtons(b, 1); TraceLog(LOG_WARNING, "SHOTS31: press A (expect hand pass)"); }
    if (frame == 232) simButtons(NULL, 0);
    if (frame == 300) { trainingPlace(); pad.axis[1] = 0; }
    if (frame == 320) { int b[] = { GAMEPAD_BUTTON_RIGHT_FACE_LEFT }; simButtons(b, 1); TraceLog(LOG_WARNING, "SHOTS31: hold X (charge)"); }
    if (frame == 345) SHOT("v31_04_training_kick_charge.png");
    if (frame == 360) { simButtons(NULL, 0); TraceLog(LOG_WARNING, "SHOTS31: release X after %.2f s (expect kick)", 40 / 60.0f); }
    if (frame == 460) { trainingPlace(); int b[] = { GAMEPAD_BUTTON_RIGHT_TRIGGER_2 }; simButtons(b, 1); pad.axis[5] = 0.9f; TraceLog(LOG_WARNING, "SHOTS31: R2 axis 0.9 (expect power kick)"); }
    if (frame == 462) { simButtons(NULL, 0); pad.axis[5] = -1; }
    if (frame == 560) { trainingPlace(); int b[] = { GAMEPAD_BUTTON_RIGHT_FACE_UP }; simButtons(b, 1); TraceLog(LOG_WARNING, "SHOTS31: press Y (expect shot at posts)"); }
    if (frame == 562) simButtons(NULL, 0);
    if (frame == 660) TraceLog(LOG_WARNING, "SHOTS31: training tally points %d goals %d shots %d wides %d", trainPoints, trainGoals, trainShots, trainWides);
    /* match: ring + F3 overlay on Medium */
    if (frame == 670) { newMatch(); demo = 0; camMode = 1; showPerf = 1; gfxQuality = 1; scenarioCarry(0, 9, 80, 38); }
    if (frame > 670 && frame < 760) pad.axis[0] = 0.5f; else if (frame >= 760) pad.axis[0] = 0;
    if (frame == 740) SHOT("v31_05_match_ring_f3_medium.png");
    if (frame == 750) { camMode = 0; }
    if (frame == 790) SHOT("v31_06_broadcast_ring.png");
    if (frame == 800) { showPerf = 0; camMode = 5; scenarioCarry(0, 9, 80, 38); gfxQuality = 2; }
    if (frame == 830) SHOT("v31_07_shadows_high.png");
    if (frame == 840) { gfxQuality = 1; setSkinMode(0, 0); }
    if (frame == 860) SHOT("v31_08_shadows_medium.png");
    if (frame == 870) { gfxQuality = 0; setSkinMode(1, 0); }
    if (frame == 890) SHOT("v31_09_shadows_low_blob.png");
    if (frame == 900) { simPad(0); showControls = 1; }
    if (frame == 910) SHOT("v31_10_controller_test_no_pad.png");
    if (frame > 920) CloseWindow(), exit(0);
    #undef SHOT
}

/* ---- --shots32: scripted v3.2 checks (camera framing, switching, assists) --- */
static void shotScript32(int frame, int *state, float *stateT, int *introDemo)
{
    static const char *pending = NULL; static int pendingAt = -1;
    static GameEvent lastLogged = GAME_EVENT_NONE; static float lastT = -1;
    static int lastSel = -1, lastBTl = -9, lastBPl = -9;
    #define SHOT(name) do { pending = name; pendingAt = frame + 2; } while (0)
    #define LOG(...) TraceLog(LOG_WARNING, "SHOTS32: " __VA_ARGS__)
    (void)stateT;
    if (frame == pendingAt && pending) { TakeScreenshot(pending); LOG("%s  (camOpen %.2f fovy %.1f camDist %.1f)", pending, camOpen, cam.fovy, Vector3Distance(cam.position, cam.target)); pending = NULL; }
    if (game.event != GAME_EVENT_NONE && (game.event != lastLogged || game.event_time > lastT + 0.05f))
        LOG("frame %d event %d (%s) team %d", frame, game.event, game_event_text(game.event), game.event_team);
    lastLogged = game.event; lastT = game.event_time;
    if (*state == ST_PLAY && (game.selected_player != lastSel || game.ball_team != lastBTl || game.ball_player != lastBPl)) {
        LOG("frame %d ball team %d player %d flight %d | you control #%d", frame, game.ball_team, game.ball_player, game.ball.in_flight, game.selected_player + 1);
        lastSel = game.selected_player; lastBTl = game.ball_team; lastBPl = game.ball_player;
    }
    if (frame == 2) { newMatch(); *state = ST_PLAY; *introDemo = 0; demo = 0; gfxQuality = 0; simPad(1); camMode = 0; }
    /* 1. carrier in a tight contest: close framing */
    if (frame == 10) { scenarioCarry(0, 9, 80, 38); game.players[1][7].x = 82.5f; game.players[1][7].z = 39; game.players[1][8].x = 81; game.players[1][8].z = 35.5f; }
    if (frame > 10 && frame < 70) pad.axis[0] = 0.25f;
    if (frame == 68) SHOT("v32_01_cam_tight_contest.png");
    /* 2. hand-pass assist: stick toward a team-mate, cyan ring, A */
    if (frame == 72) { scenarioCarry(0, 9, 70, 40); pad.axis[0] = 0;
                       game.players[0][10].x = 78; game.players[0][10].z = 33; game.players[0][11].x = 80; game.players[0][11].z = 50; }
    if (frame > 72 && frame < 112) { pad.axis[0] = 0.7f; pad.axis[1] = -0.55f; }   /* up-right on the stick = toward +x, away from camera */
    if (frame == 104) { SHOT("v32_02_handpass_assist_ring.png"); LOG("hand-pass assist target #%d (kick target #%d)", assistHand + 1, assistKick + 1); }
    if (frame == 110) { int b[] = { GAMEPAD_BUTTON_RIGHT_FACE_DOWN }; simButtons(b, 1); LOG("press A: hand pass"); }
    if (frame == 112) { simButtons(NULL, 0); pad.axis[0] = pad.axis[1] = 0; }
    if (frame == 170) LOG("after hand pass: ball team %d player %d, you control #%d", game.ball_team, game.ball_player, game.selected_player + 1);
    /* 3. long kick pass: hold X toward a forward, ball in the air -> camera widens, control goes to the receiver */
    if (frame == 180) { scenarioCarry(0, 8, 50, 42); game.players[0][13].x = 92; game.players[0][13].z = 40;
                        for (int i = 0; i < GAME_TEAM_SIZE; i++) if (fabsf(game.players[1][i].x - 92) < 6 && fabsf(game.players[1][i].z - 40) < 6) game.players[1][i].z += 10; }
    if (frame > 180 && frame < 250) pad.axis[0] = 0.8f; else if (frame == 250) pad.axis[0] = 0;
    if (frame == 200) { int b[] = { GAMEPAD_BUTTON_RIGHT_FACE_LEFT }; simButtons(b, 1); LOG("hold X (kick pass)"); }
    if (frame == 222) { SHOT("v32_03_kick_charge_target.png"); LOG("kick assist target #%d", assistKick + 1); }
    if (frame == 230) { simButtons(NULL, 0); LOG("release X"); }
    if (frame == 268) SHOT("v32_04_cam_long_kick_wide.png");
    if (frame == 330) LOG("after kick pass: ball team %d player %d, you control #%d", game.ball_team, game.ball_player, game.selected_player + 1);
    /* 4. turnover: the opposition has it, you are far away -> instant switch to the best defender + ring */
    if (frame == 340) { scenarioCarry(0, 13, 120, 30); }
    if (frame == 350) { scenarioCarry(1, 10, 55, 50); LOG("turnover: away #11 carries at 55,50"); }
    if (frame == 392) SHOT("v32_05_turnover_switch_ring.png");
    if (frame == 404) SHOT("v32_06_defending_marking.png");
    /* 5. L1 walks through the nearest players */
    if (frame == 410 || frame == 420) { int b[] = { GAMEPAD_BUTTON_LEFT_TRIGGER_1 }; simButtons(b, 1); }
    if (frame == 412 || frame == 422) { simButtons(NULL, 0); LOG("L1 -> you control #%d", game.selected_player + 1); }
    if (frame == 424) SHOT("v32_07_manual_switch_L1.png");
    /* 6. loose ball near you: pickup magnetism with no stick input */
    if (frame == 440) { scenarioCarry(0, 7, 70, 40); game.ball_team = -1; game.ball_player = -1; game.ball.x = 74; game.ball.z = 41; game.ball.height = GAME_BALL_REST; game.ball.in_flight = 0;
                        game.ball.velocity_x = game.ball.velocity_z = game.ball.velocity_y = 0; game.pickup_delay = 0; game.last_release_team = -1; LOG("loose ball 4 m away, stick idle"); }
    if (frame == 520) LOG("magnetism: ball team %d player %d (you #%d)", game.ball_team, game.ball_player, game.selected_player + 1);
    /* 7. opposition kick goes wide -> kick-out: wide framing, taker selected */
    if (frame == 530) { scenarioCarry(1, 12, 12, 20); game.ball_team = -1; game.ball_player = -1; game.ball.x = 6; game.ball.z = 20; game.ball.height = 3;
                        game.ball.in_flight = 1; game.ball.velocity_x = -18; game.ball.velocity_z = 0; game.ball.velocity_y = 3; game.last_touch_team = 1; game.last_release_team = 1; }
    if (frame == 600) SHOT("v32_08_kickout_wide.png");
    if (frame == 610) { pad.axis[0] = 0.6f; pad.axis[1] = -0.6f; int b[] = { GAMEPAD_BUTTON_RIGHT_FACE_LEFT }; simButtons(b, 1); }
    if (frame == 630) LOG("kick-out: taker #%d, kick assist target #%d", game.selected_player + 1, assistKick + 1);
    if (frame == 640) { simButtons(NULL, 0); pad.axis[0] = pad.axis[1] = 0; }
    if (frame == 670) SHOT("v32_09_kickout_flight.png");
    /* 8. TV close cam in open play for comparison */
    if (frame == 760) { camMode = 1; scenarioCarry(0, 10, 90, 30); }
    if (frame > 760 && frame < 820) pad.axis[0] = 0.7f; else if (frame == 820) pad.axis[0] = 0;
    if (frame == 815) SHOT("v32_10_tvclose_dynamic.png");
    if (frame > 830) CloseWindow(), exit(0);
    #undef SHOT
    #undef LOG
}

/* v3.4 verification scenes: character, jockey, step ring, mark, kick-out, high ball, aim, stamina. */
static void checkHold(const char *tag);
static void shotScript34(int frame, int *state, float *stateT, int *introDemo)
{
    int me = 9;
    (void)stateT;
    if (frame == 2) {
        newMatch(); *state = ST_PLAY; *introDemo = 0; demo = 0;
        gfxQuality = 1; camMode = 5; showPerf = 0; simPad(1);
        game.enforce_three_v_three = 0;
        game.restart_type = GAME_RESTART_NONE; game.restart_pending = 0;
        game.ball.in_flight = 0; game.ball.velocity_y = 0;
        game_select_player(&game, me);
        for (int t = 0; t < 2; t++) for (int i = 0; i < GAME_TEAM_SIZE; i++) {
            if (t == 0 && i == me) continue;
            game.players[t][i].x = 6.0f + i * 1.2f;
            game.players[t][i].z = t ? 6.0f : 80.0f;
        }
        game.players[0][me].x = 100.0f; game.players[0][me].z = 42.0f;
        game.players[0][me].facing_x = 1; game.players[0][me].facing_z = 0;
        game.ball_team = -1; game.ball_player = -1; game.ball.x = 4; game.ball.z = 4;
        game.has_ball = 0; game.restart_pending = 0;
        game.event = GAME_EVENT_NONE; game.event_time = 0;
    }
    if (frame < 48) {
        game.restart_type = GAME_RESTART_NONE; game.ball.in_flight = 0;
        game_select_player(&game, me);
        game.players[0][me].x = 100.0f; game.players[0][me].z = 42.0f;
        game.players[0][me].facing_x = 1; game.players[0][me].facing_z = 0;
        game.players[0][me].action = GAME_ACT_NONE; game.players[0][me].jump_time = 0;
    }
    if (frame == 40) TakeScreenshot("/opt/cursor/artifacts/v34_idle.png");
    if (frame >= 50 && frame < 130) pad.axis[0] = 0.45f;         /* jog, so the cycle stays upright */
    else if (frame == 130) pad.axis[0] = 0;
    if (frame == 120) TakeScreenshot("/opt/cursor/artifacts/v34_run.png");
    if (frame == 150) {
        scenarioCarry(0, me, game.players[0][me].x, game.players[0][me].z);
        game.steps_carried = 2; game.step_time = 1.2f; game.last_was_bounce = 0;
        camMode = 5;
    }
    if (frame == 165) TakeScreenshot("/opt/cursor/artifacts/v34_step_ring.png");
    if (frame == 175) { pad.btn[GAMEPAD_BUTTON_RIGHT_FACE_RIGHT] = 1; }  /* B: solo */
    if (frame == 176) pad.btn[GAMEPAD_BUTTON_RIGHT_FACE_RIGHT] = 0;
    if (frame == 188) TakeScreenshot("/opt/cursor/artifacts/v34_solo.png");
    if (frame == 210) {
        pad.axis[0] = 0;
        scenarioCarry(0, me, 95.0f, 42.0f);
        game.players[0][me].facing_x = 1; game.players[0][me].facing_z = 0;
        game.players[0][me].action = GAME_ACT_NONE;
        camMode = 1;
    }
    if (frame == 230) pad.btn[GAMEPAD_BUTTON_RIGHT_FACE_LEFT] = 1;   /* hold X: charge, cone toward the posts */
    if (frame == 270) TakeScreenshot("/opt/cursor/artifacts/v34_aim_cone.png");
    if (frame == 265) pad.btn[GAMEPAD_BUTTON_RIGHT_FACE_LEFT] = 0;
    if (frame == 300) {
        game.restart_pending = 1; game.restart_type = GAME_RESTART_KICKOUT;
        game.ball_team = 0; game.ball_player = 0; game.kickout_plan = 1; game.press_height = 2;
        game.players[0][0].x = 20; game.players[0][0].z = 42.5f;
        game_select_player(&game, 0);
        camMode = 0; pad.axis[0] = 0;
    }
    if (frame == 340) TakeScreenshot("/opt/cursor/artifacts/v34_kickout.png");
    if (frame == 360) {
        game.restart_pending = 1; game.restart_type = GAME_RESTART_FREE; game.mark_play_on = 1;
        game.mark_clock = 12.4f; game.ball_team = 0; game.ball_player = me;
        game_select_player(&game, me);
        game.players[0][me].x = 110; game.players[0][me].z = 40; game.players[0][me].facing_x = 1;
        game.players[0][me].action = GAME_ACT_NONE;
        camMode = 5;
    }
    if (frame == 390) TakeScreenshot("/opt/cursor/artifacts/v34_mark.png");
    if (frame == 410) {
        game.restart_pending = 0; game.mark_play_on = 0; game.ball_team = -1; game.ball_player = -1;
        game.ball.in_flight = 1; game.ball.x = 80; game.ball.z = 42; game.ball.height = 14;
        game.ball.velocity_x = 8; game.ball.velocity_z = 0; game.ball.velocity_y = 2;
        game.players[0][me].x = 96; game.players[0][me].z = 42; game.players[0][me].jump_time = 0.55f;
        camMode = 1;
    }
    if (frame == 425) TakeScreenshot("/opt/cursor/artifacts/v34_highball.png");
    if (frame == 440) {
        game.ball.in_flight = 0; game.ball_team = 1; game.ball_player = 8;
        game.players[1][8].x = 88; game.players[1][8].z = 42; game.players[1][8].facing_x = 1;
        game.players[0][me].x = 84; game.players[0][me].z = 42;
        game_select_player(&game, me);
        pad.btn[GAMEPAD_BUTTON_LEFT_TRIGGER_2] = 1;   /* hold L2: jockey */
        camMode = 1;
    }
    if (frame == 480) TakeScreenshot("/opt/cursor/artifacts/v34_jockey.png");
    if (frame == 490) {
        pad.btn[GAMEPAD_BUTTON_LEFT_TRIGGER_2] = 0;
        game.players[0][me].stamina = 0.12f;
        game.ball_team = 0; game.ball_player = me; game.has_ball = 1;
        camMode = 0;
    }
    if (frame == 500) TakeScreenshot("/opt/cursor/artifacts/v34_stamina.png");
    if (frame == 520) {
        game.players[0][me].action = GAME_ACT_CATCH; game.players[0][me].action_time = 0.25f;
        game.players[0][me].action_released = 1;
        camMode = 5;
    }
    if (frame == 528) TakeScreenshot("/opt/cursor/artifacts/v34_catch.png");
    /* step ring: green/white on 1-2, orange on 3, red on 4, then the 5th-step overcarry free */
    if (frame == 536) {
        scenarioCarry(0, me, 100.0f, 42.0f);
        for (int t = 0; t < 2; t++) for (int i = 0; i < GAME_TEAM_SIZE; i++) {
            if (t == 0 && i == me) continue;
            game.players[t][i].x = 6.0f + (float)i * 1.1f;
            game.players[t][i].z = t ? 6.0f : 78.0f;
        }
        game.players[0][me].facing_x = 1; game.players[0][me].facing_z = 0;
        game.players[0][me].action = GAME_ACT_NONE;
        game.solo_rhythm = 0;
        camMode = 5;
        pad.axis[0] = 0; pad.axis[1] = 0;
    }
    /* keep him running so the carry cycle is on screen, not a freeze */
    if (frame >= 538 && frame < 576) pad.axis[0] = 0.85f;
    if (frame >= 540 && frame <= 556) {
        game.ball_team = 0; game.ball_player = me; game.solo_rhythm = 0;
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        game.steps_carried = 3; game.step_time = 0.4f;
        game.event = GAME_EVENT_NONE; game.event_time = 0;
        game.players[0][me].action = GAME_ACT_NONE;
        game_select_player(&game, me);
    }
    if (frame == 552) TakeScreenshot("v35_ring_orange_3.png");
    if (frame >= 558 && frame <= 574) {
        game.ball_team = 0; game.ball_player = me; game.solo_rhythm = 0;
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        game.steps_carried = 4; game.step_time = 0.5f;
        game.event = GAME_EVENT_NONE; game.event_time = 0;
        game.players[0][me].action = GAME_ACT_NONE;
        game_select_player(&game, me);
    }
    if (frame == 570) TakeScreenshot("v35_ring_red_5.png");
    if (frame == 576) { pad.axis[0] = 0; pad.axis[1] = 0; }
    if (frame >= 578 && frame <= 604) {
        game.ball_team = 0; game.ball_player = me; game.solo_rhythm = 0;
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        game.steps_carried = 2; game.step_time = 0.2f;
        game.event = GAME_EVENT_NONE; game.event_time = 0;
        game.players[0][me].action = GAME_ACT_NONE;
        game_select_player(&game, me);
    }
    if (frame == 544) camHands = 1;
    if (frame == 552) checkHold("orange-run");
    if (frame == 568) { checkHold("run"); TakeScreenshot("v35_run_with_ball.png"); }
    if (frame == 570) checkHold("red-run");
    if (frame == 602) { checkHold("stand"); TakeScreenshot("v35_stand_with_ball.png"); }

    if (frame == 612) {
        GameInput kick = { 0 };
        game.ball_team = 0; game.ball_player = me; game.solo_rhythm = 0;
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        game.players[0][me].x = 100.0f; game.players[0][me].z = 42.0f;
        game.players[0][me].facing_x = 1.0f; game.players[0][me].facing_z = 0.0f;
        game.players[0][me].action = GAME_ACT_NONE;
        game.steps_carried = 4; game.step_time = GAME_STEP_LENGTH - 0.12f;
        game_select_player(&game, me);
        kick.move_x = 1.0f;
        game_update(&game, kick, 0.1f);
        camMode = 1;
    }
    if (frame == 628) TakeScreenshot("v35_overcarry_free.png");
    if (frame >= 634 && frame <= 668) {
        float dur = game_action_duration(GAME_ACT_CATCH);
        game.ball_team = 0; game.ball_player = me; game.solo_rhythm = 0;
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        game.event = GAME_EVENT_NONE; game.event_time = 0;
        game.players[0][me].x = 100.0f; game.players[0][me].z = 42.0f;
        game.players[0][me].facing_x = 1.0f; game.players[0][me].facing_z = 0.0f;
        game.players[0][me].action = GAME_ACT_CATCH;
        game.players[0][me].action_time = dur * 0.92f;   /* ball back in the hands */
        game.players[0][me].action_released = 1;
        game_select_player(&game, me);
        pad.axis[0] = 0;
        camHands = 1;
    }
    if (frame == 660) { checkHold("catch"); TakeScreenshot("v35_after_catch.png"); }
    if (frame == 676) { CloseWindow(); exit(0); }
}

/* Walk, jog, sprint, turn, stop, then the ball through the hands, the toe, the ground, the fist and the kick.
 * Prints MOTION lines and exits non-zero if a contact or an upright pose fails. */
static int motionFail, motionDone;
#ifndef _WIN32
static FILE *motionMp4;
#endif
static void motionBad(const char *msg)
{
    fprintf(stderr, "MOTION FAIL %s\n", msg);
    motionFail = 1;
}
/* Real-input review fixture: no action clock scrubbing or forced possession
 * after setup. The normal game_update drives the kick and release callback. */
static int kickReviewReleases, kickReviewStarted;
/* #778 S5 action review: one scripted capture per action group. */
static int actionReviewGroup = -1;      /* 0 kick, 1 catch, 2 pickup */
static int actionReviewSegments, actionReviewReleases, actionReviewContacts;
static int actionReviewWatchdog = -1;   /* frame by which the segment must have resolved */
static int actionReviewSeenBase;        /* events already recorded when the segment began */
static int actionReviewOver, actionReviewAboveTarget;
static float actionReviewWorst = 0.0f;
static float contactReviewMaxBank, contactReviewMaxShield, contactReviewMaxContact;/* Review-only fixed timestep, also used as the encoder frame rate. */
static int kickReviewFps(void)
{
    const char *value = getenv("GF_KICK_REVIEW_FPS");
    if (value && strcmp(value, "60") == 0) return 60;
    if (value && strcmp(value, "120") == 0) return 120;
    return 30;
}
static GameInput contactReviewInput(int frame)
{
    GameInput in = {0};
    if (frame >= 1 && frame <= 45) { in.move_x = 1.0f; in.sprint = 1; }
    else if (frame >= 46 && frame <= 95) { in.move_x = -1.0f; in.move_z = 0.30f; in.sprint = 1; }
    else if (frame >= 96 && frame <= 135) { in.move_x = -0.8f; in.shield = 1; }
    else if (frame >= 136 && frame <= 175) { in.move_x = -0.4f; }
    return in;
}
static void shotScriptContactReview(int frame, int *state, int *introDemo)
{
    const int me = 9;
    GamePlayer *p = &game.players[0][me];
    if (frame == 1) {
        newMatch(); *state = ST_PLAY; *introDemo = 0; demo = 0;
        gfxQuality = 1; camMode = 5; camSide = 0; camHands = 0;
        showPerf = 0; simPad(1); game.enforce_three_v_three = 0;
        scenarioCarry(0, me, 60.0f, 42.0f);
        contactReviewMaxBank = contactReviewMaxShield = contactReviewMaxContact = 0.0f;
        printf("CONTACT_REVIEW begin\n");
    }
    for (int t = 0; t < 2; ++t) for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
        if ((t == 0 || t == 1) && i == me) continue;
        game.players[t][i].x = 4.0f + i; game.players[t][i].z = t ? 4.0f : 80.0f;
        game.players[t][i].action = GAME_ACT_NONE;
    }
    if (frame < 96) {
        game.steps_carried = 0; game.step_time = 0.0f;
        game.players[1][me].x = 4.0f; game.players[1][me].z = 4.0f;
    } else if (frame == 96) {
        scenarioCarry(0, me, p->x, p->z);
        game.players[1][me].x = p->x - 1.35f; game.players[1][me].z = p->z;
        game.players[1][me].facing_x = 1.0f; game.players[1][me].facing_z = 0.0f;
        game.players[1][me].action = GAME_ACT_NONE;
    } else if (frame == 136) {
        p->stumble_time = 0.45f;
        game.event = GAME_EVENT_SHOULDER_BARGE;
        game.event_time = 0.65f;
        game.players[1][me].x = p->x - 0.65f; game.players[1][me].z = p->z;
        game.players[1][me].facing_x = 1.0f; game.players[1][me].facing_z = 0.0f;
        game.players[1][me].action = GAME_ACT_TACKLE;
        game.players[1][me].action_time = 0.12f;
    }
    if (frame >= 96 && frame <= 135) {
        /* Keep possession and clear restart/step counters during shielding showcase. */
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        game.has_ball = 1; game.ball_team = 0; game.ball_player = me; game.steps_carried = 0; game.step_time = 0.0f;
        game.players[1][me].x = p->x - 1.10f; game.players[1][me].z = p->z;
    }
    {
        float b = fabsf(as[me].turnBank);
        if (b > contactReviewMaxBank) contactReviewMaxBank = b;
        if (as[me].shieldWeight > contactReviewMaxShield) contactReviewMaxShield = as[me].shieldWeight;
        if (as[me].contactWeight > contactReviewMaxContact) contactReviewMaxContact = as[me].contactWeight;
    }
    if (frame == 175) {
        printf("CONTACT_REVIEW end max_bank=%.4f max_shield=%.4f max_contact=%.4f\n",
               contactReviewMaxBank, contactReviewMaxShield, contactReviewMaxContact);
        if (contactReviewMaxBank < 0.05f || contactReviewMaxShield < 0.50f || contactReviewMaxContact < 0.50f)
            motionBad("contact/turn/shield review missed banked turn, shield, or stumble blend");
        fflush(stdout); motionDone = 1;
    }
}
static GameInput pbrReviewInput(int frame)
{
    GameInput in = {0};
    if (frame >= 1 && frame <= 120) { in.move_x = 0.65f; }
    if (frame == 125) in.kick = 1;
    return in;
}
static void shotScriptPbrReview(int frame, int *state, int *introDemo){
    const int me = 9;
    static const GaaWeatherMode MODES[5] = {
        GAA_WEATHER_DAY, GAA_WEATHER_DUSK, GAA_WEATHER_FLOODLIGHT, GAA_WEATHER_RAIN, GAA_WEATHER_OVERCAST
    };
    if (frame == 1) {
        newMatch(); *state = ST_PLAY; *introDemo = 0; demo = 0;
        gfxQuality = 1; camMode = 5; camSide = 0; camHands = 1;
        local2P = 1; showPerf = 0; simPad(1); game.enforce_three_v_three = 0;
        setRenderTier(GAA_RENDER_TIER_BROADCAST, 0);
        scenarioCarry(0, me, 72.0f, 42.0f);
        printf("PBR_REVIEW begin tier=%s pbr=%d\n", renderCfg.name, renderCfg.pbr_detail);
    }
    if (frame <= 120) {
        game.steps_carried = 0; game.step_time = 0.0f;
    }
    if (frame >= 1 && frame <= 150 && ((frame - 1) % 30) == 0) {
        int idx = (frame - 1) / 30;
        applyWeatherMode(MODES[idx]);
        as[me].grassStain = 0.45f;
        printf("PBR_REVIEW weather=%s wetness=%.2f floodlights=%d\n",
               weatherCfg.id, weatherCfg.wetness, weatherCfg.floodlights);
    }
    if (frame == 151) {
        replayStart();
        printf("PBR_REVIEW replay_start active=%d count=%d\n", replayActive, replayCount);
    }
    if (frame == 365) {
        printf("PBR_REVIEW end weathers=5 local2p=%d\n", local2P);
        if (renderCfg.pbr_detail != 1 || weatherMode != GAA_WEATHER_OVERCAST)
            motionBad("PBR review did not hold broadcast PBR tier or cycle through overcast");
        fflush(stdout); motionDone = 1;
    }
}
/* #778 S5: the input the action review presses, driven by the same clock the
 * capture runs on so a segment lands in the same place at 30, 60 or 120 fps. */
static GameInput actionReviewInput(int frame, int fps)
{
    GameInput in = { 0 };
    if (actionReviewGroup == 0) {
        int seg = (frame - 1) / (2 * fps);
        int press = seg * 2 * fps + 1 + fps / 2;
        if (frame == press) { in.kick = 1; in.power = 0.5f; }
    } else if (actionReviewGroup == 1) {
        /* A high catch only resolves if the player goes up for it. Hold the press
         * for a few frames from the drop: the rules ignore a jump request while
         * the team still has the ball, and that can be true on the frame the ball
         * is released. The first accepted press wins; the rest are no-ops while
         * the jump timer is running. */
        if (frame >= fps / 3 && frame <= fps / 3 + 3) in.high_field = 1;
    } else if (actionReviewGroup == 2) {
        /* The review replaces the whole input, so the run has to be part of it:
         * the pad axis set by the script never reaches the rules. */
        if (frame > 1 && frame < 2 * fps) in.move_x = 0.55f;
        /* A loose ball is picked up on the press, not by running near it. */
        if (frame >= fps / 2 && frame <= fps) in.pickup = 1;
        if (frame == 3 * fps) in.bounce = 1;
    }
    return in;
}
static GameInput kickReviewInput(int frame, int fps, int moving)
{
    GameInput in = {0};
    in.kick = frame == 2 * fps;
    if (moving && frame >= 3 * fps / 2 && frame <= 3 * fps) in.move_x = 0.55f;
    return in;
}
/* Real movement with a legal short carry, then a genuine handpass input.
 * This never refreshes possession or clears the step count after setup. */
static GameInput carryReviewInput(int frame)
{
    GameInput in = {0};
    if (frame >= 31 && frame <= 60) in.move_x = .55f;
    if (frame >= 61 && frame <= 75) { in.move_x = 1.0f; in.sprint = 1; }
    if (bounceReview) {
        in.bounce = frame == 76;
        if (frame >= 76 && frame <= 90) in.move_x = .55f;
    } else in.handpass = frame == 76;
    return in;
}
static void shotScriptCarryReview(int frame, int *state, int *introDemo)
{
    if (frame == 1) {
        newMatch(); *state = ST_PLAY; *introDemo = 0; demo = 0;
        gfxQuality = 1; camMode = 5; camSide = 0; camHands = 1; camGripReview = 1;
        showPerf = 0; simPad(1); game.enforce_three_v_three = 0;
        scenarioCarry(0, 9, 70.0f, 42.0f);
        bounceReview = getenv("GF_BOUNCE_REVIEW") != NULL;
        bouncePoseSamples = bounceActionSamples = 0;
        carryReviewActive = !bounceReview; carryReviewSamples = carryReviewReleases = 0;
        capturePrevAction = GAME_ACT_NONE;
        {
            const char *tracePath = getenv("GF_CAPTURE_TRACE");
            if (tracePath && *tracePath) {
                if (am_sync_trace_open(&captureTrace, tracePath, "gaelic_football",
                                       bounceReview ? "moving_bounce" : "carry_handpass",
                                       useMeshy ? "default" : "fallback", 30, 30,
                                       "{\"max_tick_gap\": 1, \"require_unique_sample_ids\": true, \"require_unique_sim_ticks\": true}") == 0)
                    am_sync_trace_set_coordinate_spaces(&captureTrace,
                        "{\"actor_pos\":\"render_world\",\"prop_pos\":\"render_world\","
                        "\"joints\":\"render_world\",\"units\":\"m\","
                        "\"origin\":\"pitch_center\",\"up_axis\":\"y\","
                        "\"actor_pos_role\":\"simulation_root_transformed\","
                        "\"prop_pos_role\":\"rendered_prop\","
                        "\"joints_role\":\"rendered_bone_proxy\"}");
            }
        }
        if (bounceReview) printf("BOUNCE_REVIEW begin clip=%d duration=%.6f\n",
                                 ACTION_CLIPS[GAME_ACT_BOUNCE].clip, game_action_duration(GAME_ACT_BOUNCE));
        printf("CARRY_REVIEW begin handpass_contact=%.6f duration=%.6f\n",
               game_action_contact(GAME_ACT_HANDPASS), game_action_duration(GAME_ACT_HANDPASS));
    }
    carryReviewFrame = frame;
    for (int t = 0; t < 2; ++t) for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
        if (t == 0 && i == 9) continue;
        game.players[t][i].x = 4.0f + i; game.players[t][i].z = t ? 4.0f : 80.0f;
        game.players[t][i].action = GAME_ACT_NONE;
    }
    pad.axis[0] = pad.axis[1] = 0;
    if (frame == 76) {
        GamePlayer *p = &game.players[0][9];
        printf("CARRY_REVIEW approach x=%.4f movement=%.3f steps=%d holder=%d/%d\n",
               p->x, p->movement, game.steps_carried, game.ball_team, game.ball_player);
        if (p->x < 75.0f || p->movement < .9f || game.ball_team != 0 || game.ball_player != 9)
            motionBad("carry approach did not retain possession and sprint");
    }
    if (frame == 150 && bounceReview) {
        printf("BOUNCE_REVIEW end action_samples=%d pose_samples=%d\n", bounceActionSamples, bouncePoseSamples);
        if (bounceActionSamples < 2 || bouncePoseSamples != bounceActionSamples || game.players[0][9].action == GAME_ACT_BOUNCE)
            motionBad("bounce review missing complete action or drawn pose samples");
        am_sync_trace_close(&captureTrace);
        fflush(stdout); motionDone = 1;
    } else if (frame == 150) {
        printf("CARRY_REVIEW end releases=%d samples=%d\n", carryReviewReleases, carryReviewSamples);
        if (carryReviewReleases != 1 || carryReviewSamples < 4) motionBad("carry review missing release or drawn pose samples");
        am_sync_trace_close(&captureTrace);
        fflush(stdout); motionDone = 1;
    }
}
/* #778 S5: one scripted, real-input capture per action group. Each segment sets
 * the rules state up and presses the input, then lets the game resolve it - the
 * recordings show the moment, ACTION_REVIEW lines and the 0.20 m gate measure
 * it. Groups: kick (kick, free kick, kickout, ground kick), catch, pickup
 * (loose ball picked up, then a bounce). */
static const char *actionReviewName(void)
{
    static const char *names[] = { "kick", "catch", "pickup" };
    return actionReviewGroup >= 0 && actionReviewGroup < 3 ? names[actionReviewGroup] : "none";
}

static void actionReviewRecord(const char *kind, int action, const char *limb, float gap, int frame)
{
    const GamePlayer *p = &game.players[0][9];
    const AnimState *s = &as[9];
    float ceiling = releaseContactCeiling(action);
    const char *result;
    if (!(gap >= 0.0f)) gap = -1.0f;
    if (gap > actionReviewWorst) actionReviewWorst = gap;
    result = gap < 0.0f ? "unmeasured" : gap <= 0.200f ? "ok" : gap <= ceiling ? "above_target" : "over";
    if (!strcmp(result, "over")) actionReviewOver = 1;
    else if (!strcmp(result, "above_target")) actionReviewAboveTarget = 1;
    if (!strcmp(kind, "release")) ++actionReviewReleases; else ++actionReviewContacts;
    printf("ACTION_REVIEW %s group=%s action=%s frame=%d action_t=%.3f clip=%d clip_t=%.3f limb=%s "
           "contact_m=%.4f target=0.200 ceiling=%.3f result=%s video_t=%.4f fps=%d\n",
           kind, actionReviewName(), action == GAME_ACT_HANDPASS ? "handpass" :
           action == GAME_ACT_KICK ? "kick" : action == GAME_ACT_FREE_KICK ? "free_kick" :
           action == GAME_ACT_KICKOUT ? "kickout" : action == GAME_ACT_GROUND_KICK ? "ground_kick" :
           action == GAME_ACT_CATCH ? "catch" : action == GAME_ACT_PICKUP ? "pickup" :
           action == GAME_ACT_BOUNCE ? "bounce" : "other",
           frame, p->action_time, s->poseClip, s->t, limb, gap, ceiling, result,
           (double)(frame - 1) / (double)kickReviewFps(), kickReviewFps());
    fflush(stdout);
}

static void shotScriptActionReview(int frame, int *state, int *introDemo)
{
    const int me = 9, fps = kickReviewFps();
    GamePlayer *p = &game.players[0][me];
    int press = -1, end = 0;
    if (actionReviewGroup < 0) return;
    if (frame == 1) {
        newMatch(); *state = ST_PLAY; *introDemo = 0; demo = 0;
        gfxQuality = 1; camMode = getenv("GF_KICK_REVIEW_BROADCAST") ? 0 : 5;
        camSide = getenv("GF_KICK_REVIEW_BROADCAST") ? 0 : 1; showPerf = 0; simPad(1);
        game.enforce_three_v_three = 0;
        actionReviewSegments = actionReviewReleases = actionReviewContacts = 0;
        actionReviewWorst = 0.0f; actionReviewWatchdog = -1;
        actionReviewOver = actionReviewAboveTarget = 0;
        scenarioCarry(0, me, 70.0f, 42.0f);
        /* newMatch() ends in game_start_half(), which places the restart and
         * leaves pickup_delay set. That timer only ticks down while the ball is
         * loose, and the capture hands player 9 the ball straight away, so it
         * would stay above zero for the whole recording - and the high catch and
         * the foot pickup both refuse to resolve while it is. */
        game.pickup_delay = 0.0f;
        printf("ACTION_REVIEW begin group=%s fps=%d\n", actionReviewName(), fps);
    }
    for (int t = 0; t < 2; ++t) for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
        if (t == 0 && i == me) continue;
        game.players[t][i].x = 4.0f + i; game.players[t][i].z = t ? 4.0f : 80.0f;
        game.players[t][i].action = GAME_ACT_NONE;
    }
    pad.axis[0] = pad.axis[1] = 0;
    game_select_player(&game, me);     /* the review plays as player 9, every frame */

    if (actionReviewGroup == 0) {                 /* kick, free kick, kickout, ground kick */
        static const int restarts[4] = { -1, GAME_RESTART_FREE, GAME_RESTART_KICKOUT, GAME_RESTART_PENALTY };
        int seg = (frame - 1) / (2 * fps);
        int segStart = seg * 2 * fps + 1;
        end = 8 * fps;
        if (seg > 3) seg = 3;
        if (frame == segStart) {
            scenarioCarry(0, me, 70.0f, 42.0f);
            if (restarts[seg] >= 0) {
                game.restart_pending = 1; game.restart_type = restarts[seg];
                game.ball_team = 0; game.ball_player = me;
            }
            actionReviewSeenBase = actionReviewReleases + actionReviewContacts;
            actionReviewWatchdog = segStart + fps + fps / 2;
            ++actionReviewSegments;
            printf("ACTION_REVIEW segment group=kick index=%d frame=%d\n", seg, frame);
        }
        press = segStart + fps / 2;
    } else if (actionReviewGroup == 1) {          /* catch: a lofted ball into the hands */
        end = 4 * fps;
        /* The match has to be running for a jump press to reach the rules, so the
         * ball is dropped in a few frames after setup, not on frame 1: the first
         * frame after newMatch() does not step the sim with input. */
        if (frame == fps / 3) {
            /* A ball dropped onto him from above: it has to arrive inside the
             * segment, so it starts 3 m up and falls at about 3 m/s rather than
             * being lofted across the pitch and watched. */
            p->facing_x = 1.0f; p->facing_z = 0.0f;
            game.ball_team = -1; game.ball_player = -1;
            game.ball.x = p->x + 0.5f; game.ball.z = p->z;
            game.ball.height = 3.0f;
            game.ball.velocity_x = 0.0f; game.ball.velocity_z = 0.0f;
            game.ball.velocity_y = -3.0f;
            game.ball.in_flight = 1;
            game.pickup_delay = 0.0f;
            game.last_touch_team = 1; game.last_release_team = 1; game.last_release_player = 3;
            p->jump_time = 0.0f;
            actionReviewSeenBase = 0; actionReviewWatchdog = fps / 3 + fps;
            ++actionReviewSegments;
            printf("ACTION_REVIEW segment group=catch index=0 frame=%d\n", frame);
        }
    } else {                                      /* pickup, then a bounce */
        end = 6 * fps;
        if (frame == 1) {
            game.ball_team = -1; game.ball_player = -1;
            game.ball.x = p->x + 4.0f; game.ball.z = p->z;
            game.ball.height = GAME_BALL_REST; game.ball.in_flight = 0;
            game.ball.velocity_x = game.ball.velocity_z = game.ball.velocity_y = 0.0f;
            game.pickup_delay = 0.0f; game.last_release_team = -1;
            p->facing_x = 1.0f; p->facing_z = 0.0f;
            actionReviewSeenBase = 0; actionReviewWatchdog = 2 * fps;
            ++actionReviewSegments;
            printf("ACTION_REVIEW segment group=pickup index=0 frame=%d\n", frame);
        }
        if (frame > 1 && frame < 2 * fps) pad.axis[0] = 0.55f;
        if (frame == 3 * fps) {                   /* bounce once he has it */
            actionReviewSeenBase = actionReviewContacts;
            actionReviewWatchdog = 4 * fps;
            ++actionReviewSegments;
            printf("ACTION_REVIEW segment group=pickup index=1 frame=%d\n", frame);
        }
        press = 3 * fps;
    }

    if (actionReviewGroup > 0 && frame <= 3 * fps && getenv("GF_ACTION_REVIEW_TRACE"))
        printf("ACTION_REVIEW trace group=%s frame=%d action=%d action_t=%.3f x=%.2f ball=(%.2f,%.2f,%.2f) "
               "team=%d player=%d jump=%.2f\n",
               actionReviewName(), frame, p->action, p->action_time, p->x,
               game.ball.x, game.ball.height, game.ball.z, game.ball_team, game.ball_player, p->jump_time);
    (void)press;
    if (actionReviewWatchdog >= 0 && frame == actionReviewWatchdog &&
        actionReviewReleases + actionReviewContacts <= actionReviewSeenBase)
        motionBad("action review segment did not resolve");
    if (frame == end) {
        int seen = actionReviewReleases + actionReviewContacts;
        printf("ACTION_REVIEW end group=%s segments=%d releases=%d contacts=%d worst_m=%.4f "
               "target=0.200 result=%s\n",
               actionReviewName(), actionReviewSegments, actionReviewReleases, actionReviewContacts,
               actionReviewWorst, actionReviewOver ? "over" :
               actionReviewAboveTarget ? "above_target" : "ok");
        if (seen < actionReviewSegments) motionBad("action review did not capture every segment");
        if (actionReviewOver) motionBad("action review release contact over its ceiling");
        fflush(stdout); motionDone = 1;
    }
}

static void shotScriptKickReview(int frame, int *state, int *introDemo)
{
    const int me = 9;
    if (frame == 1) {
        newMatch(); *state = ST_PLAY; *introDemo = 0; demo = 0;
        gfxQuality = 1; camMode = getenv("GF_KICK_REVIEW_BROADCAST") ? 0 : 5;
        camSide = getenv("GF_KICK_REVIEW_BROADCAST") ? 0 : 1; showPerf = 0; simPad(1);
        game.enforce_three_v_three = 0;
        scenarioCarry(0, me, 70.0f, 42.0f);
        kickReviewReleases = 0; kickReviewStarted = 0;
        contactIkWorstBefore = contactIkWorstAfter = 0.0f; contactIkSamples = 0;
        printf("KICK_REVIEW begin selected=%s contact=%.6f duration=%.6f window=%.4f-%.4f rate=%.3f\n",
               ACTION_CLIPS[GAME_ACT_KICK].clip < C_MZ_0 ? "legacy" :
               (ACTION_CLIPS[GAME_ACT_KICK].clip == C_MZ_LAST && lowKickReview ? "low" :
                (kickShiftReview ? "shift" : "meshy")),
               game_action_contact(GAME_ACT_KICK), game_action_duration(GAME_ACT_KICK),
               ACTION_CLIPS[GAME_ACT_KICK].start, ACTION_CLIPS[GAME_ACT_KICK].end,
               ACTION_CLIPS[GAME_ACT_KICK].rate);
    }
    for (int t = 0; t < 2; ++t) for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
        if (t == 0 && i == me) continue;
        game.players[t][i].x = 4.0f + i; game.players[t][i].z = t ? 4.0f : 80.0f;
        game.players[t][i].action = GAME_ACT_NONE;
    }
    pad.axis[0] = pad.axis[1] = 0;
    if (frame == 5 * kickReviewFps()) {
        if (!kickReviewStarted || kickReviewReleases != 1) motionBad("real-input kick did not start and release exactly once");
        printf("KICK_REVIEW end started=%d releases=%d\n", kickReviewStarted, kickReviewReleases);
        printf("CONTACT_IK summary samples=%d worst_before=%.3f worst_after=%.3f enabled=%d\n",
               contactIkSamples, contactIkWorstBefore, contactIkWorstAfter, ga_contact_ik_enabled());
        fflush(stdout); motionDone = 1;
    }
}
static void logKickReviewTorso(int frame)
{
    int fps = kickReviewFps();
    int fSetup = 2 * fps;
    int fPlant = fSetup + (int)roundf(0.20f * fps);
    int fContact = fSetup + (int)roundf(game_action_contact(GAME_ACT_KICK) * fps);
    int fRecovery = fSetup + (int)roundf(1.10f * fps);
    const char *phase = NULL;
    if (frame == fSetup) phase = "setup";
    else if (frame == fPlant) phase = "plant";
    else if (frame == fContact) phase = "contact";
    else if (frame == fRecovery) phase = "recovery";
    if (!phase || !haveModel) return;
    const GamePlayer *p = &game.players[0][9];
    const AnimState *s = &as[9];
    if (!s->poseValid || bonePelvis < 0 || boneHead < 0) return;
    int topBone = boneNeck >= 0 ? boneNeck : boneHead;
    Vector3 pel = s->pose[bonePelvis].translation;
    Vector3 top = s->pose[topBone].translation;
    Vector3 hd = s->pose[boneHead].translation;
    Vector3 d = { top.x - pel.x, top.y - pel.y, top.z - pel.z };
    Vector3 dh = { hd.x - pel.x, hd.y - pel.y, hd.z - pel.z };
    float len = Vector3Length(d);
    float tiltDeg = len > 1e-4f ? acosf(Clamp(d.y / len, -1.0f, 1.0f)) * RAD2DEG : 0.0f;
    float sagDeg = atan2f(d.z, d.y) * RAD2DEG;
    float headSagDeg = atan2f(dh.z, dh.y) * RAD2DEG;
    printf("KICK_REVIEW torso phase=%s frame=%d clip=%d action=%d time=%.4f tilt_deg=%.2f sag_deg=%.2f head_sag_deg=%.2f\n",
           phase, frame, s->poseClip, p->action, p->action_time, tiltDeg, sagDeg, headSagDeg);
    fflush(stdout);
}

static void shotScriptMotion(int frame, int *state, float *stateT, int *introDemo)
{
    int me = 9, t, i;
    GamePlayer *p = &game.players[0][me];
    AnimState *s = &as[me];
    float head;
    static float previousPhase, walkProgress;
    static int previousClip, walkSamples;
    if (frame == 1) {
        newMatch(); *state = ST_PLAY; *introDemo = 0; demo = 0;
        gfxQuality = 1; camMode = 5; camSide = 1; showPerf = 0; simPad(1);
        game.enforce_three_v_three = 0;
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        game.has_ball = 0; game.ball_team = -1; game.ball_player = -1;
        game.ball.x = 4.0f; game.ball.z = 4.0f; game.ball.height = 0.0f;
        game.ball.velocity_x = game.ball.velocity_y = game.ball.velocity_z = 0.0f;
        game.ball.in_flight = 0; game.solo_rhythm = 0;
        game_select_player(&game, me);
        printf("MOTION skin %s clips %d bones %d bounce-clip %s attrib-id %d attrib-wt %d\n",
               gpuSkin ? "GPU" : "CPU", animCount, haveModel ? MODEL_BONECOUNT(model) : 0,
               clipBounce >= 0 ? "yes" : "no",
               skinShader.locs[SHADER_LOC_VERTEX_BONEIDS], skinShader.locs[SHADER_LOC_VERTEX_BONEWEIGHTS]);
        fflush(stdout);
        if (gpuSkin && (skinShader.locs[SHADER_LOC_VERTEX_BONEIDS] != 7 ||
                        skinShader.locs[SHADER_LOC_VERTEX_BONEWEIGHTS] != 8))
            motionBad("skin attributes are not on the mesh VAO locations 7 and 8");
    }
    for (t = 0; t < 2; t++) for (i = 0; i < GAME_TEAM_SIZE; i++) {
        if (t == 0 && (i == me || i == 0)) continue;
        if (frame >= 990 && t == 0 && i >= 1 && i <= 4) continue;
        game.players[t][i].x = 4.0f + (float)i;
        game.players[t][i].z = t ? 4.0f : 80.0f;
        game.players[t][i].action = GAME_ACT_NONE;
    }
    pad.axis[0] = pad.axis[1] = 0;
    pad.btn[GAMEPAD_BUTTON_RIGHT_TRIGGER_1] = 0;
    pad.btn[GAMEPAD_BUTTON_RIGHT_FACE_RIGHT] = 0;
    pad.btn[GAMEPAD_BUTTON_RIGHT_FACE_DOWN] = 0;
    pad.btn[GAMEPAD_BUTTON_RIGHT_FACE_LEFT] = 0;
    camHands = 0;
    /* 1s stand, 3s walk, 3s jog, 3s sprint, 2s stop, 2.5s turn back */
    if (frame < 30) { p->x = 55; p->z = 42; p->facing_x = 1; p->facing_z = 0; }
    else if (frame < 120) { pad.axis[0] = 0.40f; camMode = 5; }
    else if (frame < 210) { pad.axis[0] = 0.70f; camMode = 5; }
    else if (frame < 300) { pad.axis[0] = 1.0f; pad.btn[GAMEPAD_BUTTON_RIGHT_TRIGGER_1] = 1; camMode = 5; }
    else if (frame < 360) { }
    else if (frame < 440) pad.axis[0] = -0.85f;
    /* Optional stationary camera during the jog segment. Input, simulation,
     * and pose selection remain identical to the normal tracking capture. */
    if (getenv("GF_JOG_CLOSEUP")) {
        if (frame == 120) { camJogCloseup = 1; printf("MOTION jog-closeup begin frame 120\n"); }
        if (frame == 210) { camJogCloseup = 0; printf("MOTION jog-closeup end frame 210\n"); }
    }
    if (getenv("GF_FIXED_JOG") || getenv("GF_FIXED_JOG_DETAIL") || getenv("GF_FIXED_JOG_SOLES")) {
        if (frame == 120) {
            camMotionDetail = getenv("GF_FIXED_JOG_SOLES") ? 2 : (getenv("GF_FIXED_JOG_DETAIL") != NULL);
            camMotionFixed = W(p->x + (camMotionDetail ? 4.5f : 5.0f), camMotionDetail == 2 ? .55f : camMotionDetail ? .8f : .9f, p->z);
            camSide = 0; camOverride = 3;
            printf("MOTION fixed-camera begin frame %d target %.2f %.2f %.2f\n",
                   frame, camMotionFixed.x, camMotionFixed.y, camMotionFixed.z);
        } else if (frame == 210) {
            camOverride = 0; camSide = 1; camMotionDetail = 0;
            printf("MOTION fixed-camera end frame %d\n", frame);
        }
    }
    if (frame == 40 || frame == 100 || frame == 160 || frame == 250 || frame == 340) {
        static float footLo = 99, footHi = -99, bufLo = 99, bufHi = -99;
        head = haveModel && boneHead >= 0 ? s->pose[boneHead].translation.y : 1.7f;
        printf("MOTION frame %d speed %.2f clip %s phase %.2f head %.2f turn %.2f\n",
               frame, s->speed, (s->clip >= 0 && s->clip < C_COUNT) ? CLIP_NAMES[s->clip] : "?",
               s->runPhase, head, s->turnRate);
        probeFoot(frame == 40 ? "stand" : frame == 100 ? "walk" : frame == 160 ? "jog" : frame == 250 ? "sprint" : "stop");
        if (probeSkinnedY < footLo) footLo = probeSkinnedY;
        if (probeSkinnedY > footHi) footHi = probeSkinnedY;
        if (!gpuSkin && probeBufferY >= 0) {
            if (probeBufferY < bufLo) bufLo = probeBufferY;
            if (probeBufferY > bufHi) bufHi = probeBufferY;
        }
        if (frame == 340) {
            char why[192];
            printf("MESH foot-vert range skinned %.3f m cpu-buffer %.3f m\n", footHi - footLo, gpuSkin ? -1.0f : bufHi - bufLo);
            /* A probe that never sampled a posed mesh reads 0 forever, which must not be reported as a still leg. */
            printf("MESH probe look %d mesh %d vert %d weight %.3f boneFootL %d matrices %s samples %d carrier-posed %d\n",
                   probeLook, probeMeshI, probeVert, probeWeight, boneFootL, skinMatrices() ? "yes" : "none", probeSamples, as[9].poseValid);
            fflush(stdout);
            if (probeSamples == 0) {
                snprintf(why, sizeof why, "foot probe never sampled a posed mesh (look %d mesh %d vert %d weight %.3f boneFootL %d matrices %s)",
                         probeLook, probeMeshI, probeVert, probeWeight, boneFootL, skinMatrices() ? "yes" : "none");
                motionBad(why);
            } else if (footHi - footLo < 0.08f) {
                snprintf(why, sizeof why, "skinned foot vertex did not move through the gait (mesh %d vert %d samples %d)",
                         probeMeshI, probeVert, probeSamples);
                motionBad(why);
            }
            if (probeSamples > 0 && !gpuSkin && bufHi - bufLo < 0.08f) motionBad("CPU vertex buffer did not move through the gait");
            if (getenv("GF_QUICK") && !getenv("GF_GRIP_REVIEW")) motionDone = 1;
        }
        fflush(stdout);
        if (head < 1.15f) motionBad("head has folded");
        if (boneHead >= 0 && s->pose[boneHead].translation.x != s->pose[boneHead].translation.x) motionBad("pose not finite");
    }
    /* Sample consecutive drawn walk frames, not endpoints across the walk/jog
     * transition: matchGaitTransition intentionally reseeds runPhase there. */
    if (frame == 80) { walkProgress = 0.0f; walkSamples = 0; }
    if (frame >= 80 && frame <= 110) {
        if (frame > 80 && s->poseValid && motionLocomotion(s->clip) &&
            s->clip == previousClip && isfinite(s->runPhase) && isfinite(previousPhase)) {
            float advance = s->runPhase - previousPhase;
            if (advance > 0.0f) { walkProgress += advance; ++walkSamples; }
        }
        previousPhase = s->runPhase; previousClip = s->clip;
    }
    if (frame == 110) {
        printf("MOTION walk phase progress=%.4f samples=%d\n", walkProgress, walkSamples);
        if (walkSamples < 15 || walkProgress < 0.20f) motionBad("gait phase did not advance");
    }
    /* ball in the hands, then jog and sprint with it */
    if (frame == 450) { scenarioCarry(0, me, p->x, p->z); camMode = 5; camSide = 0; }
    if (frame > 450 && frame < 670) {
        /* keep the five-step count from turning the carry demo into a free */
        game.steps_carried = 1; game.step_time = 0.2f; game.ball_team = 0; game.ball_player = me;
    }
    if (frame > 450 && frame < 500) { /* stand */ camHands = 1; }
    else if (frame >= 500 && frame < 580) { pad.axis[0] = 0.55f; camHands = 1; }
    else if (frame >= 580 && frame < 660) { pad.axis[0] = 1.0f; pad.btn[GAMEPAD_BUTTON_RIGHT_TRIGGER_1] = 1; camHands = 1; }
    if (frame == 480 || frame == 640) checkHold(frame == 480 ? "motion-stand" : "motion-sprint");
    if (getenv("GF_GRIP_SHOT") && (frame == 480 || frame == 640 || frame == 860 || frame == 895)) {
        char name[64];
        snprintf(name, sizeof name, "gaelic_%s_%d.png", getenv("GF_GRIP_SHOT"), frame);
        TakeScreenshot(name);
    }
    if (getenv("GF_GRIP_SHOT") && frame == 870) motionDone = 1;
    if (getenv("GF_GRIP_REVIEW") && frame == 580) {
        camGripReview = 1; gripReviewProbe = getenv("GF_GRIP_PROBE") != NULL;
        printf("MOTION grip-camera begin frame 580 probe %d\n", gripReviewProbe);
    }
    if (getenv("GF_GRIP_REVIEW") && frame == 620) {
        printf("MOTION grip-review frame %d speed %.3f action %d holder %d/%d cradle %d\n",
               frame, s->speed, p->action, game.ball_team, game.ball_player, s->cradleValid);
        fflush(stdout);
        if (s->speed < 5.96f || p->action != GAME_ACT_NONE || game.ball_team != 0 ||
            game.ball_player != me || !s->cradleValid) motionBad("grip review is not a full-weight sprint carry");
    }
    if (getenv("GF_GRIP_REVIEW") && frame == 660) { camGripReview = 0; gripReviewProbe = 0; motionDone = 1; }
    /* scrub the contact actions so the ball is seen on the toe, the ground, the fist and the foot */
    if (frame >= 670 && frame < 820) {
        float u = (float)(frame - 670) / 150.0f;
        int act = u < 0.25f ? GAME_ACT_SOLO : u < 0.5f ? GAME_ACT_BOUNCE : u < 0.75f ? GAME_ACT_HANDPASS : GAME_ACT_KICK;
        float dur, lu, q0, previousTime = p->action_time;
        int previousAction = p->action;
        if (game.ball_team != 0) scenarioCarry(0, me, p->x, p->z);
        p->action_released = 1;
        p->action = act;
        dur = game_action_duration(act);
        q0 = floorf(u * 4.0f) / 4.0f;
        lu = (u - q0) / 0.25f;
        p->action_time = fmaxf(0.0f, lu * dur * 0.92f - 0.04f);
        /* The selected Meshy kick can contact near the end of its window,
         * beyond the generic scrub's 92% cap. Force one exact contact sample:
         * the following fixed 1/30 s simulation update advances to contact. */
        if (act == GAME_ACT_KICK && frame == 815)
            p->action_time = fmaxf(0.0f, game_action_contact(act) - 1.0f / 30.0f);
        camHands = 1; camMode = 5; pad.axis[0] = 0.15f;
        if (frame > 671) {
            /* ballDrawPos is the previous frame, which was this same action just before a quarter boundary */
            static int prevAct = -1;
            static float bestSolo = 99, bestBounce = 99, bestFist = 99, bestKick = 99, contactKick = 99;
            static int sawKickContact = 0;
            if (prevAct == GAME_ACT_SOLO) bestSolo = fminf(bestSolo, ballDrawPos.y);
            if (prevAct == GAME_ACT_BOUNCE) bestBounce = fminf(bestBounce, ballDrawPos.y);
            if (prevAct == GAME_ACT_HANDPASS && boneHandR >= 0) {
                int h = actionFoot[GAME_ACT_HANDPASS] >= 0 ? actionFoot[GAME_ACT_HANDPASS] : boneHandR;
                bestFist = fminf(bestFist, Vector3Distance(boneWorld(s, h, p->x, p->z, poseYaw(s, p)), ballDrawPos));
            }
            if (prevAct == GAME_ACT_KICK && boneFootR >= 0) {
                int h = actionFoot[GAME_ACT_KICK] >= 0 ? actionFoot[GAME_ACT_KICK] : boneFootR;
                bestKick = fminf(bestKick, Vector3Distance(boneWorld(s, h, p->x, p->z, poseYaw(s, p)), ballDrawPos));
                if (previousAction == GAME_ACT_KICK && fabsf(previousTime - game_action_contact(GAME_ACT_KICK)) < 0.001f &&
                    game.ball_team == 0 && game.ball_player == me) {
                    sawKickContact = 1;
                    contactKick = Vector3Distance(boneWorld(s, h, p->x, p->z, poseYaw(s, p)), ballDrawPos);
                }
            }
            prevAct = act;
            if (frame == 819) {
                printf("MOTION contact solo-low %.2f bounce-low %.2f fist %.2f kick %.2f\n", bestSolo, bestBounce, bestFist, bestKick);
                fflush(stdout);
                if (bestSolo > 0.45f) motionBad("solo ball did not reach the foot");
                if (bestBounce > 0.28f) motionBad("bounce did not reach the ground");
                if (bestFist > 0.30f) motionBad("fist pass left the striking hand");
                printf("MOTION kick-contact sampled %d distance %.2f time %.3f duration %.3f\n",
                       sawKickContact, contactKick, game_action_contact(GAME_ACT_KICK), game_action_duration(GAME_ACT_KICK));
                fflush(stdout);
                if (!sawKickContact) motionBad("kick contact frame was not sampled");
                if (bestKick > 0.40f || contactKick > 0.40f) motionBad("kick did not meet the foot");
            }
        }
    }
    if (frame >= 830 && frame < 900) {
        float u = (float)(frame - 830) / 70.0f;
        float dur = game_action_duration(GAME_ACT_CATCH);
        if (game.ball_team != 0) scenarioCarry(0, me, p->x, p->z);
        p->action = GAME_ACT_CATCH; p->action_released = 1;
        p->action_time = u * dur * 0.9f;
        camHands = 1; camMode = 5;
    }
    if (frame >= 910 && frame < 980) {
        GamePlayer *k = &game.players[0][0];
        float u = (float)(frame - 910) / 70.0f;
        float dur = game_action_duration(GAME_ACT_CATCH);
        k->x = p->x; k->z = p->z + 2.0f; k->facing_x = 1; k->facing_z = 0;
        scenarioCarry(0, 0, k->x, k->z);
        k->action = GAME_ACT_CATCH; k->action_released = 1; k->action_time = u * dur * 0.9f;
        game_select_player(&game, 0);
        camMode = 5; camHands = 1;
    }
    if (frame == 905) {
        head = s->pose[boneHead].translation.y;
        if (head < 1.15f) motionBad("catch folded the carrier");
        printf("MOTION catch head %.2f\n", head); fflush(stdout);
    }
    if (frame == 990) {
        float hy = as[0].pose[boneHead].translation.y;
        printf("MOTION keeper head %.2f\n", hy); fflush(stdout);
        if (hy < 0.7f) motionBad("keeper folded");
        game_select_player(&game, me);
        camMode = 1; camHands = 0;
    }
    /* a few outfield players running together, so this is not only one isolated body */
    if (frame >= 990 && frame < 1110) {
        int k;
        float march = (float)(frame - 990) * 0.12f;
        camMode = 1;
        camHardSnap = 1;
        camFocus = W(70.0f + march, 1.0f, 42.0f);
        p->x = 70.0f + march; p->z = 42.0f; p->facing_x = 1; p->facing_z = 0;
        p->action = GAME_ACT_NONE;
        pad.axis[0] = 0;
        for (k = 1; k <= 4; k++) {
            GamePlayer *q = &game.players[0][k];
            q->x = 62.0f + march + (float)k * 2.4f;
            q->z = 42.0f + (float)(k - 2) * 2.6f;
            q->facing_x = 1; q->facing_z = 0;
            q->action = GAME_ACT_NONE;
        }
        game.players[1][3].x = 84.0f + march; game.players[1][3].z = 38.0f;
        game.players[1][3].facing_x = -1; game.players[1][3].facing_z = 0;
        game.players[1][4].x = 88.0f + march; game.players[1][4].z = 46.0f;
        game.players[1][4].facing_x = -1; game.players[1][4].facing_z = 0;
    }
    if (frame == 1110) {
        probeFoot("match");
        printf("MOTION %s\n", motionFail ? "FAILED" : "OK");
        fflush(stdout);
        motionDone = 1;
    }
    (void)stateT;
}

static void checkHold(const char *tag)
{
    int idx;
    const GamePlayer *p;
    const AnimState *s;
    float dl, dr, yaw, head;
    if (game.ball_team < 0 || game.ball_player < 0 || boneHandL < 0 || boneHead < 0) return;
    idx = game.ball_team * GAME_TEAM_SIZE + game.ball_player;
    p = &game.players[game.ball_team][game.ball_player];
    s = &as[idx];
    yaw = poseYaw(s, p);
    dl = Vector3Distance(boneWorld(s, boneHandL, p->x, p->z, yaw), ballDrawPos);
    dr = Vector3Distance(boneWorld(s, boneHandR, p->x, p->z, yaw), ballDrawPos);
    head = s->pose[boneHead].translation.y;
    printf("HOLD %s nearer-wrist %.3f m (L %.3f R %.3f) head %.2f speed %.2f act %d ball-y %.2f\n",
           tag, fminf(dl, dr), dl, dr, head, s->speed, p->action, ballDrawPos.y);
    fflush(stdout);
    if (fminf(dl, dr) > 0.20f) {
        if (gripReviewProbe && !strcmp(tag, "motion-sprint")) {
            printf("MOTION grip-probe rejected: nearer wrist %.3f m exceeds 0.20 m\n", fminf(dl, dr));
            fflush(stdout);
        } else {
            fprintf(stderr, "ball is %.3f m from the nearer wrist (%s)\n", fminf(dl, dr), tag);
            exit(2);
        }
    }
    if (s->speed < 4.0f && (dl > 0.22f || dr > 0.22f)) {
        fprintf(stderr, "standing carry should use both hands (%s: L %.3f R %.3f)\n", tag, dl, dr);
        exit(2);
    }
    if (head < 1.05f) {
        fprintf(stderr, "carrier head is at %.2f m (%s); the pose has folded\n", head, tag);
        exit(2);
    }
}

typedef struct RaylibPresentationFrameCtx {
    int sw;
    int sh;
    float world_dt;
    int paused;
    int screen_state;
    int intro_demo;
    float state_time;
    const char *shot_title;
} RaylibPresentationFrameCtx;

static GaaRenderSnapshot frameSnapshot;
static RaylibPresentationFrameCtx frameRenderCtx;

static int raylibRenderFrame(void *ctx, const GaaRenderSnapshot *snap, const GaaRenderConfig *cfg)
{
    const RaylibPresentationFrameCtx *fc = (const RaylibPresentationFrameCtx *)ctx;
    (void)cfg;
    if (!fc || !snap) return 0;
    replayDofActive = snap->camera.replay_dof;
    renderDynamicPlayerShadows((Vector3){ snap->camera.target[0], snap->camera.target[1], snap->camera.target[2] });
    int usedPost = postBegin(fc->sw, fc->sh);
    if (usedPost) {
        BeginMode3D(cam);
        showMarkers = fc->screen_state == ST_PLAY && !fc->intro_demo && !demo;
        double w0 = GetTime();
        drawWorld(fc->world_dt);
        EndMode3D();
        tWorld = GetTime() - w0 - tSkin;
        postEnd();
    }

    BeginDrawing();
    if (usedPost) {
        ClearBackground(BLACK);
        postPresent(fc->sw, fc->sh);
    } else {
        ClearBackground((Color){ weatherCfg.clear_rgb[0], weatherCfg.clear_rgb[1], weatherCfg.clear_rgb[2], 255 });
        glClearStencil(0); glClear(GL_STENCIL_BUFFER_BIT);
        BeginMode3D(cam);
        showMarkers = fc->screen_state == ST_PLAY && !fc->intro_demo && !demo;
        double w0 = GetTime();
        drawWorld(fc->world_dt);
        EndMode3D();
        tWorld = GetTime() - w0 - tSkin;
    }
    double h0 = GetTime();
    if (fc->screen_state == ST_INTRO) drawTitle(fc->sw, fc->sh, fc->state_time, fc->shot_title);
    else if (fc->screen_state == ST_MENU) drawMenu(fc->sw, fc->sh);
    else if (fc->screen_state == ST_SETTINGS) drawSettings(fc->sw, fc->sh);
    else if (fc->screen_state == ST_ONLINE) drawOnlineLobby(fc->sw, fc->sh);
    else if (fc->screen_state == ST_SEASON) drawSeasonHub(fc->sw, fc->sh);
    else { drawHUD(fc->sw, fc->sh); if (training) drawTrainingHUD(fc->sw, fc->sh); }
    if (showControls) drawControls(fc->sw, fc->sh);
    if (fc->paused && fc->screen_state == ST_PLAY) {
        char settingsLine[160];
        DrawText("PAUSED", fc->sw / 2 - MeasureText("PAUSED", 48) / 2, fc->sh / 2 - 24, 48, GOLD);
        /* #825: the pause screen echoes the match settings. */
        gaa_match_settings_summary(&matchSettings, settingsLine, sizeof settingsLine);
        DrawText(settingsLine, fc->sw / 2 - MeasureText(settingsLine, 18) / 2, fc->sh / 2 + 36, 18, RAYWHITE);
    }
    if (skinBanner) {
        const char *lab = gpuSkin ? "GPU SKIN" : "CPU SKIN";
        DrawRectangle(12, 78, 240, 40, (Color){ 0, 0, 0, 210 });
        DrawText(lab, 22, 86, 30, gpuSkin ? (Color){ 120, 255, 160, 255 } : (Color){ 255, 210, 80, 255 });
    }
    if (showPerf) drawPerf(fc->sw);
    tHud = GetTime() - h0;
    double s0 = GetTime();
    EndDrawing();
    tSwap = GetTime() - s0;
    return 1;
}

static const GaaPresentationBackend raylibBackend = {
    GAA_PRESENTATION_ABI_VERSION,
    "raylib-opengl33",
    &frameRenderCtx,
    raylibRenderFrame
};

static void render_frame(const GameState *sim, float alpha, const GaaRenderConfig *cfg)
{
    game_build_render_snapshot(sim, alpha, cfg, weatherMode, clockT, crowdExcite, &frameSnapshot);
    for (int t = 0; t < 2; t++)
        for (int i = 0; i < GAME_TEAM_SIZE; i++)
            frameSnapshot.players[t][i].grass_stain = as[t * GAME_TEAM_SIZE + i].grassStain;
    frameSnapshot.camera.eye[0] = cam.position.x;
    frameSnapshot.camera.eye[1] = cam.position.y;
    frameSnapshot.camera.eye[2] = cam.position.z;
    frameSnapshot.camera.target[0] = cam.target.x;
    frameSnapshot.camera.target[1] = cam.target.y;
    frameSnapshot.camera.target[2] = cam.target.z;
    frameSnapshot.camera.fovy = cam.fovy;
    frameSnapshot.camera.replay_dof = replayActive;
    gaa_presentation_submit(&raylibBackend, &frameSnapshot, cfg);
}

/* Normal match-clock advance (exact live logic, factored verbatim from main's loop for #1030).
 * Called once per fixed simulation tick by runMatchRecording; called once per live loop dt by main. */
static void advanceMatchClock(float dt)
{
            if (!training && !game.shootout_active && !onlineActive) clockT += dt;
            float periodSecs = gaa_period_seconds(gaa_profile_gaelic(), game.half);
            /* #825 match length: 35 min/half = today's clock; extra time stays
             * 10-minute periods whatever the half length. */
            if (game.half <= 2) periodSecs *= matchSettings.match_minutes / 35.0f;
            if (!game.shootout_active && clockT >= periodSecs && !game_play_to_finish(&game)) {
                clockT = 0;
                if (game.half == 1) {
                    game_start_half(&game, 2);
                    halfTimeBanner = 3.5f;
                    simPrevValid = 0;
                    startPeriodBreak(PB_HALF_TIME);
                    sfxPlay(SND_WHISTLE_LONG, 1.0f);
                    commentarySay(0, "Half-time whistle... and we're back for the second half.");
                } else if (game.half == 2) {
                    if (game.extra_time_enabled && game_is_level(&game)) {
                        game_start_extra_time(&game, 1);
                        halfTimeBanner = 3.5f;
                        simPrevValid = 0;
                        startPeriodBreak(PB_EXTRA_TIME);
                        sfxPlay(SND_WHISTLE_LONG, 1.0f);
                        commentarySay(0, "Level after 70 minutes! Extra time - two ten-minute periods.");
                    } else {
                        fullTime = 1;
                        startPeriodBreak(PB_FULL_TIME);
                        if (seasonActive) seasonRecordCompletedMatch();
                        sfxPlay(SND_WHISTLE_LONG, 1.0f);
                        commentarySay(0, "Full time! %s %d-%02d, %s %d-%02d.", teamName(0), game.team_goals[0], game.team_points[0], teamName(1), game.team_goals[1], game.team_points[1]);
                    }
                } else if (game.half == 3) {
                    game_start_extra_time(&game, 2);
                    halfTimeBanner = 3.5f;
                    simPrevValid = 0;
                    startPeriodBreak(PB_EXTRA_TIME);
                    sfxPlay(SND_WHISTLE_LONG, 1.0f);
                    commentarySay(0, "Second period of extra time underway!");
                } else {
                    if (game_is_level(&game)) {
                        game_start_shootout(&game);
                        halfTimeBanner = 3.5f;
                        simPrevValid = 0;
                        startPeriodBreak(PB_SHOOTOUT);
                        sfxPlay(SND_WHISTLE_LONG, 1.0f);
                        commentarySay(0, "Still level after extra time! 11-metre penalty shootout!");
                    } else {
                        fullTime = 1;
                        startPeriodBreak(PB_FULL_TIME);
                        if (seasonActive) seasonRecordCompletedMatch();
                        sfxPlay(SND_WHISTLE_LONG, 1.0f);
                        commentarySay(0, "Full time after extra time! %s %d-%02d, %s %d-%02d.", teamName(0), game.team_goals[0], game.team_points[0], teamName(1), game.team_goals[1], game.team_points[1]);
                    }
                }
            }
            if (game.shootout_winner >= 0 && !fullTime) {
                fullTime = 1;
                startPeriodBreak(PB_FULL_TIME);
                if (seasonActive) seasonRecordCompletedMatch();
                sfxPlay(SND_WHISTLE_LONG, 1.0f);
                commentarySay(0, "%s win the penalty shootout %d-%d!", teamName(game.shootout_winner),
                              game.shootout_score[0], game.shootout_score[1]);
            }
}

// Deterministic AI-vs-AI match recording (#1030) shared across all three sports.
#define MREC_SPORT_ENUM "gaelic-football-3d"
#define MREC_BALL_ASSET "assets/models/gaelic_ball.glb"
#define MREC_AWAY_ASSET ((const char *)0)
#define MREC_EXTRA_ASSET ((const char *)0)
#define MREC_ASSET_PREFIX "Gaelic_Football_3d/"
#include "../../shared/sports_core/match_recorder.h"

int main(int argc, char **argv)
{
    { int mrecEarlyRc = recEarlyParse(argc, argv); if (mrecEarlyRc) return mrecEarlyRc; }
    int shots = 0, skipIntro = 0, bench = 0, simHashTicks = -1, assetSmoke = 0, cliQuality = -1, cliTier = -1, cliWeather = -1, shots31 = 0, shots34 = 0, shotsMotion = 0, startTraining = 0;
    const char *recordPath = NULL, *recordMotion = NULL, *motionCache = NULL, *motionBake = NULL, *bindDump = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--asset-smoke") == 0) assetSmoke = 1;
        else if (strcmp(argv[i], "--screenshots") == 0) shots = 1;
        else if (strcmp(argv[i], "--no-motion-match") == 0) motionMatching = 0;
        else if (strcmp(argv[i], "--no-trajectory-match") == 0) trajectoryMatch = 0;
        else if (strcmp(argv[i], "--match-mode") == 0 && i + 1 < argc) {
            const char *m = argv[++i];
            if (!strcmp(m, "database")) matchMode = AM_MATCH_DATABASE;
            else if (!strcmp(m, "learned")) matchMode = AM_MATCH_LEARNED;
            else if (!strcmp(m, "hybrid")) matchMode = AM_MATCH_HYBRID;
            else { fprintf(stderr, "--match-mode: unknown mode '%s' (database|learned|hybrid)\n", m); return 2; }
        }
        else if (strcmp(argv[i], "--match-model") == 0 && i + 1 < argc) matchModelPath = argv[++i];
        else if (strcmp(argv[i], "--ai-mode") == 0 && i + 1 < argc) {
            const char *m = argv[++i];
            if (!strcmp(m, "rule")) aiMode = AI_ML_MODE_RULE;
            else if (!strcmp(m, "learned")) aiMode = AI_ML_MODE_LEARNED;
            else if (!strcmp(m, "hybrid")) aiMode = AI_ML_MODE_HYBRID;
            else { fprintf(stderr, "--ai-mode: unknown mode '%s' (rule|learned|hybrid)\n", m); return 2; }
        }
        else if (strcmp(argv[i], "--ai-model") == 0 && i + 1 < argc) aiModelPath = argv[++i];
        else if (strcmp(argv[i], "--no-meshy") == 0) useMeshy = 0;
        else if (strcmp(argv[i], "--kick-release-assist") == 0) kickReleaseAssist = 1;
        else if (strcmp(argv[i], "--jog-arm-assist") == 0) jogArmAssist = 1;
        else if (strcmp(argv[i], "--jog-hand-relax") == 0) jogHandRelax = 1;
        else if (strcmp(argv[i], "--jog-hand-relax-strong") == 0) jogHandRelax = 2;
        else if (strcmp(argv[i], "--jog-hand-relax-mirrored") == 0) jogHandRelax = 3;
        else if (strcmp(argv[i], "--jog-hand-relax-curled") == 0) jogHandRelax = 4;
        else if (strcmp(argv[i], "--motion-cache") == 0 && i + 1 < argc) motionCache = argv[++i];
        else if (strcmp(argv[i], "--bake-motion") == 0 && i + 1 < argc) motionBake = argv[++i];
        else if (strcmp(argv[i], "--dump-motion-bind") == 0 && i + 1 < argc) bindDump = argv[++i];
        else if (strcmp(argv[i], "--model") == 0 && i + 1 < argc) playerGlb = argv[++i];
        else if (strcmp(argv[i], "--shots-motion") == 0) shotsMotion = 1, skinBanner = 1, skipIntro = 1;
        else if (strcmp(argv[i], "--action-review") == 0 && i + 1 < argc) {
            const char *group = argv[++i];
            actionReviewGroup = !strcmp(group, "kick") ? 0 : !strcmp(group, "catch") ? 1 : !strcmp(group, "pickup") ? 2 : -1;
            if (actionReviewGroup < 0) { fprintf(stderr, "--action-review: unknown group '%s'\n", group); return 2; }
            shotsMotion = 1; skinBanner = 1; skipIntro = 1;
        }
        else if (strcmp(argv[i], "--record-motion") == 0 && i + 1 < argc) { recordMotion = argv[++i]; shotsMotion = 1; skinBanner = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--demo") == 0) cmdDemo = demo = 1, skipIntro = 1;
        else if (strcmp(argv[i], "--cpu-skin") == 0) forceCpuSkin = 1;
        else if (strcmp(argv[i], "--bench-skip") == 0 && i + 1 < argc) benchSkip = atoi(argv[++i]);
        else if (strcmp(argv[i], "--bench-nodraw") == 0) benchNoDraw = 1;
        else if (strcmp(argv[i], "--bench") == 0) bench = i + 1 < argc && argv[i + 1][0] != '-' ? atoi(argv[++i]) : 600, benchMode = 1, skipIntro = 1;
        else if (strcmp(argv[i], "--sim-hash") == 0) simHashTicks = i + 1 < argc && argv[i + 1][0] != '-' ? atoi(argv[++i]) : 180;
        else if (strcmp(argv[i], "--quality") == 0 && i + 1 < argc) cliQuality = atoi(argv[++i]);
        else if (strncmp(argv[i], "--tier=", 7) == 0) {
            GaaRenderTier parsed = GAA_RENDER_TIER_LAPTOP;
            if (gaa_render_tier_parse(argv[i] + 7, &parsed)) cliTier = (int)parsed;
        } else if (strcmp(argv[i], "--tier") == 0 && i + 1 < argc) {
            GaaRenderTier parsed = GAA_RENDER_TIER_LAPTOP;
            if (gaa_render_tier_parse(argv[++i], &parsed)) cliTier = (int)parsed;
        } else if (strncmp(argv[i], "--weather=", 10) == 0) {
            GaaWeatherMode pw = GAA_WEATHER_DAY;
            if (gaa_weather_parse(argv[i] + 10, &pw)) cliWeather = (int)pw;
        } else if (strcmp(argv[i], "--weather") == 0 && i + 1 < argc) {
            GaaWeatherMode pw = GAA_WEATHER_DAY;
            if (gaa_weather_parse(argv[++i], &pw)) cliWeather = (int)pw;
        } else if (strcmp(argv[i], "--auto-tier") == 0) { tierAutoMode = 1; tierUserLocked = 0; }
        else if (strcmp(argv[i], "--no-post") == 0) noPostFx = 1;
        else if (strcmp(argv[i], "--shots31") == 0) shots31 = 1, skipIntro = 1;
        else if (strcmp(argv[i], "--shots32") == 0) shots31 = 2, skipIntro = 1;
        else if (strcmp(argv[i], "--shots34") == 0) shots34 = 1, skipIntro = 1;
        else if (strcmp(argv[i], "--training") == 0) startTraining = 1, skipIntro = 1;
        else if (strcmp(argv[i], "--server") == 0 && i + 1 < argc) snprintf(onlineServerUrl, sizeof onlineServerUrl, "%s", argv[++i]);
        else if (strcmp(argv[i], "--no-intro") == 0) skipIntro = 1;
        else if (strcmp(argv[i], "--record-intro") == 0 && i + 1 < argc) recordPath = argv[++i];
        else if (strcmp(argv[i], "--shot-director") == 0 && i + 1 < argc) { directorShotDir = argv[++i]; directorShotMode = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--shot-lower") == 0 && i + 1 < argc) { lowerShotDir = argv[++i]; lowerShotMode = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--shot-setpiece") == 0 && i + 1 < argc) { setPieceShotDir = argv[++i]; setPieceShotMode = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--shot-breaks") == 0 && i + 1 < argc) { breakShotDir = argv[++i]; breakShotMode = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--broadcast-demo") == 0) { broadcastDemoMode = 1; skipIntro = 1; }
        /* #828 frame-time governor */
        else if (strcmp(argv[i], "--gov-off") == 0) govOff = 1;
        else if (strcmp(argv[i], "--gov-on") == 0) govForce = 1;
        else if (strcmp(argv[i], "--gov-pin") == 0 && i + 1 < argc) govPin = atoi(argv[++i]);
        else if (strcmp(argv[i], "--bench-report") == 0) benchReport = 1;
    }
    if (assetSmoke) {
        static const char *requiredAssets[] = {
            "assets/BarlowSemiCondensed-Bold.ttf",
            "assets/OFL-Barlow.txt",
            "assets/input/gamecontrollerdb.txt",
            "assets/models/gaelic_ball.glb",
            "assets/models/gaelic_player.glb",
            "assets/models/gaelic_player.motion.json",
            "assets/models/gaelic_player.parts",
            "assets/models/meshy_clips.json",
            "assets/textures/ball_normal.png",
            "assets/textures/ball_rough_ao.png",
            "assets/textures/kit_away.png",
            "assets/textures/kit_gk_away.png",
            "assets/textures/kit_gk_home.png",
            "assets/textures/kit_home.png",
            "assets/textures/kit_normal.png",
            "assets/textures/kit_referee.png",
            "assets/textures/kit_rough_ao.png",
            "assets/textures/kit_umpire.png",
            "assets/textures/turf_normal.png"
        };
        for (int i = 0; i < (int)(sizeof requiredAssets / sizeof requiredAssets[0]); i++) {
            if (!FileExists(requiredAssets[i])) {
                fprintf(stderr, "missing packaged runtime asset: %s\n", requiredAssets[i]);
                return 1;
            }
        }
        printf("PACKAGED_ASSETS_OK count=%d directory=%s\n",
               (int)(sizeof requiredAssets / sizeof requiredAssets[0]), GetWorkingDirectory());
        return 0;
    }
    if (simHashTicks >= 0) return gaa_dump_sim_hash("gaelic", simHashTicks);
    if (benchReport && !bench) bench = 600, benchMode = 1, skipIntro = 1;
    if (motionBake && !motionMatching) { fprintf(stderr, "--bake-motion cannot be used with --no-motion-match\n"); return 1; }
    if (recordPath) SetTraceLogLevel(LOG_WARNING);
    if (!recordMatchPath) ChangeDirectory(GetApplicationDirectory());
    if (!gameInitUserDataDirectory()) {
        fprintf(stderr, "Cannot create Gaelic Football 3D user data directory. Set GAELIC_FOOTBALL_HOME to a writable folder.\n");
        return 1;
    }
    if (!recordMatchPath) loadSettings();
    /* #828 frame-time governor: active in interactive play by default; bench
     * and screenshot runs keep fixed quality unless --gov-on forces it (the
     * capture paths must stay deterministic). */
    {
        int capture = shots || shots31 || shots34 || shotsMotion || recordPath || bench;
        fg_init(&fgov, FG_STEP_COUNT - 1);
        if (govOff || (capture && !govForce)) fg_set_enabled(&fgov, 0);
        if (govPin >= 0) fg_pin(&fgov, govPin);
    }
    /* #781: ball parameters are data, not a rebuild. The file is opt-in so the
     * shipped feel is exactly what the golden vectors record; a bad file is a
     * hard error rather than a half-applied model. */
    {
        const char *paramsPath = getenv("GF_BALL_PARAMS");
        const SportsBallParams *bp = game_ball_params();
        if (paramsPath && *paramsPath) {
            char *text = LoadFileText(paramsPath);
            int applied;
            if (!text) { fprintf(stderr, "cannot read GF_BALL_PARAMS=%s\n", paramsPath); return 1; }
            applied = game_set_ball_params_from_text(text);
            UnloadFileText(text);
            if (applied < 0) {
                fprintf(stderr, "GF_BALL_PARAMS=%s is not a valid ball parameter file\n", paramsPath);
                return 1;
            }
            bp = game_ball_params();
            printf("BALL_PHYSICS source=%s keys=%d\n", paramsPath, applied);
        } else {
            printf("BALL_PHYSICS source=default\n");
        }
        printf("BALL_PHYSICS model=%u gravity=%.3f radius=%.3f drag_linear=%.4f "
               "drag_quadratic=%.6f magnus=%.6f speed_gain=%.1f "
               "restitution=(%.2f,%.2f) variation=%.2f\n",
               (unsigned)SPORTS_BALL_MODEL_VERSION, bp->gravity, bp->radius,
               bp->drag_linear, bp->drag_quadratic, bp->magnus, bp->magnus_speed_gain,
               bp->restitution[SPORTS_BALL_SURFACE_GRASS],
               bp->restitution[SPORTS_BALL_SURFACE_HARD], bp->bounce_variation);
    }
    /* #781 S4: contest impulses, opt-in like every other physics slice. Loading
     * a parameter file is itself an opt-in, so a tuned file cannot sit in the
     * repo while the solver is off - which is how a parameter file ends up
     * looking like it does something. */
    {
        const char *path = getenv("GF_CONTEST_PARAMS");
        const char *enable = getenv("GF_CONTEST_PHYSICS");
        int on = enable && *enable && strcmp(enable, "0") != 0;
        if (path && *path) {
            char *text = LoadFileText(path);
            int applied;
            if (!text) { fprintf(stderr, "cannot read GF_CONTEST_PARAMS=%s\n", path); return 1; }
            applied = game_set_contest_params_from_text(&game, text);
            UnloadFileText(text);
            if (applied < 0) {
                fprintf(stderr, "GF_CONTEST_PARAMS=%s is not a valid contest parameter file\n", path);
                return 1;
            }
            printf("CONTEST_PHYSICS source=%s keys=%d\n", path, applied);
            on = 1;
        } else {
            printf("CONTEST_PHYSICS source=default\n");
        }
        game.contest_physics = on;
        printf("CONTEST_PHYSICS model=%u enabled=%d shoulder_max_impulse=%.1f tackle_max_impulse=%.1f\n",
               SPORTS_CONTEST_MODEL_VERSION, on,
               (double)game.contest_params[SPORTS_CONTEST_SHOULDER].max_impulse,
               (double)game.contest_params[SPORTS_CONTEST_TACKLE].max_impulse);
    }
    if (cliWeather >= 0) {
        weatherMode = (GaaWeatherMode)cliWeather;
        weatherCfg = gaa_weather_config_for_mode(weatherMode);
    }
    if (cliTier >= 0) applyRenderTier((GaaRenderTier)cliTier, 1);
    if (cliQuality >= 0) {
        int lq = ((cliQuality % 3) + 3) % 3;
        applyRenderTier(gaa_render_tier_from_quality(lq), 1);
        gfxQuality = lq;
    }
    if (benchNoDraw && !bench) {
        benchNoDraw = 0; /* --bench-nodraw only means something alongside --bench N */
    }
    unsigned int flags = FLAG_WINDOW_RESIZABLE;
    if (!bench && !shots && !shots31 && !shots34 && !shotsMotion && !recordPath && !recordMatchPath) flags |= FLAG_VSYNC_HINT;
    if (renderCfg.msaa_hint || gfxQuality == 2) flags |= FLAG_MSAA_4X_HINT;
    SetConfigFlags(flags);
    InitWindow(recordMatchPath ? s_rec.width : 1280, recordMatchPath ? s_rec.height : 720, "Sunday League: Gaelic Football");
    SetExitKey(KEY_NULL);
    if (!recordMatchPath) ChangeDirectory(GetApplicationDirectory());
    SetTargetFPS(bench ? 0 : 60);
    padLoadMappings();
    SetRandomSeed(7);
    rlSetClipPlanes(0.3, 2600.0);

    const char *lowReview = getenv("GF_KICK_REVIEW_LOW");
    lowKickReview = shotsMotion && getenv("GF_KICK_REVIEW") && lowReview && strcmp(lowReview, "1") == 0;
    const char *shiftReview = getenv("GF_KICK_REVIEW_SHIFT");
    kickShiftReview = shotsMotion && getenv("GF_KICK_REVIEW") && shiftReview && strcmp(shiftReview, "1") == 0;
    actionPathEnabled = getenv("GF_NO_ACTION_PATH") ? 0 : 1;
    printf("ACTION_PATH presentation_root_path=%s\n", actionPathEnabled ? "on" : "off");
    printf("CONTACT_IK support_foot_hold=%s\n", ga_contact_ik_enabled() ? "on" : "off");
    initClipNames();
    for (int i = 0; i < C_COUNT; i++) clipIdx[i] = -1;
    if (FileExists(playerGlb)) {
        model = LoadModel(playerGlb);
        anims = LoadModelAnimations(playerGlb, &animCount);
        for (int i = 0; i < animCount; i++) {
            if ((strcmp(anims[i].name, "bounce") == 0 ||
                 (clipBounce < 0 && strcmp(anims[i].name, "mz_bounce") == 0)) &&
                IsModelAnimationValid(model, anims[i])) clipBounce = i;
            for (int k = 0; k < C_COUNT; k++)
                if (CLIP_NAMES[k][0] && strcmp(anims[i].name, CLIP_NAMES[k]) == 0 && IsModelAnimationValid(model, anims[i])) clipIdx[k] = i;
        }
        haveModel = model.meshCount > 0 && MODEL_BONECOUNT(model) <= MAX_BONES;
        loadParts(playerGlb);
        loadMotionSidecar(playerGlb);   /* #829 sidecar first, .grip still overrides */
        loadGrip(playerGlb);
        for (int k = 0; k < C_REQUIRED; k++) if (clipIdx[k] < 0) { haveModel = 0; TraceLog(LOG_WARNING, "GAME: clip '%s' missing", CLIP_NAMES[k]); }
        if (haveModel) {
            TraceLog(LOG_INFO, "GAME: %d actions play Meshy clips", applyMeshyActions());
            applyKickTakePolicy();
        }
    }
    stadiumInit();
    if (haveModel) {
        boneFootL = findBone("foot_l"); boneFootR = findBone("foot_r");
        boneHandL = findBone("hand_l"); boneHandR = findBone("hand_r"); boneHead = findBone("head");
        boneNeck = findBone("neck_01");
        bonePelvis = findBone("pelvis"); if (bonePelvis < 0) bonePelvis = 0;
        boneSpine = findBone("spine_03");
        boneSpine1 = findBone("spine_01");
        boneThighL = findBone("thigh_l"); boneThighR = findBone("thigh_r");
        boneCalfL = findBone("calf_l"); boneCalfR = findBone("calf_r");
        boneToeL = findBone("ball_l"); boneToeR = findBone("ball_r");
        boneArmUL = findBone("upperarm_l"); boneArmUR = findBone("upperarm_r");
        boneArmLL = findBone("lowerarm_l"); boneArmLR = findBone("lowerarm_r");
        boneMidL = findBone("middle_01_l"); boneMidR = findBone("middle_01_r");
        boneThumbL = findBone("thumb_01_l"); boneThumbR = findBone("thumb_01_r");
        scratch = anims[clipIdx[C_IDLE]];
        scratchPosePtr[0] = scratchPose;
#if RAYLIB_VERSION_MAJOR >= 6
        scratch.keyframeCount = 1; scratch.keyframePoses = scratchPosePtr;
#else
        scratch.frameCount = 1; scratch.framePoses = scratchPosePtr;
#endif
        buildLeftKicks();
        detectContacts();
        detectJogDirection();
        detectJogArmProfile();
        detectJogHandProfile();
        initActionMetadata();
        buildMotionDatabase(motionBake ? NULL : motionCache);
        if (!actionCacheLoaded) buildActionDatabase();
        pickFootProbe();
        attachBoneAttributes();
        if (haveLit) for (int m = 0; m < model.materialCount; m++) model.materials[m].shader = gpuSkin ? skinShader : litShader;
        TraceLog(LOG_INFO, "GAME: %d clips loaded, %d bones", C_COUNT, MODEL_BONECOUNT(model));
    }
    if (bindDump) {
        FILE *out = haveModel ? fopen(bindDump,"wb") : NULL;
        int ok = out != NULL;
        if (out) {
            for (int b=0;b<MODEL_BONECOUNT(model);++b) {
                Quaternion q=QuaternionNormalize(bindOf(b).rotation);
                if (fprintf(out,"%s %.9g %.9g %.9g %.9g\n",MODEL_BONES(model)[b].name,q.x,q.y,q.z,q.w)<0) ok=0;
            }
            if (fclose(out)) ok=0;
        }
        if (!ok) { fprintf(stderr,"Could not dump model bind rotations\n"); CloseWindow(); return 1; }
    }
    if (motionBake) {
        int ok = haveModel && motionReady && mm_cache_save(motionBake, playerGlb, MOTION_RAYLIB_VERSION, &motionDb, &actionDb);
        if (ok) printf("Baked %d gait rows and %d action rows to %s\n", motionDb.count, actionDb.count, motionBake);
        else fprintf(stderr, "Could not bake motion cache: %s\n", motionBake);
        CloseWindow();
        return ok ? 0 : 1;
    }
    for (int k = 0; k < KIT_COUNT; k++) {
        kits[k] = LoadTexture(TextFormat("assets/textures/kit_%s.png", KIT_FILES[k]));
        GenTextureMipmaps(&kits[k]); SetTextureFilter(kits[k], TEXTURE_FILTER_TRILINEAR);
    }
    rebuildTeamKits();
    for (int i = 0; i < N_CHAR; i++) { as[i].clip = C_IDLE; as[i].prevClip = -1; as[i].blend = 1; }
    sfxInit(recordPath == NULL && !recordMatchPath);
    replayAutoAllowed = !(bench || shots || shots31 || shots34 || shotsMotion || recordPath != NULL);
    if (recordMatchPath) replayAutoAllowed = 0;

    newMatch();
    cam.up = (Vector3){ 0, 1, 0 }; cam.fovy = 40; cam.projection = CAMERA_PERSPECTIVE;
    cam.position = (Vector3){ 0, 15, 30 };
    int state = skipIntro ? ST_PLAY : ST_INTRO;
    float stateT = 0;
    int introDemo = 1;                         /* AI v AI during intro and menu */
    if (state == ST_PLAY) introDemo = 0;
    if (bench) { demo = 1; camMode = 0; }
    bc_director_init(&director);
    lt_init(&lowerThird);
    sp_init(&setPiece);
    pb_init(&periodSeq);
    /* A capture script owns the camera; so does a player playing a match. An AI-vs-AI
       match is watched rather than played, so it gets direction by default - F8 turns
       it off. */
    directorLock = shots || shots31 || shots34 || shotsMotion || directorShotMode || lowerShotMode ||
                   setPieceShotMode || breakShotMode || recordPath;
    shotsScriptMode = shots || shots31 || shots34 || shotsMotion || bench;
    directorOn = demo && !directorLock;
    if (startTraining) newTraining();
    const int benchEvidence = bench && getenv("GF_BENCH_EVIDENCE") != NULL;
    double benchT0 = 0, benchSum[6] = { 0 }; int benchN = 0;

    FILE *rec = NULL, *recWav = NULL;
    long wavSamples = 0;
    if (recordPath) {
        rec = fopen(recordPath, "wb");
        recWav = fopen(TextFormat("%s.wav", recordPath), "wb");
        if (recWav) { unsigned char hdr[44] = { 0 }; fwrite(hdr, 1, 44, recWav); }
    }
    GameEvent lastEv = GAME_EVENT_NONE; float lastEvTime = 0;
    int frame = 0;
    int quit = 0;
    if (recordMatchPath) { int mrecRunRc = runMatchRecording(argc, argv, cliWeather); CloseWindow(); return mrecRunRc; }
    while (!WindowShouldClose() && !quit) {
        double frameStart = GetTime();
        /* Live frames go through sports_sim_frame (60 Hz, max 4 ticks, drop the rest).
         * Capture clocks stay fixed: see shared/sports_core/FIXED_STEP.md. */
        float dt = (shots || shots31 || shots34 || shotsMotion || rec || bench) ? ((rec || shotsMotion) ? 1.0f / 30.0f : SPORTS_FIXED_DT) : GetFrameTime();
        if (shotsMotion && getenv("GF_KICK_REVIEW") && !getenv("GF_CARRY_REVIEW")) dt = 1.0f / kickReviewFps();
        tSkin = tUpdate = tWorld = tHud = tSwap = 0; skinnedThisFrame = 0; tMatch = 0;        frame++;
        releaseFlash++;
        stateT += dt;
        padUpdate();
        hapticsTick(GetFrameTime());
        /* #828 frame-time governor: observe only, then apply the ladder to
         * renderCfg (presentation). Sim input/state/timing are never touched. */
        {
            float govMs = GetFrameTime() * 1000.0f;
            skinMs[gpuSkin ? 0 : 1] += (float)(tSkin * 1000.0) * 0.1f -
                                       skinMs[gpuSkin ? 0 : 1] * 0.1f;
            if (skinProbe > 0) {
                if (--skinProbe == 0) {
                    int wantGpu = skinMs[0] <= skinMs[1];   /* measured-faster mode */
                    if (wantGpu && !gpuSkin) setSkinMode(1, 0);
                    else if (!wantGpu && gpuSkin) setSkinMode(0, 0);
                    skinProbed = 1;
                    TraceLog(LOG_INFO, "GOVERNOR: skin probe done gpu=%.2fms cpu=%.2fms -> %s",
                             skinMs[0], skinMs[1], gpuSkin ? "GPU" : "CPU");
                }
            }
            if (fg_tick(&fgov, govMs, GetTime())) {
                FgChange *c = &fgov.log[(fgov.log_count - 1) % FG_LOG_CAP];
                gaa_governor_config_for_step(&govBaseCfg, fgov.step, &renderCfg);
                TraceLog(LOG_INFO, "GOVERNOR: step %d (%s) -> %d (%s) p95 %.1fms ema %.1fms",
                         c->from, fg_step_name(c->from), fgov.step, fg_step_name(fgov.step),
                         fg_p95(&fgov), fgov.ema_ms);
                /* skin lever: probe once so the choice is measured, not guessed */
                if (fgov.step >= FG_STEP_SKIN && !skinProbed && !skinProbe) {
                    skinBeforeProbe = gpuSkin ? 0 : 1;
                    setSkinMode(!gpuSkin, 0);
                    skinProbe = 90;
                }
            }
        }
        if (directorShotMode) shotScriptDirector(frame, &state, &stateT, &introDemo);
        if (lowerShotMode) shotScriptLower(frame, &state, &stateT, &introDemo);
        if (setPieceShotMode) shotScriptSetPiece(frame, &state, &stateT, &introDemo);
        if (breakShotMode) shotScriptBreaks(frame, &state, &stateT, &introDemo);
        if (broadcastDemoMode) shotScriptBroadcastDemo(frame, (double)GetTime(), &state, &stateT, &introDemo);
        if (shots31 == 1) shotScript31(frame, &state, &stateT, &introDemo);
        if (shots31 == 2) shotScript32(frame, &state, &stateT, &introDemo);
        if (shots34) shotScript34(frame, &state, &stateT, &introDemo);
        if (shotsMotion && actionReviewGroup >= 0) shotScriptActionReview(frame, &state, &introDemo);
        else if (shotsMotion && getenv("GF_CARRY_REVIEW")) shotScriptCarryReview(frame, &state, &introDemo);
        else if (shotsMotion && getenv("GF_KICK_REVIEW")) shotScriptKickReview(frame, &state, &introDemo);
        else if (shotsMotion && getenv("GF_CONTACT_REVIEW")) shotScriptContactReview(frame, &state, &introDemo);
        else if (shotsMotion && getenv("GF_PBR_WEATHER_REVIEW")) shotScriptPbrReview(frame, &state, &introDemo);        else if (shotsMotion) shotScriptMotion(frame, &state, &stateT, &introDemo);
        int confirm = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || padAnyConfirm();
        if (IsKeyPressed(KEY_F1) || padPressed(GAMEPAD_BUTTON_MIDDLE_LEFT)) showControls = !showControls;
        if (showControls && (IsKeyPressed(KEY_ESCAPE) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT))) showControls = 0;
        if (IsKeyPressed(KEY_F2)) toggleRenderTier(1);
        if (IsKeyPressed(KEY_F3)) showPerf = !showPerf;
        if (IsKeyPressed(KEY_F4)) setSkinMode(!gpuSkin, 1);
        if (IsKeyPressed(KEY_F5)) {
            static const char *PASS_NAMES[3] = { "Assisted", "Semi", "Manual" };
            passAssistMode = (passAssistMode + 1) % 3;
            game.pass_assist_mode = passAssistMode;
            saveSettings();
            commentarySay(0, "Pass assist: %s (F5)", PASS_NAMES[passAssistMode]);
        }
        if (IsKeyPressed(KEY_F6) && state == ST_PLAY && !training && !shots && !shots31 && !shots34 && !shotsMotion && !rec) {
            if (replayActive) replayStop();
            else replayStart();
        }
        if (IsKeyPressed(KEY_F7)) cycleWeather(1, 1);
        if (IsKeyPressed(KEY_F8) && !directorLock) {
            directorOn = !directorOn;
            if (!directorOn) { bc_director_init(&director); directorShot = BC_SHOT_PLAY; }
            commentarySay(GAME_EVENT_NONE, "Broadcast direction %s", directorOn ? "on" : "off");
        }

        if (state == ST_INTRO && (stateT >= INTRO_SECONDS || (confirm && !rec))) {
            if (rec) break;
            state = ST_MENU; stateT = 0; confirm = 0;
        }
        if (state == ST_MENU) {
            static float stickHeld = 0;
            float sy = padAxis(GAMEPAD_AXIS_LEFT_Y), sx = padAxis(GAMEPAD_AXIS_LEFT_X);
            int stickUp = 0, stickDown = 0, stickL = 0, stickR = 0;
            if (fabsf(sy) > 0.6f || fabsf(sx) > 0.6f) { if (stickHeld <= 0) { stickUp = sy < -0.6f; stickDown = sy > 0.6f; stickL = sx < -0.6f; stickR = sx > 0.6f; stickHeld = 0.28f; } else stickHeld -= dt; }
            else stickHeld = 0;
            if (!showControls) {
                int leftP = IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_LEFT) || stickL;
                int rightP = IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || stickR;
                if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_UP) || stickUp) menuSel = (menuSel + MENU_N - 1) % MENU_N;
                if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_DOWN) || stickDown) menuSel = (menuSel + 1) % MENU_N;
                if (menuSel == 6 && (leftP || rightP)) {
                    homeCounty = (homeCounty + (rightP ? 1 : GAME_TEAM_COUNT - 1)) % GAME_TEAM_COUNT;
                    if (homeCounty == awayCounty) homeCounty = (homeCounty + (rightP ? 1 : GAME_TEAM_COUNT - 1)) % GAME_TEAM_COUNT;
                    rebuildTeamKits(); saveSettings();
                }
                if (menuSel == 7 && (leftP || rightP)) {
                    awayCounty = (awayCounty + (rightP ? 1 : GAME_TEAM_COUNT - 1)) % GAME_TEAM_COUNT;
                    if (awayCounty == homeCounty) awayCounty = (awayCounty + (rightP ? 1 : GAME_TEAM_COUNT - 1)) % GAME_TEAM_COUNT;
                    rebuildTeamKits(); saveSettings();
                }
                if (menuSel == 9 && (leftP || rightP)) toggleRenderTier(1);
                if (menuSel == 10 && (leftP || rightP)) cycleWeather(rightP ? 1 : -1, 1);
            }
            if (confirm && !showControls) {
                if (menuSel == 0) { local2P = 0; onlineActive = 0; seasonActive = 0; newMatch(); demo = cmdDemo; state = ST_PLAY; introDemo = 0; stateT = 0; commentarySay(0, "Welcome to HQ - %s against %s, and the ball is in.", teamName(0), teamName(1)); }
                else if (menuSel == 1) { local2P = 1; onlineActive = 0; seasonActive = 0; newMatch(); demo = 0; state = ST_PLAY; introDemo = 0; stateT = 0; commentarySay(0, "2P Local Match: %s v %s!", teamName(0), teamName(1)); }
                else if (menuSel == 2) { local2P = 0; seasonActive = 0; onlineDisconnect(); state = ST_ONLINE; stateT = 0; snprintf(onlineStatus, sizeof onlineStatus, "Ready. Press H to host, Q quick match, or J to join."); }
                else if (menuSel == 3) { local2P = 0; onlineActive = 0; seasonOpenMode(GAA_SEASON_CHAMPIONSHIP); state = ST_SEASON; stateT = 0; }
                else if (menuSel == 4) { local2P = 0; onlineActive = 0; seasonOpenMode(GAA_SEASON_LEAGUE); state = ST_SEASON; stateT = 0; }
                else if (menuSel == 5) { local2P = 0; onlineActive = 0; seasonActive = 0; newTraining(); demo = 0; state = ST_PLAY; introDemo = 0; stateT = 0; commentarySay(0, "Training: solo, bounce, hand pass and kick at will. The ball comes back to you."); }
                else if (menuSel == 6) {
                    homeCounty = (homeCounty + 1) % GAME_TEAM_COUNT;
                    if (homeCounty == awayCounty) homeCounty = (homeCounty + 1) % GAME_TEAM_COUNT;
                    rebuildTeamKits(); saveSettings();
                }
                else if (menuSel == 7) {
                    awayCounty = (awayCounty + 1) % GAME_TEAM_COUNT;
                    if (awayCounty == homeCounty) awayCounty = (awayCounty + 1) % GAME_TEAM_COUNT;
                    rebuildTeamKits(); saveSettings();
                }
                else if (menuSel == 8) showControls = 1;
                else if (menuSel == 9) toggleRenderTier(1);
                else if (menuSel == 10) cycleWeather(1, 1);
                else if (menuSel == 11) { state = ST_SETTINGS; stateT = 0; settingsSel = 0; }
                else quit = 1;
                confirm = 0;
            }
        }
        if (state == ST_SETTINGS) {
            /* #825 pre-match settings: every action works from the pad alone
             * (D-pad + A/B), the keyboard mirrors it. #826 adds the pad rows
             * and the calibration / remap sub-pages. */
            static float stickHeld = 0;
            float sy = padAxis(GAMEPAD_AXIS_LEFT_Y), sx = padAxis(GAMEPAD_AXIS_LEFT_X);
            int stickUp = 0, stickDown = 0, stickL = 0, stickR = 0;
            if (fabsf(sy) > 0.6f || fabsf(sx) > 0.6f) { if (stickHeld <= 0) { stickUp = sy < -0.6f; stickDown = sy > 0.6f; stickL = sx < -0.6f; stickR = sx > 0.6f; stickHeld = 0.28f; } else stickHeld -= dt; }
            else stickHeld = 0;
            int upP = IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_UP) || stickUp;
            int downP = IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_DOWN) || stickDown;
            int leftP = IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_LEFT) || stickL;
            int rightP = IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || stickR;
            if (settingsSub) {
                /* #826 sub-page: shared input, B/Esc returns to the rows. */
                if (padSettingsSubInput(settingsSub, dt)) settingsSub = 0;
                confirm = 0;
            } else {
            if (upP) settingsSel = (settingsSel + SETTINGS_N - 1) % SETTINGS_N;
            if (downP) settingsSel = (settingsSel + 1) % SETTINGS_N;
            if ((leftP || rightP) && !showControls) {
                int d = rightP ? 1 : -1;
                switch (settingsSel) {
                case 0: matchSettings.difficulty = (GaaDifficulty)(((int)matchSettings.difficulty + d + GAA_DIFFICULTY_COUNT) % GAA_DIFFICULTY_COUNT); break;
                case 1:
                    matchSettings.assists = (GaaAssistProfile)(((int)matchSettings.assists + d + GAA_ASSISTS_COUNT) % GAA_ASSISTS_COUNT);
                    passAssistMode = matchSettings.assists == GAA_ASSISTS_SIMULATION ? 2 : 0;
                    break;
                case 2: matchSettings.match_minutes = matchSettings.match_minutes <= 10 ? (d > 0 ? 20 : 35) :
                                                      matchSettings.match_minutes <= 20 ? (d > 0 ? 35 : 10) :
                                                      (d > 0 ? 10 : 20); break;
                case 3: matchSettings.wind = matchSettings.wind ? 0 : 1; break;
                case 4: matchSettings.referee_strictness = (matchSettings.referee_strictness + d + 3) % 3; break;
                case 5: matchSettings.camera_preset = (matchSettings.camera_preset + d + 6) % 6; break;
                /* #826 pad rows */
                case 6:
                    pads[0].cfg.rumble_enabled = !pads[0].cfg.rumble_enabled;
                    pad.cfg = pads[0].cfg;
                    padSaveProfile(&pad);
                    break;
                case 7:
                    pads[0].cfg.rumble_intensity = Clamp(pads[0].cfg.rumble_intensity + d * 0.05f, 0.0f, 1.0f);
                    pad.cfg = pads[0].cfg;
                    padSaveProfile(&pad);
                    break;
                case 8:
                    padHapticSlot(0, PAD_HAPTIC_GOAL, 1.0f);
                    break;
                default: break;
                }
                saveSettings();
            }
            /* #826: A opens the pad sub-pages or fires the rumble test. */
            if (confirm && settingsSel == 6) {
                pads[0].cfg.rumble_enabled = !pads[0].cfg.rumble_enabled;
                pad.cfg = pads[0].cfg;
                padSaveProfile(&pad);
                confirm = 0;
            } else if (confirm && settingsSel == 8) {
                padHapticSlot(0, PAD_HAPTIC_GOAL, 1.0f);
                confirm = 0;
            } else if (confirm && settingsSel == 9) {
                settingsSub = 1; confirm = 0;
            } else if (confirm && settingsSel == 10) {
                settingsSub = 2; confirm = 0;
            }
            if (confirm || IsKeyPressed(KEY_ESCAPE) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT)) {
                state = ST_MENU; stateT = 0; confirm = 0;
            }
            }
        }
        if (state == ST_ONLINE) {
            if (IsKeyPressed(KEY_LEFT)) { homeCounty = (homeCounty + GAME_TEAM_COUNT - 1) % GAME_TEAM_COUNT; saveSettings(); }
            if (IsKeyPressed(KEY_RIGHT)) { homeCounty = (homeCounty + 1) % GAME_TEAM_COUNT; saveSettings(); }
            if (IsKeyPressed(KEY_C)) onlineEditingCode = !onlineEditingCode;
            {
                int ch = GetCharPressed();
                while (ch > 0) {
                    if ((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')) {
                        if (ch >= 'a' && ch <= 'z') ch -= 32;
                        int n = (int)strlen(onlineRoomCode);
                        if (n >= 5) { memmove(onlineRoomCode, onlineRoomCode + 1, 4); onlineRoomCode[4] = (char)ch; onlineRoomCode[5] = '\0'; }
                        else { onlineRoomCode[n] = (char)ch; onlineRoomCode[n + 1] = '\0'; }
                    }
                    ch = GetCharPressed();
                }
            }
            if (IsKeyPressed(KEY_BACKSPACE)) {
                int n = (int)strlen(onlineRoomCode);
                if (n > 0) onlineRoomCode[n - 1] = '\0';
            }
            if (IsKeyPressed(KEY_H)) onlineBeginSession(1);
            if (IsKeyPressed(KEY_Q)) onlineBeginSession(2);
            if (IsKeyPressed(KEY_J)) onlineBeginSession(0);
            if (IsKeyPressed(KEY_ESCAPE) && !showControls) { onlineDisconnect(); state = ST_MENU; stateT = 0; }
            if (npClient) {
                NpEvent ev;
                Np_Poll(npClient);
                while (Np_NextEvent(npClient, &ev)) {
                    if (ev.type == NP_EV_ROOM) {
                        char pk[8];
                        snprintf(onlineRoomCode, sizeof onlineRoomCode, "%s", ev.room);
                        snprintf(pk, sizeof pk, "%d", homeCounty);
                        Np_Pick(npClient, pk);
                        Np_Ready(npClient, true);
                        snprintf(onlineStatus, sizeof onlineStatus, "Room %s joined (slot %d) - ready!", ev.room, ev.slot + 1);
                    } else if (ev.type == NP_EV_COUNTDOWN) {
                        Np_Loaded(npClient);
                        snprintf(onlineStatus, sizeof onlineStatus, "Opponent ready - starting match...");
                    } else if (ev.type == NP_EV_START) {
                        onlineStarted = 1;
                        onlineActive = 1;
                        onlineRole = ev.slot;
                        homeCounty = atoi(ev.picks[0]) % GAME_TEAM_COUNT;
                        awayCounty = atoi(ev.picks[1]) % GAME_TEAM_COUNT;
                        if (homeCounty == awayCounty) awayCounty = (homeCounty + 1) % GAME_TEAM_COUNT;
                        SetRandomSeed(ev.seed ? ev.seed : 7);
                        newMatch();
                        game_set_teams(&game, homeCounty, awayCounty, 9);
                        rebuildTeamKits();
                        demo = 0; introDemo = 0; state = ST_PLAY; stateT = 0;
                        commentarySay(0, "Online lockstep match live: %s v %s!", teamName(0), teamName(1));
                    } else if (ev.type == NP_EV_ERROR || ev.type == NP_EV_MATCH_END || ev.type == NP_EV_PEER_LEFT) {
                        snprintf(onlineStatus, sizeof onlineStatus, "%s", ev.text[0] ? ev.text : "Disconnected");
                    }
                }
            }
        }
        if (state == ST_SEASON) {
            if (IsKeyPressed(KEY_ONE)) seasonViewTab = 0;
            if (IsKeyPressed(KEY_TWO)) seasonViewTab = 1;
            if (IsKeyPressed(KEY_THREE)) seasonViewTab = 2;
            if (IsKeyPressed(KEY_S)) {
                gaa_season_sim_round(&seasonState);
                seasonSaveNow();
            }
            if (IsKeyPressed(KEY_N)) {
                GaaSeasonMode m = seasonState.active_mode;
                gaa_season_init(&seasonState, 1, homeCounty, (unsigned int)(GetTime() * 1000.0) + 1u);
                seasonState.active_mode = m;
                seasonSaveNow();
            }
            if ((IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE) || confirm) && !showControls) {
                int nxH = -1, nxA = -1;
                if (gaa_season_next_fixture(&seasonState, &nxH, &nxA, NULL, 0)) {
                    homeCounty = nxH;
                    awayCounty = nxA;
                    seasonActive = 1;
                    local2P = 0; onlineActive = 0;
                    newMatch();
                    demo = 0; introDemo = 0; state = ST_PLAY; stateT = 0;
                    commentarySay(0, "%s: %s v %s!", seasonState.active_mode == GAA_SEASON_CHAMPIONSHIP ? "Championship" : "League", teamName(0), teamName(1));
                }
                confirm = 0;
            }
            if (IsKeyPressed(KEY_ESCAPE) && !showControls) { state = ST_MENU; stateT = 0; }
        }
        if (state == ST_PLAY) {
            if (replayActive && (IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_ESCAPE) || confirm)) {
                replayStop();
                confirm = 0;
            }
            if (spectatorMatchMode()) {
                if (IsKeyPressed(KEY_C)) specCamPref = tcs_pref_next(specCamPref);
                if (IsKeyPressed(KEY_M))
                    radarMode = (radarMode == GAME_RADAR_OFF) ? GAME_RADAR_FULL : GAME_RADAR_OFF;
            } else {
                if (IsKeyPressed(KEY_C)) camMode = (camMode + 1) % CAM_COUNT;
                if (!(game.restart_pending && game.restart_type == GAME_RESTART_KICKOUT)) {
                    if (padPressed(GAMEPAD_BUTTON_LEFT_FACE_UP)) camMode = (camMode + 1) % CAM_COUNT;
                    if (padPressed(GAMEPAD_BUTTON_LEFT_FACE_DOWN)) camMode = (camMode + CAM_COUNT - 1) % CAM_COUNT;
                }
                for (int k = 0; k < CAM_COUNT; k++) if (IsKeyPressed(KEY_ONE + k)) camMode = k;
                if (IsKeyPressed(KEY_M)) radarMode = (radarMode + 1) % 3;
            }
            if (IsKeyPressed(KEY_T)) game.solo_rhythm = !game.solo_rhythm;
            if (!onlineActive && (IsKeyPressed(KEY_P) || (padPressed(GAMEPAD_BUTTON_MIDDLE_RIGHT) && !fullTime))) paused = !paused;
            if (confirm && fullTime) {
                if (seasonActive) {
                    seasonRecordCompletedMatch();
                    state = ST_SEASON; stateT = 0;
                } else if (onlineActive) {
                    onlineDisconnect();
                    state = ST_MENU; stateT = 0;
                } else {
                    newMatch();
                }
                confirm = 0;
            }
            if (IsKeyPressed(KEY_ESCAPE) && !showControls && !replayActive) {
                if (onlineActive) onlineDisconnect();
                if (seasonActive && fullTime) seasonRecordCompletedMatch();
                state = seasonActive ? ST_SEASON : ST_MENU;
                introDemo = !seasonActive; local2P = 0; stateT = 0; paused = 0; if (training) newMatch();
            }
        }

        /* scripted scenes for headless verification */
        if (shots) {
            static int shotAt = -1; static const char *shotName = NULL;
            static int gotHook = 0, gotFree = 0, gotKick = 0;
            if (frame == 90) { shotAt = frame; shotName = "v3_01_intro_title.png"; }
            if (frame == 560) { shotAt = frame; shotName = "v3_02_intro_hill_end.png"; }
            if (frame == 640) { state = ST_MENU; stateT = 0; }
            if (frame == 680) { shotAt = frame; shotName = "v3_03_menu.png"; }
            if (frame == 700) { newMatch(); state = ST_PLAY; introDemo = 0; demo = 1; camMode = 0; }
            if (frame == 1000) { shotAt = frame; shotName = "v3_04_broadcast_stadium.png"; }
            if (frame == 1010) { camOverride = 1; camOverrideT = 0; }
            if (frame == 1060) { shotAt = frame; shotName = "v3_05_stadium_wide.png"; }
            if (frame == 1070) { camOverride = 0; camMode = 3; }
            if (frame == 1130) { shotAt = frame; shotName = "v3_06_behind_goal.png"; }
            if (frame == 1140) { scenarioCarry(0, 10, 75, 30); camMode = 5; }
            if (frame == 1185) { shotAt = frame; shotName = "v3_07_lighting_shadows.png"; }
            if (frame == 1200) {          /* special move: hook on the carrier -> straight red */
                scenarioCarry(1, 5, 82, 40); demo = 0;
                game_select_player(&game, 9);
                game.players[0][9].x = 80.4f; game.players[0][9].z = 40.0f; game.players[0][9].facing_x = 1; game.players[0][9].facing_z = 0;
                camMode = 1;
            }
            if (frame == 1202) { GameInput sp = { 0 }; sp.special = 1; game_update(&game, sp, 1.0f / 60.0f); }
            if (!gotHook && frame > 1202 && frame < 1300 && game.card_time > 0 && game.card_type == GAME_CARD_RED) { gotHook = 1; TakeScreenshot("v3_08_hook_contact_red.png"); camOverride = 2; camOverrideT = 0; }
            if (frame == 1330) { shotAt = frame; shotName = "v3_09_red_card_shown.png"; }
            if (frame == 1400) {          /* cynical pull-down -> black card + sin bin */
                camOverride = 0; demo = 1;
                scenarioCarry(1, 6, 60, 30);
                game_force_foul(&game, 0, 4, GAME_FOUL_PULL_DOWN);
                camOverride = 2; camOverrideT = 0;
            }
            if (frame == 1480) { shotAt = frame; shotName = "v3_10_black_card_shown.png"; }
            if (frame == 1500) { camOverride = 0; camMode = 0; }
            if (frame == 1700) { shotAt = frame; shotName = "v3_11_sin_bin_hud.png"; }
            if (frame == 1710) showControls = 1;
            if (frame == 1720) { shotAt = frame; shotName = "v3_12_controller_overlay.png"; }
            if (frame == 1730) showControls = 0;
            if (frame == 1740) {          /* free kick off the ground: place kick */
                scenarioCarry(0, 11, 98, 36);
                game_force_foul(&game, 1, 6, GAME_FOUL_TECHNICAL);
                camMode = 1; demo = 1;
            }
            if (!gotFree && frame > 1740 && frame < 2100 && releaseFlash == 1 && lastReleaseAction == GAME_ACT_FREE_KICK) { gotFree = 1; shotAt = frame - 1; shotName = "v3_13_free_kick_place_contact.png"; }
            if (frame == 2120) { scenarioCarry(0, 13, 95, 40); camMode = 1; }
            if (frame == 2122) { GameInput k = { 0 }; k.kick = 1; k.power = 0.8f; game_update(&game, k, 1.0f / 60.0f); }
            if (!gotKick && frame > 2122 && frame < 2200 && releaseFlash == 1) { gotKick = 1; shotAt = frame - 1; shotName = "v3_14_kick_contact.png"; }
            if (frame == shotAt + 1 && shotName) { TakeScreenshot(shotName); shotName = NULL; }
            if (frame > 2260) break;
        }

        int frozen = showControls && state == ST_PLAY && !shots && !shots31 && !shots34;   /* the test screen pauses play */
        game.sim_paused = paused || frozen || fullTime;
        if (replayActive) {
            replayClock += dt * 0.55f;
            int idx = (int)(replayClock * 60.0f);
            if (idx >= replayCount) replayStop();
            else game = replayBuf[(replayStartIdx + idx) % REPLAY_CAP];
        } else if (!paused && !fullTime && !frozen && state != ST_ONLINE && state != ST_SEASON) {
            if (replayPending) {
                replayDelay -= dt;
                if (replayDelay <= 0.0f) replayStart();
            }
            if (state == ST_PLAY) scorebugAnim = fminf(1.0f, scorebugAnim + dt * 2.4f);
            if (scoreFlashT[0] > 0.0f) scoreFlashT[0] -= dt;
            if (scoreFlashT[1] > 0.0f) scoreFlashT[1] -= dt;
            if (p2SwitchFlash > 0.0f) p2SwitchFlash -= dt;
            double u0 = GetTime();
            if (onlineActive && npClient && state == ST_PLAY) {
                NpEvent ev;
                Np_Poll(npClient);
                while (Np_NextEvent(npClient, &ev)) {
                    if (ev.type == NP_EV_MATCH_END || ev.type == NP_EV_PEER_LEFT || ev.type == NP_EV_ERROR) {
                        commentarySay(0, "Online match ended: %s", ev.text[0] ? ev.text : "Disconnected");
                        onlineDisconnect();
                        state = ST_MENU; stateT = 0;
                        break;
                    }
                }
                if (onlineActive && npClient && Np_InMatch(npClient)) {
                    int swLocal = 0;
                    Np_SetLocalInput(npClient, readOnlineLocalInputMask(&swLocal));
                    int due = Np_StepsDue(npClient);
                    int steps = 0;
                    while (due-- > 0) {
                        uint16_t bits[2] = { 0, 0 };
                        if (!Np_FrameInputs(npClient, bits)) break;
                        GameInput i0, i1;
                        int sw0 = 0, sw1 = 0;
                        unpackOnlineMask(bits[0], 0, &i0, &sw0);
                        unpackOnlineMask(bits[1], 1, &i1, &sw1);
                        if (sw0) manualSwitchTeam(0);
                        if (sw1) manualSwitchTeam(1);
                        simPrevGame = game;
                        simPrevValid = 1;
                        game_update_two(&game, &i0, &i1, 1.0f / 60.0f);
                        uint32_t h = game_state_hash(&game);
                        Np_FrameDone(npClient, h);
                        steps++;
                    }
                    simRenderAlpha = 1.0f;
                    if (steps > 0) clockT += steps * (1.0f / 60.0f);
                }
            } else {
                GameInput in, in2;
                int ai = state != ST_PLAY || introDemo || demo;
                in = ai ? demoInput() : readInput(dt);
                if (local2P && !ai) in2 = readInputP2(dt);
                if (shotsMotion && actionReviewGroup >= 0) in = actionReviewInput(frame, kickReviewFps());
                else if (shotsMotion && getenv("GF_CARRY_REVIEW")) in = carryReviewInput(frame);
                else if (shotsMotion && getenv("GF_CONTACT_REVIEW")) in = contactReviewInput(frame);
                else if (shotsMotion && getenv("GF_PBR_WEATHER_REVIEW")) in = pbrReviewInput(frame);
                else if (shotsMotion && getenv("GF_KICK_REVIEW")) {
                    int fps = kickReviewFps();
                    /* Rules still count steps and may interrupt; no possession reset. */
                    in = kickReviewInput(frame, fps, getenv("GF_KICK_REVIEW_MOVING") != NULL);
                    if (in.kick && getenv("GF_KICK_REVIEW_MOVING")) {
                        GamePlayer *p = &game.players[0][9];
                        printf("KICK_REVIEW approach x=%.4f z=%.4f movement=%.3f steps=%d fps=%d camera=%s\n",
                               p->x, p->z, p->movement, game.steps_carried, fps,
                               getenv("GF_KICK_REVIEW_BROADCAST") ? "broadcast" : "side");
                        if (p->x < 70.1f || p->movement < .1f || game.ball_team != 0 || game.ball_player != 9)
                            motionBad("moving kick approach did not retain possession and move");
                    }
                }
                if (state == ST_PLAY && !ai && !shots) applyAssist(&in);
                if (shots || shots31 || shots34 || shotsMotion || rec) {
                    simPrevValid = 0;
                    simRenderAlpha = 1.0f;
                    game_update(&game, in, dt);
                    if (shotsMotion && getenv("GF_PBR_WEATHER_REVIEW") && !replayActive) {
                        replayPush();
                        replayPush();
                    }
                    if (captureTrace.active) {
                        const GamePlayer *cp = &game.players[0][9];
                        const char *aname = cp->action == GAME_ACT_BOUNCE ? "bounce" :
                                            cp->action == GAME_ACT_HANDPASS ? "handpass" : "other";
                        char meta[192];
                        snprintf(meta, sizeof meta, "{\"holder_team\": %d, \"holder_player\": %d, \"in_flight\": %d}",
                                 game.ball_team, game.ball_player, game.ball.in_flight);
                        if (capturePrevAction == GAME_ACT_NONE && cp->action != GAME_ACT_NONE) {
                            am_sync_trace_add_event(&captureTrace, frame, (double)frame / 30.0,
                                                    "action_start", aname, 0, 9, meta);
                        } else if (capturePrevAction != GAME_ACT_NONE && cp->action == GAME_ACT_NONE) {
                            const char *pname = capturePrevAction == GAME_ACT_BOUNCE ? "bounce" :
                                                capturePrevAction == GAME_ACT_HANDPASS ? "handpass" : "other";
                            am_sync_trace_add_event(&captureTrace, frame, (double)frame / 30.0,
                                                    "action_end", pname, 0, 9, meta);
                        }
                        capturePrevAction = cp->action;
                    }
                } else {
                    GameState pre = game;
                    int steps = game_step_fixed(&game, &in, (local2P && !ai) ? &in2 : NULL, dt, &simAccum);
                    if (game.sim_last_dropped_steps > 0)
                        TraceLog(LOG_WARNING, "sports_sim: dropped %d ticks (%.3f s) after %d catch-up steps at %d Hz",
                                 game.sim_last_dropped_steps, game.sim_last_dropped_steps * SPORTS_FIXED_DT,
                                 SPORTS_MAX_CATCHUP_STEPS, SPORTS_FIXED_HZ);
                    if (steps > 0) { simPrevGame = pre; simPrevValid = 1; }
                    simRenderAlpha = simPrevValid ? Clamp(simAccum / SPORTS_FIXED_DT, 0.0f, 1.0f) : 1.0f;
                    if (!training && state == ST_PLAY && steps > 0) replayPush();
                }
                if (shotsMotion && actionReviewGroup >= 0) {
                    /* One line per resolved segment. A release is measured on the
                     * tick the ball leaves; a trigger-resolved action (catch,
                     * pickup, bounce) has no such tick - the limb meets the ball
                     * somewhere inside it - so it reports the closest the drawn
                     * limb gets to the drawn ball while the action is drawn, and
                     * the line is emitted when the action ends. */
                    GamePlayer *p = &game.players[0][9];
                    static int trackedAction = GAME_ACT_NONE;
                    static float trackedMin;
                    if (releaseFlash == 0 && lastReleaseAction != GAME_ACT_NONE) {
                        int handLimb = lastReleaseAction == GAME_ACT_HANDPASS;
                        actionReviewRecord("release", lastReleaseAction, handLimb ? "hand" : "foot",
                                           drawnContactGap(&as[9], p, ballDrawPos, handLimb ? 1 : 0), frame);
                    }
                    if (p->action == GAME_ACT_CATCH || p->action == GAME_ACT_PICKUP ||
                        p->action == GAME_ACT_BOUNCE) {
                        /* A bounce is played by the hand, a catch by the hands, a
                         * toe-lift by whichever foot the clip uses. */
                        int limb = p->action == GAME_ACT_PICKUP ? 2 : 1;
                        float gap = drawnContactGap(&as[9], p, ballDrawPos, limb);
                        if (p->action != trackedAction) { trackedAction = p->action; trackedMin = gap; }
                        else if (gap >= 0.0f && (trackedMin < 0.0f || gap < trackedMin)) trackedMin = gap;
                    } else if (trackedAction != GAME_ACT_NONE) {
                        actionReviewRecord("contact", trackedAction,
                                           trackedAction == GAME_ACT_PICKUP ? "nearest" : "hand",
                                           trackedMin, frame);
                        trackedAction = GAME_ACT_NONE;
                    }
                }
                if (shotsMotion && getenv("GF_KICK_REVIEW")) {
                    GamePlayer *p = &game.players[0][9];
                    if (p->action == GAME_ACT_KICK) kickReviewStarted = 1;
                    if (releaseFlash == 0 && lastReleaseAction == GAME_ACT_KICK) {
                        ++kickReviewReleases;
                        /* The recording pipes one frame per rendered frame at kickReviewFps(), so the
                         * release lands at (frame-1)/fps in the video whatever the capture rate.
                         * Preview cuts centre on it instead of a fixed second (#692). */
                        const int relFps = kickReviewFps();
                        printf("KICK_REVIEW release frame=%d action=%d time=%.6f flight=%d team=%d player=%d video_t=%.4f fps=%d\n",
                               frame, p->action, p->action_time, game.ball.in_flight, game.ball_team, game.ball_player,
                               (double)(frame - 1) / (double)relFps, relFps);
                        printf("CONTACT_IK release support=%s drift_before=%.3f drift_after=%.3f weight=%.2f enabled=%d (presentation only)\n",
                               contactIkSupportSide(GAME_ACT_KICK) == 1 ? "right" : "left",
                               contactIkDriftBefore, contactIkDriftAfter,
                               ga_contact_ik_weight(0.08f), ga_contact_ik_enabled());
                        const AnimState *ks = &as[9];
                        /* #646/#692: settle the phase question with numbers that cannot be
                         * confused: the drawn clip time, both feet and the ball height on the
                         * frame the sim releases. Poses are one frame behind (built at draw
                         * time), so this is a proxy, but the clip time says exactly which part
                         * of the animation the player is looking at. */
                        if (ks->poseValid && boneFootL >= 0 && boneFootR >= 0) {
                            Vector3 fl = boneWorld(ks, boneFootL, p->x, p->z, poseYaw(ks, p));
                            Vector3 fr = boneWorld(ks, boneFootR, p->x, p->z, poseYaw(ks, p));
                            int kick = fl.y >= fr.y ? boneFootL : boneFootR;
                            Vector3 kp = fl.y >= fr.y ? fl : fr;
                            printf("KICK_REVIEW pose clip=%d clip_t=%.3f action_t=%.3f foot_l_y=%.3f foot_r_y=%.3f kick_foot=%d kick_foot_y=%.3f ball_y=%.3f ball_to_kick_foot_m=%.3f (previous_frame_proxy)\n",
                                   ks->poseClip, ks->t, p->action_time, fl.y, fr.y, kick, kp.y,
                                   ballDrawPos.y, Vector3Distance(kp, ballDrawPos));
                        } else {
                            printf("KICK_REVIEW pose unavailable\n");
                        }
                        fflush(stdout);
                    }
                }
                if (state == ST_PLAY && !ai && !training && !shots34 && !shotsMotion) autoSwitch(dt);
                else { lastBT = game.ball_team; lastBP = game.ball_player; lastFlight = game.ball.in_flight; }
            }
            if (switchFlash > 0) switchFlash -= dt;
            if (halfTimeBanner > 0.0f) halfTimeBanner -= dt;
            if (training) trainingTick(dt);
            tUpdate = GetTime() - u0;
            if (!paused && !fullTime && !training && state == ST_PLAY && !game.shootout_active &&
                IsKeyPressed(KEY_N)) {
                int subIdx = -1;
                if (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) {
                    for (int i = 0; i < GAME_TEAM_SIZE; i++) {
                        if (game.players[0][i].off == 1 &&
                            game_substitute(&game, 0, i, GAME_SUB_BLACK_CARD)) {
                            subIdx = i;
                            break;
                        }
                    }
                    if (subIdx < 0 && game_substitute(&game, 0, game.selected_player, GAME_SUB_BLOOD))
                        subIdx = game.selected_player;
                } else {
                    subIdx = game_auto_substitute_tired(&game, 0, 0.99f);
                    if (subIdx < 0 && game.selected_player != 0 &&
                        game_substitute(&game, 0, game.selected_player, GAME_SUB_NORMAL))
                        subIdx = game.selected_player;
                }
                if (subIdx >= 0) as[subIdx].grassStain = 0.0f;
            }
            advanceMatchClock(dt);
            if (state == ST_MENU && !shots && stateT > 60.0f) { newMatch(); stateT = 0; }   /* keep the attract loop fresh */
        }
        {
            static double lastFire = -9; static GameEvent lastFired = GAME_EVENT_NONE;
            if (game.event != GAME_EVENT_NONE && (game.event != lastEv || game.event_time > lastEvTime + 0.05f) &&
                !(game.event == lastFired && GetTime() - lastFire < 1.5 && !shots && !rec)) {
                onGameEvent(game.event); lastFire = GetTime(); lastFired = game.event;
            }
        }
        lastEv = game.event; lastEvTime = game.event_time;
        if (celebT > 0) celebT -= dt;
        for (int i = 0; i < COMM_LINES; i++) commAge[i] += dt;
        /* crowd: tension builds near goal */
        {
            float dGoal = fminf(game.ball.x, GAME_PITCH_LENGTH - game.ball.x);
            float base = 0.22f + (dGoal < 30.0f ? (30.0f - dGoal) / 30.0f * 0.25f : 0.0f);
            if (crowdHold <= 0) crowdTarget = base;
            crowdExcite = Lerp(crowdExcite, crowdHold > 0 ? crowdTarget : base * 0.5f, fminf(1.0f, dt * 2.0f));
        }
        sfxUpdate(dt);
        if (recWav) {
            static float buf[4096];
            int n = SFX_RATE / 30;
            sfxMix(buf, n, dt);
            for (int i = 0; i < n; i++) { short v = (short)(Clamp(buf[i], -1, 1) * 32000); fwrite(&v, 2, 1, recWav); }
            wavSamples += n;
        }

        /* The director's holds run out on the frame clock whether or not it owns the
           camera this frame; this is the frame tick of the same call the events use. */
        directorShot = bc_director_update(&director, BC_EVENT_NONE, dt, directorAllowCut());
        lt_update(&lowerThird, dt);
        setPieceWatch(dt);
        pb_update(&periodSeq, dt);

        const char *shot = NULL;
        if (state == ST_INTRO) shot = introCamera(stateT, dt);
        else if (state == ST_MENU) { float a = stateT * 0.05f; cam.position = (Vector3){ sinf(a) * 120.0f, 45.0f, cosf(a) * 95.0f }; cam.target = (Vector3){ 0, 3, 0 }; cam.fovy = 50; }
        else updateCamera(dt);

        frameRenderCtx.sw = GetScreenWidth();
        frameRenderCtx.sh = GetScreenHeight();
        frameRenderCtx.world_dt = paused || frozen ? 0.0f : dt;
        frameRenderCtx.paused = paused;
        frameRenderCtx.screen_state = state;
        frameRenderCtx.intro_demo = introDemo;
        frameRenderCtx.state_time = stateT;
        frameRenderCtx.shot_title = shot;
        if (benchNoDraw) {
            /* Clock/state baselines do not need the scene: still drive the swap so the
             * window stays live and the timing samples stay comparable frame-to-frame. */
            BeginDrawing();
            ClearBackground(BLACK);
            EndDrawing();
            tSwap = GetTime() - frameStart;
        } else {
            render_frame(&game, simRenderAlpha, &renderCfg);
        }
        tFrame = GetTime() - frameStart;
        {
            static double autoWatchSumMs = 0.0;
            static int autoWatchN = 0;
            if (tierAutoMode && !tierUserLocked && renderTier == GAA_RENDER_TIER_BROADCAST &&
                !bench && !shots && !shots31 && !shots34 && !shotsMotion && !recordPath && frame > 90) {
                autoWatchSumMs += tFrame * 1000.0;
                if (++autoWatchN >= 90) {
                    if (gaa_render_should_fallback_fps(1, renderTier, autoWatchSumMs / (double)autoWatchN)) {
                        applyRenderTier(GAA_RENDER_TIER_LAPTOP, 0);
                        tierAutoMode = 0;
                        commentarySay(0, "Auto-switched to Laptop (iGPU) mode for smoother FPS");
                    }
                    autoWatchSumMs = 0.0;
                    autoWatchN = 0;
                }
            }
        }
        {
            float k = 0.08f;
            pSkin += (tSkin * 1000 - pSkin) * k; pUpdate += (tUpdate * 1000 - pUpdate) * k; pWorld += (tWorld * 1000 - pWorld) * k;
            pHud += (tHud * 1000 - pHud) * k; pSwap += (tSwap * 1000 - pSwap) * k; pFrame += (tFrame * 1000 - pFrame) * k;
        }
        if (benchEvidence) {
            printf("BENCH_STATE %d,%d,%d,%a,%d,%d,%d,%d,%d,%d,%d,%a,%a,%a\n",
                   frame, game.half, fullTime, clockT, game.team_goals[0], game.team_points[0],
                   game.team_goals[1], game.team_points[1], game.event, game.ball_team,
                   game.ball_player, game.ball.x, game.ball.z, game.ball.height);
            if (frame > 60) {
                printf("BENCH_SAMPLE %d,%.6f,%.6f,%.6f,%.6f,%.6f\n", frame,
                       tUpdate * 1000, tSkin * 1000, tWorld * 1000, tSwap * 1000, tFrame * 1000);
                /* Matcher cost on its own line, so a motion regression is
                 * separable from a rendering one. */
                printf("BENCH_MATCH %d,%.6f\n", frame, tMatch * 1000);
            }        }
        if (bench) {
            if (frame == 60) benchT0 = GetTime();
            if (frame > 60) {
                benchSum[0] += tFrame; benchSum[1] += tUpdate; benchSum[2] += tSkin; benchSum[3] += tWorld; benchSum[4] += tSwap; benchSum[5] += skinnedThisFrame; benchN++;
                benchMatchSum += tMatch;
                if (benchReport) {
                    if (brStride == 1 && bench > BENCH_RPT_CAP) brStride = bench / BENCH_RPT_CAP + 1;
                    if (brSkip++ % brStride == 0 && brN < BENCH_RPT_CAP) {
                        brFrame[brN] = (float)(tFrame * 1000); brUpdate[brN] = (float)(tUpdate * 1000);
                        brSkin[brN] = (float)(tSkin * 1000); brWorld[brN] = (float)(tWorld * 1000);
                        brHud[brN] = (float)(tHud * 1000); brSwap[brN] = (float)(tSwap * 1000);
                        brN++;
                    }
                }
            }
            if (frame >= 60 + bench) {
                double el = GetTime() - benchT0;
                printf("BENCH tier=%s quality=%s skin=%s frames=%d avg_fps=%.1f frame=%.2fms update=%.2f skin=%.2f world=%.2f gpu+swap=%.2f chars=%.1f match=%.3f\n",
                       gaa_render_tier_id(renderTier), QUALITY_NAMES[gfxQuality], gpuSkin ? "GPU" : "CPU", benchN, benchN / el, benchSum[0] / benchN * 1000, benchSum[1] / benchN * 1000,
                       benchSum[2] / benchN * 1000, benchSum[3] / benchN * 1000, benchSum[4] / benchN * 1000, benchSum[5] / benchN,
                       benchMatchSum / benchN * 1000);
                if (benchReport && brN > 0) {
                    /* #828: per-stage p50/p95/max table + one CI-parsable line.
                     * Cite device + command + commit wherever these numbers go. */
                    qsort(brFrame, (size_t)brN, sizeof(float), brCmp);
                    qsort(brUpdate, (size_t)brN, sizeof(float), brCmp);
                    qsort(brSkin, (size_t)brN, sizeof(float), brCmp);
                    qsort(brWorld, (size_t)brN, sizeof(float), brCmp);
                    qsort(brHud, (size_t)brN, sizeof(float), brCmp);
                    qsort(brSwap, (size_t)brN, sizeof(float), brCmp);
                    printf("BENCH_REPORT_TABLE stage=p50/p95/max(ms) over %d frames\n", brN);
                    printf("  frame  %.2f / %.2f / %.2f\n", brPct(brFrame, brN, 0.5f), brPct(brFrame, brN, 0.95f), brPct(brFrame, brN, 1.0f));
                    printf("  update %.2f / %.2f / %.2f\n", brPct(brUpdate, brN, 0.5f), brPct(brUpdate, brN, 0.95f), brPct(brUpdate, brN, 1.0f));
                    printf("  skin   %.2f / %.2f / %.2f\n", brPct(brSkin, brN, 0.5f), brPct(brSkin, brN, 0.95f), brPct(brSkin, brN, 1.0f));
                    printf("  world  %.2f / %.2f / %.2f\n", brPct(brWorld, brN, 0.5f), brPct(brWorld, brN, 0.95f), brPct(brWorld, brN, 1.0f));
                    printf("  hud    %.2f / %.2f / %.2f\n", brPct(brHud, brN, 0.5f), brPct(brHud, brN, 0.95f), brPct(brHud, brN, 1.0f));
                    printf("  swap   %.2f / %.2f / %.2f\n", brPct(brSwap, brN, 0.5f), brPct(brSwap, brN, 0.95f), brPct(brSwap, brN, 1.0f));
                    printf("BENCH_REPORT game=gaelic device=\"%s\" gl=\"%s\" raylib=%d.%d.%d res=%dx%d tier=%s quality=%s skin=%s gov=%s gov_step=%d frames=%d avg_fps=%.1f "
                           "frame_p50=%.2f frame_p95=%.2f frame_max=%.2f "
                           "update_p50=%.2f update_p95=%.2f skin_p50=%.2f skin_p95=%.2f "
                           "world_p50=%.2f world_p95=%.2f hud_p50=%.2f hud_p95=%.2f swap_p50=%.2f swap_p95=%.2f\n",
                           gpuRendererStr[0] ? gpuRendererStr : "unknown", gpuGlVersionStr,
                           RAYLIB_VERSION_MAJOR, RAYLIB_VERSION_MINOR, RAYLIB_VERSION_PATCH,
                           GetScreenWidth(), GetScreenHeight(),
                           gaa_render_tier_id(renderTier), QUALITY_NAMES[gfxQuality], gpuSkin ? "GPU" : "CPU",
                           fgov.enabled ? "on" : "off", fgov.step, brN, (double)brN / el,
                           brPct(brFrame, brN, 0.5f), brPct(brFrame, brN, 0.95f), brPct(brFrame, brN, 1.0f),
                           brPct(brUpdate, brN, 0.5f), brPct(brUpdate, brN, 0.95f),
                           brPct(brSkin, brN, 0.5f), brPct(brSkin, brN, 0.95f),
                           brPct(brWorld, brN, 0.5f), brPct(brWorld, brN, 0.95f),
                           brPct(brHud, brN, 0.5f), brPct(brHud, brN, 0.95f),
                           brPct(brSwap, brN, 0.5f), brPct(brSwap, brN, 0.95f));
                }
                fflush(stdout);
                break;
            }
        }
        if (shots34 && frame >= 70 && frame <= 175) {
            static FILE *clip = NULL;
            int rw = GetRenderWidth(), rh = GetRenderHeight();
            unsigned char *px;
            if (!clip) clip = fopen("/tmp/v34_clip.raw", "wb");
            px = rlReadScreenPixels(rw, rh);
            if (clip && px) fwrite(px, 1, (size_t)rw * rh * 4, clip);
            RL_FREE(px);
            if (frame == 175 && clip) { fclose(clip); clip = NULL; }
        }
        if (shotsMotion && getenv("GF_KICK_REVIEW") && !getenv("GF_CARRY_REVIEW")) logKickReviewTorso(frame);
        if (rec) {
            int rw = GetRenderWidth(), rh = GetRenderHeight();
            if (frame == 1) TraceLog(LOG_WARNING, "GAME: recording %dx%d", rw, rh);
            unsigned char *px = rlReadScreenPixels(rw, rh);
            fwrite(px, 1, (size_t)rw * rh * 4, rec);
            RL_FREE(px);
        }
#ifndef _WIN32
        if (recordMotion) {
            int rw = GetRenderWidth(), rh = GetRenderHeight();
            unsigned char *px;
            if (!motionMp4 && frame == 1) {
                int rfps = (shotsMotion && getenv("GF_KICK_REVIEW") && !getenv("GF_CARRY_REVIEW")) ? kickReviewFps() : 30;
                motionMp4 = am_capture_open_video_pipe(recordMotion, rw, rh, rfps);            }
            px = rlReadScreenPixels(rw, rh);
            if (motionMp4 && px) am_capture_write_rgba(motionMp4, px, rw, rh);
            RL_FREE(px);
        }
        if (motionDone && motionMp4) { am_capture_close_video_pipe(motionMp4); motionMp4 = NULL; }
#endif
        if (motionDone) { CloseWindow(); exit(motionFail ? 2 : 0); }
    }
    if (rec) fclose(rec);
    if (recWav) {   /* finish the WAV header */
        unsigned int dataBytes = (unsigned int)(wavSamples * 2), riff = 36 + dataBytes, fmtLen = 16, rate = SFX_RATE, byteRate = SFX_RATE * 2;
        unsigned short pcm = 1, ch = 1, align = 2, bits = 16;
        fseek(recWav, 0, SEEK_SET);
        fwrite("RIFF", 1, 4, recWav); fwrite(&riff, 4, 1, recWav); fwrite("WAVEfmt ", 1, 8, recWav);
        fwrite(&fmtLen, 4, 1, recWav); fwrite(&pcm, 2, 1, recWav); fwrite(&ch, 2, 1, recWav); fwrite(&rate, 4, 1, recWav);
        fwrite(&byteRate, 4, 1, recWav); fwrite(&align, 2, 1, recWav); fwrite(&bits, 2, 1, recWav);
        fwrite("data", 1, 4, recWav); fwrite(&dataBytes, 4, 1, recWav);
        fclose(recWav);
    }
    onlineDisconnect();
    sfxShutdown();
    freeLeftKicks();
    if (anims) UnloadModelAnimations(anims, animCount);
    if (haveModel) UnloadModel(model);
    for (int k = 0; k < KIT_COUNT; k++) UnloadTexture(kits[k]);
    unloadPostTarget();
    CloseWindow();
    return 0;
}
