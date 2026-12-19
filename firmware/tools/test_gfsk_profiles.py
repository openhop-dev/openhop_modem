#!/usr/bin/env python3
"""Check the resolved production profiles, not just the native fixture flags."""
import json
import os
from pathlib import Path
import subprocess

fw = Path(__file__).resolve().parents[1]
config = json.loads(subprocess.check_output(
    [os.environ.get('PIO', 'pio'), 'project', 'config', '--json-output'], cwd=fw))
profiles = {'env:ethermesh_1w', 'env:ethermesh_1w_v3'}
assert profiles.issubset(dict(config))
for name, settings in config:
    if not name.startswith('env:'):
        continue
    flags = dict(settings)['build_flags']
    active = [f for f in flags if 'GFSK' in f]
    if name in profiles:
        assert '-DBOARD_ETHERMESH_1W' in flags
        assert sorted(active) == ['-DOPENHOP_GFSK_RX=1', '-DOPENHOP_GFSK_TX=1'], (name, active)
    else:
        assert not active, (name, active)
print('PASS GFSK release profile isolation')
