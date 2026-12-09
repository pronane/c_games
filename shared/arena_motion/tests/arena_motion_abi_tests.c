#include "arena_motion_abi.h"
#include "arena_motion.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    static AMDatabase core;
    AMXDatabase *db = amx_database_create();
    AMRow row = {0}; AMQuery q;
    float f[AMX_DIMENSIONS] = {0}, out[AMX_DIMENSIONS], time;
    int32_t index = 99, clip, category, ball, action, count;
    assert(db && amx_abi_version() == 1 && amx_feature_schema_version() == 1);
    assert(!strcmp(amx_status_string(AMX_NOT_READY), "database not finalized"));
    assert(amx_database_count(db, &count) == AMX_OK && count == 0);
    count = 77;
    assert(amx_database_count(NULL, &count) == AMX_INVALID && count == 77);
    assert(amx_database_count(db, NULL) == AMX_INVALID);
    assert(amx_database_search(db, -2,-1,-1,-1, f, 24, &index) == AMX_INVALID && index == 99);
    assert(amx_database_search(db, -1,-1,-1,-1, f, 24, &index) == AMX_NOT_READY && index == 99);
    assert(amx_database_add(db, 0,0,0,0, 0, f, 23) == AMX_INVALID);
    assert(amx_database_finalize(db) == AMX_INVALID);
    am_init(&core);
    assert(am_add(&core, &row));
    assert(amx_database_add(db, 0,0,0,0, 0, f, 24) == AMX_OK);
    f[9] = 3; row.clip = 1; row.feature[9] = 3;
    assert(am_add(&core, &row));
    assert(amx_database_add(db, 1,0,0,0, 0.25f, f, 24) == AMX_OK);
    /* Reads do not require finalization and add copies the input array. */
    f[9] = 8;
    assert(amx_database_get_row(db,1,&clip,&category,&ball,&action,&time,out,24) == AMX_OK);
    assert(clip == 1 && time == .25f && out[9] == 3.0f);
    assert(am_finalize(&core) && amx_database_finalize(db) == AMX_OK);
    f[9] = 2.8f; am_query_init(&q); memcpy(q.feature, f, sizeof f);
    assert(amx_database_search(db,-1,0,-1,-1, f,24,&index) == AMX_OK);
    assert(index == am_search(&core, &q) && index == 1);
    assert(amx_database_get_row(db,index,&clip,&category,&ball,&action,&time,out,24) == AMX_OK);
    assert(clip == 1 && category == 0 && time == .25f && out[9] == 3.0f);
    clip = category = ball = action = 99; time = 99; out[0] = 99;
    assert(amx_database_get_row(db,2,&clip,&category,&ball,&action,&time,out,24) == AMX_OUT_OF_RANGE);
    assert(clip == 99 && category == 99 && ball == 99 && action == 99 && time == 99 && out[0] == 99);
    assert(amx_database_get_row(db,2,&clip,&category,&ball,&action,&time,out,23) == AMX_INVALID);
    assert(clip == 99 && category == 99 && ball == 99 && action == 99 && time == 99 && out[0] == 99);
    index = 99;
    assert(amx_database_search(db,-1,1,-1,-1,f,24,&index) == AMX_NOT_FOUND && index == 99);
    assert(amx_database_search(db,-2,-1,-1,-1,f,24,&index) == AMX_INVALID && index == 99);
    f[3] = NAN;
    assert(amx_database_search(db,-1,-1,-1,-1,f,24,&index) == AMX_INVALID && index == 99);
    assert(amx_database_add(db,0,0,0,0,0,f,24) == AMX_INVALID);
    f[3] = 0;
    assert(amx_database_add(db,2,0,0,0,0,f,24) == AMX_OK);
    assert(amx_database_search(db,-1,-1,-1,-1,f,24,&index) == AMX_NOT_READY && index == 99);
    amx_database_destroy(db); amx_database_destroy(NULL);
    puts("opaque AME ABI tests passed");
    return 0;
}
