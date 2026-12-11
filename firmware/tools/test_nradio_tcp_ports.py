#!/usr/bin/env python3
"""Real layout and checked port storage for count1..4 and independent selection capability."""
from pathlib import Path
import os
import subprocess
import tempfile
from nradio_test_support import FW, prepare_headers


def main():
    with tempfile.TemporaryDirectory(prefix='nradio-tcp-ports-', dir=os.environ.get('TMPDIR')) as directory:
        for count in (1, 2, 3, 4):
            for selectable in (False, True):
                out = Path(directory) / f'{count}-{int(selectable)}'
                out.mkdir()
                include, flags = prepare_headers(out, count, (1 << count) - 1, selectable=selectable)
                exe = out / 'test'
                subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                                '-Wno-missing-field-initializers', *flags,
                                '-I' + str(FW / 'tools/radio_runtime_stubs'), '-I' + str(include),
                                str(FW / 'src/radio_settings.cpp'), str(FW / 'tests/nradio_tcp_ports_test.cpp'),
                                '-o', str(exe)], check=True)
                subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    main()
