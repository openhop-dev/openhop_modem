#!/usr/bin/env python3
"""Offline T9 hardware, control and production selection contracts."""
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
from unittest.mock import patch

import build_firmware_assets as builder
import package_release_assets as release

FW = Path(__file__).resolve().parents[1]
ENV = "gat562_30s_t9"


def main():
    with tempfile.TemporaryDirectory() as tmp:
        for case in ("gat562_t9_board_test", "t9_pages_test"):
            exe = Path(tmp) / case
            subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            "-Wno-missing-field-initializers", "-DBOARD_GAT562_30S_T9",
                            "-I", FW / "include", FW / "tests" / (case + ".cpp"),
                            "-o", exe], check=True)
            subprocess.run([exe], check=True)
            print("PASS", case)
        # A valid checksum for just one file must not admit a partial release.
        partial = Path(tmp) / ENV
        partial.mkdir()
        payload = b":00000001FF\n"  # Intel HEX EOF only
        (partial / "firmware.hex").write_bytes(payload)
        (partial / "SHA256SUMS.txt").write_text(hashlib.sha256(payload).hexdigest() + "  firmware.hex\n")
        try:
            release.checksummed_files(partial)
        except SystemExit as error:
            assert "incomplete T9 bundle" in str(error), error
        else:
            raise AssertionError("incomplete T9 bundle was accepted")
    build = json.loads((FW / "boards" / (ENV + ".json")).read_text())["build"]
    assert build["variant"] == ENV.upper() and build["mcu"] == "nrf52840"
    assert build["softdevice"]["sd_fwid"] == "0x00B6"
    assert build["arduino"]["ldscript"] == "nrf52840_s140_v6.ld"
    targets = builder.discover_envs()
    assert targets.count(ENV) == 1 and release.discover_platformio_envs().count(ENV) == 1
    assert builder.select_envs(ENV, targets, None, None) == [ENV]
    for path in (f"include/boards/{ENV}.h", f"boards/{ENV}.json", "include/t9_pages.h",
                 "include/t9_display.h", "variants/GAT562_30S_T9/variant.cpp",
                 "variants/GAT562_30S_T9/variant.h", "tests/t9_pages_test.cpp",
                 "tests/gat562_t9_board_test.cpp", "tools/test_gat562_t9.py"):
        assert (FW / path).is_file()
        with patch.object(builder, "git_changed_files", return_value=["firmware/" + path]):
            expected = {ENV}
            if path in ("include/t9_pages.h", "include/t9_display.h"):
                expected.update(("wio_tracker_l1_pro", "wio_tracker_l1_pro_1w"))
            assert set(builder.select_envs("auto", targets, None, None)) == expected, path
    print("PASS T9 board, automatic selection and release discovery")


if __name__ == "__main__":
    main()
