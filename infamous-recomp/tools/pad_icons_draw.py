"""pad_icons_draw.py: button icons for seven controllers in the style of the game's own ones (navy buttons, thin light edge, steel
plates with heavy letters, tilted sticks). Everything is drawn here from shapes; letters: Libre Franklin (SIL Open Font License),
the free relative of Franklin Gothic, which the game writes its texts in.
icon(pad, name) -> RGBA float array (straight alpha), 256 high. Pads: ds3 ds4 ds5 x360 xone xser swpro."""
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFont

SS = 3
HALO = (.55, .32)                             # soft shadow around the icons: reach and strength (1, 1 = version 3)
FONT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'fonts', 'LibreFranklin_wght.ttf')


def rgb(h):
    return np.array([int(h[i:i + 2], 16) for i in (1, 3, 5)], float) / 255


def sm(t):
    t = np.clip(t, 0, 1)
    return t * t * (3 - 2 * t)


class Cv:
    def __init__(s, w=256, h=256):
        s.w, s.h = w, h
        y, x = np.mgrid[0:h * SS, 0:w * SS]
        s.x, s.y = (x + .5) / SS - w / 2, (y + .5) / SS - h / 2
        s.c, s.a = np.zeros((h * SS, w * SS, 3)), np.zeros((h * SS, w * SS))

    def put(s, col, cov):
        col = rgb(col) if isinstance(col, str) else col
        if col.ndim == 1:
            col = col[None, None, :]
        a = cov + s.a * (1 - cov)
        s.c = np.where(a[..., None] > 1e-6, (col * cov[..., None] + s.c * (s.a * (1 - cov))[..., None]) / np.maximum(a, 1e-6)[..., None], 0)
        s.a = a

    def cov(s, d):
        return np.clip(.5 - d * SS, 0, 1)

    def fill(s, d, col, al=1.0):
        s.put(col, s.cov(d) * al)

    def line(s, d, w, col, al=1.0):
        s.fill(np.abs(d) - w / 2, col, al)

    def soft(s, d, r, col, al=1.0):          # soft shadow around a shape
        s.put(col, sm(1 - d / (r * HALO[0])) * al * HALO[1])

    def grad(s, stops, y0, y1, v=None):      # colours from y0 to y1
        t = np.clip(((s.y if v is None else v) - y0) / (y1 - y0), 0, 1)
        p = np.linspace(0, 1, len(stops))
        q = np.array([rgb(c) for c in stops])
        return np.dstack([np.interp(t, p, q[:, k]) for k in range(3)])

    def out(s):
        p = s.c * s.a[..., None]
        f = lambda q: q.reshape((s.h, SS, s.w, SS) + q.shape[2:]).mean((1, 3))
        a, p = f(s.a), f(p)
        return np.dstack([np.where(a[..., None] > 1e-6, p / np.maximum(a, 1e-6)[..., None], 0), a])


# ---- shapes as distance fields -----------------------------------------------------------------------------------------
def circ(x, y, r):
    return np.hypot(x, y) - r


def box(x, y, x0, y0, x1, y1, r=0):
    qx, qy = np.abs(x - (x0 + x1) / 2) - (x1 - x0) / 2 + r, np.abs(y - (y0 + y1) / 2) - (y1 - y0) / 2 + r
    return np.minimum(np.maximum(qx, qy), 0) + np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) - r


def poly(x, y, pts):
    if len(pts) > 12:                         # long outline: measured on the coarse grid, enlarged smoothly
        h, w = x.shape
        f = lambda q: q.reshape(h // SS, SS, w // SS, SS).mean((1, 3))
        d = _poly(f(x), f(y), pts)
        return np.asarray(Image.fromarray(d.astype(np.float32)).resize((w, h), Image.BICUBIC), float)
    return _poly(x, y, pts)


def _poly(x, y, pts):
    d, s = np.full(x.shape, 1e9), np.ones(x.shape)
    for i in range(len(pts)):
        (ax, ay), (bx, by) = pts[i], pts[i - 1]
        ex, ey, wx, wy = bx - ax, by - ay, x - ax, y - ay
        t = np.clip((wx * ex + wy * ey) / max(ex * ex + ey * ey, 1e-9), 0, 1)
        d = np.minimum(d, (wx - ex * t) ** 2 + (wy - ey * t) ** 2)
        c1, c2, c3 = y >= ay, y < by, ex * wy > ey * wx
        s = np.where((c1 & c2 & c3) | (~c1 & ~c2 & ~c3), -s, s)
    return s * np.sqrt(d)


def rpoly(x, y, pts):                        # corners (x, y, radius), each really rounded
    o, n = [], len(pts)
    for i in range(n):
        p, a, b = [np.array(pts[(i + k) % n][:2], float) for k in (0, -1, 1)]
        r = pts[i][2]
        u, v = a - p, b - p
        lu, lv = np.hypot(*u), np.hypot(*v)
        u, v = u / lu, v / lv
        h = np.arccos(np.clip(u @ v, -1, 1)) / 2
        if r <= 0 or h > 1.55:
            o.append(tuple(p))
            continue
        t = r / np.tan(h)
        c = p + (u + v) / np.hypot(*(u + v)) * r / np.sin(h)
        a0, a1 = np.arctan2(*(p + u * t - c)[::-1]), np.arctan2(*(p + v * t - c)[::-1])
        da = (a1 - a0 + np.pi) % (2 * np.pi) - np.pi
        for k in range(m := max(3, int(abs(da) * r ** .5 * 1.1) + 2)):
            q = a0 + da * k / (m - 1)
            o.append((c[0] + r * np.cos(q), c[1] + r * np.sin(q)))
    return poly(x, y, o)


def ell(x, y, a, b):
    k0, k1 = np.hypot(x / a, y / b), np.hypot(x / a ** 2, y / b ** 2)
    return k0 * (k0 - 1) / np.maximum(k1, 1e-6)


def cap_line(x, y, ax, ay, bx, by, w):       # stroke with flat ends
    L = np.hypot(bx - ax, by - ay)
    ux, uy = (bx - ax) / L, (by - ay) / L
    px, py = x - (ax + bx) / 2, y - (ay + by) / 2
    qx, qy = np.abs(px * ux + py * uy) - L / 2, np.abs(-px * uy + py * ux) - w / 2
    return np.minimum(np.maximum(qx, qy), 0) + np.hypot(np.maximum(qx, 0), np.maximum(qy, 0))


U = np.minimum


# ---- letters ------------------------------------------------------------------------------------------------------------
_F = {}
KERN = {'LT': -.10, 'L1': .02, 'RT': -.04, 'AR': -.02, 'TA': -.07, 'PT': -.03, 'CT': -.02}


def word(s, wght, track):                    # -> picture with 300 px high capitals, box of the ink
    if wght not in _F:
        f = ImageFont.truetype(FONT, 420)
        f.set_variation_by_axes([wght])
        _F[wght] = f
    f = _F[wght]
    b = f.getbbox('H')
    H = b[3] - b[1]
    X, xs = 100., []
    for i, c in enumerate(s):
        xs.append(X)
        X += f.getlength(c) + (track + KERN.get(s[i:i + 2], 0)) * H
    m = Image.new('L', (int(X) + 100, H + 200), 0)
    d = ImageDraw.Draw(m)
    for c, X in zip(s, xs):
        d.text((X, 100 - b[1]), c, font=f, fill=255)
    q = m.getbbox()
    return m.crop((q[0] - 8, 92, q[2] + 8, H + 108)), H


def text(cv, s, cx, cy, h, wght=900, sx=1.0, track=.05, M=None, maxw=None):
    """coverage of the text; h = height of the capitals; M = 2x2 matrix from picture to letter plane (for the tilted sticks)"""
    m, H = word(s, wght, track)
    if maxw and (m.size[0] - 16) * sx * h / H > maxw:
        sx = maxw / ((m.size[0] - 16) * h / H)
    k, n = H / h, SS * 2
    M = np.eye(2) if M is None else M
    A = np.array([[k / sx, 0], [0, k]]) @ M / n
    t = np.array([m.size[0] / 2, m.size[1] / 2]) - A @ np.array([(cx + cv.w / 2) * n, (cy + cv.h / 2) * n])
    g = m.transform((cv.w * n, cv.h * n), Image.AFFINE, (A[0, 0], A[0, 1], t[0], A[1, 0], A[1, 1], t[1]), Image.BICUBIC)
    a = np.asarray(g, float) / 255
    return a.reshape(cv.h * SS, 2, cv.w * SS, 2).mean((1, 3))


def shift(a, dx, dy):
    return np.roll(np.roll(a, round(dy * SS), 0), round(dx * SS), 1)


def blur(a, r):
    im = Image.fromarray((np.clip(a, 0, 1) * 255).astype(np.uint8))
    from PIL import ImageFilter
    return np.asarray(im.filter(ImageFilter.GaussianBlur(r * SS)), float) / 255


# ---- the looks ------------------------------------------------------------------------------------------------------------
NAVY = dict(cap=('#2b3644', '#23303c', '#26313e', '#36414e'), rim='#8393ab', low='#55647a')
COAL = dict(cap=('#2b2e34', '#222428', '#25272c', '#34373d'), rim='#8d939c', low='#565b64')
INK = dict(cap=('#1f2227', '#15171b', '#181a1e', '#26292f'), rim='#c3cad3', low='#6c747f')
GREY = dict(cap=('#45494f', '#3a3e43', '#3d4146', '#4c5056'), rim='#a3a9b1', low='#70767e')
PLATE = dict(cap=('#3b3e4b', '#383b48', '#40444f', '#4b4f59'), rim='#8a8e9c', low='#7a7e8a')
PLATE_COAL = dict(cap=('#3a3c41', '#33353a', '#3a3c42', '#474a50'), rim='#8b8e95', low='#777a81')
PLATE_INK = dict(cap=('#2c2f35', '#24272c', '#2a2d33', '#393d44'), rim='#b4bac3', low='#838a94')
PADS = {
    'x360':  dict(kind='xb', disc=COAL, plate=PLATE_COAL, sym=('#ffb01c', '#ee3b34', '#57bb38', '#2f86ea'),       # solid coloured buttons
                  gems=(dict(cap=('#eda41c', '#d98a08', '#dc900e', '#f2b53a'), rim='#ffe9a8', low='#ffd27a'), dict(cap=('#d8332d', '#b81f1c', '#bd2521', '#dc4a42'), rim='#ffb5ab', low='#f58478'),
                        dict(cap=('#4fae33', '#388f20', '#3d9525', '#62bb46'), rim='#c9f5ad', low='#97db7c'), dict(cap=('#2b78d6', '#195bb2', '#1e62ba', '#438ee0'), rim='#b5d9ff', low='#82b8f5'))),
    'ds3':   dict(kind='ps', disc=NAVY, plate=PLATE, sym=('#00dba5', '#f4607f', '#7ba0f4', '#e887d6'), sw=14.5, big=1.0),
    'ds4':   dict(kind='ps', disc=COAL, plate=PLATE_COAL, sym=('#2fd6a0', '#ff5a5f', '#7aa7ff', '#f08ac8'), sw=12.5, big=.95),
    'ds5':   dict(kind='ps', disc=INK, plate=PLATE_INK, sym=('#f3f5f8',) * 4, sw=12.5, big=.95),
    'xone':  dict(kind='xb', disc=NAVY, plate=PLATE, sym=('#f7d325', '#ee4540', '#62cf46', '#3fb0f0')),
    'xser':  dict(kind='xb', disc=INK, plate=PLATE_INK, sym=('#ffcb2b', '#ff4b40', '#75d13c', '#3f9dff')),
    'swpro': dict(kind='nx', disc=GREY, plate=dict(cap=('#4a4d53', '#404349', '#474a50', '#565a60'), rim='#a0a5ac', low='#8b9097'), sym=('#f3f5f8',) * 4),
}
WHITE = '#fbfbfd'
YEL = ('#cdc150', '#c0b443', '#b4a838')
FACE = {'xb': 'YBAX', 'nx': 'XABY'}          # top right bottom left
EDGE = 5.5                                    # black outline
LIT = False                                   # draw L1 / R1 / L2 without it: the yellow frame goes there (icon(..., lit=True))


def solid(cv, d, look, y0, y1, w=6.5, all_round=0.0, tl=(-.42, -.91)):
    """a button in the game's manner: black outline, slightly shaded face, light upper edge, faint lower edge"""
    if not LIT:
        cv.soft(d, 9, '#000000', .35)
        cv.fill(d, '#050608')
    e = d + EDGE
    cv.fill(e, cv.grad(look['cap'], y0, y1))
    gy, gx = np.gradient(d, 1 / SS)
    n = np.maximum(np.hypot(gx, gy), 1e-6)
    gx, gy = gx / n, gy / n
    up = sm((gx * tl[0] + gy * tl[1] - .30) / .62)
    dn = sm((gy - .45) / .5)
    b = cv.cov(e) * sm((e + w * 1.15) / (w * .35))      # a band just inside the outline
    cv.put(look['rim'], b * np.maximum(up, all_round) * .95)
    cv.put(look['low'], b * dn * (1 - up) * .8)


# ---- round buttons ------------------------------------------------------------------------------------------------------
def ps_field(cv, i, k, w):                   # k = size (1 = the original's), w = stroke
    x, y = cv.x, cv.y
    if i == 0:
        t, b, h = -88 * k + w * .9, 52 * k - w / 2, 80 * k - w * .85
        return np.abs(poly(x, y, [(0, t), (h, b), (-h, b)])) - w / 2, True
    if i == 1:
        return np.abs(circ(x, y, 80 * k - w / 2)) - w / 2, False
    if i == 2:
        q = 57 * k
        return U(cap_line(x, y, -q, -q, q, q, w * 1.04), cap_line(x, y, q, -q, -q, q, w * 1.04)), False
    q = 65 * k - w / 2
    return np.abs(box(x, y, -q, -q, q, q)) - w / 2, True


def tri_sharp(cv, k, w):                      # triangle with sharp outer corners
    x, y = cv.x, cv.y
    o = [(0, -88 * k), (81 * k, 53 * k), (-81 * k, 53 * k)]
    A, B, C = [np.array(p, float) for p in o]
    a, b, c = np.hypot(*(B - C)), np.hypot(*(A - C)), np.hypot(*(A - B))
    I = (a * A + b * B + c * C) / (a + b + c)
    r = abs((B - A)[0] * (C - A)[1] - (B - A)[1] * (C - A)[0]) / (a + b + c)
    f = 1 - w / r
    return np.maximum(poly(x, y, o), -poly(x, y, [tuple(I + (np.array(p) - I) * f) for p in o]))


def sq_sharp(cv, k, w):
    q = 65 * k
    return np.maximum(box(cv.x, cv.y, -q, -q, q, q), -box(cv.x, cv.y, -q + w, -q + w, q - w, q - w))


def symbol(cv, p, i, k=1.0, wk=1.0):          # -> coverage
    if p['kind'] == 'ps':
        w = p['sw'] * wk
        k *= p['big']
        if i == 0:
            return cv.cov(tri_sharp(cv, k, w * .98))
        if i == 3:
            return cv.cov(sq_sharp(cv, k, w))
        return cv.cov(ps_field(cv, i, k, w)[0])
    c = FACE[p['kind']][i]
    if p['kind'] == 'xb':
        return text(cv, c, 0, 0, 124 * k, min(900, 640 * wk), 1.0)
    return text(cv, c, 0, 0, 106 * k, min(900, 600 * wk), 1.0)


def face(p, i):
    cv = Cv()
    d = circ(cv.x, cv.y, 119)
    gem = p.get('gems')
    solid(cv, d, gem[i] if gem else p['disc'], -112, 112)
    s = symbol(cv, p, i)
    cv.put('#000000', blur(shift(s, 0, 2.5), 2.6 if gem else 2.2) * (.8 if gem else .55))
    cv.put(WHITE if gem else p['sym'][i], s)
    return cv.out()


def bare(p, i):                               # only the symbol, for the faded button cross in the HUD
    cv = Cv()
    s = symbol(cv, p, i, 1.24 if p['kind'] == 'ps' else 1.36, 1.25 if p['kind'] == 'ps' else 1.0)
    cv.put('#000000', blur(shift(s, 0, 1), 2.2) * .38)
    cv.put(p['sym'][i], s)
    return cv.out()


# ---- shoulder buttons ---------------------------------------------------------------------------------------------------
def plate_shape(pad, p, x, y, trig):          # left side; the right one is mirrored
    if pad == 'ds3':
        return rpoly(x, y, [(-92, -57, 15), (92, -57, 15), (92, 57, 15), (-92, 57, 15)])
    if pad == 'ds4':
        if trig:
            return rpoly(x, y, [(-64, -61, 40), (64, -61, 40), (80, 61, 15), (-80, 61, 15)])
        return rpoly(x, y, [(-94, -52, 34), (94, -52, 34), (94, 52, 15), (-94, 52, 15)])
    if pad == 'ds5':
        if trig:
            return rpoly(x, y, [(-52, -61, 46), (66, -61, 50), (74, 61, 15), (-88, 61, 15)])
        return rpoly(x, y, [(-94, -52, 15), (94, -52, 15), (88, 52, 40), (-88, 52, 40)])
    if pad == 'x360':
        if trig:
            return rpoly(x, y, [(-62, -61, 30), (62, -61, 44), (74, 61, 20), (-74, 61, 20)])
        return rpoly(x, y, [(-84, -46, 50), (92, -52, 20), (92, 52, 20), (-100, 52, 24)])
    if p['kind'] == 'xb':
        if trig:
            return rpoly(x, y, [(-60, -61, 62), (72, -61, 20), (72, 61, 14), (-78, 61, 14)])
        return rpoly(x, y, [(-88, -30, 26), (-34, -53, 60), (92, -53, 22), (92, 53, 14), (-102, 53, 14)])
    if trig:
        return rpoly(x, y, [(-88, -36, 16), (84, -61, 14), (84, 61, 14), (-88, 61, 14)])
    return rpoly(x, y, [(-74, -52, 14), (90, -52, 14), (90, 52, 14), (-98, 52, 14)])


def steel_text(cv, label, cx, cy, h, sx, track, maxw=None, plate=True):
    t = text(cv, label, cx, cy, h, 900, sx, track, maxw=maxw)
    if plate:
        cv.put('#000000', blur(shift(t, -1, -2), 4) * .55)
        g = t
        for k in range(1, 11):                # the light grey thickness below and to the right
            g = np.maximum(g, shift(t, k * .42, k * .5))
        cv.put('#9a9ca6', g)
    else:
        cv.put('#000000', blur(shift(t, 0, 3), 3) * .6)
    cv.put(WHITE, t)


def shoulder(pad, p, side, trig, label):
    cv = Cv(256, 128)
    x = cv.x if side == 'L' else -cv.x
    d = plate_shape(pad, p, x, cv.y, trig)
    solid(cv, d + 0, p['plate'], -54, 54, 5.0, .30, (-.2, -.98))
    m = 1 if side == 'L' else -1
    k = pad if p['kind'] == 'ps' or pad == 'x360' else p['kind']
    #            centre x, y, height of the letters, widest
    cx, cy, h, wide = {('ds3', 0): (0, 0, 66, 146), ('ds3', 1): (0, 0, 66, 146), ('ds4', 0): (0, 2, 60, 134), ('ds4', 1): (0, 10, 56, 108),
                       ('ds5', 0): (0, -3, 60, 134), ('ds5', 1): (-1, 11, 54, 102), ('x360', 0): (0, 3, 58, 134), ('x360', 1): (0, 10, 52, 94), ('xb', 0): (-1, 7, 58, 134), ('xb', 1): (2, 12, 54, 100),
                       ('nx', 0): (-2, 1, 60, 120), ('nx', 1): (-2, 10, 58, 124)}[k, int(trig)]
    steel_text(cv, label, cx * m - 1, cy - 2, h, 1.12 if not trig or k == 'ds3' else 1.0, .10 if len(label) > 1 else 0, wide)
    return cv.out()


# ---- sticks ---------------------------------------------------------------------------------------------------------------
def stick_move(p, side):                      # tilted, seen from the side, without a letter like the original's
    cv = Cv()
    m = -1 if side == 'L' else 1              # leans to its own side
    x, y = cv.x * m, cv.y
    a = np.radians(-56)                       # direction the top faces (right one), then the plane is squeezed along it
    fx, fy = np.cos(a), np.sin(a)
    cx, cy, R, k = 13, -33, 114, .62
    u, v = (x - cx) * fx + (y - cy) * fy, -(x - cx) * fy + (y - cy) * fx
    top = ell(u, v, R * k, R)
    side_ = ell(u + 16, v, R * k, R)
    cap = U(top, side_)
    # stem: goes from the middle of the cap away from the facing direction
    s0, s1 = -62, -138
    st = rpoly(u, v, [(s0 + 40, -58, 0), (s0 - 8, -54, 14), (s1 + 20, -66, 24), (s1, -36, 34), (s1, 36, 34), (s1 + 20, 66, 24), (s0 - 8, 54, 14), (s0 + 40, 58, 0)])
    al = U(cap, st)
    cv.soft(al - 1, 9, '#000000', .35)
    cv.fill(al, '#050608')
    cv.fill(st + EDGE, cv.grad(('#1d1d1f', '#38383b', '#4a4a4d', '#333336'), -52, 52, v))
    cv.put('#000000', cv.cov(st + EDGE) * sm(1 - (side_) / 30) * .75)
    cv.fill(side_ + EDGE, cv.grad(('#2a2a2d', '#55555a', '#3a3a3e'), -R, R, v))
    e = top + EDGE
    base = cv.grad(('#90909a', '#7c7c84', '#6d6d74', '#5f5f66'), R * k, -R * k, u)
    cv.fill(e, base)
    ring = ell(u, v, R * k * .70, R * .70)
    if p['kind'] == 'ps' and p['disc'] is NAVY:
        cv.put('#ffffff', cv.cov(e) * sm((u + 30) / 110) * .10)
    else:                                     # hollow top like on the newer controllers
        cv.fill(ring, cv.grad(('#54545b', '#68686f', '#7b7b83'), R * k * .7, -R * k * .7, u))
        cv.line(ring, 2.5, '#3d3d43', .8)
        if p is PADS['x360']:                 # four small bumps
            for a in (0, 90, 180, 270):
                bu, bv = R * k * .56 * np.cos(np.radians(a + 45)), R * .56 * np.sin(np.radians(a + 45))
                cv.fill(ell(u - bu + 2, v - bv, 5 * k + 1.5, 6.5), '#3a3a40')
                cv.fill(ell(u - bu, v - bv, 5 * k + .5, 5.5), '#a4a4ae')
        elif p['kind'] == 'xb':               # knurled edge
            w = np.degrees(np.arctan2(v / R, u / (R * k))) % 10 - 5
            q = np.hypot(v / R, u / (R * k))
            cv.put('#2e2e33', sm((1.7 - np.abs(w)) / 1.2) * sm((q - .765) / .02) * sm((.885 - q) / .02) * .6)
    gy, gx = np.gradient(top, 1 / SS)
    cv.put('#c9c9d2', cv.cov(e) * sm((e + 6) / 2) * sm((-gy * .8 - gx * .5 * m - .15) / .7) * .85)
    return cv.out()


def stick_press(p, label):                    # upright and black, like the original's L3 and R3
    cv = Cv()
    x, y = cv.x, cv.y
    top = ell(x, y + 26, 119, 79)
    st = rpoly(x, y, [(-62, 20, 0), (-60, 52, 16), (-73, 72, 26), (-52, 106, 34), (52, 106, 34), (73, 72, 26), (60, 52, 16), (62, 20, 0)])
    al = U(top, st)
    cv.soft(al - 1, 9, '#000000', .35)
    cv.fill(al, '#050608')
    cv.fill(st + EDGE, cv.grad(('#1b1b1d', '#37373a', '#4b4b4f', '#38383b', '#1f1f21'), -70, 70, x))
    cv.put('#000000', cv.cov(st + EDGE) * sm(1 - top / 26) * .85)
    cv.fill(top + 5, cv.grad(('#17181b', '#0b0c0e', '#08090a', '#131417'), -100, 50))
    gy, gx = np.gradient(top, 1 / SS)
    e = top + 9
    cv.put('#8c8f98', cv.cov(e) * sm((e + 5.5) / 2) * sm((-gy - .15) / .7) * .9)
    cv.put('#4a4c52', cv.cov(e) * sm((e + 4) / 2) * sm((gy - .35) / .6) * .8)
    steel_text(cv, label, 0, -28, 72 if len(label) > 1 else 78, 1.12, .13, 160, False)
    return cv.out()


# ---- direction buttons ---------------------------------------------------------------------------------------------------
DK = dict(cap=('#454447', '#3d3c3f', '#39383b', '#424144'), rim='#8d8b8f', low='#5d5b5f')
DY = dict(cap=('#d0c453', '#c5b949', '#bdb141', '#b1a636'), rim='#fff89a', low='#d9cc62')


def dpad(pad, p, on):                         # on: None or 0 top 1 right 2 bottom 3 left
    cv = Cv()
    x, y = cv.x, cv.y
    D = ((0, -1), (1, 0), (0, 1), (-1, 0))
    if p['kind'] == 'ps':                     # four separate buttons
        for i, (ax, ay) in enumerate(D):
            u, v = x * ax + y * ay, -x * ay + y * ax
            r = 13 if pad == 'ds5' else 9
            d = rpoly(u, v, [(117, -39, r), (117, 39, r), (52, 39, r), (14, 0, 7), (52, -39, r)])
            hot = on == i
            L = dict(DY if hot else (dict(DK, rim='#a9acb3') if pad == 'ds5' else DK))
            cv.soft(d, 7, '#000000', .3)
            cv.fill(d, '#0b0a0b' if not hot else '#3a3500')
            e = d + 5
            cv.fill(e, cv.grad(L['cap'], ay * 66 - 40, ay * 66 + 40))
            gy, gx = np.gradient(d, 1 / SS)
            b = cv.cov(e) * sm((e + 6) / 2)
            cv.put(L['rim'], b * (.35 + .6 * sm((-gy * .85 - gx * .45 - .1) / .7)))
        return cv.out()
    if pad in ('xser', 'x360'):               # the round dish of the Series and the 360 controller
        d = circ(x, y, 119)
        solid(cv, d, dict(INK, cap=('#17191c', '#1f2226', '#2a2d32', '#373b41')) if pad == 'xser' else dict(COAL, cap=('#4a4d53', '#53565c', '#5f6268', '#6b6e75')), -112, 112)
        t = np.abs((np.degrees(np.arctan2(y, x)) % 90) - 45) / 45
        cv.put('#ffffff', cv.cov(d + 14) * (1 - t) * .09)
    A, B, r = (100, 31, 10) if pad == 'xser' else (100, 32, 15) if pad == 'x360' else (117, 37, 11) if p['kind'] == 'xb' else (112, 38, 15)
    d = rpoly(x, y, [(-B, -A, r), (B, -A, r), (B, -B, 3), (A, -B, r), (A, B, r), (B, B, 3), (B, A, r), (-B, A, r), (-B, B, 3), (-A, B, r), (-A, -B, r), (-B, -B, 3)])
    L = DK if p['kind'] == 'xb' else dict(DK, cap=('#54565a', '#4a4c50', '#46484c', '#505256'), rim='#a0a3a8')
    cv.soft(d, 7, '#000000', .35)
    cv.fill(d, '#0b0a0b')
    e = d + 5
    cv.fill(e, cv.grad(L['cap'], -A, A))
    gy, gx = np.gradient(d, 1 / SS)
    band = cv.cov(e) * sm((e + 6) / 2) * (.35 + .6 * sm((-gy * .85 - gx * .45 - .1) / .7))
    cv.put(L['rim'], band)
    if p['kind'] == 'nx':
        cv.put('#000000', sm(1 - np.hypot(x, y) / 24) * .35)
    if on is not None:                        # the pressed arm: yellow, pointed towards the middle
        ax, ay = D[on]
        u, v = x * ax + y * ay, -x * ay + y * ax
        q = np.maximum(rpoly(u, v, [(A + 9, -B - 9, 0), (A + 9, B + 9, 0), (B + 8, B + 9, 0), (B + 8, B - 5, 0), (10, 0, 5), (B + 8, -B + 5, 0), (B + 8, -B - 9, 0)]), d)
        cv.fill(q, '#3a3500')
        f = q + 5
        cv.fill(f, cv.grad(DY['cap'], ay * 70 - 40, ay * 70 + 40))
        gy, gx = np.gradient(q, 1 / SS)
        cv.put(DY['rim'], cv.cov(f) * sm((f + 6) / 2) * (.35 + .6 * sm((-gy * .85 - gx * .45 - .1) / .7)))
    return cv.out()


# ---- start / select -------------------------------------------------------------------------------------------------------
def label_above(cv, s, y, h, sx):
    t = text(cv, s, 0, y, h, 750, sx, .04)
    cv.put('#000000', np.clip(blur(t, 2.0) * 1.3, 0, 1) * .5)
    cv.put(WHITE, t)


def small(pad, p, which):                     # which: False = select, True = start
    cv = Cv()
    x, y = cv.x, cv.y
    if pad == 'ds3':
        if which:
            d = rpoly(x, y, [(-74, -18, 14), (92, 46, 18), (-74, 110, 14)])
        else:
            d = rpoly(x, y, [(-80, 2, 11), (80, 2, 11), (80, 84, 11), (-80, 84, 11)])
        solid(cv, d, NAVY if which else PLATE, -10, 104, 6)
        label_above(cv, 'START' if which else 'SELECT', -62, 56, .76)
        return cv.out()
    if pad == 'x360':                         # small oval buttons with an arrow
        d = ell(x, y - 52, 74, 46)
        solid(cv, d, p['plate'], 10, 94, 6)
        k = 1 if which else -1
        t = cv.cov(rpoly(x * k, y - 52, [(-18, -23, 3), (27, 0, 3), (-18, 23, 3)]))
        cv.put('#000000', blur(shift(t, 0, 2.5), 2.2) * .55)
        cv.put(WHITE, t)
        label_above(cv, 'START' if which else 'BACK', -62, 56, .76)
        return cv.out()
    if p['kind'] == 'ps':
        old = pad == 'ds4'
        d = box(x, y, -30, -14, 30, 114, 30) if old else box(x, y, -27, -10, 27, 114, 27)
        solid(cv, d, p['plate'], -10, 110, 6)
        if old:
            label_above(cv, 'OPTIONS' if which else 'SHARE', -60, 50, .72)
            return cv.out()
        if which:
            e = U(U(box(x, y, -44, -104, 44, -92, 5), box(x, y, -44, -80, 44, -68, 5)), box(x, y, -44, -56, 44, -44, 5))
        else:
            e = None
            for a in (-42, 0, 42):
                s, c = np.sin(np.radians(a)), np.cos(np.radians(a))
                b = cap_line(x, y, s * 26, -22 - c * 30, s * 68, -22 - c * 84, 13) - 0
                e = b if e is None else U(e, b)
        t = cv.cov(e)
        cv.put('#000000', np.clip(blur(t, 2.0) * 1.3, 0, 1) * .5)
        cv.put(WHITE, t)
        return cv.out()
    solid(cv, circ(x, y, 119), p['disc'], -112, 112)
    if p['kind'] == 'nx':
        e = box(x, y, -56, -12, 56, 12, 2)
        if which:
            e = U(e, box(x, y, -12, -56, 12, 56, 2))
        t = cv.cov(e)
    elif which:
        t = cv.cov(U(U(box(x, y, -58, -44, 58, -28, 2), box(x, y, -58, -8, 58, 8, 2)), box(x, y, -58, 28, 58, 44, 2)))
    else:
        fr = lambda q, w: np.maximum(q, -(q + w))
        a, b = box(x, y, -64, -52, 26, 18, 3), box(x, y, -26, -18, 64, 52, 3)
        t = np.maximum(cv.cov(fr(a, 14)) * (1 - cv.cov(b - 10)), cv.cov(fr(b, 14)))
    cv.put('#000000', blur(shift(t, 0, 2.5), 2.2) * .55)
    cv.put(WHITE, t)
    return cv.out()


LAB = {'ps': dict(l1='L1', r1='R1', l2='L2', r2='R2', l3='L3', r3='R3'), 'xb': dict(l1='LB', r1='RB', l2='LT', r2='RT', l3='LS', r3='RS'),
       'nx': dict(l1='L', r1='R', l2='ZL', r2='ZR', l3='L', r3='R')}
NAMES = ['top', 'right', 'bottom', 'left', 'l1', 'l2', 'r1', 'r2', 'select', 'start', 'ls', 'rs', 'l3', 'r3', 'dpad', 'up', 'dright', 'down', 'dleft',
         'btop', 'bright', 'bbottom', 'bleft']


def icon(pad, n, lit=False):
    global LIT
    LIT = lit
    p = PADS[pad]
    L = LAB[p['kind']]
    if n in ('top', 'right', 'bottom', 'left'):
        return face(p, ('top', 'right', 'bottom', 'left').index(n))
    if n in ('btop', 'bright', 'bbottom', 'bleft'):
        return bare(p, ('btop', 'bright', 'bbottom', 'bleft').index(n))
    if n in ('l1', 'l2', 'r1', 'r2'):
        return shoulder(pad, p, n[0].upper(), n[1] == '2', L[n])
    if n in ('ls', 'rs'):
        return stick_move(p, n[0].upper())
    if n in ('l3', 'r3'):
        return stick_press(p, L[n])
    if n in ('select', 'start'):
        return small(pad, p, n == 'start')
    return dpad(pad, p, {'dpad': None, 'up': 0, 'dright': 1, 'down': 2, 'dleft': 3}[n])
