#!/usr/bin/env python3
"""Actual Duo setup/loop/TCP/parser/settings; unavailable hardware SDK ports only."""
from pathlib import Path
import os
import subprocess
import tempfile
from test_radio_main import compile_main_test


def main():
    with tempfile.TemporaryDirectory(prefix='radio-ports-main-', dir=os.environ.get('TMPDIR')) as directory:
        exe = compile_main_test(directory, 'tests/radio_tcp_ports_main_test.cpp')
        for mask in (3, 2, 1, 0):
            subprocess.run([str(exe), str(mask)], check=True)


if __name__ == '__main__':
    main()
