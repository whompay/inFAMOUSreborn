"""usage (repo root): python us/relocate/pipeline.py <game folder> WORK [step ids]"""
import glob, hashlib, os, subprocess, sys, tomllib

game, work = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
root = os.getcwd()
m = tomllib.load(open('installer/infamous.toml', 'rb'))
usrdir = os.path.join(game, 'PS3_GAME', 'USRDIR')
elf = os.path.join(usrdir, 'EBOOT.elf')
V = {'root': root, 'port': root + '/infamous-recomp', 'toolkit': root + '/ps3recomp', 'game': game,
     'usrdir': usrdir, 'elf': elf, 'python': sys.executable, 'work': work + '/steps', 'jobs': str(min(8, os.cpu_count() or 4))}

US_STEP_ARGS = {'pm-carve': ['{elf}', '0x68C880', '0x2D80', '{port}/spu-images/pm_wwsjob.raw']}
US_ENV = {'PLUG_PM_FILE_BASE': '0x68BE80', 'PORT_REGION': 'US'}


def x(s):
    for k, v in V.items():
        s = s.replace('{%s}' % k, v)
    return s


def extract_jobmods(path, out):
    d = open(path, 'rb').read()
    u32 = lambda o: int.from_bytes(d[o:o + 4], 'big')
    os.makedirs(out, exist_ok=True)
    i, names = 0x20, set()
    while i + 4 <= len(d):
        if d[i:i + 4] == b'\xc0\xde\xc0\xde' and (i - 0x20) % 4 == 0:
            s, e, n = i - 0x20, u32(i - 0x10), u32(i - 0x0C)
            if all(u32(s + 4 * k) >> 25 == 0x21 for k in range(4)) and 0x24 <= n <= 0x40000 and s + n <= len(d) and e < n:
                name = 'jobmod_%s_e%04X' % (hashlib.sha1(d[s:s + n]).hexdigest()[:12], e)
                if name not in names:
                    names.add(name)
                    open(os.path.join(out, name + '.bin'), 'wb').write(d[s:s + n])
                i = s + max(n, 0x24)
                continue
        i += 4
    print(len(names), 'job modules')


os.makedirs(V['work'], exist_ok=True)
link = os.path.join(root, m['game']['link_name'])
if not os.path.exists(link):
    subprocess.check_call(['cmd', '/c', 'mklink', '/J', os.path.normpath(link), game])
only = sys.argv[3:]
failed = []
for st in m['step']:
    if only and st['id'] not in only:
        continue
    print('==', st['id'], '-', st.get('title', ''), flush=True)
    for d in st.get('mkdirs', []):
        os.makedirs(x(d), exist_ok=True)
    args = [x(a) for a in US_STEP_ARGS.get(st['id'], st.get('args', []))]
    b = st.get('builtin')
    if b == 'extract-jobmods':
        extract_jobmods(*args)
    elif b == 'carve':
        src, off, n, dst = args
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        open(dst, 'wb').write(open(src, 'rb').read()[int(off, 16):int(off, 16) + int(n, 16)])
    elif b:
        sys.exit('unknown builtin ' + b)
    else:
        env = dict(os.environ, PYTHONUTF8='1', PYTHONIOENCODING='utf-8', PYTHONDONTWRITEBYTECODE='1', **US_ENV)
        env.update({k: x(v) for k, v in st.get('env', {}).items()})
        files = sorted(glob.glob(x(st['for_each']))) if 'for_each' in st else [None]
        for f in files:
            if f:
                V['file'] = f
            r = subprocess.run([x(a) for a in st['run']], cwd=x(st.get('cwd', root)), env=env,
                               capture_output=True, text=True, encoding='utf-8', errors='replace')
            if r.returncode:
                print((r.stdout + r.stderr)[-2000:])
                if not st.get('optional'):
                    sys.exit('step failed: ' + st['id'])
                failed.append(st['id'])
print('done; optional steps that failed:', failed)
