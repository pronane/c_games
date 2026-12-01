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
            "{\"event_type\": \"action_start\", \"action\": \"strike\", \"joint\": \"hurley_bas\", "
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
                               cfg->mode_id, cfg->fps, cfg->fps, exp_json) != 0)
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
    AnimState *s = &ad->s;
    GameState savedGame = game;
    int clip = C_IDLE;
    float t = 0.0f;
    float dt = 1.0f / 30.0f;
    float yaw;
    Vector3 bas, rw, ball;
    char jbuf[320];
    float ap[3], pp[3];

    game = ad->g;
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
    if (game.ball_team == 0 && game.ball_player == 9) {
        as[9] = *s;
        ball = carriedBall(0, 9);
    } else {
        ball = (Vector3){ game.ball.x, game.ball.height, game.ball.z };
    }
    game = savedGame;

    if (!ad->is_strike && p->action == GAME_ACT_SOLO) ad->pose_samples++;
    ap[0] = p->x; ap[1] = 0.0f; ap[2] = p->z;
    pp[0] = ball.x; pp[1] = ball.y; pp[2] = ball.z;
    snprintf(jbuf, sizeof jbuf,
             "{\"hurley_bas\": [%.4f, %.4f, %.4f], \"right_wrist\": [%.4f, %.4f, %.4f]}",
             bas.x, bas.y, bas.z, rw.x, rw.y, rw.z);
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
