#!/usr/bin/env python3
"""Normal board opt-in, non-target policies and actual 0x08B5 helper coverage.

Board cases compile the real header/layout tree with only the board selector
and the expected result defined. No observer, diagnostic or legacy-lab macros
are supplied. The helper projection replaces only its unavailable register I/O;
it is not physical SPI or a complete radio-initialization test.
"""
from pathlib import Path
import os
import re
import subprocess
import tempfile
import unittest

FW = Path(__file__).resolve().parents[1]
POLICY = {
    'BOARD_HELTEC_V3': False,
    'BOARD_HELTEC_V4': True,
    'BOARD_HELTEC_V42': True,
    'BOARD_HELTEC_V43': True,
    'BOARD_HELTEC_V43_R8': True,
    'BOARD_IKOKA_STICK': False,
    'BOARD_LILYGO_T3S3': False,
    'BOARD_RAK3112_WISMESH': False,
    'BOARD_ESP32_P4_NANO': False,
    'BOARD_ETHERMESH_1W': True,
    'BOARD_ETHERMESH_DUO': True,
    'BOARD_HELTEC_T114': False,
    'BOARD_HELTEC_TRACKER_V2': True,
    'BOARD_XIAO_WIO_SX1262': False,
    'BOARD_PHOTON_1W_XIAO_ESP32C6': False,
    'BOARD_XIAO_NRF52_WIO': False,
    'BOARD_RAK4631_WISMESH_ETH': True,
    'BOARD_GAT562_30S_T9': True,
    'BOARD_WIO_TRACKER_L1_PRO': False,
    'BOARD_WIO_TRACKER_L1_PRO_1W': False,
    'BOARD_RAK4631_USB': True,
    'BOARD_RAK3401': True,
    'BOARD_STATION_G2': False,
    'BOARD_LILYGO_TBEAM_S3_SUPREME': False,
    'BOARD_LILYGO_TBEAM_1W': False,
    'BOARD_STATION_G3': False,
}


class RegisterPatchTests(unittest.TestCase):
    def execute(self, command):
        result = subprocess.run(command, text=True, capture_output=True)
        self.assertEqual(result.returncode, 0,
                         ' '.join(map(str, command)) + '\n' + result.stdout + result.stderr)
        return result.stdout

    def board_case(self, macro):
        with tempfile.TemporaryDirectory(prefix='ethermesh-register-board-',
                                         dir=os.environ.get('TMPDIR')) as directory:
            exe = Path(directory) / 'board'
            self.execute(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                          '-Wno-missing-field-initializers', '-D' + macro,
                          '-DEXPECTED_REGISTER_PATCH=' + str(int(POLICY[macro])),
                          '-I' + str(FW / 'include'),
                          str(FW / 'tests/ethermesh_1w_register_patch_test.cpp'),
                          '-o', str(exe)])
            print(self.execute([str(exe)]).strip(), flush=True)

    def test_normal_ethermesh_1w_enables_patch(self):
        self.board_case('BOARD_ETHERMESH_1W')

    def test_non_target_board_policies_unchanged(self):
        for macro in POLICY:
            if macro != 'BOARD_ETHERMESH_1W':
                with self.subTest(board=macro):
                    self.board_case(macro)

    def test_all_board_selections_covered(self):
        selections = re.findall(r'^#(?:if|elif) defined\((BOARD_\w+)\)',
                                (FW / 'include/board_config.h').read_text(), re.M)
        self.assertEqual(set(selections), set(POLICY))
        self.assertEqual(len(selections), len(POLICY))

    def test_existing_helper_preserves_bits_and_error_returns(self):
        source = (FW / 'src/radio_hardware.cpp').read_text()
        functions = re.findall(
            r'^int16_t OpenHopSX1262::applyRegisterPatch08B5\(\)\s*\{.*?^\}',
            source, re.M | re.S)
        self.assertEqual(len(functions), 1, 'Actual register helper moved or changed shape')
        projection = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
constexpr int16_t RADIOLIB_ERR_NONE = 0;
struct OpenHopSX1262 {
    uint8_t value = 0, written = 0;
    int16_t readStatus = 0, writeStatus = 0;
    int reads = 0, writes = 0;
    int16_t readRegister(uint16_t address, uint8_t* output, size_t length) {
        assert(address == 0x08B5 && length == 1);
        ++reads; *output = value; return readStatus;
    }
    int16_t writeRegister(uint16_t address, const uint8_t* input, size_t length) {
        assert(address == 0x08B5 && length == 1 && reads == 1);
        ++writes; written = *input; return writeStatus;
    }
    int16_t applyRegisterPatch08B5();
};
''' + functions[0] + r'''
int main() {
    for (unsigned raw = 0; raw < 256; ++raw) {
        OpenHopSX1262 chip; chip.value = raw;
        assert(chip.applyRegisterPatch08B5() == 0);
        assert(chip.reads == 1 && chip.writes == 1);
        assert(chip.written == (raw | 0x01));
    }
    for (int16_t error : {int16_t(-1), int16_t(-123), int16_t(-32768)}) {
        OpenHopSX1262 failedRead; failedRead.readStatus = error;
        assert(failedRead.applyRegisterPatch08B5() == error);
        assert(failedRead.reads == 1 && failedRead.writes == 0);
        OpenHopSX1262 failedWrite; failedWrite.value = 0xa4;
        failedWrite.writeStatus = error;
        assert(failedWrite.applyRegisterPatch08B5() == error);
        assert(failedWrite.reads == 1 && failedWrite.writes == 1);
        assert(failedWrite.written == 0xa5);
    }
    std::puts("PASS actual helper: all 256 register values and read/write error returns");
}
'''
        projection = '#include <initializer_list>\n' + projection
        with tempfile.TemporaryDirectory(prefix='ethermesh-register-helper-',
                                         dir=os.environ.get('TMPDIR')) as directory:
            source_file = Path(directory) / 'helper.cpp'
            source_file.write_text(projection)
            exe = Path(directory) / 'helper'
            self.execute(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                          str(source_file), '-o', str(exe)])
            print(self.execute([str(exe)]).strip(), flush=True)


if __name__ == '__main__':
    unittest.main(verbosity=2)
