"""fetch_handwritten.py -- gets hand-written files that an older version's updater left out.

The updater of version 1.1 decides with its own copy of [generated] in infamous.toml which files are made on this PC. It
takes the hand-written files under infamous-recomp/spu/ for generated ones and does not download them. It does run the
new pipeline, so perf_passes.py calls this first: whatever [generated] exclude names and is missing is downloaded from
the same commit the update came from (.installer/update.pending). Does nothing when no file is missing."""
import os, re, shutil, subprocess
from concurrent.futures import ThreadPoolExecutor


def run(root):
    toml = open(os.path.join(root, 'installer', 'infamous.toml'), encoding='utf-8').read()
    gen = re.search(r'^\[generated\]\s*$(.*?)^\[', toml, re.S | re.M).group(1)
    exclude = re.search(r'^exclude = \[(.*?)^\]', gen, re.S | re.M).group(1)
    names = [n for n in re.findall(r'^\s*"([^"]+)"', exclude, re.M) if '*' not in n]
    missing = [n for n in names if not os.path.isfile(os.path.join(root, *n.split('/')))]
    if not missing: return
    try: commit = open(os.path.join(root, '.installer', 'update.pending'), encoding='utf-8').read().strip()
    except OSError: commit = ''
    repo = re.search(r'^\[update\]\s*$.*?^repo = "([^"]+)"', toml, re.S | re.M).group(1)
    if not re.fullmatch(r'[0-9a-f]{40}', commit):
        raise SystemExit('%d file(s) of this version are missing, for example %s.\nRun the update again, or install again '
                         'with inFamous.exe from https://github.com/%s/releases' % (len(missing), missing[0], repo))
    print('getting %d file(s) the old updater left out' % len(missing), flush=True)
    curl = shutil.which('curl') or 'curl'

    def get(name):
        dst = os.path.join(root, *name.split('/')); tmp = dst + '.part'
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        r = subprocess.run([curl, '-fsSL', '--retry', '3', '--connect-timeout', '20', '--max-time', '120', '-o', tmp,
                            'https://raw.githubusercontent.com/%s/%s/%s' % (repo, commit, name)], capture_output=True)
        if r.returncode or not os.path.isfile(tmp):
            if os.path.isfile(tmp): os.remove(tmp)
            return '%s: %s' % (name, r.stderr.decode('utf-8', 'replace').strip())
        os.replace(tmp, dst)

    with ThreadPoolExecutor(6) as pool: bad = [e for e in pool.map(get, missing) if e]
    if bad:
        raise SystemExit('%d file(s) could not be downloaded. Check the internet connection and run the update again.\n  %s'
                         % (len(bad), '\n  '.join(bad[:5])))
