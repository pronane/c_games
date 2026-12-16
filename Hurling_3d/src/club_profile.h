#ifndef HURLING_CLUB_PROFILE_H
#define HURLING_CLUB_PROFILE_H

#include <stddef.h>
#include <stdint.h>

#define HURLING_CLUB_NAME_CAP 32
#define HURLING_CLUB_PROFILE_TEXT_CAP 256

typedef enum HurlingKitPattern {
    HURLING_KIT_PATTERN_PLAIN = 0,
    HURLING_KIT_PATTERN_HOOPS = 1,
    HURLING_KIT_PATTERN_VERTICAL = 2,
    HURLING_KIT_PATTERN_SASH = 3
} HurlingKitPattern;

typedef struct HurlingClubProfile {
    char name[HURLING_CLUB_NAME_CAP];
    uint8_t primary_rgb[3];
    uint8_t trim_rgb[3];
    HurlingKitPattern pattern;
} HurlingClubProfile;

/* Names are restricted to simple printable ASCII; colors must be #RRGGBB. */
int hurling_club_profile_create(HurlingClubProfile *profile, const char *name,
                                const char *primary_hex, const char *trim_hex);
int hurling_kit_pattern_parse(const char *text, HurlingKitPattern *pattern);
const char *hurling_kit_pattern_id(HurlingKitPattern pattern);
int hurling_club_profile_valid(const HurlingClubProfile *profile);
int hurling_club_profile_save_text(const HurlingClubProfile *profile,
                                   char *buffer, size_t capacity);
int hurling_club_profile_load_text(HurlingClubProfile *profile, const char *text);
int hurling_club_profile_save_file(const HurlingClubProfile *profile, const char *path);
int hurling_club_profile_load_file(HurlingClubProfile *profile, const char *path);

#endif
