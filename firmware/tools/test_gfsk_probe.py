#!/usr/bin/env python3
"""Offline end-to-end probe over socketpair, no modem or network listener."""
import socket
import subprocess
import tempfile

from test_radio_main import compile_main_test
from gfsk_probe import listen


def check(enabled, board='BOARD_ETHERMESH_DUO'):
    flags = ['-DOPENHOP_GFSK_RX=1'] if enabled else []
    with tempfile.TemporaryDirectory(prefix='gfsk-probe-') as tmp:
        exe = compile_main_test(tmp, 'tests/gfsk_session_test.cpp', board=board, flags=flags,
                                extra_sources=['src/radio_gfsk.cpp', 'src/gfsk_phy.cpp'])
        host, device = socket.socketpair()
        packets = []
        with host, device:
            child = subprocess.Popen([exe, 'stream', str(device.fileno())], pass_fds=(device.fileno(),))
            try:
                device.close()
                try:
                    drops = listen(host, b'secret', 0.25, lambda data, dbm: packets.append((data, dbm)))
                except RuntimeError as exc:
                    assert not enabled and 'unsupported' in str(exc), str(exc)
                else:
                    assert enabled and drops == 0 and len(packets) == 1
                    data, dbm = packets[0]
                    assert data.hex() == '4744465501010300010203040000000000000000000000000000000000020101022a126c' and dbm == -61.5
                host.close()
                assert child.wait(timeout=5) == 0
            finally:
                if child.poll() is None:
                    child.kill()
                    child.wait()
        print('PASS' if enabled else 'PASS unsupported:', 'Core framing -> modem parser -> probe', len(packets))
        return packets


if __name__ == '__main__':
    check(False)
    check(True)
    check(True, 'BOARD_ETHERMESH_1W')
