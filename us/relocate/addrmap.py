"""usage (repo root): python us/relocate/addrmap.py WORK <llvm-profdata show --all-functions output>"""
import sys, re, glob, difflib, pickle

S, prof = sys.argv[1], sys.argv[2]
res, pairs, toc, BASE = pickle.load(open(S + '/align.pkl', 'rb'))
pairs = {k: next(iter(v)) for k, v in pairs.items()}
eu = sorted({int(a, 16) for a in re.findall(r'[ :]\?func_([0-9A-F]{8})@@', open(prof).read())})
us = sorted({int(a, 16) for f in glob.glob(S + '/lift/ppu_recomp_0*.cpp')
             for a in re.findall(r'^void func_([0-9A-F]{8})\(', open(f, encoding='latin1').read(), re.M)})
sizes = lambda v: [b - a for a, b in zip(v, v[1:])] + [0]
funcs = {}
for m in difflib.SequenceMatcher(None, sizes(eu), sizes(us), autojunk=False).get_matching_blocks():
    if m.size >= 3:
        funcs.update(zip(eu[m.a:m.a + m.size], us[m.b:m.b + m.size]))
both = [a for a in pairs if a in funcs]
print('functions EU', len(eu), 'US', len(us), 'matched by size', len(funcs))
print('cross-check with patch alignment: agree', sum(pairs[a] == funcs[a] for a in both), 'disagree', sum(pairs[a] != funcs[a] for a in both))


if any(pairs[a] != funcs[a] for a in both):
    sys.exit('the function map disagrees with the patch alignment')


pickle.dump((eu, us, funcs, pairs), open(S + '/funcs.pkl', 'wb'))
