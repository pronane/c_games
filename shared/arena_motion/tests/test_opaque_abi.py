#!/usr/bin/env python3
"""Exercise the opaque ABI from Python without mirroring any C struct layout."""
import ctypes as C
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'bindings/python'))
from arena_motion import Engine, build_library

VECTORS = json.loads((ROOT / 'contracts/parity_vectors.json').read_text())

class OpaqueAbi(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        d = Path(cls.tmp.name)
        subprocess.run(['cc', '-std=c99', '-Wall', '-Wextra', '-Werror', '-fPIC', '-shared',
                        str(ROOT / 'arena_motion_abi.c'), str(ROOT / 'arena_motion.c'),
                        '-lm', '-o', str(d / 'abi.so')], check=True)
        cls.lib = C.CDLL(str(d / 'abi.so'))
        cls.engine = Engine(build_library(d / 'core.so'))
        lib = cls.lib
        lib.amx_abi_version.restype = C.c_uint32
        lib.amx_feature_schema_version.restype = C.c_uint32
        lib.amx_database_create.restype = C.c_void_p
        lib.amx_database_create.argtypes = []
        lib.amx_database_destroy.argtypes = [C.c_void_p]
        lib.amx_database_destroy.restype = None
        lib.amx_database_add.argtypes = [C.c_void_p] + [C.c_int32]*4 + [C.c_float, C.POINTER(C.c_float), C.c_uint32]
        lib.amx_database_add.restype = C.c_int32
        lib.amx_database_finalize.argtypes = [C.c_void_p]
        lib.amx_database_finalize.restype = C.c_int32
        lib.amx_database_search.argtypes = [C.c_void_p] + [C.c_int32]*4 + [C.POINTER(C.c_float), C.c_uint32, C.POINTER(C.c_int32)]
        lib.amx_database_search.restype = C.c_int32
        lib.amx_database_get_row.argtypes = [C.c_void_p, C.c_int32] + [C.POINTER(C.c_int32)]*4 + [C.POINTER(C.c_float), C.POINTER(C.c_float), C.c_uint32]
        lib.amx_database_get_row.restype = C.c_int32

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_fixture_query_search_and_row(self):
        lib = self.lib
        self.assertEqual((lib.amx_abi_version(), lib.amx_feature_schema_version()), (1, 1))
        db = lib.amx_database_create()
        self.assertTrue(db)
        self.addCleanup(lib.amx_database_destroy, db)
        row = (C.c_float * 24)()
        self.assertEqual(lib.amx_database_add(db, 0,0,0,0,0,row,24), 0)
        row[9] = VECTORS['search_case']['row1_dim9']
        self.assertEqual(lib.amx_database_add(db, 1,0,0,0,.25,row,24), 0)
        self.assertEqual(lib.amx_database_finalize(db), 0)
        query = (C.c_float * 24)()
        query[9] = VECTORS['search_case']['query_dim9']
        index = C.c_int32(-7)
        self.assertEqual(lib.amx_database_search(db,-1,0,-1,-1,query,24,C.byref(index)), 0)
        self.assertEqual(index.value, VECTORS['search_case']['expected_match_index'])
        ids = [C.c_int32() for _ in range(4)]
        time = C.c_float(); out = (C.c_float * 24)()
        self.assertEqual(lib.amx_database_get_row(db,index.value,*(C.byref(i) for i in ids),
                                                   C.byref(time),out,24), 0)
        self.assertEqual([i.value for i in ids], [1,0,0,0])
        self.assertEqual((time.value, out[9]), (.25, 3.0))
        index.value = -7
        self.assertEqual(lib.amx_database_search(db,-1,1,-1,-1,query,24,C.byref(index)), -3)
        self.assertEqual(index.value, -7)

    def test_feature_vectors_roundtrip(self):
        db = self.lib.amx_database_create()
        self.assertTrue(db)
        self.addCleanup(self.lib.amx_database_destroy, db)
        for idx, case in enumerate(VECTORS['query_cases']):
            values = self.engine.build_features(*(case[k] for k in ('foot','vx','vz','yaw_rate',
                'desired_vx','desired_vz','desired_yaw_rate','time_to_contact')))
            row = (C.c_float * 24)(*values)
            self.assertEqual(self.lib.amx_database_add(db,idx,0,0,0,0,row,24),0)
        self.assertEqual(self.lib.amx_database_finalize(db),0)
        for idx, case in enumerate(VECTORS['query_cases']):
            query = (C.c_float * 24)(*case['expected'])
            found = C.c_int32(-1)
            self.assertEqual(self.lib.amx_database_search(db,-1,-1,-1,-1,query,24,C.byref(found)),0)
            self.assertEqual(found.value,idx)

if __name__ == '__main__':
    unittest.main()
