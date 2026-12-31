"""Build gzip and target identity once, never load a complete script in modem RAM."""
import gzip
import os
from pathlib import Path
import re


def embed(project, target, dest):
    if not re.fullmatch(r'[a-z0-9_]+',target):
        raise ValueError('Unexpected environment name')
    dest.mkdir(exist_ok=True, parents=True)
    web = project / 'web'
    key = Path(os.environ.get('OPENHOP_OTA_PUBLIC_FILE', project / 'include/ota_public.hex'))
    pub = key.read_text().strip() if key.exists() else ''
    if pub and not re.fullmatch('04[0-9a-f]{128}',pub):
        raise ValueError('Expected an uncompressed SEC1 P-256 public point in lowercase hex')
    if 'OPENHOP_OTA_PUBLIC_FILE' in os.environ and not pub:
        raise ValueError('Requested public key is missing')
    raw = b'/*\n' + (web/'sha256.LICENSE.txt').read_bytes() + b'\n*/\n' + (web/'sha256.min.js').read_bytes() + b'\n;\n' + (web/'ota.js').read_bytes()
    data = gzip.compress(raw,9,mtime=0)
    if len(data)>16384:
        raise ValueError('Compressed update client exceeds 16 KiB')
    print('GitHub OTA:',target,len(data),'bytes gzip;', 'public key pinned' if pub else 'unsigned: download only')
    files = {'ota_identity.h': f'#pragma once\n#define OPENHOP_ENV "{target}"\n#define OPENHOP_OTA_KEY "{pub}"\n',
             'ota_script.h': '#pragma once\nstatic const unsigned char otaScript[] = {\n' +
             '\n'.join(','.join(map(str,data[i:i+32]))+',' for i in range(0,len(data),32)) + '\n};\n'}
    for name, content in files.items():
        path = dest / name
        if not path.exists() or path.read_text()!=content:
            path.write_text(content)
    return data


try:
    Import('env')  # PlatformIO/SCons
except NameError:
    pass
else:
    if env.subst('$PIOPLATFORM') != 'nordicnrf52':
        target = env['PIOENV']
        dest = Path(env.subst('$PROJECT_DIR')) / '.pio' / 'ota' / target
        embed(Path(env.subst('$PROJECT_DIR')), target, dest)
        env.Append(CPPPATH=[str(dest)])
