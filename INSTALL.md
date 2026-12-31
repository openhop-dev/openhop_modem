# Installation — step by step

All commands assume you are in the `openhop_modem` repository root.

## 1. Flash the firmware

The same source tree builds one firmware target per board; pick the env that matches
your board:

| Board | PlatformIO env | mDNS name | Network |
|---|---|---|---|
| Heltec WiFi LoRa 32 V3 | `heltec_v3` | `heltec-<mac3>.local` | Wi-Fi |
| Heltec WiFi LoRa 32 V4 | `heltec_v4` | `heltec-v4-<mac3>.local` | Wi-Fi |
| Heltec WiFi LoRa 32 V4.2 | `heltec_v42` | `heltec-v42-<mac3>.local` | Wi-Fi |
| Heltec WiFi LoRa 32 V4.3 | `heltec_v43` | `heltec-v43-<mac3>.local` | Wi-Fi |
| Heltec WiFi LoRa 32 V4.3 R8 | `heltec_v43_r8` | `heltec-v43-r8-<mac3>.local` | Wi-Fi |
| Heltec Wireless Tracker V2 | `heltec_tracker_v2` | `tracker-v2-<mac3>.local` | Wi-Fi |
| Ikoka Stick (XIAO ESP32-S3 + E22P868M30S) | `ikoka_stick` | `ikoka-<mac3>.local` | Wi-Fi |
| Seeed XIAO Wio-SX1262 | `xiao_wio_sx1262` | `xiao-wio-<mac3>.local` | Wi-Fi |
| MeshSmith Photon-1W ESP32-C6 | `photon_1w_xiao_esp32c6` | `photon-c6-<mac3>.local` | Wi-Fi |
| LilyGO T-LoRa T3-S3 v1.2/v1.3 | `lilygo_t3s3` | `lilygo-t3s3-<mac3>.local` | Wi-Fi |
| LilyGO T-Beam-S3 Supreme | `lilygo_tbeam_s3_supreme` | `lilygo-tbeam-s3-supreme-<mac3>.local` | Wi-Fi |
| LilyGO T-Beam 1W | `lilygo_tbeam_1w` | `lilygo-tbeam-1w-<mac3>.local` | Wi-Fi |
| RAK3112 WisMesh | `rak3112_wismesh` | `rak3112-<mac3>.local` | Wi-Fi |
| B&Q Consulting Station G2 | `station_g2` | `station-g2-<mac3>.local` | Wi-Fi |
| BQ Voyage Station G3 | `station_g3` | `station-g3-<mac3>.local` | Wi-Fi |
| WaveShare ESP32-P4-Nano (+ off-board E22) | `esp32_p4_nano` (v0.1–v1.99), `esp32_p4_nano_v3` (v3.1–v3.99) | `p4nano-<mac3>.local` | **Ethernet or Wi-Fi** (runtime auto-select; cable plugged → ETH, no link → WiFi fallback. Both at once is unstable with radio active — see [P4 carrier notes](docs/hardware.md#porting-to-another-esp32-p4-board)) |
| MeshSmith EtherMesh-1W | `ethermesh_1w` (v0.1–v1.99), `ethermesh_1w_v3` (v3.1–v3.99) | `ethermesh-1w-<mac3>.local` | **Ethernet** |
| MeshSmith EtherMesh-Duo | `ethermesh_duo` (P4 v3.1–v3.99) | `ethermesh-duo-<mac3>.local` | **Ethernet**, default RF1 TCP5055 / RF2 TCP5056 |
| Heltec T114 | `heltec_t114` | n/a | none — USB-CDC + UART only |
| Seeed Wio Tracker L1 Pro | `wio_tracker_l1_pro` | n/a | none — USB-CDC only |
| Seeed Wio Tracker L1 Pro 1W | `wio_tracker_l1_pro_1w` | n/a | none — USB-CDC only |
| GAT562 30S T9 | `gat562_30s_t9` | n/a | none — USB-CDC only |
| RAK4631 USB | `rak4631_usb` | n/a | none — USB-CDC only |
| RAK4631 WisMesh Ethernet Gateway | `rak4631_wismesh_eth` | n/a (use DHCP lease/IP) | **Ethernet** (W5100S, TCP 5055 + WebUI/API 80) — no mDNS; WebUI OTA disabled; Bluetooth DFU OTA supported |
| Seeed XIAO nRF52840 + Wio-SX1262 | `xiao_nrf52_wio` | n/a | none — USB-CDC only |
| RAKwireless RAK3401 (RAK13302 1 W front end) | `rak3401` | n/a | none — USB-CDC only |

The P4 board environments and the `station_g2`, `station_g3`, and
`photon_1w_xiao_esp32c6` environments use the
[pioarduino fork](https://github.com/pioarduino/platform-espressif32)
(pinned in `platformio.ini`) for the Arduino-ESP32 3.x / ESP-IDF 5.x
toolchain; first build will fetch the platform package once.

**P4 silicon selection:** identify the chip revision before flashing. The existing
P4 targets retain their pre-v3 SDK (compiled revision range 1–199). Their `_v3`
siblings use Arduino 3.3.11 / IDF 5.5.5 and matching production bootloaders
(compiled range 301–399); literal v3.0 is not supported by these stock SDKs.
Do not reuse a legacy bundle or app-only update across silicon families. See
[P4 silicon profiles](docs/p4-silicon.md) for exact settings, metadata, manual
recovery, scoped hardware acceptance and the separate flasher handoff. Adding these source
environments does not make them available in an existing published release.

### Multi-radio carriers

The same runtime serves existing single-radio boards and declared multi-radio
carriers. Single-radio builds instantiate one owner; radio count does not select
the MCU, board pins, RF frontend or P4 silicon family. EtherMesh-1W still needs
its P4 image and Heltec V4.2 its own ESP32-S3 image.

Duo starts with only RF1 enabled; an RF1-only assembly is normal.
Enable a fitted optional RF2 through Settings → Radios → Save & Reboot. This
does not cut module power. Configure separate host modem entries using the same
IP and each slot's TCP port; USB/UART remains primary-radio-only. Other ESP32
carriers can declare three or four radios without duplicating command handlers,
but require their own verified wiring, power and RF-isolation policy.

New source profiles do not imply published binaries or browser-flasher support.
Match exact board and P4 silicon before installation. See
[multi-radio architecture and qualification boundaries](docs/multi-radio.md).

### 1a. Browser flasher (recommended)

Use the openHop browser flasher for supported modem boards:

<https://flasher.openhop.dev/>

Pick your board, connect it over USB, and flash from the browser. For a local
RAK4631 build, choose **Custom Firmware** and select
`firmware/rak4631_wismesh_eth/firmware.zip`. Stop anything using the serial
port, click **Enter DFU mode**, and select the application port. Then click
**Flash** and select the newly appearing `WisBlock RAK4631` bootloader port. If
the DFU button does nothing, quickly press RESET twice; do not hold it. Use the
manual esptool, PlatformIO, or nRF52 DFU flows below for recovery or targets not
published in the flasher.

### 1b. Prebuilt firmware binaries (no PlatformIO)

ESP32-family `firmware/<env>/` subdirectories ship a combined factory image
for first installs and the individual build images used by browser flashing
and app-only updates:

| Path                                  | Flash use |
|---------------------------------------|-----------|
| `firmware/<env>/firmware.factory.bin` | Complete first install/recovery image at `0x0` |
| `firmware/<env>/bootloader.bin`       | Bootloader component; offset is chip-specific |
| `firmware/<env>/partitions.bin`       | Partition-table component |
| `firmware/<env>/firmware.bin`         | App-only USB/OTA update at `0x10000` |

The factory image includes the bootloader, partition table, OTA initialization
data, and application at the offsets selected by the target's PlatformIO
toolchain. In particular, ESP32-P4 bootloaders start at `0x2000`, so do not use
a generic hand-written multi-image command for a fresh P4 install.

`<env>` is one of: `heltec_v3`, `heltec_v4`, `heltec_v42`, `heltec_v43`, `heltec_v43_r8`,
`heltec_tracker_v2`, `ikoka_stick`, `xiao_wio_sx1262`, `photon_1w_xiao_esp32c6`,
`lilygo_t3s3`, `lilygo_tbeam_s3_supreme`, `lilygo_tbeam_1w`, `rak3112_wismesh`, `esp32_p4_nano`,
`ethermesh_1w`, `ethermesh_duo`, `station_g2`, or `station_g3`.

P4 v3.1–v3.99 builds use `esp32_p4_nano_v3`, `ethermesh_1w_v3`, and
`ethermesh_duo`. All P4 bundles add checksummed `firmware.json` compatibility
metadata and `boot_app0.bin`; match both board and silicon revision before
writing. Use esptool 5.3.0 or newer for v3.2 hardware. The complete factory image
can overwrite configuration/NVS; an app-only update cannot replace an
incompatible bootloader or partition table.

nRF52 targets ship `firmware.hex`, `firmware.zip`, `firmware.uf2`, and
`SHA256SUMS.txt` in `firmware/<env>/` after the firmware asset workflow runs.
The RAK target also includes `firmware.ota` for the currently disabled staged
Ethernet OTA design; use `firmware.zip`, not `firmware.ota`, with the browser
flasher.
Use the ZIP with Adafruit nRF52 DFU, or double-click reset and use the board
bootloader flow; there are no ESP32-style bootloader/partition offsets for
these targets.

`<env>` for nRF52 is one of: `heltec_t114`, `xiao_nrf52_wio`,
`wio_tracker_l1_pro`, `wio_tracker_l1_pro_1w`, `gat562_30s_t9`, `rak4631_usb`, `rak4631_wismesh_eth`, or `rak3401`.

#### Seeed Wio Tracker L1 Pro and Pro 1W

**Never install the standard Pro image on the 1W.** Verify the hardware label,
not just the USB ID. Use `wio_tracker_l1_pro` for the standard Pro and
`wio_tracker_l1_pro_1w` for the external-PA version. Both require a compatible
UF2 bootloader with S140 7.3.0 (FWID `0x0123`, application at `0x27000`).
Check the bootloader information first; an application UF2 does not install
or upgrade the SoftDevice.

From `firmware/`, build with `pio run -e <env>`. With the correct antenna or
load attached, enter the bootloader by double-reset and copy only the matching
`.pio/build/<env>/firmware.uf2` to the boot volume. Reconnect over native USB
CDC and check `GET_VERSION` before configuring a legal band and power. The
OLED shows the openHop splash, then radio state, seconds since the last valid
USB command (not DTR), packet counts and last RSSI/SNR. Tap joystick center
for frequency, SF, bandwidth, coding rate, chip drive, sync and preamble.
Tap again for screen-off confirmation; hold center for one second to confirm,
tap to cancel or press center to wake. This never puts the radio to sleep.
GPS is not available over USB. See the [RF limits](docs/hardware.md#seeed-wio-tracker-l1-pro-and-pro-1w).

#### GAT562 30S T9

Select `gat562_30s_t9`. From a release, extract the outer device ZIP once.
Use the **inner `firmware.zip`** intact for serial DFU. For source builds,
run `python3 firmware/tools/build_firmware_assets.py --variant gat562_30s_t9`
from the repository root. The application targets S140 6.1.1 (FWID `0x00B6`);
do not replace the bootloader or SoftDevice.

1. Close any application using the serial port. Confirm the T9 by product
   and USB path, not just VID:PID (other boards share these IDs).
2. From factory Meshtastic (`239a:8029`), open the serial port at 1200 baud
   and close it with DTR dropped. The tested unit returned as `239a:002a`
   (serial only). From openHop, `CMD_ENTER_BOOTLOADER` (`0x74`) instead
   returned as `239a:0029` with serial and the `GAT562-BOOT` volume.
3. Re-select the bootloader port. For either mode, use the following from
   the extracted directory, substituting the current port:

   ```sh
   adafruit-nrfutil dfu serial -pkg firmware.zip -p /dev/ttyACM0 -b 115200
   ```

4. Reconnect to `GAT562-T9-openHop` (`239a:8029`). Check `GET_VERSION`,
   `PING` and `GET_CONFIG`. Have the host reapply the intended channel after
   reset; the shared boot default is 869.618 MHz. Check the region and power
   before transmitting. The 22 dBm setting is **chip drive**, not PA output.

Both serial paths were tested on Linux. A generated UF2 does not establish
browser or drag-and-drop compatibility. See [display controls and battery
readings](docs/hardware.md#gat562-30s-t9).

#### Other nRF52 build notes

A direct `pio run -e xiao_nrf52_wio` source build also creates
`.pio/build/xiao_nrf52_wio/firmware.uf2` for drag-and-drop flashing.

```bash
pip install esptool

# Full flash (fresh board, first install) — replace the ENV/CHIP pair
# with the row that matches your board:
ENV=heltec_v3      ; CHIP=esp32s3   # also for heltec_v4 / heltec_v42 / heltec_v43 / heltec_v43_r8 / heltec_tracker_v2 / ikoka_stick / xiao_wio_sx1262 / lilygo_t3s3 / lilygo_tbeam_s3_supreme / lilygo_tbeam_1w / rak3112_wismesh / station_g2 / station_g3
# ENV=photon_1w_xiao_esp32c6 ; CHIP=esp32c6
# ENV=esp32_p4_nano ; CHIP=esp32p4  # also for ethermesh_1w

esptool.py --chip $CHIP --port /dev/ttyUSB0 --baud 921600 write_flash \
    0x0 firmware/$ENV/firmware.factory.bin

# App-only update (board that already has a matching bootloader):
esptool.py --chip $CHIP --port /dev/ttyUSB0 --baud 921600 write_flash \
    0x10000 firmware/$ENV/firmware.bin
```

> **ESP32-P4-Nano flash port:** the WaveShare board exposes the chip's
> native USB-Serial-JTAG on one of its USB-C ports (`/dev/cu.usbmodem*`
> on macOS, `/dev/ttyACM*` on Linux); use that one for esptool. The
> other USB-C port (CH343P → UART0) shows up as
> `/dev/cu.wchusbserial*` / `/dev/ttyUSB*` and is for `Serial.printf`
> debug only — not for flashing. If esptool can't auto-enter download
> mode, hold **BOOT (Key1)**, briefly press **RESET (Key2)**, release
> RESET, release BOOT, then re-run.

> **EtherMesh-1W flash port:** the ESP32-P4-ETH board uses its CH343P USB-UART
> bridge for flashing/debug. Use the `/dev/ttyUSB*` / `/dev/cu.wchusbserial*`
> port and `CHIP=esp32p4`.

> **Station G3 power and download mode:** install the LoRa antenna before
> powering the motherboard. The BQESP32V1M daughterboard's USB-C socket carries
> data but does not power the board, so keep the Station G3 motherboard powered
> from its 15 V USB-C PD input or a suitable 9–19 V DC supply while the MCU
> daughterboard is connected to the computer. To force download mode, hold the
> firmware-download button, press and release reset, wait about five seconds,
> then release the firmware-download button. Press reset once after flashing if
> the application does not restart automatically.

> **Station G3 RF jumpers:** this firmware defaults PA PL1 to LOW (the lower PA
> level); the Station G3-only RF Front-End panel can persistently select the
> higher GPIO9 mode. It dynamically drives LNA P LOW for receive / HIGH for
> transmit. Remove the PA PL1 and LNA P jumpers for those GPIO9/GPIO10 controls
> to take effect.
> PA PL2 remains a physical jumper. Always select a legal SX1262 drive level for
> the configured PA mode; the firmware conservatively clamps chip drive to
> 19 dBm, but the external PA produces substantially higher antenna power.

On macOS the port is usually `/dev/cu.usbmodem*` for the Ikoka (native
USB-CDC) or `/dev/cu.usbserial-*` for the Heltec (CP2102). If the board
doesn't enter flash mode automatically, hold **BOOT** while plugging in
USB and release it once `esptool.py` starts. After flashing press
**RST** or replug USB.

### 1c. Build and flash with PlatformIO

```bash
cd firmware
pio run -e <env> -t upload          # USB cable
./build_release.sh                  # refresh every prebuilt at once
```

The LilyGO T-Beam 1W external PA is driven with a maximum 22 dBm SX1262
command level; 1 W refers to antenna-side output after the PA, not a value to
pass to `setOutputPower`. Its 3.9-6 V USB-C input is marginal for sustained
high-power transmission. A 7.4 V pack rated for at least 2 A discharge is
recommended. The board fan is thermistor-controlled: it starts ON, turns ON at
45 C or above, turns OFF below 40 C, and holds state in the 40-45 C band. The
reported battery value is calibrated voltage only, with no state-of-charge
percentage. Actual RF output, thermal behavior, voltage accuracy, and packet
loss still require hardware validation.

XIAO ESP32-S3 (Ikoka) sometimes needs a manual bootloader entry —
double-tap RESET, or hold BOOT while plugging USB. ESP32-P4-Nano
download mode: hold **BOOT (Key1)**, briefly press **RESET (Key2)**,
release RESET, release BOOT.

### 1d. OTA updates after the first flash

**Only ESP32-family targets with the OTA/HTTP stack** support WebUI firmware
upload. Most nRF52 targets (`heltec_t114`, `xiao_nrf52_wio`, `wio_tracker_l1_pro`,
`wio_tracker_l1_pro_1w`, `gat562_30s_t9`, `rak4631_usb`, and
`rak3401`)
use USB with `pio run -e <env> -t upload` (Adafruit nRF52 DFU). The RAK4631
WisMesh Ethernet Gateway is the exception: it supports OTA updates through its
working Bluetooth DFU flow. WebUI `/update` remains absent because safe staged
activation and recovery would require a custom openHop Modem bootloader, which
is not currently planned. Its generated `firmware.ota` is therefore
packaging/staging groundwork only. Use the generated `firmware.zip` for
Bluetooth DFU OTA; USB DFU remains available as a recovery path.

For ESP32 modems, open **OTA** in the left menu (`/ota`). **Check for updates**
asks your browser to look up the latest stable GitHub release for the exact
board and silicon profile. It does not install anything. Download and verify a
matching application to save it locally. **Install & restart** is available
only for a newer signed update approved by the modem. Without a release key,
GitHub checks and verified downloads still work, but direct installation is
unavailable. An older release is never offered as an upgrade.

**Local firmware upload** works without Internet access. Use a trusted app-only
`firmware.bin` built for this exact board, never a factory, ZIP or bootloader
image. Manual upload is independent of GitHub signature verification. Keep
power connected and expect the modem's clients to disconnect during restart.
See [browser OTA](docs/browser-ota.md) for prerequisites and verification.

Once the board is on the LAN (Wi-Fi STA or Ethernet — ESP32 only) and
visible via mDNS:

```bash
cd firmware
pio run -e <env> -t upload --upload-port <env-stem>-<mac3>.local
# or HTTP directly:
curl -u admin:openhop -F firmware=@.pio/build/<env>/firmware.bin \
     http://<env-stem>-<mac3>.local/update
```

Hostname stems are listed in §1 (e.g. `heltec`, `heltec-v4`, `heltec-v42`,
`heltec-v43`, `tracker-v2`, `ikoka`, `xiao-wio`, `photon-c6`, `lilygo-t3s3`,
`lilygo-tbeam-s3-supreme`, `rak3112`, `station-g2`, `p4nano`). The board
reboots after upload.
The HTTP OTA page uses Basic Auth with username `admin` and default
password `openhop`; change it under **Settings → Access → HTTP Password** after first network boot.
Rollback is **not** automatic on a broken image — keep the USB cable
as a recovery fallback.

**Ethernet-only modem upgrades to v1.6.0:** check the TCP token on the controlling
host before updating. If the modem has a saved token, Ethernet now requires
it even when Wi-Fi is absent. The HTTP password is separate. After reboot,
confirm the controller reconnects, the intended radio shows LoRa at the
expected frequency and new packets arrive. GFSK transfers to a remote target
require a [compatible host and a duplex session](docs/protocol.md#gfsk-packet-sessions);
they do not use the local modem's HTTP upload form.

For the RAK4631, find the assigned address in the DHCP lease table and open
`http://<rak-ip>/`. The initial HTTP credentials are `admin` / `openhop`.
Change the HTTP password and openHop TCP token from the page. Hostname,
DHCP/static networking, TCP port/token, and optional compile-gated GPS settings
are stored atomically; the page states when reboot is required. Port 80 is
reserved for management. The RAK-only **Bluetooth DFU** action closes the HTTP
response and Ethernet socket before handing off to the installed Nordic BLE DFU
bootloader. Then use a Nordic-compatible DFU app to select the bootloader's
Bluetooth device and upload `firmware/rak4631_wismesh_eth/firmware.zip`. The
Bluetooth name is bootloader-defined; do not require a fixed name. Complete BLE
DFU uploads are validated on the production gateway, making this the supported
OTA update path for deployed units. Keep USB serial DFU available for recovery
from an interrupted transfer. Do not assume the production gateway exposes a
UF2 mass-storage disk; use its BLE DFU target or USB serial DFU port.

### Adding a new board

Copy the closest `firmware/include/boards/<env>.h`, edit pins / RF-switch
policy, add `-DBOARD_MY_BOARD` to a new `[env:my_board]` block in
`platformio.ini`, and a matching `#elif defined(BOARD_MY_BOARD)` arm in
`board_config.h`. ESP32-P4 carriers have a few quirks (boot strap on
GPIO35, RMII / Wi-Fi / radio interaction, LDO domain on high GPIOs)
covered in the
[ESP32-P4 carrier notes](docs/hardware.md#porting-to-another-esp32-p4-board).

## 2. Connect over USB (`modem_usb`)

```bash
ls -la /dev/serial/by-id/* /dev/ttyACM* /dev/ttyUSB*
```

Prefer a stable `/dev/serial/by-id/...` path when the board exposes one.
Numbered `/dev/ttyACM*` and `/dev/ttyUSB*` paths can change after reconnecting
or rebooting. The normal USB-CDC baud rate is `921600`.

An optional udev rule can provide a short stable symlink for a known VID/PID:

```bash
sudo tee /etc/udev/rules.d/99-openhop-modem.rules <<'EOF'
SUBSYSTEM=="tty", ATTRS{idVendor}=="10c4", ATTRS{idProduct}=="ea60", SYMLINK+="openhop-modem", MODE="0660", GROUP="dialout"
EOF
sudo udevadm control --reload-rules
sudo udevadm trigger
```

The example VID/PID is the CP2102 used by Heltec V3. Match the rule to the
actual board shown by `udevadm info` rather than applying it blindly. The
RAK4631 WisMesh Ethernet USB product is now `WisMesh-openHop-Ethernet`; after
flashing this firmware, reselect any `/dev/serial/by-id/...` path created by an
earlier firmware descriptor.

## 3. Connect over Wi-Fi or Ethernet (`modem_tcp`)

Modem TCP uses the openHop modem protocol, **not the MeshCore companion
protocol**. The MeshCore app, Remote Terminal and MeshMonitor **cannot connect
directly to the modem as a companion**. For companion access, first connect the
modem to openHop Repeater using `modem_tcp` (or `modem_usb` for USB), then
configure a **virtual companion** in Repeater. Point the client at Repeater's
configured companion endpoint, not the modem TCP port.

Fresh Wi-Fi firmware starts the open access point `openHop-Modem-XXXX`.
Connect a phone or laptop, open `http://192.168.4.1`, select the LAN, enter its
password, and choose **Save & Restart**. You can also configure Wi-Fi and the TCP
token from the device web UI after it joins the LAN.

> **Security note — network TCP token:** fresh firmware defaults to an empty
> TCP token, so port 5055 is open to any admitted LAN/VPN source until you set
> one. The firmware's [source-IP allowlist](docs/networking.md) also accepts
> shared CGNAT `100.64.0.0/10`, used by Tailscale, but not all `100.x` addresses.
> An allowed source address is not authentication; use an empty token only on
> an isolated, trusted network. On web-enabled firmware, including the RAK4631 W5100S
> Ethernet target, set/change the TCP token from the authenticated device web
> UI. RAK JSON responses expose only whether a token is set, never its value.

The modem protocol listens on TCP port `5055`. Fresh firmware defaults to an
empty token, which permits any client on the local LAN. Set a token before using
the modem on an untrusted or shared network. The firmware rejects sources outside
the LAN/VPN allowlist, but that is not a substitute for authentication.

Wired targets use DHCP unless their board configuration says otherwise. The
RAK4631/W5100S target has no mDNS; find its address in the DHCP lease table,
then use its authenticated WebUI on port 80 to configure the hostname, DHCP or
static network settings, HTTP password, and openHop TCP token. The canonical
`OPENHOP_ETH_*` build flags remain available for custom defaults. Older
`PYMC_ETH_*` overrides remain accepted as compatibility aliases so existing
custom builds do not silently lose their TCP token or hardware policy; when
both forms are supplied, `OPENHOP_ETH_*` wins.

## 4. Configure openHop Repeater

openHop Repeater and openHop Core contain the USB and TCP modem drivers. The
canonical `modem_usb` / `modem_tcp` names require the coordinated Repeater/Core
transport-naming release; deploy that migration before using these examples.
Upgrade older Repeater installations rather than copying drivers from this
repository or patching an installed service. Use the Repeater setup wizard, or
configure one of the canonical transports.

TCP example:

```yaml
radio_type: modem_tcp

radio:
  frequency: 869618000
  bandwidth: 62500
  spreading_factor: 8
  coding_rate: 8
  tx_power: 22
  sync_word: 18
  preamble_length: 16

modem_tcp:
  host: 192.168.1.50
  port: 5055
  token: ""
  connect_timeout: 5.0
  lbt_enabled: true
  lbt_max_attempts: 5
```

USB example:

```yaml
radio_type: modem_usb

modem_usb:
  port: /dev/serial/by-id/REPLACE_WITH_MODEM_DEVICE
  baudrate: 921600
  lbt_enabled: true
  lbt_max_attempts: 5
```

For Docker, pass the real host device into the Repeater container and use the
path visible inside that container. Install and operate the container from the
openHop Repeater repository or its published image; this firmware repository
does not build a separate Repeater image.

## 5. Start and verify Repeater

```bash
sudo systemctl restart openhop-repeater
sudo journalctl -u openhop-repeater -f
```

Expected behavior:

- the modem answers `PONG` and reports its firmware version;
- the configured frequency, spreading factor, bandwidth, coding rate, power,
  sync word, and preamble are accepted;
- CAD thresholds apply without repeated timeout errors;
- receive callbacks remain active and mesh packets appear in Repeater metrics;
- network modems reconnect after a temporary LAN interruption;
- USB modems reopen through the configured stable device path after reconnect.

The device display or HTTP statistics page can independently confirm uptime,
radio state, packet counters, network state, and firmware version. Do not run a
transmit test until the antenna, legal region, frequency, power, and external PA
configuration have been checked for the exact board.

## 6. Publish firmware release assets (maintainers)

Publishing a GitHub Release runs
`.github/workflows/publish-firmware-release-assets.yml`. The workflow checks out
the exact release tag, validates every tracked `firmware/<env>/SHA256SUMS.txt`,
and attaches one independently downloadable ZIP per firmware environment plus a
release-level checksum manifest.

To package an existing tag locally without uploading:

```bash
python3 firmware/tools/package_release_assets.py \
    --tag v1.3.1 --output-dir /tmp/openhop-release
(cd /tmp/openhop-release && sha256sum -c *-SHA256SUMS.txt)
```

To retry or backfill a published tag, use **Actions → Publish Firmware Release
Assets → Run workflow** and supply that existing tag. The workflow replaces its
own generated release assets; it does not create a second release.
