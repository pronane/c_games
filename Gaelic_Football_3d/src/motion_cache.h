#ifndef GAELIC_MOTION_CACHE_H
#define GAELIC_MOTION_CACHE_H
#include "motion_match.h"
#include "action_motion.h"
/* Versioned, bounded gait and action cache. model_path is hashed, not embedded. On failure
 * load clears db; caller must rebuild or disable matching. Not a security format.
 *
 * Container header, little endian, MM_CACHE_HEADER_SIZE bytes:
 *   0  magic "GFMOTION" (8)
 *   8  container version (4)      MM_CACHE_CONTAINER_VERSION
 *  12  caller version (4)         e.g. the raylib version
 *  16  model hash (8)             FNV-1a over the model file
 *  24  gait row count (4)
 *  28  action row count (4)
 *  32  payload hash (8)           FNV-1a over every row, in order
 *  40  AM_CACHE_VERSION (4)       meaning of the rows; a mismatch rejects the cache
 *  44  reserved (4)               zero, and a non-zero value rejects the cache
 * Rows follow the header: 8 + 4*AM_DIMENSIONS bytes each for gait, 20 + 4*MM_DIMS + 4 for actions.
 * v5 added the AM_CACHE_VERSION and reserved words so a cache built by a different core revision
 * is rejected. Earlier containers (v3, v4) are not migrated: they fail the version check and the
 * caller rebuilds, which is the intended behaviour for a derived cache.
 */
#define MM_CACHE_HEADER_SIZE 48
#define MM_CACHE_CONTAINER_VERSION 5u
int mm_cache_save(const char *path, const char *model_path, unsigned raylib_version, const MMDatabase *db, const AMDatabase *actions);
int mm_cache_load(const char *path, const char *model_path, unsigned raylib_version, MMDatabase *db, AMDatabase *actions);
#endif
