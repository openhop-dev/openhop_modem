#!/usr/bin/env python3
"""Short RX-only TCP bench probe. No target means no socket, serial or radio access."""
import argparse
import getpass
import secrets
import socket
import struct
from time import monotonic

from openhop_core.hardware import protocol_constants as wire

ENTER, STATUS, EXIT, STATE, RX = 0xA0, 0xA1, 0xA3, 0xA4, 0xA5


def listen(sock, token, seconds, on_packet):
    """On one already connected, unowned endpoint. No TX, auto-retry or renewal."""
    if not 0 < seconds <= 15:
        raise ValueError('listen window must be 0 < seconds <= 15')
    cookie = struct.pack('<I', secrets.randbelow(0xffffffff) + 1)
    buf = bytearray()

    def read(deadline):
        # Retain fragments across the listen deadline, including a partial RX
        # frame immediately before EXIT. Never interpret packet data as commands.
        while monotonic() < deadline:
            if len(buf) >= 4:
                sync, cmd, size = struct.unpack_from('<BBH', buf)
                if sync != wire.PROTO_SYNC or size > 261:
                    raise RuntimeError('invalid modem envelope')
                if len(buf) >= size + 6:
                    frame = bytes(buf[:size + 6])
                    del buf[:size + 6]
                    if wire.crc16_ccitt(frame[1:-2]) != int.from_bytes(frame[-2:], 'little'):
                        raise RuntimeError('modem CRC mismatch')
                    data = frame[4:-2]
                    if cmd == wire.CMD_ERROR:
                        raise RuntimeError(f'modem error {data[:1].hex()}')
                    if cmd == RX and data[:4] == cookie:
                        if len(data) <= 6 or data[5] != len(data) - 6:
                            raise RuntimeError('invalid RX event length')
                        on_packet(data[6:], -data[4] / 2)
                    return cmd, data
            sock.settimeout(max(0.001, deadline - monotonic()))
            try:
                chunk = sock.recv(512)
            except TimeoutError:
                return None
            if not chunk:
                raise ConnectionError('modem disconnected')
            buf.extend(chunk)
        return None

    def request(cmd, data, expected):
        sock.settimeout(3)
        sock.sendall(wire.build_frame(cmd, data))
        deadline = monotonic() + 3
        while (response := read(deadline)) is not None:
            if response[0] == expected:
                return response[1]
        raise TimeoutError(f'no response to 0x{cmd:02x}')

    def state(cmd, data, mode):
        result = request(cmd, data, STATE)
        if len(result) != 8 or result[:4] != bytes([1, mode, 3 if mode else 0, 1]):
            raise RuntimeError('unexpected radio mode or incompatible profile')
        return int.from_bytes(result[6:], 'little')

    request(wire.CMD_AUTH, token, wire.CMD_AUTH_OK)
    caps = request(wire.CMD_GET_RF_CAPS, b'', wire.CMD_RF_CAPS_RESP)
    if len(caps) != 4 or not caps[0] & 0x10:
        raise RuntimeError('GFSK RX unsupported; not borrowing the radio')
    state(STATUS, b'', 0)
    before = request(wire.CMD_GET_CONFIG, b'', wire.CMD_CONFIG_RESP)
    if len(before) != 14:
        raise RuntimeError('unexpected LoRa configuration size')
    state(ENTER, struct.pack('<BBH', 1, 3, 30000) + cookie, 1)
    try:
        deadline = monotonic() + seconds
        while read(deadline) is not None:
            pass
    finally:
        drops = state(EXIT, cookie, 0)
        if request(wire.CMD_GET_CONFIG, b'', wire.CMD_CONFIG_RESP) != before:
            raise RuntimeError('LoRa configuration changed')
    return drops


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host')
    parser.add_argument('--port', type=int)
    parser.add_argument('--unowned', action='store_true', help='confirm the bench endpoint is free')
    parser.add_argument('--ask-token', action='store_true', help='read TCP token without echo')
    parser.add_argument('--seconds', type=int, choices=range(1, 16), default=12)
    parser.add_argument('--hex', action='store_true', help='also display raw packets (may identify devices)')
    args = parser.parse_args()
    if not args.host and args.port is None:
        print('Offline: no endpoint opened. GET_RF_CAPS:', wire.build_frame(wire.CMD_GET_RF_CAPS).hex())
        return
    if not (args.host and args.port and 1 <= args.port <= 65535 and args.unowned):
        parser.error('requires --host, --port and --unowned; never connect to a managed endpoint')
    token = getpass.getpass('TCP token: ').encode() if args.ask_token else b''

    def report(packet, dbm):
        print(f'GFSK RX: {len(packet)} bytes, {dbm:g} dBm', packet.hex() if args.hex else '')

    with socket.create_connection((args.host, args.port), timeout=3) as sock:
        drops = listen(sock, token, args.seconds, report)
    print(f'Modem reported LoRa restored; config matches. RX drops: {drops}. Verify LoRa reception separately.')


if __name__ == '__main__':
    main()
