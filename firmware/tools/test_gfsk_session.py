#!/usr/bin/env python3
"""Offline parser -> dispatch -> RF owners -> real TCP queues/serial frames."""
import argparse
import subprocess
import tempfile

from test_radio_main import compile_main_test


def run(lane):
    enabled = lane != 'off'
    board = {'single': 'BOARD_HELTEC_V3', 'ethermesh_1w': 'BOARD_ETHERMESH_1W',
             'tx': 'BOARD_ETHERMESH_1W'}.get(
        lane, 'BOARD_ETHERMESH_DUO')
    flags = ['-DOPENHOP_GFSK_RX=1'] if enabled else []
    if lane == 'tx':
        flags.append('-DOPENHOP_GFSK_TX=1')
    with tempfile.TemporaryDirectory(prefix='gfsk-') as out:
        exe = compile_main_test(out, 'tests/gfsk_session_test.cpp', board=board, flags=flags,
                                extra_sources=['src/radio_gfsk.cpp', 'src/gfsk_phy.cpp'])
        subprocess.run([exe], check=True)
        if board == 'BOARD_ETHERMESH_DUO':
            subprocess.run([exe, 'disabled'], check=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('lanes', nargs='*', default=['duo', 'single', 'ethermesh_1w', 'tx', 'off'])
    for lane in parser.parse_args().lanes:
        if lane not in ('duo', 'single', 'ethermesh_1w', 'tx', 'off'):
            parser.error('expected duo, single, ethermesh_1w, tx or off')
        run(lane)
