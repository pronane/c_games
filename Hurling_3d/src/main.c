/*  Hurling 3D raylib frontend (raylib 5.5 or 6.x)
 *
 *  Gameplay and rules live in game.c / game.h. This file renders the rigged
 *  hurler models, attaches the sliotar to the hurley and releases strikes on
 *  the animation's contact frame.
 */
#include "raylib.h"
#include "raymath.h"
#include "game.h"
#include "audio_profile.h"
#include "tactical_camera.h"   /* #1033 pure spectator map+camera (presentation only) */
#include "gaa_kernel.h"
#include "sports_contracts.h"
#include "grip_contact.h"
#include "sim_hash_dump.h"
#include "broadcast_director.h"
#include "replay_presentation.h"
#include "lower_third.h"
#include "set_piece.h"
#include "period_break.h"
#include "motion_bridge.h"
#include "../../shared/arena_motion/run_gait.h"
#include "../../shared/arena_motion/jump_arc.h"
#include "ai_bridge.h"
#include "../../shared/sports_core/ai_acceptance.h"
#include "motion_sidecar.h"
#include "release_visual.h"
#include "capture_harness.h"
#include "netplay.h"
#include "gaa_netplay.h"
#include "gaa_season.h"
#include "frame_governor.h"   /* #828 frame-time governor (presentation only) */
#include "motion_sidecar.h"   /* #829 generated <model>.motion.json */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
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

static const char *playerGlb = "assets/hurler_squad.glb";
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
static int passingByRules = 0;
static const char *awayPlayerGlb = "assets/hurler_away.glb";
#define HL (GAME_PITCH_LENGTH * 0.5f)
#define HW (GAME_PITCH_WIDTH * 0.5f)
/* The rate raylib bakes glTF clips at, whatever rate they were authored at.  This was 30, so every action stopped half way
 * through (a striker never swung) and players ran in slow motion. */
#if RAYLIB_VERSION_MAJOR >= 6
#define ANIM_FPS 60.0f
#else
#define ANIM_FPS (1000.0f / 17.0f)   /* 5.5 steps 17 ms */
#endif
#define SIDECAR_FPS 30.0f        /* frame numbers in the motion sidecar count authored frames */
#define BALL_R GAME_BALL_REST
#define MAX_BONES 64
#define BLEND_TIME 0.15f
#define GA_LEG_MAX_REACH 0.97f
#define GA_LEG_MAX_STRIDE_SCALE 1.75f
/* Match clock and the 10-minute sin bin live in shared/gaa/gaa_kernel.c (#824). */

/* ---- clips ------------------------------------------------------------- */
enum { C_RUN, C_DROP_KICK, C_CATCH, C_IDLE, C_KICK_RUN, C_HAND_PASS, C_KICK_OUT,
       C_SOLO, C_DIVE_ROLL, C_KEEPER_READY, C_DIVE_HIGH, C_GET_UP, C_RUN_BALL,
       C_DIVE_SAVE, C_PICKUP,
       /* v3 clips */
       C_KICK_PLACE, C_HOOK, C_HEAD_HIT, C_HIT_REACT, C_KNOCKED_DOWN, C_TRIP, C_STUMBLE,
       C_PUSHED, C_TACKLE_REACH, C_CELEBRATE, C_JOG, C_SIDESTEP, C_TOE_LIFT, C_SOLO_LEFT,
       C_KEEPER_HIGH_CATCH, C_KEEPER_SCOOP, C_KEEPER_IDLE, C_COUNT };
static const char *CLIP_NAMES[C_COUNT] = {
    "sprint", "strike_overhead", "catch_high", "idle", "strike_overhead", "handpass", "puckout", "solo_run",
    "knocked_down", "idle", "catch_high", "get_up", "solo_run", "block_hook", "pickup_flick",
    "strike_ground", "block_hook", "hit_react", "hit_react", "knocked_down", "shoulder_charge", "hit_react",
    "hit_react", "block_hook", "celebrate", "jog", "sprint", "pickup_flick", "solo_run",
    "catch_high", "pickup_flick", "idle"
};

/* How each game action is played: clip, segment [start,end] (clip seconds),
 * playback rate. Contact frame is detected from the bones at load time. */
/* contactBy: 0 none, 1 foot, 2 hand, 3 hook reach, 4 head reach, 5 hurley bas. */
typedef struct { int clip; float start, end, rate; int contactBy; } ActionClip;
#define SOLO_LAND 0.24f         /* s from the hand to the hurley when a solo starts */
#define FREE_LIFT 0.45f         /* s of a free spent lifting the ball before the swing begins */
static ActionClip ACTION_CLIPS[GAME_ACT_COUNT] = {
    [GAME_ACT_NONE]        = { C_IDLE, 0, 0, 1, 0 },
    [GAME_ACT_KICK]        = { C_KICK_RUN, 0.00f, 1.20f, 1.0f, 5 },
    [GAME_ACT_FREE_KICK]   = { C_KICK_PLACE, 0.00f, 0.90f, 1.0f, 5 },
    [GAME_ACT_KICKOUT]     = { C_KICK_OUT, 0.00f, 1.70f, 1.0f, 5 },
    [GAME_ACT_GROUND_KICK] = { C_KICK_PLACE, 0.00f, 0.90f, 1.0f, 5 },
    [GAME_ACT_HANDPASS]    = { C_HAND_PASS, 0.00f, 0.80f, 1.0f, 2 },
    [GAME_ACT_SOLO]        = { C_SOLO, 0.00f, 0.70f, 0.946f, 0 },
    [GAME_ACT_PICKUP]      = { C_TOE_LIFT, 0.00f, 1.00f, 1.0f, 0 },
    [GAME_ACT_TACKLE]      = { C_TACKLE_REACH, 0.00f, 0.80f, 1.0f, 0 },
    [GAME_ACT_DIVE]        = { C_DIVE_SAVE, 0.00f, 0.80f, 0.5f, 0 },
    [GAME_ACT_CATCH]       = { C_CATCH, 0.00f, 1.10f, 1.0f, 0 },
    [GAME_ACT_HOOK]        = { C_HOOK, 0.00f, 0.80f, 1.0f, 0 },
    [GAME_ACT_BLOCK]       = { C_HOOK, 0.00f, 0.80f, 1.0f, 0 },
    [GAME_ACT_HEAD_HIT]    = { C_HEAD_HIT, 0.00f, 0.70f, 1.0f, 4 },
    [GAME_ACT_TRIP]        = { C_TRIP, 0.00f, 0.90f, 1.0f, 0 },
    [GAME_ACT_FALL]        = { C_KNOCKED_DOWN, 0.00f, 1.60f, 1.0f, 0 },
};

/* ---- #920 motion sidecar: generated <model>.motion.json over the table
 * above (hurling profile; docs in sprite_forge/MOTION_SIDECAR_SCHEMA.md and
 * docs/sidecar/HURLING_SIDECAR.md). Strict validation + atomic apply via
 * motion_meta in loadHurlingMotionSidecar; missing or invalid sidecar -> the
 * compiled-in values stand unchanged and the failure is logged once (never a
 * crash). Value precedence: legacy .grip override > motion sidecar >
 * compiled-in (Hurling ships no .grip files today). */
static HurlingMotionMeta gMotionMeta;
static float ballClear = 0.012f;
static int msFinger[2][5][3] = {          /* [side][finger][segment] GE joints */
    { { 22, 32, 42 }, { 23, 33, 43 }, { 25, 35, 45 }, { 24, 34, 44 }, { 26, 36, 46 } },
    { { 27, 37, 47 }, { 28, 38, 48 }, { 30, 40, 50 }, { 29, 39, 49 }, { 31, 41, 51 } },
};

static Model model;
static Model homeModel, awayModel;
static ModelAnimation *anims;
static ModelAnimation *homeAnims, *awayAnims;
static int animCount;
static int clipIdx[C_COUNT];
static int boneFootL = -1, boneFootR = -1, boneHandL = -1, boneHandR = -1, boneHead = -1;
static int boneSpine = -1, boneSpine1 = -1, boneArmUL = -1, boneArmUR = -1, boneArmLL = -1, boneArmLR = -1;
static int boneMidL = -1, boneMidR = -1, boneThumbL = -1, boneThumbR = -1;
static int boneThighL = -1, boneThighR = -1, boneCalfL = -1, boneCalfR = -1, boneToeL = -1, boneToeR = -1;
static int boneHurley = -1;
static int actionFoot[GAME_ACT_COUNT];      /* bone index of the kicking foot */
static float actionContactClip[GAME_ACT_COUNT];
static Vector3 actionContactPos[GAME_ACT_COUNT];   /* model-space contact bone position */
static HurlingMotionBridge hurlingMotionBridge;
static MotionSidecar hurlingSidecar;
static int hurlingSidecarLoaded;
static float sidecarStrideScaleMax = GA_LEG_MAX_STRIDE_SCALE;
static float sidecarStrideSpeedMin = 1.0f;
static float sidecarStrideSpeedRef = 6.0f;
static AMDatabase hurlingPoseDbInPlace, hurlingPoseDbPlanar;
static int hurlingPoseDbReadyInPlace, hurlingPoseDbReadyPlanar;
static signed char hurlingRootMode[C_COUNT];
static int bonePelvis = -1;
static int haveModel, haveAwayModel;
enum { KIT_HOME, KIT_AWAY, KIT_GK_HOME, KIT_GK_AWAY, KIT_REF, KIT_UMP, KIT_COUNT };
static const char *KIT_FILES[KIT_COUNT] = { "home", "away", "gk_home", "gk_away", "referee", "umpire" };
static Texture2D kits[KIT_COUNT];
typedef struct { Color primary, trim; } CountyColors;
static const CountyColors COUNTY_COLORS[GAME_TEAM_COUNT] = {
    { { 24, 58, 152, 255 },  { 238, 198, 38, 255 } },   /* North Coast: navy & gold */
    { { 26, 108, 214, 255 }, { 244, 244, 248, 255 } },  /* River County: royal & white */
    { { 196, 26, 38, 255 },  { 244, 244, 248, 255 } },  /* Red Valley: red & white */
    { { 24, 134, 58, 255 },  { 238, 198, 38, 255 } }    /* Highland: green & gold */
};
static int homeCounty = 0, awayCounty = 2;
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
static int seasonViewTab = 0;    /* 0 = fixtures/bracket, 1 = table, 2 = scorers */
static char seasonNotice[96] = "";
static Netplay *npClient = NULL;
static int onlineActive = 0;
static int onlineRole = -1;      /* 0 = Home (P1), 1 = Away (P2) */
static int onlineStarted = 0;
static char onlineServerUrl[256] = "ws://localhost:3000/hurling";
static char onlineRoomCode[16] = "1234";
static char onlineUserId[32] = "hurler-1";
static int onlineEditingCode = 0;
static char onlineStatus[160] = "Press H to host, Q for quick match, or J to join code";
static float p2Charge = -1.0f;
static int p2ChargeLow = 0;
static float p2L2Hold = 0.0f;
static int p2MvSel = -1;
static Vector2 p2MvSmooth = { 0, 0 };
static float p2SprintRamp = 0.0f;
static float p2SwitchFlash = 0.0f;
#define REPLAY_CAP 210
static GameState replayBuf[REPLAY_CAP];
static int replayHead = 0, replayCount = 0;
static int replayActive = 0, replayStartIdx = 0, replayPending = 0, replayAutoAllowed = 1;
/* #705: which angle, at what speed, and who owns the angle - the presentation half of
   the replay. The ring and the camera geometry are the game's; see
   shared/sports_core/replay_presentation.h. */
static RpReplay replayState;
static int replayShownAngle = -1;
static float replayShownSpeed = -1.0f;
static float replayClock = 0.0f, replayDelay = 0.0f;
static GameState replaySavedGame;
static GameState simPrevGame;
static int simPrevValid = 0;
static float simRenderAlpha = 1.0f;
static unsigned char *homeOrigColors = NULL;
static unsigned char *awayOrigColors = NULL;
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
    float signedTurnRate;          /* signed turn rate, rad/s */
    float turnBank;                /* smoothed torso/pelvis turn banking */
    float contactWeight;           /* smoothed shoulder/hook/block/stumble blend */
    Vector3 duelAt;             /* where his hurley is to meet the ball or the other hurley, world space */
    float duelW;
    int markSide;               /* he stands side-on to it (a sideline cut), not behind it */
    float markShift;            /* how far he has moved over to stand beside a dead ball */
    float grip;                 /* how much of his free hand is round the hurley */
    float saveW, saveHold;      /* a goalkeeper going for a shot: how far into it, and s to stay there */
    float turnSide;             /* which way round he last turned to the ball */
    float lookYaw, lookPitch, lookUp;   /* how far his head is turned to the ball */
    float saveY, saveZ;         /* where it will cross him: height, and z on the pitch */
    float runPhase;
    float gait;                    /* running cycle, 0..1, left foot lands at 0 (#1045) */
    float gaitWeight;              /* how much of the drawn legs is the gait */
    float gaitDirX, gaitDirZ;      /* which way he travels, in his own frame */
    ArenaLeap leap;                /* the jump he is in, drawn from take-off to landing */
    float leapT, leapPeak;         /* seconds since it began; when his hand is highest */
    int leapOn, leapFoot;
    Vector3 leapHand;              /* where his catching hand goes, from his left shoulder, in his own frame */
    float leapHandW;
    float leanX, leanZ;            /* how far contact tips his upper body, radians, in pitch directions */
    float strideScale;             /* >1 lengthens the clip's short stride up to a human maximum */
    float plantX[2], plantZ[2];
    int plantOn[2];
    float plantWeight[2];
    AMInertialState hipInertialY;  /* C1 vertical pelvis transition smoothing */
    float lastPelvisY;
    AMPairedContact pairSync;      /* paired shoulder/hook/block/tackle timing anchor */
    int pairRole;
    int lastAction;
    double poseTime;
    unsigned int poseDrawSerial;
    Vector3 cradleCenter, cradleAim;
    Vector3 inPalm;                /* where the ball in his palm is, his own frame, during a catch or a carry to the hurley */
    int cradleValid;
    float grassStain;
    int poseValid;
} AnimState;

#define N_CHAR (2 * GAME_TEAM_SIZE + 5)   /* players, referee, 4 umpires */
static AnimState as[N_CHAR];
#define RELEASE_BLEND_MAX 1.3f  /* m: a struck ball is a metre on by the first frame drawn */
static GAReleaseVisual releaseVisual;
static Vector3 lastCarriedBall;
static int lastCarriedTeam = -1, lastCarriedPlayer = -1;
static double lastCarriedTime = -99.0, ballClock;   /* seconds drawn, so a slow recording behaves like live play */
static unsigned int worldDrawSerial = 0;
static int poseDrawnThisFrame(const AnimState *s)
{
    return s && s->poseValid && worldDrawSerial != 0 && s->poseDrawSerial == worldDrawSerial;
}

static GameState game;
static int camMode = 0;
static int hMapMode = 0;        /* H compact map: 0=Full, 1=Off (M key) */
static int shotsScriptMode = 0;      /* --screenshots family owns the camera; set in main() */
static int spectatorMatchMode(void); /* defined after the script-mode statics below */
static int broadcastDemoMode;   /* a recorded passage hides the control legend */
static const char *CAM_NAMES[] = { "Broadcast (side)", "TV close (side)", "Chase", "Behind goal", "Tactical", "Player close-up" };
#define CAM_COUNT 6
static float charge = -1.0f;
static int chargeLow = 0;
static float shotCurve = 0;      /* right stick while a kick is held: hook / screw */
static float l2Hold = 0;         /* short tap = tackle, hold = jockey */
static int lockReceiver = -1;    /* late pass-receiver lock until the contact frame */
static int paused = 0;
static float clockT = 0.0f;
static int fullTime = 0;
static int demo = 0;
static int releaseFlash = 0;     /* frames since the last release (for screenshots) */
static int lastReleaseAction = 0;
static int celebTeam = -1, celebIdx = -1; static float celebT = 0;
static int showControls = 0;
static int forceCpuSkin = 0;
static int skinBanner = 0;          /* big GPU/CPU label on the motion recordings */
static int probeMeshI = -1, probeVert = -1;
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
static double pSkin, pUpdate, pWorld, pHud, pSwap, pFrame;  /* smoothed, ms */
static int showPerf = 0;
static int benchSkip = 0;        /* --bench-skip N: 1 stadium, 2 characters (profiling) */
static int benchMode = 0;        /* --bench active: preserve fixed 2-half benchmark timing */
static int skinnedThisFrame = 0;
static Camera3D cam;

static Vector3 W(float x, float y, float z) { return (Vector3){ x - HL, y, z - HW }; }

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

#include "my_club.c"       /* #707 the player's own club: names, colours, jersey, players */
/* The name of a man on the pitch: side 0 home, 1 away. One man, one name, wherever it is written. */
static const char *sideSurname(int side, int idx) { return side < 0 || side > 1 ? "" : countySurname(side == 0 ? game.home_team : game.away_team, idx); }
static int sideCounty(int side) { return side == 1 ? game.away_team : game.home_team; }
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

static Vector3 poseBonePosition(const Transform *pose, int bone)
{
    if (!pose || bone < 0 || bone >= MODEL_BONECOUNT(model)) return (Vector3){ 0, 0, 0 };
    return pose[bone].translation;
}

static Quaternion poseBoneRotation(const Transform *pose, int bone)
{
    if (!pose || bone < 0 || bone >= MODEL_BONECOUNT(model)) return QuaternionIdentity();
    return pose[bone].rotation;
}

static ModelAnimation *animFor(int clip)
{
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
    if (!anims) return 1.0f;            /* no player model: plain stand-ins are drawn */
    int n = ANIM_FRAMES(*animFor(clip));
    if (n <= 1) return 1.0f / ANIM_FPS;
    return (float)(n - 1) / ANIM_FPS;   /* raylib bakes keyframes at ANIM_FPS; the last frame is the clip end */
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
    frame = t * ANIM_FPS;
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
    float f = t * ANIM_FPS;
    if (f < 0.0f) f = 0.0f;
    if (n > 1 && f > (float)(n - 1) - 0.001f) f = (float)(n - 1) - 0.001f;
    return f;
}
#endif

static int sidecar_action_index(int action)
{
    static const char *names[GAME_ACT_COUNT] = {
        NULL, "kick", "free_kick", "kickout", "ground_kick", "handpass",
        "solo", "pickup", "tackle", "dive", "catch", "hook", "block",
        "head_hit", "trip", "fall"
    };
    if (!hurlingSidecarLoaded || action < 0 || action >= GAME_ACT_COUNT || !names[action]) return -1;
    for (int i = 0; i < hurlingSidecar.n_actions; ++i)
        if (strcmp(hurlingSidecar.action_name[i], names[action]) == 0) return i;
    return -1;
}

static void loadHurlingMotionSidecar(const char *glb)
{
    static ActionClip compiledActionDefaults[GAME_ACT_COUNT];
    static int compiledActionDefaultsSaved;
    char diag[256];
    if (!compiledActionDefaultsSaved) {
        memcpy(compiledActionDefaults, ACTION_CLIPS, sizeof compiledActionDefaults);
        compiledActionDefaultsSaved = 1;
    }
    /* legacy fallback first: complete, never partial (atomic apply below). */
    memcpy(ACTION_CLIPS, compiledActionDefaults, sizeof compiledActionDefaults);
    memset(&hurlingSidecar, 0, sizeof hurlingSidecar);
    memset(&gMotionMeta, 0, sizeof gMotionMeta);
    hurlingSidecarLoaded = 0;
    sidecarStrideScaleMax = GA_LEG_MAX_STRIDE_SCALE;
    sidecarStrideSpeedMin = 1.0f;
    sidecarStrideSpeedRef = 6.0f;
    ballClear = 0.012f;
    if (!glb || !glb[0]) return;
    if (!hurling_motion_meta_load(&gMotionMeta, glb, CLIP_NAMES, C_COUNT,
                                  diag, sizeof diag)) {
        /* logged once per load; the compiled-in values stand unchanged. */
        TraceLog(LOG_INFO, "GAME: %s; using compiled Hurling defaults", diag);
        return;
    }
    /* runtime gates against the loaded model itself (clip present in the GLB,
     * rows inside the clip length, contact inside the action window, contact
     * bone a real model bone) - atomic on failure, same complete fallback. */
    for (int act = 1; act < GAME_ACT_COUNT; ++act) {
        int clip;
        if (!gMotionMeta.has_row[act]) continue;
        clip = gMotionMeta.clip[act];
        if (clipIdx[clip] < 0 ||
            gMotionMeta.end[act] > clipLen(clip) + 0.02f ||
            (gMotionMeta.contact_frame[act] >= 0 &&
             (findBone(gMotionMeta.contact_bone[act]) < 0 ||
              (float)gMotionMeta.contact_frame[act] / SIDECAR_FPS < gMotionMeta.start[act] ||
              (float)gMotionMeta.contact_frame[act] / SIDECAR_FPS >= gMotionMeta.end[act]))) {
            TraceLog(LOG_WARNING, "GAME: sidecar contract mismatch at %s (clip/bone/window); using all compiled Hurling defaults", glb);
            memset(&gMotionMeta, 0, sizeof gMotionMeta);
            return;
        }
    }
    hurlingSidecar = gMotionMeta.raw;
    hurlingSidecarLoaded = 1;
    for (int act = 1; act < GAME_ACT_COUNT; ++act) {
        if (!gMotionMeta.has_row[act]) continue;
        ACTION_CLIPS[act] = (ActionClip){ gMotionMeta.clip[act], gMotionMeta.start[act],
            gMotionMeta.end[act], gMotionMeta.rate[act], gMotionMeta.contact[act] };
    }
    if (gMotionMeta.has_stride) {
        sidecarStrideScaleMax = gMotionMeta.stride_scale_max;
        sidecarStrideSpeedMin = gMotionMeta.stride_speed_min;
        sidecarStrideSpeedRef = gMotionMeta.stride_speed_ref;
    }
    if (gMotionMeta.ball_clearance > 0.0f) ballClear = gMotionMeta.ball_clearance;
    TraceLog(LOG_INFO, "GAME: loaded Hurling Sprite Forge sidecar (%d actions, stride max %.2f)",
             gMotionMeta.applied, sidecarStrideScaleMax);
}

/* Find each strike's contact point from the animated hurley or hand. */
static void detectContacts(void)
{
    const float df = 1.0f / ANIM_FPS;
    hurling_motion_init(&hurlingMotionBridge);
    for (int a = 1; a < GAME_ACT_COUNT; a++) {
        ActionClip *ac = &ACTION_CLIPS[a];
        float best = -1.0f, bestT = ac->start;
        int bestBone = ac->contactBy == 5 ? boneHurley : boneFootR;
        int sideRow = sidecar_action_index(a);
        if (sideRow >= 0 && hurlingSidecar.action_contact_frame[sideRow] >= 0 && ac->contactBy) {
            float authoredT = (float)hurlingSidecar.action_contact_frame[sideRow] / SIDECAR_FPS;
            int authoredBone = findBone(hurlingSidecar.action_contact_bone[sideRow]);
            if (authoredBone >= 0 && authoredT >= ac->start && authoredT < ac->end) {
                actionContactClip[a] = authoredT;
                actionFoot[a] = authoredBone;
                actionContactPos[a] = clipPose(ac->clip, authoredT)[authoredBone].translation;
                game_set_action_timing(a, (authoredT - ac->start) / ac->rate,
                                       (ac->end - ac->start) / ac->rate);
                continue;
            }
        }
        if (!ac->contactBy) continue;
        if (bestBone < 0 && ac->contactBy != 2 && ac->contactBy != 3 && ac->contactBy != 4) {
            game_set_action_timing(a, 0.0f, (ac->end - ac->start) / ac->rate);
            continue;
        }
        for (float t = ac->start; t <= ac->end - df; t += df) {
            Transform *p = clipPose(ac->clip, t), *q = clipPose(ac->clip, t + df);
            int cands[2];
            if (ac->contactBy == 1) { cands[0] = boneFootL; cands[1] = boneFootR; }
            else if (ac->contactBy == 4) { cands[0] = cands[1] = boneHead; }
            else if (ac->contactBy == 5) { cands[0] = cands[1] = boneHurley; }
            else { cands[0] = boneHandL; cands[1] = boneHandR; }
            for (int k = 0; k < 2; k++) {
                Vector3 b, pel;
                float v;
                if (cands[k] < 0) continue;
                b = poseBonePosition(p, cands[k]);
                pel = bonePelvis >= 0 ? poseBonePosition(p, bonePelvis) : (Vector3){ 0, 0, 0 };
                if (ac->contactBy == 1 || ac->contactBy == 5)
                    v = Vector3Distance(b, poseBonePosition(q, cands[k])) / df;
                else if (ac->contactBy == 2) v = b.y;
                else v = sqrtf((b.x - pel.x) * (b.x - pel.x) + (b.z - pel.z) * (b.z - pel.z));
                if (v > best) { best = v; bestT = t; bestBone = cands[k]; }
            }
        }
        if (bestBone < 0 || best < 0.0f) {
            game_set_action_timing(a, 0.0f, (ac->end - ac->start) / ac->rate);
            continue;
        }
        actionContactClip[a] = ac->contactBy == 2 ? bestT - 2.0f / SIDECAR_FPS : bestT;
        actionFoot[a] = bestBone;
        actionContactPos[a] = clipPose(ac->clip, actionContactClip[a])[bestBone].translation;
        game_set_action_timing(a, (actionContactClip[a] - ac->start) / ac->rate,
                               (ac->end - ac->start) / ac->rate);
        TraceLog(LOG_INFO, "GAME: action %d clip '%s' contact at %.2fs (bone %s, metric %.2f)", a,
                 CLIP_NAMES[ac->clip], actionContactClip[a], MODEL_BONES(model)[bestBone].name, best);
    }
    for (int a = 1; a < GAME_ACT_COUNT; a++) {
        ActionClip *ac = &ACTION_CLIPS[a];
        if (!ac->contactBy) game_set_action_timing(a, 0.0f, (ac->end - ac->start) / ac->rate);
    }
    /* a free is the lift and then the strike from the hand, one after the other */
    game_set_action_timing(GAME_ACT_FREE_KICK, FREE_LIFT + game_action_contact(GAME_ACT_KICK), FREE_LIFT + game_action_duration(GAME_ACT_KICK));
    /* the ball leaves the hand as the solo starts and is on the hurley this much later */
    game_set_action_timing(GAME_ACT_SOLO, SOLO_LAND, game_action_duration(GAME_ACT_SOLO));
}

static int motionLocomotion(int clip)
{
    return clip == C_IDLE || clip == C_JOG || clip == C_RUN || clip == C_SIDESTEP || clip == C_RUN_BALL;
}

static const int HURLING_MOTION_CLIPS[] = { C_IDLE, C_JOG, C_RUN, C_SIDESTEP, C_RUN_BALL };

/* Build rows from this selected Hurling model's actual loaded keyframes. */
static void buildHurlingPoseDatabase(void)
{
    int planar_clips = 0, inplace_clips = 0, failed_clips = 0;
    hurlingPoseDbReadyInPlace = hurlingPoseDbReadyPlanar = 0;
    memset(hurlingRootMode, 0, sizeof hurlingRootMode);
    hurling_motion_pose_db_init(&hurlingPoseDbInPlace, 1);
    hurling_motion_pose_db_init(&hurlingPoseDbPlanar, 0);
    if (!haveModel || bonePelvis < 0 || boneFootL < 0 || boneFootR < 0) return;

    for (size_t ci = 0; ci < sizeof(HURLING_MOTION_CLIPS) / sizeof(HURLING_MOTION_CLIPS[0]); ++ci) {
        int clip = HURLING_MOTION_CLIPS[ci];
        ModelAnimation *animation;
        float *root_x, *root_z, *root_yaw;
        int frames, mode = 0, clip_rows = 0, valid = 1;
        AMDatabase *db;
        if (clipIdx[clip] < 0) continue;
        animation = animFor(clip);
        frames = ANIM_FRAMES(*animation) - 1;
        if (frames < 3 || !ANIM_POSES(*animation)) { failed_clips++; continue; }
        root_x = (float *)malloc((size_t)frames * sizeof(float));
        root_z = (float *)malloc((size_t)frames * sizeof(float));
        root_yaw = (float *)malloc((size_t)frames * sizeof(float));
        if (!root_x || !root_z || !root_yaw) {
            free(root_x); free(root_z); free(root_yaw); failed_clips++; continue;
        }
        for (int f = 0; f < frames; ++f) {
            Transform *pose = ANIM_POSES(*animation)[f];
            Vector3 forward;
            if (!pose) { valid = 0; break; }
            root_x[f] = pose[bonePelvis].translation.x;
            root_z[f] = pose[bonePelvis].translation.z;
            forward = Vector3RotateByQuaternion((Vector3){ 0, 0, 1 }, pose[bonePelvis].rotation);
            root_yaw[f] = atan2f(forward.x, forward.z);
        }
        if (!valid) {
            failed_clips++;
            free(root_x); free(root_z); free(root_yaw); continue;
        }
        {
            float root_features[15];
            if (!am_extract_root_trajectory(root_features, root_x, root_z, root_yaw,
                                            frames, 0, ANIM_FPS, 1, &mode)) {
                failed_clips++; free(root_x); free(root_z); free(root_yaw); continue;
            }
        }
        db = mode ? &hurlingPoseDbPlanar : &hurlingPoseDbInPlace;
        hurlingRootMode[clip] = (signed char)mode;
        if (mode) planar_clips++; else inplace_clips++;
        for (int f = 0; f < frames; f += 3) {
            int prev = f > 0 ? f - 1 : (frames - 1);
            int next = (f + 1) % frames;
            Transform *pose = ANIM_POSES(*animation)[f];
            Transform *before = ANIM_POSES(*animation)[prev];
            Transform *after = ANIM_POSES(*animation)[next];
            float foot[8], feature[AM_DIMENSIONS];
            if (!pose || !before || !after) { failed_clips++; break; }
            for (int side = 0; side < 2; ++side) {
                int bone = side == 0 ? boneFootL : boneFootR;
                foot[side * 2] = pose[bone].translation.x;
                foot[side * 2 + 1] = pose[bone].translation.z;
                foot[4 + side * 2] = (after[bone].translation.x - before[bone].translation.x) * ANIM_FPS * 0.5f;
                foot[5 + side * 2] = (after[bone].translation.z - before[bone].translation.z) * ANIM_FPS * 0.5f;
            }
            {
                int measured_mode = -1;
                if (!am_build_clip_features(feature, foot, root_x, root_z, root_yaw,
                                            frames, f, ANIM_FPS, 1, AM_NO_CONTACT,
                                            &measured_mode) || measured_mode != mode ||
                    !hurling_motion_pose_db_add(db, clip, 1, clip == C_RUN_BALL,
                                                GAME_ACT_NONE, (float)f / ANIM_FPS, feature)) {
                    failed_clips++;
                    break;
                }
                clip_rows++;
            }
        }
        free(root_x); free(root_z); free(root_yaw);
        if (clip_rows == 0) failed_clips++;
    }
    hurlingPoseDbReadyInPlace = hurlingPoseDbInPlace.count > 0 &&
                                hurling_motion_pose_db_finalize(&hurlingPoseDbInPlace);
    hurlingPoseDbReadyPlanar = hurlingPoseDbPlanar.count > 0 &&
                               hurling_motion_pose_db_finalize(&hurlingPoseDbPlanar);
    TraceLog(LOG_INFO, "GAME: shared AME pose rows in-place=%d planar=%d clips(in-place=%d planar=%d) rejected=%d",
             hurlingPoseDbInPlace.count, hurlingPoseDbPlanar.count,
             inplace_clips, planar_clips, failed_clips);
}

/* Match a safe entry pose after the game has chosen the legal gait. */
static int matchHurlingLocomotionEntry(const AnimState *state, int target_clip, float *out_time)
{
    float foot[8], features[AM_DIMENSIONS];
    int frame, n, prev, next, ready;
    ModelAnimation *source;
    AMDatabase *db;
    if (!state || !out_time || !state->poseValid || state->clip < 0 || state->clip >= C_COUNT ||
        target_clip < 0 || target_clip >= C_COUNT || clipIdx[state->clip] < 0 || clipIdx[target_clip] < 0 ||
        !motionLocomotion(state->clip) || !motionLocomotion(target_clip) || state->clip == target_clip ||
        boneFootL < 0 || boneFootR < 0) return 0;
    ready = hurlingRootMode[target_clip] ? hurlingPoseDbReadyPlanar : hurlingPoseDbReadyInPlace;
    db = hurlingRootMode[target_clip] ? &hurlingPoseDbPlanar : &hurlingPoseDbInPlace;
    if (!ready) return 0;
    source = animFor(state->clip);
    n = ANIM_FRAMES(*source) - 1;
    if (n < 2) return 0;
    frame = ((int)(state->t * ANIM_FPS) % n + n) % n;
    prev = (frame + n - 1) % n;
    next = (frame + 1) % n;
    for (int side = 0; side < 2; ++side) {
        int bone = side == 0 ? boneFootL : boneFootR;
        Transform *before = ANIM_POSES(*source)[prev];
        Transform *after = ANIM_POSES(*source)[next];
        if (!before || !after) return 0;
        foot[side * 2] = state->pose[bone].translation.x;
        foot[side * 2 + 1] = state->pose[bone].translation.z;
        foot[4 + side * 2] = (after[bone].translation.x - before[bone].translation.x) * ANIM_FPS * 0.5f;
        foot[5 + side * 2] = (after[bone].translation.z - before[bone].translation.z) * ANIM_FPS * 0.5f;
    }
    if (!am_build_features(features, foot, 0.0f, state->speed, state->signedTurnRate,
                           0.0f, state->speed, state->signedTurnRate, AM_NO_CONTACT)) return 0;
    return hurling_motion_pose_db_search(db, target_clip, 1,
                                         target_clip == C_RUN_BALL, GAME_ACT_NONE,
                                         features, out_time);
}

static float strideLimit(float speed)
{
    float range = sidecarStrideSpeedRef - sidecarStrideSpeedMin;
    if (range < 0.001f) range = 5.0f;
    return 1.0f + (sidecarStrideScaleMax - 1.0f) *
        Clamp((speed - sidecarStrideSpeedMin) / range, 0.0f, 1.0f);
}

/* #1045: ground (m) the runner covered in one loop of the captured take, flight included
 * (CMU_RUNS in tools/hurling_clips.py; checked by shared/arena_motion/locomotion_audit.py). 0 = unmeasured (no cap). */
static float locoCycleDist(int clip)
{
    if (clip == C_JOG) return 2.70f;
    if (clip == C_RUN) return 3.54f;
    if (clip == C_RUN_BALL) return 3.54f;
    if (clip == C_SIDESTEP) return 3.54f;
    return 0.0f;
}
static float locomotionRate(const AnimState *s, int clip)
{
    float prefer;
    int turning;
    if (clip == C_IDLE || clip == C_KEEPER_IDLE || clip == C_KEEPER_READY) return 0.35f;
    turning = s->turnRate > 2.0f && s->speed > 0.9f && s->speed < 6.2f;
    prefer = Clamp(0.90f + 0.13f * s->speed, 0.90f, 2.15f);
    if (s->accel > 2.2f) prefer = fminf(prefer * 1.08f, 2.3f);
    if (s->accel < -2.2f) prefer *= 0.84f;
    if (turning) prefer = fminf(prefer * 1.06f, 2.3f);
    {   /* #1045: never cycle faster than the clip's authored ground speed:
         * faster playback is backward skating, not speed (measured by
         * locomotion_audit.py). The floor keeps slow gait alive. */
        float cd = locoCycleDist(clip);
        if (cd > 0.01f && s->speed > 0.05f)
            prefer = fminf(prefer, fmaxf(s->speed / cd, 0.36f));
    }
    return Clamp(prefer * clipLen(clip), .30f, 1.70f);
}

static int gaitLegs = 1;          /* 0 draws the clip's own legs, for before/after measurements */
/* Clip time that matches a point of the running cycle: find where the clip's left foot lands. */
static float gaitClipTime(int clip, float phase)
{
    static float landing[C_COUNT];      /* 0 not looked at, else time + 1 */
    float len = clipLen(clip);
    if (landing[clip] == 0.0f && boneToeL >= 0) {
        float low = 1e9f, t, before = 1e9f;
        for (t = 0.0f; t < len; t += 1.0f / 60.0f) low = fminf(low, clipPose(clip, t)[boneToeL].translation.y);
        landing[clip] = 1.0f;
        before = clipPose(clip, len - 0.02f)[boneToeL].translation.y;
        for (t = 0.0f; t < len; t += 1.0f / 60.0f) {
            float y = clipPose(clip, t)[boneToeL].translation.y;
            if (y < low + 0.025f && before >= low + 0.025f) { landing[clip] = 1.0f + t; break; }
            before = y;
        }
    }
    return fmodf(landing[clip] - 1.0f + phase * len, len);
}

static void advancePreviousLocomotion(AnimState *s, int clip, float dt)
{
    if (s->blend >= 1.0f || !motionLocomotion(s->prevClip) || !motionLocomotion(clip)) return;
    if (gaitLegs && s->prevClip != C_IDLE && s->speed > 0.55f) s->prevT = gaitClipTime(s->prevClip, s->gait);
    else
        s->prevT = am_loop_advance(s->prevT, dt, locomotionRate(s, s->prevClip), clipLen(s->prevClip));
}

/* The ball changing hands. Whenever the man with it, or what he is doing with it, changes, the ball goes on from where it
 * was last drawn and reaches its new place a moment later, with a hand or the hurley there to meet it. It used to jump:
 * 1.2 m into a catch, 0.8 m into a lift, 0.4 m from the hand to the hurley. Drawing only. */
enum { PASS_NONE, PASS_HAND, PASS_CATCH, PASS_LIFT };
static struct {
    int kind, holder, action, onHurley;     /* holder: as[] index, -1 nobody */
    float t, takes;                         /* s since it began, s until the ball is there */
    Vector3 from, vel, was;                 /* world: where it was, how it was moving, and the frame before */
    Vector3 meet, palm;                     /* a catch: where the ball meets the hand, from his left shoulder, and the way the palm faces; his own frame */
} handOver = { .holder = -1 };
/* A catch with his feet on the ground is done in his stride: the run or stance goes on and the arm does the catching. */
static int takesInStride(const AnimState *s, const GamePlayer *p, int keeper)
{
    return p->action == GAME_ACT_CATCH && !s->leapOn && !keeper && handOver.kind == PASS_CATCH && handOver.holder == (int)(s - as);
}
static int putsShoulderIn(const GamePlayer *p) { return p->action == GAME_ACT_TACKLE && p->shouldering; }
/* ---- choose clip for a player from the game state ---------------------- */
static void desiredClip(int team, int idx, const GamePlayer *p, AnimState *s, float dt, int *clip, float *t)
{
    int carrying = game.ball_team == team && game.ball_player == idx;
    int keeper = idx == 0;
    if (p->action != GAME_ACT_NONE && !putsShoulderIn(p) && !takesInStride(s, p, keeper)) {     /* a shoulder is done at a run, stride for stride */
        ActionClip *ac = &ACTION_CLIPS[p->action];
        *clip = ac->clip;
        if (p->action == GAME_ACT_FREE_KICK) {      /* the lift, then the strike */
            float u = p->action_time;
            *clip = u < FREE_LIFT ? C_TOE_LIFT : C_KICK_RUN;
            *t = u < FREE_LIFT ? 0.60f * ACTION_CLIPS[GAME_ACT_PICKUP].end * u / FREE_LIFT : fminf(u - FREE_LIFT, ACTION_CLIPS[GAME_ACT_KICK].end);
            return;
        }
        if (p->action == GAME_ACT_CATCH && !keeper && s->leapOn) { *t = fminf(0.88f + p->action_time, 1.45f); return; }     /* on from the top of the leap */
        if (p->action == GAME_ACT_CATCH && keeper) { *clip = C_KEEPER_HIGH_CATCH; *t = fminf(0.55f + p->action_time * 1.05f, 1.7f); return; }
        if (ac->contactBy != 0 && p->action >= 0 && p->action < GAME_ACT_COUNT) {
            float simContact = game_action_contact(p->action);
            float clipContact = actionContactClip[p->action];
            if (game_swing_stopped(p) && clipContact > ac->start + 0.1f) {
                /* the two hurleys meet and his comes back off it; he never follows through */
                *t = clipContact - 0.03f - 0.07f * am_smoothstep((p->action_time - simContact + 0.04f) / 0.16f);
                return;
            }
            if (simContact > 0.01f && clipContact > ac->start + 0.001f && clipContact < ac->end - 0.001f) {
                float u = p->action_time;
                float simDur = game_action_duration(p->action);
                if (u <= simContact) {
                    *t = ac->start + (clipContact - ac->start) * (u / simContact);
                } else {
                    float rem = simDur - simContact;
                    float frac = rem > 0.01f ? fminf((u - simContact) / rem, 1.0f) : 1.0f;
                    *t = clipContact + (ac->end - clipContact) * frac;
                }
                *t = Clamp(*t, ac->start, ac->end);
                return;
            }
        }
        *t = fminf(ac->start + p->action_time * ac->rate, ac->end);
        return;
    }
    if (p->jump_time > 0.0f) {
        /* plant, rise to the catch at the highest point, then start to come down */
        float u = s->leapOn && s->leapPeak > 0.0f ? 0.5f * s->leapT / s->leapPeak : 1.0f - p->jump_time / 0.75f;
        if (u < 0.0f) u = 0.0f;
        if (u > 1.0f) u = 1.0f;
        *clip = keeper ? C_KEEPER_HIGH_CATCH : C_CATCH;
        if (keeper) *t = u < 0.5f ? 0.15f + (0.79f - 0.15f) * (u / 0.5f) : 0.79f + (1.35f - 0.79f) * ((u - 0.5f) / 0.5f);
        else        *t = u < 0.5f ? 0.15f + (0.88f - 0.15f) * (u / 0.5f) : 0.88f + (1.45f - 0.88f) * ((u - 0.5f) / 0.5f);
        return;
    }
    if (celebT > 0 && team == celebTeam && idx == celebIdx && !carrying) {
        *clip = C_CELEBRATE; *t = fminf(2.6f - celebT, clipLen(C_CELEBRATE) - 0.02f);
        return;
    }
    if (s->speed > 0.55f && gaitLegs) {
        /* The captured run supplies the arms and trunk; runGait() draws the legs from the speed.
         * Both follow the same cycle, so the arms swing against the legs. */
        *clip = carrying ? C_RUN_BALL : s->speed < 4.6f ? C_JOG : C_RUN;
        s->strideScale = 1.0f;
        *t = s->runPhase = gaitClipTime(*clip, s->gait);
        return;
    }
    if (s->speed > 0.55f) {
        /* #1045 ground covered per loop on hurler_squad.glb, the model that plays, flight included
         * (CMU_RUNS in tools/hurling_clips.py): jog 2.70 m, sprint and solo_run 3.54 m.  Above
         * about 6 m/s the feet still slide a little.  locomotionRate caps cadence
         * at authored ground speed instead of over-cycling it (backward
         * skating), and stretchLeg caps excursion at 45 deg (no split legs). */
        float authored, prefer, stride, rate;
        int turning = s->turnRate > 2.0f && s->speed > 0.9f && s->speed < 6.2f;
        if (carrying) *clip = C_RUN_BALL;
        else if (turning) *clip = C_SIDESTEP;
        else if (s->speed < 4.6f) *clip = C_JOG;
        else *clip = C_RUN;
        authored = locoCycleDist(*clip);
        if (authored <= 0.01f) authored = 0.58f;   /* unmeasured fallback (legacy value) */
        prefer = Clamp(0.90f + 0.13f * s->speed, 0.90f, 2.15f);
        if (s->accel > 2.2f) prefer = fminf(prefer * 1.08f, 2.3f);   /* short quick steps leaving a stand */
        if (s->accel < -2.2f) prefer *= 0.84f;                        /* longer plant as he stops */
        if (turning) prefer = fminf(prefer * 1.06f, 2.3f);
        stride = s->speed / prefer;
        if (stride > 2.25f) stride = 2.25f;
        s->strideScale = Clamp(stride / authored, 1.0f, strideLimit(s->speed));
        rate = locomotionRate(s, *clip);
        s->runPhase = am_loop_advance(s->runPhase, dt, rate, clipLen(*clip));
        *t = fmodf(s->runPhase, clipLen(*clip));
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
    *clip = keeper ? C_KEEPER_IDLE : C_IDLE;
    *t = fmodf(s->runPhase, clipLen(*clip));
}

/* ---- squad looks (v3.3): gaelic_player.parts lists, per mesh, which look (variant) it belongs to and its role
 * (body / kit / hair / brows / lashes / eyes).  Each player draws only his look's meshes; the kit texture goes on the
 * kit garments.  Without a .parts file the model is one look (mesh 0 takes the kit), as before. */
enum { ROLE_BODY, ROLE_KIT, ROLE_HAIR, ROLE_BROWS, ROLE_LASHES, ROLE_EYES };
#define MAX_PARTS 512
#define MAX_LOOKS 32
static int partRole[MAX_PARTS], nParts = 0, nLooks = 1;
static int lookFirst[MAX_LOOKS], lookCount[MAX_LOOKS];

static void loadParts(const char *glb)
{
    char path[512]; snprintf(path, sizeof path, "%.*s.parts", (int)(strlen(glb) - 4), glb);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[256], role[32]; int i, v, maxv = -1;
    for (int k = 0; k < MAX_LOOKS; k++) { lookFirst[k] = -1; lookCount[k] = 0; }
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || sscanf(line, "%d %d %31s", &i, &v, role) != 3) continue;
        if (i < 0 || i >= MAX_PARTS || v < 0 || v >= MAX_LOOKS) continue;
        partRole[i] = !strcmp(role, "kit") ? ROLE_KIT : !strcmp(role, "hair") ? ROLE_HAIR : !strcmp(role, "brows") ? ROLE_BROWS :
                      !strcmp(role, "lashes") ? ROLE_LASHES : !strcmp(role, "eyes") ? ROLE_EYES : ROLE_BODY;
        if (lookFirst[v] < 0) lookFirst[v] = i;
        lookCount[v] = i - lookFirst[v] + 1;
        if (v > maxv) maxv = v;
        if (i + 1 > nParts) nParts = i + 1;
    }
    fclose(f);
    if (nParts > model.meshCount || maxv < 0) { nParts = 0; nLooks = 1; return; }
    nLooks = maxv + 1;
    TraceLog(LOG_INFO, "GAME: %d squad looks in %d meshes", nLooks, nParts);
}

/* A view of the model holding only one look's meshes (they are contiguous in the GLB). */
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

/* Players get looks in a fixed shuffle so team-mates differ; keepers & officials take their own. */
static int lookOf(const AnimState *s)
{
    int i = (int)(s - as);
    if (nLooks >= 12) {      /* outfield men first, then the goalkeeper, the referee and the umpire */
        int out = nLooks - 3, second = i >= GAME_TEAM_SIZE;
        if (i == 2 * GAME_TEAM_SIZE) return out + 1;     /* referee: no helmet/hurley */
        if (i > 2 * GAME_TEAM_SIZE) return out + 2;      /* umpires: white coat & cap, no helmet/hurley */
        if (i == 0 || i == GAME_TEAM_SIZE) return out;   /* goalkeepers: padded GK helmet & gloves */
        if (out >= GAME_TEAM_SIZE - 1) return (i - 1 - (second ? GAME_TEAM_SIZE - 5 : 0)) % out;    /* no two alike on a side */
        return (i + (second ? 4 : 0)) % out;
    }
    return (i * 7 + 3) % (nLooks > 0 ? nLooks : 1);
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
static Quaternion quatFromTo(Vector3 from, Vector3 to)
{
    float fl = Vector3Length(from), tl = Vector3Length(to);
    if (fl < 1e-5f || tl < 1e-5f) return QuaternionIdentity();
    from = Vector3Scale(from, 1.0f / fl);
    to = Vector3Scale(to, 1.0f / tl);
    float d = Vector3DotProduct(from, to);
    Vector3 axis;
    if (d > 0.9995f) return QuaternionIdentity();
    if (d < -0.9995f) {
        axis = Vector3CrossProduct(from, (Vector3){ 1, 0, 0 });
        if (Vector3Length(axis) < 1e-3f) axis = Vector3CrossProduct(from, (Vector3){ 0, 1, 0 });
        return QuaternionFromAxisAngle(Vector3Normalize(axis), PI);
    }
    axis = Vector3CrossProduct(from, to);
    return QuaternionNormalize((Quaternion){ axis.x, axis.y, axis.z, 1.0f + d });
}
static void aimBone(Transform *bone, Vector3 fromDir, Vector3 toDir)
{
    Quaternion q = quatFromTo(fromDir, toDir);
    bone->rotation = QuaternionNormalize(QuaternionMultiply(q, bone->rotation));
}
/* Two-bone IK. Shoulder stays put. Elbow uses `pole` so it points out to the side. */
static void solveArm(Transform *pose, int upper, int lower, int hand, int mid,
                     Vector3 target, Vector3 pole, Vector3 curlAt)
{
    Vector3 S = pose[upper].translation, E = pose[lower].translation, H = pose[hand].translation;
    float L1 = Vector3Distance(S, E), L2 = Vector3Distance(E, H);
    Vector3 dir, elbow;
    float dist, a, h2, h;
    Quaternion qHand;
    int b, nb;
    if (L1 < 0.04f || L2 < 0.04f) return;
    dir = Vector3Subtract(target, S);
    dist = Vector3Length(dir);
    if (dist < 0.02f) return;
    if (dist > L1 + L2 - 0.01f) dist = L1 + L2 - 0.01f;
    if (dist < fabsf(L1 - L2) + 0.01f) dist = fabsf(L1 - L2) + 0.01f;
    dir = Vector3Scale(dir, dist / Vector3Length(Vector3Subtract(target, S)));
    a = (L1 * L1 - L2 * L2 + dist * dist) / (2.0f * dist);
    h2 = L1 * L1 - a * a;
    h = h2 > 0.0f ? sqrtf(h2) : 0.0f;
    dir = Vector3Normalize(dir);
    pole = Vector3Subtract(pole, Vector3Scale(dir, Vector3DotProduct(pole, dir)));
    if (Vector3Length(pole) < 1e-4f) pole = (Vector3){ 0, -1, 0 };
    pole = Vector3Normalize(pole);
    elbow = Vector3Add(Vector3Add(S, Vector3Scale(dir, a)), Vector3Scale(pole, h));
    /* wrist lands on the target; if the chain cannot quite reach, put it at the solved distance */
    if (Vector3Distance(target, S) > L1 + L2 - 0.01f)
        target = Vector3Add(S, Vector3Scale(Vector3Normalize(Vector3Subtract(target, S)), dist));
    (void)mid;
    (void)curlAt;
    (void)qHand;
    (void)b;
    (void)nb;
    aimBone(&pose[upper], Vector3Subtract(E, S), Vector3Subtract(elbow, S));
    aimBone(&pose[lower], Vector3Subtract(H, E), Vector3Subtract(target, elbow));
    pose[lower].translation = elbow;
    pose[hand].translation = target;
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
static Vector3 outsideBall(Vector3 ball, Vector3 p)
{
    Vector3 d = Vector3Subtract(p, ball);
    float len = Vector3Length(d);
    if (len < 1e-4f) return Vector3Add(ball, (Vector3){ 0, BALL_R + ballClear, 0 });
    if (len < BALL_R + ballClear) return Vector3Add(ball, Vector3Scale(d, (BALL_R + ballClear + 0.002f) / len));
    return p;
}
static void wrapHand(Transform *pose, int side, Vector3 ball)
{
    /* side +1 is the character's left. Knuckles and tips stay outside the leather.
     * Finger joints come from the motion sidecar when the rig provides them. */
    const int (*base)[3] = msFinger[side > 0 ? 0 : 1];
    int i;
    for (i = 0; i < 4; i++) {
        float y = 0.055f - (float)i * 0.030f;
        float x = (float)side;
        plantFinger(pose, base[i][0], base[i][1], base[i][2],
                    outsideBall(ball, (Vector3){ ball.x + x * 0.10f, ball.y + y, ball.z + 0.02f }),
                    outsideBall(ball, (Vector3){ ball.x + x * 0.06f, ball.y + y + 0.04f, ball.z + 0.09f }),
                    outsideBall(ball, (Vector3){ ball.x + x * 0.02f, ball.y + y * 0.3f, ball.z + 0.11f }));
    }
    plantFinger(pose, base[4][0], base[4][1], base[4][2],
                outsideBall(ball, (Vector3){ ball.x + (float)side * 0.09f, ball.y + 0.08f, ball.z - 0.02f }),
                outsideBall(ball, (Vector3){ ball.x + (float)side * 0.05f, ball.y + 0.11f, ball.z + 0.04f }),
                outsideBall(ball, (Vector3){ ball.x + (float)side * 0.02f, ball.y + 0.10f, ball.z + 0.09f }));
}
static int gripCollect(const Transform *pose, float *joints, int maxFingers)
{
    int n = 0, h, g, k;
    for (h = 0; h < 2; h++) {
        for (g = 0; g < 5; g++) {
            int b0 = msFinger[h][g][0], b1 = msFinger[h][g][1], b2 = msFinger[h][g][2];
            if (b0 < 0 || b1 < 0 || b2 < 0 || b2 >= MODEL_BONECOUNT(model) || n >= maxFingers) continue;
            {
                Vector3 p[3] = { pose[b0].translation, pose[b1].translation, pose[b2].translation };
                for (k = 0; k < 3; k++) {
                    joints[n * 9 + k * 3 + 0] = p[k].x;
                    joints[n * 9 + k * 3 + 1] = p[k].y;
                    joints[n * 9 + k * 3 + 2] = p[k].z;
                }
            }
            n++;
        }
    }
    return n;
}
static Vector3 gripSettlePose(Transform *pose, Vector3 ball, Vector3 chest)
{
    float joints[10 * 9];
    float b[3] = { ball.x, ball.y, ball.z };
    float palm[3], normal[3];
    Vector3 n = Vector3Subtract(ball, chest);
    float len = Vector3Length(n);
    int count, i, h, g;
    if (boneHandL < 0 || boneHandR < 0) return ball;
    count = gripCollect(pose, joints, 10);
    if (count <= 0) return ball;
    palm[0] = (pose[boneHandL].translation.x + pose[boneHandR].translation.x) * 0.5f;
    palm[1] = (pose[boneHandL].translation.y + pose[boneHandR].translation.y) * 0.5f;
    palm[2] = (pose[boneHandL].translation.z + pose[boneHandR].translation.z) * 0.5f;
    if (len < 1e-4f) n = (Vector3){ 0.0f, 0.0f, 1.0f };
    else n = Vector3Scale(n, 1.0f / len);
    normal[0] = n.x; normal[1] = n.y; normal[2] = n.z;
    grip_contact_solve(b, BALL_R, ballClear, palm, normal, joints, count, 1);
    i = 0;
    for (h = 0; h < 2; h++) {
        for (g = 0; g < 5 && i < count; g++) {
            int b0 = msFinger[h][g][0], b1 = msFinger[h][g][1], b2 = msFinger[h][g][2];
            Vector3 p1, p2, p3;
            if (b0 < 0 || b1 < 0 || b2 < 0) continue;
            p1 = (Vector3){ joints[i * 9 + 0], joints[i * 9 + 1], joints[i * 9 + 2] };
            p2 = (Vector3){ joints[i * 9 + 3], joints[i * 9 + 4], joints[i * 9 + 5] };
            p3 = (Vector3){ joints[i * 9 + 6], joints[i * 9 + 7], joints[i * 9 + 8] };
            plantFinger(pose, b0, b1, b2, p1, p2, p3);
            i++;
        }
    }
    return (Vector3){ b[0], b[1], b[2] };
}
/* 18-joint hurler: the hand mesh is one bone. Seat that bone on the near side
 * of the sliotar and turn the fingers across it, instead of parking the bone
 * at the ball centre. Bind finger axis measured from hurler_squad.glb. */
/* The free hand round the ball. Placing the wrist near it was not holding it: the palm faced any way it liked and the ball
 * hung in the air beside it. `out` points from the palm to the ball, `along` the way the fingers go. The arm reaches as far
 * as it can, and the ball is where the palm then is: returned, in the player's own frame. */
#define PALM_ALONG 0.078f       /* wrist joint to the hollow of the palm */
#define PALM_DEEP 0.054f        /* from the bones of the hand to the middle of a ball lying in it */
static Vector3 handAlong, handOut;      /* the same two directions in the hand joint's own frame */
static int handShape;                   /* 0 not looked at yet, 1 known, -1 a model without fingers */
static int boneNamed(const char *name)
{
    int b;
    for (b = 0; b < MODEL_BONECOUNT(model); b++) if (!strcmp(MODEL_BONES(model)[b].name, name)) return b;
    return -1;
}
static void learnHandShape(void)
{
    int index = boneNamed("L_f1_0"), middle = boneNamed("L_f2_0"), ring = boneNamed("L_f3_0"), little = boneNamed("L_f4_0");
    const Transform *q;
    Quaternion back;
    Vector3 wrist, knuckles;
    handShape = -1;
    if (index < 0 || middle < 0 || ring < 0 || little < 0 || boneHandL < 0 || clipIdx[C_IDLE] < 0) return;
    q = clipPose(C_IDLE, 0.0f);
    wrist = q[boneHandL].translation;
    knuckles = Vector3Scale(Vector3Add(Vector3Add(q[index].translation, q[middle].translation), Vector3Add(q[ring].translation, q[little].translation)), 0.25f);
    back = QuaternionInvert(q[boneHandL].rotation);
    knuckles = Vector3Normalize(Vector3Subtract(knuckles, wrist));
    handAlong = Vector3RotateByQuaternion(knuckles, back);
    handOut = Vector3RotateByQuaternion(Vector3Normalize(Vector3CrossProduct(knuckles, Vector3Subtract(q[index].translation, q[little].translation))), back);
    handShape = 1;
}
static Vector3 gripBall(Transform *pose, Vector3 ball, Vector3 out, Vector3 along, Vector3 pole, float w)
{
    Vector3 wrist, turned;
    Quaternion q;
    float deep = PALM_DEEP, far = PALM_ALONG;
    if (!handShape) learnHandShape();
    if (handShape < 0) { deep = 0.040f; far = 0.040f; }        /* no fingers: the ball sits against the fist */
    out = Vector3Normalize(out);
    along = Vector3Subtract(along, Vector3Scale(out, Vector3DotProduct(along, out)));
    if (Vector3Length(along) < 0.05f) along = Vector3CrossProduct(out, (Vector3){ 0.3f, 0.2f, 1.0f });
    along = Vector3Normalize(along);
    wrist = Vector3Subtract(Vector3Subtract(ball, Vector3Scale(along, far)), Vector3Scale(out, deep));
    wrist = Vector3Lerp(pose[boneHandL].translation, wrist, w);
    solveArm(pose, boneArmUL, boneArmLL, boneHandL, boneMidL, wrist, pole, wrist);
    if (handShape > 0) {
        q = quatFromTo(handAlong, along);
        turned = Vector3RotateByQuaternion(handOut, q);
        q = QuaternionMultiply(QuaternionFromAxisAngle(along, atan2f(Vector3DotProduct(Vector3CrossProduct(turned, out), along), Vector3DotProduct(turned, out))), q);
        pose[boneHandL].rotation = QuaternionNormalize(QuaternionSlerp(pose[boneHandL].rotation, q, w));
    }
    return Vector3Add(pose[boneHandL].translation, Vector3Add(Vector3Scale(along, far), Vector3Scale(out, deep)));
}
/* Lying in the open hand in front of him. */
static const Vector3 OPEN_OUT = { -0.15f, 0.95f, -0.10f }, OPEN_ALONG = { -0.35f, 0.05f, 0.94f }, OPEN_POLE = { 0.75f, -0.60f, -0.25f };
/* Held in against the chest on the run: the hand under it and outside it. */
static const Vector3 TUCK_OUT = { -0.42f, 0.72f, -0.55f }, TUCK_ALONG = { -0.88f, -0.10f, 0.45f }, TUCK_POLE = { 0.80f, -0.60f, -0.15f };
/* The lift, in shares of the action: the hurley goes down behind the ball and slides under it almost level
 * with the ground, raises it, and flicks it up into the free hand (GAA Learning coaching sheets). */
#define LIFT_ROLLS 0.20f        /* the bas is on the ball and rolls it back to him */
#define LIFT_UNDER 0.36f        /* the bas is under the ball */
#define LIFT_FLICK 0.60f        /* and lets it go */
#define LIFT_HAND 0.76f         /* the ball is in the hand */
static int lifting(const GamePlayer *p)
{
    return p->action == GAME_ACT_PICKUP || (p->action == GAME_ACT_FREE_KICK && p->action_time < FREE_LIFT);
}
static float liftShare(const GamePlayer *p)
{
    if (p->action == GAME_ACT_FREE_KICK) return Clamp(p->action_time / FREE_LIFT, 0.0f, 1.0f) * LIFT_FLICK;
    float d = game_action_duration(GAME_ACT_PICKUP);
    return d > 0.05f ? Clamp(p->action_time / d, 0.0f, 1.0f) : 1.0f;
}
/* Where the bas should be, in the player's own frame. */
static Vector3 liftBas(float u)
{
    float up = am_smoothstep((u - LIFT_UNDER) / (LIFT_FLICK - LIFT_UNDER));
    return (Vector3){ 0.03f, Lerp(0.03f, 0.72f, up), Lerp(0.66f, 0.60f, up) };
}
/* Running with the ball on the hurley: it hops off the flat of the bas once a stride (rule 1.3, balanced on or
 * hopping on the hurley).  Returns how far the ball is above the bas; `dip` is how far the bas gives under it. */
#define HOP_REST 0.24f          /* share of the stride the ball sits on the bas */
static float hurleyHop(const AnimState *s, float *dip)
{
    float phase = s->gait, size = am_smoothstep((s->speed - 0.8f) / 2.2f), air, x;
    if (dip) *dip = phase < HOP_REST ? 0.05f * size * sinf(phase / HOP_REST * PI) : 0.0f;
    if (phase < HOP_REST || size <= 0.0f) return 0.0f;
    air = (1.0f - HOP_REST) / arena_gait_params(s->speed, 0.863f).cadence;          /* seconds off the bas */
    x = (phase - HOP_REST) / (1.0f - HOP_REST);
    return size * Clamp(9.81f * air * air / 8.0f, 0.10f, 0.28f) * 4.0f * x * (1.0f - x);
}
/* The hand-pass.  The ball may not be thrown: he takes it into the free hand, puts it up in front of him, drops the
 * hand behind it and slaps it away with the open palm.  t is the share of the time to contact; past 1 the hand
 * follows through.  Returns the palm; `ball` (up to contact) is where the sliotar is, clear of the hand from
 * HANDPASS_TOSS until the slap.  Player's own frame, +x to his left, turned towards the pass. */
#define HANDPASS_TOSS 0.38f     /* the ball leaves the hand */
#define HANDPASS_BACK 0.72f     /* the hand is drawn back */
static float wrapAngle(float a);
static float yawOf(float fx, float fz);
static Vector3 handpassHand(const AnimState *s, const GamePlayer *p, float yaw, Vector3 from, Vector3 *ball)
{
    static const Vector3 hold = { 0.15f, 1.06f, 0.36f }, back = { 0.34f, 0.92f, 0.00f }, meet = { 0.10f, 1.16f, 0.47f };
    float contact = fmaxf(game_action_contact(GAME_ACT_HANDPASS), 0.05f), t = p->action_time / contact, x, turn;
    Vector3 up = { 0, 1, 0 }, palm = Vector3Add(hold, (Vector3){ 0, -0.06f, -0.02f }), strike = Vector3Add(meet, (Vector3){ 0, 0, -0.07f });
    Vector3 hand, b;
    (void)s;
    turn = Clamp(wrapAngle(yawOf(p->release_dx, p->release_dz) - yaw), -0.6f, 0.6f);
    from = Vector3RotateByAxisAngle(from, up, -turn);
    if (t < HANDPASS_TOSS) {
        x = am_smoothstep(t / HANDPASS_TOSS);
        b = Vector3Lerp(from, hold, x);
        b.y += 0.08f * sinf(x * PI);
        hand = palm;
    } else {
        x = Clamp((t - HANDPASS_TOSS) / (1.0f - HANDPASS_TOSS), 0.0f, 1.0f);
        b = Vector3Lerp(hold, meet, x);
        b.y += 0.44f * x * (1.0f - x);          /* 11 cm up at the top of the toss */
        if (t < HANDPASS_BACK) hand = Vector3Lerp(palm, back, am_smoothstep((t - HANDPASS_TOSS) / (HANDPASS_BACK - HANDPASS_TOSS)));
        else if (t < 1.0f) {
            x = (t - HANDPASS_BACK) / (1.0f - HANDPASS_BACK);
            hand = Vector3Lerp(back, strike, x * x);
        } else hand = Vector3Add(strike, Vector3Scale((Vector3){ -0.06f, 0.10f, 0.26f }, 1.0f - powf(1.0f - Clamp((t - 1.0f) / 0.4f, 0.0f, 1.0f), 2.0f)));
    }
    if (ball) *ball = Vector3RotateByAxisAngle(b, up, turn);
    return Vector3RotateByAxisAngle(hand, up, turn);
}
/* A strike from the hand and a puck-out.  The ball used to be stuck to the bas for the whole backswing and flung
 * from it.  He holds it in the free hand, throws it up, and the hurley meets it at the mark on the contact frame.
 * A free, a 65, a sideline cut and a penalty are struck off the grass, where the ball lies until it is hit. */
#define TOSS_AIR 0.44f          /* s the ball is in the air before the hurley meets it: up, and down to the knee */
#define TOSS_AIR_PUCKOUT 0.60f
#define STRIKE_RUN_TURN 0.5f     /* a running striker opens his body half as far as a standing one */
/* The player's own frame, +x to his left: a right-hander stands side-on, so the ball is out to his right. These are
 * where the swings pass at contact, measured from the clips. From the hand it is knee height (GAA Learning, "Striking
 * from the hand"): at belt height, where it was, he looks like a batter. */
static const Vector3 GROUND_MARK = { -0.70f, BALL_R, 0.21f };
static const Vector3 LIFT_MARK = { 0.03f, BALL_R, 0.66f };          /* where a ball he is going to lift lies: straight ahead */
static const Vector3 STRIKE_MARK = { -0.74f, 0.48f, 0.30f };
static const Vector3 TOSS_HAND = { -0.40f, 1.02f, 0.36f };
static int strikeFromHand(int action) { return action == GAME_ACT_KICK || action == GAME_ACT_KICKOUT; }
static int ballOnGrass(int team, int idx)
{
    int act = game.players[team][idx].action;
    if (game.ball_team != team || game.ball_player != idx) return 0;
    if (act == GAME_ACT_GROUND_KICK) return 1;
    if (act == GAME_ACT_FREE_KICK) return game.players[team][idx].action_time < FREE_LIFT * 0.55f;
    return game.restart_pending && act == GAME_ACT_NONE &&
           (game.restart_type == GAME_RESTART_FREE || game.restart_type == GAME_RESTART_65M ||
            game.restart_type == GAME_RESTART_SIDELINE || game.restart_type == GAME_RESTART_PENALTY);
}
/* A man striking on the run opens his body only part of the way, which swings the whole path round with it. */
static Vector3 strikeMark(const AnimState *s, const GamePlayer *p)
{
    static float open = 100.0f;
    if (p->action != GAME_ACT_KICK) return STRIKE_MARK;
    if (open > 10.0f) {
        Vector3 f = Vector3RotateByQuaternion((Vector3){ 0, 0, 1 },
            clipPose(ACTION_CLIPS[GAME_ACT_KICK].clip, game_action_contact(GAME_ACT_KICK))[bonePelvis].rotation);
        open = atan2f(f.x, f.z) * STRIKE_RUN_TURN;
    }
    return Vector3RotateByAxisAngle(STRIKE_MARK, (Vector3){ 0, 1, 0 }, -open * am_smoothstep((s->speed - 1.2f) / 1.6f));
}
/* The taker of a free stands beside the ball, not on it. */
static void standToBall(int team, int idx, AnimState *s, float dt, float *px, float *pz)
{
    const GamePlayer *p = &game.players[team][idx];
    float want = 0.0f, yaw = yawOf(p->facing_x, p->facing_z);
    Vector3 off;
    if (ballOnGrass(team, idx)) want = 1.0f;
    else if (p->action == GAME_ACT_FREE_KICK || p->action == GAME_ACT_GROUND_KICK) want = s->markShift;     /* the follow-through */
    else if (game.restart_pending && game.restart_walk_team == team && game.restart_walk_player == idx &&
             game.restart_type != GAME_RESTART_KICKOUT) {
        float dx = game.ball.x - p->x, dz = game.ball.z - p->z;
        want = 1.0f - Clamp((sqrtf(dx * dx + dz * dz) - 0.3f) / 3.0f, 0.0f, 1.0f);
    }
    /* A ground strike meets the ball at 0.300 s. The old 0.40 s step-over was
     * still sliding at contact, so the drawn bas missed the sliotar even when
     * the local pose was on the mark. Finish the stance before the swing lands. */
    {
        float ramp = (p->action == GAME_ACT_GROUND_KICK) ? 0.16f : 0.40f;
        s->markShift += Clamp(want - s->markShift, -dt / ramp, dt / ramp);
    }
    if (s->markShift < 0.001f) return;
    if (want > 0.0f && p->action == GAME_ACT_NONE) s->markSide = game.restart_type == GAME_RESTART_SIDELINE;
    /* The ground swing is authored side-on, with the ball at GROUND_MARK. Standing
     * behind it on LIFT_MARK left the drawn bas beside the sliotar at contact. */
    if (p->action == GAME_ACT_GROUND_KICK) s->markSide = 1;
    off = Vector3RotateByAxisAngle(s->markSide ? GROUND_MARK : LIFT_MARK, (Vector3){ 0, 1, 0 }, yaw);
    *px -= off.x * s->markShift;
    *pz -= off.z * s->markShift;
}
/* The free hand; `ball` is where the ball is up to contact, `from` where it was when he began. */
static Vector3 strikeToss(const AnimState *s, const GamePlayer *p, Vector3 from, Vector3 *ball, float *weight)
{
    float contact = fmaxf(game_action_contact(p->action), 0.05f), air = p->action == GAME_ACT_KICKOUT ? TOSS_AIR_PUCKOUT : TOSS_AIR;
    float up = fmaxf(contact - air, 0.05f), t = p->action_time, x;
    Vector3 mark = strikeMark(s, p), b, palm = Vector3Add(TOSS_HAND, (Vector3){ 0, -0.06f, -0.01f }), hand;
    if (t < up) {
        x = am_smoothstep(t / fminf(up, 0.24f));
        b = Vector3Lerp(from, TOSS_HAND, x);
        b.y += 0.08f * sinf(x * PI);
        hand = palm;
    } else {        /* thrown up under gravity so that it comes down on to the mark */
        float u = fminf(t - up, air), rise = (mark.y - TOSS_HAND.y) / air + 0.5f * 9.81f * air;
        b = Vector3Lerp(TOSS_HAND, mark, u / air);
        b.y = TOSS_HAND.y + rise * u - 0.5f * 9.81f * u * u;
        hand = Vector3Add(palm, (Vector3){ 0, fminf(rise * u, 0.10f), 0 });
    }
    if (ball) *ball = b;
    if (weight) *weight = am_smoothstep(t / fminf(up * 0.7f, 0.18f)) * (1.0f - am_smoothstep((t - up - 0.04f) / 0.15f));
    return hand;
}
static float cradleWeight(const AnimState *s)
{
    int idx = (int)(s - as), team, pi;
    const GamePlayer *p;
    float dur, u;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || boneArmUL < 0 || boneHandL < 0 || boneSpine1 < 0) return 0.0f;
    team = idx / GAME_TEAM_SIZE;
    pi = idx % GAME_TEAM_SIZE;
    if (game.ball_team != team || game.ball_player != pi) return 0.0f;
    /* A grip-review shot forces the in-hand cradle so the sliotar is not
     * balanced on the hurley. Presentation only; the flag is unchanged. */
    if (game.ball_on_hurley && !getenv("GF_GRIP_SHOT")) return 0.0f;
    p = &game.players[team][pi];
    if (p->action == GAME_ACT_SOLO || ballOnGrass(team, pi)) return 0.0f;
    if (p->action == GAME_ACT_NONE) return 1.0f;
    if (p->action != GAME_ACT_CATCH && p->action != GAME_ACT_PICKUP) return 0.0f;
    dur = game_action_duration(p->action);
    u = dur > 0.05f ? p->action_time / dur : 1.0f;
    if (p->action == GAME_ACT_PICKUP) return am_smoothstep((u - LIFT_FLICK + 0.04f) / (LIFT_HAND - LIFT_FLICK + 0.04f));
    if (handOver.kind == PASS_CATCH && handOver.holder == idx)      /* it is in the palm: bring it in to the chest */
        return am_smoothstep((handOver.t - handOver.takes - 0.05f) / 0.28f);
    if (u < 0.50f) return 0.0f;
    return Clamp((u - 0.50f) / 0.50f, 0.0f, 1.0f);
}
/* Where he carries it in the hand: his own frame. */
static Vector3 cradleSpot(const AnimState *s)
{
    float tuck = Clamp((s->speed - 4.2f) / 3.2f, 0.0f, 1.0f);
    return Vector3Add(s->pose[boneSpine1].translation, (Vector3){ Lerp(0.09f, 0.06f, tuck), Lerp(0.02f, 0.03f, tuck), Lerp(0.27f, 0.23f, tuck) });
}
static void cradleBall(AnimState *s, int clip)
{
    float w = cradleWeight(s);
    Transform saved[MAX_BONES];
    Vector3 chest, ball, curl;
    float tuck;
    int nb, i;
    (void)clip;
    if (w <= 0.0f || boneArmUL < 0 || boneHandL < 0 || boneSpine1 < 0) {
        s->cradleValid = 0;
        return;
    }
    nb = MODEL_BONECOUNT(model);
    memcpy(saved, s->pose, sizeof(Transform) * (size_t)nb);
    tuck = Clamp((s->speed - 4.2f) / 3.2f, 0.0f, 1.0f);
    chest = s->pose[boneSpine1].translation;
    if (boneHurley >= 0) {
        /* Hurler rig: right hand holds the hurley, left hand carries/protects the sliotar near the chest. */
        ball = (Vector3){
            chest.x + Lerp(0.09f, 0.06f, tuck),
            chest.y + Lerp(0.02f, 0.03f, tuck),
            chest.z + Lerp(0.27f, 0.23f, tuck)
        };
        s->cradleAim = ball;
        if (game.players[(int)(s - as) / GAME_TEAM_SIZE][(int)(s - as) % GAME_TEAM_SIZE].action == GAME_ACT_CATCH && handOver.kind == PASS_CATCH &&
            handOver.holder == (int)(s - as)) { s->cradleValid = 0; return; }       /* catchHand() has it all the way in */
        ball = gripBall(s->pose, ball, TUCK_OUT, TUCK_ALONG, TUCK_POLE, w);
        if (w < 0.999f) ball = s->cradleAim;
        s->cradleCenter = ball;
        s->cradleValid = 1;
        return;
    }
    /* Standing and jogging: both hands. Sprinting: one hand, so the other arm keeps the clip's swing. */
    if (tuck < 0.55f) {
        ball = (Vector3){
            chest.x + Lerp(0.0f, -0.04f, tuck),
            chest.y - Lerp(0.10f, 0.02f, tuck),
            chest.z + Lerp(0.20f, 0.14f, tuck)
        };
        curl = (Vector3){ ball.x, ball.y + 0.05f, ball.z + 0.03f };
        {
            Vector3 wL = { ball.x + 0.09f, ball.y - 0.01f, ball.z - 0.02f };
            Vector3 wR = { ball.x - 0.09f, ball.y - 0.01f, ball.z - 0.02f };
            solveArm(s->pose, boneArmUL, boneArmLL, boneHandL, boneMidL, wL,
                     (Vector3){ 1.0f, -0.45f, -0.15f }, curl);
            solveArm(s->pose, boneArmUR, boneArmLR, boneHandR, boneMidR, wR,
                     (Vector3){ -1.0f, -0.45f, -0.15f }, curl);
            orientHand(s->pose, boneHandL, 1.0f, wL,
                       (Vector3){ -0.25f, 0.45f, 0.86f }, (Vector3){ 1.0f, 0.15f, -0.1f });
            orientHand(s->pose, boneHandR, -1.0f, wR,
                       (Vector3){ 0.25f, 0.45f, 0.86f }, (Vector3){ -1.0f, 0.15f, -0.1f });
        }
        wrapHand(s->pose, 1, ball);
        wrapHand(s->pose, -1, ball);
    } else {
        ball = (Vector3){ chest.x - 0.10f, chest.y - 0.02f, chest.z + 0.16f };
        curl = (Vector3){ ball.x, ball.y + 0.04f, ball.z + 0.02f };
        {
            Vector3 wR = { ball.x - 0.02f, ball.y - 0.01f, ball.z - 0.04f };
            solveArm(s->pose, boneArmUR, boneArmLR, boneHandR, boneMidR, wR,
                     (Vector3){ -0.7f, -0.35f, 0.15f }, curl);
            orientHand(s->pose, boneHandR, -1.0f, wR,
                       (Vector3){ 0.15f, 0.35f, 0.92f }, (Vector3){ -0.9f, 0.2f, 0.0f });
        }
        wrapHand(s->pose, -1, ball);
    }
    if (w < 0.999f) {
        for (i = 0; i < nb; i++) {
            if (!boneUnder(i, boneArmUL) && !boneUnder(i, boneArmUR)) continue;
            s->pose[i].translation = Vector3Lerp(saved[i].translation, s->pose[i].translation, w);
            s->pose[i].rotation = QuaternionSlerp(saved[i].rotation, s->pose[i].rotation, w);
        }
    }
    ball = gripSettlePose(s->pose, ball, chest);
    s->cradleCenter = ball;
    s->cradleValid = 1;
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
#ifdef HURLING_HEADLESS
    (void)s; (void)lm;
    return;
#else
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
    if (s->saveW > 0.05f) return 1;
    return act == GAME_ACT_KICK || act == GAME_ACT_FREE_KICK || act == GAME_ACT_KICKOUT ||
           act == GAME_ACT_GROUND_KICK || act == GAME_ACT_SOLO || act == GAME_ACT_PICKUP ||
           act == GAME_ACT_DIVE || act == GAME_ACT_FALL || act == GAME_ACT_TRIP ||
           act == GAME_ACT_HOOK || act == GAME_ACT_BLOCK;
}
static int finite3(Vector3 v)
{
    return v.x == v.x && v.y == v.y && v.z == v.z && fabsf(v.x) < 80.0f && fabsf(v.y) < 80.0f && fabsf(v.z) < 80.0f;
}
static Vector3 legPole(Vector3 hip, Vector3 knee, Vector3 target)
{
    Vector3 d = Vector3Subtract(target, hip), pole = Vector3Subtract(knee, hip);
    float length = Vector3Length(d);
    if (length < 1e-4f) return (Vector3){ 0.0f, 0.0f, 1.0f };
    d = Vector3Scale(d, 1.0f / length);
    pole = Vector3Subtract(pole, Vector3Scale(d, Vector3DotProduct(pole, d)));
    if (pole.z < 0.0f || Vector3Length(pole) < 1e-4f) {
        Vector3 forward = { 0.0f, 0.0f, 1.0f };
        Vector3 projected = Vector3Subtract(forward, Vector3Scale(d, d.z));
        if (Vector3Length(projected) >= 1e-4f) pole = projected;
        else pole = forward;
    }
    return pole;
}
static void plantOne(AnimState *s, int side, int thigh, int calf, int foot, int toe, float dt)
{
    Vector3 hip, oldFoot, modelPos, pole, worldFoot, wp, rel;
    float L1, L2, yaw, lift, w, root3[3], tgt3[3], pole3[3], mid3[3], end3[3];
    Transform keepT, keepC, keepF, keepToe;
    if (thigh < 0 || calf < 0 || foot < 0) return;
    lift = s->pose[foot].translation.y;
    yaw = s->bodyYaw;
    worldFoot = Vector3Add(W(s->lastX, 0, s->lastZ),
                           Vector3RotateByAxisAngle(s->pose[foot].translation, (Vector3){ 0, 1, 0 }, yaw));
    if (lift > 0.20f) { s->plantOn[side] = 0; }
    else if (!s->plantOn[side]) {
        if (lift <= 0.11f) {
            s->plantX[side] = worldFoot.x;
            s->plantZ[side] = worldFoot.z;
            s->plantOn[side] = 1;
        }
    }
    w = am_smooth(s->plantWeight[side], s->plantOn[side] ? 1.0f : 0.0f, dt,
                  s->plantOn[side] ? 0.025f : 0.040f);
    s->plantWeight[side] = w;
    if (w < 0.01f) return;
    wp = W(s->lastX, 0, s->lastZ);
    rel = (Vector3){ s->plantX[side] - wp.x, 0.08f, s->plantZ[side] - wp.z };
    modelPos = Vector3RotateByAxisAngle(rel, (Vector3){ 0, 1, 0 }, -yaw);
    modelPos.y = 0.08f;
    hip = s->pose[thigh].translation;
    L1 = Vector3Distance(hip, s->pose[calf].translation);
    L2 = Vector3Distance(s->pose[calf].translation, s->pose[foot].translation);
    if (L1 < 0.05f || L2 < 0.05f) return;
    if (Vector3Distance(hip, modelPos) > (L1 + L2) * GA_LEG_MAX_REACH) { s->plantOn[side] = 0; return; }
    keepT = s->pose[thigh]; keepC = s->pose[calf]; keepF = s->pose[foot];
    keepToe = toe >= 0 ? s->pose[toe] : keepF;
    oldFoot = s->pose[foot].translation;
    modelPos = Vector3Lerp(oldFoot, modelPos, w);
    {
        float dist = Vector3Distance(hip, modelPos), reach = (L1 + L2) * GA_LEG_MAX_REACH;
        if (dist > reach && dist > 1e-4f)
            modelPos = Vector3Add(hip, Vector3Scale(Vector3Subtract(modelPos, hip), reach / dist));
    }
    pole = legPole(hip, s->pose[calf].translation, modelPos);
    root3[0] = hip.x; root3[1] = hip.y; root3[2] = hip.z;
    tgt3[0] = modelPos.x; tgt3[1] = modelPos.y; tgt3[2] = modelPos.z;
    pole3[0] = hip.x + pole.x; pole3[1] = hip.y + pole.y; pole3[2] = hip.z + pole.z;
    if (!am_solve_two_bone_ik(root3, tgt3, pole3, L1, L2, GA_LEG_MAX_REACH, mid3, end3)) {
        s->plantOn[side] = 0;
        return;
    }
    {
        Vector3 elbow = { mid3[0], mid3[1], mid3[2] };
        Vector3 endPos = { end3[0], end3[1], end3[2] };
        aimBone(&s->pose[thigh], Vector3Subtract(keepC.translation, hip), Vector3Subtract(elbow, hip));
        aimBone(&s->pose[calf], Vector3Subtract(oldFoot, keepC.translation), Vector3Subtract(endPos, elbow));
        s->pose[calf].translation = elbow;
        s->pose[foot].translation = endPos;
    }
    if (!finite3(s->pose[foot].translation) || !finite3(s->pose[calf].translation) ||
        Vector3Distance(hip, s->pose[foot].translation) > L1 + L2 + 0.02f) {
        s->pose[thigh] = keepT; s->pose[calf] = keepC; s->pose[foot] = keepF;
        if (toe >= 0) s->pose[toe] = keepToe;
        s->plantOn[side] = 0;
        return;
    }
    if (toe >= 0)
        s->pose[toe].translation = Vector3Add(s->pose[toe].translation, Vector3Subtract(s->pose[foot].translation, oldFoot));
}
static void stretchLeg(AnimState *s, int thigh, int calf, int foot, int toe, float scale, int side)
{
    Vector3 hip, footP, delta, target, old, pole;
    float L1, L2, reach, dist, root3[3], tgt3[3], pole3[3], mid3[3], end3[3];
    (void)side;
    if (thigh < 0 || calf < 0 || foot < 0 || scale < 1.04f) return;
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
    pole = legPole(hip, s->pose[calf].translation, target);
    root3[0] = hip.x; root3[1] = hip.y; root3[2] = hip.z;
    tgt3[0] = target.x; tgt3[1] = target.y; tgt3[2] = target.z;
    pole3[0] = hip.x + pole.x; pole3[1] = hip.y + pole.y; pole3[2] = hip.z + pole.z;
    if (am_solve_two_bone_ik(root3, tgt3, pole3, L1, L2, GA_LEG_MAX_REACH, mid3, end3)) {
        Vector3 elbow = { mid3[0], mid3[1], mid3[2] };
        Vector3 endPos = { end3[0], end3[1], end3[2] };
        aimBone(&s->pose[thigh], Vector3Subtract(s->pose[calf].translation, hip), Vector3Subtract(elbow, hip));
        aimBone(&s->pose[calf], Vector3Subtract(old, s->pose[calf].translation), Vector3Subtract(endPos, elbow));
        s->pose[calf].translation = elbow;
        s->pose[foot].translation = endPos;
    }
    if (toe >= 0)
        s->pose[toe].translation = Vector3Add(s->pose[toe].translation, Vector3Subtract(s->pose[foot].translation, old));
}
static void lengthenStride(AnimState *s)
{
    if (s->gaitWeight > 0.0f || s->strideScale < 1.04f || s->speed < 0.7f || legBusy(s)) return;
    stretchLeg(s, boneThighL, boneCalfL, boneFootL, boneToeL, s->strideScale, 0);
    stretchLeg(s, boneThighR, boneCalfR, boneFootR, boneToeR, s->strideScale, 1);
}
static void plantFeet(AnimState *s, float dt)
{
    if (s->speed < 0.45f || s->gaitWeight > 0.0f || legBusy(s) || boneThighL < 0) {
        s->plantOn[0] = s->plantOn[1] = 0;
        s->plantWeight[0] = am_smooth(s->plantWeight[0], 0.0f, dt, 0.040f);
        s->plantWeight[1] = am_smooth(s->plantWeight[1], 0.0f, dt, 0.040f);
        return;
    }
    plantOne(s, 0, boneThighL, boneCalfL, boneFootL, boneToeL, dt);
    plantOne(s, 1, boneThighR, boneCalfR, boneFootR, boneToeR, dt);
}
/* A few centimetres of the pelvis toward the foot that is down. Not a whole-body tilt. */
static void weightOntoStance(AnimState *s)
{
    float shift;
    if (bonePelvis < 0 || boneFootL < 0 || s->speed < 0.5f || s->gaitWeight > 0.0f || legBusy(s)) return;
    shift = s->pose[boneFootL].translation.y < s->pose[boneFootR].translation.y ? 0.028f : -0.028f;
    s->pose[bonePelvis].translation.x += shift;
}
/* Chest leads the hips through a turn; the head stays closer to the facing. Small, and only while turning. */
static void twistBone(Transform *bone, float ang)
{
    Quaternion q = QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, ang);
    bone->rotation = QuaternionNormalize(QuaternionMultiply(q, bone->rotation));
}
static void rollBone(Transform *bone, float ang)
{
    Quaternion q = QuaternionFromAxisAngle((Vector3){ 0, 0, 1 }, ang);
    bone->rotation = QuaternionNormalize(QuaternionMultiply(q, bone->rotation));
}
static void pitchBone(Transform *bone, float ang)
{
    Quaternion q = QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, ang);
    bone->rotation = QuaternionNormalize(QuaternionMultiply(q, bone->rotation));
}
static void coordinateTurn(AnimState *s)
{
    float lead;
    if (!s->yawInit) return;
    lead = Clamp(wrapAngle(s->faceYaw - s->bodyYaw), -0.45f, 0.45f);
    if (fabsf(lead) < 0.04f) return;
    if (boneSpine1 >= 0) twistBone(&s->pose[boneSpine1], lead * 0.55f);
    if (boneSpine >= 0) twistBone(&s->pose[boneSpine], lead * 0.25f);
    if (boneHead >= 0) twistBone(&s->pose[boneHead], -lead * 0.35f);
}
static void balanceTorso(AnimState *s, int clip)
{
    float w;
    if (!motionLocomotion(clip)) return;
    w = 1.0f - Clamp((s->speed - 0.5f) / 3.0f, 0.0f, 1.0f);
    if (w <= 0.01f) return;
    if (boneSpine1 >= 0) pitchBone(&s->pose[boneSpine1], -0.05f * w);
    if (boneHead >= 0) pitchBone(&s->pose[boneHead], 0.03f * w);
}
static void shapeRunningTorso(AnimState *s, int clip, float dt)
{
    float speedBank = Clamp(s->speed / 5.5f, 0.0f, 1.0f);
    float targetBank = Clamp(s->signedTurnRate * 0.050f * speedBank, -0.20f, 0.20f);
    float bankAlpha = 1.0f - expf(-fmaxf(dt, 0.001f) / 0.10f);
    float accelPitch;
    if (clip == C_IDLE || clip == C_KEEPER_IDLE || clip == C_KEEPER_READY ||
        clip == C_DIVE_SAVE || clip == C_KNOCKED_DOWN || clip == C_GET_UP) {
        targetBank = 0.0f;
    }
    s->turnBank += (targetBank - s->turnBank) * bankAlpha;
    if (fabsf(s->turnBank) > 0.005f) {
        if (bonePelvis >= 0) rollBone(&s->pose[bonePelvis], s->turnBank * 0.42f);
        if (boneSpine1 >= 0) rollBone(&s->pose[boneSpine1], s->turnBank * 0.52f);
        if (boneHead >= 0) rollBone(&s->pose[boneHead], -s->turnBank * 0.35f);
    }
    if (!motionLocomotion(clip)) return;
    accelPitch = Clamp(s->accel * 0.016f, -0.09f, 0.11f) * speedBank;
    if (fabsf(accelPitch) > 0.005f) {
        if (boneSpine1 >= 0) pitchBone(&s->pose[boneSpine1], accelPitch);
        if (boneHead >= 0) pitchBone(&s->pose[boneHead], -accelPitch * 0.40f);
    }
    if (s->speed > 1.2f && boneFootL >= 0 && boneFootR >= 0) {
        float footDiff = s->pose[boneFootL].translation.z - s->pose[boneFootR].translation.z;
        float twist = am_gait_counter_twist(footDiff, 0.55f, 0.24f);
        if (fabsf(twist) > 0.005f) {
            if (boneSpine1 >= 0) twistBone(&s->pose[boneSpine1], twist * 0.70f);
            if (boneHead >= 0) twistBone(&s->pose[boneHead], -twist * 0.50f);
        }
    }
}
static Vector3 hurleyBasLocal(const AnimState *s)
{
    Vector3 origin, dir;
    if (boneHurley < 0) return boneHandR >= 0 ? s->pose[boneHandR].translation : (Vector3){ 0.0f, 0.9f, 0.3f };
    origin = s->pose[boneHurley].translation;
    dir = Vector3RotateByQuaternion((Vector3){ -0.309017f, -0.951057f, 0.0f }, s->pose[boneHurley].rotation);
    return Vector3Add(origin, Vector3Scale(dir, 0.74f));
}
static float poseYaw(const AnimState *s, const GamePlayer *p);
static Vector3 hurleyBasWorld(const AnimState *s, const GamePlayer *p, float yaw);
static Vector3 ballDrawPos;
/* Everybody watches the ball. Heads used to point wherever the body was going, and half the men standing still had
 * their backs to the play. The head turns as far as a neck allows; a man running away looks over his shoulder. */
#define LOOK_MOST 1.15f
static Vector3 boneWorld(const AnimState *s, int bone, float x, float z, float yaw);
static void watchBall(AnimState *s, float dt)
{
    int idx = (int)(s - as), act;
    const GamePlayer *p;
    float yaw, pitch, w = 1.0f, ease = 1.0f - expf(-fmaxf(dt, 0.0f) / 0.16f);
    Vector3 to;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || boneHead < 0) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    act = p->action;
    if (act == GAME_ACT_FALL || act == GAME_ACT_TRIP || act == GAME_ACT_HEAD_HIT || p->off) w = 0.0f;
    else if (game.ball_team == idx / GAME_TEAM_SIZE && game.ball_player == idx % GAME_TEAM_SIZE)
        w = act == GAME_ACT_NONE || act == GAME_ACT_SOLO ? 0.0f : 0.6f;        /* the man with it is looking for a pass */
    to = Vector3Subtract(ballDrawPos, boneWorld(s, boneHead, p->x, p->z, poseYaw(s, p)));
    to = Vector3RotateByAxisAngle(to, (Vector3){ 0, 1, 0 }, -poseYaw(s, p));
    if (to.x * to.x + to.z * to.z < 0.09f) w = 0.0f;
    yaw = Clamp(atan2f(to.x, to.z), -LOOK_MOST, LOOK_MOST) * w;
    pitch = Clamp(atan2f(to.y, sqrtf(to.x * to.x + to.z * to.z)), -0.45f, 0.75f) * w;
    s->lookYaw += (yaw - s->lookYaw) * ease;
    s->lookPitch += (pitch - s->lookPitch) * ease;
    if (fabsf(s->lookYaw) + fabsf(s->lookPitch) < 0.01f) return;
    s->pose[boneHead].rotation = QuaternionNormalize(QuaternionMultiply(QuaternionMultiply(
        QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, s->lookYaw), QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, -s->lookPitch)),
        s->pose[boneHead].rotation));
}
/* Once he has struck it his head comes up to see where it went. The turn above is added to a head that the swing has bent
 * over and wrung round, so he used to finish with his eyes on the grass. */
#define LOOK_UP_MOST 1.5f        /* radians, out of the bend and the twist together */
static void followStrike(AnimState *s, float dt)
{
    int idx = (int)(s - as);
    const GamePlayer *p;
    float after, far;
    Vector3 to;
    Quaternion was, aim;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || boneHead < 0 || clipIdx[C_IDLE] < 0) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    after = p->action_time - game_action_contact(p->action);
    if ((strikeFromHand(p->action) || p->action == GAME_ACT_FREE_KICK) && !p->off && after > 0.0f)
        s->lookUp = fminf(s->lookUp + dt / 0.24f, 1.0f);
    else s->lookUp = fmaxf(s->lookUp - dt / 0.24f, 0.0f);
    if (s->lookUp <= 0.0f) return;
    to = Vector3Subtract(ballDrawPos, boneWorld(s, boneHead, p->x, p->z, poseYaw(s, p)));
    if (to.x * to.x + to.z * to.z < 4.0f) return;
    to = Vector3RotateByAxisAngle(to, (Vector3){ 0, 1, 0 }, -poseYaw(s, p));
    to.y = Clamp(to.y / sqrtf(to.x * to.x + to.z * to.z), -0.25f, 0.6f);
    /* level, not just pointed at it: the shortest way round from a bent neck leaves the head lying on its side */
    aim = QuaternionMultiply(QuaternionMultiply(QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, atan2f(to.x, to.z)),
                                                QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, -atanf(to.y))),
                             clipPose(C_IDLE, 0.0f)[boneHead].rotation);   /* standing at ease he looks the way he faces */
    was = s->pose[boneHead].rotation;
    far = 2.0f * acosf(Clamp(fabsf(was.x * aim.x + was.y * aim.y + was.z * aim.z + was.w * aim.w), 0.0f, 1.0f));
    if (far < 0.01f) return;
    s->pose[boneHead].rotation = QuaternionNormalize(QuaternionSlerp(was, aim,
        fminf(far, LOOK_UP_MOST) / far * am_smoothstep(s->lookUp)));
}

/* A goalkeeper sees the shot coming. He used to stand until the ball was on him, and then it turned back in mid-air
 * wherever it was. Now, over the last third of a second, he steps or dives across and his hurley goes to where it will
 * cross him. The save is still the game's to decide; this only draws him trying. */
#define SAVE_SEES 0.36f         /* s before the ball reaches him */
static int isKeeper(const AnimState *s, int *team)
{
    int idx = (int)(s - as);
    if (idx != 0 && idx != GAME_TEAM_SIZE) return 0;
    if (team) *team = idx / GAME_TEAM_SIZE;
    return 1;
}
static void watchShot(int team, AnimState *s, float dt)
{
    const GamePlayer *p = &game.players[team][0];
    float out = team == 0 ? -1.0f : 1.0f, vx = game.ball.velocity_x, when;
    int coming = 0;
    if (game.ball_team < 0 && game.ball.in_flight && vx * out > 8.0f && !p->off) {
        when = (p->x - game.ball.x) / vx;
        if (when > 0.0f && when < SAVE_SEES) {
            float y = game.ball.height + game.ball.velocity_y * when - 0.5f * GAME_BALL_GRAVITY * when * when;
            float z = game.ball.z + game.ball.velocity_z * when;
            if (fabsf(z - HW) < GAME_GOAL_WIDTH * 0.5f + 0.7f && y < 3.0f) {
                s->saveY = Clamp(y, 0.15f, 2.4f);
                s->saveZ = z;
                s->saveW = fmaxf(s->saveW, 1.0f - when / SAVE_SEES);
                s->saveHold = 0.28f;
                coming = 1;
            }
        }
    }
    if (coming) return;
    s->saveHold -= dt;
    if (s->saveHold <= 0.0f) s->saveW = fmaxf(s->saveW - dt / 0.45f, 0.0f);
    else if (s->saveW > 0.0f) s->saveW = fminf(s->saveW + dt / 0.10f, 1.0f);
}
/* +1 when the ball is to his left; `far` is how far across it is. */
static float saveSide(const AnimState *s, const GamePlayer *p, float *far)
{
    float dz = s->saveZ - p->z, left = p < game.players[1] ? -1.0f : 1.0f;      /* he turns to face the shot: up +x, his left is -z */
    *far = fabsf(dz);
    return dz * left >= 0.0f ? 1.0f : -1.0f;
}
static float saveStep(const AnimState *s, const GamePlayer *p)
{
    float dz = s->saveZ - p->z;
    return (dz < 0.0f ? -1.0f : 1.0f) * Clamp(fabsf(dz) - 0.75f, 0.0f, 1.7f) * am_smoothstep(s->saveW);
}
/* Over on to his side, about his feet, when it is too far to reach standing. */
static void diveAcross(AnimState *s)
{
    const GamePlayer *p;
    float far, side, lean, low = 9.0f;
    Quaternion q;
    int team, b, n;
    if (!isKeeper(s, &team) || s->saveW < 0.01f) return;
    p = &game.players[team][0];
    side = saveSide(s, p, &far);
    lean = Clamp((far - 1.0f) / 1.3f, 0.0f, 1.0f) * (s->saveY < 1.7f ? 1.0f : 0.55f) * 1.25f * am_smoothstep(s->saveW);
    if (lean < 0.02f) return;
    q = QuaternionFromAxisAngle((Vector3){ 0, 0, 1 }, -side * lean);
    n = MODEL_BONECOUNT(model);
    for (b = 0; b < n; b++) {
        s->pose[b].translation = Vector3RotateByQuaternion(s->pose[b].translation, q);
        s->pose[b].rotation = QuaternionMultiply(q, s->pose[b].rotation);
        if (b != boneHurley) low = fminf(low, s->pose[b].translation.y);
    }
    for (b = 0; b < n; b++) s->pose[b].translation.y += fmaxf(0.08f - low, 0.0f);
}

/* Tackles, hooks and blocks: his hurley goes to the ball, or to the hurley that is about to strike it, and gets there
 * when the game settles the duel. One authored swing served for all of them and pointed wherever it pointed. */
static Vector3 hurleyFlatWorld(const AnimState *s, const GamePlayer *p, float yaw);
static int upWithHurley(const GamePlayer *p);
static float leapReach(const AnimState *s, const GamePlayer *p, Vector3 *local);
static float duelReach(AnimState *s, int team, int pi, const GamePlayer *p, float dt)
{
    int mine = game.duel_kind != GAME_DUEL_NONE && game.duel_team == team && game.duel_player == pi;
    int rival = game.ball_team == 1 - team ? game.ball_player : -1;
    if (pi == 0 && s->saveW > 0.0f) {
        s->duelAt = W(p->x + (team == 0 ? 0.55f : -0.55f), s->saveY, s->saveZ);      /* out in front of him */
        return am_smoothstep(s->saveW * 1.6f);
    }
    if (s->leapOn && upWithHurley(p) && p->action == GAME_ACT_NONE) {      /* up to break a high ball: the hurley goes to meet it */
        Vector3 ball;
        float w = p->leap_hurley == GAME_LEAP_HURLEY ? leapReach(s, p, &ball) : 0.0f;
        if (w > 0.0f) { s->duelAt = ballDrawPos; s->duelW = fmaxf(s->duelW, w); }
        else s->duelW = fmaxf(s->duelW - dt / 0.28f, 0.0f);
        return am_smoothstep(s->duelW);
    }
    if (putsShoulderIn(p) || (p->action != GAME_ACT_HOOK && p->action != GAME_ACT_BLOCK && p->action != GAME_ACT_TACKLE)) { s->duelW = 0.0f; return 0.0f; }
    if (mine || (p->action == GAME_ACT_TACKLE && p->action_time < 0.30f && rival >= 0)) {
        float left = mine ? game.duel_time : 0.30f - p->action_time;
        s->duelAt = ballDrawPos;
        if (rival >= 0 && game.duel_kind == GAME_DUEL_HOOK && mine) {
            /* A hook catches the opponent's hurley. A block goes to the ball. */
            const GamePlayer *o = &game.players[1 - team][rival];
            const AnimState *os = &as[(1 - team) * GAME_TEAM_SIZE + rival];
            if (os->poseValid) s->duelAt = Vector3Lerp(hurleyBasWorld(os, o, poseYaw(os, o)), ballDrawPos, 0.35f);
        }
        s->duelW = fmaxf(s->duelW, 1.0f - am_smoothstep(left / 0.24f));
    } else s->duelW = fmaxf(s->duelW - dt / 0.28f, 0.0f);
    return am_smoothstep(s->duelW);
}

static void alignHurleyContact(AnimState *s, int clip, float dt)
{
    int idx = (int)(s - as), team, pi;
    const GamePlayer *p;
    float wContact, targetContact = 0.0f;
    (void)clip;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE) return;
    team = idx / GAME_TEAM_SIZE;
    pi = idx % GAME_TEAM_SIZE;
    p = &game.players[team][pi];

    /* 1. Paired hurley-bas-to-sliotar contact alignment for pickup, solo, and strikes. */
    if (boneArmUR >= 0 && boneArmLR >= 0 && boneHandR >= 0 && boneHurley >= 0) {
        int alignActive = 0, flat = 0, duel = 0;
        Vector3 basTarget = { 0 };
        float alignW = 0.0f;
        if (lifting(p)) {
            float u = liftShare(p);
            float under = am_smoothstep((u - 0.10f) / 0.24f) * (1.0f - am_smoothstep((u - LIFT_FLICK) / 0.24f));
            if (under > 0.01f) {
                alignActive = 1;
                alignW = under;
                basTarget = liftBas(u);
                if (handOver.kind == PASS_LIFT && handOver.holder == idx && u < LIFT_UNDER) {   /* out to where it lies, and rolls it back to him */
                    float yaw = poseYaw(s, p), back = am_smoothstep((u - LIFT_ROLLS) / (LIFT_UNDER - LIFT_ROLLS));
                    Vector3 lies = Vector3RotateByAxisAngle(Vector3Subtract(ballDrawPos, W(p->x, 0, p->z)), (Vector3){ 0, 1, 0 }, -yaw);
                    lies = (Vector3){ Clamp(lies.x, -0.45f, 0.45f), basTarget.y, Clamp(lies.z, 0.45f, 1.15f) };
                    basTarget = Vector3Lerp(lies, basTarget, back);
                }
            }
        } else if (p->action == GAME_ACT_GROUND_KICK) {
            float d = game_action_duration(p->action);
            float ct = game_action_contact(p->action);
            float win = d > 0.05f ? 1.0f - Clamp(fabsf(p->action_time - ct) / 0.18f, 0.0f, 1.0f) : 0.0f;
            if (win > 0.02f && !game_swing_stopped(p)) {
                alignActive = 1;
                alignW = am_smoothstep(win);
                /* The dead ball stays on the sim spot. Aim the bas at that
                 * mark: the old +3 cm left the face sitting above the sliotar. */
                basTarget = GROUND_MARK;
            }
        } else if (strikeFromHand(p->action) || p->action == GAME_ACT_FREE_KICK) {
            float d = game_action_duration(p->action);
            float ct = game_action_contact(p->action);
            float win = d > 0.05f ? 1.0f - Clamp(fabsf(p->action_time - ct) / 0.10f, 0.0f, 1.0f) : 0.0f;
            if (win > 0.02f && !game_swing_stopped(p)) {      /* the swing passes through the ball */
                alignActive = 1;
                alignW = am_smoothstep(win);
                basTarget = strikeMark(s, p);
            }
        } else if (p->action == GAME_ACT_SOLO ||
                   (game.ball_team == team && game.ball_player == pi && game.ball_on_hurley && p->action == GAME_ACT_NONE)) {
            float dip;
            hurleyHop(s, &dip);
            alignActive = 1;
            alignW = p->action == GAME_ACT_SOLO ? am_smoothstep(p->action_time / 0.20f) : 1.0f;
            basTarget = (Vector3){ 0.02f, 1.02f - dip, 0.80f };         /* out in front, where he can see it */
        } else if (p->action == GAME_ACT_HANDPASS && game.ball_team == team && game.ball_player == pi && game.ball_on_hurley) {
            float t = p->action_time / fmaxf(game_action_contact(GAME_ACT_HANDPASS), 0.05f);
            alignActive = 1;        /* the hurley stays out until the ball has hopped off it into the hand */
            alignW = 1.0f - am_smoothstep((t - 0.08f) / HANDPASS_TOSS);
            basTarget = (Vector3){ 0.02f, 1.02f, 0.80f };
        }
        {
            float w = duelReach(s, team, pi, p, dt);
            if (w > 0.01f) {
                Vector3 sh = s->pose[boneArmUR].translation, to;
                basTarget = Vector3RotateByAxisAngle(Vector3Subtract(s->duelAt, W(p->x, 0, p->z + (pi == 0 ? saveStep(s, p) : 0.0f))), (Vector3){ 0, 1, 0 }, -poseYaw(s, p));
                basTarget.y = Clamp(basTarget.y, pi == 0 || s->duelAt.y < 0.3f ? 0.12f : 0.35f, s->leapOn ? 3.4f : pi == 0 ? 2.5f : 2.2f);
                to = Vector3Subtract(basTarget, sh);
                if (Vector3Length(to) > 1.30f) basTarget = Vector3Add(sh, Vector3Scale(Vector3Normalize(to), 1.30f));      /* as far as he can reach */
                alignActive = duel = 1;
                alignW = w;
            }
        }

        if (alignActive && alignW > 0.01f) {
            Vector3 sh = s->pose[boneArmUR].translation;
            Vector3 el = s->pose[boneArmLR].translation;
            Vector3 wr = s->pose[boneHandR].translation;
            Vector3 curBas = hurleyBasLocal(s);
            Vector3 delta = Vector3Scale(Vector3Subtract(basTarget, curBas), alignW);
            Vector3 targetW = Vector3Add(wr, delta);
            if (lifting(p)) {      /* hand low and back, so that the stick lies nearly level */
                Vector3 low = { fminf(wr.x, -0.24f), basTarget.y + 0.34f, basTarget.z - 0.66f };
                targetW = Vector3Lerp(wr, low, alignW);
                flat = 1;
            } else if (p->action == GAME_ACT_SOLO || p->action == GAME_ACT_NONE || p->action == GAME_ACT_HANDPASS) {   /* ball on the hurley: hand at the waist */
                targetW = Vector3Lerp(wr, (Vector3){ -0.20f, basTarget.y - 0.06f, basTarget.z - 0.70f }, alignW);
                flat = 1;
            }
            if (!lifting(p) && (strikeFromHand(p->action) || p->action == GAME_ACT_FREE_KICK)) {        /* the hand goes where the stick between it and the ball is a stick long */
                Vector3 back = Vector3Subtract(wr, basTarget);
                targetW = Vector3Lerp(wr, Vector3Add(basTarget, Vector3Scale(Vector3Normalize(back), Vector3Distance(wr, curBas))), alignW);
            }
            if (duel) {     /* hand most of the way there, the stick pointing on to it */
                Vector3 to = Vector3Subtract(basTarget, sh);
                float stick = Vector3Distance(wr, curBas) * 0.97f, far = Vector3Length(to), hand = fmaxf(far - stick, 0.22f), side;
                Vector3 dir = Vector3Scale(to, 1.0f / fmaxf(far, 0.01f)), low = { -0.6f, -0.8f, 0.0f };
                low = Vector3Normalize(Vector3Subtract(low, Vector3Scale(dir, Vector3DotProduct(low, dir))));
                side = sqrtf(fmaxf(stick * stick - (far - hand) * (far - hand), 0.0f));       /* in close: hand low, stick across */
                targetW = Vector3Lerp(wr, Vector3Add(Vector3Add(sh, Vector3Scale(dir, hand)), Vector3Scale(low, fmaxf(side, 0.08f))), alignW);
            }
            float L1 = Vector3Distance(sh, el);
            float L2 = Vector3Distance(el, wr);
            float root3[3] = { sh.x, sh.y, sh.z };
            float tgt3[3] = { targetW.x, targetW.y, targetW.z };
            Vector3 pole = Vector3Subtract(el, sh);
            float pole3[3], mid3[3], end3[3];
            pole = Vector3Add(pole, (Vector3){ -0.20f, -0.35f, -0.10f });
            if (Vector3Length(pole) < 1e-4f) pole = (Vector3){ -0.4f, -0.8f, -0.2f };
            pole3[0] = sh.x + pole.x; pole3[1] = sh.y + pole.y; pole3[2] = sh.z + pole.z;
            if (L1 > 0.05f && L2 > 0.05f && am_solve_two_bone_ik(root3, tgt3, pole3, L1, L2, 0.96f, mid3, end3)) {
                Vector3 newEl = { mid3[0], mid3[1], mid3[2] };
                Vector3 newWr = { end3[0], end3[1], end3[2] };
                Vector3 wristShift = Vector3Subtract(newWr, wr);
                Quaternion held = s->pose[boneHurley].rotation;
                Vector3 oldStickDir = Vector3Subtract(curBas, wr);
                Vector3 newStickDir = Vector3Subtract(Vector3Lerp(curBas, basTarget, alignW), newWr);
                aimBone(&s->pose[boneArmUR], Vector3Subtract(el, sh), Vector3Subtract(newEl, sh));
                aimBone(&s->pose[boneArmLR], Vector3Subtract(wr, el), Vector3Subtract(newWr, newEl));
                s->pose[boneArmLR].translation = newEl;
                s->pose[boneHandR].translation = newWr;
                s->pose[boneHurley].translation = Vector3Add(s->pose[boneHurley].translation, wristShift);
                if (Vector3Length(oldStickDir) > 0.1f && Vector3Length(newStickDir) > 0.1f)
                    aimBone(&s->pose[boneHurley], oldStickDir, newStickDir);
                if (flat) {     /* turn the wrist so that the flat of the bas is under the ball */
                    Vector3 along = Vector3Normalize(Vector3Subtract(hurleyBasLocal(s), s->pose[boneHurley].translation));
                    Vector3 face = Vector3RotateByQuaternion((Vector3){ 0, 0, 1 }, s->pose[boneHurley].rotation), up = { 0, 1, 0 };
                    float turn;
                    if (face.y < 0.0f) face = Vector3Negate(face);
                    up = Vector3Normalize(Vector3Subtract(up, Vector3Scale(along, Vector3DotProduct(up, along))));
                    face = Vector3Normalize(Vector3Subtract(face, Vector3Scale(along, Vector3DotProduct(face, along))));
                    turn = atan2f(Vector3DotProduct(Vector3CrossProduct(face, up), along), Vector3DotProduct(face, up));
                    s->pose[boneHurley].rotation = QuaternionNormalize(QuaternionMultiply(
                        QuaternionFromAxisAngle(along, turn * alignW), s->pose[boneHurley].rotation));
                    /* the hand turns with the stick it holds */
                    held = QuaternionNormalize(QuaternionMultiply(s->pose[boneHurley].rotation, QuaternionInvert(held)));
                    s->pose[boneHandR].rotation = QuaternionNormalize(QuaternionMultiply(held, s->pose[boneHandR].rotation));
                    s->pose[boneHurley].translation = Vector3Add(newWr, Vector3RotateByQuaternion(
                        Vector3Subtract(s->pose[boneHurley].translation, newWr), held));
                }
            }
        }
        /* The ground swing is aimed at GROUND_MARK, but the drawn bas still
         * stopped a few centimetres above and beside the sliotar. Close that
         * last gap at contact. The left hand is put back on the grip afterwards. */
        if (p->action == GAME_ACT_GROUND_KICK && boneHurley >= 0 && boneHandR >= 0 && boneArmUR >= 0) {
            float ct = game_action_contact(GAME_ACT_GROUND_KICK);
            float near = 1.0f - Clamp(fabsf(p->action_time - ct) / 0.08f, 0.0f, 1.0f);
            if (near > 0.05f && !game_swing_stopped(p)) {
                Vector3 miss = Vector3Subtract(GROUND_MARK, hurleyBasLocal(s));
                float md = Vector3Length(miss);
                if (md > 0.008f && md < 0.12f) {
                    Vector3 sh = s->pose[boneArmUR].translation;
                    float reach = (Vector3Distance(sh, s->pose[boneArmLR].translation) +
                                   Vector3Distance(s->pose[boneArmLR].translation, s->pose[boneHandR].translation)) * 0.98f;
                    Vector3 step = Vector3Scale(miss, near);
                    Vector3 newWr = Vector3Add(s->pose[boneHandR].translation, step);
                    if (Vector3Distance(sh, newWr) > reach)
                        newWr = Vector3Add(sh, Vector3Scale(Vector3Normalize(Vector3Subtract(newWr, sh)), reach));
                    step = Vector3Subtract(newWr, s->pose[boneHandR].translation);
                    s->pose[boneHandR].translation = newWr;
                    s->pose[boneHurley].translation = Vector3Add(s->pose[boneHurley].translation, step);
                }
            }
        }
    }

    /* Lifting: the hand may not touch a ball on the ground. The free hand stays on the hurley all the way down and
     * while the ball comes up, then lets go and cups for it; it never goes near the grass. */
    if (lifting(p) && boneHurley >= 0 && boneArmUL >= 0 && boneArmLL >= 0 && boneHandL >= 0) {
        float u = liftShare(p), off = p->action == GAME_ACT_PICKUP ? am_smoothstep((u - LIFT_FLICK + 0.12f) / 0.14f) : 0.0f;
        float w = am_smoothstep((u - 0.02f) / 0.14f) * (1.0f - am_smoothstep((u - LIFT_FLICK) / 0.16f));
        Vector3 top = s->pose[boneHurley].translation, bas = hurleyBasLocal(s);
        Vector3 grip = Vector3Add(top, Vector3Scale(Vector3Normalize(Vector3Subtract(bas, top)), 0.17f));
        Vector3 cup = { 0.12f, fmaxf(bas.y + 0.24f, 0.78f), bas.z - 0.16f };
        Vector3 hand = Vector3Lerp(s->pose[boneHandL].translation, Vector3Lerp(grip, cup, off), w);
        if (w > 0.01f) solveArm(s->pose, boneArmUL, boneArmLL, boneHandL, boneMidL, hand, (Vector3){ 0.8f, -0.3f, -0.2f }, hand);
        /* Squad already gets the flat under the ball. The shorter home rig
         * stopped with the bas above it. Close that gap only when the flat
         * is still clear of the ball, and only as far as the right arm reaches. */
        if (u >= LIFT_UNDER && u <= LIFT_FLICK && boneArmUR >= 0 && boneHandR >= 0 && boneHurley >= 0) {
            Vector3 want = liftBas(u);
            Vector3 tip = hurleyBasLocal(s);
            Vector3 flat = Vector3Add(Vector3Lerp(s->pose[boneHurley].translation, tip, 0.90f), (Vector3){ 0, BALL_R + 0.012f, 0 });
            Vector3 ballSeat = (Vector3){ want.x, BALL_R, want.z };
            Vector3 miss = Vector3Subtract(ballSeat, flat);
            float md = Vector3Length(miss);
            if (md > 0.035f) {
                Vector3 sh = s->pose[boneArmUR].translation;
                float reach = (Vector3Distance(sh, s->pose[boneArmLR].translation) +
                               Vector3Distance(s->pose[boneArmLR].translation, s->pose[boneHandR].translation)) * 0.98f;
                Vector3 newWr = Vector3Add(s->pose[boneHandR].translation, miss);
                Vector3 shift = miss;
                if (Vector3Distance(sh, newWr) > reach) {
                    newWr = Vector3Add(sh, Vector3Scale(Vector3Normalize(Vector3Subtract(newWr, sh)), reach));
                    shift = Vector3Subtract(newWr, s->pose[boneHandR].translation);
                }
                s->pose[boneHandR].translation = newWr;
                s->pose[boneHurley].translation = Vector3Add(s->pose[boneHurley].translation, shift);
            }
        }
    }

    if (p->action == GAME_ACT_HANDPASS && boneArmUL >= 0 && boneArmLL >= 0 && boneHandL >= 0) {
        float t = p->action_time / fmaxf(game_action_contact(GAME_ACT_HANDPASS), 0.05f);
        float w = am_smoothstep(t / 0.25f) * (1.0f - am_smoothstep((t - 1.4f) / 0.5f)), yaw = poseYaw(s, p);
        /* open under the ball until he puts it up, then drawn back and turned to slap it with the palm */
        float slap = am_smoothstep((t - HANDPASS_TOSS) / (HANDPASS_BACK - HANDPASS_TOSS)), turn = Clamp(wrapAngle(yawOf(p->release_dx, p->release_dz) - yaw), -0.6f, 0.6f);
        Vector3 up = { 0, 1, 0 }, at, hand = handpassHand(s, p, yaw, Vector3Length(s->cradleCenter) > 0.1f && !game.ball_on_hurley ? s->cradleCenter : (Vector3){ 0.15f, 1.06f, 0.36f }, &at);
        if (t >= HANDPASS_TOSS) at = Vector3Add(hand, Vector3Lerp((Vector3){ 0, 0.06f, 0.02f }, Vector3RotateByAxisAngle((Vector3){ 0, 0, 0.07f }, up, turn), slap));
        if (w > 0.01f) gripBall(s->pose, at, Vector3Lerp(OPEN_OUT, Vector3RotateByAxisAngle((Vector3){ 0, 0.15f, 1.0f }, up, turn), slap),
                                Vector3Lerp(OPEN_ALONG, (Vector3){ -0.25f, 1.0f, -0.10f }, slap), OPEN_POLE, w);
    }

    if (strikeFromHand(p->action) && game.ball_team == team && game.ball_player == pi && boneArmUL >= 0 && boneArmLL >= 0 && boneHandL >= 0) {
        float w;        /* under the ball all the way to where he throws it up from; waiting there if it is coming off the hurley */
        Vector3 at, hand = strikeToss(s, p, !game.ball_on_hurley && Vector3Length(s->cradleCenter) > 0.1f ? s->cradleCenter : TOSS_HAND, &at, &w);
        if (game.ball_on_hurley || p->action_time >= game_action_contact(p->action) - (p->action == GAME_ACT_KICKOUT ? TOSS_AIR_PUCKOUT : TOSS_AIR)) at = Vector3Add(hand, (Vector3){ 0, 0.06f, 0.01f });
        else w = 1.0f;
        if (w > 0.01f) gripBall(s->pose, at, OPEN_OUT, OPEN_ALONG, OPEN_POLE, w);
    }

    /* 2. Upper-body brace / hook / block / shoulder-charge contact poses. */
    if ((p->action == GAME_ACT_TACKLE && !p->shouldering) || p->action == GAME_ACT_HOOK ||
        p->action == GAME_ACT_BLOCK || p->action == GAME_ACT_TRIP ||
        p->action == GAME_ACT_HEAD_HIT || s->pairSync.active)
        targetContact = 1.0f;
    wContact = am_smooth(s->contactWeight, targetContact, dt, targetContact > s->contactWeight ? 0.055f : 0.095f);
    s->contactWeight = wContact;
    if (wContact > 0.01f) {
        if (p->action == GAME_ACT_HEAD_HIT) {
            if (boneSpine1 >= 0) {
                pitchBone(&s->pose[boneSpine1], -0.20f * wContact);
                twistBone(&s->pose[boneSpine1], 0.16f * wContact);
            }
            if (boneSpine >= 0) rollBone(&s->pose[boneSpine], 0.10f * wContact);
            if (boneHead >= 0) pitchBone(&s->pose[boneHead], 0.12f * wContact);
        } else if (p->action == GAME_ACT_HOOK || p->action == GAME_ACT_BLOCK) {
            if (boneSpine1 >= 0) {
                pitchBone(&s->pose[boneSpine1], 0.18f * wContact);
                twistBone(&s->pose[boneSpine1], -0.14f * wContact);
            }
            if (boneHead >= 0) pitchBone(&s->pose[boneHead], -0.10f * wContact);
        } else {
            float sign = (s->pairSync.active && s->pairRole == 1) ? -1.0f : 1.0f;
            if (boneSpine1 >= 0) {
                pitchBone(&s->pose[boneSpine1], 0.16f * wContact);
                rollBone(&s->pose[boneSpine1], 0.18f * sign * wContact);
            }
            if (boneSpine >= 0) rollBone(&s->pose[boneSpine], 0.08f * sign * wContact);
            if (boneHead >= 0) rollBone(&s->pose[boneHead], -0.12f * sign * wContact);
        }
    }
}

/* #1050: a player who catches or hand-passes on the run keeps running. The action clips were
 * captured standing, so take the legs and hips from the run cycle, at the phase the run left
 * off, and carry the action's upper body on top. The legs point the way he is travelling, which
 * need not be the way he strikes or passes. Presentation only. */
static float yawOf(float fx, float fz);
static void turnBone(AnimState *s, int b, Vector3 pivot, Quaternion q)
{
    s->pose[b].translation = Vector3Add(pivot, Vector3RotateByQuaternion(Vector3Subtract(s->pose[b].translation, pivot), q));
    s->pose[b].rotation = QuaternionMultiply(q, s->pose[b].rotation);
}
static void keepLegsRunning(AnimState *s, float dt)
{
    int idx = (int)(s - as), clip, b, n, f0, f1;
    const GamePlayer *p;
    const Transform *A, *B;
    ModelAnimation *anim;
    Vector3 lift;
    float w, frame, a, legs = 0.0f, open = 0.0f;
    Quaternion legTurn;
    if (!anims || idx < 0 || idx >= 2 * GAME_TEAM_SIZE || bonePelvis < 0 || boneThighL < 0 || boneThighR < 0) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    if (putsShoulderIn(p) || takesInStride(s, p, idx % GAME_TEAM_SIZE == 0)) return;
    if (p->action == GAME_ACT_HANDPASS) w = 1.0f;
    else if (p->action == GAME_ACT_CATCH) w = am_smoothstep((p->action_time - 0.02f) / 0.16f);
    else if (p->action == GAME_ACT_PICKUP) w = am_smoothstep((p->action_time - 0.40f) / 0.15f);
    else if (p->action == GAME_ACT_KICK || p->action == GAME_ACT_TACKLE || p->action == GAME_ACT_HOOK || p->action == GAME_ACT_BLOCK)
        w = am_smoothstep(p->action_time / 0.12f);
    else return;
    w *= am_smoothstep((s->speed - 1.2f) / 1.6f);
    if (w > 0.001f) {
        float way = wrapAngle(yawOf(p->vel_x, p->vel_z) - s->bodyYaw);
        w *= 1.0f - am_smoothstep((fabsf(way) - 1.4f) / 0.6f);   /* striking back over the shoulder: plant and turn */
        legs = Clamp(way, -0.9f, 0.9f);
    }
    if (w <= 0.001f) return;
    if (p->action == GAME_ACT_KICK) {
        Vector3 f = Vector3RotateByQuaternion((Vector3){ 0, 0, 1 }, s->pose[bonePelvis].rotation), at = s->pose[bonePelvis].translation;
        Quaternion q;
        open = atan2f(f.x, f.z) * STRIKE_RUN_TURN;
        q = QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, -open * w);
        for (b = 0; b < MODEL_BONECOUNT(model); b++) turnBone(s, b, at, q);
        legs = Clamp(legs + open * 0.35f, -1.0f, 1.0f);
    }
    legTurn = QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, legs);
    clip = s->speed < 4.0f ? C_JOG : C_RUN;
    if (gaitLegs) s->runPhase = gaitClipTime(clip, s->gait);
    else s->runPhase += dt * locomotionRate(s, clip);
    anim = &anims[clipIdx[clip]];
    n = ANIM_FRAMES(*anim);
    if (n < 2) return;
    frame = fmodf(s->runPhase, clipLen(clip)) * ANIM_FPS;
    f0 = (int)frame;
    if (f0 < 0) f0 = 0;
    if (f0 > n - 1) f0 = n - 1;
    f1 = f0 + 1 < n ? f0 + 1 : f0;
    a = Clamp(frame - (float)f0, 0.0f, 1.0f);
    A = ANIM_POSES(*anim)[f0];
    B = ANIM_POSES(*anim)[f1];
    lift = Vector3Subtract(Vector3Lerp(s->pose[bonePelvis].translation,
                                       Vector3Lerp(A[bonePelvis].translation, B[bonePelvis].translation, a), w),
                           s->pose[bonePelvis].translation);
    for (b = 0; b < MODEL_BONECOUNT(model); b++) {
        if (b == bonePelvis || boneUnder(b, boneThighL) || boneUnder(b, boneThighR)) {
            Vector3 hip = Vector3Lerp(A[bonePelvis].translation, B[bonePelvis].translation, a);
            Vector3 at = Vector3Lerp(A[b].translation, B[b].translation, a);
            at = Vector3Add(hip, Vector3RotateByQuaternion(Vector3Subtract(at, hip), legTurn));
            s->pose[b].translation = Vector3Lerp(s->pose[b].translation, at, w);
            s->pose[b].rotation = QuaternionSlerp(s->pose[b].rotation,
                QuaternionMultiply(legTurn, QuaternionSlerp(A[b].rotation, B[b].rotation, a)), w);
        } else s->pose[b].translation = Vector3Add(s->pose[b].translation, lift);
    }
}

/* How much of the legs the running gait owns. A strike, a lift or a jump has its own legs;
 * everything else is done on the run. */
static float gaitShare(const AnimState *s, int clip)
{
    int idx = (int)(s - as);
    const GamePlayer *p;
    float w = am_smoothstep((s->speed - 0.8f) / 0.9f), way;
    if (!gaitLegs) return 0.0f;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE) return motionLocomotion(clip) ? w : 0.0f;    /* officials */
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    if (putsShoulderIn(p) || takesInStride(s, p, idx % GAME_TEAM_SIZE == 0)) return w;
    if (s->leapOn) return w;        /* leapBody() lays the jump over the run and hands back to it on landing */
    switch (p->action) {
    case GAME_ACT_NONE: return p->jump_time > 0.0f || !motionLocomotion(clip) ? 0.0f : w;
    case GAME_ACT_SOLO: case GAME_ACT_HANDPASS: return w;
    case GAME_ACT_CATCH:  return w * am_smoothstep((p->action_time - 0.02f) / 0.16f);
    case GAME_ACT_PICKUP: return w * am_smoothstep((p->action_time - 0.40f) / 0.15f);
    case GAME_ACT_KICK:     /* struck on the run; striking back over the shoulder he plants and turns */
        way = fabsf(wrapAngle(yawOf(p->vel_x, p->vel_z) - s->bodyYaw));
        return w * am_smoothstep((s->speed - 1.2f) / 1.6f) * am_smoothstep(p->action_time / 0.12f) *
               (1.0f - am_smoothstep((way - 1.4f) / 0.6f));
    default: return 0.0f;
    }
}

/* #1045: draw the legs of a running player from his speed, so a foot that is down does not slide. */
static void runGait(AnimState *s, int clip)
{
    const int thigh[2] = { boneThighL, boneThighR }, calf[2] = { boneCalfL, boneCalfR };
    const int foot[2] = { boneFootL, boneFootR }, toe[2] = { boneToeL, boneToeR };
    const float ankle = 0.085f;
    int side, b, nb = MODEL_BONECOUNT(model);
    const Transform *flat;
    ArenaGaitParams g;
    Vector3 shift, pelvis;
    float w = gaitShare(s, clip), leg;
    s->gaitWeight = w;
    if (w <= 0.001f || bonePelvis < 0 || boneThighL < 0 || boneThighR < 0 || boneCalfL < 0 || boneCalfR < 0 ||
        boneFootL < 0 || boneFootR < 0 || clipIdx[C_IDLE] < 0) { s->gaitWeight = 0.0f; return; }
    flat = clipPose(C_IDLE, 0.0f);
    leg = Vector3Distance(flat[boneThighL].translation, flat[boneCalfL].translation) +
          Vector3Distance(flat[boneCalfL].translation, flat[boneFootL].translation);
    g = arena_gait_params(s->speed, leg);

    /* hips over the root, at the height the gait asks for; the captured trunk rides on them */
    pelvis = s->pose[bonePelvis].translation;
    shift = (Vector3){ -pelvis.x * w,
                       (ankle + arena_gait_hip(&g, s->gait) * leg -
                        0.5f * (s->pose[boneThighL].translation.y + s->pose[boneThighR].translation.y)) * w,
                       -pelvis.z * w };
    for (b = 0; b < nb; b++) s->pose[b].translation = Vector3Add(s->pose[b].translation, shift);

    for (side = 0; side < 2; side++) {
        ArenaGaitFoot f = arena_gait_foot(&g, s->gait + (side ? 0.5f : 0.0f));
        Vector3 hip = s->pose[thigh[side]].translation, target, old = s->pose[foot[side]].translation;
        Quaternion turn, footWant, toeWant;
        float tuck = 0.25f + 0.35f * g.drive, reach = leg * 0.985f, distance;
        /* measured from the hips' centre, not the turning hip joint, so a planted foot stays put */
        target.x = (flat[thigh[side]].translation.x - flat[bonePelvis].translation.x) * (1.0f - tuck) + f.along * leg * s->gaitDirX;
        target.y = ankle + f.up * leg;
        target.z = f.along * leg * s->gaitDirZ;
        target = Vector3Lerp(old, target, w);
        distance = Vector3Distance(hip, target);
        if (distance > reach) target = Vector3Add(hip, Vector3Scale(Vector3Subtract(target, hip), reach / distance));
        solveArm(s->pose, thigh[side], calf[side], foot[side], -1, target,
                 (Vector3){ 0.06f * (side ? -1.0f : 1.0f), 0.10f, 1.0f }, target);
        turn = QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, f.pitch * (s->gaitDirZ >= -0.2f ? 1.0f : 0.4f));
        footWant = QuaternionNormalize(QuaternionMultiply(turn, flat[foot[side]].rotation));
        s->pose[foot[side]].rotation = QuaternionSlerp(s->pose[foot[side]].rotation, footWant, w);
        if (toe[side] >= 0 && toe[side] != foot[side]) {
            Vector3 along = Vector3Subtract(flat[toe[side]].translation, flat[foot[side]].translation);
            /* toes bend at push-off: the ball of the foot stays on the grass */
            toeWant = f.down ? flat[toe[side]].rotation :
                      QuaternionNormalize(QuaternionMultiply(turn, flat[toe[side]].rotation));
            s->pose[toe[side]].translation = Vector3Lerp(Vector3Add(s->pose[toe[side]].translation, Vector3Subtract(target, old)),
                                                         Vector3Add(target, Vector3RotateByQuaternion(along, turn)), w);
            s->pose[toe[side]].rotation = QuaternionSlerp(s->pose[toe[side]].rotation, toeWant, w);
        }
    }
}

/* Advance the cycle once a frame, drawn or not. `vx, vz` is where he is going on the pitch. */
static void advanceGait(AnimState *s, float vx, float vz, float dt)
{
    if (dt <= 0.0f) return;
    if (s->speed > 0.3f) s->gait = arena_gait_wrap(s->gait + arena_gait_params(s->speed, 0.863f).cadence * dt);
    if (vx * vx + vz * vz > 0.64f) {
        float way = wrapAngle(yawOf(vx, vz) - s->bodyYaw), a = am_smooth(0.0f, 1.0f, dt, 0.06f);
        s->gaitDirX += (sinf(way) - s->gaitDirX) * a;
        s->gaitDirZ += (cosf(way) - s->gaitDirZ) * a;
    } else if (s->gaitDirX == 0.0f && s->gaitDirZ == 0.0f) s->gaitDirZ = 1.0f;
}

/* A jump for a high ball. The rules only say when he goes up; how high and how quickly come from the ball, so that he
 * is at the top when it reaches him. Followed to the landing, whether he gets the ball or not. */
static int upWithHurley(const GamePlayer *p) { return p->leap_hurley != GAME_LEAP_HAND; }
static void advanceLeap(AnimState *s, const GamePlayer *p, float dt)
{
    if (dt <= 0.0f) return;
    if (p->jump_time > 0.0f && !s->leapOn && s->leapT == 0.0f) {
        float t, best = 1e9f, at = 0.36f, high = 2.55f, top = upWithHurley(p) ? 2.90f : 2.70f;
        for (t = 0.16f; t <= 0.56f; t += 0.02f) {
            float x = game.ball.x + game.ball.velocity_x * t - (p->x + p->vel_x * t);
            float z = game.ball.z + game.ball.velocity_z * t - (p->z + p->vel_z * t);
            float y = game.ball.height + game.ball.velocity_y * t - 0.5f * GAME_BALL_GRAVITY * t * t;
            float d = sqrtf(x * x + z * z) + fmaxf(0.0f, y - top) * 2.0f + fmaxf(0.0f, 2.2f - y);
            if (d < best) { best = d; at = t; high = y; }
        }
        s->leapPeak = at;
        s->leap = arena_leap(at, Clamp(high - (upWithHurley(p) ? 2.40f : 2.15f), 0.20f, 0.52f));
        s->leapFoot = s->gait < 0.5f ? 0 : 1;       /* off whichever foot is under him */
        s->leapOn = 1;
    }
    if (s->leapOn) {
        s->leapT += dt;
        if (s->leapT >= arena_leap_length(&s->leap) || p->off || p->action == GAME_ACT_FALL || p->action == GAME_ACT_DIVE) s->leapOn = 0;
    }
    if (!s->leapOn && p->jump_time <= 0.0f) s->leapT = 0.0f;       /* one drawn leap for one jump */
}

/* Hips and legs of the jump. The clip keeps his arms and most of his trunk; he folds a little to load and to land. */
static void leapBody(AnimState *s)
{
    const int thigh[2] = { boneThighL, boneThighR }, calf[2] = { boneCalfL, boneCalfR };
    const int foot[2] = { boneFootL, boneFootR }, toe[2] = { boneToeL, boneToeR };
    const float ankle = 0.085f;
    const Transform *flat;
    ArenaLeapPose l;
    Vector3 pelvis, chest, shift;
    Quaternion fold;
    float leg, w, fwd, dx, dz;
    int side, b, nb = MODEL_BONECOUNT(model), idx = (int)(s - as);
    if (!s->leapOn || idx < 0 || idx >= 2 * GAME_TEAM_SIZE || bonePelvis < 0 || boneSpine1 < 0 || clipIdx[C_IDLE] < 0) return;
    for (side = 0; side < 2; side++) if (thigh[side] < 0 || calf[side] < 0 || foot[side] < 0) return;
    flat = clipPose(C_IDLE, 0.0f);
    leg = Vector3Distance(flat[boneThighL].translation, flat[boneCalfL].translation) +
          Vector3Distance(flat[boneCalfL].translation, flat[boneFootL].translation);
    l = arena_leap_pose(&s->leap, s->leapT, s->speed, s->leapFoot, leg);
    w = l.weight;
    if (w <= 0.001f) return;
    fwd = am_smoothstep((s->speed - 0.8f) / 0.8f);
    dx = s->gaitDirX * fwd;
    dz = 1.0f + (s->gaitDirZ - 1.0f) * fwd;
    pelvis = s->pose[bonePelvis].translation;
    chest = Vector3Subtract(s->pose[boneSpine1].translation, pelvis);
    fold = QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, (l.lean - atan2f(chest.z, chest.y)) * 0.75f * w);
    for (b = 0; b < nb; b++) if (boneUnder(b, bonePelvis)) turnBone(s, b, pelvis, fold);
    if (boneHurley >= 0 && !boneUnder(boneHurley, bonePelvis)) turnBone(s, boneHurley, pelvis, fold);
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
        if (toe[side] >= 0 && toe[side] != foot[side]) {
            Vector3 along = Vector3Subtract(flat[toe[side]].translation, flat[foot[side]].translation);
            s->pose[toe[side]].translation = Vector3Lerp(Vector3Add(s->pose[toe[side]].translation, Vector3Subtract(target, old)),
                                                         Vector3Add(target, Vector3RotateByQuaternion(along, turn)), w);
            s->pose[toe[side]].rotation = QuaternionSlerp(s->pose[toe[side]].rotation, f->down ? flat[toe[side]].rotation :
                                                          QuaternionNormalize(QuaternionMultiply(turn, flat[toe[side]].rotation)), w);
        }
    }
    if (s->gaitWeight < 0.51f) s->gaitWeight = 0.51f;      /* the legs are settled: no clip-foot planting on top */
}

/* Shoulder to shoulder. Both lean in as they come together; the hit sends the carrier's upper body over the other way
 * while his feet catch up with him. A flick or a pull on his hurley does the same, less. */
static void leanFromContact(AnimState *s, float dt)
{
    int idx = (int)(s - as), team, pi, b, nb = MODEL_BONECOUNT(model);
    const GamePlayer *p;
    float x = 0.0f, z = 0.0f, ease, angle;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || boneSpine1 < 0) return;
    team = idx / GAME_TEAM_SIZE;
    pi = idx % GAME_TEAM_SIZE;
    p = &game.players[team][pi];
    if (game.duel_kind == GAME_DUEL_SHOULDER && game.ball_team == 1 - game.duel_team && game.ball_player >= 0) {
        const GamePlayer *def = &game.players[game.duel_team][game.duel_player], *car = &game.players[game.ball_team][game.ball_player];
        if (p == def || p == car) {
            const GamePlayer *o = p == def ? car : def;
            float dx = o->x - p->x, dz = o->z - p->z, d = fmaxf(sqrtf(dx * dx + dz * dz), 0.05f);
            float in = (p == def ? 0.28f : 0.12f) * (1.0f - am_smoothstep(game.duel_time / 0.26f));
            x += dx / d * in;
            z += dz / d * in;
        }
    }
    if (p->stumble_time > 0.0f && p->action != GAME_ACT_FALL) {
        float k = 0.36f * am_smoothstep(p->stumble_time / 0.30f);
        x += p->bump_x * k;
        z += p->bump_z * k;
    }
    {       /* into his own frame */
        float yaw = poseYaw(s, p), lx = x * cosf(yaw) - z * sinf(yaw), lz = x * sinf(yaw) + z * cosf(yaw);
        ease = 1.0f - expf(-fmaxf(dt, 0.0f) / 0.055f);
        s->leanX += (lx - s->leanX) * ease;
        s->leanZ += (lz - s->leanZ) * ease;
    }
    angle = sqrtf(s->leanX * s->leanX + s->leanZ * s->leanZ);
    if (angle < 0.004f) return;
    {
        Vector3 at = s->pose[boneSpine1].translation;
        Quaternion q = QuaternionFromAxisAngle((Vector3){ s->leanZ / angle, 0.0f, -s->leanX / angle }, angle);
        for (b = 0; b < nb; b++) if (boneUnder(b, boneSpine1)) turnBone(s, b, at, q);
        if (boneHurley >= 0 && !boneUnder(boneHurley, boneSpine1)) turnBone(s, boneHurley, at, q);
    }
}

/* How far into going for the ball he is, 0..1, and where it is from him. */
static float leapReach(const AnimState *s, const GamePlayer *p, Vector3 *local)
{
    Vector3 ball = Vector3RotateByAxisAngle(Vector3Subtract(ballDrawPos, W(p->x, 0, p->z)), (Vector3){ 0, 1, 0 }, -poseYaw(s, p));
    float far;
    *local = ball;
    if (!s->leapOn || game.ball_team >= 0 || p->jump_time <= 0.0f || boneArmUL < 0) return 0.0f;
    far = Vector3Distance(ball, s->pose[boneArmUL].translation);
    return am_smoothstep((s->leapT - 0.08f) / 0.16f) * (1.0f - am_smoothstep((far - 2.4f) / 1.8f));
}

/* Where a loose ball coming his way will meet his free hand: from his left shoulder, his own frame, and in how long.
 * `v` is how it moves past him. Returns 0 if it is not coming within reach. */
static int meetsHand(Vector3 rel, Vector3 v, float longest, float arm, Vector3 *meet, float *when)
{
    float t, best = 1e9f, at = 0.0f;
    Vector3 m;
    for (t = 0.0f; t <= longest; t += 0.01f) {
        float d = Vector3Length((Vector3){ rel.x + v.x * t, rel.y + v.y * t - 4.9f * t * t, rel.z + v.z * t });
        if (d < best) { best = d; at = t; }
        if (d < arm * 0.86f) break;         /* taken out in front of him, not against the shoulder */
    }
    m = (Vector3){ rel.x + v.x * at, rel.y + v.y * at - 4.9f * at * at, rel.z + v.z * at };
    if (m.z < 0.10f) m.z = 0.10f;           /* over his shoulder: he turns the hand to it in front */
    if (Vector3Length(m) > arm * 0.93f) m = Vector3Scale(m, arm * 0.93f / Vector3Length(m));
    *meet = m;
    *when = at;
    return best < arm + 0.55f;
}

/* Fingers up for a ball at the chest or above, down for a low one. */
static Vector3 fingersFor(Vector3 meet)
{
    return Vector3Lerp((Vector3){ -0.25f, -0.85f, 0.45f }, (Vector3){ -0.15f, 0.95f, 0.10f }, am_smoothstep((meet.y + 0.55f) / 0.35f));
}

/* The free hand goes out or up to the ball, closes on it and brings it in to the chest. */
static void catchHand(AnimState *s, float dt)
{
    int idx = (int)(s - as);
    const GamePlayer *p;
    Vector3 ball, sh, behind = { 0.0f, -0.4f, -0.9f };
    float w = 0.0f, arm;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || boneArmUL < 0 || boneArmLL < 0 || boneHandL < 0) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    sh = s->pose[boneArmUL].translation;
    arm = Vector3Distance(sh, s->pose[boneArmLL].translation) + Vector3Distance(s->pose[boneArmLL].translation, s->pose[boneHandL].translation);
    if (handOver.kind == PASS_CATCH && handOver.holder == idx && p->action == GAME_ACT_CATCH) {
        /* there to meet it, the palm to the ball, and then in to the chest with it */
        float in = cradleWeight(s);
        Vector3 at = Vector3Lerp(Vector3Add(sh, handOver.meet), cradleSpot(s), in);
        s->inPalm = gripBall(s->pose, at, Vector3Lerp(handOver.palm, TUCK_OUT, in), Vector3Lerp(fingersFor(handOver.meet), TUCK_ALONG, in),
                             Vector3Lerp((Vector3){ 0.7f, -0.35f, 0.25f }, TUCK_POLE, in), 1.0f);
        s->leapHandW = 1.0f;
        return;
    } else if (s->leapOn) {
        w = upWithHurley(p) ? 0.0f : leapReach(s, p, &ball);
        if (w > 0.0f) s->leapHand = Vector3Subtract(ball, sh);
    } else if (game.ball_team < 0 && game.pickup_team < 0 && game.ball.in_flight && p->action == GAME_ACT_NONE && !p->off && p->stumble_time <= 0.0f &&
               !(game.last_release_team == idx / GAME_TEAM_SIZE && game.last_release_player == idx % GAME_TEAM_SIZE) && !game.restart_pending) {
        /* it is on its way: the hand goes out for it in good time */
        float yaw = poseYaw(s, p), when = 0.0f;
        Vector3 up = { 0, 1, 0 }, rel = Vector3RotateByAxisAngle(Vector3Subtract(ballDrawPos, W(p->x, 0, p->z)), up, -yaw), m;
        Vector3 v = Vector3RotateByAxisAngle((Vector3){ game.ball.velocity_x - p->vel_x, game.ball.velocity_y, game.ball.velocity_z - p->vel_z }, up, -yaw);
        if (meetsHand(Vector3Subtract(rel, sh), v, 0.34f, arm, &m, &when) && rel.y + v.y * when - 4.9f * when * when > 0.45f) {
            float speed = fmaxf(Vector3Length(v), 1.0f);
            w = 1.0f - am_smoothstep((when - 0.08f) / 0.26f);
            behind = Vector3Scale(v, 1.0f / speed);
            s->leapHand = m;
        }
    }
    if ((handOver.holder == idx || p->action != GAME_ACT_NONE) && p->action != GAME_ACT_CATCH) s->leapHandW = 0.0f;      /* he has it: other hands take over */
    if (w > 0.0f) s->leapHandW = fmaxf(fminf(w, s->leapHandW + dt / 0.07f), s->leapHandW - dt / 0.12f);
    else s->leapHandW = fmaxf(s->leapHandW - dt / 0.20f, 0.0f);
    if (s->leapHandW < 0.01f) return;
    {
        Vector3 to = s->leapHand;
        float far = Vector3Length(to);
        if (far > arm * 1.05f) to = Vector3Scale(to, arm * 1.05f / far);
        gripBall(s->pose, Vector3Add(sh, to), Vector3Negate(behind), fingersFor(to), (Vector3){ 0.7f, -0.35f, 0.25f }, am_smoothstep(s->leapHandW));
    }
}

/* Out of the hand on to the hurley. The free hand carries the ball out over the bas and lets it drop on; `ball` is where it
 * is until it lands. His own frame. */
#define SOLO_LETS_GO 0.55f
static Vector3 soloHand(const AnimState *s, const GamePlayer *p, Vector3 *ball)
{
    float yaw = poseYaw(s, p), t = Clamp(p->action_time / fmaxf(game_action_contact(GAME_ACT_SOLO), 0.05f), 0.0f, 1.0f), x;
    Vector3 up = { 0, 1, 0 }, bas = Vector3RotateByAxisAngle(Vector3Subtract(hurleyFlatWorld(s, p, yaw), W(p->x, 0, p->z)), up, -yaw);
    Vector3 from = Vector3Length(s->cradleCenter) > 0.1f ? s->cradleCenter : (Vector3){ 0.10f, 1.25f, 0.24f }, over, b;
    over = Vector3Lerp(from, Vector3Add((Vector3){ 0.02f, 1.02f, 0.72f }, (Vector3){ 0, 0.22f, 0 }), 0.62f);
    if (t < SOLO_LETS_GO) b = Vector3Lerp(from, over, am_smoothstep(t / SOLO_LETS_GO));
    else {
        x = (t - SOLO_LETS_GO) / (1.0f - SOLO_LETS_GO);
        b = Vector3Lerp(over, bas, x);
        b.y += 0.20f * x * (1.0f - x);
    }
    if (ball) *ball = b;
    return t < SOLO_LETS_GO ? b : over;
}
static void soloArm(AnimState *s)
{
    int idx = (int)(s - as);
    const GamePlayer *p;
    float t, w;
    Vector3 hand;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || boneHurley < 0 || boneArmUL < 0 || boneArmLL < 0 || boneHandL < 0) return;
    p = &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE];
    if (p->action != GAME_ACT_SOLO) return;
    t = p->action_time / fmaxf(game_action_contact(GAME_ACT_SOLO), 0.05f);
    w = 1.0f - am_smoothstep((t - SOLO_LETS_GO - 0.1f) / 1.0f);
    if (w < 0.01f) return;
    hand = soloHand(s, p, NULL);
    {       /* the palm comes up under it as he carries it out */
        float open = am_smoothstep(t / 0.4f);
        gripBall(s->pose, hand, Vector3Lerp(TUCK_OUT, OPEN_OUT, open), Vector3Lerp(TUCK_ALONG, OPEN_ALONG, open), OPEN_POLE, w);
    }
}

/* Lower-hand socket on the hurley handle. The right hand sits at the top of the
 * grip; the left hand sits a palm's width down the shaft. Measured from the
 * shipping rig: handle origin to bas is 0.74 m, and a two-hand grip occupies
 * the first ~0.30 m of that shaft. */
#define HURLEY_GRIP_L_M 0.20f
#define HURLEY_GRIP_SHAFT_M 0.32f
static Vector3 hurleyShaftPoint(const AnimState *s, float along_m)
{
    Vector3 top, bas, dir;
    float len;
    if (boneHurley < 0) return boneHandR >= 0 ? s->pose[boneHandR].translation : (Vector3){ 0 };
    top = s->pose[boneHurley].translation;
    bas = hurleyBasLocal(s);
    dir = Vector3Subtract(bas, top);
    len = Vector3Length(dir);
    if (len < 1e-4f) return top;
    dir = Vector3Scale(dir, 1.0f / len);
    if (along_m < 0.0f) along_m = 0.0f;
    if (along_m > len) along_m = len;
    return Vector3Add(top, Vector3Scale(dir, along_m));
}
/* Left hand is busy with the sliotar: carrying, tossing, catching, placing a
 * solo, or taking the ball off the hurley after a lift. Those phases are
 * one-hand on the stick by the rules of the skill. Every other hurley action
 * keeps both hands on the handle. */
static int leftHandBusyWithBall(const AnimState *s, const GamePlayer *p, int team, int pi)
{
    int idx = team * GAME_TEAM_SIZE + pi;
    float tossW = 0.0f;
    if (cradleWeight(s) > 0.05f) return 1;
    if (p->action == GAME_ACT_CATCH || p->action == GAME_ACT_HANDPASS) return 1;
    if (s->leapOn && !upWithHurley(p)) return 1;
    if (s->leapHandW > 0.05f) return 1;
    /* The free hand puts the sliotar down, and then he runs on with the hurley in one hand and the ball bobbing on it. */
    if (p->action == GAME_ACT_SOLO || (game.ball_team == team && game.ball_player == pi && game.ball_on_hurley && p->action == GAME_ACT_NONE)) return 1;
    if (lifting(p) && p->action == GAME_ACT_PICKUP && liftShare(p) >= LIFT_FLICK) return 1;
    if (strikeFromHand(p->action) ||
        (p->action == GAME_ACT_FREE_KICK && p->action_time >= FREE_LIFT)) {
        Vector3 from = s->cradleCenter;
        if (Vector3Length(from) < 0.1f) from = TOSS_HAND;
        strikeToss(s, p, from, NULL, &tossW);
        if (tossW > 0.05f) return 1;
        if (p->action_time + 0.02f < game_action_contact(p->action) -
            (p->action == GAME_ACT_KICKOUT ? TOSS_AIR_PUCKOUT : TOSS_AIR))
            return 1;
    }
    if (game.ball_team == team && game.ball_player == pi && !game.ball_on_hurley &&
        p->action == GAME_ACT_NONE)
        return 1;
    if (handOver.kind == PASS_CATCH && handOver.holder == idx) return 1;
    return 0;
}
/* How much of the grip he wants: all of it in any hurley action, none while the hand has the ball or he is running
 * free, when the hurley goes in one hand as it does in a match. */
static float gripWanted(const AnimState *s, const GamePlayer *p, int team, int pi)
{
    if (p->off || p->action == GAME_ACT_FALL || p->action == GAME_ACT_DIVE || leftHandBusyWithBall(s, p, team, pi)) return 0.0f;
    if (p->action == GAME_ACT_NONE) return 1.0f - am_smoothstep((s->speed - 1.6f) / 1.8f);
    return 1.0f;
}
/* His arms are as long as they are in the clip. Cross-fading bone positions shortens them, and moving a wrist on its
 * own stretches them, which pulled the sleeve apart. Every arm solve ends here: the bones get their own length back,
 * the elbow bends neither shut nor past straight, and it goes round the chest and not into it. The right hand takes the
 * hurley along with it and the stick keeps pointing at the same spot. */
#define ARM_SHUT 46.0f              /* degrees at the elbow */
#define ARM_STRAIGHT 165.0f
#define ELBOW_CLEAR 0.185f          /* metres from the middle of the chest */
static void wholeArm(AnimState *s, int right)
{
    int upper = right ? boneArmUR : boneArmUL, lower = right ? boneArmLR : boneArmLL, hand = right ? boneHandR : boneHandL;
    const Transform *flat;
    Transform *q = s->pose;
    Vector3 upOff, loOff, S, E, W0, to, dir, side, across, elbow = { 0 }, wrist = { 0 }, chest, bas = { 0 }, shift;
    float L1, L2, d, lo, hi, best;
    int k, push, most = 12;
    if ((int)(s - as) >= 2 * GAME_TEAM_SIZE || upper < 0 || lower < 0 || hand < 0 || boneSpine1 < 0 || clipIdx[C_IDLE] < 0) return;
    flat = clipPose(C_IDLE, 0.0f);
    upOff = Vector3RotateByQuaternion(Vector3Subtract(flat[lower].translation, flat[upper].translation), QuaternionInvert(flat[upper].rotation));
    loOff = Vector3RotateByQuaternion(Vector3Subtract(flat[hand].translation, flat[lower].translation), QuaternionInvert(flat[lower].rotation));
    L1 = Vector3Length(upOff); L2 = Vector3Length(loOff);
    if (L1 < 0.04f || L2 < 0.04f) return;
    S = q[upper].translation; E = q[lower].translation; W0 = q[hand].translation;
    chest = q[boneSpine1].translation;
    lo = sqrtf(L1 * L1 + L2 * L2 - 2.0f * L1 * L2 * cosf(ARM_SHUT * DEG2RAD));
    hi = sqrtf(L1 * L1 + L2 * L2 - 2.0f * L1 * L2 * cosf(ARM_STRAIGHT * DEG2RAD));
    if (!right && s->grip <= 0.0f && !strikeFromHand(game.players[(int)(s - as) / GAME_TEAM_SIZE][(int)(s - as) % GAME_TEAM_SIZE].action)) {    /* that hand is at the ball: it stays at the ball */
        if (s->blend >= 1.0f) lo = fabsf(L1 - L2) + 0.01f;
        hi = L1 + L2 - 0.004f;
        most = 1;
    }
    else if (!right && handShape <= 0) most = 12;       /* the old stand-in is thicker in the chest */
    best = -1.0f;
    for (push = 0; push < most && best < ELBOW_CLEAR; push++) {    /* hand too near him for any elbow: hold it out in front (the thicker stand-in: out to the side) */
        float clear = 0.0f, a, h;
        Vector3 pick = E;
        to = Vector3Subtract(Vector3Add(W0, Vector3Scale(!right && handShape <= 0 ? (Vector3){ 0.02f, 0, 0 } : (Vector3){ 0, 0, 0.02f }, (float)push)), S);
        d = Vector3Length(to);
        if (d < 0.02f) continue;
        dir = Vector3Scale(to, 1.0f / d);
        d = Clamp(d, lo, hi);
        side = Vector3Subtract(E, S);
        side = Vector3Subtract(side, Vector3Scale(dir, Vector3DotProduct(side, dir)));
        if (Vector3Length(side) < 0.01f) {
            side = (Vector3){ right ? -0.7f : 0.7f, -0.7f, -0.2f };
            side = Vector3Subtract(side, Vector3Scale(dir, Vector3DotProduct(side, dir)));
        }
        side = Vector3Normalize(side);
        across = Vector3CrossProduct(dir, side);
        a = (L1 * L1 - L2 * L2 + d * d) / (2.0f * d);
        h = sqrtf(fmaxf(L1 * L1 - a * a, 0.0f));
        for (k = 0; k <= 72; k++) {         /* the least turn either way that keeps the elbow off his chest */
            float turn = (float)((k + 1) / 2) * (k & 1 ? 1.0f : -1.0f) * 5.0f * DEG2RAD, c;
            Vector3 e = Vector3Add(Vector3Add(S, Vector3Scale(dir, a)), Vector3Scale(Vector3Add(Vector3Scale(side, cosf(turn)), Vector3Scale(across, sinf(turn))), h));
            c = Vector3Distance(e, chest);
            if (c > clear) { clear = c; pick = e; }
            if (c >= ELBOW_CLEAR) break;
        }
        if (clear > best) { best = clear; elbow = pick; wrist = Vector3Add(S, Vector3Scale(dir, d)); }
    }
    if (best < 0.0f) return;
    if (right && boneHurley >= 0) bas = hurleyBasLocal(s);
    to = wrist;
    shift = Vector3Subtract(to, W0);
    aimBone(&q[upper], Vector3RotateByQuaternion(upOff, q[upper].rotation), Vector3Subtract(elbow, S));
    aimBone(&q[lower], Vector3RotateByQuaternion(loOff, q[lower].rotation), Vector3Subtract(to, elbow));
    q[lower].translation = elbow;
    q[hand].translation = to;
    if (right && boneHurley >= 0 && Vector3Length(shift) > 1e-5f) {
        Vector3 was;
        q[boneHurley].translation = Vector3Add(q[boneHurley].translation, shift);
        was = Vector3Subtract(hurleyBasLocal(s), q[boneHurley].translation);
        aimBone(&q[boneHurley], was, Vector3Subtract(bas, q[boneHurley].translation));
    }
}
/* The free hand closes on the handle below the other one: the stick lies across the palm, thumb towards the bas, and the
 * hand comes at it the way the forearm does. Where a clip already has the hand by the handle it holds it there. */
#define HURLEY_STICK_M 0.74f        /* handle to bas, as in hurleyBasLocal */
#define GRIP_ALONG 0.058f           /* wrist joint to where a stick lies across the palm */
#define GRIP_DEEP 0.030f
#define GRIP_TAKES 0.10f            /* s for the hand to go to the handle */
#define GRIP_LEAVES 0.035f         /* and to leave it */
static void holdLeftOnHurley(AnimState *s, float dt)
{
    int idx = (int)(s - as), k;
    Transform *q = s->pose;
    Vector3 top, along, at, palm, fingers, S, wrist, now, spot;
    float want, w, on, best = 1.0e9f, reach, near = 0.10f;
    Quaternion held;
    if (idx < 0 || idx >= 2 * GAME_TEAM_SIZE || boneHurley < 0 || boneArmUL < 0 || boneArmLL < 0 || boneHandL < 0) return;
    want = gripWanted(s, &game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE], idx / GAME_TEAM_SIZE, idx % GAME_TEAM_SIZE);
    if (!s->poseValid || (want <= 0.0f && game.ball_team == idx / GAME_TEAM_SIZE && game.ball_player == idx % GAME_TEAM_SIZE)) s->grip = want;      /* the ball will not wait */
    else s->grip += Clamp(want - s->grip, -dt / GRIP_LEAVES, dt / GRIP_TAKES);
    w = am_smoothstep(s->grip);
    if (w < 0.01f) return;
    if (!handShape) learnHandShape();
    if (handShape <= 0) near = 0.02f;       /* the old stand-in cannot get that far down the handle */
    S = q[boneArmUL].translation;
    now = q[boneHandL].translation;
    top = q[boneHurley].translation;
    along = Vector3Normalize(Vector3Subtract(hurleyBasLocal(s), top));
    reach = (Vector3Distance(S, q[boneArmLL].translation) + Vector3Distance(q[boneArmLL].translation, now)) * (handShape > 0 ? 0.96f : 0.86f);
    /* as near the usual place as his arm gets to, without taking the hand further than it has to go */
    at = hurleyShaftPoint(s, HURLEY_GRIP_L_M);
    for (k = 0; k <= 22; k++) {
        float m = near + 0.01f * (float)k;
        Vector3 c = hurleyShaftPoint(s, m);
        float cost = fabsf(m - (handShape > 0 ? HURLEY_GRIP_L_M : near + 0.06f)) * 0.6f + 0.4f * Vector3Distance(c, now) + 6.0f * fmaxf(Vector3Distance(c, S) - reach, 0.0f);
        if (cost < best) { best = cost; at = c; }
    }
    fingers = Vector3Normalize(Vector3Subtract(at, S));
    if (handShape > 0) fingers = Vector3Add(fingers, Vector3Scale(Vector3RotateByQuaternion(handAlong, q[boneHandL].rotation), 0.5f));
    fingers = Vector3Subtract(fingers, Vector3Scale(along, Vector3DotProduct(fingers, along)));
    on = Vector3Length(fingers);
    if (on < 0.05f) { fingers = Vector3CrossProduct(along, (Vector3){ 1, 0, 0 }); on = fmaxf(Vector3Length(fingers), 0.05f); }
    fingers = Vector3Scale(fingers, 1.0f / on);
    palm = Vector3CrossProduct(fingers, along);
    wrist = Vector3Subtract(Vector3Subtract(at, Vector3Scale(fingers, handShape > 0 ? GRIP_ALONG : 0.03f)), Vector3Scale(palm, handShape > 0 ? GRIP_DEEP : 0.02f));
    spot = hurleyBasLocal(s);
    for (k = 0; k < 6 && boneHandR >= 0; k++) {     /* out of his reach: both hands come in together, and the bas stays where it is */
        Vector3 bas = spot, pull = Vector3Subtract(S, wrist), to;
        float over = Vector3Length(pull) - reach;
        if (over < 0.004f) break;
        pull = Vector3Scale(Vector3Normalize(pull), over * w);
        top = q[boneHurley].translation;
        to = Vector3Add(top, Vector3Scale(pull, 1.5f));
        to = Vector3Add(bas, Vector3Scale(Vector3Normalize(Vector3Subtract(to, bas)), HURLEY_STICK_M));
        pull = Vector3Subtract(to, top);
        q[boneHandR].translation = Vector3Add(q[boneHandR].translation, pull);
        q[boneHurley].translation = to;
        aimBone(&q[boneHurley], along, Vector3Subtract(bas, to));
        along = Vector3Normalize(Vector3Subtract(bas, to));
        wholeArm(s, 1);
        along = Vector3Normalize(Vector3Subtract(hurleyBasLocal(s), q[boneHurley].translation));
        wrist = Vector3Add(wrist, Vector3Scale(Vector3Subtract(q[boneHurley].translation, top), 0.8f));
    }
    wrist = Vector3Lerp(now, wrist, w);
    solveArm(q, boneArmUL, boneArmLL, boneHandL, boneMidL, wrist,
             Vector3Add(Vector3Subtract(q[boneArmLL].translation, S), (Vector3){ 0.12f, -0.10f, 0.0f }), wrist);
    if (handShape > 0) {
        Vector3 turned;
        held = quatFromTo(handAlong, fingers);
        turned = Vector3RotateByQuaternion(handOut, held);
        held = QuaternionMultiply(QuaternionFromAxisAngle(fingers, atan2f(Vector3DotProduct(Vector3CrossProduct(turned, palm), fingers), Vector3DotProduct(turned, palm))), held);
        q[boneHandL].rotation = QuaternionNormalize(QuaternionSlerp(q[boneHandL].rotation, held, w));
    }
}

/* Blend and upload the pose for one character, keeping a copy for bone queries.
 * raylib 6 interpolates float frames and blends two clips in UpdateModelAnimationEx.
 * raylib 5.5 has integer frames, so the same blend is done here and uploaded as one pose. */
static int poseLodReuse = 0;
static void measureCarrierFoot(void);
static void updatePoseBlend(AnimState *s, int clip, float t, float dt)
{
    int loco = motionLocomotion(clip) || clip == C_KEEPER_IDLE || clip == C_KEEPER_READY;
    float blendTime = loco ? ((s->prevClip == C_IDLE || clip == C_IDLE) ? 0.40f : 0.24f) : 0.12f;
    int idx = (int)(s - as);
    /* From a run he took two frames to be bent over with the hurley behind his head. A move with time in hand before the
     * ball is met gets more of it to start in; it is always all there well before the contact. */
    if (!loco && idx >= 0 && idx < 2 * GAME_TEAM_SIZE)
        blendTime = Clamp(game_action_contact(game.players[idx / GAME_TEAM_SIZE][idx % GAME_TEAM_SIZE].action) * 0.42f, 0.12f, 0.24f);
    if (clip != s->clip) {
        if (s->poseValid && bonePelvis >= 0 && clipIdx[clip] >= 0) {
            Transform *dstPose = clipPose(clip, t);
            float dstY = dstPose ? dstPose[bonePelvis].translation.y : s->lastPelvisY;
            am_inertial_start(&s->hipInertialY, s->lastPelvisY, 0.0f, dstY, 0.0f);
        }
        s->prevClip = s->clip; s->prevT = s->t; s->blend = 0.0f;
        s->clip = clip;
    }
    s->t = t;
    if (poseFar) s->blend = 1.0f;
    else if (s->blend < 1.0f) s->blend = fminf(1.0f, s->blend + dt / blendTime);
}
/* Collarbones, twist, joint volume, toes and fingers follow the finished pose (shared motion engine, #830). */
static AMRig playerRig;
static const char *rigBoneName(const void *ctx, int bone) { (void)ctx; return MODEL_BONES(model)[bone].name; }
static void initPlayerRig(void)
{
    Transform bind[MAX_BONES];
    int i, nb = MODEL_BONECOUNT(model);
    for (i = 0; i < nb; i++) bind[i] = bindOf(i);
    i = am_rig_init(&playerRig, nb, (const float *)bind, (int)(sizeof(Transform)/sizeof(float)), rigBoneName, NULL);
    TraceLog(LOG_INFO, "GAME: player rig has %d joints, %d driven by the motion engine", nb, i);
}
static void driveRigHelpers(AnimState *s)
{
    static const float GRIP[5] = { 1.0f, 0.94f, 0.98f, 1.0f, 1.0f };
    AMRigDrive d;
    int k, idx = (int)(s - as), official = idx >= 2 * GAME_TEAM_SIZE;
    float hold = cradleWeight(s), run = Clamp(s->speed / 7.0f, 0.0f, 1.0f);
    float gripping = official ? 0.0f : am_smoothstep(s->grip);
    if (playerRig.count <= 0) return;
    am_rig_drive_default(&d);
    for (k = 0; k < 5; k++) {
        float rest = Lerp(d.curl[0][k], 0.42f, run);          /* running hands half close */
        d.curl[0][k] = Lerp(Lerp(rest, 0.36f, hold), GRIP[k], gripping); /* shut on the hurley, or open round the sliotar */
        d.curl[1][k] = official ? rest : GRIP[k];             /* right hand stays shut on the hurley */
    }
    am_rig_apply(&playerRig, (float *)s->pose, (int)(sizeof(Transform)/sizeof(float)), &d);
}

static void poseCharacter(AnimState *s, int clip, float t, float dt)
{
    int nb = MODEL_BONECOUNT(model);
    float w;
    updatePoseBlend(s, clip, t, dt);
    w = s->blend * s->blend * (3.0f - 2.0f * s->blend);
    double t0 = GetTime();
    Model lm = lookModel(lookOf(s));
    if (poseLodReuse && s->poseValid) {
        uploadPose(s, &lm);
        tSkin += GetTime() - t0;
        return;
    }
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
    if (s->blend < 0.999f && s->prevClip >= 0 && !poseFar) {
        advancePreviousLocomotion(s, clip, dt);
        UpdateModelAnimationEx(lm, *animFor(s->prevClip), clipFrame(s->prevClip, s->prevT),
                               *animFor(clip), clipFrame(clip, t), w);
    } else
        UpdateModelAnimation(lm, *animFor(clip), clipFrame(clip, t));
    if (gpuSkin)
        for (int i = 0; i < held; i++) {
            lm.meshes[i].animVertices = holdV[i];
            lm.meshes[i].animNormals = holdN[i];
        }
    if (model.currentPose) memcpy(s->pose, model.currentPose, sizeof(Transform) * (size_t)nb);
#else
    sampleClip(clip, t, sampleA);
    if (s->blend < 1.0f && s->prevClip >= 0) {
        advancePreviousLocomotion(s, clip, dt);
        sampleClip(s->prevClip, s->prevT, sampleB);
        for (int b = 0; b < nb; b++) {
            scratchPose[b].translation = Vector3Lerp(sampleB[b].translation, sampleA[b].translation, w);
            scratchPose[b].rotation = QuaternionSlerp(sampleB[b].rotation, sampleA[b].rotation, w);
            scratchPose[b].scale = Vector3Lerp(sampleB[b].scale, sampleA[b].scale, w);
        }
    } else {
        memcpy(scratchPose, sampleA, sizeof(Transform) * (size_t)nb);
    }
    memcpy(s->pose, scratchPose, sizeof(Transform) * (size_t)nb);
#endif
    keepLegsRunning(s, dt);
    runGait(s, clip);
    leapBody(s);
    leanFromContact(s, dt);
    if (s->gaitWeight > 0.5f) s->hipInertialY.active = 0;
    balanceTorso(s, clip);
    if (bonePelvis >= 0) {
        float targetY = s->pose[bonePelvis].translation.y;
        float smoothY = targetY;
        am_inertial_advance(&s->hipInertialY, targetY, dt, 0.08f, &smoothY);
        {
            float dy = Clamp(smoothY - targetY, -0.05f, 0.05f);
            if (fabsf(dy) > 1e-4f)
                for (int b = 0; b < nb; b++) s->pose[b].translation.y += dy;
        }
        s->lastPelvisY = s->pose[bonePelvis].translation.y;
    }
    shapeRunningTorso(s, clip, dt);
    diveAcross(s);
    alignHurleyContact(s, clip, dt);
    soloArm(s);
    catchHand(s, dt);
    cradleBall(s, clip);
    wholeArm(s, 1);
    holdLeftOnHurley(s, dt);
    {       /* putting the arm right can move the hand a few centimetres: what is in it goes too */
        Vector3 hand = boneHandL >= 0 ? s->pose[boneHandL].translation : (Vector3){ 0 }, moved;
        wholeArm(s, 0);
        moved = boneHandL >= 0 ? Vector3Subtract(s->pose[boneHandL].translation, hand) : (Vector3){ 0 };
        s->inPalm = Vector3Add(s->inPalm, moved);
        if (s->cradleValid) s->cradleCenter = Vector3Add(s->cradleCenter, moved);
    }
    lengthenStride(s);
    plantFeet(s, dt);
    weightOntoStance(s);
    coordinateTurn(s);
    watchBall(s, dt);
    followStrike(s, dt);
    driveRigHelpers(s);
    uploadPose(s, &lm);
    s->poseValid = 1;
    s->poseTime = GetTime();
    s->poseDrawSerial = worldDrawSerial;
    if ((int)(s - as) == 9) measureCarrierFoot();
    tSkin += GetTime() - t0;
    skinnedThisFrame++;
}

static float yawOf(float fx, float fz) { return (fx * fx + fz * fz < 1e-4f) ? 0.0f : atan2f(fx, fz); }

/* One foot vertex, skinned the same way the shader does, plus the CPU buffer if it was uploaded.
 * Bone origins moving do not prove this vertex moved. */
static void pickFootProbe(void)
{
    int mi, v, k, best = -1;
    float bestW = 0.2f;
    Mesh mesh;
    if (!haveModel || boneFootL < 0) return;
    /* Character 9 is the motion-test carrier. Probe his look, not look 0: CPU skinning writes only the posed look's vertex buffer. */
    mi = nParts ? lookFirst[lookOf(&as[9])] : 0;
    if (mi < 0 || mi >= model.meshCount) return;
    mesh = model.meshes[mi];
    if (!MESH_BONE_IDS(mesh) || !mesh.boneWeights || !mesh.vertices) return;
    for (v = 0; v < mesh.vertexCount; v++) {
        for (k = 0; k < 4; k++) {
            if (MESH_BONE_IDS(mesh)[v * 4 + k] == (unsigned char)boneFootL && mesh.boneWeights[v * 4 + k] > bestW) {
                bestW = mesh.boneWeights[v * 4 + k];
                best = v;
            }
        }
    }
    probeMeshI = mi;
    probeVert = best;
    TraceLog(LOG_INFO, "GAME: foot probe mesh %d vert %d weight %.2f", mi, best, bestW);
}
/* Raylib leaves SUPPORT_GPU_SKINNING off by default, so UploadMesh never puts bone
 * indices or weights in the VAO. The skin shader then reads the default attribute
 * (0,0,0,1) and the whole body is drawn with one bone: a rigid bind pose. */
static void attachBoneAttributes(Model *target)
{
    int i, n = 0;
    for (i = 0; i < target->meshCount; i++) {
        Mesh *mesh = &target->meshes[i];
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
    Vector3 p = poseBonePosition(s->pose, bone);
    if (bone < 0) return W(x, BALL_R, z);
    p = Vector3RotateByAxisAngle(p, (Vector3){ 0, 1, 0 }, yaw);
    return Vector3Add(W(x, 0, z), p);
}

static Vector3 handsMid(const AnimState *s, const GamePlayer *p);

static Vector3 hurleyBasWorld(const AnimState *s, const GamePlayer *p, float yaw)
{
    Quaternion face = QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, yaw);
    Quaternion stickRotation;
    Vector3 direction, origin;
    if (boneHurley < 0) return handsMid(s, p);
    origin = boneWorld(s, boneHurley, p->x, p->z, yaw);
    stickRotation = QuaternionMultiply(face, poseBoneRotation(s->pose, boneHurley));
    direction = Vector3RotateByQuaternion((Vector3){ -0.309017f, -0.951057f, 0.0f }, stickRotation);
    return Vector3Add(origin, Vector3Scale(direction, 0.74f));
}

/* Cast shadow for the TV distance: each limb's shadow as a rounded strip on the grass, about 150 triangles a player where the
 * full mesh is 27,000.  Overlaps are not darkened twice: the darker of grass and shadow is kept. */
static void shadowStrip(Vector3 a, Vector3 b, float ra, float rb)
{
    float ka = (a.y - 0.03f) / -sunDir.y, kb = (b.y - 0.03f) / -sunDir.y, dx, dz, len;
    Vector3 p = { a.x + sunDir.x * ka, 0.03f, a.z + sunDir.z * ka }, q = { b.x + sunDir.x * kb, 0.03f, b.z + sunDir.z * kb };
    dx = q.x - p.x; dz = q.z - p.z; len = sqrtf(dx * dx + dz * dz);
    if (len < 1e-4f) { dx = 1; dz = 0; } else { dx /= len; dz /= len; }
    rlVertex3f(p.x - dz * ra, p.y, p.z + dx * ra); rlVertex3f(p.x + dz * ra, p.y, p.z - dx * ra); rlVertex3f(q.x + dz * rb, q.y, q.z - dx * rb);
    rlVertex3f(p.x - dz * ra, p.y, p.z + dx * ra); rlVertex3f(q.x + dz * rb, q.y, q.z - dx * rb); rlVertex3f(q.x - dz * rb, q.y, q.z + dx * rb);
    for (int k = 0; k < 6; k++) {                                            /* rounded far end */
        float t0 = k * PI / 3, t1 = (k + 1) * PI / 3;
        rlVertex3f(q.x, q.y, q.z); rlVertex3f(q.x + cosf(t0) * rb, q.y, q.z + sinf(t0) * rb); rlVertex3f(q.x + cosf(t1) * rb, q.y, q.z + sinf(t1) * rb);
    }
}

static int drawLimbShadow(const AnimState *s, float x, float z, float yaw, int hurley)
{
    if (!s->poseValid || bonePelvis < 0 || boneSpine1 < 0 || boneHead < 0 || boneCalfL < 0 || boneCalfR < 0 || boneFootL < 0 || boneFootR < 0 ||
        boneArmUL < 0 || boneArmLL < 0 || boneHandL < 0 || boneArmUR < 0 || boneArmLR < 0 || boneHandR < 0) return 0;
#define AT(b) boneWorld(s, b, x, z, yaw)
    Vector3 hip = AT(bonePelvis), chest = AT(boneSpine1), head = AT(boneHead);
    Vector3 up = Vector3Scale(Vector3Normalize(Vector3Subtract(head, chest)), 0.13f);
    rlDrawRenderBatchActive();
    rlSetBlendFactors(RL_ONE, RL_ONE, RL_MIN);
    rlSetBlendMode(RL_BLEND_CUSTOM);
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlBegin(RL_TRIANGLES);
    rlColor4ub(CAST_SHADOW.r, CAST_SHADOW.g, CAST_SHADOW.b, 255);
    shadowStrip(hip, chest, 0.15f, 0.19f);
    shadowStrip(chest, Vector3Add(head, up), 0.10f, 0.125f);
    for (int side = 0; side < 2; side++) {
        Vector3 thigh = AT(side ? boneThighR : boneThighL), knee = AT(side ? boneCalfR : boneCalfL), foot = AT(side ? boneFootR : boneFootL);
        Vector3 shoulder = AT(side ? boneArmUR : boneArmUL), elbow = AT(side ? boneArmLR : boneArmLL), hand = AT(side ? boneHandR : boneHandL);
        shadowStrip(thigh, knee, 0.10f, 0.065f);
        shadowStrip(knee, foot, 0.065f, 0.055f);
        shadowStrip(foot, Vector3Add(foot, (Vector3){ sinf(yaw) * 0.14f, -0.03f, cosf(yaw) * 0.14f }), 0.05f, 0.045f);
        shadowStrip(shoulder, elbow, 0.065f, 0.05f);
        shadowStrip(elbow, hand, 0.048f, 0.05f);
    }
    if (hurley && boneHurley >= 0) {
        Vector3 bas = Vector3Add(W(x, 0, z), Vector3RotateByAxisAngle(hurleyBasLocal(s), (Vector3){ 0, 1, 0 }, yaw));
        shadowStrip(AT(boneHurley), bas, 0.018f, 0.045f);
    }
#undef AT
    rlEnd();
    rlDrawRenderBatchActive();
    rlSetBlendMode(RL_BLEND_ALPHA);
    rlEnableBackfaceCulling();
    rlEnableDepthMask();
    return 1;
}

static void drawCharacter(AnimState *s, float x, float z, float yaw, int kit, float dt, int clip, float t)
{
    int away = kit == KIT_AWAY || kit == KIT_GK_AWAY;
    if (!haveModel) {
        Color capCol = kit == KIT_HOME ? teamColours(game.home_team).primary :
                       kit == KIT_AWAY ? teamColours(game.away_team).primary : DARKGRAY;
        DrawCapsule(W(x, 0.3f, z), W(x, 1.5f, z), 0.3f, 8, 4, capCol);
        return;
    }
    Model savedModel = model;
    ModelAnimation *savedAnims = anims;
    Model *activeModel = away && haveAwayModel ? &awayModel : &homeModel;
    Color tint = away && !haveAwayModel ? (Color){ 190, 225, 255, 255 } : WHITE;
    model = *activeModel;
    anims = away && haveAwayModel ? awayAnims : homeAnims;
    Vector3 wp = W(x, 0, z);
    float dist = Vector3Distance(wp, cam.position);
    int charIdx = (int)(s - as);
    int isPlayer = charIdx >= 0 && charIdx < 2 * GAME_TEAM_SIZE;
    int isCarrier = game.ball_team >= 0 && game.ball_player >= 0 &&
                    charIdx == game.ball_team * GAME_TEAM_SIZE + game.ball_player;
    int forceLod0 = replayActive || camMode == 4 || camMode == 5;
    int lod = gaa_render_lod_for_dist(&renderCfg, dist, forceLod0);
    poseFar = (lod >= 1) || dist > (renderCfg.pose_far_dist > 0.0f ? renderCfg.pose_far_dist : 32.0f);
    poseLodReuse = (lod >= 2) && s->poseValid && !isCarrier && charIdx != 9 &&
                   ((worldDrawSerial + (unsigned)charIdx) & 1u) != 0;
    poseCharacter(s, clip, t, dt);
    poseLodReuse = 0;
    Model lm = lookModel(lookOf(s));
    int shirtNum = isPlayer ? (charIdx % GAME_TEAM_SIZE) + 1 : 0;
    int countyId = isPlayer ? ((kit == KIT_AWAY || kit == KIT_GK_AWAY) ? game.away_team : game.home_team) : -1;
    CountyColors cc = (kit == KIT_AWAY || kit == KIT_GK_AWAY) ? teamColours(game.away_team) :
                      (kit == KIT_HOME || kit == KIT_GK_HOME) ? teamColours(game.home_team) :
                      (CountyColors){ { 42, 46, 54, 255 }, { 220, 224, 232, 255 } };
    float flutter = (replayAutoAllowed && lod < 2) ? Clamp(0.18f + s->speed / 8.5f, 0.0f, 1.0f) : 0.0f;
    int pbrTier = lod >= 2 ? 0 : renderCfg.pbr_detail;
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
            int shRole = role == ROLE_KIT ? 1 : role == ROLE_BODY ? 2 : role == ROLE_HAIR ? 3 : role == ROLE_EYES ? 4 : 0;
            setCharacterShaderUniforms(shRole, pbrTier, role == ROLE_KIT ? shirtNum : 0,
                                       role == ROLE_KIT ? s->grassStain : 0.0f,
                                       role == ROLE_KIT ? flutter : 0.0f, cc.primary, cc.trim,
                                       role == ROLE_KIT ? countyId : -1);
            mat = model.materials[lm.meshMaterial[i]];
            if (role == ROLE_KIT && kits[kit].id > 0) mat.maps[MATERIAL_MAP_DIFFUSE].texture = kits[kit];
            DrawMesh(lm.meshes[i], mat, tr);
        }
        resetCharacterShaderUniforms();
    } else {
        setCharacterShaderUniforms(5, pbrTier, shirtNum, s->grassStain, flutter, cc.primary, cc.trim, countyId);
        uploadSkin(skinShader, &model);
        DrawModelEx(model, wp, (Vector3){ 0, 1, 0 }, yaw * RAD2DEG,
                    (Vector3){ 1, 1, 1 }, tint);
        resetCharacterShaderUniforms();
    }
    if (haveLit && gfxQuality > 0 && dist > 14.0f && dist <= CAST_SHADOW_DIST && drawLimbShadow(s, x, z, yaw, isPlayer)) { }
    else if (haveLit && gfxQuality > 0 && dist <= CAST_SHADOW_DIST) drawPlanarShadow(&lm, wp, yaw * RAD2DEG, dist);
    else DrawCylinder(W(x, 0.01f, z), 0.42f, 0.42f, 0.005f, 12, (Color){ 0, 0, 0, 70 });
    *activeModel = model;
    model = savedModel;
    anims = savedAnims;
}

/* ---- ball ---------------------------------------------------------------- */
static Vector3 ballDrawPos;

static float poseYaw(const AnimState *s, const GamePlayer *p)
{
    return s->yawInit ? s->bodyYaw : yawOf(p->facing_x, p->facing_z);
}
static Vector3 handsMid(const AnimState *s, const GamePlayer *p)
{
    float yaw = poseYaw(s, p);
    Vector3 l = boneWorld(s, boneHandL, p->x, p->z, yaw), r = boneWorld(s, boneHandR, p->x, p->z, yaw);
    /* Sprint tucks the ball into the right hand. The left arm is the clip's swing, so the midpoint would hang in space. */
    Vector3 m = s->speed > 5.9f ? r : Vector3Lerp(l, r, 0.5f);
    return Vector3Add(m, (Vector3){ sinf(yaw) * 0.03f, 0.015f, cosf(yaw) * 0.03f });
}

static Vector3 seatCatchBall(const AnimState *s, const GamePlayer *p, Vector3 hold, float yaw)
{
    Vector3 origin = W(p->x, 0.0f, p->z);
    Vector3 local = Vector3RotateByAxisAngle(Vector3Subtract(hold, origin), (Vector3){ 0, 1, 0 }, -yaw);
    float joints[10 * 9];
    float b[3] = { local.x, local.y, local.z };
    float palm[3], normal[3] = { 0.0f, 0.0f, 1.0f };
    int n;
    if (!s->poseValid || boneHandL < 0) return hold;
    if (boneHurley < 0 && MODEL_BONECOUNT(model) >= 52 && boneHandR >= 0) {
        n = gripCollect(s->pose, joints, 10);
        if (n > 0 && boneSpine1 >= 0) {
            Vector3 chest = s->pose[boneSpine1].translation;
            Vector3 nn = Vector3Subtract(local, chest);
            float nlen = Vector3Length(nn);
            palm[0] = (s->pose[boneHandL].translation.x + s->pose[boneHandR].translation.x) * 0.5f;
            palm[1] = (s->pose[boneHandL].translation.y + s->pose[boneHandR].translation.y) * 0.5f;
            palm[2] = (s->pose[boneHandL].translation.z + s->pose[boneHandR].translation.z) * 0.5f;
            if (nlen > 1e-4f) {
                nn = Vector3Scale(nn, 1.0f / nlen);
                normal[0] = nn.x; normal[1] = nn.y; normal[2] = nn.z;
            }
            grip_contact_place_ball(b, BALL_R, ballClear, palm, normal, joints, n * 3, 1);
            local = (Vector3){ b[0], b[1], b[2] };
            return Vector3Add(origin, Vector3RotateByAxisAngle(local, (Vector3){ 0, 1, 0 }, yaw));
        }
    }
    {
        Vector3 hand = s->pose[boneHandL].translation;
        float palmf[3] = { hand.x, hand.y, hand.z };
        b[0] = hand.x; b[1] = hand.y; b[2] = hand.z;
        grip_contact_place_ball(b, BALL_R, ballClear + 0.045f, palmf, normal, NULL, 0, 0);
        local = (Vector3){ b[0], b[1], b[2] };
        return Vector3Add(origin, Vector3RotateByAxisAngle(local, (Vector3){ 0, 1, 0 }, yaw));
    }
}
/* The middle of the bas, a hand's breadth in from its tip: where the ball rides and hops. */
static Vector3 hurleyFlatWorld(const AnimState *s, const GamePlayer *p, float yaw)
{
    Vector3 tip = hurleyBasWorld(s, p, yaw);
    if (boneHurley < 0) return tip;
    return Vector3Add(Vector3Lerp(boneWorld(s, boneHurley, p->x, p->z, yaw), tip, 0.90f), (Vector3){ 0, BALL_R + 0.012f, 0 });
}
static Vector3 carriedBall(int team, int idx)
{
    const GamePlayer *p = &game.players[team][idx];
    const AnimState *s = &as[team * GAME_TEAM_SIZE + idx];
    float yaw = poseYaw(s, p);
    Vector3 f = { sinf(yaw), 0, cosf(yaw) };
    Vector3 hands = handsMid(s, p);
    Vector3 hold = hands;
    float u;
    if (ballOnGrass(team, idx)) return W(p->x, BALL_R, p->z);
    if (p->action == GAME_ACT_CATCH && handOver.kind == PASS_CATCH && handOver.holder == team * GAME_TEAM_SIZE + idx && s->poseValid && boneArmUL >= 0) {
        /* in the palm where he met it, and then in to the chest with the hand */
        return Vector3Add(W(p->x, 0.0f, p->z), Vector3RotateByAxisAngle(s->inPalm, (Vector3){ 0, 1, 0 }, yaw));
    }
    if (s->cradleValid && (!game.ball_on_hurley || getenv("GF_GRIP_SHOT")) &&
        (p->action == GAME_ACT_NONE || p->action == GAME_ACT_CATCH)) {
        hold = Vector3Add(W(p->x, 0.0f, p->z),
                          Vector3RotateByAxisAngle(s->cradleCenter, (Vector3){ 0, 1, 0 }, yaw));
    } else if (!game.ball_on_hurley && boneHandL >= 0 && p->action == GAME_ACT_NONE && s->poseValid) {
        hold = seatCatchBall(s, p, boneWorld(s, boneHandL, p->x, p->z, yaw), yaw);
    } else if (!game.ball_on_hurley && p->action == GAME_ACT_CATCH && s->poseValid) {
        if (s->leapHandW > 0.0f && boneHandL >= 0) hold = Vector3Lerp(hold, boneWorld(s, boneHandL, p->x, p->z, yaw), am_smoothstep(s->leapHandW * 2.0f));
        hold = seatCatchBall(s, p, hold, yaw);
    }
    if (game.ball_on_hurley && !getenv("GF_GRIP_SHOT") && p->action != GAME_ACT_KICK &&
        p->action != GAME_ACT_FREE_KICK && p->action != GAME_ACT_KICKOUT &&
        p->action != GAME_ACT_GROUND_KICK && p->action != GAME_ACT_HANDPASS &&
        p->action != GAME_ACT_PICKUP && p->action != GAME_ACT_SOLO)
        return Vector3Add(hurleyFlatWorld(s, p, yaw), (Vector3){ 0, hurleyHop(s, NULL), 0 });
    switch (p->action) {
    case GAME_ACT_SOLO: {       /* out of the hand onto the hurley, then it hops */
        Vector3 bas = hurleyFlatWorld(s, p, yaw);
        float t = Clamp(p->action_time / game_action_contact(GAME_ACT_SOLO), 0.0f, 1.0f);
        if (t >= 1.0f) return Vector3Add(bas, (Vector3){ 0, hurleyHop(s, NULL), 0 });
        soloHand(s, p, &hands);
        return Vector3Add(W(p->x, 0.0f, p->z), Vector3RotateByAxisAngle(hands, (Vector3){ 0, 1, 0 }, yaw));
    }
    case GAME_ACT_KICK: case GAME_ACT_KICKOUT: {
        Vector3 origin = W(p->x, 0.0f, p->z), up = { 0, 1, 0 }, from = s->cradleCenter, ball;
        if (game.ball_on_hurley)        /* off the hurley and into the hand first */
            from = p->action_time < 0.10f ? Vector3RotateByAxisAngle(Vector3Subtract(hurleyFlatWorld(s, p, yaw), origin), up, -yaw) : TOSS_HAND;
        else if (Vector3Length(from) < 0.1f) from = TOSS_HAND;
        strikeToss(s, p, from, &ball, NULL);
        return Vector3Add(origin, Vector3RotateByAxisAngle(ball, up, yaw));
    }

    case GAME_ACT_FREE_KICK: {      /* up on the hurley, tossed off it, and struck as it drops */
        Vector3 origin = W(p->x, 0.0f, p->z), up = { 0, 1, 0 }, from, b;
        float air = game_action_contact(GAME_ACT_FREE_KICK) - FREE_LIFT, t = Clamp(p->action_time - FREE_LIFT, 0.0f, air);
        /* he is drawn standing back from the spot by his mark, and the ball with him */
        Vector3 back = Vector3Scale(Vector3RotateByAxisAngle(LIFT_MARK, up, yaw), s->markShift);
        if (lifting(p)) return Vector3Subtract(hurleyFlatWorld(s, p, yaw), (Vector3){ back.x, 0.0f, back.z });
        from = Vector3Add(liftBas(LIFT_FLICK), (Vector3){ 0, 0.06f, 0 });
        b = Vector3Lerp(from, STRIKE_MARK, t / air);
        b.y = from.y + ((STRIKE_MARK.y - from.y) / air + 0.5f * 9.81f * air) * t - 0.5f * 9.81f * t * t;
        origin.x -= back.x;
        origin.z -= back.z;
        return Vector3Add(origin, Vector3RotateByAxisAngle(b, up, yaw));
    }
    case GAME_ACT_PICKUP: {
        Vector3 ground = Vector3Add(W(p->x, BALL_R, p->z), Vector3Scale(f, 0.66f)), hand = hold;
        Vector3 lift = hurleyFlatWorld(s, p, yaw);
        float t;
        u = liftShare(p);
        if (u < LIFT_UNDER) return Vector3Lerp(ground, lift, am_smoothstep((u - LIFT_UNDER + 0.05f) / 0.05f));
        if (u < LIFT_FLICK) return lift;
        if (s->cradleValid)
            hand = Vector3Add(W(p->x, 0.0f, p->z), Vector3RotateByAxisAngle(s->cradleCenter, (Vector3){ 0, 1, 0 }, yaw));
        t = Clamp((u - LIFT_FLICK) / (LIFT_HAND - LIFT_FLICK), 0.0f, 1.0f);
        lift = Vector3Lerp(lift, hand, t);
        lift.y += 0.10f * sinf(t * PI);          /* it hangs for a moment */
        return lift;
    }
    case GAME_ACT_HANDPASS: {
        Vector3 origin = W(p->x, 0.0f, p->z), up = { 0, 1, 0 }, from = s->cradleCenter, ball;
        if (game.ball_on_hurley)
            from = Vector3RotateByAxisAngle(Vector3Subtract(hurleyFlatWorld(s, p, yaw), origin), up, -yaw);
        else if (Vector3Length(from) < 0.1f) from = (Vector3){ 0.15f, 1.0f, 0.30f };
        handpassHand(s, p, yaw, from, &ball);
        return Vector3Add(origin, Vector3RotateByAxisAngle(ball, up, yaw));
    }
    default:
        return hold;
    }
}

/* A loose ball in the air that will reach him within half a second or so: 0 no, up to 1 as it arrives. */
static float comingToHim(int team, int i, const GamePlayer *p)
{
    float x = game.ball.x - p->x, z = game.ball.z - p->z, vx = game.ball.velocity_x - p->vel_x, vz = game.ball.velocity_z - p->vel_z;
    float v2 = vx * vx + vz * vz, t, y;
    if (game.ball_team >= 0 || game.pickup_team >= 0 || !game.ball.in_flight || game.restart_pending || v2 < 9.0f || p->action != GAME_ACT_NONE ||
        (game.last_release_team == team && game.last_release_player == i)) return 0.0f;
    t = -(x * vx + z * vz) / v2;
    if (t <= 0.0f || t > 0.65f) return 0.0f;
    x += vx * t;
    z += vz * t;
    y = game.ball.height + game.ball.velocity_y * t - 0.5f * GAME_BALL_GRAVITY * t * t;
    if (x * x + z * z > 1.1f * 1.1f || y < 0.4f || y > 3.0f) return 0.0f;
    return 1.0f - am_smoothstep((t - 0.12f) / 0.53f);
}
static int hasTheBall(int team, int i)
{
    return (game.ball_team == team && game.ball_player == i) || (game.pickup_team == team && game.pickup_player == i);
}
/* How fast he can turn, radians a second. The rules turn a man to his next run the moment the ball is his; the drawn man
 * finishes the lift or the catch first, and then turns with it. */
static float turnMost(const AnimState *s, const GamePlayer *p, int team, int i)
{
    if (s->leapOn) return 3.0f;
    if (hasTheBall(team, i)) return p->action == GAME_ACT_PICKUP && liftShare(p) < LIFT_HAND ? (liftShare(p) < LIFT_ROLLS + 0.04f ? 12.0f : 1.6f) :      /* round to the ball as he goes down to it */
         p->action == GAME_ACT_CATCH && p->action_time < 0.35f ? 4.0f : 9.0f;
    return s->turnRate > 2.0f ? 4.0f : 7.5f;
}
/* Which way he faces, and how fast he gets round to it. */
static void turnBody(AnimState *s, const GamePlayer *p, int team, int i, float px, float pz, float dx, float dz, float dt)
{
    float face, err, maxw;
    face = yawOf(p->facing_x, p->facing_z);
    if (p->off && s->speed > 0.6f && (dx * dx + dz * dz) > 1e-6f) face = yawOf(dx, dz);
    if (i == 0 && s->saveW > 0.0f) face = yawOf(team == 0 ? 1.0f : -1.0f, 0.0f);
    else if (p->action == GAME_ACT_NONE && !p->off && !(game.ball_team == team && game.ball_player == i)) {
        /* Standing, he turns to the play. Drifting or jogging he half turns to it, side-stepping or going
         * backwards (the gait takes its direction from where he is going); at a run he faces his run. */
        Vector3 to = Vector3Subtract(ballDrawPos, W(px, ballDrawPos.y, pz));
        float k = 1.0f - am_smoothstep((s->speed - 1.4f) / 2.2f), off = wrapAngle(yawOf(to.x, to.z) - face), opens = comingToHim(team, i, p);
        if (fabsf(off) > 2.6f && off * s->turnSide < 0.0f) off += off < 0.0f ? 2.0f * PI : -2.0f * PI;     /* keep turning the same way */
        s->turnSide = off < 0.0f ? -1.0f : 1.0f;
        if (opens > k) face = wrapAngle(face + Clamp(off, -1.9f, 1.9f) * opens);       /* a pass on its way: he opens his body to it as he runs */
        else if (k > 0.0f && Vector3Length(to) > 1.5f) face = wrapAngle(face + off * k);
    }
    if (!s->yawInit) { s->bodyYaw = s->faceYaw = face; s->yawInit = 1; }
    {
        float dface = wrapAngle(face - s->faceYaw);
        s->signedTurnRate = dt > 0 ? dface / dt : 0;
        s->turnRate = fabsf(s->signedTurnRate);
    }
    s->faceYaw = face;
    err = wrapAngle(face - s->bodyYaw);
    maxw = turnMost(s, p, team, i) * dt;
    s->bodyYaw += Clamp(err, -maxw, maxw);
    err = wrapAngle(face - s->bodyYaw);
    if (!s->leapOn && !hasTheBall(team, i)) {        /* a man in the air cannot spin round, nor one bent over the ball */
        if (err > 0.45f) s->bodyYaw = face - 0.45f;
        if (err < -0.45f) s->bodyYaw = face + 0.45f;
    }
}
/* Before anybody is posed: has the ball changed hands? */
static void noteHandOver(float dt)
{
    int team = game.pickup_team >= 0 ? game.pickup_team : game.ball_team, pi = game.pickup_team >= 0 ? game.pickup_player : game.ball_player;
    int holder = team >= 0 && pi >= 0 ? team * GAME_TEAM_SIZE + pi : -1, act = holder >= 0 ? game.players[team][pi].action : 0;
    int fresh = holder != handOver.holder, onHurley = game.ball_on_hurley;
    Vector3 vel = { 0 };
    if (dt <= 0.0f) return;
    vel = Vector3Scale(Vector3Subtract(ballDrawPos, handOver.was), 1.0f / dt);
    handOver.was = ballDrawPos;
    handOver.t += dt;
    if (!fresh && act == handOver.action && onHurley == handOver.onHurley) return;
    handOver.holder = holder;
    handOver.action = act;
    handOver.onHurley = onHurley;
    if (holder < 0) { handOver.kind = PASS_NONE; return; }
    {
        const GamePlayer *p = &game.players[team][pi];
        AnimState *s = &as[holder];
        Vector3 away = Vector3Subtract(ballDrawPos, W(p->x, 0.0f, p->z));
        if (!s->poseValid || Vector3Length(vel) > 60.0f || away.x * away.x + away.z * away.z > 2.2f * 2.2f || away.y > 4.4f ||
            (game.restart_pending && fresh)) { handOver.kind = PASS_NONE; return; }      /* put there, or nobody was watching */
        if (!fresh && act == GAME_ACT_NONE && handOver.kind == PASS_CATCH) { handOver.kind = PASS_NONE; return; }
        handOver.t = dt;            /* this frame is part of it: the ball never stops */
        handOver.from = ballDrawPos;
        handOver.vel = (Vector3){ p->vel_x, 0.0f, p->vel_z };
        handOver.takes = 0.13f;
        handOver.kind = PASS_HAND;
        if (act == GAME_ACT_PICKUP && fresh) handOver.kind = PASS_LIFT;
        else if (act == GAME_ACT_CATCH && fresh && boneArmUL >= 0) {
            float yaw = poseYaw(s, p), arm, when;
            Vector3 up = { 0, 1, 0 }, sh = s->pose[boneArmUL].translation, v, way;
            arm = Vector3Distance(sh, s->pose[boneArmLL].translation) + Vector3Distance(s->pose[boneArmLL].translation, s->pose[boneHandL].translation);
            v = Vector3RotateByAxisAngle(Vector3Subtract(vel, handOver.vel), up, -yaw);
            meetsHand(Vector3Subtract(Vector3RotateByAxisAngle(away, up, -yaw), sh), v, 0.16f, arm, &handOver.meet, &when);
            way = Vector3Length(v) > 1.0f ? Vector3Normalize(v) : (Vector3){ 0.0f, -0.4f, -0.9f };
            if (way.z > 0.0f) way = Vector3Normalize((Vector3){ way.x, way.y, -0.4f });      /* from behind: the palm still faces out */
            handOver.palm = Vector3Negate(way);
            handOver.vel = vel;
            {       /* never faster than it was coming */
                Vector3 left = Vector3Subtract(Vector3Subtract(Vector3RotateByAxisAngle(away, up, -yaw), sh), handOver.meet);
                handOver.takes = Clamp(fmaxf(when, Vector3Length(left) / fmaxf(Vector3Length(v), 9.0f)), 0.05f, 0.18f);
            }
            handOver.kind = PASS_CATCH;
        }
    }
}
/* The ball a man has, as it is drawn: carriedBall(), reached from wherever it was. */
static Vector3 heldBall(int team, int idx)
{
    Vector3 to = carriedBall(team, idx);
    const GamePlayer *p = &game.players[team][idx];
    if (handOver.kind == PASS_NONE || handOver.holder != team * GAME_TEAM_SIZE + idx) return to;
    if (handOver.kind == PASS_LIFT && p->action == GAME_ACT_PICKUP) {      /* it lies there until the bas has it */
        float u = liftShare(p);
        Vector3 lies = { handOver.from.x, to.y, handOver.from.z };
        if (u >= LIFT_UNDER) return to;
        return Vector3Lerp(lies, to, am_smoothstep((u - LIFT_ROLLS) / (LIFT_UNDER - LIFT_ROLLS)));
    }
    if (handOver.t < handOver.takes) {
        Vector3 flies = Vector3Add(handOver.from, Vector3Scale(handOver.vel, handOver.t));
        return Vector3Lerp(flies, to, Clamp(handOver.t / handOver.takes, 0.0f, 1.0f));
    }
    return to;
}

/* Called by the rules engine on the contact frame: start the flight from the bone. */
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
            padHapticSlot(slot, PAD_HAPTIC_POINT, 1.0f); break;
        case GAME_EVENT_WIDE:
            padHapticSlot(slot, PAD_HAPTIC_MISTIMED_JUMP, 0.6f); break;
        case GAME_EVENT_BREAKING_BALL:
            padHapticSlot(slot, PAD_HAPTIC_SPILLED_CATCH, 1.0f); break;
        case GAME_EVENT_KEEPER_SAVE:
            padHapticSlot(slot, PAD_HAPTIC_SPILLED_CATCH, 0.5f); break;
        case GAME_EVENT_POST_HIT:
            padHapticSlot(slot, PAD_HAPTIC_SHOULDER, 0.5f); break;
        case GAME_EVENT_TACKLE:
            padHapticSlot(slot, PAD_HAPTIC_TACKLE, 1.0f); break;
        case GAME_EVENT_TACKLE_BEHIND:
        case GAME_EVENT_TACKLE_SHOULDER:
        case GAME_EVENT_FOUL_TACKLE:
            padHapticSlot(slot, PAD_HAPTIC_TACKLED, 1.0f); break;
        case GAME_EVENT_FREE:
        case GAME_EVENT_65M_FREE:
        case GAME_EVENT_KICKOUT:
        case GAME_EVENT_KICKOUT_SHORT:
        case GAME_EVENT_KICKOUT_TOUCHED:
        case GAME_EVENT_THROW_IN:
        case GAME_EVENT_SIDELINE:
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
    /* Mistimed swing: contest grade 3 (late) / 4 (broke). */
    if ((int)game.contest_grade != hapticLastContestGrade) {
        int g = (int)game.contest_grade;
        hapticLastContestGrade = g;
        if (g == 3 || g == 4) padHaptic(PAD_HAPTIC_MISTIMED_JUMP, 0.8f);
    }
    /* Low stamina: throttled pulse when your player is on the sliotar. */
    hapticLowStaminaTimer -= dt;
    if (hapticLowStaminaTimer <= 0.0f) {
        const GamePlayer *p = &game.players[0][game.selected_player];
        if (!fullTime && !paused && p->stamina < 0.18f && game.ball_team == 0) {
            padHaptic(PAD_HAPTIC_LOW_STAMINA, 0.8f);
            hapticLowStaminaTimer = 4.0f;
        } else {
            hapticLowStaminaTimer = 0.5f;
        }
    }
}

static void onRelease(GameState *g, int team, int idx, int action, void *user)
{
    (void)user;
    /* #826 haptics: strike rumble scaled by launch speed (0.25..1.0). */
    if (!demo && !training && action == GAME_ACT_KICK &&
        team >= 0 && team < 2 && idx >= 0 && idx < GAME_TEAM_SIZE) {
        float speed = sqrtf(g->ball.velocity_x * g->ball.velocity_x +
                            g->ball.velocity_y * g->ball.velocity_y +
                            g->ball.velocity_z * g->ball.velocity_z);
        float scale = speed / 30.0f;
        if (scale < 0.25f) scale = 0.25f;
        if (scale > 1.0f) scale = 1.0f;
        padHapticSlot((local2P && team == 1) ? 1 : 0,
                      PAD_HAPTIC_KICK_STRIKE, scale);
    }
    GamePlayer *p = &g->players[team][idx];
    AnimState *s = &as[team * GAME_TEAM_SIZE + idx];
    float yaw = poseYaw(s, p);
    Vector3 at;
    if (!haveModel) return;
    if (action == GAME_ACT_HANDPASS) {
        int h = actionFoot[GAME_ACT_HANDPASS];
        at = boneWorld(s, h >= 0 ? h : boneHandR, p->x, p->z, yaw);
    }
    else at = hurleyBasWorld(s, p, yaw);
    {
        float launch[3] = { g->ball.x - HL, fmaxf(g->ball.height, BALL_R), g->ball.z - HW };
        float contact[3] = { at.x, fmaxf(at.y, BALL_R), at.z };
        float prev[3] = { lastCarriedBall.x, lastCarriedBall.y, lastCarriedBall.z };
        double age = ballClock - lastCarriedTime;
        if (!ga_visual_start_fresh(&releaseVisual, prev,
                                   lastCarriedTeam == team && lastCarriedPlayer == idx &&
                                   poseDrawnThisFrame(s), (float)age, 0.10f, 0.16f, RELEASE_BLEND_MAX)) {
            if (poseDrawnThisFrame(s)) ga_visual_start(&releaseVisual, launch, contact, 0.16f, RELEASE_BLEND_MAX);
            else ga_visual_reset(&releaseVisual);
        }
    }
    releaseFlash = 0;
    lastReleaseAction = action;
    if (action == GAME_ACT_HANDPASS) sfxPlay(SND_HANDPASS, 0.5f);
    else { sfxPlay(SND_ASH_CRACK, 0.85f); sfxPlay(SND_KICK, 0.7f); }
    if (getenv("GF_DEBUG")) fprintf(stderr, "release t%d p%d act %d restart %d\n", team, idx, action, g->restart_type);
}

/* ---- officials --------------------------------------------------------- */
static Color cardColor(int c) { return c == GAME_CARD_YELLOW ? (Color){ 250, 215, 20, 255 } : c == GAME_CARD_RED ? (Color){ 220, 20, 30, 255 } : (Color){ 15, 15, 15, 255 }; }

static void drawOfficials(float dt)
{
    GameOfficial *r = &game.referee;
    AnimState *rs = &as[2 * GAME_TEAM_SIZE];
    float ryaw = yawOf(r->facing_x, r->facing_z);
    int clip = C_IDLE; float t = fmodf(GetTime(), clipLen(C_IDLE));
    int showingCard = r->signal == GAME_SIGNAL_CARD && game.card_time > 0.0f;
    rs->prevSpeed = rs->speed;
    rs->speed = Lerp(rs->speed, r->movement * 7.0f, 0.2f);
    rs->accel = dt > 0 ? (rs->speed - rs->prevSpeed) / dt : 0;
    {
        float face = yawOf(r->facing_x, r->facing_z), err, maxw;
        if (!rs->yawInit) { rs->bodyYaw = rs->faceYaw = face; rs->yawInit = 1; }
        rs->turnRate = dt > 0 ? fabsf(wrapAngle(face - rs->faceYaw)) / dt : 0;
        rs->faceYaw = face;
        err = wrapAngle(face - rs->bodyYaw);
        maxw = 7.5f * dt;
        rs->bodyYaw += Clamp(err, -maxw, maxw);
        ryaw = rs->bodyYaw;
    }
    advanceGait(rs, r->facing_x * rs->speed, r->facing_z * rs->speed, dt);
    if (r->signal == GAME_SIGNAL_THROW && (game.event == GAME_EVENT_THROW_IN || game.event == GAME_EVENT_KICKOUT_TOUCHED)) {
        clip = C_TOE_LIFT;                                           /* bends and rolls it in along the ground */
        t = Clamp(0.42f + (0.8f - r->signal_time) * 0.7f, 0.0f, 0.95f);
    } else if (showingCard && rs->speed < 1.0f) {
        clip = C_CATCH; t = 0.75f;                                   /* card held high */
    } else if (r->signal == GAME_SIGNAL_POINT || r->signal == GAME_SIGNAL_GOAL ||
               r->signal == GAME_SIGNAL_THROW || r->signal == GAME_SIGNAL_MARK) {
        clip = C_CATCH; t = 0.75f;                                   /* arm(s) raised */
    } else if (r->signal == GAME_SIGNAL_FREE || r->signal == GAME_SIGNAL_WIDE) {
        clip = C_HAND_PASS; t = 0.40f;                               /* arms out toward the free */
        ryaw = r->signal_dir > 0 ? PI / 2 : -PI / 2;
    } else if (rs->speed > 0.6f) {
        clip = rs->speed < 4.6f ? C_JOG : C_RUN;
        t = rs->runPhase = gaitClipTime(clip, rs->gait);
    }
    if (r->signal == GAME_SIGNAL_FREE || r->signal == GAME_SIGNAL_WIDE) {
        rs->bodyYaw = ryaw; rs->faceYaw = ryaw;
    }
    rs->lastX = r->x; rs->lastZ = r->z;
    drawCharacter(rs, r->x, r->z, ryaw, KIT_REF, dt, clip, t);
    if (showingCard && haveModel) {
        Vector3 h = boneWorld(rs, boneHandR, r->x, r->z, ryaw);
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
            (game.event == GAME_EVENT_POINT || game.event == GAME_EVENT_GOAL) &&
            ((game.event_team == 0) == (end == 1));
        Color flag = game.event == GAME_EVENT_GOAL ? GREEN : RAYWHITE;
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
    if (game.restart_type == GAME_RESTART_PENALTY && game.restart_pending) assistHand = assistKick = -1;
    if (game.has_ball) {
        /* X / SPACE: hold to charge, release to kick (power = hold time) */
        if (IsKeyPressed(KEY_SPACE) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_LEFT)) { charge = 0; chargeLow = 0; }
        if (IsKeyPressed(KEY_F)) { charge = 0; chargeLow = 1; }
        if (charge >= 0) charge = fminf(1.0f, charge + dt * 1.5f);
        if (charge >= 0 && (IsKeyReleased(KEY_SPACE) || IsKeyReleased(KEY_F) || padReleased(GAMEPAD_BUTTON_RIGHT_FACE_LEFT))) {
            if (chargeLow) in.kick_low = 1; else in.kick = 1;
            in.power = fmaxf(charge, 0.05f);
            if (assistKick >= 0 && !chargeLow) {      /* kick-pass assist: aim at the runner, power nudged to the distance */
                GamePlayer *o = &game.players[0][assistKick];
                float d = distTo(assistKick, me->x, me->z) + fminf(o->movement * 7.0f * 0.6f, 4.0f);
                float wDist = passAssistMode == 1 ? 0.50f : 0.85f;
                in.pass_target = assistKick + 1; passIntent = assistKick; passIntentT = 0;
                lockReceiver = assistKick;
                /* assisted: the distance sets most of the power, a longer hold still adds a little */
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
            if (d < 21.0f && fabsf(me->z - HW) < 12.0f && !game.restart_pending) in.kick_low = 1; else in.kick = 1;
            in.power = Clamp(d / 46.0f, 0.45f, 1.0f);
            in.curve = shotCurve;
            charge = -1;
        }
        /* R2 / L: full-power strike */
        if ((IsKeyPressed(KEY_L) || padPressed(GAMEPAD_BUTTON_RIGHT_TRIGGER_2)) && !in.kick && !in.kick_low) {
            if (game_distance_to_goal(0, me->x, me->z) < 52.0f) { aimAtGoal(me); aimedGoal = 1; }
            in.kick = 1; in.power = 1.0f; in.curve = shotCurve; charge = -1;
        }
        in.handpass = IsKeyPressed(KEY_E) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
        if (in.handpass && assistHand >= 0) { in.pass_target = assistHand + 1; passIntent = assistHand; passIntentT = 0; lockReceiver = assistHand; }
        /* the engine turns the player to the move direction before the strike:
         * make that the aim (goal / raw stick), not the smoothed run */
        if (in.kick || in.kick_low || in.handpass) {
            float ml = fmaxf(Vector2Length((Vector2){ in.move_x, in.move_z }), 0.02f);
            if (aimedGoal) { in.move_x = me->facing_x * ml; in.move_z = me->facing_z * ml; }
            else if (rawLen > 0.3f) { in.move_x = raw.x / rawLen * ml; in.move_z = raw.y / rawLen * ml; }
        }
        in.solo = IsKeyPressed(KEY_R) || IsKeyPressed(KEY_B) ||
                  padPressed(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
    } else {
        charge = -1;
        /* L2: a tap is the tackle, a hold is the jockey. B (without the ball) is the tackle too. */
        if (l2) l2Hold += dt;
        else {
            if (l2Hold > 0.0f && l2Hold < 0.18f) in.tackle = 1;
            l2Hold = 0;
        }
        in.jockey = (l2 && l2Hold >= 0.16f) || IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
        if (in.jockey) in.sprint = 0;
        in.tackle = in.tackle || IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_K) ||
                    IsKeyPressed(KEY_B) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
        in.pickup = in.pickup || IsKeyDown(KEY_E) || IsKeyDown(KEY_SPACE) || padDown(GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
        in.high_field = in.high_field || IsKeyPressed(KEY_J) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_LEFT);
        if (game.ball_team < 0 && !game.restart_pending) {
            if (IsKeyPressed(KEY_G) || IsKeyPressed(KEY_L) || padPressed(GAMEPAD_BUTTON_RIGHT_TRIGGER_2) ||
                ((IsKeyPressed(KEY_SPACE) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_LEFT)) &&
                 game.ball.in_flight && game.ball.height >= 0.55f)) {
                in.kick = 1;
                in.power = 0.85f;
            } else if (IsKeyPressed(KEY_F)) {
                in.kick_low = 1;
                in.power = 0.90f;
            }
            if (in.kick || in.kick_low) in.pickup = 0;
        }
        in.special = 0;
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
        in.solo = IsKeyPressed(KEY_APOSTROPHE) || padSlotPressed(1, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
    } else {
        p2Charge = -1.0f;
        if (l2) p2L2Hold += dt;
        else { if (p2L2Hold > 0.0f && p2L2Hold < 0.18f) in.tackle = 1; p2L2Hold = 0.0f; }
        in.jockey = (l2 && p2L2Hold >= 0.16f) || IsKeyDown(KEY_RIGHT_CONTROL);
        if (in.jockey) in.sprint = 0;
        in.tackle = in.tackle || IsKeyPressed(KEY_SLASH) || IsKeyPressed(KEY_APOSTROPHE) ||
                    padSlotPressed(1, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
        in.pickup = IsKeyDown(KEY_COMMA) || IsKeyDown(KEY_SLASH) || padSlotDown(1, GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
        in.high_field = IsKeyPressed(KEY_SEMICOLON) || padSlotPressed(1, GAMEPAD_BUTTON_RIGHT_FACE_LEFT);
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
    /* Fixed broadcast orientation (+X = right on screen, +Z = down on screen) so lockstep hashes never diverge from camera angle */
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

static void unpackOnlineMask(uint16_t bits, GameInput *outIn, int *outSwitch)
{
    memset(outIn, 0, sizeof *outIn);
    int kickLong = 0;
    gaa_net_unpack_fields(bits, &outIn->move_x, &outIn->move_z, &outIn->power,
                          &outIn->sprint, &outIn->handpass, &outIn->kick, &outIn->kick_low,
                          &kickLong, &outIn->solo, &outIn->pickup, &outIn->tackle,
                          &outIn->jockey, outSwitch, &outIn->high_field, &outIn->special);
    if (kickLong) outIn->kick = 1;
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

/* ---- camera ---------------------------------------------------------------- */
static Vector3 camFocus;
static int camOverride = 0;       /* 1 wide stadium orbit, 2 referee/card close-up */
static int camHardSnap = 0;       /* motion test: jump the camera instead of flying through the stand */
static int camSide = 0;            /* motion test: side-on, so the feet can be judged against the lines */
static float camOverrideT = 0;

/* ---- broadcast director (#705) -----------------------------------------------
 * Television cuts on the event, not on the clock: a goal from behind the posts, a
 * card beside the referee, a high catch tight on the player who won it. The decision
 * table lives in shared/sports_core/broadcast_director.c with its own tests; this is
 * the camera and the wiring. See shared/sports_core/BROADCAST.md. */
static BcDirector director;
static int directorOn;            /* F8; on by default for a demo match */
static int directorLock;          /* a capture script owns the camera */
static BcShot directorShot = BC_SHOT_PLAY;
static Vector3 ballDrawnPos(void);   /* defined just above updateCamera */

static int directorAllowCut(void)
{
    return directorOn && !training && !replayActive && !onlineActive && !directorLock;
}

static BcEventKind directorKind(GameEvent ev)
{
    switch (ev) {
    case GAME_EVENT_GOAL:            return BC_EVENT_GOAL;
    case GAME_EVENT_POINT:           return BC_EVENT_SCORE;
    case GAME_EVENT_WIDE:
    case GAME_EVENT_POST_HIT:        return BC_EVENT_WIDE;
    case GAME_EVENT_KEEPER_SAVE:
    case GAME_EVENT_PENALTY_SAVED:
    case GAME_EVENT_BLOCK_DOWN:      return BC_EVENT_SAVE;
    case GAME_EVENT_YELLOW_CARD:
    case GAME_EVENT_BLACK_CARD:
    case GAME_EVENT_RED_CARD:
    case GAME_EVENT_SECOND_YELLOW:
    case GAME_EVENT_BLACK_PENALTY:   return BC_EVENT_CARD;
    case GAME_EVENT_FREE:
    case GAME_EVENT_KICKOUT:
    case GAME_EVENT_SIDELINE:
    case GAME_EVENT_65M_FREE:
    case GAME_EVENT_PENALTY:
    case GAME_EVENT_THROW_IN:
    case GAME_EVENT_SQUARE_BALL:
    case GAME_EVENT_TACKLE_BEHIND:
    case GAME_EVENT_TACKLE_SHOULDER:
    case GAME_EVENT_ADVANTAGE_CALLBACK:
    case GAME_EVENT_DISSENT:         return BC_EVENT_SET_PIECE;
    case GAME_EVENT_HIGH_FIELD:
    case GAME_EVENT_HOOK:
    case GAME_EVENT_AIR_BAT:
    case GAME_EVENT_BREAKING_BALL:
    case GAME_EVENT_GROUND_PULL:     return BC_EVENT_CONTEST;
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

/* ---- lower-thirds (#705) ------------------------------------------------------
 * A broadcast names people. The envelope and the text buffers are in
 * shared/sports_core/lower_third.c with their own tests; this decides whose name and
 * what the card says, and draws it. */
static LtCard lowerThird;

/* ---- set-piece presentation (#705) ---------------------------------------------
 * The caption names the restart and the taker for as long as the game's own restart
 * delay lasts, and leaves when the ball is struck. It reads the sim; it never gates it:
 * `sp_end` is called from the simulator's state, not the other way round. */
static SpCeremony setPiece;
static int lastRestartType = GAME_RESTART_NONE;

static SpKind spKindForRestart(int type)
{
    switch (type) {
    case GAME_RESTART_KICKOUT:  return SP_PUCK_OUT;
    case GAME_RESTART_FREE:     return SP_FREE;
    case GAME_RESTART_SIDELINE: return SP_SIDELINE;
    case GAME_RESTART_65M:      return SP_65;
    case GAME_RESTART_PENALTY:  return SP_PENALTY;
    case GAME_RESTART_THROW_IN: return SP_THROW_IN;
    default:                    return SP_NONE;
    }
}

/* ---- half-time and full-time sequences (#705) -----------------------------------
 * The schedule (in, hold, out; when each line arrives) and the sentences are in
 * shared/sports_core/period_break.c with their own tests. This fills the snapshot from
 * the match and draws what the schedule says is due. */
static PbSequence periodSeq;

static void periodSnapshot(PbSnapshot *s)
{
    memset(s, 0, sizeof *s);
    snprintf(s->home_name, sizeof s->home_name, "%s", teamLabel(game.home_team));
    snprintf(s->away_name, sizeof s->away_name, "%s", teamLabel(game.away_team));
    s->home_goals = game.team_goals[0]; s->home_points = game.team_points[0];
    s->away_goals = game.team_goals[1]; s->away_points = game.team_points[1];
    for (int k = 0; k < 3; ++k) {
        s->home_cards[k] = game.cards_given[0][k];
        s->away_cards[k] = game.cards_given[1][k];
    }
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

static void setPieceWatch(void)
{
    int type = game.restart_pending ? game.restart_type : GAME_RESTART_NONE;
    if (type != lastRestartType) {
        lastRestartType = type;
        if (type == GAME_RESTART_NONE) {
            sp_end(&setPiece);          /* struck, or the referee waved it on */
        } else {
            int walking = game.ball_team < 0 && game.restart_walk_team >= 0;     /* named while he runs to it */
            int team = walking ? game.restart_walk_team : game.ball_team >= 0 ? game.ball_team : game.event_team;
            int player = walking ? game.restart_walk_player : game.ball_player;
            char taker[SP_TAKER_MAX];
            if (team >= 0 && team < 2 && player >= 0 && player < GAME_TEAM_SIZE)
                snprintf(taker, sizeof taker, "#%d %s", player + 1, sideSurname(team, player));
            else
                taker[0] = '\0';
            sp_begin(&setPiece, spKindForRestart(type), team, taker);
            TraceLog(LOG_INFO, "SETPIECE kind=%s team=%d taker=\"%s\" hold=%.1f",
                     sp_name(setPiece.kind), team, taker, setPiece.hold);
        }
    }
    sp_update(&setPiece, (float)1.0 / 60.0);
}

static void lowerThirdEvent(GameEvent ev)
{
    int team = -1, player = -1;
    const char *what = NULL;
    switch (ev) {
    case GAME_EVENT_GOAL:             team = game.last_release_team >= 0 ? game.last_release_team : game.event_team;      /* who struck it, not who has it now */
                                     player = game.last_release_team >= 0 ? game.last_release_player : -1; what = "GOAL"; break;
    case GAME_EVENT_POINT:            team = game.last_release_team >= 0 ? game.last_release_team : game.event_team;      /* who struck it, not who has it now */
                                     player = game.last_release_team >= 0 ? game.last_release_player : -1; what = "POINT"; break;
    case GAME_EVENT_YELLOW_CARD:     team = game.card_team; player = game.card_player; what = "YELLOW CARD"; break;
    case GAME_EVENT_BLACK_CARD:      team = game.card_team; player = game.card_player; what = "BLACK CARD - SIN BIN"; break;
    case GAME_EVENT_RED_CARD:        team = game.card_team; player = game.card_player; what = "RED CARD"; break;
    case GAME_EVENT_SECOND_YELLOW:   team = game.card_team; player = game.card_player; what = "SECOND YELLOW - OFF"; break;
    case GAME_EVENT_SUBSTITUTION:    team = game.event_team; player = game.ball_player; what = "SUBSTITUTION"; break;
    default: return;
    }
    if (team < 0 || team > 1) return;
    char title[LT_TITLE_MAX], subtitle[LT_SUBTITLE_MAX], footer[LT_FOOTER_MAX];
    if (player >= 0 && player < GAME_TEAM_SIZE)
        snprintf(title, sizeof title, "#%d %s", player + 1, sideSurname(team, player));
    else
        snprintf(title, sizeof title, "%s", teamLabel(sideCounty(team)));
    snprintf(subtitle, sizeof subtitle, "%s  -  %s", what, teamLabel(sideCounty(team)));
    snprintf(footer, sizeof footer, "%d-%02d (%d)", game.team_goals[team], game.team_points[team],
             game.team_goals[team] * 3 + game.team_points[team]);
    int accent = team;
    lt_show(&lowerThird, LT_KIND_EVENT, title, subtitle, footer, accent);
    TraceLog(LOG_INFO, "LOWER title=\"%s\" sub=\"%s\" shown=%u", title, subtitle, lowerThird.shown);
}

static void directorReset(void)
{
    bc_director_init(&director);
    directorShot = BC_SHOT_PLAY;
}

/* What the director wants on screen, placed as a camera. Returns 1 when it took the
 * picture; 0 means the game's own camera has it. A cut does not ease in - it cuts. */
static int directorCamera(Vector3 *pos, Vector3 *target, float *fovy)
{
    if (directorShot == BC_SHOT_PLAY) return 0;
    Vector3 b = ballDrawnPos();
    *fovy = 40.0f;
    switch (directorShot) {
    case BC_SHOT_WIDE:
        /* High and side-on: the shape of the passage, not the ball. */
        *pos = (Vector3){ b.x * 0.55f, 13.0f, b.z + 22.0f };
        *target = (Vector3){ b.x, 1.2f, b.z };
        *fovy = 46.0f;
        return 1;
    case BC_SHOT_CLOSE: {
        /* Tight on whoever won it. Framing the ball is a shot of grass - it is 73 mm -
           which is exactly what the first run photographed. So: the nearest player to
           the ball, and the ball only when nobody is within twenty metres, because a
           camera that invents a subject is worse than one that admits there is none. */
        GamePlayer *nearest = NULL;
        float best = 20.0f * 20.0f;
        for (int t = 0; t < 2; ++t)
            for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
                GamePlayer *p = &game.players[t][i];
                float dx = p->x - b.x, dz = p->z - b.z;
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
        /* The low reverse: standing just behind the goal line at 1.6 m, looking up the
           pitch at the play. Deliberately *not* the goal - the goal is behind this
           camera - because a shot and a save are read from how the players are standing
           and how low the ball is, not from the posts. Seven and a half metres off the
           line: at three, the near post filled a third of the frame as a red slab. */
        float s = b.x >= 0.0f ? 1.0f : -1.0f;
        *pos = (Vector3){ s * (HL + 1.5f), 1.9f, b.z + 7.5f };
        *target = (Vector3){ b.x, 1.0f, b.z };
        *fovy = 40.0f;
        return 1;
    }
    case BC_SHOT_BEHIND_GOAL: {
        /* Behind the posts, looking through the goal at the ball. Six metres back and
           4.2 up: the 6.5 m mouth subtends 28 degrees at that range, so a 48 degree lens
           holds it with the posts inside the frame. The earlier 10 m placement was
           inside the end stand - its front edge is exactly HL + 10 - which is why the
           frame was a wall of terraces. */
        float s = b.x >= 0.0f ? 1.0f : -1.0f;
        *pos = (Vector3){ s * (HL + 6.0f), 4.2f, b.z * 0.3f };
        *target = (Vector3){ b.x, 1.0f, b.z };
        *fovy = 48.0f;
        return 1;
    }
    case BC_SHOT_REFEREE: {
        /* Beside the referee, on the player they are talking to. The first attempt was
           eight metres away and the figures were twenty pixels tall. */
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
/* #704: --shot-ball photographs the sliotar itself. The ball is 73 mm, so at any
   distance the game is normally seen from it is nine pixels: a close range shot is the
   only way to look at the seam a reviewer can actually judge. Capture-only. */
static int ballShot;              /* 1 while --shot-ball is running */
static const char *ballShotDir;   /* where the PNGs go */
static float ballShotRoll;        /* seam angle for the current shot */
static int techniqueShot;         /* 1 while --shot-technique is running */
static const char *techniqueShotDir;
static float techniqueCamYaw;
static float techniqueFocusX, techniqueFocusZ;
static int techniqueFocusValid;
static char techniquePendingShot[128];
static void interpBallPos(float *ox, float *oh, float *oz);   /* defined below */
/* Where the ball is *drawn*, which is not always where the match state says it is: the
   renderer interpolates between ticks and then applies the release visual offset. */
static Vector3 ballDrawnPos(void)
{
    float bx, bh, bz;
    interpBallPos(&bx, &bh, &bz);
    return W(bx, fmaxf(bh, BALL_R), bz);
}
/* ---- #1033 spectator context camera (AI-vs-AI demo only) ------------------- */
static TcsCamState specCam;
static int specCamPref = TCS_PREF_AUTO;   /* auto/broadcast/tactical/close action (C key) */
static TcsCard specCard;                    /* #695 lower-third score card */
static char specScorer[24];                 /* and the man who struck it */
static int specPrevGoals[2], specPrevPoints[2];
static int specCardReady;

static void updateSpectatorCamera(float dt)
{
    /* #695: raise/step the lower-third score card from sim score data. */
    if (!specCardReady) {
        tcs_card_init(&specCard);
        specPrevGoals[0] = game.team_goals[0]; specPrevGoals[1] = game.team_goals[1];
        specPrevPoints[0] = game.team_points[0]; specPrevPoints[1] = game.team_points[1];
        specCardReady = 1;
    } else {
        if (tcs_card_on_scores(&specCard, specPrevGoals, specPrevPoints,
                           game.team_goals, game.team_points,
                           teamLabel(game.home_team), teamLabel(game.away_team)))
            snprintf(specScorer, sizeof specScorer, "%s", specCard.team == game.last_release_team ? sideSurname(specCard.team, game.last_release_player) : "");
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
}

static void updateCamera(float dt)
{
    Vector3 b = W(game.ball.x, 0, game.ball.z);
    if (techniqueShot) {
        /* Keep the whole hurler in frame: head, both hands, hurley, feet and
         * the sliotar. The striking face and the tossed ball sit on his right
         * (-X in his frame). Filming from his left put the body between the
         * camera and the contact. Stay on him after the strike: chasing the
         * released sliotar pulled the camera off the follow-through.
         * View 0 is his right, 90 is in front of his facing, 40 is three-quarter. */
        float px = techniqueFocusValid ? techniqueFocusX : game.players[0][9].x;
        float pz = techniqueFocusValid ? techniqueFocusZ : game.players[0][9].z;
        float yaw = yawOf(game.players[0][9].facing_x, game.players[0][9].facing_z);
        float bx = ballDrawPos.x + HL, bz = ballDrawPos.z + HW;
        float fx = px, fz = pz;
        float fy = 0.88f, dist = 2.85f;
        float bdx = bx - px, bdz = bz - pz;
        Vector3 local;
        if (bdx * bdx + bdz * bdz < 2.4f * 2.4f) {
            fx = 0.62f * px + 0.38f * bx;
            fz = 0.62f * pz + 0.38f * bz;
        }
        /* Ground strike and lift keep the sliotar on the grass. A chest-high
         * look put that ball under the bottom of the frame. */
        if (game.players[0][9].action == GAME_ACT_GROUND_KICK ||
            game.players[0][9].action == GAME_ACT_PICKUP) {
            fy = 0.50f;
            dist = 3.25f;
        }
        if (game.duel_kind != GAME_DUEL_NONE) {
            /* Film the contest from the open side of the two hurlers. A camera
             * on the defender's right sat behind the striker and hid the hurleys. */
            float dx = game.players[1][9].x - game.players[0][9].x;
            float dz = game.players[1][9].z - game.players[0][9].z;
            float len = sqrtf(dx * dx + dz * dz);
            float sx, sz;
            Vector3 focus;
            fx = 0.50f * (game.players[0][9].x + game.players[1][9].x);
            fz = 0.50f * (game.players[0][9].z + game.players[1][9].z);
            fy = 0.58f;
            dist = 3.40f;
            if (len < 0.05f) { dx = 1.0f; dz = 0.0f; len = 1.0f; }
            dx /= len; dz /= len;
            sx = -dz; sz = dx;
            focus = W(fx, fy, fz);
            if (techniqueCamYaw > 80.0f)
                cam.position = Vector3Add(focus, (Vector3){ dx * dist, 0.42f, dz * dist });
            else if (techniqueCamYaw > 1.0f)
                cam.position = Vector3Add(focus, (Vector3){ (sx * 0.72f + dx * 0.70f) * dist, 0.42f,
                                                            (sz * 0.72f + dz * 0.70f) * dist });
            else
                cam.position = Vector3Add(focus, (Vector3){ sx * dist, 0.42f, sz * dist });
            cam.target = focus;
            cam.fovy = 38.0f;
            return;
        }
        local = (Vector3){ -dist, 0.38f, 0.0f };
        {
            Vector3 focus = W(fx, fy, fz);
            if (techniqueCamYaw > 80.0f) local = (Vector3){ 0.0f, 0.38f, dist };
            else if (techniqueCamYaw > 1.0f)
                local = (Vector3){ -dist * sinf(40.0f * DEG2RAD), 0.38f, dist * cosf(40.0f * DEG2RAD) };
            cam.position = Vector3Add(focus, Vector3RotateByAxisAngle(local, (Vector3){ 0, 1, 0 }, yaw));
            cam.target = focus;
        }
        cam.fovy = (game.players[0][9].action == GAME_ACT_GROUND_KICK ||
                    game.players[0][9].action == GAME_ACT_PICKUP) ? 40.0f : 36.0f;
        return;
    }
    if (ballShot) {
        /* 0.36 m out, a 24 degree lens: the 73 mm ball fills about 45% of the frame height,
           so the 5.2 mm seam is roughly 23 px of a 720-line shot - the whole reason this
           mode exists (#704). Slightly above the ball's centre, on the pitch, so the seam
           reads as a band and the grass gives the silhouette an edge to sit on.

           The aim point is the drawn position, not game.ball: the first attempt framed the
           spot the ball had been *put*, and photographed an empty patch of grass 1.1 m
           above the ball that gravity had already dropped. */
        Vector3 c = ballDrawnPos();
        float a = 0.9f + ballShotRoll * 0.25f;
        cam.position = (Vector3){ c.x + sinf(a) * 0.34f, c.y + 0.12f, c.z + cosf(a) * 0.34f };
        cam.target = c;
        cam.fovy = 24.0f;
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
    if (camHands && game.ball_team >= 0 && game.ball_player >= 0) {
        GamePlayer *c = &game.players[game.ball_team][game.ball_player];
        float yaw = yawOf(c->facing_x, c->facing_z);
        Vector3 f = { sinf(yaw), 0, cosf(yaw) }, right = { f.z, 0, -f.x };
        Vector3 chest = W(c->x, 0.98f, c->z);
        cam.position = Vector3Add(chest, Vector3Add(Vector3Scale(right, 1.35f), Vector3Scale(f, 1.15f)));
        cam.position.y += 0.05f;
        cam.target = Vector3Add(chest, Vector3Scale(f, 0.12f));
        cam.fovy = 36;
        return;
    }
    if (replayActive) {
        Vector3 bt = W(game.ball.x, fmaxf(0.8f, game.ball.height * 0.55f), game.ball.z);
        int cut = replayState.angle;
        Vector3 rp;
        float fovy = 34.0f;
        if (cut == 0) {
            float sx = bt.x >= 0.0f ? 1.0f : -1.0f;
            rp = (Vector3){ sx * (HL + 7.5f), 2.8f, bt.z * 0.35f + 5.5f };
            fovy = 38.0f;
        } else if (cut == 1) {
            float ang = 0.45f + replayClock * 0.45f;
            rp = (Vector3){ bt.x + sinf(ang) * 10.5f, 4.4f, bt.z + cosf(ang) * 10.5f };
            fovy = 30.0f;
        } else {
            rp = (Vector3){ bt.x * 0.85f, 16.0f, bt.z - 22.0f };
            fovy = 36.0f;
        }
        /* A change of angle is a cut, not a pan: ease inside an angle, jump between
           them. The old code lerped both, so every angle change was a fifty-metre
           swing through the stands. */
        static int lastAngle = -1;
        float snap = (cut != lastAngle) ? 1.0f : fminf(1.0f, dt * 8.0f);
        lastAngle = cut;
        cam.position = Vector3Lerp(cam.position, rp, snap);
        cam.target = Vector3Lerp(cam.target, bt, fminf(1.0f, dt * 10.0f));
        cam.fovy = fovy;
        return;
    }
    if (spectatorMatchMode()) {
        updateSpectatorCamera(dt);
        return;
    }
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
            float gameSecs = gaa_sin_bin_match_seconds(gaa_profile_hurling(), p->sin_bin);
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
        "PAD", "A  hand-pass | no ball: hurley lift", "B  balance sliotar on hurley", "X  strike - hold for power", "    no ball: jump / high catch",
        "Y  shoot at the posts", "R2 power strike", "L2 hold jockey, tap tackle", "B no ball: tackle", "Tackle = block / shoulder / hook", "L1 switch   R1 sprint",
        "R stick camera, R3 reset", "Start pause   Back this screen", "D-pad cameras / menus" };
    for (int i = 0; i < 14; i++) DrawText(padLines[i], x + 490, y + 110 + i * 19, i == 0 ? 18 : 15, i == 0 ? GOLD : RAYWHITE);
    const char *keys[] = {
        "KEYBOARD", "WASD / arrows  move", "Shift  sprint", "Space  strike / tackle", "F  low / ground strike", "G  shoot at goal",
        "L  power strike", "E  hand-pass / hurley lift", "R / B  balance on hurley", "J  jump to field", "Ctrl  jockey", "Q / Tab  switch player",
        "C, 1-6  cameras", "Z / X, V  orbit, reset", "Hold in hand for 4 steps, then play or balance", "P  pause   F2 quality", "F3  FPS / profiler" };
    for (int i = 0; i < 17; i++) DrawText(keys[i], x + 760, y + 110 + i * 19, i == 0 ? 18 : 15, i == 0 ? GOLD : RAYWHITE);
    DrawText("Press F1 / Back / Esc to close", x + w - 300, y + h - 26, 16, GRAY);
}

static void drawSetPiece(int sw, int sh)
{
    (void)sh;
    /* A break sequence owns the screen: a restart caption printed across the half-time
       panel is the kind of thing that reads as a bug rather than as a broadcast. */
    if (pb_active(&periodSeq) || !sp_active(&setPiece)) return;
    float a = Clamp(sp_alpha(&setPiece), 0.0f, 1.0f);
    const char *title = sp_title(setPiece.kind);
    Color accent = setPiece.team == game.away_team ? teamColours(game.away_team).primary :
                   setPiece.team == game.home_team ? teamColours(game.home_team).primary :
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
            Color bar = i == 1 ? teamColours(game.home_team).primary : teamColours(game.away_team).primary;
            DrawRectangle(x + 22, y + ys[i], 10, sizes[i], Fade(bar, la));
        }
        DrawText(line, x + (i <= 2 ? 40 : 22), y + ys[i], sizes[i], Fade(col, la));
    }
}

static void drawLowerThird(int sw, int sh)
{
    (void)sw;
    if (pb_active(&periodSeq) || !lt_visible(&lowerThird)) return;
    float e = Clamp(lt_envelope(&lowerThird), 0.0f, 1.0f);
    float slide = 1.0f - (1.0f - e) * (1.0f - e);          /* ease out of the slide */
    const int w = 470, h = 84;
    int x = (int)Lerp(-(float)w - 24.0f, 24.0f, slide);
    int y = sh - h - 96;
    Color accent = lowerThird.accent == 1 ? teamColours(game.away_team).primary :
                   lowerThird.accent == 0 ? teamColours(game.home_team).primary :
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
static void drawTrainingHUD(int sw, int sh);

/* ---- #1033 spectator HUD + compact hurling map (human variant keeps rings) - */
static void drawSpecMapRect(float rx, float ry, float rw, float rh, int side, int smallRect, Color col)
{
    float x0, x1, z0, z1, ax, ay, bx2, by2;
    if (smallRect) tm_small_rect_bounds(side, &x0, &x1, &z0, &z1);
    else tm_large_rect_bounds(side, &x0, &x1, &z0, &z1);
    tm_point(x0, z0, rx, ry, rw, rh, &ax, &ay);
    tm_point(x1, z1, rx, ry, rw, rh, &bx2, &by2);
    DrawRectangleLines((int)ax, (int)ay, (int)(bx2 - ax), (int)(by2 - ay), col);
}

/* spectator=1: minimal broadcast map (no human rings, no key hints).
 * spectator=0: human map with selected-player + pass-assist target rings. */
static void drawSpectatorMap(int sw, int sh, int spectator)
{
    TmMapModel m;
    float rx, ry, rw, rh;
    int i, side;
    Color lineCol = { 235, 245, 235, 110 };
    tm_default_rect((float)sw, (float)sh, &rx, &ry, &rw, &rh);
    tm_build_model(&game, rx, ry, rw, rh, spectator,
                   spectator ? -1 : game.selected_player,
                   spectator ? -1 : assistHand, &m);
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
    {
        int team;
        for (team = 0; team < 2; team++) {
            float ax, ay;
            int dir;
            Color col = team == 0 ? teamColours(game.home_team).primary
                                  : teamColours(game.away_team).primary;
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
            DrawCircle((int)d->sx, (int)d->sy, 3.0f, teamColours(game.home_team).primary);
        } else {
            DrawTriangle((Vector2){ d->sx, d->sy - 4.0f }, (Vector2){ d->sx - 3.5f, d->sy + 3.0f },
                         (Vector2){ d->sx + 3.5f, d->sy + 3.0f }, teamColours(game.away_team).primary);
        }
    }
    if (m.carrierDotIdx >= 0) {
        const TmPlayerDot *d = &m.players[m.carrierDotIdx];
        DrawCircleLines((int)d->sx, (int)d->sy, 5.5f, RAYWHITE);
    }
    if (!spectator && m.humanSelectedDotIdx >= 0) {
        const TmPlayerDot *d = &m.players[m.humanSelectedDotIdx];
        DrawCircleLines((int)d->sx, (int)d->sy, 5.8f, GOLD);
    }
    if (!spectator && m.humanAssistDotIdx >= 0) {
        const TmPlayerDot *d = &m.players[m.humanAssistDotIdx];
        DrawCircleLines((int)d->sx, (int)d->sy, 5.5f, (Color){ 120, 235, 255, 235 });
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

/* Broadcast lettering: Barlow Semi Condensed (SIL Open Font Licence, assets/OFL-Barlow.txt). */
static Font hudFont;
static void hudText(const char *text, float x, float y, float size, Color col)
{
    static int tried;
    if (!hudFont.texture.id && !tried) {
        tried = 1;
        if (FileExists("assets/BarlowSemiCondensed-Bold.ttf")) {
            hudFont = LoadFontEx("assets/BarlowSemiCondensed-Bold.ttf", 64, NULL, 0);
            GenTextureMipmaps(&hudFont.texture);
            SetTextureFilter(hudFont.texture, TEXTURE_FILTER_TRILINEAR);
        }
        if (!hudFont.texture.id) hudFont = GetFontDefault();
    }
    DrawTextEx(hudFont, text, (Vector2){ x, y }, size, size * 0.02f, col);
}
static float hudWidth(const char *text, float size) { return MeasureTextEx(hudFont.texture.id ? hudFont : GetFontDefault(), text, size, size * 0.02f).x; }

/* Name and marker over the player on the ball.  It fades in, so quick hand-passes do not flicker. */
static void drawCarrierTag(int sw, int sh)
{
    static int team = -1, idx = -1;
    static float shown;
    float k = sh / 720.0f, size = 17.0f * k;
    char name[24];
    Vector2 at;
    if (game.ball_team < 0 || game.ball_player < 0) { shown = fmaxf(0.0f, shown - 0.12f); team = -1; return; }
    if (team != game.ball_team || idx != game.ball_player) { team = game.ball_team; idx = game.ball_player; shown = 0.0f; }
    shown = fminf(1.0f, shown + 0.06f);
    if (shown < 0.35f) return;
    at = GetWorldToScreenEx(W(game.players[team][idx].x, 2.15f, game.players[team][idx].z), cam, sw, sh);
    if (at.x < 20 || at.x > sw - 20 || at.y < 40 || at.y > sh - 10) return;
    snprintf(name, sizeof name, "%s", sideSurname(team, idx));
    for (char *c = name; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
    {
        float a = Clamp((shown - 0.35f) / 0.4f, 0, 1), w = 6.5f * k;
        Color col = Fade((Color){ 255, 226, 120, 255 }, a), dark = Fade(BLACK, 0.65f * a);
        DrawTriangle((Vector2){ at.x - w - 1, at.y - w - 1 }, (Vector2){ at.x, at.y + 2 }, (Vector2){ at.x + w + 1, at.y - w - 1 }, dark);
        DrawTriangle((Vector2){ at.x - w, at.y - w }, (Vector2){ at.x, at.y }, (Vector2){ at.x + w, at.y - w }, col);
        float tw = hudWidth(name, size);
        hudText(name, at.x - tw / 2 + 1, at.y - w - size + 1, size, dark);
        hudText(name, at.x - tw / 2, at.y - w - size, size, col);
    }
}

static void drawSpectatorHUD(int sw, int sh)
{
    char line[2][24], clk[24];
    float k = sh / 720.0f, x = 24.0f * k, y = 20.0f * k, h = 34.0f * k, size = 24.0f * k, pad = 11.0f * k;
    int mins, binned[2] = { 0, 0 }, away[2] = { 0, 0 }, i, t;
    char side[2][4] = { { 0 }, { 0 } };
    const char *halfLbl;
    for (t = 0; t < 2; t++)
        for (i = 0; i < GAME_TEAM_SIZE; i++) { binned[t] += game.players[t][i].off == 1; away[t] += game.players[t][i].off != 0; }
    drawCarrierTag(sw, sh);
    /* one slim strip: kit colour, three letters, score, twice, then the clock */
    hudText("", 0, 0, size, BLANK);
    for (t = 0; t < 2; t++) {
        const char *full = teamLabel(t == 0 ? game.home_team : game.away_team);
        CountyColors cc = teamColours(t == 0 ? game.home_team : game.away_team);
        char abbr[4] = { 0 };
        int n = 0;
        float w;
        for (const char *c = full; *c && n < 3; c++) if (*c != ' ') abbr[n++] = (char)(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
        memcpy(side[t], abbr, sizeof abbr);
        snprintf(line[t], sizeof line[t], "%d-%02d", game.team_goals[t], game.team_points[t]);
        w = 6 * k + pad + 48 * k + 60 * k + pad;
        DrawRectangle((int)x, (int)y, (int)w, (int)h, (Color){ 12, 16, 26, 225 });
        DrawRectangle((int)x, (int)y, (int)(6 * k), (int)h, cc.primary);
        hudText(abbr, x + 6 * k + pad, y + 5 * k, size, (Color){ 214, 222, 236, 255 });
        hudText(line[t], x + w - pad - hudWidth(line[t], size), y + 5 * k, size, RAYWHITE);
        x += w + 2 * k;
    }
    mins = gaa_match_minute(gaa_profile_hurling(), game.half, clockT);
    halfLbl = game.half == 1 ? "1H" : game.half == 2 ? "2H" : game.half == 3 ? "ET1" : "ET2";
    if (game.shootout_active) snprintf(clk, sizeof clk, "SO %d-%d", game.shootout_score[0], game.shootout_score[1]);
    else snprintf(clk, sizeof clk, "%s %02d'", halfLbl, mins);
    {
        float w = hudWidth(clk, size * 0.86f) + 2 * pad;
        DrawRectangle((int)x, (int)y, (int)w, (int)h, (Color){ 236, 238, 242, 235 });
        hudText(clk, x + pad, y + 7 * k, size * 0.86f, (Color){ 16, 20, 30, 255 });
        x += w;
    }
    for (t = 0; t < 2; t++) if (away[t]) {      /* a man down: whose, and the card that did it */
        const char *men = TextFormat("%s %d MEN", side[t], GAME_TEAM_SIZE - away[t]);
        float cx = x + 2 * k + pad, cy = y + 8 * k, cw = 13 * k, edge = 1.5f * k, w = 3 * pad + cw + hudWidth(men, size * 0.72f);
        DrawRectangle((int)(x + 2 * k), (int)y, (int)w, (int)h, (Color){ 12, 16, 26, 225 });
        DrawRectangle((int)cx, (int)cy, (int)cw, (int)(18 * k), RAYWHITE);
        DrawRectangle((int)(cx + edge), (int)(cy + edge), (int)(cw - 2 * edge), (int)(18 * k - 2 * edge),
                      binned[t] ? BLACK : (Color){ 214, 40, 40, 255 });
        hudText(men, cx + cw + pad, y + 9 * k, size * 0.72f, GOLD);
        x += w + 2 * k;
    }

    if (hMapMode == 0) drawSpectatorMap(sw, sh, 1);

    {
        int isFull = fullTime || (pb_active(&periodSeq) && periodSeq.kind == PB_FULL_TIME);
        int isHalf = !isFull && ((pb_active(&periodSeq) && periodSeq.kind != PB_FULL_TIME) || halfTimeBanner > 0.0f);
        if (tcs_card_active(&specCard)) {
            /* #695 lower-third score card supersedes the context line. */
            Color bar = (specCard.team == 0) ? teamColours(game.home_team).primary
                                             : teamColours(game.away_team).primary;
            char head[48];
            snprintf(head, sizeof head, "%s%s%s", specCard.title, specScorer[0] ? "  " : "", specScorer);
            int cw = (int)fmaxf(hudWidth(specCard.sub, 20), hudWidth(head, 24)) + 56;
            if (cw > sw - 178) cw = sw - 178;
            DrawRectangleRounded((Rectangle){ 10, sh - 66, cw, 44 }, 0.35f, 8, (Color){ 10, 14, 24, 215 });
            DrawRectangleRounded((Rectangle){ 10, sh - 66, 6, 44 }, 0.35f, 8, bar);
            hudText(head, 26, sh - 64, 24, RAYWHITE);
            hudText(specCard.sub, 26, sh - 43, 20, (Color){ 210, 220, 235, 255 });
        } else {
            const char *label = tcs_context_label(&game, replayActive, isHalf, isFull);
            if (label && label[0]) {
                char plabel[64];
                int maxW = sw - 178, w;
                snprintf(plabel, sizeof plabel, "%s", label);
                while (plabel[0] && (int)hudWidth(plabel, 18) > maxW - 20) plabel[strlen(plabel) - 1] = '\0';
                w = (int)hudWidth(plabel, 18);
                DrawRectangleRounded((Rectangle){ 10, sh - 26, w + 20, 20 }, 0.5f, 8, (Color){ 10, 14, 24, 200 });
                hudText(plabel, 20, sh - 25, 18, RAYWHITE);
            }
        }
    }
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
    DrawRectangle(sx + 12, 17, 14, 20, teamColours(game.home_team).primary);
    DrawRectangleLines(sx + 12, 17, 14, 20, teamColours(game.home_team).trim);
    DrawText(teamLabel(game.home_team), sx + 34, 17, 22, RAYWHITE);
    DrawText(a, sx + 202, 17, 22, RAYWHITE);
    DrawRectangle(sx + 12, 44, 14, 20, teamColours(game.away_team).primary);
    DrawRectangleLines(sx + 12, 44, 14, 20, teamColours(game.away_team).trim);
    DrawText(teamLabel(game.away_team), sx + 34, 44, 22, RAYWHITE);
    DrawText(b, sx + 202, 44, 22, RAYWHITE);
    if (!training) { drawTeamDiscipline(0, sx + 324, 21); drawTeamDiscipline(1, sx + 324, 48); }
    {
        int mins = gaa_match_minute(gaa_profile_hurling(), game.half, clockT);
        const char *halfLbl = game.half == 1 ? "1st" : game.half == 2 ? "2nd" :
                              game.half == 3 ? "ET1" : "ET2";
        if (game.shootout_active)
            DrawText(TextFormat("SO %d-%d", game.shootout_score[0], game.shootout_score[1]), sx + 546, 19, 20, GOLD);
        else
            DrawText(TextFormat("%s %02d'", halfLbl, mins), sx + 550, 19, 20, YELLOW);
        if (!training) {   /* right-aligned: "SWEEPER(Y)" used to run out under the player's panel */
            const char *subs = TextFormat("Subs %d/%d  %s(Y)", GAME_MAX_SUBS - game.subs_used[0], GAME_MAX_SUBS,
                                          game_tactical_shape_name(game.tactical_shape[0]));
            DrawText(subs, sx + 636 - MeasureText(subs, 14), 48, 14, (Color){ 190, 225, 195, 255 });
        }
    }
    if (onlineActive && npClient) {
        const NpState *nst = Np_State(npClient);
        int rtt = (int)nst->rttMs;
        DrawRectangle(sw - 196, 10, 186, 28, (Color){ 12, 36, 62, 220 });
        DrawRectangleLines(sw - 196, 10, 186, 28, SKYBLUE);
        DrawText(TextFormat("ONLINE P%d  %dms", onlineRole + 1, rtt >= 0 ? rtt : 0), sw - 186, 16, 17, SKYBLUE);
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
        const char *nm2 = TextFormat("P2 #%d %s", p2s + 1, sideSurname(1, p2s));
        int w2 = MeasureText(nm2, 18);
        int x2 = sw - w2 - 48;
        DrawRectangle(x2, 44, w2 + 38, 26, (Color){ 0, 0, 0, 175 });
        DrawCircle(x2 + 14, 57, 7, (Color){ 80, 210, 255, 255 });
        DrawText(nm2, x2 + 28, 48, 18, (Color){ 150, 235, 255, 255 });
    }
    if (game.shootout_active) {
        const char *soMsg = TextFormat("65m SHOOTOUT  %s %d - %d %s  (frees %d/%d)",
                                       teamLabel(game.home_team), game.shootout_score[0],
                                       game.shootout_score[1], teamLabel(game.away_team),
                                       game.shootout_kicks[0], game.shootout_kicks[1]);
        int sw2 = MeasureText(soMsg, 19);
        DrawRectangle(10, 82, sw2 + 24, 28, (Color){ 16, 48, 96, 215 });
        DrawRectangleLines(10, 82, sw2 + 24, 28, GOLD);
        DrawText(soMsg, 22, 87, 19, GOLD);
    }
    if (!training) drawSinBins(sw);
    /* #705: name the shot the director has taken. Only ever visible when direction
       is on (a demo match, F8, or the director capture), never in a played match. */
    if (directorOn && directorShot != BC_SHOT_PLAY) {
        const char *lbl = TextFormat("DIRECTOR  %s", bc_shot_name(directorShot));
        int w = MeasureText(lbl, 17);
        int y = game.shootout_active ? 118 : 82;
        DrawRectangle(10, y, w + 30, 26, (Color){ 24, 12, 34, 210 });
        DrawRectangleLines(10, y, w + 30, 26, (Color){ 200, 170, 255, 200 });
        DrawCircle(26, y + 13, 5, (Color){ 230, 80, 90, 255 });
        DrawText(lbl, 38, y + 5, 17, (Color){ 235, 225, 255, 255 });
    }
    if (!demo) {   /* controlled player */
        int sp = game.selected_player;
        const char *nm = TextFormat("#%d %s  -  %s", sp + 1, sideSurname(0, sp), game_player_role(sp));
        int w = MeasureText(nm, 20);
        DrawRectangle(660, 10, w + 46 > 250 ? w + 46 : 250, 66, (Color){ 0, 0, 0, 170 });
        DrawCircle(676, 25, 8, (Color){ 255, 220, 0, 255 });
        DrawText(nm, 692, 15, 20, (Color){ 255, 230, 120, 255 });
        {
            float st = game.players[0][sp].stamina;
            Color sc = st > 0.55f ? (Color){ 80, 200, 90, 255 } : st > 0.28f ? (Color){ 230, 180, 40, 255 } : (Color){ 210, 50, 40, 255 };
            DrawRectangle(662, 64, 120, 8, (Color){ 0, 0, 0, 160 });
            DrawRectangle(662, 64, (int)(120 * Clamp(st, 0, 1)), 8, sc);
            DrawText("stamina", 788, 60, 14, sc);
        }
        if (game.has_ball) { int t = passTarget(); if (t >= 0) DrawText(TextFormat("hand pass -> #%d %s", t + 1, sideSurname(0, t)), 662, 44, 16, (Color){ 120, 235, 255, 255 }); }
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

    /* Carrier status: steps in hand versus a balanced sliotar. */
    if (game.has_ball) {
        int st = game_carrier_steps(&game);
        int band = game_step_ring(&game);
        Color pip = band == GAME_RING_RED ? (Color){ 220, 40, 30, 255 } :
                    band == GAME_RING_ORANGE ? (Color){ 255, 150, 30, 255 } :
                    (Color){ 190, 235, 190, 255 };
        DrawRectangle(10, 82, 390, 30, (Color){ 0, 0, 0, 150 });
        DrawText(game.ball_on_hurley ? "hurley" : "in hand", 18, 89, 18, RAYWHITE);
        for (int i = 0; i < GAME_CARRY_STEPS; i++)
            DrawRectangle(78 + i * 18, 90, 14, 14, i < st ? pip : DARKGRAY);
        DrawText(game.ball_on_hurley ? "no step limit while balanced" : "4 steps max - R/B to balance", 176, 89, 18, game.ball_on_hurley ? LIME : YELLOW);
    }
    if (game.advantage_team >= 0 && game.advantage_time > 0.0f) {
        const char *adv = TextFormat("ADVANTAGE: %s (%.1fs)",
                                     teamLabel(game.advantage_team == 0 ? game.home_team : game.away_team),
                                     game.advantage_time);
        int aw = MeasureText(adv, 18);
        DrawRectangle(10, 118, aw + 20, 26, (Color){ 12, 84, 34, 210 });
        DrawRectangleLines(10, 118, aw + 20, 26, LIME);
        DrawText(adv, 20, 122, 18, (Color){ 195, 255, 195, 255 });
    }
    if (game.restart_pending && game.card_time <= 0.0f) {
        const char *planName = game.kickout_plan == 1 ? "SHORT" : game.kickout_plan == 3 ? "WING" : "LONG";
        const char *pressName = game.press_height == 0 ? "DROP" : game.press_height == 2 ? "PRESS" : "ZONAL";
        char kickLine[96];
        const char *r;
        if (game.restart_type == GAME_RESTART_KICKOUT) {
            snprintf(kickLine, sizeof kickLine, "PUCK-OUT %s   press %s   (d-pad / 7 8 9, U)", planName, pressName);
            r = kickLine;
        } else r = game.restart_type == GAME_RESTART_FREE ? "FREE PUCK" :
        game.restart_type == GAME_RESTART_SIDELINE ? "SIDELINE CUT" :
        game.restart_type == GAME_RESTART_65M ? "65m FREE" :
                        game.restart_type == GAME_RESTART_PENALTY ? "PENALTY: aim, F / Y shoot" : "RESTART";
        int w = MeasureText(r, 24);
        DrawRectangle(sw / 2 - w / 2 - 10, 84, w + 20, 34, (Color){ 0, 0, 0, 160 });
        DrawText(r, sw / 2 - w / 2, 90, 24, game_restart_team(&game) == 0 ? SKYBLUE : PINK);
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
        DrawText(TextFormat("%s  #%d  %s", teamLabel(game.card_team ? game.away_team : game.home_team), game.card_player + 1, game_player_role(game.card_player)),
                 cx + 90, cy + 52, 20, LIGHTGRAY);
        if (game.card_type != GAME_CARD_YELLOW) DrawText(TextFormat("%s down to %d", teamLabel(game.card_team ? game.away_team : game.home_team), game_players_on(&game, game.card_team)), cx + 90, cy + 78, 18, ORANGE);
    }
    if (charge >= 0) {
        DrawRectangle(sw / 2 - 100, sh - 60, 200, 18, (Color){ 0, 0, 0, 160 });
        DrawRectangle(sw / 2 - 100, sh - 60, (int)(200 * charge), 18, chargeLow ? ORANGE : GOLD);
        DrawText(chargeLow ? "GROUND STRIKE" : "STRIKE", sw / 2 - 100, sh - 82, 18, RAYWHITE);
    }
    const char *ev = game_event_text(game.event);
    if (!fullTime && game.event_time > 0 && ev[0] && game.card_time <= 0.0f) {
        int w = MeasureText(ev, 34);
        DrawText(ev, sw / 2 - w / 2 + 2, sh / 4 + 2, 34, BLACK);
        DrawText(ev, sw / 2 - w / 2, sh / 4, 34, RAYWHITE);
    }
    if (!pb_active(&periodSeq) && (halfTimeBanner > 0.0f || fullTime)) {
        int cw = 540, ch = 252, cx = sw / 2 - cw / 2, cy = sh / 2 - ch / 2 - 20;
        const char *hdr = fullTime ? "FULL TIME - GAA MATCH SUMMARY" : "HALF TIME";
        int hTot = game.team_goals[0] * 3 + game.team_points[0];
        int aTot = game.team_goals[1] * 3 + game.team_points[1];
        DrawRectangle(cx, cy, cw, ch, (Color){ 8, 12, 22, 220 });
        DrawRectangleLines(cx, cy, cw, ch, GOLD);
        DrawText(hdr, sw / 2 - MeasureText(hdr, 24) / 2, cy + 14, 24, GOLD);
        DrawRectangle(cx + 24, cy + 50, 12, 26, teamColours(game.home_team).primary);
        DrawRectangleLines(cx + 24, cy + 50, 12, 26, teamColours(game.home_team).trim);
        DrawText(TextFormat("%-13s %d-%02d  (%d pts)", teamLabel(game.home_team),
                            game.team_goals[0], game.team_points[0], hTot),
                 cx + 46, cy + 52, 22, RAYWHITE);
        DrawRectangle(cx + 24, cy + 88, 12, 26, teamColours(game.away_team).primary);
        DrawRectangleLines(cx + 24, cy + 88, 12, 26, teamColours(game.away_team).trim);
        DrawText(TextFormat("%-13s %d-%02d  (%d pts)", teamLabel(game.away_team),
                            game.team_goals[1], game.team_points[1], aTot),
                 cx + 46, cy + 90, 22, RAYWHITE);
        DrawText(TextFormat("Cards  Home Y:%d B:%d R:%d   Away Y:%d B:%d R:%d",
                            game.cards_given[0][GAME_CARD_YELLOW],
                            game.cards_given[0][GAME_CARD_BLACK],
                            game.cards_given[0][GAME_CARD_RED],
                            game.cards_given[1][GAME_CARD_YELLOW],
                            game.cards_given[1][GAME_CARD_BLACK],
                            game.cards_given[1][GAME_CARD_RED]),
                 cx + 24, cy + 132, 16, LIGHTGRAY);
        {
            static const char *PASS_MODES[3] = { "Assisted", "Semi", "Manual" };
            DrawText(TextFormat("Fouls: %d   Pass Assist (F5): %s", game.fouls,
                                PASS_MODES[passAssistMode]),
                     cx + 24, cy + 158, 16, SKYBLUE);
        }
        if (fullTime) {
            /* #825: the saved match summary echoes the settings used. */
            char settingsLine[160];
            gaa_match_settings_summary(&matchSettings, settingsLine, sizeof settingsLine);
            DrawText(settingsLine, sw / 2 - MeasureText(settingsLine, 13) / 2, cy + 184, 13, GOLD);
            const char *res = hTot > aTot ? TextFormat("%s win!", teamLabel(game.home_team)) :
                              aTot > hTot ? TextFormat("%s win!", teamLabel(game.away_team)) : "Match drawn!";
            DrawText(TextFormat("%s   (Enter / Start: new match)", res),
                     sw / 2 - MeasureText(TextFormat("%s   (Enter / Start: new match)", res), 18) / 2,
                     cy + 208, 18, LIME);
        }
    }
    if (replayActive) {
        /* The banner has to say the two things a viewer needs to trust a replay: which
           angle they are watching and how slow it is. A progress bar says how much of
           the passage is left, because a replay that ends without warning looks like
           the game dropping a frame. */
        const char *rt = TextFormat("INSTANT REPLAY   %s   %s%s", rp_speed_label(replayState.speed),
                                    rp_angle_name(replayState.angle), replayState.locked ? " (locked)" : "");
        int rw = MeasureText(rt, 20);
        DrawRectangle(sw - rw - 32, 16, rw + 20, 44, (Color){ 165, 24, 30, 220 });
        DrawRectangleLines(sw - rw - 32, 16, rw + 20, 44, GOLD);
        DrawText(rt, sw - rw - 22, 22, 20, RAYWHITE);
        {
            float total = replayCount > 0 ? (float)replayCount / 60.0f : 1.0f;
            float frac = Clamp(replayClock / (total > 0.01f ? total : 1.0f), 0.0f, 1.0f);
            DrawRectangle(sw - rw - 22, 46, rw, 6, (Color){ 60, 12, 16, 220 });
            DrawRectangle(sw - rw - 22, 46, (int)(rw * frac), 6, GOLD);
        }
        DrawText("R speed   V angle   B auto   Space skip", sw - rw - 22, 58, 14, (Color){ 255, 220, 190, 235 });
    }
    if (!demo && !training && hMapMode == 0) drawSpectatorMap(sw, sh, 0);
    drawCommentary(sw, sh);
    drawLowerThird(sw, sh);
    drawSetPiece(sw, sh);
    drawPeriodBreak(sw, sh);
    if (!broadcastDemoMode) {
        static const char *PASS_SHORT[3] = { "Assist", "Semi", "Manual" };
        DrawText(TextFormat("Cam %d: %s   Pass: %s (F5)   F6 Replay   F7 %s   F2 %s",
                            camMode + 1, CAM_NAMES[camMode], PASS_SHORT[passAssistMode],
                            weatherCfg.name, renderCfg.short_name),
                 sw - 760, sh - 46, 16, RAYWHITE);
    }
    if (training) return;
    if (game.contest_time > 0.0f && game.contest_grade > 0) {
        const char *g = game.contest_grade == 2 ? "JUMP: PERFECT" : game.contest_grade == 1 ? "JUMP: EARLY" :
                        game.contest_grade == 3 ? "JUMP: LATE" : "BROKE IN THE AIR";
        int gw = MeasureText(g, 22);
        DrawText(g, sw / 2 - gw / 2, 132, 22, game.contest_grade == 2 ? LIME : game.contest_grade == 4 ? ORANGE : YELLOW);
    }
    if (padId >= 0)
        DrawText("PAD: A hand-pass/lift  B balance (no ball: tackle)  X strike  Y shoot  L2 jockey/tackle  R1 sprint  U press",
                 10, sh - 22, 15, RAYWHITE);
    else
        DrawText("WASD move  Shift sprint  Ctrl jockey  SPACE strike/tackle  E pass/lift  R/B balance on hurley  F1 controls",
                 10, sh - 22, 15, RAYWHITE);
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
    const GamePlayer *cur = &game.players[team][i];
    if (simPrevValid && !replayActive && simRenderAlpha < 0.999f) {
        const GamePlayer *prv = &simPrevGame.players[team][i];
        float dx = cur->x - prv->x, dz = cur->z - prv->z;
        if (dx * dx + dz * dz < 16.0f) {
            *ox = Lerp(prv->x, cur->x, simRenderAlpha);
            *oz = Lerp(prv->z, cur->z, simRenderAlpha);
            return;
        }
    }
    *ox = cur->x;
    *oz = cur->z;
}

static void interpBallPos(float *ox, float *oh, float *oz)
{
    if (simPrevValid && !replayActive && simRenderAlpha < 0.999f &&
        game.ball_team < 0 && simPrevGame.ball_team < 0) {
        float dx = game.ball.x - simPrevGame.ball.x;
        float dz = game.ball.z - simPrevGame.ball.z;
        if (dx * dx + dz * dz < 25.0f) {
            *ox = Lerp(simPrevGame.ball.x, game.ball.x, simRenderAlpha);
            *oh = Lerp(simPrevGame.ball.height, game.ball.height, simRenderAlpha);
            *oz = Lerp(simPrevGame.ball.z, game.ball.z, simRenderAlpha);
            return;
        }
    }
    *ox = game.ball.x;
    *oh = game.ball.height;
    *oz = game.ball.z;
}

/* The rules put the ball on the puck-out spot the moment it crosses the line, so a goal never reached the net and a
 * point vanished between the posts. Draw it carrying on, into the net or away over the end line, for a second or so. */
#define SPENT_SECONDS 1.5f
static struct { Vector3 at, v; float left; int net; } spentBall;
static int ballRunsOn(float dt)
{
    static Vector3 was, wasV;
    static int flew = 0;
    Vector3 now = W(game.ball.x, fmaxf(game.ball.height, BALL_R), game.ball.z);
    if (flew && game.restart_pending && !replayActive && Vector3Distance(was, now) > 2.0f) {
        spentBall.at = Vector3Add(was, Vector3Scale(wasV, 1.0f / 60.0f));
        spentBall.v = wasV;
        spentBall.left = SPENT_SECONDS;
        spentBall.net = game.event == GAME_EVENT_GOAL && fabsf(spentBall.at.z) < GAME_GOAL_WIDTH * 0.5f + 0.3f;
    }
    flew = game.ball_team < 0 && game.ball.in_flight;
    was = now;
    wasV = (Vector3){ game.ball.velocity_x, game.ball.velocity_y, game.ball.velocity_z };
    if (spentBall.left <= 0.0f) return 0;
    if (!game.restart_pending || (game.ball_team >= 0 && game.ball_player >= 0 &&
        game.players[game.ball_team][game.ball_player].action != GAME_ACT_NONE)) { spentBall.left = 0.0f; return 0; }
    spentBall.left -= dt;
    spentBall.v.y -= GAME_BALL_GRAVITY * dt;
    spentBall.at = Vector3Add(spentBall.at, Vector3Scale(spentBall.v, dt));
    /* the net in stadium.c slopes from the crossbar to 2 m back at the ground */
    if (spentBall.net && fabsf(spentBall.at.x) > HL + 2.0f * (1.0f - fminf(spentBall.at.y, 2.3f) / GAME_CROSSBAR_HEIGHT)) {
        spentBall.at.x = (spentBall.at.x > 0.0f ? 1.0f : -1.0f) * (HL + 2.0f * (1.0f - fminf(spentBall.at.y, 2.3f) / GAME_CROSSBAR_HEIGHT));
        spentBall.v.x *= -0.06f;
        spentBall.v.z *= 0.25f;
        spentBall.v.y *= 0.4f;
    }
    if (spentBall.at.y < BALL_R) {
        spentBall.at.y = BALL_R;
        if (spentBall.v.y < 0.0f) spentBall.v.y *= -0.42f;
        spentBall.v.x *= 0.72f;
        spentBall.v.z *= 0.72f;
    }
    return 1;
}

static void syncPairedContact(AnimState *s, int team, int idx, float *px, float *pz, float *yaw)
{
    const GamePlayer *p = &game.players[team][idx];
    int active = (p->action == GAME_ACT_TACKLE && !p->shouldering) || p->action == GAME_ACT_HOOK ||
                 p->action == GAME_ACT_BLOCK || p->action == GAME_ACT_TRIP ||
                 p->action == GAME_ACT_HEAD_HIT;
    int otherTeam = 1 - team;
    int best = -1;
    float bestD2 = 3.24f; /* 1.8m engagement radius */
    if (!active) { s->pairSync.active = 0; return; }
    for (int j = 0; j < GAME_TEAM_SIZE; j++) {
        const GamePlayer *o = &game.players[otherTeam][j];
        float dx, dz, d2;
        if (o->off) continue;
        dx = o->x - *px; dz = o->z - *pz; d2 = dx * dx + dz * dz;
        if (d2 < bestD2) { bestD2 = d2; best = j; }
    }
    if (best < 0) { s->pairSync.active = 0; return; }
    {
        const GamePlayer *o = &game.players[otherTeam][best];
        float dur = game_action_duration(p->action);
        float ct = game_action_contact(p->action);
        float phase = 0.0f;
        int inContact = 0;
        float pos[3] = { 0 };
        float outYaw = *yaw;
        float localOff[3];
        int role = (p->action == GAME_ACT_TACKLE || p->action == GAME_ACT_HOOK || p->action == GAME_ACT_BLOCK) ? 0 : 1;
        float dx = o->x - *px, dz = o->z - *pz;
        float sep = sqrtf(dx * dx + dz * dz);
        s->pairSync.active = 1;
        s->pairSync.partner_ready = 1;
        s->pairSync.anchor[0] = 0.5f * (*px + o->x);
        s->pairSync.anchor[1] = 0.0f;
        s->pairSync.anchor[2] = 0.5f * (*pz + o->z);
        s->pairSync.anchor_yaw_rad = sep > 1e-4f ? yawOf(dx, dz) : *yaw;
        s->pairSync.start_s = 0.0f;
        s->pairSync.contact_s = ct > 0.01f ? ct : 0.4f * dur;
        s->pairSync.duration_s = dur > 0.05f ? dur : 0.8f;
        s->pairRole = role;
        am_paired_sync_eval(&s->pairSync, p->action_time, &phase, &inContact);
        localOff[0] = 0.0f;
        localOff[1] = 0.0f;
        localOff[2] = role == 0 ? -0.34f : 0.34f;
        am_paired_participant_pose(&s->pairSync, localOff, role == 0 ? 0.0f : PI, pos, &outYaw);
        if (inContact) {
            *px = Lerp(*px, pos[0], 0.35f);
            *pz = Lerp(*pz, pos[2], 0.35f);
            if (role == 0) *yaw += Clamp(wrapAngle(outYaw - *yaw), -0.22f, 0.22f);
        }
    }
}

static void drawWorld(float dt)
{
    worldDrawSerial++;
    drawSky(cam);
    lightingBegin(cam, (float)GetTime());
    if (!(benchSkip & 1)) drawStadium();
    /* aids for whoever is playing: a match being watched has a clean pitch, as on television */
    if (game.restart_pending && game.restart_type != GAME_RESTART_KICKOUT && !spectatorMatchMode())
        DrawCircle3D(W(game.ball.x, 0.04f, game.ball.z), game_restart_ring(&game), (Vector3){ 1, 0, 0 }, 90, (Color){ 255, 255, 255, 120 });
    if (game.ball_team < 0 && game.ball.in_flight && game.ball.height > 1.3f && !spectatorMatchMode()) {
        float lx, lz;
        landingPoint(&lx, &lz, NULL);
        groundRing(W(lx, 0.05f, lz), 0.35f, 1.15f + 0.25f * (0.5f + 0.5f * sinf((float)GetTime() * 6.0f)), (Color){ 255, 220, 50, 200 });
        DrawLine3D(W(lx, 0.1f, lz), W(lx, fminf(game.ball.height, 6.0f), lz), (Color){ 255, 220, 50, 160 });
        for (int team = 0; team < 2; team++) {
            int best = -1; float bd = 144.0f;
            for (int i = 1; i < GAME_TEAM_SIZE; i++) {
                const GamePlayer *m = &game.players[team][i];
                float dx, dz, d;
                if (m->off) continue;
                dx = m->x - lx; dz = m->z - lz; d = dx * dx + dz * dz;
                if (d < bd) { bd = d; best = i; }
            }
            if (best >= 0) {
                const GamePlayer *m = &game.players[team][best];
                Color col = team == 0 ? (Color){ 90, 210, 255, 190 } : (Color){ 255, 110, 90, 190 };
                groundRing(W(m->x, 0.05f, m->z), 0.72f, 0.88f, col);
            }
        }
    }

    noteHandOver(dt);
    if (techniqueShot && game.duel_kind != GAME_DUEL_NONE && game.ball_team == 1 && game.ball_player == 9) {
        /* The defender is drawn before the striker. Pose the striker and put
         * the ball on this frame's mark first, or the hook aims at last
         * frame's ball and the two hurlers never meet. */
        GamePlayer *o = &game.players[1][9];
        AnimState *os = &as[GAME_TEAM_SIZE + 9];
        int oclip;
        float ot;
        os->yawInit = 1;
        os->bodyYaw = os->faceYaw = yawOf(o->facing_x, o->facing_z);
        desiredClip(1, 9, o, os, dt, &oclip, &ot);
        poseCharacter(os, oclip, ot, dt);
        ballDrawPos = carriedBall(1, 9);
    } else if (techniqueShot && game.ball_team >= 0 && game.ball_player >= 0 && haveModel) {
        ballDrawPos = carriedBall(game.ball_team, game.ball_player);
    }
    for (int team = 0; team < 2; team++)
        for (int i = 0; i < GAME_TEAM_SIZE; i++) {
            GamePlayer *p = &game.players[team][i];
            AnimState *s = &as[team * GAME_TEAM_SIZE + i];
            float px, pz;
            interpPlayerPos(team, i, &px, &pz);
            standToBall(team, i, s, dt, &px, &pz);
            if (techniqueShot && team == 0 && i == 9) {
                techniqueFocusX = px; techniqueFocusZ = pz; techniqueFocusValid = 1;
            }
            if (i == 0) { watchShot(team, s, dt); if (s->saveW > 0.0f) pz += saveStep(s, p); }
            float dx = px - s->lastX, dz = pz - s->lastZ;
            float sp = dt > 0 ? sqrtf(dx * dx + dz * dz) / dt : 0;
            if (sp > 15.0f) sp = 0;          /* teleport (restart) */
            s->prevSpeed = s->speed;
            s->speed = Lerp(s->speed, sp, 0.35f);
            s->accel = dt > 0 ? (s->speed - s->prevSpeed) / dt : 0;
            s->lastX = px; s->lastZ = pz;
            if (hiddenOff(team, i) || (benchSkip & 2)) continue;
            turnBody(s, p, team, i, px, pz, dx, dz, dt);
            float yaw = s->bodyYaw;
            syncPairedContact(s, team, i, &px, &pz, &yaw);
            if (replayAutoAllowed && (p->action == GAME_ACT_DIVE || p->action == GAME_ACT_TACKLE || p->action == GAME_ACT_PICKUP || p->action == GAME_ACT_FALL))
                s->grassStain = fminf(1.0f, s->grassStain + dt * (weatherCfg.wetness > 0.4f ? 0.65f : 0.40f));
            int clip; float t;
            if (dt > 0.0f) advanceGait(s, dx / dt, dz / dt, dt);
            advanceLeap(s, p, dt);
            desiredClip(team, i, p, s, dt, &clip, &t);
            if (clip != s->clip && motionLocomotion(clip) && motionLocomotion(s->clip) &&
                !(gaitLegs && s->speed > 0.55f)) {     /* the gait already keeps runs in step */
                float matched_time;
                if (matchHurlingLocomotionEntry(s, clip, &matched_time)) {
                    t = matched_time;
                    if (clip != C_IDLE && clip != C_KEEPER_IDLE && clip != C_KEEPER_READY)
                        s->runPhase = matched_time;
                }
            }
            int kit = i == 0 ? (team ? KIT_GK_AWAY : KIT_GK_HOME) : (team ? KIT_AWAY : KIT_HOME);
            Vector3 at = W(px, 0, pz);
            if (Vector3Distance(at, cam.target) > 95.0f && camMode != 4 && !camOverride) { s->clip = clip; continue; }
            if (!inView(Vector3Add(at, (Vector3){ 0, 1.0f, 0 }), 1.6f)) { s->clip = clip; continue; }   /* off-screen: skip pose + draw */
            drawCharacter(s, px, pz, yaw, kit, dt, clip, t);
        }
    drawOfficials(dt);
    if (showMarkers) drawSelectionMarkers();

    /* sliotar: in the carrier's hands / balanced on hurley, otherwise physics position */
    ballClock += dt;
    if (game.pickup_team >= 0 && game.pickup_player >= 0 && haveModel) {
        /* being lifted: on the grass until the hurley is under it, not rising by itself to meet the hand */
        ga_visual_reset(&releaseVisual);
        ballDrawPos = heldBall(game.pickup_team, game.pickup_player);
    } else if (game.ball_team >= 0 && game.ball_player >= 0 && haveModel) {
        ga_visual_reset(&releaseVisual);
        ballDrawPos = heldBall(game.ball_team, game.ball_player);
        lastCarriedBall = ballDrawPos;
        lastCarriedTeam = game.ball_team;
        lastCarriedPlayer = game.ball_player;
        lastCarriedTime = ballClock;
    } else {
        float bx, bh, bz;
        Vector3 simPos;
        float simulated[3], visual[3];
        interpBallPos(&bx, &bh, &bz);
        simPos = W(bx, fmaxf(bh, BALL_R), bz);
        simulated[0] = simPos.x; simulated[1] = simPos.y; simulated[2] = simPos.z;
        ga_visual_position(&releaseVisual, simulated, dt, game.ball.in_flight && game.ball_team < 0, visual);
        ballDrawPos = (Vector3){ visual[0], visual[1], visual[2] };
    }
    if (ballRunsOn(dt)) ballDrawPos = spentBall.at;
    drawBallLit(cam, ballDrawPos, dt, spentBall.left > 0.0f || (game.ball_team < 0 && (game.ball.in_flight || game.ball.height > 0.5f)));
    drawWeatherFX(cam, (float)GetTime());
}

/* ---- match events -> sound + commentary --------------------------------------- */
static const char *teamName(int t) { return teamLabel(t == 0 ? game.home_team : game.away_team); }

static void onGameEvent(GameEvent ev)
{
    directorEvent(ev);
    if (!training) lowerThirdEvent(ev);
    switch (hurling_audio_cue_for_event(ev)) {
    case HURLING_AUDIO_LIFT: sfxPlay(SND_LIFT, 0.45f); break;
    case HURLING_AUDIO_SOLO: sfxPlay(SND_SOLO, 0.35f); break;
    default: break;
    }
    if (training) {
        if (ev == GAME_EVENT_POINT) trainPoints++, trainShots++;
        else if (ev == GAME_EVENT_GOAL) trainGoals++, trainShots++;
        else if (ev == GAME_EVENT_WIDE || ev == GAME_EVENT_PENALTY_SAVED) trainWides++, trainShots++;
    }
    int t = game.event_team >= 0 ? game.event_team : 0;
    int kt = game.last_release_team >= 0 ? game.last_release_team : t, kp = game.last_release_player;
    if ((ev == GAME_EVENT_POINT || ev == GAME_EVENT_GOAL) && game.last_release_team >= 0) t = kt;
    const char *T = teamName(t), *O = teamName(1 - t);
    switch (ev) {
    case GAME_EVENT_POINT: {
        const char *o[] = { "%s split the posts - a lovely point from #%d.", "Over the bar! #%d with the point for %s.", "Point for %s, and the Hill is on its feet." };
        int k = GetRandomValue(0, 2);
        if (k == 0) commentarySay(ev, o[0], T, kp + 1); else if (k == 1) commentarySay(ev, o[1], kp + 1, T); else commentarySay(ev, o[2], T);
        scoreFlashT[t & 1] = 1.6f;
        sfxPlay(SND_ASH_CRACK, 0.65f); sfxPlay(SND_CHEER, 0.9f); crowdSurge(0.6f, 3.0f);
        celebTeam = kt; celebIdx = kp; celebT = 2.6f;
        break; }
    case GAME_EVENT_GOAL:
        commentarySay(ev, "GOAL! %s have the green flag waving - #%d buries it!", T, kp + 1);
        scoreFlashT[t & 1] = 2.4f;
        sfxPlay(SND_NET_RATTLE, 1.0f); sfxPlay(SND_ROAR, 1.2f); crowdSurge(1.0f, 5.0f); celebTeam = kt; celebIdx = kp; celebT = 2.6f;
        if (!training && replayAutoAllowed && !replayActive && replayCount >= 30 && !onlineActive) {
            replayPending = 1;
            replayDelay = 0.9f;
        }
        break;
    case GAME_EVENT_SQUARE_BALL:
        commentarySay(ev, "Square ball! Inside the small rectangle - free out to %s.", T);
        sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_ADVANTAGE:
        commentarySay(ev, "Advantage being played for %s.", T); break;
    case GAME_EVENT_ADVANTAGE_CALLBACK:
        commentarySay(ev, "No advantage gained - back for the free to %s.", T);
        sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_WIDE: commentarySay(ev, "Wide. %s will be disappointed with that one.", O); sfxPlay(SND_GROAN, 0.7f); break;
    case GAME_EVENT_FREE: case GAME_EVENT_FOUL_TACKLE:
        commentarySay(ev, "The referee blows for a free to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_TACKLE_BEHIND:
        commentarySay(ev, "Tackle from behind - free out to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_TACKLE_SHOULDER:
        commentarySay(ev, "Over the shoulder - free out to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
    case GAME_EVENT_FOUR_STEPS:
        commentarySay(ev, "Overcarried - too many steps, free out to %s.", T); sfxPlay(SND_WHISTLE, 0.8f); break;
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
    case GAME_EVENT_DISSENT: commentarySay(ev, "Dissent! The free is brought forward thirteen metres."); sfxPlay(SND_WHISTLE_DOUBLE, 0.8f); sfxPlay(SND_OOH, 0.6f); break;
    case GAME_EVENT_PENALTY: commentarySay(ev, "Penalty to %s!", T); sfxPlay(SND_WHISTLE_DOUBLE, 0.9f); crowdSurge(0.7f, 4.0f); break;
    case GAME_EVENT_PENALTY_SAVED: commentarySay(ev, "Saved! The keeper guesses right!"); sfxPlay(SND_ROAR, 0.8f); crowdSurge(0.8f, 3.0f); break;
    case GAME_EVENT_KEEPER_SAVE: commentarySay(ev, "What a stop with the hurley by the goalkeeper!"); sfxPlay(SND_ROAR, 0.7f); crowdSurge(0.7f, 2.5f); break;
    case GAME_EVENT_POST_HIT: commentarySay(ev, "Off the woodwork! Inches away!"); sfxPlay(SND_THUD, 0.9f); crowdSurge(0.6f, 2.0f); break;
    case GAME_EVENT_HIGH_FIELD: commentarySay(ev, "Great high fielding by %s.", T); sfxPlay(SND_CHEER, 0.4f); break;
    case GAME_EVENT_BREAKING_BALL: commentarySay(ev, "It broke in the air - scramble!"); sfxPlay(SND_OOH, 0.5f); break;
    case GAME_EVENT_HOOK: commentarySay(ev, "Hooked! Brilliant defensive stick work by %s!", T); sfxPlay(SND_HURLEY_CLASH, 0.9f); crowdSurge(0.45f, 1.5f); break;
    case GAME_EVENT_BLOCK_DOWN: commentarySay(ev, "Blocked down on the hurley by %s!", T); sfxPlay(SND_HURLEY_CLASH, 1.0f); crowdSurge(0.55f, 2.0f); break;
    case GAME_EVENT_AIR_BAT: commentarySay(ev, "Doubled on in mid-air by %s!", T); sfxPlay(SND_HURLEY_CLASH, 0.85f); sfxPlay(SND_CHEER, 0.35f); break;
    case GAME_EVENT_GROUND_PULL: commentarySay(ev, "First-time pull off the turf by %s!", T); sfxPlay(SND_KICK, 0.95f); break;
    case GAME_EVENT_TACKLE: commentarySay(ev, "Turnover! %s win it back with a great tackle.", T); sfxPlay(SND_THUD, 0.6f); sfxPlay(SND_CHEER, 0.3f); break;
    case GAME_EVENT_KICKOUT: commentarySay(ev, "Puck-out for %s.", T); break;
    case GAME_EVENT_65M_FREE: commentarySay(ev, "65-metre free for %s.", T); sfxPlay(SND_WHISTLE, 0.6f); break;
    case GAME_EVENT_SIDELINE: commentarySay(ev, "Out over the sideline, %s ball.", T); break;
    case GAME_EVENT_THROW_IN: commentarySay(ev, "The referee throws it in and we're under way!"); sfxPlay(SND_WHISTLE, 0.9f); crowdSurge(0.5f, 2.0f); break;
    case GAME_EVENT_HAND_SCORE: commentarySay(ev, "Scored with the hand - it doesn't count. Free out to %s.", T); sfxPlay(SND_WHISTLE, 0.7f); break;
    case GAME_EVENT_THROW_IN_FOUL: commentarySay(ev, "Early entry at the throw-in - free to %s.", T); sfxPlay(SND_WHISTLE, 0.7f); break;
    case GAME_EVENT_SUBSTITUTION: commentarySay(ev, "Fresh legs on for %s!", T); break;
    case GAME_EVENT_BLOOD_SUB: commentarySay(ev, "Temporary blood replacement for %s.", T); break;
    case GAME_EVENT_EXTRA_TIME: commentarySay(ev, "Extra time underway - two ten-minute periods!"); sfxPlay(SND_WHISTLE_LONG, 0.9f); break;
    case GAME_EVENT_SHOOTOUT: commentarySay(ev, "Still level! 65-metre free-taking shootout!"); sfxPlay(SND_WHISTLE_LONG, 1.0f); crowdSurge(0.75f, 3.0f); break;
    case GAME_EVENT_SHOOTOUT_WIN: commentarySay(ev, "%s win the 65-metre shootout!", T); sfxPlay(SND_ROAR, 0.9f); crowdSurge(0.95f, 4.0f); break;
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

static void snapshotKitColors(void)
{
    if (!haveModel || homeModel.meshCount <= 0) return;
    Mesh *hm = &homeModel.meshes[0];
    if (hm->colors && hm->vertexCount > 0 && !homeOrigColors) {
        size_t sz = (size_t)hm->vertexCount * 4;
        homeOrigColors = (unsigned char *)malloc(sz);
        if (homeOrigColors) memcpy(homeOrigColors, hm->colors, sz);
    }
    if (haveAwayModel && awayModel.meshCount > 0) {
        Mesh *am = &awayModel.meshes[0];
        if (am->colors && am->vertexCount > 0 && !awayOrigColors) {
            size_t sz = (size_t)am->vertexCount * 4;
            awayOrigColors = (unsigned char *)malloc(sz);
            if (awayOrigColors) memcpy(awayOrigColors, am->colors, sz);
        }
    }
}

static void applyCountyKitColors(Model *m, const unsigned char *orig, int isAway, CountyColors cc)
{
    if (!haveModel || !m || m->meshCount <= 0 || !orig) return;
    Mesh *me = &m->meshes[0];
    if (!me->colors || me->vertexCount <= 0) return;
    for (int i = 0; i < me->vertexCount; i++) {
        unsigned char r = orig[i * 4 + 0];
        unsigned char g = orig[i * 4 + 1];
        unsigned char b = orig[i * 4 + 2];
        unsigned char a = orig[i * 4 + 3];
        int isPrimary = isAway ? (r > b + 40 && g < 100) : (b > r + 40 && g < 120);
        int isTrim = isAway ? (r > 235 && g > 235 && b > 235) : (r > 220 && g > 180 && b < 80);
        if (isPrimary) {
            me->colors[i * 4 + 0] = cc.primary.r;
            me->colors[i * 4 + 1] = cc.primary.g;
            me->colors[i * 4 + 2] = cc.primary.b;
            me->colors[i * 4 + 3] = a;
        } else if (isTrim) {
            me->colors[i * 4 + 0] = cc.trim.r;
            me->colors[i * 4 + 1] = cc.trim.g;
            me->colors[i * 4 + 2] = cc.trim.b;
            me->colors[i * 4 + 3] = a;
        } else {
            me->colors[i * 4 + 0] = r;
            me->colors[i * 4 + 1] = g;
            me->colors[i * 4 + 2] = b;
            me->colors[i * 4 + 3] = a;
        }
    }
    if (me->vboId && me->vboId[3])
        rlUpdateVertexBuffer(me->vboId[3], me->colors, me->vertexCount * 4, 0);
}

static void applyCountyKit(int kitSlot, const char *baseFile, CountyColors cc, float cloth)
{
    if (!FileExists(baseFile)) return;
    Image img = LoadImage(baseFile);
    if (!img.data) {
        kits[kitSlot] = LoadTexture(baseFile);
        return;
    }
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    unsigned char *px = (unsigned char *)img.data;
    int w = img.width, h = img.height;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int i = y * w + x;
            unsigned char r = px[i * 4 + 0], g = px[i * 4 + 1], b = px[i * 4 + 2];
            int weave = ((x + y) & 1) ? 3 : -3;
            if (b > r + 24 && b > g + 10) {
                float lum = (0.299f * r + 0.587f * g + 0.114f * b) / cloth;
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
    if (!haveModel) return;
    /* the base jersey is dark cloth, which leaves a white or orange club grey
     * or brown: the player's own club is drawn in the colour he picked */
    if (nParts > 0 && FileExists("assets/textures/kit_home.png")) {
        applyCountyKit(KIT_HOME, "assets/textures/kit_home.png", teamColours(homeCounty), myClubIs(homeCounty) ? 78.0f : 145.0f);
        applyCountyKit(KIT_AWAY, "assets/textures/kit_home.png", teamColours(awayCounty), myClubIs(awayCounty) ? 78.0f : 145.0f);
    } else {
        applyCountyKitColors(&homeModel, homeOrigColors, 0, teamColours(homeCounty));
        if (haveAwayModel)
            applyCountyKitColors(&awayModel, awayOrigColors, 1, teamColours(awayCounty));
    }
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
    ga_visual_reset(&releaseVisual);
    lastCarriedTeam = lastCarriedPlayer = -1;
    replaySavedGame = game;
    replayActive = 1;
    replayPending = 0;
    replayClock = 0.0f;
    replayStartIdx = (replayHead - replayCount + REPLAY_CAP) % REPLAY_CAP;
    rp_init(&replayState);
    replayShownAngle = replayState.angle;
    replayShownSpeed = replayState.speed;
    TraceLog(LOG_INFO, "REPLAY start frames=%d angle=%s speed=%s",
             replayCount, rp_angle_name(replayState.angle), rp_speed_label(replayState.speed));
}

static void replayStop(void)
{
    if (!replayActive) return;
    ga_visual_reset(&releaseVisual);
    lastCarriedTeam = lastCarriedPlayer = -1;
    game = replaySavedGame;
    replayActive = 0;
}

static void newMatch(void)
{
    ga_visual_reset(&releaseVisual);
    lastCarriedTeam = lastCarriedPlayer = -1;
    game_init(&game);
    game_set_teams(&game, homeCounty, awayCounty, 9);
    rebuildTeamKits();
    training = 0;
    game.ai_support = 1;                  /* v3.2 support runs + marking */
    if (passingByRules) game.learned_passing = 0;
    game.tactical_ai = 1;                 /* #596 sweeper, puck-out reads & long-range points */
    game_set_tactical_shape(&game, 0, (homeCounty == 2 || homeCounty == 3) ? GAME_TACTIC_SWEEPER :
                            homeCounty == 1 ? GAME_TACTIC_PRESS : GAME_TACTIC_TRADITIONAL);
    game_set_tactical_shape(&game, 1, (awayCounty == 2 || awayCounty == 3) ? GAME_TACTIC_SWEEPER :
                            awayCounty == 1 ? GAME_TACTIC_PRESS : GAME_TACTIC_TRADITIONAL);
    game.use_role_profiles = 1;
    game.advantage_enabled = 1;
    game.throw_in_enforce = !benchMode;
    game.extra_time_enabled = !benchMode;
    game.auto_subs_enabled = !benchMode;
    /* #825 per-match settings: CPU difficulty + assist profile from the
     * pre-match screen (both games read the same GaaMatchSettings). The
     * frontend's pass-assist choice (F5 / menu) then refines the profile. */
    game_apply_match_settings(&game, &matchSettings);
    game.pass_assist_mode = passAssistMode;
    simAccum = 0.0f;
    simPrevValid = 0;
    simRenderAlpha = 1.0f;
    halfTimeBanner = 0.0f;
    scorebugAnim = 0.0f;
    scoreFlashT[0] = scoreFlashT[1] = 0.0f;
    seasonRecorded = 0;
    replayHead = replayCount = replayActive = replayPending = 0;
    game.on_release = onRelease;
    game.sin_bin_seconds = gaa_sin_bin_real_seconds(gaa_profile_hurling());
    /* #825 referee strictness: how often dissent adds 13m (normal = today's 5%). */
    game.dissent_chance = matchSettings.referee_strictness == 0 ? 0.02f :
                          matchSettings.referee_strictness == 2 ? 0.12f : 0.05f;
    camMode = matchSettings.camera_preset >= 0 && matchSettings.camera_preset <= 5 ? matchSettings.camera_preset : 0;
    game_start_half(&game, 1);
    clockT = 0; fullTime = 0; celebT = 0;
    for (int i = 0; i < 2 * GAME_TEAM_SIZE; i++) {
        as[i].lastX = game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE].x;
        as[i].lastZ = game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE].z;
        as[i].grassStain = 0.0f;
        as[i].poseValid = 0;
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
    newMatch();
    training = 1;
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
    for (int i = 0; i < 2 * GAME_TEAM_SIZE; i++) { as[i].lastX = game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE].x; as[i].lastZ = game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE].z; }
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
    const char *with[] = { pd ? "B" : "R/B", "balance on hurley", pd ? "A" : "E", "hand pass (cyan ring)", pd ? "X hold" : "Space hold", "strike: release for power",
                           pd ? "Y" : "G", "shoot at the posts", pd ? "R2" : "L", "power strike", pd ? "R1" : "Shift", "sprint" };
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

enum { ST_INTRO, ST_MENU, ST_ONLINE, ST_SEASON, ST_PLAY, ST_SETTINGS, ST_CLUB };
#define INTRO_SECONDS 20.0f

static void drawTitle(int sw, int sh, float t, const char *shot)
{
    float a = Clamp(t * 0.8f, 0, 1);
    if (t < 1.0f) DrawRectangle(0, 0, sw, sh, Fade(BLACK, 1.0f - t));
    DrawRectangle(0, sh - 150, sw, 110, Fade(BLACK, 0.45f * a));
    DrawText("HURLING 3D", 60, sh - 142, 56, Fade(GOLD, a));
    DrawText("HURLING", 64, sh - 86, 34, Fade(RAYWHITE, a));
    DrawText(TextFormat("%s  v  %s   -   live from HQ", teamLabel(game.home_team), teamLabel(game.away_team)), 470, sh - 78, 20, Fade(LIGHTGRAY, a));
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

static void onlineBeginSession(int mode) /* 0=join, 1=host, 2=quick */
{
    onlineDisconnect();
    snprintf(onlineUserId, sizeof onlineUserId, "hurler-%d-%d", (int)GetRandomValue(100, 999), homeCounty);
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
    gaa_season_save_file(&seasonState, "hurling_season.sav");
}

static void seasonOpenMode(GaaSeasonMode mode)
{
    if (!gaa_season_load_file(&seasonState, "hurling_season.sav") || seasonState.sport != 0) {
        gaa_season_init(&seasonState, 0, homeCounty, 2026u);
    }
    seasonState.active_mode = mode;
    seasonSaveNow();
    seasonViewTab = 0;
    seasonNotice[0] = '\0';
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
        p2[0][i] = 0;
        pg[1][i] = game.player_goals[as][i];
        pp[1][i] = game.player_points[as][i];
        p2[1][i] = 0;
    }
    int gh = userIsHome ? game.team_goals[0] : game.team_goals[1];
    int ph = userIsHome ? game.team_points[0] : game.team_points[1];
    int ga = userIsHome ? game.team_goals[1] : game.team_goals[0];
    int pa = userIsHome ? game.team_points[1] : game.team_points[0];
    gaa_season_record_match(&seasonState, nh, na, gh, ph, 0, ga, pa, 0, pg, pp, p2);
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
    DrawText("ONLINE LOCKSTEP VS (HURLING)", cx + 24, cy + 20, 28, GOLD);
    DrawText(TextFormat("Relay server: %s", onlineServerUrl), cx + 24, cy + 60, 16, LIGHTGRAY);
    DrawText(TextFormat("Your County: %s   (Left/Right to cycle)", teamLabel(homeCounty)), cx + 24, cy + 88, 19, RAYWHITE);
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
    DrawText("Tip: pass --server ws://host:3000/hurling to connect to a LAN/remote relay.", cx + 24, cy + 364, 15, GRAY);
}

static void drawSeasonHub(int sw, int sh)
{
    int cw = 840, ch = 530, cx = sw / 2 - cw / 2, cy = sh / 2 - ch / 2;
    const char *title = seasonState.active_mode == GAA_SEASON_CHAMPIONSHIP ? "ALL-IRELAND CHAMPIONSHIP" : "NATIONAL HURLING LEAGUE - DIV 1";
    int nextH = -1, nextA = -1;
    char nextLbl[64] = "";
    int hasNext = gaa_season_next_fixture(&seasonState, &nextH, &nextA, nextLbl, sizeof nextLbl);

    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.55f));
    DrawRectangle(cx, cy, cw, ch, (Color){ 10, 18, 28, 240 });
    DrawRectangleLines(cx, cy, cw, ch, GOLD);
    DrawText(title, cx + 24, cy + 18, 28, GOLD);
    DrawText(TextFormat("Managing: %s   |   W:%d D:%d L:%d   |   [1] Fixtures  [2] Table  [3] Top Scorers",
                        teamLabel(seasonState.user_county), seasonState.wins, seasonState.draws, seasonState.losses),
             cx + 24, cy + 54, 18, SKYBLUE);

    int champ = seasonState.active_mode == GAA_SEASON_CHAMPIONSHIP ? seasonState.champ_champion : seasonState.league_champion;
    if (champ >= 0) {
        DrawRectangle(cx + 24, cy + 88, cw - 48, 48, (Color){ 28, 72, 34, 230 });
        DrawRectangleLines(cx + 24, cy + 88, cw - 48, 48, GOLD);
        DrawText(TextFormat("CHAMPIONS CROWNED: %s!   (Press N for new season)",
                            teamLabel(champ)),
                 cx + 40, cy + 101, 22, GOLD);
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
                    DrawText(TextFormat("%-18s %-13s %-14s %s", gaa_season_champ_round_name(r), teamLabel(t->home), score, teamLabel(t->away)),
                             cx + 24, y0 + 28 + row * 30, 18, isUser ? YELLOW : RAYWHITE);
                    row++;
                }
            }
        } else {
            DrawText(TextFormat("NATIONAL LEAGUE - ROUND %d / %d", seasonState.league_round + 1, GAA_SEASON_LEAGUE_ROUNDS + 1), cx + 24, y0, 20, GOLD);
            if (hasNext) DrawText(TextFormat("Next Fixture: %s  (%s v %s)", nextLbl, teamLabel(nextH), teamLabel(nextA)), cx + 24, y0 + 36, 22, YELLOW);
            if (seasonState.league_final.home >= 0 && seasonState.league_final.away >= 0) {
                const GaaBracketTie *lf = &seasonState.league_final;
                DrawText(TextFormat("League Final: %s v %s%s", teamLabel(lf->home), teamLabel(lf->away),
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
                                teamLabel(st[i].county), st[i].played, st[i].won, st[i].drawn, st[i].lost,
                                st[i].score_diff, st[i].league_points),
                     cx + 24, y0 + 30 + i * 34, 20, st[i].county == seasonState.user_county ? GOLD : RAYWHITE);
        }
    } else {
        GaaScorerStat top[8];
        int n = gaa_season_top_scorers(&seasonState, top, 8);
        DrawText("TOP SCORERS", cx + 24, y0, 20, GOLD);
        for (int i = 0; i < n; i++) {
            int tot = top[i].goals * 3 + top[i].points;
            int pi = top[i].jersey - 1;
            if (pi < 0 || pi >= GAME_TEAM_SIZE) pi = 0;
            DrawText(TextFormat("%d. %-12s #%-2d %-12s   %d-%02d (%d pts)",
                                i + 1, teamLabel(top[i].county), top[i].jersey,
                                countySurname(top[i].county, pi),
                                top[i].goals, top[i].points, tot),
                     cx + 24, y0 + 30 + i * 30, 19, RAYWHITE);
        }
        if (n == 0) DrawText("No scores recorded yet - play a match!", cx + 24, y0 + 34, 19, GRAY);
    }

    if (hasNext) {
        DrawText(TextFormat("[Enter/Space] Play: %s v %s    [S] Sim AI Round    [N] Reset    [Esc] Menu",
                            teamLabel(nextH), teamLabel(nextA)),
                 cx + 24, cy + ch - 42, 17, LIME);
    } else {
        DrawText("[S] Sim AI Round    [N] New Season    [Esc] Menu", cx + 24, cy + ch - 42, 18, LIME);
    }
}

static int menuSel = 0;
#define MENU_N 14
static void drawMenu(int sw, int sh)
{
    static const char *PASS_NAMES[3] = { "ASSISTED", "SEMI", "MANUAL" };
    /* own buffers: TextFormat keeps only four strings at a time, so with five
     * values on the menu the home county was drawn as the weather */
    char home[48], away[48], pass[48], gfx[64], wx[48], club[48];
    snprintf(home, sizeof home, "HOME: %s", teamLabel(homeCounty));
    snprintf(away, sizeof away, "AWAY: %s", teamLabel(awayCounty));
    snprintf(pass, sizeof pass, "PASS ASSIST: %s", PASS_NAMES[passAssistMode]);
    snprintf(gfx, sizeof gfx, "GRAPHICS: %s", renderCfg.name);
    snprintf(wx, sizeof wx, "WEATHER: %s", weatherCfg.name);
    snprintf(club, sizeof club, myClubSlot < 0 ? "MY CLUB" : "MY CLUB: %s", myClub.name);
    const char *items[MENU_N] = {
        "PLAY MATCH (1P VS AI)",
        "2P LOCAL MATCH",
        "ONLINE VS (NETPLAY)",
        "ALL-IRELAND CHAMPIONSHIP",
        "NATIONAL LEAGUE",
        "TRAINING",
        home,
        away,
        pass,
        "CONTROLLER TEST",
        gfx,
        wx,
        "MATCH SETTINGS",
        club
    };
    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.55f));
    DrawText("HURLING 3D", sw / 2 - MeasureText("HURLING 3D", 60) / 2, 34, 60, GOLD);
    DrawText("HURLING", sw / 2 - MeasureText("HURLING", 28) / 2, 98, 28, RAYWHITE);
    for (int i = 0; i < MENU_N; i++) {
        int w = MeasureText(items[i], 24), y = 134 + i * 33;
        if (i == menuSel) DrawRectangle(sw / 2 - 260, y - 5, 520, 33, Fade((Color){ 30, 66, 150, 255 }, 0.9f));
        if (i == 6 || i == 7) {
            CountyColors cc = teamColours(i == 6 ? homeCounty : awayCounty);
            DrawRectangle(sw / 2 - 246, y + 2, 16, 20, cc.primary);
            DrawRectangleLines(sw / 2 - 246, y + 2, 16, 20, cc.trim);
        }
        DrawText(items[i], sw / 2 - w / 2, y, 24, i == menuSel ? GOLD : RAYWHITE);
    }
    const char *st = padStatusText();
    DrawText(st, sw / 2 - MeasureText(st, 17) / 2, 608, 17, padId >= 0 ? LIME : (Color){ 255, 140, 110, 255 });
    const char *hint = (menuSel >= 6 && menuSel <= 8) ? "Left/Right or A to change county or pass assist." :
                       menuSel == 10 ? "Left/Right, A or F2: Laptop (60fps iGPU) <-> Broadcast (HDR + soft shadows)." :
                       menuSel == 11 ? "Left/Right, A or F7: Day / Dusk / Floodlit Night / Rain." :
                       menuSel == 12 ? "Match length, difficulty, assists, referee, camera, hook/block. D-pad and A are enough." :
                       menuSel == 13 ? "Name a club, pick its colours and jersey, and play with it." :
                       "Up/Down or D-pad, Enter / A to select.  F2 graphics  F3 FPS  F5 pass  F6 replay  F7 weather";
    DrawText(hint, sw / 2 - MeasureText(hint, 17) / 2, 634, 17, LIGHTGRAY);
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
        "DIFFICULTY", "ASSISTS", "MATCH LENGTH", "REFEREE", "CAMERA", "HOOK/BLOCK ASSIST",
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
    snprintf(val[3], sizeof val[3], "%s", refName[matchSettings.referee_strictness]);
    snprintf(val[4], sizeof val[4], "%s", CAM_NAMES[matchSettings.camera_preset >= 0 && matchSettings.camera_preset <= 5 ? matchSettings.camera_preset : 0]);
    snprintf(val[5], sizeof val[5], "%s%s", matchSettings.hook_block_assist ? "On" : "Off",
             matchSettings.hook_block_assist ? "" : " (today)");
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
    char *t = FileExists("settings.txt") ? LoadFileText("settings.txt") : NULL;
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
        if (strstr(t, "skin=cpu")) forceCpuSkin = 1;
        const char *hc = strstr(t, "home="); if (hc) homeCounty = ((atoi(hc + 5) % GAME_TEAM_COUNT) + GAME_TEAM_COUNT) % GAME_TEAM_COUNT;
        const char *ac = strstr(t, "away="); if (ac) awayCounty = ((atoi(ac + 5) % GAME_TEAM_COUNT) + GAME_TEAM_COUNT) % GAME_TEAM_COUNT;
        if (awayCounty == homeCounty) awayCounty = (homeCounty + 1) % GAME_TEAM_COUNT;
        const char *pa = strstr(t, "pass_assist="); if (pa) passAssistMode = Clamp(atoi(pa + 12), 0, 2);
        const char *cs = strstr(t, "club_slot="); if (cs) myClubSlot = Clamp(atoi(cs + 10), -1, GAME_TEAM_COUNT - 1);
        myClubLoad();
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
            if ((p = strstr(t, "hookblk="))) matchSettings.hook_block_assist = Clamp(atoi(p + 8), 0, 1);
        }
        UnloadFileText(t);
    }
}
static void saveSettings(void)
{
    SaveFileText("settings.txt", (char *)TextFormat("render_tier=%s\ntier_auto=%d\nquality=%d\nweather=%s\nskin=%s\nhome=%d\naway=%d\npass_assist=%d\ndiff=%d\nassists=%d\nhalflen=%d\nwind=%d\nref=%d\ncam=%d\nhookblk=%d\nclub_slot=%d\n",
                                                   gaa_render_tier_id(renderTier), tierAutoMode ? 1 : 0,
                                                   gfxQuality, gaa_weather_id(weatherMode), forceCpuSkin ? "cpu" : "gpu",
                                                   homeCounty, awayCounty, passAssistMode,
                                                   (int)matchSettings.difficulty, (int)matchSettings.assists,
                                                   matchSettings.match_minutes, matchSettings.wind,
                                                   matchSettings.referee_strictness, matchSettings.camera_preset,
                                                   matchSettings.hook_block_assist, myClubSlot));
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
/* The two graphics settings share one players file. Laptop graphics borrow the computer's own memory, so they get the
 * skins at half size (about a quarter of the memory); a graphics card gets them whole. Both get mipmaps, so a far-off
 * face does not shimmer. Checked each frame because the tier also changes by itself when a machine is too slow. */
#define SKIN_LAPTOP_PX 512
static int skinTier = -1;    /* tier the loaded skins are for */
static void syncPlayerSkins(void)
{
    if (!haveModel || !nParts || skinTier == (int)renderTier) return;
    int laptop = renderTier == GAA_RENDER_TIER_LAPTOP, bytes = 0;
    Model whole = { 0 };
    if (!laptop && skinTier >= 0) {    /* they were cut down: read the whole ones again */
        whole = LoadModel(playerGlb);
        if (whole.materialCount != homeModel.materialCount) { UnloadModel(whole); skinTier = renderTier; return; }
    }
    for (int m = 0; m < homeModel.materialCount; m++) {
        Texture2D *t = &homeModel.materials[m].maps[MATERIAL_MAP_DIFFUSE].texture, next = { 0 };
        if (t->width <= SKIN_LAPTOP_PX && !whole.materialCount) continue;    /* plain white, or small already */
        if (whole.materialCount) next = whole.materials[m].maps[MATERIAL_MAP_DIFFUSE].texture;
        else if (laptop) {
            Image im = LoadImageFromTexture(*t);
            if (im.data) {
                ImageResize(&im, SKIN_LAPTOP_PX, SKIN_LAPTOP_PX * im.height / im.width);
                next = LoadTextureFromImage(im);
                UnloadImage(im);
            }
        }
        if (next.id > 0 && next.id != t->id) { UnloadTexture(*t); *t = next; }
        if (t->width < 2) continue;
        GenTextureMipmaps(t);
        SetTextureFilter(*t, TEXTURE_FILTER_TRILINEAR);
        bytes += t->width * t->height * 4 / 3 * 4;
    }
    if (whole.materialCount) UnloadModel(whole);    /* leaves the textures, which are ours now */
    skinTier = renderTier;
    TraceLog(LOG_INFO, "GAME: player skins for %s: about %d MB of graphics memory", renderCfg.short_name, bytes >> 20);
}
static void setRenderTier(GaaRenderTier tier, int save)
{
    applyRenderTier(tier, save);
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
    stadiumWindX = weatherMode == GAA_WEATHER_RAIN ? 5.2f : weatherMode == GAA_WEATHER_FLOODLIGHT ? 3.2f :
                   weatherMode == GAA_WEATHER_OVERCAST ? 2.6f : weatherMode == GAA_WEATHER_DUSK ? 2.4f : 1.6f;
    stadiumWindZ = weatherMode == GAA_WEATHER_RAIN ? 2.8f : weatherMode == GAA_WEATHER_OVERCAST ? 1.4f : 1.1f;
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
            DrawCylinder((Vector3){ wp.x + rx * 0.28f + fx * 0.18f, 0.48f, wp.z + rz * 0.28f + fz * 0.18f }, 0.04f, 0.06f, 0.85f, 5, BLACK);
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
    DrawRectangle(x, y, 310, 196, (Color){ 0, 0, 0, 195 });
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
    if (frame == 120) { int b[] = { GAMEPAD_BUTTON_RIGHT_FACE_RIGHT }; simButtons(b, 1); TraceLog(LOG_WARNING, "SHOTS31: press B (balance on hurley)"); }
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

/* ---- --shot-technique: close-ups of the hurling skills (#1047) --------------
 * One posed fixture per action family, photographed from the side, front and
 * three-quarter at wind-up, contact and recovery. Drawing only. */
#define TECHNIQUE_ACTIONS 6
#define TECHNIQUE_PHASES 3
#define TECHNIQUE_VIEWS 3
#define BALL_SHOT_COUNT 4

/* ---- --shot-ball: close-ups of the drawn sliotar (#704) ---------------------
 *
 * The rumour that the hurling ball has a raised seam was, until the asset existed,
 * only a line in the README. It is a 73 mm ball, so at the fifteen metres the game is
 * played from it is about nine pixels and no reviewer can judge it there. This parks
 * the ball, puts a 24 degree lens 0.38 m away, turns it to four different angles and
 * writes a PNG of each, through the game's own renderer - post, shadows, lighting.
 *
 * Frames are taken two after the pose is set, because TakeScreenshot reads the frame
 * that was drawn, not the one being built (the same reason SHOT() in the other
 * scripts waits two frames).
 */
static void shotScriptBall(int frame, int *state, float *stateT, int *introDemo)
{
    static int shot = 0;   /* 0..BALL_SHOT_COUNT-1; frame at = 10 + shot * 14 */
    (void)stateT;
    if (frame == 2) {
        newMatch(); *state = ST_PLAY; *introDemo = 0; demo = 0;
        showPerf = 0; gfxQuality = 1;
        game.restart_type = GAME_RESTART_NONE; game.restart_pending = 0;
        for (int t = 0; t < 2; t++)
            for (int i = 0; i < GAME_TEAM_SIZE; i++) {
                game.players[t][i].x = t ? 55.0f : -55.0f;
                game.players[t][i].z = 30.0f + i * 0.5f;
            }
        MakeDirectory(ballShotDir);
        /* raylib's TakeScreenshot keeps only the file name - a path's directory is dropped
           and the frame lands in the working directory. Rather than pretend otherwise, the
           shot mode moves into the directory and asks for bare names. */
        if (!ChangeDirectory(ballShotDir))
            TraceLog(LOG_WARNING, "MESH sliotar cannot enter %s, frames go beside the binary", ballShotDir);
        TraceLog(LOG_INFO, "MESH sliotar shots -> %s", GetWorkingDirectory());
    }
    /* Held every frame, not just at setup: the match tick runs after this script and
       gravity would drop a ball placed in the air, which is exactly what the first
       attempt photographed. At rest on the centre spot it cannot drift. */
    game.ball.in_flight = 0;
    game.ball.x = 0.0f; game.ball.z = 0.0f;
    game.ball.height = 0.0f;
    game.ball.velocity_x = game.ball.velocity_y = game.ball.velocity_z = 0.0f;
    game.ball_team = -1; game.ball_player = -1;
    if (frame >= 10 && shot < BALL_SHOT_COUNT) {
        int at = 10 + shot * 14;
        if (frame == at) {
            ballShotRoll = shot * (PI / 2.0f);
            stadiumSetBallRoll(ballShotRoll);
            TraceLog(LOG_INFO, "SHOT sliotar %d roll %.3f rad", shot, ballShotRoll);
        }
        if (frame == at + 2) {
            char path[512];
            snprintf(path, sizeof(path), "shot-%03d.png", shot);
            TakeScreenshot(path);
            Vector3 drawn = ballDrawnPos();
            TraceLog(LOG_INFO, "MESH sliotar shot %s (dist %.2f m, fovy %.0f, ball %.3f %.3f %.3f)",
                      path, Vector3Distance(cam.position, cam.target), cam.fovy,
                      drawn.x, drawn.y, drawn.z);
            shot++;
        }
    }
    if (frame > 10 + BALL_SHOT_COUNT * 14 + 4) { CloseWindow(); exit(0); }
}

/* Drawn hurley and hand, from the CPU-skinned vertices of this look. Bone
 * marks can sit on the ball while the mesh that the camera sees does not. */
static void techniqueMeshContact(const AnimState *s, float x, float z, float yaw, Vector3 ball,
                                 float *hurleyGap, Vector3 *hurleyAt, float *handGap)
{
    Model lm = lookModel(lookOf(s));
    Vector3 wp = W(x, 0.0f, z);
    Matrix tr = MatrixMultiply(model.transform, MatrixMultiply(MatrixRotateY(yaw), MatrixTranslate(wp.x, wp.y, wp.z)));
    Matrix skin[MAX_BONES];
    float bestH = 1.0e9f, bestHand = 1.0e9f;
    Vector3 bestP = ball, boneHand = boneWorld(s, boneHandL, x, z, yaw);
    int mi, v, k, nb = MODEL_BONECOUNT(model);
    *hurleyGap = -1.0f;
    *handGap = -1.0f;
    *hurleyAt = ball;
    if (boneHurley < 0 || nb <= 0 || nb > MAX_BONES) return;
#if RAYLIB_VERSION_MAJOR < 6
    (void)lm; (void)tr; (void)skin; (void)boneHand;
    return;
#else
    /* Skin this player's own pose. The shared bone matrices and anim buffers
     * belong to whoever was drawn last, and several hurlers share a look. */
    cacheInvBind();
    for (k = 0; k < nb; k++) skin[k] = MatrixMultiply(invBind[k], trsOf(s->pose[k]));
#endif
    for (mi = 0; mi < lm.meshCount; mi++) {
        Mesh mesh = lm.meshes[mi];
        unsigned char *ids = MESH_BONE_IDS(mesh);
        if (!mesh.vertices || !ids || !mesh.boneWeights) continue;
        for (v = 0; v < mesh.vertexCount; v++) {
            float hurleyW = 0.0f, handW = 0.0f;
            Vector3 local = { 0 }, world;
            for (k = 0; k < 4; k++) {
                int b = ids[v * 4 + k];
                float w = mesh.boneWeights[v * 4 + k];
                Vector3 bind, posed;
                if (w <= 0.0f || b < 0 || b >= nb) continue;
                if (b == boneHurley) hurleyW += w;
                if (boneHandL >= 0 && b == boneHandL) handW += w;
                bind = (Vector3){ mesh.vertices[v * 3], mesh.vertices[v * 3 + 1], mesh.vertices[v * 3 + 2] };
                posed = Vector3Transform(bind, skin[b]);
                local = Vector3Add(local, Vector3Scale(posed, w));
            }
            if (hurleyW < 0.55f && handW < 0.55f) continue;
            world = Vector3Transform(local, tr);
            if (hurleyW >= 0.55f) {
                float d = Vector3Distance(world, ball);
                if (d < bestH) { bestH = d; bestP = world; }
            }
            if (handW >= 0.55f) {
                float d = Vector3Distance(world, boneHand);
                if (d < bestHand) bestHand = d;
            }
        }
    }
    if (bestH < 1.0e8f) { *hurleyGap = bestH; *hurleyAt = bestP; }
    if (bestHand < 1.0e8f) *handGap = bestHand;
}

static void techniqueWriteShot(const char *name)
{
    /* raylib 5.5 TakeScreenshot writes into the directory that was current when
     * the window opened, and keeps only the file name. Export the frame ourselves
     * so --shot-technique DIR actually lands in DIR. */
    Image img = LoadImageFromScreen();
    char path[512];
    if (techniqueShotDir && techniqueShotDir[0])
        snprintf(path, sizeof path, "%s/%s", techniqueShotDir, name);
    else
        snprintf(path, sizeof path, "%s", name);
    ExportImage(img, path);
    UnloadImage(img);
}

static void shotScriptTechnique(int frame, int *state, float *stateT, int *introDemo)
{
    static const struct { const char *name; int act, on_hurley; float speed; } ACT[TECHNIQUE_ACTIONS] = {
        { "ground_strike", GAME_ACT_GROUND_KICK, 0, 0.0f },
        { "overhead_strike", GAME_ACT_KICK, 0, 0.0f },
        { "lift", GAME_ACT_PICKUP, 0, 2.5f },
        { "solo", GAME_ACT_SOLO, 1, 6.0f },
        { "hook", GAME_ACT_HOOK, 0, 2.0f },
        { "block", GAME_ACT_BLOCK, 0, 2.0f }
    };
    static const float VIEW_YAW[TECHNIQUE_VIEWS] = { 0.0f, 90.0f, 40.0f };
    static const char *VIEW_NAME[TECHNIQUE_VIEWS] = { "side", "front", "three_quarter" };
    static const char *PHASE_NAME[TECHNIQUE_PHASES] = { "windup", "contact", "recovery" };
    const int stillFrames = TECHNIQUE_ACTIONS * TECHNIQUE_PHASES * TECHNIQUE_VIEWS * 16;
    const int runFrames = 48;
    int a, ph, v, me = 9, run = 0;
    GamePlayer *p = &game.players[0][me];
    (void)stateT;
    if (frame == 2) {
        newMatch(); *state = ST_PLAY; *introDemo = 0; demo = 0;
        showPerf = 0; gfxQuality = 1;
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        MakeDirectory(techniqueShotDir);
        techniqueFocusValid = 0;
    }
    for (int t = 0; t < 2; t++)
        for (int i = 0; i < GAME_TEAM_SIZE; i++) {
            if (t == 0 && i == me) continue;
            game.players[t][i].x = t ? 55.0f : -55.0f;
            game.players[t][i].z = 20.0f + i;
            game.players[t][i].action = GAME_ACT_NONE;
        }
    if (frame < 8) a = 0;
    else if (frame - 8 < stillFrames) a = (frame - 8) / (TECHNIQUE_PHASES * TECHNIQUE_VIEWS * 16);
    else {
        run = 1;
        a = (frame - 8 - stillFrames) / runFrames;
    }
    if (a >= TECHNIQUE_ACTIONS) { CloseWindow(); exit(0); }
    if (!run) {
        int local = frame < 8 ? 0 : (frame - 8) % (TECHNIQUE_PHASES * TECHNIQUE_VIEWS * 16);
        ph = local / (TECHNIQUE_VIEWS * 16);
        v = (local / 16) % TECHNIQUE_VIEWS;
    } else {
        ph = 1;
        v = 0;
    }
    if (frame >= 8 && ((!run && ((frame - 8) % (TECHNIQUE_PHASES * TECHNIQUE_VIEWS * 16)) == 0) ||
                       (run && ((frame - 8 - stillFrames) % runFrames) == 0)))
        memset(&as[me], 0, sizeof as[me]);
    p->facing_x = 0.0f; p->facing_z = 1.0f;
    p->vel_x = 0.0f; p->vel_z = ACT[a].speed;
    as[me].yawInit = 1; as[me].bodyYaw = as[me].faceYaw = 0.0f;
    if (!run) { p->x = 18.0f; p->z = 8.0f; }
    else if (((frame - 8 - stillFrames) % runFrames) == 0) { p->x = 18.0f; p->z = 8.0f; }
    else { p->z += ACT[a].speed * SPORTS_FIXED_DT; }
    p->action = ACT[a].act;
    /* A fresh match leaves action_released set and release_speed at 0, which
     * desiredClip treats as a swing that was hooked. Clear that so the pose
     * reaches the contact frame. After the sim has released, leave the ball
     * in flight: putting it back in the hand every frame hid the separation. */
    {
        float contact = game_action_contact(ACT[a].act);
        float dur = game_action_duration(ACT[a].act);
        float when = 0.0f;
        if (run) {
            int local = (frame - 8 - stillFrames) % runFrames;
            when = dur * (float)local / (float)(runFrames - 1);
        } else if (ACT[a].act == GAME_ACT_SOLO) {
            when = ph == 0 ? contact * 0.35f : ph == 1 ? contact : contact + 0.18f;
        } else if (ph == 0) when = contact > 0.08f ? contact * 0.35f : dur * 0.20f;
        else if (ph == 1) when = contact > 0.01f ? contact : dur * 0.45f;
        else when = dur * 0.85f;
        if (!((ACT[a].act == GAME_ACT_GROUND_KICK || ACT[a].act == GAME_ACT_KICK) &&
              when > contact + 0.001f && game.ball.in_flight && game.ball_team < 0)) {
            game.ball_team = 0; game.ball_player = me; game.ball_on_hurley = ACT[a].on_hurley;
            game.ball.in_flight = 0; game.ball.x = p->x; game.ball.z = p->z;
            game.ball.height = (ACT[a].act == GAME_ACT_GROUND_KICK || ACT[a].act == GAME_ACT_PICKUP) ? BALL_R : 1.0f;
            p->action_released = 0;
        }
    }
    p->release_speed = 28.0f;
    p->release_dx = p->facing_x;
    p->release_dz = p->facing_z;
    {
        float contact = game_action_contact(ACT[a].act);
        float dur = game_action_duration(ACT[a].act);
        if (run) {
            int local = (frame - 8 - stillFrames) % runFrames;
            p->action_time = dur * (float)local / (float)(runFrames - 1);
        } else if (ACT[a].act == GAME_ACT_SOLO) {
            /* Solo contact is the landing onto the hurley. Recovery is the hop
             * that follows, once the ball is riding the flat of the bas. */
            if (ph == 0) p->action_time = contact * 0.35f;
            else if (ph == 1) p->action_time = contact;
            else p->action_time = contact + 0.18f;
        } else if (ph == 0) p->action_time = contact > 0.08f ? contact * 0.35f : dur * 0.20f;
        else if (ph == 1) p->action_time = contact > 0.01f ? contact : dur * 0.45f;
        else p->action_time = dur * 0.85f;
    }
    if (ACT[a].act == GAME_ACT_PICKUP) {
        game.ball.x = p->x; game.ball.z = p->z + 0.66f; game.ball.height = BALL_R;
    }
    if (ACT[a].act == GAME_ACT_HOOK || ACT[a].act == GAME_ACT_BLOCK) {
        float strikeContact = game_action_contact(GAME_ACT_KICK);
        game.ball_team = 1; game.ball_player = 9;
        /* The striker faces back at him. His contact mark sits 0.74 m to his
         * right and 0.30 m behind his facing, so this offset puts that mark
         * inside the defender's reach and keeps both hurlers in frame.
         * The previous side-by-side spot left the ball 1.6 m away, past the
         * 1.30 m reach, and the defending bas stopped short. */
        game.players[1][9].x = p->x - 1.29f; game.players[1][9].z = p->z + 0.65f;
        game.players[1][9].facing_x = 0.0f; game.players[1][9].facing_z = -1.0f;
        game.players[1][9].vel_x = 0.0f; game.players[1][9].vel_z = 0.0f;
        game.players[1][9].action = GAME_ACT_KICK;
        game.players[1][9].action_released = 0;
        game.players[1][9].release_speed = 28.0f;
        game.ball.x = game.players[1][9].x; game.ball.z = game.players[1][9].z;
        game.ball.height = 1.0f;
        game.duel_kind = ACT[a].act == GAME_ACT_HOOK ? GAME_DUEL_HOOK : GAME_DUEL_BLOCK;
        game.duel_team = 0; game.duel_player = me;
        /* Reach weight rises as duel_time falls. Holding 0.18 s left the hurley short. */
        if (ph == 0) {
            game.duel_time = 0.28f;
            game.players[1][9].action_time = strikeContact * 0.45f;
            p->action_time = game_action_duration(ACT[a].act) * 0.20f;
        } else if (ph == 1) {
            game.duel_time = 0.02f;
            /* A hook meets the other hurley before the strike lands. A block
             * meets the ball as the strike arrives. */
            game.players[1][9].action_time = strikeContact;
        } else {
            game.duel_time = 0.0f;
            game.players[1][9].action_time = strikeContact + 0.12f;
        }
        if (run) {
            float contact = game_action_contact(ACT[a].act);
            game.duel_time = fmaxf(contact - p->action_time, 0.0f);
            game.players[1][9].action_time = fminf(p->action_time + 0.10f, game_action_duration(GAME_ACT_KICK));
        }
    } else {
        game.duel_kind = GAME_DUEL_NONE;
        game.duel_time = 0.0f;
    }
    techniqueCamYaw = VIEW_YAW[v];
    techniquePendingShot[0] = 0;
    if (!run && frame >= 8 && ((frame - 8) % 16) == 12) {
        snprintf(techniquePendingShot, sizeof techniquePendingShot, "technique-%s-%s-%s.png",
                 ACT[a].name, PHASE_NAME[ph], VIEW_NAME[v]);
    }
    if (run && frame >= 8 + stillFrames && ((frame - 8 - stillFrames) % 2) == 0) {
        int local = (frame - 8 - stillFrames) % runFrames;
        snprintf(techniquePendingShot, sizeof techniquePendingShot, "technique-run-%s-%02d.png",
                 ACT[a].name, local / 2);
    }
}

#define DIRECTOR_SHOT_COUNT 4

/* ---- --shot-director: what the director puts on screen for each kind of event --
 *
 * The shots are taken two frames after the event, because TakeScreenshot reads the
 * frame that was drawn. The events are fired through onGameEvent - the same call the
 * match makes when the sim emits one - so what is being photographed is the real
 * presentation path, not a mock of it. They are spaced further apart than the
 * director's holds, so each cut is a new decision rather than a refusal, and the
 * match is frozen for the run so a real goal cannot land between two scripted ones.
 */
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
        directorOn = 1; directorLock = 0; directorReset();
        MakeDirectory(directorShotDir);
        if (!ChangeDirectory(directorShotDir))
            TraceLog(LOG_WARNING, "MESH director cannot enter %s, frames go beside the binary", directorShotDir);
        TraceLog(LOG_INFO, "MESH director shots -> %s", GetWorkingDirectory());
    }
    /* The scene, held every frame. The match tick keeps writing the ball - a placement
       made once at setup had been moved to the sideline by the time the first shot was
       taken - so the ball, the players the shots frame and the referee are re-asserted
       here, after the tick and before the camera is computed. */
    /* Game coordinates run 0..2HL across the pitch and W() subtracts HL to reach the
       world, so the goal line is game x = 2HL, not game x = HL: placing the ball at
       HL - 12 put it on the centre spot and made every goal shot a shot of midfield. */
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
       before this script did. Making the snapshot agree is what actually puts the
       subject where the camera looks: without it the camera aimed at the spot this
       script chose while the picture showed the spot the tick had left behind. */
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
            TraceLog(LOG_INFO, "MESH director shot %s shot=%s cuts=%u refused=%u cam %.1f %.1f %.1f -> %.1f %.1f %.1f fovy %.0f",
                      path, bc_shot_name(director.shot), director.cuts, director.refused,
                      cam.position.x, cam.position.y, cam.position.z,
                      cam.target.x, cam.target.y, cam.target.z, cam.fovy);
            shot++;
        }
    }
    if (frame > at[DIRECTOR_SHOT_COUNT - 1] + 40) { CloseWindow(); exit(0); }
}

#define REPLAY_SHOT_COUNT 4

/* ---- --shot-replay: what the replay puts on screen -------------------------------
 *
 * The ring records the match, so this plays two seconds of hurling first and then
 * replays it: one frame per angle at the automatic speed, and a fourth at quarter
 * speed once the angle is locked, because "slow-mo works" and "the angles are
 * pickable" are two different claims and each deserves a picture.
 */
static int replayShotMode;
static const char *replayShotDir;
static void shotScriptReplay(int frame, int *state, float *stateT, int *introDemo)
{
    static int shot;
    (void)stateT;
    if (frame == 2) {
        newMatch(); *state = ST_PLAY; *introDemo = 1; demo = 1;
        showPerf = 0; gfxQuality = 1; camMode = 0; directorOn = 0;
        replayAutoAllowed = 0;
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        game.ball.x = 2.0f * HL - 22.0f; game.ball.z = HW; game.ball.height = BALL_R;
        game.ball.in_flight = 0; game.ball_team = -1; game.ball_player = -1;
        game.players[0][9].x = game.ball.x - 1.2f; game.players[0][9].z = game.ball.z + 0.8f;
        game.players[1][4].x = game.ball.x + 1.6f; game.players[1][4].z = game.ball.z - 0.7f;
        MakeDirectory(replayShotDir);
        if (!ChangeDirectory(replayShotDir))
            TraceLog(LOG_WARNING, "MESH replay cannot enter %s, frames go beside the binary", replayShotDir);
        TraceLog(LOG_INFO, "MESH replay shots -> %s", GetWorkingDirectory());
    }
    if (frame == 140 && !replayActive) {
        replayStart();
        TraceLog(LOG_INFO, "MESH replay start ring=%d frames", replayCount);
    }
    if (replayActive && shot < REPLAY_SHOT_COUNT) {
        int at = 146 + shot * 10;
        if (frame == at) {
            if (shot > 0) rp_next_angle(&replayState);
            if (shot == 3) rp_cycle_speed(&replayState);   /* x0.5 -> x0.25 */
        }
        if (frame == at + 2) {
            char path[64];
            snprintf(path, sizeof path, "shot-%03d.png", shot);
            TakeScreenshot(path);
            TraceLog(LOG_INFO, "MESH replay shot %s angle=%s speed=%s locked=%d cuts=%u t=%.2f cam %.1f %.1f %.1f",
                      path, rp_angle_name(replayState.angle), rp_speed_label(replayState.speed),
                      replayState.locked, replayState.angleCuts, replayState.elapsed,
                      cam.position.x, cam.position.y, cam.position.z);
            shot++;
        }
    }
    if (frame > 200) { CloseWindow(); exit(0); }
}

#define LOWER_SHOT_COUNT 4

/* ---- --shot-lower: the lower-third cards -----------------------------------------
 *
 * Two frames of one card (mid-slide and settled) and two more events: a yellow card
 * after the goal card has gone, and a substitution fired *while* the yellow card is
 * still on screen - the takeover is a rule of the module, so it gets a picture rather
 * than a sentence in a commit message.
 */
static int lowerShotMode;
static const char *lowerShotDir;
static void shotScriptLower(int frame, int *state, float *stateT, int *introDemo)
{
    static const GameEvent events[3] = { GAME_EVENT_GOAL, GAME_EVENT_YELLOW_CARD, GAME_EVENT_SUBSTITUTION };
    static const int fireAt[3] = { 12, 120, 210 };
    static const int shotAt[LOWER_SHOT_COUNT] = { 18, 34, 128, 216 };
    static int shot;
    (void)stateT;
    if (frame == 2) {
        newMatch(); *state = ST_PLAY; *introDemo = 1; demo = 1;
        showPerf = 0; gfxQuality = 1; camMode = 0; directorOn = 0;
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        game.ball.x = 2.0f * HL - 18.0f; game.ball.z = HW; game.ball.height = BALL_R;
        game.ball.in_flight = 0;
        game.ball_team = 0; game.ball_player = 9;
        game.players[0][9].x = game.ball.x - 0.4f; game.players[0][9].z = game.ball.z + 0.3f;
        MakeDirectory(lowerShotDir);
        if (!ChangeDirectory(lowerShotDir))
            TraceLog(LOG_WARNING, "MESH lower cannot enter %s, frames go beside the binary", lowerShotDir);
        TraceLog(LOG_INFO, "MESH lower shots -> %s", GetWorkingDirectory());
    }
    /* Hold the scene: the tick moves the carrier, and a card is evidence either way,
       but a stable frame makes the two shots of one card comparable. Positions go into
       simPrevGame as well, because that is what the renderer interpolates from. */
    game.sim_paused = 1;
    game.ball_team = 0; game.ball_player = 9;
    /* At midfield, because the capture camera is the broadcast side view and it looks at
       the middle of the pitch: play at the goal line would be off the bottom of the frame
       and the card would hang over empty grass. */
    game.ball.x = HL + 5.0f; game.ball.z = HW + 1.0f; game.ball.height = BALL_R;
    game.ball.in_flight = 0;
    /* Everyone else stands where the kick-off formation put them: a pitch of players in
       the shape they were told to take is a picture of hurling, and a lattice invented by
       a capture script is a picture of a capture script. */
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
    for (int i = 0; i < 3; ++i)
        if (frame == fireAt[i]) {
            TraceLog(LOG_INFO, "MESH lower fire event=%s", bc_event_name(directorKind(events[i])));
            onGameEvent(events[i]);
        }
    if (shot < LOWER_SHOT_COUNT && frame == shotAt[shot]) {
        char path[64];
        snprintf(path, sizeof path, "shot-%03d.png", shot);
        TakeScreenshot(path);
        TraceLog(LOG_INFO, "MESH lower shot %s title=\"%s\" sub=\"%s\" env=%.2f shown=%u interrupted=%u",
                  path, lowerThird.title, lowerThird.subtitle, lt_envelope(&lowerThird),
                  lowerThird.shown, lowerThird.interrupted);
        shot++;
    }
    if (frame > 250) { CloseWindow(); exit(0); }
}

/* ---- --shot-setpiece: the six restarts, one frame each ---------------------------
 *
 * Spaced far enough apart that each caption also *leaves* before the next one begins: a
 * picture of a caption that is still up proves it was shown, not that it goes away.
 */
static int setPieceShotMode;
static const char *setPieceShotDir;
static void shotScriptSetPiece(int frame, int *state, float *stateT, int *introDemo)
{
    static const int types[6] = { GAME_RESTART_FREE, GAME_RESTART_65M, GAME_RESTART_SIDELINE,
                                  GAME_RESTART_PENALTY, GAME_RESTART_KICKOUT, GAME_RESTART_THROW_IN };
    static const int shotAt[6] = { 40, 170, 300, 430, 560, 690 };
    const int first = 10, gap = 130;
    static int shot;
    (void)stateT;
    if (frame == 2) {
        newMatch(); *state = ST_PLAY; *introDemo = 1; demo = 1;
        showPerf = 0; gfxQuality = 1; camMode = 0; directorOn = 0;
        MakeDirectory(setPieceShotDir);
        /* raylib's TakeScreenshot keeps only the file name and writes it into the
           working directory, so the shot mode moves into the directory first. The run
           that published nothing is why the log now says whether the file is there. */
        if (!ChangeDirectory(setPieceShotDir))
            TraceLog(LOG_WARNING, "MESH setpiece cannot enter %s, frames go beside the binary", setPieceShotDir);
        TraceLog(LOG_INFO, "MESH setpiece shots -> %s", GetWorkingDirectory());
    }
    game.sim_paused = 1;
    game.ball.x = HL + 5.0f; game.ball.z = HW + 1.0f; game.ball.height = BALL_R;
    game.ball_team = 0; game.ball_player = 5;
    simPrevGame.ball.x = game.ball.x; simPrevGame.ball.z = game.ball.z;
    simPrevGame.ball.height = game.ball.height;
    for (int team = 0; team < GAME_MATCH_SIDE_COUNT; ++team)
        for (int slot = 0; slot < GAME_TEAM_SIZE; ++slot) {
            simPrevGame.players[team][slot].x = game.players[team][slot].x;
            simPrevGame.players[team][slot].z = game.players[team][slot].z;
        }
    /* The restart the game reports is what the caption follows: the capture only sets
       the state the game would have set, it does not call the caption directly. */
    if (frame >= first) {
        int idx = (frame - first) / gap;
        if (idx < 6) {
            game.restart_pending = 1;
            game.restart_type = types[idx];
            game.restart_time = 1.2f;
        } else {
            game.restart_pending = 0;
            game.restart_type = GAME_RESTART_NONE;
        }
    }
    setPieceWatch();
    if (shot < 6 && frame == shotAt[shot]) {
        char path[512];
        snprintf(path, sizeof path, "shot-%03d.png", shot);
        TakeScreenshot(path);
        TraceLog(LOG_INFO, "MESH setpiece shot %s exists=%d kind=%s title=%s taker=\"%s\" alpha=%.2f shown=%u",
                  path, (int)FileExists(path), sp_name(setPiece.kind), sp_title(setPiece.kind),
                  setPiece.taker, sp_alpha(&setPiece), setPiece.shown);
        shot++;
    }
    if (frame > 740) { CloseWindow(); exit(0); }
}

/* ---- --broadcast-demo: one continuous passage, for the video ---------------------
 *
 * #705's acceptance asks for a continuous passage showing the cuts, a replay and the
 * overlays in sequence. None of that can be proved by a still, so this mode just plays
 * hurling: a real match, the director cutting, automatic replays after scores, the cards
 * and the restart captions, with the control legend hidden because it is a broadcast and
 * not a screenshot. The recording itself is ffmpeg over an X server in CI; the game only
 * has to be watchable and to say, at the end, what it showed.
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
    /* A 45-second passage may contain no goal, and the replay is half of what this video
       exists to show, so the demo asks for one at 20 s and 36 s if the match has not given
       it one. That is a presentation choice about a recording, not a rule of the game: it
       starts a replay, it does not change the match. */
    {
        static int asked;
        double at = asked == 0 ? 20.0 : asked == 1 ? 36.0 : 1e9;
        if (sinceStart >= at && !replayActive) {
            replayStart();
            TraceLog(LOG_INFO, "BROADCAST demo asks for replay %d at t=%.1f", asked + 1, sinceStart);
            asked++;
        }
    }
    if (frame % 300 == 0 && frame) {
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

/* ---- --shot-breaks: the half-time and full-time sequences -----------------------
 *
 * Four frames: a break with only its first line up, the same break with every line, then
 * the full-time sequence twice over. The first frame is the one that matters - the point
 * of a sequence is that it arrives, not that it is a block of text.
 */
static int breakShotMode;

/* AI-vs-AI spectator (demo) presentation gate: true only for a watched demo match
   that no capture script owns. Recorder runs (demo=1, directorLock=0) qualify;
   --screenshots/shot scripts/bench/training/human modes never do. */
static int spectatorMatchMode(void)
{
    return demo && !training && !local2P && !onlineActive && !benchMode &&
           !shotsScriptMode && !directorShotMode && !lowerShotMode &&
           !setPieceShotMode && !breakShotMode && !broadcastDemoMode && !showControls &&
           !ballShot && !techniqueShot && !replayShotMode;
}
static const char *breakShotDir;
static void shotScriptBreaks(int frame, int *state, float *stateT, int *introDemo)
{
    /* t = 0.6 s: the first line is fully in and the second has not started, which is the
       frame that proves the sequence arrives rather than appearing all at once. */
    static const int shotAt[4] = { 34, 140, 424, 560 };
    static int shot;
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
    }
    game.sim_paused = 1;
    if (frame == 10) startPeriodBreak(PB_HALF_TIME);
    if (frame == 400) startPeriodBreak(PB_FULL_TIME);
    if (shot < 4 && frame == shotAt[shot]) {
        /* Export the frame to a path of our choosing. TakeScreenshot keeps only the file
           name and writes into raylib's base path, which is how a run that thought it had
           photographed four breaks published none. */
        char path[512];
        snprintf(path, sizeof path, "%s/shot-%03d.png", breakShotDir, shot);
        {
            Image img = LoadImageFromScreen();
            ExportImage(img, path);
            UnloadImage(img);
        }
        TraceLog(LOG_INFO, "MESH period shot %s exists=%d kind=%s t=%.2f alpha=%.2f headline=\"%s\"",
                  path, (int)FileExists(path), pb_kind_name(periodSeq.kind), periodSeq.t,
                  pb_alpha(&periodSeq), periodSeq.headline);
        shot++;
    }
    if (frame > 620) { CloseWindow(); exit(0); }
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
        game.steps_carried = 2; game.step_time = 1.2f;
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
        game.restart_pending = 1; game.restart_type = GAME_RESTART_FREE;
        game.ball_team = 0; game.ball_player = me;
        game_select_player(&game, me);
        game.players[0][me].x = 110; game.players[0][me].z = 40; game.players[0][me].facing_x = 1;
        game.players[0][me].action = GAME_ACT_NONE;
        camMode = 5;
    }
    if (frame == 390) TakeScreenshot("/opt/cursor/artifacts/v34_free.png");
    if (frame == 410) {
        game.restart_pending = 0; game.ball_team = -1; game.ball_player = -1;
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
    /* step ring: green/white on 1-2, orange on 3, red on 4-5, then the overcarry free */
    if (frame == 536) {
        scenarioCarry(0, me, 100.0f, 42.0f);
        for (int t = 0; t < 2; t++) for (int i = 0; i < GAME_TEAM_SIZE; i++) {
            if (t == 0 && i == me) continue;
            game.players[t][i].x = 6.0f + (float)i * 1.1f;
            game.players[t][i].z = t ? 6.0f : 78.0f;
        }
        game.players[0][me].facing_x = 1; game.players[0][me].facing_z = 0;
        game.players[0][me].action = GAME_ACT_NONE;
        camMode = 5;
        pad.axis[0] = 0; pad.axis[1] = 0;
    }
    /* keep him running so the carry cycle is on screen, not a freeze */
    if (frame >= 538 && frame < 576) pad.axis[0] = 0.85f;
    if (frame >= 540 && frame <= 556) {
        game.ball_team = 0; game.ball_player = me;
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        game.steps_carried = 3; game.step_time = 0.4f;
        game.event = GAME_EVENT_NONE; game.event_time = 0;
        game.players[0][me].action = GAME_ACT_NONE;
        game_select_player(&game, me);
    }
    if (frame == 552) TakeScreenshot("v35_ring_orange_3.png");
    if (frame >= 558 && frame <= 574) {
        game.ball_team = 0; game.ball_player = me;
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        game.steps_carried = 5; game.step_time = 0.5f;
        game.event = GAME_EVENT_NONE; game.event_time = 0;
        game.players[0][me].action = GAME_ACT_NONE;
        game_select_player(&game, me);
    }
    if (frame == 570) TakeScreenshot("v35_ring_red_5.png");
    if (frame == 576) { pad.axis[0] = 0; pad.axis[1] = 0; }
    if (frame >= 578 && frame <= 604) {
        game.ball_team = 0; game.ball_player = me;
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
        game.ball_team = 0; game.ball_player = me;
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        game.players[0][me].x = 100.0f; game.players[0][me].z = 42.0f;
        game.players[0][me].facing_x = 1.0f; game.players[0][me].facing_z = 0.0f;
        game.players[0][me].action = GAME_ACT_NONE;
        game.steps_carried = 5; game.step_time = GAME_STEP_LENGTH - 0.12f;
        game_select_player(&game, me);
        kick.move_x = 1.0f;
        game_update(&game, kick, 0.1f);
        camMode = 1;
    }
    if (frame == 628) TakeScreenshot("v35_overcarry_free.png");
    if (frame >= 634 && frame <= 668) {
        float dur = game_action_duration(GAME_ACT_CATCH);
        game.ball_team = 0; game.ball_player = me;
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
static void shotScriptMotion(int frame, int *state, float *stateT, int *introDemo)
{
    int me = 9, t, i;
    GamePlayer *p = &game.players[0][me];
    AnimState *s = &as[me];
    float head;
    static float phaseMark = -1;
    if (frame == 1) {
        newMatch(); *state = ST_PLAY; *introDemo = 0; demo = 0;
        gfxQuality = 1; camMode = 5; camSide = 1; showPerf = 0; simPad(1);
        game.restart_pending = 0; game.restart_type = GAME_RESTART_NONE;
        game.ball_team = -1; game.ball_player = -1;
        game.ball.x = 4.0f; game.ball.z = 4.0f; game.ball.height = BALL_R; game.ball.in_flight = 0;
        game_select_player(&game, me);
        printf("MOTION skin %s clips %d bones %d attrib-id %d attrib-wt %d\n",
               gpuSkin ? "GPU" : "CPU", animCount, haveModel ? MODEL_BONECOUNT(model) : 0,
               skinShader.locs[SHADER_LOC_VERTEX_BONEIDS], skinShader.locs[SHADER_LOC_VERTEX_BONEWEIGHTS]);
        fflush(stdout);
        if (gpuSkin && (skinShader.locs[SHADER_LOC_VERTEX_BONEIDS] != 7 ||
                        skinShader.locs[SHADER_LOC_VERTEX_BONEWEIGHTS] != 8))
            motionBad("skin attributes are not on the mesh VAO locations 7 and 8");
    }
    for (t = 0; t < 2; t++) for (i = 0; i < GAME_TEAM_SIZE; i++) {
        if (t == 0 && (i == me || i == 0)) continue;
        if (frame >= 1090 && t == 0 && i >= 1 && i <= 4) continue;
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
            printf("MESH foot-vert range skinned %.3f m cpu-buffer %.3f m\n", footHi - footLo, gpuSkin ? -1.0f : bufHi - bufLo);
            fflush(stdout);
            if (footHi - footLo < 0.08f) motionBad("skinned foot vertex did not move through the gait");
            if (!gpuSkin && bufHi - bufLo < 0.08f) motionBad("CPU vertex buffer did not move through the gait");
            if (getenv("GF_QUICK")) motionDone = 1;
        }
        fflush(stdout);
        if (head < 1.15f) motionBad("head has folded");
        if (boneHead >= 0 && s->pose[boneHead].translation.x != s->pose[boneHead].translation.x) motionBad("pose not finite");
    }
    if (frame == 80) phaseMark = 0.0f;
    if (frame > 80 && frame <= 115) {
        static float prevPhase = -1.0f;
        static int prevClip = -1;
        if (frame > 81 && s->clip == prevClip && isfinite(s->runPhase) && isfinite(prevPhase)) {
            float d = s->runPhase - prevPhase;
            if (d < 0.0f && s->clip >= 0 && s->clip < C_COUNT) d += clipLen(s->clip);
            if (d > 0.0f && d < 0.5f) phaseMark += d;
        }
        prevPhase = s->runPhase;
        prevClip = s->clip;
    }
    if (frame == 115 && phaseMark < 0.20f)
        motionBad("gait phase did not advance");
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
        snprintf(name, sizeof name, "hurling_%s_%d.png", getenv("GF_GRIP_SHOT"), frame);
        TakeScreenshot(name);
    }
    if (getenv("GF_GRIP_SHOT") && frame == 660) motionDone = 1;
    /* scrub the contact actions so the sliotar meets the hurley bas across solo, jab lift, ground strike, fist and swing strike */
    if (frame >= 670 && frame < 920) {
        static const int scrubActs[5] = {
            GAME_ACT_SOLO, GAME_ACT_PICKUP, GAME_ACT_GROUND_KICK, GAME_ACT_HANDPASS, GAME_ACT_KICK
        };
        int slice = (frame - 670) / 50;
        int act = scrubActs[slice < 0 ? 0 : (slice > 4 ? 4 : slice)];
        float lu = (float)((frame - 670) % 50) / 50.0f;
        float dur;
        if (game.ball_team != 0) scenarioCarry(0, me, p->x, p->z);
        game.ball_on_hurley = (act == GAME_ACT_SOLO);
        p->action_released = 1;
        p->action = act;
        dur = game_action_duration(act);
        p->action_time = fmaxf(0.0f, lu * dur * 0.80f - 0.04f);
        camHands = 1; camMode = 5; pad.axis[0] = (act == GAME_ACT_SOLO) ? 0.35f : 0.15f;
        if (frame > 671) {
            /* ballDrawPos is the previous frame, which was this same action just before a slice boundary */
            static int prevAct = -1;
            static float bestSoloBas = 99, bestPickupBas = 99, bestGroundBas = 99, bestFist = 99, bestStrikeBas = 99, tossGap = 0;
            Vector3 bas = hurleyBasWorld(s, p, poseYaw(s, p));
            float basDist = Vector3Distance(bas, ballDrawPos);
            if (prevAct == GAME_ACT_SOLO) bestSoloBas = fminf(bestSoloBas, basDist);
            if (prevAct == GAME_ACT_PICKUP) bestPickupBas = fminf(bestPickupBas, basDist);
            if (prevAct == GAME_ACT_GROUND_KICK) bestGroundBas = fminf(bestGroundBas, basDist);
            if (prevAct == GAME_ACT_HANDPASS && boneHandR >= 0) {
                int h = actionFoot[GAME_ACT_HANDPASS] >= 0 ? actionFoot[GAME_ACT_HANDPASS] : boneHandR;
                float gap = Vector3Distance(boneWorld(s, h, p->x, p->z, poseYaw(s, p)), ballDrawPos);
                bestFist = fminf(bestFist, gap);
                if (p->action == GAME_ACT_HANDPASS && p->action_time < game_action_contact(GAME_ACT_HANDPASS)) tossGap = fmaxf(tossGap, p->action_time > 0.5f * game_action_contact(GAME_ACT_HANDPASS) ? gap : 0.0f);
            }
            if (prevAct == GAME_ACT_KICK) bestStrikeBas = fminf(bestStrikeBas, basDist);
            prevAct = act;
            if (frame == 919) {
                printf("MOTION contact solo-bas %.2f pickup-bas %.2f ground-bas %.2f fist %.2f strike-bas %.2f\n",
                       bestSoloBas, bestPickupBas, bestGroundBas, bestFist, bestStrikeBas);
                fflush(stdout);
                if (bestSoloBas > 0.25f) motionBad("solo sliotar did not meet the hurley bas");
                if (bestPickupBas > 0.25f) motionBad("jab lift sliotar did not meet the hurley bas");
                if (bestGroundBas > 0.25f) motionBad("ground strike sliotar did not meet the hurley bas");
                if (bestFist > 0.30f) motionBad("handpass left the striking hand");
                if (tossGap < 0.20f) motionBad("handpass is a throw: the sliotar never left the hand before the slap");
                if (bestStrikeBas > 0.25f) motionBad("swing strike sliotar did not meet the hurley bas");
            }
        }
    }
    if (frame >= 930 && frame < 1000) {
        float u = (float)(frame - 930) / 70.0f;
        float dur = game_action_duration(GAME_ACT_CATCH);
        if (game.ball_team != 0) scenarioCarry(0, me, p->x, p->z);
        p->action = GAME_ACT_CATCH; p->action_released = 1;
        p->action_time = u * dur * 0.9f;
        camHands = 1; camMode = 5;
    }
    if (frame >= 1010 && frame < 1080) {
        GamePlayer *k = &game.players[0][0];
        float u = (float)(frame - 1010) / 70.0f;
        float dur = game_action_duration(GAME_ACT_CATCH);
        k->x = p->x; k->z = p->z + 2.0f; k->facing_x = 1; k->facing_z = 0;
        scenarioCarry(0, 0, k->x, k->z);
        k->action = GAME_ACT_CATCH; k->action_released = 1; k->action_time = u * dur * 0.9f;
        game_select_player(&game, 0);
        camMode = 5; camHands = 1;
    }
    if (frame == 1005) {
        head = s->pose[boneHead].translation.y;
        if (head < 1.15f) motionBad("catch folded the carrier");
        printf("MOTION catch head %.2f\n", head); fflush(stdout);
    }
    if (frame == 1090) {
        float hy = as[0].pose[boneHead].translation.y;
        printf("MOTION keeper head %.2f\n", hy); fflush(stdout);
        if (hy < 0.7f) motionBad("keeper folded");
        game_select_player(&game, me);
        camMode = 1; camHands = 0;
    }
    /* a few outfield players running together, so this is not only one isolated body */
    if (frame >= 1090 && frame < 1210) {
        int k;
        float march = (float)(frame - 1090) * 0.12f;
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
    if (frame == 1210) {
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
    int nb = haveModel ? MODEL_BONECOUNT(model) : 0;
    if (fminf(dl, dr) > 0.20f) {
        fprintf(stderr, "ball is %.3f m from the nearer wrist (%s)\n", fminf(dl, dr), tag);
        exit(2);
    }
    if (boneHurley < 0 && nb >= 52 && s->speed < 4.0f && (dl > 0.22f || dr > 0.22f)) {
        fprintf(stderr, "standing carry should use both hands (%s: L %.3f R %.3f)\n", tag, dl, dr);
        exit(2);
    }
    if (boneHurley >= 0 && s->speed < 4.0f && dl > 0.22f) {
        fprintf(stderr, "standing carry left hand did not hold sliotar (%s: L %.3f R %.3f)\n", tag, dl, dr);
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
        showMarkers = fc->screen_state == ST_PLAY && !fc->intro_demo && !demo && !techniqueShot;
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
        showMarkers = fc->screen_state == ST_PLAY && !fc->intro_demo && !demo && !techniqueShot;
        double w0 = GetTime();
        drawWorld(fc->world_dt);
        EndMode3D();
        tWorld = GetTime() - w0 - tSkin;
    }
    double h0 = GetTime();
    if (fc->screen_state == ST_INTRO) drawTitle(fc->sw, fc->sh, fc->state_time, fc->shot_title);
    else if (fc->screen_state == ST_MENU) drawMenu(fc->sw, fc->sh);
    else if (fc->screen_state == ST_SETTINGS) drawSettings(fc->sw, fc->sh);
    else if (fc->screen_state == ST_CLUB) drawClubScreen(fc->sw, fc->sh);
    else if (fc->screen_state == ST_ONLINE) drawOnlineLobby(fc->sw, fc->sh);
    else if (fc->screen_state == ST_SEASON) drawSeasonHub(fc->sw, fc->sh);
    else if (!ballShot && !techniqueShot) { drawHUD(fc->sw, fc->sh); if (training) drawTrainingHUD(fc->sw, fc->sh); }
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

/* GF_CLOSEUP=1: review footage from beside the play instead of from the stand (#1047). It follows the man on the
 * ball, or the nearest man to a loose one, so every lift, strike, hook and catch of a recorded match can be judged
 * at body size. Drawing only: the match is the same one the broadcast camera shows. GF_CLOSEUP=10.5-14 looks at
 * empty sky outside those seconds of the half, so a contest late in a match can be reached quickly, and
 * GF_CLOSEUP=10.5-14/180 looks from the far side of the pitch. A last /0 or /1 stays on that side's goalkeeper. */
static void closeupCamera(const char *window)
{
    static Vector3 at;
    float from = 0.0f, to = 0.0f, turn = 0.0f;
    int keeper = 0, given = sscanf(window, "%f-%f/%f/%d", &from, &to, &turn, &keeper);
    static int have = 0;
    static const GamePlayer *on;
    static float left;
    Vector3 want = { ballDrawPos.x, 1.0f, ballDrawPos.z };
    float best = 1.0e9f;
    int t, i;
    if (game.ball_team >= 0 && game.ball_player >= 0)
        want = W(game.players[game.ball_team][game.ball_player].x, 1.0f, game.players[game.ball_team][game.ball_player].z);
    else for (t = 0; t < 2; t++) for (i = 0; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *p = &game.players[t][i];
        Vector3 w = W(p->x, 1.0f, p->z);
        float d = Vector3Distance(w, (Vector3){ ballDrawPos.x, 1.0f, ballDrawPos.z });
        if (!p->off && d < best) { best = d; if (d < 7.0f) want = w; }
    }
    /* and with a man who has struck it until his swing is over, so the finish is seen too */
    if (game.ball_team >= 0 && game.ball_player >= 0) { on = &game.players[game.ball_team][game.ball_player]; left = 0.0f; }
    else if (on) {
        if (on->action != GAME_ACT_NONE) left = clockT + 0.35f;
        if (clockT < left && clockT > left - 0.4f) want = W(on->x, 1.0f, on->z);
    }
    if (given >= 4) want = W(game.players[keeper & 1][0].x, 1.0f, game.players[keeper & 1][0].z);
    at = have && Vector3Distance(at, want) < 14.0f ? Vector3Lerp(at, want, 0.24f) : want;
    have = 1;
    cam.position = Vector3Add((Vector3){ at.x, 2.0f, at.z }, Vector3RotateByAxisAngle((Vector3){ 1.2f, 0.0f, 5.6f }, (Vector3){ 0, 1, 0 }, turn * DEG2RAD));
    cam.target = (Vector3){ at.x, 1.05f, at.z };
    cam.fovy = 34.0f;
    if (given >= 2 && (clockT < from || clockT > to)) {
        cam.position = (Vector3){ 0.0f, 400.0f, 0.0f };
        cam.target = (Vector3){ 0.1f, 500.0f, 0.0f };
    }
}

static void render_frame(const GameState *sim, float alpha, const GaaRenderConfig *cfg)
{
    if (getenv("GF_CLOSEUP")) closeupCamera(getenv("GF_CLOSEUP"));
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
            float periodSecs = gaa_period_seconds(gaa_profile_hurling(), game.half);
            /* #825 match length: 35 min/half = today's clock; extra time stays
             * 10-minute periods whatever the half length. */
            if (game.half <= 2) periodSecs *= matchSettings.match_minutes / 35.0f;
            if (!game.shootout_active && clockT >= periodSecs) {
                clockT = 0;
                if (game.half == 1) {
                    game_start_half(&game, 2);
                    halfTimeBanner = 3.5f;
                    startPeriodBreak(PB_HALF_TIME);
                    sfxPlay(SND_WHISTLE_LONG, 1.0f);
                    commentarySay(0, "Half-time whistle... and we're back for the second half.");
                } else if (game.half == 2) {
                    if (game.extra_time_enabled && game_is_level(&game)) {
                        game_start_extra_time(&game, 1);
                        halfTimeBanner = 3.5f;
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
                    startPeriodBreak(PB_EXTRA_TIME);
                    sfxPlay(SND_WHISTLE_LONG, 1.0f);
                    commentarySay(0, "Second period of extra time underway!");
                } else {
                    if (game_is_level(&game)) {
                        game_start_shootout(&game);
                        halfTimeBanner = 3.5f;
                        startPeriodBreak(PB_SHOOTOUT);
                        sfxPlay(SND_WHISTLE_LONG, 1.0f);
                        commentarySay(0, "Still level after extra time! 65-metre shootout!");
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
                commentarySay(0, "%s win the 65m shootout %d-%d!", teamName(game.shootout_winner),
                              game.shootout_score[0], game.shootout_score[1]);
            }
}

// Deterministic AI-vs-AI match recording (#1030) shared across all three sports.
#define MREC_SPORT_ENUM "hurling-3d"
#define MREC_BALL_ASSET "assets/sliotar.glb"
#define MREC_AWAY_ASSET "assets/hurler_away.glb"
#define MREC_EXTRA_ASSET "assets/hurler_home.glb"
#define MREC_ASSET_PREFIX "Hurling_3d/"
#define MREC_SETPIECE_STEP(dt_) do { (void)(dt_); setPieceWatch(); } while (0)
#include "../../shared/sports_core/match_recorder.h"

int main(int argc, char **argv)
{
    { int mrecEarlyRc = recEarlyParse(argc, argv); if (mrecEarlyRc) return mrecEarlyRc; }
    int shots = 0, skipIntro = 0, bench = 0, simHashTicks = -1, cliQuality = -1, cliTier = -1, cliWeather = -1, shots31 = 0, shots34 = 0, shotsMotion = 0, startTraining = 0;
    const char *recordPath = NULL, *recordMotion = NULL;
    int clubFromFile = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--screenshots") == 0) shots = 1;
        else if (strcmp(argv[i], "--model") == 0 && i + 1 < argc) playerGlb = argv[++i];
        else if (strcmp(argv[i], "--shots-motion") == 0) shotsMotion = 1, skinBanner = 1, skipIntro = 1;
        else if (strcmp(argv[i], "--record-motion") == 0 && i + 1 < argc) { recordMotion = argv[++i]; shotsMotion = 1; skinBanner = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--demo") == 0) cmdDemo = demo = 1, skipIntro = 1;
        else if (strcmp(argv[i], "--cpu-skin") == 0) forceCpuSkin = 1;
        else if (strcmp(argv[i], "--club-profile") == 0 && i + 1 < argc) {   /* #707 show a saved club as the home team */
            if (!hurling_club_profile_load_file(&myClub, argv[++i])) { fprintf(stderr, "--club-profile: %s is not a club profile\n", argv[i]); return 2; }
            clubFromFile = 1;
        }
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
        else if (strcmp(argv[i], "--passing") == 0 && i + 1 < argc) passingByRules = !strcmp(argv[++i], "rules");      /* #831: compare with the learned passing */
        else if (strcmp(argv[i], "--bench-skip") == 0 && i + 1 < argc) benchSkip = atoi(argv[++i]);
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
        else if (strcmp(argv[i], "--shot-ball") == 0 && i + 1 < argc) { ballShotDir = argv[++i]; ballShot = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--shot-technique") == 0 && i + 1 < argc) { techniqueShotDir = argv[++i]; techniqueShot = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--shot-director") == 0 && i + 1 < argc) { directorShotDir = argv[++i]; directorShotMode = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--shot-replay") == 0 && i + 1 < argc) { replayShotDir = argv[++i]; replayShotMode = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--shot-lower") == 0 && i + 1 < argc) { lowerShotDir = argv[++i]; lowerShotMode = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--shot-setpiece") == 0 && i + 1 < argc) { setPieceShotDir = argv[++i]; setPieceShotMode = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--shot-breaks") == 0 && i + 1 < argc) { breakShotDir = argv[++i]; breakShotMode = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--broadcast-demo") == 0) { broadcastDemoMode = 1; skipIntro = 1; }
        else if (strcmp(argv[i], "--shots31") == 0) shots31 = 1, skipIntro = 1;
        else if (strcmp(argv[i], "--shots32") == 0) shots31 = 2, skipIntro = 1;
        else if (strcmp(argv[i], "--shots34") == 0) shots34 = 1, skipIntro = 1;
        /* #828 frame-time governor */
        else if (strcmp(argv[i], "--gov-off") == 0) govOff = 1;
        else if (strcmp(argv[i], "--gov-on") == 0) govForce = 1;
        else if (strcmp(argv[i], "--gov-pin") == 0 && i + 1 < argc) govPin = atoi(argv[++i]);
        else if (strcmp(argv[i], "--bench-report") == 0) benchReport = 1;
        else if (strcmp(argv[i], "--training") == 0) startTraining = 1, skipIntro = 1;
        else if (strcmp(argv[i], "--server") == 0 && i + 1 < argc) snprintf(onlineServerUrl, sizeof onlineServerUrl, "%s", argv[++i]);
        else if (strcmp(argv[i], "--no-intro") == 0) skipIntro = 1;
        else if (strcmp(argv[i], "--record-intro") == 0 && i + 1 < argc) recordPath = argv[++i];
    }
    if (simHashTicks >= 0) return gaa_dump_sim_hash("hurling", simHashTicks);
    if (benchReport && !bench) bench = 600, benchMode = 1, skipIntro = 1;
    if (recordPath) SetTraceLogLevel(LOG_WARNING);
    if (!recordMatchPath) ChangeDirectory(GetApplicationDirectory());
    if (!recordMatchPath) loadSettings();
    if (clubFromFile) myClubSlot = homeCounty;
    /* #828 frame-time governor: active in interactive play by default; bench
     * and screenshot runs keep fixed quality unless --gov-on forces it (the
     * capture paths must stay deterministic). */
    {
        int capture = shots31 || shots34 || shotsMotion || ballShot || techniqueShot || bench;
        fg_init(&fgov, FG_STEP_COUNT - 1);
        if (govOff || (capture && !govForce)) fg_set_enabled(&fgov, 0);
        if (govPin >= 0) fg_pin(&fgov, govPin);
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
    unsigned int flags = FLAG_WINDOW_RESIZABLE;
    if (!bench && !shots && !shots31 && !shots34 && !shotsMotion && !recordPath && !recordMatchPath) flags |= FLAG_VSYNC_HINT;
    if (renderCfg.msaa_hint || gfxQuality == 2) flags |= FLAG_MSAA_4X_HINT;
    SetConfigFlags(flags);
    InitWindow(recordMatchPath ? s_rec.width : 1280, recordMatchPath ? s_rec.height : 720, "Hurling 3D");
    SetExitKey(KEY_NULL);
    if (!recordMatchPath) ChangeDirectory(GetApplicationDirectory());
    SetTargetFPS(bench ? 0 : 60);
    padLoadMappings();
    SetRandomSeed(7);
    rlSetClipPlanes(0.3, 2600.0);

    for (int i = 0; i < C_COUNT; i++) clipIdx[i] = -1;
    if (!FileExists(playerGlb) && FileExists("assets/hurler_home.glb")) playerGlb = "assets/hurler_home.glb";
    if (FileExists(playerGlb)) {
        model = LoadModel(playerGlb);
        anims = LoadModelAnimations(playerGlb, &animCount);
        for (int i = 0; i < animCount; i++) {
            for (int k = 0; k < C_COUNT; k++)
                if (strcmp(anims[i].name, CLIP_NAMES[k]) == 0 && IsModelAnimationValid(model, anims[i])) clipIdx[k] = i;
        }
        haveModel = model.meshCount > 0 && MODEL_BONECOUNT(model) <= MAX_BONES;
        loadParts(playerGlb);
        for (int k = 0; k < C_COUNT; k++) if (clipIdx[k] < 0) { haveModel = 0; TraceLog(LOG_WARNING, "GAME: clip '%s' missing", CLIP_NAMES[k]); }
        homeModel = model;
        homeAnims = anims;
        if (haveModel && !nParts && FileExists(awayPlayerGlb)) {
            int awayCount = 0;
            awayModel = LoadModel(awayPlayerGlb);
            awayAnims = LoadModelAnimations(awayPlayerGlb, &awayCount);
            if (awayModel.meshCount > 0 &&
                MODEL_BONECOUNT(awayModel) == MODEL_BONECOUNT(homeModel) &&
                awayCount == animCount) {
                haveAwayModel = 1;
            } else {
                TraceLog(LOG_WARNING, "GAME: away hurler model is incompatible; using the home model with a blue tint");
                if (awayAnims) UnloadModelAnimations(awayAnims, awayCount);
                if (awayModel.meshCount > 0) UnloadModel(awayModel);
                awayAnims = NULL;
                awayModel = (Model){ 0 };
            }
        }
    }
    if (!haveAwayModel) { awayModel = homeModel; awayAnims = homeAnims; }
    model = homeModel;
    anims = homeAnims;
    stadiumInit();
    syncPlayerSkins();
    /* #920 strict sidecar (validated + atomic) before the rig bones resolve:
     * the hurley socket below reads its bone from the applied sidecar. */
    loadHurlingMotionSidecar(playerGlb);
    if (haveModel) {
        boneFootL = findBone("L_foot"); boneFootR = findBone("R_foot");
        boneHandL = findBone("L_hand"); boneHandR = findBone("R_hand"); boneHead = findBone("head");
        bonePelvis = findBone("hips");
        /* Anatomical mapping, matching the headless motion validator: spine is
         * the lower torso, chest is the upper. The live game previously swapped
         * these names, so shadow, lean and cradle used different bones from
         * `make test-motion-model`. */
        boneSpine = findBone("spine");
        boneSpine1 = findBone("chest");
        boneThighL = findBone("L_thigh"); boneThighR = findBone("R_thigh");
        boneCalfL = findBone("L_shin"); boneCalfR = findBone("R_shin");
        boneToeL = boneFootL; boneToeR = boneFootR;
        boneArmUL = findBone("L_arm"); boneArmUR = findBone("R_arm");
        boneArmLL = findBone("L_fore"); boneArmLR = findBone("R_fore");
        boneMidL = boneMidR = boneThumbL = boneThumbR = -1;
        {
            const char *hurleyBone = "hurley";
            if (hurlingSidecarLoaded) {
                int s;
                for (s = 0; s < hurlingSidecar.n_sockets; s++)
                    if (!strcmp(hurlingSidecar.socket_name[s], "hurley"))
                        hurleyBone = hurlingSidecar.socket_bone[s];
            }
            boneHurley = findBone(hurleyBone);
        }
        if (boneHurley < 0) {
            TraceLog(LOG_ERROR, "GAME: hurley joint missing from the player model");
            haveModel = 0;
        }
        scratch = anims[clipIdx[C_IDLE]];
        scratchPosePtr[0] = scratchPose;
#if RAYLIB_VERSION_MAJOR >= 6
        scratch.keyframeCount = 1; scratch.keyframePoses = scratchPosePtr;
#else
        scratch.frameCount = 1; scratch.framePoses = scratchPosePtr;
#endif
        detectContacts();
        /* #920: sidecar contact timing/durations over the AME fallback rows
         * (detectContacts re-inits the bridge above). Presentation only. */
        hurling_motion_apply_meta(&hurlingMotionBridge, hurlingSidecarLoaded ? &gMotionMeta : NULL);
        buildHurlingPoseDatabase();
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
            hurling_motion_matcher(matchModelLoaded ? &matchModel : NULL, matchMode);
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
                dec = ai_acceptance_decision("hurling");
                if (!ap) {
                    const char *acc = ai_acceptance_model("hurling");
                    if (acc) {
                        static char accPath[256];
                        snprintf(accPath, sizeof accPath, "../shared/sports_core/models/%s", acc);
                        ap = accPath;
                    }
                }
                if (aiMode != AI_ML_MODE_RULE && !aiModelPath && !ai_acceptance_mode_ok("hurling", aiMode)) {
                    TraceLog(LOG_WARNING, "GAME: tactical AI mode %s not accepted for hurling after gate review (%s); staying on rule",
                             aiModeNames[aiMode], dec ? dec : "no decision");
                    aiMode = AI_ML_MODE_RULE;
                }
                if (aiMode != AI_ML_MODE_RULE) {
                    if (!ap) {
                        TraceLog(LOG_WARNING, "GAME: no accepted tactical model for hurling (%s); staying on rule",
                                 dec ? dec : "no decision");
                    } else {
                        aiModelLoaded = ai_ml_load(ap, &aiModel);
                        if (!aiModelLoaded)
                            TraceLog(LOG_WARNING, "GAME: AI model missing/refused (%s); %s tactical AI falls back to rule",
                                     ap, aiModeNames[aiMode]);
                    }
                }
                hurling_ai_matcher(aiModelLoaded ? &aiModel : NULL, aiMode);
                if (aiMode != AI_ML_MODE_RULE)
                    TraceLog(LOG_INFO, "GAME: tactical AI mode %s%s (model %s)", aiModeNames[aiMode],
                             aiModelLoaded ? "" : " (rule fallback)", ap ? ap : "none accepted");
            }
            if (matchMode != AM_MATCH_DATABASE)
                TraceLog(LOG_INFO, "GAME: motion matching mode %s%s", modeNames[matchMode],
                         matchModelLoaded ? "" : " (database fallback)");
        }
        initPlayerRig();
        pickFootProbe();
        attachBoneAttributes(&model);
        if (haveLit) for (int m = 0; m < model.materialCount; m++) model.materials[m].shader = gpuSkin ? skinShader : litShader;
        homeModel = model;
        if (haveAwayModel) {
            model = awayModel;
            attachBoneAttributes(&model);
            if (haveLit) for (int m = 0; m < model.materialCount; m++) model.materials[m].shader = gpuSkin ? skinShader : litShader;
            awayModel = model;
            model = homeModel;
        }
        snapshotKitColors();
        TraceLog(LOG_INFO, "GAME: %d clips loaded, %d bones", C_COUNT, MODEL_BONECOUNT(model));
    }
    for (int k = 0; k < KIT_COUNT; k++) {
        const char *tp = TextFormat("assets/textures/kit_%s.png", KIT_FILES[k]);
        if (FileExists(tp)) {
            kits[k] = LoadTexture(tp);
            GenTextureMipmaps(&kits[k]);
            SetTextureFilter(kits[k], TEXTURE_FILTER_TRILINEAR);
        }
    }
    rebuildTeamKits();
    for (int i = 0; i < N_CHAR; i++) { as[i].clip = C_IDLE; as[i].prevClip = -1; as[i].blend = 1; }
    sfxInit(recordPath == NULL && !recordMatchPath);
    replayAutoAllowed = !(bench || shots || shots31 || shots34 || shotsMotion || recordPath != NULL || replayShotMode || lowerShotMode || setPieceShotMode || breakShotMode);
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
    /* A capture script owns the camera; so does a player who picked a camera mode.
       An AI-vs-AI match is watched rather than played, so it gets direction by
       default - F8 turns it off. */
    directorLock = shots || shots31 || shots34 || shotsMotion || ballShot || techniqueShot || replayShotMode || lowerShotMode || setPieceShotMode || breakShotMode;
    shotsScriptMode = shots || shots31 || shots34 || shotsMotion || ballShot || techniqueShot || replayShotMode || bench;
    directorOn = demo && !directorLock;
    if (startTraining) newTraining();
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
        float dt = (shots || shots31 || shots34 || shotsMotion || rec || bench || ballShot || techniqueShot || directorShotMode || replayShotMode || lowerShotMode || setPieceShotMode || breakShotMode) ? ((rec || shotsMotion) ? 1.0f / 30.0f : SPORTS_FIXED_DT) : GetFrameTime();
        tSkin = tUpdate = tWorld = tHud = tSwap = 0; skinnedThisFrame = 0;
        frame++;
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
        if (shots31 == 1) shotScript31(frame, &state, &stateT, &introDemo);
        if (shots31 == 2) shotScript32(frame, &state, &stateT, &introDemo);
        if (shots34) shotScript34(frame, &state, &stateT, &introDemo);
        if (shotsMotion) shotScriptMotion(frame, &state, &stateT, &introDemo);
        if (ballShot) shotScriptBall(frame, &state, &stateT, &introDemo);
        if (techniqueShot) shotScriptTechnique(frame, &state, &stateT, &introDemo);
        int confirm = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || padAnyConfirm();
        if (IsKeyPressed(KEY_F1) || padPressed(GAMEPAD_BUTTON_MIDDLE_LEFT)) showControls = !showControls;
        if (IsKeyPressed(KEY_F11)) ToggleFullscreen();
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
        if (IsKeyPressed(KEY_F6) && state == ST_PLAY && !training) {
            if (replayActive) replayStop();
            else replayStart();
        }
        if (IsKeyPressed(KEY_F7)) cycleWeather(1, 1);
        if (IsKeyPressed(KEY_F8) && !directorLock) {
            directorOn = !directorOn;
            if (!directorOn) directorReset();
            commentarySay(0, "Broadcast direction %s", directorOn ? "on" : "off");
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
                if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_UP) || stickUp) menuSel = (menuSel + MENU_N - 1) % MENU_N;
                if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_DOWN) || stickDown) menuSel = (menuSel + 1) % MENU_N;
                int leftP = IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_LEFT) || stickL;
                int rightP = IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || stickR;
                if (menuSel == 6 && (leftP || rightP)) {
                    homeCounty = (homeCounty + (rightP ? 1 : GAME_TEAM_COUNT - 1)) % GAME_TEAM_COUNT;
                    if (homeCounty == awayCounty) homeCounty = (homeCounty + (rightP ? 1 : GAME_TEAM_COUNT - 1)) % GAME_TEAM_COUNT;
                    newMatch(); saveSettings();
                }
                if (menuSel == 7 && (leftP || rightP)) {
                    awayCounty = (awayCounty + (rightP ? 1 : GAME_TEAM_COUNT - 1)) % GAME_TEAM_COUNT;
                    if (awayCounty == homeCounty) awayCounty = (awayCounty + (rightP ? 1 : GAME_TEAM_COUNT - 1)) % GAME_TEAM_COUNT;
                    newMatch(); saveSettings();
                }
                if (menuSel == 8 && (leftP || rightP)) {
                    passAssistMode = (passAssistMode + (rightP ? 1 : 2)) % 3;
                    game.pass_assist_mode = passAssistMode;
                    saveSettings();
                }
                if (menuSel == 10 && (leftP || rightP)) toggleRenderTier(1);
                if (menuSel == 11 && (leftP || rightP)) cycleWeather(rightP ? 1 : -1, 1);
            }
            if (confirm && !showControls) {
                if (menuSel == 0) { local2P = 0; onlineActive = 0; seasonActive = 0; newMatch(); demo = cmdDemo; state = ST_PLAY; introDemo = 0; stateT = 0; commentarySay(0, "Welcome to HQ - %s against %s, and the ball is in.", teamName(0), teamName(1)); }
                else if (menuSel == 1) { local2P = 1; onlineActive = 0; seasonActive = 0; newMatch(); demo = 0; state = ST_PLAY; introDemo = 0; stateT = 0; commentarySay(0, "2P Local Match: %s v %s!", teamName(0), teamName(1)); }
                else if (menuSel == 2) { local2P = 0; seasonActive = 0; onlineDisconnect(); state = ST_ONLINE; stateT = 0; snprintf(onlineStatus, sizeof onlineStatus, "Ready. Press H to host or J to join."); }
                else if (menuSel == 3) { local2P = 0; onlineActive = 0; seasonOpenMode(GAA_SEASON_CHAMPIONSHIP); state = ST_SEASON; stateT = 0; }
                else if (menuSel == 4) { local2P = 0; onlineActive = 0; seasonOpenMode(GAA_SEASON_LEAGUE); state = ST_SEASON; stateT = 0; }
                else if (menuSel == 5) { local2P = 0; onlineActive = 0; seasonActive = 0; newTraining(); demo = 0; state = ST_PLAY; introDemo = 0; stateT = 0; commentarySay(0, "Training: balance, hand-pass and strike at will. The sliotar comes back to you."); }
                else if (menuSel == 6) {
                    homeCounty = (homeCounty + 1) % GAME_TEAM_COUNT;
                    if (homeCounty == awayCounty) homeCounty = (homeCounty + 1) % GAME_TEAM_COUNT;
                    newMatch(); saveSettings();
                }
                else if (menuSel == 7) {
                    awayCounty = (awayCounty + 1) % GAME_TEAM_COUNT;
                    if (awayCounty == homeCounty) awayCounty = (awayCounty + 1) % GAME_TEAM_COUNT;
                    newMatch(); saveSettings();
                }
                else if (menuSel == 8) { passAssistMode = (passAssistMode + 1) % 3; game.pass_assist_mode = passAssistMode; saveSettings(); }
                else if (menuSel == 9) showControls = 1;
                else if (menuSel == 10) toggleRenderTier(1);
                else if (menuSel == 11) cycleWeather(1, 1);
                else if (menuSel == 12) { state = ST_SETTINGS; stateT = 0; settingsSel = 0; }
                else if (menuSel == 13) { state = ST_CLUB; stateT = 0; clubSel = 0; clubTyping = 0; clubSquad = 0; }
                confirm = 0;
            }
        }
        if (state == ST_CLUB && clubSquad) {
            static float squadStickHeld = 0;
            float sy = padAxis(GAMEPAD_AXIS_LEFT_Y), sx = padAxis(GAMEPAD_AXIS_LEFT_X);
            int stick = 0, back = IsKeyPressed(KEY_ESCAPE) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
            if (clubTyping) {
                if (squadTypeName(confirm, back)) { clubTyping = 0; squadSave(MY_PLAYERS_FILE); }
            } else {
                if (fabsf(sy) > 0.6f || fabsf(sx) > 0.6f) { if (squadStickHeld <= 0) { stick = 1; squadStickHeld = 0.22f; } else squadStickHeld -= dt; }
                else squadStickHeld = 0;
                if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_UP) || (stick && sy < -0.6f)) squadSel = (squadSel + GAME_TEAM_SIZE - 1) % GAME_TEAM_SIZE;
                if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_DOWN) || (stick && sy > 0.6f)) squadSel = (squadSel + 1) % GAME_TEAM_SIZE;
                int step = (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || (stick && sx > 0.6f)) -
                           (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_LEFT) || (stick && sx < -0.6f));
                if (step) { squadStep(squadSel, step); squadSave(MY_PLAYERS_FILE); }
                if (confirm) {
                    clubTyping = 1;
                    snprintf(clubTyped, sizeof clubTyped, "%s", myPlayers[squadSel]);
                    while (GetCharPressed() > 0) { }
                } else if (back) clubSquad = 0;
            }
            confirm = 0;
        } else if (state == ST_CLUB && clubTyping) {
            if (clubTypeName(confirm, IsKeyPressed(KEY_ESCAPE) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT))) {
                clubTyping = 0;
                hurling_club_profile_save_file(&myClub, MY_CLUB_FILE);
            }
            confirm = 0;
        } else if (state == ST_CLUB) {
            static float clubStickHeld = 0;
            float sy = padAxis(GAMEPAD_AXIS_LEFT_Y), sx = padAxis(GAMEPAD_AXIS_LEFT_X);
            int stick = 0;
            if (fabsf(sy) > 0.6f || fabsf(sx) > 0.6f) { if (clubStickHeld <= 0) { stick = 1; clubStickHeld = 0.28f; } else clubStickHeld -= dt; }
            else clubStickHeld = 0;
            if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_UP) || (stick && sy < -0.6f)) clubSel = (clubSel + MY_CLUB_ROWS - 1) % MY_CLUB_ROWS;
            if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_DOWN) || (stick && sy > 0.6f)) clubSel = (clubSel + 1) % MY_CLUB_ROWS;
            int step = (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || (stick && sx > 0.6f)) -
                       (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A) || padPressed(GAMEPAD_BUTTON_LEFT_FACE_LEFT) || (stick && sx < -0.6f));
            if (step && clubSel < 5) {
                clubStep(clubSel, step);
                hurling_club_profile_save_file(&myClub, MY_CLUB_FILE);
                saveSettings();
                rebuildTeamKits();
            }
            if (confirm && clubSel == 5) { clubSquad = 1; squadSel = 0; }
            else if (confirm && clubSel == 1) {
                clubTyping = 1;
                snprintf(clubTyped, sizeof clubTyped, "%.*s", MY_CLUB_NAME_MAX, myClub.name);
                while (GetCharPressed() > 0) { }
            } else if (IsKeyPressed(KEY_ESCAPE) || padPressed(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT)) { state = ST_MENU; stateT = 0; }
            confirm = 0;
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
                case 3: matchSettings.referee_strictness = (matchSettings.referee_strictness + d + 3) % 3; break;
                case 4: matchSettings.camera_preset = (matchSettings.camera_preset + d + 6) % 6; break;
                case 5: matchSettings.hook_block_assist = matchSettings.hook_block_assist ? 0 : 1; break;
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
                gaa_season_init(&seasonState, 0, homeCounty, (unsigned int)(GetTime() * 1000.0) + 1u);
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
            if (replayActive && IsKeyPressed(KEY_SPACE)) replayStop();
            if (replayActive && IsKeyPressed(KEY_R)) rp_cycle_speed(&replayState);
            if (replayActive && IsKeyPressed(KEY_V)) rp_next_angle(&replayState);
            if (replayActive && IsKeyPressed(KEY_B)) rp_release_angle(&replayState);
            if (spectatorMatchMode()) {
                if (IsKeyPressed(KEY_C)) specCamPref = tcs_pref_next(specCamPref);
                if (IsKeyPressed(KEY_M)) hMapMode = hMapMode ? 0 : 1;
            } else {
                if (IsKeyPressed(KEY_C)) camMode = (camMode + 1) % CAM_COUNT;
                if (!(game.restart_pending && game.restart_type == GAME_RESTART_KICKOUT)) {
                    if (padPressed(GAMEPAD_BUTTON_LEFT_FACE_UP)) camMode = (camMode + 1) % CAM_COUNT;
                    if (padPressed(GAMEPAD_BUTTON_LEFT_FACE_DOWN)) camMode = (camMode + CAM_COUNT - 1) % CAM_COUNT;
                }
                for (int k = 0; k < CAM_COUNT; k++) if (IsKeyPressed(KEY_ONE + k)) camMode = k;
                if (IsKeyPressed(KEY_M)) hMapMode = hMapMode ? 0 : 1;
            }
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
            if (IsKeyPressed(KEY_ESCAPE) && !showControls) {
                if (replayActive) replayStop();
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
        /* The director capture freezes the match so the only events on screen are the
           ones the script fires: a random real goal between two scripted shots would
           silently change which cut a frame shows. */
        game.sim_paused = paused || frozen || fullTime || directorShotMode;
        if (replayActive) {
            /* Wall time in, replay time out: the clock runs at the chosen speed, the
               automatic angle cut counts wall time. */
            rp_advance(&replayState, dt, 1);
            replayClock = replayState.elapsed;
            if (replayState.angle != replayShownAngle) {
                replayShownAngle = replayState.angle;
                TraceLog(LOG_INFO, "REPLAY angle=%s cut=%u t=%.2f", rp_angle_name(replayState.angle),
                         replayState.angleCuts, replayState.elapsed);
            }
            if (replayState.speed != replayShownSpeed) {
                replayShownSpeed = replayState.speed;
                TraceLog(LOG_INFO, "REPLAY speed=%s", rp_speed_label(replayState.speed));
            }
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
                        unpackOnlineMask(bits[0], &i0, &sw0);
                        unpackOnlineMask(bits[1], &i1, &sw1);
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
                if (techniqueShot) {
                    /* Stills hold a phase. Once a strike is past its contact,
                     * the match tick releases the sliotar so the flight is the
                     * sim's, not a drawn parabola. The script puts the pose back
                     * after the tick. */
                    GamePlayer *striker = &game.players[0][9];
                    int releasedNow = (striker->action == GAME_ACT_GROUND_KICK || striker->action == GAME_ACT_KICK) &&
                                      striker->action_time > game_action_contact(striker->action) + 0.001f;
                    simPrevValid = 0;
                    simRenderAlpha = 1.0f;
                    if (releasedNow) {
                        GameInput hold = { 0 };
                        float keepX = striker->x, keepZ = striker->z;
                        float keepT = striker->action_time;
                        int keepAct = striker->action;
                        striker->release_dx = striker->facing_x;
                        striker->release_dz = striker->facing_z;
                        if (striker->release_speed < 1.0f) striker->release_speed = 28.0f;
                        game_update(&game, hold, dt);
                        striker->x = keepX; striker->z = keepZ;
                        striker->action = keepAct;
                        striker->action_time = keepT;
                        striker->action_released = 1;
                    }
                } else if (shots || shots31 || shots34 || shotsMotion || rec) {
                    simPrevValid = 0;
                    simRenderAlpha = 1.0f;
                    game_update(&game, in, dt);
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

        /* The director capture runs after the match tick: it holds the scene the shots
           are framed on, and holding it before the tick let the tick move it again. */
        if (directorShotMode) shotScriptDirector(frame, &state, &stateT, &introDemo);
        if (replayShotMode) shotScriptReplay(frame, &state, &stateT, &introDemo);
        if (lowerShotMode) shotScriptLower(frame, &state, &stateT, &introDemo);
        if (setPieceShotMode) shotScriptSetPiece(frame, &state, &stateT, &introDemo);
        if (breakShotMode) shotScriptBreaks(frame, &state, &stateT, &introDemo);
        if (broadcastDemoMode) shotScriptBroadcastDemo(frame, (double)GetTime(), &state, &stateT, &introDemo);
        directorShot = bc_director_update(&director, BC_EVENT_NONE, dt, directorAllowCut());
        lt_update(&lowerThird, dt);
        if (!replayActive) setPieceWatch();
        pb_update(&periodSeq, dt);
        const char *shot = NULL;
        if (state == ST_INTRO) shot = introCamera(stateT, dt);
        else if (state == ST_MENU) { float a = stateT * 0.05f; cam.position = (Vector3){ sinf(a) * 120.0f, 45.0f, cosf(a) * 95.0f }; cam.target = (Vector3){ 0, 3, 0 }; cam.fovy = 50; }
        else updateCamera(dt);

        frameRenderCtx.sw = GetScreenWidth();
        frameRenderCtx.sh = GetScreenHeight();
        frameRenderCtx.world_dt = paused || frozen ? 0.0f : (replayActive ? dt * 0.55f : dt);
        frameRenderCtx.paused = paused;
        frameRenderCtx.screen_state = state;
        frameRenderCtx.intro_demo = introDemo;
        frameRenderCtx.state_time = stateT;
        frameRenderCtx.shot_title = shot;
        syncPlayerSkins();
        render_frame(&game, simRenderAlpha, &renderCfg);
        if (techniqueShot && techniquePendingShot[0]) {
            /* TakeScreenshot and LoadImageFromScreen read the frame just drawn. */
            if (getenv("GF_TECH_DUMP")) {
                const GamePlayer *dp = &game.players[0][9];
                const AnimState *ds = &as[9];
                float yaw = poseYaw(ds, dp);
                float drawX = techniqueFocusValid ? techniqueFocusX : dp->x;
                float drawZ = techniqueFocusValid ? techniqueFocusZ : dp->z;
                Vector3 bas = hurleyBasWorld(ds, dp, yaw);
                Vector3 flat = hurleyFlatWorld(ds, dp, yaw);
                Vector3 handL = boneWorld(ds, boneHandL, drawX, drawZ, yaw);
                Vector3 handR = boneWorld(ds, boneHandR, drawX, drawZ, yaw);
                Vector3 handle = boneWorld(ds, boneHurley, drawX, drawZ, yaw);
                float meshGap = -1.0f, handMesh = -1.0f;
                Vector3 meshAt = ballDrawPos;
                bas.x += drawX - dp->x; bas.z += drawZ - dp->z;
                flat.x += drawX - dp->x; flat.z += drawZ - dp->z;
                techniqueMeshContact(ds, drawX, drawZ, yaw, ballDrawPos, &meshGap, &meshAt, &handMesh);
                fprintf(stderr,
                        "TECHDUMP %s act=%d t=%.3f ball=%.3f,%.3f,%.3f bas=%.3f,%.3f,%.3f flat=%.3f,%.3f,%.3f "
                        "handle=%.3f,%.3f,%.3f handL=%.3f,%.3f,%.3f handR=%.3f,%.3f,%.3f hop=%.3f gait=%.3f speed=%.2f "
                        "ball_bas=%.3f ball_flat=%.3f mesh_gap=%.3f mesh=%.3f,%.3f,%.3f hand_mesh=%.3f draw=%.3f,%.3f\n",
                        techniquePendingShot, dp->action, dp->action_time,
                        ballDrawPos.x, ballDrawPos.y, ballDrawPos.z,
                        bas.x, bas.y, bas.z, flat.x, flat.y, flat.z,
                        handle.x, handle.y, handle.z,
                        handL.x, handL.y, handL.z, handR.x, handR.y, handR.z,
                        hurleyHop(ds, NULL), ds->gait, ds->speed,
                        Vector3Distance(ballDrawPos, bas), Vector3Distance(ballDrawPos, flat),
                        meshGap, meshAt.x, meshAt.y, meshAt.z, handMesh, drawX, drawZ);
            }
            techniqueWriteShot(techniquePendingShot);
            techniquePendingShot[0] = 0;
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
        if (bench) {
            if (frame == 60) benchT0 = GetTime();
            if (frame > 60) {
                benchSum[0] += tFrame; benchSum[1] += tUpdate; benchSum[2] += tSkin; benchSum[3] += tWorld; benchSum[4] += tSwap; benchSum[5] += skinnedThisFrame; benchN++;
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
                printf("BENCH tier=%s quality=%s skin=%s frames=%d avg_fps=%.1f frame=%.2fms update=%.2f skin=%.2f world=%.2f gpu+swap=%.2f chars=%.1f\n",
                       gaa_render_tier_id(renderTier), QUALITY_NAMES[gfxQuality], gpuSkin ? "GPU" : "CPU", benchN, benchN / el, benchSum[0] / benchN * 1000, benchSum[1] / benchN * 1000,
                       benchSum[2] / benchN * 1000, benchSum[3] / benchN * 1000, benchSum[4] / benchN * 1000, benchSum[5] / benchN);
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
                    printf("BENCH_REPORT game=hurling device=\"%s\" gl=\"%s\" raylib=%d.%d.%d res=%dx%d tier=%s quality=%s skin=%s gov=%s gov_step=%d frames=%d avg_fps=%.1f "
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
                motionMp4 = am_capture_open_video_pipe(recordMotion, rw, rh, 30);
            }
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
    if (haveAwayModel) {
        UnloadModelAnimations(awayAnims, animCount);
        UnloadModel(awayModel);
    }
    if (anims) UnloadModelAnimations(anims, animCount);
    if (homeModel.meshCount > 0) UnloadModel(homeModel);
    for (int k = 0; k < KIT_COUNT; k++) if (kits[k].id != 0) UnloadTexture(kits[k]);
    free(homeOrigColors); homeOrigColors = NULL;
    free(awayOrigColors); awayOrigColors = NULL;
    unloadPostTarget();
    CloseWindow();
    return 0;
}
