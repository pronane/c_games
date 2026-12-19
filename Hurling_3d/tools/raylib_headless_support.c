/* File and math support for the vendored raylib 5.5 animation loader only.
 * This is not a renderer or a substitute for raylib in the game. The build
 * discards all unrelated rmodels.c sections; no graphics context is created. */
#include "raylib.h"
#define RAYMATH_IMPLEMENTATION
#include "raymath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <limits.h>

void TraceLog(int level, const char *fmt, ...)
{
    va_list args;
    if (level < LOG_WARNING) return;
    va_start(args, fmt); vfprintf(stderr, fmt, args); va_end(args); fputc('\n', stderr);
}
void *MemAlloc(unsigned int size) { return malloc(size); }
void MemFree(void *p) { free(p); }
unsigned char *LoadFileData(const char *name, int *size)
{
    FILE *f; long n; unsigned char *p;
    if (!name || !size) return NULL;
    *size = 0; f = fopen(name, "rb"); if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 || n > INT_MAX || fseek(f, 0, SEEK_SET)) { fclose(f); return NULL; }
    p = malloc((size_t)n + 1);
    if (!p) { fclose(f); return NULL; }
    if (fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); fclose(f); return NULL; }
    fclose(f); *size = (int)n; return p;
}
void UnloadFileData(unsigned char *p) { free(p); }
bool IsFileExtension(const char *name, const char *ext)
{
    const char *p = strrchr(name, '.'); size_t n;
    if (!p) return false;
    n = strlen(p);
    while (*ext) {
        const char *end = strchr(ext, ';'); size_t len = end ? (size_t)(end - ext) : strlen(ext);
        if (len == n && !strncmp(ext, p, n)) return true;
        if (!end) break;
        ext = end + 1;
    }
    return false;
}
const char *GetDirectoryPath(const char *path)
{
    static char b[4096]; const char *p = strrchr(path, '/'); size_t n;
    if (!p) return ".";
    n = (size_t)(p - path); if (!n) return "/"; if (n >= sizeof b) n = sizeof b - 1;
    memcpy(b, path, n); b[n] = 0; return b;
}
const char *TextFormat(const char *fmt, ...)
{
    static char b[4096]; va_list args;
    va_start(args, fmt); vsnprintf(b, sizeof b, fmt, args); va_end(args); return b;
}

/* #827: headless stub for raylib's rcore ChangeDirectory (inlined shot helpers
 * reference it on some compilers; the headless binary has no real filesystem
 * navigation to do). */
bool ChangeDirectory(const char *dir) { (void)dir; return true; }

/* #827: headless stubs for rcore file/path/shot helpers. Some compilers inline
 * main.c's startup and shot helpers far enough to reference these; the headless
 * binary has no window or real asset navigation, so they are safe no-ops. */
const char *GetApplicationDirectory(void) { return "./"; }
const char *GetWorkingDirectory(void) { return "./"; }
bool FileExists(const char *fileName)
{
    FILE *p = fileName ? fopen(fileName, "rb") : NULL;
    if (!p) return false;
    fclose(p);
    return true;
}
char *LoadFileText(const char *fileName)
{
    FILE *p = fileName ? fopen(fileName, "rb") : NULL;
    long n; char *buf;
    if (!p) return NULL;
    fseek(p, 0, SEEK_END); n = ftell(p); fseek(p, 0, SEEK_SET);
    if (n < 0) { fclose(p); return NULL; }
    buf = (char *)malloc((size_t)n + 1);
    if (!buf) { fclose(p); return NULL; }
    if (fread(buf, 1, (size_t)n, p) != (size_t)n) { /* short reads still usable */ }
    buf[n] = 0;
    fclose(p);
    return buf;
}
void UnloadFileText(char *text) { free(text); }
bool SaveFileText(const char *fileName, char *text)
{
    FILE *p = fileName ? fopen(fileName, "wb") : NULL;
    if (!p) return false;
    if (text) fwrite(text, 1, strlen(text), p);
    fclose(p);
    return true;
}
void TakeScreenshot(const char *fileName) { (void)fileName; }
Texture2D LoadTexture(const char *fileName) { Texture2D t; (void)fileName; memset(&t, 0, sizeof t); return t; }
void UnloadTexture(Texture2D texture) { (void)texture; }
Image LoadImage(const char *fileName) { Image im; (void)fileName; memset(&im, 0, sizeof im); return im; }
void UnloadImage(Image image) { (void)image; }
