/*
 * motion_sidecar.c — stdio-only reader for <model>.motion.json (#829).
 *
 * No JSON library: flat C-string scans are enough for the schema, which is
 * machine-written by sprite_forge/sforge/motion_sidecar.py and checked by
 * content_sha256. Keep the parser tolerant: any key may be absent (older or
 * sport-specific sidecars), and unknown keys are ignored (additive keys are
 * safe per the schema doc).
 */
#include "motion_sidecar.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <float.h>
#include <math.h>
#include <stdint.h>

typedef struct MsSha256 {
    uint32_t h[8];
    uint64_t bits;
    unsigned char block[64];
    size_t used;
} MsSha256;

static uint32_t ms_rotr(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }

static void ms_sha256_block(MsSha256 *s, const unsigned char *p)
{
    static const uint32_t k[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
    };
    uint32_t w[64], a,b,c,d,e,f,g,h;
    for (int i = 0; i < 16; ++i)
        w[i] = ((uint32_t)p[i*4] << 24) | ((uint32_t)p[i*4+1] << 16) |
               ((uint32_t)p[i*4+2] << 8) | (uint32_t)p[i*4+3];
    for (int i = 16; i < 64; ++i) {
        uint32_t x = w[i-15], y = w[i-2];
        uint32_t s0 = ms_rotr(x,7) ^ ms_rotr(x,18) ^ (x >> 3);
        uint32_t s1 = ms_rotr(y,17) ^ ms_rotr(y,19) ^ (y >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    a=s->h[0]; b=s->h[1]; c=s->h[2]; d=s->h[3];
    e=s->h[4]; f=s->h[5]; g=s->h[6]; h=s->h[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t s1=ms_rotr(e,6)^ms_rotr(e,11)^ms_rotr(e,25);
        uint32_t ch=(e&f)^(~e&g), t1=h+s1+ch+k[i]+w[i];
        uint32_t s0=ms_rotr(a,2)^ms_rotr(a,13)^ms_rotr(a,22);
        uint32_t maj=(a&b)^(a&c)^(b&c), t2=s0+maj;
        h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    s->h[0]+=a; s->h[1]+=b; s->h[2]+=c; s->h[3]+=d;
    s->h[4]+=e; s->h[5]+=f; s->h[6]+=g; s->h[7]+=h;
}

static void ms_sha256_init(MsSha256 *s)
{
    static const uint32_t initial[8] = {
        0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
        0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u
    };
    memcpy(s->h, initial, sizeof initial);
    s->bits = 0; s->used = 0;
}

static void ms_sha256_update(MsSha256 *s, const unsigned char *p, size_t n)
{
    while (n) {
        size_t take = 64 - s->used;
        if (take > n) take = n;
        memcpy(s->block + s->used, p, take);
        s->used += take; p += take; n -= take;
        if (s->used == 64) {
            ms_sha256_block(s, s->block);
            s->bits += 512;
            s->used = 0;
        }
    }
}

static void ms_sha256_final(MsSha256 *s, unsigned char out[32])
{
    uint64_t total_bits = s->bits + (uint64_t)s->used * 8u;
    s->block[s->used++] = 0x80;
    if (s->used > 56) {
        while (s->used < 64) s->block[s->used++] = 0;
        ms_sha256_block(s, s->block);
        s->used = 0;
    }
    while (s->used < 56) s->block[s->used++] = 0;
    for (int i = 7; i >= 0; --i) s->block[s->used++] = (unsigned char)(total_bits >> (i * 8));
    ms_sha256_block(s, s->block);
    for (int i = 0; i < 8; ++i) {
        out[i*4] = (unsigned char)(s->h[i] >> 24);
        out[i*4+1] = (unsigned char)(s->h[i] >> 16);
        out[i*4+2] = (unsigned char)(s->h[i] >> 8);
        out[i*4+3] = (unsigned char)s->h[i];
    }
}

static void ms_sha256_hex(const unsigned char digest[32], char out[65])
{
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; ++i) {
        out[i*2] = hex[digest[i] >> 4];
        out[i*2+1] = hex[digest[i] & 15];
    }
    out[64] = '\0';
}

static int ms_is_hex_digest(const char *p)
{
    if (!p || strlen(p) != 64) return 0;
    for (int i = 0; i < 64; ++i)
        if (!((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'a' && p[i] <= 'f'))) return 0;
    return 1;
}

typedef struct MsJsonMember {
    const char *key_start, *key_end;
    const char *value_start, *value_end;
} MsJsonMember;

static int ms_json_string_end(const char *p, const char *end, const char **after)
{
    if (p >= end || *p++ != '"') return 0;
    while (p < end) {
        if (*p == '\\') {
            ++p;
            if (p >= end) return 0;
            ++p;
        } else if (*p++ == '"') {
            *after = p;
            return 1;
        }
    }
    return 0;
}

static int ms_json_skip_value(const char *p, const char *end, const char **after)
{
    const char *q;
    if (p >= end) return 0;
    if (*p == '"') return ms_json_string_end(p, end, after);
    if (*p == '{' || *p == '[') {
        char close = *p == '{' ? '}' : ']';
        ++p;
        while (p < end && *p != close) {
            if (*p == ',' || *p == ':') { ++p; continue; }
            if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') { ++p; continue; }
            if (*p == '"') {
                if (!ms_json_string_end(p, end, &q)) return 0;
                p = q;
            } else if (!ms_json_skip_value(p, end, &q)) return 0;
            else p = q;
        }
        if (p >= end) return 0;
        *after = p + 1;
        return 1;
    }
    q = p;
    while (q < end && *q != ',' && *q != ']' && *q != '}' &&
           *q != ' ' && *q != '\t' && *q != '\n' && *q != '\r') ++q;
    if (q == p) return 0;
    *after = q;
    return 1;
}

static int ms_json_member_compare(const void *a, const void *b)
{
    const MsJsonMember *x = (const MsJsonMember *)a;
    const MsJsonMember *y = (const MsJsonMember *)b;
    size_t xn = (size_t)(x->key_end - x->key_start);
    size_t yn = (size_t)(y->key_end - y->key_start);
    size_t n = xn < yn ? xn : yn;
    int c = memcmp(x->key_start, y->key_start, n);
    return c ? c : (xn < yn ? -1 : xn > yn ? 1 : 0);
}

static int ms_json_emit_canonical(const char *p, const char *end,
                                  char *out, size_t cap, size_t *used)
{
    const char *q;
    if (p >= end || *used >= cap) return 0;
    if (*p == '{') {
        MsJsonMember *members;
        size_t count = 0, max_count = (size_t)(end - p) / 4 + 1;
        members = (MsJsonMember *)malloc(max_count * sizeof *members);
        if (!members) return 0;
        q = p + 1;
        while (q < end && *q != '}') {
            const char *key_end, *value_end;
            if (*q == ',') { ++q; continue; }
            if (!ms_json_string_end(q, end, &key_end)) { free(members); return 0; }
            const char *value = key_end;
            if (value >= end || *value++ != ':') { free(members); return 0; }
            if (!ms_json_skip_value(value, end, &value_end) || count >= max_count) {
                free(members); return 0;
            }
            members[count++] = (MsJsonMember){ q, key_end, value, value_end };
            q = value_end;
        }
        if (q >= end || *q != '}') { free(members); return 0; }
        qsort(members, count, sizeof *members, ms_json_member_compare);
        out[(*used)++] = '{';
        for (size_t i = 0; i < count; ++i) {
            size_t key_n = (size_t)(members[i].key_end - members[i].key_start);
            if (i) out[(*used)++] = ',';
            if (*used + key_n + 2 > cap) { free(members); return 0; }
            memcpy(out + *used, members[i].key_start, key_n); *used += key_n;
            out[(*used)++] = ':';
            if (!ms_json_emit_canonical(members[i].value_start, members[i].value_end,
                                        out, cap, used)) { free(members); return 0; }
        }
        out[(*used)++] = '}';
        free(members);
        return *used <= cap;
    }
    if (*p == '[') {
        out[(*used)++] = '[';
        q = p + 1;
        int first = 1;
        while (q < end && *q != ']') {
            const char *value_end;
            if (*q == ',') { ++q; continue; }
            if (!ms_json_skip_value(q, end, &value_end)) return 0;
            if (!first) out[(*used)++] = ',';
            if (!ms_json_emit_canonical(q, value_end, out, cap, used)) return 0;
            first = 0;
            q = value_end;
        }
        if (q >= end || *q != ']') return 0;
        out[(*used)++] = ']';
        return *used <= cap;
    }
    if (*p == '"') {
        if (!ms_json_string_end(p, end, &q)) return 0;
    } else if (!ms_json_skip_value(p, end, &q)) return 0;
    size_t n = (size_t)(q - p);
    if (*used + n > cap) return 0;
    memcpy(out + *used, p, n);
    *used += n;
    return 1;
}

static int ms_content_digest_impl(const char *json, char out_hex[65], char expected_hex[65])
{
    size_t n, used = 0, field_start = 0, field_end = 0;
    char *compact;
    int in_string = 0, escaped = 0, depth = 0, found = 0;
    char expected[65] = {0};
    MsSha256 sha;
    unsigned char digest[32];
    if (!json || !out_hex) return 0;
    n = strlen(json);
    compact = (char *)malloc(n + 1);
    if (!compact) return 0;
    for (size_t i = 0; i < n; ++i) {
        unsigned char ch = (unsigned char)json[i];
        if (in_string) {
            compact[used++] = (char)ch;
            if (escaped) escaped = 0;
            else if (ch == '\\') escaped = 1;
            else if (ch == '"') in_string = 0;
        } else if (ch == '"') {
            in_string = 1;
            compact[used++] = (char)ch;
        } else if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') {
            continue;
        } else compact[used++] = (char)ch;
    }
    if (in_string) { free(compact); return 0; }
    compact[used] = '\0';

    /* Find the digest property at root depth; canonical producer output sorts
     * keys, but the checksum itself is excluded from the hashed payload. */
    in_string = escaped = depth = 0;
    for (size_t i = 0; i < used; ++i) {
        char ch = compact[i];
        if (in_string) {
            if (escaped) escaped = 0;
            else if (ch == '\\') escaped = 1;
            else if (ch == '"') in_string = 0;
            continue;
        }
        if (ch == '{' || ch == '[') { ++depth; continue; }
        if (ch == '}' || ch == ']') { --depth; continue; }
        if (ch != '"') continue;
        size_t key_start = i, key_end = i + 1;
        int esc = 0;
        while (key_end < used) {
            char q = compact[key_end++];
            if (esc) esc = 0;
            else if (q == '\\') esc = 1;
            else if (q == '"') break;
        }
        if (key_end > used || compact[key_end - 1] != '"') { free(compact); return 0; }
        if (depth == 1 && key_end - key_start == 16 &&
            memcmp(compact + key_start, "\"content_sha256\"", 16) == 0) {
            size_t value = key_end;
            if (value >= used || compact[value++] != ':') { free(compact); return 0; }
            if (value >= used || compact[value++] != '"') { free(compact); return 0; }
            size_t hash_start = value;
            while (value < used && compact[value] != '"') ++value;
            if (value >= used || value - hash_start != 64 || found) { free(compact); return 0; }
            memcpy(expected, compact + hash_start, 64); expected[64] = '\0';
            if (!ms_is_hex_digest(expected)) { free(compact); return 0; }
            if (expected_hex) memcpy(expected_hex, expected, sizeof expected);
            field_start = key_start;
            if (field_start > 0 && compact[field_start - 1] == ',') --field_start;
            field_end = value + 1;
            if (field_start == key_start && field_end < used && compact[field_end] == ',') ++field_end;
            found = 1;
            break;
        }
        i = key_end - 1;
        in_string = 0;
    }
    if (!found) { free(compact); return 0; }
    memmove(compact + field_start, compact + field_end, used - field_end + 1);
    used -= field_end - field_start;
    {
        char *canonical = (char *)malloc(used + 1);
        size_t canonical_n = 0;
        int canonical_ok = canonical && ms_json_emit_canonical(compact, compact + used,
                                                                canonical, used, &canonical_n) &&
                           canonical_n <= used;
        if (!canonical_ok) { free(canonical); free(compact); return 0; }
        ms_sha256_init(&sha);
        ms_sha256_update(&sha, (const unsigned char *)canonical, canonical_n);
        ms_sha256_final(&sha, digest);
        free(canonical);
    }
    ms_sha256_hex(digest, out_hex);
    free(compact);
    return 1;
}

int motion_sidecar_content_digest(const char *json, char out_hex[65])
{
    return ms_content_digest_impl(json, out_hex, NULL);
}

static int ms_sha256_file(const char *path, char out_hex[65])
{
    FILE *f;
    unsigned char buf[8192], digest[32];
    size_t n;
    MsSha256 sha;
    if (!path || !out_hex || !(f = fopen(path, "rb"))) return 0;
    ms_sha256_init(&sha);
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) ms_sha256_update(&sha, buf, n);
    if (ferror(f)) { fclose(f); return 0; }
    fclose(f);
    ms_sha256_final(&sha, digest);
    ms_sha256_hex(digest, out_hex);
    return 1;
}

int motion_sidecar_source_matches(const MotionSidecar *sidecar, const char *glb_path)
{
    const char *base;
    char digest[65];
    if (!sidecar || !glb_path || !sidecar->source_glb[0] ||
        !ms_is_hex_digest(sidecar->source_sha256)) return 0;
    base = strrchr(glb_path, '/');
    {
        const char *backslash = strrchr(glb_path, '\\');
        if (!base || (backslash && backslash > base)) base = backslash;
    }
    base = base ? base + 1 : glb_path;
    return strcmp(base, sidecar->source_glb) == 0 &&
           ms_sha256_file(glb_path, digest) && strcmp(digest, sidecar->source_sha256) == 0;
}


/* ---- tiny JSON helpers (schema-scoped, not a general parser) ------------- */

static const char *ms_skip_ws(const char *p, const char *e)
{
    while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ',')) p++;
    return p;
}

/* Value extent: string -> closing quote, object/array -> matched brace,
 * scalar -> end of token. */
static const char *ms_val_end(const char *v, const char *e)
{
    if (v >= e) return v;
    if (*v == '"') {
        const char *q = v + 1;
        while (q < e && *q != '"') {
            if (*q == '\\') q++;
            q++;
        }
        return q < e ? q + 1 : e;
    }
    if (*v == '{' || *v == '[') {
        char open = *v, close = (open == '{') ? '}' : ']';
        int depth = 1;
        const char *q = v + 1;
        while (q < e && depth) {
            if (*q == '"') {
                q++;
                while (q < e && *q != '"') {
                    if (*q == '\\') q++;
                    q++;
                }
            } else if (*q == open) depth++;
            else if (*q == close) depth--;
            q++;
        }
        return q;
    }
    const char *q = v;
    while (q < e && *q != ',' && *q != '}' && *q != ']' && *q != '\n') q++;
    return q;
}

/* Find "key" inside [p,e) and return a pointer to its value. `okey`
 * (optional) must also appear inside the value object — disambiguates names
 * shared by nested objects (e.g. finger group "middle"). */
static const char *ms_key(const char *p, const char *e, const char *key, const char *okey)
{
    size_t klen = strlen(key);
    const char *q = p;
    while (q + klen + 2 <= e) {
        if (*q == '"') {
            const char *qe = ms_val_end(q, e);
            if (qe - q - 2 == (ptrdiff_t)klen && !strncmp(q + 1, key, klen)) {
                const char *c = ms_skip_ws(qe, e);
                if (c < e && *c == ':') {
                    const char *v = ms_skip_ws(c + 1, e);
                    if (!okey) return v;
                    if (v < e && *v == '{') {
                        const char *close = ms_val_end(v, e);
                        if (ms_key(v + 1, close, okey, NULL)) return v;
                    }
                }
            }
            q = qe;
            continue;
        }
        q++;
    }
    return NULL;
}

static int ms_str(const char *v, char *out, size_t cap)
{
    if (!v || *v != '"' || cap == 0) return 0;
    const char *q = v + 1;
    size_t i = 0;
    while (*q && *q != '"' && i + 1 < cap) out[i++] = *q++;
    out[i] = 0;
    return *q == '"';
}

static int ms_num(const char *v, float *out)
{
    if (!v || !out) return 0;
    char *end = NULL;
    float f = strtof(v, &end);
    if (end == v || !isfinite(f)) return 0;
    *out = f;
    return 1;
}

/* next value in an array scan (items are objects or scalars) */
static int ms_next(const char **cursor, const char *close, const char **v, const char **ve)
{
    const char *q = ms_skip_ws(*cursor, close);
    if (q >= close || *q == ']' || *q == '}') return 0;
    const char *vstart = q;
    const char *vend = ms_val_end(vstart, close);
    if (vend <= vstart) return 0;
    *v = vstart;
    *ve = vend;
    *cursor = vend;
    return 1;
}

/* next "key": value pair in an object scan */
static int ms_kv(const char **cursor, const char *close,
                 const char **ks, const char **ke, const char **v, const char **ve)
{
    const char *q = ms_skip_ws(*cursor, close);
    if (q >= close || *q == '}' || *q != '"') return 0;
    const char *kstart = q;
    const char *kend = ms_val_end(q, close);
    q = ms_skip_ws(kend, close);
    if (q >= close || *q != ':') return 0;
    q = ms_skip_ws(q + 1, close);
    const char *vstart = q;
    const char *vend = ms_val_end(vstart, close);
    if (vend <= vstart) return 0;
    *ks = kstart; *ke = kend;
    *v = vstart; *ve = vend;
    *cursor = vend;
    return 1;
}

static int contact_kind(const char *s)
{
    if (!strcmp(s, "none")) return 0;
    if (!strcmp(s, "foot")) return 1;
    if (!strcmp(s, "hand")) return 2;
    if (!strcmp(s, "hand_reach")) return 3;
    if (!strcmp(s, "head_reach")) return 4;
    if (!strcmp(s, "hurley_bas") || !strcmp(s, "hurley")) return 5;
    return -1;
}

static const char FINGER_GROUP[5][8] = { "index", "middle", "ring", "pinky", "thumb" };

int motion_sidecar_load(const char *path, MotionSidecar *out)
{
    FILE *f;
    long n;
    char *text;
    const char *e, *root, *root_end;
    MotionSidecar ms;
    const char *v, *cur, *close;
    int ok = 1;

    if (!path || !out || !(f = fopen(path, "rb"))) return 0;
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) <= 0 || n > 16 * 1024 * 1024 ||
        fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
    text = (char *)malloc((size_t)n + 1);
    if (!text) { fclose(f); return 0; }
    if (fread(text, 1, (size_t)n, f) != (size_t)n) { free(text); fclose(f); return 0; }
    if (fclose(f) != 0) { free(text); return 0; }
    text[n] = '\0';
    e = text + n;

    memset(&ms, 0, sizeof ms);
    for (int a = 0; a < MS_MAX_ACTIONS; ++a) { ms.action_contact_frame[a] = -1; ms.action_contact_time[a] = -1.0f; }
    root = text;
    while (root < e && (*root == ' ' || *root == '\t' || *root == '\n' || *root == '\r')) ++root;
    if (root >= e || *root != '{' || !(root_end = ms_val_end(root, e)) || root_end > e) ok = 0;
    if (ok) {
        for (const char *tail = root_end; tail < e; ++tail)
            if (*tail != ' ' && *tail != '\t' && *tail != '\n' && *tail != '\r') ok = 0;
        e = root_end;
    }

    /* Exact schema contract, canonical content digest and provenance. */
    v = ok ? ms_key(root, e, "schema", NULL) : NULL;
    {
        char schema[48];
        if (!v || !ms_str(v, schema, sizeof schema) || strcmp(schema, "sforge.motion_sidecar/1")) ok = 0;
    }
    if (ok) {
        char calculated[65];
        v = ms_key(root, e, "content_sha256", NULL);
        if (!v || !ms_str(v, ms.content_sha256, sizeof ms.content_sha256) ||
            !ms_is_hex_digest(ms.content_sha256) ||
            !ms_content_digest_impl(text, calculated, NULL) ||
            strcmp(calculated, ms.content_sha256)) ok = 0;
    }
    if (ok) {
        char profile[sizeof ms.sport];
        const char *provenance = ms_key(root, e, "provenance", NULL);
        if (!provenance || *provenance != '{') ok = 0;
        else {
            const char *prov_end = ms_val_end(provenance, e);
            const char *q = ms_key(provenance, prov_end, "source_glb", NULL);
            if (!q || !ms_str(q, ms.source_glb, sizeof ms.source_glb) ||
                !ms.source_glb[0] || strchr(ms.source_glb, '/') || strchr(ms.source_glb, '\\')) ok = 0;
            q = ms_key(provenance, prov_end, "source_sha256", NULL);
            if (!q || !ms_str(q, ms.source_sha256, sizeof ms.source_sha256) ||
                !ms_is_hex_digest(ms.source_sha256)) ok = 0;
            q = ms_key(root, e, "sport", NULL);
            if (!q) q = ms_key(provenance, prov_end, "profile", NULL);
            if (q) {
                if (!ms_str(q, profile, sizeof profile)) ok = 0;
                else snprintf(ms.sport, sizeof ms.sport, "%s", profile);
            } else {
                /* Legacy schema/1 Gaelic artifacts predate explicit identity. */
                snprintf(ms.sport, sizeof ms.sport, "gaelic");
            }
        }
    }

    /* stride_limit is optional on sports without a presentation stride curve. */
    if (ok) {
        v = ms_key(root, e, "stride_limit", NULL);
        if (v) {
            if (*v != '{') ok = 0;
            else {
                close = ms_val_end(v, e);
                const char *q = ms_key(v, close, "scale_max", NULL);
                if (!q || !ms_num(q, &ms.stride_scale_max)) ok = 0;
                else ms.has_stride = 1;
                q = ms_key(v, close, "speed_min_mps", NULL);
                if (!q || !ms_num(q, &ms.stride_speed_min)) ok = 0;
                q = ms_key(v, close, "speed_ref_mps", NULL);
                if (!q || !ms_num(q, &ms.stride_speed_ref)) ok = 0;
            }
        }
    }
    if (ok) {
        v = ms_key(root, e, "ball", NULL);
        if (!v || *v != '{') ok = 0;
        else {
            close = ms_val_end(v, e);
            const char *q = ms_key(v, close, "radius_m", NULL);
            if (!q || !ms_num(q, &ms.ball_radius)) ok = 0;
            q = ms_key(v, close, "clearance_m", NULL);
            if (!q || !ms_num(q, &ms.ball_clearance)) ok = 0;
        }
    }
    if (ok) {
        v = ms_key(root, e, "sockets", NULL);
        if (v && *v == '[') {
            close = ms_val_end(v, e);
            cur = v + 1;
            const char *iv, *ive;
            while (ms_next(&cur, close, &iv, &ive)) {
                if (*iv != '{') continue;
                if (ms.n_sockets >= MS_MAX_SOCKETS) { ok = 0; break; }
                const char *item_end = ms_val_end(iv, ive);
                int si = ms.n_sockets;
                const char *q = ms_key(iv, item_end, "name", NULL);
                if (!q || !ms_str(q, ms.socket_name[si], sizeof ms.socket_name[si])) { ok = 0; break; }
                q = ms_key(iv, item_end, "bone", NULL);
                if (!q || !ms_str(q, ms.socket_bone[si], sizeof ms.socket_bone[si])) { ok = 0; break; }
                ++ms.n_sockets;
            }
        } else if (v) ok = 0;
    }
    if (ok) {
        v = ms_key(root, e, "rig", NULL);
        if (!v || *v != '{') ok = 0;
        else {
            close = ms_val_end(v, e);
            const char *fin = ms_key(v, close, "fingers_indexes", NULL);
            if (fin) {
                if (*fin != '{') ok = 0;
                else {
                    const char *fend = ms_val_end(fin, e);
                    for (int side = 0; side < 2 && ok; ++side) {
                        const char *sv = ms_key(fin, fend, side ? "right" : "left", NULL);
                        if (!sv || *sv != '{') { ok = 0; break; }
                        const char *send = ms_val_end(sv, e);
                        for (int g = 0; g < 5 && ok; ++g) {
                            const char *gv = ms_key(sv, send, FINGER_GROUP[g], "proximal");
                            if (!gv || *gv != '{') { ok = 0; break; }
                            const char *gend = ms_val_end(gv, e);
                            const char *seg[3] = { "proximal", "middle", "distal" };
                            for (int k = 0; k < 3; ++k) {
                                float fi;
                                const char *q = ms_key(gv, gend, seg[k], NULL);
                                if (!q || !ms_num(q, &fi) || fi < 0 || floorf(fi) != fi) { ok = 0; break; }
                                ms.fingers[side][g][k] = (int)fi;
                            }
                        }
                    }
                    ms.has_fingers = ok;
                }
            }
        }
    }
    if (ok) {
        v = ms_key(root, e, "actions", NULL);
        if (!v || *v != '{') ok = 0;
        else {
            close = ms_val_end(v, e);
            cur = v + 1;
            const char *ks, *ke, *row, *row_end;
            while (ok && ms_kv(&cur, close, &ks, &ke, &row, &row_end)) {
                char name[MS_MAX_NAME];
                if (!ms_str(ks, name, sizeof name) || *row != '{' || ms.n_actions >= MS_MAX_ACTIONS) { ok = 0; break; }
                int ai = ms.n_actions;
                snprintf(ms.action_name[ai], sizeof ms.action_name[ai], "%s", name);
                const char *item_end = ms_val_end(row, e);
                const char *q = ms_key(row, item_end, "clip", NULL);
                if (!q || !ms_str(q, ms.action_clip[ai], sizeof ms.action_clip[ai])) { ok = 0; break; }
                q = ms_key(row, item_end, "start_s", NULL);
                if (!q || !ms_num(q, &ms.action_start[ai])) { ok = 0; break; }
                q = ms_key(row, item_end, "end_s", NULL);
                if (!q || !ms_num(q, &ms.action_end[ai])) { ok = 0; break; }
                q = ms_key(row, item_end, "rate", NULL);
                if (!q || !ms_num(q, &ms.action_rate[ai])) { ok = 0; break; }
                q = ms_key(row, item_end, "contact", NULL);
                if (!q) { ok = 0; break; }
                char contact[24];
                if (!ms_str(q, contact, sizeof contact) ||
                    (ms.action_contact[ai] = contact_kind(contact)) < 0) { ok = 0; break; }
                q = ms_key(row, item_end, "contact_frame", NULL);
                if (q) {
                    float frame;
                    if (!ms_num(q, &frame) || frame < -1.0f || floorf(frame) != frame) { ok = 0; break; }
                    ms.action_contact_frame[ai] = (int)frame;
                }
                q = ms_key(row, item_end, "contact_time_s", NULL);
                if (q) {
                    if (!ms_num(q, &ms.action_contact_time[ai]) ||
                        ms.action_contact_time[ai] < -1.0f) { ok = 0; break; }
                }
                q = ms_key(row, item_end, "contact_bone", NULL);
                if (q && !ms_str(q, ms.action_contact_bone[ai], sizeof ms.action_contact_bone[ai])) { ok = 0; break; }
                ++ms.n_actions;
            }
        }
    }
    if (ok && (!ms.n_actions || !isfinite(ms.ball_radius) || ms.ball_radius < 0.02f || ms.ball_radius > 0.20f ||
               !isfinite(ms.ball_clearance) || ms.ball_clearance < 0.012f || ms.ball_clearance > 0.06f)) ok = 0;
    if (ok && ms.has_stride && (!isfinite(ms.stride_scale_max) || ms.stride_scale_max < 1.0f || ms.stride_scale_max > 3.0f ||
        !isfinite(ms.stride_speed_min) || ms.stride_speed_min < 0.0f ||
        !isfinite(ms.stride_speed_ref) || ms.stride_speed_ref <= ms.stride_speed_min)) ok = 0;
    for (int i = 0; i < ms.n_actions && ok; ++i) {
        if (!ms.action_name[i][0] || !ms.action_clip[i][0] || ms.action_start[i] < 0.0f ||
            ms.action_end[i] <= ms.action_start[i] || ms.action_rate[i] <= 0.0f ||
            ms.action_contact_frame[i] < -1 ||
            (ms.action_contact_frame[i] >= 0 && !ms.action_contact_bone[i][0])) ok = 0;
        for (int j = 0; j < i; ++j)
            if (!strcmp(ms.action_name[i], ms.action_name[j])) ok = 0;
    }
    if (!ok) { free(text); return 0; }
    ms.valid = 1;
    *out = ms;
    free(text);
    return 1;
}
