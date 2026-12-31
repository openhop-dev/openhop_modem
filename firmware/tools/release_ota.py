"""Sign only generated assets, or validate them with the pinned public key."""
import argparse
import json
import os
import re
import shutil
import sys
from pathlib import Path

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils

# Isolated Python (-I) must import helpers only from the source checkout.
sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_firmware_assets import ENV_METADATA, FIRMWARE, discover_envs, firmware_version
from package_release_assets import checksummed_files, discover_asset_dirs
from sign_ota import payload, sign, write_records

CHIPS = {"ESP32-S3": 9, "ESP32-C6": 13, "ESP32-P4": 18}


def validate_files(directory, signed):
    family = ENV_METADATA[directory.name]["chip_family"]
    if family == "NRF52":
        names = {"firmware.hex", "firmware.uf2", "firmware.zip"}
        if directory.name == "rak4631_wismesh_eth":
            names.add("firmware.ota")
    else:
        names = {"bootloader.bin", "partitions.bin", "firmware.bin", "firmware.factory.bin"}
        names.update({"boot_app0.bin", "firmware.json"} if family == "ESP32-P4" else {"manifest.json"})
        if signed:
            names.add("ota.txt")
    if directory.is_symlink() or any(p.is_symlink() or not p.is_file() for p in directory.iterdir()):
        raise ValueError(f"Unsafe asset: {directory}")
    if {p.name for p in directory.iterdir()} != names | {"SHA256SUMS.txt"}:
        raise ValueError(f"Missing or unexpected files: {directory}")
    entries = [p.name for p in checksummed_files(directory)]
    if sorted(entries) != sorted(names):
        raise ValueError(f"Invalid checksum coverage: {directory}")
    if family == "NRF52":
        return False
    app = (directory / "firmware.bin").read_bytes()
    if int.from_bytes(app[12:14], "little") != CHIPS[family]:
        raise ValueError(f"Chip mismatch: {directory}")
    if family != "ESP32-P4":  # checksummed_files already validates P4 metadata and offsets
        manifest = json.loads((directory / "manifest.json").read_bytes())
        if (manifest["version"] != firmware_version(directory.name)
                or manifest["builds"][0]["chipFamily"] != family):
            raise ValueError(f"Manifest mismatch: {directory}")
        factory = (directory / "firmware.factory.bin").read_bytes()
        for name, offset in (("bootloader.bin", 0), ("partitions.bin", 0x8000), ("firmware.bin", 0x10000)):
            if not factory.startswith((directory / name).read_bytes(), offset):
                raise ValueError(f"Factory component mismatch: {directory}/{name}")
    return True


def verify(directory, tag, public):
    message = payload(directory, tag, public).encode("ascii")
    record = (directory / "ota.txt").read_bytes()
    signature = record[len(message) + 1:]
    if (not record.startswith(message + b"|") or len(record) > 513
            or not re.fullmatch(rb"[0-9a-f]{128}\n", signature)):
        raise ValueError(f"Invalid OTA record: {directory}")
    der = utils.encode_dss_signature(int(signature[:64], 16), int(signature[64:128], 16))
    public.verify(der, message, ec.ECDSA(hashes.SHA256()))


def selected(root, selection):
    envs = json.loads(selection)
    if (not isinstance(envs, list) or not envs or len(envs) != len(set(envs))
            or not set(envs) <= set(discover_envs()) or root.is_symlink()
            or set(envs) != {p.name for p in root.iterdir()}):
        raise ValueError("Artifact does not match the build plan")
    return [root / env for env in envs]


def process(dirs, tag, public, private=None):
    if private is not None:
        if private.public_key().public_numbers() != public.public_numbers():
            raise ValueError("Signing key does not match firmware/include/ota_public.hex")
        records = [(d, sign(d, tag, private)) for d in dirs if validate_files(d, False)]
        write_records(records, tag)
    count = 0
    for d in dirs:
        if validate_files(d, True):
            verify(d, tag, public)
            count += 1
    print(f"{tag}: verified {count} OTA signatures across {len(dirs)} targets")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("sign", "stage", "release"))
    parser.add_argument("--root", type=Path)
    parser.add_argument("--tag")
    args = parser.parse_args()
    tag = firmware_version("ci").removesuffix("-ci")
    public = ec.EllipticCurvePublicKey.from_encoded_point(
        ec.SECP256R1(), bytes.fromhex((FIRMWARE / "include/ota_public.hex").read_text()))
    if args.mode == "release":
        if args.tag != tag:
            parser.error("Tag does not match FW_VERSION_BASE")
        process(discover_asset_dirs(), tag, public)
        return
    if not args.root:
        parser.error("Expected isolated asset directory")
    dirs = selected(args.root, os.environ["SELECTED_ENVS"])
    if args.mode == "sign":
        pem = os.environ.pop("OTA_SIGNING_PRIVATE_KEY", "")
        if not pem:
            parser.error("Missing environment signing key")
        process(dirs, tag, public, serialization.load_pem_private_key(pem.encode(), password=None))
        return
    process(dirs, tag, public)
    for d in dirs:
        dest = FIRMWARE / d.name
        if dest.exists():
            shutil.rmtree(dest)
        shutil.copytree(d, dest)
    process(discover_asset_dirs(), tag, public)


if __name__ == "__main__":
    main()
