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

/* #827: auto-generated headless stubs for every raylib/rlgl symbol any
 * translation unit of the headless motion tools references (gcc inlining
 * keeps different subsets alive per version, including rmodels.c internals).
 * Only the headless test binary sees these; the real game links real
 * raylib. Generated from raylib.h + rlgl.h, skipping symbols the
 * recipe-flag rmodels.c provides. */
void BeginDrawing(void)
{
}

void BeginMode3D(Camera3D camera)
{
    (void)camera;
}

void BeginShaderMode(Shader shader)
{
    (void)shader;
}

void BeginTextureMode(RenderTexture2D target)
{
    (void)target;
}

void ClearBackground(Color color)
{
    (void)color;
}

void CloseAudioDevice(void)
{
}

void CloseWindow(void)
{
}

void DrawCircle(int centerX, int centerY, float radius, Color color)
{
    (void)centerX;
    (void)centerY;
    (void)radius;
    (void)color;
}

void DrawCircleLines(int centerX, int centerY, float radius, Color color)
{
    (void)centerX;
    (void)centerY;
    (void)radius;
    (void)color;
}

void DrawLine(int startPosX, int startPosY, int endPosX, int endPosY, Color color)
{
    (void)startPosX;
    (void)startPosY;
    (void)endPosX;
    (void)endPosY;
    (void)color;
}

void DrawRectangle(int posX, int posY, int width, int height, Color color)
{
    (void)posX;
    (void)posY;
    (void)width;
    (void)height;
    (void)color;
}

void DrawRectangleLines(int posX, int posY, int width, int height, Color color)
{
    (void)posX;
    (void)posY;
    (void)width;
    (void)height;
    (void)color;
}

void DrawRectangleRounded(Rectangle rec, float roundness, int segments, Color color)
{
    (void)rec;
    (void)roundness;
    (void)segments;
    (void)color;
}

void DrawText(const char *text, int posX, int posY, int fontSize, Color color)
{
    (void)text;
    (void)posX;
    (void)posY;
    (void)fontSize;
    (void)color;
}

void DrawTexturePro(Texture2D texture, Rectangle source, Rectangle dest, Vector2 origin, float rotation, Color tint)
{
    (void)texture;
    (void)source;
    (void)dest;
    (void)origin;
    (void)rotation;
    (void)tint;
}

void DrawTriangle(Vector2 v1, Vector2 v2, Vector2 v3, Color color)
{
    (void)v1;
    (void)v2;
    (void)v3;
    (void)color;
}

void EndDrawing(void)
{
}

void EndMode3D(void)
{
}

void EndShaderMode(void)
{
}

void EndTextureMode(void)
{
}

bool ExportImage(Image image, const char *fileName)
{
    (void)image;
    (void)fileName;
    return 0;
}

Color Fade(Color color, float alpha)
{
    (void)color;
    (void)alpha;
    Color r;
    memset(&r, 0, sizeof r);
    return r;
}

Image GenImageColor(int width, int height, Color color)
{
    (void)width;
    (void)height;
    (void)color;
    Image r;
    memset(&r, 0, sizeof r);
    return r;
}

Image GenImagePerlinNoise(int width, int height, int offsetX, int offsetY, float scale)
{
    (void)width;
    (void)height;
    (void)offsetX;
    (void)offsetY;
    (void)scale;
    Image r;
    memset(&r, 0, sizeof r);
    return r;
}

Mesh GenMeshPlane(float width, float length, int resX, int resZ)
{
    (void)width;
    (void)length;
    (void)resX;
    (void)resZ;
    Mesh r;
    memset(&r, 0, sizeof r);
    return r;
}

Mesh GenMeshSphere(float radius, int rings, int slices)
{
    (void)radius;
    (void)rings;
    (void)slices;
    Mesh r;
    memset(&r, 0, sizeof r);
    return r;
}

void GenTextureMipmaps(Texture2D *texture)
{
    (void)texture;
}

int GetCharPressed(void)
{
    return 0;
}

int GetFPS(void)
{
    return 0;
}

const char* GetFileNameWithoutExt(const char *filePath)
{
    (void)filePath;
    return 0;
}

float GetFrameTime(void)
{
    return 0;
}

float GetGamepadAxisMovement(int gamepad, int axis)
{
    (void)gamepad;
    (void)axis;
    return 0;
}

int GetGamepadButtonPressed(void)
{
    return 0;
}

int GetRandomValue(int min, int max)
{
    (void)min;
    (void)max;
    return 0;
}

int GetRenderHeight(void)
{
    return 0;
}

int GetRenderWidth(void)
{
    return 0;
}

int GetScreenHeight(void)
{
    return 0;
}

int GetScreenWidth(void)
{
    return 0;
}

int GetShaderLocation(Shader shader, const char *uniformName)
{
    (void)shader;
    (void)uniformName;
    return 0;
}

double GetTime(void)
{
    return 0;
}

Vector2 GetWorldToScreenEx(Vector3 position, Camera camera, int width, int height)
{
    (void)position;
    (void)camera;
    (void)width;
    (void)height;
    Vector2 r;
    memset(&r, 0, sizeof r);
    return r;
}

void ImageDrawPixel(Image *dst, int posX, int posY, Color color)
{
    (void)dst;
    (void)posX;
    (void)posY;
    (void)color;
}

void ImageFormat(Image *image, int newFormat)
{
    (void)image;
    (void)newFormat;
}

void ImageResize(Image *image, int newWidth, int newHeight)
{
    (void)image;
    (void)newWidth;
    (void)newHeight;
}

void InitAudioDevice(void)
{
}

void InitWindow(int width, int height, const char *title)
{
    (void)width;
    (void)height;
    (void)title;
}

bool IsAudioDeviceReady(void)
{
    return 0;
}

bool IsAudioStreamProcessed(AudioStream stream)
{
    (void)stream;
    return 0;
}

bool IsGamepadButtonDown(int gamepad, int button)
{
    (void)gamepad;
    (void)button;
    return 0;
}

bool IsKeyDown(int key)
{
    (void)key;
    return 0;
}

bool IsKeyPressed(int key)
{
    (void)key;
    return 0;
}

bool IsKeyReleased(int key)
{
    (void)key;
    return 0;
}

AudioStream LoadAudioStream(unsigned int sampleRate, unsigned int sampleSize, unsigned int channels)
{
    (void)sampleRate;
    (void)sampleSize;
    (void)channels;
    AudioStream r;
    memset(&r, 0, sizeof r);
    return r;
}

Color* LoadImageColors(Image image)
{
    (void)image;
    return 0;
}

Image LoadImageFromMemory(const char *fileType, const unsigned char *fileData, int dataSize)
{
    (void)fileType;
    (void)fileData;
    (void)dataSize;
    Image r;
    memset(&r, 0, sizeof r);
    return r;
}

Image LoadImageFromScreen(void)
{
    Image r;
    memset(&r, 0, sizeof r);
    return r;
}

RenderTexture2D LoadRenderTexture(int width, int height)
{
    (void)width;
    (void)height;
    RenderTexture2D r;
    memset(&r, 0, sizeof r);
    return r;
}

Shader LoadShaderFromMemory(const char *vsCode, const char *fsCode)
{
    (void)vsCode;
    (void)fsCode;
    Shader r;
    memset(&r, 0, sizeof r);
    return r;
}

Texture2D LoadTextureFromImage(Image image)
{
    (void)image;
    Texture2D r;
    memset(&r, 0, sizeof r);
    return r;
}

int MakeDirectory(const char *dirPath)
{
    (void)dirPath;
    return 0;
}

bool DirectoryExists(const char *dirPath)
{
    (void)dirPath;
    return true;
}

int MeasureText(const char *text, int fontSize)
{
    (void)text;
    (void)fontSize;
    return 0;
}

void PlayAudioStream(AudioStream stream)
{
    (void)stream;
}

void SetAudioStreamBufferSizeDefault(int size)
{
    (void)size;
}

void SetConfigFlags(unsigned int flags)
{
    (void)flags;
}

void SetExitKey(int key)
{
    (void)key;
}

int SetGamepadMappings(const char *mappings)
{
    (void)mappings;
    return 0;
}

void SetGamepadVibration(int gamepad, float leftMotor, float rightMotor, float duration)
{
    (void)gamepad;
    (void)leftMotor;
    (void)rightMotor;
    (void)duration;
}

void SetRandomSeed(unsigned int seed)
{
    (void)seed;
}

void SetShaderValue(Shader shader, int locIndex, const void *value, int uniformType)
{
    (void)shader;
    (void)locIndex;
    (void)value;
    (void)uniformType;
}

void SetShaderValueMatrix(Shader shader, int locIndex, Matrix mat)
{
    (void)shader;
    (void)locIndex;
    (void)mat;
}

void SetTargetFPS(int fps)
{
    (void)fps;
}

void SetTextureFilter(Texture2D texture, int filter)
{
    (void)texture;
    (void)filter;
}

void SetTextureWrap(Texture2D texture, int wrap)
{
    (void)texture;
    (void)wrap;
}

void SetTraceLogLevel(int logLevel)
{
    (void)logLevel;
}

void UnloadAudioStream(AudioStream stream)
{
    (void)stream;
}

void UnloadImageColors(Color *colors)
{
    (void)colors;
}

void UnloadRenderTexture(RenderTexture2D target)
{
    (void)target;
}

void UnloadShader(Shader shader)
{
    (void)shader;
}

void UpdateAudioStream(AudioStream stream, const void *data, int frameCount)
{
    (void)stream;
    (void)data;
    (void)frameCount;
}

bool WindowShouldClose(void)
{
    return 0;
}

void rlActiveTextureSlot(int slot)
{
    (void)slot;
}

void rlBegin(int mode)
{
    (void)mode;
}

void rlClearScreenBuffers(void)
{
}

void rlColor3f(float x, float y, float z)
{
    (void)x;
    (void)y;
    (void)z;
}

void rlColor4ub(unsigned char r, unsigned char g, unsigned char b, unsigned char a)
{
    (void)r;
    (void)g;
    (void)b;
    (void)a;
}

void rlDisableBackfaceCulling(void)
{
}

void rlDisableDepthMask(void)
{
}

void rlDisableFramebuffer(void)
{
}

void rlDisableShader(void)
{
}

void rlDisableTexture(void)
{
}

void rlDisableTextureCubemap(void)
{
}

void rlDisableVertexArray(void)
{
}

void rlDisableVertexAttribute(unsigned int index)
{
    (void)index;
}

void rlDisableVertexBuffer(void)
{
}

void rlDisableVertexBufferElement(void)
{
}

void rlDisableWireMode(void)
{
}

void rlDrawRenderBatchActive(void)
{
}

void rlDrawVertexArray(int offset, int count)
{
    (void)offset;
    (void)count;
}

void rlDrawVertexArrayElements(int offset, int count, const void *buffer)
{
    (void)offset;
    (void)count;
    (void)buffer;
}

void rlDrawVertexArrayElementsInstanced(int offset, int count, const void *buffer, int instances)
{
    (void)offset;
    (void)count;
    (void)buffer;
    (void)instances;
}

void rlDrawVertexArrayInstanced(int offset, int count, int instances)
{
    (void)offset;
    (void)count;
    (void)instances;
}

void rlEnableBackfaceCulling(void)
{
}

void rlEnableDepthMask(void)
{
}

void rlEnableFramebuffer(unsigned int id)
{
    (void)id;
}

void rlEnablePointMode(void)
{
}

void rlEnableShader(unsigned int id)
{
    (void)id;
}

void rlEnableTexture(unsigned int id)
{
    (void)id;
}

void rlEnableTextureCubemap(unsigned int id)
{
    (void)id;
}

bool rlEnableVertexArray(unsigned int vaoId)
{
    (void)vaoId;
    return 0;
}

void rlEnableVertexAttribute(unsigned int index)
{
    (void)index;
}

void rlEnableVertexBuffer(unsigned int id)
{
    (void)id;
}

void rlEnableVertexBufferElement(unsigned int id)
{
    (void)id;
}

void rlEnableWireMode(void)
{
}

void rlEnd(void)
{
}

void rlFramebufferAttach(unsigned int fboId, unsigned int texId, int attachType, int texType, int mipLevel)
{
    (void)fboId;
    (void)texId;
    (void)attachType;
    (void)texType;
    (void)mipLevel;
}

bool rlFramebufferComplete(unsigned int id)
{
    (void)id;
    return 0;
}

int rlGetFramebufferHeight(void)
{
    return 0;
}

int rlGetFramebufferWidth(void)
{
    return 0;
}

Matrix rlGetMatrixModelview(void)
{
    Matrix r;
    memset(&r, 0, sizeof r);
    return r;
}

Matrix rlGetMatrixProjection(void)
{
    Matrix r;
    memset(&r, 0, sizeof r);
    return r;
}

Matrix rlGetMatrixProjectionStereo(int eye)
{
    (void)eye;
    Matrix r;
    memset(&r, 0, sizeof r);
    return r;
}

Matrix rlGetMatrixTransform(void)
{
    Matrix r;
    memset(&r, 0, sizeof r);
    return r;
}

Matrix rlGetMatrixViewOffsetStereo(int eye)
{
    (void)eye;
    Matrix r;
    memset(&r, 0, sizeof r);
    return r;
}

unsigned int rlGetShaderIdDefault(void)
{
    return 0;
}

int* rlGetShaderLocsDefault(void)
{
    return 0;
}

unsigned int rlGetTextureIdDefault(void)
{
    return 0;
}

bool rlIsStereoRenderEnabled(void)
{
    return 0;
}

unsigned int rlLoadFramebuffer(void)
{
    return 0;
}

unsigned int rlLoadTexture(const void *data, int width, int height, int format, int mipmapCount)
{
    (void)data;
    (void)width;
    (void)height;
    (void)format;
    (void)mipmapCount;
    return 0;
}

unsigned int rlLoadTextureDepth(int width, int height, bool useRenderBuffer)
{
    (void)width;
    (void)height;
    (void)useRenderBuffer;
    return 0;
}

unsigned int rlLoadVertexArray(void)
{
    return 0;
}

unsigned int rlLoadVertexBuffer(const void *buffer, int size, bool dynamic)
{
    (void)buffer;
    (void)size;
    (void)dynamic;
    return 0;
}

unsigned int rlLoadVertexBufferElement(const void *buffer, int size, bool dynamic)
{
    (void)buffer;
    (void)size;
    (void)dynamic;
    return 0;
}

void rlNormal3f(float x, float y, float z)
{
    (void)x;
    (void)y;
    (void)z;
}

void rlPopMatrix(void)
{
}

void rlPushMatrix(void)
{
}

unsigned char* rlReadScreenPixels(int width, int height)
{
    (void)width;
    (void)height;
    return 0;
}

void rlRotatef(float angle, float x, float y, float z)
{
    (void)angle;
    (void)x;
    (void)y;
    (void)z;
}

void rlScalef(float x, float y, float z)
{
    (void)x;
    (void)y;
    (void)z;
}

void rlSetClipPlanes(double nearPlane, double farPlane)
{
    (void)nearPlane;
    (void)farPlane;
}

void rlSetMatrixModelview(Matrix view)
{
    (void)view;
}

void rlSetMatrixProjection(Matrix proj)
{
    (void)proj;
}

void rlSetTexture(unsigned int id)
{
    (void)id;
}

void rlSetUniform(int locIndex, const void *value, int uniformType, int count)
{
    (void)locIndex;
    (void)value;
    (void)uniformType;
    (void)count;
}

void rlSetUniformMatrices(int locIndex, const Matrix *mat, int count)
{
    (void)locIndex;
    (void)mat;
    (void)count;
}

void rlSetUniformMatrix(int locIndex, Matrix mat)
{
    (void)locIndex;
    (void)mat;
}

void rlSetVertexAttribute(unsigned int index, int compSize, int type, bool normalized, int stride, int offset)
{
    (void)index;
    (void)compSize;
    (void)type;
    (void)normalized;
    (void)stride;
    (void)offset;
}

void rlSetVertexAttributeDefault(int locIndex, const void *value, int attribType, int count)
{
    (void)locIndex;
    (void)value;
    (void)attribType;
    (void)count;
}

void rlSetVertexAttributeDivisor(unsigned int index, int divisor)
{
    (void)index;
    (void)divisor;
}

void rlTexCoord2f(float x, float y)
{
    (void)x;
    (void)y;
}

void rlTranslatef(float x, float y, float z)
{
    (void)x;
    (void)y;
    (void)z;
}

void rlUnloadFramebuffer(unsigned int id)
{
    (void)id;
}

void rlUnloadTexture(unsigned int id)
{
    (void)id;
}

void rlUnloadVertexArray(unsigned int vaoId)
{
    (void)vaoId;
}

void rlUnloadVertexBuffer(unsigned int vboId)
{
    (void)vboId;
}

void rlUpdateVertexBuffer(unsigned int bufferId, const void *data, int dataSize, int offset)
{
    (void)bufferId;
    (void)data;
    (void)dataSize;
    (void)offset;
}

void rlVertex3f(float x, float y, float z)
{
    (void)x;
    (void)y;
    (void)z;
}

void rlViewport(int x, int y, int width, int height)
{
    (void)x;
    (void)y;
    (void)width;
    (void)height;
}

/* Cast shadows, labels and the recorder. Linux drops these unused calls at link time, Windows does not. */
Vector2 GetWorldToScreen(Vector3 position, Camera camera) { return GetWorldToScreenEx(position, camera, 1280, 720); }
void SetWindowSize(int width, int height) { (void)width; (void)height; }
void rlSetBlendMode(int mode) { (void)mode; }
void rlSetBlendFactorsSeparate(int srcRGB, int dstRGB, int srcAlpha, int dstAlpha, int eqRGB, int eqAlpha)
{
    (void)srcRGB; (void)dstRGB; (void)srcAlpha; (void)dstAlpha; (void)eqRGB; (void)eqAlpha;
}
/* Lettering and the score bug. */
Font LoadFontEx(const char *name, int size, int *codepoints, int count) { (void)name; (void)size; (void)codepoints; (void)count; return (Font){ 0 }; }
void UnloadFont(Font font) { (void)font; }
Font GetFontDefault(void) { return (Font){ 0 }; }
void DrawTextEx(Font font, const char *text, Vector2 at, float size, float spacing, Color tint) { (void)font; (void)text; (void)at; (void)size; (void)spacing; (void)tint; }
Vector2 MeasureTextEx(Font font, const char *text, float size, float spacing) { (void)font; (void)spacing; return (Vector2){ text ? strlen(text) * size * 0.5f : 0.0f, size }; }
Image ImageTextEx(Font font, const char *text, float size, float spacing, Color tint) { (void)font; (void)text; (void)size; (void)spacing; (void)tint; return (Image){ 0 }; }
void DrawRectangleRec(Rectangle rec, Color color) { (void)rec; (void)color; }
void DrawLineEx(Vector2 a, Vector2 b, float thick, Color color) { (void)a; (void)b; (void)thick; (void)color; }
/* Painted sponsor boards. */
Image ImageText(const char *text, int fontSize, Color color)
{
    (void)color;
    return GenImageColor(text && text[0] ? fontSize * (int)strlen(text) / 2 + 1 : 1, fontSize, BLANK);
}
void ImageDrawRectangle(Image *dst, int x, int y, int w, int h, Color color) { (void)dst; (void)x; (void)y; (void)w; (void)h; (void)color; }
