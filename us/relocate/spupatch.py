"""usage (repo root): python us/relocate/spupatch.py"""
import collections, hashlib, os, re

US_TO_EU_OFFSET = {'005F6000': '005F6500', '00673E80': '00674380', '0068F900': '0068FE00', '006A3300': '006A3800',
       '006BEF80': '006BF480', '006D7200': '006D7700', '006F1900': '006F1E00', '00700100': '00700600'}


def swap(data, table):
    for a, b in table.items():
        for x, y in ((a, b), (a.lower(), b.lower())):
            data = re.sub(rb'(?<=_at_)' + x.encode(), y.encode(), data)
    # Plugin lift comments record each blob's file offset.
    delta = 0x500 if '005F6000' in table else -0x500
    return re.sub(rb'(\): file 0x)(6[0-9A-F]{5})(?=,)', lambda m: m[1] + b'%X' % (int(m[2], 16) + delta), data)


def apply(old, patch):
    lines = patch.split(b'\n')
    if lines[0] in (b'# eol lf', b'# eol crlf'):
        old = old.replace(b'\r\n', b'\n')
        if lines.pop(0) == b'# eol crlf':
            old = old.replace(b'\n', b'\r\n')
    if not old:
        body = [l[1:] for l in lines if l[:1] == b'+' and not l.startswith(b'+++')]
        return b'\n'.join(body) + (b'' if any(l[:1] == b'\\' for l in lines) else b'\n')
    src = old.split(b'\n')
    out, pos, i = [], 0, 0
    while i < len(lines):
        h = re.match(rb'@@ -(\d+)(?:,(\d+))? \+\d+(?:,(\d+))? @@', lines[i])
        i += 1
        if not h:
            continue
        at, n_old, n_new = int(h[1]), int(h[2] or 1), int(h[3] or 1)
        at -= 1 if n_old else 0
        out += src[pos:at]
        pos = at
        while n_old or n_new:
            tag, body = lines[i][:1], lines[i][1:]
            i += 1
            if tag == b'\\':
                continue
            if tag in (b' ', b'-'):
                assert src[pos] == body, ('context mismatch', pos)
                pos += 1
                n_old -= 1
            if tag in (b' ', b'+'):
                out.append(body)
                n_new -= 1
    return b'\n'.join(out + src[pos:])


def main():
    sha = lambda d: hashlib.sha256(d).hexdigest()
    stat, problems = collections.Counter(), []
    eu2us = {v: k for k, v in US_TO_EU_OFFSET.items()}
    for line in open('installer/generated.lock'):
        p = line.split()
        if p[:1] != ['file']:
            continue
        before, after, eu = p[1], p[2], p[3]
        if '/recompiled/' in eu:
            continue
        us = swap(eu.encode(), eu2us).decode()
        patch = 'installer/patches/' + eu + '.patch'
        if before == '-':
            data = b''
        elif os.path.exists(us):
            data = swap(open(us, 'rb').read(), US_TO_EU_OFFSET)
        else:
            stat['missing'] += 1
            problems.append(('missing', us))
            continue
        if data and sha(data) == after and before != after:
            stat['already patched'] += 1
            continue
        if before != '-' and sha(data) != before:
            stat['differs before patch'] += 1
            problems.append(('before', us))
        if os.path.exists(patch):
            try:
                data = apply(data, open(patch, 'rb').read())
            except (AssertionError, IndexError) as e:
                stat['patch failed'] += 1
                problems.append(('patch', us))
                continue
        stat['matches EU result' if sha(data) == after else 'differs after patch'] += 1
        if sha(data) != after:
            problems.append(('after', us))
        os.makedirs(os.path.dirname(us), exist_ok=True)
        open(us, 'wb').write(swap(data, eu2us))
    print(dict(stat))
    for p in problems[:30]:
        print(*p)
    # The UI font is drawn with this machine's own fonts.
    if any('/assets/' not in p[1] for p in problems):
        sys.exit('the SPU patches did not all apply')


if __name__ == '__main__':
    main()
