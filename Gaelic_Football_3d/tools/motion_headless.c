/* Headless asset bake and integration check. Include the game frontend so this
 * tool exercises the very same static extraction/validation code; unused draw
 * code is never called. This currently requires raylib 5.5, whose loaded
 * ModelAnimation exposes its skeleton without a GPU context. */
#define main gaelic_frontend_main
#include "../src/main.c"
#undef main
#include <time.h>

#if RAYLIB_VERSION_MAJOR >= 6
int main(void)
{
    fprintf(stderr, "Headless baker requires raylib 5.5 (raylib 6 animations do not expose bone names).\n");
    return 2;
}
#else
static MMDatabase referenceGait;
static AMDatabase referenceActions;
static int releaseCount, releaseCountOff;
static void count_release(const GameState *g, int team, int player, int action, void *user)
{ (void)g; (void)team; (void)player; (void)action; (void)user; ++releaseCount; }
static void count_release_off(const GameState *g, int team, int player, int action, void *user)
{ (void)g; (void)team; (void)player; (void)action; (void)user; ++releaseCountOff; }

static int same_rows(const AMDatabase *a, const AMDatabase *b)
{
    if (a->count != b->count || a->ready != b->ready) return 0;
    for (int i = 0; i < a->count; ++i) {
        const AMRow *x = &a->rows[i], *y = &b->rows[i];
        if (x->clip != y->clip || x->category != y->category || x->ball != y->ball ||
            x->action != y->action || x->time != y->time ||
            memcmp(x->feature, y->feature, sizeof x->feature)) return 0;
    }
    return 1;
}

static int load_model_animation(const char *path)
{
    playerGlb = path;
    anims = LoadModelAnimations(path, &animCount);
    if (!anims || animCount <= 0 || !anims[0].bones || anims[0].boneCount <= 0 || anims[0].boneCount > MAX_BONES) return 0;
    model.bones = anims[0].bones; model.boneCount = anims[0].boneCount;
    initClipNames();
    clipBounce = -1;
    for (int k = 0; k < C_COUNT; ++k) clipIdx[k] = -1;
    for (int i = 0; i < animCount; ++i) {
        if (anims[i].boneCount != model.boneCount || !anims[i].bones || !anims[i].framePoses || anims[i].frameCount < 2) return 0;
        for (int b = 0; b < model.boneCount; ++b)
            if (strcmp(anims[i].bones[b].name, model.bones[b].name) || anims[i].bones[b].parent != model.bones[b].parent) return 0;
        if ((strcmp(anims[i].name, "bounce") == 0 || (clipBounce < 0 && strcmp(anims[i].name, "mz_bounce") == 0)) &&
            IsModelAnimationValid(model, anims[i]))
            clipBounce = i;
        for (int k = 0; k < C_COUNT; ++k) if (CLIP_NAMES[k][0] && !strcmp(anims[i].name, CLIP_NAMES[k])) {
            if (clipIdx[k] >= 0) return 0;
            clipIdx[k] = i;
        }
    }
    for (int k = 0; k < C_REQUIRED; ++k) if (clipIdx[k] < 0) return 0;
    applyMeshyActions();
    boneFootL = findBone("foot_l"); boneFootR = findBone("foot_r");
    boneToeL = findBone("ball_l"); boneToeR = findBone("ball_r");
    boneHandL = findBone("hand_l"); boneHandR = findBone("hand_r"); boneHead = findBone("head");
    bonePelvis = findBone("pelvis");
    boneSpine = findBone("spine_03"); boneSpine1 = findBone("spine_01"); boneNeck = findBone("neck_01");
    if (boneFootL < 0 || boneFootR < 0 || boneHandL < 0 || boneHandR < 0 || boneHead < 0 || bonePelvis < 0) return 0;
    haveModel = 1;
    return 1;
}

/* Check the actual frontend mappings, including missing-clip fallback. This is
 * structural validation, not evidence that the motion or contact looks right. */
/* #1046: the shipped kick is the captured running kick; GF_KICK_MESHY_KICK=1 plays the Meshy take
 * for comparison captures. */
static int validate_kick_take_policy(void)
{
    const int meshy = kickMeshyTake();
    const int clip = ACTION_CLIPS[GAME_ACT_KICK].clip;
    printf("kick_take policy=%s clip=%s\n", meshy ? "meshy" : "running", CLIP_NAMES[clip]);
    return meshy ? clip >= C_MZ_0 : clip == C_KICK_RUN;
}

static int validate_meshy_mappings(void)
{
    ActionClip saved[GAME_ACT_COUNT];
    int expected = 0, applied;
    memcpy(saved, ACTION_CLIPS, sizeof saved);
    for (int i = 0; i < MESHY_ACTION_COUNT; ++i) {
        const MeshyAction *m = &MESHY_ACTIONS[i];
        int slot = C_MZ_0 + i;
        if (slot >= C_COUNT || m->action <= GAME_ACT_NONE || m->action >= GAME_ACT_COUNT ||
            !isfinite(m->start) || !isfinite(m->end) || !isfinite(m->rate) ||
            m->start < 0 || m->end <= m->start || m->rate <= 0 || m->contactBy < 0 || m->contactBy > 4) return 0;
        for (int j = 0; j < i; ++j) if (MESHY_ACTIONS[j].action == m->action) return 0;
        if (clipIdx[slot] < 0) continue; /* optional in alternate models */
        ++expected;
        if (m->end > clipLen(slot) + 1.0f / ANIM_FPS) return 0;
        if (ACTION_CLIPS[m->action].clip != slot) return 0;
        printf("meshy_mapping action=%d clip=%s start=%.3f end=%.3f rate=%.3f contact_by=%d length=%.3f\n",
               m->action, m->clip, m->start, m->end, m->rate, m->contactBy, clipLen(slot));
    }
    /* Apply from distinct sentinel values to prove missing assets and the
     * --no-meshy policy do not overwrite the original action selection. */
    for (int i = 0; i < MESHY_ACTION_COUNT; ++i) {
        const MeshyAction *m = &MESHY_ACTIONS[i];
        int slot = C_MZ_0 + i, found = clipIdx[slot];
        ActionClip sentinel = { C_IDLE, 0.1f, 0.2f, 1.0f, 0 };
        ACTION_CLIPS[m->action] = sentinel;
        clipIdx[slot] = -1;
        applied = applyMeshyActions();
        if (applied != expected - (found >= 0) || ACTION_CLIPS[m->action].clip != C_IDLE) return 0;
        clipIdx[slot] = found;
    }
    memcpy(ACTION_CLIPS, saved, sizeof saved);
    useMeshy = 0;
    applied = applyMeshyActions();
    useMeshy = 1;
    if (applied != 0 || memcmp(saved, ACTION_CLIPS, sizeof saved)) return 0;
    printf("meshy_mapping_check available=%d fallback=ok no_meshy=ok (not visual validation)\n", expected);
    return 1;
}

/* The support-foot hold is presentation-only, so it must be provable without a
 * renderer: build a synthetic two-bone leg, apply a kick-like root offset, and
 * check the world foot does not move. The kickout offset is 1.8 m, further than
 * any leg can reach, so the hold must clamp and report the residual instead of
 * pretending the slide is gone. */
static int validate_contact_ik(void)
{
    /* The 0.03 m ceiling is the two-bone solver's own floor at a near-straight
     * standing leg (it clamps the chain 1 cm short of full extension), not the
     * slide: the uncorrected kick slide is 0.24 m. */
    static const struct { float x, z; float yaw; float max_residual; } cases[] = {
        { 0.00f,  0.00f, 0.62f, 0.0001f },   /* no offset: pose untouched */
        { 0.24f,  0.00f, 0.00f, 0.0300f },   /* kick */
        { 0.24f,  0.00f, 0.62f, 0.0300f },
        { 0.17f,  0.11f, -2.10f, 0.0300f },  /* diagonal */
        { 0.00f, -1.80f, 0.30f, 1.4000f },   /* kickout: clamped by leg reach */
    };
    Transform pose[MAX_BONES];
    int ok = 1;
    for (unsigned i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i) {
        Vector3 offset = { cases[i].x, 0.0f, cases[i].z };
        float residual;
        memset(pose, 0, sizeof pose);
        pose[1].translation = (Vector3){ 0.0f, 0.90f, 0.00f };   /* thigh */
        pose[2].translation = (Vector3){ 0.0f, 0.50f, 0.02f };   /* calf */
        pose[3].translation = (Vector3){ 0.0f, 0.09f, 0.05f };   /* foot */
        pose[4].translation = (Vector3){ 0.0f, 0.04f, 0.16f };   /* toe */
        holdSupportFoot(pose, 1, 2, 3, 4, cases[i].yaw, offset);
        residual = contactIkDriftAfter;
        printf("contact_ik offset=%.2f yaw=%.2f drift_before=%.3f residual=%.3f\n",
               sqrtf(cases[i].x * cases[i].x + cases[i].z * cases[i].z), cases[i].yaw,
               contactIkDriftBefore, residual);
        if (!(residual <= cases[i].max_residual)) ok = 0;
    }
    return ok;
}

static const char *action_label(int act)
{
    switch (act) {
    case GAME_ACT_HANDPASS: return "handpass";
    case GAME_ACT_SOLO: return "solo";
    case GAME_ACT_KICK: return "kick";
    case GAME_ACT_FREE_KICK: return "free_kick";
    case GAME_ACT_KICKOUT: return "kickout";
    case GAME_ACT_GROUND_KICK: return "ground_kick";
    default: return "unknown";
    }
}

/* Actions whose first frame queues the one simulated release. */
static int action_releases(int act)
{
    return act != GAME_ACT_SOLO;
}

static void action_input(int act, GameInput *input)
{
    if (act == GAME_ACT_SOLO) input->solo = 1;
    else if (act == GAME_ACT_HANDPASS) input->handpass = 1;
    else { input->kick = 1; input->power = 0.5f; }
}

/* Run a normal input through two identical rules states, only one of which
 * drives the presentation matcher. No rendered poses or graphics are involved. */
static int validate_action(int act, float dt)
{
    GameState with, without; GameInput input = {0}; AnimState slot = {0};
    int who, matched = 0, saw = 0, retimed = 0;
    int releaseFrame = -1, releaseFrameOff = -1;
    float observedContact = -1, expected, releaseClip = -1, releaseClipOrdinary = -1;
    game_init(&with); with.enforce_three_v_three = 0; who = with.ball_player;
    if (act == GAME_ACT_FREE_KICK || act == GAME_ACT_KICKOUT || act == GAME_ACT_GROUND_KICK) {
        with.restart_pending = 1;
        with.restart_type = act == GAME_ACT_FREE_KICK ? GAME_RESTART_FREE :
                            act == GAME_ACT_KICKOUT ? GAME_RESTART_KICKOUT : GAME_RESTART_PENALTY;
        with.ball_team = 0; with.ball_player = who;
    }
    for (int i = 0; i < GAME_TEAM_SIZE; ++i) { with.players[1][i].x = 130; with.players[1][i].z = 75; }
    without = with; with.on_release = count_release; releaseCount = 0;
    without.on_release = count_release_off; releaseCountOff = 0;
    slot.clip = C_RUN_BALL; slot.t = .2f;
    expected = game_action_contact(act);
    for (int i = 0; i < 50; ++i) {
        int clip; float t;
        memset(&input, 0, sizeof input);
        if (i == 0) action_input(act, &input);
        int releasedBefore = releaseCount, releasedBeforeOff = releaseCountOff;
        game_update(&with, input, dt); game_update(&without, input, dt);
        /* A release must land on the same tick with the matcher on and off: it is
         * queued by the rules at the simulated contact, never by the presentation. */
        if (releaseCount > releasedBefore) releaseFrame = i;
        if (releaseCountOff > releasedBeforeOff) releaseFrameOff = i;
        GamePlayer *p = &with.players[0][who];
        clip = p->action == act ? ACTION_CLIPS[act].clip : C_RUN_BALL;
        t = p->action == act ? ACTION_CLIPS[act].start + p->action_time * ACTION_CLIPS[act].rate : 0;
        {
            int ordinaryClip = clip; float ordinaryTime = t;
            if (i == releaseFrame) releaseClipOrdinary = ordinaryTime;
            matchAction(&slot, p, with.ball_team == 0 && with.ball_player == who, &clip, &t);
            /* Informational only: when the search picks the authored entry the
             * matched timeline is identical to the ordinary one by construction,
             * so a zero here is not a fallback. The gate is the contact check. */
            if (clip != ordinaryClip || fabsf(t - ordinaryTime) > 1e-4f) ++retimed;
        }
        if (p->action == act) saw = 1;
        if (i == releaseFrame) releaseClip = t;
        if (slot.matchedAction.active) {
            float atContact;
            matched = 1;
            if (!ga_action_time(&slot.matchedAction, expected, &atContact) || fabsf(atContact - actionMeta[act].contact) > 1e-5f) return 0;
            observedContact = atContact;
        }
        slot.clip = clip; slot.t = t;
        if (with.ball.x != without.ball.x || with.ball.z != without.ball.z || with.ball.height != without.ball.height ||
            with.ball.velocity_x != without.ball.velocity_x || with.ball.velocity_z != without.ball.velocity_z ||
            with.ball.velocity_y != without.ball.velocity_y || with.ball_team != without.ball_team ||
            with.steps_carried != without.steps_carried || with.event != without.event) return 0;
    }
    printf("action=%s dt=%.4f saw=%d matched=%d retimed=%d release_frame=%d release_frame_off=%d "
           "release_clip=%.4f ordinary_clip=%.4f deadline=%.4f clip_contact=%.4f releases=%d\n",
           action_label(act), dt, saw, matched, retimed, releaseFrame, releaseFrameOff,
           releaseClip, releaseClipOrdinary, expected, observedContact, releaseCount);
    if (!saw || !matched || releaseFrame != releaseFrameOff) return 0;
    if (!action_releases(act)) return releaseCount == 0 && releaseCountOff == 0;
    if (releaseCount != 1 || releaseCountOff != 1) return 0;
    /* On the release tick the drawn clip must already be at the detected contact
     * pose, within one simulated tick of overshoot. This is the headless
     * counterpart of the rendered KICK_REVIEW release-frame equality gate.
     * Where the ordinary selector would be off the contact pose at release, the
     * matched timeline has to close that gap - otherwise the plan is decorative. */
    { float tolerance = ACTION_CLIPS[act].rate * dt + 1e-3f;
      if (releaseClip < 0.0f) return 0;
      if (fabsf(releaseClip - actionMeta[act].contact) > tolerance) return 0;
      if (fabsf(releaseClipOrdinary - actionMeta[act].contact) > tolerance &&
          fabsf(releaseClip - actionMeta[act].contact) > tolerance) return 0; }
    return 1;
}

/* #778 S5: the recorded scenarios have to actually resolve, and that can be
 * checked without a renderer. This mirrors the setup shotScriptActionReview()
 * uses for catch and pickup - the kick group is already covered by
 * validate_action() above - so a scenario that stops triggering fails here
 * instead of quietly recording an empty clip. */
static int validate_action_review_fixtures(void)
{
    int catchStarts = 0, pickupStarts = 0, bounceStarts = 0;
    {   /* catch: a ball dropped from 3 m, the player goes up for it.
         * This mirrors shotScriptActionReview() frame for frame - the other 29
         * players teleported every frame, the ball dropped and the jump pressed
         * at fps/3, game_update() at 1/30 - so a scenario that will not resolve
         * in the capture fails here instead. */
        GameState g; GameInput in = {0};
        const int fps = 30, drop = fps / 3;
        /* The capture starts from newMatch(); this fixture cannot call it (it
         * pulls the renderer's release hook in, and the headless link has no
         * GetTime), so it starts from a plain game_init and relies on the same
         * per-frame setup. */
        game_init(&g); g.enforce_three_v_three = 0;
        /* newMatch() ends in game_start_half(), and without it the state machine
         * never reaches ST_PLAY: every frame the ball is handed back to the
         * selected player and a scripted drop is thrown away. */
        game_start_half(&g, 1);
        /* ... and the capture then runs scenarioCarry(), which is what actually
         * takes the restart out of the state: a pending kickout puts the ball
         * back in the kicker's hands every frame and swallows the input. */
        g.restart_pending = 0; g.restart_type = GAME_RESTART_NONE;
        g.kickout_in_progress = 0; g.card_time = 0.0f;
        /* newMatch() -> game_start_half() leaves pickup_delay set, and it only
         * ticks down while the ball is loose - which never happens once the
         * review hands player 9 the ball. The review clears it at setup for
         * exactly that reason; without this the catch below never resolves. */
        g.pickup_delay = 0.0f;
        game_select_player(&g, 9);
        g.players[0][9].x = 70.0f; g.players[0][9].z = 42.0f;
        g.ball_team = 0; g.ball_player = 9; g.ball.in_flight = 0;
        for (int f = 1; f <= 90; ++f) {
            for (int t = 0; t < 2; ++t) for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
                if (t == 0 && i == 9) continue;
                g.players[t][i].x = 4.0f + i; g.players[t][i].z = t ? 4.0f : 80.0f;
                g.players[t][i].action = GAME_ACT_NONE;
            }
            memset(&in, 0, sizeof in);
            if (f >= drop && f <= drop + 3) in.high_field = 1;   /* the capture holds it */
            if (f == drop) {
                GamePlayer *p = &g.players[0][9];
                p->facing_x = 1.0f; p->facing_z = 0.0f;
                g.ball_team = -1; g.ball_player = -1;
                g.ball.x = p->x + 0.5f; g.ball.z = p->z;
                g.ball.height = 3.0f;
                g.ball.velocity_x = g.ball.velocity_z = 0.0f; g.ball.velocity_y = -3.0f;
                g.ball.in_flight = 1;
                g.last_touch_team = 1; g.last_release_team = 1; g.last_release_player = 3;
                p->jump_time = 0.0f;
            }
            game_update(&g, in, 1.f / 30.f);
            if (g.players[0][9].action == GAME_ACT_CATCH) ++catchStarts;
            if (getenv("GF_FIXTURE_TRACE") && f >= drop && f <= drop + 20)
                printf("catch_trace f=%d h=%.2f jump=%.2f action=%d team=%d player=%d in_flight=%d event=%s\n",
                       f, g.ball.height, g.players[0][9].jump_time, g.players[0][9].action,
                       g.ball_team, g.ball_player, g.ball.in_flight, game_event_text(g.event));
        }
    }
    {   /* pickup: a loose ball four metres ahead, then a bounce */
        GameState g; GameInput in = {0};
        int hadBall = 0;
        game_init(&g); g.enforce_three_v_three = 0;
        for (int i = 0; i < GAME_TEAM_SIZE; ++i) { g.players[1][i].x = 130; g.players[1][i].z = 75; }
        game_select_player(&g, 9);
        g.players[0][9].facing_x = 1.0f; g.players[0][9].facing_z = 0.0f;
        g.ball_team = -1; g.ball_player = -1;
        g.ball.x = g.players[0][9].x + 4.0f; g.ball.z = g.players[0][9].z;
        g.ball.height = GAME_BALL_REST; g.ball.in_flight = 0;
        g.ball.velocity_x = g.ball.velocity_z = g.ball.velocity_y = 0.0f;
        g.pickup_delay = 0.0f; g.last_release_team = -1;
        for (int f = 0; f < 180; ++f) {
            memset(&in, 0, sizeof in);
            if (f < 60) in.move_x = 0.55f;
            if (f >= 20 && f <= 40) in.pickup = 1;   /* the capture presses this too */
            if (f == 90) in.bounce = 1;
            game_update(&g, in, 1.f / 30.f);
            if (g.players[0][9].action == GAME_ACT_PICKUP) ++pickupStarts;
            if (g.players[0][9].action == GAME_ACT_BOUNCE) ++bounceStarts;
            if (g.ball_team == 0 && g.ball_player == 9) hadBall = 1;
            if (getenv("GF_FIXTURE_TRACE") && f % 15 == 0)
                printf("fixture_trace f=%d px=%.2f pz=%.2f action=%d ball=(%.2f,%.2f,%.2f) team=%d player=%d delay=%.2f\n",
                       f, g.players[0][9].x, g.players[0][9].z, g.players[0][9].action,
                       g.ball.x, g.ball.height, g.ball.z, g.ball_team, g.ball_player, g.pickup_delay);
        }
        (void)hadBall;
    }
    printf("action_review_fixture catch=%d pickup=%d bounce=%d\n", catchStarts, pickupStarts, bounceStarts);
    return catchStarts > 0 && pickupStarts > 0 && bounceStarts > 0;
}

/* #778 S5: one numeric gate per action group. The recordings show the moment;
 * this measures it without a renderer: every frame of the window, pose the clip
 * the frontend would draw and ask how far the striking limb is from the ball the
 * frontend would draw there. Both the closest approach and the value on the
 * release tick are reported, because a placed ball is static while the boot is
 * still travelling - the release tick alone is a sampling question, the closest
 * approach is the hand-off question. The pose is the raw clip (no torso shaping,
 * no contact IK), so this is a bone proxy; the rendered capture keeps its own
 * 0.20 m gate on the frames it actually draws. */
static float releaseContactGap(int act, int handLimb, int *releaseFrame, float *releaseGap, float dt)
{
    GameState with, saved; GameInput input = {0}; AnimState slot = {0}, drawn;
    int who, frames = 90;
    float minGap = 99.0f, preGap = -1.0f;
    *releaseFrame = -1; *releaseGap = -1.0f;
    game_init(&with); with.enforce_three_v_three = 0; who = with.ball_player;
    if (act == GAME_ACT_FREE_KICK || act == GAME_ACT_KICKOUT || act == GAME_ACT_GROUND_KICK) {
        with.restart_pending = 1;
        with.restart_type = act == GAME_ACT_FREE_KICK ? GAME_RESTART_FREE :
                            act == GAME_ACT_KICKOUT ? GAME_RESTART_KICKOUT : GAME_RESTART_PENALTY;
        with.ball_team = 0; with.ball_player = who;
    }
    for (int i = 0; i < GAME_TEAM_SIZE; ++i) { with.players[1][i].x = 130; with.players[1][i].z = 75; }
    with.on_release = count_release; releaseCount = 0;
    slot.clip = C_RUN_BALL; slot.t = .2f;
    for (int i = 0; i < frames; ++i) {
        int releasedBefore = releaseCount;
        GamePlayer *p;
        int clip; float t, gap;
        memset(&input, 0, sizeof input);
        if (i == 0) action_input(act, &input);
        game_update(&with, input, dt);
        p = &with.players[0][who];
        if (p->action != act && *releaseFrame >= 0) break;   /* the action is over */
        if (with.ball_team != 0 || with.ball_player != who) {  /* ball in flight: nothing left to carry */
            if (*releaseFrame < 0 && releaseCount > releasedBefore) { *releaseFrame = i; *releaseGap = preGap; }
            if (*releaseFrame >= 0) break;
            continue;
        }
        clip = p->action == act ? ACTION_CLIPS[act].clip : C_RUN_BALL;
        t = p->action == act ? ACTION_CLIPS[act].start + p->action_time * ACTION_CLIPS[act].rate : 0.0f;
        matchAction(&slot, p, 1, &clip, &t);
        slot.clip = clip; slot.t = t;
        memset(&drawn, 0, sizeof drawn);
        sampleClip(clip, t, drawn.pose);
        drawn.poseValid = 1; drawn.yawInit = 1; drawn.blend = 1.0f;
        drawn.bodyYaw = yawOf(p->facing_x, p->facing_z); drawn.speed = 0.0f;
        /* carriedBall() reads the frontend globals: mirror this state in for the
         * call, then put the real ones back. */
        saved = game; game = with;
        as[who] = drawn;
        {
            Vector3 ball = carriedBall(0, who);
            game = saved;
            gap = drawnContactGap(&drawn, p, ball, handLimb);
        }
        if (gap < 0.0f) continue;
        if (gap < minGap) minGap = gap;
        preGap = gap;
    }
    return minGap < 99.0f ? minGap : -1.0f;
}

static int validate_release_contact(int act, float dt)
{
    int releaseFrame; float releaseGap;
    float minGap = releaseContactGap(act, act == GAME_ACT_HANDPASS, &releaseFrame, &releaseGap, dt);
    float ceiling = releaseContactCeiling(act);
    int ok = minGap >= 0.0f && minGap <= ceiling && releaseFrame >= 0;
    printf("release_contact action=%s limb=%s frame=%d min_gap_m=%.4f release_gap_m=%.4f "
           "target=%.3f ceiling=%.3f result=%s\n",
           action_label(act), act == GAME_ACT_HANDPASS ? "hand" : "foot", releaseFrame,
           minGap, releaseGap, 0.200f, ceiling, ok ? (minGap <= 0.200f ? "ok" : "above_target") : "over");
    return ok;
}

/* Every releasing action is measured, even when an earlier one is over the
 * limit: a gate that stops at the first failure hides the rest of the table. */
static int validate_release_contacts(void)
{
    static const int actions[] = { GAME_ACT_HANDPASS, GAME_ACT_KICK, GAME_ACT_FREE_KICK,
                                   GAME_ACT_KICKOUT, GAME_ACT_GROUND_KICK };
    int ok = 1;
    for (size_t i = 0; i < sizeof actions / sizeof actions[0]; ++i)
        if (!validate_release_contact(actions[i], 1.f / 30.f)) ok = 0;
    return ok;
}

typedef struct {
    int count, action, team, player, valid_flight;
    float action_time;
} KickReleaseProbe;

static void record_kick_release(const GameState *g, int team, int player, int action, void *user)
{
    KickReleaseProbe *probe = user;
    ++probe->count;
    probe->action = action; probe->team = team; probe->player = player;
    probe->action_time = g->players[team][player].action_time;
    probe->valid_flight = g->ball_team == -1 && g->ball_player == -1 && g->ball.in_flight &&
                          isfinite(g->ball.x) && isfinite(g->ball.z) && isfinite(g->ball.height) &&
                          isfinite(g->ball.velocity_x) && isfinite(g->ball.velocity_y) && isfinite(g->ball.velocity_z);
}

/* Real input and game_update, with four sub-tick phases. Count releases and
 * report whether the action still exists after the release update, when the
 * renderer next selects a clip. This does not render the ball or animation. */
static int validate_kick_lifecycle(const char *mode, int fps, int interrupted)
{
    const float dt = 1.0f / fps;
    int ended_on_release = 0; float worst_late = 0;
    for (int phase = 0; phase < 4; ++phase) {
        GameState g, baseline; GameInput input = {0}; KickReleaseProbe probe = {0};
        int who, saw = 0, saw_end = 0, release_tick_action = -1;
        float contact = game_action_contact(GAME_ACT_KICK);
        float duration = game_action_duration(GAME_ACT_KICK);
        game_init(&g); g.enforce_three_v_three = 0; who = g.ball_player;
        for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
            if (i != who) { g.players[0][i].x = 5; g.players[0][i].z = 80; }
            g.players[1][i].x = 135; g.players[1][i].z = 80;
        }
        g.on_release = record_kick_release; g.user = &probe;
        input.kick = 1; game_update(&g, input, dt); input.kick = 0;
        if (g.players[0][who].action != GAME_ACT_KICK || probe.count) return 0;
        if (interrupted) {
            /* Lose the ball before contact. Do not let anyone recover it. */
            g.ball_team = -1; g.ball_player = -1; g.ball.in_flight = 1;
            g.ball.x = 5; g.ball.z = 5; g.ball.height = 20;
        }
        baseline = g; baseline.on_release = NULL; baseline.user = NULL;
        if (phase) {
            game_update(&g, input, dt * (float)phase / 4.0f);
            game_update(&baseline, input, dt * (float)phase / 4.0f);
        }
        for (int step = 0; step < 3 * fps; ++step) {
            int before = probe.count, crossings = 0;
            float before_time = g.players[0][who].action_time;
            game_update(&g, input, dt);
            if (!am_action_step_events(before_time, g.players[0][who].action_time, contact, duration, &crossings)) return 0;
            if (!interrupted && ((crossings & AM_STEP_EVENT) != 0) != (probe.count > before)) return 0;
            if ((crossings & AM_STEP_END) && g.players[0][who].action == GAME_ACT_KICK) return 0;
            game_update(&baseline, input, dt);
            if (g.ball_team != baseline.ball_team || g.ball_player != baseline.ball_player ||
                g.ball.in_flight != baseline.ball.in_flight || g.ball.x != baseline.ball.x ||
                g.ball.z != baseline.ball.z || g.ball.height != baseline.ball.height ||
                g.ball.velocity_x != baseline.ball.velocity_x || g.ball.velocity_y != baseline.ball.velocity_y ||
                g.ball.velocity_z != baseline.ball.velocity_z ||
                g.players[0][who].action != baseline.players[0][who].action) return 0;
            if (probe.count > before) release_tick_action = g.players[0][who].action;
            if (g.players[0][who].action == GAME_ACT_KICK) saw = 1;
            else if (saw) { saw_end = 1; break; }
        }
        if (!saw || !saw_end) return 0;
        for (int step = 0; step < fps / 4; ++step) {
            game_update(&g, input, dt);
            game_update(&baseline, input, dt);
            if (g.ball_team != baseline.ball_team || g.ball_player != baseline.ball_player ||
                g.ball.x != baseline.ball.x || g.ball.z != baseline.ball.z || g.ball.height != baseline.ball.height ||
                g.ball.velocity_x != baseline.ball.velocity_x || g.ball.velocity_y != baseline.ball.velocity_y ||
                g.ball.velocity_z != baseline.ball.velocity_z) return 0;
        }
        if (interrupted) { if (probe.count != 0) return 0; continue; }
        if (probe.count != 1 || probe.action != GAME_ACT_KICK || probe.team != 0 ||
            probe.player != who || !probe.valid_flight || probe.action_time < contact - 1e-5f ||
            probe.action_time > contact + dt + 1e-4f) return 0;
        if (release_tick_action != GAME_ACT_KICK) ++ended_on_release;
        worst_late = fmaxf(worst_late, probe.action_time - contact);
    }
    printf("kick_lifecycle mode=%s fps=%d interrupted=%d phases=4 releases_per_phase=%d "
           "end_on_release=%d contact=%.3f duration=%.3f worst_late_ms=%.1f observer=unchanged (no rendering)\n",
           mode, fps, interrupted, interrupted ? 0 : 1, ended_on_release,
           game_action_contact(GAME_ACT_KICK), game_action_duration(GAME_ACT_KICK), worst_late * 1000);
    return 1;
}

/* Use the same 30 Hz input schedule as the rendered carry review, with no
 * forced possession after setup. This is a rules check, not a mesh check. */
static int validate_carry_review_fixture(void)
{
    GameState g; KickReleaseProbe probe = {0}; int saw = 0;
    game_init(&g); g.enforce_three_v_three = 0; g.ai_support = 1;
    game_start_half(&g, 1); g.restart_pending = 0; g.restart_type = GAME_RESTART_NONE;
    g.players[0][9].x = 70; g.players[0][9].z = 42;
    g.players[0][9].facing_x = 1; g.players[0][9].facing_z = 0;
    g.ball_team = 0; g.ball_player = 9; g.ball.in_flight = 0;
    game_select_player(&g, 9); g.on_release = record_kick_release; g.user = &probe;
    for (int frame = 1; frame <= 150; ++frame) {
        GameInput in = carryReviewInput(frame);
        for (int t = 0; t < 2; ++t) for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
            if (t == 0 && i == 9) continue;
            g.players[t][i].x = 4.0f + i; g.players[t][i].z = t ? 4.0f : 80.0f;
            g.players[t][i].action = GAME_ACT_NONE;
        }
        if (in.handpass && (g.players[0][9].x < 75 || g.players[0][9].movement < .9f ||
                            g.ball_team != 0 || g.ball_player != 9)) return 0;
        game_update(&g, in, 1.0f / 30);
        if (g.players[0][9].action == GAME_ACT_HANDPASS) saw = 1;
    }
    if (!saw || probe.count != 1 || probe.action != GAME_ACT_HANDPASS ||
        probe.team != 0 || probe.player != 9 || !probe.valid_flight) return 0;
    puts("carry_review_fixture approach=ok handpass=started releases=1 fps=30 (no rendering)");
    return 1;
}

/* Anchor ownership requires a pose actually drawn in the same world frame;
 * a fresh-but-culled prior pose must not qualify. */
static int validate_kick_anchor_draw_guard(void)
{
    AnimState s = {0}; unsigned int original = worldDrawSerial;
    worldDrawSerial = 7; s.poseValid = 1; s.poseDrawSerial = 7;
    if (!poseDrawnThisFrame(&s)) return 0;
    s.poseDrawSerial = 6; if (poseDrawnThisFrame(&s)) return 0;
    s.poseDrawSerial = 7; s.poseValid = 0; if (poseDrawnThisFrame(&s)) return 0;
    worldDrawSerial = 0; s.poseValid = 1; s.poseDrawSerial = 0;
    if (poseDrawnThisFrame(&s) || poseDrawnThisFrame(NULL)) return 0;
    worldDrawSerial = original;
    puts("kick_anchor_draw_guard current=ok culled=blocked");
    return 1;
}

/* #1046: the standing foot of a running kick stays on its spot from just before contact to just
 * after, and the striking foot is left to the clip. Runs the shipped clips through the shipped
 * plant at a match-like 4.2 m/s, with the bare clip as the control. No rendering. */
static int validate_kick_plant(void)
{
    const struct { int clip; float start, contact, end; } takes[3] = {
        { C_KICK_RUN, 0.10f, actionContactClip[GAME_ACT_KICK], 1.15f },
        { C_MZ_LOW_KICK, 1.150f, 1.700f, 2.250f }, { C_MZ_SHOOT_POINT, 0.320f, 0.799f, 1.900f } };
    const float speed = 4.2f, dt = 1.0f / 60.0f, contact = game_action_contact(GAME_ACT_KICK);
    GameState original = game;
    AnimState keep = as[9];
    int k, ok = 1;
    for (k = 0; k < 3; ++k) {
        int side = kickStandingSide(takes[k].clip), frame;
        int foot = side ? boneFootR : boneFootL, striker = side ? boneFootL : boneFootR;
        float x = 0, z = 0, bareX = 0, slip = 0, bare = 0, striker_moved = 0;
        AnimState *s = &as[9];
        GamePlayer *p = &game.players[0][9];
        if (clipIdx[takes[k].clip] < 0 || side < 0) return 0;
        memset(s, 0, sizeof *s);
        s->speed = speed;
        s->bodyYaw = 0.0f;                          /* model +Z is the way he runs */
        p->action = GAME_ACT_KICK;
        p->vel_x = 0.0f;
        p->vel_z = speed;
        for (frame = 0; frame < 40; ++frame) {
            float t = (float)frame * dt, u, clipT;
            Transform before;
            Vector3 at, was;
            p->action_time = t;
            s->lastX = 70.0f;
            s->lastZ = 42.5f + speed * t;
            u = t <= contact ? t / contact : 1.0f + (t - contact) / (game_action_duration(GAME_ACT_KICK) - contact);
            clipT = u <= 1.0f ? takes[k].start + u * (takes[k].contact - takes[k].start)
                              : takes[k].contact + (u - 1.0f) * (takes[k].end - takes[k].contact);
            memcpy(s->pose, clipPose(takes[k].clip, clipT), sizeof(Transform) * (size_t)MODEL_BONECOUNT(model));
            was = s->pose[foot].translation;
            before = s->pose[striker];
            plantKickingBase(s, takes[k].clip);
            at = s->pose[foot].translation;
            if (fabsf(s->pose[striker].translation.x - before.translation.x) +
                fabsf(s->pose[striker].translation.z - before.translation.z) > striker_moved)
                striker_moved = fabsf(s->pose[striker].translation.x - before.translation.x) +
                                fabsf(s->pose[striker].translation.z - before.translation.z);
            if (fabsf(t - contact) <= 0.09f) {
                float wx = at.x, wz = at.z + speed * t, bz = was.z + speed * t;
                if (z != 0) { slip += hypotf(wx - x, wz - z); bare += fabsf(bz - bareX); }
                x = wx; z = wz; bareX = bz;
            }
        }
        printf("kick_plant clip=%s standing=%s slip_cm=%.1f without_plant_cm=%.1f striker_moved_cm=%.1f (no rendering)\n",
               CLIP_NAMES[takes[k].clip], side ? "right" : "left", slip * 100, bare * 100, striker_moved * 100);
        /* bare is only the control: the running clip nearly holds its foot already, the Meshy takes do not */
        if (slip > 0.12f || bare < (k == 0 ? 0.20f : 0.40f) || striker_moved > 0.001f) ok = 0;
    }
    game = original;
    as[9] = keep;
    return ok;
}

/* #1046: every kick the game can draw, off either foot, on the run and from a stand, through the same steps as the
 * renderer. Which clip plays, whether the boot is really travelling at the ball when the rules let it go, whether
 * the standing foot stays put, the feet stay out of the ground and the knees bend the right way. */
static int validate_every_kick(void)
{
    static const char *name[KICK_TAKES] = { "run", "jab", "long", "shot", "hook", "outside" };
    /* where he is, which way it goes and how hard: enough for kickTakeFor() to choose each one */
    static const struct { float x, z, dx, dz, speed; } from[KICK_TAKES] = {
        { 60, 42.5f, 1, .5f, 24 }, { 60, 42.5f, 1, .5f, 18 }, { 60, 42.5f, 1, .5f, 28 },
        { 115, 42.5f, 1, 0, 24 }, { 115, 56, 1, -.54f, 24 }, { 115, 29, 1, .54f, 24 } };
    const float dt = 1.0f / 60.0f, contact = game_action_contact(GAME_ACT_KICK), length = game_action_duration(GAME_ACT_KICK);
    GameState original = game;
    int take, left, moving, ok = 1, seen = 0;
    if (clipIdx[C_LEFT_KICK_0] < 0) buildLeftKicks();
    for (take = 0; take < KICK_TAKES; ++take)
        for (left = 0; left < 2; ++left)
            for (moving = 0; moving < 2; ++moving) {
                int who = left ? 11 : 9, frame, right = !left, isLeft = 0, got, clip = -1, bad = 0;
                int strike = right ? boneFootR : boneFootL, stand = right ? boneFootL : boneFootR;
                const int thigh[2] = { boneThighL, boneThighR }, calf[2] = { boneCalfL, boneCalfR }, foot[2] = { boneFootL, boneFootR };
                const float speed = moving ? 4.2f : 0.0f;
                AnimState keep = as[who], *s = &as[who];
                GamePlayer *p;
                float fastest = 0, when = 0, at_ball = 0, slip = 0, lowest = 9, through = 0, back = 0, boot = 0, knee = 0;
                Vector3 was = {0}, stood = {0};
                game_init(&game);
                game.ball_team = 0; game.ball_player = who; game.human_team[0] = 0;
                p = &game.players[0][who];
                p->x = from[take].x; p->z = left ? 85.0f - from[take].z : from[take].z;
                p->action = GAME_ACT_KICK;
                p->release_dx = from[take].dx; p->release_dz = left ? -from[take].dz : from[take].dz;
                p->release_speed = from[take].speed; p->release_lift = 8;
                p->vel_x = speed; p->facing_x = 1; p->facing_z = 0;
                got = kickTakeFor(0, who, p, &isLeft);
                memset(s, 0, sizeof *s);
                s->speed = s->localVz = speed; s->bodyYaw = s->faceYaw = s->drawFace = PI / 2; s->yawInit = 1; s->blend = 1; s->gaitDirZ = 1;
                s->clip = s->prevClip = moving ? C_RUN_BALL : C_IDLE;
                for (frame = 0; (float)frame * dt < length; ++frame) {
                    float t = (float)frame * dt, ct, v;
                    Vector3 f, g;
                    p->action_time = t;
                    p->x = from[take].x + speed * t;
                    s->lastX = p->x; s->lastZ = p->z;
                    advanceGait(s, p, dt);
                    desiredClip(0, who, p, s, dt, &clip, &ct);
                    sampleClip(clip, ct, s->pose);
                    runGait(s, clip);
                    shapeKick(s);
                    plantKickingBase(s, clip);
                    s->clip = clip;
                    f = Vector3Scale(s->pose[strike].translation, bodySize(s)); g = Vector3Scale(s->pose[stand].translation, bodySize(s));     /* as drawn */
                    if (!finite3(f) || !finite3(g)) return 0;
                    v = frame ? Vector3Distance(f, was) / dt : 0;
                    if (frame && fabsf(t - contact) < 0.12f && v > fastest) { fastest = v; when = t - 0.5f * dt; }
                    if (frame && fabsf(t - contact) < 0.6f * dt) { at_ball = v; boot = f.y; }
                    if (t < contact) back = fminf(back, f.z - s->pose[bonePelvis].translation.z * bodySize(s));
                    else through = fmaxf(through, f.y);
                    if (fabsf(t - contact) <= 0.09f) {
                        Vector3 w = { g.x, 0, g.z + speed * t };
                        if (stood.y > 0) slip += hypotf(w.x - stood.x, w.z - stood.z);
                        stood = w; stood.y = 1;
                    }
                    for (int side = 0; side < 2; ++side) {
                        Vector3 h = s->pose[thigh[side]].translation, k = s->pose[calf[side]].translation, a = s->pose[foot[side]].translation;
                        Vector3 d1 = Vector3Normalize(Vector3Subtract(k, h)), d2 = Vector3Normalize(Vector3Subtract(a, k));
                        lowest = fminf(lowest, a.y * bodySize(s));
                        knee = fminf(knee, d1.y * d2.z - d1.z * d2.y);       /* below 0 the shin is ahead of the thigh */
                    }
                    was = f;
                }
                if (got != (take == KICK_RUN && !moving ? KICK_SHOT : take) || isLeft != left) bad |= 1;
                if (fabsf(when - contact) > 0.07f || at_ball < 0.55f * fastest || fastest < 3.0f) bad |= 2;
                if (slip > 0.12f) bad |= 4;
                if (lowest < 0.060f) bad |= 8;
                if (knee < -0.20f) bad |= 16;
                printf("every_kick take=%s foot=%s moving=%d clip=%s fastest_mps=%.1f at_ball_mps=%.1f timing_ms=%+.0f boot_m=%.2f back_m=%.2f through_m=%.2f stand_slip_cm=%.1f low_ankle_m=%.3f knee_past_straight=%.2f bad=%d\n",
                       name[take], left ? "left" : "right", moving, clip < C_LEFT_KICK_0 ? CLIP_NAMES[clip] : "mirrored", fastest, at_ball,
                       (when - contact) * 1000, boot, back, through, slip * 100, lowest, knee, bad);
                if (bad) ok = 0;
                seen++;
                as[who] = keep;
            }
    game = original;
    return ok && seen == KICK_TAKES * 4;
}

/* Exercise the exact moving-review input schedule against the rules at all
 * supported rates. This does not validate rendering or a contested match. */
static int validate_moving_kick_fixture(const char *mode, int fps)
{
    GameState g; KickReleaseProbe probe = {0};
    game_init(&g); g.enforce_three_v_three = 0; g.ai_support = 1;
    game_start_half(&g, 1);
    g.restart_pending = 0; g.restart_type = GAME_RESTART_NONE;
    g.players[0][9].x = 70; g.players[0][9].z = 42;
    g.players[0][9].facing_x = 1; g.players[0][9].facing_z = 0;
    g.ball_team = 0; g.ball_player = 9; g.ball.in_flight = 0;
    game_select_player(&g, 9); g.on_release = record_kick_release; g.user = &probe;
    for (int frame = 1; frame <= 5 * fps; ++frame) {
        GameInput in = kickReviewInput(frame, fps, 1);
        for (int t = 0; t < 2; ++t) for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
            if (t == 0 && i == 9) continue;
            g.players[t][i].x = 4.0f + i; g.players[t][i].z = t ? 4.0f : 80.0f;
            g.players[t][i].action = GAME_ACT_NONE;
        }
        if (in.kick && (g.players[0][9].x < 70.1f || g.players[0][9].movement < .1f ||
                        g.ball_team != 0 || g.ball_player != 9)) return 0;
        game_update(&g, in, 1.0f / fps);
    }
    if (probe.count != 1 || probe.action != GAME_ACT_KICK || !probe.valid_flight || probe.player != 9) return 0;
    printf("kick_moving_fixture mode=%s fps=%d approach=ok releases=1 (no rendering)\n", mode, fps);
    return 1;
}

static int validate_kick_modes(ActionClip legacy)
{
    ActionClip selected = ACTION_CLIPS[GAME_ACT_KICK];
    int ok = 1;
    for (int mode = 0; mode < 2; ++mode) {
        ACTION_CLIPS[GAME_ACT_KICK] = mode ? legacy : selected;
        detectContacts();
        for (int fps = 30; fps <= 120; fps *= 2)
            if (!validate_kick_lifecycle(mode ? "legacy" : "selected", fps, 0) ||
                !validate_kick_lifecycle(mode ? "legacy" : "selected", fps, 1) ||
                !validate_moving_kick_fixture(mode ? "legacy" : "selected", fps)) ok = 0;
    }
    ACTION_CLIPS[GAME_ACT_KICK] = selected;
    detectContacts();
    return ok;
}

static int validate_interruption(void)
{
    GameState g; GameInput input = {0}; AnimState slot = {0}; int who, clip; float t;
    game_init(&g); g.enforce_three_v_three = 0; who = g.ball_player;
    for (int i = 0; i < GAME_TEAM_SIZE; ++i) { g.players[1][i].x = 130; g.players[1][i].z = 75; }
    g.on_release = count_release; releaseCount = 0; slot.clip = C_RUN_BALL; slot.t = .2f;
    input.handpass = 1; game_update(&g, input, 1.f/60.f);
    clip = C_HAND_PASS; t = ACTION_CLIPS[GAME_ACT_HANDPASS].start;
    matchAction(&slot, &g.players[0][who], 1, &clip, &t);
    if (!slot.matchedAction.active) return 0;
    g.ball_team = -1; g.ball_player = -1; g.ball.in_flight = 1;
    g.ball.x = 5; g.ball.z = 5; g.ball.height = 5;
    memset(&input, 0, sizeof input);
    for (int i = 0; i < 20; ++i) {
        game_update(&g, input, 1.f/60.f);
        clip = C_HAND_PASS; t = 0;
        matchAction(&slot, &g.players[0][who], 0, &clip, &t);
    }
    printf("interrupted_handpass active=%d releases=%d\n", slot.matchedAction.active, releaseCount);
    return !slot.matchedAction.active && releaseCount == 0;
}

/* An action first observed after its deadline (e.g. off screen) must not
 * start a new match or overwrite the old selector's time. */
static int validate_late_observation(void)
{
    AnimState slot = {0}; GamePlayer p = {0};
    float time = .42f; int clip = C_HAND_PASS;
    slot.clip = C_RUN_BALL; slot.t = .2f;
    p.action = GAME_ACT_HANDPASS; p.action_time = game_action_contact(p.action) + .01f;
    matchAction(&slot, &p, 1, &clip, &time);
    printf("late_observation active=%d fallback=%d\n", slot.matchedAction.active, clip == C_HAND_PASS && time == .42f);
    return !slot.matchedAction.active && clip == C_HAND_PASS && time == .42f;
}

/* Mirror the draw loop's off-screen branch: choose and match first, but skip
 * pose generation. Also test an actor not observed at all until after release. */
static int validate_offscreen_release(float dt, int first_observed_late)
{
    GameState g; GameInput input = {0}; AnimState slot = {0};
    int who, saw_match = 0, saw_followthrough = 0, saw_release = 0;
    game_init(&g); g.enforce_three_v_three = 0; who = g.ball_player;
    for (int i = 0; i < GAME_TEAM_SIZE; ++i) { g.players[1][i].x = 130; g.players[1][i].z = 75; }
    g.on_release = count_release; releaseCount = 0;
    slot.clip = C_RUN_BALL; slot.t = .2f;
    for (int step = 0; step < 50; ++step) {
        int clip; float t; GamePlayer *p;
        memset(&input, 0, sizeof input); input.handpass = step == 0;
        game_update(&g, input, dt); p = &g.players[0][who];
        if (releaseCount) saw_release = 1;
        if (first_observed_late && !saw_release) continue;
        clip = p->action == GAME_ACT_HANDPASS ? ACTION_CLIPS[p->action].clip : C_RUN_BALL;
        t = p->action == GAME_ACT_HANDPASS ? fminf(ACTION_CLIPS[p->action].start + p->action_time * ACTION_CLIPS[p->action].rate, ACTION_CLIPS[p->action].end) : 0;
        matchAction(&slot, p, g.ball_team == 0 && g.ball_player == who, &clip, &t);
        if (slot.matchedAction.active) {
            saw_match = 1;
            if (saw_release) saw_followthrough = 1;
            if (first_observed_late) return 0;
        }
        /* Culling stores animation clock without updating rendered bone poses. */
        slot.clip = clip; slot.t = t;
    }
    printf("offscreen_handpass dt=%.4f first_observed_late=%d matched=%d followthrough=%d releases=%d\n",
           dt, first_observed_late, saw_match, saw_followthrough, releaseCount);
    return releaseCount == 1 && (first_observed_late ? !saw_match : saw_match && saw_followthrough);
}

/* Exercise the real model through the same old-schema fallback as the game. */
static int validate_old_cache_fallback(const char *cache)
{
    FILE *f = fopen(cache, "r+b");
    if (!f) return 0;
    if (fseek(f, 8, SEEK_SET) || fputc(1, f) == EOF) { fclose(f); return 0; }
    if (fclose(f)) return 0;
    buildMotionDatabase(cache);
    if (actionCacheLoaded || !motionReady) return 0;
    buildActionDatabase();
    if (!actionReady || !same_rows(&motionDb, &referenceGait) || !same_rows(&actionDb, &referenceActions)) return 0;
    if (!mm_cache_save(cache, playerGlb, MOTION_RAYLIB_VERSION, &motionDb, &actionDb)) return 0;
    printf("old_cache=fallback_to_model_ok\n"); return 1;
}

/* An unblended model-space foot-position proxy, not visual foot sliding or IK. */
static double foot_error(const float a[8], const float b[8])
{
    double sum = 0;
    for (int i = 0; i < 4; ++i) { double d = (double)a[i]-b[i]; sum += d*d; }
    return sqrt(sum);
}
static int compare_entry_poses(int action)
{
    GAActionMeta *m = &actionMeta[action]; int samples = 0, worse = 0;
    double before = 0, after = 0; int n = ANIM_FRAMES(*animFor(C_RUN_BALL)) - 1;
    for (int f = 0; f < n; f += 3) {
        float source[8], legacy[8], selected[8]; GAActionState state; double x, y;
        if (!motionFeatures(C_RUN_BALL, f, source) ||
            !motionFeatures(m->clip, (int)(m->start * ANIM_FPS), legacy)) return 0;
        if (ga_action_begin(&state, &actionDb, m, 0, game_action_contact(action), source, legacy)) {
            if (!motionFeatures(m->clip, (int)(state.entry * ANIM_FPS + .5f), selected)) return 0;
        } else memcpy(selected, legacy, sizeof selected);
        x = foot_error(source, legacy); y = foot_error(source, selected);
        before += x; after += y; samples++; if (y > x + 1e-5) worse++;
    }
    if (!samples) return 0;
    printf("entry_proxy=%s samples=%d legacy_mean_m=%.4f matched_mean_m=%.4f worse=%d (unblended_foot_positions_only)\n",
           action == GAME_ACT_HANDPASS ? "handpass" : "solo", samples, before/samples, after/samples, worse);
    return worse == 0;
}

/* Check real clip poses after the same presentation-only leg adjustments used
 * by the renderer. This detects a backwards model-space knee and segment-length
 * violations, not whether the skinned mesh looks natural on screen. */
static int validate_leg_ik(void)
{
    const int clips[] = {C_JOG, C_RUN, C_RUN_BALL};
    boneThighL = findBone("thigh_l"); boneThighR = findBone("thigh_r");
    boneCalfL = findBone("calf_l"); boneCalfR = findBone("calf_r");
    boneToeL = findBone("ball_l"); boneToeR = findBone("ball_r");
    if (boneThighL < 0 || boneThighR < 0 || boneCalfL < 0 || boneCalfR < 0) return 0;
    game_init(&game); game.players[0][9].action = GAME_ACT_NONE;
    for (int c = 0; c < 3; ++c) {
        ModelAnimation *a = animFor(clips[c]); AnimState *s = &as[9];
        int n = ANIM_FRAMES(*a)-1, backward = 0, bad_length = 0, straight = 0, authoredStraight = 0, count = 0;
        memset(s, 0, sizeof *s); s->speed = 5; s->strideScale = 2.35f;
        for (int f = 0; f < 2*n; ++f) {
            float lengths[2][2]; int wasStraight[2];
            sampleClip(clips[c], (f % n) / ANIM_FPS, s->pose);
            s->lastX += .06f;
            for (int side = 0; side < 2; ++side) {
                int h = side ? boneThighR : boneThighL, k = side ? boneCalfR : boneCalfL, b = side ? boneFootR : boneFootL;
                lengths[side][0] = Vector3Distance(s->pose[h].translation, s->pose[k].translation);
                lengths[side][1] = Vector3Distance(s->pose[k].translation, s->pose[b].translation);
                wasStraight[side] = Vector3Distance(s->pose[h].translation, s->pose[b].translation) >
                    (lengths[side][0] + lengths[side][1]) * (GA_LEG_MAX_REACH + .001f);
                authoredStraight += wasStraight[side];
            }
            lengthenStride(s); plantFeet(s, 1.f/30.f);
            for (int side = 0; side < 2; ++side) {
                int h = side ? boneThighR : boneThighL, k = side ? boneCalfR : boneCalfL, b = side ? boneFootR : boneFootL;
                Vector3 hip = s->pose[h].translation, knee = s->pose[k].translation, foot = s->pose[b].translation;
                Vector3 d = Vector3Normalize(Vector3Subtract(foot, hip));
                Vector3 v = Vector3Subtract(knee, hip);
                Vector3 pole = Vector3Subtract(v, Vector3Scale(d, Vector3DotProduct(v, d)));
                if (!finite3(knee) || !finite3(foot) || pole.z < -0.005f) backward++;
                if (!wasStraight[side] && Vector3Distance(hip, foot) >
                    (lengths[side][0] + lengths[side][1]) * (GA_LEG_MAX_REACH + .001f)) straight++;
                if (fabsf(Vector3Distance(hip, knee)-lengths[side][0]) > .002f ||
                    fabsf(Vector3Distance(knee, foot)-lengths[side][1]) > .002f) bad_length++;
                count++;
            }
        }
        printf("leg_ik clip=%s samples=%d backward=%d bad_length=%d newly_overextended=%d authored_overextended=%d\n", CLIP_NAMES[clips[c]], count, backward, bad_length, straight, authoredStraight);
        if (backward || bad_length || straight) return 0;
    }
    return 1;
}

/* Validate the experimental assist on actual skeletons and verify that the
 * opt-out, ball carrying and actions are strict no-ops. This measures bones,
 * not rendered hand skin or perceived realism. */
static int validate_jog_arm_assist(void)
{
    AnimState *s = &as[9]; Transform base[MAX_BONES]; float gain[2], beforeMin[2], beforeMax[2], afterMin[2], afterMax[2], beforeMean[2] = {0,0};
    int n = ANIM_FRAMES(*animFor(C_JOG))-1, changed = 0;
    boneArmUL = findBone("upperarm_l"); boneArmUR = findBone("upperarm_r");
    boneArmLL = findBone("lowerarm_l"); boneArmLR = findBone("lowerarm_r");
    if (boneArmUL < 0 || boneArmUR < 0 || boneArmLL < 0 || boneArmLR < 0 || n < 8) return 0;
    detectJogArmProfile(); gain[0] = jogArmGain[0]; gain[1] = jogArmGain[1];
    for (int side=0; side<2; ++side) { beforeMin[side] = afterMin[side] = 1e9f; beforeMax[side] = afterMax[side] = -1e9f; }
    game_init(&game); game.ball_team = -1; game.ball_player = -1;
    game.players[0][9].action = GAME_ACT_NONE; game.players[0][9].jump_time = 0;
    memset(s, 0, sizeof *s); s->speed = 3; s->prevClip = C_JOG; s->clip = C_JOG; s->blend = 1;
    for (int f=0; f<n; ++f) {
        int arms[2]={boneArmUL,boneArmUR}, elbows[2]={boneArmLL,boneArmLR}, hands[2]={boneHandL,boneHandR};
        sampleClip(C_JOG, f/ANIM_FPS, s->pose); memcpy(base, s->pose, sizeof(Transform)*(size_t)model.boneCount);
        jogArmAssist = 1; assistJogArms(s, C_JOG);
        for (int side=0; side<2; ++side) {
            float old = base[hands[side]].translation.z-base[arms[side]].translation.z;
            float now = s->pose[hands[side]].translation.z-s->pose[arms[side]].translation.z;
            beforeMean[side] += old / n;
            beforeMin[side] = fminf(beforeMin[side],old); beforeMax[side] = fmaxf(beforeMax[side],old);
            afterMin[side] = fminf(afterMin[side],now); afterMax[side] = fmaxf(afterMax[side],now);
            if (fabsf(Vector3Distance(base[arms[side]].translation,base[elbows[side]].translation) - Vector3Distance(s->pose[arms[side]].translation,s->pose[elbows[side]].translation)) > .0001f ||
                fabsf(Vector3Distance(base[elbows[side]].translation,base[hands[side]].translation) - Vector3Distance(s->pose[elbows[side]].translation,s->pose[hands[side]].translation)) > .0001f) return 0;
        }
        for (int b=0; b<model.boneCount; ++b) if (!boneUnder(b,boneArmUL) && !boneUnder(b,boneArmUR) && memcmp(&base[b],&s->pose[b],sizeof(Transform))) return 0;
        if (Vector3Distance(base[boneHandL].translation,s->pose[boneHandL].translation) > .00001f ||
            Vector3Distance(base[boneHandR].translation,s->pose[boneHandR].translation) > .00001f) changed++;
    }
    printf("jog_arm_profile gain=%.3f,%.3f wrist_forward_mean=%.3f,%.3f range_before=%.3f,%.3f after=%.3f,%.3f changed_frames=%d (bone_proxy_only)\n",
           gain[0],gain[1],beforeMean[0],beforeMean[1],beforeMax[0]-beforeMin[0],beforeMax[1]-beforeMin[1],afterMax[0]-afterMin[0],afterMax[1]-afterMin[1],changed);
    if ((gain[0] > .01f || gain[1] > .01f) && !changed) return 0;
    /* Force a nonzero profile so guard coverage also works for strong clips. */
    jogArmGain[0] = jogArmGain[1] = 1; jogLegCentre[0] = jogLegCentre[1] = 0; jogLegRadius[0] = jogLegRadius[1] = .1f;
    sampleClip(C_JOG, .15f, s->pose); memcpy(base, s->pose, sizeof(Transform)*(size_t)model.boneCount);
    jogArmAssist = 0; assistJogArms(s,C_JOG); if (memcmp(base,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    jogArmAssist = 1; game.ball_team = 0; game.ball_player = 9; assistJogArms(s,C_JOG);
    if (memcmp(base,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    game.ball_team = -1; game.players[0][9].action = GAME_ACT_HANDPASS; assistJogArms(s,C_JOG);
    if (memcmp(base,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    game.players[0][9].action = GAME_ACT_NONE; game.players[0][9].jump_time = .2f; assistJogArms(s,C_JOG);
    if (memcmp(base,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    game.players[0][9].jump_time = 0; s->prevClip = C_RUN; s->blend = 1; assistJogArms(s,C_RUN);
    if (memcmp(base,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    jogArmAssist = 0; detectJogArmProfile();
    puts("jog_arm_guards=ok"); return 1;
}

/* Hand-joint geometry proxies use the portable angle primitive. They cannot
 * measure skin or decide whether a reference is anatomically natural. */
static int hand_geometry(const Transform *pose, int side, float *bend, float *spread)
{
    static const char *names[4] = {"index", "middle", "ring", "pinky"};
    float dirs[4][3], total = 0;
    for (int i=0; i<4; ++i) {
        int ids[3]; char name[32]; float a[3], b[3], angle;
        for (int j=0; j<3; ++j) {
            snprintf(name, sizeof name, "%s_%02d_%c", names[i], j+1, side ? 'r' : 'l');
            ids[j] = findBone(name); if (ids[j] < 0) return 0;
        }
        Vector3 x=pose[ids[0]].translation, y=pose[ids[1]].translation, z=pose[ids[2]].translation;
        a[0]=y.x-x.x; a[1]=y.y-x.y; a[2]=y.z-x.z;
        b[0]=z.x-y.x; b[1]=z.y-y.y; b[2]=z.z-y.z;
        for (int k=0;k<3;++k) dirs[i][k]=a[k]+b[k];
        if (!am_direction_angle(a,b,&angle)) return 0;
        total += angle;
    }
    if (!am_direction_angle(dirs[0],dirs[3],spread)) return 0;
    *bend=total/4; return 1;
}

static int validate_jog_hand_relax(void)
{
    AnimState *s = &as[9]; Transform original[MAX_BONES]; int eligible = 0, changed = 0;
    int n = ANIM_FRAMES(*animFor(C_JOG))-1;
    double beforeBend[2]={0}, afterBend[2]={0}, beforeSpread[2]={0}, afterSpread[2]={0};
    int geometrySamples=0;
    detectJogHandProfile();
    for (int b=0; b<model.boneCount; ++b) if (jogFingerGain[b] > .01f) eligible++;
    game_init(&game); game.ball_team = -1; game.ball_player = -1;
    game.players[0][9].action = GAME_ACT_NONE; game.players[0][9].jump_time = 0;
    memset(s,0,sizeof *s); s->speed=3; s->clip=C_JOG; s->prevClip=C_JOG; s->blend=1;
    jogHandRelax=1;
    for (int f=0; f<n; f+=3) {
        sampleClip(C_JOG, f/ANIM_FPS, s->pose); memcpy(original,s->pose,sizeof(Transform)*(size_t)model.boneCount);
        relaxJogHands(s,C_JOG,1.f/60.f);
        for (int side=0;side<2;++side) {
            float a,b,c,d;
            if (!hand_geometry(original,side,&a,&b) || !hand_geometry(s->pose,side,&c,&d)) return 0;
            beforeBend[side]+=a; beforeSpread[side]+=b; afterBend[side]+=c; afterSpread[side]+=d;
        }
        ++geometrySamples;
        for (int b=0; b<model.boneCount; ++b) {
            int parent = boneChild(b), isFinger = b != boneHandL && b != boneHandR && (boneUnder(b,boneHandL)||boneUnder(b,boneHandR));
            if (!isFinger) { if (memcmp(&original[b],&s->pose[b],sizeof(Transform))) return 0; continue; }
            if (parent < 0) return 0;
            { Quaternion a=QuaternionNormalize(QuaternionMultiply(QuaternionInvert(original[parent].rotation),original[b].rotation));
              Quaternion z=QuaternionNormalize(QuaternionMultiply(QuaternionInvert(s->pose[parent].rotation),s->pose[b].rotation));
              float dot=fabsf(a.x*z.x+a.y*z.y+a.z*z.z+a.w*z.w);
              float angle=2*acosf(Clamp(dot,0,1));
              if (!finite3(s->pose[b].translation) || angle > .251f ||
                  fabsf(Vector3Distance(original[parent].translation,original[b].translation)-Vector3Distance(s->pose[parent].translation,s->pose[b].translation)) > .0001f) return 0;
              if (angle > .001f) changed++;
            }
        }
    }
    printf("jog_hand_profile eligible_joints=%d changed_samples=%d (bone_proxy_only)\n",eligible,changed);
    for (int side=0;side<2;++side) {
        float rb, rs; Transform reference[MAX_BONES];
        sampleClip(C_IDLE,.2f,reference);
        if (!hand_geometry(reference,side,&rb,&rs)) return 0;
        printf("jog_hand_geometry side=%c bend_deg=%.1f->%.1f idle_ref=%.1f spread_deg=%.1f->%.1f idle_ref=%.1f (joint_proxy_only)\n",
               side?'r':'l', beforeBend[side]/geometrySamples*RAD2DEG, afterBend[side]/geometrySamples*RAD2DEG, rb*RAD2DEG,
               beforeSpread[side]/geometrySamples*RAD2DEG, afterSpread[side]/geometrySamples*RAD2DEG, rs*RAD2DEG);
    }
    if (eligible && !changed) return 0;
    sampleClip(C_JOG,.15f,s->pose); memcpy(original,s->pose,sizeof(Transform)*(size_t)model.boneCount);
    jogHandRelax=0; relaxJogHands(s,C_JOG,1.f/60.f); if (memcmp(original,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    jogHandRelax=1; game.ball_team=0; game.ball_player=9; relaxJogHands(s,C_JOG,1.f/60.f);
    if (memcmp(original,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    game.ball_team=-1; game.players[0][9].action=GAME_ACT_HANDPASS; relaxJogHands(s,C_JOG,1.f/60.f);
    if (memcmp(original,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    game.players[0][9].action=GAME_ACT_NONE; game.players[0][9].jump_time=.1f; relaxJogHands(s,C_JOG,1.f/60.f);
    if (memcmp(original,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    game.players[0][9].jump_time=0; s->prevClip=C_RUN; s->blend=1; relaxJogHands(s,C_RUN,1.f/60.f);
    if (memcmp(original,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    s->prevClip=C_RUN; s->blend=0; relaxJogHands(s,C_JOG,1.f/60.f);
    if (memcmp(original,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    s->prevClip=C_JOG; s->blend=1; relaxJogHands(s,C_RUN,1.f/60.f);
    if (memcmp(original,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    jogHandRelax=0; puts("jog_hand_guards=ok"); return 1;
}

/* The stronger pose is a separately opted-in experiment, with the same
 * exclusions and a larger but still bounded local joint correction. */
static int validate_extra_hand_relax(int mode)
{
    AnimState *s=&as[9]; Transform before[MAX_BONES]; int changed=0;
    detectJogHandProfile(); game_init(&game); game.ball_team=-1; game.ball_player=-1;
    game.players[0][9].action=GAME_ACT_NONE; game.players[0][9].jump_time=0;
    memset(s,0,sizeof *s); s->speed=3; s->clip=C_JOG; s->prevClip=C_JOG; s->blend=1;
    jogHandRelax=mode;
    for (int f=0;f<ANIM_FRAMES(*animFor(C_JOG))-1;f+=3) {
        sampleClip(C_JOG,f/ANIM_FPS,s->pose); memcpy(before,s->pose,sizeof(Transform)*(size_t)model.boneCount);
        relaxJogHands(s,C_JOG,1.f/60.f);
        for (int b=0;b<model.boneCount;++b) {
            int parent=boneChild(b), finger=b!=boneHandL && b!=boneHandR && (boneUnder(b,boneHandL)||boneUnder(b,boneHandR));
            if (!finger) { if (memcmp(&before[b],&s->pose[b],sizeof(Transform))) return 0; continue; }
            if (parent<0) return 0;
            Quaternion a=QuaternionNormalize(QuaternionMultiply(QuaternionInvert(before[parent].rotation),before[b].rotation));
            Quaternion z=QuaternionNormalize(QuaternionMultiply(QuaternionInvert(s->pose[parent].rotation),s->pose[b].rotation));
            float dot=fabsf(a.x*z.x+a.y*z.y+a.z*z.z+a.w*z.w), angle=2*acosf(Clamp(dot,0,1));
            if (!finite3(s->pose[b].translation) || angle>(mode == 2 ? .501f : mode == 4 ? .351f : .251f) ||
                fabsf(Vector3Distance(before[parent].translation,before[b].translation)-Vector3Distance(s->pose[parent].translation,s->pose[b].translation))>.0001f) return 0;
            if (angle>.001f) ++changed;
        }
    }
    sampleClip(C_JOG,.15f,s->pose); memcpy(before,s->pose,sizeof(Transform)*(size_t)model.boneCount);
    game.ball_team=0; game.ball_player=9; relaxJogHands(s,C_JOG,1.f/60.f);
    if (memcmp(before,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    game.ball_team=-1; game.players[0][9].action=GAME_ACT_HANDPASS; relaxJogHands(s,C_JOG,1.f/60.f);
    if (memcmp(before,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    game.players[0][9].action=GAME_ACT_NONE; game.players[0][9].jump_time=.1f; relaxJogHands(s,C_JOG,1.f/60.f);
    if (memcmp(before,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    game.players[0][9].jump_time=0; s->prevClip=C_RUN; s->blend=0; relaxJogHands(s,C_JOG,1.f/60.f);
    if (memcmp(before,s->pose,sizeof(Transform)*(size_t)model.boneCount)) return 0;
    { int mirrored=0; for (int b=0;b<model.boneCount;++b) mirrored+=jogFingerMirrorValid[b]!=0;
      printf("jog_hand_extra mode=%d changed_samples=%d mirrored_right=%d guards=ok (bone_proxy_only)\n",mode,changed,mirrored); }
    jogHandRelax=0; return 1;
}

/* #1045: the legs of a running player come from his speed. On the real model, at each speed, a foot
 * that carries weight must stay where it landed, knees must not lock or split, and nothing may jump. */
static int validate_run_gait(float dt, int who)
{
    const float speeds[] = {1.8f, 3.0f, 4.5f, 6.0f, 7.4f, 8.2f};
    for (int i = 0; i < 6; ++i) {
        AnimState *s = &as[who]; GamePlayer *p;
        float prev[2][2] = {{0}}, slip = 0, spread = 0, jump = 0, prevLocal[2][2] = {{0}}, legLen, low = 9;
        double slid = 0, held = 0; int have[2] = {0}, had = 0;
        game_init(&game); game.ball_team = game.ball_player = -1;
        p = &game.players[0][who]; p->action = GAME_ACT_NONE; p->jump_time = 0;
        memset(s, 0, sizeof *s); s->speed = s->localVz = speeds[i]; s->blend = 1; s->gaitDirZ = 1;
        s->clip = s->prevClip = speeds[i] < 4 ? C_JOG : C_RUN;
        for (int step = 0; step < (int)(3.0f / dt); ++step) {
            int clip; float t;
            advanceGait(s, p, dt);
            desiredClip(0, who, p, s, dt, &clip, &t);
            if (clip != C_JOG && clip != C_RUN) return 0;
            sampleClip(clip, t, s->pose);
            runGait(s, clip);
            s->lastZ += speeds[i] * dt;
            ArenaGaitParams g = arena_gait_params(speeds[i] / bodySize(s), .863f);
            legLen = Vector3Distance(s->pose[boneThighL].translation, s->pose[boneCalfL].translation) +
                     Vector3Distance(s->pose[boneCalfL].translation, s->pose[boneFootL].translation);
            for (int side = 0; side < 2; ++side) {
                Vector3 f = Vector3Scale(s->pose[side ? boneFootR : boneFootL].translation, bodySize(s));    /* as drawn */
                ArenaGaitFoot foot = arena_gait_foot(&g, s->gait + (side ? .5f : 0));
                if (!finite3(f)) return 0;
                if (foot.down && have[side]) {
                    float d = hypotf(f.x - prev[side][0], f.z + s->lastZ - prev[side][1]);
                    slid += d; held += dt; slip = fmaxf(slip, d / dt);
                }
                if (had) jump = fmaxf(jump, hypotf(f.y - prevLocal[side][0], f.z - prevLocal[side][1]) / dt);
                prev[side][0] = f.x; prev[side][1] = f.z + s->lastZ; have[side] = foot.down;
                prevLocal[side][0] = f.y; prevLocal[side][1] = f.z; low = fminf(low, f.y);
            }
            had = 1;
            spread = fmaxf(spread, fabsf(s->pose[boneFootL].translation.z - s->pose[boneFootR].translation.z) / legLen);
        }
        printf("run_gait size=%.3f dt=%.4f speed=%.1f slip_mean_mps=%.3f slip_max_mps=%.3f spread_legs=%.2f foot_max_mps=%.1f low_ankle_m=%.3f\n",
               bodySize(s), dt, speeds[i], held > 0 ? slid / held : 0, slip, spread, jump, low);
        if (held <= 0 || slid / held > .10 || slip > .6f || spread > 1.35f || jump > 3.2f * speeds[i] + 2 || low < .05f || low > .12f) return 0;
    }
    return 1;
}

/* A jump for a high ball, drawn on the real model from a stand and on the run: he leaves the ground, his
 * hands are well above his head when the ball arrives, feet carry no weight through the grass, and he is
 * back on his stride (or his feet) at the end. */
static int validate_leap(float dt)
{
    const float speeds[] = {0.0f, 3.0f, 6.0f};
    for (int i = 0; i < 3; ++i) {
        AnimState *s = &as[9]; GamePlayer *p;
        float lowest = 9, off = 0, hands = 0, slip = 0, step = 0, prev[2][2] = {{0}}, was[2][3] = {{0}};
        int have[2] = {0}, had = 0, done = 0;
        game_init(&game); game.ball_team = game.ball_player = -1; game.human_team[0] = 0;
        p = &game.players[0][9]; p->action = GAME_ACT_NONE; p->x = 60; p->z = 42; p->facing_x = 0; p->facing_z = 1; p->vel_x = 0; p->vel_z = speeds[i];
        game.ball.x = 60; game.ball.z = 42 + speeds[i] * .42f - 6.f * .42f; game.ball.velocity_x = 0; game.ball.velocity_z = 6; game.ball.velocity_y = -4;
        game.ball.height = 2.70f + 4.f * .42f + .5f * GAME_BALL_GRAVITY * .42f * .42f; game.ball.in_flight = 1;
        memset(s, 0, sizeof *s); s->speed = s->localVz = speeds[i]; s->blend = 1; s->gaitDirZ = 1; s->lastX = 60; s->lastZ = 42; s->yawInit = 1;
        s->clip = s->prevClip = C_IDLE;
        p->jump_time = 0.70f;
        for (int n = 0; n < (int)(1.4f / dt); ++n) {
            int clip; float t, top;
            advanceGait(s, p, dt);
            desiredClip(0, 9, p, s, dt, &clip, &t);
            sampleClip(clip, t, s->pose);
            runGait(s, clip);
            leapBody(s);
            if (s->leapOn) {
                ArenaLeapPose l = arena_leap_pose(&s->leap, s->leapT, s->speed, s->leapFoot, .863f);
                float a = fminf(s->pose[boneFootL].translation.y, s->pose[boneFootR].translation.y);
                off = fmaxf(off, a);
                if (s->leapT > s->leapPeak - .04f && s->leapT < s->leapPeak + .04f) {
                    top = fminf(s->pose[boneHandL].translation.y, s->pose[boneHandR].translation.y);
                    hands = fmaxf(hands, top);
                }
                for (int side = 0; side < 2; ++side) {
                    Vector3 f = s->pose[side ? boneFootR : boneFootL].translation;
                    int down = l.foot[side].down && l.weight > .98f;
                    if (!finite3(f)) return 0;
                    lowest = fminf(lowest, f.y);
                    if (down && have[side]) slip = fmaxf(slip, fabsf(f.z + s->lastZ - prev[side][1]) / dt);
                    if (had) step = fmaxf(step, Vector3Distance(f, (Vector3){was[side][0], was[side][1], was[side][2]}) / dt);
                    prev[side][1] = f.z + s->lastZ; have[side] = down;
                    was[side][0] = f.x; was[side][1] = f.y; was[side][2] = f.z;
                }
                had = 1;
            } else if (n > 10) done = 1;
            s->lastZ += speeds[i] * dt; p->z += speeds[i] * dt;
            p->jump_time = fmaxf(0, p->jump_time - dt);
            game.ball.z += 6 * dt; game.ball.height += game.ball.velocity_y * dt; game.ball.velocity_y -= GAME_BALL_GRAVITY * dt;
        }
        printf("leap dt=%.4f speed=%.1f off_ground_m=%.2f hands_m=%.2f low_ankle_m=%.3f planted_slip_mps=%.2f foot_max_mps=%.1f\n", dt, speeds[i], off, hands, lowest, slip, step);
        if (!done || off < .25f || hands < 2.25f || lowest < .05f || slip > .60f || step > 20.f) return 0;
    }
    return 1;
}

/* Drive the actual presentation gait at constant world velocity. The ankle
 * proxy measures horizontal world displacement while the unadjusted clip is
 * low, not sole/mesh contact or proof of rendered foot planting. */
static int report_jog_ground_proxy(float dt, float speed)
{
    AnimState *s = &as[9]; GamePlayer *p; Transform raw[MAX_BONES];
    double rawDist = 0, scaledDist = 0, adjustedDist = 0, activeDist = 0;
    float prevRaw[2] = {0}, prevScaled[2] = {0}, prevAdjusted[2] = {0}, prevY[2] = {0};
    int count = 0, active = 0, clip = -1; float t = 0;
    AMContactDrift drift[2];
    am_contact_drift_reset(&drift[0]); am_contact_drift_reset(&drift[1]);
    game_init(&game); game.ball_team = -1; game.ball_player = -1;
    p = &game.players[0][9]; p->action = GAME_ACT_NONE; p->jump_time = 0;
    memset(s, 0, sizeof *s); s->speed = speed;
    for (int step = 0; step < (int)(5.0f/dt); ++step) {
        float rawWorld[2], scaledWorld[2], adjustedWorld[2];
        desiredClip(0, 9, p, s, dt, &clip, &t);
        if (clip != C_JOG) return 0;
        s->lastZ += speed * dt;
        sampleClip(clip, t, raw);
        memcpy(s->pose, raw, (size_t)model.boneCount * sizeof(Transform));
        lengthenStride(s);
        scaledWorld[0] = s->lastZ + s->pose[boneFootL].translation.z;
        scaledWorld[1] = s->lastZ + s->pose[boneFootR].translation.z;
        plantFeet(s, dt);
        for (int side = 0; side < 2; ++side) {
            int f = side ? boneFootR : boneFootL;
            rawWorld[side] = s->lastZ + raw[f].translation.z;
            adjustedWorld[side] = s->lastZ + s->pose[f].translation.z;
            if (!isfinite(adjustedWorld[side])) return 0;
            am_contact_drift_sample(&drift[side], s->pose[f].translation.x, adjustedWorld[side], dt,
                                    step > (int)(1.0f/dt) && raw[f].translation.y <= .11f);
            if (step > (int)(1.0f/dt) && raw[f].translation.y <= .11f && prevY[side] <= .11f) {
                rawDist += fabs(rawWorld[side] - prevRaw[side]);
                scaledDist += fabs(scaledWorld[side] - prevScaled[side]);
                adjustedDist += fabs(adjustedWorld[side] - prevAdjusted[side]);
                count++;
                if (s->plantOn[side] && s->plantWeight[side] > .5f) {
                    activeDist += fabs(adjustedWorld[side] - prevAdjusted[side]); active++;
                }
            }
            prevRaw[side] = rawWorld[side]; prevScaled[side] = scaledWorld[side]; prevAdjusted[side] = adjustedWorld[side];
            prevY[side] = raw[f].translation.y;
        }
    }
    printf("jog_ground_proxy dt=%.4f speed=%.1f samples=%d raw_mps=%.3f scaled_mps=%.3f adjusted_mps=%.3f planted_samples=%d planted_mps=%.3f (ankle_proxy_only)\n",
           dt, speed, count, count ? rawDist/(count*dt) : 0, count ? scaledDist/(count*dt) : 0, count ? adjustedDist/(count*dt) : 0,
           active, active ? activeDist/(active*dt) : 0);
    printf("shared_contact_drift dt=%.4f speed=%.1f samples=%lu mean_mps=%.3f (low_ankle_proxy_2d)\n",
           dt, speed, drift[0].intervals + drift[1].intervals,
           (drift[0].seconds + drift[1].seconds) > 0 ?
           (drift[0].distance + drift[1].distance)/(drift[0].seconds + drift[1].seconds) : 0);
    return count > 0 && drift[0].intervals + drift[1].intervals > 0;
}

/* Exercise the plant's attack and release with a fixed real-model pose and
 * fixed position, so render step size is the only variable. */
static int validate_plant_envelope(void)
{
    ModelAnimation *a = animFor(C_JOG); int f, n = ANIM_FRAMES(*a)-1;
    float values[2][2];
    for (f = 0; f < n; ++f) {
        Transform *p = ANIM_POSES(*a)[f]; Vector3 hip = p[boneThighL].translation, knee = p[boneCalfL].translation;
        Vector3 target = p[boneFootL].translation; float length = Vector3Distance(hip, knee) + Vector3Distance(knee, target);
        if (target.y > .11f) continue;
        target.y = .08f;
        if (Vector3Distance(hip, target) < length * GA_LEG_MAX_REACH) break;
    }
    if (f == n) return 0;
    for (int rate = 0; rate < 2; ++rate) {
        AnimState *s = &as[9]; int hz = rate ? 60 : 30;
        memset(s, 0, sizeof *s); s->speed = 2;
        for (int step = 0; step < hz/5; ++step) {
            memcpy(s->pose, ANIM_POSES(*a)[f], model.boneCount*sizeof(Transform));
            plantOne(s, 0, boneThighL, boneCalfL, boneFootL, boneToeL, 1.f/hz);
        }
        if (!s->plantOn[0]) return 0;
        values[rate][0] = s->plantWeight[0];
        for (int step = 0; step < hz/5; ++step) {
            memcpy(s->pose, ANIM_POSES(*a)[f], model.boneCount*sizeof(Transform));
            s->pose[boneFootL].translation.y = .3f;
            plantOne(s, 0, boneThighL, boneCalfL, boneFootL, boneToeL, 1.f/hz);
        }
        values[rate][1] = s->plantWeight[0];
        if (s->plantOn[0] || values[rate][0] <= values[rate][1]) return 0;
    }
    printf("plant_envelope attack_30=%.4f attack_60=%.4f release_30=%.4f release_60=%.4f\n", values[0][0], values[1][0], values[0][1], values[1][1]);
    return fabsf(values[0][0] - values[1][0]) < 1e-5f && fabsf(values[0][1] - values[1][1]) < 1e-5f;
}

/* Catch / hold / carry clips: finger bones must stay outside the leather. */
static int validate_grip_contact(void)
{
    struct { int clip, action; float u; } cases[] = {
        { C_CATCH, GAME_ACT_CATCH, 0.20f },
        { C_CATCH, GAME_ACT_CATCH, 0.55f },
        { C_CATCH, GAME_ACT_CATCH, 0.70f },
        { C_CATCH, GAME_ACT_CATCH, 1.00f },
        { C_IDLE, GAME_ACT_NONE, 0.25f },
        { C_RUN_BALL, GAME_ACT_NONE, 0.40f },
    };
    AnimState *s = &as[9];
    float worst = 1e9f;
    int i;
    game_init(&game);
    game.ball_team = 0;
    game.ball_player = 9;
    game.players[0][9].x = 60.0f;
    game.players[0][9].z = 42.0f;
    game.players[0][9].facing_x = 0.0f;
    game.players[0][9].facing_z = 1.0f;
    if (boneHandL < 0 || boneHandR < 0) return 0;
    for (i = 0; i < (int)(sizeof cases / sizeof cases[0]); i++) {
        ModelAnimation *a = animFor(cases[i].clip);
        int frames, frame;
        Vector3 ball, origin;
        float gap = 1e9f;
        int h, g, k;
        if (!a) return 0;
        frames = ANIM_FRAMES(*a);
        frame = (int)(cases[i].u * (float)(frames - 1));
        if (frame < 0) frame = 0;
        if (frame >= frames) frame = frames - 1;
        memset(s, 0, sizeof *s);
        memcpy(s->pose, ANIM_POSES(*a)[frame], (size_t)model.boneCount * sizeof(Transform));
        s->poseValid = 1;
        s->yawInit = 1;
        s->speed = (cases[i].clip == C_RUN_BALL) ? 3.0f : 0.0f;
        game.players[0][9].action = cases[i].action;
        game.players[0][9].action_time = game_action_duration(cases[i].action) * cases[i].u;
        cradleBall(s, cases[i].clip);
        ball = carriedBall(0, 9);
        origin = W(game.players[0][9].x, 0, game.players[0][9].z);
        ball = Vector3Subtract(ball, origin);
        for (h = 0; h < 2; h++) {
            for (g = 0; g < 5; g++) {
                int b = msFingerBase[h][g];
                if (b < 0 || b + 20 >= model.boneCount) continue;
                for (k = 0; k < 3; k++) {
                    float d = Vector3Distance(s->pose[b + k * 10].translation, ball) - BALL_R;
                    if (d < gap) gap = d;
                }
            }
        }
        if (gap < worst) worst = gap;
        if (gap < -GRIP_CONTACT_TOLERANCE_M) {
            fprintf(stderr, "grip_contact clip %d u %.2f gap %.4f\n", cases[i].clip, cases[i].u, gap);
            return 0;
        }
    }
    printf("grip_contact clips worst_gap=%.4f (finger bone to leather)\n", worst);
    return 1;
}

static int validate_torso_and_grip(void)
{
    const int clips[] = {C_IDLE, C_JOG, C_RUN, C_RUN_BALL};
    AnimState *s = &as[9]; int changed = 0;
    boneSpine = findBone("spine_03"); boneSpine1 = findBone("spine_01");
    boneArmUL = findBone("upperarm_l"); boneArmUR = findBone("upperarm_r");
    boneArmLL = findBone("lowerarm_l"); boneArmLR = findBone("lowerarm_r");
    boneMidL = findBone("middle_01_l"); boneMidR = findBone("middle_01_r");
    if (boneSpine < 0 || boneSpine1 < 0 || boneArmUL < 0 || boneArmUR < 0 || boneArmLL < 0 || boneArmLR < 0) return 0;
    /* The loader does not expose mesh bind poses headlessly; a valid rotation
     * suffices to test positions, not actual hand mesh collision. */
    model.bindPose = ANIM_POSES(anims[0])[0];
    game_init(&game); game.ball_team = 0; game.ball_player = 9;
    game.players[0][9].action = GAME_ACT_NONE;
    for (int c = 0; c < 4; ++c) {
        ModelAnimation *a = animFor(clips[c]); int n = ANIM_FRAMES(*a)-1;
        for (int f = 0; f < n; f += 3) {
            float before, after; Vector3 hip, head, ball;
            memset(s, 0, sizeof *s); s->speed = clips[c] == C_IDLE ? 0 : clips[c] == C_JOG ? 3 : 7;
            memcpy(s->pose, ANIM_POSES(*a)[f], model.boneCount*sizeof(Transform));
            hip = s->pose[bonePelvis].translation; head = s->pose[boneHead].translation;
            before = head.z - hip.z; balanceTorso(s, clips[c]);
            after = s->pose[boneHead].translation.z - s->pose[bonePelvis].translation.z;
            if (!finite3(s->pose[boneHead].translation) || after > before + 1e-5f ||
                Vector3Distance(hip, s->pose[bonePelvis].translation) > 1e-6f) return 0;
            if (after < before - .001f) changed++;
            cradleBall(s, clips[c]);
            if (!s->cradleValid) return 0;
            s->poseValid = 1; s->yawInit = 1;
            ball = carriedBall(0, 9);
            ball = Vector3Subtract(ball, W(game.players[0][9].x, 0, game.players[0][9].z));
            if (Vector3Distance(ball, s->cradleCenter) > 1e-5f) return 0;
            for (int side = 0; side < 2; ++side) {
                const int left[] = {22, 23, 25, 24, 26}, right[] = {27, 28, 30, 29, 31};
                const int *fingers = side ? right : left;
                int wrist = side ? boneHandR : boneHandL;
                if (!finite3(s->pose[wrist].translation) || Vector3Distance(s->pose[wrist].translation, ball) < BALL_R - .001f) return 0;
                for (int finger = 0; finger < 5; ++finger) {
                    int b = fingers[finger];
                    float d1 = gripSegmentDistance(ball, s->pose[b].translation, s->pose[b+10].translation);
                    float d2 = gripSegmentDistance(ball, s->pose[b+10].translation, s->pose[b+20].translation);
                    if (fminf(d1, d2) < BALL_R + ballClear + .011f) return 0;
                }
            }
        }
    }
    printf("torso_and_grip corrected=%d centre_consistent=1 (bone_proxy_only)\n", changed);
    return changed > 0;
}

static int validate_fend_off_carry(void)
{
    AnimState *s = &as[9];
    ModelAnimation *a = animFor(C_RUN_BALL);
    Vector3 chest, hl, hr;
    if (!a || boneHandL < 0 || boneHandR < 0 || boneSpine < 0) return 0;

    /* 1. Uncontested sprint: ball held in both hands in front (never rugby tuck). */
    game_init(&game);
    game.ball_team = 0; game.ball_player = 9;
    game.players[0][9].x = 60.0f; game.players[0][9].z = 42.0f;
    game.players[0][9].facing_x = 0.0f; game.players[0][9].facing_z = 1.0f;
    game.players[0][9].action = GAME_ACT_NONE;
    game.players[0][9].shielding = 0;
    for (int j = 0; j < GAME_TEAM_SIZE; ++j) {
        game.players[1][j].x = 10.0f; game.players[1][j].z = 10.0f;
        game.players[1][j].action = GAME_ACT_NONE;
    }
    memset(s, 0, sizeof *s);
    s->speed = 7.0f; s->yawInit = 1; s->bodyYaw = s->faceYaw = 0.0f;
    memcpy(s->pose, ANIM_POSES(*a)[0], model.boneCount * sizeof(Transform));
    cradleBall(s, C_RUN_BALL);
    if (!s->cradleValid) return 0;
    chest = s->pose[boneSpine].translation;
    hl = s->pose[boneHandL].translation;
    hr = s->pose[boneHandR].translation;
    if (s->cradleCenter.z <= chest.z + 0.12f) return 0;
    if (Vector3Distance(hl, s->cradleCenter) > 0.21f || Vector3Distance(hr, s->cradleCenter) > 0.21f) return 0;

    /* 2. Shielding / tackler on carrier's left (+X): right hand holds ball, left arm fends. */
    game.players[0][9].shielding = 1;
    memset(s, 0, sizeof *s);
    s->speed = 6.2f; s->yawInit = 1; s->bodyYaw = s->faceYaw = 0.0f;
    s->shieldWeight = 1.0f;
    memcpy(s->pose, ANIM_POSES(*a)[0], model.boneCount * sizeof(Transform));
    cradleBall(s, C_RUN_BALL);
    if (!s->cradleValid) return 0;
    hl = s->pose[boneHandL].translation;
    hr = s->pose[boneHandR].translation;
    if (Vector3Distance(hr, s->cradleCenter) > 0.21f) return 0;
    if (Vector3Distance(hl, s->cradleCenter) < 0.30f || hl.x <= chest.x + 0.24f) return 0;

    /* 3. Unshielded sprint with opponent tackling on carrier's right (-X): left hand holds ball, right arm fends. */
    game.players[0][9].shielding = 0;
    game.players[1][9].x = game.players[0][9].x - 0.90f;
    game.players[1][9].z = game.players[0][9].z + 0.15f;
    game.players[1][9].action = GAME_ACT_TACKLE;
    memset(s, 0, sizeof *s);
    s->speed = 6.5f; s->yawInit = 1; s->bodyYaw = s->faceYaw = 0.0f;
    memcpy(s->pose, ANIM_POSES(*a)[0], model.boneCount * sizeof(Transform));
    cradleBall(s, C_RUN_BALL);
    if (!s->cradleValid) return 0;
    hl = s->pose[boneHandL].translation;
    hr = s->pose[boneHandR].translation;
    if (Vector3Distance(hl, s->cradleCenter) > 0.21f) return 0;
    if (Vector3Distance(hr, s->cradleCenter) < 0.30f || hr.x >= chest.x - 0.24f) return 0;

    printf("fend_off_carry sprint_two_hand=1 shield_fend_left=1 tackle_fend_right=1\n");
    return 1;
}

static int validate_phase1_kick_solo_handpass(void)
{
    AnimState *s = &as[9];
    GamePlayer *p = &game.players[0][9];
    ModelAnimation *a = animFor(C_RUN_BALL);
    Vector3 chest, baseBall, soloBall;
    if (!a || boneHandL < 0 || boneHandR < 0 || boneFootL < 0 || boneFootR < 0 || boneSpine < 0) return 0;

    /* 1. Kick & free-kick windows must keep pre-contact windup and follow-through. */
    if (useMeshy && clipIdx[C_MZ_0] >= 0) {
        if (ACTION_CLIPS[GAME_ACT_KICK].start >= actionContactClip[GAME_ACT_KICK] - 0.10f) return 0;
        if (ACTION_CLIPS[GAME_ACT_KICK].end <= actionContactClip[GAME_ACT_KICK] + 0.15f) return 0;
        if (ACTION_CLIPS[GAME_ACT_FREE_KICK].start >= actionContactClip[GAME_ACT_FREE_KICK] - 0.10f) return 0;
    }
    if (!kickReleaseAssist) return 0;

    /* 2. kickingFootForState switches dynamically on C_SOLO_LEFT vs C_SOLO. */
    memset(s, 0, sizeof *s);
    s->poseValid = 1;
    s->poseClip = C_SOLO_LEFT;
    if (kickingFootForState(p, s) != boneFootL) return 0;
    s->poseClip = C_SOLO;
    if (kickingFootForState(p, s) != boneFootR) return 0;

    /* 3. GAME_ACT_SOLO drop in cradleBallWithSprintOffset lowers ball even with sprint offset. */
    game_init(&game);
    game.ball_team = 0; game.ball_player = 9;
    p->x = 60.0f; p->z = 42.0f; p->facing_x = 0.0f; p->facing_z = 1.0f;
    p->action = GAME_ACT_NONE;
    memset(s, 0, sizeof *s);
    s->speed = 6.2f; s->yawInit = 1; s->poseValid = 1;
    memcpy(s->pose, ANIM_POSES(*a)[0], model.boneCount * sizeof(Transform));
    cradleBallWithSprintOffset(s, C_RUN_BALL, (Vector3){-0.05f, 0.0f, -0.05f});
    if (!s->cradleValid) return 0;
    baseBall = s->cradleCenter;
    p->action = GAME_ACT_SOLO;
    p->action_time = game_action_duration(GAME_ACT_SOLO) * 0.25f;
    memcpy(s->pose, ANIM_POSES(*a)[0], model.boneCount * sizeof(Transform));
    cradleBallWithSprintOffset(s, C_RUN_BALL, (Vector3){-0.05f, 0.0f, -0.05f});
    if (!s->cradleValid) return 0;
    soloBall = s->cradleCenter;
    if (soloBall.y >= baseBall.y - 0.10f) return 0;

    /* 4. Drop-punt ball moves downward from guiding hand to kicking foot before contact. */
    p->action = GAME_ACT_KICK;
    p->action_time = 0.05f;
    s->poseClip = ACTION_CLIPS[GAME_ACT_KICK].clip;
    memcpy(s->pose, ANIM_POSES(*animFor(ACTION_CLIPS[GAME_ACT_KICK].clip))[0], model.boneCount * sizeof(Transform));
    Vector3 earlyKick = carriedBall(0, 9);
    p->action_time = game_action_contact(GAME_ACT_KICK) - 0.01f;
    Vector3 lateKick = carriedBall(0, 9);
    if (lateKick.y >= earlyKick.y - 0.20f) return 0;

    /* 5. Handpass finger clearance guard prevents deep ball penetration. */
    p->action = GAME_ACT_HANDPASS;
    p->action_released = 0;
    p->action_time = game_action_contact(GAME_ACT_HANDPASS) * 0.5f;
    memcpy(s->pose, ANIM_POSES(*animFor(C_HAND_PASS))[0], model.boneCount * sizeof(Transform));
    chest = handpassBallLocal(s);
    s->pose[22].translation = Vector3Add(chest, (Vector3){ 0.145f, 0.0f, 0.0f });
    s->pose[32].translation = Vector3Add(chest, (Vector3){ 0.045f, 0.02f, 0.02f });
    s->pose[42].translation = Vector3Add(chest, (Vector3){ 0.015f, 0.03f, 0.04f });
    clearHandpassFingers(s);
    float clearedDist = fminf(gripSegmentDistance(chest, s->pose[22].translation, s->pose[32].translation),
                              gripSegmentDistance(chest, s->pose[32].translation, s->pose[42].translation));
    if (clearedDist < BALL_R) return 0;

    printf("phase1_kick_solo_handpass windup=1 solo_drop=1 drop_punt=1 handpass_clear=%.3f\n", clearedDist);
    return 1;
}

/* Struck, not pushed: one hand holds the ball still, the other goes back past the hip and through it. */
static int validate_handpass_strike(void)
{
    float contact = game_action_contact(GAME_ACT_HANDPASS), length = game_action_duration(GAME_ACT_HANDPASS), step = contact / 24.0f;
    for (int left = 0; left < 2; left++) {
        AnimState *s = &as[9];
        GamePlayer *p = &game.players[0][9];
        int strike = left ? boneHandL : boneHandR, hold = left ? boneHandR : boneHandL;
        float furthest_back = 9.0f, hold_moves = 0.0f, gap = 9.0f, speed = 0.0f;
        Vector3 rest = { 0 }, last = { 0 };
        game_init(&game); game.ball_team = 0; game.ball_player = 9;
        p->action = GAME_ACT_HANDPASS; p->action_released = 0;
        p->release_dx = left ? -0.7f : 0.7f; p->release_dz = 0.7f;
        memset(s, 0, sizeof *s);
        for (int k = 0; k * step < length; k++) {
            float t = (float)k * step;
            Vector3 wrist, other, ball;
            p->action_time = t;
            sampleClip(C_HAND_PASS, fminf(0.15f + t, 1.05f), s->pose);
            strikeHandpass(s);
            for (int b = 0; b < model.boneCount; b++) if (!finite3(s->pose[b].translation)) return 0;
            wrist = s->pose[strike].translation; other = s->pose[hold].translation; ball = handpassBallLocal(s);
            if (k <= 24) {
                furthest_back = fminf(furthest_back, wrist.z - s->pose[bonePelvis].translation.z);
                gap = Vector3Distance(wrist, ball);
                if (t > contact * 0.6f) {
                    Vector3 on = Vector3Subtract(other, ball);
                    if (rest.y != 0.0f) hold_moves = fmaxf(hold_moves, Vector3Distance(on, rest));
                    rest = on;
                    speed = Vector3Distance(wrist, last) / step;
                }
            }
            last = wrist;
        }
        printf("handpass_strike hand=%s back_m=%.2f gap_at_contact_m=%.3f speed=%.1f holding_hand_moves_m=%.3f\n",
               left ? "left" : "right", furthest_back, gap, speed, hold_moves);
        if (s->passLeft != left || furthest_back > -0.05f || gap < BALL_R || gap > BALL_R + 0.13f || speed < 3.0f || hold_moves > 0.02f) return 0;
    }
    return 1;
}

/* Dropped from the hand on the kicking side, falling all the way, and struck out in front of him by a pointed boot. */
static int validate_kick_strike(void)
{
    float contact = game_action_contact(GAME_ACT_KICK);
    for (int left = 0; left < 2; left++) {
        AnimState *s = &as[9];
        GamePlayer *p = &game.players[0][9];
        const KickTake *k = &KICK_CLIPS[KICK_SHOT];
        int clip = left ? k->left : k->clip, foot = left ? boneFootL : boneFootR, toe = left ? boneToeL : boneToeR;
        int drops = left ? boneHandL : boneHandR, other = left ? boneHandR : boneHandL;
        float held = 0.0f, last = 9.0f, side = left ? 1.0f : -1.0f, high = 0.0f, top = 0.0f;
        Vector3 hips = { 0 }, at = { 0 }, boot = { 0 }, point = { 0 }, wide = { 0 };
        if (clipIdx[clip] < 0) continue;
        game_init(&game); game.ball_team = 0; game.ball_player = 9;
        p->action = GAME_ACT_KICK; p->release_dx = 0.0f; p->release_dz = 1.0f; p->release_speed = 25.0f; p->release_lift = 7.0f;
        memset(s, 0, sizeof *s);
        for (int i = 0; i <= 72; i++) {
            float t = contact * (float)i / 48.0f;
            p->action_time = t;
            sampleClip(clip, k->contact + (t - contact), s->pose);
            strikeFromHands(s, clip, contact / 48.0f);
            strikeBall(s, clip);
            for (int b = 0; b < model.boneCount; b++) if (!finite3(s->pose[b].translation)) return 0;
            if (t - contact < STRIKE_DROP && i > 11) held = fmaxf(held, Vector3Distance(s->kickBall, s->pose[drops].translation));
            if (t - contact > STRIKE_DROP + 0.01f && i <= 46) { if (s->kickBall.y > last + 0.002f) { printf("kick_strike ball rises at %d: %.3f to %.3f\n", i, last, s->kickBall.y); return 0; } last = s->kickBall.y; }
            top = fmaxf(top, s->pose[foot].translation.y);
            if (i == 48) { hips = s->pose[bonePelvis].translation; at = s->kickBall; boot = s->pose[foot].translation; point = s->pose[toe].translation; wide = s->pose[other].translation; high = at.y; }
        }
        printf("kick_strike foot=%s held_m=%.3f ball_ahead_m=%.2f ball_high_m=%.2f ball_to_ankle_m=%.2f toe_down_m=%.2f arm_out_m=%.2f follow_m=%.2f\n", left ? "left" : "right",
               held, at.z - hips.z, high, Vector3Distance(at, boot), boot.y - point.y, -side * (wide.x - hips.x), top);
        if (held < 0.05f || held > 0.24f || at.z - hips.z < 0.40f || high < 0.25f || high > 0.75f || Vector3Distance(at, boot) > 0.24f ||
            boot.y - point.y < 0.05f || -side * (wide.x - hips.x) < 0.45f || top < 0.9f) return 0;
    }
    return 1;
}

/* Off the grass and off the tee: he runs on to a ball that stays put, plants beside it, leans away and meets it. */
static int validate_ground_strike(void)
{
    float contact = game_action_contact(GAME_ACT_KICKOUT), dt = contact / 62.0f, high[2] = { 0, 0 };
    if (!useMeshy || !haveModel || clipIdx[C_MZ_HOOK_KICK] < 0) return 1;
    for (int team = 0; team < 2; team++) {
        AnimState *s = &as[team * GAME_TEAM_SIZE];
        GamePlayer *p = &game.players[team][0];
        const KickTake *k = &KICK_CLIPS[KICK_HOOK];
        float back = 0.0f, gap = 9.0f, beside = 9.0f, slide = 0.0f, arm = 0.0f, lean = 0.0f, bend = 9.0f, poke = 0.0f, least = 9.0f, most = 0.0f, firm = 0.0f, was = 0.0f;
        Vector3 planted = { 0 };
        game_init(&game);
        game.restart_pending = 1; game.restart_type = GAME_RESTART_KICKOUT; game.ball_team = team; game.ball_player = 0;
        p->x = team ? 125.0f : 15.0f; p->z = HW; p->action = GAME_ACT_NONE; p->release_dx = p->release_dz = 0.0f;
        memset(s, 0, sizeof *s);
        s->bodyYaw = team ? -PI / 2 : PI / 2;
        for (int i = 0; i < 90; i++) freeStance(s, team, 0, 1.0f / 30.0f);
        back = hypotf(s->freeX, s->freeZ);
        if (s->freeZ * (team ? 1.0f : -1.0f) < 0.6f) { printf("ground_strike: a right-footed man comes from the left of the ball\n"); return 0; }
        p->action = GAME_ACT_KICKOUT; p->release_dx = team ? -1.0f : 1.0f;
        for (int i = 0; i <= 90; i++) {
            float t = dt * (float)i, on = t - contact;
            Vector3 foot, other, at = { 0 }, head, hips;
            p->action_time = t;
            freeStance(s, team, 0, dt);
            sampleClip(k->clip, fmaxf(k->contact + on, 0.0f), s->pose);
            strikeFromHands(s, k->clip, dt);
            for (int b = 0; b < model.boneCount; b++) if (!finite3(s->pose[b].translation)) return 0;
            at = Vector3RotateByAxisAngle((Vector3){ -s->freeX, 0, -s->freeZ }, (Vector3){ 0, 1, 0 }, -s->bodyYaw);     /* the ball, as he sees it */
            foot = s->pose[boneFootR].translation; other = s->pose[boneFootL].translation;
            head = s->pose[boneHead].translation; hips = s->pose[bonePelvis].translation;
            arm = fmaxf(arm, s->pose[boneHandL].translation.y - head.y);
            high[team] = fmaxf(high[team], foot.y);
            if (on > 0.05f && on < 0.40f) {     /* the knee is above a line from hip to ankle: it never folds the wrong way */
                Vector3 hip = s->pose[boneThighR].translation, knee = s->pose[boneCalfR].translation;
                float u = Vector3Distance(hip, knee) / (Vector3Distance(hip, knee) + Vector3Distance(knee, foot));
                Vector3 line = Vector3Lerp(hip, foot, u), front = Vector3CrossProduct(Vector3Normalize(Vector3Subtract(foot, hip)), (Vector3){ 1, 0, 0 });
                bend = fminf(bend, Vector3DotProduct(Vector3Subtract(knee, line), front));
            }
            if (on > -0.26f && on < 0.38f) {    /* the ankle: loose before and after, firm on the ball */
                Vector3 shin = Vector3Normalize(Vector3Subtract(foot, s->pose[boneCalfR].translation)), sole = Vector3Normalize(Vector3Subtract(s->pose[boneToeR].translation, foot));
                float bent = acosf(Clamp(Vector3DotProduct(shin, sole), -1.0f, 1.0f));
                if (on > 0.0f) { least = fminf(least, bent); most = fmaxf(most, bent); }
                if (fabsf(on) < 0.012f) firm = fmaxf(firm, fabsf(bent - was));
                was = bent;
            }
            if (i > 20 && on < 0.35f) {         /* and the head sits over the shoulders */
                Vector3 mid = Vector3Lerp(s->pose[boneArmUL].translation, s->pose[boneArmUR].translation, 0.5f);
                poke = fmaxf(poke, (head.z - mid.z) - 0.55f * fmaxf(mid.z - hips.z, 0.0f));
            }
            if (i == 62) {
                gap = hypotf(foot.x - at.x, foot.z - at.z);
                beside = hypotf(other.x - at.x, other.z - at.z);
                lean = head.x - hips.x;
            }
            if (i >= 56 && i <= 72) {
                Vector3 w = Vector3Subtract(other, at);
                w.y = 0;
                if (i > 56) slide = fmaxf(slide, Vector3Distance(w, planted));
                else planted = w;
            }
        }
        printf("ground_strike %s back_m=%.2f boot_to_ball_m=%.2f standing_foot_to_ball_m=%.2f slide_m=%.3f arm_over_head_m=%.2f lean_m=%.2f follow_m=%.2f knee_m=%.3f head_forward_m=%.2f ankle_swings_deg=%.0f at_the_ball_deg_a_frame=%.1f\n",
               keeperTee(team, 0) ? "tee" : "grass", back, gap, beside, slide, arm, lean, high[team], bend, poke, (most - least) * RAD2DEG, firm * RAD2DEG);
        if (back < 2.0f || gap > 0.28f || beside < 0.18f || beside > 0.42f || slide > 0.05f || arm < -0.05f || lean < 0.12f || bend < 0.0f || poke > 0.16f || most - least < 0.5f || firm > 0.12f) return 0;
    }
    for (int a = 0; a < GAME_TEAM_SIZE; a++) for (int b = a + 1; b < GAME_TEAM_SIZE; b++) {     /* no two kick it alike */
        KickStyle x = kickStyle(0, a), y = kickStyle(0, b);
        float apart = fabsf(x.high - y.high) + fabsf(x.back - y.back) + fabsf(x.across - y.across) + fabsf(x.lean - y.lean) + fabsf(x.arm - y.arm) + fabsf(x.loose - y.loose);
        if (apart < 0.8f || fabsf(x.high) > 1.0f || fabsf(x.loose) > 1.0f) { printf("kick_style %d and %d are %.2f apart\n", a, b, apart); return 0; }
    }
    return high[0] > high[1] + 0.15f;       /* right through it off the tee */
}

/* A free at the posts, off either foot, from the hands and off the grass: back to his mark on the right side of the
 * ball, a low run in, the arm out, the leg through; and off the grass he folds down over it. No hand or foot jumps. */
static int validate_free_strike(void)
{
    static const struct { int idx, left, ground; } men[] = { { 10, 0, 0 }, { 11, 1, 0 }, { 2, 0, 1 }, { 7, 1, 1 } };
    const float dt = 1.0f / 60.0f, contact = game_action_contact(GAME_ACT_FREE_KICK);
    if (!useMeshy || !haveModel || clipIdx[C_MZ_HOOK_KICK] < 0) return 1;
    if (clipIdx[C_LEFT_KICK_0] < 0) buildLeftKicks();
    for (int m = 0; m < 4; m++) {
        int idx = men[m].idx;
        AnimState *s = &as[idx];
        GamePlayer *p = &game.players[0][idx];
        float side = men[m].left ? 1.0f : -1.0f, run_side = 0.0f, bent = 0.0f, tall = 9.0f, fold = 0.0f, quick = 0.0f, low = 9.0f, leg = 0.0f, back = 0.0f, wait;
        Vector3 was[2] = { { 0 } };
        game_init(&game);
        game.tactical_ai = 1; game.human_team[0] = game.human_team[1] = 0;
        if (freeLeftFoot(idx) != men[m].left) return 0;
        game.restart_pending = 1; game.restart_type = GAME_RESTART_FREE; game.ball_team = 0; game.ball_player = idx;
        p->x = 108.0f; p->z = HW; p->facing_x = 1.0f; p->facing_z = 0.0f; p->action = GAME_ACT_NONE; p->release_dx = p->release_dz = 0.0f;
        game.ball.x = p->x; game.ball.z = p->z; game.ball.in_flight = 0; game.throw_in_active = 0;
        memset(s, 0, sizeof *s);
        s->bodyYaw = s->faceYaw = PI / 2; s->yawInit = 1; s->blend = 1.0f; s->clip = s->prevClip = C_IDLE; s->lastX = p->x; s->lastZ = p->z;
        wait = game_free_wait(&game);
        for (int i = -120; ; i++) {
            float on = fmaxf((float)i * dt, 0.0f), now = on - wait - contact, t, w, px, pz;
            int clip;
            Vector3 hips, chest, hand[2];
            if (now > 0.45f) break;
            game.restart_time = fminf(on, wait);
            if (now >= -contact) {
                p->action = GAME_ACT_FREE_KICK; p->action_time = now + contact; p->action_released = now >= 0.0f;
                p->release_dx = 1.0f; p->release_dz = 0.0f; p->release_speed = 26.0f; p->release_lift = 9.0f;
                if (now >= 0.0f) { game.restart_pending = 0; game.ball_team = game.ball_player = -1; }
            }
            freeStance(s, 0, idx, dt);
            px = p->x + s->freeX; pz = p->z + s->freeZ;
            s->prevSpeed = s->speed; s->speed = Lerp(s->speed, hypotf(px - s->lastX, pz - s->lastZ) / dt, 0.35f);
            s->bodyYaw += Clamp(wrapAngle(freeYaw(0, idx) - s->bodyYaw), -7.5f * dt, 7.5f * dt);
            s->lastX = px; s->lastZ = pz;
            advanceGait(s, p, dt);
            desiredClip(0, idx, p, s, dt, &clip, &t);
            w = updatePoseBlend(s, clip, t, dt);
            sampleBlendedPose(s, clip, t, w);
            runGait(s, clip); shapeKick(s); balanceTorso(s, clip); shapeRunningTorso(s, clip, dt);
            cradleBall(s, clip); strikeFromHands(s, clip, dt); plantKickingBase(s, clip); strikeBall(s, clip);
            s->poseValid = 1; s->poseClip = clip;
            if (!!s->groundOn != men[m].ground) { printf("free_strike %d: off the grass or from the hands? at %.2f\n", idx, now); return 0; }
            for (int b = 0; b < model.boneCount; b++) if (!finite3(s->pose[b].translation)) return 0;
            hips = s->pose[bonePelvis].translation;
            chest = Vector3Lerp(s->pose[boneArmUL].translation, s->pose[boneArmUR].translation, 0.5f);
            hand[0] = s->pose[boneHandL].translation; hand[1] = s->pose[boneHandR].translation;
            if (now > -1.6f) for (int h = 0; h < 2; h++) quick = fmaxf(quick, Vector3Distance(hand[h], was[h]));
            was[0] = hand[0]; was[1] = hand[1];
            if (now < -1.7f) { back = hypotf(s->freeX, s->freeZ); run_side = s->freeZ * side; }     /* he faces +x: his right is +z */
            if (now > -1.2f && now < -0.6f) { bent = fmaxf(bent, atan2f(chest.z - hips.z, chest.y - hips.y)); if (!men[m].ground) low = fminf(low, s->kickBall.y - hips.y); }
            if (fabsf(now) < 0.05f) tall = fminf(tall, fabsf(atan2f(chest.z - hips.z, chest.y - hips.y)));
            if (now > 0.10f && now < 0.35f) fold = fmaxf(fold, atan2f(chest.z - hips.z, chest.y - hips.y));
            if (now > 0.0f) leg = fmaxf(leg, s->pose[men[m].left ? boneFootL : boneFootR].translation.y);
        }
        printf("free_strike %s foot %s back_m=%.2f side_m=%.2f run_bent_deg=%.0f at_the_ball_deg=%.0f after_deg=%.0f leg_m=%.2f ball_over_hips_m=%.2f hand_step_m=%.3f\n",
               men[m].left ? "left" : "right", men[m].ground ? "grass" : "hands", back, run_side, bent * RAD2DEG, tall * RAD2DEG, fold * RAD2DEG, leg, men[m].ground ? 0.0f : low, quick);
        if (back < 3.0f || run_side < 0.6f || bent < 0.35f || tall > 0.22f || quick > 0.32f) return 0;
        if (men[m].ground ? fold < 0.35f || leg > 0.95f : leg < 0.95f || low > 0.05f) return 0;
    }
    return 1;
}

/* Shots all over the goal, off the real flight: he is moving before the ball reaches him, goes the way it is going,
 * and his hands are on it when it does. Nothing jumps from one frame to the next. */
static int validate_keeper_saves(void)
{
    static const float at[][2] = { { 0.2f, 1.3f }, { -0.3f, 0.35f }, { 0.4f, 2.3f }, { -0.7f, 1.6f }, { 2.6f, 0.4f }, { -2.7f, 0.5f }, { 2.6f, 1.8f }, { -2.6f, 1.9f } };
    const float dt = 1.0f / 60.0f;
    int kinds[6] = { 0 };
    if (!useMeshy || !haveModel || clipIdx[C_DIVE_HIGH] < 0 || clipIdx[C_DIVE_SAVE] < 0) return 1;
    if (clipIdx[C_SAVE_OTHER] < 0) buildLeftKicks();
    for (int team = 0; team < 2; team++) for (int n = 0; n < 8; n++) {
        AnimState *s = &as[team * GAME_TEAM_SIZE];
        GamePlayer *p;
        float dir = team ? 1.0f : -1.0f, speed = n < 3 ? 16.0f : 24.0f, far = 20.0f, reach = 9.0f, early = 0.0f, quick = 0.0f, foot = 0.0f, low = 9.0f, t = far / speed, held = 9.0f;
        Vector3 was[4] = { { 0 } };
        int kind = 0, right_way = 0, frames = 0;
        float bend = 0.0f, over = 1.0f;     /* over: the top hand above the other as he meets it */
        game_init(&game);
        game.wind_enabled = 0;
        p = &game.players[team][0];
        p->x = team ? GAME_PITCH_LENGTH - 1.6f : 1.6f; p->z = HW; p->action = GAME_ACT_NONE; p->jump_time = 0.0f;
        game.throw_in_active = 0; game.restart_pending = 0; game.ball_team = game.ball_player = -1;
        game.ball.x = p->x - dir * far; game.ball.z = HW; game.ball.height = 0.3f; game.ball.in_flight = 1; game.ball.curve = 0.0f;
        game.ball.velocity_x = dir * speed; game.ball.velocity_z = at[n][0] / t;
        for (int k = 0; k < 40; k++) {      /* struck to come down where asked, drag and all */
            float when, z, high;
            game.ball.velocity_y = 0.5f + 0.25f * (float)k;
            if (game_shot_at_keeper(&game, team, &when, &z, &high) && high >= at[n][1]) break;
        }
        memset(s, 0, sizeof *s);
        s->bodyYaw = s->faceYaw = team ? -PI / 2 : PI / 2; s->yawInit = 1; s->blend = 1.0f; s->clip = s->prevClip = C_IDLE; s->lastX = p->x; s->lastZ = p->z;
        s->setOn = 1.0f;
        for (int i = 0; i < 260; i++) {
            float when = 9.0f, z = 0.0f, high = 0.0f, u, w, sink;
            int clip, coming = game_shot_at_keeper(&game, team, &when, &z, &high);
            if (coming && when <= dt && game.ball_team < 0 && p->action == GAME_ACT_NONE) {     /* the rules: held if it is near and slow, turned away if not */
                p->action = GAME_ACT_DIVE; p->action_time = 0.0f;
                if (n < 3) { game.ball_team = team; game.ball_player = 0; game.ball.in_flight = 0; }
                else { game.ball.velocity_x = -dir * 5.0f; game.ball.x = p->x - dir * 0.65f; }
            } else if (p->action == GAME_ACT_DIVE) { p->action_time += dt; if (p->action_time > 1.2f) p->action = GAME_ACT_NONE; }
            if (game.ball.in_flight) {
                SportsBallState b;
                memset(&b, 0, sizeof b);
                b.x = game.ball.x; b.y = game.ball.height; b.z = game.ball.z; b.vx = game.ball.velocity_x; b.vy = game.ball.velocity_y; b.vz = game.ball.velocity_z; b.in_flight = 1;
                sports_ball_step(&b, game_ball_params(), SPORTS_BALL_SURFACE_GRASS, dt, 0.5f);
                game.ball.x = b.x; game.ball.height = b.y; game.ball.z = b.z; game.ball.velocity_x = b.vx; game.ball.velocity_y = b.vy; game.ball.velocity_z = b.vz;
            }
            freeStance(s, team, 0, dt);
            keeperGoes(s, team, 0, dt);
            s->speed = 0.0f;
            desiredClip(team, 0, p, s, dt, &clip, &u);
            if (p->action == GAME_ACT_DIVE && !s->saveOn) { printf("keeper_saves %d: the old dive shows at %.2f\n", n, p->action_time); return 0; }
            w = updatePoseBlend(s, clip, u, dt);
            sampleBlendedPose(s, clip, u, w);
            cradleBall(s, clip); keeperSet(s, dt); keeperSave(s);
            s->poseValid = 1; s->poseClip = clip;
            for (int b = 0; b < model.boneCount; b++) if (!finite3(s->pose[b].translation)) return 0;
            sink = fminf(s->pose[boneFootL].translation.y, s->pose[boneFootR].translation.y);
            {
                Vector3 now[4] = { s->pose[boneHandL].translation, s->pose[boneHandR].translation, s->pose[bonePelvis].translation, s->pose[boneHead].translation };
                for (int k = 0; k < 4; k++) {
                    now[k] = Vector3RotateByAxisAngle(now[k], (Vector3){ 0, 1, 0 }, s->bodyYaw); now[k].x += s->freeX; now[k].z += s->freeZ;
                    if (frames > 1) { float d = Vector3Distance(now[k], was[k]); if (k < 2) quick = fmaxf(quick, d); else foot = fmaxf(foot, d); }
                    was[k] = now[k];
                }
            }
            frames++;
            if (!s->saveOn) { if (kind) break; continue; }
            if (!kind) { kind = s->saveOn; early = -s->saveT; right_way = s->saveSide * saveAcross(s->bodyYaw, at[n][0]) >= 0.0f; }
            low = fminf(low, sink);
            if (fabsf(s->saveT) < 0.6f * dt) {
                Vector3 ball = Vector3RotateByAxisAngle((Vector3){ -s->freeX, 0, s->saveZ - p->z - s->freeZ }, (Vector3){ 0, 1, 0 }, -s->bodyYaw);
                ball.y = s->saveHigh;
                reach = fmaxf(Vector3Distance(ball, s->pose[boneHandL].translation), Vector3Distance(ball, s->pose[boneHandR].translation));
                if (saveDives(s)) over = (s->pose[boneHandR].translation.y - s->pose[boneHandL].translation.y) * (float)s->saveSide;
                for (int h = 0; h < 2; h++) {
                    Vector3 up = s->pose[h ? boneArmUR : boneArmUL].translation, el = s->pose[h ? boneArmLR : boneArmLL].translation, wr = s->pose[h ? boneHandR : boneHandL].translation;
                    bend = fmaxf(bend, 180.0f - RAD2DEG * Vector3Angle(Vector3Subtract(up, el), Vector3Subtract(wr, el)));
                }
            }
            if (s->saveGot && s->saveT > 0.7f && s->saveT < 0.9f) held = Vector3Distance(s->saveBall, Vector3Lerp(s->pose[boneArmUL].translation, s->pose[boneArmUR].translation, 0.5f));
        }
        kinds[kind]++;
        printf("keeper_saves team=%d across_m=%.1f high_m=%.1f kind=%d early_s=%.2f hands_from_ball_m=%.2f elbow_bend_deg=%.0f top_hand_over_m=%.2f hand_step_m=%.2f body_step_m=%.2f\n", team, at[n][0], at[n][1], kind, early, reach, bend, saveDives(&(AnimState){ .saveOn = kind }) ? over : 0.0f, quick, foot);
        if (over < 0.04f || !kind || !right_way || early < 0.35f || reach > (kind >= SAVE_DIVE_LOW ? 0.24f : 0.26f) || (kind >= SAVE_DIVE_LOW && bend > 50.0f) || quick > 0.28f || foot > 0.22f || low < 0.0f || (n < 3 && held > 0.55f)) return 0;
    }
    return kinds[SAVE_STAND] && kinds[SAVE_HIGH] && kinds[SAVE_LOW] && kinds[SAVE_DIVE_LOW] && kinds[SAVE_DIVE_HIGH];
}

/* Blocks, from either side of the kick and near and far: both palms on the ball as it is struck, arms straight and side
 * by side, out in front of him, and his chest beside the line and not on it. */
static int validate_block(void)
{
    static const float at[][2] = { { 1.6f, 0.25f }, { 1.9f, -0.25f }, { 1.9f, 0.05f }, { 2.2f, 0.4f }, { 1.4f, -0.1f } };
    const float dt = 1.0f / 60.0f, contact = game_action_contact(GAME_ACT_KICK);
    if (!useMeshy || !haveModel) return 1;
    for (int team = 0; team < 2; team++) for (int n = 0; n < 5; n++) {
        AnimState *s = &as[(1 - team) * GAME_TEAM_SIZE + 5];
        GamePlayer *k, *d;
        float dir = team ? -1.0f : 1.0f, quick = 0.0f, far[2] = { 9, 9 }, bend = 0.0f, apart = 9.0f, beside = 0.0f, front = 0.0f;
        Vector3 was[2] = { { 0 } };
        int tries = 0, seen = 0;
        game_init(&game);
        game.tactical_ai = 1; game.human_team[0] = game.human_team[1] = 0;
        k = &game.players[team][10]; d = &game.players[1 - team][5];
        k->x = 70.0f; k->z = HW; k->release_dx = dir; k->release_dz = 0.0f; k->release_speed = 24.0f; k->release_lift = 7.0f; k->action = GAME_ACT_KICK;
        d->x = k->x + dir * at[n][0]; d->z = k->z + at[n][1]; d->facing_x = -dir; d->facing_z = 0.0f; d->action = GAME_ACT_NONE; d->jump_time = d->stumble_time = 0.0f;
        while (tries++ < 60 && !game_kick_is_blocked(&game, team, 10, 5)) k->release_speed += 0.1f;
        game.restart_pending = 0; game.ball_team = team; game.ball_player = 10;
        memset(s, 0, sizeof *s);
        s->bodyYaw = s->faceYaw = yawOf(-dir, 0.0f); s->yawInit = 1; s->blend = 1.0f; s->clip = s->prevClip = C_IDLE;
        for (int i = 0; (float)i * dt < contact + 0.10f; i++) {
            float now = (float)i * dt - contact, w;
            k->action_time = now + contact;
            freeStance(s, 1 - team, 5, dt);
            blockGoes(s, 1 - team, 5, dt);
            w = updatePoseBlend(s, C_IDLE, 0.4f, dt);
            sampleBlendedPose(s, C_IDLE, 0.4f, w);
            blockKick(s);
            for (int b = 0; b < model.boneCount; b++) if (!finite3(s->pose[b].translation)) return 0;
            for (int h = 0; h < 2; h++) {
                Vector3 hand = Vector3RotateByAxisAngle(s->pose[h ? boneHandR : boneHandL].translation, (Vector3){ 0, 1, 0 }, s->bodyYaw);
                hand.x += s->freeX; hand.z += s->freeZ;
                if (i > 1) quick = fmaxf(quick, Vector3Distance(hand, was[h]));
                was[h] = hand;
                if (fabsf(now) < 0.6f * dt) {
                    Vector3 up = s->pose[h ? boneArmUR : boneArmUL].translation, el = s->pose[h ? boneArmLR : boneArmLL].translation, wr = s->pose[h ? boneHandR : boneHandL].translation;
                    far[h] = Vector3Distance(Vector3Add(hand, W(d->x, 0, d->z)), s->blockAt);
                    bend = fmaxf(bend, 180.0f - RAD2DEG * Vector3Angle(Vector3Subtract(up, el), Vector3Subtract(wr, el)));
                }
            }
            if (fabsf(now) < 0.6f * dt) {
                Vector3 chest = Vector3Lerp(s->pose[boneArmUL].translation, s->pose[boneArmUR].translation, 0.5f);
                apart = Vector3Distance(was[0], was[1]);
                chest = Vector3RotateByAxisAngle(chest, (Vector3){ 0, 1, 0 }, s->bodyYaw);
                beside = fabsf(d->z + s->freeZ + chest.z - k->z);
                front = fabsf(s->blockAt.x - (d->x + s->freeX + chest.x - HL));
                seen = 1;
            }
        }
        printf("block team=%d ahead_m=%.1f wide_m=%.2f palms_from_ball_m=%.2f,%.2f elbow_bend_deg=%.0f hands_apart_m=%.2f chest_beside_m=%.2f ball_in_front_m=%.2f hand_step_m=%.2f\n",
               1 - team, at[n][0], at[n][1], far[0], far[1], bend, apart, beside, front, quick);
        if (!seen || fmaxf(far[0], far[1]) > 0.21f || bend > 30.0f || apart > 0.30f || beside < 0.15f || front < 0.40f || quick > 0.28f) return 0;
    }
    return 1;
}

/* A defender who throws himself across at a kick has both hands where the rules put the block as it is struck, and
 * the man holding him off has a palm on him. */
static int validate_stretch(void)
{
    static const float at[][2] = { { 0.2f, 2.4f }, { 2.2f, -1.6f }, { 1.4f, 2.45f }, { 0.8f, -2.15f },      /* full length */
                                   { 0.6f, 1.9f }, { 1.7f, 1.6f }, { -0.6f, 1.1f }, { 0.2f, 1.2f } };   /* a step across */
    const float dt = 1.0f / 60.0f, contact = game_action_contact(GAME_ACT_KICK);
    if (!useMeshy || !haveModel) return 1;
    for (int team = 0; team < 2; team++) for (int n = 0; n < 8; n++) {
        AnimState *s = &as[(1 - team) * GAME_TEAM_SIZE + 5];
        GamePlayer *k, *d;
        int step = -1;
        float sees = -1.0f, dir = team ? -1.0f : 1.0f, quick = 0.0f, foot = 0.0f, far = 9.0f, over = 0.0f, low = 1.0f;
        Vector3 was[4] = { { 0 } };
        game_init(&game);
        game_start_half(&game, 1);
        game.throw_in_active = 0; game.restart_pending = 0;
        game.tactical_ai = 1; game.human_team[0] = game.human_team[1] = 0;
        for (int t = 0; t < 2; t++) for (int i = 0; i < GAME_TEAM_SIZE; i++) game.players[t][i].x = 70.0f - dir * 40.0f;
        k = &game.players[team][10]; d = &game.players[1 - team][5];
        k->x = 70.0f + dir * 30.0f; k->z = HW; k->release_dx = dir; k->release_dz = 0.0f; k->release_speed = 24.0f; k->release_lift = 7.0f; k->release_curve = 0.0f;
        k->action = GAME_ACT_KICK; k->action_time = 0.0f; k->action_released = 0; k->vel_x = k->vel_z = 0.0f; k->release_event = GAME_EVENT_KICKED;
        d->x = k->x + dir * at[n][0]; d->z = k->z + dir * at[n][1]; d->facing_x = 0.0f; d->facing_z = at[n][1] > 0.0f ? -dir : dir; d->action = GAME_ACT_NONE; d->jump_time = d->stumble_time = 0.0f;
        game.ball_team = team; game.ball_player = 10;
        memset(as, 0, sizeof as);
        s->bodyYaw = s->faceYaw = s->drawFace = yawOf(d->facing_x, d->facing_z); s->yawInit = 1; s->blend = 1.0f; s->clip = s->prevClip = C_IDLE;
        for (int tries = 0; tries < 80; tries++) {      /* a kick he goes for, and gets */
            GameState probe = game;
            for (int i = 0; i < 4 && game_kick_stretcher(&probe, team, 10) < 0; i++) game_update_two(&probe, 0, 0, dt);
            if (game_kick_stretcher(&probe, team, 10) == 5 && game_stretch_gets_it(&probe, team, 10, 5)) break;
            k->release_speed += 0.1f;
        }
        for (int i = 0; i < 125; i++) {
            float w, t;
            int clip;
            if (k->action == GAME_ACT_KICK) k->vel_x = k->vel_z = 0.0f;
            game_update_two(&game, 0, 0, dt);
            if (d->action != GAME_ACT_DIVE && i > 6) break;
            if (step < 0 && d->action == GAME_ACT_DIVE) step = d->dive_step;
            keeperGoes(s, 1 - team, 5, dt);
            blockGoes(s, 1 - team, 5, dt);
            if (d->action == GAME_ACT_DIVE) { float err = wrapAngle((step ? yawOf(d->release_dx, d->release_dz) : s->saveFace) - s->bodyYaw); s->bodyYaw += Clamp(err, -11.0f * dt, 11.0f * dt); }
            clip = C_IDLE; t = 0.4f;
            if (s->saveOn) saveClip(s, &clip, &t);
            w = updatePoseBlend(s, clip, t, dt);
            sampleBlendedPose(s, clip, t, w);
            if (s->saveOn) keeperSave(s); else blockKick(s);
            for (int b = 0; b < model.boneCount; b++) if (!finite3(s->pose[b].translation)) return 0;
            for (int h = 0; h < 4; h++) {
                Vector3 now = Vector3RotateByAxisAngle(s->pose[h == 0 ? boneHandL : h == 1 ? boneHandR : h == 2 ? bonePelvis : boneHead].translation, (Vector3){ 0, 1, 0 }, s->bodyYaw);
                now.x += d->x + s->freeX; now.z += d->z + s->freeZ;
                if (i > 1) { float step = Vector3Distance(now, was[h]); if (h < 2) quick = fmaxf(quick, step); else foot = fmaxf(foot, step); }
                was[h] = now;
            }
            low = fminf(low, fminf(s->pose[boneFootL].translation.y, s->pose[boneFootR].translation.y));
            if (far > 8.0f && (step ? s->blockStep && s->blockT > 0.0f : s->saveOn && s->saveT >= 0.0f)) {
                Vector3 ball = { s->saveX, s->saveHigh, s->saveZ };
                if (step) ball = (Vector3){ s->blockAt.x + HL, s->blockAt.y, s->blockAt.z + HW };
                sees = (sinf(s->bodyYaw) * (ball.x - d->x - s->freeX) + cosf(s->bodyYaw) * (ball.z - d->z - s->freeZ)) / fmaxf(hypotf(ball.x - d->x - s->freeX, ball.z - d->z - s->freeZ), 0.01f);
                far = fmaxf(Vector3Distance(was[0], ball), Vector3Distance(was[1], ball));
                over = step ? 1.0f : (s->pose[boneHandR].translation.y - s->pose[boneHandL].translation.y) * (float)s->saveSide;
            }
        }
        printf("stretch team=%d full_length=%d ball_in_front=%.2f ahead_m=%.1f wide_m=%.1f hands_from_ball_m=%.2f top_hand_over_m=%.2f hand_step_m=%.2f body_step_m=%.2f contact=%.2f\n", 1 - team, !step, sees, at[n][0], at[n][1], far, over, quick, foot, contact);
        if (step != (n >= 4) || sees < (step ? 0.6f : 0.0f) || far > 0.26f || over < 0.04f || quick > 0.32f || foot > 0.24f || low < 0.0f) return 0;
    }
    return 1;
}

/* He starts a hand-pass or a kick from the way he was holding the ball: his hands do not jump. */
static int validate_strike_starts(void)
{
    static const int actions[2] = { GAME_ACT_HANDPASS, GAME_ACT_KICK };
    for (int k = 0; k < 2; k++) {
        AnimState *s = &as[9];
        GamePlayer *p = &game.players[0][9];
        int act = actions[k], clip = act == GAME_ACT_KICK ? KICK_CLIPS[KICK_SHOT].clip : C_HAND_PASS;
        Vector3 last[2] = { { 0, 0, 0 }, { 0, 0, 0 } };
        float worst = 0.0f;
        if (clipIdx[clip] < 0) continue;
        game_init(&game); game.ball_team = 0; game.ball_player = 9;
        p->release_dz = 1.0f; p->release_dx = 0.0f; p->release_speed = 25.0f;
        memset(s, 0, sizeof *s);
        for (int i = -5; i < 4; i++) {
            p->action = i < 0 ? GAME_ACT_NONE : act;
            p->action_time = i < 0 ? 0.0f : (float)i / 60.0f;
            sampleClip(i < 0 ? C_IDLE : clip, i < 0 ? 0.0f : 0.15f + p->action_time, s->pose);
            cradleBall(s, clip); strikeHandpass(s); strikeFromHands(s, clip, 1.0f / 60.0f);
            for (int h = 0; h < 2; h++) {
                Vector3 at = Vector3Subtract(s->pose[h ? boneHandR : boneHandL].translation, s->pose[bonePelvis].translation);
                if (i > -5) worst = fmaxf(worst, Vector3Distance(at, last[h]));
                last[h] = at;
            }
        }
        printf("strike_start action=%s hands_move_m=%.3f a frame at most\n", act == GAME_ACT_KICK ? "kick" : "handpass", worst);
        if (worst > 0.16f) return 0;
    }
    return 1;
}

static int validate_handpass_grip(void)
{
    AnimState *s = &as[9];
    ActionClip *ac = &ACTION_CLIPS[GAME_ACT_HANDPASS];
    float contact = game_action_contact(GAME_ACT_HANDPASS), minGap = 99.0f;
    int samples = 0;
    game_init(&game); game.ball_team = 0; game.ball_player = 9;
    game.players[0][9].action = GAME_ACT_HANDPASS;
    game.players[0][9].action_released = 0;
    for (float t = 0.0f; t <= contact + 1e-4f; t += 1.0f / 60.0f) {
        Vector3 ball, cball;
        memset(s, 0, sizeof *s);
        game.players[0][9].action_time = t;
        sampleClip(ac->clip, fminf(ac->start + t * ac->rate, ac->end), s->pose);
        clearHandpassFingers(s);
        s->poseValid = 1; s->yawInit = 1;
        ball = handpassBallLocal(s);
        cball = Vector3Subtract(carriedBall(0, 9), W(game.players[0][9].x, 0, game.players[0][9].z));
        if (Vector3Distance(ball, cball) > 1e-5f) return 0;
        for (int side = 0; side < 2; ++side) {
            static const int left[5] = {22,23,25,24,26}, right[5] = {27,28,30,29,31};
            const int *f = side ? right : left;
            int wrist = side ? boneHandR : boneHandL;
            if (!finite3(s->pose[wrist].translation) || Vector3Distance(s->pose[wrist].translation, ball) < BALL_R - 0.001f) return 0;
            for (int k = 0; k < 5; ++k) {
                int b = f[k];
                float d1 = gripSegmentDistance(ball, s->pose[b].translation, s->pose[b+10].translation);
                float d2 = gripSegmentDistance(ball, s->pose[b+10].translation, s->pose[b+20].translation);
                float g = fminf(d1, d2) - BALL_R;
                if (g < minGap) minGap = g;
                if (fminf(d1, d2) < BALL_R + ballClear + 0.011f) return 0;
            }
        }
        ++samples;
    }
    printf("handpass_grip samples=%d min_segment_gap_m=%.4f centre_consistent=1 (bone_proxy_only)\n", samples, minGap);
    return samples > 0;
}

static int validate_trajectory_match_ab(void)
{
    AnimState s = {0};
    float tOn = -1.0f, tOff = -1.0f;
    float zeroFoot[MM_DIMS] = {0}, slow[AM_DIMENSIONS], fast[AM_DIMENSIONS], q[AM_DIMENSIONS];
    MMDatabase abDb;
    int savedMode = trajectoryMatch;
    if (!motionReady || !motionDb.ready) return 0;
    s.clip = C_RUN_BALL;
    s.t = 0.2f;
    s.localVx = 0.3f; s.localVz = 4.8f;
    s.desiredVx = 0.5f; s.desiredVz = 6.5f;
    s.signedTurnRate = 0.4f;

    trajectoryMatch = 1;
    mm_set_trajectory_matching(&motionDb, 1);
    matchGaitTransition(&s, C_JOG, &tOn);

    trajectoryMatch = 0;
    mm_set_trajectory_matching(&motionDb, 0);
    matchGaitTransition(&s, C_JOG, &tOff);

    trajectoryMatch = savedMode;
    mm_set_trajectory_matching(&motionDb, trajectoryMatch);
    if (tOn < 0.0f || fabsf(tOn - tOff) > 1e-6f) return 0;

    mm_init(&abDb);
    if (!am_build_features(slow, zeroFoot, 0.0f, 1.5f, 0.0f, 0.0f, 1.5f, 0.0f, AM_NO_CONTACT) ||
        !am_build_features(fast, zeroFoot, 0.0f, 6.8f, 0.0f, 0.0f, 6.8f, 0.0f, AM_NO_CONTACT) ||
        !am_build_features(q, zeroFoot, 0.0f, 6.4f, 0.0f, 0.0f, 6.8f, 0.0f, AM_NO_CONTACT)) return 0;
    if (!mm_add_trajectory(&abDb, C_RUN, 0.1f, slow) ||
        !mm_add_trajectory(&abDb, C_RUN, 0.4f, fast) ||
        !mm_finalize(&abDb)) return 0;
    if (mm_search_trajectory(&abDb, C_RUN, q) != 1) return 0;
    mm_set_trajectory_matching(&abDb, 0);
    if (mm_search_trajectory(&abDb, C_RUN, q) != 0) return 0;

    {
        float rx[31], rz[31], ryaw[31], sx[31], sz[31], f1[AM_DIMENSIONS], f2[AM_DIMENSIONS];
        int authored = -1, k;
        MMDatabase clipDb;
        for (k = 0; k <= 30; ++k) {
            rx[k] = 0.0f; rz[k] = 1.5f * ((float)k / 30.0f); ryaw[k] = 0.0f;
            sx[k] = 0.0f; sz[k] = 6.8f * ((float)k / 30.0f);
        }
        if (!am_build_clip_features(f1, zeroFoot, rx, rz, ryaw, 31, 5, 30.0f, 1, AM_NO_CONTACT, &authored) || !authored) return 0;
        if (!am_build_clip_features(f2, zeroFoot, sx, sz, ryaw, 31, 10, 30.0f, 1, AM_NO_CONTACT, &authored) || !authored) return 0;
        mm_init(&clipDb);
        if (!mm_add_trajectory(&clipDb, C_RUN, 0.1f, f1) ||
            !mm_add_trajectory(&clipDb, C_RUN, 0.4f, f2) ||
            !mm_finalize(&clipDb)) return 0;
        if (mm_search_trajectory(&clipDb, C_RUN, q) != 1) return 0;
    }
    printf("trajectory_match_ab glb_inplace_parity=ok authored_traj_pick=1 opt_out_pick=0\n");
    return 1;
}

/* Check every baked row against the manifest-derived trajectory data. Clips
 * with no authored entry must keep the zero-trajectory fallback. This checks
 * wiring, not whether the authored data matches real motion or ball contact. */
static int validate_authored_trajectory_rows(void)
{
    int authoredRows = 0, inPlaceRows = 0, runRows = 0, runNonzero = 0;
    int sprintIdx = -1, cutIdx = -1;
    float sprintEarly[AM_DIMENSIONS] = {0}, cutLate[AM_DIMENSIONS] = {0};
    for (int i = 0; i < motionDb.count; ++i) {
        const AMRow *r = &motionDb.rows[i];
        float expected[AM_DIMENSIONS - MM_DIMS];
        int frame, n, authored, anyTraj = 0;
        ModelAnimation *animation;
        if (r->clip < 0 || r->clip >= C_COUNT || clipIdx[r->clip] < 0) return 0;
        animation = animFor(r->clip);
        n = ANIM_FRAMES(*animation) - 1;
        if (n < 3) return 0;
        frame = (int)lroundf(r->time * ANIM_FPS);
        authored = gaelic_fill_authored_trajectory(CLIP_NAMES[r->clip], (float)frame / n, expected);
        for (int d = 0; d < AM_DIMENSIONS - MM_DIMS; ++d) {
            if (!isfinite(r->feature[MM_DIMS + d]) || !isfinite(expected[d]) ||
                fabsf(r->feature[MM_DIMS + d] - expected[d]) > 1e-5f) return 0;
            if (d < 15 && fabsf(r->feature[MM_DIMS + d]) > 1e-5f) anyTraj = 1;
        }
        if (authored) ++authoredRows;
        else ++inPlaceRows;
        if (r->clip == C_RUN) { ++runRows; if (anyTraj) ++runNonzero; }
        if (r->clip == C_MZ_SPRINT && sprintIdx < 0) {
            sprintIdx = i;
            memcpy(sprintEarly, r->feature, sizeof sprintEarly);
        }
        if (r->clip == C_MZ_CHANGE_DIR && cutIdx < 0 && anyTraj) {
            cutIdx = i;
            memcpy(cutLate, r->feature, sizeof cutLate);
        }
    }
    if (!authoredRows || !inPlaceRows || !runRows || !runNonzero || sprintIdx < 0 || cutIdx < 0) return 0;
    if (mm_search_trajectory(&motionDb, C_MZ_SPRINT, sprintEarly) != sprintIdx) return 0;
    if (mm_search_trajectory(&motionDb, C_MZ_CHANGE_DIR, cutLate) < 0) return 0;
    printf("authored_traj_rows=%d in_place_rows=%d run_nonzero=%d metadata_parity=ok\n",
           authoredRows, inPlaceRows, runNonzero);
    return 1;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

/* Worst-case microbenchmark: all 30 players perform an action-entry search AND
 * a gait-entry search each iteration. It does not include game/renderer work. */
static int benchmark_search(void)
{
    enum { PLAYERS = 30, ITERATIONS = 1200 }; float feet[8], fallback[2][8], full[AM_DIMENSIONS]; int gaitHits = 0, selected = 0;
    static double samples[ITERATIONS];
    double ms, median, p95, overhead;
    if (!motionFeatures(C_RUN_BALL, 5, feet) ||
        !am_build_features(full, feet, 0.0f, 5.5f, 0.1f, 0.0f, 6.5f, 0.0f, AM_NO_CONTACT) ||
        !motionFeatures(actionMeta[GAME_ACT_SOLO].clip, (int)(actionMeta[GAME_ACT_SOLO].start*ANIM_FPS), fallback[0]) ||
        !motionFeatures(actionMeta[GAME_ACT_HANDPASS].clip, (int)(actionMeta[GAME_ACT_HANDPASS].start*ANIM_FPS), fallback[1])) return 0;
    /* clock() is not free. Measure a pair of calls and subtract it, so the mean
     * stays comparable with the single-elapsed measurement this probe used before. */
    {
        clock_t t0 = clock();
        for (int i = 0; i < 200; ++i) { clock(); clock(); }
        overhead = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC / 200.0;
    }
    for (int step = 0; step < ITERATIONS; ++step) {
        clock_t start = clock();
        for (int i = 0; i < PLAYERS; ++i) {
            int kind = i & 1, action = kind ? GAME_ACT_HANDPASS : GAME_ACT_SOLO; GAActionState state;
            selected += ga_action_begin(&state, &actionDb, &actionMeta[action], 0, game_action_contact(action), feet, fallback[kind]);
            gaitHits += mm_search_trajectory(&motionDb, C_JOG, full) >= 0;
        }
        samples[step] = (double)(clock() - start) * 1000.0 / CLOCKS_PER_SEC - overhead;
        if (samples[step] < 0.0) samples[step] = 0.0;
    }
    qsort(samples, ITERATIONS, sizeof samples[0], cmp_double);
    median = samples[ITERATIONS / 2];
    p95 = samples[(int)ceil(0.95 * ITERATIONS) - 1];
    ms = 0.0;
    for (int i = 0; i < ITERATIONS; ++i) ms += samples[i];
    printf("synthetic_search=30_gait_plus_30_guarded_action iterations=%d ms_per_iteration=%.4f "
           "median_ms=%.4f p95_ms=%.4f gait_hits=%d action_selected=%d\n",
           ITERATIONS, ms / ITERATIONS, median, p95, gaitHits, selected);
    return gaitHits == ITERATIONS * PLAYERS && selected > 0;
}

static int validate_jog_playback(void)
{
    ModelAnimation *a = animFor(C_JOG); int n = ANIM_FRAMES(*a)-1;
    Transform *sample = malloc(sizeof(Transform) * (size_t)model.boneCount);
    float feature[MM_DIMS]; int ok = sample != NULL;
    if (!ok || n < 8) { free(sample); return 0; }
    for (int f = 0; f < n && ok; ++f) {
        int source = reverseJog ? (n-f)%n : f;
        sampleClip(C_JOG, f/ANIM_FPS, sample);
        if (!motionFeatures(C_JOG, f, feature) ||
            fabsf(sample[boneFootL].translation.z - ANIM_POSES(*a)[source][boneFootL].translation.z) > .001f ||
            fabsf(feature[1] - sample[boneFootL].translation.z) > .001f) ok = 0;
    }
    free(sample);
    printf("jog_playback_feature_alignment=%s\n", ok ? "ok" : "failed");
    return ok;
}

/* Check the refactored raylib 5.5 blend against its original per-bone
 * interpolation formula, including both the blend and fully-current paths. */
static int validate_pose_blend(void)
{
    AnimState slot = {0}; Transform a[MAX_BONES], b[MAX_BONES];
    slot.prevClip = C_IDLE; slot.prevT = .2f;
    sampleClip(C_JOG, .15f, a); sampleClip(C_IDLE, slot.prevT, b);
    for (int k = 0; k <= 4; ++k) {
        float w = k / 4.f;
        slot.blend = k == 4 ? 1.f : .5f;
        sampleBlendedPose(&slot, C_JOG, .15f, w);
        for (int i = 0; i < model.boneCount; ++i) {
            Transform want = a[i];
            if (slot.blend < 1) {
                want.translation = Vector3Lerp(b[i].translation, a[i].translation, w);
                want.rotation = QuaternionSlerp(b[i].rotation, a[i].rotation, w);
                want.scale = Vector3Lerp(b[i].scale, a[i].scale, w);
            }
            if (Vector3Distance(want.translation, slot.pose[i].translation) > 1e-6f ||
                Vector3Distance(want.scale, slot.pose[i].scale) > 1e-6f ||
                fabsf(want.rotation.x-slot.pose[i].rotation.x) > 1e-6f ||
                fabsf(want.rotation.y-slot.pose[i].rotation.y) > 1e-6f ||
                fabsf(want.rotation.z-slot.pose[i].rotation.z) > 1e-6f ||
                fabsf(want.rotation.w-slot.pose[i].rotation.w) > 1e-6f) return 0;
        }
    }
    puts("pose_blend_equivalence=ok"); return 1;
}

static int validate_locomotion_transition(void)
{
    AnimState a = {0}, b = {0}, action = {0}, bounce = {0};
    a.prevClip = b.prevClip = C_JOG; a.speed = b.speed = 3; a.prevT = b.prevT = .1f;
    a.blend = b.blend = .5f;
    for (int i = 0; i < 6; ++i) advancePreviousLocomotion(&a, C_RUN, 1.f/30);
    for (int i = 0; i < 12; ++i) advancePreviousLocomotion(&b, C_RUN, 1.f/60);
    action = bounce = a; action.prevT = bounce.prevT = .1f; bounce.useBounce = 1;
    advancePreviousLocomotion(&action, C_KICK_PLACE, 1.f/30);
    advancePreviousLocomotion(&bounce, C_RUN, 1.f/30);
    printf("locomotion_transition outgoing_30=%.4f outgoing_60=%.4f action_unchanged=%d bounce_unchanged=%d\n",
           a.prevT, b.prevT, action.prevT == .1f, bounce.prevT == .1f);
    return fabsf(a.prevT - b.prevT) < .0001f && fabsf(a.prevT - .1f) > .01f &&
           action.prevT == .1f && bounce.prevT == .1f;
}

/* Pose-space diagnostics, not a substitute for rendered mesh or gameplay
 * validation. Pelvis-relative measurements remove vertical body bob. */
static int report_jog_motion(void)
{
    int n = ANIM_FRAMES(*animFor(C_JOG)) - 1, count = 0;
    double handMin[2] = {1e9, 1e9}, handMax[2] = {-1e9, -1e9};
    double low[2] = {1e9, 1e9}, sum = 0, products = 0, aa = 0, bb = 0;
    double hand[2][2048], foot[2][2048], height[2][2048], mean[2] = {0, 0};
    Transform pose[MAX_BONES];
    if (n < 8 || n > 2048) return 0;
    for (int i = 0; i < n; ++i) {
        sampleClip(C_JOG, i / ANIM_FPS, pose);
        for (int side = 0; side < 2; ++side) {
            int f = side ? boneFootR : boneFootL, h = side ? boneHandR : boneHandL;
            foot[side][i] = pose[f].translation.z - pose[bonePelvis].translation.z;
            height[side][i] = pose[f].translation.y;
            hand[side][i] = pose[h].translation.z - pose[bonePelvis].translation.z;
            if (!isfinite(foot[side][i]) || !isfinite(height[side][i]) || !isfinite(hand[side][i])) return 0;
            low[side] = fmin(low[side], height[side][i]);
            handMin[side] = fmin(handMin[side], hand[side][i]);
            handMax[side] = fmax(handMax[side], hand[side][i]);
            mean[side] += hand[side][i] / n;
        }
    }
    for (int i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        double x = hand[0][i]-mean[0], y = hand[1][i]-mean[1];
        products += x*y; aa += x*x; bb += y*y;
        for (int side = 0; side < 2; ++side)
            if (height[side][i] <= low[side]+.06 && height[side][j] <= low[side]+.06) {
                sum += (foot[side][j]-foot[side][i])*ANIM_FPS; ++count;
            }
    }
    printf("jog_pose_metrics low_foot_velocity_mps=%.3f low_samples=%d hand_range_m=%.3f,%.3f hand_correlation=%.3f (clip_pose_only)\n",
           count ? sum/count : 0, count, handMax[0]-handMin[0], handMax[1]-handMin[1],
           aa > 1e-10 && bb > 1e-10 ? products/sqrt(aa*bb) : 0);
    return count > 0;
}

/* Export paired global poses for the exact same sample before and after the
 * gameplay presentation's stride/plant IK. This is a constant-speed straight
 * path after a one-second warmup, not a recording of a rendered match. */
static void write_json_string(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; ++s) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { fputc('\\', f); fputc(c, f); }
        else if (c < 32) fprintf(f, "\\u%04x", c);
        else fputc(c, f);
    }
    fputc('"', f);
}
static int write_pose(FILE *f, Transform *pose, int n)
{
    fputc('[', f);
    for (int b = 0; b < n; ++b) {
        Transform p = pose[b];
        float v[10] = {p.translation.x, p.translation.y, p.translation.z,
                       p.rotation.x, p.rotation.y, p.rotation.z, p.rotation.w,
                       p.scale.x, p.scale.y, p.scale.z};
        if (b) fputc(',', f);
        fputc('[', f);
        for (int k = 0; k < 10; ++k) {
            if (!isfinite(v[k])) return 0;
            fprintf(f, "%s%.9g", k ? "," : "", v[k]);
        }
        fputc(']', f);
    }
    fputc(']', f); return !ferror(f);
}
/* Fixed AME selection followed by the real frontend sampler, with no IK or
 * renderer. Fixture IDs are Gaelic clip slots, not a universal clip ABI. */
static int export_contract_pose(const char *asset, const char *out)
{
    static AMDatabase db;
    AMRow row = {0}; AMQuery q; Transform pose[MAX_BONES]; FILE *f; int found;
    if (!strcmp(asset, out) || !load_model_animation(asset)) return 0;
    am_init(&db);
    row.clip = C_IDLE; row.time = .25f;
    if (!am_add(&db, &row)) return 0;
    row.clip = C_RUN; row.time = .5f; row.feature[9] = 3.0f;
    if (!am_add(&db, &row) || !am_finalize(&db)) return 0;
    am_query_init(&q); q.feature[9] = 2.8f;
    found = am_search(&db, &q);
    if (found != 1 || db.rows[found].clip != C_RUN || clipLen(C_RUN) < .5f) return 0;
    sampleClip(db.rows[found].clip, db.rows[found].time, pose);
    f = fopen(out, "wb"); if (!f) return 0;
    fprintf(f, "{\"format\":1,\"row\":%d,\"clip\":", found);
    write_json_string(f, CLIP_NAMES[db.rows[found].clip]);
    fprintf(f, ",\"time\":%.9g,\"bones\":[", db.rows[found].time);
    for (int b = 0; b < model.boneCount; ++b) { if (b) fputc(',', f); write_json_string(f, model.bones[b].name); }
    fputs("],\"pose\":", f);
    if (!write_pose(f, pose, model.boneCount)) { fclose(f); return 0; }
    fputs("}\n", f);
    if (fclose(f)) return 0;
    UnloadModelAnimations(anims, animCount);
    return 1;
}

static int export_jog_poses(const char *asset, const char *out, float speed, int fps, int apply_ik)
{
    FILE *f; AnimState *s = &as[9]; GamePlayer *p; int clip; float t;
    Transform raw[MAX_BONES];
    if (!isfinite(speed) || speed < .7f || speed >= 4.6f || (fps != 30 && fps != 60) || !strcmp(asset, out)) return 0;
    if (!load_model_animation(asset)) return 0;
    detectJogDirection();
    boneThighL = findBone("thigh_l"); boneThighR = findBone("thigh_r");
    boneCalfL = findBone("calf_l"); boneCalfR = findBone("calf_r");
    boneToeL = findBone("ball_l"); boneToeR = findBone("ball_r");
    if (boneThighL < 0 || boneThighR < 0 || boneCalfL < 0 || boneCalfR < 0) return 0;
    f = fopen(out, "wb"); if (!f) return 0;
    game_init(&game); game.ball_team = -1; game.ball_player = -1;
    p = &game.players[0][9]; p->action = GAME_ACT_NONE; p->jump_time = 0;
    memset(s, 0, sizeof *s); s->speed = speed;
    fprintf(f, "{\"format\":1,\"fps\":%d,\"speed_mps\":%.9g,\"warmup_seconds\":1,\"ik\":%s,\"bones\":[", fps, speed, apply_ik ? "true" : "false");
    for (int b = 0; b < model.boneCount; ++b) { if (b) fputc(',', f); write_json_string(f, model.bones[b].name); }
    fputs("],\"frames\":[", f);
    for (int step = 0; step < fps*4; ++step) {
        desiredClip(0, 9, p, s, 1.f/fps, &clip, &t);
        if (clip != C_JOG) { fclose(f); return 0; }
        s->lastZ += speed/fps;
        sampleClip(clip, t, raw);
        memcpy(s->pose, raw, sizeof(Transform)*(size_t)model.boneCount);
        if (apply_ik) { lengthenStride(s); plantFeet(s, 1.f/fps); }
        if (step < fps) continue;
        if (step > fps) fputc(',', f);
        fprintf(f, "{\"clip_time\":%.9g,\"raw\":", t);
        if (!write_pose(f, raw, model.boneCount)) { fclose(f); return 0; }
        fputs(",\"adjusted\":", f);
        if (!write_pose(f, s->pose, model.boneCount)) { fclose(f); return 0; }
        fputc('}', f);
    }
    fputs("]}\n", f);
    if (fclose(f)) return 0;
    UnloadModelAnimations(anims, animCount);
    return 1;
}

/* Paired raw and hand-corrected global poses, with no arm or leg IK.
 * Explicit experiment mode; no simulation or ball action is changed. */
static int export_hand_poses(const char *asset, const char *out, int mode, int fps)
{
    FILE *f; AnimState *s = &as[9]; Transform raw[MAX_BONES];
    if ((mode < 0 || mode > 4) || (fps != 30 && fps != 60) || !strcmp(asset,out)) return 0;
    if (!load_model_animation(asset)) return 0;
    detectJogDirection(); detectJogHandProfile();
    game_init(&game); game.ball_team = -1; game.ball_player = -1;
    memset(s,0,sizeof *s); s->speed=3; s->clip=C_JOG; s->prevClip=C_JOG; s->blend=1;
    jogHandRelax=mode; s->handRelaxEnvelope=1; /* steady-state mesh comparison */
    f=fopen(out,"wb"); if (!f) return 0;
    fprintf(f,"{\"format\":1,\"fps\":%d,\"mode\":%d,\"bones\":[",fps,mode);
    for (int b=0;b<model.boneCount;++b) { if (b) fputc(',',f); write_json_string(f,model.bones[b].name); }
    fputs("],\"frames\":[",f);
    for (int i=0;i<fps;++i) {
        float time=clipLen(C_JOG)*(float)i/fps;
        sampleClip(C_JOG,time,raw); memcpy(s->pose,raw,sizeof(Transform)*(size_t)model.boneCount);
        relaxJogHands(s,C_JOG,1.f/60.f);
        if (i) fputc(',',f);
        fprintf(f,"{\"clip_time\":%.9g,\"raw\":",time);
        if (!write_pose(f,raw,model.boneCount)) { fclose(f); return 0; }
        fputs(",\"adjusted\":",f);
        if (!write_pose(f,s->pose,model.boneCount)) { fclose(f); return 0; }
        fputc('}',f);
    }
    fputs("]}\n",f); if (fclose(f)) return 0;
    UnloadModelAnimations(anims,animCount); return 1;
}

/* Deliberately scripted presentation transitions and guard switches. Uses
 * the same pose blend and correction functions as raylib 5.5 rendering, but
 * is not a live match or a simulation input test. */
static int export_hand_transition(const char *asset, const char *out, int fps)
{
    static const char *state[] = {"idle","jog-in","run","jog-before-carry","carry","jog-before-jump","jump","jog-before-handpass","handpass","jog-before-solo","solo","jog-return"};
    static const int clips[] = {C_IDLE,C_JOG,C_RUN,C_JOG,C_RUN_BALL,C_JOG,C_JOG,C_JOG,C_HAND_PASS,C_JOG,C_SOLO,C_JOG};
    AnimState *s=&as[9]; GamePlayer *p; Transform raw[MAX_BONES]; Quaternion previous[MAX_BONES];
    float boundary[12]={0}, interior[12]={0}; int tested[12]={0}, noops[12]={0}, have_previous=0;
    FILE *f;
    if ((fps!=30 && fps!=60) || !strcmp(asset,out) || !load_model_animation(asset)) return 0;
    detectJogDirection(); detectJogHandProfile(); game_init(&game); game.ball_team=-1; game.ball_player=-1;
    p=&game.players[0][9]; memset(s,0,sizeof *s); s->speed=3; s->clip=C_IDLE; s->prevClip=C_IDLE; s->blend=1;
    jogHandRelax=4; poseFar=0; f=fopen(out,"wb"); if (!f) return 0;
    fprintf(f,"{\"format\":1,\"mode\":4,\"fps\":%d,\"scenario\":\"scripted-hand-transition\",\"bones\":[",fps);
    for (int b=0;b<model.boneCount;++b) { if (b) fputc(',',f); write_json_string(f,model.bones[b].name); }
    fputs("],\"frames\":[",f);
    for (int step=0;step<12*fps;++step) {
        int phase=step/fps, clip=clips[phase]; float t=fmodf((float)step/fps,clipLen(clip)), w, maxstep=0;
        int guarded=(phase==4||phase==6||phase==8||phase==10);
        game.ball_team=phase==4?0:-1; game.ball_player=phase==4?9:-1;
        p->jump_time=phase==6?.2f:0;
        p->action=phase==8?GAME_ACT_HANDPASS:phase==10?GAME_ACT_SOLO:GAME_ACT_NONE;
        w=updatePoseBlend(s,clip,t,1.f/fps); sampleBlendedPose(s,clip,t,w);
        memcpy(raw,s->pose,sizeof(Transform)*(size_t)model.boneCount);
        relaxJogHands(s,clip,1.f/fps);
        if (guarded && memcmp(raw,s->pose,sizeof(Transform)*(size_t)model.boneCount)) { fclose(f); return 0; }
        if (guarded) ++noops[phase];
        for (int b=0;b<model.boneCount;++b) {
            int parent=boneChild(b); Quaternion a,z,delta; float now[4],old[4],angle;
            if (parent<0 || b==boneHandL || b==boneHandR || (!boneUnder(b,boneHandL) && !boneUnder(b,boneHandR))) continue;
            a=QuaternionNormalize(QuaternionMultiply(QuaternionInvert(raw[parent].rotation),raw[b].rotation));
            z=QuaternionNormalize(QuaternionMultiply(QuaternionInvert(s->pose[parent].rotation),s->pose[b].rotation));
            delta=QuaternionNormalize(QuaternionMultiply(QuaternionInvert(a),z));
            now[0]=delta.x; now[1]=delta.y; now[2]=delta.z; now[3]=delta.w;
            if (have_previous) {
                old[0]=previous[b].x; old[1]=previous[b].y; old[2]=previous[b].z; old[3]=previous[b].w;
                if (!am_rotation_distance(now,old,&angle)) { fclose(f); return 0; }
                if (angle>maxstep) maxstep=angle;
            }
            previous[b]=delta;
        }
        have_previous=1; ++tested[phase];
        if (step%fps==0) boundary[phase]=maxstep; else if (maxstep>interior[phase]) interior[phase]=maxstep;
        if (step%fps==fps/2) {
            if (phase) fputc(',',f);
            fputs("{\"state\":",f); write_json_string(f,state[phase]);
            fputs(",\"raw\":",f); if (!write_pose(f,raw,model.boneCount)) { fclose(f); return 0; }
            fputs(",\"adjusted\":",f); if (!write_pose(f,s->pose,model.boneCount)) { fclose(f); return 0; }
            fputc('}',f);
        }
    }
    fputs("]}\n",f); if (fclose(f)) return 0;
    for (int phase=0;phase<12;++phase) {
        printf("hand_transition fps=%d state=%s frames=%d guarded_noops=%d boundary_delta_deg=%.3f max_internal_delta_deg=%.3f (local_correction_only)\n",
               fps,state[phase],tested[phase],noops[phase],boundary[phase]*RAD2DEG,interior[phase]*RAD2DEG);
        if (tested[phase]!=fps || ((phase==4||phase==6||phase==8||phase==10) && noops[phase]!=fps)) return 0;
    }
    UnloadModelAnimations(anims,animCount); return 1;
}

/* Rigidly rebase the sampled hand onto the solved wrist; no finger wrapping.
 * Uses model-space poses and intentionally excludes scale and collision IK. */
static int coherentGrip(AnimState *s, int clip, Vector3 offset)
{
    Transform original[MAX_BONES], oldHand, newHand;
    float oldp[3], oldq[4], newp[3], newq[4];
    memcpy(original,s->pose,sizeof(Transform)*(size_t)model.boneCount);
    oldHand=original[boneHandR];
    cradleBallWithSprintOffset(s,clip,offset); newHand=s->pose[boneHandR];
    oldp[0]=oldHand.translation.x; oldp[1]=oldHand.translation.y; oldp[2]=oldHand.translation.z;
    oldq[0]=oldHand.rotation.x; oldq[1]=oldHand.rotation.y; oldq[2]=oldHand.rotation.z; oldq[3]=oldHand.rotation.w;
    newp[0]=newHand.translation.x; newp[1]=newHand.translation.y; newp[2]=newHand.translation.z;
    newq[0]=newHand.rotation.x; newq[1]=newHand.rotation.y; newq[2]=newHand.rotation.z; newq[3]=newHand.rotation.w;
    for (int b=0;b<model.boneCount;++b) if (b!=boneHandR && boneUnder(b,boneHandR)) {
        Transform t=original[b];
        float p[3]={t.translation.x,t.translation.y,t.translation.z}, q[4]={t.rotation.x,t.rotation.y,t.rotation.z,t.rotation.w}, op[3], oq[4];
        if (!am_rebase_rigid_pose(oldp,oldq,newp,newq,p,q,op,oq)) return 0;
        s->pose[b].translation=(Vector3){op[0],op[1],op[2]};
        s->pose[b].rotation=(Quaternion){oq[0],oq[1],oq[2],oq[3]};
    }
    return 1;
}

/* Offline rig-specific flexion probe; parent-first rebuild retains the clip's
 * joint offsets. It is not inverse kinematics or an anatomical guarantee. */
static int flexCoherentFingers(AnimState *s, float strength)
{
    Transform before[MAX_BONES]; unsigned char done[MAX_BONES]={0}, finger[MAX_BONES]={0};
    int nb=model.boneCount, remaining=0;
    memcpy(before,s->pose,sizeof(Transform)*(size_t)nb);
    for (int b=0;b<nb;++b) {
        finger[b]=(b!=boneHandR && boneUnder(b,boneHandR));
        if (finger[b]) ++remaining; else done[b]=1;
    }
    for (int pass=0;pass<nb && remaining;++pass) for (int b=0;b<nb;++b) {
        int parent=boneChild(b); Quaternion local; Vector3 offset;
        const char *name=model.bones[b].name; float angle=0, axis[3]={1,0,0}, q[4], out[4];
        if (!finger[b] || done[b] || parent<0 || parent>=nb || !done[parent]) continue;
        offset=Vector3RotateByQuaternion(Vector3Subtract(before[b].translation,before[parent].translation),QuaternionInvert(before[parent].rotation));
        local=QuaternionNormalize(QuaternionMultiply(QuaternionInvert(before[parent].rotation),before[b].rotation));
        if (!strncmp(name,"index_",6) || !strncmp(name,"middle_",7) || !strncmp(name,"ring_",5) || !strncmp(name,"pinky_",6)) {
            if (strstr(name,"_01_")) angle=.20f*strength;
            else if (strstr(name,"_02_")) angle=.35f*strength;
            else if (strstr(name,"_03_")) angle=.20f*strength;
        }
        q[0]=local.x; q[1]=local.y; q[2]=local.z; q[3]=local.w;
        if (angle && !am_rotation_compose_local(q,axis,angle,out)) return 0;
        if (angle) local=(Quaternion){out[0],out[1],out[2],out[3]};
        s->pose[b].translation=Vector3Add(s->pose[parent].translation,Vector3RotateByQuaternion(offset,s->pose[parent].rotation));
        s->pose[b].rotation=QuaternionNormalize(QuaternionMultiply(s->pose[parent].rotation,local));
        done[b]=1; --remaining;
    }
    return remaining==0;
}

/* The rest pose, from a file of joint rotations written by a GLB-verified exporter. The joints sit as far from their
 * parents as they do in any clip. */
static int read_bind(const char *path, Transform *bind)
{
    char name[128], extra[8];
    const Transform *any = ANIM_POSES(anims[0])[0];
    int done[MAX_BONES] = { 0 }, left = model.boneCount;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    for (int b = 0; b < model.boneCount; ++b) {
        Quaternion q;
        if (fscanf(f, "%127s %f %f %f %f", name, &q.x, &q.y, &q.z, &q.w) != 5 || strcmp(name, model.bones[b].name) ||
            !isfinite(q.x) || !isfinite(q.y) || !isfinite(q.z) || !isfinite(q.w) || QuaternionLength(q) < .99f || QuaternionLength(q) > 1.01f) { fclose(f); return 0; }
        bind[b].rotation = QuaternionNormalize(q);
        bind[b].scale = (Vector3){ 1, 1, 1 };
    }
    if (fscanf(f, "%7s", extra) == 1) { fclose(f); return 0; }
    fclose(f);
    for (int pass = 0; left && pass < model.boneCount; ++pass) for (int b = 0; b < model.boneCount; ++b) {
        int parent = model.bones[b].parent;
        if (done[b] || (parent >= 0 && !done[parent])) continue;
        bind[b].translation = parent < 0 ? any[b].translation : Vector3Add(bind[parent].translation, Vector3RotateByQuaternion(
            Vector3RotateByQuaternion(Vector3Subtract(any[b].translation, any[parent].translation), QuaternionInvert(any[parent].rotation)), bind[parent].rotation));
        done[b] = 1; --left;
    }
    return left == 0;
}

/* The other man in a move for two, kept going alongside. */
static void export_partner(int team, int idx, float dt)
{
    AnimState *s = &as[team * GAME_TEAM_SIZE + idx];
    const GamePlayer *p = &game.players[team][idx];
    float px, pz, face, t, w;
    int clip;
    fightGoes(s, team, idx, dt); liftGoes(s, team, idx, dt);
    px = p->x + s->freeX; pz = p->z + s->freeZ;
    s->speed = 0.0f; s->lastX = px; s->lastZ = pz;
    face = yawOf(p->facing_x, p->facing_z);
    fightFace(s, &face);
    s->bodyYaw += Clamp(wrapAngle(face - s->bodyYaw), -7.5f * dt, 7.5f * dt); s->faceYaw = face;
    advanceGait(s, p, dt);
    desiredClip(team, idx, p, s, dt, &clip, &t);
    w = updatePoseBlend(s, clip, t, dt);
    sampleBlendedPose(s, clip, t, w);
    runGait(s, clip); leapBody(s);
    fightBody(s); liftBody(s);
    s->poseValid = 1; s->poseClip = clip;
}

/* Rule 1.2 as it is drawn: whole computer matches, everybody near a loose ball posed as the game poses him, and no part of a
 * hand on a ball that is drawn on the grass, bar a goalkeeper's in his own small rectangle. */
#define ON_THE_GRASS (BALL_R + 0.03f)
#define HAND_ROOM (BALL_R + 0.02f)      /* from the middle of the ball to a joint of the hand */
static int ground_hands(const char *asset, const char *bindpath, int matches)
{
    static Transform bind[MAX_BONES];
    const float dt = 1.0f / 60.0f;
    long looked[4] = { 0 }, wrong[4] = { 0 };
    float nearest[4] = { 9, 9, 9, 9 };
    static const char *when[4] = { "bent over it, or standing over him", "down with it in his arms", "lifting it with the boot", "goalkeeper in his square" };
    if (!load_model_animation(asset) || !read_bind(bindpath, bind)) return 0;
    applyKickTakePolicy(); detectContacts(); detectJogDirection(); initActionMetadata();
    model.bindPose = bind;
    boneThighL = findBone("thigh_l"); boneThighR = findBone("thigh_r"); boneCalfL = findBone("calf_l"); boneCalfR = findBone("calf_r");
    boneArmUL = findBone("upperarm_l"); boneArmUR = findBone("upperarm_r"); boneArmLL = findBone("lowerarm_l"); boneArmLR = findBone("lowerarm_r");
    boneMidL = findBone("middle_01_l"); boneMidR = findBone("middle_01_r");
    buildLeftKicks();
    for (int m = 0; m < matches; m++) {
        game_init(&game);
        game.enforce_three_v_three = game.ai_support = game.tactical_ai = 1; game.human_team[0] = game.human_team[1] = 0;
        game_start_half(&game, 1);
        game.rng = 1000u + 7919u * (unsigned)m;
        memset(as, 0, sizeof as);
        for (int tick = 0; tick < 18000; tick++) {
            int loose, over;
            game_update_two(&game, NULL, NULL, dt);
            loose = game.ball_team < 0 && !game.restart_pending && (game.scramble_time > 0.0f || game.pickup_team >= 0);
            for (int i = 0; i < 2 * GAME_TEAM_SIZE; i++) {
                AnimState *s = &as[i];
                const GamePlayer *p = &game.players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE];
                if (!s->yawInit) { s->bodyYaw = s->faceYaw = yawOf(p->facing_x, p->facing_z); s->yawInit = 1; s->blend = 1.0f; s->clip = s->prevClip = C_IDLE; s->lastX = p->x; s->lastZ = p->z; }
                if (p->off || hypotf(p->x - game.ball.x, p->z - game.ball.z) > 5.0f) { s->yawInit = 0; s->fightOn = 0.0f; s->fightRole = 0; s->liftKind = 0; s->liftBend = s->ringOn = 0.0f; s->liftClock = 0; s->freeX = s->freeZ = 0.0f; s->poseValid = 0; continue; }
                export_partner(i / GAME_TEAM_SIZE, i % GAME_TEAM_SIZE, dt);
            }
            if (!loose) continue;
            Vector3 ball = touchedBall(W(game.ball.x, fmaxf(game.ball.height, BALL_R), game.ball.z));
            int under = fightMen(&over);
            for (int i = 0; i < 2 * GAME_TEAM_SIZE; i++) {
                AnimState *s = &as[i];
                int team = i / GAME_TEAM_SIZE, k = i % GAME_TEAM_SIZE, kind;
                const GamePlayer *p = &game.players[team][k];
                float least = 9.0f;
                if (!s->poseValid || hypotf(p->x - game.ball.x, p->z - game.ball.z) > 1.8f) continue;
                if (p->action == GAME_ACT_FALL && s->fightOn < 0.99f) continue;     /* still going down with it, or getting up */
                kind = game_hand_on_ground_ball_allowed(&game, team, k) ? 3 : i == under || i == over ? 1 : game.pickup_team == team && game.pickup_player == k ? 2 : 0;
                for (int b = 0; b < model.boneCount; b++)
                    if (b == boneHandL || b == boneHandR || boneUnder(b, boneHandL) || boneUnder(b, boneHandR))
                        least = fminf(least, Vector3Distance(ball, boneWorld(s, b, p->x + s->freeX, p->z + s->freeZ, s->bodyYaw)));
                if (kind != 2 && s->blend < 0.999f) continue;
                looked[kind]++;
                if (ball.y > ON_THE_GRASS) continue;
                nearest[kind] = fminf(nearest[kind], least);
                wrong[kind] += least < HAND_ROOM;
            }
        }
    }
    for (int k = 0; k < 4; k++)
        printf("ground ball, %s: %ld frames, a hand on it on the grass in %ld, nearest %.2f m\n", when[k], looked[k], wrong[k], nearest[k]);
    return looked[0] > 200 && looked[1] > 200 && looked[2] > 1000 && wrong[0] + wrong[1] + wrong[2] == 0;
}

/* The moves the game works out as it draws them, written out frame by frame so they can go into Sprite Forge as
 * clips (tools/export_moves.py). z is towards the target and the ball, or the man himself, is at the origin. */
static int export_moves(const char *asset, const char *out, const char *bindpath)
{
    static Transform bind[MAX_BONES];
    static const struct { const char *name; int team, idx, action, restart; float speed; } moves[] = {
        { "hand_pass_right", 0, 10, GAME_ACT_HANDPASS, 0, 0 }, { "hand_pass_left", 0, 10, GAME_ACT_HANDPASS, -1, 0 },
        { "free_right", 0, 10, GAME_ACT_FREE_KICK, GAME_RESTART_FREE, 0 }, { "free_left", 0, 11, GAME_ACT_FREE_KICK, GAME_RESTART_FREE, 0 },
        { "punt_right", 0, 10, GAME_ACT_KICK, 0, 5.0f }, { "punt_left", 0, 11, GAME_ACT_KICK, 0, 5.0f },
        { "free_ground_right", 0, 2, GAME_ACT_FREE_KICK, GAME_RESTART_FREE, 0 }, { "free_ground_left", 0, 7, GAME_ACT_FREE_KICK, GAME_RESTART_FREE, 0 },
        { "low_shot_right", 0, 10, GAME_ACT_KICK, 0, 5.0f }, { "low_shot_left", 0, 11, GAME_ACT_KICK, 0, 5.0f },
        { "kickout_tee", 0, 0, GAME_ACT_KICKOUT, GAME_RESTART_KICKOUT, 0 }, { "kickout_grass", 1, 0, GAME_ACT_KICKOUT, GAME_RESTART_KICKOUT, 0 },
        { "keeper_set", 0, 0, GAME_ACT_NONE, 0, 0 },
        { "save_catch", 0, 0, GAME_ACT_NONE, 0, 0 }, { "save_high", 0, 0, GAME_ACT_NONE, 0, 0 }, { "save_low", 0, 0, GAME_ACT_NONE, 0, 0 },
        { "dive_low_left", 0, 0, GAME_ACT_NONE, 0, 0 }, { "dive_low_right", 0, 0, GAME_ACT_NONE, 0, 0 },
        { "dive_high_left", 0, 0, GAME_ACT_NONE, 0, 0 }, { "dive_high_right", 0, 0, GAME_ACT_NONE, 0, 0 },
        { "block_kick", 0, 5, GAME_ACT_NONE, 0, 0 },
        { "palm_goal", 0, 14, GAME_ACT_NONE, 0, 4.0f }, { "punch_goal", 0, 13, GAME_ACT_NONE, 0, 4.0f },
        { "wrestle_under", 0, 9, GAME_ACT_NONE, 0, 0 }, { "wrestle_over", 1, 9, GAME_ACT_NONE, 0, 0 },
        { "shield_ball", 0, 9, GAME_ACT_NONE, 0, 0 }, { "shield_behind", 1, 9, GAME_ACT_NONE, 0, 0 },
        { "toe_lift", 0, 9, GAME_ACT_NONE, 0, 0 }, { "gather_bounce", 0, 9, GAME_ACT_NONE, 0, 4.0f }, { "chip_up_run", 0, 9, GAME_ACT_NONE, 0, 5.5f },
        { "sideline_right", 0, 10, GAME_ACT_FREE_KICK, GAME_RESTART_SIDELINE, 0 }, { "sideline_left", 0, 11, GAME_ACT_FREE_KICK, GAME_RESTART_SIDELINE, 0 },
        { "arms_up", 0, 5, GAME_ACT_NONE, 0, 0 },
        { "shoulder_in", 0, 5, GAME_ACT_NONE, 0, 6.5f }, { "shoulder_taken", 0, 5, GAME_ACT_NONE, 0, 6.5f },
        { "stop_turn", 0, 9, GAME_ACT_NONE, 0, 6.5f }, { "push_off", 0, 9, GAME_ACT_NONE, 0, 6.5f }, { "punch_high", 0, 9, GAME_ACT_NONE, 0, 0 }, { "palm_down", 0, 9, GAME_ACT_NONE, 0, 0 },
        { "bowled_over", 0, 9, GAME_ACT_NONE, 0, 0 }, { "lands_on_back", 0, 9, GAME_ACT_NONE, 0, 0 },
    };
    /* the shot each save is for: across the goal to his right (his left is the other way), how high, and whether he holds it */
    static const struct { const char *name; float across, high; int held; } shots[] = {
        { "save_catch", 0.05f, 1.55f, 1 }, { "save_high", 0.25f, 2.35f, 1 }, { "save_low", 0.05f, 0.10f, 1 },
        { "dive_low_left", -2.7f, 0.40f, 0 }, { "dive_low_right", 2.7f, 0.40f, 0 },
        { "dive_high_left", -2.6f, 1.80f, 0 }, { "dive_high_right", 2.6f, 1.80f, 0 },
    };
    const float dt = 1.0f / 60.0f;
    FILE *f;
    if (!strcmp(asset, out) || !load_model_animation(asset) || !read_bind(bindpath, bind)) return 0;
    applyKickTakePolicy(); detectContacts(); detectJogDirection(); initActionMetadata();
    model.bindPose = bind;
    boneThighL = findBone("thigh_l"); boneThighR = findBone("thigh_r"); boneCalfL = findBone("calf_l"); boneCalfR = findBone("calf_r");
    boneArmUL = findBone("upperarm_l"); boneArmUR = findBone("upperarm_r"); boneArmLL = findBone("lowerarm_l"); boneArmLR = findBone("lowerarm_r");
    boneMidL = findBone("middle_01_l"); boneMidR = findBone("middle_01_r");
    buildLeftKicks();
    f = fopen(out, "wb"); if (!f) return 0;
    fprintf(f, "{\"format\":1,\"fps\":60,\"bones\":[");
    for (int b = 0; b < model.boneCount; ++b) { if (b) fputc(',', f); write_json_string(f, model.bones[b].name); }
    fputs("],\"bind\":", f); if (!write_pose(f, bind, model.boneCount)) { fclose(f); return 0; }
    fputs(",\"moves\":[", f);
    for (int m = 0; m < (int)(sizeof moves / sizeof *moves); ++m) {
        AnimState *s = &as[moves[m].team * GAME_TEAM_SIZE + moves[m].idx];
        GamePlayer *p;
        int act = moves[m].action, first = 1, frames = 0;
        float contact = act ? game_action_contact(act) : 0.0f, length = act ? game_action_duration(act) : 1.0f, lead = moves[m].restart > 0 ? 6.0f : 0.6f;
        float dir = moves[m].team ? -1.0f : 1.0f, keep = moves[m].restart == GAME_RESTART_SIDELINE ? 0.80f : act == GAME_ACT_FREE_KICK ? 1.40f : act ? 0.10f : 0.0f, contact_at = -1.0f;
        int low = !strncmp(moves[m].name, "low", 3), shot = -1, block = !strcmp(moves[m].name, "block_kick");
        int up = strstr(moves[m].name, "_goal") != NULL, down = !strncmp(moves[m].name, "wrestle", 7);     /* a hand to it at the posts; on the ground */
        int over = !strncmp(moves[m].name, "shield", 6) || !strcmp(moves[m].name, "toe_lift"), lifts = !strcmp(moves[m].name, "toe_lift"), gathers = !strcmp(moves[m].name, "gather_bounce"), chips = !strcmp(moves[m].name, "chip_up_run");
        int meets = !strncmp(moves[m].name, "shoulder", 8), taken = !strcmp(moves[m].name, "shoulder_taken");      /* shoulder to shoulder on the run: the man who goes in, to his left, and the one who comes off worse */
        int stops = !strcmp(moves[m].name, "stop_turn"), pushes = !strcmp(moves[m].name, "push_off"), fist = !strcmp(moves[m].name, "punch_high"), crowd = fist || !strcmp(moves[m].name, "palm_down");
        int bowls = !strcmp(moves[m].name, "bowled_over");        /* bent for the ball and met on his left: drives him to his right */
        int turned = !strcmp(moves[m].name, "lands_on_back");     /* up for it with two more, and his feet go from under him */
        float startx = 0.0f;
        for (int k = 0; k < (int)(sizeof shots / sizeof *shots); k++) if (!strcmp(moves[m].name, shots[k].name)) shot = k;
        game_init(&game);
        game.tactical_ai = 1; game.human_team[0] = game.human_team[1] = 0;
        p = &game.players[moves[m].team][moves[m].idx];
        memset(as, 0, sizeof as);
        p->x = moves[m].team ? 40.0f : 100.0f; p->z = HW; p->facing_x = dir; p->facing_z = 0.0f; p->action = GAME_ACT_NONE; p->jump_time = 0.0f;
        p->release_dx = p->release_dz = 0.0f;
        game.ball_team = !strcmp(moves[m].name, "keeper_set") ? 1 : moves[m].team;
        game.ball_player = !strcmp(moves[m].name, "keeper_set") ? 9 : moves[m].idx;
        game.ball.x = p->x + (game.ball_team == moves[m].team ? 0.0f : 20.0f * dir); game.ball.z = p->z; game.ball.in_flight = 0; game.throw_in_active = 0;
        game.restart_pending = moves[m].restart > 0; game.restart_type = moves[m].restart > 0 ? moves[m].restart : GAME_RESTART_NONE;
        s->bodyYaw = s->faceYaw = yawOf(dir, 0.0f); s->yawInit = 1; s->blend = 1.0f; s->clip = s->prevClip = C_IDLE; s->lastX = p->x; s->lastZ = p->z;
        if (shot >= 0) {        /* struck so that it reaches him, at this height, when now = 0 */
            float when = 0.8f, z, high;
            p->x = 1.6f; s->lastX = p->x; s->setOn = 1.0f;
            game.wind_enabled = 0; game.ball_team = game.ball_player = -1;
            game.ball.x = p->x + 20.0f; game.ball.height = 0.3f; game.ball.in_flight = 1; game.ball.curve = 0.0f;
            game.ball.velocity_x = -24.0f; game.ball.velocity_z = shots[shot].across / 0.85f;
            for (int k = 0; k < 40; k++) {
                game.ball.velocity_y = 0.5f + 0.25f * (float)k;
                if (game_shot_at_keeper(&game, 0, &when, &z, &high) && high >= shots[shot].high) break;
            }
            lead = when; keep = 0.60f; length = shots[shot].held ? 0.90f : 1.20f; contact_at = keep;
        }
        if (block) {
            GamePlayer *k = &game.players[1][10];
            k->x = p->x + 1.7f; k->z = p->z; k->release_dx = -1.0f; k->release_dz = 0.0f; k->facing_x = -1.0f; k->facing_z = 0.0f;
            game.ball_team = 1; game.ball_player = 10; game.ball.x = k->x;
            keep = 0.35f; length = 0.50f; contact_at = keep;
        }
        if (up) {       /* across from his right, on to his hand at now = 0 */
            p->x = GAME_PITCH_LENGTH - 6.0f; s->lastX = p->x;
            game.ball_team = game.ball_player = -1; game.ball.in_flight = 1; game.last_release_team = 0; game.last_release_player = 8;
            lead = 1.4f; keep = 0.70f; length = 0.70f; contact_at = keep;
        }
        if (down) {     /* two of his rocks, once they are both down at it, so that the clip goes round */
            GamePlayer *a = &game.players[0][9], *b = &game.players[1][9];
            for (int k = 0; k < 2; k++) for (int j = 0; j < GAME_TEAM_SIZE; j++) game.players[k][j].x += 60.0f * (k ? -1.0f : 1.0f);
            a->x = 70.0f; a->z = HW; b->x = 70.6f; b->z = HW + 0.45f; a->facing_x = 1.0f; b->facing_x = -1.0f; a->facing_z = b->facing_z = 0.0f; a->action = b->action = GAME_ACT_NONE;
            for (int k = 0; k < 2; k++) {
                AnimState *q = &as[k * GAME_TEAM_SIZE + 9]; const GamePlayer *z = &game.players[k][9];
                q->bodyYaw = q->faceYaw = yawOf(z->facing_x, z->facing_z); q->yawInit = 1; q->blend = 1.0f; q->clip = q->prevClip = C_IDLE; q->lastX = z->x; q->lastZ = z->z;
            }
            game.ball_team = game.ball_player = -1; game.ball.x = 70.35f; game.ball.z = HW; game.ball.height = GAME_BALL_REST;
            dir = 1.0f; lead = 1.6f; keep = 0.0f; length = 2.0f / FIGHT_ROCKS;
        }
        if (over) {     /* a man bent over it and the one at his back: two of his sways, so that they go round; or he lifts it */
            GamePlayer *a = &game.players[0][9], *b = &game.players[1][9];
            for (int k = 0; k < 2; k++) for (int j = 0; j < GAME_TEAM_SIZE; j++) game.players[k][j].x += 60.0f * (k ? -1.0f : 1.0f);
            game.ball_team = game.ball_player = -1; game.ball.x = 70.35f; game.ball.z = HW; game.ball.height = GAME_BALL_REST;
            a->x = game.ball.x - 0.42f; a->z = HW; b->x = lifts ? 40.0f : a->x - 0.62f; b->z = HW + 0.18f;
            for (int k = 0; k < 2; k++) {
                AnimState *q = &as[k * GAME_TEAM_SIZE + 9]; GamePlayer *z = &game.players[k][9];
                z->facing_x = 1.0f; z->facing_z = 0.0f; z->action = GAME_ACT_NONE;
                q->bodyYaw = q->faceYaw = yawOf(1.0f, 0.0f); q->yawInit = 1; q->blend = 1.0f; q->clip = q->prevClip = C_IDLE; q->lastX = z->x; q->lastZ = z->z;
            }
            game.scramble_team = 0; game.scramble_shield = 10; game.scramble_rival = 10; game.scramble_held = 0;
            dir = 1.0f; lead = lifts ? 0.9f : 1.5f; keep = lifts ? 0.5f : 0.0f; length = lifts ? 0.95f : 2.0f * SHIELD_SWAY; contact_at = lifts ? keep + LIFT_FLICK : -1.0f;
        }
        if (!strcmp(moves[m].name, "arms_up")) {       /* the other side's free, straight in front of the posts, and he is the full distance off it */
            GamePlayer *k = &game.players[1][10];
            k->x = 40.0f; k->z = HW; k->action = GAME_ACT_NONE;
            game.ball_team = 1; game.ball_player = 10; game.ball.x = k->x; game.ball.z = HW; game.restart_pending = 1; game.restart_type = GAME_RESTART_FREE;
            p->x = k->x - 13.4f; s->lastX = p->x; lead = 1.6f; length = ARMS_UP_SWAY;       /* one sway, so that it goes round */
        }
        if (chips) { game.ball_team = game.ball_player = -1; game.ball.height = GAME_BALL_REST; lead = 1.2f; keep = 0.35f; length = 0.85f; contact_at = keep + LIFT_FLICK; }
        if (gathers) { game.ball_team = game.ball_player = -1; game.ball.x = p->x + 20.0f; lead = 0.9f; keep = 0.3f; length = 0.85f; contact_at = keep + GATHER_MEETS; }
        if (meets) {
            game.ball_team = game.ball_player = -1; game.ball.x = p->x + 20.0f;
            for (int j = 0; j < GAME_TEAM_SIZE; j++) game.players[1][j].x = 20.0f;
            lead = 1.2f; keep = 0.45f; length = 0.75f;
        }
        if (stops || pushes) { for (int j = 0; j < GAME_TEAM_SIZE; j++) game.players[1][j].x = 20.0f; lead = 1.2f; keep = stops ? 0.25f : 0.30f; length = stops ? 1.15f : 0.70f; }
        if (crowd) { game.ball_team = game.ball_player = -1; game.ball.in_flight = 1; game.last_release_team = 0; game.last_release_player = 8; lead = 1.4f; keep = 0.60f; length = 0.70f; contact_at = keep; }
        if (bowls) { game.ball_team = game.ball_player = -1; game.ball.in_flight = 0; game.ball.x = p->x + 0.36f; game.ball.height = GAME_BALL_REST; lead = 1.2f; keep = 0.17f; length = 1.05f; }
        if (turned) { game.ball_team = game.ball_player = -1; game.ball.in_flight = 1; game.ball.x = p->x + 20.0f; lead = 1.4f; keep = 0.45f; length = 0.28f + game_action_duration(GAME_ACT_FALL) / 0.5f + 0.20f; }
        startx = p->x;
        if (m) fputc(',', f);
        fputs("{\"name\":", f); write_json_string(f, moves[m].name); fputs(",\"frames\":[", f);
        for (int i = 0; ; ++i) {
            float now = (float)i * dt - lead, t, w, px, pz, sp, face, toward, moving = 0.0f;
            int clip;
            Vector3 at, ball = { 0 };
            if (now >= length) break;
            game.restart_time = act == GAME_ACT_FREE_KICK ? fmaxf(0.0f, game_free_wait(&game) + now) : 0.0f;
            if (act && now >= 0.0f) {
                p->action = act; p->action_time = now; p->action_released = now >= contact;
                p->release_dx = act == GAME_ACT_HANDPASS ? dir * 0.80f : dir;
                p->release_dz = act == GAME_ACT_HANDPASS ? (moves[m].restart < 0 ? 0.60f : -0.60f) : 0.0f;       /* across him, one way or the other */
                p->release_speed = act == GAME_ACT_HANDPASS ? 12.0f : 27.0f; p->release_lift = low ? 3.8f : 7.0f;
                game.restart_pending = game.restart_pending && now < contact;
                if (now >= contact) { game.ball_team = game.ball_player = -1; if (contact_at < 0.0f) contact_at = now + keep; }
            }
            if (shot >= 0 && game.ball.in_flight) {
                SportsBallState b;
                memset(&b, 0, sizeof b);
                b.x = game.ball.x; b.y = game.ball.height; b.z = game.ball.z; b.vx = game.ball.velocity_x; b.vy = game.ball.velocity_y; b.vz = game.ball.velocity_z; b.in_flight = 1;
                if (i) sports_ball_step(&b, game_ball_params(), SPORTS_BALL_SURFACE_GRASS, dt, 0.5f);
                game.ball.x = b.x; game.ball.height = b.y; game.ball.z = b.z; game.ball.velocity_x = b.vx; game.ball.velocity_y = b.vy; game.ball.velocity_z = b.vz;
                if (now >= -0.5f * dt) {
                    p->action = GAME_ACT_DIVE;
                    game.ball.in_flight = 0;
                    if (shots[shot].held) { game.ball_team = 0; game.ball_player = 0; }
                }
            }
            if (shot >= 0 && p->action == GAME_ACT_DIVE) p->action_time = fmaxf(now, 0.0f);
            if (block) { GamePlayer *k = &game.players[1][10]; k->action = GAME_ACT_KICK; k->action_time = game_action_contact(GAME_ACT_KICK) + now; if (k->action_time < 0.0f) k->action = GAME_ACT_NONE; }
            if (up) {
                const float away = moves[m].speed;      /* he runs on the spot here, so the ball is placed as he sees it */
                p->jump_time = now > -0.42f && now < 0.28f ? 0.28f - now : 0.0f;
                p->palm_time = now >= 0.0f && now < GAME_PALM_FOLLOWS ? GAME_PALM_FOLLOWS - now : 0.0f;
                if (now < 0.0f) {
                    game.ball.velocity_x = away + 0.6f; game.ball.velocity_z = -11.0f; game.ball.velocity_y = -2.6f - GAME_BALL_GRAVITY * now * -1.0f;
                    game.ball.x = p->x + 0.20f + 0.6f * now; game.ball.z = p->z + 0.10f - 11.0f * now; game.ball.height = 2.36f - 2.6f * now - 0.5f * GAME_BALL_GRAVITY * now * now;
                } else {
                    if (game.event != GAME_EVENT_PALMED) { game.event = GAME_EVENT_PALMED; game.last_release_player = moves[m].idx; }
                    game.ball.velocity_x = 13.0f; game.ball.velocity_z = -2.0f; game.ball.velocity_y = -3.0f;
                    game.ball.x = p->x + 0.20f + (13.0f - away) * now; game.ball.z = p->z + 0.10f - 2.0f * now; game.ball.height = 2.36f - 3.0f * now;
                }
            }
            if (down) {
                GamePlayer *a = &game.players[0][9];
                float lies = 0.52f * game_action_duration(GAME_ACT_FALL);
                int other = moves[m].team ? 0 : 1;
                a->action = GAME_ACT_FALL; a->action_time = fminf(now + lead, lies);
                game.scramble_time = 2.0f / FIGHT_ROCKS + 0.40f - now;
                export_partner(other, 9, dt);
            }
            if (over) {
                game.scramble_time = lifts ? -now : 2.0f * SHIELD_SWAY + 0.60f - now;
                if (lifts && now >= 0.0f) {
                    p->action = now < game_action_duration(GAME_ACT_PICKUP) ? GAME_ACT_PICKUP : GAME_ACT_NONE; p->action_time = now;
                    game.pickup_team = now < 0.45f ? 0 : -1; game.pickup_player = now < 0.45f ? 9 : -1;
                    if (now >= 0.45f) { game.ball_team = 0; game.ball_player = 9; }
                }
                if (!lifts) export_partner(moves[m].team ? 0 : 1, 9, dt);
            }
            if (chips) {        /* he runs on the spot here, so the ball comes to him along the grass at his pace until he has his toe to it */
                game.ball.x = p->x + 0.44f + moves[m].speed * fmaxf(LIFT_FLICK - now, 0.0f);
                game.pickup_running = 1;
                if (now >= 0.0f) {
                    p->action = now < game_action_duration(GAME_ACT_PICKUP) ? GAME_ACT_PICKUP : GAME_ACT_NONE; p->action_time = now;
                    game.pickup_team = now < 0.45f ? 0 : -1; game.pickup_player = now < 0.45f ? 9 : -1;
                    if (now >= 0.45f) { game.ball_team = 0; game.ball_player = 9; }
                }
                if (s->liftKind == LIFT_CHIP && s->liftT < LIFT_FLICK) s->liftFrom = W(game.ball.x, BALL_R, game.ball.z);
            }
            if (gathers) {
                if (now < 0.0f) ballDrawPos = W(p->x + 0.62f, 0.45f, p->z);
                else { game.ball_team = 0; game.ball_player = 9; p->action = now + 0.20f < game_action_duration(GAME_ACT_CATCH) ? GAME_ACT_CATCH : GAME_ACT_NONE; p->action_time = 0.20f + now; }
            }
            if (meets) {        /* they come together at now = 0 */
                GamePlayer *q = &game.players[1][9];
                float side = taken ? 1.0f : -1.0f;       /* he goes in to his left, and is met on his right */
                q->x = p->x; q->z = p->z + side * (0.60f + 1.9f * fmaxf(-now, 0.0f) + (taken ? 0.9f : 0.5f) * fmaxf(now - 0.10f, 0.0f)); q->vel_x = moves[m].speed;
                p->shoulder_with = 10; q->shoulder_with = moves[m].idx + 1;
                p->shoulder_time = now > -0.28f ? fminf(0.34f - now, 0.62f) : 0.0f;
                p->shoulder_due = !taken && now < 0.0f;
                p->stumble_time = taken && now >= 0.0f ? fmaxf(0.60f - now, 0.0f) : 0.0f;
                p->shove_z = now >= 0.0f ? -side * fmaxf((taken ? 2.8f : 0.5f) - 7.0f * now, 0.0f) : 0.0f;
            }
            if (bowls) {
                p->action = now > -0.17f && now < 0.0f ? GAME_ACT_PICKUP : GAME_ACT_NONE; p->action_time = now + 0.17f;
                game.pickup_team = p->action == GAME_ACT_PICKUP ? 0 : -1; game.pickup_player = p->action == GAME_ACT_PICKUP ? 9 : -1;
                p->bowled_time = p->stumble_time = now >= 0.0f ? fmaxf(0.95f - now, 0.0f) : 0.0f; s->shoulderSide = 1.0f;
                if (now >= 0.0f) game.ball.x = p->x + 30.0f;
            }
            if (turned) {       /* the fall runs at half pace, as it does in a match (FALL_PACE in game.c) */
                float lying = 0.5f * (now - 0.28f);
                p->jump_time = now > -0.42f && now < 0.28f ? 0.28f - now : 0.0f;
                p->up_for = now < 0.0f;
                if (now < 0.0f) { game.ball.velocity_x = 2.0f; game.ball.velocity_z = -10.0f; game.ball.velocity_y = -3.5f - GAME_BALL_GRAVITY * now; game.ball.x = p->x + 0.12f + 2.0f * now; game.ball.z = p->z + 0.10f - 10.0f * now; game.ball.height = 2.42f - 3.5f * now - 0.5f * GAME_BALL_GRAVITY * now * now; }
                else { game.ball.x = p->x + 20.0f; game.ball.velocity_x = game.ball.velocity_z = 0.0f; }
                p->comes_down = now >= 0.0f && now < 0.28f;
                p->action = lying >= 0.0f && lying < game_action_duration(GAME_ACT_FALL) ? GAME_ACT_FALL : GAME_ACT_NONE; p->action_time = fmaxf(lying, 0.0f);
            }
            if (pushes) {       /* the man is on his left, and is put off him */
                GamePlayer *q = &game.players[1][9];
                q->x = p->x; q->z = p->z - 0.80f - 1.3f * fmaxf(now - GAME_PUSH_LANDS, 0.0f); q->vel_x = moves[m].speed; q->shoulder_time = 0.0f;
                p->push_with = 10; p->push_time = now > 0.0f && now < GAME_PUSH_LASTS ? now : 0.0f;
            }
            if (stops) {        /* in along z, and out to his left and back; he runs on the spot until he brakes */
                float u = Clamp((now - 0.40f) / 0.34f, 0.0f, 1.0f), a = -1.95f * u * u * (3.0f - 2.0f * u), v = now < 0.0f ? 0.0f : now < 0.40f ? 6.5f * (1.0f - now / 0.40f) : now < 0.57f ? 0.5f : 0.5f + 9.5f * (now - 0.57f);
                p->stop_time = now > 0.0f && now < 1.04f ? now : 0.0f;
                p->stop_in_x = 1.0f; p->stop_in_z = 0.0f; p->stop_out_x = cosf(1.95f); p->stop_out_z = -sinf(1.95f); p->stop_at_x = startx + 0.5f * 6.5f * 0.40f; p->stop_at_z = HW;
                p->facing_x = now < 0.40f ? 1.0f : cosf(a); p->facing_z = now < 0.40f ? 0.0f : sinf(a);
                p->x += p->facing_x * v * dt; p->z += p->facing_z * v * dt;
                moving = now < 0.0f ? moves[m].speed : 0.0f;
            }
            if (crowd) {
                const float away = fist ? 8.8f : 6.0f;
                p->jump_time = now > -0.42f && now < 0.28f ? 0.28f - now : 0.0f;
                p->up_for = now < 0.0f ? (fist ? 1 : 2) : 0; p->punch_down = !fist; p->punch_x = 1.0f; p->punch_z = 0.0f;
                p->punch_time = now >= 0.0f && now < GAME_PUNCH_FOLLOWS ? GAME_PUNCH_FOLLOWS - now : 0.0f;
                if (now < 0.0f) {       /* in over his right shoulder */
                    game.ball.velocity_x = 2.0f; game.ball.velocity_z = -10.0f; game.ball.velocity_y = -3.5f - GAME_BALL_GRAVITY * now;
                    game.ball.x = p->x + 0.12f + 2.0f * now; game.ball.z = p->z + 0.10f - 10.0f * now; game.ball.height = 2.42f - 3.5f * now - 0.5f * GAME_BALL_GRAVITY * now * now;
                } else {
                    game.event = fist ? GAME_EVENT_PUNCHED : GAME_EVENT_PALMED_DOWN; game.last_release_player = moves[m].idx;
                    game.ball.velocity_x = away; game.ball.velocity_z = 0.0f; game.ball.velocity_y = (fist ? 3.3f : -0.5f) - GAME_BALL_GRAVITY * now;
                    game.ball.x = p->x + 0.12f + away * now; game.ball.z = p->z + 0.10f; game.ball.height = 2.42f + (fist ? 3.3f : -0.5f) * now - 0.5f * GAME_BALL_GRAVITY * now * now;
                }
            }
            p->vel_x = moves[m].speed * dir; p->movement = moves[m].speed > 0.0f ? 0.8f : 0.0f;
            freeStance(s, moves[m].team, moves[m].idx, dt);
            keeperGoes(s, moves[m].team, moves[m].idx, dt);
            blockGoes(s, moves[m].team, moves[m].idx, dt);
            fightGoes(s, moves[m].team, moves[m].idx, dt);
            if (over || gathers || chips || bowls) liftGoes(s, moves[m].team, moves[m].idx, dt);
            if (chips && s->liftKind == LIFT_CHIP && s->liftT < LIFT_FLICK) s->liftFrom = W(game.ball.x, BALL_R, game.ball.z);
            px = p->x + s->freeX; pz = p->z + s->freeZ;
            sp = hypotf(px - s->lastX, pz - s->lastZ) / dt + (stops ? moving : moves[m].speed);
            s->prevSpeed = s->speed; s->speed = Lerp(s->speed, sp > 15.0f ? 0.0f : sp, 0.35f); s->accel = 0.0f;
            face = s->freeOn ? freeYaw(moves[m].team, moves[m].idx) : yawOf(p->facing_x, p->facing_z);
            fightFace(s, &face);
            s->bodyYaw += Clamp(wrapAngle(face - s->bodyYaw), -7.5f * dt, 7.5f * dt); s->faceYaw = face;
            { float vx = (px - s->lastX) / dt + (stops ? moving : moves[m].speed) * dir, vz = (pz - s->lastZ) / dt, cy = cosf(s->bodyYaw), sy = sinf(s->bodyYaw);
              s->localVx = vx * cy - vz * sy; s->localVz = vx * sy + vz * cy; s->desiredVx = s->localVx; s->desiredVz = s->localVz; }
            s->lastX = px; s->lastZ = pz;
            advanceGait(s, p, dt);
            desiredClip(moves[m].team, moves[m].idx, p, s, dt, &clip, &t);
            w = updatePoseBlend(s, clip, t, dt);
            sampleBlendedPose(s, clip, t, w);
            runGait(s, clip); shapeKick(s); if (up || crowd || turned) leapBody(s); balanceTorso(s, clip); shapeRunningTorso(s, clip, dt);
            if (stops) stopBody(s);
            cradleBall(s, clip); strikeHandpass(s); clearHandpassFingers(s); strikeFromHands(s, clip, dt); keeperSet(s, dt); armsUp(s, dt);
            if (pushes) { applyContactAndShieldPose(s, dt); holdOff(s); }
            if (bowls) bowledOver(s, dt);
            if (meets) { applyContactAndShieldPose(s, dt); shoulderArm(s); }
            if (s->saveOn) keeperSave(s);
            else { plantKickingBase(s, clip); strikeBall(s, clip); blockKick(s); if (down) fightBody(s); if (over || gathers || chips || bowls) liftBody(s); }
            if (turned) landOnBack(s, dt);
            shouldersFollow(s);
            s->poseValid = 1; s->poseClip = clip;
            if (now < -keep || (i & 1)) continue;       /* thirty a second */
            toward = yawOf(dir, 0.0f);
            at = Vector3RotateByAxisAngle((Vector3){ s->freeX + (stops ? p->x - startx : 0.0f), 0, s->freeZ + (stops ? p->z - HW : 0.0f) }, (Vector3){ 0, 1, 0 }, -toward);
            if (!first) fputc(',', f);
            first = 0; ++frames;
            fprintf(f, "{\"root\":[%.6g,%.6g,%.6g],\"ball\":", at.x, at.z, wrapAngle(s->bodyYaw - toward));
            if (game.ball_team == moves[m].team && game.ball_player == moves[m].idx) {
                ball = Vector3Subtract(carriedBall(moves[m].team, moves[m].idx), W(p->x, 0, p->z));
                ball = Vector3RotateByAxisAngle(ball, (Vector3){ 0, 1, 0 }, -toward);
                fprintf(f, "[%.6g,%.6g,%.6g]", ball.x, ball.y, ball.z);
            } else if (shot >= 0 && game.ball.in_flight) {
                ball = Vector3RotateByAxisAngle((Vector3){ game.ball.x - p->x, 0, game.ball.z - p->z }, (Vector3){ 0, 1, 0 }, -toward);
                fprintf(f, "[%.6g,%.6g,%.6g]", ball.x, game.ball.height, ball.z);
            } else if (shot >= 0 && s->saveOn && !s->saveGot && fabsf(now) < 0.6f * dt) {        /* on his palms */
                ball = Vector3Add((Vector3){ s->freeX, 0, s->freeZ }, Vector3RotateByAxisAngle(Vector3Scale(s->saveBall, bodySize(s)), (Vector3){ 0, 1, 0 }, s->bodyYaw));
                ball = Vector3RotateByAxisAngle(ball, (Vector3){ 0, 1, 0 }, -toward);
                fprintf(f, "[%.6g,%.6g,%.6g]", ball.x, ball.y, ball.z);
            } else if (block && s->blockOn > 0.0f && fabsf(now) < 0.6f * dt) {        /* on his palms */
                ball = Vector3RotateByAxisAngle(Vector3Subtract(s->blockAt, W(p->x, 0, p->z)), (Vector3){ 0, 1, 0 }, -toward);
                fprintf(f, "[%.6g,%.6g,%.6g]", ball.x, ball.y, ball.z);
            } else if (((up || crowd) && now < 0.5f * dt) || down || over || chips) {
                ball = touchedBall(W(game.ball.x, down || over || chips ? BALL_R : game.ball.height, game.ball.z));
                ball = Vector3RotateByAxisAngle(Vector3Subtract(ball, W(p->x, 0, p->z)), (Vector3){ 0, 1, 0 }, -toward);
                fprintf(f, "[%.6g,%.6g,%.6g]", ball.x, ball.y, ball.z);
            } else fputs("null", f);
            fputs(",\"pose\":", f); if (!write_pose(f, s->pose, model.boneCount)) { fclose(f); return 0; }
            fputc('}', f);
        }
        fprintf(f, "],\"contact\":%.4g}", contact_at);
        printf("move %s frames=%d contact=%.2f\n", moves[m].name, frames, contact_at);
    }
    fputs("]}\n", f);
    return fclose(f) == 0;
}

/* Scripted ball-carry/action samples with the frontend's torso and cradle
 * implementation. Bind rotations are supplied by a GLB-verified exporter. */
static int export_grip_poses(const char *asset, const char *out, const char *bindpath, float clearance, Vector3 sprintOffset, float follow, int replant, int coherent, float curl)
{
    static Transform bind[MAX_BONES];
    static const struct { const char *name; int clip,action; float speed,phase; } cases[]={
        {"stand",C_IDLE,GAME_ACT_NONE,0,.25f},{"jog-a",C_RUN_BALL,GAME_ACT_NONE,3,.2f},
        {"jog-b",C_RUN_BALL,GAME_ACT_NONE,3,.7f},{"sprint-a",C_RUN_BALL,GAME_ACT_NONE,7,.2f},
        {"sprint-b",C_RUN_BALL,GAME_ACT_NONE,7,.7f},{"solo-hold",C_SOLO,GAME_ACT_SOLO,3,.1f},
        {"solo-release",C_SOLO,GAME_ACT_SOLO,3,.45f},{"solo-return",C_SOLO,GAME_ACT_SOLO,3,.72f},
        {"solo-held",C_SOLO,GAME_ACT_SOLO,3,.95f},{"handpass",C_HAND_PASS,GAME_ACT_HANDPASS,3,.3f},
        {"catch",C_CATCH,GAME_ACT_CATCH,3,.8f},{"pickup",C_PICKUP,GAME_ACT_PICKUP,3,.8f}};
    static const char *finger_names[]={"index_01_l","middle_01_l","ring_01_l","pinky_01_l","thumb_01_l",
                                       "index_01_r","middle_01_r","ring_01_r","pinky_01_r","thumb_01_r"};
    static const int expected[]={22,23,25,24,26,27,28,30,29,31};
    AnimState *s=&as[9]; GamePlayer *p; FILE *f;
    if (!strcmp(asset,out) || !strcmp(bindpath,out) || !load_model_animation(asset)) return 0;
    if (!read_bind(bindpath,bind)) return 0;
    for (int k=0;k<10;++k) {
        char joint[32];
        if (findBone(finger_names[k])!=expected[k]) return 0;
        for (int j=2;j<=3;++j) {
            const char *suffix=strstr(finger_names[k],"_01_"); size_t prefix;
            if (!suffix) return 0;
            prefix=(size_t)(suffix-finger_names[k]);
            if (snprintf(joint,sizeof joint,"%.*s_%02d_%c",(int)prefix,finger_names[k],j,finger_names[k][strlen(finger_names[k])-1]) >= (int)sizeof joint ||
                findBone(joint)!=expected[k]+10*(j-1)) return 0;
        }
    }
    model.bindPose=bind; boneSpine=findBone("spine_03"); boneSpine1=findBone("spine_01");
    boneArmUL=findBone("upperarm_l"); boneArmUR=findBone("upperarm_r");
    boneArmLL=findBone("lowerarm_l"); boneArmLR=findBone("lowerarm_r");
    boneMidL=findBone("middle_01_l"); boneMidR=findBone("middle_01_r");
    if (boneSpine<0 || boneSpine1<0 || boneArmUL<0 || boneArmUR<0 || boneArmLL<0 || boneArmLR<0 || boneMidL<0 || boneMidR<0) return 0;
    loadGrip(asset);
    if (clearance>0) { if (!isfinite(clearance) || clearance<.012f || clearance>.06f) return 0; ballClear=clearance; }
    detectJogDirection(); detectJogHandProfile(); game_init(&game);
    game.ball_team=0; game.ball_player=9; p=&game.players[0][9];
    f=fopen(out,"wb"); if (!f) return 0;
    fprintf(f,"{\"format\":1,\"mode\":4,\"scenario\":\"scripted-grip\",\"clearance_m\":%.9g,\"bones\":[",ballClear);
    for (int b=0;b<model.boneCount;++b) { if (b) fputc(',',f); write_json_string(f,model.bones[b].name); }
    fputs("],\"frames\":[",f);
    for (int k=0;k<(int)(sizeof cases/sizeof cases[0]);++k) {
        Transform raw[MAX_BONES], input[MAX_BONES]; Vector3 center={0}; int hasCenter, cradleValid; float cw;
        memset(s,0,sizeof *s); s->speed=cases[k].speed; s->clip=cases[k].clip; s->prevClip=cases[k].clip; s->blend=1; s->handRelaxEnvelope=1;
        p->action=cases[k].action; p->action_time=cases[k].phase*game_action_duration(p->action); p->jump_time=0;
        sampleClip(cases[k].clip,clipLen(cases[k].clip)*cases[k].phase,s->pose);
        balanceTorso(s,cases[k].clip); memcpy(input,s->pose,sizeof(Transform)*(size_t)model.boneCount);
        jogHandRelax=0; relaxJogHands(s,cases[k].clip,1.f/30); if (coherent && cases[k].action==GAME_ACT_NONE && cases[k].speed>=5.96f) {
            if (!coherentGrip(s,cases[k].clip,sprintOffset) || (curl>0 && !flexCoherentFingers(s,curl))) { fclose(f); return 0; }
        } else diagnosticGrip(s,cases[k].clip,sprintOffset, cases[k].action==GAME_ACT_NONE && cases[k].speed>=5.96f ? follow : 0, replant);
        cw=cradleWeight(s); cradleValid=s->cradleValid;
        hasCenter=cradleValid && cases[k].action==GAME_ACT_NONE; if (hasCenter) center=s->cradleCenter;
        memcpy(raw,s->pose,sizeof(Transform)*(size_t)model.boneCount);
        memcpy(s->pose,input,sizeof(Transform)*(size_t)model.boneCount); s->handRelaxEnvelope=1; jogHandRelax=4;
        relaxJogHands(s,cases[k].clip,1.f/30); if (coherent && cases[k].action==GAME_ACT_NONE && cases[k].speed>=5.96f) {
            if (!coherentGrip(s,cases[k].clip,sprintOffset) || (curl>0 && !flexCoherentFingers(s,curl))) { fclose(f); return 0; }
        } else diagnosticGrip(s,cases[k].clip,sprintOffset, cases[k].action==GAME_ACT_NONE && cases[k].speed>=5.96f ? follow : 0, replant);
        if (memcmp(raw,s->pose,sizeof(Transform)*(size_t)model.boneCount) || cradleValid!=s->cradleValid ||
            (hasCenter && Vector3Distance(center,s->cradleCenter)>1e-6f)) { fclose(f); return 0; }
        if (k) fputc(',',f);
        fputs("{\"state\":",f); write_json_string(f,cases[k].name);
        fprintf(f,",\"cradle_weight\":%.9g,\"ball_radius\":%.9g,\"ball_center\":",cw,(float)BALL_R);
        if (hasCenter) fprintf(f,"[%.9g,%.9g,%.9g]",center.x,center.y,center.z); else fputs("null",f);
        fputs(",\"raw\":",f); if (!write_pose(f,raw,model.boneCount)) { fclose(f); return 0; }
        fputs(",\"adjusted\":",f); if (!write_pose(f,s->pose,model.boneCount)) { fclose(f); return 0; }
        fputc('}',f);
    }
    fputs("]}\n",f); if (fclose(f)) return 0;
    puts("grip_pose cases=12 exact_guard_noops=12 (scripted_cpu_pose_only)");
    UnloadModelAnimations(anims,animCount); return 1;
}

/* Synthetic moving player: one second warm-up then a one-second turn,
 * straight jog, sprint, jog and stop. Uses the renderer's matching and
 * raylib 5.5 blend helpers; no draw calls or simulation physics. */
static int export_turn_poses(const char *asset, const char *out, int fps, int apply_ik)
{
    FILE *f; AnimState *s = &as[9]; GamePlayer *p; float dt = 1.f/fps, face = 0;
    Transform raw[MAX_BONES];
    if ((fps != 30 && fps != 60) || !strcmp(asset, out) || !load_model_animation(asset)) return 0;
    detectJogDirection(); buildMotionDatabase(NULL);
    boneThighL = findBone("thigh_l"); boneThighR = findBone("thigh_r");
    boneCalfL = findBone("calf_l"); boneCalfR = findBone("calf_r");
    boneToeL = findBone("ball_l"); boneToeR = findBone("ball_r");
    boneSpine = findBone("spine_03"); boneSpine1 = findBone("spine_01");
    if (!motionReady || boneThighL < 0 || boneThighR < 0 || boneCalfL < 0 || boneCalfR < 0) return 0;
    f = fopen(out, "wb"); if (!f) return 0;
    game_init(&game); game.ball_team = -1; game.ball_player = -1;
    p = &game.players[0][9]; p->action = GAME_ACT_NONE; p->jump_time = 0;
    memset(s, 0, sizeof *s); s->speed = 3.0f; s->clip = C_JOG; s->prevClip = C_JOG;
    s->blend = 1.0f; s->yawInit = 1; poseFar = 0;
    fprintf(f, "{\"format\":1,\"fps\":%d,\"warmup_seconds\":1,\"ik\":%s,\"scenario\":\"turn-transition\",\"bones\":[", fps, apply_ik ? "true" : "false");
    for (int b = 0; b < model.boneCount; ++b) { if (b) fputc(',', f); write_json_string(f, model.bones[b].name); }
    fputs("],\"frames\":[", f);
    for (int step = 0; step < fps*6; ++step) {
        float now = (float)step/fps, targetSpeed, err, maxw, t, w; int clip;
        targetSpeed = now < 2.5f ? 3.0f : now < 3.5f ? 5.2f : now < 4.5f ? 3.0f : 0.0f;
        if (now >= 1.0f && now < 2.0f) face += 3.0f*dt;
        p->x += sinf(face)*targetSpeed*dt; p->z += cosf(face)*targetSpeed*dt;
        s->prevSpeed = s->speed; s->speed = Lerp(s->speed, targetSpeed, .35f);
        s->accel = (s->speed - s->prevSpeed)/dt; s->lastX = p->x; s->lastZ = p->z;
        s->signedTurnRate = wrapAngle(face - s->faceYaw)/dt;
        s->turnRate = fabsf(s->signedTurnRate); s->faceYaw = face;
        err = wrapAngle(face - s->bodyYaw); maxw = (s->turnRate > 2 ? 4.f : 7.5f)*dt;
        s->bodyYaw += Clamp(err, -maxw, maxw); err = wrapAngle(face - s->bodyYaw);
        if (err > .45f) s->bodyYaw = face-.45f;
        if (err < -.45f) s->bodyYaw = face+.45f;
        desiredClip(0, 9, p, s, dt, &clip, &t);
        matchGaitTransition(s, clip, &t);
        w = updatePoseBlend(s, clip, t, dt);
        sampleBlendedPose(s, clip, t, w);
        balanceTorso(s, clip);
        memcpy(raw, s->pose, sizeof(Transform)*(size_t)model.boneCount);
        if (apply_ik) { lengthenStride(s); plantFeet(s, dt); }
        coordinateTurn(s);
        { Transform after[MAX_BONES];
          memcpy(after, s->pose, sizeof(Transform)*(size_t)model.boneCount);
          memcpy(s->pose, raw, sizeof(Transform)*(size_t)model.boneCount);
          coordinateTurn(s);
          memcpy(raw, s->pose, sizeof(Transform)*(size_t)model.boneCount);
          memcpy(s->pose, after, sizeof(Transform)*(size_t)model.boneCount);
        }
        if (step < fps) continue;
        if (step > fps) fputc(',', f);
        fprintf(f, "{\"clip\":"); write_json_string(f, CLIP_NAMES[clip]);
        fprintf(f, ",\"blend\":%.9g,\"turn_rate\":%.9g,\"raw\":", s->blend, s->turnRate);
        if (!write_pose(f, raw, model.boneCount)) { fclose(f); return 0; }
        fputs(",\"adjusted\":", f);
        if (!write_pose(f, s->pose, model.boneCount)) { fclose(f); return 0; }
        fputc('}', f);
    }
    fputs("]}\n", f); if (fclose(f)) return 0;
    UnloadModelAnimations(anims, animCount); return 1;
}

/* Validate dedicated bounce clip (clipBounce >= 0), banked sprint/turn lean,
 * and blended shielding / tackle / shoulder-barge stumble reactions. */
static int validate_bounce_lean_and_contact(void)
{
    AnimState *s = &as[9];
    GamePlayer *p;
    float dur = game_action_duration(GAME_ACT_BOUNCE), minBallY = 99.0f;
    float maxBank = 0.0f, maxShield = 0.0f, maxContact = 0.0f;
    if (clipBounce < 0) return 0;
    boneThighL = findBone("thigh_l"); boneThighR = findBone("thigh_r");
    boneCalfL = findBone("calf_l"); boneCalfR = findBone("calf_r");
    boneSpine = findBone("spine_03"); boneSpine1 = findBone("spine_01");
    if (boneThighL < 0 || boneThighR < 0 || boneCalfL < 0 || boneCalfR < 0 || boneSpine < 0 || boneSpine1 < 0) return 0;
    model.bindPose = ANIM_POSES(anims[0])[0];
    game_init(&game); game.ball_team = 0; game.ball_player = 9;
    p = &game.players[0][9];

    /* 1. Bounce clip at standing and running speeds, verifying no knee flips and ground ball drop. */
    for (int spdIdx = 0; spdIdx < 2; ++spdIdx) {
        float spd = spdIdx ? 4.5f : 0.4f;
        memset(s, 0, sizeof *s);
        s->speed = spd; s->yawInit = 1;
        p->action = GAME_ACT_BOUNCE;
        for (int step = 0; step <= 20; ++step) {
            int clip; float t, w;
            Vector3 cb, hipL, kneeL, hipR, kneeR;
            p->action_time = dur * ((float)step / 20.0f);
            desiredClip(0, 9, p, s, 1.0f / 30.0f, &clip, &t);
            if (!s->useBounce || clip != ACTION_CLIPS[GAME_ACT_BOUNCE].clip) {
                fprintf(stderr, "bounce_check fail: useBounce=%d clip=%d expected=%d\n", s->useBounce, clip, ACTION_CLIPS[GAME_ACT_BOUNCE].clip);
                return 0;
            }
            poseOverride = (s->useBounce && clipBounce >= 0 && clip == C_IDLE) ? clipBounce : -1;
            w = updatePoseBlend(s, clip, t, 1.0f / 30.0f);
            sampleBlendedPose(s, clip, t, w);
            poseOverride = -1;
            if (!finite3(s->pose[boneHead].translation) || !finite3(s->pose[bonePelvis].translation)) return 0;
            hipL = s->pose[boneThighL].translation; kneeL = s->pose[boneCalfL].translation;
            hipR = s->pose[boneThighR].translation; kneeR = s->pose[boneCalfR].translation;
            if (kneeL.z - hipL.z < -0.25f || kneeR.z - hipR.z < -0.25f) {
                fprintf(stderr, "bounce_check knee flip step=%d dL=%.3f dR=%.3f\n", step, kneeL.z - hipL.z, kneeR.z - hipR.z);
                return 0;
            }
            cb = carriedBall(0, 9);
            if (cb.y < minBallY) minBallY = cb.y;
        }
    }
    if (minBallY > BALL_R + 0.04f) {
        fprintf(stderr, "bounce_check minBallY=%.4f\n", minBallY);
        return 0;
    }

    /* 2. Dynamic turn banking & sprint acceleration lean. */
    p->action = GAME_ACT_NONE; p->jump_time = 0.0f; p->stumble_time = 0.0f; p->shielding = 0;
    memset(s, 0, sizeof *s);
    s->speed = 5.5f; s->accel = 2.6f; s->signedTurnRate = 2.8f; s->turnRate = 2.8f;
    s->clip = C_RUN_BALL; s->prevClip = C_RUN_BALL; s->blend = 1.0f; s->yawInit = 1;
    for (int step = 0; step < 10; ++step) {
        Vector3 pel;
        sampleClip(C_RUN_BALL, (float)step * 0.03f, s->pose);
        pel = s->pose[bonePelvis].translation;
        shapeRunningTorso(s, C_RUN_BALL, 1.0f / 30.0f);
        if (!finite3(s->pose[boneHead].translation) ||
            Vector3Distance(pel, s->pose[bonePelvis].translation) > 1e-6f) return 0;
        if (fabsf(s->turnBank) > maxBank) maxBank = fabsf(s->turnBank);
    }
    if (maxBank < 0.05f || maxBank > 0.25f) return 0;

    /* 3. Blended shielding, tackle & shoulder-barge stumble reactions. */
    memset(s, 0, sizeof *s);
    s->speed = 3.2f; s->clip = C_RUN_BALL; s->prevClip = C_RUN_BALL; s->blend = 1.0f; s->yawInit = 1;
    for (int step = 0; step < 12; ++step) {
        p->shielding = (step < 6);
        p->stumble_time = (step >= 6) ? 0.35f - (float)(step - 6) * 0.04f : 0.0f;
        p->action = (step >= 9) ? GAME_ACT_TACKLE : GAME_ACT_NONE;
        p->action_time = (step >= 9) ? 0.18f : 0.0f;
        if (p->action == GAME_ACT_TACKLE || p->stumble_time > 0.0f) {
            float px = p->x, pz = p->z, yaw = s->bodyYaw;
            game.players[1][9].x = px + 0.8f; game.players[1][9].z = pz + 0.2f;
            syncPairedContact(s, 0, 9, &px, &pz, &yaw);
        }
        sampleClip(C_RUN_BALL, 0.15f, s->pose);
        applyContactAndShieldPose(s, 1.0f / 30.0f);
        if (!finite3(s->pose[boneHead].translation) || !finite3(s->pose[boneSpine].translation)) return 0;
        if (s->shieldWeight > maxShield) maxShield = s->shieldWeight;
        if (s->contactWeight > maxContact) maxContact = s->contactWeight;
    }
    if (maxShield < 0.5f || maxContact < 0.5f) return 0;
    printf("bounce_lean_contact clipBounce=%d min_ball_y=%.4f max_bank=%.4f max_shield=%.3f max_contact=%.3f\n",
           clipBounce, minBallY, maxBank, maxShield, maxContact);
    return 1;
}

typedef struct {
    GameState g;
    AnimState s;
    AMSyncTraceWriter trace;
    int is_bounce;
    int prev_action;
    int action_samples;
    int pose_samples;
    int release_count;
    int cur_frame;
} GFCaptureAdapter;

static void gf_adapter_on_release(const GameState *g, int team, int player, int action, void *user)
{
    GFCaptureAdapter *ad = (GFCaptureAdapter *)user;
    char meta[192];
    if (!ad || team != 0 || player != 9) return;
    ad->release_count++;
    snprintf(meta, sizeof meta, "{\"holder_team\": %d, \"holder_player\": %d, \"in_flight\": %d}",
             g->ball_team, g->ball_player, g->ball.in_flight);
    am_sync_trace_add_event(&ad->trace, ad->cur_frame, (double)ad->cur_frame / 30.0,
                            "release", action == GAME_ACT_HANDPASS ? "handpass" : "kick",
                            team, player, meta);
}

static int gf_adapter_init(void *ctx, const AMCaptureConfig *cfg)
{
    GFCaptureAdapter *ad = (GFCaptureAdapter *)ctx;
    const char *exp_json;
    memset(ad, 0, sizeof *ad);
    ad->is_bounce = (cfg->scenario_id && strcmp(cfg->scenario_id, "moving_bounce") == 0);
    ad->prev_action = GAME_ACT_NONE;
    useMeshy = (cfg->mode_id && strcmp(cfg->mode_id, "fallback") == 0) ? 0 : 1;
    bounceReview = ad->is_bounce;
    haveModel = 1;
    detectContacts();
    detectJogDirection();
    initActionMetadata();
    buildMotionDatabase(NULL);
    buildActionDatabase();

    game_init(&ad->g);
    ad->g.enforce_three_v_three = 0;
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
    ad->g.on_release = gf_adapter_on_release;
    ad->g.user = ad;
    game_select_player(&ad->g, 9);

    memset(&ad->s, 0, sizeof ad->s);
    ad->s.clip = C_IDLE;
    ad->s.prevClip = -1;
    ad->s.blend = 1.0f;
    ad->s.lastX = ad->g.players[0][9].x;
    ad->s.lastZ = ad->g.players[0][9].z;

    if (ad->is_bounce) {
        exp_json =
            "{\"max_tick_gap\": 1, \"max_time_skew_s\": 0.0025, "
            "\"require_unique_sample_ids\": true, \"require_unique_sim_ticks\": true, "
            "\"min_pose_drawn_ratio\": 1.0, "
            "\"required_events\": ["
            "{\"event_type\": \"action_start\", \"action\": \"bounce\", \"min_count\": 1, \"max_count\": 1}, "
            "{\"event_type\": \"action_end\", \"action\": \"bounce\", \"min_count\": 1, \"max_count\": 1}"
            "], "
            "\"contact_windows\": ["
            "{\"event_type\": \"action_start\", \"action\": \"bounce\", \"joint\": \"right_wrist\", "
            "\"min_offset_s\": 0.0, \"max_offset_s\": 0.04, \"max_dist_m\": 0.28, \"require_sample_in_window\": true}, "
            "{\"event_type\": \"action_end\", \"action\": \"bounce\", \"joint\": \"right_wrist\", "
            "\"min_offset_s\": -0.04, \"max_offset_s\": 0.04, \"max_dist_m\": 0.35, \"require_sample_in_window\": true}"
            "]}";
    } else {
        exp_json =
            "{\"max_tick_gap\": 1, \"max_time_skew_s\": 0.0025, "
            "\"require_unique_sample_ids\": true, \"require_unique_sim_ticks\": true, "
            "\"min_pose_drawn_ratio\": 1.0, "
            "\"required_events\": ["
            "{\"event_type\": \"action_start\", \"action\": \"handpass\", \"min_count\": 1, \"max_count\": 1}, "
            "{\"event_type\": \"release\", \"action\": \"handpass\", \"min_count\": 1, \"max_count\": 1}"
            "], "
            "\"contact_windows\": ["
            "{\"event_type\": \"action_start\", \"action\": \"handpass\", \"joint\": \"right_wrist\", "
            "\"min_offset_s\": 0.0, \"max_offset_s\": 0.04, \"max_dist_m\": 0.32, \"require_sample_in_window\": true}, "
            "{\"event_type\": \"release\", \"action\": \"handpass\", \"joint\": \"right_wrist\", "
            "\"min_offset_s\": -0.04, \"max_offset_s\": 0.04, \"max_dist_m\": 0.45, \"require_sample_in_window\": true}"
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

static void gf_adapter_input(void *ctx, int frame, AMCaptureInputFrame *out)
{
    GFCaptureAdapter *ad = (GFCaptureAdapter *)ctx;
    GameInput gi;
    bounceReview = ad->is_bounce;
    gi = carryReviewInput(frame);
    out->move_x = gi.move_x;
    out->move_z = gi.move_z;
    out->sprint = gi.sprint;
    out->pass_btn = gi.handpass;
    out->shoot_btn = gi.kick;
    out->secondary_btn = gi.bounce;
}

static int gf_adapter_step(void *ctx, int frame, const AMCaptureInputFrame *in, float dt)
{
    GFCaptureAdapter *ad = (GFCaptureAdapter *)ctx;
    GameInput gi = {0};
    int ev_logged = 0;
    int releases_before = ad->release_count;
    const GamePlayer *p;
    gi.move_x = in->move_x;
    gi.move_z = in->move_z;
    gi.sprint = in->sprint;
    gi.handpass = in->pass_btn;
    gi.kick = in->shoot_btn;
    gi.bounce = in->secondary_btn;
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
        const char *aname = p->action == GAME_ACT_BOUNCE ? "bounce" :
                            p->action == GAME_ACT_HANDPASS ? "handpass" : "none";
        char meta[192];
        snprintf(meta, sizeof meta, "{\"holder_team\": %d, \"holder_player\": %d, \"in_flight\": %d}",
                 ad->g.ball_team, ad->g.ball_player, ad->g.ball.in_flight);
        if (ad->prev_action == GAME_ACT_NONE && p->action != GAME_ACT_NONE) {
            am_sync_trace_add_event(&ad->trace, frame, (double)frame / 30.0,
                                    "action_start", aname, 0, 9, meta);
            ev_logged++;
        } else if (ad->prev_action != GAME_ACT_NONE && p->action == GAME_ACT_NONE) {
            const char *pname = ad->prev_action == GAME_ACT_BOUNCE ? "bounce" :
                                ad->prev_action == GAME_ACT_HANDPASS ? "handpass" : "none";
            am_sync_trace_add_event(&ad->trace, frame, (double)frame / 30.0,
                                    "action_end", pname, 0, 9, meta);
            ev_logged++;
        }
    }
    if (ad->is_bounce && p->action == GAME_ACT_BOUNCE) {
        ad->action_samples++;
        if (ad->g.ball_team != 0 || ad->g.ball_player != 9 || ad->g.ball.in_flight) return -1;
    }
    ad->prev_action = p->action;
    return ev_logged;
}

static int gf_adapter_pose(void *ctx, int frame, int sim_tick, double sim_time)
{
    GFCaptureAdapter *ad = (GFCaptureAdapter *)ctx;
    const GamePlayer *p = &ad->g.players[0][9];
    AnimState *s = &ad->s;
    GameState savedGame = game;
    int clip = C_IDLE;
    float t = 0.0f;
    float dt = 1.0f / 30.0f;
    float yaw;
    Vector3 lw, rw, ball;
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
    {
        float w = updatePoseBlend(s, clip, t, dt);
        sampleBlendedPose(s, clip, t, w);
        balanceTorso(s, clip);
        if (bonePelvis >= 0) {
            float targetY = s->pose[bonePelvis].translation.y;
            float smoothY = targetY;
            if (dt > 0.0f && s->hipInertialY.active &&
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
        cradleBall(s, clip);
        strikeHandpass(s);
        clearHandpassFingers(s);
        lengthenStride(s);
        plantFeet(s, dt);
        coordinateTurn(s);
        s->poseValid = 1;
        s->poseClip = clip;
    }
    worldDrawSerial++;
    s->poseDrawSerial = worldDrawSerial;

    yaw = poseYaw(s, p);
    lw = boneWorld(s, boneHandL, p->x, p->z, yaw);
    rw = boneWorld(s, boneHandR, p->x, p->z, yaw);
    if (game.ball_team == 0 && game.ball_player == 9) {
        as[9] = *s;
        ball = carriedBall(0, 9);
    } else {
        ball = W(game.ball.x, game.ball.height, game.ball.z);
    }
    game = savedGame;

    if (ad->is_bounce && p->action == GAME_ACT_BOUNCE) ad->pose_samples++;
    /* Keep actor, prop and joints in the same centered render-world frame.
     * The simulation's raw pitch coordinates are not render-world coordinates. */
    ap[0] = p->x - HL; ap[1] = 0.0f; ap[2] = p->z - HW;
    pp[0] = ball.x; pp[1] = ball.y; pp[2] = ball.z;
    snprintf(jbuf, sizeof jbuf,
             "{\"left_wrist\": [%.4f, %.4f, %.4f], \"right_wrist\": [%.4f, %.4f, %.4f]}",
             lw.x, lw.y, lw.z, rw.x, rw.y, rw.z);
    if (ad->trace.active) {
        am_sync_trace_add_sample(&ad->trace, sim_tick, sim_time, 1, s->poseClip, s->t, ap, pp, jbuf);
    }
    (void)frame;
    return 1;
}

static int gf_adapter_eval(void *ctx, int frames_executed)
{
    GFCaptureAdapter *ad = (GFCaptureAdapter *)ctx;
    int ok = 1;
    if (frames_executed != 150) ok = 0;
    if (ad->is_bounce) {
        if (ad->action_samples < 2 || ad->pose_samples != ad->action_samples ||
            ad->g.players[0][9].action == GAME_ACT_BOUNCE)
            ok = 0;
    } else {
        if (ad->release_count != 1) ok = 0;
    }
    if (ad->trace.active) am_sync_trace_close(&ad->trace);
    return ok ? 0 : 1;
}

static int run_capture_harness_cli(int argc, char **argv)
{
    const char *asset = "assets/models/gaelic_player.glb";
    const char *scenario = "moving_bounce";
    const char *mode = "default";
    const char *trace_path = NULL;
    const char *artifact_dir = NULL;
    AMCaptureConfig cfg;
    AMCaptureHooks hooks;
    AMCaptureStats stats;
    GFCaptureAdapter ad;
    int rc;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--model") == 0 && i + 1 < argc) asset = argv[++i];
        else if (strcmp(argv[i], "--scenario") == 0 && i + 1 < argc) scenario = argv[++i];
        else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) mode = argv[++i];
        else if (strcmp(argv[i], "--trace") == 0 && i + 1 < argc) trace_path = argv[++i];
        else if (strcmp(argv[i], "--artifacts") == 0 && i + 1 < argc) artifact_dir = argv[++i];
    }
    if (!load_model_animation(asset)) {
        fprintf(stderr, "Capture harness: failed to load model %s\n", asset);
        return 1;
    }
    am_capture_config_init(&cfg, "gaelic_football", scenario, mode, 30, 150);
    cfg.trace_path = trace_path;
    cfg.artifact_dir = artifact_dir;
    memset(&hooks, 0, sizeof hooks);
    hooks.init_scenario = gf_adapter_init;
    hooks.input_for_frame = gf_adapter_input;
    hooks.step_sim = gf_adapter_step;
    hooks.capture_pose = gf_adapter_pose;
    hooks.evaluate_acceptance = gf_adapter_eval;
    hooks.user_ctx = &ad;
    rc = am_capture_run(&cfg, &hooks, &stats);
    printf("capture_harness client=gaelic_football scenario=%s mode=%s frames=%d samples=%d passed=%d\n",
           scenario, mode, stats.frames_executed, stats.pose_samples, stats.acceptance_passed);
    UnloadModelAnimations(anims, animCount);
    return rc;
}

int main(int argc, char **argv)
{
    const char *asset, *cache;
    ActionClip legacyKick = ACTION_CLIPS[GAME_ACT_KICK];
    if (argc == 4 && !strcmp(argv[1], "--export-contract-pose")) {
        if (!export_contract_pose(argv[2], argv[3])) { fprintf(stderr, "Contract pose export failed\n"); return 1; }
        return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "--capture-harness")) {
        return run_capture_harness_cli(argc, argv);
    }
    if (argc == 5 && !strcmp(argv[1], "--ground-hands")) return ground_hands(argv[2], argv[3], atoi(argv[4])) ? 0 : 1;
    if (argc == 5 && !strcmp(argv[1], "--export-moves")) return export_moves(argv[2], argv[3], argv[4]) ? 0 : 1;
    if ((argc==5 || argc==6 || argc==9 || argc==10 || argc==11 || argc==12 || argc==13) && !strcmp(argv[1],"--export-grip-poses")) {
        float clearance=0, follow=0, curl=0; Vector3 offset={0}; char *end=NULL; int replant=0, coherent=0;
        if (argc>=6) { clearance=strtof(argv[5],&end); if (end==argv[5] || *end || !isfinite(clearance) || clearance<.012f || clearance>.06f) { fprintf(stderr,"Invalid grip clearance\n"); return 1; } }
        if (argc>=9) {
            float *components[]={&offset.x,&offset.y,&offset.z};
            for (int i=0;i<3;++i) {
                *components[i]=strtof(argv[6+i],&end);
                if (end==argv[6+i] || *end || !isfinite(*components[i]) || fabsf(*components[i])>.20f) { fprintf(stderr,"Invalid sprint offset\n"); return 1; }
            }
        }
        if (argc>=10) {
            follow=strtof(argv[9],&end);
            if (end==argv[9] || *end || !isfinite(follow) || follow<0 || follow>1) { fprintf(stderr,"Invalid finger follow\n"); return 1; }
        }
        if (argc>=11) {
            if (strcmp(argv[10],"0") && strcmp(argv[10],"1")) { fprintf(stderr,"Invalid finger replant\n"); return 1; }
            replant=argv[10][0]=='1';
            if (replant && follow<=0) { fprintf(stderr,"Finger replant requires follow\n"); return 1; }
        }
        if (argc>=12) {
            if (strcmp(argv[11],"0") && strcmp(argv[11],"1")) { fprintf(stderr,"Invalid coherent flag\n"); return 1; }
            coherent=argv[11][0]=='1';
            if (coherent && (follow>0 || replant)) { fprintf(stderr,"Coherent pose cannot use follow or replant\n"); return 1; }
        }
        if (argc==13) {
            curl=strtof(argv[12],&end);
            if (end==argv[12] || *end || !isfinite(curl) || curl<0 || curl>3 || (curl>0 && !coherent)) { fprintf(stderr,"Invalid coherent curl\n"); return 1; }
        }
        if (!export_grip_poses(argv[2],argv[3],argv[4],clearance,offset,follow,replant,coherent,curl)) { fprintf(stderr,"Grip pose export failed\n"); return 1; }
        return 0;
    }
    if (argc == 5 && !strcmp(argv[1], "--export-hand-transition")) {
        char *end; long fps=strtol(argv[4],&end,10);
        if (*end || (fps!=30 && fps!=60) || !export_hand_transition(argv[2],argv[3],(int)fps)) {
            fprintf(stderr,"Hand transition export failed\n"); return 1;
        }
        return 0;
    }
    if (argc == 6 && !strcmp(argv[1], "--export-hand-poses")) {
        char *endMode, *endFps; long mode=strtol(argv[4],&endMode,10), fps=strtol(argv[5],&endFps,10);
        if (*endMode || *endFps || mode < 0 || mode > 4 || (fps != 30 && fps != 60) ||
            !export_hand_poses(argv[2],argv[3],(int)mode,(int)fps)) {
            fprintf(stderr,"Hand pose export failed\n"); return 1;
        }
        return 0;
    }
    if ((argc == 5 || argc == 6) && !strcmp(argv[1], "--export-turn-poses")) {
        char *end; long fps = strtol(argv[4], &end, 10);
        if (*end || (fps != 30 && fps != 60) || (argc == 6 && strcmp(argv[5], "--no-ik")) ||
            !export_turn_poses(argv[2], argv[3], (int)fps, argc == 5)) {
            fprintf(stderr, "Turn pose export failed\n"); return 1;
        }
        return 0;
    }
    if (argc == 6 || argc == 7) {
        if (!strcmp(argv[1], "--export-jog-poses") &&
            (argc == 6 || !strcmp(argv[6], "--no-ik"))) {
            char *endSpeed, *endFps;
            float speed = strtof(argv[4], &endSpeed); long fps = strtol(argv[5], &endFps, 10);
            if (*endSpeed || *endFps || (fps != 30 && fps != 60) ||
                !export_jog_poses(argv[2], argv[3], speed, (int)fps, argc == 6)) {
                fprintf(stderr, "Jog pose export failed\n"); return 1;
            }
            return 0;
        }
    }
    if (argc != 3) { fprintf(stderr, "Usage: motion_headless MODEL.glb OUTPUT.gfmotion\n"); return 2; }
    asset = argv[1]; cache = argv[2];
    { size_t len = strlen(asset); if (len < 4 || strcmp(asset + len - 4, ".glb")) {
        fprintf(stderr, "Only self-contained .glb models are supported.\n"); return 2;
    } }
    if (!load_model_animation(asset)) { fprintf(stderr, "Invalid or unsupported model animations: %s\n", asset); return 1; }
    if (!validate_meshy_mappings()) { fprintf(stderr, "Meshy mapping validation failed\n"); return 1; }
    applyKickTakePolicy();
    detectContacts(); detectJogDirection();
    for (int i = 0; i < MESHY_ACTION_COUNT; ++i) {
        const MeshyAction *m = &MESHY_ACTIONS[i];
        if (m->contactBy && clipIdx[C_MZ_0 + i] >= 0)
            printf("meshy_detected action=%d contact=%.3f duration=%.3f clip_contact=%.3f\n",
                   m->action, game_action_contact(m->action), game_action_duration(m->action), actionContactClip[m->action]);
    }
    printf("jog_playback=%s\n", reverseJog ? "reversed" : "authored");
    initActionMetadata(); buildMotionDatabase(NULL); buildActionDatabase();
    if (!motionReady || !actionReady || !actionMeta[GAME_ACT_SOLO].action || !actionMeta[GAME_ACT_HANDPASS].action) {
        fprintf(stderr, "Could not bake gait and both action databases\n"); return 1;
    }
    referenceGait = motionDb; referenceActions = actionDb;
    if (!mm_cache_save(cache, asset, MOTION_RAYLIB_VERSION, &motionDb, &actionDb)) {
        fprintf(stderr, "Could not write cache: %s\n", cache); return 1;
    }
    buildMotionDatabase(cache);
    if (!actionCacheLoaded || !motionCacheMatchesModel() || !same_rows(&motionDb, &referenceGait) ||
        !same_rows(&actionDb, &referenceActions)) { fprintf(stderr, "Cache round trip failed\n"); return 1; }
    printf("model=%s bones=%d clips=%d gait_rows=%d action_rows=%d cache_roundtrip=ok\n",
           asset, model.boneCount, animCount, motionDb.count, actionDb.count);
    for (int a = 1; a < GAME_ACT_COUNT; ++a) {
        if (!actionMeta[a].action) continue;
        printf("action_meta action=%d clip=%s limb=%d start=%.3f contact=%.3f end=%.3f rate=%.3f\n",
               a, CLIP_NAMES[actionMeta[a].clip], actionMeta[a].limb, actionMeta[a].start,
               actionMeta[a].contact, actionMeta[a].end, actionMeta[a].rate);
    }
    /* Coverage gate: every action that claims matcher support must have an
     * authored segment, a detected contact and at least one entry row. Without
     * this the search can quietly fall back to the ordinary selector forever. */
    for (unsigned i = 0; i < sizeof(motionActions)/sizeof(motionActions[0]); ++i) {
        int a = motionActions[i], rows = 0;
        for (int r = 0; r < actionDb.count; ++r) if (actionDb.rows[r].action == a) ++rows;
        printf("action_coverage action=%s entries=%d meta=%d\n", action_label(a), rows, actionMeta[a].action != 0);
        if (!actionMeta[a].action || rows <= 0) {
            fprintf(stderr, "Action coverage failed for %s\n", action_label(a));
            return 1;
        }
    }
    /* Any action the rules synchronise to a contact must be in the list above.
     * Trigger-resolved actions (contact 0) are deliberately not: they have no
     * wind-up to stretch, so they stay on the ordinary selector. */
    for (int a = 1; a < GAME_ACT_COUNT; ++a) {
        if (game_action_contact(a) <= 0.0f) continue;
        if (actionMeta[a].action) continue;
        fprintf(stderr, "Deadline action %d has no entry metadata\n", a);
        return 1;
    }
    if (!validate_jog_playback() || !validate_pose_blend() || !validate_locomotion_transition() || !validate_trajectory_match_ab() || !validate_authored_trajectory_rows() || !report_jog_motion() || !validate_old_cache_fallback(cache) || !validate_late_observation() ||
        !validate_offscreen_release(1.f/60.f, 0) || !validate_offscreen_release(1.f/30.f, 0) ||
        !validate_offscreen_release(1.f/60.f, 1) || !validate_offscreen_release(1.f/30.f, 1) ||
        !validate_action(GAME_ACT_HANDPASS, 1.f/60.f) || !validate_action(GAME_ACT_HANDPASS, 1.f/30.f) ||
        !validate_action(GAME_ACT_SOLO, 1.f/60.f) || !validate_action(GAME_ACT_SOLO, 1.f/30.f) ||
        !validate_action(GAME_ACT_KICK, 1.f/60.f) || !validate_action(GAME_ACT_KICK, 1.f/30.f) ||
        !validate_action(GAME_ACT_FREE_KICK, 1.f/60.f) || !validate_action(GAME_ACT_FREE_KICK, 1.f/30.f) ||
        !validate_action(GAME_ACT_KICKOUT, 1.f/60.f) || !validate_action(GAME_ACT_KICKOUT, 1.f/30.f) ||
        !validate_action(GAME_ACT_GROUND_KICK, 1.f/60.f) || !validate_action(GAME_ACT_GROUND_KICK, 1.f/30.f) ||
        !validate_release_contacts() || !validate_action_review_fixtures() ||
        !validate_interruption() || !validate_leg_ik() || !validate_jog_arm_assist() || !validate_jog_hand_relax() || !validate_extra_hand_relax(2) || !validate_extra_hand_relax(3) || !validate_extra_hand_relax(4) || !validate_run_gait(1.f/60, 9) || !validate_run_gait(1.f/30, 9) || !validate_run_gait(1.f/60, 7) || !validate_run_gait(1.f/60, 12) || !validate_leap(1.f/60) || !validate_leap(1.f/30) || !report_jog_ground_proxy(1.f/30, 2.0f) || !report_jog_ground_proxy(1.f/60, 2.0f) || !report_jog_ground_proxy(1.f/30, 3.5f) || !report_jog_ground_proxy(1.f/60, 3.5f) || !validate_plant_envelope() || !validate_torso_and_grip() || !validate_grip_contact() || !validate_handpass_grip() || !validate_handpass_strike() || !validate_strike_starts() || !validate_kick_strike() || !validate_ground_strike() || !validate_free_strike() || !validate_keeper_saves() || !validate_block() || !validate_stretch() || !compare_entry_poses(GAME_ACT_HANDPASS) ||
        !compare_entry_poses(GAME_ACT_SOLO) || !validate_contact_ik() || !benchmark_search()) {
        fprintf(stderr, "Action integration check failed\n"); return 1;
    }
    if (!validate_kick_take_policy()) {
        fprintf(stderr, "Kick take policy wrong: default must be the running kick (GF_KICK_MESHY_KICK=1 is comparison-only)\n");
        return 1;
    }
    if (!validate_carry_review_fixture() || !validate_kick_plant() || !validate_every_kick() || !validate_kick_anchor_draw_guard() || !validate_kick_modes(legacyKick) ||
        !validate_bounce_lean_and_contact() || !validate_fend_off_carry() || !validate_phase1_kick_solo_handpass()) { fprintf(stderr, "Kick/bounce/carry lifecycle check failed\n"); return 1; }
    UnloadModelAnimations(anims, animCount);
    puts("Headless motion checks passed (no rendering or visual validation).");
    return 0;
}
#endif
