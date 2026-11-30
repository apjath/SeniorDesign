#!/usr/bin/env python3
"""Build from a temporary path without spaces; export firmware and build evidence."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--sdk', type=Path, default=Path('/opt/nordic/ncs/v3.4.2'))
parser.add_argument('--toolchain', type=Path,
                    default=Path('/opt/nordic/ncs/toolchains/fa36dcc52a'))
args = parser.parse_args()
sdk, toolchain = args.sdk.resolve(), args.toolchain.resolve()
if not (sdk / 'zephyr').is_dir() or not (toolchain / 'bin/west').is_file():
    parser.error('SDK/toolchain not found; supply --sdk and --toolchain paths')
# Do not redirect HOME: all build caches live in the temporary build directory.
staging = Path(tempfile.mkdtemp(prefix='bluesense-', dir='/tmp'))
shutil.copytree(root / 'firmware', staging / 'firmware',
                ignore=shutil.ignore_patterns('build*', '.DS_Store'))
env = os.environ.copy()
env['PATH'] = os.pathsep.join([str(toolchain / 'bin'), str(toolchain / 'opt/bin'),
                              env.get('PATH', '')])
env['ZEPHYR_BASE'] = str(sdk / 'zephyr')
env['ZEPHYR_TOOLCHAIN_VARIANT'] = 'zephyr/gnu'
env['ZEPHYR_SDK_INSTALL_DIR'] = str(toolchain / 'opt/zephyr-sdk')
env['CCACHE_DISABLE'] = '1'
cmd = [str(toolchain / 'bin/west'), 'build', '--sysbuild', '-b', 'nrf9151dk/nrf9151/ns',
       '-d', str(staging / 'build'), str(staging / 'firmware'), '--',
       '-DUSER_CACHE_DIR=' + str(staging / 'cache')]
artifacts = root / 'artifacts'
artifacts.mkdir(exist_ok=True)
print('Temporary build:', staging, flush=True)
print('Build log:', artifacts / 'build.log', flush=True)
with (artifacts / 'build.log').open('w') as log:
    result = subprocess.run(cmd, cwd=sdk, env=env, stdout=log, stderr=subprocess.STDOUT)
if result.returncode:
    print('Build FAILED. See artifacts/build.log; any old merged.hex is NOT updated.')
    raise SystemExit(result.returncode)
shutil.copy2(staging / 'build/merged.hex', artifacts / 'merged.hex')
shutil.copy2(staging / 'build/firmware/zephyr/.config', artifacts / 'firmware.config')
shutil.copy2(staging / 'build/firmware/zephyr/zephyr.dts', artifacts / 'firmware.dts')
hashes = {str(p.relative_to(staging / 'firmware')): hashlib.sha256(p.read_bytes()).hexdigest()
          for p in sorted((staging / 'firmware').rglob('*')) if p.is_file()}
metadata = {'board': 'nrf9151dk/nrf9151/ns', 'sdk': str(sdk), 'toolchain': str(toolchain),
            'build_directory': str(staging / 'build'), 'source_sha256': hashes,
            'merged_hex_sha256': hashlib.sha256((artifacts / 'merged.hex').read_bytes()).hexdigest()}
(artifacts / 'build-info.json').write_text(json.dumps(metadata, indent=2) + '\n')
print('Build passed:', artifacts / 'merged.hex')
print('Hardware was not flashed. The temporary build is retained for debugging.')
