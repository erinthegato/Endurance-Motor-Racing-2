"""New car bodies for Endurance Motor Racing 2.0, built in code to the 2027 regulations (tools/gen_wec.py
sizes them, paints them and writes the models; this file only makes the shapes).

Prototypes (Le Mans Hypercar and LMDh):
  * a low pointed nose between two tall fender pods (a deep channel down the middle), each pod carrying
    its headlights (>= 400 mm, Art. 3.1.7) and, over the front wheels, the compulsory cut-outs
    (LMDh Art. 3.4.2.6; louvres on the LMH cars too)
  * real wheel arches: the sides end at the arch line, so the wheels show
  * sculpted sidepods with an undercut between the axles
  * a teardrop canopy over the single central seat; a roof scoop on some
  * an engine-cover fin (LMDh: its top edge at 1050-1060 mm, Art. 3.10), a full-width rear wing on
    swan-neck mounts, end plates or a central pylon, a diffuser with strakes
  * the LMDh rear tyre fairings (Art. 3.5.4 f) behind the rear wheels
  * each make its own nose, fender height, light signature and wing mount
LMGT3 (production-based coupes): a body to the belt line with flared arches, a glass house with
windscreen, side windows and rear glass, and the layout's proportions:
  * 'front' engine (long bonnet, cabin back, fastback), 'mid' engine (short nose, cabin forward,
    long rear deck), 'rear' engine (rounded, sloping tail, round lamps)
  * splitter, canards, bonnet vents, side skirts, diffuser, a swan-neck wing high at the back

Axes: +X forward, +Y left, +Z up, metres, origin on the ground under the middle of the car.
"""
import numpy as np
import gen_cars as G
from gen_cars import Mesh, curve, sstep

R_TYRE = 0.355          # 71 cm tyres (both classes, near enough: GT3 fronts 68 cm)

# PC edition: the top level of detail (lod -1) is built denser still (tools/gen_wec.py --pc -> PC/models):
# twice the stations along the body, the cross-sections' curved upper half subdivided (rounder),
# a finer canopy. The Vita's set (HD/models) is unchanged.
PCSET = False


def smooth_half(half, start, k=2):
    """Catmull-Rom subdivision of a half profile's points from `start` on (the curved upper body):
    k-1 new points between each pair, on a smooth curve through the old ones (the old ones are kept)"""
    if k < 2 or len(half) - start < 3:
        return half
    P = [np.array(p, float) for p in half]
    out = [tuple(p) for p in half[:start]]
    for i in range(start, len(P) - 1):
        p0 = P[max(i - 1, start)]; p1 = P[i]; p2 = P[i + 1]; p3 = P[min(i + 2, len(P) - 1)]
        for j in range(k):
            t = j / k
            q = 0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t + (-p0 + 3 * p1 - 3 * p2 + p3) * t ** 3)
            out.append((float(q[0]), float(q[1])))
    out.append(tuple(P[-1]))
    return out


def arch_z(x, axles, base):
    """the top of the wheel arch opening at x (base where there is no wheel)"""
    z = base
    for ax in axles:
        dx = abs(x - ax)
        r = R_TYRE + 0.06
        if dx < r:
            z = max(z, R_TYRE + np.sqrt(r * r - dx * dx) * 0.92)
    return z


def in_arch(x, axles):
    return any(abs(x - ax) < R_TYRE + 0.06 for ax in axles)


def stations(xf, xr, axles, n_body, extra=()):
    """x stations from nose to tail: evenly spaced plus the arch edges (so the openings stay sharp)"""
    xs = list(np.linspace(xf, xr, n_body))
    for ax in axles:
        r = R_TYRE + 0.06
        for d in (-r - 0.012, -r + 0.012, -r * 0.7, -r * 0.35, 0.0, r * 0.35, r * 0.7, r - 0.012, r + 0.012):
            xs.append(ax + d)
    xs += list(extra)
    xs = sorted(set(round(x, 4) for x in xs if xr <= x <= xf), reverse=True)
    return xs


def mirror_ring(x, half):
    """half profile (y >= 0) from the bottom middle round the side to the top middle -> closed ring"""
    ring = [(x, y, z) for y, z in half] + [(x, -y, z) for y, z in half[-2:0:-1]]
    return np.array(ring)


# ====================================================================== prototypes
PROTO = {
    #                nose  fend  rfend  pod    canopy scoop  fin    wing     lights
    'ardenza499':    (0.24, 0.84, 0.86, 0.74, 1.00, True,  True,  'swan',  'bar'),
    'kaizen10':      (0.27, 0.86, 0.88, 0.80, 1.00, True,  True,  'end',   'bar'),
    'lionne9x9':     (0.25, 0.88, 0.90, 0.76, 0.98, False, False, 'swan',  'claw'),
    'ashcombevalkyr':(0.22, 0.90, 0.92, 0.70, 1.00, True,  True,  'pylon', 'twin'),
    'regalvr8':      (0.28, 0.80, 0.84, 0.82, 1.00, True,  True,  'end',   'bar'),
    'isarmh8':       (0.26, 0.82, 0.84, 0.80, 1.00, True,  True,  'swan',  'twin'),
    'montagne27':    (0.25, 0.81, 0.85, 0.78, 1.00, True,  True,  'swan',  'line'),
    'origingx01':    (0.27, 0.80, 0.83, 0.80, 1.00, True,  True,  'end',   'bar'),
    'wokingw1':      (0.24, 0.83, 0.86, 0.76, 1.00, True,  True,  'swan',  'twin'),
    'dearbornlmdh':  (0.28, 0.82, 0.85, 0.82, 1.00, True,  True,  'end',   'bar'),
    'careerhyper':   (0.26, 0.82, 0.87, 0.80, 1.00, True,  True,  'end',   'bar'),    # your LMDh: end-plate wing
}


# per make, the plan view: the nose's half width at the tip and the waist's (between the axles), metres
PROTO_PLAN = {
    'ardenza499': (0.55, 0.85), 'kaizen10': (0.62, 0.90), 'lionne9x9': (0.48, 0.79), 'ashcombevalkyr': (0.44, 0.74),
    'regalvr8': (0.64, 0.93), 'isarmh8': (0.58, 0.87), 'montagne27': (0.50, 0.84), 'origingx01': (0.60, 0.90),
    'wokingw1': (0.52, 0.80), 'dearbornlmdh': (0.66, 0.92), 'careerhyper': (0.54, 0.83),
}


# per make, the body's own shape (so the cars differ in more than the livery), after each one's real car:
#   can_k   canopy height (x the rule set's canopy height; <= 1: the rule's cap)
#   can_w   canopy width (x the base teardrop)
#   crown   the canopy's top in side view (an exponent): < 1 flatter and fuller, > 1 a rounder bubble that falls away sooner
#   peak    the crown's x shift (m, + forward)          tail  the canopy's tail (> 1 longer, higher fastback)
#   sect    the canopy's section: 2 an ellipse, > 2 fuller shoulders (a bubble), < 2 a narrower, peaked top
#   intake  sidepod intake ahead of the rear wheels: 'none', 'scoop' (on the pod top), 'slot' (in its flank)
#   rbulge  the plan width just ahead of the rear wheels (x the full width; lower: a pinched waist, bulging haunch)
#   rfx     the rear fender crest's peak, m behind the rear axle      wing2  two-tier rear wing with fences
#   airbox  a tall roof airbox over the driver's head (in place of the small roof scoop)
HYPER_SHAPE = {
    #                   can_k  can_w crown peak   tail  sect  intake    rbulge rfx   wing2  airbox
    'ardenza499':     (1.00, 0.93, 0.70, 0.10,  1.20, 2.2, 'slot',   0.88,  0.15, False, False),  # 499P: low, long, flat canopy
    'kaizen10':       (1.00, 1.00, 1.15, 0.02,  0.95, 2.0, 'scoop',  0.95,  0.00, False, True),   # GR010: tall, peaked, roof airbox
    'lionne9x9':      (1.00, 1.06, 1.45, -0.10, 0.85, 2.6, 'none',   0.84,  0.20, False, False),  # 9X8: smooth bubble, big haunches
    'ashcombevalkyr': (1.00, 1.10, 1.40, 0.03,  0.85, 3.0, 'slot',   0.80,  0.05, True,  False),  # Valkyrie: teardrop, pinched waist
    'regalvr8':       (1.00, 0.96, 0.60, 0.04,  1.25, 2.0, 'slot',   0.97,  -0.05, False, False), # V-Series.R: upright, flat top
    'isarmh8':        (1.00, 1.00, 1.00, -0.06, 1.00, 2.2, 'scoop',  0.90,  0.10, False, False),  # M Hybrid V8
    'montagne27':     (1.00, 1.03, 1.20, 0.00,  0.95, 2.4, 'scoop',  0.92,  0.00, False, False),  # A424
    'origingx01':     (1.00, 0.97, 0.80, 0.02,  1.10, 2.0, 'slot',   0.95,  -0.03, False, False),
    'wokingw1':       (1.00, 0.98, 1.50, -0.12, 0.85, 2.6, 'scoop',  0.86,  0.15, False, False),
    'dearbornlmdh':   (1.00, 1.02, 0.65, 0.06,  1.15, 2.0, 'slot',   0.96,  0.00, False, False),
    # (your LMDh, on the MA-27's proportions: a flatter, longer canopy set a little forward, intakes cut into
    #  the pod flanks in place of the MA-27's scoops, a pinched waist into fuller rear haunches)
    'careerhyper':    (1.00, 1.00, 0.90, 0.05,  1.10, 2.2, 'slot',   0.89,  0.10, False, False),
}


def proto_spec(cid, spec, rule):
    nose, fend, rfend, pod, can, scoop, fin, wing, lights = PROTO.get(cid, PROTO['careerhyper'])
    spec['nose_w'], spec['waist'] = PROTO_PLAN.get(cid, PROTO_PLAN['careerhyper'])
    (spec['can_k'], spec['can_w'], spec['crown'], spec['peak'], spec['tail'], spec['sect'], spec['intake'],
     spec['rbulge'], spec['rfx'], spec['wing2'], spec['airbox']) = HYPER_SHAPE.get(cid, HYPER_SHAPE['careerhyper'])
    r = dict(rule=rule, nose_h=nose, fend_h=fend, rfend_h=rfend, pod=pod, canopy_k=can, scoop=scoop, fin=fin,
             wing_mount=wing, lights=lights)
    if rule == 'LMDh':
        r['fin'] = True                                  # LMDh: the fin is part of the common bodywork
        r['fin_top'] = 1.052                             # Art. 3.10: top edge 1050-1060 mm
    else:
        r['fin_top'] = min(spec.get('fin') or 1.08, 1.10)
    spec.update(r)
    return spec


def proto_fns(spec):
    L = spec['L']; xf = L / 2; xr = -L / 2
    fa, ra = spec['axles']
    nh, fh, rh, pod = spec['nose_h'], spec['fend_h'], spec['rfend_h'], spec['pod']
    rfx = spec.get('rfx', 0.0)
    # plan view: the full width at the axles, the nose pinched, the waist (above the sidepods) pulled in
    nw, wa = spec.get('nose_w', 0.55), spec.get('waist', 0.86)      # (per make: the nose's width, the waist pinch)
    W = curve([(xf, nw), (xf - 0.10, min(0.80 + (nw - 0.55) * 0.6, 0.92)), (fa + 0.42, 0.97), (fa + 0.2, 1.0), (fa - 0.45, 1.0), (fa - 0.95, wa + 0.04),
               (0.0, wa), (ra + 0.85, spec.get('rbulge', 0.94)), (ra + 0.40, 1.0), (ra - 0.35, 1.0), (xr + 0.06, 0.96), (xr, 0.92)])
    # the middle: the nose rising to the cockpit, the engine deck behind it
    deck = curve([(xf, nh - 0.08), (xf - 0.20, nh), (fa + 0.25, nh + 0.12), (fa - 0.20, 0.44), (1.05, 0.50), (0.0, 0.56),
                  (ra + 0.40, 0.62), (ra - 0.20, 0.62), (xr, 0.56)])
    # the fender pods' crest: up over the front wheels, down along the sidepods, up again over the rears
    fend = curve([(xf, nh), (xf - 0.30, nh + 0.22), (fa + 0.42, fh - 0.10), (fa + 0.05, fh), (fa - 0.40, fh - 0.05),
                  (fa - 0.95, 0.68), (0.20, 0.66), (ra + 0.95, 0.68), (ra + 0.40 - rfx * 0.5, rh - 0.04), (ra - 0.05 - rfx, rh), (xr + 0.10, rh - 0.06), (xr, rh - 0.14)])
    # the sidepod undercut (the lower side drawn in between the axles)
    under = curve([(xf, 1.0), (fa - 0.45, 1.0), (fa - 0.90, pod), (ra + 0.90, pod), (ra + 0.45, 1.0), (xr, 1.0)])
    return W, deck, fend, under


def proto_ring(x, spec, fns, lod):
    W, deck, fend, under = fns
    fa, ra = spec['axles']
    w = W(x); d = deck(x); f = fend(x); u = under(x)
    # the floor's edge: sat on the splitter at the nose (no step up, no gap above the splitter)
    zb = 0.05 + 0.01 * float(sstep(spec['L'] / 2 - 0.45, spec['L'] / 2 - 0.25, x))
    arch = in_arch(x, (fa, ra))
    za = arch_z(x, (fa, ra), 0.24) if arch else 0.24
    yi = 0.58 if arch else w * u * 0.92                # the floor's edge (inside the wheel in an arch)
    ws = w if arch else w * u                          # the side below the waist
    half = [(0.0, zb), (yi, zb), (yi, za if arch else zb + 0.02), (ws, za if arch else 0.24),
            (w, max(za + 0.02, 0.44) if arch else 0.44), (w * 0.97, f - 0.10), (w * 0.88, f - 0.015), (w * 0.79, f),
            (w * 0.69, f - 0.04), (w * 0.60, max(d + 0.05, f - 0.16)), (w * 0.52, d + 0.025), (w * 0.28, d + 0.008), (0.0, d)]
    # ahead of the front arches the fender crest drops below the side's fixed heights: keep the side under the
    # crest (else the side stands up as a flap above a sunken, hollow-looking fender top)
    lim = half[5][1] - 0.01
    z4 = max(min(half[4][1], lim), zb + 0.04)
    z3 = max(min(half[3][1], z4 - 0.01), zb + 0.03)
    z2 = max(min(half[2][1], z3 - 0.005), zb + 0.01)
    half[2], half[3], half[4] = (half[2][0], z2), (half[3][0], z3), (half[4][0], z4)
    half[5] = (half[5][0], max(half[5][1], z4 + 0.01))
    if lod >= 2:
        half = [half[i] for i in (0, 1, 2, 3, 4, 6, 8, 10, 12)]
    elif PCSET and lod < 0:
        half = smooth_half(half, 7)
    return mirror_ring(x, half)


def canopy_fns(spec):
    k = spec.get('canopy', 1.03) / 1.03 * spec.get('can_k', 1.0)
    cwk = spec.get('can_w', 1.0); c = spec.get('crown', 1.0); p = spec.get('peak', 0.0); t = spec.get('tail', 1.0)
    cw = curve([(1.05, 0.06), (0.80, 0.34 * cwk), (0.30, 0.47 * cwk), (-0.40, 0.45 * cwk), (-1.05, 0.33 * cwk), (-1.75, 0.12)])
    ct0 = curve([(1.05, 0.50), (0.72, 0.78), (0.28, 0.98), (-0.15, 1.03), (-0.70, 0.98), (-1.25, 0.84), (-1.75, 0.66)])
    def ct(x):
        # the base profile, its crown moved forward by p (the ends stay put), then reshaped: g ** c, g the height
        # over the deck as a fraction of the crown's -- c < 1 fuller and flatter on top, c > 1 a rounder bubble
        # that falls away from its crown sooner. Monotonic either side of the crown: no new bumps
        wgt = min(max((1.05 - x) / 0.6, 0.0), 1.0) * min(max((x + 1.75) / 0.6, 0.0), 1.0)
        g = max((ct0(x - p * wgt) - 0.50) / 0.53, 0.0)
        ce = 1.0 + (c - 1.0) * wgt                # (the screen's foot and the tail's end keep their heights)
        z = 0.50 + 0.53 * g ** ce
        if x < -0.15 + p:                         # the fastback: a longer, higher tail (t > 1) or a shorter one
            z += 0.10 * (t - 1) * float(sstep(-0.15 + p, -1.0, x)) * (1 - g ** ce) * 1.6 * wgt
        return z
    return cw, (lambda x: 0.50 + (ct(x) - 0.50) * k)


def _sect(a, n):
    """the canopy section's point at angle a (deg): a superellipse, n 2 an ellipse, > 2 fuller, < 2 peaked"""
    e = 2.0 / n
    ca, sa = np.cos(np.radians(a)), np.sin(np.radians(a))
    return float(np.sign(ca) * abs(ca) ** e), float(abs(sa) ** e)


def build_proto(spec, lod):
    """lod -1 (HD), 0, 2"""
    L = spec['L']; xf = L / 2; xr = -L / 2
    fa, ra = spec['axles']
    fns = proto_fns(spec)
    W, deck, fend, under = fns
    m = Mesh(L)
    n_body = {-1: 100 if PCSET else 30, 0: 16, 2: 7}[lod]
    xs = stations(xf, xr, (fa, ra) if lod < 2 else (), n_body)
    m.loft([proto_ring(x, spec, fns, lod) for x in xs])
    # the canopy: a teardrop over the central seat; glass from the screen to behind the driver's head
    cw, ct = canopy_fns(spec)
    cxs = {-1: list(np.linspace(1.05, -1.75, 14)), 0: list(np.linspace(1.05, -1.75, 8)), 2: [1.05, 0.3, -0.5, -1.75]}[lod]
    angs = {-1: [0, 15, 30, 45, 60, 75, 90], 0: [0, 30, 60, 90], 2: [0, 50, 90]}[lod]
    if PCSET and lod < 0:
        cxs = list(np.linspace(1.05, -1.75, 44)); angs = [a * 5.0 for a in range(19)]
    rings = []
    for x in cxs:
        w = cw(x); zt = ct(x); zb = deck(x) - 0.03
        n_ = spec.get('sect', 2.0)
        half = [(w * _sect(a, n_)[0], zb + (zt - zb) * _sect(a, n_)[1]) for a in angs]
        rings.append(np.array([(x, y, z) for y, z in half] + [(x, -y, z) for y, z in half[-2::-1]]))
    nglass = sum(1 for x in cxs if x > -0.35)
    m.loft(rings, cap_front=False, cap_back=False, glass=lambda i, k: i < nglass - 1)
    if lod >= 2:
        _proto_wing(m, spec, lod)
        return m
    hmax = 1.15 if spec.get('rule') == 'LMH' else 1.06          # (the height limit: nothing but the antenna above it)
    if spec.get('airbox'):
        # a tall roof airbox from over the driver's head back along the spine, its mouth facing forward (GR010-like)
        x0, x1 = -0.12, -1.10
        zt0 = min(ct(x0) + 0.075, hmax - 0.01)
        zb0 = ct(x0) - 0.01
        z1 = ct(x1) - 0.02
        V = np.array([[x0, 0.085, zt0], [x0, -0.085, zt0], [x1, -0.13, z1], [x1, 0.13, z1],
                      [x0, 0.105, zb0], [x0, -0.105, zb0], [x0 - 0.30, 0.0, min(ct(x0 - 0.30) + 0.08, hmax - 0.005)]])
        m.part(V, [[0, 6, 1], [6, 2, 1], [0, 3, 6], [6, 3, 2], [4, 0, 3], [5, 2, 1], [4, 5, 1], [4, 1, 0]], uv='proj', flat=True)
        m.quad((x0 + 0.003, 0.08, zt0 - 0.008), (x0 + 0.003, -0.08, zt0 - 0.008), (x0 + 0.003, -0.10, zb0 + 0.008),
               (x0 + 0.003, 0.10, zb0 + 0.008), uv='carbon', shade=0.3)
    # roof scoop behind the driver
    elif spec['scoop']:
        x0, x1 = -0.40, -1.00
        z0 = min(ct(-0.40) - 0.02, hmax - 0.075)
        m.part(np.array([[x0, 0.10, z0 + 0.07], [x0, -0.10, z0 + 0.07], [x1, -0.13, ct(x1) - 0.02], [x1, 0.13, ct(x1) - 0.02],
                         [x0, 0.10, z0 - 0.01], [x0, -0.10, z0 - 0.01]]),
               [[0, 1, 2], [0, 2, 3], [4, 5, 1], [4, 1, 0], [0, 3, 4], [1, 5, 2]], uv='proj', flat=True)
        m.quad((x0 + 0.002, 0.09, z0 + 0.06), (x0 + 0.002, -0.09, z0 + 0.06), (x0 + 0.002, -0.09, z0), (x0 + 0.002, 0.09, z0), uv='carbon', shade=0.4)
    # the fin: from the canopy's tail to the rear wing
    if spec['fin']:
        # (a tall carbon shark fin from just behind the driver's head to the wing)
        x0, x1 = -1.05, xr + 0.30
        top = spec['fin_top']
        P = np.array([[x0, 0.0, ct(x0) - 0.01], [x1, 0.0, deck(x1)], [x1, 0.0, top], [x0 - 0.08, 0.0, min(ct(x0) + 0.07, top)]])
        for s in (0.012, -0.012):
            Q = P.copy(); Q[:, 1] = s
            m.part(Q, [[0, 1, 2], [0, 2, 3]], uv='carbon', flat=True)
    _proto_wing(m, spec, lod)
    # splitter, dive planes, headlights, mirrors, louvres, diffuser, tail lights
    # the splitter: a thin plate following the nose's plan (inside the body's outline, 10 mm proud at the
    # tip), its front edge chamfered down to a blade
    xs_ = np.linspace(xf - 0.40, xf - 0.01, 7)
    hw_ = [min(W(x), 0.98) * 0.97 for x in xs_]
    out_ = [(x, -h) for x, h in zip(xs_, hw_)] + [(xf + 0.01, -hw_[-1] * 0.55), (xf + 0.01, hw_[-1] * 0.55)] + [(x, h) for x, h in zip(xs_[::-1], hw_[::-1])]
    V_ = []
    for (x, y) in out_:
        tip = x > xf - 0.06
        V_.append((x, y, 0.047 if tip else 0.052)); V_.append((x, y, 0.035))
    n_ = len(out_)
    V_.append((xf - 0.20, 0.0, 0.052)); V_.append((xf - 0.20, 0.0, 0.035))
    ct_, cb_ = 2 * n_, 2 * n_ + 1
    F_ = []
    for i in range(n_):
        j = (i + 1) % n_
        F_ += [[ct_, 2 * i, 2 * j], [cb_, 2 * j + 1, 2 * i + 1], [2 * i, 2 * i + 1, 2 * j + 1], [2 * i, 2 * j + 1, 2 * j]]
    m.part(V_, F_, uv='carbon')
    for s in (-1, 1):
        # dive planes on the nose corners
        x0 = xf - 0.22
        m.quad((x0 + 0.12, s * 0.78, 0.30), (x0 - 0.12, s * 0.93, 0.36), (x0 - 0.12, s * 0.93, 0.375), (x0 + 0.12, s * 0.78, 0.315), uv='carbon')
        # headlights on the pod fronts (>= 400 mm)
        _proto_lights(m, spec, fns, s)
        _proto_intake(m, spec, fns, s)
        # the cut-outs over the front wheels (louvres) -- compulsory on the LMDh
        n_l = 6 if lod < 0 else 4
        for k in range(n_l):
            xl = fa + 0.30 - k * (0.62 / n_l)
            yl0, yl1 = s * W(xl) * 0.70, s * W(xl) * 0.93
            zl = fend(xl) + 0.004
            m.quad((xl, yl0, zl), (xl - 0.055, yl0, zl - 0.005), (xl - 0.055, yl1, zl - 0.03), (xl, yl1, zl - 0.025), uv='carbon', shade=0.35)
        # mirrors on stalks, on the fender crest by the windscreen
        mx = 0.62; my = s * W(mx) * 0.80; mz = fend(mx)
        # (the mirror's glass: its rear face -- the PC draws a live picture there, see EMQ1)
        mw, mh = (0.17, 0.09) if PCSET else (0.09, 0.07)        # (the PC: a real racing mirror's size)
        if lod < 0:
            m.mirrors = getattr(m, 'mirrors', []) + [(mx - 0.10 - 0.003, my - s * (mw / 2 - 0.004), mz + 0.10 + mh / 2, mw / 2 - 0.008, mh / 2 - 0.008)]
        m.box((mx - 0.05, my - 0.012, mz), (mx - 0.01, my + 0.012, mz + 0.11), uv='carbon')
        m.box((mx - 0.10, my - mw * s - 0.004 if s > 0 else my - 0.004, mz + 0.10), (mx + 0.03, my + 0.004 if s > 0 else my + mw, mz + 0.10 + mh), uv='paint' if lod < 0 else 'carbon')
        # LMDh rear tyre fairings: a vertical plate just behind each rear wheel, low down
        if spec['rule'] == 'LMDh':
            xp = ra - 0.44
            m.quad((xp, s * 0.62, 0.05), (xp, s * 0.97, 0.05), (xp, s * 0.97, 0.36), (xp, s * 0.62, 0.36), uv='carbon', shade=0.7)
    # diffuser: the tail's lower panel with strakes, the tail-light bar across the back
    m.quad((xr - 0.004, -0.82, 0.07), (xr - 0.004, 0.82, 0.07), (xr - 0.004, 0.82, 0.32), (xr - 0.004, -0.82, 0.32), uv='carbon', shade=0.5)
    for k in range(-3, 4):
        m.box((xr - 0.02, k * 0.22 - 0.008, 0.06), (xr + 0.35, k * 0.22 + 0.008, 0.30), uv='carbon')
    zt = fend(xr + 0.05) - 0.06
    m.quad((xr - 0.006, -0.88, zt - 0.03), (xr - 0.006, 0.88, zt - 0.03), (xr - 0.006, 0.88, zt), (xr - 0.006, -0.88, zt), uv='red', shade=1.4)
    m.quad((xr - 0.006, -0.05, 0.36), (xr - 0.006, 0.05, 0.36), (xr - 0.006, 0.05, 0.46), (xr - 0.006, -0.05, 0.46), uv='red', shade=1.4)   # rain light
    if lod < 0:
        # the roof antenna and the tow strap
        m.box((-0.36, -0.004, ct(-0.36)), (-0.30, 0.004, ct(-0.36) + 0.15), uv='carbon')
        m.box((xr - 0.03, -0.03, 0.30), (xr + 0.01, 0.03, 0.34), uv='yellow')
    if lod < 0 and PCSET:
        # the PC's close-up details: the wiper parked at the screen's foot, the roof's position
        # lights, the refuelling and air-jack couplings, the front tow eye
        def on_canopy(x, y, lift):
            w = cw(x); zt = ct(x); zb = deck(x) - 0.03
            c = min(abs(y) / max(w, 1e-3), 1.0)
            return (x, y, zb + (zt - zb) * float(np.sqrt(max(1 - c * c, 0))) + lift)
        xw = 0.93
        m.tube([on_canopy(xw, -0.30, 0.012), on_canopy(xw - 0.015, -0.08, 0.014), on_canopy(xw - 0.03, 0.14, 0.012)], 0.006, sides=6, uv='carbon')
        m.tube([on_canopy(xw - 0.02, -0.30, 0.004), on_canopy(xw - 0.02, -0.30, 0.03)], 0.012, sides=6, uv='carbon')      # its pivot
        for s in (-1, 1):
            m.box((-0.05, s * 0.06 - 0.012, ct(-0.05) - 0.004), (0.02, s * 0.06 + 0.012, ct(-0.05) + 0.012), uv='red' if s > 0 else 'white', shade=1.3)
            # fuel and air couplings on the pod tops behind the doors
            xc = -0.55; yc = s * W(xc) * 0.70
            m.cyl((xc, yc, fend(xc) - 0.01), (xc, yc, fend(xc) + 0.025), 0.035, sides=12, uv='grey', shade=1.1)
            m.cyl((xc, yc, fend(xc) + 0.025), (xc, yc, fend(xc) + 0.03), 0.022, sides=10, uv='red', shade=1.2)
        m.tube([(xf - 0.02, 0.0, 0.075), (xf + 0.008, 0.0, 0.075), (xf + 0.008, 0.0, 0.095)], 0.006, sides=6, uv='yellow')     # tow eye (small, tucked under the nose)
    return m


def _proto_wing(m, spec, lod):
    L = spec['L']; xr = -L / 2
    wz = spec['wing_z']; ws = spec['wing_span']
    x0 = xr + 0.02
    if spec.get('rule') == 'LMDh':
        x0 = spec['axles'][1] - 0.81           # Art. 3.1.3: the wing (its end plates) <= 850 mm behind the rear axle
    # main plane and a flap above its trailing edge (a gurney on the HD car)
    m.box((x0 + 0.06, -ws, wz), (x0 + 0.36, ws, wz + 0.03), uv='carbon')
    if lod < 2:
        m.box((x0, -ws, wz + 0.035), (x0 + 0.16, ws, wz + 0.06), uv='second')
        if spec.get('wing2'):
            # two-tier: an upper element over the main plane, between the end plates' tops, with two fences
            # standing between the tiers (Valkyrie-like); all of it under the end plates' tops
            m.box((x0 + 0.12, -ws, wz + 0.068), (x0 + 0.40, ws, wz + 0.088), uv='carbon')
            for yf in (-ws * 0.45, ws * 0.45):
                m.box((x0 + 0.02, yf - 0.006, wz - 0.06), (x0 + 0.42, yf + 0.006, wz + 0.09), uv='carbon')
        for s in (-1, 1):
            # end plates
            m.box((x0 - 0.04, s * ws - 0.012, wz - 0.32), (x0 + 0.46, s * ws + 0.012, wz + 0.095), uv='carbon')
        mount = spec['wing_mount']
        if mount == 'swan':
            for s in (-0.30, 0.30):
                m.tube([(x0 + 0.40, s, 0.60), (x0 + 0.30, s, wz + 0.09), (x0 + 0.20, s, wz + 0.09)], 0.012, uv='carbon')
        elif mount == 'pylon':
            m.box((x0 + 0.08, -0.012, 0.58), (x0 + 0.32, 0.012, wz), uv='carbon')
        else:
            for s in (-0.42, 0.42):
                m.box((x0 + 0.10, s - 0.010, 0.58), (x0 + 0.28, s + 0.010, wz), uv='carbon')


def _proto_intake(m, spec, fns, s):
    """the sidepod's cooling intake ahead of the rear wheel: 'scoop' a raised mouth on the pod top, 'slot' a dark
    slot let into the pod's flank under its crest"""
    W, deck, fend, under = fns
    ra = spec['axles'][1]
    kind = spec.get('intake', 'none')
    if kind == 'scoop':
        xa, xb = ra + 1.25, ra + 0.78                     # mouth (front) .. tail
        ya = s * W(xa) * 0.80; yb = s * W(xb) * 0.80
        za, zb = fend(xa), fend(xb)
        hw = 0.11
        V = np.array([[xa, ya - hw, za - 0.005], [xa, ya + hw, za - 0.005], [xa, ya + hw, za + 0.065], [xa, ya - hw, za + 0.065],
                      [xb, yb - hw * 0.8, zb - 0.005], [xb, yb + hw * 0.8, zb - 0.005]])
        m.part(V, [[3, 2, 5], [3, 5, 4], [0, 3, 4], [1, 5, 2]], uv='proj', flat=True)          # the hood over the mouth
        m.quad((xa + 0.003, ya - hw * 0.92, za), (xa + 0.003, ya + hw * 0.92, za), (xa + 0.003, ya + hw * 0.92, za + 0.058),
               (xa + 0.003, ya - hw * 0.92, za + 0.058), uv='carbon', shade=0.25)
    elif kind == 'slot':
        xa, xb = ra + 1.30, ra + 0.80
        pts = []
        for x in (xa, xb):
            w = W(x); f = fend(x)
            z0, z1 = 0.46, max(0.50, f - 0.13)
            pts.append((x, s * (w + 0.004), z0, z1))
        (xa_, ya_, za0, za1), (xb_, yb_, zb0, zb1) = pts
        # (the slot's leading edge stands proud like a lip, the opening itself dark)
        m.quad((xa_, ya_, za0), (xb_, yb_, zb0 + 0.02), (xb_, yb_, zb1 - 0.01), (xa_, ya_, za1), uv='carbon', shade=0.22)
        m.quad((xa_ + 0.03, ya_ + s * 0.002, za0 - 0.01), (xa_, ya_ + s * 0.002, za0 - 0.01), (xa_, ya_ + s * 0.002, za1 + 0.01),
               (xa_ + 0.03, ya_ + s * 0.002, za1 + 0.01), uv='carbon', shade=0.6)


def _proto_lights(m, spec, fns, s):
    W, deck, fend, under = fns
    L = spec['L']; xf = L / 2
    fa = spec['axles'][0]
    st = spec['lights']
    x0 = fa + 0.50
    y0 = s * W(x0) * 0.82
    z0 = max(0.42, fend(x0) - 0.10)                  # Art. 3.1.7: the main beam >= 400 mm up
    wht = 'white'
    if st == 'bar':                                  # one slim horizontal bar across the pod front
        m.quad((x0 + 0.05, y0 - s * 0.14, z0), (x0 + 0.05, y0 + s * 0.10, z0 + 0.01), (x0 + 0.02, y0 + s * 0.10, z0 + 0.05), (x0 + 0.02, y0 - s * 0.14, z0 + 0.04), uv=wht, shade=1.5)
    elif st == 'claw':                               # three slashes, like claw marks
        for k in range(3):
            yy = y0 - s * (0.10 - k * 0.07)
            m.quad((x0 + 0.05, yy, z0 - 0.02), (x0 + 0.05, yy + s * 0.025, z0 - 0.02), (x0 + 0.0, yy + s * 0.045, z0 + 0.07), (x0 + 0.0, yy + s * 0.02, z0 + 0.07), uv=wht, shade=1.5)
    elif st == 'twin':                               # two stacked lamps
        for dz in (0.0, 0.06):
            m.quad((x0 + 0.05, y0 - s * 0.08, z0 + dz), (x0 + 0.05, y0 + s * 0.08, z0 + dz), (x0 + 0.03, y0 + s * 0.08, z0 + dz + 0.035), (x0 + 0.03, y0 - s * 0.08, z0 + dz + 0.035), uv=wht, shade=1.5)
    # the daytime running line along the pod's leading edge
    m.quad((xf - 0.10, s * W(xf - 0.10) * 0.70, deck(xf - 0.1) + 0.03), (x0, s * W(x0) * 0.66, z0 + 0.03),
           (x0, s * W(x0) * 0.66, z0 + 0.045), (xf - 0.10, s * W(xf - 0.10) * 0.70, deck(xf - 0.1) + 0.045), uv=wht, shade=1.3)


def proto_side_w(spec, z=0.40):
    """the body's half width at height z along x (the number and the stickers go there)"""
    W, deck, fend, under = proto_fns(spec)
    fa, ra = spec['axles']
    def f(x):
        if in_arch(x, (fa, ra)):
            return W(x)
        w, u = W(x), under(x)
        t = np.clip((z - 0.24) / 0.20, 0, 1)
        return w * u + (w - w * u) * t
    return f


# ====================================================================== LMGT3
GT = {
    #                 layout   nose  bonnet tail  lights   wing_h  bulge
    'ardenza296':    ('mid',   0.42, 0.66, 0.89, 'slim',  1.18, 0.00),
    'zuffen911':     ('rear',  0.52, 0.70, 0.84, 'round', 1.28, 0.00),
    'isarm4':        ('front', 0.68, 0.84, 0.90, 'slim',  1.28, 0.03),
    'kentuckyz6':    ('mid',   0.43, 0.68, 0.84, 'slim',  1.14, 0.00),
    'ashcombevanguard':('front',0.60, 0.80, 0.92, 'round', 1.24, 0.03),
    'woking720':     ('mid',   0.28, 0.66, 0.83, 'eye',   1.24, 0.00),
    'sterneamg':     ('front', 0.62, 0.84, 0.94, 'slim',  1.34, 0.05),
    'kotobukigr':    ('front', 0.50, 0.80, 0.93, 'eye',   1.17, 0.00),
    'dearbornstallion':('front',0.70, 0.82, 0.95, 'bar',  1.22, 0.00),
    'torotgt':       ('mid',   0.30, 0.68, 0.875, 'eye',   1.18, 0.00),
    'careergt3':     ('front', 0.55, 0.82, 0.95, 'slim',  1.26, 0.02),
}


# per make, extra shape (default: none): front fender peaks over the bonnet (m), the rear haunches' flare
# (x the base), and which cabin stations carry side glass (the 911-like car: small windows, painted quarters)
GT_X = {
    # (the 911-like car: axles 0.15 m forward -- a short nose, the engine hung out behind the rear axle -- the cabin
    #  0.12 m forward, a rounded nose in plan and profile with a lifted chin, a short bonnet falling steeply)
    'zuffen911': dict(fender_rise=0.20, rear_flare=1.13, gt_waist=0.84, side_glass=(1, 3), nose_drop=0.05,
                      axle_shift=0.15, cab_shift=0.12, gt_nose_w=0.56, round_nose=True, chin=0.07, bubble=True),
    # (the AMG-like car: one flat bonnet sloping evenly down to the nose, no wing humps or arch flares in front)
    'sterneamg': dict(fender_rise=0.0, front_flare=0.0, bulge=0.0, flat_bonnet=True, cab_shift=-0.22),
    # (the Huracan-like car: a 2.62 m wheelbase set back -- long front overhang, short tail -- the cabin well
    #  forward with one long windscreen, the roof running straight down to a high, squared-off tail; a roof
    #  scoop, hexagonal intakes behind the doors, twin exhausts high in the middle of an open mesh tail and a
    #  wing hung out behind the bodywork on swan necks)
    # (the Mustang-like car: a 2.72 m wheelbase, a tall blunt nose and a long bonnet with two vents, the cabin
    #  set back under a fastback whose side windows run to a pointed quarter light, a ducktail, side-exit
    #  exhausts ahead of the rear wheels, a tall wing with big end plates just behind the tail)
    'dearbornstallion': dict(wheelbase=2.72, axle_shift=0.145, cab_shift=0.21, gt_nose_w=0.80, fender_rise=0.04,
                             side_glass=(1, 4), twin_hood_vents=True, side_exhaust=True, exhaust=False, wing_back=0.13,
                             endplate_drop=0.16, bubble=True, cab_wb=0.95, cab_wr=0.70),
    # (the 720S-like car: a 2.67 m wheelbase set back, a low teardrop canopy far forward on the same wedge cabin,
    #  a roof scoop, twin exhausts high in the middle of an open tail, the wing hung out behind on swan necks)
    # (the Vantage-like car: a 2.70 m wheelbase, a long bonnet with two big vents, outlined exits behind the front
    #  wheels, slatted vents at the tail's corners, side-exit pipes, a swan-neck wing with big end plates)
    # (the M4-like car: a 2.86 m wheelbase, a long bonnet with two vents, an upright boxy glass house well back,
    #  exits behind the front wheels and ahead of the rear ones, a tall swan-neck wing with big end plates)
    # (the 296-like car: traced -- one flat flush bonnet from the screen's foot right down to the intake at the
    #  nose, the wing tops flush with it, a small cabin, a flat louvred deck, the wing hung out behind)
    'ardenza296': dict(wheelbase=2.66, axle_shift=-0.14, cab_shift=-0.47, gt_nose_w=0.56, round_nose=True, no_canards=True,
                       eye_dz=-0.08, arch_clr=0.02, flat_hood=True, no_tow=True, no_louvres=True, bonnet_duct=True, deck_vents=True, wing_back=0.30, endplate_drop=0.14,
                       exhaust=(0.14, 0.42, 0.05), mesh_tail=True,
                       trace=dict(top=[(2.30, 0.663), (1.70, 0.713), (1.19, 0.755), (0.65, 0.80), (0.20, 0.82),
                                       (-0.50, 0.86), (-0.95, 0.90), (-1.20, 0.93), (-1.50, 0.93), (-2.00, 0.91),
                                       (-2.27, 0.89), (-2.30, 0.82)],
                                  fend=[(2.30, 0.663), (1.70, 0.713), (1.19, 0.755), (0.65, 0.80), (0.20, 0.82), (-0.50, 0.87),
                                        (-0.95, 0.92), (-1.47, 0.96), (-2.00, 0.92), (-2.27, 0.89), (-2.30, 0.82)],
                                  cabin=[(0.65, None), (0.40, 0.98), (0.20, 1.08), (-0.10, 1.15), (-0.40, 1.18), (-0.70, 1.16),
                                         (-0.95, 1.08), (-1.20, None)],
                                  header=0.30, side_end=-0.80, flush_from=0.65)),
    'isarm4': dict(wheelbase=2.86, axle_shift=0.1375, cab_shift=0.30, gt_nose_w=0.78, twin_hood_vents=True,
                   fender_exit=True, rear_vent=True, side_glass=(1, 4), wing_back=0.10, endplate_drop=0.16,
                   cabin=((0.62, 1.16), (0.20, 1.26), (-0.30, 1.27), (-0.80, 1.24), (-1.30, 1.12), (-1.80, None))),
    'ashcombevanguard': dict(wheelbase=2.70, axle_shift=0.0, twin_hood_vents=True, fender_exit=True, corner_vents=True,
                             side_exhaust=True, exhaust=False, wing_back=0.08, endplate_drop=0.15, gt_nose_w=0.76),
    'woking720': dict(wheelbase=2.67, axle_shift=-0.135, cab_shift=-0.18, gt_nose_w=0.42, round_nose=True, no_canards=True, rear_flare=1.30, gt_waist=0.86,
                      bubble=True, wing_back=0.20, endplate_drop=0.10, exhaust=(0.12, 0.45, 0.05), eye_dz=-0.10,
                      no_bpillar=True, no_pillars=True, no_filler=True,
                      mesh_tail=True, deck_vents=True,
                      # traced off the side photo (wheelbase-matched): a low pointed nose, a teardrop canopy peaking
                      # over the driver, a long fall to a low short tail; the deck well below the roof
                      trace=dict(top=[(2.29, 0.15), (2.20, 0.25), (2.07, 0.40), (1.97, 0.50), (1.77, 0.63), (1.57, 0.74),
                                      (1.38, 0.81), (1.17, 0.845), (0.97, 0.85), (0.70, 0.83), (0.45, 0.81), (0.00, 0.80), (-0.60, 0.84), (-1.10, 0.92),
                                      (-1.40, 0.97), (-1.60, 0.95), (-1.90, 0.90), (-2.15, 0.83), (-2.27, 0.74)],
                                 fend=[(2.29, 0.15), (2.20, 0.25), (2.07, 0.40), (1.97, 0.50), (1.77, 0.63), (1.57, 0.74),
                                       (1.38, 0.81), (1.17, 0.845), (0.97, 0.85), (0.70, 0.83), (0.45, 0.81), (0.00, 0.84), (-0.60, 0.90),
                                       (-1.25, 0.99), (-1.53, 0.98), (-1.90, 0.92), (-2.15, 0.85), (-2.27, 0.76)],
                                 cabin=[(0.45, None), (0.25, 0.95), (0.05, 1.08), (-0.15, 1.17), (-0.40, 1.23),
                                        (-0.65, 1.22), (-0.90, 1.16), (-1.15, 1.07), (-1.40, None)],
                                 header=-0.10, side_end=-0.95, flush_from=0.45)),
    # (the Z06-like car and the RC F-like car: traced from the user's own OBJ models' sections -- centre line,
    #  shoulder line, glass -- in model metres, nose at +x)
    'kentuckyz6': dict(wheelbase=2.71, axle_shift=-0.085, cab_shift=-0.27, gt_nose_w=0.52, round_nose=True, no_canards=True,
                       eye_dz=-0.12, arch_clr=0.05, wing_back=0.05, endplate_drop=0.14, exhaust=(0.30, 0.38, 0.05), deck_vents=True,
                       trace=dict(top=[(2.42, 0.22), (2.35, 0.43), (2.25, 0.50), (2.15, 0.55), (2.05, 0.59), (1.95, 0.62),
                                       (1.85, 0.66), (1.60, 0.70), (1.30, 0.76), (1.05, 0.77), (0.85, 0.78), (0.40, 0.82),
                                       (-0.40, 0.84), (-1.25, 0.90), (-1.65, 0.92), (-1.95, 0.88), (-2.30, 0.84), (-2.42, 0.74)],
                                  fend=[(2.42, 0.24), (2.35, 0.40), (2.15, 0.50), (2.05, 0.54), (1.95, 0.60), (1.85, 0.65),
                                        (1.75, 0.69), (1.55, 0.74), (1.35, 0.767), (1.05, 0.77), (0.85, 0.78), (0.40, 0.83),
                                        (-0.40, 0.86), (-0.85, 0.90), (-1.25, 0.907), (-1.65, 0.91), (-1.95, 0.89),
                                        (-2.30, 0.85), (-2.42, 0.75)],
                                  cabin=[(0.85, None), (0.65, 0.93), (0.45, 1.04), (0.25, 1.10), (0.05, 1.128), (-0.15, 1.125),
                                         (-0.35, 1.106), (-0.55, 1.07), (-0.75, 1.027), (-0.95, 0.98), (-1.15, 0.94), (-1.35, None)],
                                  header=0.40, side_end=-0.55, rear_glass=(-0.70, -1.40), flush_from=0.85)),
    'kotobukigr': dict(wheelbase=2.726, axle_shift=0.028, cab_shift=0.29, gt_nose_w=0.62, no_canards=True, arch_clr=0.06,
                       wing_back=0.10, endplate_drop=0.14, twin_hood_vents=True, fender_exit=True,
                       trace=dict(top=[(2.40, 0.25), (2.35, 0.50), (2.25, 0.59), (2.15, 0.66), (2.05, 0.72), (1.95, 0.75),
                                       (1.85, 0.80), (1.55, 0.82), (1.25, 0.855), (0.95, 0.875), (0.75, 0.88), (0.30, 0.90),
                                       (-0.60, 0.92), (-1.75, 0.95), (-1.95, 0.95), (-2.30, 0.93), (-2.40, 0.85)],
                                  fend=[(2.40, 0.25), (2.35, 0.45), (2.15, 0.55), (2.05, 0.60), (1.95, 0.69), (1.85, 0.73),
                                        (1.75, 0.77), (1.55, 0.796), (1.35, 0.82), (1.15, 0.848), (0.95, 0.862), (0.75, 0.88),
                                        (0.30, 0.90), (-0.60, 0.93), (-1.15, 0.96), (-1.55, 0.96), (-1.95, 0.92),
                                        (-2.30, 0.90), (-2.40, 0.82)],
                                  cabin=[(0.95, None), (0.65, 1.02), (0.45, 1.11), (0.25, 1.19), (0.05, 1.24), (-0.25, 1.276),
                                         (-0.55, 1.28), (-0.85, 1.258), (-1.15, 1.139), (-1.45, 1.048), (-1.75, None)],
                                  header=0.35, side_end=-1.00, rear_glass=(-1.00, -1.80), flush_from=0.95)),
    'torotgt': dict(wheelbase=2.62, axle_shift=-0.16, cab_shift=-0.30, gt_nose_w=0.40, round_nose=True, crease=True,
                    front_flare=1.0, rear_flare=1.25,
                    wing_back=0.30, endplate_drop=0.10, exhaust=(0.26, 0.44, 0.058), hex_intake=True, hex_at=(-0.82, 0.55),
                    hex_scale=1.35, no_canards=True, mesh_tail=True, deck_vents=True,
                    # traced off the side photo (wheelbase-matched): one arc from the sharp low nose up the long screen
                    # to a roof peak behind the driver, then a straight fall over the engine cover to a high cut-off tail
                    trace=dict(top=[(2.30, 0.18), (2.18, 0.30), (2.00, 0.45), (1.80, 0.58), (1.50, 0.72), (1.30, 0.79),
                                    (1.15, 0.815), (1.00, 0.815), (0.80, 0.80), (0.30, 0.78), (-0.45, 0.84), (-1.30, 1.02), (-1.60, 0.97), (-1.90, 0.91),
                                    (-2.24, 0.875), (-2.30, 0.80)],
                               fend=[(2.30, 0.18), (2.18, 0.30), (2.00, 0.45), (1.80, 0.58), (1.50, 0.72), (1.30, 0.79),
                                     (1.15, 0.815), (1.00, 0.815), (0.80, 0.80), (0.30, 0.80), (-0.45, 0.86), (-0.93, 0.95),
                                     (-1.30, 0.99), (-1.47, 1.00), (-1.90, 0.95), (-2.24, 0.875), (-2.30, 0.80)],
                               cabin=[(0.80, None), (0.50, 0.93), (0.20, 1.02), (-0.05, 1.08), (-0.25, 1.13),
                                      (-0.45, 1.165), (-0.62, 1.18), (-0.85, 1.137), (-1.07, 1.095), (-1.30, None)],
                               header=-0.25, side_end=-0.70, flush_from=0.80)),
    # (your LMGT3, a front-mid-engined twin-turbo V8 coupe: a 2.63 m wheelbase with the axles forward -- the V8
    #  behind the front axle under a long bonnet with two vents, the wing tops standing proud of it -- the cabin
    #  set well back under a fastback to a short ducktail, exits behind the front wheels, side-exit pipes and a
    #  swan-neck wing with big end plates; the outline drawn to the class's usual sizes, not a traced car)
    'careergt3': dict(wheelbase=2.63, axle_shift=0.085, cab_shift=-0.13, gt_nose_w=0.66, arch_clr=0.05,
                      twin_hood_vents=True, fender_exit=True, side_exhaust=True, exhaust=False,
                      wing_back=0.12, endplate_drop=0.14,
                      trace=dict(top=[(2.325, 0.30), (2.28, 0.46), (2.20, 0.55), (2.05, 0.62), (1.85, 0.68), (1.55, 0.73),
                                      (1.25, 0.77), (0.95, 0.80), (0.65, 0.83), (0.00, 0.86), (-0.60, 0.90), (-1.30, 0.95),
                                      (-1.80, 0.97), (-2.20, 0.95), (-2.325, 0.86)],
                                 fend=[(2.325, 0.30), (2.25, 0.52), (2.10, 0.63), (1.90, 0.71), (1.60, 0.78), (1.35, 0.80),
                                       (1.00, 0.80), (0.65, 0.83), (0.00, 0.87), (-0.80, 0.92), (-1.35, 0.98), (-1.85, 0.97),
                                       (-2.20, 0.95), (-2.325, 0.87)],
                                 cabin=[(0.65, None), (0.40, 1.00), (0.15, 1.12), (-0.15, 1.21), (-0.45, 1.245), (-0.75, 1.235),
                                        (-1.05, 1.18), (-1.35, 1.08), (-1.65, 0.99), (-1.95, None)],
                                 header=0.10, side_end=-1.05, rear_glass=(-1.10, -1.85), flush_from=0.65)),
}


def gt_axles(spec):
    """the GT car's axles: the common split of its length, moved forward by the make's axle_shift"""
    fa, ra = G.gt_axles(spec['L'])
    if spec.get('wheelbase'):                 # (the make's own wheelbase, centred before the shift)
        fa, ra = spec['wheelbase'] / 2, -spec['wheelbase'] / 2
    sh = spec.get('axle_shift', 0.0)
    return (fa + sh, ra + sh)


def gt_spec(cid, spec):
    lay, nose, bonnet, tail, lights, wing_h, bulge = GT.get(cid, GT['careergt3'])
    spec.update(GT_X.get(cid, {}))
    L = spec['L']
    cab = dict(front=-0.32, mid=0.14, rear=-0.10)[lay] + spec.get('cab_shift', 0.0)
    spec.update(layout=lay, nose=nose, bonnet=bonnet, tail=tail, lights=lights, wing_z=wing_h, bulge=bulge, cab=cab,
                rear_glass=dict(front=1.62, mid=1.15, rear=1.95)[lay], top_panel=cab - 0.25, panel=(cab - 0.02, 0.56),
                bonnet_x=spec['axles'][0] - 0.05, wing_span=0.88)
    if 'bulge' in GT_X.get(cid, {}):
        spec['bulge'] = GT_X[cid]['bulge']
    return spec


def gt_fns(spec):
    L = spec['L']; xf = L / 2; xr = -L / 2
    fa, ra = spec['axles']
    cab = spec['cab']; nose = spec['nose']; belt = 0.88; tail = spec['tail']; lay = spec['layout']
    rf = spec.get('rear_flare', 1.15)
    ff = spec.get('front_flare', 1.0)
    flare = lambda x: 0.07 * (ff * np.exp(-((x - fa) / 0.36) ** 2) + rf * np.exp(-((x - ra) / 0.40) ** 2))
    gw = spec.get('gt_waist', 0.92)           # (the doors drawn in between the arches: the haunches stand out)
    nw = spec.get('gt_nose_w', 0.72)
    if spec.get('round_nose'):                # (the plan rounded off: the nose's corners swept back)
        front_w = [(xf, nw), (xf - 0.04, nw + (0.88 - nw) * 0.45), (xf - 0.10, nw + (0.88 - nw) * 0.75),
                   (xf - 0.20, 0.90), (xf - 0.45, 0.92)]
    else:
        front_w = [(xf, nw), (xf - 0.12, 0.88), (xf - 0.45, 0.92)]
    Wb = curve(front_w + [(fa - 0.75, (0.92 + gw) / 2), (0.5 * (fa + ra), gw),
                          (ra + 0.75, (0.92 + gw) / 2), (xr + 0.35, 0.92), (xr, 0.86)])
    W = lambda x: float(Wb(x) + flare(x))
    # the top of the body (bonnet, the belt along the cabin, the rear deck)
    if lay == 'rear':
        nd = spec.get('nose_drop', 0.0)        # (a bonnet that falls away between the wings, 911 fashion)
        if spec.get('round_nose'):            # (the profile rounded: the tip low, the bonnet climbing steeply)
            nz = nose - nd
            front_t = [(xf, nz - 0.07), (xf - 0.04, nz - 0.01), (xf - 0.12, nz + 0.04), (xf - 0.30, nz + 0.09),
                       (fa, spec['bonnet'] - nd + 0.02)]
        else:
            front_t = [(xf, nose - nd), (xf - 0.10, nose + 0.06 - nd), (fa, spec['bonnet'] - nd)]
        top = curve(front_t + [(cab + 0.80, belt - 0.03), (cab + 0.4, belt),
                     (cab - 1.0, belt + 0.02), (ra + 0.10, tail + 0.04), (xr + 0.12, tail), (xr, tail - 0.08)])
    elif spec.get('wedge'):                    # (a low wedge: the nose, a flat bonnet climbing into one long screen,
        xw = cab + 0.98                        #  the deck behind the cabin high and level out to a squared-off tail)
        top = curve([(xf, nose), (xf - 0.10, nose + 0.07), (fa + 0.45, spec['bonnet'] - 0.05), (fa, spec['bonnet']),
                     (xw, belt - 0.02), (cab + 0.40, belt), (cab - 0.55, belt + 0.06), (cab - 1.15, belt + 0.14),
                     (xr + 0.70, tail + 0.08), (xr + 0.12, tail + 0.02), (xr, tail - 0.04)])
    elif spec.get('flat_bonnet'):              # (one even slope from the windscreen's foot down to the nose)
        xw, zw = cab + 0.80, belt - 0.02
        slope = [(xf + (xw - xf) * k, nose + (zw - nose) * k) for k in (0.0, 0.25, 0.5, 0.75)]
        top = curve(slope + [(xw, zw), (cab + 0.4, belt),
                     (cab - 1.0, belt + 0.01), (cab - 1.75, tail + 0.02), (xr + 0.12, tail), (xr, tail - 0.05)])
    else:
        top = curve([(xf, nose), (xf - 0.10, nose + 0.05), (fa, spec['bonnet']), (cab + 0.80, belt - 0.02), (cab + 0.4, belt),
                     (cab - 1.0, belt + 0.01), (cab - 1.75, tail + 0.02), (xr + 0.12, tail), (xr, tail - 0.05)])
    fr = spec.get('fender_rise', 0.05)
    fend = lambda x: float(top(x) + fr * np.exp(-((x - fa) / 0.45) ** 2) + 0.05 * np.exp(-((x - ra) / 0.42) ** 2))
    if spec.get('flush') and not spec.get('trace'):
        # (the bonnet and the wing tops one flush surface ahead of the screen; arches always under the surface,
        #  front and rear)
        xw = spec['cab'] + 0.98
        clr = lambda x: arch_z(x, (fa, ra), 0.0) + 0.09 if in_arch(x, (fa, ra)) else -1.0
        top1, fend1 = top, fend
        top = lambda x: max(float(top1(x)), clr(x)) if x > xw else float(top1(x))
        fend = lambda x: max(float(top(x)), clr(x)) if x > xw else max(float(fend1(x)), clr(x))
    if spec.get('trace'):                      # (traced off the make's side photo: the body's centre line and its
        T = spec['trace']                      #  shoulder / wing line, model metres)
        top = curve(T['top'])
        fc = curve(T['fend'])
        fend = lambda x: max(float(fc(x)), float(top(x)) - 0.10)
        if T.get('flush_from') is not None:    # (ahead of the A-pillar: the wing tops flush with the bonnet, no humps)
            xa = T['flush_from']
            fend = lambda x, f0=fend: float(top(x)) if x > xa else f0(x)
        # (the surface always clears the arch tops by 9 cm -- folded into the lines themselves, so everything laid
        #  on them (louvres, vents) sits on the real surface)
        ac = spec.get('arch_clr', 0.09)
        clr = lambda x: arch_z(x, (fa, ra), 0.0) + ac if in_arch(x, (fa, ra)) else -1.0
        top0, fend0 = top, fend
        xa = T.get('flush_from', 9.0)
        top = lambda x: max(top0(x), clr(x)) if x > xa else top0(x)
        fend = lambda x: max(fend0(x), clr(x))
        hb = T.get('hood_bump')                # (wing tops a slight rounded hump above a flat bonnet: (x, half length, height))
        if hb:
            top = top0
            fend = lambda x, f1=fend: max(f1(x), float(top0(x)) + hb[2] * float(np.exp(-((x - hb[0]) / hb[1]) ** 2)))
    return W, top, fend


def gt_ring(x, spec, fns, lod):
    W, top, fend = fns
    fa, ra = spec['axles']
    w = W(x); t = top(x); f = fend(x)
    zb = 0.08 + spec.get('chin', 0.0) * float(sstep(spec['L'] / 2 - 0.22, spec['L'] / 2, x))   # (a chin swept up)
    arch = in_arch(x, (fa, ra))
    za = arch_z(x, (fa, ra), 0.20) if arch else 0.20
    yi = 0.60 if arch else w * 0.90
    bulge = spec['bulge'] * float(np.exp(-((x - (fa - 0.25)) / 0.55) ** 2))     # the bonnet's power bulge
    half = [(0.0, zb), (yi, zb), (yi, za if arch else zb + 0.02), (w * (1.0 if arch else 0.97), za if arch else 0.20),
            (w, max(za + 0.02, 0.50) if arch else 0.50), (w * 0.985, f - 0.12), (w * 0.93, f - 0.025), (w * 0.84, f),
            (w * 0.62, t + 0.01 + bulge * 0.5), (w * 0.30, t + bulge), (0.0, t + bulge)]
    if spec.get('trace') and not arch and f < 0.66:
        # (a low nose: the flank's fixed heights (0.20, 0.50) would stand above the shoulder and fold the surface
        #  back over itself -- spread them between the floor and the shoulder instead)
        for i, k in zip((3, 4, 5, 6), (0.20, 0.55, 0.80, 0.95)):
            half[i] = (half[i][0], zb + (f - zb) * k)
    if spec.get('flat_hood') and x > spec.get('trace', {}).get('flush_from', 9.0):
        half[8:11] = [(w * 0.62, t), (w * 0.30, t), (0.0, t)]      # (a flat bonnet: no crown)
    if spec.get('crease') and lod < 2:         # (a sharp shoulder crease: the flank runs up nearly upright to it)
        half[5:7] = [(w * 0.998, f - 0.09), (w * 0.99, f - 0.035)]
    if lod >= 2:
        half = [half[i] for i in (0, 1, 2, 3, 4, 6, 8, 10)]
    elif PCSET and lod < 0:
        half = smooth_half(half, 7)
    return mirror_ring(x, half)


def gt_cabin(spec, fns):
    """the glass house: x stations, half widths at the belt and the roof, the roof height"""
    cab = spec['cab']; lay = spec['layout']; L = spec['L']; xr = -L / 2
    W, top, fend = fns
    ws_x = cab + 0.98                                            # the windscreen's base
    if spec.get('bubble') and lay == 'rear':
        return _bubble_cabin(spec, fns, ws_x)
    if spec.get('trace'):                     # (traced: (x, roof z) per station, None: just above the body there)
        spec['ws_top'] = spec['trace']['header']
        st = spec['trace']['cabin']
        xs = [x for x, _ in st]
        roof = [z if z is not None else top(x) + (0.02 if i == 0 else 0.04) for i, (x, z) in enumerate(st)]
        return xs, roof
    if spec.get('cabin'):                     # (the make's own glass house: (offset from cab, roof z) per station,
        xs = [ws_x] + [cab + dx for dx, _ in spec['cabin']]          #  None: just above the deck)
        roof = [top(ws_x) + 0.02] + [rz if rz is not None else top(cab + dx) + 0.04 for dx, rz in spec['cabin']]
        return xs, roof
    if spec.get('wedge'):                     # (one long raked screen to a header 0.61 m back, a low crown, then
        spec['ws_top'] = cab + 0.37            #  the roof falling in a straight line onto the engine cover)
        xs = [ws_x, cab + 0.66, cab + 0.37, cab + 0.05, cab - 0.30, cab - 0.70, cab - 1.12]
        roof = [top(ws_x) + 0.02, 1.03, 1.15, 1.20, 1.19, 1.12, top(cab - 1.12) + 0.04]
        return xs, roof
    if lay == 'mid':
        xs = [ws_x, cab + 0.60, cab + 0.20, cab - 0.25, cab - 0.60, cab - 0.95]
        roof = [top(ws_x) + 0.02, 1.17, 1.26, 1.27, 1.19, top(cab - 0.95) + 0.10]
    elif lay == 'rear':
        xs = [ws_x, cab + 0.60, cab + 0.20, cab - 0.25, cab - 0.80, cab - 1.40, cab - 1.95]
        roof = [top(ws_x) + 0.02, 1.17, 1.27, 1.28, 1.20, 1.05, top(cab - 1.95) + 0.03]
    else:
        xs = [ws_x, cab + 0.60, cab + 0.20, cab - 0.25, cab - 0.75, cab - 1.25, cab - 1.62]
        roof = [top(ws_x) + 0.02, 1.17, 1.27, 1.28, 1.22, 1.07, top(cab - 1.62) + 0.04]
    return xs, roof


def _bez(P, t):
    P = np.asarray(P, float); u = 1.0 - t
    return (u ** 3) * P[0] + 3 * (u * u * t) * P[1] + 3 * (u * t * t) * P[2] + (t ** 3) * P[3]


def _bubble_cabin(spec, fns, ws_x):
    """the 911-like glass house: one continuous arc from the windscreen's foot over a domed roof and down the
    fastback -- two cubic curves meeting level at the crown (same crown height and ends as the plain cabin)"""
    cab = spec['cab']; W, top, fend = fns
    z0 = top(ws_x) + 0.02
    xp, zp = cab - 0.12, 1.28                                 # the crown, over the driver's head
    xe = cab - 1.95; ze = top(xe) + 0.03                      # the fastback's foot on the engine lid
    # the screen: leaves the bonnet steeply (~ 50 deg) and bows outward in one arc into the roof -- about 56 mm
    # proud of the straight line from its foot to its header (z 1.22)
    rake = np.array([-np.cos(np.radians(50)), np.sin(np.radians(50))])
    front = [(ws_x, z0), (ws_x + rake[0] * 0.25, z0 + rake[1] * 0.25), (xp + 0.60, zp), (xp, zp)]
    # the fastback: level off the crown, then a long convex fall to the engine lid
    back = [(xp, zp), (xp - 0.55, zp), (xe + 0.55, ze + 0.16), (xe, ze)]
    tt = np.linspace(0, 1, 400)
    fz = np.array([_bez(front, t) for t in tt])
    spec['ws_top'] = float(fz[np.argmax(fz[:, 1] >= 1.22), 0])      # the windscreen's header
    pts = [_bez(front, t) for t in np.linspace(0, 1, 10)] + [_bez(back, t) for t in np.linspace(0, 1, 9)[1:]]
    return [float(p[0]) for p in pts], [float(p[1]) for p in pts]


def _dome_half(wb, belt, rz):
    """the bubble glass house's half section: 5 points on one ellipse from the belt (wb, belt) up to the crown
    (0, rz). The ellipse's centre sits below the belt, so the side glass already leans in at the belt (tumblehome)
    and the shoulder rolls over into the roof with no corner"""
    h = max(rz - belt, 1e-3)
    zc = belt - 0.45 * h                                       # (lower: more tumblehome)
    b = rz - zc
    th0 = np.arcsin((belt - zc) / b)
    a = wb / np.cos(th0)
    th = np.linspace(th0, np.pi / 2, 5)
    th[1:-1] = th0 + (np.pi / 2 - th0) * np.array([0.28, 0.55, 0.80])   # (points closer on the shoulder)
    return [(float(a * np.cos(t)) if i < 4 else 0.0, float(zc + b * np.sin(t))) for i, t in enumerate(th)]


def _bubble_glass(spec, cxs):
    """which quads of the bubble glass house are glass, by position (the plain cabin's stations: windscreen to
    cab + 0.60, side windows to cab - 0.80, painted quarters, the rear glass on the last 0.55 m)"""
    cab = spec['cab']
    def glass(i, k):
        if k == 8:
            return False
        xm = 0.5 * (cxs[i] + cxs[i + 1])
        if xm > spec.get('ws_top', cab + 0.55):
            return True                             # the windscreen, curving up to its header
        if xm < cab - 1.40:
            return True                             # the rear glass
        if cab - 0.80 <= xm:
            return k in (0, 1, 6, 7)                # the side windows
        return False                                # (painted rear quarters)
    return glass


def _gt_pillars(m, spec, rings, glass):
    """painted pillars over the glass house's joints (the livery's own paint, 'proj'), so the glass reads as
    separate windows in a painted frame: the A-pillar where the windscreen meets the side window, the B-pillar
    between the door window and the quarter window (near cab - 0.25), the C-pillar where the side window meets
    the rear glass"""
    S = len(rings)
    if S < 3:
        return
    xs = [float(r[0][0]) for r in rings]
    def kind(i):                                    # segment i (ring i -> i + 1)
        if glass(i, 2) or glass(i, 3):
            return 'screen'                         # (windscreen / rear glass: glass over the roof's line)
        if glass(i, 0):
            return 'side'
        return 'paint'
    ks = [kind(i) for i in range(S - 1)]
    joints = []                                     # (ring, strip half width)
    for r in range(1, S - 1):
        a, b = ks[r - 1], ks[r]
        if {a, b} == {'screen', 'side'}:
            joints.append((r, 0.040))               # A / C pillar
    side_idx = [i for i in range(S - 1) if ks[i] == 'side']
    inner = [r for r in range(1, S - 1) if ks[r - 1] == 'side' and ks[r] == 'side']
    if len(side_idx) >= 3 and inner and not spec.get('no_bpillar'):
        bx = spec['cab'] - 0.25
        r = min(inner, key=lambda r: abs(xs[r] - bx))
        joints.append((r, 0.030))                   # B pillar
    n = len(rings[0])
    for r, hw in joints:
        for chain in ((0, 1, 2), (n - 1, n - 2, n - 3)):
            pts = []
            for j in chain:
                c = np.array(rings[r][j], float)
                f = np.array(rings[r + 1][j], float); b = np.array(rings[r - 1][j], float)
                pf = c + (f - c) * min(hw / max(np.linalg.norm(f - c), 1e-6), 0.45)
                pb = c + (b - c) * min(hw / max(np.linalg.norm(b - c), 1e-6), 0.45)
                out = np.array([0.0, c[1], c[2] - (rings[r][0][2] - 0.35)])
                out /= max(np.linalg.norm(out), 1e-6)
                pts.append((pf + out * 0.005, pb + out * 0.005))
            for (f0, b0), (f1, b1) in zip(pts[:-1], pts[1:]):
                m.quad(tuple(f0), tuple(b0), tuple(b1), tuple(f1), uv='proj')


def build_gt(spec, lod):
    L = spec['L']; xf = L / 2; xr = -L / 2
    fa, ra = spec['axles']
    fns = gt_fns(spec)
    W, top, fend = fns
    m = Mesh(L)
    n_body = {-1: 96 if PCSET else 28, 0: 15, 2: 7}[lod]
    xs = stations(xf, xr, (fa, ra) if lod < 2 else (), n_body)
    m.loft([gt_ring(x, spec, fns, lod) for x in xs])
    # the glass house: belt -> roof, glass on the windscreen, side windows and rear glass, the roof painted
    cxs, roof = gt_cabin(spec, fns)
    rings = []
    for x, rz in zip(cxs, roof):
        belt = top(x) - 0.01
        wb = W(x) * spec.get('cab_wb', 0.86); wr = W(x) * spec.get('cab_wr', 0.62)   # (wider: the glass house blends into the flanks)
        if spec.get('bubble'):                      # (a dome from the front: one elliptic arc from the belt to the crown)
            half = _dome_half(wb, belt, rz)
        else:
            half = [(wb, belt), (wb - 0.06, belt + (rz - belt) * 0.55), (wr, rz - 0.015), (wr * 0.5, rz), (0.0, rz)]
        rings.append(np.array([(x, y, z) for y, z in half] + [(x, -y, z) for y, z in half[-2::-1]]))
    # ring points: 0 belt, 1 mid glass, 2 roof edge, 3, 4 roof, 5, 6 roof edge, 7 mid glass, 8 belt (other side);
    # quad k joins point k to k + 1 (k 8: across the belt, the glass house's floor)
    def glass(i, k):
        if k == 8:
            return False
        if i == 0:
            return True                             # the windscreen
        if i == len(cxs) - 2 and spec['layout'] != 'mid':
            return True                             # the rear glass
        sg = spec.get('side_glass')
        if sg and not (sg[0] <= i <= sg[1]):
            return False                            # (painted rear quarters)
        if not sg and 0.5 * (cxs[i] + cxs[i + 1]) < spec['cab'] - (0.45 if spec['layout'] == 'mid' else 0.80):
            return False                            # (painted rear quarters / engine-cover flank behind the windows)
        return k in (0, 1, 6, 7)                    # the side windows
    if spec.get('bubble') and spec['layout'] == 'rear':
        glass = _bubble_glass(spec, cxs)
    if spec.get('trace'):
        def glass(i, k):
            if k == 8:
                return False
            xm = 0.5 * (cxs[i] + cxs[i + 1])
            if xm > spec['trace']['header']:
                return True                         # the windscreen
            rg = spec['trace'].get('rear_glass')
            if rg and rg[1] < xm < rg[0]:
                return True                         # the rear window
            if xm < spec['trace']['side_end']:
                return False                        # (painted buttress / quarter)
            return k in (0, 1, 6, 7)
    elif spec.get('wedge'):
        def glass(i, k):
            if k == 8:
                return False
            xm = 0.5 * (cxs[i] + cxs[i + 1])
            if xm > spec['ws_top']:
                return True                         # the long windscreen
            if xm < spec['cab'] - 0.45:
                return False                        # (painted buttress / engine cover)
            return k in (0, 1, 6, 7)
    m.loft(rings, cap_front=False, cap_back=spec['layout'] == 'mid', glass=glass)
    if lod < 2 and not spec.get('no_pillars'):
        _gt_pillars(m, spec, rings, glass)
    # the headliner: a dark lining just under the roof, so from the seat the roof is black, not the livery
    if lod < 2:
        lining = []
        for r in rings[1:]:
            row = [np.array(r[k]) * np.array([1, 0.97, 1]) - np.array([0, 0, 0.015]) for k in range(1, 8)]
            lining.append(row)
        m.sheet(lining, uv='carbon', shade=0.35)
    if lod >= 2:
        _gt_wing(m, spec, fns, lod)
        return m
    _gt_wing(m, spec, fns, lod)
    # splitter, canards, bonnet vents, side skirts, diffuser, lights, mirrors
    if spec.get('round_nose'):
        # a splitter blade following the rounded nose's plan, 20 mm proud of it
        xs_ = np.linspace(xf - 0.30, xf, 8)
        hw_ = [min(W(x) * 0.97, 0.95) for x in xs_]
        out_ = [(x, -h) for x, h in zip(xs_, hw_)] + [(xf + 0.02, -hw_[-1] * 0.7), (xf + 0.02, hw_[-1] * 0.7)] + [(x, h) for x, h in zip(xs_[::-1], hw_[::-1])]
        V_ = []
        for (x, y) in out_:
            V_.append((x, y, 0.09)); V_.append((x, y, 0.07))
        n_ = len(out_)
        V_.append((xf - 0.15, 0.0, 0.09)); V_.append((xf - 0.15, 0.0, 0.07))
        F_ = []
        for i in range(n_):
            j = (i + 1) % n_
            F_ += [[2 * n_, 2 * i, 2 * j], [2 * n_ + 1, 2 * j + 1, 2 * i + 1], [2 * i, 2 * i + 1, 2 * j + 1], [2 * i, 2 * j + 1, 2 * j]]
        m.part(V_, F_, uv='carbon')
    else:
        m.box((xf - 0.28, -0.90, 0.07), (xf + 0.05, 0.90, 0.095), uv='carbon')
    for s in (-1, 1):
        for k in range(0 if spec.get('no_canards') else 2):
            x0 = xf - 0.18 - k * 0.12
            m.quad((x0 + 0.10, s * 0.78, 0.30 + k * 0.08), (x0 - 0.10, s * (W(x0) + 0.04), 0.33 + k * 0.08), (x0 - 0.10, s * (W(x0) + 0.04), 0.345 + k * 0.08), (x0 + 0.10, s * 0.78, 0.315 + k * 0.08), uv='carbon')
        # side skirt
        m.box((fa - 0.42, s * W(0.0) - 0.04 if s > 0 else -W(0.0) - 0.03, 0.08), (ra + 0.44, s * W(0.0) + 0.03 if s > 0 else -W(0.0) + 0.04, 0.16), uv='carbon')
        # fender louvres behind the front wheels' tops
        for k in range(0 if spec.get('no_louvres') else (4 if lod < 0 else 2)):
            xl = fa + 0.10 - k * 0.11
            yl0, yl1 = s * W(xl) * 0.70, s * W(xl) * 0.90
            zl = fend(xl) + 0.008
            m.quad((xl, yl0, zl), (xl - 0.05, yl0, zl - 0.004), (xl - 0.05, yl1, zl - 0.02), (xl, yl1, zl - 0.016), uv='carbon', shade=0.35)
        _gt_lights(m, spec, fns, s)
        # mirror on the door
        mx = spec['cab'] + 0.78; my = s * W(mx) * 0.88; mz = top(mx) + 0.04
        if lod < 0:
            m.mirrors = getattr(m, 'mirrors', []) + [(mx - 0.06 - 0.003, my + s * 0.068, mz + 0.09, 0.062, 0.034)]
        m.box((mx - 0.03, my - 0.012, mz - 0.02), (mx + 0.02, my + 0.012, mz + 0.06), uv='carbon')
        m.box((mx - 0.06, my - 0.004 if s > 0 else my - 0.14, mz + 0.05), (mx + 0.04, my + 0.14 if s > 0 else my + 0.004, mz + 0.13), uv='paint' if lod < 0 else 'carbon')
    bx = spec['bonnet_x']
    if spec.get('twin_hood_vents'):              # (two separate vents either side of the bonnet's middle)
        for s in (-1, 1):
            for k in range(5 if lod < 0 else 3):
                x0 = bx + 0.05 - k * 0.09
                y0, y1 = s * 0.14, s * 0.46
                m.quad((x0, y0, top(x0) + 0.008), (x0, y1, top(x0) + 0.008), (x0 - 0.05, y1, top(x0 - 0.05) + 0.008), (x0 - 0.05, y0, top(x0 - 0.05) + 0.008), uv='carbon', shade=0.2)
    else:
        for k in range(3 if lod < 0 else 2):
            x0 = bx - 0.05 - k * 0.12
            m.quad((x0, -0.30, top(x0) + 0.006), (x0, 0.30, top(x0) + 0.006), (x0 - 0.06, 0.30, top(x0 - 0.06) + 0.006), (x0 - 0.06, -0.30, top(x0 - 0.06) + 0.006), uv='carbon', shade=0.35)
    m.quad((xr - 0.004, -0.80, 0.09), (xr - 0.004, 0.80, 0.09), (xr - 0.004, 0.80, 0.34), (xr - 0.004, -0.80, 0.34), uv='carbon', shade=0.5)
    for k in range(-2, 3):
        m.box((xr - 0.02, k * 0.28 - 0.008, 0.08), (xr + 0.30, k * 0.28 + 0.008, 0.32), uv='carbon')
    # tail lights: a bar across the tail (an LED strip on most, round pairs on the rear-engined car)
    zt = top(xr + 0.05) - 0.10
    if spec['lights'] == 'round':
        for s in (-1, 1):
            m.quad((xr - 0.006, s * 0.55, zt - 0.03), (xr - 0.006, s * 0.80, zt - 0.03), (xr - 0.006, s * 0.80, zt + 0.02), (xr - 0.006, s * 0.55, zt + 0.02), uv='red', shade=1.4)
    m.quad((xr - 0.006, -0.82, zt + 0.02), (xr - 0.006, 0.82, zt + 0.02), (xr - 0.006, 0.82, zt + 0.045), (xr - 0.006, -0.82, zt + 0.045), uv='red', shade=1.4)
    m.quad((xr - 0.006, -0.05, 0.36), (xr - 0.006, 0.05, 0.36), (xr - 0.006, 0.05, 0.45), (xr - 0.006, -0.05, 0.45), uv='red', shade=1.4)
    if lod < 0:
        m.box((xr - 0.03, -0.03, 0.30), (xr + 0.01, 0.03, 0.34), uv='yellow')
        rz = max(gt_cabin(spec, fns)[1])
        cx_, cz_ = gt_cabin(spec, fns)
        roof_at = lambda x: float(np.interp(x, cx_[::-1], cz_[::-1]))     # (the roof's height where a part stands on it)
        if spec.get('trace'):
            ra_ = roof_at(spec['cab'] - 0.32) - 0.01
            m.box((spec['cab'] - 0.35, -0.004, ra_), (spec['cab'] - 0.29, 0.004, ra_ + 0.12), uv='carbon')   # antenna, on the roof
        else:
            m.box((spec['cab'] - 0.35, -0.004, rz), (spec['cab'] - 0.29, 0.004, rz + 0.12), uv='carbon')    # antenna
    if lod < 2:
        _gt_extras(m, spec, fns)
    if lod < 0 and PCSET:
        # the PC's close-up details: twin exhausts under the tail, the refuelling coupling in the rear
        # side window, the roof's position lights, the front tow eye
        ey, ez, er = spec.get('exhaust') or (0.36, 0.20, 0.048)
        for s in ((-1, 1) if spec.get('exhaust', True) is not False else ()):   # (False: the pipes exit at the sides)
            m.cyl((xr + 0.22, s * ey, ez), (xr - 0.03, s * ey, ez), er, sides=12, uv='grey', shade=1.1)
            m.cyl((xr - 0.026, s * ey, ez), (xr + 0.24, s * ey, ez), er * 0.75, sides=12, uv='carbon', shade=0.3, caps=False)   # the dark inside
        xs_, roof = gt_cabin(spec, fns)
        xfc = spec['cab'] - 0.55; zfc = top(xfc) + 0.12
        if not spec.get('no_filler'):
            m.cyl((xfc, W(xfc) * 0.80, zfc), (xfc, W(xfc) * 0.80 + 0.03, zfc), 0.04, sides=12, uv='grey', shade=1.1)
        for s in (-1, 1):
            if spec.get('trace'):
                continue                            # (traced roofs: no position lights -- they stood clear of the curved roof)
            m.box((spec['cab'] + 0.05, s * 0.10 - 0.012, rz - 0.004), (spec['cab'] + 0.12, s * 0.10 + 0.012, rz + 0.012), uv='red' if s > 0 else 'white', shade=1.3)
        if not spec.get('no_tow'):
            m.tube([(xf - 0.02, 0.25, 0.16), (xf + 0.015, 0.25, 0.16), (xf + 0.015, 0.25, 0.20)], 0.009, sides=6, uv='yellow')
    return m


def _gt_wing(m, spec, fns, lod):
    L = spec['L']; xr = -L / 2
    W, top, fend = fns
    wz = spec['wing_z']; ws = spec['wing_span']
    wb = spec.get('wing_back', 0.0)            # (hung out behind the tail on long swan necks)
    x0 = xr + 0.10 - wb
    m.box((x0, -ws, wz), (x0 + 0.30, ws, wz + 0.03), uv='carbon')
    if lod < 2:
        m.box((x0 - 0.04, -ws, wz + 0.035), (x0 + 0.10, ws, wz + 0.055), uv='carbon')
        for s in (-1, 1):
            m.box((x0 - 0.05, s * ws - 0.008, wz - spec.get('endplate_drop', 0.12)), (x0 + 0.34, s * ws + 0.008, wz + 0.08), uv='second')
            # swan-neck uprights from the boot lid
            yb = s * 0.42
            if wb:                                   # (a swan neck: from the deck, up and back, curling onto the wing's top)
                xm = x0 + 0.40 + wb * 1.6
                m.tube([(xm, yb, top(xm) - 0.01), (xm - 0.22, yb, wz + 0.06), (x0 + 0.30, yb, wz + 0.09),
                        (x0 + 0.16, yb, wz + 0.035)], 0.016, uv='carbon')
            else:
                m.tube([(x0 + 0.40, yb, top(x0 + 0.40)), (x0 + 0.28, yb, wz + 0.07), (x0 + 0.16, yb, wz + 0.07)], 0.012, uv='carbon')


def _flank_y(spec, fns, x, z):
    """the body's half width at (x, z) on the flank, from the section's own outline (as gt_ring)"""
    W, top, fend = fns
    w = W(x); f = fend(x)
    pts = [(0.20, w * 0.97), (0.50, w), (f - 0.12, w * 0.985), (f - 0.025, w * 0.93), (f, w * 0.84)]
    if z <= pts[0][0]:
        return pts[0][1]
    for (z0, y0), (z1, y1) in zip(pts[:-1], pts[1:]):
        if z <= z1:
            return y0 + (y1 - y0) * (z - z0) / max(z1 - z0, 1e-6)
    return pts[-1][1]


def _gt_extras(m, spec, fns):
    """per-make details: hexagonal side intakes behind the doors, a roof scoop, an open mesh tail"""
    W, top, fend = fns
    L = spec['L']; xr = -L / 2; cab = spec['cab']
    if spec.get('hex_intake'):
        xc, zc = spec.get('hex_at', (cab - 0.78, 0.56))
        hs = spec.get('hex_scale', 1.0)
        hx = [(0.26 * hs, 0.0), (0.14 * hs, 0.17 * hs), (-0.20 * hs, 0.17 * hs), (-0.26 * hs, -0.02 * hs), (-0.14 * hs, -0.17 * hs), (0.18 * hs, -0.15 * hs)]
        for s in (-1, 1):
            pts = [(xc + dx, s * (_flank_y(spec, fns, xc + dx, zc + dz) + 0.004), zc + dz) for dx, dz in hx]
            V = [(xc, s * (_flank_y(spec, fns, xc, zc) + 0.004), zc)] + pts
            F = [[0, 1 + i, 1 + (i + 1) % 6] if s > 0 else [0, 1 + (i + 1) % 6, 1 + i] for i in range(6)]
            m.part(V, F, uv='carbon', flat=True, shade=0.25)
            # (the intake's dark inner mesh: a smaller hexagon set just proud of the outer one)
            Vi = [(xc, s * (_flank_y(spec, fns, xc, zc) + 0.007), zc)] + [
                (xc + dx * 0.72, s * (_flank_y(spec, fns, xc + dx * 0.72, zc + dz * 0.72) + 0.006), zc + dz * 0.72) for dx, dz in hx]
            m.part(Vi, F, uv='carbon', flat=True, shade=0.08)
    if spec.get('scallop'):                     # (the deep dark scallop from the door into the intake ahead of the rear wheel)
        P = spec['scallop']
        xc = sum(p[0] for p in P) / len(P); zc = sum(p[1] for p in P) / len(P)
        n = len(P)
        for s in (-1, 1):
            V = [(xc, s * (_flank_y(spec, fns, xc, zc) - 0.02), zc)] + [(x, s * (_flank_y(spec, fns, x, z) + 0.004), z) for x, z in P]
            F = [[0, 1 + i, 1 + (i + 1) % n] if s > 0 else [0, 1 + (i + 1) % n, 1 + i] for i in range(n)]
            m.part(V, F, uv='carbon', flat=True, shade=0.12)
    if spec.get('roof_scoop'):
        rz = max(gt_cabin(spec, fns)[1])
        x1, x0 = cab - 0.02, cab - 0.62
        def ramp(V):                            # (narrow and flush at the back, the open mouth at the front)
            V = V.copy(); t = (V[:, 0] - x0) / (x1 - x0)
            V[:, 1] *= 0.55 + 0.45 * t
            up = V[:, 2] > rz
            V[up, 2] = rz - 0.02 + 0.06 * t[up]
            return V
        m.box((x0, -0.15, rz - 0.03), (x1, 0.15, rz + 0.04), uv='second', taper=ramp)
        m.quad((x1 + 0.002, -0.12, rz), (x1 + 0.002, 0.12, rz), (x1 + 0.002, 0.12, rz + 0.035), (x1 + 0.002, -0.12, rz + 0.035), uv='carbon', shade=0.15)
    if spec.get('bonnet_duct'):                 # (one big duct in the middle of the bonnet, louvred)
        fa, ra = spec['axles']
        for k in range(6):
            x0 = fa + 0.05 - k * 0.09
            m.quad((x0, -0.26, top(x0) + 0.008), (x0, 0.26, top(x0) + 0.008), (x0 - 0.06, 0.26, top(x0 - 0.06) + 0.008), (x0 - 0.06, -0.26, top(x0 - 0.06) + 0.008), uv='carbon', shade=0.15)
    if spec.get('fender_exit'):                 # (a tall exit vent behind each front wheel, leaning back)
        fa, ra = spec['axles']
        for s in (-1, 1):
            for k in range(3):
                x0 = fa - 0.46 - k * 0.045
                ya, yb = s * (_flank_y(spec, fns, x0, 0.30) + 0.006), s * (_flank_y(spec, fns, x0 - 0.08, 0.68) + 0.006)
                m.quad((x0, ya, 0.30), (x0 - 0.025, ya, 0.30), (x0 - 0.105, yb, 0.68), (x0 - 0.08, yb, 0.68), uv='carbon', shade=0.15)
    if spec.get('rear_vent'):                   # (an upright vent in the flank just ahead of each rear wheel)
        fa, ra = spec['axles']
        for s in (-1, 1):
            for k in range(3):
                x0 = ra + 0.62 - k * 0.045
                y = s * (_flank_y(spec, fns, x0, 0.45) + 0.006)
                m.quad((x0, y, 0.30), (x0 - 0.025, y, 0.30), (x0 - 0.025, y, 0.62), (x0, y, 0.62), uv='carbon', shade=0.15)
    if spec.get('corner_vents'):                # (upright slats at the tail's corners, behind the rear wheels)
        for s in (-1, 1):
            for k in range(4):
                x0 = xr + 0.30 - k * 0.055
                y = s * (_flank_y(spec, fns, x0, 0.40) + 0.006)
                m.quad((x0, y, 0.22), (x0 - 0.03, y, 0.22), (x0 - 0.03, y, 0.58), (x0, y, 0.58), uv='carbon', shade=0.15)
    if spec.get('side_exhaust'):                # (side-exit pipes in the sill, just ahead of the rear wheels)
        fa, ra = spec['axles']
        xe = ra + 0.52
        for s in (-1, 1):
            ye = W(xe) + 0.01
            m.cyl((xe, s * (ye - 0.12), 0.17), (xe, s * (ye + 0.015), 0.17), 0.04, sides=10, uv='grey', shade=1.1)
            m.cyl((xe, s * (ye + 0.012), 0.17), (xe, s * (ye - 0.10), 0.17), 0.03, sides=10, uv='carbon', shade=0.3, caps=False)
    if spec.get('deck_vents'):                  # (two louvred openings in the engine cover)
        for s in (-1, 1):
            xa, xb = cab - 1.20, xr + 0.45
            x = xa
            while x > xb:
                y0, y1 = s * 0.10, s * 0.42
                z0, z1 = top(x) + 0.006, top(x - 0.04) + 0.006
                m.quad((x, y0, z0), (x, y1, z0), (x - 0.04, y1, z1), (x - 0.04, y0, z1), uv='carbon', shade=0.15)
                x -= 0.07
    if spec.get('mesh_tail'):
        za, zb = 0.36, top(xr + 0.05) - 0.16
        m.quad((xr - 0.008, -0.74, za), (xr - 0.008, 0.74, za), (xr - 0.008, 0.74, zb), (xr - 0.008, -0.74, zb), uv='carbon', shade=0.18)
        z = za + 0.03
        while z < zb - 0.01:
            m.quad((xr - 0.012, -0.74, z), (xr - 0.012, 0.74, z), (xr - 0.012, 0.74, z + 0.008), (xr - 0.012, -0.74, z + 0.008), uv='carbon', shade=0.55)
            z += 0.045


def _gt_lights(m, spec, fns, s):
    W, top, fend = fns
    L = spec['L']; xf = L / 2
    st = spec['lights']
    x0 = xf - 0.14
    y0 = s * W(x0) * 0.74
    z0 = top(x0) - 0.03
    if st == 'round':
        for k in range(6):
            a0, a1 = k * np.pi / 3, (k + 1) * np.pi / 3
            m.part(np.array([[x0 + 0.01, y0, z0], [x0, y0 + 0.09 * np.cos(a0), z0 + 0.09 * np.sin(a0)], [x0, y0 + 0.09 * np.cos(a1), z0 + 0.09 * np.sin(a1)]]),
                   [[0, 1, 2]], uv='white', flat=True, shade=1.5)
    elif st == 'eye':                                 # a narrow swept "eye" with a vertical slot (mid-engined cars)
        m.quad((x0 + 0.04, y0 - s * 0.16, z0), (x0 + 0.04, y0 + s * 0.06, z0 - 0.02), (x0 - 0.08, y0 + s * 0.12, z0 + 0.02), (x0 - 0.04, y0 - s * 0.10, z0 + 0.04), uv='white', shade=1.5)
    elif st == 'bar':                                 # a three-bar signature and a light bar between them
        for k in range(3):
            yy = y0 - s * (0.08 - k * 0.06)
            m.quad((x0 + 0.03, yy, z0 - 0.04), (x0 + 0.03, yy + s * 0.02, z0 - 0.04), (x0 + 0.02, yy + s * 0.02, z0 + 0.05), (x0 + 0.02, yy, z0 + 0.05), uv='white', shade=1.5)
    else:                                             # slim LED units
        m.quad((x0 + 0.04, y0 - s * 0.14, z0 - 0.01), (x0 + 0.04, y0 + s * 0.10, z0 - 0.015), (x0 + 0.01, y0 + s * 0.10, z0 + 0.03), (x0 + 0.01, y0 - s * 0.14, z0 + 0.035), uv='white', shade=1.5)


def gt_side_w(spec, z=0.50):
    W, top, fend = gt_fns(spec)
    return lambda x: W(x)


# ====================================================================== cockpits (Art. 13 of the LMH / LMDh rules)
# Cabin coordinates: metres, +X forward, +Y left, +Z up from the ground; the reference plane of the survival
# cell (Zsc) sits on the floor at z 0.05. They match COCKPIT in src/render.cpp and the dash displays in
# Renderer::drawNewInstruments.
ZSC = 0.05
XSC = -0.62                      # Xsc: the front face of the rear rollover structure
DRV_Y = 0.17                     # the driver sits on the left; wheel centre >= 165 mm (LMDh) / 150 mm (LMH) out
PROTO_EYE = (-0.30, DRV_Y, 0.78)
PROTO_WHEEL = (0.15, DRV_Y, 0.612)


def proto_interior():
    """The prototype cockpit to Art. 13 / 14 / 15.1: a two-place carbon survival cell, the driver on the
    left; H2 leg volumes for both occupants (355 mm wide, 350 mm high, floor <= Zsc + 200, front face
    1570 mm ahead of Xsc); H3/H4 room up to Zsc + 500 with the cell's sides at least that high; the
    headrest padding 85 mm ahead of Xsc; the wheel's top >= Zsc + 650 and the dash >= 50 mm from it; front
    and rear rollover structures (>= Zsc + 935 / 945, >= 600 mm apart); the ESS compartment, auxiliary
    battery and electronics in the passenger place; pedals >= 250 mm behind the front bulkhead."""
    m = Mesh(5.0)
    cw, ct = canopy_fns({})
    yd = DRV_Y
    floor = ZSC + 0.012
    x_ped = XSC + 1.57               # H2's forward face: the foremost pedal
    x_bulk = x_ped + 0.30            # the front bulkhead of the cell
    sill = ZSC + 0.56                # the cell's sides beside H3 (>= Zsc + 500)
    # the survival cell: an open U section from the rear bulkhead (Xsc) to the front bulkhead, its sides rolling
    # over at the top into the door openings; narrowing into the foot wells
    rings = []
    for x in np.linspace(XSC, x_bulk, 12):
        f = float(sstep(0.25, x_ped, x))
        hw = 0.50 - 0.07 * f                         # half width inside the cell
        sz = sill + 0.05 * f                         # the sills rise a little towards the dash
        prof = [(-hw - 0.06, sz - 0.03), (-hw - 0.03, sz + 0.02), (-hw, sz), (-hw, floor + 0.10), (-hw + 0.06, floor),
                (hw - 0.06, floor), (hw, floor + 0.10), (hw, sz), (hw + 0.03, sz + 0.02), (hw + 0.06, sz - 0.03)]
        rings.append([(x, y, z) for y, z in prof])
    m.sheet(rings, uv='carbon', shade=0.75)
    m.quad((XSC, -0.50, floor), (XSC, 0.50, floor), (XSC, 0.50, sill), (XSC, -0.50, sill), uv='carbon', shade=0.55)   # rear bulkhead
    m.quad((x_bulk, -0.43, floor), (x_bulk, 0.43, floor), (x_bulk, 0.43, sill + 0.05), (x_bulk, -0.43, sill + 0.05), uv='carbon', shade=0.5)
    # the central tunnel between the two leg volumes (their inboard faces are symmetric, not overlapping)
    m.box((0.0, -0.012, floor), (x_bulk, 0.012, floor + 0.20), uv='carbon', shade=0.6)
    # orange trim along both sills and round the driver's foot well
    for s in (-1, 1):
        m.quad((XSC + 0.05, s * 0.505, sill + 0.005), (x_bulk - 0.05, s * 0.435, sill + 0.055),
               (x_bulk - 0.05, s * 0.448, sill + 0.058), (XSC + 0.05, s * 0.518, sill + 0.008), uv='orange', shade=1.5)
    m.quad((0.25, yd - 0.18, floor + 0.002), (x_ped, yd - 0.18, floor + 0.002), (x_ped, yd - 0.165, floor + 0.002), (0.25, yd - 0.165, floor + 0.002), uv='orange', shade=1.4)
    m.quad((0.25, yd + 0.165, floor + 0.002), (x_ped, yd + 0.165, floor + 0.002), (x_ped, yd + 0.18, floor + 0.002), (0.25, yd + 0.18, floor + 0.002), uv='orange', shade=1.4)
    # leg padding either side of the driver's leg volume (Art. 14.7), clear of the 355 mm volume
    for s in (-1, 1):
        y0 = yd + s * 0.18
        m.box((0.05, min(y0, y0 + s * 0.05), floor + 0.10), (x_ped - 0.05, max(y0, y0 + s * 0.05), floor + 0.33), uv='grey', shade=0.65)
    # the dash cowl: its face towards the driver 50 mm clear of the wheel (the wheel's plate ends at x 0.19)
    x_dash = PROTO_WHEEL[0] + 0.04 + 0.06
    cow = []
    for x in np.linspace(x_dash, x_bulk, 6):
        prof = []
        for y in np.linspace(-0.44, 0.44, 13):
            hump = 0.03 * np.exp(-((y - yd) / 0.20) ** 2)            # over the driver's display
            prof.append((x, y, sill + 0.02 + hump + 0.02 * float(sstep(x_dash, 0.7, x)) - 0.05 * (abs(y) / 0.44) ** 2))
        cow.append(prof)
    m.sheet(cow, uv='grey', shade=0.85)
    m.sheet([[(x_dash, y, floor + 0.36) for y in np.linspace(-0.44, 0.44, 13)], cow[0]], uv='carbon', shade=0.6)
    m.quad((x_dash - 0.005, yd - 0.24, sill + 0.035), (x_dash - 0.005, yd + 0.24, sill + 0.035),
           (x_dash - 0.005, yd + 0.24, sill + 0.047), (x_dash - 0.005, yd - 0.24, sill + 0.047), uv='orange', shade=1.6)
    # the housing behind the driver's display (the game draws the display on its face at x 0.43)
    m.box((0.455, yd - 0.19, 0.65), (0.56, yd + 0.19, 0.735), uv='carbon', shade=0.55)
    # switch panels either side of the wheel, the master switch (Art. 13.20: a red spark in a blue triangle) and the
    # extinguisher button on the dash
    for s in (-1, 1):
        y0 = yd + s * 0.27
        m.box((x_dash, y0 - 0.06, floor + 0.38), (x_dash + 0.06, y0 + 0.06, floor + 0.52), uv='carbon', shade=0.65)
        for k in range(3):
            yk = y0 + s * (k - 1) * 0.035
            m.box((x_dash - 0.008, yk - 0.010, floor + 0.45), (x_dash, yk + 0.010, floor + 0.47), uv=('green', 'red', 'blue')[k], shade=1.5)
    m.part(np.array([[x_dash - 0.006, yd - 0.39, sill - 0.03], [x_dash - 0.006, yd - 0.36, sill - 0.03], [x_dash - 0.006, yd - 0.375, sill - 0.005]]),
           [[0, 1, 2]], uv='blue', flat=True, shade=1.5)
    m.cyl((x_dash, yd - 0.33, sill - 0.02), (x_dash - 0.012, yd - 0.33, sill - 0.02), 0.014, sides=12, uv='red', shade=1.3)
    # the driver's seat on its own centre line: back, cushion, side bolsters with orange edges
    sx = XSC + 0.10
    m.quad((sx, yd - 0.20, floor + 0.05), (sx, yd + 0.20, floor + 0.05), (sx + 0.14, yd + 0.20, floor + 0.62), (sx + 0.14, yd - 0.20, floor + 0.62), uv='grey', shade=0.7)
    m.quad((sx + 0.02, yd - 0.20, floor + 0.06), (sx + 0.02, yd + 0.20, floor + 0.06), (0.05, yd + 0.20, floor + 0.12), (0.05, yd - 0.20, floor + 0.12), uv='grey', shade=0.75)
    for s in (-1, 1):
        m.box((sx, yd + s * 0.22 - 0.035, floor + 0.05), (0.05, yd + s * 0.22 + 0.035, floor + 0.26), uv='carbon', shade=0.7)
        m.box((sx + 0.02, yd + s * 0.22 - 0.04, floor + 0.26), (0.05, yd + s * 0.22 + 0.04, floor + 0.275), uv='orange', shade=1.3)
    # the headrest padding (Art. 14.6): behind the helmet, its front 85 mm ahead of Xsc, and either side of it
    hz = PROTO_EYE[2]
    m.box((XSC, yd - 0.13, hz - 0.16), (XSC + 0.085, yd + 0.13, hz + 0.08), uv='blue', shade=0.75)
    for s in (-1, 1):
        m.box((XSC, yd + s * 0.17 - 0.05, hz - 0.20), (XSC + 0.26, yd + s * 0.17 + 0.05, hz - 0.02), uv='blue', shade=0.65)
    # harness: two shoulder straps over the seat back
    for y in (yd - 0.08, yd + 0.08):
        m.quad((sx + 0.13, y - 0.022, floor + 0.60), (sx + 0.13, y + 0.022, floor + 0.60), (sx + 0.38, y + 0.022, floor + 0.20),
               (sx + 0.38, y - 0.022, floor + 0.20), uv='red', shade=1.0)
    # the passenger place: the ESS compartment's top, the auxiliary battery and the electronics (Art. 13.6.2)
    yp = -yd
    m.box((XSC + 0.05, yp - 0.20, floor), (0.10, yp + 0.20, floor + 0.20), uv='carbon', shade=0.55)
    m.box((XSC + 0.05, yp - 0.185, floor + 0.20), (0.10, yp + 0.185, floor + 0.205), uv='orange', shade=1.2)   # the HV warning edge
    m.box((0.15, yp - 0.12, floor), (0.42, yp + 0.06, floor + 0.16), uv='grey', shade=0.6)
    for k in range(3):
        m.box((0.48 + k * 0.12, yp - 0.13, floor), (0.58 + k * 0.12, yp + 0.10, floor + 0.11), uv='carbon', shade=0.7)
    m.cyl((XSC + 0.12, yp + 0.16, floor + 0.21), (XSC + 0.12, yp + 0.16, floor + 0.48), 0.06, sides=12, uv='red', shade=1.1)   # extinguisher
    # (no roll cage: the rollover hoops and canopy-frame tubes followed this generic canopy, not each car's,
    # and stuck out through the bodywork wherever the cabin was drawn round a car)
    # the rear-view camera screen on the passenger side of the dash (the game draws its picture on the face)
    m.box((0.50, -0.33, 0.64), (0.54, -0.11, 0.72), uv='carbon', shade=0.5)
    # the pedals in the driver's foot well: throttle, brake (no clutch pedal: paddle clutch)
    for k, y in enumerate((yd - 0.07, yd + 0.07)):
        m.box((x_ped, y - 0.04, floor + 0.04), (x_ped + 0.03, y + 0.04, floor + 0.17), uv='grey' if k == 0 else 'carbon', shade=0.8)
    m.box((x_ped - 0.10, yd - 0.17, floor), (x_ped - 0.02, yd + 0.17, floor + 0.03), uv='rubber', shade=0.6)     # foot rest
    # the steering column from the wheel to the bulkhead
    m.tube([(PROTO_WHEEL[0] + 0.04, yd, PROTO_WHEEL[2] - 0.01), (x_bulk, yd, floor + 0.42)], 0.022, sides=8, uv='grey', shade=0.6)
    return m


def mirror_y(m):
    """swap a mesh left for right (the GT3 interior was laid out right-hand drive)"""
    out = []
    for P, n, u, g, fn, sh in m.tris:
        P = P[[0, 2, 1]] * np.array([1, -1, 1]); n = n[[0, 2, 1]] * np.array([1, -1, 1])
        if not isinstance(u, str):
            u = u[[0, 2, 1]]
        out.append((P, n, u, g, fn * np.array([1, -1, 1]), sh))
    m.tris = out
    return m


GT_EYE = (-0.28, 0.38, 1.05)     # LMGT3: left-hand drive, as all the WEC cars run
GT_WHEEL = (0.14, 0.38, 0.86)


def gt_interior():
    """the LMGT3 cockpit: the production car's cabin with the seat and the compulsory rear-view camera
    screen, left-hand drive (no roll cage: it showed through the roof of the cars drawn with it)"""
    m = mirror_y(G.hd_gt_interior())
    m.box((0.66, -0.13, 1.045), (0.70, 0.13, 1.115), uv="grey", shade=0.45)    # the rear-view camera screen
    return m
