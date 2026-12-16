/* Gaelic creation suite — deterministic tests (#697). */
#include "../gaa_season.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static int failures = 0;
static void check(int ok, const char *msg) { if (!ok) { fprintf(stderr, "FAIL %s\n", msg); failures++; } }
static void check_close(float a, float b, float eps, const char *msg) {
    if (fabsf(a - b) > eps) { fprintf(stderr, "FAIL %s: got %g want %g\n", msg, (double)a, (double)b); failures++; }
}

int main(void)
{
    GaaCustomCounty c;

    c = gaa_season_create_fictional_county("My County", "#ff0000", "#00ff00", "MYC", 0.85f);
    check(strcmp(c.id, "my_county") == 0, "id from name");
    check(strcmp(c.name, "My County") == 0, "name preserved");
    check(strcmp(c.short_name, "MYC") == 0, "short_name upper");
    check(strcmp(c.primary, "#ff0000") == 0, "primary hex");
    check(strcmp(c.secondary, "#00ff00") == 0, "secondary hex");
    check_close(c.rating, 0.85f, 1e-6f, "rating");
    check(c.custom == 1, "custom flag");

    c = gaa_season_create_fictional_county(NULL, NULL, NULL, NULL, 10.0f);
    check(strcmp(c.name, "Custom County") == 0, "null name default");
    check(strcmp(c.short_name, "CUS") == 0, "null short default");
    check_close(c.rating, 0.95f, 1e-6f, "rating clamp high");
    check(strcmp(c.primary, "#0b2545") == 0, "bad primary fallback");
    check(strcmp(c.secondary, "#ffd23f") == 0, "bad secondary fallback");

    c = gaa_season_create_fictional_county("Test", "bad", "also-bad", "t", 0.1f);
    check_close(c.rating, 0.55f, 1e-6f, "rating clamp low");
    check(c.custom == 1, "creation always custom");

    /* add → save → load round-trip */
    GaaSeasonState s;
    gaa_season_init(&s, 1, 0, 999u);
    check(strcmp(gaa_season_team_name(&s, 1), "River County") == 0, "default name before custom");
    GaaCustomCounty nc = gaa_season_create_fictional_county("New Town", "#112233", "#445566", "NT", 0.77f);
    check(gaa_season_add_custom_county(&s, &nc, 1) == 1, "add custom county");
    check(strcmp(gaa_season_team_name(&s, 1), "New Town") == 0, "custom name after add");
    check(strcmp(gaa_season_team_name(&s, 0), "North Coast") == 0, "other slot unchanged");
    check(gaa_season_add_custom_county(&s, &nc, 5) == 0, "bad slot rejected");
    check(gaa_season_add_custom_county(NULL, &nc, 1) == 0, "null state rejected");
    GaaCustomCounty notCustom = nc; notCustom.custom = 0;
    check(gaa_season_add_custom_county(&s, &notCustom, 1) == 0, "non-custom rejected");

    char buf[16384];
    check(gaa_season_save_text(&s, buf, sizeof buf) == 1, "save with custom");
    check(strstr(buf, "custom_1=") != NULL, "save contains custom_1");
    check(strstr(buf, "custom_0=") == NULL, "save does not contain non-custom");

    GaaSeasonState s2;
    check(gaa_season_load_text(&s2, buf) == 1, "load with custom");
    check(strcmp(gaa_season_team_name(&s2, 1), "New Town") == 0, "loaded custom name");
    check_close(s2.custom_counties[1].rating, 0.77f, 1e-6f, "loaded rating");
    check(s2.custom_counties[1].custom == 1, "loaded custom flag");
    check(s2.custom_counties[0].custom == 0, "loaded non-custom stays default");

    /* old save compat */
    const char *old = "gaa_season_v1=1\nsport=1\nuser_county=2\nleague_round=3\n";
    GaaSeasonState s3;
    check(gaa_season_load_text(&s3, old) == 1, "old save compat");
    check(s3.custom_counties[0].custom == 0, "old save custom defaults");

    /* sim_round preserves custom */
    gaa_season_sim_round(&s2);
    check(strcmp(gaa_season_team_name(&s2, 1), "New Town") == 0, "custom survives sim_round");

    if (!failures) printf("gaa_creation_suite_tests: all pass\n");
    return failures ? 1 : 0;
}
