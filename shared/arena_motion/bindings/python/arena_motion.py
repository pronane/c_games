"""Reference ctypes adapter to the C99 Arena Motion core (API v2).

Load only a library built from the matching header and this source revision.
The core owns no database memory: Python owns each Database and its arrays.
"""
from __future__ import annotations

import ctypes as C
from pathlib import Path
import subprocess

DIMENSIONS = 24
MAX_ROWS = 4096
ANY = -1


class Row(C.Structure):
    _fields_ = [(n, C.c_int) for n in ('clip', 'category', 'ball', 'action')] + [
        ('time', C.c_float), ('feature', C.c_float * DIMENSIONS)]


class Query(C.Structure):
    _fields_ = [(n, C.c_int) for n in ('clip', 'category', 'ball', 'action')] + [
        ('feature', C.c_float * DIMENSIONS)]


class _Database(C.Structure):
    _fields_ = [('rows', Row * MAX_ROWS), ('count', C.c_int), ('ready', C.c_int),
                ('scale', C.c_float * DIMENSIONS), ('weight', C.c_float * DIMENSIONS)]


class Stats(C.Structure):
    _fields_ = [('api_version', C.c_uint), ('schema_version', C.c_uint),
                ('count', C.c_int), ('ready', C.c_int),
                ('min_scale', C.c_float), ('max_scale', C.c_float),
                ('memory_bytes', C.c_ulong)]


class ContactMatch(C.Structure):
    _fields_ = [('row', C.c_int), ('entry_s', C.c_float), ('contact_s', C.c_float),
                ('rate', C.c_float)]


def build_library(output: str | Path, cc: str = 'cc') -> Path:
    """Build the current core as a Linux shared object at the caller-provided path."""
    core = Path(__file__).resolve().parents[2]
    output = Path(output).resolve()
    subprocess.run([cc, '-std=c99', '-O2', '-fPIC', '-shared', str(core / 'arena_motion.c'),
                    '-lm', '-o', str(output)], check=True)
    return output


class Engine:
    def __init__(self, library: str | Path):
        self.lib = C.CDLL(str(Path(library).resolve()))
        self._bind('am_init', None, C.POINTER(_Database))
        self._bind('am_add', C.c_int, C.POINTER(_Database), C.POINTER(Row))
        self._bind('am_finalize', C.c_int, C.POINTER(_Database))
        self._bind('am_query_init', None, C.POINTER(Query))
        self._bind('am_search', C.c_int, C.POINTER(_Database), C.POINTER(Query))
        self._bind('am_search_contact_deadline', C.c_int, C.POINTER(_Database),
                   C.POINTER(Query), C.c_float, C.c_float, C.c_float, C.POINTER(ContactMatch))
        self._bind('am_database_stats', C.c_int, C.POINTER(_Database), C.POINTER(Stats))
        self._bind('am_build_features', C.c_int, C.POINTER(C.c_float), C.POINTER(C.c_float),
                   *([C.c_float] * 7))
        self._bind('am_action_time', C.c_int, *([C.c_float] * 6), C.POINTER(C.c_float))
        self._bind('am_smooth', C.c_float, *([C.c_float] * 4))

    def _bind(self, name, result, *args):
        fn = getattr(self.lib, name)
        fn.restype, fn.argtypes = result, list(args)

    def build_features(self, foot, vx, vz, yaw_rate, desired_vx, desired_vz,
                       desired_yaw_rate, time_to_contact):
        if len(foot) != 8:
            raise ValueError('foot must contain 8 values')
        out = (C.c_float * DIMENSIONS)()
        inputs = (C.c_float * 8)(*foot)
        if not self.lib.am_build_features(out, inputs, vx, vz, yaw_rate,
                                          desired_vx, desired_vz, desired_yaw_rate, time_to_contact):
            raise ValueError('invalid feature inputs')
        return list(out)

    def action_time(self, elapsed, deadline, entry, contact, rate_after, clip_end):
        out = C.c_float()
        if not self.lib.am_action_time(elapsed, deadline, entry, contact, rate_after, clip_end, C.byref(out)):
            raise ValueError('invalid action timing inputs')
        return out.value

    def database(self):
        return Database(self)


class Database:
    def __init__(self, engine: Engine):
        self.engine, self._db = engine, _Database()
        engine.lib.am_init(C.byref(self._db))
        stats = self.stats()
        if (stats.api_version, stats.schema_version, stats.memory_bytes) != (2, 1, C.sizeof(_Database)):
            raise RuntimeError('incompatible Arena Motion core ABI')

    def add(self, feature, *, clip=0, category=0, ball=0, action=0, time=0.0):
        if len(feature) != DIMENSIONS:
            raise ValueError('feature must contain 24 values')
        row = Row(clip, category, ball, action, time, (C.c_float * DIMENSIONS)(*feature))
        if not self.engine.lib.am_add(C.byref(self._db), C.byref(row)):
            raise ValueError('row rejected by C core')

    def finalize(self):
        if not self.engine.lib.am_finalize(C.byref(self._db)):
            raise ValueError('database cannot be finalized')

    def search(self, feature, *, clip=ANY, category=ANY, ball=ANY, action=ANY):
        if len(feature) != DIMENSIONS:
            raise ValueError('feature must contain 24 values')
        query = Query()
        self.engine.lib.am_query_init(C.byref(query))
        query.clip, query.category, query.ball, query.action = clip, category, ball, action
        query.feature[:] = feature
        return self.engine.lib.am_search(C.byref(self._db), C.byref(query))

    def select_contact(self, feature, deadline_s, rate_min, rate_max, *,
                       clip=ANY, category=ANY, ball=ANY, action=ANY):
        """Event-synced release selection (#692): best entry pose + playback rate.

        Returns (row, entry_s, contact_s, rate). row == -1 when no row can meet
        the deadline within [rate_min, rate_max] — callers fall back to search()
        and keep the simulation-authoritative release. Raises ValueError on
        invalid input.
        """
        if len(feature) != DIMENSIONS:
            raise ValueError('feature must contain 24 values')
        query = Query()
        self.engine.lib.am_query_init(C.byref(query))
        query.clip, query.category, query.ball, query.action = clip, category, ball, action
        query.feature[:] = feature
        match = ContactMatch()
        if not self.engine.lib.am_search_contact_deadline(
                C.byref(self._db), C.byref(query), deadline_s, rate_min, rate_max,
                C.byref(match)):
            raise ValueError('invalid contact-deadline query')
        return (match.row, match.entry_s, match.contact_s, match.rate)

    def stats(self):
        result = Stats()
        if not self.engine.lib.am_database_stats(C.byref(self._db), C.byref(result)):
            raise ValueError('database stats unavailable')
        return result
