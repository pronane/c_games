/* #707 creation suite, first piece: "My club".
 *
 * The player invents one club - a name, two colours and a jersey pattern - and
 * it takes the place of one of the built-in counties everywhere the game draws
 * a team: jerseys, helmets' trim, flags, scoreboard, championship and league
 * tables. Included by main.c.
 *
 * Presentation only. The match still runs with the county's team index, so
 * nothing here can change a result, a replay or an online match (the club is
 * not shown online: the other player's copy of the game knows nothing of it).
 *
 * The club itself is saved by club_profile.c (format in CLUB_PROFILES.md);
 * settings.txt remembers whose place it takes. */
#include "club_profile.h"
#include "club_profile.c"

#define MY_CLUB_FILE "my_club.profile"
#define MY_CLUB_NAME_MAX 13          /* what the scoreboard and tables have room for */
#define MY_CLUB_ROWS 5

static int myClubSlot = -1;          /* the county it stands in for, or -1 for off */
static HurlingClubProfile myClub = { "Harbour Town", { 24, 58, 152 }, { 244, 244, 248 },
                                     HURLING_KIT_PATTERN_HOOPS };
static int clubSel = 0, clubTyping = 0;
static char clubTyped[MY_CLUB_NAME_MAX + 1];

/* Invented places. Not real clubs; the player can type any name instead. */
static const char *const MY_CLUB_NAMES[] = {
    "Harbour Town", "Heron Bay", "Windmill Hill", "Saltmarsh", "Foxglove", "Otterford",
    "Mistvale", "Embermoor", "Silver Strand", "Larkmeadow", "Stormhead", "Copper Bridge"
};
#define MY_CLUB_NAME_COUNT ((int)(sizeof MY_CLUB_NAMES / sizeof MY_CLUB_NAMES[0]))
static const struct { const char *name; uint8_t rgb[3]; } MY_CLUB_COLOURS[] = {
    { "Navy", { 24, 40, 92 } }, { "Royal blue", { 26, 88, 200 } }, { "Sky blue", { 120, 186, 236 } },
    { "Green", { 24, 134, 58 } }, { "Dark green", { 14, 74, 42 } }, { "Red", { 196, 26, 38 } },
    { "Maroon", { 112, 20, 44 } }, { "Purple", { 92, 44, 140 } }, { "Gold", { 238, 198, 38 } },
    { "Orange", { 234, 120, 28 } }, { "White", { 244, 244, 248 } }, { "Black", { 26, 26, 30 } }
};
#define MY_CLUB_COLOUR_COUNT ((int)(sizeof MY_CLUB_COLOURS / sizeof MY_CLUB_COLOURS[0]))
static const char *const MY_CLUB_PATTERNS[4] = { "Plain", "Hoops", "Stripes", "Sash" };

static int myClubIs(int team) { return myClubSlot >= 0 && team == myClubSlot && !onlineActive; }

/* A team's name wherever the game writes one. */
static const char *teamLabel(int team)
{
    static char shown[MY_CLUB_NAME_MAX + 1];
    if (!myClubIs(team)) return game_team_name(team);
    snprintf(shown, sizeof shown, "%.*s", MY_CLUB_NAME_MAX, myClub.name);
    return shown;
}

static int colourGap(Color a, Color b)
{
    return abs(a.r - b.r) + abs(a.g - b.g) + abs(a.b - b.b);
}

/* A team's colours. When the player's club would meet a side in much the same
 * jersey it turns out in its change strip: the two colours swapped. */
static CountyColors teamColours(int team)
{
    if (!myClubIs(team)) return COUNTY_COLORS[team];
    CountyColors c = { { myClub.primary_rgb[0], myClub.primary_rgb[1], myClub.primary_rgb[2], 255 },
                       { myClub.trim_rgb[0], myClub.trim_rgb[1], myClub.trim_rgb[2], 255 } };
    int other = team == homeCounty ? awayCounty : homeCounty;
    if (other != team) {
        Color them = COUNTY_COLORS[other].primary;
        if (colourGap(c.primary, them) < 110 && colourGap(c.trim, them) > colourGap(c.primary, them)) {
            Color swap = c.primary; c.primary = c.trim; c.trim = swap;
        }
    }
    return c;
}

static int teamPattern(int team) { return myClubIs(team) ? (int)myClub.pattern : 0; }

/* The colour nearest to one in a loaded file, so a hand-edited club still
 * steps through the list from a sensible place. */
static int clubColourIndex(const uint8_t rgb[3])
{
    int best = 0, bestGap = 1 << 30;
    for (int i = 0; i < MY_CLUB_COLOUR_COUNT; i++) {
        int gap = 0;
        for (int k = 0; k < 3; k++) gap += abs((int)rgb[k] - (int)MY_CLUB_COLOURS[i].rgb[k]);
        if (gap < bestGap) { bestGap = gap; best = i; }
    }
    return best;
}

static void myClubLoad(void)
{
    if (!FileExists(MY_CLUB_FILE)) return;
    if (!hurling_club_profile_load_file(&myClub, MY_CLUB_FILE)) myClubSlot = -1;
}

static void clubStepColour(uint8_t rgb[3], const uint8_t not_this[3], int d)
{
    int i = clubColourIndex(rgb), avoid = clubColourIndex(not_this);
    do i = (i + d + MY_CLUB_COLOUR_COUNT) % MY_CLUB_COLOUR_COUNT; while (i == avoid);
    memcpy(rgb, MY_CLUB_COLOURS[i].rgb, 3);
}

/* One value changed with left or right. */
static void clubStep(int row, int d)
{
    if (row == 0) {
        myClubSlot = (myClubSlot + 1 + d + GAME_TEAM_COUNT + 1) % (GAME_TEAM_COUNT + 1) - 1;
    } else if (row == 1) {
        int i = d > 0 ? -1 : 0;
        for (int k = 0; k < MY_CLUB_NAME_COUNT; k++) if (!strcmp(myClub.name, MY_CLUB_NAMES[k])) i = k;
        snprintf(myClub.name, sizeof myClub.name, "%s", MY_CLUB_NAMES[(i + d + MY_CLUB_NAME_COUNT) % MY_CLUB_NAME_COUNT]);
    } else if (row == 2) clubStepColour(myClub.primary_rgb, myClub.trim_rgb, d);
    else if (row == 3) clubStepColour(myClub.trim_rgb, myClub.primary_rgb, d);
    else myClub.pattern = (HurlingKitPattern)(((int)myClub.pattern + d + 4) % 4);
}

/* Typing the name. Returns 1 when finished; an unusable name leaves the old one. */
static int clubTypeName(int done, int cancel)
{
    int ch, n = (int)strlen(clubTyped);
    while ((ch = GetCharPressed()) > 0)
        if (n < MY_CLUB_NAME_MAX && ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                                     ch == ' ' || ch == '-' || ch == '\'')) {
            clubTyped[n++] = (char)ch;
            clubTyped[n] = '\0';
        }
    if (IsKeyPressed(KEY_BACKSPACE) && n > 0) clubTyped[--n] = '\0';
    if (done) {
        HurlingClubProfile t = myClub;
        snprintf(t.name, sizeof t.name, "%s", clubTyped);
        if (hurling_club_profile_valid(&t)) myClub = t;
    }
    return done || cancel;
}

static void drawMyClubJersey(int x, int y, int u)
{
    Color p = { myClub.primary_rgb[0], myClub.primary_rgb[1], myClub.primary_rgb[2], 255 };
    Color t = { myClub.trim_rgb[0], myClub.trim_rgb[1], myClub.trim_rgb[2], 255 };
    DrawRectangle(x - 4 * u, y, 14 * u, 4 * u, p);                 /* sleeves */
    DrawRectangle(x - 4 * u, y + 3 * u, 3 * u, u, t);
    DrawRectangle(x + 7 * u, y + 3 * u, 3 * u, u, t);
    DrawRectangle(x - u, y, 8 * u, 11 * u, p);
    for (int k = 0; k < 11 * u; k++) {
        if (myClub.pattern == HURLING_KIT_PATTERN_HOOPS && (k / (2 * u)) % 2) DrawRectangle(x - u, y + k, 8 * u, 1, t);
        if (myClub.pattern == HURLING_KIT_PATTERN_SASH) {
            int sx = x - u + k * 6 / 11;
            DrawRectangle(sx, y + k, 2 * u, 1, t);
        }
    }
    if (myClub.pattern == HURLING_KIT_PATTERN_VERTICAL)
        for (int k = 0; k < 4; k++) DrawRectangle(x - u + (2 * k + 1) * u, y, u, 11 * u, t);
    DrawRectangle(x + u, y, 4 * u, u, t);                          /* collar */
}

static void drawClubScreen(int sw, int sh)
{
    static const char *rows[MY_CLUB_ROWS] = { "PLAYS IN PLACE OF", "NAME", "MAIN COLOUR", "SECOND COLOUR", "JERSEY" };
    char val[MY_CLUB_ROWS][48];
    snprintf(val[0], sizeof val[0], "%s", myClubSlot < 0 ? "Nobody (club is off)" : game_team_name(myClubSlot));
    snprintf(val[1], sizeof val[1], "%s%s", clubTyping ? clubTyped : myClub.name, clubTyping ? "_" : "");
    snprintf(val[2], sizeof val[2], "%s", MY_CLUB_COLOURS[clubColourIndex(myClub.primary_rgb)].name);
    snprintf(val[3], sizeof val[3], "%s", MY_CLUB_COLOURS[clubColourIndex(myClub.trim_rgb)].name);
    snprintf(val[4], sizeof val[4], "%s", MY_CLUB_PATTERNS[myClub.pattern]);
    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.55f));
    DrawText("MY CLUB", sw / 2 - MeasureText("MY CLUB", 44) / 2, 40, 44, GOLD);
    for (int i = 0; i < MY_CLUB_ROWS; i++) {
        int y = 150 + i * 56;
        if (i == clubSel) DrawRectangle(sw / 2 - 420, y - 10, 600, 44, Fade((Color){ 30, 66, 150, 255 }, 0.9f));
        DrawText(rows[i], sw / 2 - 400, y, 23, i == clubSel ? GOLD : RAYWHITE);
        DrawText(val[i], sw / 2 - 90, y, 23, i == clubSel ? GOLD : LIGHTGRAY);
    }
    drawMyClubJersey(sw / 2 + 285, 190, 14);
    const char *note = "It plays in matches, the championship and the league, and is saved. Online matches keep the usual teams.";
    DrawText(note, sw / 2 - MeasureText(note, 18) / 2, 480, 18, SKYBLUE);
    const char *hint = clubTyping ? "Type a name (up to 13 letters).  Enter keeps it, Esc leaves it as it was."
                                  : "Up/Down rows, Left/Right values (D-pad or keys).  Enter / A on NAME types one.  B / Esc back";
    DrawText(hint, sw / 2 - MeasureText(hint, 17) / 2, 520, 17, LIGHTGRAY);
}
