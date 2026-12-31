#!/usr/bin/env python3
"""Offline parser -> dispatch -> RF owners -> real TCP queues/serial frames."""
import argparse
import subprocess
import tempfile

from test_radio_main import compile_main_test


LANES = {
    'duo': 'BOARD_ETHERMESH_DUO', 'duo-tx': 'BOARD_ETHERMESH_DUO',
    'single': 'BOARD_HELTEC_V3', 'single-tx': 'BOARD_HELTEC_V3',
    'ethermesh_1w': 'BOARD_ETHERMESH_1W', 'tx': 'BOARD_ETHERMESH_1W',
    'off': 'BOARD_ETHERMESH_DUO',
}


def run(lane):
    enabled = lane != 'off'
    board = LANES[lane]
    flags = ['-DOPENHOP_GFSK_RX=1'] if enabled else []
    if lane == 'tx' or lane.endswith('-tx'):
        flags.append('-DOPENHOP_GFSK_TX=1')
    with tempfile.TemporaryDirectory(prefix='gfsk-') as out:
        exe = compile_main_test(out, 'tests/gfsk_session_test.cpp', board=board, flags=flags,
                                extra_sources=['src/radio_gfsk.cpp', 'src/gfsk_phy.cpp'])
        subprocess.run([exe], check=True)
        if board == 'BOARD_ETHERMESH_DUO':
            subprocess.run([exe, 'disabled'], check=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('lanes', nargs='*', default=list(LANES))
    for lane in parser.parse_args().lanes:
        if lane not in LANES:
            parser.error('expected one of: ' + ', '.join(LANES))
        run(lane)
