"""base_patches.py -- turns the lifted code into the port's official game code: checks every file against base.lock and
applies the official patches. The performance passes (perf_passes.py) start from the result.

Safe to run again after an interrupted run: the lifted files are kept in <work>/lifted until the passes have finished."""
import hashlib, os, re, shutil


def sha(p):
    return hashlib.sha256(open(p, 'rb').read()).hexdigest() if os.path.isfile(p) else '-'


def patch(old, text):
    """one file of a unified diff; every context and removed line must match. `# eol lf|crlf` converts the base first."""
    if text.startswith(b'# eol '):
        old = old.replace(b'\r\n', b'\n')
        if text.startswith(b'# eol crlf'): old = old.replace(b'\n', b'\r\n')
    src = old.split(b'\n'); src = [l + b'\n' for l in src[:-1]] + ([src[-1]] if src[-1] else [])
    L = text.split(b'\n'); L = [l + b'\n' for l in L[:-1]] + ([L[-1]] if L[-1] else [])
    out = []; at = i = 0
    while i < len(L):
        m = re.match(rb'@@ -(\d+)(?:,(\d+))? \+\d+(?:,(\d+))? @@', L[i]); i += 1
        if not m: continue
        s, n, k = int(m[1]), int(m[2] or 1), int(m[3] or 1)
        s = s - 1 if n else s
        out += src[at:s]; at = s
        while n or k:
            c, t = L[i][:1], L[i][1:]; i += 1
            if i < len(L) and L[i].startswith(b'\\'): t = t.rstrip(b'\n'); i += 1
            if c in b' -':
                if src[at] != t: raise ValueError('line %d is not what the patch expects' % (at + 1))
                at += 1; n -= 1
            if c in b' +': out.append(t); k -= 1
    return b''.join(out + src[at:])


def run(root, patches, work, main_code=True):
    keep = os.path.join(work, 'lifted')
    lock = [l.split(' ', 3)[1:] for l in open(os.path.join(patches, 'base.lock'), encoding='utf-8').read().splitlines() if l.startswith('file ')]
    lock = [e for e in lock if '/assets/' not in e[2] and (main_code or '/recompiled/' not in e[2])]
    bad = []
    for base, fin, rel in lock:
        p, k = os.path.join(root, *rel.split('/')), os.path.join(keep, *rel.split('/'))
        if base == '-':
            if os.path.isfile(p): os.remove(p)
        elif sha(p) != base:
            if sha(k) == base: shutil.copyfile(k, p)
            else: bad.append(rel)
    if bad:
        raise SystemExit('%d lifted file(s) do not match what the port was made from:\n  %s\n'
                         'This usually means a different game version or different Python packages\n'
                         '(delete the .installer folder and run again to start clean).' % (len(bad), '\n  '.join(bad[:20])))
    for base, fin, rel in lock:
        p, k = os.path.join(root, *rel.split('/')), os.path.join(keep, *rel.split('/'))
        if base != '-' and sha(k) != base:
            os.makedirs(os.path.dirname(k), exist_ok=True); shutil.copyfile(p, k)
        if base == fin: continue
        new = patch(open(p, 'rb').read() if base != '-' else b'', open(os.path.join(patches, *rel.split('/')) + '.patch', 'rb').read())
        if hashlib.sha256(new).hexdigest() != fin: raise SystemExit('the official patch for %s gave a wrong result' % rel)
        os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(new)
    return keep
