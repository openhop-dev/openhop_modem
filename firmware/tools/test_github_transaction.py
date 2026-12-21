"""Run the real ESP route callbacks with emulated IDF flash and a lab-signed T3 app.

Requires mbedTLS headers/libraries, Python 3.10+, a signed T3 export, and its
public key. Does not talk to a device. Input signature is verified, never mocked.
"""
from pathlib import Path
import os, subprocess, sys, tempfile, shlex
from ota_assets import embed

FW = Path(__file__).resolve().parents[1]


def build(out):
    out = Path(out)
    embed(FW,'lilygo_t3s3',out)
    for header in ('Arduino','WebServer','esp_chip_info','esp_flash','esp_ota_ops','esp_random','sdkconfig'):
        (out / (header + '.h')).write_text('#include "ports.h"\n')
    exe = out / 'transaction'
    cmd=['g++','-std=c++17','-Wall','-Wextra','-Werror','-DARDUINO_ARCH_ESP32',
         '-I'+str(out),'-I'+str(FW/'tests/ota_host'),'-I'+str(FW/'include'),'-I'+str(FW/'src'),
         str(FW/'tests/ota_host/transaction.cpp'),'-o',str(exe)]
    subprocess.run(cmd+shlex.split(os.getenv('OTA_TEST_CRYPTO','-lmbedcrypto')),check=True)
    return exe

if __name__=='__main__':
    with tempfile.TemporaryDirectory() as d:
        subprocess.run([str(build(d)),sys.argv[1]],check=True)
