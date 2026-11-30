#include "../goal_defence.h"
#include "../gaelic_keeper.h"
#include "../aussie_goal_line.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

static void test_goal_target_validation(void)
{
    SportsGoalTarget g = sports_goal_target_gaelic(140.0f, -1.0f, 42.5f, 6.5f, 2.5f, 0.06f);
    SportsGoalTarget a = sports_goal_target_aussie(69.0f, -1.0f, 0.0f, 3.2f, 9.6f, 9.6f, 6.0f, 0.16f, 9.0f);
    assert(sports_goal_target_valid(&g));
    assert(sports_goal_target_valid(&a));

    /* Invalid: AFL cannot have crossbar or behind <= goal */
    a.crossbar_height = 2.5f;
    assert(!sports_goal_target_valid(&a));
    a.crossbar_height = 0.0f;
    a.behind_half_width = 2.0f;
    assert(!sports_goal_target_valid(&a));
}

static void test_gaelic_shot_classification_and_posts(void)
{
    SportsGoalTarget g = sports_goal_target_gaelic(140.0f, -1.0f, 42.5f, 6.5f, 2.5f, 0.06f);
    SportsGoalCrossing c;
    float bx = 140.1f, by = 1.4f, bz = 42.5f + 3.25f, vx = 18.0f, vy = 0.0f, vz = 0.0f;
    SportsPostHitKind hit;

    /* Goal below crossbar */
    c = sports_predict_goal_crossing(&g, 120.0f, 1.2f, 42.5f, 20.0f, 4.0f, 0.0f, 9.8f, 0.11f, 2.5f);
    assert(c.valid);
    assert(c.kind == SPORTS_CROSSING_GOAL);

    /* Point over crossbar */
    c = sports_predict_goal_crossing(&g, 120.0f, 2.0f, 42.5f, 20.0f, 7.5f, 0.0f, 9.8f, 0.11f, 2.5f);
    assert(c.valid);
    assert(c.kind == SPORTS_CROSSING_OVER_BAR);

    /* Wide outside upright */
    c = sports_predict_goal_crossing(&g, 120.0f, 1.5f, 48.0f, 20.0f, 4.0f, 0.0f, 9.8f, 0.11f, 2.5f);
    assert(c.valid);
    assert(c.kind == SPORTS_CROSSING_WIDE);

    /* Post collision rebounds inward (+vx becomes negative because inward_dir = -1) */
    hit = sports_collide_goal_target(&g, 139.5f, 1.4f, bz, &bx, &by, &bz, &vx, &vy, &vz, 0.11f, 0.55f);
    assert(hit == SPORTS_POST_GOAL_UPRIGHT);
    assert(vx < 0.0f);

    /* Crossbar collision */
    bx = 140.1f; by = 2.52f; bz = 42.5f; vx = 18.0f; vy = 1.0f; vz = 0.0f;
    hit = sports_collide_goal_target(&g, 139.5f, 2.48f, 42.5f, &bx, &by, &bz, &vx, &vy, &vz, 0.11f, 0.55f);
    assert(hit == SPORTS_POST_CROSSBAR);
    assert(vx < 0.0f);
}

static void test_gaelic_keeper_deterministic_attributes(void)
{
    SportsGoalTarget g = sports_goal_target_gaelic(140.0f, -1.0f, 42.5f, 6.5f, 2.5f, 0.06f);
    SportsGoalDefenceInput in = {0};
    SportsGoalDefenceDecision elite, slow;

    in.agent_x = 138.4f;
    in.agent_z = 42.5f;
    in.max_speed = 6.2f;
    in.reach = 1.3f;
    in.vertical_reach = 2.45f;
    in.ball_x = 124.0f;
    in.ball_y = 1.2f;
    in.ball_z = 44.8f;
    in.ball_vx = 20.0f;
    in.ball_vy = 3.5f;
    in.ball_vz = 0.0f;
    in.ball_radius = 0.11f;
    in.gravity = 9.8f;
    in.ball_in_flight = 1;

    in.reflex = 0.92f;
    gaelic_keeper_decide(&g, &in, &elite);
    assert(elite.will_intercept == 1);
    assert(elite.action == GOAL_DEF_DIVE_SAVE);
    assert(elite.dive_dir > 0.0f);

    /* Very low reflex + short reach cannot get across in 0.8s */
    in.reflex = 0.10f;
    in.max_speed = 2.2f;
    in.reach = 0.4f;
    gaelic_keeper_decide(&g, &in, &slow);
    assert(slow.will_intercept == 0);
}

static void test_aussie_posts_and_goal_line_no_soccer_keeper(void)
{
    SportsGoalTarget a = sports_goal_target_aussie(69.0f, -1.0f, 0.0f, 3.2f, 9.6f, 9.6f, 6.0f, 0.16f, 9.0f);
    SportsGoalDefenceInput in = {0};
    SportsGoalDefenceDecision d;
    float bx = 69.1f, by = 3.0f, bz = 9.6f, vx = 22.0f, vy = 1.0f, vz = 0.0f;
    SportsPostHitKind hit;

    /* Behind classification between goalPostHalf (3.2) and behindPostHalf (9.6) */
    SportsGoalCrossing c = sports_predict_goal_crossing(&a, 45.0f, 2.0f, 6.0f, 24.0f, 6.0f, 0.0f, 9.8f, 0.15f, 2.5f);
    assert(c.valid);
    assert(c.kind == SPORTS_CROSSING_BEHIND);

    /* Behind post collision */
    hit = sports_collide_goal_target(&a, 68.5f, 3.0f, 9.6f, &bx, &by, &bz, &vx, &vy, &vz, 0.15f, 0.4f);
    assert(hit == SPORTS_POST_BEHIND_UPRIGHT);
    assert(vx < 0.0f);

    /* Goal-line defender spoils a reachable shot — never emits soccer catch save */
    in.agent_x = 68.0f;
    in.agent_z = 0.5f;
    in.max_speed = 7.0f;
    in.reflex = 0.8f;
    in.reach = 0.9f;
    in.vertical_reach = 2.85f;
    in.ball_x = 50.0f;
    in.ball_y = 1.8f;
    in.ball_z = 1.2f;
    in.ball_vx = 20.0f;
    in.ball_vy = 4.0f;
    in.ball_vz = 0.0f;
    in.ball_radius = 0.15f;
    in.gravity = 9.8f;
    in.ball_in_flight = 1;
    in.under_pressure = 0;

    aussie_goal_line_decide(&a, &in, &d);
    assert(d.will_intercept == 1);
    assert(d.action == GOAL_DEF_SPOIL_TOUCH);
    assert(d.action != GOAL_DEF_CATCH_SAVE);

    /* Pressure inside goal square rushes behind */
    in.ball_x = 62.0f;
    in.under_pressure = 1;
    aussie_goal_line_decide(&a, &in, &d);
    assert(d.action == GOAL_DEF_RUSH_BEHIND);

    /* Restart kick-in uses 9m goal square */
    in.restart_pending = 1;
    aussie_goal_line_decide(&a, &in, &d);
    assert(d.action == GOAL_DEF_RESTART_KICKIN);
    assert(d.target_x > 60.0f && d.target_x < 69.0f);
}

int main(void)
{
    test_goal_target_validation();
    test_gaelic_shot_classification_and_posts();
    test_gaelic_keeper_deterministic_attributes();
    test_aussie_posts_and_goal_line_no_soccer_keeper();
    puts("Goal defence shared tests passed.");
    return 0;
}
