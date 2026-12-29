"""Puts the calls of main_world.h, main_world2.h, main_sound.h, main_blocks.h and one of zone_load.cpp into the lifted code (recompiled/ is
not in git). Run from infamous-recomp, after the hand edits: it adds lines. Does nothing where they already are; a fresh lift needs it again."""
import re
# hand-written replacements, by the name of the function called
NAT = ['0012FD88', '0012BD58', '000A0350',   # main_blocks.h
       '00383290', '00202598', '002065C0', '00208300', '002061E0', '0011F230', '00452AB0', '001E5040', '001E56B8', '00024A10', '003243F8', '001DB8B8',   # main_world.h
       '00189A08', '0021D4B0', '002B3418', '002B3DB8',   # main_world2.h
       '004FED30', '004FE4F8', '0050D4E8', '004FD140',   # main_sound.h
       '000B0880', '0014C6F0']   # finished earlier, but their callers still named the originals
EDITS = [   # function, text that must occur once in it, replacement, what has to be declared
    ('00249A30', 'ctx->lr = 0x00249E50; func_00249230(ctx); DRAIN_TRAMPOLINE(ctx);\n', 'ctx->lr = 0x00249E50; func_00249230(ctx); DRAIN_TRAMPOLINE(ctx);\n        func_00249A30_pause(ctx);\n', 'func_00249A30_pause', 'zone_load.cpp'),
    ('00361FB0', 'ctx->lr = 0x00361FC0; func_00456428(ctx);', 'ctx->lr = 0x00361FC0; func_00361FB0_run(ctx);', 'func_00361FB0_run', 'main_blocks.h'),
]
INC = '#include "ppu_recomp.h"\n'
done = set()
for n in range(5):
    fn = 'recompiled/ppu_recomp_%03d.cpp' % n
    s = open(fn, encoding='latin1', newline='').read(); crlf = '\r\n' in s[:2000]
    if crlf: s = s.replace('\r\n', '\n')
    s0 = s; decl = ''
    for f, old, new, name, where in EDITS:
        i = s.find('\nvoid func_%s(ppu_context* ctx) {\n' % f)
        if i < 0: continue
        j = s.index('\n}\n', i); b = s[i:j]; done.add(f)
        if new in b: continue
        assert b.count(old) == 1, (fn, f, b.count(old)); s = s[:i] + b.replace(old, new) + s[j:]
        if 'void %s(' % name not in s: decl += 'void %s(ppu_context* ctx);   /* %s */\n' % (name, where)
    k = 0
    for f in NAT:
        a = 'func_%s(ctx); DRAIN_TRAMPOLINE(ctx);' % f; c = s.count(a); k += c
        if not c: continue
        s = s.replace(a, 'func_%s_nat(ctx); DRAIN_TRAMPOLINE(ctx);' % f)
        if 'void func_%s_nat(ppu_context* ctx);' % f not in s: decl += 'void func_%s_nat(ppu_context* ctx);   /* main_native.cpp */\n' % f
    if s == s0: print(fn, 'has it'); continue
    i = s.index(INC) + len(INC); s = s[:i] + decl + s[i:]
    if crlf: s = s.replace('\n', '\r\n')
    open(fn, 'w', encoding='latin1', newline='').write(s); print(fn, 'calls', k)
assert len(done) == len(EDITS), done
