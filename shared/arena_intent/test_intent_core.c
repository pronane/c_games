/* test_intent_core.c - headless fixtures for the shared intent layer (#782).
 *
 * Exercises the portable team intent generator in isolation (no rendering,
 * no game engine): anti-swarm shape, support runs, pressing/cover after a
 * turnover, deterministic replay across seeds and platforms, and the
 * 30-40 agent tick budget.  A tiny kinematic follower in this harness
 * translates intents into positions so the behavioural outcomes can be
 * measured; the shipped core stays intent-only.
 *
 *   cc -std=c99 -O2 -Wall -Wextra -I. test_intent_core.c -lm -o test_intent_core
 *   ./test_intent_core                 # run all fixtures
 *   ./test_intent_core --write out.json  # + JSON evidence (SHA of this run)
 *
 * The evidence JSON carries a raw SHA-256 of intent_core.h (implemented
 * here on purpose: so the exact source is recorded, not a weakened
 * summary) and the per-seed intent-stream hashes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "intent_core.h"
#include "formations_gaelic.h"
#include "formations_aussie.h"

/* ------------------------------------------------------------------ */
/* minimal SHA-256 (public-domain style compact implementation) so the */
/* evidence JSON records the exact header bytes                        */
typedef struct { unsigned char d[64]; unsigned int lo, hi; unsigned int s[8]; } sha256_ctx;
static const unsigned int K256[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
#define ROR(x,n) (((x)>>(n))|((x)<<(32-(n))))
static void sha256_block(sha256_ctx *c, const unsigned char *p) {
    unsigned int w[64], a, b, cc, d, e, f, g, h, t1, t2; int i;
    for (i = 0; i < 16; i++)
        w[i] = ((unsigned int)p[i*4] << 24) | (p[i*4+1] << 16) | (p[i*4+2] << 8) | p[i*4+3];
    for (i = 16; i < 64; i++) {
        unsigned int s0 = ROR(w[i-15],7) ^ ROR(w[i-15],18) ^ (w[i-15] >> 3);
        unsigned int s1 = ROR(w[i-2],17) ^ ROR(w[i-2],19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    a = c->s[0]; b = c->s[1]; cc = c->s[2]; d = c->s[3];
    e = c->s[4]; f = c->s[5]; g = c->s[6]; h = c->s[7];
    for (i = 0; i < 64; i++) {
        t1 = h + (ROR(e,6) ^ ROR(e,11) ^ ROR(e,25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        t2 = (ROR(a,2) ^ ROR(a,13) ^ ROR(a,22)) + ((a & b) ^ (a & cc) ^ (b & cc));
        h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->s[0] += a; c->s[1] += b; c->s[2] += cc; c->s[3] += d;
    c->s[4] += e; c->s[5] += f; c->s[6] += g; c->s[7] += h;
}
static void sha256_init(sha256_ctx *c) {
    c->lo = c->hi = 0;
    c->s[0] = 0x6a09e667; c->s[1] = 0xbb67ae85; c->s[2] = 0x3c6ef372; c->s[3] = 0xa54ff53a;
    c->s[4] = 0x510e527f; c->s[5] = 0x9b05688c; c->s[6] = 0x1f83d9ab; c->s[7] = 0x5be0cd19;
}
static void sha256_update(sha256_ctx *c, const unsigned char *p, unsigned int n) {
    unsigned int i;
    for (i = 0; i < n; i++) {
        c->d[c->lo >> 3 & 63] = p[i];
        c->lo += 8;
        if (c->lo == 0) c->hi++;
        if ((c->lo >> 3 & 63) == 0) sha256_block(c, c->d);
    }
}
static void sha256_final(sha256_ctx *c, char out[65]) {
    static const char hex[] = "0123456789abcdef";
    unsigned char pad[64] = {0x80}, len[8]; unsigned int i, j;
    unsigned int lo = c->lo, hi = c->hi;
    for (i = 0; i < 8; i++)
        len[7 - i] = (unsigned char)((((uint64_t)hi << 3) | (lo >> 29)) >> (i * 8));
    sha256_update(c, pad, 1 + ((119 - (lo >> 3 & 63)) & 63));
    sha256_update(c, len, 8);
    for (i = 0; i < 8; i++)
        for (j = 0; j < 4; j++) {
            unsigned int byte = (c->s[i] >> (24 - j * 8)) & 255;
            out[i * 8 + j * 2] = hex[byte >> 4];
            out[i * 8 + j * 2 + 1] = hex[byte & 15];
        }
    out[64] = 0;
}

static void file_sha256(const char *path, char out[65]) {
    FILE *f = fopen(path, "rb");
    sha256_ctx c;
    unsigned char buf[4096];
    size_t n;
    if (!f) { strcpy(out, "unreadable"); return; }
    sha256_init(&c);
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) sha256_update(&c, buf, (unsigned int)n);
    fclose(f);
    sha256_final(&c, out);
}

/* ------------------------------------------------------------------ */
static int g_pass = 0, g_fail = 0;
static void expect(const char *name, int ok, const char *detail) {
    printf("%-5s %s %s\n", ok ? "PASS" : "FAIL", name, detail ? detail : "");
    if (ok) g_pass++; else g_fail++;
}

typedef struct {
    double mean_anchor_drift;   /* non-carrier distance to ball-shifted anchor */
    int cluster_max;            /* max teammates pairwise within 6 m (settled) */
    int support_seen;           /* sampled ticks with a support option near ball */
    int press_seen;             /* ticks after turnover with press/cover intents */
    uint64_t hash;              /* intent-stream hash over the whole run */
    double us_per_tick;
} run_stats;

/* tiny kinematic follower: positions chase intent targets at vmax */
static void follow(ai_state *st, const ai_intent_frame *f) {
    const ai_sport_profile *p = st->profile;
    double step = p->vmax / 60.0;
    int t, i;
    for (t = 0; t < st->n_teams; t++)
        for (i = 0; i < p->n_slots; i++) {
            ai_player *pl = &st->teams[t][i];
            const ai_intent *in = &f->intents[t][i];
            double dx = in->tx - pl->x, dy = in->ty - pl->y;
            double d = ai_dist2(pl->x, pl->y, in->tx, in->ty);
            if (d > 1e-9) {
                double s = d < step ? d : step;
                pl->x += dx / d * s; pl->y += dy / d * s;
                pl->vx = dx / d * p->vmax; pl->vy = dy / d * p->vmax;
            }
        }
    if (st->ball.owner_team >= 0) {
        const ai_player *c = &st->teams[st->ball.owner_team][st->ball.owner_player];
        st->ball.x = c->x; st->ball.y = c->y;
    } else {
        st->ball.x += st->ball.vx / 60.0;
        st->ball.y += st->ball.vy / 60.0;
    }
}

static void init_state(ai_state *st, const ai_sport_profile *p, uint64_t seed,
                       int carrier_team, int carrier_slot) {
    int t, i;
    memset(st, 0, sizeof *st);
    st->profile = p;
    st->n_teams = 2;
    st->rng = seed * 0x9E3779B97F4A7C15ULL;
    for (t = 0; t < 2; t++)
        for (i = 0; i < p->n_slots; i++) {
            double ax, ay;
            ai_player *pl = &st->teams[t][i];
            ai_anchor(st, t, i, &ax, &ay);
            pl->x = ax + 1.5 * ((i % 3) - 1);
            pl->y = ay + 1.5 * (((i / 3) % 3) - 1);
            pl->role = p->roles[i];
            pl->slot = i;
        }
    st->ball.owner_team = carrier_team;
    st->ball.owner_player = carrier_slot;
    st->ball.x = st->teams[carrier_team][carrier_slot].x;
    st->ball.y = st->teams[carrier_team][carrier_slot].y;
}

/* turnover at flip_tick: nearest opponent takes the ball (stable tie-break) */
static void maybe_flip(ai_state *st, int flip_tick) {
    if ((int)st->tick != flip_tick || st->ball.owner_team < 0) return;
    int new_team = 1 - st->ball.owner_team;
    int best = 0, i;
    double bd = 1e18;
    for (i = 0; i < st->profile->n_slots; i++) {
        double d = ai_dist2(st->teams[new_team][i].x, st->teams[new_team][i].y,
                            st->ball.x, st->ball.y);
        if (d < bd) { bd = d; best = i; }
    }
    st->ball.owner_team = new_team;
    st->ball.owner_player = best;
}

static run_stats run_fixture(const ai_sport_profile *p, uint64_t seed, int ticks,
                             int flip_tick) {
    ai_state st;
    ai_intent_frame f;
    run_stats rs;
    int settle = 120;
    int sampled = 0, cluster_max = 0, support_seen = 0, press_seen = 0;
    double drift_sum = 0.0;
    uint64_t h = 0xB00B5000ULL ^ seed;
    clock_t t0, t1;
    int i, j;

    init_state(&st, p, seed, 0, p->n_slots - 1); /* team 0 deep forward starts on it */
    t0 = clock();
    for (st.tick = 0; st.tick < (uint64_t)ticks; st.tick++) {
        maybe_flip(&st, flip_tick);
        ai_step(&st, &f);
        h = ai_hash_frame(h, &f, &st);
        if ((int)st.tick >= settle) {
            /* anti-cluster: max teammates pairwise within 6 m */
            for (i = 0; i < p->n_slots; i++) {
                int cluster = 1;
                for (j = 0; j < p->n_slots; j++)
                    if (i != j && ai_dist2(st.teams[0][i].x, st.teams[0][i].y,
                                           st.teams[0][j].x, st.teams[0][j].y) < 6.0)
                        cluster++;
                if (cluster > cluster_max) cluster_max = cluster;
            }
            /* shape drift from the ball-shifted anchor */
            for (i = 0; i < p->n_slots; i++) {
                double ax, ay;
                ai_anchor(&st, 0, i, &ax, &ay);
                ax += (st.ball.x - ax) * p->ball_follow;
                ay += (st.ball.y - ay) * p->ball_follow;
                if (!(st.ball.owner_team == 0 && st.ball.owner_player == i))
                    drift_sum += ai_dist2(st.teams[0][i].x, st.teams[0][i].y, ax, ay);
            }
            sampled++;
            /* support option near the ball while team 0 attacks */
            if (st.ball.owner_team == 0) {
                for (i = 0; i < p->n_slots; i++) {
                    const ai_intent *in = &f.intents[0][i];
                    if (in->kind == AI_INTENT_SUPPORT) {
                        double d = ai_dist2(in->tx, in->ty, st.ball.x, st.ball.y);
                        if (d > 2.0 && d < 25.0) { support_seen++; break; }
                    }
                }
            }
            /* press/cover response after the turnover */
            if (flip_tick >= 0 && (int)st.tick > flip_tick && st.ball.owner_team == 1) {
                for (i = 0; i < p->n_slots; i++) {
                    ai_intent_kind k = f.intents[0][i].kind;
                    if (k == AI_INTENT_PRESS || k == AI_INTENT_COVER) { press_seen++; break; }
                }
            }
        }
        follow(&st, &f);
    }
    t1 = clock();
    rs.hash = h;
    rs.mean_anchor_drift = sampled ? drift_sum / (sampled * p->n_slots) : -1.0;
    rs.cluster_max = cluster_max;
    rs.support_seen = support_seen;
    rs.press_seen = press_seen;
    rs.us_per_tick = (double)(t1 - t0) / (double)CLOCKS_PER_SEC * 1e6 / (double)ticks;
    return rs;
}

static void run_profile(const ai_sport_profile *p, run_stats *rs, run_stats *rs2,
                        uint64_t *h7, uint64_t *h11, uint64_t *h13) {
    char name[128];
    int flip = 900, ticks = 1800;

    *rs = run_fixture(p, 11, ticks, flip);
    *rs2 = run_fixture(p, 11, ticks, flip);
    *h7 = run_fixture(p, 7, ticks, flip).hash;
    *h11 = rs->hash;
    *h13 = run_fixture(p, 13, ticks, flip).hash;

    snprintf(name, sizeof name, "[%s] shape holds (mean anchor drift)", p->name);
    {
        char det[64];
        snprintf(det, sizeof det, "%.2f m", rs->mean_anchor_drift);
        expect(name, rs->mean_anchor_drift < 18.0, det);
    }
    snprintf(name, sizeof name, "[%s] anti-cluster (max teammates within 6 m)", p->name);
    {
        char det[64];
        snprintf(det, sizeof det, "%d", rs->cluster_max);
        expect(name, rs->cluster_max <= 4, det);
    }
    snprintf(name, sizeof name, "[%s] support options near the ball", p->name);
    {
        char det[64];
        snprintf(det, sizeof det, "%d sampled ticks", rs->support_seen);
        expect(name, rs->support_seen > 100, det);
    }
    snprintf(name, sizeof name, "[%s] press/cover after the turnover", p->name);
    {
        char det[64];
        snprintf(det, sizeof det, "%d sampled ticks", rs->press_seen);
        expect(name, rs->press_seen > 300, det);
    }
    snprintf(name, sizeof name, "[%s] deterministic replay (same seed twice)", p->name);
    {
        char det[64];
        snprintf(det, sizeof det, "%016llx == %016llx",
                 (unsigned long long)rs->hash, (unsigned long long)rs2->hash);
        expect(name, rs->hash == rs2->hash, det);
    }
    snprintf(name, sizeof name, "[%s] multi-seed streams differ", p->name);
    expect(name, *h7 != *h11 && *h11 != *h13 && *h7 != *h13, NULL);
    snprintf(name, sizeof name, "[%s] tick budget (36 agents)", p->name);
    {
        char det[64];
        snprintf(det, sizeof det, "%.2f us/tick", rs->us_per_tick);
        expect(name, rs->us_per_tick < 200.0, det);
    }
}

int main(int argc, char **argv) {
    const char *write_path = NULL;
    run_stats g1, g2, a1, a2;
    uint64_t g7, g11, g13, a7, a11, a13;
    char sha[65];
    int i;

    for (i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--write") && i + 1 < argc) write_path = argv[++i];

    file_sha256("intent_core.h", sha);
    printf("intent_core.h sha256: %s\n", sha);

    run_profile(&ai_profile_gaelic, &g1, &g2, &g7, &g11, &g13);
    run_profile(&ai_profile_aussie, &a1, &a2, &a7, &a11, &a13);

    if (write_path) {
        FILE *f = fopen(write_path, "w");
        if (!f) { perror(write_path); return 2; }
        fprintf(f,
            "{\n  \"module\": \"arena_intent\",\n  \"issue\": \"#782\",\n"
            "  \"intent_core_sha256\": \"%s\",\n  \"fixtures\": {\n",
            sha);
        fprintf(f,
            "    \"gaelic\": {\"seed11_hash\": \"%016llx\", \"anchor_drift_m\": %.3f,"
            " \"cluster_max\": %d, \"support_ticks\": %d, \"press_ticks\": %d,"
            " \"us_per_tick\": %.3f, \"repeat_stable\": %s},\n",
            (unsigned long long)g1.hash, g1.mean_anchor_drift, g1.cluster_max,
            g1.support_seen, g1.press_seen, g1.us_per_tick,
            g1.hash == g2.hash ? "true" : "false");
        fprintf(f,
            "    \"aussie\": {\"seed11_hash\": \"%016llx\", \"anchor_drift_m\": %.3f,"
            " \"cluster_max\": %d, \"support_ticks\": %d, \"press_ticks\": %d,"
            " \"us_per_tick\": %.3f, \"repeat_stable\": %s}\n",
            (unsigned long long)a1.hash, a1.mean_anchor_drift, a1.cluster_max,
            a1.support_seen, a1.press_seen, a1.us_per_tick,
            a1.hash == a2.hash ? "true" : "false");
        fprintf(f,
            "  },\n  \"seeds\": {\"gaelic\": {\"7\": \"%016llx\", \"11\": \"%016llx\","
            " \"13\": \"%016llx\"}, \"aussie\": {\"7\": \"%016llx\", \"11\": \"%016llx\","
            " \"13\": \"%016llx\"}}\n}\n",
            (unsigned long long)g7, (unsigned long long)g11, (unsigned long long)g13,
            (unsigned long long)a7, (unsigned long long)a11, (unsigned long long)a13);
        fclose(f);
        printf("wrote %s\n", write_path);
    }

    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
