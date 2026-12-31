#!/usr/bin/env python3
"""Release helper for offline and protected CI signing. Sign checked, staged applications before tagging."""
import argparse
import hashlib
import re
import struct
from pathlib import Path
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils
from p4_firmware import P4_PROFILES
from package_release_assets import checksummed_files


def sha(data):
    return hashlib.sha256(data).hexdigest()


def payload(directory, tag, public):
    if not isinstance(public, ec.EllipticCurvePublicKey) or not isinstance(public.curve, ec.SECP256R1):
        raise ValueError('Expected a P-256 public key')
    env = directory.name
    if not re.fullmatch(r'v(?:0|[1-9][0-9]{0,7})(?:\.(?:0|[1-9][0-9]{0,7})){2}', tag) or not re.fullmatch('[a-z0-9_]+', env):
        raise ValueError('Invalid environment or release')
    boot, table, app = [(directory / f).read_bytes() for f in ('bootloader.bin','partitions.bin','firmware.bin')]
    marker = f'openhop-app:{env}:{tag}\0'.encode()
    if (len(app) < 256 or app[0] != 0xe9 or app[32:36] != bytes.fromhex('3254cdab') or marker not in app
            or app[23] != 1 or hashlib.sha256(app[:-32]).digest() != app[-32:]):
        raise ValueError('App header, embedded environment/version or native digest mismatch')
    point = public.public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
    if point.hex().encode() not in app[:-32]:
        raise ValueError('The signed upgrade would remove or change its pinned verification key')
    chip, lo, hi = struct.unpack_from('<HxHH',app,12)
    if env in P4_PROFILES:
        p = P4_PROFILES[env]
        lo, hi = p['min_revision'], p['max_revision']
        if chip != 18:
            raise ValueError('Not a P4 application')
    elif chip not in (9,13):
        raise ValueError('Unknown chip/target')
    parts = ['OH1', env, tag, str(chip), str(lo), str(hi)]
    for data in (boot, table, app):
        parts.extend((str(len(data)), sha(data)))
    return '|'.join(parts)


def sign(directory, tag, private):
    msg = payload(directory, tag, private.public_key())
    r,s = utils.decode_dss_signature(private.sign(msg.encode(), ec.ECDSA(hashes.SHA256())))
    return f'{msg}|{r:064x}{s:064x}'


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--key', required=True, type=Path, help='Offline private P-256 PEM outside the repository')
    p.add_argument('--public', required=True, type=Path, help='Pinned SEC1 uncompressed hex file')
    p.add_argument('--tag', required=True)
    p.add_argument('directories', type=Path, nargs='+')
    args = p.parse_args()
    if args.key.resolve().is_relative_to(Path(__file__).resolve().parents[2]):
        p.error('Keep signing key outside checkout')
    private = serialization.load_pem_private_key(args.key.read_bytes(), password=None)
    pub = private.public_key().public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint).hex()
    if pub != args.public.read_text().strip():
        p.error('Key does not match pinned public key')
    records = []
    for directory in args.directories:
        listed = {f.name for f in checksummed_files(directory)}
        if not {'firmware.bin','bootloader.bin','partitions.bin'} <= listed:
            p.error(f'Unchecked files or unsupported target: {directory.name}')
        line = sign(directory,args.tag,private)
        records.append((directory,line))
    write_records(records, args.tag)


def write_records(records, tag):
    for directory, record in records:
        line = record + '\n'
        sums = directory / 'SHA256SUMS.txt'
        other = [s for s in sums.read_text().splitlines() if s.split() and s.split()[-1].lstrip('*') != 'ota.txt']
        (directory / 'ota.txt').write_text(line,encoding='ascii',newline='\n')
        sums.write_text('\n'.join(other+[sha(line.encode())+'  ota.txt'])+'\n',newline='\n')
        checksummed_files(directory)
        print('Signed',directory.name,tag)


if __name__ == '__main__':
    main()
