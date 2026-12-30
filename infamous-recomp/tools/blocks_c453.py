"""blocks_c453.py: puts ../blocks_c453.h into spu/jobmod_c4539324c102_eBAC8/spu_recomp_mg.c (room for more than 16 traffic blocks); run again after a re-lift"""
import re,os
p=os.path.join(os.path.dirname(os.path.abspath(__file__)),'../spu/jobmod_c4539324c102_eBAC8/spu_recomp_mg.c'); s=open(p,newline='').read(); assert 'blocks_c453.h' not in s,'already in'
def sub(pat,rep):
    global s; s,n=re.subn(pat,rep,s); print(n,pat[:60]); assert n>=1
sub(r'(#include "spu_ibf.h"[^\n]*\n)',r'\1#include "../../blocks_c453.h"\n')
sub(r'(        r7 = spu_rotqbyi\(r33, 8\);\r?\n)',r'\1        c453_begin(ctx, (int32_t)spu__p32(r7), spu__p32(r81));\n')
sub(r'        (spu_ls_write128\(ctx, spu__p32\(r5\) \+ 0x0, r38\);\r?\n\s+r5 = spu_ai\(r5, 4\);)',r'        if (c453_put(ctx, spu__p32(r6) - 1, spu__p32(r81))) \1')
sub(r'(        r82 = spu_rotqby\(r47, r84\);\r?\n)',r'\1        r82 = c453_get(ctx, spu__p32(r83), r82);\n')
sub(r'(        r2 = spu_ls_read128\(ctx, 0x10270\);\r?\n        r4 = spu_a\(r5, r2\);\r?\n[^\n]*\n        r3 = spu_rotqby\(r3, r4\);\r?\n)',r'\1        r3 = c453_get(ctx, spu__p32(r5) >> 2, r3);\n')
sub(r'        (spu_ls_write128\(ctx, spu__p32\(r17\) \+ 0x50, r18\);)',r'        if (c453_row_put(ctx, spu__p32(r29), spu__p32(r24))) \1')
sub(r'(        r4 = spu_ls_read128\(ctx, 0x102C0\);\r?\n(?:[^\n]*\n){0,6}?        r3 = spu_rotqby\(r3, r2\);\r?\n)',r'\1        r3 = c453_row(ctx, spu__p32(r5) >> 2, r3);\n')
# the lone copy of CE40 has no r81 of its own
q=s.rfind('c453_begin(ctx, (int32_t)spu__p32(r7), spu__p32(r81))'); s=s[:q]+s[q:].replace('spu__p32(r81)','ctx->gpr[81]._u32[0]',1)
open(p,'w',newline='').write(s)
