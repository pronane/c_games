"""Live webcam motion capture for Sprite Forge (#1348).

A USB webcam (or `--source` video as a fake camera) is tracked every frame,
smoothed, calibrated, foot-locked, and fitted onto the shared skeleton. The
recorded take is written as a **candidate** under motion_candidates/. An
explicit `forge.py mocap promote` (or the Studio button) copies it into the
motion library and, if asked, a game pack's prefer list. Nothing is wired
into a game automatically.

Privacy: skeleton motion only. Frames stay in memory. Debug video is off
unless `--debug-video PATH` is given, and that path must sit outside the repo.

Two cameras: `--camera2` plus `--stereo-calib` triangulates after a
checkerboard calibration (`--calibrate-stereo`). Without a calib file the
second camera is ignored and the single-camera path runs.

Honest limit: one RGB camera estimates depth. It is not a mocap suit.
"""
from __future__ import annotations

import json
import os
import sys
import time
from datetime import datetime, timezone

import numpy as np

from . import live_solve as LS
from . import mocap as MC
from .one_euro import OneEuroVec

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CANDIDATES = os.path.join(HERE, "motion_candidates")
IMAGE_EXT = {".png", ".jpg", ".jpeg", ".webp", ".bmp", ".gif", ".tif", ".tiff"}
VIDEO_EXT = {".mp4", ".mov", ".webm", ".mkv", ".avi", ".m4v"}

# Distinct BGR colours for the synthetic marker tracker (CI fake camera).
MARKER_JOINTS = [
    MC.NOSE, MC.SH_L, MC.SH_R, MC.EL_L, MC.EL_R, MC.WR_L, MC.WR_R,
    MC.HIP_L, MC.HIP_R, MC.KN_L, MC.KN_R, MC.AN_L, MC.AN_R,
    MC.HEEL_L, MC.HEEL_R, MC.TOE_L, MC.TOE_R,
]
MARKER_BGR = {
    MC.NOSE: (0, 255, 255),
    MC.SH_L: (0, 0, 255), MC.SH_R: (255, 0, 0),
    MC.EL_L: (0, 128, 255), MC.EL_R: (255, 128, 0),
    MC.WR_L: (0, 255, 0), MC.WR_R: (255, 0, 255),
    MC.HIP_L: (0, 64, 255), MC.HIP_R: (255, 64, 0),
    MC.KN_L: (0, 255, 128), MC.KN_R: (128, 0, 255),
    MC.AN_L: (128, 255, 0), MC.AN_R: (255, 0, 128),
    MC.HEEL_L: (64, 255, 64), MC.HEEL_R: (64, 64, 255),
    MC.TOE_L: (200, 255, 80), MC.TOE_R: (80, 80, 255),
}


def candidates_dir(path=None):
    return os.path.abspath(path or os.environ.get("SFS_CANDIDATES") or CANDIDATES)


def repo_root():
    return os.path.abspath(os.path.join(HERE, ".."))


def _inside_repo(path):
    root = repo_root()
    p = os.path.abspath(path)
    try:
        return os.path.commonpath([root, p]) == root
    except ValueError:
        return False


def list_cameras(max_n=6):
    """Probe camera indices. Returns [(index, label), ...]. No frames are saved."""
    import cv2
    found = []
    backend = cv2.CAP_DSHOW if sys.platform.startswith("win") else cv2.CAP_ANY
    for i in range(max_n):
        cap = cv2.VideoCapture(i, backend)
        ok = cap.isOpened()
        if ok:
            w = int(cap.get(cv2.CAP_PROP_FRAME_WIDTH) or 0)
            h = int(cap.get(cv2.CAP_PROP_FRAME_HEIGHT) or 0)
            found.append((i, "camera %d (%dx%d)" % (i, w, h)))
        cap.release()
    return found


class FrameSource:
    """Webcam or video file. Yields BGR frames. Never writes them."""

    def __init__(self, camera=0, source=None, width=1280, height=720, fps=30, camera2=None):
        import cv2
        self.cv2 = cv2
        self.source = source
        self.fps_req = float(fps or 30)
        self.camera2 = camera2
        backend = cv2.CAP_DSHOW if (sys.platform.startswith("win") and source is None) else cv2.CAP_ANY
        if source:
            if not os.path.isfile(source):
                raise FileNotFoundError("fake-camera source not found: %s" % source)
            self.cap = cv2.VideoCapture(source)
            self.kind = "file"
        else:
            self.cap = cv2.VideoCapture(int(camera), backend)
            self.kind = "camera"
            if width:
                self.cap.set(cv2.CAP_PROP_FRAME_WIDTH, int(width))
            if height:
                self.cap.set(cv2.CAP_PROP_FRAME_HEIGHT, int(height))
            if fps:
                self.cap.set(cv2.CAP_PROP_FPS, float(fps))
        if not self.cap.isOpened():
            raise RuntimeError("could not open %s" % (source or ("camera %s" % camera)))
        self.cap2 = None
        if camera2 is not None and source is None:
            self.cap2 = cv2.VideoCapture(int(camera2), backend)
            if not self.cap2.isOpened():
                self.cap2.release()
                self.cap2 = None
        self.fps = float(self.cap.get(cv2.CAP_PROP_FPS) or self.fps_req) or self.fps_req
        self.width = int(self.cap.get(cv2.CAP_PROP_FRAME_WIDTH) or width or 0)
        self.height = int(self.cap.get(cv2.CAP_PROP_FRAME_HEIGHT) or height or 0)

    def read(self):
        ok, frame = self.cap.read()
        if not ok:
            return None, None
        frame2 = None
        if self.cap2 is not None:
            ok2, frame2 = self.cap2.read()
            if not ok2:
                frame2 = None
        return frame, frame2

    def close(self):
        self.cap.release()
        if self.cap2 is not None:
            self.cap2.release()


class MarkerTracker:
    """Find the coloured joint dots of a synthetic fake-camera clip."""

    def __init__(self):
        self.kind = "markers"

    def detect(self, bgr, t_ms=0):
        import cv2
        h, w = bgr.shape[:2]
        P = np.full((33, 3), np.nan)
        img = np.zeros((33, 3))
        conf = np.zeros(33)
        for j, bgr_c in MARKER_BGR.items():
            lo = np.array([max(0, c - 12) for c in bgr_c], np.uint8)
            hi = np.array([min(255, c + 12) for c in bgr_c], np.uint8)
            mask = cv2.inRange(bgr, lo, hi)
            if int(mask.sum()) < 20 * 255:
                continue
            m = cv2.moments(mask)
            if m["m00"] < 1:
                continue
            x, y = m["m10"] / m["m00"], m["m01"] / m["m00"]
            img[j] = (x, y, 1.0)
            conf[j] = 1.0
            # lift: x right, y up, z from a weak perspective guess (single camera)
            P[j] = ((x - w * 0.5) / max(h, 1) * 1.8, (h * 0.92 - y) / max(h, 1) * 1.8, 0.0)
        if np.isnan(P[MC.HIP_L, 0]) or np.isnan(P[MC.HIP_R, 0]):
            return None
        # hip-centre the world pose, keep metres roughly human
        mid = 0.5 * (P[MC.HIP_L] + P[MC.HIP_R])
        P = P - mid
        P[:, 1] += 0.95
        return {"world": P, "img": img, "conf": conf, "hands": None, "face": None}


class MediaPipeTracker:
    """Pose (+ optional hands / face) via the Tasks API, VIDEO mode."""

    def __init__(self, model="full", hands=True, face=False):
        import mediapipe as mp
        from mediapipe.tasks import python as mpt
        from mediapipe.tasks.python import vision
        path = MC.find_model(model)
        if path is None:
            raise RuntimeError("pose model missing - run python tools/setup_pose.py")
        self.mp = mp
        opts = vision.PoseLandmarkerOptions(
            base_options=mpt.BaseOptions(model_asset_path=path),
            running_mode=vision.RunningMode.VIDEO, num_poses=1,
            min_pose_detection_confidence=0.4, min_tracking_confidence=0.4)
        self.pose = vision.PoseLandmarker.create_from_options(opts)
        self.hands = None
        self.face = None
        self.want_hands = hands
        self.want_face = face
        models = os.path.join(HERE, "models")
        if hands:
            hp = os.path.join(models, "hand_landmarker.task")
            if os.path.isfile(hp):
                hopts = vision.HandLandmarkerOptions(
                    base_options=mpt.BaseOptions(model_asset_path=hp),
                    running_mode=vision.RunningMode.VIDEO, num_hands=2)
                self.hands = vision.HandLandmarker.create_from_options(hopts)
        if face:
            fp = os.path.join(models, "face_landmarker.task")
            if os.path.isfile(fp):
                fopts = vision.FaceLandmarkerOptions(
                    base_options=mpt.BaseOptions(model_asset_path=fp),
                    running_mode=vision.RunningMode.VIDEO, num_faces=1)
                self.face = vision.FaceLandmarker.create_from_options(fopts)
        self.kind = "mediapipe"
        self._last_ms = -1

    def detect(self, bgr, t_ms=0):
        rgb = bgr[:, :, ::-1].copy()
        img = self.mp.Image(image_format=self.mp.ImageFormat.SRGB, data=np.ascontiguousarray(rgb))
        ts = int(t_ms)
        if ts <= self._last_ms:
            ts = self._last_ms + 1
        self._last_ms = ts
        r = self.pose.detect_for_video(img, ts)
        if not r.pose_landmarks:
            return None
        h, w = bgr.shape[:2]
        lm = r.pose_landmarks[0]
        wl = r.pose_world_landmarks[0]
        world = LS.mp_world_to_rig([[p.x, p.y, p.z] for p in wl])
        pix = np.array([[p.x * w, p.y * h, float(p.visibility)] for p in lm], float)
        conf = pix[:, 2].copy()
        hands = face = None
        if self.hands is not None:
            try:
                hr = self.hands.detect_for_video(img, ts)
                hands = hr
            except Exception:
                hands = None
        if self.face is not None:
            try:
                face = self.face.detect_for_video(img, ts)
            except Exception:
                face = None
        return {"world": world, "img": pix, "conf": conf, "hands": hands, "face": face}

    def close(self):
        for x in (self.pose, self.hands, self.face):
            if x is not None:
                try:
                    x.close()
                except Exception:
                    pass


def make_tracker(kind="auto", model="full", hands=True, face=False):
    kind = (kind or "auto").lower()
    if kind == "markers":
        return MarkerTracker()
    if kind == "mediapipe":
        return MediaPipeTracker(model, hands, face)
    # auto: MediaPipe when importable, else markers (synthetic CI clips)
    try:
        import mediapipe  # noqa: F401
        if MC.find_model(model):
            return MediaPipeTracker(model, hands, face)
    except Exception:
        pass
    return MarkerTracker()


def _fast_pose(P):
    """Landmarks (rig axes) -> shared-skeleton pose for the live preview.

    Uses the analytic solver so the preview stays real-time. The recorded clip
    is fitted afterwards with the offline mocap IK (jointtrack / mocap.analyse).
    """
    P = LS.fill_slots(P)
    need = [MC.SH_L, MC.SH_R, MC.EL_L, MC.EL_R, MC.WR_L, MC.WR_R,
            MC.HIP_L, MC.HIP_R, MC.KN_L, MC.KN_R, MC.AN_L, MC.AN_R]
    if np.isnan(P[need, 0]).any():
        return None, 0.0
    pose = LS.analytic_pose(P)
    try:
        T = MC.targets(P)
        # angle error against a zero pose is not meaningful; report 0 for the live HUD
        err = 0.0
        _ = T
    except Exception:
        err = 0.0
    return pose, err


def preview_points(pose):
    from . import rig
    st = rig.evaluate(pose)
    names = ["hips", "chest", "head", "hand_L", "hand_R", "foot_L", "foot_R",
             "upperarm_L", "upperarm_R", "thigh_L", "thigh_R", "shin_L", "shin_R"]
    return {n: np.asarray(st.world[n])[:3, 3] for n in names if n in st.world}


class LiveSession:
    """One live (or fake-camera) take. Frames are processed and dropped."""

    def __init__(self, tracker, fps=30.0, mirror=False, hands=True, face=False,
                 stereo_calib=None, rig_name="mannequin"):
        self.tracker = tracker
        self.fps = float(fps or 30.0)
        self.mirror = bool(mirror)
        self.hands = hands
        self.face = face
        self.stereo_calib = stereo_calib
        self.rig_name = rig_name or "mannequin"
        self.filter = OneEuroVec(33 * 3, freq=self.fps, mincutoff=1.2, beta=0.05)
        self.raw_filter_off = []          # unfiltered world poses (for metrics)
        self.filt_poses = []
        self.calib = LS.Calibration()
        self.feet = LS.FootLocker()
        self.prev = None
        self.recording = False
        self.recorded = []                # solved landmark frames while recording
        self.recorded_raw = []
        self.n = 0
        self.hits = 0
        self.lat_ms = []
        self.t0 = time.time()
        self.loop_s = 0.0
        self.last_pose = None
        self.last_preview = None
        self.last_info = {}
        self.calibrating = False
        self.calib_left = 0

    def start_calibrate(self, n=20):
        self.calibrating = True
        self.calib_left = int(n)
        self.calib = LS.Calibration()

    def start_record(self):
        self.recording = True
        self.recorded = []
        self.recorded_raw = []

    def stop_record(self):
        self.recording = False

    def process(self, bgr, bgr2=None, t=None):
        t_in = time.time()
        t = self.n / self.fps if t is None else t
        t_ms = int(round(t * 1000.0))
        det = self.tracker.detect(bgr, t_ms)
        self.n += 1
        if det is None:
            self.last_info = {"ok": False, "held": [], "contact": {}}
            return None
        self.hits += 1
        P = np.asarray(det["world"], float)
        conf = np.asarray(det["conf"], float)
        img = det.get("img")
        if self.mirror:
            P, conf, img = LS.mirror_pose(P, conf, img)
            if img is not None and bgr is not None:
                # pixel x already matches the unflipped frame; swap is enough for labels
                pass
        if bgr2 is not None and self.stereo_calib:
            P = self._stereo(det, bgr2, P)
        raw = P.copy()
        # filter finite joints only
        flat = np.nan_to_num(P, nan=0.0).reshape(-1)
        sm = self.filter(flat, t=t, freq=self.fps).reshape(33, 3)
        sm[np.isnan(P[:, 0])] = np.nan
        P = sm
        size = (bgr.shape[1], bgr.shape[0]) if bgr is not None else None
        P, held = LS.hold_missing(P, conf, self.prev, img=img, size=size)
        if self.calibrating:
            self.calib.observe(P)
            self.calib_left -= 1
            if self.calib_left <= 0:
                self.calibrating = False
        P = LS.lock_bones(P, self.calib)
        P = LS.apply_ground(P, self.calib)
        dt = 1.0 / max(self.fps, 1e-3)
        P, contact = self.feet.apply(P, dt, ground_y=0.0)
        P = LS.fill_slots(P)
        P = self._fill_nans(P)
        pose, err = None, 0.0
        try:
            if not np.isnan(P[MC.HIP_L, 0]):
                # root in place for the IK, keep a copy of world for metrics
                mid = 0.5 * (P[MC.HIP_L] + P[MC.HIP_R])
                Pr = P - mid
                Pr[:, 1] += mid[1]
                pose, err = _fast_pose(Pr)
        except Exception:
            pose, err = None, 0.0
        self.prev = P.copy()
        self.raw_filter_off.append(raw)
        self.filt_poses.append(P.copy())
        if self.recording:
            self.recorded.append(P.copy())
            self.recorded_raw.append(raw)
        lat = (time.time() - t_in) * 1000.0
        self.lat_ms.append(lat)
        self.loop_s += lat / 1000.0
        self.last_pose = pose
        self.last_preview = preview_points(pose) if pose else None
        self.last_info = {"ok": True, "held": held, "contact": contact, "err_deg": err,
                          "latency_ms": lat, "calib": self.calib.as_dict()}
        return self.last_info

    def _fill_nans(self, P):
        """Any slot still missing borrows the last good pose, then a neighbour. Never leave NaN in a recorded frame."""
        out = P.copy()
        if self.prev is not None:
            miss = np.isnan(out[:, 0])
            prev_ok = ~np.isnan(self.prev[:, 0])
            take = miss & prev_ok
            out[take] = self.prev[take]
        out = LS.fill_slots(out)
        if np.isnan(out[:, 0]).any():
            # last resort: hip centre or origin-height stand-in so the offline fitter can interpolate
            mid = out[MC.HIP_L] if not np.isnan(out[MC.HIP_L, 0]) else np.array([0.0, 0.95, 0.0])
            for i in range(33):
                if np.isnan(out[i, 0]):
                    out[i] = mid
        return out

    def _stereo(self, det, bgr2, P):
        """Triangulate when a second view and a calib file are both present."""
        try:
            det2 = self.tracker.detect(bgr2, int(self.n * 1000.0 / self.fps))
            if det2 is None:
                return P
            cal = self.stereo_calib
            P0 = np.asarray(cal["P0"], float)
            P1 = np.asarray(cal["P1"], float)
            img0 = np.asarray(det["img"], float)[:, :2]
            img1 = np.asarray(det2["img"], float)[:, :2]
            X = LS.triangulate_dlt(img0, img1, P0, P1)
            # calib is in camera-0 metres, Y down; convert to rig
            rig = np.stack([X[:, 0], -X[:, 1], -X[:, 2]], axis=1)
            good = np.isfinite(rig).all(axis=1)
            out = P.copy()
            out[good] = rig[good]
            return out
        except Exception:
            return P

    def metrics(self):
        raw = self.raw_filter_off
        filt = self.filt_poses
        elapsed = max(1e-6, self.loop_s or (time.time() - self.t0))
        def pack(frames):
            if len(frames) < 3:
                return {"bone_var": 0.0, "bone_rms_cm": 0.0, "jitter": 0.0, "foot_slide_cm": 0.0}
            var, rms = LS.bone_length_variance(frames)
            jit = LS.jitter(frames) * (self.fps ** 2)
            slide = LS.foot_slide_cm(frames, ground_y=0.0)
            return {"bone_var": var, "bone_rms_cm": rms, "jitter": jit, "foot_slide_cm": slide}
        before, after = pack(raw), pack(filt)
        lat = self.lat_ms
        return {
            "frames": self.n, "tracked": self.hits,
            "tracking_fps": round(self.hits / elapsed, 2),
            "latency_ms_mean": round(float(np.mean(lat)), 2) if lat else 0.0,
            "latency_ms_p95": round(float(np.percentile(lat, 95)), 2) if lat else 0.0,
            "before": before, "after": after,
            "tracker": getattr(self.tracker, "kind", "?"),
            "calib": self.calib.as_dict(),
        }


def _keys_from_landmarks(frames, fps, loop=False):
    from . import jointtrack as JT
    from . import motionlib as ML
    P = np.array(frames, float)
    # per-joint gap fill so a brief miss does not poison Savitzky-Golay
    N = len(P)
    t = np.arange(N)
    for j in range(P.shape[1]):
        for c in range(3):
            col = P[:, j, c]
            ok = np.isfinite(col)
            if ok.sum() >= 2:
                P[:, j, c] = np.interp(t, t[ok], col[ok])
            elif ok.sum() == 1:
                P[:, j, c] = col[ok][0]
            else:
                P[:, j, c] = 0.0
    keys, rep = JT.fit_landmarks(P, fps=fps)
    keys, clean = ML.clean_keys(keys, loop=loop)
    return keys, rep, clean


def _pose_only(rec):
    """Reject a candidate that still carries landmark arrays, a video path, or pixels."""
    def walk(o):
        if isinstance(o, dict):
            for k, v in o.items():
                if k in ("img", "world", "video", "image", "pixels"):
                    return False
                if k == "frames" and isinstance(v, (list, tuple, dict)):
                    return False
                if not walk(v):
                    return False
            return True
        if isinstance(o, (list, tuple)):
            return all(walk(x) for x in o)
        return True
    return walk(rec)


def _gate(rec):
    sys.path.insert(0, os.path.join(HERE, "tools"))
    import check_motion as CM
    res = CM.check_clip(rec, rec.get("name"))
    fails = [x for x in res if x[1] is False]
    return res, fails


def save_candidate(name, keys, loop, fps, metrics, gate_res, fails, root=None, licence=None):
    """Write skeleton JSON + candidate metadata. No images."""
    from .moves import slug
    from .library import blank_licence
    name = slug(name) or "live_take"
    dest = os.path.join(candidates_dir(root), name)
    os.makedirs(dest, exist_ok=True)
    dur = max(0.25, (len(keys) - 1) / max(fps, 1e-3))
    rec = {
        "name": name, "category": "Mocap", "desc": "live webcam capture — skeleton only",
        "loop": bool(loop), "source": "live-mocap", "origin": "record",
        "licence": licence or dict(blank_licence(), author="live capture", redistribution="no",
                                   notes="Skeleton motion from a private live capture. Video and frames were not kept."),
        "duration": round(dur, 4),
        "keys": [[round(float(t), 5), {k: (list(v) if isinstance(v, tuple) else v) for k, v in p.items()}]
                 for t, p in keys],
        "live": {"fps": fps, "metrics": metrics, "stored": "skeleton"},
    }
    if not _pose_only(rec):
        raise RuntimeError("refusing to store a candidate that still contains landmarks or video")
    rec_path = os.path.join(dest, name + ".json")
    with open(rec_path, "w", encoding="utf-8") as f:
        json.dump(rec, f, indent=1)
    meta = {
        "name": name, "status": "candidate", "not_for_game": True,
        "created": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "quality_gate": "fail" if fails else "pass",
        "gate": [{"check": a, "ok": b, "detail": c} for a, b, c in gate_res],
        "metrics": metrics,
        "privacy": "skeleton only; no webcam video or images stored",
        "promote": "forge.py mocap promote %s --pack PACK --move MOVE" % name,
    }
    with open(os.path.join(dest, "_candidate.json"), "w", encoding="utf-8") as f:
        json.dump(meta, f, indent=1)
    with open(os.path.join(dest, "README.md"), "w", encoding="utf-8") as f:
        f.write("# Candidate `%s`\n\nStatus: candidate, not for a game until promote.\n\n"
                "Quality gate: %s\n\nPromote: `python3 forge.py mocap promote %s --pack soccer --move idle`\n"
                % (name, meta["quality_gate"], name))
    # privacy sweep of the candidate folder
    for fn in os.listdir(dest):
        ext = os.path.splitext(fn)[1].lower()
        if ext in IMAGE_EXT or ext in VIDEO_EXT:
            os.remove(os.path.join(dest, fn))
            raise RuntimeError("privacy: refused to keep %s in a candidate folder" % fn)
    return dest, rec, meta


def finish_recording(session, name, loop=False, candidates=None, log=print):
    if len(session.recorded) < 8:
        raise RuntimeError("recording too short (%d frames) — need about 1 second" % len(session.recorded))
    keys, rep, clean = _keys_from_landmarks(session.recorded, session.fps, loop=loop)
    metrics = session.metrics()
    metrics["fit"] = {k: rep[k] for k in ("frames", "mean_bone_err_deg", "heading_deg") if k in rep}
    metrics["cleanup"] = clean
    from .moves import slug
    rec_tmp = {
        "name": slug(name) or "live_take", "keys": keys, "loop": loop,
        "duration": max(0.25, (len(keys) - 1) / max(session.fps, 1e-3)),
    }
    gate_res, fails = _gate(rec_tmp)
    dest, rec, meta = save_candidate(name, keys, loop, session.fps, metrics, gate_res, fails, root=candidates)
    log("candidate %s -> %s  gate %s  (%d keys)" % (rec["name"], dest, meta["quality_gate"], len(keys)))
    if fails:
        for a, b, c in fails:
            log("  FAIL %s: %s" % (a, c))
    return dest, rec, meta


def promote(name, pack=None, move=None, library=None, candidates=None, pack_path=None, log=print):
    """Copy a candidate into the motion library. Optionally add it to a pack prefer list.

    Never called automatically after a recording.
    """
    from .moves import slug
    from . import motionlib as ML
    name = slug(name)
    dest = os.path.join(candidates_dir(candidates), name)
    rec_path = os.path.join(dest, name + ".json")
    meta_path = os.path.join(dest, "_candidate.json")
    if not os.path.isfile(rec_path):
        raise FileNotFoundError("no candidate '%s' in %s" % (name, candidates_dir(candidates)))
    rec = json.load(open(rec_path, encoding="utf-8"))
    meta = json.load(open(meta_path, encoding="utf-8")) if os.path.isfile(meta_path) else {}
    if meta.get("quality_gate") == "fail":
        raise RuntimeError("candidate '%s' failed the motion quality gate — not promoted" % name)
    _, fails = _gate(rec)
    if fails:
        raise RuntimeError("candidate '%s' failed the motion quality gate — not promoted" % name)
    lib = ML.open_library(library)
    rec = dict(rec)
    rec["origin"] = "record"
    rec["source"] = "live-mocap-promoted"
    out = lib.save(rec)
    log("promoted %s -> %s" % (name, out))
    pack_written = None
    if pack or pack_path:
        from . import gamepack as GP
        path = pack_path or GP.path_of(pack)
        data = json.load(open(path, encoding="utf-8"))
        target = slug(move or name)
        hit = False
        for m in data.get("moves") or []:
            if slug(m.get("name")) == target:
                pref = list(m.get("prefer") or [])
                if name not in pref:
                    pref.insert(0, name)
                m["prefer"] = pref
                hit = True
                break
        if not hit:
            raise KeyError("pack %s has no move '%s'" % (path, target))
        with open(path, "w", encoding="utf-8") as f:
            json.dump(data, f, indent=1)
            f.write("\n")
        pack_written = path
        log("pack %s move %s now prefers %s" % (path, target, name))
    meta["status"] = "promoted"
    meta["not_for_game"] = False
    meta["promoted_to"] = out
    if pack_written:
        meta["pack"] = pack_written
    with open(meta_path, "w", encoding="utf-8") as f:
        json.dump(meta, f, indent=1)
    return out, pack_written


def write_synth_clip(path, fps=30, seconds=2.4, size=(640, 480)):
    """Write a synthetic marker video (T-pose, then a small arm wave). Temp/CI only."""
    import cv2
    from . import rig
    from .motions import LIB
    w, h = size
    n = int(round(fps * seconds))
    os.makedirs(os.path.dirname(os.path.abspath(path)) or ".", exist_ok=True)
    fourcc = cv2.VideoWriter_fourcc(*"mp4v")
    wr = cv2.VideoWriter(path, fourcc, fps, (w, h))
    if not wr.isOpened():
        raise RuntimeError("could not write synthetic clip %s" % path)
    idle = LIB.get("idle") or LIB.get("wave")
    t_pose_n = int(fps * 0.6)
    for i in range(n):
        canvas = np.zeros((h, w, 3), np.uint8)
        t = i / max(1, n - 1)
        if i < t_pose_n:
            pose = {"arm_L": (0, 80, 0), "arm_R": (0, 80, 0), "elbow_L": 5, "elbow_R": 5, "flat": 1.0}
        elif idle is not None:
            pose = dict(idle.sample(t)[0])
            pose["flat"] = 1.0
        else:
            pose = {"flat": 1.0}
        st = rig.evaluate(pose)
        Wd = st.world
        # map mannequin joints onto MediaPipe slots
        mp = {
            MC.NOSE: "head", MC.SH_L: "upperarm_L", MC.SH_R: "upperarm_R",
            MC.EL_L: "forearm_L", MC.EL_R: "forearm_R", MC.WR_L: "hand_L", MC.WR_R: "hand_R",
            MC.HIP_L: "thigh_L", MC.HIP_R: "thigh_R", MC.KN_L: "shin_L", MC.KN_R: "shin_R",
            MC.AN_L: "foot_L", MC.AN_R: "foot_R",
        }
        scale = h * 0.42
        for slot, jn in mp.items():
            p = np.asarray(Wd[jn])[:3, 3]
            x = int(w * 0.5 + scale * p[0])
            y = int(h * 0.90 - scale * p[1])
            cv2.circle(canvas, (x, y), 7, MARKER_BGR[slot], -1)
        # heels / toes slightly offset from ankles
        for an, he, to, side in ((MC.AN_L, MC.HEEL_L, MC.TOE_L, "foot_L"),
                                 (MC.AN_R, MC.HEEL_R, MC.TOE_R, "foot_R")):
            p = np.asarray(Wd[side])[:3, 3]
            x = int(w * 0.5 + scale * p[0])
            y = int(h * 0.90 - scale * p[1])
            cv2.circle(canvas, (x - 4, y + 4), 5, MARKER_BGR[he], -1)
            cv2.circle(canvas, (x + 8, y + 2), 5, MARKER_BGR[to], -1)
        wr.write(canvas)
    wr.release()
    return path


def _draw_preview(bgr, session, info):
    import cv2
    vis = bgr.copy()
    if session.mirror:
        vis = cv2.flip(vis, 1)
    h, w = vis.shape[:2]
    # 3D rig on the right half
    pts = session.last_preview or {}
    bones = [("hips", "chest"), ("chest", "head"), ("chest", "upperarm_L"), ("chest", "upperarm_R"),
             ("upperarm_L", "hand_L"), ("upperarm_R", "hand_R"), ("hips", "thigh_L"), ("hips", "thigh_R"),
             ("thigh_L", "shin_L"), ("thigh_R", "shin_R"), ("shin_L", "foot_L"), ("shin_R", "foot_R")]
    def proj(p):
        return int(w * 0.78 + 90 * p[0]), int(h * 0.85 - 90 * p[1])
    for a, b in bones:
        if a in pts and b in pts:
            cv2.line(vis, proj(pts[a]), proj(pts[b]), (0, 220, 255), 2)
    status = "REC" if session.recording else ("CAL" if session.calibrating else "LIVE")
    cv2.putText(vis, "%s  %s  q=quit  c=calibrate  r=record  m=mirror" % (status, session.rig_name),
                (12, 24), cv2.FONT_HERSHEY_SIMPLEX, 0.55, (240, 240, 240), 1, cv2.LINE_AA)
    if info and info.get("ok"):
        cv2.putText(vis, "lat %.0f ms  held %d" % (info.get("latency_ms") or 0, len(info.get("held") or [])),
                    (12, 46), cv2.FONT_HERSHEY_SIMPLEX, 0.5, (200, 200, 200), 1, cv2.LINE_AA)
    return vis


def run_live(camera=0, source=None, width=1280, height=720, fps=30, rig="mannequin",
             clip="live_take", model="full", hands=True, face=False, mirror=False,
             tracker="auto", headless=False, record_all=False, calibrate_frames=0,
             max_frames=0, candidates=None, debug_video=None, camera2=None,
             stereo_calib=None, loop=False, log=print):
    """Run the live loop. Returns (metrics, candidate_dir or None)."""
    if debug_video:
        if _inside_repo(debug_video):
            raise RuntimeError("debug video must be written outside the repository")
        os.makedirs(os.path.dirname(os.path.abspath(debug_video)) or ".", exist_ok=True)
    src = FrameSource(camera=camera, source=source, width=width, height=height, fps=fps, camera2=camera2)
    tr = make_tracker(tracker if source is None or tracker != "auto" else tracker, model, hands, face)
    if source and tracker == "auto":
        # a marker clip is the CI fake camera; a real video still prefers MediaPipe when present
        tr = make_tracker(tracker, model, hands, face)
    cal = None
    if stereo_calib:
        cal = json.load(open(stereo_calib, encoding="utf-8"))
    elif camera2 is not None:
        log("two-camera hook: pass --stereo-calib FILE after checkerboard calibration; using camera %s only" % camera)
    sess = LiveSession(tr, fps=src.fps or fps, mirror=mirror, hands=hands, face=face,
                       stereo_calib=cal, rig_name=rig)
    if calibrate_frames:
        sess.start_calibrate(calibrate_frames)
    if record_all:
        sess.start_record()
    writer = None
    if debug_video:
        import cv2
        fourcc = cv2.VideoWriter_fourcc(*"mp4v")
        writer = cv2.VideoWriter(debug_video, fourcc, src.fps or fps, (src.width or width, src.height or height))
    log("live mocap: %s  tracker %s  rig %s  clip %s  (skeleton only, no frames saved)"
        % (source or ("camera %s" % camera), getattr(tr, "kind", "?"), rig, clip))
    cand = None
    try:
        while True:
            frame, frame2 = src.read()
            if frame is None:
                break
            info = sess.process(frame, frame2)
            if writer is not None:
                writer.write(frame)
            if not headless:
                import cv2
                vis = _draw_preview(frame, sess, info)
                cv2.imshow("Sprite Forge live mocap", vis)
                key = cv2.waitKey(1) & 0xFF
                if key in (ord("q"), 27):
                    break
                if key == ord("c"):
                    sess.start_calibrate(20)
                    log("calibrating: hold a T-pose or A-pose")
                if key == ord("r"):
                    if sess.recording:
                        sess.stop_record()
                        log("recording stopped (%d frames)" % len(sess.recorded))
                    else:
                        sess.start_record()
                        log("recording")
                if key == ord("m"):
                    sess.mirror = not sess.mirror
                    log("mirror %s" % ("on" if sess.mirror else "off"))
            if max_frames and sess.n >= max_frames:
                break
        if sess.recording and sess.recorded:
            sess.stop_record()
            cand, rec, meta = finish_recording(sess, clip, loop=loop, candidates=candidates, log=log)
    finally:
        src.close()
        if writer is not None:
            writer.release()
        if hasattr(tr, "close"):
            tr.close()
        if not headless:
            try:
                import cv2
                cv2.destroyAllWindows()
            except Exception:
                pass
    metrics = sess.metrics()
    log("metrics: track %.1f fps  latency mean %.1f ms p95 %.1f ms" % (
        metrics["tracking_fps"], metrics["latency_ms_mean"], metrics["latency_ms_p95"]))
    b, a = metrics["before"], metrics["after"]
    log("  before filter: foot slide %.2f cm  bone RMS %.2f cm  jitter %.2f" % (
        b["foot_slide_cm"], b["bone_rms_cm"], b["jitter"]))
    log("  after filter:  foot slide %.2f cm  bone RMS %.2f cm  jitter %.2f" % (
        a["foot_slide_cm"], a["bone_rms_cm"], a["jitter"]))
    return metrics, cand


def calibrate_stereo(camera, camera2, out_path, board=(9, 6), frames=12, log=print):
    """Checkerboard stereo calibration. Writes a JSON calib outside the repo if asked."""
    import cv2
    if _inside_repo(out_path):
        raise RuntimeError("stereo calib must be written outside the repository")
    src = FrameSource(camera=camera, camera2=camera2, width=1280, height=720, fps=15)
    objp = np.zeros((board[0] * board[1], 3), np.float32)
    objp[:, :2] = np.mgrid[0:board[0], 0:board[1]].T.reshape(-1, 2)
    obj, im0, im1 = [], [], []
    log("stereo: show a %dx%d checkerboard to both cameras" % board)
    got = 0
    try:
        while got < frames:
            f0, f1 = src.read()
            if f0 is None or f1 is None:
                break
            g0 = cv2.cvtColor(f0, cv2.COLOR_BGR2GRAY)
            g1 = cv2.cvtColor(f1, cv2.COLOR_BGR2GRAY)
            ok0, c0 = cv2.findChessboardCorners(g0, board)
            ok1, c1 = cv2.findChessboardCorners(g1, board)
            if ok0 and ok1:
                obj.append(objp)
                im0.append(c0)
                im1.append(c1)
                got += 1
                log("  board %d/%d" % (got, frames))
    finally:
        src.close()
    if got < 4:
        raise RuntimeError("stereo calibration needs the board in both views (got %d)" % got)
    rms0, K0, d0, _, _ = cv2.calibrateCamera(obj, im0, g0.shape[::-1], None, None)
    rms1, K1, d1, _, _ = cv2.calibrateCamera(obj, im1, g1.shape[::-1], None, None)
    rms, K0, d0, K1, d1, R, T, _, _ = cv2.stereoCalibrate(
        obj, im0, im1, K0, d0, K1, d1, g0.shape[::-1], flags=cv2.CALIB_FIX_INTRINSIC)
    R0, R1, P0, P1, _, _, _ = cv2.stereoRectify(K0, d0, K1, d1, g0.shape[::-1], R, T)
    os.makedirs(os.path.dirname(os.path.abspath(out_path)) or ".", exist_ok=True)
    json.dump({"P0": P0.tolist(), "P1": P1.tolist(), "rms": float(rms),
               "note": "two-camera hook for live mocap; frames were not stored"},
              open(out_path, "w"), indent=1)
    log("stereo calib rms %.3f -> %s" % (rms, out_path))
    return out_path


LIVE_HELP = """forge.py mocap live  -  webcam (or --source video) -> live rig -> candidate clip.

  --camera N           webcam index (default 0; DirectShow on Windows)
  --camera2 N          optional second camera (needs --stereo-calib)
  --width --height --fps
  --rig NAME           mannequin | fighter | a library rig or .glb
  --clip NAME          candidate name
  --source FILE        fake camera: a video file through the same live loop (CI)
  --tracker auto|mediapipe|markers
  --mirror             swap left/right
  --hands / --no-hands --face
  --headless           no preview window (CI)
  --record-all         record the whole fake-camera clip
  --calibrate-frames N use the first N frames as T/A-pose calibration
  --candidates DIR     where candidates are written (default motion_candidates/)
  --debug-video PATH   OFF by default; PATH must be outside the repo
  --calibrate-stereo --stereo-calib FILE

Keys in the preview: c calibrate, r record/stop, m mirror, q quit.

Recorded clips land in motion_candidates/<clip>/ as candidates. They are not
added to a game until:

  forge.py mocap promote CLIP --pack soccer --move idle

Windows:
  setup.bat
  forge.bat mocap live --camera 0 --width 1280 --height 720 --fps 30 --rig mannequin --clip my_take
"""


def main(argv):
    import argparse
    if argv and argv[0] == "promote":
        return promote_main(argv[1:])
    ap = argparse.ArgumentParser(prog="forge.py mocap live", description=LIVE_HELP,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--camera", type=int, default=0)
    ap.add_argument("--camera2", type=int, default=None)
    ap.add_argument("--width", type=int, default=1280)
    ap.add_argument("--height", type=int, default=720)
    ap.add_argument("--fps", type=float, default=30)
    ap.add_argument("--rig", default="mannequin")
    ap.add_argument("--clip", default="live_take")
    ap.add_argument("--source", default=None, help="fake camera: video file")
    ap.add_argument("--tracker", default="auto", choices=["auto", "mediapipe", "markers"])
    ap.add_argument("--model", default="full", choices=["lite", "full", "heavy"])
    ap.add_argument("--mirror", action="store_true")
    ap.add_argument("--hands", dest="hands", action="store_true", default=True)
    ap.add_argument("--no-hands", dest="hands", action="store_false")
    ap.add_argument("--face", action="store_true")
    ap.add_argument("--headless", action="store_true")
    ap.add_argument("--record-all", dest="record_all", action="store_true")
    ap.add_argument("--calibrate-frames", dest="calibrate_frames", type=int, default=0)
    ap.add_argument("--max-frames", dest="max_frames", type=int, default=0)
    ap.add_argument("--candidates", default=None)
    ap.add_argument("--debug-video", dest="debug_video", default=None)
    ap.add_argument("--stereo-calib", dest="stereo_calib", default=None)
    ap.add_argument("--calibrate-stereo", dest="calibrate_stereo", action="store_true")
    ap.add_argument("--loop", action="store_true")
    ap.add_argument("--list-cameras", dest="list_cameras", action="store_true")
    a = ap.parse_args(argv)
    if a.list_cameras:
        cams = list_cameras()
        if not cams:
            print("no cameras found")
        for i, lab in cams:
            print(lab)
        return 0
    if a.calibrate_stereo:
        if a.camera2 is None:
            print("error: --calibrate-stereo needs --camera2")
            return 2
        out = a.stereo_calib or os.path.join(os.path.expanduser("~"), "sforge_stereo_calib.json")
        try:
            calibrate_stereo(a.camera, a.camera2, out)
        except Exception as e:
            print("error:", e)
            return 2
        return 0
    try:
        metrics, cand = run_live(
            camera=a.camera, source=a.source, width=a.width, height=a.height, fps=a.fps,
            rig=a.rig, clip=a.clip, model=a.model, hands=a.hands, face=a.face, mirror=a.mirror,
            tracker=a.tracker, headless=a.headless or bool(a.source), record_all=a.record_all or bool(a.source),
            calibrate_frames=a.calibrate_frames or (12 if a.source else 0),
            max_frames=a.max_frames, candidates=a.candidates, debug_video=a.debug_video,
            camera2=a.camera2, stereo_calib=a.stereo_calib, loop=a.loop)
    except Exception as e:
        print("error:", e)
        return 2
    if cand:
        print("candidate:", cand)
        print("promote with: python3 forge.py mocap promote %s --pack PACK --move MOVE" % a.clip)
    return 0


def promote_main(argv):
    import argparse
    ap = argparse.ArgumentParser(prog="forge.py mocap promote")
    ap.add_argument("name")
    ap.add_argument("--pack", default=None)
    ap.add_argument("--move", default=None)
    ap.add_argument("--library", default=None)
    ap.add_argument("--candidates", default=None)
    ap.add_argument("--pack-path", dest="pack_path", default=None)
    a = ap.parse_args(argv)
    try:
        out, pack = promote(a.name, pack=a.pack, move=a.move, library=a.library,
                            candidates=a.candidates, pack_path=a.pack_path)
    except Exception as e:
        print("error:", e)
        return 2
    print("library:", out)
    if pack:
        print("pack:", pack)
    return 0
