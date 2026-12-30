#!/usr/bin/env python3
"""perf_passes.py -- the performance build's passes over the generated game code (recompiled/ and spu/).
Everything is made from the player's own files; nothing here carries game code.
usage: perf_passes.py <infamous-recomp> <EBOOT.elf> <work dir> [<hand edits .patch> [<base-patches dir>]]
With <base-patches dir> the official patches are applied to the freshly lifted code first (base_patches.py)."""
import glob, os, shutil, subprocess, sys

T = os.path.dirname(os.path.abspath(__file__))


def py(tool, *args, cwd=None, out=None, show=False):
    p = tool if os.path.isabs(tool) else os.path.join(T, tool)
    r = subprocess.run([sys.executable, p, *args], cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT if out is None else None,
                       env={**os.environ, 'PYTHONUTF8': '1', 'PYTHONDONTWRITEBYTECODE': '1'})
    if r.returncode:
        sys.stdout.write((r.stdout or b'').decode('utf-8', 'replace')[-3000:])
        raise SystemExit('%s failed' % os.path.basename(p))
    if show: sys.stdout.write(r.stdout.decode('utf-8', 'replace')); sys.stdout.flush()
    if out: open(out, 'wb').write(r.stdout.replace(b'\r\n', b'\n'))


def main():
    port, elf, work = (os.path.abspath(a) for a in sys.argv[1:4])
    import fetch_handwritten
    fetch_handwritten.run(os.path.dirname(port))     # an update from version 1.1 leaves some files out
    spu = os.path.join(port, 'spu')
    jobs = sorted(os.path.basename(d) for d in glob.glob(os.path.join(spu, 'jobmod_*')) if os.path.isdir(d))

    region = os.environ.get('PORT_REGION_MAP')     # another region's program: the map of region_map.py
    rtool = os.path.join(port, 'tools', 'region_us.py')
    lifted = None
    if len(sys.argv) > 5:
        import base_patches
        print('0/6 official patches', flush=True)
        if region:
            py(rtool, 'to_eu', port, region, show=True)
            py(rtool, 'patch', os.path.dirname(port), os.path.abspath(sys.argv[5]), region, show=True)
        lifted = base_patches.run(os.path.dirname(port), os.path.abspath(sys.argv[5]), work, main_code=not region)

    print('1/6 merged copies of the job programs', flush=True)
    mg = os.path.join(work, 'mg')
    shutil.rmtree(mg, ignore_errors=True)
    for d in jobs:
        if d.startswith('jobmod_50f371dc382d'): continue       # its native loop hooks the plain copy
        os.makedirs(os.path.join(mg, d))
        shutil.copy(os.path.join(spu, d, 'spu_recomp.h'), os.path.join(mg, d))
        py('spu_merge.py', os.path.join(spu, d, 'spu_recomp.c'), os.path.join(mg, d, 'spu_recomp.c'))
    py('spu_regcache.py', mg)
    py('spu_ibfast.py', mg)
    for d in sorted(os.listdir(mg)):
        f = os.path.join(mg, d, 'spu_recomp_rc.c')
        py('spu_v200.py', f)
        shutil.copy(f, os.path.join(spu, d, 'spu_recomp_mg.c'))

    print('2/6 register passes', flush=True)
    rc = sorted(glob.glob(os.path.join(spu, '*', 'spu_recomp_rc.c')) + glob.glob(os.path.join(spu, '*', 'spu_recomp_mg.c')))
    py('spu_lane0.py', *rc)
    py('spu_spmask.py', *[f for f in rc if 'jobmod_' in f])

    ks = os.path.join(spu, 'jobmod_2e6aac472eee_eC2C0')
    py('spu_kspec.py', 'apply', 'spu_recomp_mg.c', '@kspec_addrs.txt', 'kspec_values.txt', '--maxmiss', '0.05', cwd=ks)

    print('3/6 native procedures from the lift', flush=True)
    gen = {'procgen_spec.py': ('spu_procgen.py', 'native_gen.h'), 'natgen_spec.py': ('spu_natgen.py', 'native_gen.h'),
           'loopgen_spec.py': ('spu_loopgen.py', 'native_loop.h')}
    for spec, (tool, out) in gen.items():
        for s in sorted(glob.glob(os.path.join(spu, '*', spec))):
            d = os.path.dirname(s)
            py(tool, 'spu_recomp.c', spec, cwd=d, out=os.path.join(d, out))
    for m in ('mk_hand.py', 'mk_solver.py'):
        for s in glob.glob(os.path.join(spu, '*', m)): py(s, cwd=os.path.dirname(s))

    print('4/6 hooks and float checks', flush=True)
    py('spu_natives_apply.py', spu)
    py('spu_finite_mg.py', spu)
    py('spu_natives_apply.py', spu)

    print('5/6 plugins', flush=True)
    py('plug_add.py', elf, os.path.join(spu, 'wwsplug'))

    print('6/6 main program hooks and hand edits', flush=True)
    py(os.path.join(port, 'tools', 'zone_hooks.py'), cwd=port)
    py(os.path.join(port, 'tools', 'pad_hooks.py'), cwd=port)
    py(os.path.join(port, 'tools', 'shadow_hooks.py'), cwd=port)
    if len(sys.argv) > 4:
        if region: py(rtool, 'hand', os.path.dirname(port), os.path.abspath(sys.argv[4]), show=True)
        else:
            from udiff import apply_file
            apply_file(os.path.abspath(sys.argv[4]), os.path.dirname(port))
    py(os.path.join(port, 'tools', 'pool_hooks.py'), cwd=port)      # after the hand edits: these two add lines
    py(os.path.join(port, 'tools', 'call_hooks.py'), cwd=port)
    py(os.path.join(port, 'tools', 'blocks_c453.py'), cwd=port)   # room for more than 16 traffic blocks
    if region: py(rtool, 'back', port, region, show=True)
    if lifted: shutil.rmtree(lifted, ignore_errors=True)


if __name__ == '__main__':
    main()
