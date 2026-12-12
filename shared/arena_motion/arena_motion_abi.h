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
/* Add copies exactly AMX_DIMENSIONS feature floats and all metadata. IDs and
 * time must be nonnegative, time and features finite. Returns AMX_INVALID on
 * invalid pointers, wrong count, invalid row, or capacity exhaustion; otherwise
 * AMX_OK and invalidates finalization. A rejected add leaves the database intact. */
AMX_API int32_t amx_database_add(AMXDatabase *db, int32_t clip, int32_t category,
                         int32_t ball, int32_t action, float time,
                         const float *features, uint32_t count);
/* Finalize a nonempty database for search. Returns AMX_OK, or AMX_INVALID for
 * a NULL database or if the core cannot finalize it. */
AMX_API int32_t amx_database_finalize(AMXDatabase *db);
/* Requires a finite, exactly AMX_DIMENSIONS-long feature array and a non-NULL
 * output pointer. Filter IDs must be nonnegative or AMX_ANY (-1). Invalid
 * arguments return AMX_INVALID before readiness is checked; an unfinalized
 * database returns AMX_NOT_READY, and no match returns AMX_NOT_FOUND. On
 * AMX_OK writes the insertion-order row index; on failure leaves it unchanged. */
AMX_API int32_t amx_database_search(const AMXDatabase *db, int32_t clip, int32_t category,
                            int32_t ball, int32_t action, const float *features,
                            uint32_t count, int32_t *out_index);
/* Copies row metadata and all AMX_DIMENSIONS feature floats without requiring
 * finalization. All output pointers are required and count must be 24. Returns
 * AMX_INVALID for invalid arguments, AMX_OUT_OF_RANGE for a bad index, or
 * AMX_OK. On failure outputs are unchanged. Output buffers must not overlap. */
AMX_API int32_t amx_database_get_row(const AMXDatabase *db, int32_t index,
                             int32_t *clip, int32_t *category, int32_t *ball,
                             int32_t *action, float *time, float *features,
                             uint32_t count);
/* Write the row count even before finalization. Returns AMX_OK or AMX_INVALID;
 * a failed call leaves out_count unchanged. */
AMX_API int32_t amx_database_count(const AMXDatabase *db, int32_t *out_count);
/* Caller synchronizes mutation/destroy with all accesses. Concurrent searches
 * and reads are safe only while the finalized database and lifetime are fixed.
 * No error strings, pointers or callbacks may outlive their associated library. */
#ifdef __cplusplus
}
#endif
#endif
