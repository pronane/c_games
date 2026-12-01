/* Headless Hurling 3D motion, IK, hip-smoothing, and hurley-sliotar contact check.
 * Includes ../src/main.c directly so tests exercise the actual pose/IK/contact code. */
#define main hurling_game_main
#include "../src/main.c"
#undef main

#if RAYLIB_VERSION_MAJOR >= 6
int main(void)
{
    fprintf(stderr, "Headless validator requires raylib 5.5.\n");
    return 2;
}
#else

static double headlessClock = 1.0;
double GetTime(void) { return headlessClock; }

static int findBoneName(const char *name)
{
    for (int i = 0; i < model.boneCount; i++) {
        if (!strcmp(model.bones[i].name, name)) return i;
    }
    return -1;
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
    detectContacts();
    return 1;
}

/* Verify poseBonePosition/poseBoneRotation do NOT double-apply parent transforms on model-space poses. */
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
            s->yawInit = 1; s->bodyYaw = s->faceYaw = 0.0f;
            s->clip = clip; s->prevClip = clip; s->blend = 1.0f;
            for (int step = 0; step < 60; step++) {
                float t = fmodf((float)step * dt * locomotionRate(s, clip), clipLen(clip));
                Transform raw[MAX_BONES];
                sampleClip(clip, t, raw);
                p->z += s->speed * dt;
                s->lastX = p->x; s->lastZ = p->z;
                headlessClock += dt;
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
    static const int acts[5] = {
        GAME_ACT_SOLO, GAME_ACT_PICKUP, GAME_ACT_GROUND_KICK, GAME_ACT_KICK, GAME_ACT_KICKOUT
    };
    static const char *names[5] = {
        "solo", "pickup", "ground_kick", "kick", "kickout"
    };
    game_init(&game);
    for (int ai = 0; ai < 5; ai++) {
        int act = acts[ai];
        AnimState *s = &as[9];
        GamePlayer *p = &game.players[0][9];
        float dur = game_action_duration(act);
        float contact = game_action_contact(act);
        float minBasToBall = 99.0f, maxWristArmErr = 0.0f;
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
            p->action_time = (contact > 0.01f && step == 10) ? contact : u * dur;
            desiredClip(0, 9, p, s, 1.0f / 30.0f, &clip, &t);
            worldDrawSerial++;
            headlessClock += 1.0f / 30.0f;
            poseCharacter(s, clip, t, 1.0f / 30.0f);
            bas = hurleyBasWorld(s, p, poseYaw(s, p));
            ball = carriedBall(0, 9);
            {
                float d = Vector3Distance(bas, ball);
                if (d < minBasToBall) minBasToBall = d;
            }
            sh = s->pose[boneArmUR].translation;
            el = s->pose[boneArmLR].translation;
            wr = s->pose[boneHandR].translation;
            rawArmL1 = Vector3Subtract(el, sh);
            rawArmL2 = Vector3Subtract(wr, el);
            l1 = Vector3Length(rawArmL1);
            l2 = Vector3Length(rawArmL2);
            if (!finite3(bas) || !finite3(ball) || l1 < 0.05f || l2 < 0.05f) return 0;
            d1 = Vector3Distance(wr, s->pose[boneHurley].translation);
            d2 = Vector3Distance(sh, wr) - (l1 + l2);
            if (d1 > maxWristArmErr) maxWristArmErr = d1;
            if (d2 > maxWristArmErr) maxWristArmErr = d2;
            if (act == GAME_ACT_KICK && step == 10) {
                float simulated[3], visual[3];
                lastCarriedBall = ball;
                lastCarriedTeam = 0; lastCarriedPlayer = 9;
                lastCarriedTime = headlessClock;
                game.ball.x = HL + bas.x + 0.08f;
                game.ball.z = HW + bas.z + 0.14f;
                game.ball.height = fmaxf(bas.y - 0.05f, BALL_R);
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
        printf("hurley_contact act=%s min_bas_ball_m=%.4f max_attach_err_m=%.4f\n",
               names[ai], minBasToBall, maxWristArmErr);
        if (minBasToBall > 0.12f || maxWristArmErr > 0.03f) return 0;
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

int main(int argc, char **argv)
{
    const char *asset = argc >= 2 ? argv[1] : "assets/hurler_home.glb";
    if (!load_hurler_model(asset)) {
        fprintf(stderr, "Failed to load hurler model: %s\n", asset);
        return 1;
    }
    if (!validate_pose_bone_space() ||
        !validate_motion_bridge() ||
        !validate_leg_ik() ||
        !validate_plant_envelope() ||
        !validate_hip_inertial() ||
        !validate_hurley_contact() ||
        !validate_paired_contact()) {
        fprintf(stderr, "Hurling motion model check failed\n");
        return 1;
    }
    UnloadModelAnimations(anims, animCount);
    puts("Hurling headless motion checks passed.");
    return 0;
}
#endif
