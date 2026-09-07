#!/usr/bin/env python3
"""Install the locked Linux x86_64 toolchain locally. Requires curl, tar, unzip, adb."""
import hashlib
import json
import pathlib
import subprocess
import os
import shutil
import sys

root = pathlib.Path(__file__).resolve().parent.parent
local = root / '.toolchain'
lock = json.loads((root / 'toolchain.lock.json').read_text())
local.mkdir(exist_ok=True)
(local / 'downloads').mkdir(exist_ok=True)

def download(key, filename):
    spec = lock[key]
    dest = local / 'downloads' / filename
    if not dest.exists() or hashlib.sha256(dest.read_bytes()).hexdigest() != spec['sha256']:
        subprocess.run(['curl', '-fL', '--retry', '3', '-o', str(dest), spec['url']], check=True)
    if hashlib.sha256(dest.read_bytes()).hexdigest() != spec['sha256']:
        raise SystemExit(f'Checksum mismatch: {dest}')
    return dest

jdk = download('jdk', 'jdk17.tar.gz')
commands = download('commandLineTools', 'commandlinetools.zip')
if not (local / 'jdk/bin/java').exists():
    (local / 'jdk').mkdir(exist_ok=True)
    subprocess.run(['tar', '-xzf', str(jdk), '--strip-components=1', '-C', str(local / 'jdk')], check=True)
sdk = local / 'android-sdk'
tools = sdk / 'cmdline-tools'
if not (tools / 'latest/bin/sdkmanager').exists():
    tools.mkdir(parents=True, exist_ok=True)
    subprocess.run(['unzip', '-q', str(commands), '-d', str(tools)], check=True)
    (tools / 'cmdline-tools').rename(tools / 'latest')
env = os.environ.copy()
env['JAVA_HOME'] = str(local / 'jdk')
env['ANDROID_USER_HOME'] = str(local / 'android-user')
manager = [str(tools / 'latest/bin/sdkmanager'), '--sdk_root=' + str(sdk)]
# Interactive by default. --accept-licenses is for an explicitly authorized setup.
subprocess.run(manager + ['--licenses'], env=env,
               input='y\n' * 100 if '--accept-licenses' in sys.argv else None, text=True, check=True)
subprocess.run(manager + lock['sdkPackages'], env=env, check=True)
print('Toolchain installed. Run ./scripts/doctor.sh')
