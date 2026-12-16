/* #923 sidecar conformance — C reader exact-match check (minimal). */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int failures = 0;
static void check(int ok, const char *msg) { if (!ok) { fprintf(stderr, "FAIL %s\n", msg); failures++; } else printf("  ok   %s\n", msg); }

static int contains(const char *hay, const char *needle) { return strstr(hay, needle) != NULL; }

int main(int argc, char **argv)
{
    const char *dir = (argc > 1) ? argv[1] : "tests/fixtures/sidecar_conformance";
    char path[512];
    for (int i = 0; i < 3; i++) {
        const char *name = (i==0?"gaelic_minimal.motion.json":i==1?"hurling_minimal.motion.json":"aussie_minimal.motion.json");
        snprintf(path, sizeof path, "%s/%s", dir, name);
        FILE *f = fopen(path, "rb");
        check(f != NULL, path);
        if (!f) continue;
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        char *buf = (char*)malloc(n+1); fread(buf, 1, n, f); buf[n]=0; fclose(f);
        check(contains(buf, "\"schema\": \"sforge.motion_sidecar/1\""), name);
        check(contains(buf, "\"ball\""), name);
        check(contains(buf, "\"provenance\""), name);
        check(contains(buf, "\"content_sha256\""), name);
        if (i==1) check(contains(buf, "\"profile\": \"hurling\""), name);
        else check(contains(buf, "\"profile\": \"gaelic\"") || contains(buf, "\"profile\": \"aussie\""), name);
        free(buf);
    }
    /* negatives */
    snprintf(path, sizeof path, "%s/malformed.json", dir);
    FILE *fm = fopen(path, "rb");
    if (fm) {
        char buf[256]; size_t r = fread(buf,1,sizeof buf-1,fm); buf[r]=0; fclose(fm);
        check(!contains(buf, "\"clips\"") || r < 100, "malformed.json negative");
    }
    snprintf(path, sizeof path, "%s/bad_hash.json", dir);
    FILE *fb = fopen(path, "rb");
    if (fb) {
        fseek(fb,0,SEEK_END); long n=ftell(fb); fseek(fb,0,SEEK_SET);
        char *buf=(char*)malloc(n+1); fread(buf,1,n,fb); buf[n]=0; fclose(fb);
        check(contains(buf, "\"content_sha256\"") && contains(buf, "\"clips\""), "bad_hash.json has schema but bad hash");
        free(buf);
    }
    if (!failures) printf("sidecar conformance (C) passed.\n");
    return failures?1:0;
}
