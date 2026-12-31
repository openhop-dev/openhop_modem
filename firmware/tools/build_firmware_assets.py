#!/usr/bin/env python3
"""Build PlatformIO firmware envs and stage flasher-ready assets.

This is intentionally repo-local and small: GitHub Actions calls it, but it
also works from a developer shell.  It discovers [env:<name>] blocks from
firmware/platformio.ini, optionally narrows the build set from git changes,
builds each selected env, then copies artifacts into firmware/<env>/.

ESP32-family envs get:
  bootloader.bin, partitions.bin, firmware.bin, firmware.factory.bin,
  manifest.json, SHA256SUMS.txt

nRF52 envs get:
  firmware.hex, firmware.zip, firmware.uf2, SHA256SUMS.txt

The rak4631_wismesh_eth env additionally gets its board-specific firmware.ota.
"""
from __future__ import annotations

import argparse
import configparser
import hashlib
import json
import os
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

from nrf52_flash_layout import validate_rak4631_board, validate_rak4631_size
from nrf52_uf2 import uf2_conversion_command
from p4_firmware import P4_PROFILES, write_p4_metadata
from package_nrf52_ota import (
    create_package_bytes,
    firmware_version_from_source,
    read_dfu_payload,
    validate_package_matches_dfu,
)

ROOT = Path(__file__).resolve().parents[2]
FIRMWARE = ROOT / "firmware"
PLATFORMIO_INI = FIRMWARE / "platformio.ini"
SELECTED_ENVS_FILE = FIRMWARE / ".selected_firmware_envs"

# Env-specific metadata used for flasher manifests and names.  Envs omitted
# here still build/copy artifacts; they just get conservative defaults.
ENV_METADATA: dict[str, dict[str, str | bool]] = {
    "heltec_v3": {
        "name": "Heltec WiFi LoRa 32 V3 openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "heltec_v4": {
        "name": "Heltec WiFi LoRa 32 V4 openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "heltec_v42": {
        "name": "Heltec WiFi LoRa 32 V4.2 openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "heltec_v43": {
        "name": "Heltec WiFi LoRa 32 V4.3 openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "heltec_v43_r8": {
        "name": "Heltec WiFi LoRa 32 V4.3 R8 openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "heltec_tracker_v2": {
        "name": "Heltec Wireless Tracker V2 openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "ikoka_stick": {
        "name": "Ikoka Stick openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "xiao_wio_sx1262": {
        "name": "Seeed XIAO Wio-SX1262 openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "photon_1w_xiao_esp32c6": {
        "name": "MeshSmith Photon-1W XIAO ESP32-C6 openHop Modem",
        "chip_family": "ESP32-C6",
        "web_manifest": True,
    },
    "rak3112_wismesh": {
        "name": "RAK3112 WisMesh openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "station_g2": {
        "name": "B&Q Consulting Station G2 openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "station_g3": {
        "name": "BQ Voyage Station G3 openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "esp32_p4_nano": {
        "name": "WaveShare ESP32-P4-Nano openHop Modem",
        "chip_family": "ESP32-P4",
        # ESP Web Tools support for P4 is still less common; artifacts are
        # staged, but a browser-flasher manifest is deliberately skipped.
        "web_manifest": False,
    },
    "ethermesh_1w": {
        "name": "MeshSmith EtherMesh-1W openHop Modem",
        "chip_family": "ESP32-P4",
        "web_manifest": False,
    },
    "esp32_p4_nano_v3": {
        "name": "WaveShare ESP32-P4-Nano v3.x openHop Modem",
        "chip_family": "ESP32-P4",
        "web_manifest": False,
    },
    "ethermesh_1w_v3": {
        "name": "MeshSmith EtherMesh-1W v3.x openHop Modem",
        "chip_family": "ESP32-P4",
        "web_manifest": False,
    },

    "ethermesh_duo": {
        "name": "MeshSmith EtherMesh-Duo openHop Modem",
        "chip_family": "ESP32-P4",
        "web_manifest": False,
    },
    "lilygo_t3s3": {
        "name": "LilyGO T-LoRa T3-S3 openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "lilygo_tbeam_s3_supreme": {
        "name": "LilyGO T-Beam-S3 Supreme openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "lilygo_tbeam_1w": {
        "name": "LilyGO T-Beam 1W openHop Modem",
        "chip_family": "ESP32-S3",
        "web_manifest": True,
    },
    "heltec_t114": {
        "name": "Heltec T114 openHop Modem",
        "chip_family": "NRF52",
        "web_manifest": False,
    },
    "wio_tracker_l1_pro": {
        "name": "Seeed Wio Tracker L1 Pro USB-only openHop Modem",
        "chip_family": "NRF52",
        "web_manifest": False,
    },
    "wio_tracker_l1_pro_1w": {
        "name": "Seeed Wio Tracker L1 Pro 1W USB-only openHop Modem",
        "chip_family": "NRF52",
        "web_manifest": False,
    },
    "xiao_nrf52_wio": {
        "name": "Seeed XIAO nRF52840 Wio-SX1262 openHop Modem",
        "chip_family": "NRF52",
        "web_manifest": False,
    },
    "rak4631_wismesh_eth": {
        "name": "RAK4631 WisMesh Ethernet openHop Modem",
        "chip_family": "NRF52",
        "web_manifest": False,
    },
    "gat562_30s_t9": {
        "name": "GAT562 30S T9 USB-only openHop Modem",
        "chip_family": "NRF52",
        "web_manifest": False,
    },
    "rak4631_usb": {
        "name": "RAK4631 USB-only openHop Modem",
        "chip_family": "NRF52",
        "web_manifest": False,
    },
    "rak3401": {
        "name": "RAK3401 1W openHop Modem",
        "chip_family": "NRF52",
        "web_manifest": False,
    },
}

# Map paired P4 boards to both SDKs, and single-range boards to one target.
WIO_L1_ENVS = ("wio_tracker_l1_pro", "wio_tracker_l1_pro_1w")
BOARD_HEADER_TO_ENV = {
    "firmware/variants/Wio_Tracker_L1/variant.h": WIO_L1_ENVS,
    "firmware/variants/Wio_Tracker_L1/variant.cpp": WIO_L1_ENVS,
    "firmware/tools/test_wio_l1_display.py": WIO_L1_ENVS,
    "firmware/include/boards/heltec_v3.h": "heltec_v3",
    "firmware/include/boards/heltec_v4.h": "heltec_v4",
    "firmware/include/boards/heltec_v42.h": "heltec_v42",
    "firmware/include/boards/heltec_v43_r8.h": "heltec_v43_r8",
    "firmware/variants/heltec_wifi_lora_32_V4_R8/pins_arduino.h": "heltec_v43_r8",
    "firmware/boards/heltec_wifi_lora_32_V4_R8.json": "heltec_v43_r8",
    "firmware/include/boards/heltec_v43.h": "heltec_v43",
    "firmware/include/boards/heltec_tracker_v2.h": "heltec_tracker_v2",
    "firmware/include/boards/ikoka_stick.h": "ikoka_stick",
    "firmware/include/boards/wio_tracker_l1_pro.h": "wio_tracker_l1_pro",
    "firmware/boards/wio_tracker_l1_pro.json": "wio_tracker_l1_pro",
    "firmware/include/boards/wio_tracker_l1_pro_1w.h": "wio_tracker_l1_pro_1w",
    "firmware/boards/wio_tracker_l1_pro_1w.json": "wio_tracker_l1_pro_1w",
    "firmware/include/boards/xiao_wio_sx1262.h": "xiao_wio_sx1262",
    "firmware/include/boards/photon_1w_xiao_esp32c6.h": "photon_1w_xiao_esp32c6",
    "firmware/include/boards/rak3112_wismesh.h": "rak3112_wismesh",
    "firmware/include/boards/station_g2.h": "station_g2",
    "firmware/include/boards/station_g3.h": "station_g3",
    "firmware/include/boards/esp32_p4_nano.h": ("esp32_p4_nano", "esp32_p4_nano_v3"),
    "firmware/include/boards/ethermesh_1w.h": ("ethermesh_1w", "ethermesh_1w_v3"),
    "firmware/include/boards/ethermesh_duo.h": "ethermesh_duo",
    "firmware/include/boards/lilygo_t3s3.h": "lilygo_t3s3",
    "firmware/include/boards/lilygo_tbeam_s3_supreme.h": "lilygo_tbeam_s3_supreme",
    "firmware/include/boards/lilygo_tbeam_1w.h": "lilygo_tbeam_1w",
    "firmware/include/boards/heltec_t114.h": "heltec_t114",
    "firmware/include/boards/xiao_nrf52_wio.h": "xiao_nrf52_wio",
    "firmware/include/boards/rak4631_wismesh_eth.h": "rak4631_wismesh_eth",
    "firmware/include/boards/gat562_30s_t9.h": "gat562_30s_t9",
    "firmware/boards/gat562_30s_t9.json": "gat562_30s_t9",
    "firmware/variants/GAT562_30S_T9/variant.cpp": "gat562_30s_t9",
    "firmware/variants/GAT562_30S_T9/variant.h": "gat562_30s_t9",
    "firmware/include/t9_pages.h": ("gat562_30s_t9", "wio_tracker_l1_pro", "wio_tracker_l1_pro_1w"),
    "firmware/include/t9_display.h": ("gat562_30s_t9", "wio_tracker_l1_pro", "wio_tracker_l1_pro_1w"),
    "firmware/tests/t9_pages_test.cpp": "gat562_30s_t9",
    "firmware/tests/gat562_t9_board_test.cpp": "gat562_30s_t9",
    "firmware/tools/test_gat562_t9.py": "gat562_30s_t9",
    "firmware/include/boards/rak4631_usb.h": "rak4631_usb",
    "firmware/include/boards/rak3401.h": "rak3401",
}

# Changes here are shared enough that building all envs is safer.
SHARED_PREFIXES = (
    ".github/workflows/",
    "firmware/src/",
    "firmware/web/",
    "firmware/tools/ota_assets.py",
    "firmware/include/",
    "firmware/variants/",
    "firmware/boards/",
)
SHARED_FILES = {
    "firmware/platformio.ini",
    "firmware/build_release.sh",
    "firmware/tools/build_firmware_assets.py",
}


def run(cmd: list[str], cwd: Path = ROOT) -> str:
    print("+ " + " ".join(cmd), flush=True)
    completed = subprocess.run(cmd, cwd=cwd, check=False, text=True,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if completed.stdout:
        print(completed.stdout, end="")
    completed.check_returncode()
    return completed.stdout


def discover_envs() -> list[str]:
    envs: list[str] = []
    for line in PLATFORMIO_INI.read_text(encoding="utf-8").splitlines():
        stripped = line.strip()
        if stripped.startswith("[env:") and stripped.endswith("]"):
            envs.append(stripped[len("[env:"):-1])
    if not envs:
        raise SystemExit(f"No [env:<name>] blocks found in {PLATFORMIO_INI}")
    return envs


def git_changed_files(base: str | None, head: str | None) -> list[str]:
    if not base or not head:
        return []
    # GitHub sets github.event.before to all zeroes for the first push of a
    # new branch.  That is not a real commit, so there is no diff range to
    # inspect; let auto mode fall back to building all envs.
    if set(base) == {"0"}:
        print("Changed-file base is the all-zero new-branch sentinel; building all envs.")
        return []
    try:
        out = run(["git", "diff", "--name-only", f"{base}...{head}"], ROOT)
    except subprocess.CalledProcessError:
        out = run(["git", "diff", "--name-only", base, head], ROOT)
    return [line.strip() for line in out.splitlines() if line.strip()]


def select_envs(requested: str, all_envs: list[str], base: str | None, head: str | None) -> list[str]:
    requested = requested.strip()
    if requested == "all":
        return all_envs
    if requested != "auto":
        requested_envs = [part.strip() for part in requested.split(",") if part.strip()]
        unknown = sorted(set(requested_envs) - set(all_envs))
        if unknown:
            raise SystemExit(f"Unknown env(s): {', '.join(unknown)}. Known: {', '.join(all_envs)}")
        return requested_envs

    changed = git_changed_files(base, head)
    if not changed:
        print("No changed-file range supplied; auto mode will build all envs.")
        return all_envs

    print("Changed files:")
    for path in changed:
        print(f"  {path}")

    selected: set[str] = set()
    for path in changed:
        if path in SHARED_FILES:
            print(f"Shared file changed ({path}); building all envs.")
            return all_envs
        if path in ("firmware/tools/p4_firmware.py", "firmware/tools/platformio_p4_metadata.py"):
            selected.update(P4_PROFILES)
            continue
        if path in BOARD_HEADER_TO_ENV:
            envs = BOARD_HEADER_TO_ENV[path]
            selected.update((envs,) if isinstance(envs, str) else envs)
            continue
        if path.startswith("firmware/include/boards/"):
            # Unknown board header: safest option is all envs.
            print(f"Unknown board header changed ({path}); building all envs.")
            return all_envs
        if path.startswith("firmware/") and not any(
            path.startswith(f"firmware/{env}/") for env in all_envs
        ):
            if any(path.startswith(prefix) for prefix in SHARED_PREFIXES):
                print(f"Shared firmware path changed ({path}); building all envs.")
                return all_envs

    if selected:
        return [env for env in all_envs if env in selected]

    print("Only docs/prebuilt artifacts changed; no firmware envs selected.")
    return []


def pio_executable(cli_value: str | None) -> str:
    if cli_value:
        return cli_value
    return os.environ.get("PIO") or shutil.which("pio") or str(Path.home() / ".platformio/penv/bin/pio")


def clean_dest(dest: Path) -> None:
    if dest.exists():
        shutil.rmtree(dest)
    dest.mkdir(parents=True, exist_ok=True)


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def write_sha256s(dest: Path, files: list[Path]) -> None:
    lines = [f"{sha256_file(path)}  {path.name}" for path in files if path.exists()]
    (dest / "SHA256SUMS.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")


def write_nrf52_uf2(hex_file: Path, dest: Path, env: str) -> Path:
    core_dir = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio"))
    framework_dir = core_dir / "packages" / "framework-arduinoadafruitnrf52"
    uf2_file = dest / "firmware.uf2"
    try:
        command = uf2_conversion_command(framework_dir, hex_file, uf2_file)
    except FileNotFoundError as exc:
        raise SystemExit(f"Unable to generate UF2 for {env}: {exc}") from exc
    run(command, FIRMWARE)
    return uf2_file


def validate_nrf52_build(env: str, artifact: Path) -> None:
    """Enforce board-specific nRF52 size/layout contracts before staging."""
    if env != "rak4631_wismesh_eth":
        return
    validate_rak4631_board(FIRMWARE / "boards/rak4631_wismesh_eth.json")
    if artifact.suffix == ".zip":
        with zipfile.ZipFile(artifact) as archive:
            try:
                size = archive.getinfo("firmware.bin").file_size
            except KeyError as exc:
                raise ValueError(f"RAK4631 DFU package lacks firmware.bin: {artifact}") from exc
        validate_rak4631_size(size, f"{artifact}:firmware.bin")
    else:
        validate_rak4631_size(artifact.stat().st_size, str(artifact))


def firmware_version(env: str) -> str:
    main_cpp = FIRMWARE / "src/main.cpp"
    base = "unknown"
    if main_cpp.exists():
        for line in main_cpp.read_text(encoding="utf-8", errors="ignore").splitlines():
            marker = "#define FW_VERSION_BASE"
            if line.strip().startswith(marker):
                parts = line.split('"')
                if len(parts) >= 2:
                    base = parts[1]
                break
    # Board fw_suffix normally matches env enough for flasher display.
    return f"{base}-{env}"


def write_esp_manifest(env: str, dest: Path) -> Path | None:
    meta = ENV_METADATA.get(env, {})
    if meta.get("web_manifest") is not True:
        return None
    chip_family = str(meta.get("chip_family", "ESP32"))
    manifest = {
        "name": str(meta.get("name", f"{env} openHop Modem")),
        "version": firmware_version(env),
        "new_install_prompt_erase": True,
        "builds": [
            {
                "chipFamily": chip_family,
                "parts": [
                    {"path": "bootloader.bin", "offset": 0},
                    {"path": "partitions.bin", "offset": 0x8000},
                    {"path": "firmware.bin", "offset": 0x10000},
                ],
            }
        ],
    }
    out = dest / "manifest.json"
    out.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return out


def ensure_esp_factory(env: str, out_dir: Path) -> Path:
    """Return PlatformIO's factory image, creating it for older platforms."""
    factory = out_dir / "firmware.factory.bin"
    if factory.exists():
        return factory

    # Recent pioarduino platforms generate this image themselves. Older
    # platforms used by several ESP32-S3/C6 envs do not, so reproduce the
    # same sparse, 0xff-padded layout without rebuilding or altering images.
    chip_family = str(ENV_METADATA.get(env, {}).get("chip_family", "ESP32"))
    bootloader_offset = {
        "ESP32": 0x1000,
        "ESP32-S2": 0x1000,
        "ESP32-P4": 0x2000,
    }.get(chip_family, 0x0000)
    core_dir = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio"))
    boot_app0 = (core_dir / "packages" / "framework-arduinoespressif32" /
                 "tools" / "partitions" / "boot_app0.bin")
    images = [
        (bootloader_offset, out_dir / "bootloader.bin"),
        (0x8000, out_dir / "partitions.bin"),
        (0xE000, boot_app0),
        (0x10000, out_dir / "firmware.bin"),
    ]
    for _, image in images:
        if not image.exists():
            raise SystemExit(f"Expected factory image component missing for {env}: {image}")

    previous_end = 0
    for offset, image in sorted(images):
        if offset < previous_end:
            raise SystemExit(f"Factory image components overlap for {env} at 0x{offset:x}")
        previous_end = offset + image.stat().st_size

    merged = bytearray(b"\xff" * previous_end)
    for offset, image in images:
        data = image.read_bytes()
        merged[offset:offset + len(data)] = data
    factory.write_bytes(merged)
    print(f"Created combined factory image for {env}: bootloader at 0x{bootloader_offset:x}")
    return factory


def collect_env(env: str, output_dir: Path | None = None) -> None:
    out_dir = FIRMWARE / ".pio/build" / env
    dest = (output_dir if output_dir is not None else FIRMWARE) / env
    clean_dest(dest)

    # nRF52 Adafruit builds produce firmware.hex + firmware.zip.
    hex_file = out_dir / "firmware.hex"
    zip_file = out_dir / "firmware.zip"
    bin_file = out_dir / "firmware.bin"
    copied: list[Path] = []

    if hex_file.exists() and not bin_file.exists():
        for source in (hex_file, zip_file):
            if not source.exists():
                raise SystemExit(f"Expected artifact missing for {env}: {source}")
        validate_nrf52_build(env, zip_file)
        for source in (hex_file, zip_file):
            target = dest / source.name
            shutil.copy2(source, target)
            copied.append(target)
        copied.append(write_nrf52_uf2(hex_file, dest, env))
        if env == "rak4631_wismesh_eth":
            ota_file = out_dir / "firmware.ota"
            version = firmware_version_from_source(
                FIRMWARE / "src/main.cpp",
                FIRMWARE / "include/boards/rak4631_wismesh_eth.h",
            )
            create_package_bytes(read_dfu_payload(zip_file), ota_file, version)
            validate_package_matches_dfu(ota_file, zip_file, version)
            ota_target = dest / ota_file.name
            shutil.copy2(ota_file, ota_target)
            copied.append(ota_target)
        write_sha256s(dest, copied)
        print(f"Staged nRF52 artifacts in {dest}")
        return

    ensure_esp_factory(env, out_dir)

    # PlatformIO's pioarduino builder creates firmware.factory.bin with the
    # chip-specific bootloader offset and boot_app0 image included; the helper
    # above supplies an identical image for older platform releases. Preserve
    # individual images for browser flashing and app-only OTA as well.
    for name in ("bootloader.bin", "partitions.bin", "firmware.bin",
                 "firmware.factory.bin"):
        source = out_dir / name
        if not source.exists():
            raise SystemExit(f"Expected artifact missing for {env}: {source}")
        target = dest / name
        shutil.copy2(source, target)
        copied.append(target)

    manifest = write_esp_manifest(env, dest)
    if manifest:
        copied.append(manifest)
    if env in P4_PROFILES:
        boot_app0 = dest / "boot_app0.bin"
        shutil.copy2(out_dir / "boot_app0.bin", boot_app0)
        copied.append(boot_app0)
        copied.append(write_p4_metadata(env, out_dir, dest))
    write_sha256s(dest, copied)
    print(f"Staged ESP artifacts in {dest}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--variant", default="auto",
                        help="auto, all, or comma-separated PlatformIO env names")
    parser.add_argument("--changed-from", default=os.environ.get("GITHUB_EVENT_BEFORE"))
    parser.add_argument("--changed-to", default=os.environ.get("GITHUB_SHA"))
    parser.add_argument("--pio", default=None, help="Path to PlatformIO executable")
    parser.add_argument("--output-dir", type=Path, default=None,
                        help="Stage <env>/ assets here instead of replacing firmware/<env>/")
    parser.add_argument("--clean", action="store_true", help="Run pio clean before building")
    parser.add_argument("--plan", action="store_true", help="Only print selected envs; do not build")
    args = parser.parse_args()

    all_envs = discover_envs()
    selected = select_envs(args.variant, all_envs, args.changed_from, args.changed_to)
    SELECTED_ENVS_FILE.write_text("\n".join(selected) + ("\n" if selected else ""), encoding="utf-8")

    print("Selected envs: " + (", ".join(selected) if selected else "<none>"))
    if args.plan or not selected:
        return 0

    pio = pio_executable(args.pio)
    for env in selected:
        if args.clean:
            run([pio, "run", "-e", env, "--target", "clean"], FIRMWARE)
        # Older Espressif platforms do not manage firmware.factory.bin, so a
        # fallback image created by an earlier run can survive an incremental
        # rebuild. Remove it first: newer platforms regenerate it during the
        # build, while collect_env() reconstructs it from fresh components for
        # older platforms.
        (FIRMWARE / ".pio/build" / env / "firmware.factory.bin").unlink(
            missing_ok=True
        )
        run([pio, "run", "-e", env], FIRMWARE)
        collect_env(env, output_dir=args.output_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
