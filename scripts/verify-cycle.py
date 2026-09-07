#!/usr/bin/env python3
"""Reject stale readiness, wrong installed version or a missing native probe."""
from pathlib import Path
import re
import sys

directory = Path(sys.argv[1])
run = re.escape(sys.argv[2])
log = (directory / 'logcat.txt').read_text()
metadata = (directory / 'apk-metadata.txt').read_text()
version = re.search(r"versionCode='(\d+)'", metadata).group(1)
ready = re.search(r'READY run=' + run + r' revision=(\S+) versionCode=' + version + r'\b', log)
assert ready, 'No readiness for this run and APK version'
assert re.search(r'NATIVE run=' + run + r' NDK_OK arch=aarch64\b', log), 'ARM64 JNI probe missing'
assert re.search(r'\bversionCode=' + version + r'\b', (directory / 'package.txt').read_text()), 'Installed version mismatch'
assert not re.search(r'FAIL run=' + run + r'\b', log), 'App reported a failure'
assert (directory / 'pid.txt').read_text().strip().isdigit(), 'App no longer running'
screen_ok = (directory / 'screen.png').read_bytes().startswith(b'\x89PNG\r\n\x1a\n')
(directory / 'screenshot-status.txt').write_text('CAPTURED (content needs inspection)\n' if screen_ok else 'UNAVAILABLE: see screen.png for screencap error\n')
if not screen_ok:
    print('SCREENSHOT UNAVAILABLE: Android capture failed; visual verification NOT PASSED')
assert 'Run: ' + sys.argv[2] in (directory / 'android.log').read_text(), 'Persistent app log missing'
print(f'VERIFIED revision={ready.group(1)} versionCode={version} JNI=aarch64')
