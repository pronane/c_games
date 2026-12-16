#ifndef GAELIC_CLUB_PROFILE_H
#define GAELIC_CLUB_PROFILE_H

#include <stddef.h>
#include <stdint.h>

#define GAELIC_CLUB_NAME_CAP 32
#define GAELIC_CLUB_PROFILE_TEXT_CAP 256

typedef enum GaelicKitPattern {
    GAELIC_KIT_PATTERN_PLAIN = 0,
    GAELIC_KIT_PATTERN_HOOPS = 1,
    GAELIC_KIT_PATTERN_VERTICAL = 2,
    GAELIC_KIT_PATTERN_SASH = 3
} GaelicKitPattern;

typedef struct GaelicClubProfile {
    char name[GAELIC_CLUB_NAME_CAP];
    uint8_t primary_rgb[3];
    uint8_t trim_rgb[3];
    GaelicKitPattern pattern;
} GaelicClubProfile;

/* Names are restricted to simple printable ASCII; colors must be #RRGGBB. */
int gaelic_club_profile_create(GaelicClubProfile *profile, const char *name,
                                const char *primary_hex, const char *trim_hex);
int gaelic_kit_pattern_parse(const char *text, GaelicKitPattern *pattern);
const char *gaelic_kit_pattern_id(GaelicKitPattern pattern);
/* Unit-square texture mask: nonzero where the secondary kit color is painted. */
int gaelic_kit_pattern_uses_trim(float u, float v, GaelicKitPattern pattern);
int gaelic_club_profile_valid(const GaelicClubProfile *profile);
int gaelic_club_profile_save_text(const GaelicClubProfile *profile,
                                   char *buffer, size_t capacity);
int gaelic_club_profile_load_text(GaelicClubProfile *profile, const char *text);
int gaelic_club_profile_save_file(const GaelicClubProfile *profile, const char *path);
int gaelic_club_profile_load_file(GaelicClubProfile *profile, const char *path);

#endif
