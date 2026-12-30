"""Puts the calls of main_world.h, main_world2.h, main_sound.h, main_blocks.h, main_r17.h, main_r17b.h, main_map.h, main_tv.h and one of zone_load.cpp into the lifted code (recompiled/ is
not in git). Run from infamous-recomp, after the hand edits: it adds lines. Does nothing where they already are; a fresh lift needs it again."""
import re
# hand-written replacements, by the name of the function called
NAT = ['0012FD88', '0012BD58', '000A0350',   # main_blocks.h
       '00383290', '00202598', '002065C0', '00208300', '002061E0', '0011F230', '00452AB0', '001E5040', '001E56B8', '00024A10', '003243F8', '001DB8B8',   # main_world.h
       '00189A08', '0021D4B0', '002B3418', '002B3DB8',   # main_world2.h
       '004FED30', '004FE4F8', '0050D4E8', '004FD140',   # main_sound.h
       '000B0880', '0014C6F0',   # finished earlier, but their callers still named the originals
       '001D7E50', '00114BC0', '00324160', '000B1470', '000B1730', '000EFDE0', '00362680', '00361A30', '0021A610', '000DB480', '0031F6B8', '0034B660',   # main_r17.h
       '00045F90', '00337B48', '00221F90', '0016A2A8', '00287058', '00098520', '000B0ED0', '0020A340', '0020AB18', '0025E190', '000B1608', '0021C6FC', '00444738', '0029B460']   # main_r17b.h
JUMPS = ['00324160', '000EFDE0', '00361A30', '0021A610', '0031F6B8', '00221F90', '0020A340', '0021C6FC', '002223C8', '0041AA70']   # also reached by a jump at the end of another function
GAME = {'00391688': 'main_map.h', '002D9C20': 'main_tv.h', '00182B68': 'main_tv.h', '00183508': 'main_tv.h'}   # ours has the name; the lifted one becomes func_X_game
EDITS = [   # function, text that must occur once in it, replacement, what has to be declared
    ('00249A30', 'ctx->lr = 0x00249E50; func_00249230(ctx); DRAIN_TRAMPOLINE(ctx);\n', 'ctx->lr = 0x00249E50; func_00249230(ctx); DRAIN_TRAMPOLINE(ctx);\n        func_00249A30_pause(ctx);\n', 'func_00249A30_pause', 'zone_load.cpp'),
    ('00361FB0', 'ctx->lr = 0x00361FC0; func_00456428(ctx);', 'ctx->lr = 0x00361FC0; func_00361FB0_run(ctx);', 'func_00361FB0_run', 'main_blocks.h'),
    ('0015D200', 'ctx->lr = 0x0015D630; func_00155448(ctx);', 'ctx->lr = 0x0015D630; func_00155448_air(ctx);', 'func_00155448_air', 'main_native.cpp'),
    ('0015DC28', 'ctx->lr = 0x0015DC74; func_00155448(ctx);', 'ctx->lr = 0x0015DC74; func_00155448_new(ctx);', 'func_00155448_new', 'main_native.cpp'),
]
INC = '#include "ppu_recomp.h"\n'
done = set(); own = set(); jumps = set()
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
    for f in JUMPS:
        a = 'g_trampoline_fn = (void(*)(void*))func_%s;' % f; b = a.replace(f, f + '_nat'); c = s.count(a)
        if c or b in s: jumps.add(f)
        if not c: continue
        s = s.replace(a, b); k += c; d = 'void func_%s_nat(ppu_context* ctx);   /* main_native.cpp */\n' % f
        if d not in s and d not in decl: decl += d
    for f, where in GAME.items():
        a = '\nvoid func_%s(ppu_context* ctx) {' % f; b = '\nvoid func_%s_game(ppu_context* ctx) {' % f
        if a in s or b in s: own.add(f)
        if a in s: s = s.replace(a, b + '   /* ' + where + ' */')
    if s == s0: print(fn, 'has it'); continue
    i = s.index(INC) + len(INC); s = s[:i] + decl + s[i:]
    if crlf: s = s.replace('\n', '\r\n')
    open(fn, 'w', encoding='latin1', newline='').write(s); print(fn, 'calls', k)
assert len(done) == len({e[0] for e in EDITS}) and own == set(GAME) and jumps == set(JUMPS), (done, own, jumps)
