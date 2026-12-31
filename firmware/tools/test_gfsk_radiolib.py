#!/usr/bin/env python3
"""Use the actual PlatformIO RadioLib sources, replacing only the MCU HAL."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile

from build_firmware_assets import ENV_METADATA, discover_envs

FW = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--board', choices=discover_envs(), default='ethermesh_duo')
parser.add_argument('--tx', action='store_true')
options = parser.parse_args()
board = options.board
# Only the two P4 silicon variants share their base carrier's board macro.
carrier = board[:-3] if board in ('ethermesh_1w_v3', 'esp32_p4_nano_v3') else board
arch = 'NRF52' if ENV_METADATA[board]['chip_family'] == 'NRF52' else 'ESP32'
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
            '-DBOARD_' + carrier.upper(), '-DARDUINO_ARCH_' + arch, '-DOPENHOP_GFSK_RX=1',
            '-I' + str(src), '-I' + str(FW / 'include'), '-I' + tmp,
            '-I' + str(FW / 'tools/radio_runtime_stubs'), *files, *sources,
            FW / 'tests/gfsk_radiolib_test.cpp', '-o', exe]
    if options.tx:
        args.insert(1, '-DOPENHOP_GFSK_TX=1')
        args.insert(-2, FW / 'src/webui_shared.cpp')
    subprocess.run(args, check=True)
    result = subprocess.run([exe], stdout=subprocess.PIPE, text=True, timeout=15)
    for line in result.stdout.splitlines():
        if not line.startswith('TX_SNAPSHOT '):
            print(line)
    result.check_returncode()
    if options.tx:
        snapshot, = [line.removeprefix('TX_SNAPSHOT ') for line in result.stdout.splitlines()
                     if line.startswith('TX_SNAPSHOT ')]
        radio, = json.loads(snapshot)
        tx = radio['tx_diagnostics']
        assert tx['low_dio_done'] == 1 and tx['invalid_reads'] == 1
        assert tx['chip_timeouts'] == tx['deadlines'] == tx['radio_faults'] == 0
        last = tx['last']
        assert last['reason'] == 'low_dio_done' and last['tag'] == 2 and last['status'] == 0
        assert last['flags'] == 1 and last['irq_valid'] and last['spi_result'] == 0
        assert last['elapsed_ms'] == 2 and last['edge_delta'] == 0 and not last['dio1']
        assert last['rearm_attempted'] and last['rearmed']
        assert 'cookie' not in snapshot and 'payload' not in snapshot
        print('PASS low-DIO TX: RadioLib SPI order, single launch, RX handback and cached diagnostics')
