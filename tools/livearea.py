"""The Vita's LiveArea pictures for EMR HD: icon0.png (128x128, shown in a circle), the LiveArea
background (840x500) and the start gate (280x158). EMR HD's look (F1 2011 style): a deep blue sky to the
pale haze at the horizon, the sun with its glare and lens flare, the car on the asphalt with its soft
shadow. The car is one of the Blender-built hypercars (Ardenza 499), rendered on a transparent background.

  python3 tools/livearea.py <dir with la_34.png la_side.png la_icon.png> vita/sce_sys
"""
import sys, numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ART, OUT = sys.argv[1], sys.argv[2]
FB = '/usr/share/fonts/truetype/google-fonts/ofl/montserrat/Montserrat-Italic[wght].ttf'
def font(size, weight=800):
    f = ImageFont.truetype(FB, size)
    try: f.set_variation_by_axes([weight])
    except Exception: pass
    return f
ACC = (255, 60, 40); GT = (255, 150, 30)

def cutout(name):
    import os
    if os.path.exists(f'{ART}/{name}.png'):          # a Blender render with a transparent background
        im = Image.open(f'{ART}/{name}.png').convert('RGBA')
        return im.crop(im.getbbox())
    a = np.array(Image.open(f'{ART}/{name}.ppm').convert('RGB')).astype(int)
    key = (a[..., 0] > 200) & (a[..., 1] < 90) & (a[..., 2] > 200)
    al = Image.fromarray(np.where(key, 0, 255).astype('uint8')).filter(ImageFilter.MinFilter(3)).filter(ImageFilter.GaussianBlur(0.6))
    rgb = a.copy(); m = (rgb[..., 0] > rgb[..., 1] + 60) & (rgb[..., 2] > rgb[..., 1] + 60)
    rgb[m] = rgb[m][:, [1, 1, 1]]                       # no magenta fringe
    im = Image.fromarray(rgb.astype('uint8')).convert('RGBA'); im.putalpha(al)
    return im.crop(im.getbbox())

def night(w, h, horizon):
    # the sky from deep blue to the last of the sunset on the horizon, the track below
    y = np.linspace(0, 1, h)[:, None]
    hz = horizon / h
    top, mid, glow = np.array([8, 10, 24]), np.array([24, 22, 58]), np.array([150, 60, 40])
    sky = np.where(y < hz, top + (mid - top) * (y / hz) ** 1.3 + (glow - mid) * np.clip((y / hz) ** 6, 0, 1), 0)
    ground = np.where(y >= hz, np.array([16, 16, 22]) * (1 - 0.4 * (y - hz) / (1 - hz)), 0)
    img = np.repeat((sky + ground)[:, None, :], w, 1)
    return Image.fromarray(np.clip(img, 0, 255).astype('uint8')).convert('RGBA')

def streaks(im, y0, y1, n, seed):
    # the long exposure of the cars' lights through a corner at night
    rng = np.random.default_rng(seed); d = ImageDraw.Draw(im, 'RGBA'); w, h = im.size
    for k in range(n):
        y = y0 + (y1 - y0) * k / max(1, n - 1) + rng.uniform(-4, 4)
        col = (255, 60, 40) if k % 3 else (255, 240, 220)
        for g in range(3, 0, -1):
            d.line([(-20, y + 40), (w * 0.55, y + 6), (w + 20, y - 26)], fill=col + (40 * (4 - g),), width=g * 2)
    return im.filter(ImageFilter.GaussianBlur(0.5))

def shadow(car, blur=6):
    s = Image.new('RGBA', car.size, (0, 0, 0, 0)); s.putalpha(car.split()[3].point(lambda v: v * 0.7))
    return s.filter(ImageFilter.GaussianBlur(blur))

def place(dst, car, x, y, wpx):
    k = wpx / car.width; c = car.resize((int(car.width * k), int(car.height * k)), Image.LANCZOS)
    dst.alpha_composite(shadow(c), (x + 6, y + 8)); dst.alpha_composite(c, (x, y))

def text(d, xy, s, f, fill, stroke=0, anchor='la'):
    d.text(xy, s, font=f, fill=fill, stroke_width=stroke, stroke_fill=(0, 0, 0, 200), anchor=anchor)

def save8(im, path):
    # the Vita wants 8-bit palettised PNGs
    im.convert('RGB').quantize(256, method=Image.MEDIANCUT, dither=Image.FLOYDSTEINBERG).save(path, optimize=True)


HD = (230, 30, 40)

def day(w, h, horizon, sun):
    # the F1 2011 sky: deep blue overhead to the pale haze at the horizon, a warm glow round the sun; asphalt below
    y = np.linspace(0, 1, h)[:, None, None]; x = np.linspace(0, 1, w)[None, :, None]
    hz = horizon / h
    zen, haze = np.array([28, 78, 168]), np.array([196, 214, 232])
    t = np.clip(1 - y / hz, 0, 1) ** 0.55
    sky = haze + (zen - haze) * t
    sx, sy = sun[0] / w, sun[1] / h
    dist = np.sqrt(((x - sx) * w / h) ** 2 + (y - sy) ** 2)
    sky = sky + (np.array([255, 250, 235]) - sky) * np.clip(np.exp(-dist * 3.2) * 0.85, 0, 1)
    road = np.array([70, 72, 78]) - np.array([28, 28, 28]) * np.clip((y - hz) / (1 - hz), 0, 1)
    img = np.where(y < hz, sky, road + 0 * x)
    return Image.fromarray(np.clip(img, 0, 255).astype('uint8')).convert('RGBA')

def kerb(im, y, h, seed=0):
    # a red and white kerb along the horizon line
    d = ImageDraw.Draw(im); w = im.width; k = 0
    for x in range(-seed, w, 24):
        d.rectangle([x, y, x + 24, y + h], fill=(220, 30, 35) if k % 2 else (240, 240, 240)); k += 1

def glare(im, sx, sy, scale=1.0):
    # the sun in the lens: halo, disc, a thin streak and ghosts through the middle of the picture
    w, h = im.size
    lay = Image.new('RGBA', im.size, (0, 0, 0, 0)); d = ImageDraw.Draw(lay)
    def blob(x, y, r, col, a):
        g = Image.new('RGBA', im.size, col + (0,)); ImageDraw.Draw(g).ellipse([x - r, y - r, x + r, y + r], fill=col + (int(a * 255),))
        lay.alpha_composite(g.filter(ImageFilter.GaussianBlur(r * 0.45)))
    blob(sx, sy, 170 * scale, (255, 244, 215), 0.70)
    blob(sx, sy, 70 * scale, (255, 252, 240), 1.0)
    blob(sx, sy, 22 * scale, (255, 255, 250), 1.0)
    st = Image.new('RGBA', im.size, (255, 230, 190, 0))
    ImageDraw.Draw(st).rectangle([sx - 260 * scale, sy - 2 * scale, sx + 260 * scale, sy + 2 * scale], fill=(255, 230, 190, 150))
    lay.alpha_composite(st.filter(ImageFilter.GaussianBlur(2 * scale)))
    cx, cy = w * 0.5, h * 0.55
    for k, r, col, a in ((0.55, 12, (255, 190, 90), 0.35), (0.85, 26, (120, 200, 255), 0.22), (1.25, 9, (170, 255, 150), 0.35), (1.6, 34, (255, 150, 70), 0.18)):
        blob(sx + (cx - sx) * k, sy + (cy - sy) * k, r * scale, col, a)
    im.alpha_composite(lay)
    return im

def ground_shadow(dst, car, x, y, wpx, dx, dy):
    # the soft shadow under the car, pushed away from the sun
    k = wpx / car.width; c = car.resize((int(car.width * k), int(car.height * k)), Image.LANCZOS)
    a = np.array(c.split()[3]).astype(float)
    rows = np.where(a.max(1) > 40)[0]
    bottom = rows.max() if len(rows) else c.height - 1
    sh = Image.new('L', (c.width, max(8, c.height // 5)), 0)
    ImageDraw.Draw(sh).ellipse([c.width * 0.04, 0, c.width * 0.96, sh.height - 1], fill=170)
    sh = sh.filter(ImageFilter.GaussianBlur(max(3, c.width // 40)))
    s = Image.new('RGBA', sh.size, (0, 0, 0, 0)); s.putalpha(sh)
    dst.alpha_composite(s, (int(x + dx), int(y + bottom - sh.height * 0.55 + dy)))
    dst.alpha_composite(c, (x, y))

def badge(d, xy, s, f, pad=(10, 4), anchor='la'):
    # "HD" in a red badge
    x0, y0, x1, y1 = d.textbbox(xy, s, font=f, anchor=anchor)
    d.rounded_rectangle([x0 - pad[0], y0 - pad[1], x1 + pad[0], y1 + pad[1]], radius=max(3, (y1 - y0) // 6), fill=HD + (255,))
    d.text(xy, s, font=f, fill=(255, 255, 255), anchor=anchor)

hyper, hyper_side, hyper34 = cutout('la_icon'), cutout('la_side'), cutout('la_34')   # one of the new hypercars (Blender)

# ---- the LiveArea background, 840x500: the title top left, the car below it, the sun top right
bg = day(840, 500, 300, (690, 120))
kerb(bg, 300, 7)
glare(bg, 690, 120, 1.0)
ground_shadow(bg, hyper34, 40, 222, 560, -40, 14)
d = ImageDraw.Draw(bg)
text(d, (36, 22), 'EMR', font(96), (255, 255, 255), 3)
badge(d, (262, 34), 'HD', font(64))
text(d, (40, 128), 'ENDURANCE MOTOR RACING', font(26, 700), (255, 255, 255), 2)
d.rectangle([40, 166, 330, 170], fill=HD); d.rectangle([330, 166, 470, 170], fill=GT)
text(d, (40, 178), 'FIA WEC 2027  ·  HYPERCAR  ·  LMGT3', font(18, 600), (255, 255, 255), 1)
save8(bg, f'{OUT}/livearea/contents/bg.png')

# ---- the start gate, 280x158
st = day(280, 158, 92, (240, 22))
kerb(st, 92, 3)
glare(st, 240, 22, 0.35)
ground_shadow(st, hyper_side, 8, 58, 264, -10, 6)
d = ImageDraw.Draw(st)
text(d, (12, 4), 'EMR', font(36), (255, 255, 255), 2)
badge(d, (104, 10), 'HD', font(24), pad=(6, 3))
text(d, (14, 44), 'ENDURANCE MOTOR RACING', font(11, 700), (255, 255, 255), 1)
save8(st, f'{OUT}/livearea/contents/startup.png')

# ---- the icon, 128x128 (the Vita shows it in a circle: everything within ~58 px of the middle)
ic = day(128, 128, 80, (98, 26))
kerb(ic, 80, 2)
glare(ic, 98, 26, 0.18)
ground_shadow(ic, hyper, 14, 30, 100, -4, 3)
d = ImageDraw.Draw(ic)
text(d, (64, 6), 'EMR', font(24), (255, 255, 255), 2, anchor='ma')
badge(d, (64, 96), 'HD', font(22), pad=(7, 2), anchor='ma')
save8(ic, f'{OUT}/icon0.png')
print('ok')
