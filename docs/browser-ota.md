# Browser-assisted modem updates

## Scope

Use **OTA** in the sidebar or visit `/ota` directly. Settings retains reboot
and access controls. Only `/ota` includes the local, compressed `/ota.js` and
manual upload form. It does not load live radio or GPS data. The other pages
never start update checks, and a manual upload works without JavaScript.

The browser, not the modem, contacts `openhop-dev/openhop_modem`. It checks only when requested. Normal management and local uploads work without internet. No persistent update poll, TLS client on the modem, CDN, third-party fonts or external JavaScript. The compressed update client includes js-sha256 0.11.1 (MIT, from the `js-sha256` npm package, `build/sha256.min.js`). This is needed because a browser visiting a plain HTTP LAN address need not offer Web Crypto. The bundled digest is a convenience and integrity check, **not** the authority for installation.

The feature targets ESP32 builds with HTTP OTA. The RAK4631 Ethernet UI retains Bluetooth DFU and has no ESP32 install endpoint. Serial-only targets remain serial-only. A build with no pinned key can check and download, but cannot install through the GitHub path. The existing operator-managed `/update` and ArduinoOTA paths are not modified or secured by this signature. Use a trusted administrative LAN and a strong password; neither HTTP nor this feature provides secure boot or a network security boundary.

## Release and boot contract

1. Read authenticated `/api/ota` on the modem. Use the explicit PlatformIO environment, never infer it from the label. For example `ethermesh_1w` and `ethermesh_1w_v3` share a label. The only Duo target is `ethermesh_duo`.
2. Get GitHub's latest stable release via HTTPS without credentials or a referrer. Accept only numeric `vMAJOR.MINOR.PATCH`, an uploaded exact target ZIP, an intact tag reference and a resolved commit. Read `firmware/{env}/` at that commit on `raw.githubusercontent.com`. Browser cross-origin access to release attachments is not assumed. Where a named OTA attachment exists, compare its size and available digest with the tagged app. The release ZIP name is a publication gate, not a source of executable code.
3. Validate the tagged checksum list and target's `manifest.json` or P4 `firmware.json`. Download only `firmware.bin`, check the full SHA-256, ESP application descriptor, chip, embedded image digest and size. Save under `openhop-modem-{env}-{tag}-ota.bin`. Unsigned releases and current-version copies remain download only. A newer release requires `ota.txt` in the same checksum list for installation. Never substitute a different release or hardware revision.
4. The modem authenticates the caller and verifies the signed record, exact running build family, actual revision, newer version, inactive slot capacity and the installed loader and partition-table bytes at their configured addresses. Differences, unreadable flash, incompatible P4 revisions or pending boot selection block installation. No erase occurs on preflight.
5. On confirmation the browser rechecks the selected modem, then sends one multipart POST. The modem repeats admission, streams to the inactive app slot, checks the image with ESP-IDF and hashes the flash readback before selecting it for boot. Invalid writes must leave the original slot selected. On loss of acknowledgement, only read status. Success requires a different boot and slot plus the expected target, version and ELF digest. A missing response is not a reason to retry an upload.

The signing payload is ASCII without trailing whitespace:

```text
OH1|env|tag|chip_id|min_rev|max_rev|boot_length|boot_sha256|table_length|table_sha256|app_length|app_sha256
```

`ota.txt` appends `|` and a P-256 ECDSA/SHA-256 signature over that payload (lowercase fixed-width hex `r || s`, 64 bytes total), then LF. It is bounded to 512 characters before LF. Firmware matches the release signature to the pinned public point, not a key from GitHub. The public key is not a secret. There is no network key-enrollment or automatic key rotation.

## Preparing a signed release

This is an explicit **pre-tag**, offline step, not a release action. Do not use a throwaway lab key for actual distribution. Keep the private signing key outside Git, the build tree, CI logs and the device. The helper uses Python 3.10+ with `cryptography` and an owner-managed unencrypted P-256 PEM; use a protected offline workspace with restrictive file permissions. Installers with different trust policies should use external signing over the same record format.

* Choose an owner-approved P-256 public point (SEC1 uncompressed `04` followed by X and Y in lowercase hex) in `firmware/include/ota_public.hex` **before building**. A separate lab build may override its path with `OPENHOP_OTA_PUBLIC_FILE`. Compiling the verification key into the currently installed version is necessary before the *next* signed release can be installed. Provision that first version through the existing manual path. Never manufacture trust by fetching the public key alongside an application.
* Build the correct source version, collect all canonical assets, and independently inspect and approve those artifacts. The signer checks the staged checksums, app marker, native hash and embedded public key. It does not make an unreviewed build trustworthy.
* In the reviewed asset tree before creating the version tag, run this with real paths, version and environment directories. The helper writes only the selected targets' `ota.txt` and checksum lists. Do not pass nRF52 targets. Sign again only for a newly reviewed asset set; a rebuild intentionally removes previous sidecars.

```sh
python3 firmware/tools/sign_ota.py --key "$OFFLINE_KEY" \
  --public firmware/include/ota_public.hex --tag "$TAG" \
  firmware/lilygo_t3s3 firmware/ethermesh_duo
```

* Include the reviewed signed metadata and checksums in the exact release tree. Package that tag with `package_release_assets.py`, verify ZIPs and outer checksums. The existing target ZIP is required. A separately published app-only file is optional; the browser can still download from the exact tagged commit. Do not re-tag old releases to add signatures. Existing unsigned release binaries cannot be retroactively identified by the new build marker. Keep firmware signing and release publication as separate permissions.

## Memory and verification

No new background task, firmware-sized buffer or modem-side GitHub TLS session
is needed. The ESP32 replies with a fixed Content-Length and writes directly
from the rendered page instead of first constructing another page-sized
Arduino String. The updater script is a separate flash-resident gzip resource.
The browser downloads the image and checks its digest; the modem validates
signed metadata and streams to flash. The flash readback uses a 384-byte
scratch buffer. Server handlers, HTTP parsing, cryptographic operations and
the flash writer still consume memory.

Compare `heap_free`, `heap_min` and `heap_largest` on authenticated `GET
/api/ota` before and after repeated page loads and preflight. Use identical
radio and TCP load, check addresses and active clients, and record uptime to
exclude resets. Renderer allocations on a desktop and static firmware RAM are
not a measurement of live ESP32 peak heap or stack use. The minimum includes
all activity since boot. A power-loss recovery test is a separate bench task.

From `firmware/` run `python3 tools/test_ota_view.py`,
`python3 tools/test_webui_radio_endpoints.py` and
`python3 tools/test_sign_ota.py`. Run `g++ -std=c++17 -Iinclude
tests/github_ota_test.cpp -o "$TMPDIR/ota-contract"` and execute that binary.

The signed handoff tests use a disposable lab trust root, not a release key.
They intentionally model a v1.4.2 client accepting a signed v1.5.0
`lilygo_t3s3` application. Supply an intact signed fixture directory containing
that app, loader, table, checksums, manifest and `ota.txt`, plus the matching
public key. Never use the lab key for normal firmware builds. The browser test
extracts the actual client from a separately built current application when
`--client-app` is specified. The harness needs host mbedTLS headers and library
(`OTA_TEST_CRYPTO` can override `-lmbedcrypto`), Python 3.10+, Playwright and
Chrome. It uses real firmware callbacks, simulated partitions and a loopback
HTTP server, not a physical modem.

```sh
OPENHOP_OTA_PUBLIC_FILE="$LAB_PUBLIC" python3 tools/test_github_transaction.py "$FIXTURE"
OPENHOP_OTA_PUBLIC_FILE="$LAB_PUBLIC" python3 tools/test_github_browser.py "$FIXTURE" \
  --client-app "$CURRENT_T3_APP"
```

Optional `--matrix` points at a complete tree of lab-signed release directories.
`--live` compares the real upstream unsigned v1.5.0 T3-S3 download with a
local export of that tag; use it only while that release is still latest.
These checks never post to a physical modem. For an authorized real rollout,
verify boot and controller handback, the running slot and ELF identity, and
preservation of saved settings. Keep a board-matched recovery image available;
do not assume the device will roll back automatically.
