#!/usr/bin/env python3
"""Build desktop tests or the ESP-IDF firmware with an installed SDK."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument('--host', action='store_true')
p.add_argument('--idf-path', default=os.environ.get('IDF_PATH'))
p.add_argument('--build-dir')
p.add_argument('--test', action='store_true')
p.add_argument('--lvgl-dir', help='Existing LVGL 9.6.0 source for a standalone host build')
a = p.parse_args()
env = os.environ.copy()
build = ROOT / (a.build_dir or ('build-host' if a.host else 'build-p4'))

def tool(name):
    found = shutil.which(name)
    if found:
        return found
    base = Path.home() / '.platformio/tools' / ('tool-ninja' if name == 'ninja' else 'tool-cmake')
    for candidate in [base / 'bin' / name, base / name]:
        if candidate.is_file():
            return str(candidate)
    raise SystemExit(f'{name} is required')

def run(command):
    subprocess.run(command, cwd=ROOT, env=env, check=True)

if a.host:
    run([tool('cmake'), '-S', '.', '-B', str(build), '-G', 'Ninja', '-DUSC_HOST=ON',
         '-DCMAKE_BUILD_TYPE=Debug', '-DCMAKE_MAKE_PROGRAM=' + tool('ninja')] +
        (['-DLVGL_DIR=' + str(Path(a.lvgl_dir).resolve())] if a.lvgl_dir else []))
    run([tool('cmake'), '--build', str(build), '-j', str(min(8, os.cpu_count() or 2))])
    if a.test:
        run([tool('ctest'), '--test-dir', str(build), '--output-on-failure'])
else:
    if not a.idf_path:
        raise SystemExit('Set IDF_PATH or pass --idf-path for ESP-IDF 5.5.5')
    sdk = Path(a.idf_path).resolve()
    env['IDF_PATH'] = str(sdk)
    env['ESP_IDF_VERSION'] = '5.5'
    env['IDF_TOOLS_PATH'] = env.get('IDF_TOOLS_PATH', str(ROOT / '.tools/idf'))
    env['IDF_COMPONENT_CACHE_PATH'] = str(ROOT / '.cache/components')
    run([os.sys.executable, str(sdk / 'tools/idf.py'), '-B', str(build), 'build'])
