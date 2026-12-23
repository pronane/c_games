/* Deterministic AI-vs-AI match recording (#1030) shared by Gaelic Football 3D and
 * Hurling 3D frontends. Included once from each game's src/main.c right before
 * main() so both games use the exact same manifest/trace/pipe contract.
 *
 * Invariants:
 *  - Steps the real match simulation via game_update_two(&game, NULL, NULL, SPORTS_FIXED_DT)
 *    once per fixed 1/60 s tick. NULL inputs => human_team = {0, 0} (CPU vs CPU).
 *  - Match clock advances only via advanceMatchClock(SPORTS_FIXED_DT) once per tick
 *    (normal matchSettings.match_minutes scaling inside advanceMatchClock, never sped up).
 *  - Sim trace and event trace are emitted per SIM TICK, never per captured frame,
 *    so simTraceSha256 and eventTraceSha256 do not depend on --record-fps or wall speed.
 *  - One real captured framebuffer per capture slot is fed to ffmpeg at -r <fps>.
 *    Nothing pads frames, duplicates frames or trims prep/failures from the video.
 *  - Config errors return 2 from recEarlyParse() BEFORE window creation or any file writes.
 *  - Runtime/ffmpeg/disk/wall-ceiling/decode failures close ffmpeg stdin and wait for
 *    it (finalizing moov for partial MP4s), write complete:false + specific non-empty
 *    missing[], and return exit code 1. humanReview is always "pending", never approved.
 */
#ifndef SPORTS_CORE_MATCH_RECORDER_H
#define SPORTS_CORE_MATCH_RECORDER_H

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#ifndef _WIN32
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/statvfs.h>
#include <poll.h>
#endif

#ifndef MREC_SPORT_ENUM
#define MREC_SPORT_ENUM "gaelic-football-3d"
#endif
#ifndef MREC_HOME_DEF
#define MREC_HOME_DEF 0
#endif
#ifndef MREC_AWAY_DEF
#define MREC_AWAY_DEF 1
#endif
#ifndef MREC_BALL_ASSET
#define MREC_BALL_ASSET "assets/models/gaelic_ball.glb"
#endif
#ifndef MREC_AWAY_ASSET
#define MREC_AWAY_ASSET ((const char *)0)
#endif
#ifndef MREC_EXTRA_ASSET
#define MREC_EXTRA_ASSET ((const char *)0)
#endif
#ifndef MREC_ASSET_PREFIX
#define MREC_ASSET_PREFIX ""
#endif
#ifndef MREC_SETPIECE_STEP
#define MREC_SETPIECE_STEP(dt_) do { (void)(dt_); setPieceWatch(dt_); } while (0)
#endif

#define REC_TOOL_VERSION "c-match-recorder/1.0"
#define REC_MISSING_MAX 16

static const char *recordMatchPath = NULL;

typedef struct {
    const char *outPath;
    const char *manifestPath;
    const char *tracePath;
    const char *eventPath;
    const char *frameTracePath;
    const char *framesDir;       /* optional: directory for timestamped PNG stills */
    const char *ffmpegBin;
    int width, height;
    int fps;                     /* capture fps; must divide 60 */
    uint32_t seed;
    long long targetTicks;
    long long maxTicks;          /* safety ceiling (configurable) */
    double maxWallSeconds;       /* wall-clock safety ceiling (configurable) */
    double minFreeMb;
    double secondsReq;
    long long ticksReq;
    int cameraPolicy;            /* 0 = legacy AI demo director; 1 = camMode 0 broadcast preset */
    int homeCounty, awayCounty;
    int wantContactSheet;
    int wallDelayMs;             /* extra wall delay per captured frame (invariance tests) */
} RecConfig;
static RecConfig s_rec;

#ifndef _WIN32
typedef struct { uint32_t s[8]; uint64_t bytes; unsigned char buf[64]; size_t used; } RecSha;
static uint32_t recRor(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static void recShaBlock(RecSha *c, const unsigned char *p)
{
    static const uint32_t K[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
    };
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) | ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = recRor(w[i - 15], 7) ^ recRor(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = recRor(w[i - 2], 17) ^ recRor(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = c->s[0], b = c->s[1], cc = c->s[2], d = c->s[3], e = c->s[4], f = c->s[5], g = c->s[6], h = c->s[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = recRor(e, 6) ^ recRor(e, 11) ^ recRor(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + K[i] + w[i];
        uint32_t S0 = recRor(a, 2) ^ recRor(a, 13) ^ recRor(a, 22);
        uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->s[0] += a; c->s[1] += b; c->s[2] += cc; c->s[3] += d;
    c->s[4] += e; c->s[5] += f; c->s[6] += g; c->s[7] += h;
}
static void recShaInit(RecSha *c)
{
    c->s[0] = 0x6a09e667u; c->s[1] = 0xbb67ae85u; c->s[2] = 0x3c6ef372u; c->s[3] = 0xa54ff53au;
    c->s[4] = 0x510e527fu; c->s[5] = 0x9b05688cu; c->s[6] = 0x1f83d9abu; c->s[7] = 0x5be0cd19u;
    c->bytes = 0; c->used = 0;
}
static void recShaUpdate(RecSha *c, const void *data, size_t n)
{
    const unsigned char *p = (const unsigned char *)data;
    c->bytes += (uint64_t)n;
    while (n > 0) {
        size_t take = 64 - c->used;
        if (take > n) take = n;
        memcpy(c->buf + c->used, p, take);
        c->used += take; p += take; n -= take;
        if (c->used == 64) { recShaBlock(c, c->buf); c->used = 0; }
    }
}
static void recShaFinal(RecSha *c, char hex[65])
{
    uint64_t bits = c->bytes * 8u;
    c->buf[c->used++] = 0x80;
    if (c->used == 64) { recShaBlock(c, c->buf); c->used = 0; }
    while (c->used != 56) {
        c->buf[c->used++] = 0;
        if (c->used == 64) { recShaBlock(c, c->buf); c->used = 0; }
    }
    for (int i = 0; i < 8; i++) c->buf[56 + i] = (unsigned char)((bits >> (56 - 8 * i)) & 0xffu);
    recShaBlock(c, c->buf);
    for (int i = 0; i < 8; i++) snprintf(hex + i * 8, 9, "%08x", (unsigned)c->s[i]);
}
static int recFileSha256(const char *path, char hex[65])
{
    hex[0] = '\0';
    if (!path || !path[0]) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    RecSha s; recShaInit(&s);
    unsigned char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) recShaUpdate(&s, buf, n);
    int ok = ferror(f) == 0;
    fclose(f);
    if (!ok) return 0;
    recShaFinal(&s, hex);
    return 1;
}
static uint64_t recFnv1a64(const unsigned char *p, size_t n, uint64_t h)
{
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 0x100000001b3ULL; }
    return h;
}
static void recJsonStr(FILE *f, const char *s)
{
    fputc('"', f);
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
            if (*p == '"' || *p == '\\') { fputc('\\', f); fputc(*p, f); }
            else if (*p == '\n') fputs("\\n", f);
            else if (*p == '\r') fputs("\\r", f);
            else if (*p == '\t') fputs("\\t", f);
            else if (*p < 0x20) fprintf(f, "\\u%04x", (unsigned)*p);
            else fputc(*p, f);
        }
    }
    fputc('"', f);
}
#endif /* !_WIN32 */
static void recUsageErr(const char *msg, const char *arg)
{
    fprintf(stderr, "RECORD_MATCH_CONFIG_ERROR: %s%s%s\n", msg, arg ? ": " : "", arg ? arg : "");
}
#ifndef _WIN32
#define REC_ISFINITE(x) ((x) == (x) && (x) < 1e300 && (x) > -1e300)

static char *recStrdup(const char *s)
{
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n + 1);
    return p;
}
static int recWriteAll(int fd, const unsigned char *buf, size_t n)
{
    size_t off = 0;
    while (off < n) {
        ssize_t w = write(fd, buf + off, n - off);
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        if (w == 0) return -1;
        off += (size_t)w;
    }
    return 0;
}

static int recStrictInt(const char *s, long long lo, long long hi, long long *out)
{
    if (!s || !*s) return 0;
    char *end = NULL;
    errno = 0;
    long long v = strtoll(s, &end, 10);
    if (errno != 0 || !end || *end != '\0') return 0;
    if (v < lo || v > hi) return 0;
    *out = v;
    return 1;
}
static int recStrictDouble(const char *s, double lo, double hi, double *out)
{
    if (!s || !*s) return 0;
    char *end = NULL;
    errno = 0;
    double v = strtod(s, &end);
    if (errno != 0 || !end || *end != '\0' || !REC_ISFINITE(v)) return 0;
    if (v < lo || v > hi) return 0;
    *out = v;
    return 1;
}
static int recAbsPath(const char *inPath, char **out)
{
    if (!inPath || !inPath[0]) return 0;
    if (inPath[0] == '/') { *out = recStrdup(inPath); return *out != NULL; }
    char cwd[2048];
    if (!getcwd(cwd, sizeof cwd)) return 0;
    size_t need = strlen(cwd) + strlen(inPath) + 3;
    char *full = (char *)malloc(need);
    if (!full) return 0;
    snprintf(full, need, "%s/%s", cwd, inPath);
    *out = full;
    return 1;
}
#endif /* !_WIN32 */

static int recEarlyParse(int argc, char **argv)
{
    memset(&s_rec, 0, sizeof s_rec);
    s_rec.width = 1280; s_rec.height = 720; s_rec.fps = 15;
    s_rec.seed = 20261030u;
    s_rec.maxTicks = 10800000LL;
    s_rec.maxWallSeconds = 21600.0;
    s_rec.minFreeMb = 64.0;
    s_rec.cameraPolicy = 0;
    s_rec.homeCounty = homeCounty;
    s_rec.awayCounty = awayCounty;

    const char *outArg = NULL;
#ifndef _WIN32
    const char *manArg = NULL, *trArg = NULL, *evArg = NULL, *ftArg = NULL, *ffArg = NULL, *frArg = NULL;
    int secGiven = 0, tickGiven = 0;
#endif
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        /* Never touch the legacy --record-intro / --record-motion flags. */
        if (!strcmp(a, "--record-match")) {
            if (i + 1 >= argc) { recUsageErr("--record-match requires an output MP4 path", NULL); return 2; }
            outArg = argv[++i];
        }
#ifdef _WIN32
        else if (!strcmp(a, "--record-contact-sheet")) { /* parsed only on POSIX */ }
        else if (!strcmp(a, "--record-seconds") || !strcmp(a, "--record-ticks") || !strcmp(a, "--record-fps") ||
                 !strcmp(a, "--seed") || !strcmp(a, "--record-seed") || !strcmp(a, "--capture-seed") ||
                 !strcmp(a, "--record-width") || !strcmp(a, "--record-height") || !strcmp(a, "--record-camera") ||
                 !strcmp(a, "--record-max-wall-seconds") || !strcmp(a, "--record-max-ticks") || !strcmp(a, "--record-min-free-mb") ||
                 !strcmp(a, "--record-home") || !strcmp(a, "--record-away") || !strcmp(a, "--ffmpeg") || !strcmp(a, "--manifest") ||
                 !strcmp(a, "--trace-out") || !strcmp(a, "--record-event-trace") || !strcmp(a, "--record-frame-trace") ||
                 !strcmp(a, "--record-wall-delay-ms") || !strcmp(a, "--record-frames")) {
            if (i + 1 < argc) i++;
        }
#else
        else if (!strcmp(a, "--record-seconds")) {
            double v;
            if (i + 1 >= argc || !recStrictDouble(argv[i + 1], 0.000001, 1e7, &v)) { recUsageErr("--record-seconds must be a positive finite number", i + 1 < argc ? argv[i + 1] : NULL); return 2; }
            s_rec.secondsReq = v; secGiven = 1; i++;
        } else if (!strcmp(a, "--record-ticks")) {
            long long v;
            if (i + 1 >= argc || !recStrictInt(argv[i + 1], 1, 1000000000000LL, &v)) { recUsageErr("--record-ticks must be a positive integer", i + 1 < argc ? argv[i + 1] : NULL); return 2; }
            s_rec.ticksReq = v; tickGiven = 1; i++;
        } else if (!strcmp(a, "--record-fps")) {
            long long v;
            if (i + 1 >= argc || !recStrictInt(argv[i + 1], 1, 60, &v) || (60 % v) != 0) {
                recUsageErr("--record-fps must divide 60 exactly (1,2,3,4,5,6,10,12,15,20,30,60)", i + 1 < argc ? argv[i + 1] : NULL); return 2;
            }
            s_rec.fps = (int)v; i++;
        } else if (!strcmp(a, "--seed") || !strcmp(a, "--record-seed") || !strcmp(a, "--capture-seed")) {
            long long v;
            if (i + 1 >= argc || !recStrictInt(argv[i + 1], 0, 4294967295LL, &v)) { recUsageErr("--seed must be an integer in [0, 4294967295]", i + 1 < argc ? argv[i + 1] : NULL); return 2; }
            s_rec.seed = (uint32_t)v; i++;
        } else if (!strcmp(a, "--record-width")) {
            long long v;
            if (i + 1 >= argc || !recStrictInt(argv[i + 1], 64, 7680, &v)) { recUsageErr("--record-width must be in [64, 7680]", i + 1 < argc ? argv[i + 1] : NULL); return 2; }
            s_rec.width = (int)v; i++;
        } else if (!strcmp(a, "--record-height")) {
            long long v;
            if (i + 1 >= argc || !recStrictInt(argv[i + 1], 64, 4320, &v)) { recUsageErr("--record-height must be in [64, 4320]", i + 1 < argc ? argv[i + 1] : NULL); return 2; }
            s_rec.height = (int)v; i++;
        } else if (!strcmp(a, "--record-camera")) {
            if (i + 1 >= argc) { recUsageErr("--record-camera requires legacy or broadcast", NULL); return 2; }
            const char *v = argv[++i];
            if (!strcmp(v, "legacy")) s_rec.cameraPolicy = 0;
            else if (!strcmp(v, "broadcast")) s_rec.cameraPolicy = 1;
            else { recUsageErr("unknown --record-camera policy (expected legacy|broadcast)", v); return 2; }
        } else if (!strcmp(a, "--record-max-wall-seconds")) {
            double v;
            if (i + 1 >= argc || !recStrictDouble(argv[i + 1], 0.01, 1e7, &v)) { recUsageErr("--record-max-wall-seconds must be > 0", i + 1 < argc ? argv[i + 1] : NULL); return 2; }
            s_rec.maxWallSeconds = v; i++;
        } else if (!strcmp(a, "--record-max-ticks")) {
            long long v;
            if (i + 1 >= argc || !recStrictInt(argv[i + 1], 1, 1000000000000LL, &v)) { recUsageErr("--record-max-ticks must be >= 1", i + 1 < argc ? argv[i + 1] : NULL); return 2; }
            s_rec.maxTicks = v; i++;
        } else if (!strcmp(a, "--record-min-free-mb")) {
            double v;
            if (i + 1 >= argc || !recStrictDouble(argv[i + 1], 0.0, 1e9, &v)) { recUsageErr("--record-min-free-mb must be >= 0", i + 1 < argc ? argv[i + 1] : NULL); return 2; }
            s_rec.minFreeMb = v; i++;
        } else if (!strcmp(a, "--record-home") || !strcmp(a, "--record-away")) {
            long long v;
            int isHome = !strcmp(a, "--record-home");
            if (i + 1 >= argc || !recStrictInt(argv[i + 1], 0, GAME_TEAM_COUNT - 1, &v)) {
                recUsageErr(isHome ? "--record-home out of team range" : "--record-away out of team range", i + 1 < argc ? argv[i + 1] : NULL); return 2;
            }
            if (isHome) s_rec.homeCounty = (int)v; else s_rec.awayCounty = (int)v;
            i++;
        } else if (!strcmp(a, "--ffmpeg") || !strcmp(a, "--manifest") || !strcmp(a, "--trace-out") ||
                   !strcmp(a, "--record-event-trace") || !strcmp(a, "--record-frame-trace") || !strcmp(a, "--record-frames")) {
            if (i + 1 >= argc || argv[i + 1][0] == '\0') { recUsageErr("option requires a non-empty path argument", a); return 2; }
            const char *v = argv[++i];
            if (!strcmp(a, "--ffmpeg")) ffArg = v;
            else if (!strcmp(a, "--manifest")) manArg = v;
            else if (!strcmp(a, "--trace-out")) trArg = v;
            else if (!strcmp(a, "--record-event-trace")) evArg = v;
            else if (!strcmp(a, "--record-frame-trace")) ftArg = v;
            else frArg = v;
        } else if (!strcmp(a, "--record-contact-sheet")) {
            s_rec.wantContactSheet = 1;
        } else if (!strcmp(a, "--record-wall-delay-ms")) {
            long long v;
            if (i + 1 >= argc || !recStrictInt(argv[i + 1], 0, 600000, &v)) { recUsageErr("--record-wall-delay-ms must be >= 0", i + 1 < argc ? argv[i + 1] : NULL); return 2; }
            s_rec.wallDelayMs = (int)v; i++;
        }
#endif
    }
    if (!outArg) return 0;
#ifdef _WIN32
    recUsageErr("--record-match is supported on POSIX (Linux/macOS) hosts in this build", NULL);
    return 2;
#else
    if (!outArg[0]) { recUsageErr("--record-match output path must not be empty", NULL); return 2; }
    if (secGiven && tickGiven) { recUsageErr("use either --record-seconds OR --record-ticks, not both", NULL); return 2; }
    if (secGiven && !(s_rec.secondsReq > 0.0)) { recUsageErr("--record-seconds must be > 0", NULL); return 2; }
    if (tickGiven && s_rec.ticksReq <= 0) { recUsageErr("--record-ticks must be a positive integer", NULL); return 2; }
    if (s_rec.fps <= 0 || (60 % s_rec.fps) != 0) {
        recUsageErr("--record-fps must divide 60 so ticksPerFrame=60/fps is exact", NULL); return 2;
    }
    if (s_rec.width < 64 || s_rec.height < 64 || s_rec.width > 7680 || s_rec.height > 4320 ||
        (s_rec.width % 2) != 0 || (s_rec.height % 2) != 0) {
        recUsageErr("--record-width/--record-height must be positive even numbers in [64,7680]x[64,4320]", NULL); return 2;
    }
    if (!(s_rec.maxWallSeconds > 0.0) || s_rec.maxTicks < 1 || s_rec.minFreeMb < 0.0) { recUsageErr("safety ceilings must be positive", NULL); return 2; }
    if (!secGiven && !tickGiven) s_rec.secondsReq = 60.0;
    s_rec.targetTicks = tickGiven ? s_rec.ticksReq : (long long)(s_rec.secondsReq * 60.0 + 0.5);
    if (s_rec.targetTicks <= 0) { recUsageErr("requested duration rounds to 0 ticks", NULL); return 2; }
    if (s_rec.targetTicks > s_rec.maxTicks) { recUsageErr("requested sim ticks exceed --record-max-ticks safety ceiling", NULL); return 2; }

    char *tmp = NULL;
    if (!recAbsPath(outArg, &tmp)) { recUsageErr("cannot resolve absolute output path", outArg); return 2; }
    recordMatchPath = tmp; s_rec.outPath = tmp;
    if (manArg) { if (!recAbsPath(manArg, &tmp)) { recUsageErr("cannot resolve --manifest path", manArg); return 2; } }
    else { tmp = (char *)malloc(strlen(s_rec.outPath) + 16); if (!tmp) return 2; sprintf(tmp, "%s.manifest.json", s_rec.outPath); }
    s_rec.manifestPath = tmp;
    if (trArg) { if (!recAbsPath(trArg, &tmp)) { recUsageErr("cannot resolve --trace-out path", trArg); return 2; } s_rec.tracePath = tmp; }
    else { tmp = (char *)malloc(strlen(s_rec.outPath) + 16); if (!tmp) return 2; sprintf(tmp, "%s.trace.jsonl", s_rec.outPath); s_rec.tracePath = tmp; }
    if (evArg) { if (!recAbsPath(evArg, &tmp)) { recUsageErr("cannot resolve --record-event-trace path", evArg); return 2; } s_rec.eventPath = tmp; }
    else { tmp = (char *)malloc(strlen(s_rec.outPath) + 16); if (!tmp) return 2; sprintf(tmp, "%s.events.jsonl", s_rec.outPath); s_rec.eventPath = tmp; }
    if (ftArg) { if (!recAbsPath(ftArg, &tmp)) { recUsageErr("cannot resolve --record-frame-trace path", ftArg); return 2; } s_rec.frameTracePath = tmp; }
    else { tmp = (char *)malloc(strlen(s_rec.outPath) + 18); if (!tmp) return 2; sprintf(tmp, "%s.frames.jsonl", s_rec.outPath); s_rec.frameTracePath = tmp; }
    s_rec.framesDir = NULL;
    if (frArg) { if (!recAbsPath(frArg, &tmp)) { recUsageErr("cannot resolve --record-frames dir", frArg); return 2; } s_rec.framesDir = tmp; }
    if (ffArg) s_rec.ffmpegBin = recStrdup(ffArg);
    else if (getenv("FFMPEG") && getenv("FFMPEG")[0]) s_rec.ffmpegBin = recStrdup(getenv("FFMPEG"));
    else s_rec.ffmpegBin = "ffmpeg";
    return 0;
#endif
}

#if defined(GRAPHICS_API_OPENGL_SOFTWARE)
extern void swReadPixels(int x, int y, int w, int h, unsigned int format, unsigned int type, void *pixels);
#define REC_READ_PIXELS(w_, h_, buf_) swReadPixels(0, 0, (w_), (h_), 0x1908u, 0x1401u, (buf_))
#else
extern unsigned char *rlReadScreenPixels(int width, int height);
#define REC_READ_PIXELS(w_, h_, buf_) do { unsigned char *rp_ = rlReadScreenPixels((w_), (h_)); if (rp_) { memcpy((buf_), rp_, (size_t)(w_) * (size_t)(h_) * 4u); MemFree(rp_); } } while (0)
#endif

#ifndef _WIN32
/* #1049 render probe. Before the match starts, draw three known colours and one custom-shader patch,
 * read them back through the SAME path that feeds ffmpeg, and check them. A red/blue swap in the capture
 * path stops the recording. A renderer that cannot run the game's shaders still records (its simulation
 * traces are valid) but its picture is marked unfit for visual review. */
typedef struct RecRenderProbe { int channelOrderOk, shadersActive; unsigned char red[3], green[3], blue[3], shader[3]; } RecRenderProbe;

static int recProbeNear(const unsigned char *px, int r, int g, int b)
{
    return abs((int)px[0] - r) <= 12 && abs((int)px[1] - g) <= 12 && abs((int)px[2] - b) <= 12;
}

static RecRenderProbe recRunRenderProbe(int w, int h)
{
    static const char *fs330 =
        "#version 330\nout vec4 finalColor;\nvoid main() { finalColor = vec4(1.0, 0.5, 0.0, 1.0); }\n";
    RecRenderProbe p; memset(&p, 0, sizeof p);
    unsigned char *buf = (unsigned char *)calloc((size_t)w * (size_t)h, 4u);
    if (!buf) return p;
    Shader sh = LoadShaderFromMemory(NULL, fs330);
    int q = w / 4;
    BeginDrawing();
    ClearBackground(BLACK);
    DrawRectangle(0, 0, q, h, (Color){ 220, 30, 20, 255 });
    DrawRectangle(q, 0, q, h, (Color){ 30, 210, 40, 255 });
    DrawRectangle(2 * q, 0, q, h, (Color){ 20, 40, 230, 255 });
    BeginShaderMode(sh);
    DrawRectangle(3 * q, 0, w - 3 * q, h, (Color){ 0, 0, 90, 255 });   /* stays dark blue if the shader never runs */
    EndShaderMode();
    rlDrawRenderBatchActive();
    REC_READ_PIXELS(w, h, buf);
    EndDrawing();
    {
        unsigned char *out[4] = { p.red, p.green, p.blue, p.shader };
        for (int i = 0; i < 4; i++) {
            const unsigned char *px = buf + ((size_t)(h / 2) * (size_t)w + (size_t)(i * q + q / 2)) * 4u;
            out[i][0] = px[0]; out[i][1] = px[1]; out[i][2] = px[2];
        }
    }
    p.channelOrderOk = recProbeNear(p.red, 220, 30, 20) && recProbeNear(p.green, 30, 210, 40) && recProbeNear(p.blue, 20, 40, 230);
    p.shadersActive = recProbeNear(p.shader, 255, 128, 0);
    UnloadShader(sh);
    free(buf);
    return p;
}

static void recTrimTailSlashes(char *p)
{
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/') p[--n] = '\0';
}
static int recMakeDirs(const char *dirPath)
{
    char *tmp = recStrdup(dirPath);
    if (!tmp) return 0;
    recTrimTailSlashes(tmp);
    if (!tmp[0]) { free(tmp); return 1; }
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) { free(tmp); return 0; }
            *p = '/';
        }
    }
    int ok = (mkdir(tmp, 0755) == 0 || errno == EEXIST);
    free(tmp);
    return ok;
}
static int recEnsureParentDir(const char *filePath)
{
    char *tmp = recStrdup(filePath);
    if (!tmp) return 0;
    char *slash = strrchr(tmp, '/');
    int ok = 1;
    if (slash) {
        if (slash == tmp) slash[1] = '\0';
        else *slash = '\0';
        ok = recMakeDirs(tmp);
    }
    free(tmp);
    return ok;
}
static double recFreeDiskMb(const char *absFilePath)
{
    struct statvfs vfs;
    if (statvfs(absFilePath, &vfs) != 0) return -1.0;
    unsigned long bsize = vfs.f_frsize ? (unsigned long)vfs.f_frsize : (unsigned long)vfs.f_bsize;
    return (double)vfs.f_bavail * (double)bsize / (1024.0 * 1024.0);
}
static char s_ffErr[1024];
static int s_ffErrFd = -1;
static void recDrainFfErr(void)
{
    if (s_ffErrFd < 0) return;
    for (;;) {
        char tmp[256];
        ssize_t n = read(s_ffErrFd, tmp, sizeof tmp);
        if (n < 0) { if (errno == EINTR) continue; return; }
        if (n <= 0) return;
        size_t cur = strlen(s_ffErr);
        if (cur + (size_t)n > sizeof s_ffErr - 1) {
            size_t drop = cur + (size_t)n - (sizeof s_ffErr - 1);
            if (drop > cur) drop = cur;
            memmove(s_ffErr, s_ffErr + drop, cur - drop);
            s_ffErr[cur - drop] = '\0';
        }
        size_t clen = strlen(s_ffErr);
        memcpy(s_ffErr + clen, tmp, (size_t)n);
        s_ffErr[clen + (size_t)n] = '\0';
    }
}
/* Starts ffmpeg reading raw RGBA frames on stdin. Returns child stdin pipe fd >=0, or -1. */
static int recOpenFfmpeg(const char *ffmpeg, const char *outPath, int w, int h, int fps, pid_t *pidOut)
{
    int fds[2], efds[2];
    s_ffErr[0] = '\0';
    if (pipe(fds) != 0) return -1;
    if (pipe(efds) != 0) { close(fds[0]); close(fds[1]); return -1; }
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); close(efds[0]); close(efds[1]); return -1; }
    if (pid == 0) {
        close(fds[1]); close(efds[0]);
        if (dup2(fds[0], STDIN_FILENO) < 0 || dup2(efds[1], STDERR_FILENO) < 0) _exit(126);
        close(fds[0]); close(efds[1]);
        int dn = open("/dev/null", O_WRONLY);
        if (dn >= 0) { dup2(dn, STDOUT_FILENO); close(dn); }
        char sz[64], fr[32];
        snprintf(sz, sizeof sz, "%dx%d", w, h);
        snprintf(fr, sizeof fr, "%d", fps);
        char *const args[] = {
            (char *)ffmpeg, "-y", "-hide_banner", "-loglevel", "error",
            "-f", "rawvideo", "-pix_fmt", "rgba", "-s", sz, "-r", fr, "-i", "-",
            "-an", "-c:v", "libx264", "-preset", "veryfast", "-crf", "20",
            "-pix_fmt", "yuv420p", "-movflags", "+faststart", (char *)outPath, NULL
        };
        execvp(ffmpeg, args);
        { const char *em = "failed to exec ffmpeg (not on PATH or not executable)\n"; (void)write(STDERR_FILENO, em, strlen(em)); }
        _exit(127);
    }
    close(fds[0]); close(efds[1]);
    fcntl(efds[0], F_SETFL, O_NONBLOCK);
    s_ffErrFd = efds[0];
    *pidOut = pid;
    return fds[1];
}

static void recCloseFfmpegErr(void)
{
    recDrainFfErr();
    if (s_ffErrFd >= 0) { close(s_ffErrFd); s_ffErrFd = -1; }
}

static int recExecCapture(char *const args[], char **outBuf)
{
    int fds[2];
    if (pipe(fds) != 0) return -1;
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return -1; }
    if (pid == 0) {
        close(fds[0]);
        if (dup2(fds[1], STDOUT_FILENO) < 0 || dup2(fds[1], STDERR_FILENO) < 0) _exit(126);
        close(fds[1]);
        execvp(args[0], args);
        _exit(127);
    }
    close(fds[1]);
    size_t cap = 65536, used = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) { close(fds[0]); while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {} return -1; }
    for (;;) {
        if (used + 8192 > cap) {
            cap *= 2;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) break;
            buf = nb;
        }
        ssize_t n = read(fds[0], buf + used, cap - used - 1);
        if (n < 0) { if (errno == EINTR) continue; break; }
        if (n == 0) break;
        used += (size_t)n;
        if (used > 4 * 1024 * 1024) break;   /* guard unbounded log spam */
    }
    if (used < cap) buf[used] = '\0'; else buf[cap - 1] = '\0';
    close(fds[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (outBuf) *outBuf = buf; else free(buf);
    return (WIFEXITED(status) ? WEXITSTATUS(status) : -1);
}
static void recShortReason(const char *src, char *dst, size_t cap)
{
    size_t j = 0;
    if (!src) { if (cap) dst[0] = '\0'; return; }
    for (size_t i = 0; src[i] && j + 2 < cap; i++) {
        char c = src[i];
        if (c == '\n' || c == '\r') c = ' ';
        if (c == ' ' && j > 0 && dst[j - 1] == ' ') continue;
        if (src[i] != ' ' && src[i] != '\n' && src[i] != '\r') dst[j++] = c;
        else if (j > 0) dst[j++] = ' ';
    }
    while (j > 0 && dst[j - 1] == ' ') j--;
    dst[j] = '\0';
}
/* Decode encoded MP4 back with ffmpeg: real frame count, WxH, fps, pix_fmt and consecutive duplicates.
 * Duplicate metric (identical across all three sports):
 *   decode with `ffmpeg -v error -i <mp4> -f rawvideo -pix_fmt rgb24 -`;
 *   frame 0 is unique; frame i>0 is a duplicate iff its FNV-1a-64 hash of raw rgb24 bytes equals frame i-1's.
 *   Therefore uniqueFrames + duplicateFrames == decodedFrames always.
 * stderr from ffmpeg is captured in a tmpfile() (not a pipe, so a verbose encoder error cannot deadlock). */
static int recInspectMp4(const char *ffmpeg, const char *mp4Path, int wantW, int wantH,
                         int *outDecodedFrames, int *outUniqueFrames, int *outDupFrames,
                         double *outEncFps, double *outDurationSec, int *outPixW, int *outPixH,
                         char pixFmt[32], char decodeNote[192])
{
    decodeNote[0] = '\0';
    if (!ffmpeg || !ffmpeg[0]) ffmpeg = "ffmpeg";
    {
        char *info = NULL;
        char *args[] = { (char *)ffmpeg, "-hide_banner", "-i", (char *)mp4Path, NULL };
        recExecCapture(args, &info);
        if (!info) return -1;
        double dur = 0.0, fps = 0.0;
        const char *dpos = strstr(info, "Duration: ");
        if (dpos) {
            int hh = 0, mm = 0; double ss = 0.0;
            if (sscanf(dpos + 10, "%d:%d:%lf", &hh, &mm, &ss) == 3) dur = hh * 3600.0 + mm * 60.0 + ss;
        }
        const char *fpsPos = strstr(info, " fps");
        if (fpsPos) {
            const char *start = fpsPos;
            while (start > info && ((start[-1] >= '0' && start[-1] <= '9') || start[-1] == '.')) start--;
            fps = atof(start);
        }
        int pw = 0, ph = 0;
        const char *vpos = strstr(info, "Video:");
        if (vpos) {
            const char *lineEnd = strchr(vpos, '\n');
            for (const char *p = vpos; *p && (!lineEnd || p < lineEnd); p++) {
                if (*p >= '0' && *p <= '9') {
                    int w = atoi(p);
                    const char *x = p;
                    while (*x >= '0' && *x <= '9') x++;
                    if (*x == 'x') {
                        int h = atoi(x + 1);
                        if (w >= 64 && h >= 64) { pw = w; ph = h; break; }
                    }
                }
            }
        }
        if (outEncFps) *outEncFps = fps;
        if (outDurationSec) *outDurationSec = dur;
        if (outPixW) *outPixW = pw;
        if (outPixH) *outPixH = ph;
        if (pixFmt) {
            pixFmt[0] = '\0';
            if (vpos) {
                /* First token after "Video:" line's codec name is pix_fmt (..., yuv420p(progressive), ...). */
                const char *p = vpos;
                const char *lineEnd = strchr(vpos, '\n');
                while (*p && (!lineEnd || p < lineEnd)) {
                    if (strncmp(p, "yuv", 3) == 0) {
                        int n = 0;
                        while (n < 28 && ((p[n] >= 'a' && p[n] <= 'z') || (p[n] >= '0' && p[n] <= '9'))) { pixFmt[n] = p[n]; n++; }
                        pixFmt[n] = '\0';
                        break;
                    }
                    p++;
                }
            }
        }
        free(info);
    }
    int fds[2], efds[2];
    if (pipe(fds) != 0) return -1;
    if (pipe(efds) != 0) { close(fds[0]); close(fds[1]); return -1; }
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); close(efds[0]); close(efds[1]); return -1; }
    if (pid == 0) {
        close(fds[0]); close(efds[0]);
        if (dup2(fds[1], STDOUT_FILENO) < 0 || dup2(efds[1], STDERR_FILENO) < 0) _exit(126);
        close(fds[1]); close(efds[1]);
        char *args[] = { (char *)ffmpeg, "-v", "error", "-i", (char *)mp4Path,
                        "-f", "rawvideo", "-pix_fmt", "rgb24", "-", NULL };
        execvp(ffmpeg, args);
        _exit(127);
    }
    close(fds[1]); close(efds[1]);
    size_t frameBytes = (size_t)wantW * (size_t)wantH * 3u;
    unsigned char *buf = (unsigned char *)malloc(frameBytes);
    size_t got = 0, partialBytes = 0;
    char errBuf[2048]; size_t errLen = 0;
    int frames = 0, uniq = 0, dups = 0, broken = 0, havePrev = 0;
    uint64_t prevHash = 0;
    if (buf) {
        struct pollfd pf[2];
        pf[0].fd = fds[0]; pf[0].events = POLLIN; pf[0].revents = 0;
        pf[1].fd = efds[0]; pf[1].events = POLLIN; pf[1].revents = 0;
        int open0 = 1, open1 = 1;
        while (open0 || open1) {
            pf[0].events = open0 ? POLLIN : 0;
            pf[1].events = open1 ? POLLIN : 0;
            int pr = poll(pf, 2, 120000);
            if (pr < 0) { if (errno == EINTR) continue; broken = 1; break; }
            if (pr == 0) { broken = 1; break; } /* 120s hang guard on decode */
            if (open1 && (pf[1].revents & (POLLIN | POLLHUP | POLLERR))) {
                char eb[512];
                ssize_t en = read(efds[0], eb, sizeof eb);
                if (en > 0) { size_t take = (size_t)en; if (errLen + take > sizeof errBuf - 1) take = sizeof errBuf - 1 - errLen; memcpy(errBuf + errLen, eb, take); errLen += take; }
                else if (en == 0) open1 = 0;
            }
            if (open0 && (pf[0].revents & (POLLIN | POLLHUP | POLLERR))) {
                ssize_t rn = read(fds[0], buf + got, frameBytes - got);
                if (rn > 0) {
                    got += (size_t)rn;
                    while (got == frameBytes) {
                        uint64_t h = recFnv1a64(buf, frameBytes, 0xcbf29ce484222325ULL);
                        frames++;
                        if (havePrev && h == prevHash) dups++; else uniq++;
                        prevHash = h; havePrev = 1;
                        got = 0;
                    }
                } else if (rn == 0) {
                    open0 = 0;
                    if (got > 0) partialBytes = got;
                }
            }
        }
        close(fds[0]); close(efds[0]);
        free(buf);
    } else {
        close(fds[0]); close(efds[0]); broken = 1;
    }
    errBuf[errLen] = '\0';
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    int rc = (!broken && partialBytes == 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
    if (rc != 0) {
        char snip[120];
        recShortReason(errBuf, snip, sizeof snip);
        if (snip[0]) snprintf(decodeNote, 192, "%s", snip);
        else if (partialBytes > 0) snprintf(decodeNote, 192, "ffmpeg produced partial trailing frame (%zu bytes after %d whole frames)", partialBytes, frames);
        else if (broken) snprintf(decodeNote, 192, "ffmpeg decode stalled/IO failed (interrupted or timed out)");
        else snprintf(decodeNote, 192, "ffmpeg decode exited with non-zero status (after %d frames)", frames);
    }
    if (outDecodedFrames) *outDecodedFrames = frames;
    if (outUniqueFrames) *outUniqueFrames = uniq;
    if (outDupFrames) *outDupFrames = dups;
    return rc;
}
#endif /* !_WIN32 */

static int runMatchRecording(int argc, char **argv, int cliWeather)
{
#ifdef _WIN32
    (void)argc; (void)argv; (void)cliWeather;
    fprintf(stderr, "RECORD_MATCH_RESULT: complete=false unsupported platform\n");
    return 2;
#else
    signal(SIGPIPE, SIG_IGN);
    double wallStart = GetTime();
    int ticksPerFrame = 60 / s_rec.fps;
    int complete = 0, exitCode = 1;
    char errMsg[512]; errMsg[0] = '\0';
    char missingMsg[REC_MISSING_MAX][256]; int missingN = 0;
#define MREC_ADD_MISSING(fmt_, ...) do { if (missingN < REC_MISSING_MAX) snprintf(missingMsg[missingN++], 256, fmt_, ##__VA_ARGS__); } while (0)

    SetTargetFPS(0);
    fg_set_enabled(&fgov, 0);
    tierAutoMode = 0; tierUserLocked = 1;
    paused = 0; training = 0; onlineActive = 0; seasonActive = 0; local2P = 0;
    benchMode = 0; showControls = 0; showPerf = 0; skinBanner = 0;
    replayActive = 0; replayPending = 0; replayAutoAllowed = 0;
    demo = 1; directorLock = 0;

    gaa_match_settings_default(&matchSettings);
    homeCounty = s_rec.homeCounty;
    awayCounty = s_rec.awayCounty;
    weatherMode = (cliWeather >= 0) ? (GaaWeatherMode)cliWeather : GAA_WEATHER_DAY;
    weatherCfg = gaa_weather_config_for_mode(weatherMode);
    camMode = 0;
    newMatch();
    /* Seed AFTER newMatch() because newMatch()/game_init resets rng. game.rng = seed. */
    game.rng = s_rec.seed;
    SetRandomSeed(s_rec.seed);
    srand(s_rec.seed);
    cam.up = (Vector3){ 0, 1, 0 }; cam.projection = CAMERA_PERSPECTIVE;
    cam.fovy = 40.0f;
    cam.position = W(game.ball.x, 22.0f, game.ball.z + 56.0f);
    cam.target = W(game.ball.x, 1.0f, game.ball.z);
    bc_director_init(&director);
    directorShot = BC_SHOT_PLAY;
    lt_init(&lowerThird);
    sp_init(&setPiece);
    pb_init(&periodSeq);
    for (int i = 0; i < COMM_LINES; i++) commAge[i] = 99.0f;
    if (s_rec.cameraPolicy == 1) { directorOn = 0; camMode = 0; }
    else { directorOn = (demo && !directorLock) ? 1 : 0; }
    simPrevValid = 0; simRenderAlpha = 1.0f;
    clockT = 0.0f; fullTime = 0; halfTimeBanner = 0.0f; celebT = 0.0f;

    int sw = GetScreenWidth(), sh = GetScreenHeight();
    if (sw != s_rec.width || sh != s_rec.height) {
        SetWindowSize(s_rec.width, s_rec.height);
        sw = GetScreenWidth(); sh = GetScreenHeight();
    }
    char rendererRaw[256];
#if defined(GRAPHICS_API_OPENGL_SOFTWARE)
    snprintf(rendererRaw, sizeof rendererRaw, "rlsw GRAPHICS_API_OPENGL_SOFTWARE (%s; stencil-dedup not supported by rlsw)", gpuRendererStr);
#else
    {
        const unsigned char *glr = glGetString(GL_RENDERER);
        snprintf(rendererRaw, sizeof rendererRaw, "%s", glr ? (const char *)glr : "OpenGL (renderer string unavailable)");
    }
#endif
    char buildFlags[384];
#if defined(GRAPHICS_API_OPENGL_SOFTWARE)
    snprintf(buildFlags, sizeof buildFlags, "%s", "PLATFORM_MEMORY GRAPHICS_API_OPENGL_SOFTWARE (rlsw memory framebuffer); -std=c99 -O2 -ffp-contract=off");
#else
    snprintf(buildFlags, sizeof buildFlags, "%s", "PLATFORM_DESKTOP OpenGL raylib; -std=c99 -O2; sim -ffp-contract=off");
#endif
    char commandStr[4096];
    commandStr[0] = '\0';
    {
        size_t cp = 0;
        for (int i = 0; i < argc && cp < sizeof commandStr - 1; i++) {
            int n = snprintf(commandStr + cp, sizeof commandStr - cp, "%s%s", i ? " " : "", argv[i]);
            if (n > 0) cp += (size_t)n;
        }
    }
    char sourceSha[128] = "";
    int dirtyWorktree = 0, dirtyKnown = 0;
    {
        char *gout = NULL;
        char *shaArgs[] = { (char *)"git", (char *)"rev-parse", (char *)"HEAD", NULL };
        if (recExecCapture(shaArgs, &gout) == 0 && gout && strlen(gout) >= 7) {
            size_t L = strcspn(gout, "\r\n");
            if (L >= sizeof sourceSha) L = sizeof sourceSha - 1;
            memcpy(sourceSha, gout, L); sourceSha[L] = '\0';
        }
        free(gout); gout = NULL;
        char *dirtyArgs[] = { (char *)"git", (char *)"status", "--porcelain", NULL };
        if (recExecCapture(dirtyArgs, &gout) == 0 && gout) { dirtyWorktree = gout[0] ? 1 : 0; dirtyKnown = 1; }
        free(gout);
    }
    if (strlen(sourceSha) < 7 || strlen(sourceSha) > 40) {
        /* Checkout without .git metadata (tarball/export): deterministic hex digest of asset bytes. */
        RecSha rs; recShaInit(&rs);
        char hbuf[65];
        const char *seedPaths[] = { playerGlb, MREC_BALL_ASSET, MREC_SPORT_ENUM };
        for (int i = 0; i < 3; i++) {
            if (recFileSha256(seedPaths[i], hbuf)) recShaUpdate(&rs, hbuf, 64);
            else recShaUpdate(&rs, seedPaths[i], strlen(seedPaths[i]));
        }
        recShaFinal(&rs, hbuf);
        memcpy(sourceSha, hbuf, 40); sourceSha[40] = '\0';
    }

    long long targetTicks = s_rec.targetTicks;
    long long simTicks = 0;
    double simTimeSec = 0.0;
    int capturedFrames = 0;
    long long expectedFrames = (targetTicks + ticksPerFrame - 1) / ticksPerFrame;

    int ffFd = -1;
    pid_t ffPid = -1;
    FILE *traceFp = NULL, *eventFp = NULL, *frameFp = NULL;
    int sidecarsOk = 0;
    char traceHex[65] = "", evHex[65] = "", ftHex[65] = "", mp4ShaHex[65] = "";
    unsigned char *rgba = NULL;
    int inUnique = 0, inDup = 0; uint64_t lastInHash = 0;

    if (sw != s_rec.width || sh != s_rec.height)
        snprintf(errMsg, sizeof errMsg, "window size %dx%d does not match --record-width/height %dx%d", sw, sh, s_rec.width, s_rec.height);
    RecRenderProbe probe; memset(&probe, 0, sizeof probe);
    if (!errMsg[0]) {
        probe = recRunRenderProbe(sw, sh);
        if (!probe.channelOrderOk)
            snprintf(errMsg, sizeof errMsg, "render probe: captured colours are wrong (red reads %d,%d,%d; blue reads %d,%d,%d), refusing to record",
                     probe.red[0], probe.red[1], probe.red[2], probe.blue[0], probe.blue[1], probe.blue[2]);
        else if (!probe.shadersActive)
            fprintf(stderr, "RECORD_MATCH_WARNING: this renderer does not run the game's shaders; traces are valid but the video is not fit for visual review (#1049)\n");
    }
    if (!recEnsureParentDir(s_rec.outPath) || !recEnsureParentDir(s_rec.manifestPath) ||
        !recEnsureParentDir(s_rec.tracePath) || !recEnsureParentDir(s_rec.eventPath) || !recEnsureParentDir(s_rec.frameTracePath))
        snprintf(errMsg, sizeof errMsg, "could not create output directory for %s", s_rec.outPath);
    traceFp = errMsg[0] ? NULL : fopen(s_rec.tracePath, "wb");
    eventFp = errMsg[0] ? NULL : fopen(s_rec.eventPath, "wb");
    frameFp = errMsg[0] ? NULL : fopen(s_rec.frameTracePath, "wb");
    if (!errMsg[0] && (!traceFp || !eventFp || !frameFp))
        snprintf(errMsg, sizeof errMsg, "could not open trace sidecar files for writing");
    rgba = errMsg[0] ? NULL : (unsigned char *)malloc((size_t)sw * (size_t)sh * 4u);
    if (!errMsg[0] && !rgba) snprintf(errMsg, sizeof errMsg, "out of memory for %dx%d RGBA buffer", sw, sh);
    if (!errMsg[0]) {
        ffFd = recOpenFfmpeg(s_rec.ffmpegBin, s_rec.outPath, sw, sh, s_rec.fps, &ffPid);
        if (ffFd < 0) snprintf(errMsg, sizeof errMsg, "could not start ffmpeg '%s' (pass --ffmpeg or set FFMPEG)", s_rec.ffmpegBin);
    }

    GameEvent lastEv = game.event; float lastEvTime = game.event_time;
    float recStateT = 0.0f;

    while (!errMsg[0] && simTicks < targetTicks) {
        double wallElapsed = GetTime() - wallStart;
        if (wallElapsed > s_rec.maxWallSeconds) {
            snprintf(errMsg, sizeof errMsg, "wall-clock safety ceiling reached (%.1f s > %.1f s)", wallElapsed, s_rec.maxWallSeconds);
            break;
        }
        if (simTicks >= s_rec.maxTicks) {
            snprintf(errMsg, sizeof errMsg, "sim-tick safety ceiling reached (%lld ticks)", simTicks);
            break;
        }
        if (s_rec.minFreeMb > 0) {
            double freeMb = recFreeDiskMb(s_rec.outPath);
            if (freeMb >= 0.0 && freeMb < s_rec.minFreeMb) {
                snprintf(errMsg, sizeof errMsg, "low disk space (%.1f MB free < %.1f MB minimum)", freeMb, s_rec.minFreeMb);
                break;
            }
        }

        long long ticksThisFrame = ticksPerFrame;
        if (simTicks + ticksThisFrame > targetTicks) ticksThisFrame = targetTicks - simTicks;
        const float dt = SPORTS_FIXED_DT;
        for (long long k = 0; k < ticksThisFrame; k++) {
            simPrevValid = 0;
            game.sim_paused = 0;
            game_update_two(&game, NULL, NULL, dt); /* NULL inputs => CPU-vs-CPU for both teams */
            simTicks++;
            simTimeSec = (double)simTicks / 60.0;

            if (switchFlash > 0.0f) switchFlash -= dt;
            if (halfTimeBanner > 0.0f) halfTimeBanner -= dt;
            scorebugAnim = fminf(1.0f, scorebugAnim + dt * 2.4f);
            if (scoreFlashT[0] > 0.0f) scoreFlashT[0] -= dt;
            if (scoreFlashT[1] > 0.0f) scoreFlashT[1] -= dt;
            advanceMatchClock(dt);

            {
                int evNew = (game.event != GAME_EVENT_NONE && (game.event != lastEv || game.event_time > lastEvTime + 0.05f));
                if (evNew) {
                    char eline[256];
                    int n = snprintf(eline, sizeof eline,
                        "{\"tick\":%lld,\"simTime\":%.4f,\"event\":%d,\"team\":%d,\"player\":%d,\"goals\":[%d,%d],\"points\":[%d,%d]}\n",
                        simTicks, simTimeSec, (int)game.event, game.event_team, game.ball_player,
                        game.team_goals[0], game.team_goals[1], game.team_points[0], game.team_points[1]);
                    if (n > 0 && eventFp && fwrite(eline, 1, (size_t)n, eventFp) != (size_t)n)
                        snprintf(errMsg, sizeof errMsg, "write failed on %s (disk full?)", s_rec.eventPath);
                }
                if (evNew) onGameEvent(game.event);
                lastEv = game.event; lastEvTime = game.event_time;
            }
            if (errMsg[0]) break;
            if (celebT > 0.0f) celebT -= dt;
            for (int i = 0; i < COMM_LINES; i++) commAge[i] += dt;
            {
                float dGoal = fminf(game.ball.x, GAME_PITCH_LENGTH - game.ball.x);
                float base = 0.22f + (dGoal < 30.0f ? (30.0f - dGoal) / 30.0f * 0.25f : 0.0f);
                if (crowdHold <= 0.0f) crowdTarget = base;
                crowdExcite = Lerp(crowdExcite, crowdHold > 0.0f ? crowdTarget : base * 0.5f, fminf(1.0f, dt * 2.0f));
            }
            sfxUpdate(dt);
            recStateT += dt;
            directorShot = bc_director_update(&director, BC_EVENT_NONE, dt, directorAllowCut());
            lt_update(&lowerThird, dt);
            MREC_SETPIECE_STEP(dt);
            pb_update(&periodSeq, dt);
            updateCamera(dt);

            {
                char tline[320];
                uint32_t gh = game_state_hash(&game);
                int n = snprintf(tline, sizeof tline,
                    "{\"tick\":%lld,\"simTime\":%.6f,\"half\":%d,\"clock\":%.4f,\"goals\":[%d,%d],\"points\":[%d,%d],\"ballXzh\":[%d,%d,%d],\"holder\":[%d,%d],\"hash\":%u}\n",
                    simTicks, simTimeSec, game.half, clockT,
                    game.team_goals[0], game.team_goals[1], game.team_points[0], game.team_points[1],
                    (int)(game.ball.x * 1000.0f), (int)(game.ball.z * 1000.0f), (int)(game.ball.height * 1000.0f),
                    game.ball_team, game.ball_player, (unsigned)gh);
                if (n > 0 && traceFp && fwrite(tline, 1, (size_t)n, traceFp) != (size_t)n)
                    snprintf(errMsg, sizeof errMsg, "write failed on %s (disk full?)", s_rec.tracePath);
                if (errMsg[0]) break;
            }
        }
        if (errMsg[0]) break;

        simPrevValid = 0; simRenderAlpha = 1.0f;
        frameRenderCtx.sw = sw; frameRenderCtx.sh = sh;
        frameRenderCtx.world_dt = (float)ticksThisFrame * dt;
        frameRenderCtx.paused = 0;
        frameRenderCtx.screen_state = ST_PLAY;
        frameRenderCtx.intro_demo = 0;
        frameRenderCtx.state_time = recStateT;
        frameRenderCtx.shot_title = NULL;
        render_frame(&game, 1.0f, &renderCfg);
        REC_READ_PIXELS(sw, sh, rgba);

        uint64_t ih = recFnv1a64(rgba, (size_t)sw * (size_t)sh * 4u, 0xcbf29ce484222325ULL);
        if (capturedFrames == 0 || ih != lastInHash) inUnique++; else inDup++;
        lastInHash = ih;

        size_t wantBytes = (size_t)sw * (size_t)sh * 4u;
        if (ffFd < 0 || recWriteAll(ffFd, rgba, wantBytes) != 0) {
            recDrainFfErr();
            char esnip[200]; recShortReason(s_ffErr, esnip, sizeof esnip);
            snprintf(errMsg, sizeof errMsg, "ffmpeg pipe write failed after %d frames%s%s", capturedFrames, esnip[0] ? ": " : "", esnip);
            break;
        }
        capturedFrames++;
        if (frameFp) {
            Vector3 br = W(game.ball.x, game.ball.height, game.ball.z);
            Vector2 sp = GetWorldToScreen(br, cam);
            /* #1007 slice 4: per-frame on-field player visibility (screen-space count). */
            int rvOnField = 0, rvVisible = 0, rvTi, rvPi;
            for (rvTi = 0; rvTi < GAME_MATCH_SIDE_COUNT; ++rvTi) for (rvPi = 0; rvPi < GAME_TEAM_SIZE; ++rvPi) {
                const GamePlayer *gp = &game.players[rvTi][rvPi];
                Vector3 pw; Vector2 ps;
                if (gp->off) continue;
                rvOnField++;
                pw = W(gp->x, 1.0f, gp->z);
                ps = GetWorldToScreen(pw, cam);
                if (ps.x >= 0.0f && ps.y >= 0.0f && ps.x <= (float)sw && ps.y <= (float)sh) rvVisible++;
            }
            if (fprintf(frameFp, "{\"frame\":%d,\"tick\":%lld,\"simTime\":%.6f,\"clock\":%.4f,\"half\":%d,\"goals\":[%d,%d],\"points\":[%d,%d],"
                    "\"ballSimXzh\":[%d,%d,%d],\"ballRender\":[%.3f,%.3f,%.3f],\"ballScreen\":[%.2f,%.2f],"
                    "\"camPos\":[%.3f,%.3f,%.3f],\"camTarget\":[%.3f,%.3f,%.3f],\"fovy\":%.3f,"
                    "\"playersOnField\":%d,\"playersVisible\":%d}\n",
                    capturedFrames - 1, simTicks, simTimeSec, clockT, game.half,
                    game.team_goals[0], game.team_goals[1], game.team_points[0], game.team_points[1],
                    (int)(game.ball.x * 100.0f), (int)(game.ball.z * 100.0f), (int)(game.ball.height * 100.0f),
                    br.x, br.y, br.z, sp.x, sp.y,
                    cam.position.x, cam.position.y, cam.position.z,
                    cam.target.x, cam.target.y, cam.target.z, cam.fovy,
                    rvOnField, rvVisible) < 0)
                snprintf(errMsg, sizeof errMsg, "write failed on frame trace %s (disk full?)", s_rec.frameTracePath);
        }
        if (s_rec.wallDelayMs > 0) {
            poll(NULL, 0, s_rec.wallDelayMs);
        }
    }

    double wallSeconds = GetTime() - wallStart;
    if (traceFp) { if (fflush(traceFp) != 0 || ferror(traceFp)) snprintf(errMsg, sizeof errMsg, "trace flush failed (disk full?)"); fclose(traceFp); traceFp = NULL; }
    if (eventFp) { if (fflush(eventFp) != 0 || ferror(eventFp)) snprintf(errMsg, sizeof errMsg, "event trace flush failed"); fclose(eventFp); eventFp = NULL; }
    if (frameFp) { if (fflush(frameFp) != 0 || ferror(frameFp)) snprintf(errMsg, sizeof errMsg, "frame trace flush failed"); fclose(frameFp); frameFp = NULL; }
    free(rgba); rgba = NULL;

    if (ffFd >= 0) {
        if (close(ffFd) != 0 && !errMsg[0]) snprintf(errMsg, sizeof errMsg, "error closing ffmpeg stdin pipe");
        ffFd = -1;
        int st = 0;
        while (waitpid(ffPid, &st, 0) < 0 && errno == EINTR) {}
        int ffExit = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        recCloseFfmpegErr();
        if (ffExit != 0 && !errMsg[0]) {
            char esnip[220]; recShortReason(s_ffErr, esnip, sizeof esnip);
            snprintf(errMsg, sizeof errMsg, "ffmpeg exited with status %d%s%s", ffExit, esnip[0] ? ": " : "", esnip);
        }
    } else recCloseFfmpegErr();
    if (!errMsg[0] && simTicks < targetTicks)
        snprintf(errMsg, sizeof errMsg, "stopped at %lld of %lld requested sim ticks", simTicks, targetTicks);

    /* Sidecars were closed above: hashes describe the exact bytes on disk. */
    recFileSha256(s_rec.tracePath, traceHex);
    recFileSha256(s_rec.eventPath, evHex);
    recFileSha256(s_rec.frameTracePath, ftHex);
    sidecarsOk = traceHex[0] && evHex[0] && ftHex[0];

    int decodedFrames = 0, uniqFrames = 0, dupFrames = 0, pixW = 0, pixH = 0;
    double encFps = 0.0, videoDur = 0.0;
    char pixFmt[32] = "", decNote[192] = "";
    int haveMp4 = FileExists(s_rec.outPath) ? 1 : 0;
    if (haveMp4) recFileSha256(s_rec.outPath, mp4ShaHex);
    if (haveMp4 && capturedFrames > 0) {
        if (recInspectMp4(s_rec.ffmpegBin, s_rec.outPath, sw, sh, &decodedFrames, &uniqFrames, &dupFrames,
                          &encFps, &videoDur, &pixW, &pixH, pixFmt, decNote) != 0) {
            if (decNote[0]) MREC_ADD_MISSING("MP4 decode-verify failed (%d of %d frames decoded): %s", decodedFrames, capturedFrames, decNote);
            else MREC_ADD_MISSING("could not decode-verify encoded MP4 with ffmpeg '%s'", s_rec.ffmpegBin);
        } else {
            if (decodedFrames != capturedFrames)
                MREC_ADD_MISSING("MP4 decodes to %d frames, expected %d captured frames", decodedFrames, capturedFrames);
            if (pixW != sw || pixH != sh)
                MREC_ADD_MISSING("MP4 resolution %dx%d differs from %dx%d", pixW, pixH, sw, sh);
            if (strcmp(pixFmt, "yuv420p") != 0)
                MREC_ADD_MISSING("MP4 pixel format is '%s', expected yuv420p", pixFmt[0] ? pixFmt : "(unknown)");
        }
    } else {
        if (!haveMp4) MREC_ADD_MISSING("MP4 file was not created");
        if (capturedFrames == 0) MREC_ADD_MISSING("no rendered frames were written before failure");
    }

    char csOutPath[2200]; csOutPath[0] = '\0';
    char csSha[65] = "";
    if (s_rec.wantContactSheet) {
        char csPathAbs[2200];
        snprintf(csPathAbs, sizeof csPathAbs, "%s.contact.jpg", s_rec.outPath);
        if (capturedFrames > 0) {
            int stepN = (capturedFrames > 12) ? (capturedFrames + 11) / 12 : 1;
            char vf[512];
            snprintf(vf, sizeof vf, "select='not(mod(n\\,%d))',scale=320:180:force_original_aspect_ratio=decrease,pad=320:180:(ow-iw)/2:(oh-ih)/2:color=black,tile=4x3:padding=4:margin=4:color=black", stepN);
            char *csArgs[] = { (char *)s_rec.ffmpegBin, (char *)"-y", (char *)"-v", (char *)"error",
                               (char *)"-i", (char *)s_rec.outPath, (char *)"-vf", vf,
                               (char *)"-fps_mode", (char *)"passthrough",
                               (char *)"-frames:v", (char *)"1", (char *)"-update", (char *)"1", csPathAbs, NULL };
            char *csLog = NULL;
            int rc = recExecCapture(csArgs, &csLog);
            if (rc == 0 && recFileSha256(csPathAbs, csSha)) {
                snprintf(csOutPath, sizeof csOutPath, "%s", csPathAbs);
            } else {
                char snip[120]; recShortReason(csLog, snip, sizeof snip);
                MREC_ADD_MISSING("requested --record-contact-sheet failed (%s)", snip[0] ? snip : "ffmpeg tile output invalid");
            }
            free(csLog);
        } else {
            MREC_ADD_MISSING("requested --record-contact-sheet could not run because 0 frames were captured");
        }
    }

    /* Optional timestamped still extraction from the unedited MP4 (never edits source video). */
    const char *stillPaths[8] = {0}; char stillShas[8][65]; int stillN = 0;
    memset(stillShas, 0, sizeof stillShas);
    if (s_rec.framesDir) {
        int ns = capturedFrames < 8 ? capturedFrames : 8;
        if (capturedFrames == 0) {
            MREC_ADD_MISSING("requested --record-frames could not extract stills (0 decoded frames)");
        } else if (recMakeDirs(s_rec.framesDir)) {
            for (int k = 0; k < ns; k++) {
                int idx = (int)((long long)k * capturedFrames / ns);
                double tSec = (double)idx / (double)s_rec.fps;
                char *pathsBuf = (char *)malloc(strlen(s_rec.framesDir) + 80);
                if (!pathsBuf) { MREC_ADD_MISSING("out of memory creating --record-frames path"); break; }
                sprintf(pathsBuf, "%s/still_%02d_t%.2fs.png", s_rec.framesDir, k, tSec);
                char ssBuf[32];
                snprintf(ssBuf, sizeof ssBuf, "%.3f", tSec);
                char *fArgs[] = { (char *)s_rec.ffmpegBin, "-y", "-v", "error", "-ss", ssBuf,
                                 "-i", (char *)s_rec.outPath, "-frames:v", "1", pathsBuf, NULL };
                char *fLog = NULL;
                int rc = recExecCapture(fArgs, &fLog);
                free(fLog);
                if (rc == 0 && recFileSha256(pathsBuf, stillShas[k])) {
                    stillPaths[stillN++] = pathsBuf;  /* allocated through end of function (freed after manifest) */
                } else {
                    MREC_ADD_MISSING("requested frame extraction failed at timestamp %.2fs", tSec);
                    free(pathsBuf);
                }
            }
        } else {
            MREC_ADD_MISSING("could not create --record-frames directory %s", s_rec.framesDir);
        }
    }

    const char *srcKeys[4] = { playerGlb, MREC_AWAY_ASSET, MREC_BALL_ASSET, MREC_EXTRA_ASSET };
    const char *outKeys[4] = {0,0,0,0};
    char outSha[4][65];
    int assetCount = 0;
    for (int ai = 0; ai < 4; ai++) {
        if (!srcKeys[ai] || !srcKeys[ai][0]) continue;
        int dupKey = 0;
        for (int aj = 0; aj < assetCount; aj++) if (!strcmp(outKeys[aj], srcKeys[ai])) dupKey = 1;
        if (dupKey) continue;
        char sh[65];
        if (recFileSha256(srcKeys[ai], sh)) {
            static char fullNames[4][512];
            snprintf(fullNames[assetCount], sizeof fullNames[0], "%s%s", MREC_ASSET_PREFIX, srcKeys[ai]);
            outKeys[assetCount] = fullNames[assetCount];
            snprintf(outSha[assetCount], 65, "%s", sh);
            assetCount++;
        }
    }

    if (errMsg[0]) MREC_ADD_MISSING("%s", errMsg);
    if (assetCount == 0) MREC_ADD_MISSING("no model GLB asset hashes computed (run binary from the game directory so assets/... resolves)");
    if (simTicks < targetTicks) MREC_ADD_MISSING("only %lld of %lld requested sim ticks recorded", simTicks, targetTicks);
    if (simTicks != targetTicks && simTicks > targetTicks) MREC_ADD_MISSING("sim ticks %lld exceeded target %lld", simTicks, targetTicks);
    if (!sidecarsOk) MREC_ADD_MISSING("one or more simulation/frame trace sidecars were missing or unreadable");

    complete = (missingN == 0) ? 1 : 0;
    exitCode = complete ? 0 : 1;
#undef MREC_ADD_MISSING

    double simSec = (double)simTicks / 60.0;
    double uniqueCadenceFps = (simSec > 0.0) ? (double)uniqFrames / simSec : 0.0;
    char modeStr[16];
    {
        int isSw = 0;
#if defined(GRAPHICS_API_OPENGL_SOFTWARE)
        isSw = 1;
#else
        const char *libgl = getenv("LIBGL_ALWAYS_SOFTWARE");
        if (libgl && strcmp(libgl, "1") == 0) isSw = 1;
        char low[256] = {0};
        for (int i = 0; i < 255 && rendererRaw[i]; i++) { char c = rendererRaw[i]; low[i] = (char)((c >= 'A' && c <= 'Z') ? c + 32 : c); }
        if (strstr(low, "llvmpipe") || strstr(low, "softpipe") || strstr(low, "swiftshader") || strstr(low, "software")) isSw = 1;
#endif
        snprintf(modeStr, sizeof modeStr, "%s", isSw ? "software" : "gpu");
    }
    const char *policyId = (s_rec.cameraPolicy == 1) ? "fixed-broadcast-side" : "legacy-ai-demo-director";

    /* Hash actual game assets used on screen; keys are clean repo-relative model paths. */
    FILE *mf = fopen(s_rec.manifestPath, "wb");
    if (mf) {
        fprintf(mf, "{\n  \"schemaVersion\": 1,\n");
        fprintf(mf, "  \"repoSha\": "); recJsonStr(mf, sourceSha); fprintf(mf, ",\n");
        fprintf(mf, "  \"dirtyWorktree\": %s,\n  \"dirtyWorktreeKnown\": %s,\n", dirtyWorktree ? "true" : "false", dirtyKnown ? "true" : "false");
        fprintf(mf, "  \"sport\": \"%s\",\n", MREC_SPORT_ENUM);
        fprintf(mf, "  \"scenarioId\": \"ai-vs-ai-live-match\",\n");
        fprintf(mf, "  \"cameraPathId\": \"%s\",\n  \"cameraPolicy\": \"%s\",\n", policyId, policyId);
        fprintf(mf, "  \"mode\": \"%s\",\n  \"renderer\": ", modeStr); recJsonStr(mf, rendererRaw); fprintf(mf, ",\n");
        fprintf(mf, "  \"device\": { \"name\": \"%s\", \"driver\": \"software\" },\n", strcmp(modeStr, "software") == 0 ? "software renderer (no hardware GPU)" : "host GPU renderer");
        fprintf(mf, "  \"seed\": %u,\n  \"aiVsAi\": true,\n  \"humanInputs\": false,\n", (unsigned)s_rec.seed);
        fprintf(mf, "  \"simTicks\": %lld,\n  \"requestedSimTicks\": %lld,\n", simTicks, targetTicks);
        fprintf(mf, "  \"simulatedMatchSeconds\": %.6f,\n  \"requestedSimSeconds\": %.6f,\n  \"matchClockSeconds\": %.4f,\n  \"durationSeconds\": %.6f,\n", simSec, (double)targetTicks / 60.0, clockT, simSec);
        fprintf(mf, "  \"wallClockSeconds\": %.6f,\n", wallSeconds);
        fprintf(mf, "  \"width\": %d,\n  \"height\": %d,\n", sw, sh);
        fprintf(mf, "  \"requestedFps\": %d,\n  \"ticksPerFrame\": %d,\n  \"simHz\": 60,\n  \"clockSpeedMultiplier\": 1.0,\n", s_rec.fps, ticksPerFrame);
        fprintf(mf, "  \"actualEncodedFps\": %.6f,\n  \"expectedEncodedFrames\": %lld,\n  \"capturedFrames\": %d,\n  \"decodedFrames\": %d,\n", encFps, expectedFrames, capturedFrames, decodedFrames);
        fprintf(mf, "  \"videoDurationSeconds\": %.4f,\n", videoDur);
        fprintf(mf, "  \"uniqueFrames\": %d,\n  \"duplicateFrames\": %d,\n  \"uniqueCadenceFps\": %.6f,\n", uniqFrames, dupFrames, uniqueCadenceFps);
        fprintf(mf, "  \"uniqueFrameMethod\": \"decode MP4 to raw rgb24 via ffmpeg; frame 0 unique; frame i>0 duplicate iff FNV-1a-64 of raw rgb24 bytes equals frame i-1\",\n");
        fprintf(mf, "  \"inputUniqueFrames\": %d,\n  \"inputDuplicateFrames\": %d,\n", inUnique, inDup);
        fprintf(mf, "  \"pixelFormat\": "); recJsonStr(mf, pixFmt[0] ? pixFmt : "yuv420p"); fprintf(mf, ",\n");
        fprintf(mf, "  \"simTraceSha256\": \"%s\",\n  \"eventTraceSha256\": \"%s\",\n", traceHex, evHex);
        fprintf(mf, "  \"tracePath\": "); recJsonStr(mf, s_rec.tracePath); fprintf(mf, ",\n");
        fprintf(mf, "  \"eventTracePath\": "); recJsonStr(mf, s_rec.eventPath); fprintf(mf, ",\n");
        fprintf(mf, "  \"frameTracePath\": "); recJsonStr(mf, s_rec.frameTracePath); fprintf(mf, ",\n");
        fprintf(mf, "  \"traceHashMethod\": \"simTraceSha256=sha256(.trace.jsonl bytes, 1 JSON line per 60Hz sim tick); eventTraceSha256=sha256(.events.jsonl bytes, per-tick emitted game events); independent of capture fps and wall time\",\n");
        fprintf(mf, "  \"preparationIncluded\": false,\n  \"matchStartFrame\": 0,\n  \"matchStartTick\": 0,\n  \"continuousUnedited\": true,\n  \"replaysIncluded\": false,\n");
        fprintf(mf, "  \"complete\": %s,\n  \"exitCode\": %d,\n", complete ? "true" : "false", exitCode);
        fprintf(mf, "  \"humanReview\": \"pending\",\n  \"humanReviewApproved\": false,\n");
        fprintf(mf, "  \"buildFlags\": "); recJsonStr(mf, buildFlags); fprintf(mf, ",\n");
        fprintf(mf, "  \"renderTier\": \"%s\",\n", gaa_render_tier_id(renderTier));
        fprintf(mf, "  \"renderProbe\": { \"channelOrderOk\": %s, \"shadersActive\": %s, \"visualReviewEligible\": %s, "
                    "\"red\": [%d, %d, %d], \"green\": [%d, %d, %d], \"blue\": [%d, %d, %d], \"shader\": [%d, %d, %d] },\n",
                probe.channelOrderOk ? "true" : "false", probe.shadersActive ? "true" : "false",
                (probe.channelOrderOk && probe.shadersActive) ? "true" : "false",
                probe.red[0], probe.red[1], probe.red[2], probe.green[0], probe.green[1], probe.green[2],
                probe.blue[0], probe.blue[1], probe.blue[2], probe.shader[0], probe.shader[1], probe.shader[2]);
        fprintf(mf, "  \"teams\": ["); recJsonStr(mf, teamName(0)); fprintf(mf, ", "); recJsonStr(mf, teamName(1)); fprintf(mf, "],\n");
        fprintf(mf, "  \"command\": "); recJsonStr(mf, commandStr); fprintf(mf, ",\n  \"argv\": [");
        for (int i = 0; i < argc; i++) { if (i) fprintf(mf, ", "); recJsonStr(mf, argv[i]); }
        fprintf(mf, "],\n  \"captureToolVersion\": \"%s\",\n  \"assetHashes\": {", REC_TOOL_VERSION);
        for (int ai = 0; ai < assetCount; ai++) {
            fprintf(mf, "%s\n    \"%s\": \"%s\"", ai ? "," : "", outKeys[ai], outSha[ai]);
        }
        fprintf(mf, "%s},\n", assetCount ? "\n  " : "");
        fprintf(mf, "  \"artifacts\": [\n    { \"kind\": \"video\", \"path\": ");
        recJsonStr(mf, s_rec.outPath);
        if (mp4ShaHex[0]) fprintf(mf, ", \"sha256\": \"%s\"", mp4ShaHex);
        fprintf(mf, " }");
        if (sidecarsOk) {
            fprintf(mf, ",\n    { \"kind\": \"report\", \"path\": "); recJsonStr(mf, s_rec.tracePath); fprintf(mf, ", \"sha256\": \"%s\" }", traceHex);
            fprintf(mf, ",\n    { \"kind\": \"report\", \"path\": "); recJsonStr(mf, s_rec.eventPath); fprintf(mf, ", \"sha256\": \"%s\" }", evHex);
            fprintf(mf, ",\n    { \"kind\": \"report\", \"path\": "); recJsonStr(mf, s_rec.frameTracePath); fprintf(mf, ", \"sha256\": \"%s\" }", ftHex);
        }
        if (csOutPath[0]) { fprintf(mf, ",\n    { \"kind\": \"frames\", \"path\": "); recJsonStr(mf, csOutPath); fprintf(mf, ", \"sha256\": \"%s\" }", csSha); }
        for (int k = 0; k < stillN; k++) {
            fprintf(mf, ",\n    { \"kind\": \"frames\", \"path\": "); recJsonStr(mf, stillPaths[k]); fprintf(mf, ", \"sha256\": \"%s\" }", stillShas[k]);
        }
        fprintf(mf, "\n  ],\n  \"contactSheetPath\": "); recJsonStr(mf, csOutPath);
        fprintf(mf, ",\n  \"missing\": [");
        for (int i = 0; i < missingN; i++) { if (i) fprintf(mf, ", "); recJsonStr(mf, missingMsg[i]); }
        fprintf(mf, "]\n}\n");
        if (fclose(mf) != 0) { exitCode = 1; complete = 0; }
    } else {
        fprintf(stderr, "could not write manifest %s\n", s_rec.manifestPath);
        exitCode = 1; complete = 0;
    }

    for (int k = 0; k < stillN; k++) free((void *)stillPaths[k]);

    printf("RECORD_MATCH_RESULT: complete=%s simTicks=%lld/%lld frames=%d decoded=%d unique=%d dup=%d fps=%.2f uniqueFps=%.2f simTraceSha256=%s eventTraceSha256=%s manifest=%s\n",
           complete ? "true" : "false", simTicks, targetTicks, capturedFrames, decodedFrames, uniqFrames, dupFrames,
           encFps, uniqueCadenceFps, traceHex, evHex, s_rec.manifestPath);
    fflush(stdout);
    return exitCode;
#endif
}

#undef MREC_ASSET_PREFIX
#undef MREC_EXTRA_ASSET
#undef MREC_SPORT_ENUM
#undef MREC_HOME_DEF
#undef MREC_AWAY_DEF
#undef MREC_BALL_ASSET
#undef MREC_AWAY_ASSET
#undef MREC_SETPIECE_STEP

#endif /* SPORTS_CORE_MATCH_RECORDER_H */
