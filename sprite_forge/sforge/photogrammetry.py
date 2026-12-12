"""Photogrammetry for players (#740 phase 2): photos of a person from all round -> camera poses -> the template
head fitted to them -> a head texture baked from every view onto the game's MakeHuman UVs.

One portrait gives a good face and guessed sides; this takes 8-40 photos (or frames of a slow phone orbit) and
puts real pixels on the ears, the sides and the back of the head, where the single-photo heads went blotchy.

    from sforge import photogrammetry as PG
    rep = PG.capture("photos/", "soccer_player.glb", "v3_", "out/v3_scan")     # SfM + fit + bake
    rep = PG.bake(V, F, UV, images, cams, masks, res=2048)                      # known cameras

Pipeline
  1. masks        person segmentation (MediaPipe selfie segmenter) - the background never feeds the head
  2. sfm          COLMAP (pycolmap, BSD) SIFT + exhaustive matching + incremental mapping -> K, R, t per photo
  3. align        the reconstruction's frame -> the template's: up from the cameras, front from photo 0 (shot
                  face-on), then scaled ICP of the person's sparse points onto the template head
  4. refine       optional: a smooth, clamped offset field moves the template head onto the sparse points
  5. bake         every head texel (UV raster -> 3D point and normal) is projected into every photo; visible
                  (depth test), facing (cos^2) and inside the mask; per-view layers are merged with multi-band
                  (Laplacian pyramid) blending - broad colour from all views, fine detail from the best one - so
                  small misregistration doesn't ghost and exposure differences don't blotch; holes filled by
                  push-pull.

Props and stadium objects (no template, a free mesh) are `forge.py scan` (sforge/scan.py); this module is for
people, where the result must stay the rigged game template so it animates.  An orbit video goes through
scan.extract_frames (sharpest frame per time slot) first.

Commercial-safe stack: COLMAP (BSD-3), MediaPipe (Apache-2.0), numpy/scipy/Pillow.  No nvdiffrast.
Photos of real people need their consent; scans are recorded `ml_training: no` unless the person agreed.
"""
from __future__ import annotations

import json
import os
import shutil

import numpy as np
from PIL import Image

# ------------------------------------------------------------------------------------------------ cameras


class Cam:
    """A pinhole camera, OpenCV convention (x right, y down, z forward).  R, t: world -> camera."""

    def __init__(self, K, R, t, size):
        self.K = np.asarray(K, float); self.R = np.asarray(R, float); self.t = np.asarray(t, float).reshape(3)
        self.w, self.h = int(size[0]), int(size[1])

    @property
    def center(self):
        return -self.R.T @ self.t

    def to_cam(self, X):
        return X @ self.R.T + self.t

    def project(self, X):
        """-> (N, 2) pixel coordinates (pixel centres at +.5), depth (N,)"""
        Xc = self.to_cam(X)
        z = Xc[:, 2]
        uv = (Xc @ self.K.T)[:, :2] / np.maximum(z, 1e-6)[:, None]
        return uv, z

    def transformed(self, s, Rw, tw):
        """the same camera after the world moves by X' = s Rw X + tw (the scene is unchanged in the image)."""
        R = self.R @ Rw.T
        t = s * self.t - R @ tw
        return Cam(self.K, R, t, (self.w, self.h))

    def to_json(self):
        return {"K": self.K.tolist(), "R": self.R.tolist(), "t": self.t.tolist(), "size": [self.w, self.h]}

    @classmethod
    def from_json(cls, d):
        return cls(d["K"], d["R"], d["t"], d["size"])


def look_at(eye, target, fov_deg, size, up=(0, 1, 0)):
    eye = np.asarray(eye, float); target = np.asarray(target, float)
    fwd = target - eye; fwd /= np.linalg.norm(fwd)
    right = np.cross(fwd, up); right /= np.linalg.norm(right)
    down = np.cross(fwd, right)
    R = np.stack([right, down, fwd])
    f = size[1] / 2 / np.tan(np.radians(fov_deg) / 2)
    K = np.array([[f, 0, size[0] / 2], [0, f, size[1] / 2], [0, 0, 1]])
    return Cam(K, R, -R @ eye, size)


# ------------------------------------------------------------------------------------------------ raster


def raster(P2, z, F, size, zbuf=None):
    """Triangles F over 2D points P2 (pixels, centres at +.5) with depth z.
    -> depth (H, W), triangle id (-1 = none), barycentrics b1, b2 (perspective-correct when z varies)."""
    W, H = size
    depth = np.full((H, W), np.inf, np.float32) if zbuf is None else zbuf
    tid = np.full((H, W), -1, np.int64)
    b1 = np.zeros((H, W), np.float32); b2 = np.zeros((H, W), np.float32)
    T = P2[F]
    ok = (z[F] > 1e-4).all(1)
    lo = np.floor(T.min(1)).astype(int); hi = np.ceil(T.max(1)).astype(int)
    ok &= (hi[:, 0] >= 0) & (hi[:, 1] >= 0) & (lo[:, 0] < W) & (lo[:, 1] < H)
    for t in np.nonzero(ok)[0]:
        x0, y0 = max(lo[t, 0], 0), max(lo[t, 1], 0)
        x1, y1 = min(hi[t, 0], W - 1), min(hi[t, 1], H - 1)
        if x1 < x0 or y1 < y0:
            continue
        (ax, ay), (bx, by), (cx, cy) = T[t]
        d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(d) < 1e-12:
            continue
        xs, ys = np.meshgrid(np.arange(x0, x1 + 1) + .5, np.arange(y0, y1 + 1) + .5)
        l0 = ((by - cy) * (xs - cx) + (cx - bx) * (ys - cy)) / d
        l1 = ((cy - ay) * (xs - cx) + (ax - cx) * (ys - cy)) / d
        l2 = 1 - l0 - l1
        ins = (l0 >= -1e-6) & (l1 >= -1e-6) & (l2 >= -1e-6)
        if not ins.any():
            continue
        iz = 1 / z[F[t]]
        w0, w1, w2 = l0 * iz[0], l1 * iz[1], l2 * iz[2]
        s = w0 + w1 + w2
        zz = 1 / s
        sub = depth[y0:y1 + 1, x0:x1 + 1]
        m = ins & (zz < sub)
        if not m.any():
            continue
        sub[m] = zz[m]
        tid[y0:y1 + 1, x0:x1 + 1][m] = t
        b1[y0:y1 + 1, x0:x1 + 1][m] = (w1 / s)[m]
        b2[y0:y1 + 1, x0:x1 + 1][m] = (w2 / s)[m]
    return depth, tid, b1, b2


def render_depth(V, F, cam):
    P2, z = cam.project(V)
    return raster(P2, z, F, (cam.w, cam.h))


def vertex_normals(V, F):
    n = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
    N = np.zeros_like(V)
    for k in range(3):
        np.add.at(N, F[:, k], n)
    return N / np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-12)


def bilinear(img, xy):
    """img (H, W, C) float, xy (N, 2) pixel coords with centres at +.5 -> (N, C)"""
    H, W = img.shape[:2]
    x = np.clip(xy[:, 0] - .5, 0, W - 1.001); y = np.clip(xy[:, 1] - .5, 0, H - 1.001)
    x0 = np.floor(x).astype(int); y0 = np.floor(y).astype(int)
    fx = (x - x0)[:, None]; fy = (y - y0)[:, None]
    a = img[y0, x0]; b = img[y0, x0 + 1]; c = img[y0 + 1, x0]; d = img[y0 + 1, x0 + 1]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy


# ------------------------------------------------------------------------------------------------ texture space


def uv_points(V, N, UV, F, res, faces=None):
    """Rasterise the mesh in UV space: -> (texel index (M,), 3D point (M, 3), normal (M, 3)) for covered texels.
    UV follows glTF (v down), so texel row = v * res."""
    F = F if faces is None else F[faces]
    P2 = UV * res
    depth, tid, b1, b2 = raster(P2, np.ones(len(UV)), F, (res, res))
    idx = np.nonzero(tid.ravel() >= 0)[0]
    t = tid.ravel()[idx]; w1 = b1.ravel()[idx][:, None]; w2 = b2.ravel()[idx][:, None]
    w0 = 1 - w1 - w2
    tri = F[t]
    X = V[tri[:, 0]] * w0 + V[tri[:, 1]] * w1 + V[tri[:, 2]] * w2
    Nn = N[tri[:, 0]] * w0 + N[tri[:, 1]] * w1 + N[tri[:, 2]] * w2
    Nn /= np.maximum(np.linalg.norm(Nn, axis=1, keepdims=True), 1e-12)
    return idx, X, Nn


def _down(a):
    h, w = a.shape[:2]
    a = a[:h - h % 2, :w - w % 2]
    return .25 * (a[0::2, 0::2] + a[1::2, 0::2] + a[0::2, 1::2] + a[1::2, 1::2])


def _up(a, shape):
    u = np.repeat(np.repeat(a, 2, 0), 2, 1)
    out = np.zeros(shape[:2] + a.shape[2:], a.dtype)
    out[:u.shape[0], :u.shape[1]] = u[:shape[0], :shape[1]]
    if u.shape[0] < shape[0]:
        out[u.shape[0]:] = out[u.shape[0] - 1:u.shape[0]]
    if u.shape[1] < shape[1]:
        out[:, u.shape[1]:] = out[:, u.shape[1] - 1:u.shape[1]]
    return out


def _smooth_up(a, shape):
    """bilinear 2x upsampling (texel centres aligned) - nearest-neighbour fills showed as blocks"""
    from scipy.ndimage import zoom
    z = zoom(a, (shape[0] / a.shape[0], shape[1] / a.shape[1]) + (1,) * (a.ndim - 2), order=1, mode="nearest", grid_mode=True)
    return z[:shape[0], :shape[1]]


def push_pull(img, w, levels=12):
    """Fill texels with zero weight from the coarser levels of a weighted pyramid (no hard seams, no grey)."""
    if levels == 0 or min(img.shape[:2]) < 2:
        return img
    wi = img * w[..., None]
    cw = _down(w); ci = _down(wi)
    col = ci / np.maximum(cw, 1e-8)[..., None]
    col = push_pull(col, np.minimum(cw * 4, 1), levels - 1)
    up = _smooth_up(col, img.shape)
    ww = np.clip(w, 0, 1)[..., None]
    return img * ww + up * (1 - ww)


def multiband(layers, weights, levels=5):
    """Burt-Adelson blending.  layers (K, H, W, 3), weights (K, H, W).  Low frequencies blend over all views by
    weight; each finer band comes increasingly from the best view, so small misregistration doesn't ghost."""
    K = len(layers)
    tot = weights.sum(0)
    out_lp = None
    G = [np.asarray(l, np.float32) for l in layers]
    Wt = [np.asarray(w, np.float32) for w in weights]
    # winner-take-most for the finest band, softened at coarser ones
    for lev in range(levels):
        nxtG = [_down(g) for g in G]
        nxtW = [_down(w) for w in Wt]
        lap = [g - _up(n, g.shape) for g, n in zip(G, nxtG)]
        wsum = sum(Wt)
        if lev == 0:
            best = np.argmax(np.stack(Wt), 0)
            band = np.zeros_like(lap[0])
            for k in range(K):
                band[best == k] = lap[k][best == k]
        else:
            band = sum(l * w[..., None] for l, w in zip(lap, Wt)) / np.maximum(wsum, 1e-8)[..., None]
        out_lp = [band] if out_lp is None else out_lp + [band]
        G, Wt = nxtG, nxtW
    base = sum(g * w[..., None] for g, w in zip(G, Wt)) / np.maximum(sum(Wt), 1e-8)[..., None]
    img = base
    for band in reversed(out_lp):
        img = _up(img, band.shape) + band
    return img, tot


# ------------------------------------------------------------------------------------------------ bake


def bake(V, F, UV, images, cams, masks=None, res=1024, faces=None, power=2.0, min_cos=.15, depth_tol=.006,
         levels=5, log=print):
    """Project every photo onto the texture.  images: list of (H, W, 3) float 0..1 (sRGB), cams: list of Cam,
    masks: list of (H, W) 0..1 or None.  -> dict(texture (res, res, 3), weight (res, res), coverage, views)"""
    N = vertex_normals(V, F)
    idx, X, Nn = uv_points(V, N, UV, F, res, faces)
    layers, weights, used = [], [], []
    for k, (img, cam) in enumerate(zip(images, cams)):
        if cam is None:
            continue
        img = np.asarray(img, np.float32)
        depth, _, _, _ = render_depth(V, F, cam)
        p, z = cam.project(X)
        inside = (p[:, 0] >= 1) & (p[:, 1] >= 1) & (p[:, 0] < cam.w - 1) & (p[:, 1] < cam.h - 1) & (z > 0)
        w = np.zeros(len(X), np.float32)
        if inside.any():
            pi = p[inside]
            dz = bilinear(depth[..., None].astype(np.float32), pi)[:, 0]
            # nearest depth too: bilinear smears across silhouettes
            dn = depth[np.clip(pi[:, 1].astype(int), 0, cam.h - 1), np.clip(pi[:, 0].astype(int), 0, cam.w - 1)]
            vis = (z[inside] <= np.minimum(dz, dn) * (1 + depth_tol) + depth_tol)
            view = cam.center - X[inside]
            view /= np.linalg.norm(view, axis=1, keepdims=True)
            c = (Nn[inside] * view).sum(1)
            ww = np.where(vis & (c > min_cos), np.clip(c, 0, 1) ** power, 0)
            if masks is not None and masks[k] is not None:
                ww *= bilinear(np.asarray(masks[k], np.float32)[..., None], pi)[:, 0]
            # fade near the image border
            bd = np.minimum.reduce([pi[:, 0], pi[:, 1], cam.w - pi[:, 0], cam.h - pi[:, 1]]) / (.05 * max(cam.w, cam.h))
            ww *= np.clip(bd, 0, 1)
            w[inside] = ww
        if w.max() <= 0:
            continue
        col = np.zeros((len(X), 3), np.float32)
        sel = w > 0
        col[sel] = bilinear(img, p[sel])
        L = np.zeros((res * res, 3), np.float32); Wm = np.zeros(res * res, np.float32)
        L[idx] = col; Wm[idx] = w
        L = L.reshape(res, res, 3); Wm = Wm.reshape(res, res)
        layers.append(push_pull(L, (Wm > 0).astype(np.float32)))   # each layer complete, so bands don't see black
        weights.append(Wm); used.append(k)
        log("  view %d: %d texels" % (k, int(sel.sum())))
    if not layers:
        raise RuntimeError("no photo sees the mesh")
    tex, tot = multiband(np.stack(layers), np.stack(weights), levels)
    cov = (tot > 1e-6)
    tex = push_pull(tex, cov.astype(np.float32))
    head = np.zeros(res * res, bool); head[idx] = True
    return {"texture": np.clip(tex, 0, 1), "weight": tot, "coverage": float(cov.ravel()[idx].mean()),
            "texels": head.reshape(res, res), "views": used}


# ------------------------------------------------------------------------------------------------ masks


def person_masks(images, log=print):
    """MediaPipe's selfie multiclass segmenter (the Tasks model `forge.py capture --setup` downloads): every class
    but background is the person.  -> soft masks, or None per photo when MediaPipe or the model is missing."""
    try:
        import mediapipe as mp
        from mediapipe.tasks import python as mpt
        from mediapipe.tasks.python import vision
        from .capture_track import model
        path = model("selfie_multiclass_256x256.tflite")
    except (ImportError, FileNotFoundError) as e:
        log("no person masks (%s): the background feeds SfM and the bake" % e)
        return [None] * len(images)
    from scipy.ndimage import gaussian_filter
    out = []
    so = vision.ImageSegmenterOptions(base_options=mpt.BaseOptions(model_asset_path=path), output_category_mask=True)
    with vision.ImageSegmenter.create_from_options(so) as seg:
        for img in images:
            rgb = np.ascontiguousarray((np.asarray(img) * 255).astype(np.uint8))
            cm = np.squeeze(seg.segment(mp.Image(image_format=mp.ImageFormat.SRGB, data=rgb)).category_mask.numpy_view())
            out.append(np.clip(gaussian_filter((cm > 0).astype(np.float32), 1.0), 0, 1))
    return out


# ------------------------------------------------------------------------------------------------ SfM


def sfm(image_paths, work, masks=None, log=print):
    """COLMAP via pycolmap: SIFT, exhaustive matching, incremental mapping.
    -> (cams: list of Cam or None per photo, points (P, 3), point colours (P, 3) 0..1)"""
    import pycolmap
    if os.path.isdir(work):
        shutil.rmtree(work)
    imdir = os.path.join(work, "images"); mdir = os.path.join(work, "masks")
    os.makedirs(imdir); os.makedirs(mdir)
    names = []
    for i, p in enumerate(image_paths):
        n = "%03d.png" % i
        Image.open(p).convert("RGB").save(os.path.join(imdir, n))
        if masks is not None and masks[i] is not None:
            m = (np.asarray(masks[i]) > .5).astype(np.uint8) * 255
            Image.fromarray(m).save(os.path.join(mdir, n + ".png"))   # COLMAP: <image name>.png, 0 = ignore
        names.append(n)
    db = os.path.join(work, "db.db")
    ro = pycolmap.ImageReaderOptions()
    if masks is not None and any(m is not None for m in masks):
        ro.mask_path = mdir
    eo = pycolmap.FeatureExtractionOptions()
    eo.sift.max_num_features = 8192
    eo.sift.peak_threshold = .002          # low-texture skin: more, weaker features
    pycolmap.extract_features(db, imdir, camera_mode=pycolmap.CameraMode.SINGLE, reader_options=ro,
                              extraction_options=eo, device=pycolmap.Device.cpu)
    pycolmap.match_exhaustive(db, device=pycolmap.Device.cpu)
    recs = pycolmap.incremental_mapping(db, imdir, os.path.join(work, "sparse"))
    if not recs:
        raise RuntimeError("COLMAP could not register the photos (too few matches: more overlap, more texture)")
    rec = max(recs.values(), key=lambda r: r.num_reg_images())
    cams = [None] * len(names)
    for img in rec.images.values():
        if not img.has_pose:
            continue
        cam = rec.cameras[img.camera_id]
        T = img.cam_from_world()
        M = T.matrix()
        i = names.index(img.name)
        cams[i] = Cam(cam.calibration_matrix(), M[:, :3], M[:, 3], (cam.width, cam.height))
    pts = np.array([p.xyz for p in rec.points3D.values()]) if rec.num_points3D() else np.zeros((0, 3))
    col = np.array([p.color for p in rec.points3D.values()]) / 255 if len(pts) else np.zeros((0, 3))
    log("sfm: %d of %d photos registered, %d points" % (sum(c is not None for c in cams), len(names), len(pts)))
    return cams, pts, col


# ------------------------------------------------------------------------------------------------ alignment


def _rot_between(a, b):
    a = a / np.linalg.norm(a); b = b / np.linalg.norm(b)
    v = np.cross(a, b); c = float(a @ b)
    if np.linalg.norm(v) < 1e-9:
        return np.eye(3) if c > 0 else -np.eye(3) + 2 * np.outer([1, 0, 0], [1, 0, 0])
    vx = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    return np.eye(3) + vx + vx @ vx * (1 / (1 + c))


def umeyama(src, dst):
    """similarity dst ~ s R src + t (least squares)"""
    ms, md = src.mean(0), dst.mean(0)
    a, b = src - ms, dst - md
    U, S, Vt = np.linalg.svd(b.T @ a / len(src))
    D = np.eye(3)
    if np.linalg.det(U @ Vt) < 0:
        D[2, 2] = -1
    R = U @ D @ Vt
    s = np.trace(np.diag(S) @ D) / max((a ** 2).sum() / len(src), 1e-12)
    return s, R, md - s * R @ ms


def align(cams, pts, head_V, front=0, iters=40, log=print, target_V=None):
    """The SfM frame -> the template's.  Up = mean camera up; front = photo `front` looks at the face (-Z in the
    template: the template faces +Z).  Then scaled ICP of the sparse points near the head onto the template head
    vertices (trimmed: the 70% closest pairs).  target_V: ICP onto these instead (the whole body part - the photos
    show the neck and shoulders too, and points there pulled a head-only fit off).
    -> (s, R, t) mapping SfM -> template, cams in the template frame."""
    from scipy.spatial import cKDTree
    good = [c for c in cams if c is not None]
    if len(good) < 3:
        raise RuntimeError("need at least 3 registered photos")
    up = -np.mean([c.R[1] for c in good], 0)                     # camera -y is up in the image
    fc = cams[front] if cams[front] is not None else good[0]
    fwd = fc.R[2]                                                  # its viewing direction
    R0 = _rot_between(up, np.array([0, 1, 0.]))
    f2 = R0 @ fwd; f2[1] = 0
    R1 = _rot_between(f2, np.array([0, 0, -1.]))
    R = R1 @ R0
    # initial scale: camera ring radius vs a typical capture distance is unknown - use the point cloud's spread
    # around the centre of the cameras' gaze (the head), against the template head's
    C = np.array([c.center for c in good])
    D = np.array([c.R[2] for c in good])
    # least-squares point closest to all optical axes = the subject
    A = sum(np.eye(3) - np.outer(d, d) for d in D); bvec = sum((np.eye(3) - np.outer(d, d)) @ c for c, d in zip(C, D))
    focus = np.linalg.solve(A, bvec)
    near = pts[np.linalg.norm(pts - focus, axis=1) < np.percentile(np.linalg.norm(C - focus, axis=1), 50) * .6] if len(pts) else pts
    if len(near) < 30:
        raise RuntimeError("too few points on the person (%d)" % len(near))
    hc = head_V.mean(0)
    s = np.sqrt(((head_V - hc) ** 2).sum(1).mean()) / max(np.sqrt(((near - near.mean(0)) ** 2).sum(1).mean()), 1e-9)
    t = hc - s * R @ near.mean(0)
    tgt = head_V if target_V is None else target_V
    tree = cKDTree(tgt)
    # the rotation from the cameras is already right to a fraction of a degree (up + the face-on photo); a free
    # ICP rotation slid round the near-symmetric head by 8-20 degrees.  So ICP solves scale and offset only.
    A0 = near @ R.T
    for it in range(iters):
        d, j = tree.query(s * A0 + t)
        keep = d <= np.percentile(d, 70)
        a_, q_ = A0[keep], tgt[j[keep]]
        am, qm = a_.mean(0), q_.mean(0)
        s = float(((a_ - am) * (q_ - qm)).sum() / max(((a_ - am) ** 2).sum(), 1e-12))
        t = qm - s * am
    P = s * near @ R.T + t
    d, _ = tree.query(P)
    log("align: scale %.4f, median residual %.1f mm over %d points" % (s, 1000 * np.median(d), len(near)))
    # trimmed ICP with a free scale shrinks the cloud into the template (it keeps the 70% closest pairs); the
    # scale is settled from the silhouettes in refine_alignment.  The gaze focus -> the head centre, meanwhile.
    t = hc - s * R @ focus
    return (s, R, t), [None if c is None else c.transformed(s, R, t) for c in cams], float(np.median(d))


def gaze_focus(cams):
    """the point closest to every camera's optical axis (the subject, when the photographer kept it centred)"""
    good = [c for c in cams if c is not None]
    A = sum(np.eye(3) - np.outer(c.R[2], c.R[2]) for c in good)
    b = sum((np.eye(3) - np.outer(c.R[2], c.R[2])) @ c.center for c in good)
    return np.linalg.solve(A, b)


def _rotvec(w):
    th = np.linalg.norm(w)
    if th < 1e-12:
        return np.eye(3)
    k = w / th
    Kx = np.array([[0, -k[2], k[1]], [k[2], 0, -k[0]], [-k[1], k[0], 0]])
    return np.eye(3) + np.sin(th) * Kx + (1 - np.cos(th)) * Kx @ Kx


def silhouette_iou(V, cams, masks, size=128):
    """mean IoU between the template's splatted silhouette and the person masks, per view at `size` px"""
    from scipy.ndimage import binary_closing, zoom
    ious = []
    for cam, m in zip(cams, masks):
        if cam is None or m is None:
            continue
        k = size / max(cam.w, cam.h)
        p, z = cam.project(V)
        h, w = max(1, round(cam.h * k)), max(1, round(cam.w * k))
        sil = np.zeros((h, w), bool)
        q = (p * k).astype(int)
        ok = (z > 0) & (q[:, 0] >= 0) & (q[:, 1] >= 0) & (q[:, 0] < w) & (q[:, 1] < h)
        sil[q[ok, 1], q[ok, 0]] = True
        sil = binary_closing(np.pad(sil, 4, mode="edge"), iterations=3)[4:-4, 4:-4]
        mm = zoom(np.asarray(m, np.float32), (h / m.shape[0], w / m.shape[1]), order=1) > .5
        # only rows the template can explain: the person's mask goes on below the frame (shoulders, body)
        rows = sil.any(1)
        if not rows.any():
            ious.append(0.0); continue
        r1 = np.nonzero(rows)[0].max()
        mm[r1 + 1:] = False
        u = (sil | mm).sum()
        ious.append(float((sil & mm).sum() / u) if u else 0.0)
    return float(np.mean(ious)) if ious else 0.0


def refine_alignment(cams, masks, V, sim, iters=300, log=print, F=None):
    """Polish the SfM -> template similarity with the silhouettes: the relative poses from SfM are good, the
    scale and offset from a few hundred sparse points less so.  Nelder-Mead over (log s, rotation vector, t)
    maximising the mean silhouette IoU.  -> (s, R, t), cams in the template frame, iou"""
    from scipy.optimize import minimize
    s0, R0, t0 = sim
    if F is not None:      # surface samples: vertices in use + face centres (hidden-cut parts keep stray vertices)
        used = np.unique(F)
        Vs = np.concatenate([V[used], V[F].mean(1)])
    else:
        Vs = V
    Vs = Vs[::max(1, len(Vs) // 20000)]

    def cams_for(x):
        s = s0 * np.exp(x[0]); R = _rotvec(x[1:4]) @ R0; t = t0 + x[4:7]
        return [None if c is None else c.transformed(s, R, t) for c in cams], (s, R, t)

    def cost(x):
        cs, _ = cams_for(x)
        return -silhouette_iou(Vs, cs, masks)

    x0 = np.zeros(7)
    base = -cost(x0)
    # coarse scale search first (x0.4 .. x2.5), keeping the gaze focus on the same template point
    focus = gaze_focus(cams)
    anchor = s0 * R0 @ focus + t0
    best = (base, 0.0)
    for ls in np.linspace(np.log(.4), np.log(2.5), 29):
        x = np.zeros(7); x[0] = ls
        x[4:7] = anchor - (s0 * np.exp(ls) * R0 @ focus + t0)
        v = -cost(x)
        if v > best[0]:
            best = (v, ls)
    x0[0] = best[1]; x0[4:7] = anchor - (s0 * np.exp(best[1]) * R0 @ focus + t0)
    r = minimize(cost, x0, method="Nelder-Mead",
                 options={"maxiter": iters, "xatol": 1e-4, "fatol": 1e-5, "initial_simplex":
                          np.vstack([x0] + [x0 + np.eye(7)[i] * (.03 if i == 0 else .02 if i < 4 else .01) for i in range(7)])})
    cs, sim2 = cams_for(r.x)
    iou = -r.fun
    log("silhouette refine: IoU %.3f -> %.3f" % (base, iou))
    return (sim2, cs, iou) if iou > base else (sim, cams_for(x0)[0], base)


def refine(V, F, verts, pts, radius=.02, clamp=.015, smooth=20):
    """Move template vertices `verts` along their normals toward the sparse points (each point pulls the nearest
    vertex), then Laplacian-smooth the offsets and clamp them.  -> new V"""
    from scipy.spatial import cKDTree
    N = vertex_normals(V, F)
    tree = cKDTree(V[verts])
    d, j = tree.query(pts)
    sel = d < radius
    off = np.zeros(len(V)); cnt = np.zeros(len(V))
    vi = verts[j[sel]]
    np.add.at(off, vi, ((pts[sel] - V[vi]) * N[vi]).sum(1)); np.add.at(cnt, vi, 1)
    off = np.where(cnt > 0, off / np.maximum(cnt, 1), 0)
    has = cnt > 0
    nb = [[] for _ in range(len(V))]
    for a, b, c in F:
        nb[a] += [b, c]; nb[b] += [a, c]; nb[c] += [a, b]
    mask = np.zeros(len(V), bool); mask[verts] = True
    for _ in range(smooth):
        new = off.copy()
        for v in verts:
            if not has[v] and nb[v]:
                new[v] = np.mean(off[nb[v]])
            elif nb[v]:
                new[v] = .5 * off[v] + .5 * np.mean(off[nb[v]])
        off = new
    off = np.clip(off, -clamp, clamp) * mask
    return V + N * off[:, None]


# ------------------------------------------------------------------------------------------------ the whole thing


def head_faces(part, glb):
    """faces of the body part whose three vertices are mostly skinned to the head joint(s)"""
    from .lookmaps import head_joints
    hj = list(head_joints(glb))
    dom = part.J[np.arange(len(part.J)), part.W.argmax(1)]
    hv = np.isin(dom, hj)
    return np.nonzero(hv[part.F].sum(1) >= 2)[0], np.nonzero(hv)[0]


def base_image(glb, prefix, part="body"):
    """the part's base colour image -> (H, W, 3) float 0..1 sRGB, plus the glTF image name (or (None, None))"""
    import io
    from .glbpack import read_glb
    from .lookmaps import glb_images
    j, _ = read_glb(glb)
    imgs = glb_images(glb)
    for nd in j["nodes"]:
        if nd.get("name") == prefix + part and "mesh" in nd:
            mi = j["meshes"][nd["mesh"]]["primitives"][0].get("material")
            bct = j["materials"][mi].get("pbrMetallicRoughness", {}).get("baseColorTexture") if mi is not None else None
            if not bct:
                return None, None
            name = j["images"][j["textures"][bct["index"]]["source"]].get("name")
            return np.asarray(Image.open(io.BytesIO(imgs[name])).convert("RGB"), np.float32) / 255, name
    return None, None


def load_images(paths, max_side=1600):
    out = []
    for p in paths:
        im = Image.open(p).convert("RGB")
        if max(im.size) > max_side:
            k = max_side / max(im.size)
            im = im.resize((round(im.size[0] * k), round(im.size[1] * k)), Image.LANCZOS)
        out.append(np.asarray(im, np.float32) / 255)
    return out


def capture(photo_dir, glb, prefix, out_dir, res=2048, front=0, do_refine=True, consent=None, log=print):
    """photos of one person, all round (photo `front` face-on) -> out_dir/{head_texture.png, skin_texture.png,
    cameras.json, report.json}.  skin_texture is the identity's own skin with the head replaced, feathered at the
    neck - ready for synth_squad --replace style image swaps."""
    from .tailor import read_parts
    exts = (".jpg", ".jpeg", ".png", ".webp")
    if os.path.isfile(photo_dir):                     # an orbit video: the sharpest frame per slot
        from .scan import extract_frames
        fdir = os.path.join(out_dir, "_frames")
        extract_frames(photo_dir, fdir, n=36)
        photo_dir = fdir
    paths = sorted(os.path.join(photo_dir, f) for f in os.listdir(photo_dir) if f.lower().endswith(exts))
    if len(paths) < 6:
        raise RuntimeError("photogrammetry needs at least 6 photos all round the head (got %d)" % len(paths))
    os.makedirs(out_dir, exist_ok=True)
    body = read_parts(glb, prefix)["body"]
    hf, hv = head_faces(body, glb)
    images = load_images(paths)
    masks = person_masks(images, log)
    tmp = [os.path.join(out_dir, "_in_%03d.png" % i) for i in range(len(images))]
    for p, im in zip(tmp, images):
        Image.fromarray((im * 255).astype(np.uint8)).save(p)
    cams, pts, _ = sfm(tmp, os.path.join(out_dir, "_colmap"), masks, log)
    (s, R, t), tcams, resid = align(cams, pts, body.V[hv], front, log=log, target_V=body.V)
    (s, R, t), tcams, iou = refine_alignment(cams, masks, body.V, (s, R, t), log=log, F=body.F)
    V = body.V
    if do_refine and len(pts):
        V = refine(V, body.F, hv, s * pts @ R.T + t)
    b = bake(V, body.F, body.UV, images, tcams, masks, res, faces=hf, log=log)
    tex = b["texture"]
    Image.fromarray((tex * 255 + .5).astype(np.uint8)).save(os.path.join(out_dir, "head_texture.png"))
    # merge into the identity's own skin: head texels from the scan, feathered over 2% of the texture
    skin, skin_name = base_image(glb, prefix)
    if skin is not None:
        skin = np.asarray(Image.fromarray((skin * 255).astype(np.uint8)).resize((res, res), Image.LANCZOS), np.float32) / 255
        m = (b["weight"] > 0).astype(np.float32)
        from scipy.ndimage import gaussian_filter
        m = gaussian_filter(m, res * .006)
        merged = skin * (1 - m[..., None]) + tex * m[..., None]
        Image.fromarray((merged * 255 + .5).astype(np.uint8)).save(os.path.join(out_dir, "skin_texture.png"))
    json.dump([None if c is None else c.to_json() for c in tcams], open(os.path.join(out_dir, "cameras.json"), "w"))
    rep = {"photos": len(paths), "registered": sum(c is not None for c in cams), "points": int(len(pts)),
           "align_residual_mm": round(resid * 1000, 2), "silhouette_iou": round(float(iou), 4), "coverage": round(b["coverage"], 4), "views_used": len(b["views"]),
           "res": res, "template": os.path.basename(glb), "prefix": prefix, "skin_image": skin_name,
           "consent": consent, "ml_training": "no" if not (consent or {}).get("ml_training") else "yes"}
    json.dump(rep, open(os.path.join(out_dir, "report.json"), "w"), indent=1)
    for p in tmp:
        os.remove(p)
    shutil.rmtree(os.path.join(out_dir, "_colmap"), ignore_errors=True)
    shutil.rmtree(os.path.join(out_dir, "_frames"), ignore_errors=True)
    log("photogrammetry: %s" % rep)
    return rep


def apply(glb_in, glb_out, scan_dir):
    """Put a capture's skin_texture.png into a squad GLB in place of that identity's skin image (same size)."""
    import io
    from .tailor import replace_parts
    rep = json.load(open(os.path.join(scan_dir, "report.json")))
    name = rep.get("skin_image")
    if not name:
        raise RuntimeError("the capture has no skin image name (template without a skin texture?)")
    new = Image.open(os.path.join(scan_dir, "skin_texture.png")).convert("RGB")

    def swap(i, im, raw):
        if im.get("name") != name:
            return None
        size = Image.open(io.BytesIO(raw)).size
        b = io.BytesIO()
        new.resize(size, Image.LANCZOS).save(b, "PNG")
        return b.getvalue()

    replace_parts(glb_in, glb_out, {}, image_filter=swap)
    return name


def main(argv=None):
    import argparse
    ap = argparse.ArgumentParser(description="photos (or an orbit video) of one person -> their head on a squad identity")
    ap.add_argument("photos", help="folder of 6+ photos all round the head (photo 0 face-on), or an orbit video")
    ap.add_argument("glb", help="squad GLB (the template, e.g. soccer_player.glb)")
    ap.add_argument("prefix", help="identity prefix, e.g. v3_")
    ap.add_argument("out", help="output folder")
    ap.add_argument("--res", type=int, default=2048)
    ap.add_argument("--apply", metavar="GLB_OUT", help="also write a copy of the GLB with the scanned skin")
    ap.add_argument("--consent", metavar="TEXT", help="who agreed to the scan and for what (recorded in report.json)")
    a = ap.parse_args(argv)
    rep = capture(a.photos, a.glb, a.prefix, a.out, res=a.res,
                  consent={"statement": a.consent, "ml_training": False} if a.consent else None)
    if a.apply:
        apply(a.glb, a.apply, a.out)
        print("wrote", a.apply)
    return 0 if rep["registered"] >= 3 else 1


if __name__ == "__main__":
    raise SystemExit(main())
