#!/usr/bin/env python3
"""The game's plain car models (DATA/models/car_<id>.emm, car_<id>_hd.emm) made from the Blender cars.

The plain model is what the game draws when a car's Blender model isn't loaded (the Vita's heap nearly
full, a load that fails); it also gives the time-trial ghost, the nose / wing debris, the windscreen
wiper's glass and the cabin position. They used to be made from code (tools/gen_wec.py) and looked
nothing like the Blender cars; now each is that car's own lightest Blender level:

  1. the body and the doors (closed) of the Vita's Blender car (HD/cars) -- the Vita set: its lightest
     level (~2.5k triangles, the old plain model's size); the PC set: its heaviest (~4k; the PC's own
     lighter levels have no glass) -- no wheels (the game
     puts its own on, at this car's hubs), no cabin or helmet (the game draws its own);
  2. one texture: the car's livery bake (car 1's number board left blank: the game writes each car's own
     number on the board, Model::panel*), the board, and a little cell of colour for every untextured
     part (carbon, lights, glass), squeezed onto one square picture and stored with 256 colours;
  3. levels 1 and 2 cut down from level 0 with tools/meshtool/simplify.cpp (quadric edge collapses,
     the texture coordinates taken from the nearest point of the original), sharing level 0's texture;
  4. light baked into the vertex colours the way tools/gen_cars.py does; the PC set adds 'EMN1' normals.

Your career car's plain model is made from the car its Blender model is (Renderer::CAREER_BASE), and
its livery set (livery_career<cls>.lvy) is re-made in the new texture layout from your liveries in
the Blender car's layout (careerlvy_*.clv, tools/gen_career_liveries.py), so the plain fallback wears
your colours too.

usage: python3 tools/plain_from_ecm.py [--pc] [car id ...]       (needs tools/meshtool/simplify, built
       on first use with g++)
"""
import os, sys, struct, subprocess, tempfile, zlib
import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
PC = '--pc' in sys.argv
if PC:
    sys.argv.remove('--pc')
SET = 'PC' if PC else 'HD'

HYPER = ['ardenza499', 'kaizen10', 'regalvr8', 'isarmh8', 'lionne9x9', 'montagne27', 'ashcombevalkyr',
         'origingx01', 'wokingw1', 'dearbornlmdh']
GT3 = ['ardenza296', 'zuffen911', 'isarm4', 'kentuckyz6', 'ashcombevanguard', 'woking720', 'sterneamg',
       'kotobukigr', 'dearbornstallion', 'torotgt']
CAREER = {'careerhyper': 'careerhyper', 'careergt3': 'careergt3'}  # = Renderer::CAREER_BASE (your cars' own models)
EYE_X = {0: -0.30, 1: -0.28}                                         # = COCKPIT[cls].eye.x (src/render.cpp)

MAT_GLASS, MAT_INTERIOR, MAT_HELMET, MAT_TYRE, MAT_LIVERY, MAT_BOARD = 1, 2, 4, 8, 16, 32
PART_BODY, PART_DOOR_L, PART_DOOR_R = 0, 5, 6

# texture sizes: (normal, _hd); the old plain models' own
TS = (512, 1024) if PC else (256, 512)
# the level sizes: level 1 and 2 as a share of level 0's triangles (the old models: ~0.75 and ~0.14)
L1_SHARE, L2_TRIS = 0.62, 380
ATLAS = 2048 if PC else 1024          # drawn at this size, shrunk to the texture size when written

KEY = np.array([0.45, 0.35, 0.82]); KEY /= np.linalg.norm(KEY)


# ------------------------------------------------------------------ files
def raw(path):
    b = open(path, 'rb').read()
    return zlib.decompress(b[8:]) if b[:4] == b'FLZ1' else b


def pack(path):
    """the repo's models are stored packed ('FLZ1', tools/pack_files.py): the same here"""
    data = open(path, 'rb').read()
    z = zlib.compress(data, 9)
    if len(z) + 8 <= len(data) * 0.8:
        open(path, 'wb').write(b'FLZ1' + struct.pack('<I', len(data)) + z)


MV = np.dtype([('p', '<f4', 3), ('n', 'i1', 3), ('pad', 'i1'), ('c', '<u4'), ('uv', '<f4', 2)])


class ECM:
    """tools/blender export: 'ECM1' (see CarMesh::load in src/data.cpp)"""
    def __init__(self, path):
        b = raw(path); p = 4
        assert b[:4] == b'ECM1', path
        nl, nm, nt = struct.unpack_from('<3I', b, p); p += 12
        self.size = struct.unpack_from('<3f', b, p); p += 12
        self.head = struct.unpack_from('<3f', b, p); p += 12
        self.hub = [struct.unpack_from('<4f', b, p + 16 * k) for k in range(4)]; p += 64
        self.texs = []
        for _ in range(nt):
            role, arg, n = struct.unpack_from('<iiI', b, p); p += 12
            self.texs.append((role, arg, b[p:p + n].decode())); p += n
        self.mats = []
        for _ in range(nm):
            self.mats.append(struct.unpack_from('<iffI', b, p)); p += 16
        self.lods = []
        for _ in range(nl):
            npart, = struct.unpack_from('<I', b, p); p += 4
            parts = {}
            for _ in range(npart):
                kind, vc, ic, dc = struct.unpack_from('<4I', b, p); p += 16
                draws = [struct.unpack_from('<3I', b, p + 12 * d) for d in range(dc)]; p += 12 * dc
                v = np.frombuffer(b, MV, vc, p); p += vc * 28
                idx = np.frombuffer(b, '<u4', ic, p); p += ic * 4
                parts[kind] = (v, idx, draws)
            self.lods.append(parts)


# ------------------------------------------------------------------ the atlas
class Atlas:
    """one square picture: the livery bake on top, a strip below for the board and the colour cells"""
    def __init__(self, size):
        self.S = size
        self.img = Image.new('RGB', (size, size), (0, 0, 0))
        self.strip = size // 8                    # the bottom strip's height
        self.bake_h = size - self.strip
        self.cell = self.strip // 4               # colour cells: 4 rows in the strip
        self.board_w = self.strip * 2             # the (blank) board: 2 x 1 strips
        self.cells = {}
        self.next_cell = 0
        self.regions = {}                         # texture file -> (x0, y0, w, h) in pixels

    def place_bake(self, key, im):
        self.img.paste(im.convert('RGB').resize((self.S, self.bake_h), Image.LANCZOS), (0, 0))
        self.regions[key] = (0, 0, self.S, self.bake_h)

    def place_board(self, key, im):
        im = im.convert('RGB')
        bg = im.getpixel((2, 2))                  # the board's own colour, without the number
        tile = Image.new('RGB', (self.board_w, self.strip), bg)
        self.img.paste(tile, (0, self.bake_h))
        self.regions[key] = (0, self.bake_h, self.board_w, self.strip)

    def colour(self, rgb):
        """uv of the centre of a cell of this colour"""
        rgb = tuple(int(x) for x in rgb)
        if rgb not in self.cells:
            per_row = (self.S - self.board_w) // self.cell
            k = self.next_cell; self.next_cell += 1
            assert k < per_row * 4, 'too many colours'
            x = self.board_w + (k % per_row) * self.cell
            y = self.bake_h + (k // per_row) * self.cell
            self.img.paste(Image.new('RGB', (self.cell, self.cell), rgb), (x, y))
            self.cells[rgb] = ((x + self.cell / 2) / self.S, (y + self.cell / 2) / self.S)
        return self.cells[rgb]

    def remap(self, key, uv):
        x0, y0, w, h = self.regions[key]
        u = np.clip(uv[..., 0], 0.002, 0.998); v = np.clip(uv[..., 1], 0.002, 0.998)
        return np.stack([(x0 + u * w) / self.S, (y0 + v * h) / self.S], -1)


def srgb(c):
    c = np.asarray(c, np.uint64)
    return np.stack([c & 255, (c >> 8) & 255, (c >> 16) & 255], -1)


# ------------------------------------------------------------------ the mesh
def gather(e, lod, folder, atlas, number_tex):
    """the body and doors of one Blender level -> P (n,3,3), N (n,3,3), UV (n,3,2), glass (n,), and the
    board's triangles (for where the number goes)"""
    parts = e.lods[lod]
    P, N, UV, G, board = [], [], [], [], []
    for kind in (PART_BODY, PART_DOOR_L, PART_DOOR_R):
        if kind not in parts:
            continue
        v, idx, draws = parts[kind]
        for m, first, count in draws:
            tex, spec, gloss, fl = e.mats[m]
            if fl & (MAT_INTERIOR | MAT_HELMET | MAT_TYRE):
                continue
            tri = np.asarray(idx[first:first + count], np.int64).reshape(-1, 3)
            p = v['p'][tri].astype(float)
            n = v['n'][tri].astype(float) / 127.0
            n /= np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-6)
            col = srgb(v['c'][tri])
            if tex >= 0 and not (fl & MAT_GLASS):
                role, arg, name = e.texs[tex]
                if fl & MAT_BOARD or role == 3:
                    name = number_tex['board']
                    board.append(p)
                    key = 'board'
                    if key not in atlas.regions:
                        atlas.place_board(key, Image.open(os.path.join(folder, name)))
                else:
                    key = name                            # (the liveries' bakes are the same for both numbers)
                    if key not in atlas.regions:
                        atlas.place_bake(key, Image.open(os.path.join(folder, name)))
                uv = atlas.remap(key, v['uv'][tri])
                if (col < 250).any():
                    print('   (a tinted texture: drawn untinted)', name)
            else:
                uv = np.zeros((len(tri), 3, 2))
                for i in range(len(tri)):
                    for j in range(3):
                        uv[i, j] = atlas.colour(col[i, j])
            P.append(p); N.append(n); UV.append(uv); G.append(np.full(len(tri), bool(fl & MAT_GLASS)))
    P, N, UV, G = (np.concatenate(a) for a in (P, N, UV, G))
    return P, N, UV, G, (np.concatenate(board) if board else None)


def simplify(P, N, UV, target):
    """tools/meshtool/simplify.cpp: quadric edge collapses down to `target` triangles"""
    exe = os.path.join(tempfile.gettempdir(), 'emr_simplify')
    if not os.path.exists(exe):
        subprocess.check_call(['g++', '-O2', '-o', exe, os.path.join(HERE, 'meshtool', 'simplify.cpp')])
    n = len(P)
    if target >= n:
        return P, N, UV
    rec = np.zeros(n * 3, dtype=[('p', '<f4', 3), ('n', '<f4', 3), ('uv', '<f4', 2)])
    rec['p'] = P.reshape(-1, 3); rec['n'] = N.reshape(-1, 3); rec['uv'] = UV.reshape(-1, 2)
    with tempfile.TemporaryDirectory() as d:
        a, b = os.path.join(d, 'in.mesh'), os.path.join(d, 'out.mesh')
        with open(a, 'wb') as f:
            f.write(struct.pack('<ii', n * 3, n * 3)); f.write(rec.tobytes())
            f.write(np.arange(n * 3, dtype='<i4').tobytes())
        subprocess.check_call([exe, a, b, str(target)], stderr=subprocess.DEVNULL)
        data = open(b, 'rb').read()
    vc, ic = struct.unpack_from('<ii', data, 0)
    out = np.frombuffer(data, rec.dtype, vc, 8)
    m = vc // 3
    return (out['p'].astype(float).reshape(m, 3, 3), out['n'].astype(float).reshape(m, 3, 3),
            np.clip(out['uv'].astype(float), 0.001, 0.999).reshape(m, 3, 2))


def level(P, N, UV, G, target_body, target_glass):
    """a lighter level: the body and the glass cut down apart (the glass stays last)"""
    out = []
    for mask, target, is_glass in ((~G, target_body, False), (G, target_glass, True)):
        if mask.sum() == 0 or target <= 0:
            continue
        p, n, uv = simplify(P[mask], N[mask], UV[mask], target)
        out.append((p, n, uv, np.full(len(p), is_glass)))
    return tuple(np.concatenate([o[k] for o in out]) for k in range(4))


# ------------------------------------------------------------------ light and the file
def light(P, N, G):
    """baked light per corner (tools/gen_cars.py Mesh.arrays): -> with the darkening near the ground,
    and without (the PC's 'EMN1' takes the sun back out by the second)"""
    up = 0.50 + 0.30 * (N[..., 2] * 0.5 + 0.5) + 0.30 * np.clip(N @ KEY, 0, 1)
    ao = 0.62 + 0.38 * np.clip(P[..., 2] / 0.28, 0, 1)
    gl = 0.55 + 0.6 * np.clip(N[..., 2], 0, 1) + 0.25 * np.clip(N @ KEY, 0, 1)
    sun = np.where(G[:, None], gl, up)
    return np.clip(np.where(G[:, None], gl, up * ao), 0, 1), sun


def swizzle(pix, w, h):
    out = np.zeros(w * h, np.uint8)
    src = pix.reshape(h, w)
    o = 0
    for by in range(h // 8):
        for bx in range(w // 16):
            out[o:o + 128] = src[by * 8:by * 8 + 8, bx * 16:bx * 16 + 16].reshape(-1)
            o += 128
    return out


def quantise(img):
    q = img.convert('RGB').quantize(colors=256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    pal = q.getpalette()[:768]; pal += [0] * (768 - len(pal))
    return [0xFF000000 | (pal[i * 3 + 2] << 16) | (pal[i * 3 + 1] << 8) | pal[i * 3] for i in range(256)], q


def write(path, lods, tex_img, ts, meta, emx, mirrors, panel_z, pc, nose=None):
    """'EMM1' (Model::load in src/data.cpp): lods [(P, N, UV, G)], glass last in each"""
    P0 = lods[0][0].reshape(-1, 3)
    mn, mx = P0.min(0), P0.max(0)
    centre = (mn + mx) / 2
    scale = np.maximum((mx - mn) / 2, 1e-4)
    pal, q = quantise(tex_img.resize((ts, ts), Image.LANCZOS))
    emn = bytearray(b'EMN1')
    with open(path, 'wb') as f:
        f.write(b'EMM1'); f.write(struct.pack('<I', len(lods)))
        f.write(struct.pack('<3f', *scale)); f.write(struct.pack('<3f', *centre))
        for li, (P, N, UV, G) in enumerate(lods):
            order = np.argsort(G, kind='stable')
            P, N, UV, G = P[order], N[order], UV[order], G[order]
            LT, sun = light(P, N, G)
            vc = len(P) * 3
            f.write(struct.pack('<IIIf', vc, ts if li == 0 else 0, int(G.sum()) * 3, meta[li] if li < 3 else 0.0))
            if li == 0:
                f.write(struct.pack('<256I', *pal))
                f.write(swizzle(np.asarray(q, np.uint8).reshape(-1), ts, ts).tobytes())
            qp = np.clip(np.round((P.reshape(-1, 3) - centre) / scale * 32767), -32767, 32767).astype(np.int16)
            uv16 = np.clip(np.round(UV.reshape(-1, 2) * 32767), 0, 65535).astype(np.uint16)
            g = np.clip(np.round(LT.reshape(-1) * 255), 0, 255).astype(np.uint32)
            rec = np.zeros(vc, dtype=[('u', '<u2'), ('v', '<u2'), ('c', '<u4'), ('x', '<i2'), ('y', '<i2'), ('z', '<i2'), ('pad', '<i2')])
            rec['u'] = uv16[:, 0]; rec['v'] = uv16[:, 1]; rec['c'] = 0xFF000000 | (g << 16) | (g << 8) | g
            rec['x'] = qp[:, 0]; rec['y'] = qp[:, 1]; rec['z'] = qp[:, 2]
            f.write(rec.tobytes())
            if pc:      # normals for the stored (scaled) space, and the sun baked in (taken back out by the game)
                ns = N.reshape(-1, 3) * scale
                ns /= np.maximum(np.linalg.norm(ns, axis=1, keepdims=True), 1e-6)
                r = np.zeros(vc, dtype=[('x', 'i1'), ('y', 'i1'), ('z', 'i1'), ('a', 'u1')])
                qn = np.clip(np.round(ns * 127), -127, 127).astype(np.int8)
                r['x'] = qn[:, 0]; r['y'] = qn[:, 1]; r['z'] = qn[:, 2]
                r['a'] = np.clip(np.round(sun.reshape(-1) / 1.5 * 255), 1, 255).astype(np.uint8)
                emn += r.tobytes()
        f.write(b'EMX1'); f.write(struct.pack('<4fI', *emx))
        if pc:
            f.write(bytes(emn))
        if mirrors:
            f.write(b'EMQ1'); f.write(struct.pack('<I', len(mirrors)))
            for m in mirrors:
                f.write(struct.pack('<5f', *m))
        f.write(b'EMP1'); f.write(struct.pack('<f', panel_z))     # the number's height on the board
        if nose:
            # the hypercar's nose roundel: its centre, the surface's (x, z) normal, the disc's radius and
            # the number's colour -- the plain model's lighter levels may not keep the disc itself, so the
            # game writes the number there as it does on the side boards
            f.write(b'EMZ1'); f.write(struct.pack('<5fI', *nose))
    return [len(l[0]) for l in lods], centre, scale


def nose_roundel(e, folder, board):
    """(x, z, nx, nz, radius, colour) of the nose number roundel on the Blender car's full level, or None:
    the board-textured triangles on the centre line facing up"""
    _, _, _, _, bd = gather(e, 0, folder, Atlas(ATLAS), {'board': board})
    if bd is None:
        return None
    t = bd.reshape(-1, 3, 3)
    c = t.mean(axis=1)
    n = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0])
    n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
    n[n[:, 2] < 0] *= -1                                       # (facing up, whichever way they were wound)
    sel = (np.abs(c[:, 1]) < 0.3) & (n[:, 2] > 0.35)
    if not sel.any():
        return None
    cx, cz = float(c[sel, 0].mean()), float(c[sel, 2].mean())
    nv = n[sel].mean(axis=0); nv[1] = 0; nv /= np.linalg.norm(nv)
    r = float(np.sqrt((t[sel][:, :, 0] - cx) ** 2 + t[sel][:, :, 1] ** 2).max())
    bg = Image.open(os.path.join(folder, board)).convert('RGB').getpixel((2, 2))
    lum = 0.299 * bg[0] + 0.587 * bg[1] + 0.114 * bg[2]
    col = 0xFF141414 if lum > 140 else 0xFFFFFFFF                # (RGBA as the game packs it: a, b, g, r)
    return (cx, cz, float(nv[0]), float(nv[2]), r, col)


def old_lod0_tris(path):
    """the old plain model's level 0 triangles (0: none), kept in tools/plain_budget.txt once read, so a
    second run still knows the old models' size"""
    book = os.path.join(HERE, 'plain_budget.txt')
    key = os.path.relpath(path, ROOT)
    seen = {}
    if os.path.exists(book):
        for line in open(book):
            if line.startswith('#'):
                continue
            k, _, v = line.partition(' ')
            if v.strip():
                seen[k] = int(v)
    if key in seen:
        return seen[key]
    try:
        b = raw(path)
    except FileNotFoundError:
        return 0
    if b[:4] != b'EMM1' or b.find(b'EMP1') >= 0:      # (already one of ours: no old size to go by)
        return 0
    vc, = struct.unpack_from('<I', b, 32)
    seen[key] = vc // 3
    with open(book, 'w') as f:
        f.write('# the old (code-made) plain car models\' level-0 triangles: the budget tools/plain_from_ecm.py keeps to\n')
        for k in sorted(seen):
            f.write(f'{k} {seen[k]}\n')
    return seen[key]


def old_extras(path):
    """what the old plain model had that the Blender car doesn't say: its EMX1 flags, its mirrors (PC)"""
    try:
        b = raw(path)
    except FileNotFoundError:
        return 0, []
    p = 8 + 24
    n, = struct.unpack_from('<I', b, 4)
    for i in range(n):
        vc, ts, gl, m = struct.unpack_from('<IIIf', b, p); p += 16
        if ts:
            p += 1024 + ts * ts
        p += vc * 16
    flags = 0
    if b[p:p + 4] == b'EMX1':
        flags = struct.unpack_from('<I', b, p + 20)[0]; p += 24
    mirrors = []
    i = b.find(b'EMQ1', p)
    if i >= 0:
        k, = struct.unpack_from('<I', b, i + 4)
        mirrors = [struct.unpack_from('<5f', b, i + 8 + 20 * j) for j in range(k)]
    return flags, mirrors


# ------------------------------------------------------------------ the career car's liveries
def career_lvy(base, cid, atlas, uv_map_img_size):
    """livery_<cid>.lvy (Renderer::applyLivery) in the new texture layout: every style's palette indices
    from your liveries in the Blender car's layout (careerlvy_<cid>_<style>.clv), at the _hd size and
    halves. Roles: the clv's colour kinds (1-4: your three paints and the first darkened) kept; its fixed
    colours, the board and the colour cells brought down to the 32 roles the game has."""
    out_dir = os.path.join(ROOT, SET, 'models')
    styles = []
    for s in range(6):
        b = raw(os.path.join(out_dir, f'careerlvy_{cid}_{s}.clv'))
        S, nr = struct.unpack_from('<II', b, 4)
        tab = [struct.unpack_from('<II', b, 12 + i * 8) for i in range(256)]
        ix = np.frombuffer(b, np.uint8, S * S, 12 + 256 * 8).reshape(S, S)
        styles.append((S, tab, ix))
    sizes = [TS[1], TS[1] // 2, TS[1] // 4]
    A = atlas.S
    # the fixed colours every style and the strip use, brought down to the roles left after the 4 kinds
    fixed = []
    for S, tab, ix in styles:
        used = np.unique(ix)
        fixed += [tab[i][1] for i in used if tab[i][0] == 0]
    strip = np.asarray(atlas.img.crop((0, atlas.bake_h, A, A)), np.uint8).reshape(-1, 3)
    fixed_rgb = np.array([[c & 255, (c >> 8) & 255, (c >> 16) & 255] for c in fixed] + list(strip), np.uint8)
    sample = Image.fromarray(fixed_rgb.reshape(1, -1, 3))
    q = sample.quantize(colors=27, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    qp = np.array(q.getpalette()[:27 * 3], np.int32).reshape(-1, 3)

    def nearest(rgb):
        d = ((qp[None, :, :] - np.asarray(rgb, np.int32)[..., None, :]) ** 2).sum(-1)
        return 5 + d.argmin(-1)                  # roles 0 unused, 1-4 the paints, 5.. the fixed colours
    roles = [(0, 0xFF000000)] * 32
    for k in range(1, 5):
        roles[k] = (k, 0xFF000000)
    for i, c in enumerate(qp):
        roles[5 + i] = (0, 0xFF000000 | (int(c[2]) << 16) | (int(c[1]) << 8) | int(c[0]))
    strip_roles = nearest(np.asarray(atlas.img.crop((0, atlas.bake_h, A, A)), np.int32))
    images = []
    for st in range(12):                          # the editor's 12 styles; the Blender car uses style % 6
        S, tab, ix = styles[st % 6]
        kinds = np.array([t[0] for t in tab]); cols = np.array([[t[1] & 255, (t[1] >> 8) & 255, (t[1] >> 16) & 255] for t in tab])
        lut = np.where((kinds >= 1) & (kinds <= 4), kinds, nearest(cols))
        role_img = lut[ix]                         # the Blender car's layout, roles
        full = np.zeros((A, A), np.uint8)
        full[:atlas.bake_h] = np.asarray(Image.fromarray(role_img.astype(np.uint8)).resize((A, atlas.bake_h), Image.NEAREST))
        full[atlas.bake_h:] = strip_roles
        im = Image.fromarray(full)
        for ts in sizes:
            images.append(swizzle(np.asarray(im.resize((ts, ts), Image.NEAREST), np.uint8).reshape(-1), ts, ts))
    path = os.path.join(out_dir, f'livery_{cid}.lvy')
    with open(path, 'wb') as f:
        f.write(b'LVY1'); f.write(struct.pack('<III', 12, len(sizes), 32))
        f.write(struct.pack('<4I', *(sizes + [0])))
        for kind, abgr in roles:
            f.write(struct.pack('<II', kind, abgr))
        for im in images:
            f.write(im.tobytes())
    pack(path)
    return path


# ------------------------------------------------------------------ one car
def build(cid):
    src = CAREER.get(cid, cid)
    cls = 0 if (src in HYPER or src == 'careerhyper') else 1
    # both sets from the Vita's Blender car (HD/cars): the PC's own lighter levels carry no glass (it's
    # painted into the body), and the plain model needs its glass (the tinted / see-through windows,
    # the cockpit view's windscreen wiper). The Vita: its lightest level; the PC: its heaviest (~3.7k)
    folder = os.path.join(ROOT, 'HD', 'cars', src)
    e = ECM(os.path.join(folder, f'{src}.ecm'))
    nl = len(e.lods)
    lod = 0 if PC else nl - 1
    board = next(n for r, a, n in e.texs if r == 3)          # (left blank: the game writes the number)
    atlas = Atlas(ATLAS)
    P, N, UV, G, bd = gather(e, lod, folder, atlas, {'board': board})
    n0 = len(P); ng = int(G.sum())
    # never more than the old plain model's level 0 (the low-memory fallback mustn't grow)
    cap = old_lod0_tris(os.path.join(ROOT, SET, 'models', f'car_{cid}.emm'))
    if cap and n0 > cap:
        P, N, UV, G = level(P, N, UV, G, cap - ng, ng)
        n0 = len(P)
    l1 = level(P, N, UV, G, int((n0 - ng) * L1_SHARE), max(ng // 2, 12))
    l2 = level(P, N, UV, G, L2_TRIS, min(ng, 16))
    # the number: on the board's left-hand face (the game mirrors it to the right)
    if bd is not None:
        pts = bd.reshape(-1, 3)
        left = pts[pts[:, 1] > 0]
        if len(left) == 0:
            left = pts
        panel_x, panel_y, panel_z = float(left[:, 0].mean()), float(left[:, 1].max()) + 0.012, float(left[:, 2].mean())
    else:
        panel_x, panel_y, panel_z = 0.0, 1.0, 0.36 if cls == 0 else 0.56
    nose = nose_roundel(e, folder, board) if cls == 0 else None
    cab_x = e.head[0] - EYE_X[cls]
    h = e.hub
    old = os.path.join(ROOT, SET, 'models', f'car_{cid}.emm')
    flags, mirrors = old_extras(old)
    emx = (h[0][0], h[2][0], (abs(h[0][1]) + abs(h[2][1])) / 2, 0.0, flags)
    lods = [(P, N, UV, G), l1, l2]
    res = {}
    for hd in (False, True):
        path = os.path.join(ROOT, SET, 'models', f'car_{cid}{"_hd" if hd else ""}.emm')
        tris, centre, scale = write(path, lods, atlas.img, TS[1 if hd else 0], (cab_x, panel_y, panel_x),
                                    emx, mirrors, panel_z, PC, nose)
        res[hd] = os.path.getsize(path)
        pack(path)
    atlas.img.save(os.path.join(tempfile.gettempdir(), f'emr_plain_{SET}_{cid}.png'))
    if cid in CAREER:
        career_lvy(src, cid, atlas, TS[1])
    print(f'{SET} {cid:18s} from {src} level {lod}: {tris} triangles, {len(atlas.cells)} colour cells, '
          f'{res[False] // 1024} KB / {res[True] // 1024} KB (_hd), number at x {panel_x:.2f} y {panel_y:.2f} z {panel_z:.2f}')


def main():
    ids = sys.argv[1:] or (HYPER + GT3 + list(CAREER))
    for cid in ids:
        build(cid)


if __name__ == '__main__':
    main()
