#ifndef ARENA_MOTION_ABI_H
#define ARENA_MOTION_ABI_H

/* Optional, versioned FFI boundary. No game types or concrete core structs.
 * Link arena_motion_abi.c and arena_motion.c from the same release. All calls
 * use the platform C calling convention and IEEE-754 binary32 float values. */
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) && defined(AMX_BUILD_DLL)
#define AMX_API __declspec(dllexport)
#elif defined(_WIN32) && defined(AMX_USE_DLL)
#define AMX_API __declspec(dllimport)
#else
#define AMX_API
#endif

#define AMX_ABI_VERSION 1u
#define AMX_FEATURE_SCHEMA_VERSION 1u
#define AMX_DIMENSIONS 24u
#define AMX_ANY (-1)
#define AMX_OK 0
#define AMX_INVALID (-1)
#define AMX_NOT_READY (-2)
#define AMX_NOT_FOUND (-3)
#define AMX_OUT_OF_RANGE (-4)

typedef struct AMXDatabase AMXDatabase;

AMX_API uint32_t amx_abi_version(void);
AMX_API uint32_t amx_feature_schema_version(void);
AMX_API const char *amx_status_string(int32_t status); /* static string; do not free */
/* Allocates a database, or returns NULL on allocation/unsupported platform.
 * Pair each successful create with exactly one destroy; destroy(NULL) is safe. */
AMX_API AMXDatabase *amx_database_create(void);
AMX_API void amx_database_destroy(AMXDatabase *db);
/* All row/query arrays must contain exactly 24 floats. add copies the array and
 * invalidates finalization. IDs and time have the same validation as am_add. */
AMX_API int32_t amx_database_add(AMXDatabase *db, int32_t clip, int32_t category,
                         int32_t ball, int32_t action, float time,
                         const float *features, uint32_t count);
AMX_API int32_t amx_database_finalize(AMXDatabase *db);
/* On success outputs are written. On failure outputs remain unchanged.
 * AMX_ANY (-1) is the only wildcard; no match returns AMX_NOT_FOUND. */
AMX_API int32_t amx_database_search(const AMXDatabase *db, int32_t clip, int32_t category,
                            int32_t ball, int32_t action, const float *features,
                            uint32_t count, int32_t *out_index);
/* Copies row metadata and features; requires all output pointers and count=24. */
AMX_API int32_t amx_database_get_row(const AMXDatabase *db, int32_t index,
                             int32_t *clip, int32_t *category, int32_t *ball,
                             int32_t *action, float *time, float *features,
                             uint32_t count);
AMX_API int32_t amx_database_count(const AMXDatabase *db, int32_t *out_count);
/* Caller synchronizes mutation/destroy with all accesses. Concurrent searches
 * and reads are safe only while the finalized database and lifetime are fixed.
 * No error strings, pointers or callbacks may outlive their associated library. */
#ifdef __cplusplus
}
#endif
#endif
