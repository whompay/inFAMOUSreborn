"""region_pack.py <map.json> <out.json> -- the map of region_map.py as short stretches of equal shift (what the installer ships)."""
import json, sys
from region_text import Map
m = json.load(open(sys.argv[1])); runs = []
for a, b in m['code']:
    if runs and runs[-1][0] + 4 * runs[-1][2] == a and runs[-1][1] + 4 * runs[-1][2] == b: runs[-1][2] += 1
    else: runs.append([a, b, 1])
c0, c1 = {c[0] for c in m['code']}, {c[1] for c in m['code']}
fn = [f for f in m['fn'] if f[0][1] not in c0 or f[1][1] not in c1]
out = {'toc': m['toc'], 'cuts': m['cuts'], 'fn': fn, 'runs': [list(r) for r in m['runs']], 'code_runs': runs}
if 'skip' in m: out['skip'] = m['skip']
open(sys.argv[2], 'w', newline='\n').write('{\n' + ',\n'.join('"%s": %s' % (k, json.dumps(v, separators=(',', ':'))) for k, v in out.items()) + '\n}\n')
for back in (False, True):
    x, y = Map(sys.argv[1], back), Map(sys.argv[2], back)
    assert (x.code, x.runs, x.top, x.toc) == (y.code, y.runs, y.top, y.toc)
    assert {k: v for k, v in x.fend.items() if k not in x.code} == {k: v for k, v in y.fend.items() if k not in y.code}
print(len(runs), 'stretches,', len(m['code']), 'instructions')
