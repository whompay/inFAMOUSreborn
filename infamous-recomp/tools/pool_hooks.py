"""Gives the visibility jobs a larger pool for their results (ps3_vis_pool, rsx_gfxset.h) in the lifted code (recompiled/ is not in
git). Run from infamous-recomp; does nothing where it already is. A fresh lift needs it again.
  func_00250638 (view system): allocates the pool and stores start, next free and end at +0x180/0x184/0x188."""
OLD = '        vm_write32(ctx->gpr[29] + 0x188, ctx->gpr[9]);\n'
NEW = OLD + '        ps3_vis_pool((uint32_t)ctx->gpr[29]);   /* pool_hooks.py */\n'
DECL = 'extern "C" void ps3_vis_pool(uint32_t view_sys);   /* rsx_gfxset.h, pool_hooks.py */\n'
n = 0
for k in range(5):
    fn = 'recompiled/ppu_recomp_%03d.cpp' % k
    s = open(fn, encoding='latin1', newline='').read(); crlf = '\r\n' in s[:2000]
    if crlf: s = s.replace('\r\n', '\n')
    i = s.find('\nvoid func_00250638(ppu_context* ctx) {')
    if i < 0: continue
    j = s.index('\n}', i); b = s[i:j]
    if 'ps3_vis_pool(' in b: print(fn, 'has it'); n += 1; continue
    assert b.count(OLD) == 1, fn
    s = s[:i] + b.replace(OLD, NEW) + s[j:]
    j = s.index('\nvoid func_') + 1; s = s[:j] + DECL + s[j:]
    if crlf: s = s.replace('\n', '\r\n')
    open(fn, 'w', encoding='latin1', newline='').write(s); print(fn, 'done'); n += 1
assert n == 1, n
