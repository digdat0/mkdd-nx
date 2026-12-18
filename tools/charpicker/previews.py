"""Kart and track pictures for the picker, drawn with the MKDD-NX Tools' model reader (tools/wiichar.py Mesh)
and renderer (wiichar.render for karts; a numpy top-down rasterizer here for whole courses)."""
import glob
import os
import sys


def tools_import(tools):
    if tools not in sys.path:
        sys.path.insert(0, tools)
    import charpack
    import wiichar
    return charpack, wiichar


# ---- karts ----
def kart_files(folder, charpack):
    """{file name: bytes} of the kart's .bmd parts: <x>_all/ (Wii converted) or files/MRAM.arc/mram/kart/<x>_all/
    (GC), loose or inside a packed MRAM.arc"""
    out = {}
    for p in glob.glob(os.path.join(folder, "**", "*_k_*.bmd"), recursive=True):
        out.setdefault(os.path.basename(p).lower(), open(p, "rb").read())
    if not out:
        for p in glob.glob(os.path.join(folder, "**", "*.arc"), recursive=True):
            if os.path.isfile(p):
                for (_, n), d in charpack.rarc(charpack.yaz0(open(p, "rb").read())).items():
                    if "_k_" in n and n.endswith(".bmd"):
                        out.setdefault(n, d)
    return out


def kart_prefix(files):
    body = next((n for n in files if n.endswith("_k_body.bmd")), None)
    return body[:-len("_k_body.bmd")] if body else None


def render_kart(folder, tools, size=240, yaw=-35.0):
    """the body with its four tires placed from the body's size (the game has the real places, as the
    Wii Karts tab's preview)"""
    charpack, wiichar = tools_import(tools)
    files = kart_files(folder, charpack)
    kart = kart_prefix(files)
    if not kart:
        raise ValueError("no *_k_body.bmd")
    body = wiichar.Mesh(files[f"{kart}_k_body.bmd"])
    bw = body.matrices()
    parts = [(body, bw)]
    lo, hi = box(body, bw, wiichar)
    tl = files.get(f"{kart}_k_tire_l.bmd")
    tr = files.get(f"{kart}_k_tire_r.bmd") or tl
    if tl:
        tlo, thi = box(wiichar.Mesh(tl), None, wiichar)
        radius = max((thi[1] - tlo[1]) / 2, 1.0)
        cz, half = (hi[2] + lo[2]) / 2, (hi[2] - lo[2]) / 2 * 0.62
        side, floor = hi[0] * 0.95, lo[1] + radius * 0.4
        for data, x in ((tl, side), (tr, -side)):
            t = wiichar.Mesh(data)
            for z in (cz + half, cz - half):
                parts.append((t, t.matrices(base=[[1.0, 0.0, 0.0, x], [0.0, 1.0, 0.0, floor], [0.0, 0.0, 1.0, z]])))
    return wiichar.render(parts, size, yaw)


def box(mesh, w, wiichar):
    w = w or mesh.matrices()
    lo, hi = [1e30] * 3, [-1e30] * 3
    pos = mesh.arr.get(wiichar.POS, ())
    cache = {}
    for _, tri in mesh.tris:
        for dm, pi, *_ in tri:
            if pi >= len(pos):
                continue
            if dm not in cache:
                cache[dm] = mesh.draw_matrix(w, dm)
            p = wiichar.point(cache[dm], pos[pi])
            for k in range(3):
                lo[k], hi[k] = min(lo[k], p[k]), max(hi[k], p[k])
    if lo[0] > hi[0]:
        return [-1.0] * 3, [1.0] * 3
    return lo, hi


# ---- tracks: the course model seen from straight above ----
def course_bmd(arc_path, charpack):
    files = charpack.rarc(charpack.yaz0(open(arc_path, "rb").read()))
    hits = sorted((n, d) for (_, n), d in files.items() if n.endswith("_course.bmd"))
    if not hits:
        hits = sorted((n, d) for (_, n), d in files.items() if n.endswith(".bmd") and "sky" not in n and "_" in n)
    if not hits:
        raise ValueError("no course model in track.arc")
    return hits[0][1]


def render_track(arc_path, tools, out_w=640, out_h=440, ss=2):
    import numpy as np
    from PIL import Image
    charpack, wiichar = tools_import(tools)
    mesh = wiichar.Mesh(course_bmd(arc_path, charpack))
    w = mesh.matrices()
    pos = mesh.arr.get(wiichar.POS, ())
    uvs = mesh.arr.get(wiichar.TEX0, ())
    cols = mesh.arr.get(wiichar.CLR0, ())
    cache = {}
    P, UV, C, T = [], [], [], []
    for tex, tri in mesh.tris:
        pts, uv, col = [], [], []
        for dm, pi, ni, ui, ci in tri:
            if pi >= len(pos):
                break
            if dm not in cache:
                cache[dm] = mesh.draw_matrix(w, dm)
            pts.append(wiichar.point(cache[dm], pos[pi]))
            uv.append(uvs[ui] if ui is not None and ui < len(uvs) else (0.0, 0.0))
            col.append(cols[ci] if ci is not None and ci < len(cols) else (255, 255, 255, 255))
        if len(pts) == 3:
            P.append(pts), UV.append(uv), C.append(col), T.append(tex)
    if not P:
        raise ValueError("course model has no triangles")
    P = np.array(P, dtype=np.float64)          # (n, 3, xyz)
    UV = np.array(UV, dtype=np.float64)        # (n, 3, uv)
    C = np.array(C, dtype=np.float64)[..., :3] / 255.0
    T = np.array(T)

    # frame: where most of the geometry is (big ground/water planes reach far past the course)
    xs, zs = P[:, :, 0].ravel(), P[:, :, 2].ravel()
    mm = minimap_box(arc_path)
    if mm:  # the track's minimap box holds the course (sky boxes and star fields reach far past it)
        inb = (xs >= mm[0]) & (xs <= mm[2]) & (zs >= mm[1]) & (zs <= mm[3])
        if inb.sum() > 50:
            xs, zs = xs[inb], zs[inb]
    x0, x1 = np.percentile(xs, [1.5, 98.5])
    z0, z1 = np.percentile(zs, [1.5, 98.5])
    turn = (z1 - z0) > (x1 - x0) * 1.15  # tall course: turned 90 degrees so it fills the wide card
    if turn:  # screen x = world z, screen y = -world x
        sx, sy = P[:, :, 2], -P[:, :, 0]
        a0, a1, b0, b1 = z0, z1, -x1, -x0
    else:     # screen x = world x, screen y = world z (as the game's minimap)
        sx, sy = P[:, :, 0], P[:, :, 2]
        a0, a1, b0, b1 = x0, x1, z0, z1
    W, H = out_w * ss, out_h * ss
    k = min(W / ((a1 - a0) or 1), H / ((b1 - b0) or 1)) * 0.94
    ox, oy = W / 2 - (a0 + a1) / 2 * k, H / 2 - (b0 + b1) / 2 * k
    SX, SY, SZ = sx * k + ox, sy * k + oy, P[:, :, 1]

    # flat shading from the face normal (slopes and walls a little darker)
    e1, e2 = P[:, 1] - P[:, 0], P[:, 2] - P[:, 0]
    nrm = np.cross(e1, e2)
    nl = np.linalg.norm(nrm, axis=1)
    ny = nrm[:, 1] / np.where(nl == 0, 1, nl)
    shade = 0.55 + 0.45 * np.abs(ny)
    # seen from above: drop what faces down (ceilings, tunnel roofs, the inside of sky domes). Which winding is
    # "up" is taken from the model itself: its floors (most of the flat area) face the way it draws them.
    up = 1.0 if (nrm[:, 1]).sum() >= 0 else -1.0
    keep_face = ny * up > -0.05
    # ... and lids: a few big triangles well above all the course's detail (Acid Trip's star field)
    ys = P[:, :, 1].ravel()
    lo_y, hi_y = np.percentile(ys, [0.5, 99.5])
    keep_face &= P[:, :, 1].min(axis=1) <= hi_y + 0.15 * max(hi_y - lo_y, 1.0)
    if keep_face.any():
        P, UV, C, T, shade = P[keep_face], UV[keep_face], C[keep_face], T[keep_face], shade[keep_face]
        SX, SY, SZ = SX[keep_face], SY[keep_face], SZ[keep_face]

    img = np.zeros((H, W, 3), dtype=np.float32)
    img[:] = (0.16, 0.18, 0.21)
    zb = np.full((H, W), -np.inf, dtype=np.float64)
    texs = {}

    def texture(t):
        if t not in texs:
            arr = None
            if 0 <= t < len(mesh.tex):
                try:
                    arr = np.array(mesh.image(t), dtype=np.float32)  # (h, w, 4)
                except Exception:
                    arr = None
            texs[t] = arr
        return texs[t]

    # lowest first is not needed (z-buffer), but drawing order by size keeps the big planes cheap to reject
    for i in np.argsort(-SZ.max(axis=1)):
        x_0, x_1 = int(max(0, np.floor(SX[i].min()))), int(min(W - 1, np.ceil(SX[i].max())))
        y_0, y_1 = int(max(0, np.floor(SY[i].min()))), int(min(H - 1, np.ceil(SY[i].max())))
        if x_0 > x_1 or y_0 > y_1:
            continue
        ax, ay, bx, by, cx, cy = SX[i, 0], SY[i, 0], SX[i, 1], SY[i, 1], SX[i, 2], SY[i, 2]
        area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay)
        if abs(area) < 1e-9:
            continue
        gy, gx = np.mgrid[y_0:y_1 + 1, x_0:x_1 + 1]
        fx, fy = gx + 0.5, gy + 0.5
        w0 = ((bx - fx) * (cy - fy) - (cx - fx) * (by - fy)) / area
        w1 = ((cx - fx) * (ay - fy) - (ax - fx) * (cy - fy)) / area
        w2 = 1 - w0 - w1
        m = (w0 >= 0) & (w1 >= 0) & (w2 >= 0)
        if not m.any():
            continue
        z = w0 * SZ[i, 0] + w1 * SZ[i, 1] + w2 * SZ[i, 2]
        zsub = zb[y_0:y_1 + 1, x_0:x_1 + 1]
        m &= z > zsub
        if not m.any():
            continue
        a0_, a1_, a2_ = w0[m], w1[m], w2[m]
        vc = a0_[:, None] * C[i, 0] + a1_[:, None] * C[i, 1] + a2_[:, None] * C[i, 2]
        tx = texture(int(T[i]))
        if tx is not None:
            th, tw = tx.shape[:2]
            ws, wt = mesh.tex[int(T[i])][3], mesh.tex[int(T[i])][4]
            u = a0_ * UV[i, 0, 0] + a1_ * UV[i, 1, 0] + a2_ * UV[i, 2, 0]
            v = a0_ * UV[i, 0, 1] + a1_ * UV[i, 1, 1] + a2_ * UV[i, 2, 1]
            cu, cv = wrap(np.floor(u * tw).astype(np.int64), tw, ws), wrap(np.floor(v * th).astype(np.int64), th, wt)
            texel = tx[cv, cu]
            keep = texel[:, 3] >= 128
            if not keep.any():
                continue
            rgb = texel[keep, :3] / 255.0 * vc[keep]
            ys, xs_ = np.nonzero(m)
            ys, xs_ = ys[keep], xs_[keep]
            zsub[ys, xs_] = z[m][keep]
            img[y_0 + ys, x_0 + xs_] = rgb * shade[i]
        else:
            ys, xs_ = np.nonzero(m)
            zsub[ys, xs_] = z[m]
            img[y_0 + ys, x_0 + xs_] = vc * 0.78 * shade[i]
    out = Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8), "RGB")
    return out.resize((out_w, out_h), Image.LANCZOS)


def minimap_box(arc_path):
    """(x0, z0, x1, z1) from the track folder's minimap.json, or None"""
    import json
    try:
        with open(os.path.join(os.path.dirname(arc_path), "minimap.json"), encoding="utf-8") as f:
            j = json.load(f)
        x = sorted((float(j["Top Left Corner X"]), float(j["Bottom Right Corner X"])))
        z = sorted((float(j["Top Left Corner Z"]), float(j["Bottom Right Corner Z"])))
        return x[0], z[0], x[1], z[1]
    except (OSError, ValueError, KeyError, TypeError):
        return None


def wrap(c, n, mode):
    import numpy as np
    if mode == 0:  # clamp
        return np.clip(c, 0, n - 1)
    if mode == 2:  # mirror
        r = c % n
        return np.where((c // n) % 2 == 1, n - 1 - r, r)
    return c % n
