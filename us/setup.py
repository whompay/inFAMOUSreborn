"""Builds the US disc (BCUS98119) version. usage: python us/setup.py <game folder> [--regen]"""
import argparse, collections, glob, hashlib, os, shutil, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.path.join(ROOT, 'us', 'work')
PORT = os.path.join(ROOT, 'infamous-recomp')
BUILD = os.path.join(PORT, 'build-install')
US_SHA = '4f2db3fb7c76fbb4f80cbc8445cf0ea1570a664996a7787e690efcc1a39befb4'
EU_SHA = '095d851432f3b55179cd725b46838ffedb3e5eb9f73889e52b6f11f3d3f494fd'
VENV_PYTHON = os.path.join(WORK, 'venv', 'Scripts', 'python.exe')


def say(text):
    print('\n### ' + text, flush=True)


def sha256(*paths):
    h = hashlib.sha256()
    for p in paths:
        with open(p, 'rb') as f:
            for block in iter(lambda: f.read(1 << 20), b''):
                h.update(block)
    return h.hexdigest()


def done(name, key):
    p = os.path.join(WORK, name + '.done')
    return os.path.exists(p) and open(p).read() == key


def mark(name, key):
    open(os.path.join(WORK, name + '.done'), 'w').write(key)


def run(*args, env=None):
    if subprocess.call(list(args), cwd=ROOT, env=env):
        sys.exit('\nFailed: ' + subprocess.list2cmdline(args))


def check_game(game):
    usrdir = os.path.join(game, 'PS3_GAME', 'USRDIR')
    elf = os.path.join(usrdir, 'EBOOT.elf')
    if not os.path.exists(elf):
        if os.path.exists(os.path.join(usrdir, 'EBOOT.BIN')):
            sys.exit('EBOOT.BIN is still encrypted. In RPCS3 choose Utilities > Decrypt PS3 Binaries, pick\n  %s\n'
                     'and run setup again.' % os.path.join(usrdir, 'EBOOT.BIN'))
        sys.exit('No PS3_GAME\\USRDIR\\EBOOT.elf under %s. Give the folder that contains PS3_GAME.' % game)
    digest = sha256(elf)
    if digest == EU_SHA:
        sys.exit('This is the European disc: use the installer described in the main README.')
    if digest != US_SHA:
        sys.exit('Unsupported EBOOT.elf (sha256 %s). Only BCUS98119 as dumped from disc is known to work.' % digest)
    link = os.path.join(ROOT, 'Infamous (Europe) (Fr,De,Es,It,Nl)')   # the folder name the runtime looks for
    if os.path.exists(link) and not os.path.samefile(link, game):
        sys.exit('"%s" already points at a different dump. Remove that folder link and run setup again.' % link)
    return elf


def visual_studio():
    vswhere = os.path.join(os.environ.get('ProgramFiles(x86)', ''), 'Microsoft Visual Studio', 'Installer', 'vswhere.exe')
    path = ''
    if os.path.exists(vswhere):
        path = subprocess.check_output([vswhere, '-latest', '-products', '*', '-version', '[17.0,18.0)', '-requires',
                                        'Microsoft.VisualStudio.Component.VC.Llvm.Clang', '-property',
                                        'installationPath'], text=True).strip()
    ext = os.path.join(path, 'Common7', 'IDE', 'CommonExtensions', 'Microsoft', 'CMake')
    tools = {'devcmd': os.path.join(path, 'Common7', 'Tools', 'VsDevCmd.bat'),
             'clang': os.path.join(path, 'VC', 'Tools', 'Llvm', 'x64', 'bin', 'clang-cl.exe'),
             'profdata': os.path.join(path, 'VC', 'Tools', 'Llvm', 'x64', 'bin', 'llvm-profdata.exe'),
             'cmake': os.path.join(ext, 'CMake', 'bin', 'cmake.exe'),
             'ninja': os.path.join(ext, 'Ninja', 'ninja.exe')}
    if not path or not all(map(os.path.exists, tools.values())):
        sys.exit('Visual Studio 2022 (Build Tools is enough) is needed, with the "Desktop development with C++"\n'
                 'workload and the "C++ Clang Compiler for Windows" and "C++ CMake tools" components.')
    return tools


def python_environment():
    requirements = os.path.join(ROOT, 'ps3recomp', 'requirements.txt')
    key = sha256(requirements)
    if done('venv', key) and os.path.exists(VENV_PYTHON):
        return
    say('Setting up Python packages')
    run(sys.executable, '-m', 'venv', os.path.join(WORK, 'venv'))
    run(VENV_PYTHON, '-m', 'pip', 'install', '--quiet', '-r', requirements, 'numpy', 'Pillow')
    mark('venv', key)


def generate(game, elf, tools, regen):
    inputs = [os.path.join(ROOT, 'installer', f) for f in ('generated.lock', 'infamous.toml')]
    for pattern in ('us/relocate/*.py', 'ps3recomp/tools/*.py', 'infamous-recomp/tools/*.py'):
        inputs += sorted(glob.glob(os.path.join(ROOT, pattern)))
    key = sha256(elf, *inputs)
    profile = os.path.join(WORK, 'infamous-us.profdata')
    if not regen and done('generate', key) and os.path.exists(profile):
        say('Game code already generated (use --regen to redo it)')
        return profile
    env = dict(os.environ, PYTHONUTF8='1', PYTHONIOENCODING='utf-8', PYTHONDONTWRITEBYTECODE='1')

    def script(name, *args):
        run(VENV_PYTHON, os.path.join('us', 'relocate', name), *args, env=env)

    say('Generating code from your game (the PPU step takes a while)')
    script('pipeline.py', game, WORK)
    say('Applying the port\'s patches')
    lift = os.path.join(WORK, 'lift')
    shutil.rmtree(lift, ignore_errors=True)
    shutil.copytree(os.path.join(PORT, 'recompiled'), lift)
    script('align.py', WORK)
    script('apply.py', WORK)
    script('spupatch.py')
    shutil.copytree(os.path.join(WORK, 'patched'), os.path.join(PORT, 'recompiled'), dirs_exist_ok=True)
    say('Converting the performance profile')
    listing = os.path.join(WORK, 'prof.txt')
    with open(listing, 'wb') as out:
        subprocess.check_call([tools['profdata'], 'show', '--all-functions',
                               os.path.join(ROOT, 'installer', 'pgo', 'infamous.profdata')], stdout=out)
    script('addrmap.py', WORK, listing)
    script('profmap.py', WORK, tools['profdata'])
    shutil.rmtree(lift)
    shutil.rmtree(os.path.join(WORK, 'patched'))
    mark('generate', key)
    return profile


def developer_environment(devcmd):
    out = subprocess.check_output('"%s" -arch=x64 -host_arch=x64 >nul 2>&1 && set' % devcmd, shell=True, text=True,
                                  errors='replace')
    return dict(line.split('=', 1) for line in out.splitlines() if '=' in line[1:])


def build_step(args, env, log):
    """Runs cmake, showing progress and errors only: the full compiler output is hundreds of MB."""
    tail = collections.deque(maxlen=3000)
    p = subprocess.Popen(args, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                         errors='replace')
    for line in p.stdout:
        tail.append(line)
        if line.startswith(('[', '-- ')) or ': error' in line or 'CMake Error' in line:
            print(line.rstrip()[:160], flush=True)
    code = p.wait()
    open(log, 'w', encoding='utf-8').writelines(tail)
    if code:
        sys.exit('\nBuild failed. The end of the output is in ' + log)


def build(tools, profile):
    say('Building (the first time takes a long time)')
    env = developer_environment(tools['devcmd'])
    slash = lambda p: p.replace('\\', '/')
    configure = [tools['cmake'], '-S', PORT, '-B', BUILD, '-G', 'Ninja',
                 '-DCMAKE_MAKE_PROGRAM=' + slash(tools['ninja']),
                 '-DCMAKE_C_COMPILER=' + slash(tools['clang']), '-DCMAKE_CXX_COMPILER=' + slash(tools['clang']),
                 '-DCMAKE_BUILD_TYPE=Release', '-DPORT_REGION=US', '-UPORT_PPU_VR_LIST', '-UPORT_PPU_MEMLEAN_LIST',
                 '-DPORT_PPU_REGCACHE=ON', '-DPORT_PPU_MEMLEAN=ALL', '-DPORT_PGO=USE',
                 '-DPORT_PGO_PROFILE=' + slash(profile), '-DPORT_REQUIRE_SDL3=ON',
                 '-DPS3RECOMP_DIR=' + slash(os.path.join(ROOT, 'ps3recomp')),
                 '-DPython3_EXECUTABLE=' + slash(VENV_PYTHON)]
    build_step(configure, env, os.path.join(WORK, 'configure.log'))
    jobs = str(min(8, os.cpu_count() or 4))
    build_step([tools['cmake'], '--build', BUILD, '--parallel', jobs], env, os.path.join(WORK, 'build.log'))
    shutil.copy2(os.path.join(ROOT, 'sdl3', 'lib', 'x64', 'SDL3.dll'), BUILD)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('game', help='folder of your disc dump, the one containing PS3_GAME')
    ap.add_argument('--regen', action='store_true', help='generate the game code again')
    args = ap.parse_args()
    if os.name != 'nt' or sys.version_info < (3, 11):
        sys.exit('Windows and Python 3.11 or newer are needed.')
    game = os.path.abspath(args.game)
    elf = check_game(game)
    tools = visual_studio()
    os.makedirs(WORK, exist_ok=True)
    if shutil.disk_usage(ROOT).free < 8 << 30 and not os.path.exists(BUILD):
        sys.exit('At least 8 GB of free disk space is needed.')
    python_environment()
    profile = generate(game, elf, tools, args.regen)
    build(tools, profile)
    say('Done. Start the game with ' + os.path.join(ROOT, 'us', 'play.bat'))


if __name__ == '__main__':
    main()
