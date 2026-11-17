#!/usr/bin/env python3
"""Prepare only the P4 application image and its release checksums / BIN и контрольные суммы P4."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--build-dir', default='build-p4')
p.add_argument('--output', required=True, help='Destination directory / Каталог результата')
p.add_argument('--allow-dirty', action='store_true', help='Allow a local development candidate / Разрешить локальный промежуточный образ')
a = p.parse_args()
build = ROOT / a.build_dir
output = Path(a.output).resolve()
dirty = bool(subprocess.check_output(['git', 'status', '--porcelain'], cwd=ROOT))
if dirty and not a.allow_dirty:
    raise SystemExit('Commit verified sources before release packaging / Перед упаковкой выпуска закоммитьте проверенные исходники')
info = json.loads((build / 'project_description.json').read_text())
if info['target'] != 'esp32p4' or info['project_name'] != 'universal_shack_controller':
    raise SystemExit('Wrong build target / Неверная конфигурация сборки')
image = build / 'universal_shack_controller.bin'
name = 'universal_shack_controller-jc4880p4.bin'
data = image.read_bytes()
if len(data) < 1024 or data[0] != 0xe9 or int.from_bytes(data[12:14], 'little') != 0x12:
    raise SystemExit('Invalid ESP32-P4 application image / Неверный образ ESP32-P4')
output.mkdir(parents=True, exist_ok=True)
shutil.copyfile(image, output / name)
digest = hashlib.sha256(data).hexdigest()
(output / (name + '.sha256')).write_text(f'{digest}  {name}\n')
manifest = {'version': 1, 'profile': 'jc4880p443c-i-w', 'target': 'esp32p4', 'appVersion': info['project_version'],
            'commit': subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip(),
            'sourceDirty': dirty, 'asset': name, 'bytes': len(data), 'sha256': digest}
(output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
print(json.dumps(manifest, indent=2))
