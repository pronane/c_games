#include "club_profile.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int parse_hex(const char *text, uint8_t rgb[3])
{
    int i;
    if (!text || !rgb || strlen(text) != 7 || text[0] != '#') return 0;
    for (i = 0; i < 3; i++) {
        int hi = hex_nibble(text[1 + i * 2]);
        int lo = hex_nibble(text[2 + i * 2]);
        if (hi < 0 || lo < 0) return 0;
        rgb[i] = (uint8_t)((hi << 4) | lo);
    }
    return 1;
}

static int valid_name(const char *name)
{
    size_t i, n;
    if (!name) return 0;
    n = strlen(name);
    if (n == 0 || n >= GAELIC_CLUB_NAME_CAP || name[0] == ' ' || name[n - 1] == ' ')
        return 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)name[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_' || c == '\''))
            return 0;
        if (c == ' ' && i > 0 && name[i - 1] == ' ') return 0;
    }
    return 1;
}

int gaelic_kit_pattern_parse(const char *text, GaelicKitPattern *pattern)
{
    if (!text || !pattern) return 0;
    if (strcmp(text, "plain") == 0) *pattern = GAELIC_KIT_PATTERN_PLAIN;
    else if (strcmp(text, "hoops") == 0) *pattern = GAELIC_KIT_PATTERN_HOOPS;
    else if (strcmp(text, "vertical") == 0) *pattern = GAELIC_KIT_PATTERN_VERTICAL;
    else if (strcmp(text, "sash") == 0) *pattern = GAELIC_KIT_PATTERN_SASH;
    else return 0;
    return 1;
}

const char *gaelic_kit_pattern_id(GaelicKitPattern pattern)
{
    switch (pattern) {
    case GAELIC_KIT_PATTERN_HOOPS: return "hoops";
    case GAELIC_KIT_PATTERN_VERTICAL: return "vertical";
    case GAELIC_KIT_PATTERN_SASH: return "sash";
    case GAELIC_KIT_PATTERN_PLAIN:
    default: return "plain";
    }
}

int gaelic_kit_pattern_uses_trim(float u, float v, GaelicKitPattern pattern)
{
    if (pattern == GAELIC_KIT_PATTERN_HOOPS) return fmodf(v * 8.0f, 1.0f) < 0.34f;
    if (pattern == GAELIC_KIT_PATTERN_VERTICAL) return fmodf(u * 8.0f, 1.0f) < 0.34f;
    if (pattern == GAELIC_KIT_PATTERN_SASH) return fabsf(u - (0.12f + 0.76f * v)) < 0.075f;
    return 0;
}

int gaelic_club_profile_valid(const GaelicClubProfile *profile)
{
    if (!profile || !valid_name(profile->name)) return 0;
    return profile->pattern >= GAELIC_KIT_PATTERN_PLAIN &&
           profile->pattern <= GAELIC_KIT_PATTERN_SASH;
}

int gaelic_club_profile_create(GaelicClubProfile *profile, const char *name,
                                const char *primary_hex, const char *trim_hex)
{
    GaelicClubProfile tmp;
    if (!profile || !valid_name(name) || !parse_hex(primary_hex, tmp.primary_rgb) ||
        !parse_hex(trim_hex, tmp.trim_rgb)) return 0;
    memset(tmp.name, 0, sizeof tmp.name);
    memcpy(tmp.name, name, strlen(name));
    tmp.pattern = GAELIC_KIT_PATTERN_PLAIN;
    *profile = tmp;
    return 1;
}

int gaelic_club_profile_save_text(const GaelicClubProfile *profile,
                                   char *buffer, size_t capacity)
{
    int n;
    if (!gaelic_club_profile_valid(profile) || !buffer || capacity == 0) return 0;
    n = snprintf(buffer, capacity,
                 "gaelic_club_profile_v2=1\nname=%s\nprimary=#%02X%02X%02X\ntrim=#%02X%02X%02X\npattern=%s\n",
                 profile->name,
                 profile->primary_rgb[0], profile->primary_rgb[1], profile->primary_rgb[2],
                 profile->trim_rgb[0], profile->trim_rgb[1], profile->trim_rgb[2],
                 gaelic_kit_pattern_id(profile->pattern));
    return n >= 0 && (size_t)n < capacity;
}

int gaelic_club_profile_load_text(GaelicClubProfile *profile, const char *text)
{
    GaelicClubProfile tmp;
    int seen_name = 0, seen_primary = 0, seen_trim = 0, seen_pattern = 0;
    int version;
    size_t header_len;
    const char *p;
    char line[96];
    if (!profile || !text) return 0;
    if (strncmp(text, "gaelic_club_profile_v1=1", strlen("gaelic_club_profile_v1=1")) == 0) {
        version = 1;
        header_len = strlen("gaelic_club_profile_v1=1");
    } else if (strncmp(text, "gaelic_club_profile_v2=1", strlen("gaelic_club_profile_v2=1")) == 0) {
        version = 2;
        header_len = strlen("gaelic_club_profile_v2=1");
    } else return 0;
    if (strlen(text) < header_len ||
        (text[header_len] != '\n' && text[header_len] != '\r' && text[header_len] != '\0')) return 0;
    memset(&tmp, 0, sizeof tmp);
    tmp.pattern = GAELIC_KIT_PATTERN_PLAIN;
    p = text + header_len;
    while (*p == '\n' || *p == '\r') p++;
    while (*p) {
        size_t len = 0;
        while (p[len] && p[len] != '\n' && p[len] != '\r' && len < sizeof line - 1) len++;
        if (len == sizeof line - 1 && p[len] && p[len] != '\n' && p[len] != '\r') return 0;
        memcpy(line, p, len);
        line[len] = '\0';
        p += len;
        while (*p == '\n' || *p == '\r') p++;

        if (strncmp(line, "name=", 5) == 0 && !seen_name && valid_name(line + 5)) {
            memcpy(tmp.name, line + 5, strlen(line + 5) + 1);
            seen_name = 1;
        } else if (strncmp(line, "primary=", 8) == 0 && !seen_primary &&
                   parse_hex(line + 8, tmp.primary_rgb)) {
            seen_primary = 1;
        } else if (strncmp(line, "trim=", 5) == 0 && !seen_trim &&
                   parse_hex(line + 5, tmp.trim_rgb)) {
            seen_trim = 1;
        } else if (strncmp(line, "pattern=", 8) == 0 && !seen_pattern && version == 2 &&
                   gaelic_kit_pattern_parse(line + 8, &tmp.pattern)) {
            seen_pattern = 1;
        } else {
            return 0;
        }
    }
    if (!seen_name || !seen_primary || !seen_trim || (version == 2 && !seen_pattern)) return 0;
    *profile = tmp;
    return 1;
}

int gaelic_club_profile_save_file(const GaelicClubProfile *profile, const char *path)
{
    char buffer[GAELIC_CLUB_PROFILE_TEXT_CAP];
    FILE *file;
    size_t length;
    int ok;
    if (!path || !gaelic_club_profile_save_text(profile, buffer, sizeof buffer)) return 0;
    file = fopen(path, "wb");
    if (!file) return 0;
    length = strlen(buffer);
    ok = fwrite(buffer, 1, length, file) == length;
    if (fclose(file) != 0) ok = 0;
    return ok;
}

int gaelic_club_profile_load_file(GaelicClubProfile *profile, const char *path)
{
    char buffer[GAELIC_CLUB_PROFILE_TEXT_CAP];
    FILE *file;
    size_t length;
    int extra;
    GaelicClubProfile tmp;
    if (!profile || !path) return 0;
    file = fopen(path, "rb");
    if (!file) return 0;
    length = fread(buffer, 1, sizeof buffer - 1, file);
    extra = fgetc(file);
    {
        int read_error = ferror(file);
        int close_error = fclose(file) != 0;
        if (read_error || close_error || extra != EOF) return 0;
    }
    buffer[length] = '\0';
    if (!gaelic_club_profile_load_text(&tmp, buffer)) return 0;
    *profile = tmp;
    return 1;
}
