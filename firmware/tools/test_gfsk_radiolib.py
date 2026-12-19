#!/usr/bin/env python3
"""Use the actual PlatformIO RadioLib sources, replacing only the MCU HAL."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

FW = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--board', choices=['ethermesh_duo', 'ethermesh_1w'], default='ethermesh_duo')
parser.add_argument('--tx', action='store_true')
options = parser.parse_args()
board = options.board
if options.tx and board != 'ethermesh_1w':
    parser.error('--tx requires ethermesh_1w')
lib = Path(os.environ.get('OPENHOP_RADIOLIB', FW / '.pio/libdeps' / board / 'RadioLib'))
src = lib / 'src'
if not (src / 'RadioLib.h').exists():
    raise SystemExit(f'Build {board} first, or set OPENHOP_RADIOLIB to an installed library directory')
print((lib / 'library.properties').read_text().splitlines()[:2], flush=True)
with tempfile.TemporaryDirectory(prefix='gfsk-hal-') as tmp:
    # Compile the actual SX1262 subclass; replace Arduino-only SPI bus creation
    # with Module(RadioLibHal*, ...) in the test translation unit.
    text = (FW / 'src/radio_hardware.cpp').read_text()
    start, end = 'int16_t OpenHopSX1262::startReceive()', 'namespace {\ntemplate <typename Begin>'
    assert text.count(start) == text.count(end) == 1
    (Path(tmp) / 'chip.inc').write_text(text[text.index(start):text.index(end)])
    exe = Path(tmp) / 'trace'
    files = [FW / 'src' / name for name in ('rf_frontend.cpp', 'radio_runtime.cpp',
                                            'radio_gfsk.cpp', 'gfsk_phy.cpp')]
    sources = [src / 'Module.cpp', src / 'Hal.cpp', *sorted((src / 'utils').glob('*.cpp')),
               *sorted((src / 'modules/SX126x').glob('SX126*.cpp')),
               src / 'protocols/PhysicalLayer/PhysicalLayer.cpp']
    args = ['g++', '-std=c++17', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
            '-DBOARD_' + board.upper(), '-DARDUINO_ARCH_ESP32', '-DOPENHOP_GFSK_RX=1',
            '-I' + str(src), '-I' + str(FW / 'include'), '-I' + tmp,
            '-I' + str(FW / 'tools/radio_runtime_stubs'), *files, *sources,
            FW / 'tests/gfsk_radiolib_test.cpp', '-o', exe]
    if options.tx:
        args.insert(1, '-DOPENHOP_GFSK_TX=1')
    subprocess.run(args, check=True)
    subprocess.run([exe], check=True, timeout=15)
