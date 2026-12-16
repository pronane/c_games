#include "club_profile.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    GaelicClubProfile profile, away_profile, loaded, loaded_away, before;
    char text[GAELIC_CLUB_PROFILE_TEXT_CAP];
    const char *path = "build/sim/club_profile_test.profile";
    const char *away_path = "build/sim/club_profile_away_test.profile";

    assert(gaelic_club_profile_create(&profile, "Harbour Gaelic Club", "#174E80", "#E6C75A"));
    assert(gaelic_club_profile_valid(&profile));
    assert(profile.primary_rgb[0] == 0x17 && profile.primary_rgb[1] == 0x4e &&
           profile.primary_rgb[2] == 0x80);
    assert(profile.trim_rgb[0] == 0xe6 && profile.trim_rgb[1] == 0xc7 &&
           profile.trim_rgb[2] == 0x5a);
    assert(!gaelic_club_profile_create(&loaded, "", "#000000", "#FFFFFF"));
    assert(!gaelic_club_profile_create(&loaded, "Name\nInjected", "#000000", "#FFFFFF"));
    assert(!gaelic_club_profile_create(&loaded, "Name", "123456", "#FFFFFF"));
    assert(!gaelic_club_profile_create(&loaded, "Name", "#0000000", "#FFFFFF"));
    assert(!gaelic_club_profile_create(&loaded, "Name", "# 12345", "#FFFFFF"));
    assert(gaelic_club_profile_create(&away_profile, "Fictional Valley", "#9B2F40", "#F1D8A8"));
    assert(gaelic_kit_pattern_parse("hoops", &profile.pattern));
    assert(gaelic_kit_pattern_parse("sash", &away_profile.pattern));
    assert(!gaelic_kit_pattern_parse("checker", &away_profile.pattern));
    assert(!gaelic_kit_pattern_uses_trim(0.5f, 0.5f, GAELIC_KIT_PATTERN_PLAIN));
    assert(gaelic_kit_pattern_uses_trim(0.5f, 0.125f, GAELIC_KIT_PATTERN_HOOPS));
    assert(!gaelic_kit_pattern_uses_trim(0.5f, 0.1f, GAELIC_KIT_PATTERN_HOOPS));
    assert(gaelic_kit_pattern_uses_trim(0.125f, 0.5f, GAELIC_KIT_PATTERN_VERTICAL));
    assert(!gaelic_kit_pattern_uses_trim(0.1f, 0.5f, GAELIC_KIT_PATTERN_VERTICAL));
    assert(gaelic_kit_pattern_uses_trim(0.5f, 0.5f, GAELIC_KIT_PATTERN_SASH));
    assert(!gaelic_kit_pattern_uses_trim(0.1f, 0.5f, GAELIC_KIT_PATTERN_SASH));

    assert(gaelic_club_profile_save_text(&profile, text, sizeof text));
    assert(gaelic_club_profile_load_text(&loaded, text));
    assert(strcmp(loaded.name, profile.name) == 0);
    assert(memcmp(loaded.primary_rgb, profile.primary_rgb, 3) == 0);
    assert(memcmp(loaded.trim_rgb, profile.trim_rgb, 3) == 0);
    assert(loaded.pattern == GAELIC_KIT_PATTERN_HOOPS);

    before = loaded;
    assert(!gaelic_club_profile_load_text(&loaded, "gaelic"));
    assert(memcmp(&loaded, &before, sizeof loaded) == 0);
    strcpy(text, "gaelic_club_profile_v2=1\nname=Broken\nprimary=#010203\ntrim=#040506\n");
    assert(!gaelic_club_profile_load_text(&loaded, text));
    assert(memcmp(&loaded, &before, sizeof loaded) == 0);

    assert(gaelic_club_profile_load_text(&loaded,
        "gaelic_club_profile_v1=1\nname=Legacy Club\nprimary=#010203\ntrim=#040506\n"));
    assert(loaded.pattern == GAELIC_KIT_PATTERN_PLAIN);

    assert(gaelic_club_profile_save_file(&profile, path));
    memset(&loaded, 0, sizeof loaded);
    assert(gaelic_club_profile_load_file(&loaded, path));
    assert(strcmp(loaded.name, profile.name) == 0);
    assert(memcmp(loaded.primary_rgb, profile.primary_rgb, 3) == 0);
    assert(memcmp(loaded.trim_rgb, profile.trim_rgb, 3) == 0);
    assert(gaelic_club_profile_save_file(&away_profile, away_path));
    memset(&loaded_away, 0, sizeof loaded_away);
    assert(gaelic_club_profile_load_file(&loaded_away, away_path));
    assert(strcmp(loaded_away.name, away_profile.name) == 0);
    assert(memcmp(loaded_away.primary_rgb, away_profile.primary_rgb, 3) == 0);
    assert(memcmp(loaded_away.trim_rgb, away_profile.trim_rgb, 3) == 0);
    assert(strcmp(loaded_away.name, loaded.name) != 0);
    remove(path);
    remove(away_path);

    puts("Fictional club profile tests passed.");
    return 0;
}
