#!/usr/bin/env python3
"""Your career car's liveries for its Blender model:
    python3 tools/gen_career_liveries.py
The career cars are drawn with a Blender car's model (CAREER_BASE: the hypercar with the Montagne MA-27's,
the LMGT3 with the Woking W720's), so their liveries are painted here in that car's own texture layout:
the same painter as tools/export_designs.py (gen_cars.livery + hd_details, the car's length and shape),
in each career style with three key colours that the game swaps for your three colours, and no sponsors.
One file per class and style, DATA/models/careerlvy_<class>_<style>.clv (FLZ1-packed by tools/pack_files.py):
    'CLV1', u32 size, u32 roles, then 256 x (u32 kind, u32 abgr) -- kind 0 a fixed colour, 1-3 your
    colours A-C, 4 colour A darkened (shut lines) -- then size x size colour indices, top row first.
Written for the Vita (HD/models, 1024 px) and the PC (PC/models, 2048 px). Also DATA/models/board_digits.png:
the number boards' digits 0-9 side by side (white on black), for the game to put your number on its board.
"""
import os, sys, struct, subprocess
sys.argv = [sys.argv[0], '--pc']
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np
from PIL import Image, ImageDraw, ImageFont
import gen_wec as W
from gen_wec import G, B, Paint

CAREER_BASE = {'careerhyper': 'careerhyper', 'careergt3': 'careergt3'}  # (src/render.cpp: your cars' own Blender models)
STYLES = G.STYLES[:6]                                                     # (src/career.h: LIVERY_STYLES)
types = W.car_types()
# (record each loft's rings, as tools/export_designs.py does: a wing hung behind the tail is measured to the body)
_loft = G.Mesh.loft
def _rec_loft(self, rings, *a, **k):
    r = _loft(self, rings, *a, **k)
    self.lofts = getattr(self, 'lofts', []) + [dict(rings=np.array(rings, float))]
    return r
G.Mesh.loft = _rec_loft
cars = {c['id']: c for c in G.read_cars()}


def base_layout(cid):
    """the base car's spec and length exactly as tools/export_designs.py sizes them"""
    c = cars[cid]
    rule = types.get(c['id'], 'GT3' if not c['hyper'] else 'LMDh')
    spec = G.car_spec(dict(c, id=G.REF_ALIAS.get(c['id'], c['id'])) if c['id'] in G.REF_ALIAS else c)
    spec = W.apply_rules(spec, rule)
    spec = B.proto_spec(c['id'], spec, rule) if c['hyper'] else B.gt_spec(c['id'], spec)
    target = c['L']
    for it in range(3):
        if rule != 'GT3': G.HY_AXLES = W.proto_axles(spec['L'], rule)
        spec['axles'] = G.HY_AXLES if c['hyper'] else B.gt_axles(spec)
        m_ = (B.build_proto if c['hyper'] else B.build_gt)(spec, -1)
        P = m_.arrays()[0].reshape(-1, 3)
        x_rear = P[:, 0].min()
        if spec.get('wing_back'):
            x_rear = m_.lofts[0]['rings'][:, :, 0].min()
        over = (P[:, 0].max() - x_rear) - target
        if abs(over) < 0.002: break
        spec['L'] = spec['L'] - over
    if rule != 'GT3': G.HY_AXLES = W.proto_axles(spec['L'], rule)
    spec['axles'] = G.HY_AXLES if c['hyper'] else B.gt_axles(spec)
    if not c['hyper']: spec['bonnet_x'] = spec['axles'][0] - 0.05
    spec['no_panel'] = True
    return spec


def rgbt(col):
    return G.rgb(col)             # (the painter's own rounding)


def main():
    files = []
    for career, base in CAREER_BASE.items():
        spec = base_layout(base)
        cc = dict(cars[career], L=spec['L'], hyper=cars[base]['hyper'])
        KA, KB, KC = G.KEY_A, G.KEY_B, G.KEY_C
        keys = {rgbt(KA): 1, rgbt(KB): 2, rgbt(KC): 3}
        for f in (0.55, 0.6):                   # colour A darkened: the shut lines (hd_details 0.55, the old set 0.6)
            keys[rgbt(G.mix(KA, (0, 0, 0), f))] = 4
        for folder, S in (('HD', 1024), ('PC', 2048)):
            for si, st in enumerate(STYLES):
                p = Paint(cc['L'], S=S)
                sp = dict(spec, style=st, second=KB, accent=KC)
                G.livery(p, dict(cc, colour=KA), sp, cc['hyper'])
                G.hd_details(p, dict(cc, colour=KA), sp, cc['hyper'])
                # the base car's sponsor stickers point into the right half of the swatch row: your colour A there,
                # so they melt into the bodywork (your car carries no other team's sponsors)
                p.d.rectangle([S // 2, G.TOP_V[1] * S + 2, S, S], fill=G.rgb(KA))
                a = np.asarray(p.img.convert('RGB'), np.uint8).reshape(-1, 3)
                cols, inv = np.unique(a, axis=0, return_inverse=True)
                assert len(cols) <= 256, (career, st, len(cols))
                tab = [(0, 0)] * 256
                for k, col in enumerate(tuple(int(x) for x in cc_) for cc_ in cols):
                    tab[k] = (keys.get(col, 0), 0xFF000000 | (col[2] << 16) | (col[1] << 8) | col[0])
                path = os.path.join(G.ROOT, folder, 'models', f'careerlvy_{career}_{si}.clv')
                with open(path, 'wb') as f:
                    f.write(b'CLV1'); f.write(struct.pack('<II', S, len(cols)))
                    for kind, abgr in tab: f.write(struct.pack('<II', kind, abgr))
                    f.write(inv.reshape(-1).astype(np.uint8).tobytes())
                files.append(os.path.relpath(path, G.ROOT))
                print(career, folder, st, len(cols), 'colours')
                if folder == 'PC' and os.environ.get('EMR_PREVIEW'):
                    p.img.save(os.path.join(os.environ['EMR_PREVIEW'], f'careerlvy_{career}_{si}.png'))
    # the board digits: tall and narrow like the Blender cars' boards (white on black, 10 cells of 96 x 192)
    font = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', 400)
    CW, CH = 96, 192
    strip = Image.new('L', (CW * 10, CH), 0)
    for d in range(10):
        g = Image.new('L', (400, 480), 0)
        ImageDraw.Draw(g).text((200, 240), str(d), font=font, fill=255, anchor='mm')
        g = g.crop(g.getbbox()).resize((CW - 8, CH - 8), Image.LANCZOS)
        strip.paste(g, (d * CW + 4, 4))
    for folder in ('HD', 'PC'):
        path = os.path.join(G.ROOT, folder, 'models', 'board_digits.png')
        strip.convert('RGB').save(path, optimize=True)
        print('board digits', path)
    subprocess.run([sys.executable, os.path.join(G.ROOT, 'tools', 'pack_files.py')] + files, cwd=G.ROOT, check=True)


if __name__ == '__main__':
    main()
