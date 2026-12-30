"""make_map_icons.py: assets/map_icons.bin = the small pictures of the map and minimap drawn again, 256 texels large (the ring 512), for
rsx_padicons.h (setting MAP_ICONS). Holds no game data: every picture is drawn here from circles, polygons and noise; of the game's
pictures only size, checksum and hash are kept, so the port knows which ones to replace. Measures are texels of the game's pictures
(32x32, 16x16, 128x128), upright, y down, fitted so that ours made as small as the game's is the same picture.
usage (from infamous-recomp/tools): python make_map_icons.py [preview folder]      needs numpy + Pillow, a few seconds

File: "IFMAPIC1", u32 pictures, packed, size; pictures x { u32 w, h, checksum, W, H, levels; u64 hash }; then zlib: all levels of all
pictures one after another, BC3, bottom-up like the game stores them."""
import os
import struct
import sys
import zlib
import numpy as np
from PIL import Image
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_pad_icons import bc3, resize, straight, ROOT
NO = (255, 14, 13)
# w, checksum (tex_csum), hash (kg_fnv), picture, enlargement, levels, colour under the clear texels
PICS = [(32, 0x2BE96412, 0xB89FB0B101A0B420, 'mission', 8, 6, (255, 255, 255)), (32, 0xDF328277, 0x21D3CE778515F427, 'blue', 8, 6, (255, 235, 0)),
        (32, 0x1960A141, 0x8AF22C2610667F25, 'red', 8, 6, (255, 235, 0)), (32, 0x7FE1AD0B, 0x2EC5BEC916169FA1, 'bolt', 8, 6, (255, 255, 255)),
        (32, 0xEE8E6790, 0x50AEA903FCB57A7D, 'search', 8, 6, (255, 255, 255)), (32, 0xE220744D, 0xCD122891BD1FFD15, 'disc', 8, 6, (172, 172, 172)),
        (32, 0x95018746, 0x07A2951079B29B7D, 'disc2', 8, 6, (255, 255, 255)), (16, 0xDA4417E6, 0xCBB269272748B745, 'clinic', 16, 6, (247, 243, 247)),
        (16, 0x25FC961B, 0xD5D5B84ADB13BE05, 'enemy', 16, 6, (110, 110, 110)), (16, 0x452F495D, 0x0DCD53B87476A865, 'cross', 16, 6, (173, 242, 255)),
        (32, 0x55EDB557, 0x878360F9994CDAE3, 'up_w', 8, 6, (255, 255, 255)), (32, 0x29C775BC, 0xA35F266DF7AA0BE9, 'down_w', 8, 6, (255, 255, 255)),
        (32, 0xA49FA8B9, 0x55F9C6E943CC3AC7, 'up_y', 8, 6, (255, 235, 0)), (32, 0x2382C1DB, 0x8275149B69BDB806, 'down_y', 8, 6, (255, 235, 0)),
        (32, 0x49A4B34B, 0x74A7C4E5EA95DE50, 'bang', 8, 6, (255, 255, 255)), (32, 0x543E621E, 0x5D57B5B92A3AFF83, 'no', 8, 6, NO),
        (32, 0x5E05B660, 0x5DD9797F183DFEA5, 'sq_red', 8, 6, (49, 142, 255)), (32, 0x47A7E980, 0xB2B6BE69F72E6A25, 'sq_white', 8, 6, (49, 142, 255)),
        (32, 0x83D28396, 0xC529230A45AF1F14, 'mail', 8, 6, (255, 255, 255)),
        (128, 0x8BAF8E6B, 0x6B940446C2F7217C, 'ring', 4, 6, (70, 70, 70))]
# fitted measures
G = {'mission': dict(R=15.7, r=12.6, t=(12.4, 7.1, 20.1, 18.4, 13.5, 18.85), d=(13.5, 20.7, 18.95, 24.7)),
     'blue': dict(R=15.7, r=12.6, t=(12.4, 7.1, 20.1, 18.4, 13.5, 18.85), d=(13.5, 20.7, 18.95, 24.7)),
     'bolt': dict(p=(13.82, 1.0, 27.6, 1.0, 18.78, 12.75, 27.63, 12.75, 7.46, 33.7, 13.08, 20.45, 5.97, 20.45)),
     'search': dict(R=15.75, r=14.0, q=11.05), 'disc': dict(R=15.0, r=14.05), 'disc2': dict(R=15.75), 'clinic': dict(R=7.97, r=5.92),
     'cross': dict(w=1.58, g=2.0), 'enemy': dict(b=2.0),
     'up': dict(p=(16.1, 5.4, 24.4, 19.6, 22.4, 22.3, 16.1, 11.7, 9.8, 22.3, 7.8, 19.6)), 'down': dict(p=(15.8, 26.5, 24.1, 12.4, 22.1, 9.6, 15.8, 20.2, 9.5, 9.6, 7.5, 12.4)),
     'bang': dict(t=(9.85, 1.2, 22.9, 19.5, 11.7, 21.0), d=(11.25, 24.3, 21.2, 31.0)),
     'no': dict(cx=15.78, cy=15.73, R=13.3, r=10.75, w=2.53, a=.66), 'mail': dict(b=(.65, 7.05, 30.9, 27.4), v=(-1.0, 8.5, 16.3, 18.8, 33.6, 8.5), w=2.12),
     'ring': dict(cx=64.5, cy=66.7, R=60.2, r=55.95, l=53.9)}
# the shadow inside the ring: distance from the middle, opacity, grey (it is not black: the game colours the ring)
SHADOW = ((37, 0, 68), (39, 5, 68), (41, 14, 65), (43, 33, 61), (45, 59, 54), (47, 89, 45), (49, 122, 37), (51, 150, 29), (53, 175, 23), (54, 190, 16))


def grid(w, k):
    v = (np.arange(w * k) + .5) / k
    return np.meshgrid(v, v)


def disc(x, y, cx, cy, r, k):
    return np.clip((r - np.hypot(x - cx, y - cy)) * k + .5, 0, 1)


def poly(x, y, p, k):                          # any polygon: distance to its outline, sign by crossings
    p = np.asarray(p, float).reshape(-1, 2)
    d = np.full(x.shape, 1e9)
    s = np.zeros(x.shape, bool)
    for a, b in zip(p, np.roll(p, -1, 0)):
        e = b - a
        t = np.clip(((x - a[0]) * e[0] + (y - a[1]) * e[1]) / max(e @ e, 1e-9), 0, 1)
        d = np.minimum(d, np.hypot(x - a[0] - t * e[0], y - a[1] - t * e[1]))
        if a[1] != b[1]:
            s ^= ((a[1] > y) != (b[1] > y)) & (x < (b[0] - a[0]) * (y - a[1]) / (b[1] - a[1]) + a[0])
    return np.clip(np.where(s, d, -d) * k + .5, 0, 1)


def over(p, a, c):                             # colour c (0..255) with coverage a on premultiplied p
    c = np.broadcast_to(np.asarray(c, float) / 255, a.shape + (3,))
    return np.dstack([c * a[..., None], a]) + p * (1 - a[..., None])


def noise(n, cell, seed):                      # soft random spots, about -1..1, the same on every PC
    r = np.random.RandomState(seed)
    g = r.rand(n // cell + 3, n // cell + 3)
    im = np.asarray(Image.fromarray(g.astype(np.float32)).resize((n + 2 * cell, n + 2 * cell), Image.BICUBIC), float)[cell:cell + n, cell:cell + n]
    return (im - .5) * 2


def mark(x, y, g, k):                          # the exclamation mark
    x0, y0, x1, y1, x2, x3 = g['t']
    a, b, c, d = g['d']
    return np.maximum(poly(x, y, (x0, y0, x1, y0, x3, y1, x2, y1), k), poly(x, y, (a, b, c, b, c, d, a, d), k))


def draw(n, k, g=None):                        # -> premultiplied RGBA, 0..1, upright
    w = [p[0] for p in PICS if p[3] == n][0]
    g = g or G[{'red': 'blue', 'up_w': 'up', 'up_y': 'up', 'down_w': 'down', 'down_y': 'down', 'sq_red': 'enemy', 'sq_white': 'enemy'}.get(n, n)]
    x, y = grid(w, k)
    m = w / 2
    p = np.zeros((w * k, w * k, 4))
    if n == 'mission':
        a = np.minimum(disc(x, y, m, m, g['R'], k), 1 - disc(x, y, m, m, g['r'], k))
        return over(p, np.maximum(a, mark(x, y, g, k)), (255, 255, 255))
    if n in ('blue', 'red'):
        p = over(p, disc(x, y, m, m, g['R'], k), (255, 236, 0))
        p = over(p, disc(x, y, m, m, g['r'], k), (0, 114, 196) if n == 'blue' else (181, 0, 0))
        return over(p, mark(x, y, g, k), (255, 233, 0))
    if n[:2] == 'up' or n[:4] == 'down':       # a mission above or below
        a = np.minimum(disc(x, y, m, m, 15.7, k), 1 - disc(x, y, m, m, 12.6, k))
        return over(p, np.maximum(a, poly(x, y, g['p'], k)), (255, 255, 255) if n[-1] == 'w' else (255, 235, 0))
    if n == 'bang':
        return over(p, mark(x, y, g, k), (255, 255, 255))
    if n == 'no':
        a = np.minimum(disc(x, y, g['cx'], g['cy'], g['R'], k), 1 - disc(x, y, g['cx'], g['cy'], g['r'], k))
        b = np.minimum(np.clip((g['w'] / 2 - abs((x - g['cx']) - (y - g['cy'])) * .5 ** .5) * k + .5, 0, 1), disc(x, y, g['cx'], g['cy'], g['R'], k))
        return over(p, np.maximum(a, b) * g['a'], NO)
    if n[:2] == 'sq':
        q = np.maximum(abs(x - m), abs(y - m))
        return over(over(p, np.clip((6 - q) * k + .5, 0, 1), (49, 142, 255)), np.clip((4 - q) * k + .5, 0, 1), (217, 3, 3) if n == 'sq_red' else (255, 255, 255))
    if n == 'mail':
        a, b, c, d = g['b']
        e = np.minimum(np.minimum(x - a, c - x), np.minimum(y - b, d - y))
        v = np.asarray(g['v']).reshape(3, 2)
        r = np.full(x.shape, 1e9)
        for i in range(2):
            f = v[i + 1] - v[i]
            t = np.clip(((x - v[i][0]) * f[0] + (y - v[i][1]) * f[1]) / (f @ f), 0, 1)
            r = np.minimum(r, np.hypot(x - v[i][0] - t * f[0], y - v[i][1] - t * f[1]))
        return over(p, np.minimum(np.clip(e * k + .5, 0, 1), np.clip((r - g['w'] / 2) * k + .5, 0, 1)), (255, 255, 255))
    if n == 'bolt':
        return over(p, poly(x, y, g['p'], k), (255, 255, 255))
    if n == 'search':
        p = over(p, disc(x, y, m, m, g['q'], k) * (141 / 255), (187, 188, 187))
        a = np.minimum(disc(x, y, m, m, g['R'], k), 1 - disc(x, y, m, m, g['r'], k))
        return over(p, a, (255, 255, 255))
    if n == 'disc':
        return over(over(p, disc(x, y, m, m, g['R'], k), (172, 173, 172)), disc(x, y, m, m, g['r'], k), (255, 255, 255))
    if n == 'disc2':
        return over(p, disc(x, y, m, m, g['R'], k), (255, 255, 255))
    if n == 'clinic':
        return over(over(p, disc(x, y, m, m, g['R'], k), (247, 243, 247)), disc(x, y, m, m, g['r'], k), (154, 0, 0))
    if n == 'enemy':                           # white, with a grey edge that gets darker and lighter outwards
        e = np.minimum(np.minimum(x, w - x), np.minimum(y, w - y))
        c = np.interp(e, [0, .5, 1.5, g['b'], g['b'] + 1 / k], [112, 112, 186, 200, 255])
        a = np.interp(e, [0, .5, 1.0], [205, 217, 255]) / 255
        return np.dstack([c / 255 * a] * 3 + [a])
    if n == 'cross':
        h = g['w'] / 2
        a = np.maximum(np.clip((h - abs(x - m)) * k + .5, 0, 1), np.clip((h - abs(y - m)) * k + .5, 0, 1))
        c = np.maximum(abs(x - m), abs(y - m))
        return over(p, a * np.interp(c, [g['g'] - .5 / k, g['g'] + .5 / k], [.5, 1]), (173, 242, 255))
    # the minimap's ring: rough grey stone, a black line inside, a shadow over the map's edge, three ticks, the pointer at the top
    cx, cy = g['cx'], g['cy']
    r = np.hypot(x - cx, y - cy)
    q = np.array(SHADOW, float).T
    p = over(p, np.where(r < g['l'] + .5, np.interp(r, q[0], q[1]) / 255, 0), np.dstack([np.interp(r, q[0], q[2])] * 3))
    N = w * k
    st = 72 + 11 * noise(N, 8 * k, 5) + 13 * noise(N, 3 * k, 6) + 9 * noise(N, k, 7) + 5 * noise(N, max(k // 2, 1), 8)
    band = np.minimum(disc(x, y, cx, cy, g['R'], k), 1 - disc(x, y, cx, cy, g['r'], k))
    p = over(p, band, np.dstack([st] * 3))
    p = over(p, np.minimum(disc(x, y, cx, cy, g['r'], k), 1 - disc(x, y, cx, cy, g['l'], k)), (4, 3, 6))
    for q in ((cx - g['R'] - .5, cy - 1.1, cx - g['r'] + .3, cy + 1.1), (cx + g['r'] - .3, cy - 1.1, cx + g['R'] + .5, cy + 1.1), (cx - 1.1, cy + g['r'] - .3, cx + 1.1, cy + g['R'] + .5)):
        p = over(p, np.minimum(poly(x, y, (q[0], q[1], q[2], q[1], q[2], q[3], q[0], q[3]), k), disc(x, y, cx, cy, g['R'], k)), (8, 6, 10))
    o = (cx, 1.2, cx + 9.0, 16.0, cx, 11.9, cx - 9.0, 16.0)
    p = over(p, poly(x, y, o, k), (6, 5, 8))
    return over(p, poly(x, y, (cx, 4.4, cx + 5.9, 12.7, cx, 10.4, cx - 5.9, 12.7), k), np.dstack([st * .55 + 78] * 3))


def main():
    prev = sys.argv[1] if len(sys.argv) > 1 else None
    if prev:
        os.makedirs(prev, exist_ok=True)
    raw, head = b'', b''
    for w, cs, f, n, k, lev, fill in PICS:
        d = p = draw(n, k)
        head += struct.pack('<6IQ', w, w, cs, w * k, w * k, lev, f)
        for i in range(lev):
            q = (straight(p, tuple(v / 255 for v in fill)) * 255).clip(0, 255)
            if prev and not i:
                Image.fromarray(np.rint(q).astype(np.uint8), 'RGBA').save(os.path.join(prev, 'new_%s.png' % n))
            raw += bc3(q[::-1])
            p = resize(d, w * k >> (i + 1), w * k >> (i + 1))   # sharper than halving again and again
            p[..., :3] = np.minimum(p[..., :3], p[..., 3:])
    z = zlib.compress(raw, 9)
    out = os.path.join(ROOT, 'assets', 'map_icons.bin')
    open(out, 'wb').write(b'IFMAPIC1' + struct.pack('<3I', len(PICS), len(z), len(raw)) + head + z)
    print('wrote', out, len(z) + len(head) + 20, 'bytes, unpacked', len(raw))


if __name__ == '__main__':
    main()
