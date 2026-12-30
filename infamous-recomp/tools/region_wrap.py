"""region_wrap.py <root> <map.json> [write]  -- puts PGM() around the program addresses in the hand-written code (region_addr.h) and
writes the other region's table. Numbers that only look like addresses are left out by file. Safe to run again."""
import os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from region_text import Map
P, L = 'infamous-recomp/', 'ps3recomp/libs/'; R = 'ps3recomp/runtime/'
ENC = {0x141EFC, 0x341EFC, 0x441EFC, 0x4032C, 0x4034C, 0xC0330, 0xC0350, 0x200000, 0x40000, 0x408E4, 0x41D60, 0x280B40, 0x41EA0, 0x81FF0, 0x41EF8, 0x1FFFC, 0x8181C, 0x41808,
       0x41EFC, 0x80314, 0x41FC0, 0x4183C, 0x690000, 0xB0608, 0xFFFFF, 0x800B80, 0x41E9C, 0x41680, 0x3F0000, 0x180000, 0x700000, 0x800000, 0x300001, 0x20000, 0x100000, 0x1F0003, 0x3FFFF, 0x1FFFF, 0x80000, 0xF0000}
ALL = None   # every candidate but ENC; otherwise only these
FILES = {P + 'car_v233.h': ALL, P + 'infamous_clock_probe.h': ALL, P + 'main_anim.h': ALL, P + 'main_script.h': ALL, P + 'main_tree.h': ALL, P + 'main_jump.h': ALL, P + 'main_scene.h': ALL,
         P + 'main_far.h': ALL, P + 'main_phys.h': ALL, P + 'main_char.h': ALL, P + 'main_load.h': ALL, P + 'main_cmds.h': ALL, P + 'zone_load.cpp': ALL, P + 'main_native.cpp': ALL, P + 'main_walk.h': ALL, P + 'launch_rec.h': ALL,
         P + 'main_char2.h': {'not': {0x397000, 0x3FC00, 0x1C000}}, P + 'main_draw.h': {0x78BFC0}, P + 'main_fx.h': {0x361A30, 0x362680, 0x78BFC0},
         P + 'anim_par.cpp': {0x78BFC0, 0x28554, 0x3FF4E8, 0x3FFC10, 0x3FED18, 0x4FCC00, 0x4FCC08, 0x4BBFA8},
         P + 'stubs.cpp': {0x78BFC0, 0x77C170, 0x28554}, P + 'main_native_dev.h': ALL, P + 'main_blocks.h': ALL, P + 'main_world.h': ALL, P + 'main_world2.h': ALL, P + 'main_sound.h': {'not': {0xF007F}}, P + 'main_fade.h': ALL, P + 'main_r17.h': {'not': {0x95675, 0x7D8B5}}, P + 'main_r17b.h': ALL, P + 'main_map.h': ALL, P + 'main_tv.h': ALL, P + 'main_trail.h': ALL,
         P + 'trainer.cpp': {'min': 0x27000, 'not': {0xA00000}}, P + 'main.cpp': set(),
         L + 'input/cellPad.c': {0x78BFC0, 0x153968, 0x15390C}, L + 'spurs/cellSpurs.c': {0x78BFC0, 0x2CF004, 0xB2168, 0x116568, 0x192F4C},
         L + 'video/rsx_gfxset.h': ALL, L + 'video/rsx_d3d12_backend.c': {0x78AD80}, L + 'video/rsx_live_draw.c': {0x76C080},
         R + 'ppu/ppu_loader.cpp': {0x274630, 0xDBD84}, R + 'spu/spu_channels.c': {0x78BFC0}, R + 'syscalls/sys_timer.c': {0x116824}, R + 'syscalls/sys_ppu_thread.c': {0x1066A8, 0x108348, 0x76C080}}


def main():
    root, mp = sys.argv[1:3]; write = 'write' in sys.argv; m = Map(mp); table = {}; bad = []; tot = 0
    def us(v):
        r = m.at(v) if v != 0x76C080 else 0x76C038           # next to a border between two runs: by its contents
        if r is None:                                        # between two anchored runs: checked by hand against the data
            r = {0x76B564: 0x76B51C, 0x76B580: 0x76B538, 0x78AD80: 0x78AD30, 0x789960: 0x789910, 0x7899EC: 0x78999C, 0x568338: 0x568468, 0x56833C: 0x56846C, 0x568340: 0x568470,
                 0x569280: 0x5693B0, 0x78BFC0: 0x78BF78, 0x7840B8: 0x784070}.get(v)
        return r
    for f, sel in FILES.items():
        p = os.path.join(root, f)
        if not os.path.isfile(p): continue
        s = open(p, encoding='latin1', newline='').read()
        blank = lambda x: '\x01' * len(x[0])
        c = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"', blank, s, flags=re.S); out = []; at = 0; n = 0
        for x in re.finditer(r'\b0x0*([1-9A-Fa-f][0-9A-Fa-f]{4,5})(u|U|ULL|ull)?\b', c):
            v = int(x[1], 16)
            if v in ENC or not 0x10200 <= v < 0x9F0000 or c[:x.start()].endswith('PGM('): 
                if c[:x.start()].endswith('PGM('): table[x[0]] = us(v)
                continue
            if isinstance(sel, dict):
                if v in sel['not'] or v < sel.get('min', 0): continue
            elif sel is not None and v not in sel: continue
            u = us(v)
            if u is None: bad.append((f, x[0], c.count('\n', 0, x.start()) + 1)); continue
            if u == v: continue
            table[x[0]] = u; out += [s[at:x.start()], 'PGM(', x[0], ')']; at = x.end(); n += 1
        tot += n; t = ''.join(out) + s[at:]
        if n and 'region_addr.h"' not in t:
            i = t.find('#include'); i = 0 if i < 0 else i
            if f.endswith('.h') and '#pragma once' in t: i = t.index('\n', t.index('#pragma once')) + 1
            t = t[:i] + '#include "ps3emu/region_addr.h"\n' + t[i:]
        if write and n: open(p, 'w', encoding='latin1', newline='').write(t)
        print('%-34s %d' % (f.split('/')[-1], n))
    print('wrapped', tot, 'spellings', len(table), 'without a partner', bad)
    if write:
        d = os.path.join(root, 'ps3recomp/include/ps3emu/')
        open(d + 'region_addr.h', 'w', newline='\n').write('''/* region_addr.h -- PGM(address): an address of the game program. OID(id): an object id, the 0-based line of
 * USRDIR/cache/oid_manifest.txt. The numbers in the source are those of the European disc (BCES00220); a build for another disc
 * gets that disc's own number from its table, and a number the table does not have is a compile error there.
 * Made with infamous-recomp/tools/region_wrap.py and region_oid.py. */
#pragma once
#ifdef PORT_REGION_US
#include "region_us_addr.h"
#define PGM(x) PGM_##x
#define OID(x) OID_##x
#else
#define PGM(x) x
#define OID(x) x
#endif
''')
        old = open(d + 'region_us_addr.h').read() if os.path.isfile(d + 'region_us_addr.h') else ''
        open(d + 'region_us_addr.h', 'w', newline='\n').write('/* region_us_addr.h -- made by infamous-recomp/tools/region_wrap.py: BCUS98119 (program version 02.00) */\n#pragma once\n' +
            ''.join('#define PGM_%s 0x%0*X%s\n' % (k, len(re.match(r'0x([0-9A-Fa-f]+)', k)[1]), u, re.sub(r'^0x[0-9A-Fa-f]+', '', k)) for k, u in sorted(table.items(), key=lambda q: (q[1], q[0]))) + ''.join(re.findall(r'#define OID_.*\n', old)))


main()
