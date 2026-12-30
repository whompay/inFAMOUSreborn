"""make_pad_icons.py: assets/pad_icons.bin = our own button icons for seven controllers, for rsx_padicons.h.
Holds no game data: the icons are drawn by pad_icons_draw.py; of the game's pictures only size, checksum and hash are kept, so the
port knows which ones to replace. The logo and the question mark that share the icon font's picture are enlarged from the game's own
picture while the game runs.
usage (from infamous-recomp/tools): python make_pad_icons.py [preview folder]      needs numpy + Pillow, ~40 s

File: "IFPADIC4", u32 sets, pictures, cells; pictures x { u32 w, h, checksum, W, H, levels; u64 hash }; cells x { u16 x, y, w, h }
(places of the icons in the font picture); sets x { char name[8]; u32 offset, packed, size }; then every set zlib-packed: all levels
of all pictures one after another, BC3, bottom-up like the game stores them."""
import os
import struct
import sys
import zlib
from concurrent.futures import ProcessPoolExecutor
import numpy as np
from PIL import Image, ImageDraw
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pad_icons_draw import icon, NAMES
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SETS = ['ds3', 'ds4', 'ds5', 'x360', 'xone', 'xser', 'swpro']          # PAD_ICONS values, order = PAD_KIND_* in pad_sdl3.h
K = 4                                                                   # the font picture is 4 times as large, the HUD pictures 8 times
# w, h, checksum (tex_csum), hash (kg_fnv), icon, enlargement, levels
PICS = [(512, 256, 0x586B1620, None, 'font', K, 4),
        (32, 32, 0x01E0AE82, 0x2D24FE1B30CE694B, 'top', 8, 6), (32, 32, 0x032715A4, 0x22C6F58DEA10B1F4, 'right', 8, 6),
        (32, 32, 0xB6FA5372, 0xDB4D206382BB01C0, 'bottom', 8, 6), (32, 32, 0x4C5C3824, 0xC2F2AA4AE1A8CFDC, 'left', 8, 6),
        (32, 32, 0xE0F875A5, 0xD242B04B9FA53935, 'bright', 8, 6), (32, 32, 0xA802FAAF, 0xBB610328CB4C4455, 'btop', 8, 6),
        (32, 32, 0xF1E02D8B, 0xC2F550DF7DE79305, 'bleft', 8, 6), (32, 32, 0xABB347B7, 0x90C8DF554EA22180, 'bbottom', 8, 6),
        (32, 16, 0x18D969B7, 0x228A3B643E1EFA0F, 'l2', 8, 6), (32, 16, 0xD3F550E4, 0xB89FFBCF832DEDF0, 'l1', 8, 6),
        (32, 16, 0xE54ED384, 0xA0C1D71B8755C118, 'r1', 8, 6), (32, 16, 0x0C93770A, 0x4A5F4AF1A56A745C, 'glow', 8, 6)]
# What the game shows of the 32x16 pictures (measured with a picture of numbered texels, 2026-12-25): of a plate x 6.5 .. 25.5 and
# y 3.5 .. 13, of the yellow frame behind it x 5.5 .. 26.5 and y 2.5 .. 14, drawn 1.0526 times smaller, both round the same middle.
# So a plate with its outline has to fit into 19 x 9.5, and there is room for a frame of ~0.7 beside it; the prompt's text begins
# right after that. The game has one frame for L1, R1 and L2: ours has one for each, the game code picks it (pi_var in rsx_padicons.h).
# With a frame the plate has no black outline and no shadow (the user's wish): the lit_ pictures, the same button at the same size.
PLATES = ('l2', 'l1', 'r1')
PLATE_W, PLATE_H, FRAME_UP, FRAME = 18.5, 9.2, 1.0526, .8
PICS += [PICS[-1][:4] + ('glow_' + q,) + PICS[-1][5:] for q in PLATES] + [PICS[9 + i][:4] + ('lit_' + q,) + PICS[9 + i][5:] for i, q in enumerate(PLATES)]
# The faint black cross with hard edges behind the four buttons of the HUD: an empty picture, our buttons have dark discs of their own
# (setting PAD_CROSS brings the game's back).
PICS += [(64, 64, 0x45346223, 0x913E6048244CADD5, 'cross', 1, 5)]
FONT_FNV = 0x508CA99AEAA2B9A5                                           # of the icon font (0 = work it out from assets/font_icons_l0.bin)
# the font's cells: x, y, w, h in the 512x256 picture -> icon, box of the original's ink in the cell (w, h)
CELLS = {(61, 162, 52, 52): ('right', 44, 44), (114, 162, 52, 52): ('left', 44, 44), (167, 162, 52, 52): ('top', 44, 44), (220, 162, 52, 52): ('bottom', 44, 44),
         (408, 0, 60, 52): ('l1', 54, 37), (0, 109, 60, 52): ('l2', 54, 38), (61, 109, 60, 52): ('r1', 54, 37), (122, 109, 60, 52): ('r2', 54, 38),
         (183, 109, 60, 52): ('start', 57, 47), (244, 109, 60, 52): ('select', 57, 47), (305, 109, 60, 52): ('ls', 54, 50), (366, 109, 60, 52): ('l3', 56, 50),
         (427, 53, 60, 52): ('rs', 54, 50), (0, 162, 60, 52): ('r3', 56, 50), (273, 162, 52, 52): ('dpad', 40, 40), (326, 162, 52, 52): ('dright', 40, 40),
         (379, 162, 52, 52): ('up', 40, 40), (432, 106, 52, 52): ('dleft', 40, 40), (432, 159, 52, 52): ('down', 40, 40)}


# ---- pictures: float RGBA with premultiplied alpha while they are resized and put together
def pre(i):
    return np.dstack([i[..., :3] * i[..., 3:], i[..., 3]])


def straight(p, fill=(0., 0., 0.)):
    a = p[..., 3:]
    return np.dstack([np.where(a > 1 / 512, p[..., :3] / np.maximum(a, 1 / 512), np.array(fill)), p[..., 3]])


def resize(p, w, h):
    return np.dstack([np.asarray(Image.fromarray(p[..., k].astype(np.float32)).resize((w, h), Image.LANCZOS), float) for k in range(4)]).clip(0, 1)


def half(p):
    h, w = p.shape[:2]
    return p.reshape(h // 2, 2, w // 2, 2, 4).mean((1, 3))


def ink(p, t=.4):                              # the solid part, without soft shadows
    y, x = np.nonzero(p[..., 3] > t)
    return x.min(), y.min(), x.max() + 1, y.max() + 1


def place(p, W, H, cx, cy, bw, bh):            # ink of p into the box bw x bh around (cx, cy) of a W x H picture
    x0, y0, x1, y1 = ink(p)
    s = min(bw / (x1 - x0), bh / (y1 - y0))
    q = resize(p, max(1, round(p.shape[1] * s)), max(1, round(p.shape[0] * s)))
    X, Y = round(cx - (x0 + x1) / 2 * s), round(cy - (y0 + y1) / 2 * s)
    o = np.zeros((H, W, 4))
    ax, ay, bx, by = max(X, 0), max(Y, 0), min(X + q.shape[1], W), min(Y + q.shape[0], H)
    o[ay:by, ax:bx] = q[ay - Y:by - Y, ax - X:bx - X]
    return o


def grow(a, r):                                # a shape made larger by r pixels all round
    o = a.copy()
    for t in np.linspace(0, 2 * np.pi, 64, False):
        o = np.maximum(o, np.roll(np.roll(a, round(r * np.sin(t)), 0), round(r * np.cos(t)), 1))
    return o


def hull(a):                                   # the convex outline around a shape, filled
    y, x = np.nonzero(a > .5)
    P = sorted(set((int(x[y == r].min()), r) for r in set(y)) | set((int(x[y == r].max()), r) for r in set(y)))
    o = []
    for Q in (P, P[::-1]):
        s = []
        for p in Q:
            while len(s) > 1 and (s[-1][0] - s[-2][0]) * (p[1] - s[-2][1]) - (s[-1][1] - s[-2][1]) * (p[0] - s[-2][0]) <= 0:
                s.pop()
            s.append(p)
        o += s[:-1]
    m = Image.new('L', (a.shape[1] * 4, a.shape[0] * 4), 0)
    ImageDraw.Draw(m).polygon([(p[0] * 4 + 2, p[1] * 4 + 2) for p in o], fill=255)
    return np.maximum(np.asarray(m.resize((a.shape[1], a.shape[0]), Image.BOX), float) / 255, a)


def pictures(pad):
    I = {n: pre(icon(pad, n)) for n in NAMES}
    lit = {n: pre(icon(pad, n, True)) for n in PLATES}
    size = {}                                  # box of the lit plate, at the scale the outlined one gets
    for n in PLATES:
        a, b = ink(I[n]), ink(lit[n])
        s = min(PLATE_W / (a[2] - a[0]), PLATE_H / (a[3] - a[1]))
        size[n] = (b[2] - b[0]) * s, (b[3] - b[1]) * s
    out = []
    for w, h, _, _, n, k, lev in PICS:
        W, H = w * k, h * k
        if n == 'font':
            p = np.zeros((H, W, 4))
            for (x, y, cw, ch), (m, bw, bh) in CELLS.items():
                q = place(I[m], cw * k, ch * k, cw * k / 2, ch * k / 2, bw * k, bh * k)
                p[y * k:(y + ch) * k, x * k:(x + cw) * k] = q
        elif n == 'cross':
            p = np.zeros((H, W, 4))
        elif h == 32 and n[0] != 'b' or n == 'bottom':
            p = place(I[n], W, H, W / 2, H / 2 + 4, 26.5 * k, 26.5 * k)
        elif h == 32:
            p = I[n]
        elif n in PLATES:
            p = place(I[n], W, H, 16 * k, 8.25 * k, PLATE_W * k, PLATE_H * k)
        elif n[:4] == 'lit_':
            p = place(lit[n[4:]], W, H, 16 * k, 8.25 * k, size[n[4:]][0] * k, size[n[4:]][1] * k)
        else:                                  # the yellow frame, one per plate; 'glow' itself = round all three, for a frame alone
            m = [n[5:]] if n != 'glow' else PLATES
            a = np.max([place(lit[q], W, H, 16 * k, 8.33 * k, size[q][0] * FRAME_UP * k, size[q][1] * FRAME_UP * k)[..., 3] for q in m], 0)
            a = np.clip((a - .5) * 2, 0, 1)
            a = grow(hull(a) if n == 'glow' else a, k * FRAME)
            p = pre(np.dstack([np.full((H, W), c) for c in (1., 198 / 255, 0.)] + [a]))
        L = [p]
        while len(L) < lev:
            L.append(half(L[-1]))
        out.append([(straight(q, (1., 198 / 255, 0.) if n[:4] == 'glow' else (0., 0., 0.))[::-1] * 255).clip(0, 255) for q in L])
    return out


# ---- BC3 ----------------------------------------------------------------------------------------------------------------
def to565(c):
    return (np.rint(c[:, 0] * 31 / 255).astype(np.uint32) << 11) | (np.rint(c[:, 1] * 63 / 255).astype(np.uint32) << 5) | np.rint(c[:, 2] * 31 / 255).astype(np.uint32)


def from565(v):
    return np.stack([(v >> 11) * 255 / 31, ((v >> 5) & 63) * 255 / 63, (v & 31) * 255 / 31], 1)


def bc3(img):
    H, W = img.shape[:2]
    b = img.reshape(H // 4, 4, W // 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 4)
    out = np.zeros((len(b), 16), np.uint8)
    use = np.nonzero(b[..., 3].max(1) >= 1)[0]
    b = b[use]
    al = np.rint(b[..., 3])
    a0, a1 = al.max(1), al.min(1)
    a0 = np.where(a0 == a1, np.where(a1 > 0, a0, 1), a0)                # always the eight-step form
    a1 = np.where(a0 == a1, a1 - 1, a1)
    pal = np.stack([a0, a1] + [np.floor((a0 * (7 - i) + a1 * i) / 7) for i in range(1, 7)], 1)
    ai = np.abs(al[..., None] - pal[:, None]).argmin(2).astype(np.uint64)
    bits = (ai << (3 * np.arange(16, dtype=np.uint64))).sum(1)
    w = np.maximum(b[..., 3], 4.)[..., None]
    c = b[..., :3]
    m = (c * w).sum(1) / w.sum(1)
    d = c - m[:, None]
    _, v = np.linalg.eigh(np.einsum('nij,nik->njk', d * w, d))
    t = np.einsum('nij,nj->ni', d, v[..., 2])
    t = np.where(b[..., 3] >= 4, t, 0)
    e0, e1 = m + v[..., 2] * t.max(1)[:, None], m + v[..., 2] * t.min(1)[:, None]
    best = np.full(len(b), np.inf)
    B0, B1, BI = [np.zeros(len(b), np.uint32) for _ in range(3)]
    F = np.array([1., 0., 2 / 3, 1 / 3])
    for _ in range(4):
        q0, q1 = to565(e0.clip(0, 255)), to565(e1.clip(0, 255))
        sw = q0 < q1
        q0, q1 = np.where(sw, q1, q0), np.where(sw, q0, q1)
        p0, p1 = from565(q0), from565(q1)
        P = p0[:, None] * F[None, :, None] + p1[:, None] * (1 - F)[None, :, None]
        dd = ((c[:, :, None] - P[:, None]) ** 2).sum(3)
        ix = dd.argmin(2)
        err = (np.take_along_axis(dd, ix[..., None], 2)[..., 0] * w[..., 0]).sum(1)
        g = err < best
        best = np.where(g, err, best)
        B0, B1 = np.where(g, q0, B0), np.where(g, q1, B1)
        BI = np.where(g, (ix.astype(np.uint32) << (2 * np.arange(16, dtype=np.uint32))).sum(1).astype(np.uint32), BI)
        f = F[ix]                                                        # better end colours for this choice
        A, Bm, C = (w[..., 0] * f * f).sum(1), (w[..., 0] * f * (1 - f)).sum(1), (w[..., 0] * (1 - f) ** 2).sum(1)
        X, Y = (w * f[..., None] * c).sum(1), (w * (1 - f)[..., None] * c).sum(1)
        det = A * C - Bm * Bm
        ok = np.abs(det) > 1e-3
        det = np.where(ok, det, 1)[:, None]
        e0 = np.where(ok[:, None], (X * C[:, None] - Y * Bm[:, None]) / det, p0)
        e1 = np.where(ok[:, None], (Y * A[:, None] - X * Bm[:, None]) / det, p1)
    o = np.zeros((len(b), 16), np.uint8)
    o[:, 0], o[:, 1] = a0, a1
    for i in range(6):
        o[:, 2 + i] = (bits >> np.uint64(8 * i)) & np.uint64(255)
    for i in range(2):
        o[:, 8 + i], o[:, 10 + i] = (B0 >> (8 * i)) & 255, (B1 >> (8 * i)) & 255
    for i in range(4):
        o[:, 12 + i] = (BI >> (8 * i)) & 255
    out[use] = o
    return out.tobytes()


def one(a):
    pad, prev = a
    P = pictures(pad)
    raw = b''.join(bc3(q) for L in P for q in L)
    if prev:
        for L, p in zip(P, PICS):
            Image.fromarray(np.rint(L[0][::-1]).astype(np.uint8), 'RGBA').save(os.path.join(prev, '%s_%s.png' % (pad, p[4])))
    return raw


def font_hash():                               # hash of the game's icon font picture (the installer writes it into assets)
    d = open(os.path.join(ROOT, 'assets', 'font_icons_l0.bin'), 'rb').read(131072)
    h = 0xCBF29CE484222325
    for (v,) in struct.iter_unpack('<Q', d):
        h = ((h ^ v) * 0x100000001B3) & (2 ** 64 - 1)
    return h


def main():
    prev = sys.argv[1] if len(sys.argv) > 1 else None
    if prev:
        os.makedirs(prev, exist_ok=True)
    fnv = FONT_FNV or font_hash()
    with ProcessPoolExecutor(5) as ex:
        raws = list(ex.map(one, [(s, prev) for s in SETS]))
    head = b'IFPADIC4' + struct.pack('<3I', len(SETS), len(PICS), len(CELLS))
    for w, h, cs, f, _, k, lev in PICS:
        head += struct.pack('<6IQ', w, h, cs, w * k, h * k, lev, f or fnv)
    for c in CELLS:
        head += struct.pack('<4H', *c)
    packed = [zlib.compress(r, 9) for r in raws]
    at = len(head) + 20 * len(SETS)
    for s, r, z in zip(SETS, raws, packed):
        head += s.encode().ljust(8, b'\0') + struct.pack('<3I', at, len(z), len(r))
        at += len(z)
    out = os.path.join(ROOT, 'assets', 'pad_icons.bin')
    open(out, 'wb').write(head + b''.join(packed))
    print('wrote', out, at, 'bytes; one set', len(raws[0]), 'unpacked; font hash 0x%016X' % fnv)


if __name__ == '__main__':
    main()
