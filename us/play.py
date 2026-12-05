"""usage: python us/play.py"""
import os, subprocess, sys, tomllib

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
launch = tomllib.load(open(os.path.join(root, 'installer', 'infamous.toml'), 'rb'))['launch']
port = os.path.join(root, 'infamous-recomp')
exe = os.path.join(port, 'build-install', 'inFamousRecomp.exe')
if not os.path.exists(exe):
    sys.exit('The game is not built yet: run python us/setup.py <game folder>')
log = os.path.join(port, launch['stderr'])
with open(os.path.join(port, launch['stdout']), 'wb') as out, open(log, 'wb') as err:
    code = subprocess.call([exe], cwd=port, env={**os.environ, **launch['env'], 'LWCOND_SITE_POLL': '52493C:16',
                                'PS3_LWCOND_STRICT_LR': '186484,1864F4'},
                           stdout=out, stderr=err)
if code:
    sys.exit('The game exited with code %d. See %s' % (code, log))
