#!/usr/bin/env python3
"""Compile real Duo layout/settings, replacing only unavailable Preferences I/O."""
from pathlib import Path
import os
import subprocess
import tempfile

FW = Path(__file__).resolve().parents[1]


def main():
    with tempfile.TemporaryDirectory(prefix='radio-tcp-ports-', dir=os.environ.get('TMPDIR')) as directory:
        exe = Path(directory) / 'ports'
        command = ['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                   '-Wno-missing-field-initializers', '-DARDUINO_ARCH_ESP32', '-DBOARD_ETHERMESH_DUO',
                   '-I' + str(FW / 'tools/radio_runtime_stubs'), '-I' + str(FW / 'include'),
                   str(FW / 'src/radio_settings.cpp'), str(FW / 'tests/radio_tcp_ports_test.cpp'),
                   '-o', str(exe)]
        subprocess.run(command, check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    main()
