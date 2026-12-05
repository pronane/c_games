

# ------------------------------------------------------------------------------------------------ build (v11.50)
PAINT_HULL_GROW = .14     # the portrait's paint reaches 14% past the landmark hull: cheeks and jaw sides, not the hair


def face_closeup(P, F, fuv, J, W, bi, tex, path, yaws=(0, 30), size=(420, 520)):
    """Head-only unlit renders (front and three-quarter) side by side: the look QA of a built face."""
    import numpy as np
    from PIL import Image
    from . import capture_texture as CT
    hv = np.isin(J[:, 0], [bi[b] for b in ("head", "neck01") if b in bi]) & (W[:, 0] > 0.5)
    keep = hv[F].all(1)
    Fh, fuvh = F[keep], fuv[keep]
    used = np.unique(Fh)
    remap = -np.ones(len(P), int); remap[used] = np.arange(len(used))
    ims = [Image.fromarray(CT.render(P[used], remap[Fh], fuvh, tex, y, size=size)[0]) for y in yaws]
    out = Image.new("RGB", (size[0] * len(ims), size[1]))
    for i, im in enumerate(ims):
        out.paste(im, (i * size[0], 0))
    out.save(path)
    return path


def build(body_photo, portrait, out_root, name, height_m=1.80, tex_res=2048, face_lam=None, log=print):
    """One synthetic person -> a rigged, textured MakeHuman character (GLB / FBX / OBJ, like `forge.py capture`):
      1 body     the full-body photo through capture PHOTO's fit (silhouette, depth from the priors)
      2 face     MakeHuman's face sliders from the portrait's 468 landmarks (capture_face.fit_face_photo)
      3 texture  baked from the body photo, then the portrait painted onto the face (capture_face.paint_photo)
    -> report dict (fit IoU, face landmark error before / after, painted texels, files)."""
    import json
    import os
    from . import capture_photo as CP, capture_track as CTR, capture_texture as CT, capture_export as CE, capture as CAP
    from . import capture_face as CFA
    d = os.path.join(out_root, name)
    CTR.track(body_photo, d, log=log)
    f = CP.PhotoFitter(d, height_m=height_m, log=log)
    f.set_gender(1.0)
    res = f.fit_photo()
    face = CFA.fit_face_photo(f, portrait, log=log, **({"lam": face_lam} if face_lam is not None else {}))
    tex, cov, st = CT.bake(f, frames=f.frames, res=tex_res, power=2.0, min_facing=0.35, log=log)
    tex = CP.fill_unseen(f, tex, cov, tex_res, log=log)
    painted = None
    if face is not None:
        tex, painted = CFA.paint_photo(f, tex, None, portrait, log=log, hull_grow=PAINT_HULL_GROW)
    sh = f.bm.shape(f.mac, f.sl, height_m)
    Pst, _, _ = sh.pose(f.dirs)
    outd = os.path.join(d, "out")
    files = CE.export(sh, Pst, tex, outd, name, log=log, extras={"capture": dict(
        source="synthetic", body_photo=os.path.basename(body_photo), portrait=os.path.basename(portrait),
        macros=f.mac, sliders=f.sl, height_m=height_m)})
    CAP.turntable(Pst, f.bm.F, f.bm.fuv, tex, os.path.join(outd, name + "_turntable.jpg"))
    face_closeup(Pst, f.bm.F, f.bm.fuv, f.bm.J, f.bm.W, f.bm.bi, tex, os.path.join(outd, name + "_face.jpg"))
    rep = dict(name=name, fit_iou=res["iou"], face=face and {k: face[k] for k in ("err_pct_before", "err_pct_after")},
               painted=painted, files={k: (os.path.basename(v) if isinstance(v, str) else None)
                                        for k, v in files.items() if k != "rig"})
    json.dump(rep, open(os.path.join(outd, "report.json"), "w"), indent=1, default=float)
    return rep
