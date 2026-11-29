"""EMR HD's boot intro cards, prerendered: the CODE 4 Studios logo and the engine card ("Powered by the
Formula Legends Engine"). Each is a 512 x 512 TEX1 texture (256 colours, swizzled, the same format as
DATA/tex/*.tex) on pure black at its edges, so the game draws it centred on a black screen (pixel for
pixel on the Vita's 544-line screen) and only fades it in and out (intro.cpp, the logo intro).

  python3 tools/gen_intro_cards.py [preview dir]   ->  DATA/intro/code4.tex, DATA/intro/engine.tex
"""
import os, struct, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

sys.path.insert(0, os.path.dirname(__file__))
from build_models import swizzle, quantise

ROOT = os.path.join(os.path.dirname(__file__), '..')
OUT = os.path.join(ROOT, 'DATA', 'intro')
PREVIEW = sys.argv[1] if len(sys.argv) > 1 else None
FONT = '/usr/share/fonts/truetype/google-fonts/ofl/montserrat/Montserrat[wght].ttf'
S = 512
RED = (225, 30, 40)


def font(size, weight):
    f = ImageFont.truetype(FONT, size)
    try:
        f.set_variation_by_axes([weight])
    except Exception:
        pass
    return f


def backdrop(glow=(18, 26, 48)):
    # black, a faint cool glow in the middle, pure black at every edge (it sits on a black screen)
    y, x = np.mgrid[0:S, 0:S].astype(float)
    d = np.sqrt(((x - S / 2) / (S / 2)) ** 2 + ((y - S / 2) / (S / 2.6)) ** 2)
    k = np.clip(1 - d, 0, 1) ** 2
    img = np.array(glow, float)[None, None, :] * k[..., None]
    return Image.fromarray(img.astype('uint8')).convert('RGBA')


def spaced(d, cx, y, text, f, fill, track):
    # a line of capitals with extra letter spacing, centred on cx
    widths = [d.textlength(ch, font=f) for ch in text]
    total = sum(widths) + track * (len(text) - 1)
    x = cx - total / 2
    for ch, w in zip(text, widths):
        d.text((x, y), ch, font=f, fill=fill)
        x += w + track


def shine(im, text_layer, top, bottom):
    # brushed-metal light on the big letters: brighter at the top, a soft band across the middle
    a = np.array(text_layer.split()[3]).astype(float) / 255
    y = np.arange(S)[:, None].astype(float)
    t = np.clip((y - top) / max(1, bottom - top), 0, 1)
    lum = 255 - 70 * t + 40 * np.exp(-((t - 0.45) / 0.12) ** 2)
    rgb = np.clip(np.broadcast_to(lum[..., None], (S, S, 1)) * np.array([0.97, 0.98, 1.0]), 0, 255)
    layer = Image.fromarray(np.dstack([rgb, a * 255]).astype('uint8'), 'RGBA')
    glow = Image.new('RGBA', im.size, (120, 150, 210, 0))
    glow.putalpha(text_layer.split()[3].point(lambda v: v * 0.45).filter(ImageFilter.GaussianBlur(10)))
    im.alpha_composite(glow)
    im.alpha_composite(layer)


def code4():
    im = backdrop()
    # the "4" emblem: a red chevron under the wordmark
    em = Image.new('RGBA', im.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(em)
    d.polygon([(206, 300), (256, 334), (306, 300), (306, 314), (256, 348), (206, 314)], fill=RED + (255,))
    im.alpha_composite(em.filter(ImageFilter.GaussianBlur(0.6)))
    # the wordmark
    tl = Image.new('RGBA', im.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(tl)
    f = font(118, 800)
    d.text((S / 2, 232), 'CODE 4', font=f, fill=(255, 255, 255, 255), anchor='ms')
    shine(im, tl, 150, 235)
    d = ImageDraw.Draw(im)
    d.rectangle([150, 252, 362, 254], fill=RED)
    spaced(d, S / 2, 262, 'STUDIOS', font(26, 500), (215, 220, 232), 14)
    return im


def engine():
    im = backdrop((14, 22, 40))
    d = ImageDraw.Draw(im)
    spaced(d, S / 2, 176, 'POWERED BY THE', font(16, 500), (150, 158, 176), 7)
    tl = Image.new('RGBA', im.size, (0, 0, 0, 0))
    dt = ImageDraw.Draw(tl)
    dt.text((S / 2, 262), 'FORMULA', font=font(64, 800), fill=(255, 255, 255, 255), anchor='ms')
    dt.text((S / 2, 322), 'LEGENDS', font=font(64, 800), fill=(255, 255, 255, 255), anchor='ms')
    shine(im, tl, 205, 325)
    d = ImageDraw.Draw(im)
    d.rectangle([186, 340, 326, 342], fill=RED)
    spaced(d, S / 2, 352, 'ENGINE', font(24, 600), (215, 220, 232), 16)
    return im


def write_tex(im, path):
    palette, pix = quantise(im.convert('RGB'))
    with open(path, 'wb') as f:
        f.write(b'TEX1' + struct.pack('<III', S, 0, 0))
        f.write(struct.pack('<256I', *palette))
        f.write(swizzle(pix.reshape(-1), S, S).tobytes())


os.makedirs(OUT, exist_ok=True)
for name, make in (('code4', code4), ('engine', engine)):
    im = make()
    write_tex(im, os.path.join(OUT, name + '.tex'))
    if PREVIEW:
        os.makedirs(PREVIEW, exist_ok=True)
        im.convert('RGB').save(os.path.join(PREVIEW, name + '.png'))
print('ok')
