"""Export only deliverables from the Linux build volume to the Windows host."""
import json
import shutil
from pathlib import Path

build = Path('/work/build')
destination = Path('/export/build')
flash = json.loads((build / 'flasher_args.json').read_text())
files = ['flasher_args.json', 'flash_args', 'muse-gadget.elf', 'sdkconfig']
files += list(flash['flash_files'].values())
for relative in set(files):
    output = destination / relative
    output.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(build / relative, output)
shutil.copyfile('/work/source/esp32/dependencies.lock', destination / 'dependencies.lock')
