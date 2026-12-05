"""usage (repo root): python us/relocate/profmap.py WORK <llvm-profdata.exe>"""
import pickle, re, subprocess, sys

S, tool = sys.argv[1], sys.argv[2]
eu, us, funcs, pairs = pickle.load(open(S + '/funcs.pkl', 'rb'))
from spupatch import US_TO_EU_OFFSET, swap

EU_TO_US_OFFSET = {v: k for k, v in US_TO_EU_OFFSET.items()}
text = subprocess.check_output([tool, 'merge', '--text', 'installer/pgo/infamous.profdata', '-o', '-'])
out, dropped = [], 0
for record in re.split(rb'\r?\n\r?\n', text):
    lines = record.split(b'\n')
    i = next((i for i, l in enumerate(lines) if l.strip() and not l.startswith((b'#', b':'))), None)
    if i is not None:
        unknown = []

        def rename(m):
            a = int(m[1], 16)
            if a not in funcs:
                unknown.append(a)
                return m[0]
            return b'func_%08X' % funcs[a]
        lines[i] = swap(re.sub(rb'(?<![a-z]_)func_([0-9A-F]{8})', rename, lines[i]), EU_TO_US_OFFSET)
        if unknown:
            dropped += 1
            continue
    out.append(b'\n'.join(lines))
open(S + '/us.proftext', 'wb').write(b'\n\n'.join(out))
subprocess.check_call([tool, 'merge', S + '/us.proftext', '-o', S + '/infamous-us.profdata'])
print('records', len(out), 'dropped', dropped)
