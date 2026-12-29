#!/usr/bin/env python3
"""Check the resolved production profiles, not just the native fixture flags."""
import json
import os
from pathlib import Path
import subprocess

fw = Path(__file__).resolve().parents[1]
config = json.loads(subprocess.check_output(
    [os.environ.get('PIO', 'pio'), 'project', 'config', '--json-output'], cwd=fw))
# Product policy: every current SX1262 modem provides the common packet
# transport. TX still needs a configured radio and an explicit duplex lease.
resolved = {name[4:]: dict(settings)['build_flags'] for name, settings in config
            if name.startswith('env:')}
assert resolved and {'ethermesh_duo', 'ethermesh_1w', 'rak4631_usb', 'rak4631_wismesh_eth',
                     'wio_tracker_l1_pro', 'wio_tracker_l1_pro_1w',
                     'gat562_30s_t9', 'heltec_v3', 'lilygo_t3s3'} <= resolved.keys()
expected = ['-DOPENHOP_GFSK_RX=1', '-DOPENHOP_GFSK_TX=1']
wrong = {name: active for name, flags in resolved.items()
         if (active := sorted(f for f in flags if 'OPENHOP_GFSK_' in f)) != expected}
assert not wrong, wrong
print(f'PASS GFSK RX/TX: {len(resolved)} modem environments')
