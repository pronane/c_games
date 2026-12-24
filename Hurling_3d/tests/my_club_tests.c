/* #707 "My club": the player's own club stands in for a county wherever the
 * game names or colours a team, survives being saved and loaded, and never
 * reaches an online match. my_club.c is compiled as the game compiles it; the
 * drawing calls are stubs. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { unsigned char r, g, b, a; } Color;
typedef struct { Color primary, trim; } CountyColors;
#define GAME_TEAM_COUNT 4
#define GAME_TEAM_SIZE 15
enum { KEY_BACKSPACE = 259 };
static const Color BLACK = { 0, 0, 0, 255 }, GOLD = { 1, 1, 1, 255 }, RAYWHITE = { 2, 2, 2, 255 },
                   LIGHTGRAY = { 3, 3, 3, 255 }, SKYBLUE = { 4, 4, 4, 255 };
static Color Fade(Color c, float a) { (void)a; return c; }
static void DrawRectangle(int x, int y, int w, int h, Color c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
static void DrawText(const char *t, int x, int y, int s, Color c) { (void)t; (void)x; (void)y; (void)s; (void)c; }
static int MeasureText(const char *t, int s) { return (int)strlen(t) * s / 2; }
static int FileExists(const char *p) { FILE *f = fopen(p, "rb"); if (f) fclose(f); return f != NULL; }
static const char *typed = "";
static int backspace;
static int GetCharPressed(void) { return *typed ? *typed++ : 0; }
static int IsKeyPressed(int k) { int b = k == KEY_BACKSPACE && backspace; backspace = 0; return b; }
static const char *game_team_name(int t) { static const char *n[4] = { "A", "B", "C", "D" }; return n[t]; }
static const char *game_player_role(int i) { (void)i; return "back"; }
static const CountyColors COUNTY_COLORS[GAME_TEAM_COUNT] = {
    { { 24, 58, 152, 255 }, { 238, 198, 38, 255 } }, { { 26, 108, 214, 255 }, { 244, 244, 248, 255 } },
    { { 196, 26, 38, 255 }, { 244, 244, 248, 255 } }, { { 24, 134, 58, 255 }, { 238, 198, 38, 255 } }
};
static int homeCounty = 0, awayCounty = 2, onlineActive = 0;
#include "../src/my_club.c"

static int failed;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); failed++; } } while (0)

int main(void)
{
    /* off: every team is exactly what it was */
    for (int t = 0; t < 4; t++) {
        CountyColors c = teamColours(t);
        CHECK(!strcmp(teamLabel(t), game_team_name(t)));
        CHECK(!memcmp(&c, &COUNTY_COLORS[t], sizeof c));
        CHECK(teamPattern(t) == 0);
    }
    /* on: only the county it stands in for changes */
    clubStep(0, 1);
    CHECK(myClubSlot == 0);
    CHECK(!strcmp(teamLabel(0), "Harbour Town") && !strcmp(teamLabel(1), "B"));
    CHECK(teamPattern(0) == HURLING_KIT_PATTERN_HOOPS && teamPattern(2) == 0);
    /* online the usual county is back */
    onlineActive = 1; CHECK(!strcmp(teamLabel(0), "A")); CHECK(teamPattern(0) == 0); onlineActive = 0;
    /* stepping right through the counties comes back to off */
    for (int i = 0; i < 4; i++) clubStep(0, 1);
    CHECK(myClubSlot == -1);
    clubStep(0, -1); CHECK(myClubSlot == 3); myClubSlot = 0;

    /* the two colours can never be the same, whichever way they are stepped */
    for (int i = 0; i < 40; i++) {
        clubStep(2 + (i % 3 == 0), i % 5 ? 1 : -1);
        CHECK(memcmp(myClub.primary_rgb, myClub.trim_rgb, 3) != 0);
        CHECK(hurling_club_profile_valid(&myClub));
    }
    /* every listed name fits the scoreboard and is accepted by the save format */
    for (int i = 0; i < MY_CLUB_NAME_COUNT; i++) {
        clubStep(1, 1);
        CHECK(strlen(myClub.name) <= MY_CLUB_NAME_MAX && hurling_club_profile_valid(&myClub));
    }
    /* change strip against a side in the same jersey */
    memcpy(myClub.primary_rgb, MY_CLUB_COLOURS[5].rgb, 3);   /* red, away side C is red */
    memcpy(myClub.trim_rgb, MY_CLUB_COLOURS[8].rgb, 3);
    CHECK(teamColours(0).primary.g == 198 && teamColours(0).trim.r == 196);
    awayCounty = 3; CHECK(teamColours(0).primary.r == 196); awayCounty = 2;

    /* typing: letters in, junk out, too long is cut, blank keeps the old name */
    clubTyped[0] = '\0'; typed = "Mist/moor%es beyond the hill";
    CHECK(!clubTypeName(0, 0)); CHECK(!strcmp(clubTyped, "Mistmoores be"));
    backspace = 1; clubTypeName(0, 0); backspace = 1; clubTypeName(0, 0); backspace = 1; clubTypeName(0, 0);
    CHECK(clubTypeName(1, 0)); CHECK(!strcmp(myClub.name, "Mistmoores"));
    clubTyped[0] = '\0'; CHECK(clubTypeName(1, 0)); CHECK(!strcmp(myClub.name, "Mistmoores"));

    /* saved, forgotten, loaded; a damaged file turns the club off, not the game */
    clubStep(4, 1);
    HurlingClubProfile keep = myClub;
    CHECK(hurling_club_profile_save_file(&myClub, MY_CLUB_FILE));
    memset(&myClub, 0, sizeof myClub); myClubLoad();
    CHECK(!strcmp(myClub.name, keep.name) && myClub.pattern == keep.pattern && !memcmp(myClub.primary_rgb, keep.primary_rgb, 6));
    CHECK(myClubSlot == 0);
    FILE *f = fopen(MY_CLUB_FILE, "wb"); if (f) { fputs("nonsense", f); fclose(f); }
    myClubLoad(); CHECK(myClubSlot == -1 && !strcmp(myClub.name, keep.name));
    remove(MY_CLUB_FILE);
    drawClubScreen(1280, 720);

    /* players: his own men in his club's shirts and nowhere else, and never online */
    myClubSlot = 2;
    CHECK(!strcmp(countySurname(2, 0), myPlayers[0]) && !strcmp(countySurname(1, 0), SURNAMES[1][0]));
    onlineActive = 1; CHECK(!strcmp(countySurname(2, 0), SURNAMES[2][0])); onlineActive = 0;
    CHECK(!strcmp(countySurname(-1, 0), "") && !strcmp(countySurname(0, 15), ""));
    for (int c = 0; c < 4; c++) for (int i = 0; i < 15; i++) {
        CHECK(playerNameValid(SURNAMES[c][i]));
        for (int k = 0; k < i; k++) CHECK(strcmp(SURNAMES[c][i], SURNAMES[c][k]));
    }
    for (int i = 0; i < 200; i++) squadStep(i % 15, i % 7 ? 1 : -1);
    for (int i = 0; i < 15; i++) for (int k = 0; k < i; k++) CHECK(strcmp(myPlayers[i], myPlayers[k]));     /* no two alike */
    squadSel = 4; clubTyped[0] = '\0'; typed = "O'Farrell-Byrne";
    CHECK(squadTypeName(1, 0)); CHECK(!strcmp(myPlayers[4], "O'Farrell-Byr"));
    clubTyped[0] = '\0'; CHECK(squadTypeName(1, 0)); CHECK(!strcmp(myPlayers[4], "O'Farrell-Byr"));
    clubTyped[0] = '\0'; typed = "Changed"; CHECK(squadTypeName(0, 1)); CHECK(!strcmp(myPlayers[4], "O'Farrell-Byr"));
    char kept[sizeof myPlayers];
    memcpy(kept, myPlayers, sizeof kept);
    CHECK(squadSave(MY_PLAYERS_FILE)); squadStep(3, 1); CHECK(squadLoad(MY_PLAYERS_FILE));
    CHECK(!memcmp(kept, myPlayers, sizeof "x") && !strcmp(kept + 3 * sizeof myPlayers[0], myPlayers[3]) && !strcmp(kept + 14 * sizeof myPlayers[0], myPlayers[14]));
    f = fopen(MY_PLAYERS_FILE, "ab"); if (f) { fputs("Sixteenth\n", f); fclose(f); } CHECK(!squadLoad(MY_PLAYERS_FILE));
    f = fopen(MY_PLAYERS_FILE, "wb"); if (f) { fprintf(f, "%s\nOnly\n", MY_PLAYERS_HEADER); fclose(f); } CHECK(!squadLoad(MY_PLAYERS_FILE));
    CHECK(!strcmp(kept + 14 * sizeof myPlayers[0], myPlayers[14]));
    remove(MY_PLAYERS_FILE);
    clubSquad = 1; drawClubScreen(1280, 720); clubSquad = 0;
    printf("%s\n", failed ? "my club tests FAILED" : "my club tests passed");
    return failed != 0;
}
