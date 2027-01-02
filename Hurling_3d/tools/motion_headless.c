/* Headless Hurling 3D motion, IK, hip-smoothing, and hurley-sliotar contact check.
 * Includes ../src/main.c directly so tests exercise the actual pose/IK/contact code. */
#define main hurling_game_main
#include "../src/main.c"
#undef main

#include <errno.h>
#include <sys/stat.h>
#include "../../TurboTumble64/deps/raylib-5.5/src/external/cgltf.h"
#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define HM_MKDIR(p) _mkdir(p) /* #827 portable mkdir (POSIX 2-arg form is not on Windows) */
#define HM_GETPID() _getpid()
#else
#include <unistd.h>
#define HM_MKDIR(p) mkdir(p, 0700)
#define HM_GETPID() getpid()
#endif

#if RAYLIB_VERSION_MAJOR >= 6
int main(void)
{
    fprintf(stderr, "Headless validator requires raylib 5.5.\n");
    return 2;
}
#else

static double headlessClock = 1.0;
double GetTime(void) { return headlessClock; }

static char SIDECAR_CASE_MODEL[1024];
static char SIDECAR_CASE_JSON[1024];

static char *read_text_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    char *text;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) <= 0 || n > 16 * 1024 * 1024 ||
        fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    text = (char *)malloc((size_t)n + 1);
    if (!text) { fclose(f); return NULL; }
    if (fread(text, 1, (size_t)n, f) != (size_t)n) { free(text); fclose(f); return NULL; }
    fclose(f);
    text[n] = '\0';
    return text;
}

static int write_text_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    size_t n = strlen(text);
    int ok;
    if (!f) return 0;
    ok = fwrite(text, 1, n, f) == n;
    if (fclose(f) != 0) ok = 0;
    return ok;
}

static int copy_file(const char *src, const char *dst)
{
    FILE *in = fopen(src, "rb"), *out;
    unsigned char buf[8192];
    size_t n;
    int ok = 1;
    if (!in) return 0;
    out = fopen(dst, "wb");
    if (!out) { fclose(in); return 0; }
    while ((n = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, n, out) != n) { ok = 0; break; }
    if (ferror(in)) ok = 0;
    if (fclose(in) != 0) ok = 0;
    if (fclose(out) != 0) ok = 0;
    return ok;
}

static int refresh_content_hash(char *text)
{
    char digest[65];
    char *field, *value;
    if (!motion_sidecar_content_digest(text, digest)) return 0;
    field = strstr(text, "\"content_sha256\"");
    if (!field || !(value = strchr(field, ':'))) return 0;
    ++value;
    while (*value == ' ' || *value == '\t' || *value == '\n' || *value == '\r') ++value;
    if (*value++ != '\"' || strlen(value) < 65 || value[64] != '\"') return 0;
    memcpy(value, digest, 64);
    return 1;
}

static char *copy_text(const char *text)
{
    size_t n = strlen(text) + 1;
    char *copy = (char *)malloc(n);
    if (copy) memcpy(copy, text, n);
    return copy;
}

static int replace_once(char **text, const char *before, const char *after)
{
    char *at = strstr(*text, before);
    size_t old_n = strlen(before), new_n = strlen(after), prefix_n, suffix_n;
    char *next;
    if (!at) return 0;
    prefix_n = (size_t)(at - *text);
    suffix_n = strlen(at + old_n);
    next = (char *)malloc(prefix_n + new_n + suffix_n + 1);
    if (!next) return 0;
    memcpy(next, *text, prefix_n);
    memcpy(next + prefix_n, after, new_n);
    memcpy(next + prefix_n + new_n, at + old_n, suffix_n + 1);
    free(*text);
    *text = next;
    return 1;
}

static int sidecar_defaults_restored(const ActionClip *defaults)
{
    return !hurlingSidecarLoaded && hurlingSidecar.n_actions == 0 &&
           fabsf(sidecarStrideScaleMax - GA_LEG_MAX_STRIDE_SCALE) < 1e-6f &&
           fabsf(sidecarStrideSpeedMin - 1.0f) < 1e-6f &&
           fabsf(sidecarStrideSpeedRef - 6.0f) < 1e-6f &&
           memcmp(ACTION_CLIPS, defaults, sizeof(ActionClip) * GAME_ACT_COUNT) == 0;
}

static int run_sidecar_case(const char *label, const char *text, int expect_loaded,
                            const ActionClip *defaults)
{
    if (text) {
        if (!write_text_file(SIDECAR_CASE_JSON, text)) return 0;
    } else {
        remove(SIDECAR_CASE_JSON);
    }
    loadHurlingMotionSidecar(SIDECAR_CASE_MODEL);
    if (expect_loaded) {
        if (!hurlingSidecarLoaded || strcmp(hurlingSidecar.sport, "hurling") != 0 ||
            ACTION_CLIPS[GAME_ACT_KICK].contactBy != 5) {
            fprintf(stderr, "sidecar case %s expected load: loaded=%d sport=%s contact=%d\n",
                    label, hurlingSidecarLoaded, hurlingSidecar.sport,
                    ACTION_CLIPS[GAME_ACT_KICK].contactBy);
            return 0;
        }
    } else if (!sidecar_defaults_restored(defaults)) {
        fprintf(stderr, "sidecar case %s did not restore all compiled defaults\n", label);
        return 0;
    }
    printf("sidecar_case name=%s result=ok\n", label);
    return 1;
}

static int run_rejected_mutation(const char *label, const char *base,
                                 const char *before, const char *after,
                                 const ActionClip *defaults)
{
    char *mutated = copy_text(base);
    int ok = mutated && replace_once(&mutated, before, after) &&
             refresh_content_hash(mutated) &&
             run_sidecar_case(label, mutated, 0, defaults);
    if (!ok) fprintf(stderr, "sidecar mutation setup/check failed: %s\n", label);
    free(mutated);
    return ok;
}

static int run_rejected_source_hash(const char *base, const ActionClip *defaults)
{
    char *mutated = copy_text(base);
    char *field = mutated ? strstr(mutated, "\"source_sha256\"") : NULL;
    char *value = field ? strchr(field, ':') : NULL;
    int ok = 0;
    if (value) value = strchr(value, '"');
    if (value && value[1]) {
        value[1] = value[1] == '0' ? '1' : '0';
        ok = refresh_content_hash(mutated) &&
             run_sidecar_case("source_hash_mismatch", mutated, 0, defaults);
    }
    if (!ok) fprintf(stderr, "sidecar source hash mismatch case failed\n");
    free(mutated);
    return ok;
}

static int validate_sidecar_fallbacks(const char *model_path)
{
    char source_json[1024];
    char case_dir[256];
    const char *slash = strrchr(model_path, '/');
    const char *base_name = slash ? slash + 1 : model_path;
    size_t stem_n = strlen(model_path);
    char *dot;
    char *base;
    ActionClip defaults[GAME_ACT_COUNT];
    int ok = 0;

    if (stem_n + sizeof(".motion.json") > sizeof source_json) return 0;
    snprintf(case_dir, sizeof case_dir, "hurling_motion_%ld", (long)HM_GETPID()); /* #827 cwd-relative (was /tmp) */
    if (HM_MKDIR(case_dir) != 0 && errno != EEXIST) return 0;
    snprintf(SIDECAR_CASE_MODEL, sizeof SIDECAR_CASE_MODEL, "%s/%s", case_dir, base_name);
    if (strlen(SIDECAR_CASE_MODEL) + sizeof(".motion.json") > sizeof SIDECAR_CASE_JSON) return 0;
    strcpy(SIDECAR_CASE_JSON, SIDECAR_CASE_MODEL);
    dot = strrchr(SIDECAR_CASE_JSON, '.');
    if (dot) *dot = '\0';
    strcat(SIDECAR_CASE_JSON, ".motion.json");

    if (strlen(model_path) + sizeof(".motion.json") > sizeof source_json) return 0;
    strcpy(source_json, model_path);
    dot = strrchr(source_json, '.');
    if (dot) *dot = '\0';
    strcat(source_json, ".motion.json");
    if (!copy_file(model_path, SIDECAR_CASE_MODEL) ||
        !copy_file(source_json, SIDECAR_CASE_JSON)) goto done;
    base = read_text_file(SIDECAR_CASE_JSON);
    if (!base) goto done;
    memcpy(defaults, ACTION_CLIPS, sizeof defaults);

    if (!run_sidecar_case("valid", base, 1, defaults) ||
        !run_rejected_mutation("unsupported_schema", base,
                               "sforge.motion_sidecar/1", "sforge.motion_sidecar/2", defaults) ||
        !run_rejected_mutation("wrong_sport", base,
                               "\"profile\": \"hurling\"", "\"profile\": \"gaelic\"", defaults) ||
        !run_rejected_source_hash(base, defaults) ||
        !run_rejected_mutation("unknown_action", base,
                               "\"kick\": {", "\"unknown_action\": {", defaults) ||
        !run_rejected_mutation("missing_bone", base,
                               "\"contact_bone\": \"hurley\"", "\"contact_bone\": \"missing_bone\"", defaults) ||
        !run_rejected_mutation("unknown_clip", base,
                               "\"clip\": \"strike_overhead\"", "\"clip\": \"missing_clip\"", defaults) ||
        !run_rejected_mutation("ball_radius_out_of_range", base,
                               "\"radius_m\": 0.0365", "\"radius_m\": 0.11", defaults) ||
        !run_rejected_mutation("contact_frame_out_of_range", base,
                               "\"contact_frame\": 17", "\"contact_frame\": 999", defaults)) {
        free(base);
        goto done;
    }

    {
        char *tampered = copy_text(base);
        char *hash = tampered ? strstr(tampered, "\"content_sha256\"") : NULL;
        char *value = hash ? strchr(hash, ':') : NULL;
        if (!value || !(value = strchr(value, '\"')) || !value[1]) {
            free(tampered); free(base); goto done;
        }
        value[1] = value[1] == '0' ? '1' : '0';
        if (!run_sidecar_case("tampered_content_hash", tampered, 0, defaults)) {
            free(tampered); free(base); goto done;
        }
        free(tampered);
    }

    {
        char *malformed = copy_text(base);
        size_t n = malformed ? strlen(malformed) : 0;
        while (n > 0 && (malformed[n - 1] == ' ' || malformed[n - 1] == '\t' ||
                         malformed[n - 1] == '\n' || malformed[n - 1] == '\r')) --n;
        if (!malformed || n < 2 || malformed[n - 1] != '}') { free(malformed); free(base); goto done; }
        malformed[n - 1] = '\0';
        if (!run_sidecar_case("malformed_json", malformed, 0, defaults)) { free(malformed); free(base); goto done; }
        free(malformed);
    }
    if (!run_sidecar_case("missing_file", NULL, 0, defaults)) { free(base); goto done; }
    ok = 1;
    free(base);
done:
    remove(SIDECAR_CASE_JSON);
    remove(SIDECAR_CASE_MODEL);
    rmdir(case_dir);
    return ok;
}

static int findBoneName(const char *name)
{
    for (int i = 0; i < model.boneCount; i++) {
        if (!strcmp(model.bones[i].name, name)) return i;
    }
    return -1;
}

/* Model-space bind pose, the same space the live rig uses for twist and fingers. */
static int load_bind_pose(const char *path)
{
    cgltf_options options = { 0 };
    cgltf_data *data = NULL;
    int i, n = model.boneCount;
    if (cgltf_parse_file(&options, path, &data) != cgltf_result_success || !data) return 0;
    if (model.bindPose) free(model.bindPose);
    model.bindPose = (Transform *)calloc((size_t)n, sizeof(Transform));
    if (!model.bindPose) { cgltf_free(data); return 0; }
    for (i = 0; i < n; i++) {
        const char *want = model.bones[i].name;
        cgltf_node *node = NULL;
        float world[16];
        Matrix m;
        Vector3 scale;
        int k;
        for (k = 0; k < (int)data->nodes_count; k++) {
            if (data->nodes[k].name && !strcmp(data->nodes[k].name, want)) { node = &data->nodes[k]; break; }
        }
        model.bindPose[i].scale = (Vector3){ 1, 1, 1 };
        model.bindPose[i].rotation = QuaternionIdentity();
        if (!node) continue;
        cgltf_node_transform_world(node, world);
        m.m0 = world[0]; m.m1 = world[1]; m.m2 = world[2]; m.m3 = world[3];
        m.m4 = world[4]; m.m5 = world[5]; m.m6 = world[6]; m.m7 = world[7];
        m.m8 = world[8]; m.m9 = world[9]; m.m10 = world[10]; m.m11 = world[11];
        m.m12 = world[12]; m.m13 = world[13]; m.m14 = world[14]; m.m15 = world[15];
        MatrixDecompose(m, &model.bindPose[i].translation, &model.bindPose[i].rotation, &scale);
        model.bindPose[i].scale = scale;
    }
    cgltf_free(data);
    return 1;
}

static int load_hurler_model(const char *path)
{
    anims = LoadModelAnimations(path, &animCount);
    if (!anims || animCount <= 0 || !anims[0].bones || anims[0].boneCount <= 0 || anims[0].boneCount > MAX_BONES)
        return 0;
    model.bones = anims[0].bones;
    model.boneCount = anims[0].boneCount;
    for (int k = 0; k < C_COUNT; k++) clipIdx[k] = -1;
    for (int i = 0; i < animCount; i++) {
        if (anims[i].boneCount != model.boneCount || !anims[i].bones || !anims[i].framePoses || anims[i].frameCount < 2)
            return 0;
        for (int b = 0; b < model.boneCount; b++)
            if (strcmp(anims[i].bones[b].name, model.bones[b].name) || anims[i].bones[b].parent != model.bones[b].parent)
                return 0;
        for (int k = 0; k < C_COUNT; k++)
            if (!strcmp(anims[i].name, CLIP_NAMES[k])) clipIdx[k] = i;
    }
    for (int k = 0; k < C_COUNT; k++) {
        if (clipIdx[k] < 0) {
            fprintf(stderr, "Missing required clip '%s'\n", CLIP_NAMES[k]);
            return 0;
        }
    }
    bonePelvis = findBoneName("hips");
    boneSpine  = findBoneName("spine");
    boneSpine1 = findBoneName("chest");
    boneHead   = findBoneName("head");
    boneThighL = findBoneName("L_thigh"); boneCalfL = findBoneName("L_shin"); boneFootL = findBoneName("L_foot");
    boneThighR = findBoneName("R_thigh"); boneCalfR = findBoneName("R_shin"); boneFootR = findBoneName("R_foot");
    boneArmUL  = findBoneName("L_arm");   boneArmLL = findBoneName("L_fore"); boneHandL = findBoneName("L_hand");
    boneArmUR  = findBoneName("R_arm");   boneArmLR = findBoneName("R_fore"); boneHandR = findBoneName("R_hand");
    boneHurley = findBoneName("hurley");
    if (bonePelvis < 0 || boneSpine < 0 || boneSpine1 < 0 || boneHead < 0 ||
        boneThighL < 0 || boneCalfL < 0 || boneFootL < 0 ||
        boneThighR < 0 || boneCalfR < 0 || boneFootR < 0 ||
        boneArmUL < 0 || boneArmLL < 0 || boneHandL < 0 ||
        boneArmUR < 0 || boneArmLR < 0 || boneHandR < 0 || boneHurley < 0) {
        fprintf(stderr, "Missing required hurler bones\n");
        return 0;
    }
    haveModel = 1;
    if (!load_bind_pose(path)) {
        fprintf(stderr, "Could not read the bind pose from %s\n", path);
        return 0;
    }
    initPlayerRig();
    if (!validate_sidecar_fallbacks(path)) {
        fprintf(stderr, "Hurling sidecar positive/negative fallback matrix failed for %s\n", path);
        return 0;
    }
    loadHurlingMotionSidecar(path);
    if (!hurlingSidecarLoaded || sidecar_action_index(GAME_ACT_KICK) < 0 ||
        ACTION_CLIPS[GAME_ACT_KICK].contactBy != 5) {
        fprintf(stderr, "Hurling Sprite Forge sidecar was not applied for %s\n", path);
        return 0;
    }
    detectContacts();
    {
        int kick_row = sidecar_action_index(GAME_ACT_KICK);
        float expected_contact = kick_row >= 0 && hurlingSidecar.action_contact_frame[kick_row] >= 0
            ? (float)hurlingSidecar.action_contact_frame[kick_row] / SIDECAR_FPS : 0.6f;
        if (fabsf(actionContactClip[GAME_ACT_KICK] - expected_contact) > (1.0f / ANIM_FPS)) {
            fprintf(stderr, "Hurling overhead bas contact not aligned to sidecar metadata\n");
            return 0;
        }
    }
    /* clip seconds must be real seconds: a wrong bake rate once left every strike frozen in its wind-up */
    for (int act = 1; act < GAME_ACT_COUNT; ++act) {
        if (fabsf(clipLen(ACTION_CLIPS[act].clip) - ACTION_CLIPS[act].end) > 0.04f) {
            fprintf(stderr, "action %d plays to %.2f s of a %.2f s clip\n", act, ACTION_CLIPS[act].end, clipLen(ACTION_CLIPS[act].clip));
            return 0;
        }
    }
    buildHurlingPoseDatabase();
    if (!hurlingPoseDbReadyInPlace && !hurlingPoseDbReadyPlanar) {
        fprintf(stderr, "shared AME runtime pose database has no verified loaded-clip rows\n");
        return 0;
    }
    printf("shared_ame rows_in_place=%d rows_planar=%d ready_in_place=%d ready_planar=%d\n",
           hurlingPoseDbInPlace.count, hurlingPoseDbPlanar.count,
           hurlingPoseDbReadyInPlace, hurlingPoseDbReadyPlanar);
    {
        AnimState entry = { 0 };
        float matched_time = -1.0f;
        entry.clip = C_IDLE;
        entry.poseValid = 1;
        entry.speed = 1.0f;
        sampleClip(C_IDLE, 0.0f, entry.pose);
        if (!matchHurlingLocomotionEntry(&entry, C_JOG, &matched_time) ||
            !isfinite(matched_time) || matched_time < 0.0f) {
            fprintf(stderr, "shared AME in-place locomotion search failed\n");
            return 0;
        }
        printf("shared_ame entry_match idle_to_jog_t=%.3f\n", matched_time);
    }
    return 1;
}

/* Verify poseBonePosition/poseBoneRotation do NOT double-apply parent transforms on model-space poses. */
/* The sliotar must sit on the hand, not inside the hand bone. */
static int validate_sliotar_in_hand(void)
{
    AnimState *s = &as[9];
    ModelAnimation *idle = animFor(C_IDLE);
    Vector3 hand, ball;
    float gap;
    if (!idle || boneHandL < 0 || boneSpine1 < 0) return 0;
    game_init(&game);
    game.ball_team = 0;
    game.ball_player = 9;
    game.ball_on_hurley = 0;
    game.players[0][9].x = 40.0f;
    game.players[0][9].z = 30.0f;
    game.players[0][9].facing_x = 0.0f;
    game.players[0][9].facing_z = 1.0f;
    game.players[0][9].action = GAME_ACT_NONE;
    memset(s, 0, sizeof *s);
    memcpy(s->pose, ANIM_POSES(*idle)[0], (size_t)model.boneCount * sizeof(Transform));
    s->poseValid = 1;
    s->yawInit = 1;
    s->speed = 0.0f;
    cradleBall(s, C_IDLE);
    if (!s->cradleValid) return 0;
    hand = s->pose[boneHandL].translation;
    ball = s->cradleCenter;
    gap = Vector3Distance(hand, ball) - BALL_R;
    printf("sliotar_in_hand hand_gap=%.4f\n", gap);
    if (gap < ballClear - GRIP_CONTACT_TOLERANCE_M) return 0;
    return 1;
}

static int validate_pose_bone_space(void)
{
    AnimState s;
    Vector3 footPos, hipPos;
    memset(&s, 0, sizeof s);
    sampleClip(C_IDLE, 0.0f, s.pose);
    footPos = poseBonePosition(s.pose, boneFootL);
    hipPos  = poseBonePosition(s.pose, bonePelvis);
    if (Vector3Distance(footPos, s.pose[boneFootL].translation) > 1e-6f) {
        fprintf(stderr, "poseBonePosition transformed model-space foot\n");
        return 0;
    }
    if (footPos.y < 0.02f || footPos.y > 0.25f || hipPos.y < 0.70f || hipPos.y > 1.25f) {
        fprintf(stderr, "unexpected idle bone heights hip=%.3f foot=%.3f\n", hipPos.y, footPos.y);
        return 0;
    }
    printf("pose_space bones=%d clips=%d hip_y=%.3f foot_y=%.3f hurley_bone=%d\n",
           model.boneCount, animCount, hipPos.y, footPos.y, boneHurley);
    return 1;
}

static int validate_motion_bridge(void)
{
    HurlingMotionBridge bridge;
    float contactS = 0.0f, clipT = 0.0f;
    int events = 0;
    hurling_motion_init(&bridge);
    if (!bridge.initialized) return 0;
    if (!hurling_motion_query_action(&bridge, GAME_ACT_KICK, &contactS) || contactS <= 0.0f) return 0;
    if (!hurling_motion_eval_clock(&bridge, GAME_ACT_KICK, 0.0f, contactS, contactS, &clipT, &events) || clipT <= 0.0f) return 0;
    if (!hurling_motion_query_action(&bridge, GAME_ACT_GROUND_KICK, &contactS) || contactS <= 0.0f) return 0;
    if (!hurling_motion_query_action(&bridge, GAME_ACT_KICKOUT, &contactS) || contactS <= 0.0f) return 0;
    if (!hurling_motion_query_action(&bridge, GAME_ACT_PICKUP, &contactS) || contactS <= 0.0f) return 0;
    printf("motion_bridge status=ok rows=%d\n", bridge.db.count);
    return 1;
}

static int knee_is_backward(const Transform *pose, int thigh, int calf, int foot)
{
    Vector3 hip = pose[thigh].translation;
    Vector3 knee = pose[calf].translation;
    Vector3 ankle = pose[foot].translation;
    Vector3 leg = Vector3Subtract(ankle, hip);
    float len2 = Vector3DotProduct(leg, leg);
    Vector3 off = Vector3Subtract(knee, hip);
    if (len2 > 1e-5f) off = Vector3Subtract(off, Vector3Scale(leg, Vector3DotProduct(off, leg) / len2));
    return off.z < -0.02f;
}

static int validate_leg_ik(void)
{
    static const int clips[3] = { C_JOG, C_RUN, C_RUN_BALL };
    static const char *names[3] = { "jog", "sprint", "solo_run" };
    game_init(&game);
    for (int ci = 0; ci < 3; ci++) {
        int clip = clips[ci];
        int backward = 0, badLength = 0, newlyOver = 0, samples = 0;
        for (int fpsIdx = 0; fpsIdx < 2; fpsIdx++) {
            float dt = fpsIdx == 0 ? 1.0f / 30.0f : 1.0f / 60.0f;
            AnimState *s = &as[9];
            GamePlayer *p = &game.players[0][9];
            memset(as, 0, sizeof as);
            game.ball_team = (clip == C_RUN_BALL) ? 0 : -1;
            game.ball_player = (clip == C_RUN_BALL) ? 9 : -1;
            game.ball_on_hurley = (clip == C_RUN_BALL) ? 1 : 0;
            p->action = GAME_ACT_NONE;
            s->speed = (clip == C_JOG) ? 3.5f : 6.8f;
            s->strideScale = (clip == C_JOG) ? 1.25f : 1.55f;
            s->yawInit = 1; s->bodyYaw = s->faceYaw = 0.0f; s->gaitDirZ = 1.0f;
            s->clip = clip; s->prevClip = clip; s->blend = 1.0f;
            for (int step = 0; step < 60; step++) {
                float t = fmodf((float)step * dt * locomotionRate(s, clip), clipLen(clip));
                Transform raw[MAX_BONES];
                sampleClip(clip, t, raw);
                p->z += s->speed * dt;
                s->lastX = p->x; s->lastZ = p->z;
                headlessClock += dt;
                advanceGait(s, 0.0f, s->speed, dt);
                poseCharacter(s, clip, t, dt);
                for (int side = 0; side < 2; side++) {
                    int th = side ? boneThighR : boneThighL;
                    int ca = side ? boneCalfR  : boneCalfL;
                    int fo = side ? boneFootR  : boneFootL;
                    float L1 = Vector3Distance(raw[th].translation, raw[ca].translation);
                    float L2 = Vector3Distance(raw[ca].translation, raw[fo].translation);
                    float rawDist = Vector3Distance(raw[th].translation, raw[fo].translation);
                    float postL1 = Vector3Distance(s->pose[th].translation, s->pose[ca].translation);
                    float postL2 = Vector3Distance(s->pose[ca].translation, s->pose[fo].translation);
                    float postDist = Vector3Distance(s->pose[th].translation, s->pose[fo].translation);
                    if (!finite3(s->pose[fo].translation) || !finite3(s->pose[ca].translation)) badLength++;
                    if (fabsf(postL1 - L1) > 0.03f || fabsf(postL2 - L2) > 0.03f) badLength++;
                    if (knee_is_backward(s->pose, th, ca, fo)) {
                        if (!knee_is_backward(raw, th, ca, fo)) backward++;
                        else {
                            fprintf(stderr, "authored_backward clip=%s step=%d side=%d\n", names[ci], step, side);
                            backward++;
                        }
                    }
                    if (postDist > (L1 + L2) * GA_LEG_MAX_REACH + 0.02f &&
                        rawDist <= (L1 + L2) * GA_LEG_MAX_REACH + 0.01f) newlyOver++;
                    samples++;
                }
            }
        }
        printf("leg_ik clip=%s samples=%d backward=%d bad_length=%d newly_overextended=%d\n",
               names[ci], samples, backward, badLength, newlyOver);
        if (backward != 0 || badLength != 0 || newlyOver != 0) return 0;
    }
    return 1;
}

/* #1045: on the squad model and through the whole pose pipeline, a foot that carries weight stays
 * where it landed at every running speed, and nothing splits or jumps. */
static int validate_run_gait(float dt, int enforce)
{
    static const float speeds[] = { 2.0f, 3.5f, 5.0f, 6.0f, 7.0f, 8.2f, 9.0f };
    int i, step, side;
    for (i = 0; i < 7; i++) {
        AnimState *s = &as[9];
        GamePlayer *p = &game.players[0][9];
        float prev[2][2] = { { 0 } }, last[2][2] = { { 0 } }, slip = 0, spread = 0, jump = 0, low = 9;
        double slid = 0, held = 0;
        int have[2] = { 0, 0 };
        game_init(&game);
        memset(as, 0, sizeof as);
        game.ball_team = game.ball_player = -1;
        p->action = GAME_ACT_NONE;
        s->speed = speeds[i]; s->yawInit = 1; s->blend = 1; s->gaitDirZ = 1;
        s->clip = s->prevClip = speeds[i] < 4.6f ? C_JOG : C_RUN;
        s->lastX = p->x; s->lastZ = p->z;
        for (step = 0; step < (int)(4.0f / dt); step++) {
            int clip; float t, leg;
            s->lastZ += speeds[i] * dt; p->z = s->lastZ;
            advanceGait(s, 0, speeds[i], dt);
            desiredClip(0, 9, p, s, dt, &clip, &t);
            headlessClock += dt;
            poseCharacter(s, clip, t, dt);
            leg = Vector3Distance(s->pose[boneThighL].translation, s->pose[boneCalfL].translation) +
                  Vector3Distance(s->pose[boneCalfL].translation, s->pose[boneFootL].translation);
            for (side = 0; side < 2; side++) {
                Vector3 f = s->pose[side ? boneFootR : boneFootL].translation, o = s->pose[side ? boneFootL : boneFootR].translation;
                /* the foot the gait has weight on; to compare with the clip's legs, the sole on the grass */
                ArenaGaitParams g = arena_gait_params(speeds[i], leg);
                int down = enforce ? arena_gait_foot(&g, s->gait + (side ? 0.5f : 0.0f)).down : f.y < 0.105f && f.y < o.y;
                if (!finite3(f)) return 0;
                if (step > 30 && down && have[side]) {
                    float d = hypotf(f.x - prev[side][0], f.z + s->lastZ - prev[side][1]);
                    slid += d; held += dt; slip = fmaxf(slip, d / dt);
                }
                if (step > 30) jump = fmaxf(jump, hypotf(f.y - last[side][0], f.z - last[side][1]) / dt);
                prev[side][0] = f.x; prev[side][1] = f.z + s->lastZ; have[side] = down;
                last[side][0] = f.y; last[side][1] = f.z; low = fminf(low, f.y);
            }
            spread = fmaxf(spread, fabsf(s->pose[boneFootL].translation.z - s->pose[boneFootR].translation.z) / leg);
        }
        printf("run_gait legs=%s dt=%.4f speed=%.1f slip_mean=%.3f slip_max=%.3f m/s down=%.0f%% spread=%.2f legs foot_max=%.1f m/s low_ankle=%.3f\n",
               gaitLegs ? "gait" : "clip", dt, speeds[i], held > 0 ? slid / held : 0, slip, 100 * held / 4, spread, jump, low);
        if (enforce && (held <= 0 || slid / held > 0.15 || slip > 0.8f || spread > 1.35f ||
                        jump > 3.2f * speeds[i] + 2 || low < 0.05f || low > 0.12f)) return 0;
    }
    return 1;
}

static int validate_plant_envelope(void)
{
    float attack[2] = { 0 }, release[2] = { 0 };
    for (int i = 0; i < 2; i++) {
        float dt = i == 0 ? 1.0f / 30.0f : 1.0f / 60.0f;
        int n = i == 0 ? 6 : 12;
        float w = 0.0f;
        for (int k = 0; k < n; k++) w = am_smooth(w, 1.0f, dt, 0.025f);
        attack[i] = w;
        for (int k = 0; k < n; k++) w = am_smooth(w, 0.0f, dt, 0.040f);
        release[i] = w;
    }
    printf("plant_envelope attack_30=%.4f attack_60=%.4f release_30=%.4f release_60=%.4f\n",
           attack[0], attack[1], release[0], release[1]);
    return fabsf(attack[0] - attack[1]) < 0.01f && fabsf(release[0] - release[1]) < 0.01f;
}

static int validate_hip_inertial(void)
{
    AnimState *s = &as[9];
    GamePlayer *p = &game.players[0][9];
    float prevY = 0.0f, maxStepJump = 0.0f;
    game_init(&game);
    memset(as, 0, sizeof as);
    s->yawInit = 1; p->action = GAME_ACT_NONE;
    for (int step = 0; step < 80; step++) {
        float dt = 1.0f / 60.0f;
        int clip = step < 15 ? C_IDLE : step < 40 ? C_RUN : step < 60 ? C_SOLO : C_KICK_RUN;
        float t = fmodf((float)step * dt, clipLen(clip));
        s->speed = (clip == C_IDLE) ? 0.0f : 6.2f;
        headlessClock += dt;
        poseCharacter(s, clip, t, dt);
        if (!finite3(s->pose[bonePelvis].translation)) return 0;
        if (step > 0) {
            float dy = fabsf(s->pose[bonePelvis].translation.y - prevY);
            if (dy > maxStepJump) maxStepJump = dy;
        }
        prevY = s->pose[bonePelvis].translation.y;
    }
    printf("hip_inertial max_step_dy=%.4f last_pelvis_y=%.3f\n", maxStepJump, s->lastPelvisY);
    return maxStepJump < 0.08f && s->lastPelvisY > 0.65f && s->lastPelvisY < 1.25f;
}

static int validate_hurley_contact(void)
{
    static const int acts[6] = {
        GAME_ACT_SOLO, GAME_ACT_PICKUP, GAME_ACT_GROUND_KICK, GAME_ACT_KICK, GAME_ACT_KICKOUT, GAME_ACT_FREE_KICK
    };
    static const char *names[6] = {
        "solo", "pickup", "ground_kick", "kick", "kickout", "free (lift and strike)"
    };
    game_init(&game);
    for (int ai = 0; ai < 6; ai++) {
        int act = acts[ai];
        AnimState *s = &as[9];
        GamePlayer *p = &game.players[0][9];
        float dur = game_action_duration(act);
        float contact = game_action_contact(act);
        float minBasToBall = 99.0f, maxWristArmErr = 0.0f, atContact = 0.0f, backswing = 0.0f;
        memset(as, 0, sizeof as);
        game.ball_team = 0; game.ball_player = 9;
        game.ball_on_hurley = (act == GAME_ACT_SOLO);
        p->x = HL; p->z = HW; p->facing_x = 0.0f; p->facing_z = 1.0f;
        s->yawInit = 1; s->bodyYaw = s->faceYaw = 0.0f;
        s->lastX = p->x; s->lastZ = p->z;
        s->speed = (act == GAME_ACT_SOLO || act == GAME_ACT_PICKUP) ? 4.5f : 1.0f;
        for (int step = 0; step <= 20; step++) {
            float u = (float)step / 20.0f;
            int clip; float t;
            Vector3 bas, ball, sh, el, wr, rawArmL1, rawArmL2;
            float l1, l2, d1, d2;
            p->action = act;
            p->release_speed = 30.0f;
            p->action_time = (contact > 0.01f && step == 10) ? contact : u * dur;
            desiredClip(0, 9, p, s, 1.0f / 30.0f, &clip, &t);
            worldDrawSerial++;
            headlessClock += 1.0f / 30.0f;
            poseCharacter(s, clip, t, 1.0f / 30.0f);
            bas = hurleyBasWorld(s, p, poseYaw(s, p));
            ball = carriedBall(0, 9);
            /* the taker of a dead ball is drawn beside it: standToBall() moves him, so measure from his own mark */
            if (act == GAME_ACT_GROUND_KICK) ball = Vector3Add(ball, GROUND_MARK);
            {
                float d = Vector3Distance(bas, ball);
                if (d < minBasToBall) minBasToBall = d;
                if (step == 10) atContact = d;
                if (step == (act == GAME_ACT_FREE_KICK ? 8 : 4)) backswing = d;
            }
            sh = s->pose[boneArmUR].translation;
            el = s->pose[boneArmLR].translation;
            wr = s->pose[boneHandR].translation;
            rawArmL1 = Vector3Subtract(el, sh);
            rawArmL2 = Vector3Subtract(wr, el);
            l1 = Vector3Length(rawArmL1);
            l2 = Vector3Length(rawArmL2);
            if (!finite3(bas) || !finite3(ball) || l1 < 0.05f || l2 < 0.05f) {
                fprintf(stderr, "%s step %d: non-finite pose or collapsed arm l1=%.3f l2=%.3f\n",
                        names[ai], step, l1, l2);
                return 0;
            }
            d1 = Vector3Distance(wr, s->pose[boneHurley].translation);
            d2 = Vector3Distance(sh, wr) - (l1 + l2);
            if (d1 > maxWristArmErr) maxWristArmErr = d1;
            if (d2 > maxWristArmErr) maxWristArmErr = d2;
            if (act == GAME_ACT_KICK && step == 10) {
                float simulated[3], visual[3];
                lastCarriedBall = ball;
                lastCarriedTeam = 0; lastCarriedPlayer = 9;
                lastCarriedTime = ballClock;
                game.ball.x = HL + ball.x + 0.08f;
                game.ball.z = HW + ball.z + 0.14f;
                game.ball.height = fmaxf(ball.y - 0.05f, BALL_R);
                game.ball.in_flight = 1; game.ball_team = -1; game.ball_player = -1;
                onRelease(&game, 0, 9, GAME_ACT_KICK, NULL);
                simulated[0] = game.ball.x - HL; simulated[1] = game.ball.height; simulated[2] = game.ball.z - HW;
                ga_visual_position(&releaseVisual, simulated, 1.0f / 60.0f, 1, visual);
                if (Vector3Distance((Vector3){ visual[0], visual[1], visual[2] }, ball) > 0.05f) {
                    fprintf(stderr, "releaseVisual handoff popped on kick\n");
                    return 0;
                }
                game.ball_team = 0; game.ball_player = 9;
            }
        }
        printf("hurley_contact act=%s min_bas_ball_m=%.4f max_attach_err_m=%.4f backswing_m=%.3f contact_m=%.3f\n",
               names[ai], minBasToBall, maxWristArmErr, backswing, atContact);
        if (minBasToBall > 0.12f || maxWristArmErr > 0.03f) return 0;
        /* A strike: the ball is clear of the hurley while he draws it back, and meets it on the contact frame. It was
         * once glued to the bas throughout, which made the distance nought and the ball look flung. */
        if (contact > 0.01f && (atContact > 0.12f || backswing < 0.30f)) {
            fprintf(stderr, "%s: the hurley does not swing through the ball\n", names[ai]);
            return 0;
        }
    }
    return 1;
}

static int validate_paired_contact(void)
{
    static const int acts[3] = { GAME_ACT_HOOK, GAME_ACT_BLOCK, GAME_ACT_TACKLE };
    float maxContact = 0.0f, maxBank = 0.0f;
    game_init(&game);
    memset(as, 0, sizeof as);
    for (int ai = 0; ai < 3; ai++) {
        GamePlayer *p = &game.players[0][9];
        GamePlayer *opp = &game.players[1][9];
        AnimState *s = &as[9];
        p->x = HL; p->z = HW; p->facing_x = 0.0f; p->facing_z = 1.0f;
        opp->x = HL + 0.7f; opp->z = HW + 0.25f; opp->off = 0;
        p->action = acts[ai]; p->action_time = 0.25f;
        s->yawInit = 1; s->speed = 4.2f; s->signedTurnRate = 2.6f; s->turnRate = 2.6f;
        for (int step = 0; step < 8; step++) {
            float px = p->x, pz = p->z, yaw = s->bodyYaw;
            int clip; float t;
            syncPairedContact(s, 0, 9, &px, &pz, &yaw);
            desiredClip(0, 9, p, s, 1.0f / 30.0f, &clip, &t);
            headlessClock += 1.0f / 30.0f;
            poseCharacter(s, clip, t, 1.0f / 30.0f);
            if (!finite3(s->pose[boneHead].translation) || !finite3(s->pose[boneHurley].translation)) return 0;
            if (s->contactWeight > maxContact) maxContact = s->contactWeight;
            if (fabsf(s->turnBank) > maxBank) maxBank = fabsf(s->turnBank);
        }
    }
    printf("paired_contact max_contact=%.3f max_bank=%.4f\n", maxContact, maxBank);
    return maxContact > 0.5f && maxBank > 0.03f;
}

/* #1047: a hook, a block-down and a tackle, played by the game itself. Nothing may move the ball before the defender's
 * hurley has got there, and it has to have got there when the game says it did. */
static int validate_duels(void)
{
    static const struct { const char *name; float dx, dz; int strike; int event; } CASE[3] = {
        { "hook", 1.35f, 0.30f, 1, GAME_EVENT_HOOK }, { "block", -1.50f, 0.25f, 1, GAME_EVENT_BLOCK_DOWN },
        { "tackle", -1.45f, 0.35f, 0, GAME_EVENT_TACKLE } };
    const float dt = 1.0f / 60.0f;
    int c;
    for (c = 0; c < 3; c++) {
        unsigned seed;
        float gap = -1.0f;
        int ticks = 0;
        for (seed = 1; seed < 60 && gap < 0.0f; seed++) {
            GamePlayer *def = &game.players[0][6], *att = &game.players[1][9];
            AnimState *sd = &as[6], *sa = &as[GAME_TEAM_SIZE + 9];
            int k;
            game_init(&game);
            memset(as, 0, sizeof as);
            game.tactical_ai = 1;
            game.rng = seed * 7919u;
            game.selected_player = 6; game.team_selected[1] = 9;
            for (k = 0; k < GAME_TEAM_SIZE; k++) { game.players[0][k].x = 6.0f; game.players[1][k].x = 134.0f; }
            att->x = 70.0f; att->z = 44.0f; att->facing_x = -1.0f; att->facing_z = 0.0f;
            def->x = 70.0f + CASE[c].dx; def->z = 44.0f + CASE[c].dz;
            def->facing_x = CASE[c].dx > 0 ? -1.0f : 1.0f; def->facing_z = 0.0f;
            game.ball_team = game.prev_ball_team = 1; game.ball_player = game.prev_ball_player = 9;
            game.ball.x = att->x; game.ball.z = att->z; game.ball.height = 1.05f;
            for (ticks = 0; ticks < 60; ticks++) {
                GameInput home = { 0 }, away = { 0 };
                GamePlayer *who[2];
                AnimState *st[2];
                Vector3 meet;
                int had = game.ball_team == 1, m, started = game.duel_kind != GAME_DUEL_NONE;
                who[0] = att; who[1] = def; st[0] = sa; st[1] = sd;
                away.kick = CASE[c].strike && ticks == 2;
                home.tackle = ticks == (CASE[c].strike ? 5 : 2);
                /* where his hurley is as this tick begins, and what it is for */
                meet = started ? sd->duelAt : (Vector3){ 0 };
                game_update_two(&game, &home, &away, dt);
                if (game.restart_pending) break;
                if (game.event == (GameEvent)CASE[c].event && had && game.ball_team != 1) {
                    if (!started) { fprintf(stderr, "%s settled before the swing\n", CASE[c].name); return 0; }
                    gap = Vector3Distance(hurleyBasWorld(sd, def, poseYaw(sd, def)), meet);
                    break;
                }
                worldDrawSerial++;
                headlessClock += dt;
                for (m = 0; m < 2; m++) {
                    int clip; float t, yaw = yawOf(who[m]->facing_x, who[m]->facing_z);
                    st[m]->yawInit = 1; st[m]->bodyYaw = st[m]->faceYaw = yaw; st[m]->speed = 1.0f;
                    desiredClip(1 - m, m ? 6 : 9, who[m], st[m], dt, &clip, &t);
                    poseCharacter(st[m], clip, t, dt);
                    if (!m && game.ball_team == 1) ballDrawPos = carriedBall(1, 9);
                }
            }
        }
        printf("duel %s settles %.2f s after the swing starts, hurley %.3f m from its mark\n", CASE[c].name,
               (ticks - (CASE[c].strike ? 5 : 2)) * dt, gap);
        if (gap < 0.0f || gap > 0.25f || ticks < 8) return 0;
    }
    return 1;
}

/* A strike on the run: he goes into it without a jump (it was 22 degrees a frame, 28 for a puck-out), and once it is gone his head comes up, level, to see where it went. */
static int validate_strike_head_to_tail(void)
{
    static const int ACTS[2] = { GAME_ACT_KICK, GAME_ACT_KICKOUT };
    const float dt = 1.0f / 60.0f;
    int m, i, ok = 1;
    for (m = 0; m < 2; m++) {
        AnimState *s = &as[9];
        GamePlayer *p = &game.players[0][9];
        float speed = m ? 0.0f : 5.5f, contact = game_action_contact(ACTS[m]), jump = 0.0f, off = 180.0f, level = -1.0f;
        Quaternion last = { 0 }, ahead;
        game_init(&game);
        memset(as, 0, sizeof as);
        memset(&handOver, 0, sizeof handOver);
        handOver.holder = -1;
        game.ball_team = 0; game.ball_player = 9;
        p->x = HL; p->z = HW; p->facing_x = 0.0f; p->facing_z = 1.0f;
        for (i = -60; i <= (int)((contact + 0.36f) / dt); i++) {
            float now = i * dt, t;
            int clip;
            p->action = i >= 0 ? ACTS[m] : GAME_ACT_NONE;
            p->action_time = fmaxf(now, 0.0f);
            p->vel_z = speed; p->movement = speed / 7.0f;
            p->release_dz = 1.0f; p->release_speed = 24.0f; p->release_lift = 6.0f;
            p->action_released = i >= 0 && now >= contact;
            if (p->action_released) { game.ball_team = game.ball_player = -1; ballDrawPos = W(p->x, 1.5f, p->z + 2.0f + 24.0f * (now - contact)); }
            else ballDrawPos = W(p->x, 1.0f, p->z + 0.5f);
            s->speed = speed;
            worldDrawSerial++; headlessClock += dt;
            turnBody(s, p, 0, 9, p->x, p->z, 0.0f, speed * dt, dt);
            advanceGait(s, 0.0f, speed, dt);
            desiredClip(0, 9, p, s, dt, &clip, &t);
            poseCharacter(s, clip, t, dt);
            if (i >= 0 && i < 15) {
                Quaternion q = s->pose[boneSpine1].rotation;
                jump = fmaxf(jump, 2.0f * acosf(Clamp(fabsf(q.x * last.x + q.y * last.y + q.z * last.z + q.w * last.w), 0.0f, 1.0f)) * RAD2DEG);
            }
            last = s->pose[boneSpine1].rotation;
        }
        ahead = QuaternionMultiply(s->pose[boneHead].rotation, QuaternionInvert(clipPose(C_IDLE, 0.0f)[boneHead].rotation));
        off = acosf(Clamp(Vector3RotateByQuaternion((Vector3){ 0, 0, 1 }, ahead).z, -1.0f, 1.0f)) * RAD2DEG;
        level = Vector3RotateByQuaternion((Vector3){ 0, 1, 0 }, ahead).y;
        printf("strike_finish act=%d chest_jump=%.1f deg a frame, head %.0f deg off the ball, upright %.2f\n", ACTS[m], jump, off, level);
        ok &= jump < 18.0f && off < 30.0f && level > 0.85f;
    }
    if (!ok) fprintf(stderr, "a strike starts with a jump, or he does not look up to see where it went\n");
    return ok;
}

/* Shots across a goalkeeper: his hurley has to be where the ball is as it reaches him, and a wide one makes him dive. */
static int validate_saves(void)
{
    static const struct { float z, y; int dives; } SHOT[4] = { { 0.2f, 1.0f, 0 }, { 1.0f, 1.3f, 0 }, { -2.3f, 0.6f, 1 }, { 2.6f, 1.6f, 1 } };
    const float dt = 1.0f / 60.0f;
    int team, k;
    for (team = 0; team < 2; team++) for (k = 0; k < 4; k++) {
        AnimState *s = &as[team * GAME_TEAM_SIZE];
        GamePlayer *p = &game.players[team][0];
        float in = team == 0 ? 1.0f : -1.0f, upright, lowest = 9.0f, gap;
        Vector3 bas, at;
        int step;
        game_init(&game);
        memset(as, 0, sizeof as);
        p->x = team == 0 ? 1.5f : GAME_PITCH_LENGTH - 1.5f; p->z = HW; p->facing_x = in; p->facing_z = 0.0f;
        game.ball_team = game.ball_player = -1;
        game.ball.in_flight = 1;
        game.ball.velocity_x = -in * 28.0f;
        for (step = 0; step < 60; step++) {
            float left = 0.5f - step * dt, px = p->x, pz = p->z;
            int clip; float t;
            if (left < 0.0f) break;
            game.ball.x = p->x + in * 28.0f * left;
            game.ball.z = p->z + SHOT[k].z;
            game.ball.height = SHOT[k].y;
            game.ball.velocity_y = 0.5f * GAME_BALL_GRAVITY * left;      /* arrives at the height it is at now */
            s->yawInit = 1; s->bodyYaw = s->faceYaw = yawOf(in, 0.0f); s->speed = 0.0f;
            watchShot(team, s, dt);
            pz += saveStep(s, p);
            (void)px;
            (void)pz;
            desiredClip(team, 0, p, s, dt, &clip, &t);
            worldDrawSerial++; headlessClock += dt;
            poseCharacter(s, clip, t, dt);
            lowest = fminf(lowest, s->pose[boneHead].translation.y);
            if (step == 0) upright = lowest;
        }
        bas = hurleyBasWorld(s, p, poseYaw(s, p));
        bas.z += saveStep(s, p);
        at = W(p->x + in * 0.55f, SHOT[k].y, p->z + SHOT[k].z);
        gap = Vector3Distance(bas, at);
        printf("save team=%d across=%.1f high=%.1f: hurley %.3f m from the ball, head down %.2f m\n", team, SHOT[k].z, SHOT[k].y, gap, upright - lowest);
        if (gap > 0.35f || (SHOT[k].dives && upright - lowest < 0.20f) || (!SHOT[k].dives && upright - lowest > 0.35f)) return 0;
    }
    return 1;
}

/* Is the ball in his hand, or on his hurley, whenever he is supposed to have it? Two minutes of real matches, every man
 * near the ball posed as the game poses him. The old checks staged one action at a time, and missed that in play the hand
 * was 1.3 m from a ball he was "catching", that a lift pulled the ball 0.8 m across the grass and that it left the hand for
 * the hurley with a 0.4 m jump. */
static int validate_hands_on_the_ball(void)
{
    const float dt = 1.0f / 60.0f;
    float arrive = 0.0f, held = 0.0f, bend = 0.0f, leave = 0.0f, onto = 0.0f, limit = MODEL_BONECOUNT(model) >= 60 ? 0.11f : 0.16f;
    int seed, catches = 0, blind = 0, lifts = 0, carries = 0;
    for (seed = 0; seed < 3; seed++) {
        GaaMatchSettings settings;
        int k, wasHolder = -1, wasAction = 0, wasOn = 0;
        gaa_match_settings_default(&settings);
        game_init(&game);
        game_set_teams(&game, 0, 2, 9);
        game.ai_support = game.tactical_ai = game.use_role_profiles = game.advantage_enabled = 1;
        game_apply_match_settings(&game, &settings);
        game_start_half(&game, 1);
        game.rng = 424242u + (unsigned)seed * 7919u;
        memset(as, 0, sizeof as);
        memset(&handOver, 0, sizeof handOver);
        handOver.holder = -1;
        ballDrawPos = handOver.was = W(game.ball.x, game.ball.height, game.ball.z);
        for (k = 0; k < 60 * 60; k++) {
            Vector3 was = ballDrawPos;
            int t, i, team, pi, holder, pending = game.restart_pending;
            game_update_two(&game, NULL, NULL, dt);
            worldDrawSerial++;
            headlessClock += dt;
            noteHandOver(dt);
            for (t = 0; t < 2; t++) for (i = 0; i < GAME_TEAM_SIZE; i++) {
                GamePlayer *p = &game.players[t][i];
                AnimState *s = &as[t * GAME_TEAM_SIZE + i];
                float dx = p->x - s->lastX, dz = p->z - s->lastZ, sp = sqrtf(dx * dx + dz * dz) / dt, clipT, bx = p->x - game.ball.x, bz = p->z - game.ball.z;
                int clip;
                s->speed = Lerp(s->speed, sp > 15.0f ? 0.0f : sp, 0.35f);
                s->lastX = p->x; s->lastZ = p->z;
                turnBody(s, p, t, i, p->x, p->z, dx, dz, dt);
                advanceGait(s, dx / dt, dz / dt, dt);
                advanceLeap(s, p, dt);
                desiredClip(t, i, p, s, dt, &clip, &clipT);
                if (bx * bx + bz * bz < 7.0f * 7.0f) poseCharacter(s, clip, clipT, dt);
                else s->poseValid = 0;
            }
            team = game.pickup_team >= 0 ? game.pickup_team : game.ball_team;
            pi = game.pickup_team >= 0 ? game.pickup_player : game.ball_player;
            holder = team >= 0 ? team * GAME_TEAM_SIZE + pi : -1;
            ballDrawPos = team >= 0 ? heldBall(team, pi) : W(game.ball.x, fmaxf(game.ball.height, BALL_R), game.ball.z);
            if (holder >= 0 && !pending && !game.restart_pending) {
                const GamePlayer *p = &game.players[team][pi];
                const AnimState *s = &as[holder];
                float hand = Vector3Distance(boneWorld(s, boneHandL, p->x, p->z, poseYaw(s, p)), ballDrawPos), moved = Vector3Distance(ballDrawPos, was);
                float ran = sqrtf(p->vel_x * p->vel_x + p->vel_z * p->vel_z) * dt;
                if (p->action == GAME_ACT_CATCH && handOver.kind == PASS_CATCH) {
                    if (wasHolder < 0) {
                        Vector3 from = Vector3RotateByAxisAngle(Vector3Subtract(was, W(p->x, 0, p->z)), (Vector3){ 0, 1, 0 }, -poseYaw(s, p));
                        catches++;
                        blind += from.z < -0.15f || from.x < -0.75f;
                    }
                    if (handOver.t >= handOver.takes) arrive = fmaxf(arrive, hand);
                } else if (p->action == GAME_ACT_PICKUP && holder != wasHolder) { lifts++; bend = fmaxf(bend, moved); }
                else if (p->action == GAME_ACT_PICKUP && liftShare(p) > LIFT_HAND + 0.05f) held = fmaxf(held, hand);
                else if (p->action == GAME_ACT_SOLO && wasAction != GAME_ACT_SOLO && holder == wasHolder && !wasOn) { carries++; leave = fmaxf(leave, moved - ran); }
                else if (p->action == GAME_ACT_NONE && game.ball_on_hurley && wasAction == GAME_ACT_NONE && s->gait < HOP_REST && handOver.t > handOver.takes)
                    onto = fmaxf(onto, Vector3Distance(hurleyFlatWorld(s, p, poseYaw(s, p)), ballDrawPos));
            }
            wasHolder = holder;
            wasAction = holder >= 0 ? game.players[team][pi].action : 0;
            wasOn = game.ball_on_hurley;
        }
    }
    printf("hands on the ball, in play: %d catches, wrist to ball %.3f m at worst from the moment it arrives, %d from behind him; %d lifts, ball moves %.2f m "
           "as he bends, %.3f m from the wrist after; %d carried to the hurley, %.3f m jump, %.3f m off the bas\n",
           catches, arrive, blind, lifts, bend, held, carries, leave, onto);
    return catches >= 20 && lifts >= 10 && carries >= 20 && arrive < limit && held < limit && bend < 0.30f && leave < 0.05f && onto < 0.02f && blind * 5 <= catches;
}

/* A defender running beside the carrier puts a shoulder in: their shoulders meet, the carrier goes over the other way,
 * keeps the ball and comes upright again. */
static int validate_shoulder(void)
{
    const float dt = 1.0f / 60.0f;
    int side;
    for (side = -1; side <= 1; side += 2) {
        GamePlayer *def = &game.players[0][6], *car = &game.players[1][9];
        AnimState *sd = &as[6], *sc = &as[GAME_TEAM_SIZE + 9];
        float gap = -1.0f, over = 0.0f, last = 0.0f, worstStep = 0.0f, was = 0.0f;
        int tick, k, hit = -1, kept = 1;
        game_init(&game);
        memset(as, 0, sizeof as);
        game.tactical_ai = 1;
        for (k = 0; k < GAME_TEAM_SIZE; k++) { game.players[0][k].x = 6.0f; game.players[1][k].x = 134.0f; }
        car->x = car->last_x = 80.0f; car->z = car->last_z = 44.0f; car->facing_x = -1.0f; car->facing_z = 0.0f; car->vel_x = -6.0f;
        def->x = def->last_x = 80.1f; def->z = def->last_z = 44.0f + 1.3f * (float)side; def->facing_x = -1.0f; def->facing_z = 0.0f; def->vel_x = -6.0f;
        game.ball_team = game.prev_ball_team = 1; game.ball_player = game.prev_ball_player = 9;
        for (tick = 0; tick < 90; tick++) {
            int m, running;
            if (tick == 10) {
                def->action = GAME_ACT_TACKLE; def->action_time = 0.0f; def->action_released = 1; def->shouldering = 1;
                game.duel_kind = GAME_DUEL_SHOULDER; game.duel_team = 0; game.duel_player = 6; game.duel_time = 0.30f;
            }
            running = game.duel_kind == GAME_DUEL_SHOULDER;
            game_update_two(&game, NULL, NULL, dt);
            if (hit < 0 && game.ball_team != 1) kept = 0;
            worldDrawSerial++; headlessClock += dt;
            for (m = 0; m < 2; m++) {
                GamePlayer *p = m ? car : def;
                AnimState *s = m ? sc : sd;
                int clip; float t;
                s->yawInit = 1; s->bodyYaw = s->faceYaw = yawOf(p->facing_x, p->facing_z);
                s->speed = sqrtf(p->vel_x * p->vel_x + p->vel_z * p->vel_z);
                advanceGait(s, p->vel_x, p->vel_z, dt);
                desiredClip(m, m ? 9 : 6, p, s, dt, &clip, &t);
                poseCharacter(s, clip, t, dt);
            }
            {
                float tip = sqrtf(sc->leanX * sc->leanX + sc->leanZ * sc->leanZ);
                worstStep = fmaxf(worstStep, fabsf(tip - was));
                was = tip;
                if (hit >= 0) over = fmaxf(over, tip);
                last = tip;
            }
            if (running && game.duel_kind == GAME_DUEL_NONE) {
                int a, b, up[2] = { boneArmUL, boneArmUR };
                hit = tick;
                gap = 9.0f;
                for (a = 0; a < 2; a++) for (b = 0; b < 2; b++)
                    gap = fminf(gap, Vector3Distance(boneWorld(sd, up[a], def->x, def->z, sd->bodyYaw), boneWorld(sc, up[b], car->x, car->z, sc->bodyYaw)));
                if (car->stumble_time <= 0.0f || car->bump_z * (float)side >= 0.0f) { fprintf(stderr, "shoulder did not land\n"); return 0; }
            }
        }
        printf("shoulder side %+d: lands after %.2f s, shoulder joints %.2f m apart, carrier tips %.2f rad and is back to %.3f; most in a frame %.3f\n",
               side, (hit - 10) * dt, gap, over, last, worstStep);
        if (hit < 0 || !kept || gap > 0.45f || over < 0.20f || last > 0.03f || worstStep > 0.12f) return 0;
    }
    return 1;
}

/* Two men under a dropping ball. The one who catches it has his hand on it and his feet off the ground; the one who
 * breaks it has his hurley there; and the ball does not jump when it changes from flight to hand. */
static int validate_high_balls(void)
{
    const float dt = 1.0f / 60.0f;
    unsigned seed;
    int caught = 0, broken = 0;
    float limit, worstHand = 0.0f, worstBas = 0.0f, worstJump = 0.0f, leastRise = 9.0f, worstSlide = 0.0f;
    for (seed = 1; seed <= 60; seed++) {
        int k, m, tick;
        float rise[2] = { 0, 0 };
        int holder = -1;
        game_init(&game);
        memset(as, 0, sizeof as);
        game.tactical_ai = 1;
        game.rng = seed * 7919u;
        for (k = 0; k < GAME_TEAM_SIZE; k++) { game.players[0][k].x = 6.0f; game.players[1][k].x = 134.0f; }
        for (m = 0; m < 2; m++) {
            GamePlayer *p = &game.players[m][8];
            p->x = p->last_x = m ? 70.45f : 69.55f; p->z = p->last_z = 40.0f + (float)(seed % 5) * 0.1f;
            p->facing_x = m ? -1.0f : 1.0f; p->facing_z = 0.0f;
        }
        game.ball_team = game.ball_player = -1;
        game.ball.x = 70.0f; game.ball.z = 40.3f; game.ball.height = 7.0f + (float)(seed % 4); game.ball.in_flight = 1;
        game.ball.velocity_x = game.ball.velocity_z = 0.0f; game.ball.velocity_y = -4.0f;
        game.last_release_team = game.last_touch_team = (int)(seed & 1u); game.last_release_player = 3;
        ballDrawPos = W(game.ball.x, game.ball.height, game.ball.z);
        for (tick = 0; tick < 150; tick++) {
            Vector3 was = ballDrawPos, bas[2], hand[2];
            int spent[2], loose = game.ball_team < 0;
            for (m = 0; m < 2; m++) {
                const GamePlayer *p = &game.players[m][8];
                AnimState *s = &as[m * GAME_TEAM_SIZE + 8];
                spent[m] = p->leap_hurley == GAME_LEAP_SPENT;
                bas[m] = s->poseValid ? hurleyBasWorld(s, p, poseYaw(s, p)) : (Vector3){ 0 };
                hand[m] = s->poseValid ? boneWorld(s, boneHandL, p->x, p->z, poseYaw(s, p)) : (Vector3){ 0 };
            }
            game_update_two(&game, NULL, NULL, dt);
            worldDrawSerial++;
            headlessClock += dt;
            if (loose && game.event == GAME_EVENT_BREAKING_BALL && game.ball_team < 0) {
                for (m = 0; m < 2; m++)
                    if (!spent[m] && game.players[m][8].leap_hurley == GAME_LEAP_SPENT && game.last_touch_team == m) {
                        worstBas = fmaxf(worstBas, Vector3Distance(bas[m], W(game.ball.x, game.ball.height, game.ball.z)));
                        broken++;
                    }
                break;
            }
            for (m = 0; m < 2; m++) {
                GamePlayer *p = &game.players[m][8];
                AnimState *s = &as[m * GAME_TEAM_SIZE + 8];
                Vector3 foot0 = s->pose[boneFootL].translation;
                int clip, had = s->poseValid, wasDown = s->leapOn && s->leapT < s->leap.dip * 0.5f;
                float t, low, wasX = s->lastX, moved;
                s->yawInit = 1; s->bodyYaw = s->faceYaw = yawOf(m ? -1.0f : 1.0f, 0.0f);
                moved = had ? fabsf(p->x - wasX) / dt : 0.0f;
                s->speed = Lerp(s->speed, moved, 0.35f);
                s->lastX = p->x; s->lastZ = p->z;
                advanceGait(s, p->vel_x, p->vel_z, dt);
                advanceLeap(s, p, dt);
                desiredClip(m, 8, p, s, dt, &clip, &t);
                poseCharacter(s, clip, t, dt);
                low = fminf(s->pose[boneFootL].translation.y, s->pose[boneFootR].translation.y);
                rise[m] = fmaxf(rise[m], low);
                if (wasDown && s->leapT > 0.09f && moved < 0.05f) worstSlide = fmaxf(worstSlide, fabsf(s->pose[boneFootL].translation.x - foot0.x));
            }
            if (game.ball_team < 0) ballDrawPos = W(game.ball.x, game.ball.height, game.ball.z);
            else if (game.ball_player == 8) {
                m = game.ball_team;
                ballDrawPos = carriedBall(m, 8);
                if (loose && game.event == GAME_EVENT_HIGH_FIELD) {
                    caught++;
                    holder = m;
                    worstHand = fmaxf(worstHand, Vector3Distance(hand[m], was));
                    leastRise = fminf(leastRise, rise[m]);
                }
                if (holder == m && game.players[m][8].action == GAME_ACT_CATCH) worstJump = fmaxf(worstJump, Vector3Distance(ballDrawPos, was));
                if (game.players[m][8].action_time > 0.5f) break;
            }
        }
    }
    printf("high balls: %d caught, hand %.3f m from the ball at worst, feet %.2f m up at least; %d broken, hurley %.3f m at worst; "
           "ball moves %.3f m a frame at most; planted foot %.3f m\n", caught, worstHand, leastRise, broken, worstBas, worstJump, worstSlide);
    limit = MODEL_BONECOUNT(model) >= 60 ? 0.35f : 0.45f;       /* the old fallback model has shorter arms than the squad that plays */
    printf("high balls: limit %.2f m on this model (%d joints)\n", limit, MODEL_BONECOUNT(model));
    return caught >= 5 && broken >= 15 && worstHand < limit && worstBas < limit && worstJump < limit + 0.05f && leastRise > 0.15f && worstSlide < 0.03f;
}

typedef struct {
    GameState g;
    AnimState s;
    AMSyncTraceWriter trace;
    int is_strike;
    int prev_action;
    int action_samples;
    int pose_samples;
    int release_count;
    int contact_logged;
    int cur_frame;
} HurCaptureAdapter;

static void hur_adapter_on_release(GameState *g, int team, int player, int action, void *user)
{
    HurCaptureAdapter *ad = (HurCaptureAdapter *)user;
    char meta[192];
    if (!ad || team != 0 || player != 9) return;
    ad->release_count++;
    snprintf(meta, sizeof meta, "{\"holder_team\": %d, \"holder_player\": %d, \"in_flight\": %d}",
             g->ball_team, g->ball_player, g->ball.in_flight);
    am_sync_trace_add_event(&ad->trace, ad->cur_frame, (double)ad->cur_frame / 30.0,
                            "release", action == GAME_ACT_HANDPASS ? "handpass" : "strike",
                            team, player, meta);
}

static int hur_adapter_init(void *ctx, const AMCaptureConfig *cfg)
{
    HurCaptureAdapter *ad = (HurCaptureAdapter *)ctx;
    const char *exp_json;
    memset(ad, 0, sizeof *ad);
    ad->is_strike = (cfg->scenario_id && strcmp(cfg->scenario_id, "strike") == 0);
    ad->prev_action = GAME_ACT_NONE;
    haveModel = 1;
    detectContacts();

    game_init(&ad->g);
    ad->g.ai_support = 1;
    game_start_half(&ad->g, 1);
    ad->g.restart_pending = 0;
    ad->g.restart_type = GAME_RESTART_NONE;
    ad->g.players[0][9].x = 70.0f;
    ad->g.players[0][9].z = 42.0f;
    ad->g.players[0][9].facing_x = 1.0f;
    ad->g.players[0][9].facing_z = 0.0f;
    ad->g.ball_team = 0;
    ad->g.ball_player = 9;
    ad->g.ball.in_flight = 0;
    ad->g.on_release = hur_adapter_on_release;
    ad->g.user = ad;
    game_select_player(&ad->g, 9);

    memset(&ad->s, 0, sizeof ad->s);
    ad->s.clip = C_IDLE;
    ad->s.prevClip = -1;
    ad->s.blend = 1.0f;
    ad->s.lastX = ad->g.players[0][9].x;
    ad->s.lastZ = ad->g.players[0][9].z;

    if (ad->is_strike) {
        exp_json =
            "{\"max_tick_gap\": 1, \"max_time_skew_s\": 0.0025, "
            "\"require_unique_sample_ids\": true, \"require_unique_sim_ticks\": true, "
            "\"min_pose_drawn_ratio\": 1.0, "
            "\"required_events\": ["
            "{\"event_type\": \"action_start\", \"action\": \"strike\", \"min_count\": 1, \"max_count\": 1}, "
            "{\"event_type\": \"release\", \"action\": \"strike\", \"min_count\": 1, \"max_count\": 1}"
            "], "
            "\"contact_windows\": ["
            /* the ball is in the hand as the swing starts; where the hurley meets
             * it is measured at contact by validate_hurley_contact */
            "{\"event_type\": \"action_start\", \"action\": \"strike\", \"joint\": \"left_wrist\", "
            "\"min_offset_s\": 0.0, \"max_offset_s\": 0.04, \"max_dist_m\": 0.20, \"require_sample_in_window\": true}"
            "]}";
    } else {
        exp_json =
            "{\"max_tick_gap\": 1, \"max_time_skew_s\": 0.0025, "
            "\"require_unique_sample_ids\": true, \"require_unique_sim_ticks\": true, "
            "\"min_pose_drawn_ratio\": 1.0, "
            "\"required_events\": ["
            "{\"event_type\": \"action_start\", \"action\": \"solo\", \"min_count\": 1, \"max_count\": 1}, "
            "{\"event_type\": \"contact\", \"action\": \"solo\", \"min_count\": 1, \"max_count\": 1}, "
            "{\"event_type\": \"action_end\", \"action\": \"solo\", \"min_count\": 1, \"max_count\": 1}"
            "], "
            "\"contact_windows\": ["
            "{\"event_type\": \"contact\", \"action\": \"solo\", \"joint\": \"hurley_bas\", "
            "\"min_offset_s\": -0.04, \"max_offset_s\": 0.04, \"max_dist_m\": 0.15, \"require_sample_in_window\": true}"
            "]}";
    }

    if (cfg->trace_path && *cfg->trace_path) {
        if (am_sync_trace_open(&ad->trace, cfg->trace_path, cfg->client_id, cfg->scenario_id,
                               cfg->mode_id, cfg->fps, cfg->fps, exp_json) != 0 ||
            am_sync_trace_set_coordinate_spaces(&ad->trace,
                "{\"actor_pos\":\"render_world\",\"prop_pos\":\"render_world\","
                "\"joints\":\"render_world\",\"units\":\"m\","
                "\"origin\":\"pitch_center\",\"up_axis\":\"y\","
                "\"actor_pos_role\":\"simulation_root_transformed\","
                "\"prop_pos_role\":\"mixed_carried_presentation_and_loose_simulation\","
                "\"joints_role\":\"rendered_bone_proxy\"}") != 0)
            return -1;
    }
    return 0;
}

static void hur_adapter_input(void *ctx, int frame, AMCaptureInputFrame *out)
{
    HurCaptureAdapter *ad = (HurCaptureAdapter *)ctx;
    if (frame <= 30) {
        return;
    } else if (frame <= 60) {
        out->move_x = 0.55f;
    } else if (frame <= 75) {
        out->move_x = 1.0f;
        out->sprint = 1;
    } else if (frame == 76) {
        out->move_x = 0.55f;
        if (ad->is_strike) out->shoot_btn = 1;
        else out->secondary_btn = 1;
    } else if (frame <= 105) {
        out->move_x = 0.55f;
    }
}

static int hur_adapter_step(void *ctx, int frame, const AMCaptureInputFrame *in, float dt)
{
    HurCaptureAdapter *ad = (HurCaptureAdapter *)ctx;
    GameInput gi = {0};
    int ev_logged = 0;
    int releases_before = ad->release_count;
    const GamePlayer *p;
    gi.move_x = in->move_x;
    gi.move_z = in->move_z;
    gi.sprint = in->sprint;
    gi.kick = in->shoot_btn;
    gi.solo = in->secondary_btn;
    for (int t = 0; t < 2; ++t) for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
        if (t == 0 && i == 9) continue;
        ad->g.players[t][i].x = 4.0f + (float)i;
        ad->g.players[t][i].z = t ? 4.0f : 80.0f;
        ad->g.players[t][i].action = GAME_ACT_NONE;
    }
    ad->cur_frame = frame;
    game_update(&ad->g, gi, dt);
    ev_logged += ad->release_count - releases_before;
    p = &ad->g.players[0][9];
    if (ad->trace.active) {
        const char *aname = p->action == GAME_ACT_SOLO ? "solo" :
                            p->action == GAME_ACT_KICK ? "strike" : "none";
        char meta[192];
        snprintf(meta, sizeof meta, "{\"holder_team\": %d, \"holder_player\": %d, \"in_flight\": %d}",
                 ad->g.ball_team, ad->g.ball_player, ad->g.ball.in_flight);
        if (ad->prev_action == GAME_ACT_NONE && p->action != GAME_ACT_NONE) {
            am_sync_trace_add_event(&ad->trace, frame, (double)frame / 30.0,
                                    "action_start", aname, 0, 9, meta);
            ad->contact_logged = 0;
            ev_logged++;
        }
        if (p->action == GAME_ACT_SOLO && !ad->contact_logged &&
            p->action_time >= game_action_contact(GAME_ACT_SOLO)) {
            am_sync_trace_add_event(&ad->trace, frame, (double)frame / 30.0,
                                    "contact", "solo", 0, 9, meta);
            ad->contact_logged = 1;
            ev_logged++;
        }
        if (ad->prev_action != GAME_ACT_NONE && p->action == GAME_ACT_NONE) {
            const char *pname = ad->prev_action == GAME_ACT_SOLO ? "solo" :
                                ad->prev_action == GAME_ACT_KICK ? "strike" : "none";
            am_sync_trace_add_event(&ad->trace, frame, (double)frame / 30.0,
                                    "action_end", pname, 0, 9, meta);
            ev_logged++;
        }
    }
    if (!ad->is_strike && p->action == GAME_ACT_SOLO) {
        ad->action_samples++;
        if (ad->g.ball_team != 0 || ad->g.ball_player != 9 || ad->g.ball.in_flight) return -1;
    }
    ad->prev_action = p->action;
    return ev_logged;
}

static int hur_adapter_pose(void *ctx, int frame, int sim_tick, double sim_time)
{
    HurCaptureAdapter *ad = (HurCaptureAdapter *)ctx;
    const GamePlayer *p = &ad->g.players[0][9];
    AnimState *s = &as[9];      /* the squad's own slot, as in the game: the free hand and the cradle look him up there */
    GameState savedGame = game;
    int clip = C_IDLE;
    float t = 0.0f;
    float dt = 1.0f / 30.0f;
    float yaw;
    Vector3 bas, rw, lw, ball;
    char jbuf[320];
    float ap[3], pp[3];

    game = ad->g;
    *s = ad->s;
    {
        float face = yawOf(p->facing_x, p->facing_z);
        if (!s->yawInit) { s->bodyYaw = s->faceYaw = face; s->yawInit = 1; }
        s->bodyYaw = face;
        s->faceYaw = face;
    }
    s->prevSpeed = s->speed;
    s->speed = hypotf(p->x - s->lastX, p->z - s->lastZ) / dt;
    s->lastX = p->x;
    s->lastZ = p->z;

    desiredClip(0, 9, p, s, dt, &clip, &t);
    headlessClock += dt;
    poseCharacter(s, clip, t, dt);

    yaw = poseYaw(s, p);
    bas = hurleyBasWorld(s, p, yaw);
    rw = boneWorld(s, boneHandR, p->x, p->z, yaw);
    lw = boneWorld(s, boneHandL, p->x, p->z, yaw);
    if (game.ball_team == 0 && game.ball_player == 9) {
        ball = carriedBall(0, 9);
    } else {
        ball = W(game.ball.x, game.ball.height, game.ball.z);
    }
    game = savedGame;
    ad->s = *s;

    if (!ad->is_strike && p->action == GAME_ACT_SOLO) ad->pose_samples++;
    /* Keep actor, prop and joints in the same centered render-world frame.
     * The simulation's raw pitch coordinates are not render-world coordinates. */
    ap[0] = p->x - HL; ap[1] = 0.0f; ap[2] = p->z - HW;
    pp[0] = ball.x; pp[1] = ball.y; pp[2] = ball.z;
    snprintf(jbuf, sizeof jbuf,
             "{\"hurley_bas\": [%.4f, %.4f, %.4f], \"right_wrist\": [%.4f, %.4f, %.4f], \"left_wrist\": [%.4f, %.4f, %.4f]}",
             bas.x, bas.y, bas.z, rw.x, rw.y, rw.z, lw.x, lw.y, lw.z);
    if (ad->trace.active) {
        am_sync_trace_add_sample(&ad->trace, sim_tick, sim_time, 1, s->clip, s->t, ap, pp, jbuf);
    }
    (void)frame;
    return 1;
}

static int hur_adapter_eval(void *ctx, int frames_executed)
{
    HurCaptureAdapter *ad = (HurCaptureAdapter *)ctx;
    int ok = 1;
    if (frames_executed != 150) ok = 0;
    if (!ad->is_strike) {
        if (ad->action_samples < 2 || ad->pose_samples != ad->action_samples ||
            ad->g.players[0][9].action == GAME_ACT_SOLO)
            ok = 0;
    } else {
        if (ad->release_count != 1) ok = 0;
    }
    if (ad->trace.active) am_sync_trace_close(&ad->trace);
    return ok ? 0 : 1;
}

static int run_capture_harness_cli(int argc, char **argv)
{
    const char *asset = NULL;
    const char *scenario = "solo_carry";
    const char *mode = "default";
    const char *trace_path = NULL;
    const char *artifact_dir = NULL;
    AMCaptureConfig cfg;
    AMCaptureHooks hooks;
    AMCaptureStats stats;
    HurCaptureAdapter ad;
    int rc;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--model") == 0 && i + 1 < argc) asset = argv[++i];
        else if (strcmp(argv[i], "--scenario") == 0 && i + 1 < argc) scenario = argv[++i];
        else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) mode = argv[++i];
        else if (strcmp(argv[i], "--trace") == 0 && i + 1 < argc) trace_path = argv[++i];
        else if (strcmp(argv[i], "--artifacts") == 0 && i + 1 < argc) artifact_dir = argv[++i];
    }
    if (!asset) {
        asset = (strcmp(mode, "fallback") == 0) ? "assets/hurler_home.glb" : "assets/hurler_squad.glb";
    }
    if (!load_hurler_model(asset)) {
        fprintf(stderr, "Capture harness: failed to load hurler model %s\n", asset);
        return 1;
    }
    am_capture_config_init(&cfg, "hurling", scenario, mode, 30, 150);
    cfg.trace_path = trace_path;
    cfg.artifact_dir = artifact_dir;
    memset(&hooks, 0, sizeof hooks);
    hooks.init_scenario = hur_adapter_init;
    hooks.input_for_frame = hur_adapter_input;
    hooks.step_sim = hur_adapter_step;
    hooks.capture_pose = hur_adapter_pose;
    hooks.evaluate_acceptance = hur_adapter_eval;
    hooks.user_ctx = &ad;
    rc = am_capture_run(&cfg, &hooks, &stats);
    printf("capture_harness client=hurling scenario=%s mode=%s frames=%d samples=%d passed=%d\n",
           scenario, mode, stats.frames_executed, stats.pose_samples, stats.acceptance_passed);
    UnloadModelAnimations(anims, animCount);
    return rc;
}

/* The moves as the game draws them, from the middle of the pitch, frame by frame, so that they can go into Sprite Forge as clips (tools/export_moves.py).
 * z is the way he faces, the man (or a ball on the grass) at the origin. Each frame has the eighteen main joints, the ball
 * until it leaves him, and the hurley from the hand to the middle of the bas. */
#define EXPORT_BONES 18
static int export_moves(const char *out)
{
    static const struct { const char *name; int action, on_hurley, restart, player; float speed; } MOVES[] = {
        { "strike", GAME_ACT_KICK, 0, 0, 9, 0.0f }, { "strike_run", GAME_ACT_KICK, 0, 0, 9, 6.0f },
        { "puckout", GAME_ACT_KICKOUT, 0, GAME_RESTART_KICKOUT, 0, 0.0f }, { "free", GAME_ACT_FREE_KICK, 0, GAME_RESTART_FREE, 9, 0.0f },
        { "ground_strike", GAME_ACT_GROUND_KICK, 0, 0, 9, 0.0f }, { "lift", GAME_ACT_PICKUP, 0, 0, 9, 3.0f },
        { "hand_pass", GAME_ACT_HANDPASS, 0, 0, 9, 0.0f }, { "solo", GAME_ACT_SOLO, 1, 0, 9, 6.0f },
        { "hook", GAME_ACT_HOOK, 0, 0, 9, 2.0f }, { "block", GAME_ACT_BLOCK, 0, 0, 9, 2.0f } };
    const float dt = 1.0f / 60.0f;
    FILE *f = fopen(out, "wb");
    int m, b;
    if (!f || MODEL_BONECOUNT(model) < EXPORT_BONES) { if (f) fclose(f); return 0; }
    fprintf(f, "{\"fps\":60,\"moves\":[");
    for (m = 0; m < (int)(sizeof MOVES / sizeof *MOVES); m++) {
        int act = MOVES[m].action, idx = MOVES[m].player, i, lead = 12, n;
        float contact = game_action_contact(act), length = game_action_duration(act);
        GamePlayer *p;
        AnimState *s = &as[idx];
        game_init(&game);
        memset(as, 0, sizeof as);
        memset(&handOver, 0, sizeof handOver);
        handOver.holder = -1;
        game.tactical_ai = 1;
        for (i = 0; i < GAME_TEAM_SIZE; i++) game.players[0][i].x = game.players[1][i].x = 5.0f;
        p = &game.players[0][idx];
        p->x = HL; p->z = HW; p->facing_x = 0.0f; p->facing_z = 1.0f;
        game.ball_team = 0; game.ball_player = idx; game.ball_on_hurley = MOVES[m].on_hurley;
        game.ball.x = p->x; game.ball.z = p->z; game.ball.height = 1.05f; game.ball.in_flight = 0;
        game.restart_pending = MOVES[m].restart != 0; game.restart_type = MOVES[m].restart;
        s->yawInit = 1; s->lastX = p->x; s->lastZ = p->z;
        n = lead + (int)(length / dt);
        fprintf(f, "%s{\"name\":\"%s\",\"lead\":%.4f,\"contact\":%.4f,\"speed\":%.1f,\"frames\":[", m ? "," : "", MOVES[m].name, lead * dt, contact, MOVES[m].speed);
        for (i = -90; i <= n; i++) {         /* a second and a half to settle first */
            float now = (float)(i - lead) * dt, t, px = p->x, pz = p->z, yaw;
            int clip;
            Vector3 ball, hand, bas;
            p->action = now >= 0.0f ? act : GAME_ACT_NONE;
            p->action_time = fmaxf(now, 0.0f);
            p->vel_z = MOVES[m].speed; p->vel_x = 0.0f;
            p->movement = Clamp(MOVES[m].speed / 7.0f, 0.0f, 1.0f);
            p->release_dx = 0.0f; p->release_dz = 1.0f; p->release_speed = act == GAME_ACT_HANDPASS ? 12.0f : 24.0f; p->release_lift = 6.0f;
            p->action_released = contact > 0.01f && now >= contact;
            if (act == GAME_ACT_PICKUP) { game.ball_team = now >= 0.0f ? 0 : -1; game.ball_player = now >= 0.0f ? idx : -1;
                if (now < 0.0f) { ballDrawPos = handOver.was = (Vector3){ 0.0f, BALL_R, 0.66f }; game.ball.x = p->x; game.ball.z = p->z + 0.66f; game.ball.height = BALL_R; } }
            if (p->action_released) { game.restart_pending = 0; game.ball_team = game.ball_player = -1; }
            s->speed = MOVES[m].speed;
            worldDrawSerial++;
            headlessClock += dt;
            noteHandOver(dt);
            standToBall(0, idx, s, dt, &px, &pz);
            turnBody(s, p, 0, idx, p->x, p->z, 0.0f, MOVES[m].speed * dt, dt);
            advanceGait(s, 0.0f, MOVES[m].speed, dt);
            desiredClip(0, idx, p, s, dt, &clip, &t);
            poseCharacter(s, clip, t, dt);
            yaw = poseYaw(s, p);
            if (i < 0 || i % 2) continue;       /* thirty a second */
            fprintf(f, "%s{\"pose\":[", i ? "," : "");
            for (b = 0; b < EXPORT_BONES; b++) {
                Vector3 at = boneWorld(s, b, px, pz, yaw);
                Quaternion q = QuaternionNormalize(QuaternionMultiply(QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, yaw), poseBoneRotation(s->pose, b)));
                fprintf(f, "%s[%.5f,%.5f,%.5f,%.6f,%.6f,%.6f,%.6f]", b ? "," : "", at.x, at.y, at.z, q.x, q.y, q.z, q.w);
            }
            hand = boneWorld(s, boneHurley, px, pz, yaw);
            bas = hurleyBasWorld(s, p, yaw);
            fprintf(f, "],\"hurley\":[%.4f,%.4f,%.4f,%.4f,%.4f,%.4f],\"ball\":", hand.x, hand.y, hand.z, bas.x + px - p->x, bas.y, bas.z + pz - p->z);
            if (p->action_released) { ballDrawPos.z += p->release_speed * 2.0f * dt; fputs("null}", f); }        /* he watches it go */
            else if (act == GAME_ACT_PICKUP && now < 0.0f) fprintf(f, "[0,%.4f,0.66]}", BALL_R);       /* on the grass in front of him */
            else {
                ball = heldBall(0, idx);
                ballDrawPos = ball;
                fprintf(f, "[%.4f,%.4f,%.4f]}", ball.x + (act == GAME_ACT_FREE_KICK || act == GAME_ACT_GROUND_KICK ? 0.0f : px - p->x), ball.y, ball.z + (act == GAME_ACT_FREE_KICK || act == GAME_ACT_GROUND_KICK ? 0.0f : pz - p->z));
            }
        }
        fputs("]}", f);
    }
    fputs("]}\n", f);
    return fclose(f) == 0;
}

/* Distance from a point to the grip region of the hurley shaft (handle to 0.32 m). */
static float grip_shaft_distance(const AnimState *s, Vector3 hand)
{
    Vector3 top, bas, d, closest;
    float len, t;
    if (boneHurley < 0) return 99.0f;
    top = s->pose[boneHurley].translation;
    bas = hurleyBasLocal(s);
    d = Vector3Subtract(bas, top);
    len = Vector3Length(d);
    if (len < 1e-4f) return Vector3Distance(hand, top);
    t = Vector3DotProduct(Vector3Subtract(hand, top), d) / (len * len);
    if (t < 0.0f) t = 0.0f;
    if (t > 0.32f / len) t = 0.32f / len;
    closest = Vector3Add(top, Vector3Scale(d, t));
    return Vector3Distance(hand, closest);
}

static int knee_inverted(const Transform *pose, int thigh, int calf, int foot)
{
    return knee_is_backward(pose, thigh, calf, foot);
}

static float arm_angle_deg(const Transform *pose, int upper, int lower, int hand)
{
    Vector3 a = Vector3Subtract(pose[upper].translation, pose[lower].translation);
    Vector3 b = Vector3Subtract(pose[hand].translation, pose[lower].translation);
    float la = Vector3Length(a), lb = Vector3Length(b), d;
    if (la < 1e-4f || lb < 1e-4f) return 180.0f;
    d = Vector3DotProduct(a, b) / (la * lb);
    if (d > 1.0f) d = 1.0f;
    if (d < -1.0f) d = -1.0f;
    return acosf(d) * RAD2DEG;
}

static float point_segment_distance(Vector3 p, Vector3 a, Vector3 b)
{
    Vector3 ab = Vector3Subtract(b, a);
    float len2 = Vector3DotProduct(ab, ab), t;
    Vector3 closest;
    if (len2 < 1e-8f) return Vector3Distance(p, a);
    t = Vector3DotProduct(Vector3Subtract(p, a), ab) / len2;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    closest = Vector3Add(a, Vector3Scale(ab, t));
    return Vector3Distance(p, closest);
}

/* Two-hand grip, plant slip, knee inversion and contact timing on the shipping pose path. */
static int validate_action_fidelity(void)
{
    static const struct {
        const char *name;
        int act, on_hurley, two_hand;
        float speed;
    } CASE[] = {
        { "ground_strike", GAME_ACT_GROUND_KICK, 0, 1, 0.0f },
        { "overhead_strike", GAME_ACT_KICK, 0, 1, 0.0f },
        { "puckout", GAME_ACT_KICKOUT, 0, 1, 0.0f },
        { "free", GAME_ACT_FREE_KICK, 0, 1, 0.0f },
        { "lift", GAME_ACT_PICKUP, 0, 1, 2.5f },
        { "solo", GAME_ACT_SOLO, 1, 0, 6.0f },
        { "hook", GAME_ACT_HOOK, 0, 1, 2.0f },
        { "block", GAME_ACT_BLOCK, 0, 1, 2.0f }
    };
    const float dt = 1.0f / 60.0f;
    int ci, fail = 0;
    printf("contact_coverage");
    for (int a = 1; a < GAME_ACT_COUNT; a++) {
        float c = game_action_contact(a);
        int row = sidecar_action_index(a);
        int annotated = row >= 0 && hurlingSidecar.action_contact_frame[row] >= 0;
        if (!annotated && (a == GAME_ACT_SOLO || a == GAME_ACT_PICKUP || a == GAME_ACT_CATCH ||
                           a == GAME_ACT_TACKLE || a == GAME_ACT_DIVE || a == GAME_ACT_TRIP))
            printf(" missing:%d", a);
        else if (annotated)
            printf(" annotated:%d@%.3f", a, c);
    }
    printf("\n");
    /* Missing annotations stay missing: the compiled fallback must not invent a
     * sidecar contact frame for solo, lift, catch, tackle, dive or trip. */
    {
        static const int missing[] = {
            GAME_ACT_SOLO, GAME_ACT_PICKUP, GAME_ACT_CATCH,
            GAME_ACT_TACKLE, GAME_ACT_DIVE, GAME_ACT_TRIP
        };
        for (int i = 0; i < 6; i++) {
            int row = sidecar_action_index(missing[i]);
            if (row >= 0 && hurlingSidecar.action_contact_frame[row] >= 0) {
                fprintf(stderr, "action %d gained a fabricated sidecar contact\n", missing[i]);
                return 0;
            }
        }
    }

    {
    float gripMax = model.boneCount >= 52 ? 0.14f : 0.24f;
    float gripContact = model.boneCount >= 52 ? 0.08f : 0.16f;
    for (ci = 0; ci < (int)(sizeof CASE / sizeof *CASE); ci++) {
        AnimState *s = &as[9];
        GamePlayer *p = &game.players[0][9];
        float dur = game_action_duration(CASE[ci].act);
        float contact = game_action_contact(CASE[ci].act);
        float maxGripL = 0.0f, gripAtContact = 99.0f, maxSlip = 0.0f;
        float prevPosed[2][2] = { { 0 } }, prevRaw[2][2] = { { 0 } };
        int haveFoot[2] = { 0, 0 };
        float basAtContact = 99.0f, basBefore = 0.0f, sepAfter = 0.0f;
        float minElbowClear = 99.0f, minElbowAng = 999.0f, maxElbowAng = 0.0f;
        float maxLenErr = 0.0f, maxTwistGap = 0.0f;
        int twistL = findBoneName("L_fore_tw"), twistR = findBoneName("R_fore_tw");
        int knees = 0, samples = 0, twoHandSamples = 0;
        int steps = (int)(dur / dt) + 2;
        game_init(&game);
        memset(as, 0, sizeof as);
        memset(&handOver, 0, sizeof handOver);
        handOver.holder = -1;
        game.ball_team = 0; game.ball_player = 9;
        game.ball_on_hurley = CASE[ci].on_hurley;
        p->x = HL; p->z = HW; p->facing_x = 0.0f; p->facing_z = 1.0f;
        p->release_speed = 28.0f; p->release_dx = 0.0f; p->release_dz = 1.0f;
        s->yawInit = 1; s->bodyYaw = s->faceYaw = 0.0f;
        s->lastX = p->x; s->lastZ = p->z;
        s->speed = CASE[ci].speed;
        if (CASE[ci].act == GAME_ACT_PICKUP) {
            game.ball.x = p->x; game.ball.z = p->z + 0.66f; game.ball.height = BALL_R;
        }
        if (CASE[ci].act == GAME_ACT_HOOK || CASE[ci].act == GAME_ACT_BLOCK) {
            game.ball_team = 1; game.ball_player = 9;
            /* Close enough for the posed reach. The live duel test already
             * checks the hurley against its mark after the players close. */
            game.players[1][9].x = HL + 0.28f; game.players[1][9].z = HW + 1.22f;
            game.players[1][9].facing_x = 0.0f; game.players[1][9].facing_z = -1.0f;
            game.ball.x = game.players[1][9].x; game.ball.z = game.players[1][9].z;
            game.ball.height = 1.0f;
            game.duel_kind = CASE[ci].act == GAME_ACT_HOOK ? GAME_DUEL_HOOK : GAME_DUEL_BLOCK;
            game.duel_team = 0; game.duel_player = 9; game.duel_time = 0.30f;
        }
        for (int step = 0; step <= steps; step++) {
            float now = (float)step * dt;
            int clip; float t;
            Vector3 bas, ball, footL, footR, handL, handR;
            float gripL, gripR;
            p->action = CASE[ci].act;
            p->action_time = now;
            p->vel_z = CASE[ci].speed;
            s->speed = CASE[ci].speed;
            if (CASE[ci].act == GAME_ACT_HOOK || CASE[ci].act == GAME_ACT_BLOCK)
                game.duel_time = fmaxf(0.30f - now, 0.0f);
            if (CASE[ci].speed > 0.1f) { p->z += CASE[ci].speed * dt; s->lastZ = p->z; }
            if (CASE[ci].act == GAME_ACT_PICKUP) {
                /* The lift starts over the ball. Leaving the ball behind a
                 * running player measured the chase, not the hurley going under it. */
                game.ball.x = p->x; game.ball.z = p->z + 0.66f; game.ball.height = BALL_R;
            }
            desiredClip(0, 9, p, s, dt, &clip, &t);
            worldDrawSerial++;
            headlessClock += dt;
            if (CASE[ci].act == GAME_ACT_HOOK || CASE[ci].act == GAME_ACT_BLOCK) {
                GamePlayer *o = &game.players[1][9];
                AnimState *os = &as[GAME_TEAM_SIZE + 9];
                int oclip; float ot;
                o->action = GAME_ACT_KICK;
                o->action_time = 0.40f;
                o->action_released = 0;
                o->release_speed = 28.0f;
                os->yawInit = 1; os->bodyYaw = os->faceYaw = yawOf(o->facing_x, o->facing_z);
                desiredClip(1, 9, o, os, dt, &oclip, &ot);
                poseCharacter(os, oclip, ot, dt);
                /* The live hook aims at ballDrawPos. Leaving that at the origin
                 * sent the defending hurley across the pitch. */
                ballDrawPos = carriedBall(1, 9);
            }
            poseCharacter(s, clip, t, dt);
            handL = s->pose[boneHandL].translation;
            handR = s->pose[boneHandR].translation;
            gripL = grip_shaft_distance(s, handL);
            gripR = Vector3Distance(handR, s->pose[boneHurley].translation);
            bas = hurleyBasWorld(s, p, poseYaw(s, p));
            ball = (game.ball_team == 0 && game.ball_player == 9) ? carriedBall(0, 9)
                   : (game.ball_team == 1 && game.ball_player == 9) ? carriedBall(1, 9)
                   : (Vector3){ game.ball.x, game.ball.height, game.ball.z };
            if (CASE[ci].act == GAME_ACT_GROUND_KICK) {
                /* Live draw shifts the body beside the dead ball. Measure the
                 * drawn bas against the ball that stays on the sim spot. */
                float px = p->x, pz = p->z;
                standToBall(0, 9, s, dt, &px, &pz);
                bas.x += px - p->x;
                bas.z += pz - p->z;
            }
            footL = s->pose[boneFootL].translation;
            footR = s->pose[boneFootR].translation;
            if (gripR > 0.04f) {
                fprintf(stderr, "%s: right hand left the hurley handle (%.3f m)\n", CASE[ci].name, gripR);
                fail = 1;
            }
            {
                Transform raw[MAX_BONES];
                sampleClip(clip, t, raw);
                if (knee_inverted(s->pose, boneThighL, boneCalfL, boneFootL) &&
                    !knee_inverted(raw, boneThighL, boneCalfL, boneFootL))
                    knees++;
                if (knee_inverted(s->pose, boneThighR, boneCalfR, boneFootR) &&
                    !knee_inverted(raw, boneThighR, boneCalfR, boneFootR))
                    knees++;
            }
            if (CASE[ci].two_hand && !leftHandBusyWithBall(s, p, 0, 9) &&
                (CASE[ci].act != GAME_ACT_SOLO || now >= SOLO_LAND)) {
                twoHandSamples++;
                if (gripL > maxGripL) maxGripL = gripL;
                if (contact > 0.01f && fabsf(now - contact) < dt * 0.6f) gripAtContact = gripL;
            }
            /* The grip solve can plant the hand on the shaft while the elbow
             * folds into the chest. Grip distance alone stayed green through that. */
            if (boneSpine1 >= 0 && boneArmUL >= 0 && boneArmLL >= 0 && boneHandL >= 0 &&
                boneArmUR >= 0 && boneArmLR >= 0 && boneHandR >= 0) {
                Transform raw[MAX_BONES];
                const Transform *own = clipPose(C_IDLE, 0.0f);      /* bones have one length: a clip read between two keys is a little short */
                int side;
                sampleClip(clip, t, raw);
                for (side = 0; side < 2; side++) {
                    int upper = side ? boneArmUR : boneArmUL;
                    int lower = side ? boneArmLR : boneArmLL;
                    int hand = side ? boneHandR : boneHandL;
                    int twist = side ? twistR : twistL;
                    float clear = Vector3Distance(s->pose[lower].translation, s->pose[boneSpine1].translation);
                    float rawClear = Vector3Distance(raw[lower].translation, raw[boneSpine1].translation);
                    float ang = arm_angle_deg(s->pose, upper, lower, hand);
                    float rawAng = arm_angle_deg(raw, upper, lower, hand);
                    float upLen = Vector3Distance(s->pose[upper].translation, s->pose[lower].translation);
                    float loLen = Vector3Distance(s->pose[lower].translation, s->pose[hand].translation);
                    float rawUp = Vector3Distance(own[upper].translation, own[lower].translation);
                    float rawLo = Vector3Distance(own[lower].translation, own[hand].translation);
                    float lenErr = fmaxf(fabsf(upLen - rawUp), fabsf(loLen - rawLo));
                    if (clear < minElbowClear) minElbowClear = clear;
                    if (ang < minElbowAng) minElbowAng = ang;
                    if (ang > maxElbowAng) maxElbowAng = ang;
                    if (lenErr > maxLenErr) maxLenErr = lenErr;
                    if (clear < 0.12f && rawClear >= 0.16f) {
                        fprintf(stderr, "%s t=%.3f: %s elbow %.3f m from the chest (clip %.3f m)\n",
                                CASE[ci].name, now, side ? "right" : "left", clear, rawClear);
                        fail = 1;
                    }
                    if (rawClear >= 0.18f && clear < 0.14f) {
                        fprintf(stderr, "%s t=%.3f: %s elbow pulled into the torso (%.3f m, clip %.3f m)\n",
                                CASE[ci].name, now, side ? "right" : "left", clear, rawClear);
                        fail = 1;
                    }
                    if (rawAng >= 40.0f && rawAng <= 168.0f && (ang < 40.0f || ang > 168.0f)) {
                        fprintf(stderr, "%s t=%.3f: %s elbow angle %.1f deg is outside 40..168 (clip %.1f)\n",
                                CASE[ci].name, now, side ? "right" : "left", ang, rawAng);
                        fail = 1;
                    }
                    if ((rawAng < 40.0f && ang < rawAng - 5.0f) || (rawAng > 168.0f && ang > rawAng + 5.0f)) {
                        fprintf(stderr, "%s t=%.3f: %s elbow angle %.1f deg moved further past the clip limit %.1f\n",
                                CASE[ci].name, now, side ? "right" : "left", ang, rawAng);
                        fail = 1;
                    }
                    if (lenErr > 0.012f) {
                        fprintf(stderr, "%s t=%.3f: %s arm bone length changed by %.3f m\n",
                                CASE[ci].name, now, side ? "right" : "left", lenErr);
                        fail = 1;
                    }
                    if (twist >= 0) {
                        float gap = point_segment_distance(s->pose[twist].translation,
                                                           s->pose[lower].translation, s->pose[hand].translation);
                        if (gap > maxTwistGap) maxTwistGap = gap;
                        if (gap > 0.07f) {
                            fprintf(stderr, "%s t=%.3f: %s forearm twist bone %.3f m off the forearm\n",
                                    CASE[ci].name, now, side ? "right" : "left", gap);
                            fail = 1;
                        }
                    }
                }
            }
            if (CASE[ci].speed < 0.2f) {
                Transform raw[MAX_BONES];
                int side;
                sampleClip(clip, t, raw);
                for (side = 0; side < 2; side++) {
                    Vector3 f = side ? footR : footL;
                    Vector3 r = raw[side ? boneFootR : boneFootL].translation;
                    if (f.y < 0.12f && haveFoot[side]) {
                        float posed = hypotf(f.x - prevPosed[side][0], f.z - prevPosed[side][1]);
                        float authored = hypotf(r.x - prevRaw[side][0], r.z - prevRaw[side][1]);
                        float extra = (posed - authored) / dt;
                        if (extra > maxSlip) maxSlip = extra;
                    }
                    prevPosed[side][0] = f.x; prevPosed[side][1] = f.z;
                    prevRaw[side][0] = r.x; prevRaw[side][1] = r.z;
                    haveFoot[side] = f.y < 0.12f;
                }
            }
            if (CASE[ci].act == GAME_ACT_SOLO && now >= SOLO_LAND) {
                /* Solo has no sidecar contact. The compiled landing time is the
                 * hand-to-hurley drop, not an authored annotation. The ball is
                 * drawn on the flat, so also require that flat to be the carry
                 * seat: out in front, about waist height. A hurley left at the
                 * hip would still glue the ball to itself. */
                Vector3 flat = hurleyFlatWorld(s, p, poseYaw(s, p));
                Vector3 origin = W(p->x, 0.0f, p->z);
                float d = Vector3Distance(flat, ball);
                float ahead = (flat.z - origin.z);
                if (d < basAtContact) basAtContact = d;
                if (flat.y < 0.70f || flat.y > 1.35f || ahead < 0.35f) {
                    fprintf(stderr, "solo: hurley flat is not the carry seat (y=%.3f ahead=%.3f)\n",
                            flat.y, ahead);
                    fail = 1;
                }
            } else if (contact > 0.01f) {
                float d = Vector3Distance(bas, ball);
                if (fabsf(now - contact) < dt * 0.6f) basAtContact = d;
                if (now < contact - 0.12f && d > basBefore) basBefore = d;
                if (now > contact + 0.08f && now < contact + 0.16f) sepAfter = d;
            } else if (CASE[ci].act == GAME_ACT_PICKUP) {
                float u = liftShare(p);
                if (u >= LIFT_UNDER && u <= LIFT_FLICK) {
                    /* The drawn ball is seated on the flat once the hurley is
                     * under it, so measure the flat against the ball lying on
                     * the grass, which the lift is supposed to reach. */
                    Vector3 lies = W(game.ball.x, BALL_R, game.ball.z);
                    Vector3 flat = hurleyFlatWorld(s, p, poseYaw(s, p));
                    float d = Vector3Distance(flat, lies);
                    if (d < basAtContact) basAtContact = d;
                }
            }
            if (CASE[ci].act == GAME_ACT_HOOK || CASE[ci].act == GAME_ACT_BLOCK) {
                /* Hook has a sidecar reach time. Block does not: report the
                 * closest approach to the duel mark, and do not invent a
                 * contact frame. The mark is what the live duel aims at. */
                float d = Vector3Distance(bas, s->duelAt);
                if (d < basAtContact) basAtContact = d;
            }
            samples++;
        }
        printf("action_fidelity act=%s samples=%d two_hand=%d max_left_grip_m=%.4f contact_left_grip_m=%.4f "
               "right_ok=1 knees=%d plant_slip_mps=%.4f bas_contact_m=%.4f bas_before_m=%.4f sep_after_m=%.4f "
               "sim_contact_s=%.3f elbow_clear_m=%.4f elbow_deg=%.1f..%.1f bone_len_err_m=%.4f twist_gap_m=%.4f\n",
               CASE[ci].name, samples, twoHandSamples, maxGripL, gripAtContact, knees, maxSlip,
               basAtContact, basBefore, sepAfter, contact, minElbowClear, minElbowAng, maxElbowAng,
               maxLenErr, maxTwistGap);
        if (knees != 0) {
            fprintf(stderr, "%s: %d knee inversions\n", CASE[ci].name, knees);
            fail = 1;
        }
        if (CASE[ci].two_hand && twoHandSamples > 0 && maxGripL > gripMax) {
            fprintf(stderr, "%s: left hand %.3f m from the hurley grip\n", CASE[ci].name, maxGripL);
            fail = 1;
        }
        if (CASE[ci].two_hand && contact > 0.01f && gripAtContact < 90.0f && gripAtContact > gripContact) {
            fprintf(stderr, "%s: left hand %.3f m from the hurley grip at sim contact\n",
                    CASE[ci].name, gripAtContact);
            fail = 1;
        }
        if (CASE[ci].speed < 0.2f && maxSlip > 6.5f) {
            fprintf(stderr, "%s: presentation added %.3f m/s of plant slip beyond the authored clip\n",
                    CASE[ci].name, maxSlip);
            fail = 1;
        }
        if (CASE[ci].act == GAME_ACT_KICK || CASE[ci].act == GAME_ACT_KICKOUT ||
            CASE[ci].act == GAME_ACT_GROUND_KICK || CASE[ci].act == GAME_ACT_FREE_KICK) {
            if (basAtContact > 0.12f) {
                fprintf(stderr, "%s: hurley %.3f m from the sliotar at sim contact %.3f s\n",
                        CASE[ci].name, basAtContact, contact);
                fail = 1;
            }
            if (basBefore < 0.30f) {
                fprintf(stderr, "%s: backswing clearance %.3f m is too small\n", CASE[ci].name, basBefore);
                fail = 1;
            }
        }
        if (CASE[ci].act == GAME_ACT_SOLO && basAtContact > 0.04f) {
            fprintf(stderr, "%s: sliotar %.3f m from the flat of the hurley after it lands\n",
                    CASE[ci].name, basAtContact);
            fail = 1;
        }
        if (CASE[ci].act == GAME_ACT_PICKUP && basAtContact > 0.12f) {
            fprintf(stderr, "%s: hurley %.3f m from the sliotar at the skill contact\n",
                    CASE[ci].name, basAtContact);
            fail = 1;
        }
        if ((CASE[ci].act == GAME_ACT_HOOK || CASE[ci].act == GAME_ACT_BLOCK) && basAtContact > 0.25f) {
            fprintf(stderr, "%s: hurley %.3f m from the duel mark\n", CASE[ci].name, basAtContact);
            fail = 1;
        }
    }
    }
    return !fail;
}

int main(int argc, char **argv)
{
    const char *asset;
    if (argc >= 2 && !strcmp(argv[1], "--capture-harness")) {
        return run_capture_harness_cli(argc, argv);
    }
    asset = argc >= 2 ? argv[1] : "assets/hurler_home.glb";
    if (!load_hurler_model(asset)) {
        fprintf(stderr, "Failed to load hurler model: %s\n", asset);
        return 1;
    }
    if (argc >= 4 && !strcmp(argv[2], "--export-moves")) return export_moves(argv[3]) ? 0 : 1;
    if (argc >= 3 && !strcmp(argv[2], "--gait-ab")) {      /* before and after, nothing enforced */
        gaitLegs = 0; validate_run_gait(1.0f / 60.0f, 0);
        gaitLegs = 1; validate_run_gait(1.0f / 60.0f, 0);
        return 0;
    }
    if (!validate_pose_bone_space() ||
        !validate_motion_bridge() ||
        !validate_leg_ik() ||
        !validate_run_gait(1.0f / 60.0f, 1) || !validate_run_gait(1.0f / 30.0f, 1) ||
        !validate_plant_envelope() ||
        !validate_hip_inertial() ||
        !validate_hurley_contact() ||
        !validate_action_fidelity() ||
        !validate_paired_contact() ||
        !validate_duels() ||
        !validate_strike_head_to_tail() ||
        !validate_saves() ||
        !validate_high_balls() ||
        !validate_shoulder() ||
        !validate_hands_on_the_ball() ||
        !validate_sliotar_in_hand()) {
        fprintf(stderr, "Hurling motion model check failed\n");
        return 1;
    }
    UnloadModelAnimations(anims, animCount);
    puts("Hurling headless motion checks passed.");
    return 0;
}
#endif
