"""usage (repo root): python us/check_eu.py [upstream commit]"""
import re, subprocess, sys

base = sys.argv[1] if len(sys.argv) > 1 else '06a6555'
files = ['infamous-recomp/' + f for f in ('stubs.cpp', 'car_v233.h', 'infamous_clock_probe.h', 'trainer.cpp', 'main.cpp')]
files += ['ps3recomp/libs/input/cellPad.c', 'ps3recomp/runtime/ppu/ppu_sysprx.cpp']
bad = 0
for f in files:
    now = open(f, 'rb').read().decode('utf-8').replace('\r\n', '\n')
    now = now.replace('#include "port_region.h"\n', '', 1)
    now = re.sub(r'RGN\(("[^"]*"|[^,()"]+), ("[^"]*"|[^,()"]+)\)', r'\1', now)
    old = subprocess.check_output(['git', 'show', '%s:%s' % (base, f)]).decode('utf-8').replace('\r\n', '\n')
    bad += now != old
    print('same' if now == old else 'DIFFERS', f)
untouched = ['installer', 'infamous-recomp/tools/v241B_vr_hot.txt', 'infamous-recomp/tools/v243A_mem_hot.txt']
changed = subprocess.check_output(['git', 'diff', '--name-only', base, '--', *untouched]).decode().split()
print('installer and EU function lists:', changed or 'same')
sys.exit(1 if bad or changed else 0)
