# Changelog

Notable user-facing changes to openHop Modem are recorded here. Use a published
release and its matching firmware assets for installation.

For earlier releases, see [GitHub Releases](https://github.com/openhop-dev/openhop_modem/releases).

## Unreleased

### Added

- **Heltec WiFi LoRa 32 V4.3 R8** (`heltec_v43_r8`): a separate build for
  the ESP32-S3R8 with 16 MB flash, octal PSRAM and R8-specific display power,
  GNSS and battery wiring. Use `heltec_v43` for the standard V4.3 instead.

## [v1.6.0](https://github.com/openhop-dev/openhop_modem/releases/tag/v1.6.0) - 2026-12-29

> **Ethernet-only ESP32 modems:** Before upgrading, make sure your controller
> uses the same TCP token as the modem. The modem now enforces any saved token
> at startup and on reconnect.

### Added

- **Seeed Studio Wio Tracker L1 Pro** (`wio_tracker_l1_pro`) and **L1 Pro 1W**
  (`wio_tracker_l1_pro_1w`): separate USB-CDC modem builds with SH1106 OLED
  status pages and joystick navigation. GPS stays in standby.
  **Use the build for your model.** The 1W build limits SX1262 drive to
  12 dBm before the external amplifier. The display shows requested power,
  not measured RF output.
- **GAT562 30S T9** (`gat562_30s_t9`): USB-CDC modem support with an OLED
  status and radio display, joystick-controlled screen sleep and wake, and
  battery voltage on the display and over USB.

#### GDFU: update another device over the air

- A compatible host can now use the modem to discover and update a nearby
  device with a GDFU bootloader. All 27 SX1262 builds include the
  [GDFU presets](docs/protocol.md#gfsk-packet-sessions) for 433, 868 and 915 MHz.
  **Only 915 MHz has been tested over the air.** The 433 and 868 MHz presets
  are hardware-untested and require a host that can select them.
- USB uses the primary radio. TCP selects the radio by port. On EtherMesh-Duo,
  you can leave RF1 on LoRa and run the update through RF2 (default port
  `5056`) when fitted and enabled.
- Discovery is receive-only. Transfers require explicit transmit permission
  and, over TCP, token authentication. The modem restores the radio's LoRa
  settings when the session ends, times out or loses its TCP connection.

#### ESP32 OTA: update the modem itself

- The new [OTA page](docs/browser-ota.md) lets your browser check GitHub for
  the latest stable release and verify the download for your board and chip
  revision. Nothing installs automatically.
- Official ESP32 builds include the openHop OTA verification key. Upgrade from
  v1.5.0 with the matching app-only `firmware.bin` or USB first.
- **Install & restart** requires a newer release signed with a key the modem
  trusts. Unsigned releases are download-only. After an install, the browser
  checks that the modem booted the expected firmware.
- **Local firmware upload** moved to **OTA** and still works offline with an
  app-only `firmware.bin`. RAK4631 WisMesh Ethernet keeps Bluetooth DFU in
  **Settings**.

### Changed

- The WebUI now has separate **Dashboard**, **Settings**, **Network** and
  **Stats** pages. **Restart modem** in the sidebar or mobile **Menu** asks
  for confirmation and does not save pending edits.
- Dark mode is the default. Use the sun or moon next to **openHop Modem** to
  switch themes. The browser remembers your choice per modem address. The
  WebUI asks Dark Reader to leave both themes unchanged.
- **Dashboard** shows each radio's live mode and frequency. **Stats** and
  [`GET /api/radios`](API.md#get-apiradios) show session traffic, drops,
  receiver recoveries, the last transmit result and the last eight GFSK CRC
  errors. RAK4631 WisMesh Ethernet now supports this read-only endpoint too.

### Fixed

- If the SX1262 interrupt pin (DIO1) stays low, the modem now checks the radio
  directly to recover pending packets and avoid false GFSK transmit timeouts.

## [v1.5.0](https://github.com/openhop-dev/openhop_modem/releases/tag/v1.5.0) - 2026-12-11

### Added

- One shared, count-driven radio runtime for existing single-radio boards and
  explicitly declared ESP32 carriers with up to four SX1262 owners. Configuration,
  readiness, IRQs, counters, RX recovery and cooperative TX/CAD/backoff service
  are independent per owner, keeping controls and peer radios responsive while
  a transmission is pending.
- EtherMesh-Duo profile for ESP32-P4 v3.1–v3.99, with RF1
  defaulting to TCP 5055 and optional RF2 to TCP 5056. RF1-only is the normal
  first-use population; enabling RF2 does not renumber radio IDs.
- Editable per-radio TCP listener ports in Network settings, with checked
  persistence, duplicate/reserved-port validation and apply-on-reboot behavior.
- Board-opted-in persistent radio selection through Settings → Save & Reboot,
  including an explicit all-disabled management configuration. Disabled slots
  retain their IDs/ports and skip radio initialization/service; software disable
  does not cut module power.
- Authenticated per-radio status and selection APIs, including enabled, ready
  and TX-ready state, live settings, counters and each endpoint's controlling
  client IP. Different hosts can own different radio ports independently.

### Changed

- TCP parsing, authentication, deferred requests and output routing are scoped
  to the owning radio and connection generation. Disconnecting or replacing one
  client cannot move its pending work or replies to another radio/session.
- The multi-radio Home page shows compact status, Stats contains per-radio RF
  parameters/counters, and Network exposes editable per-radio TCP ports.
  Legacy API fields remain primary-radio views rather than aggregates.
- Existing single-radio ESP32 and nRF52 targets use the same backend with one
  owner while preserving their board-specific hardware and transport policies.
  USB/UART stays primary-radio-only; the wire protocol is unchanged and host
  forwarding/encryption/routing remains in the consuming application.
- A TCP client integration reference with an agent handoff explains assigning
  Duo's radios to different applications, including non-openHop host adapters,
  with the binary protocol, PHY compatibility and shared-device limits explicit.
- Architecture, API, installation and P4 profile documentation now distinguishes
  the shared backend from board-specific binaries, records the bounded physical
  qualification and separates compile coverage from unqualified hardware/RF
  stress cases.

### Fixed

- Network settings now persist the selected TCP port on single-radio ESP32
  boards instead of leaving the prior scalar setting unchanged.
- Enabled the existing SX126x `0x08B5` register workaround for normal
  EtherMesh-1W builds to fix the verified RSSI-state behavior.
- ESP32 Wi-Fi connection and reconnection attempts now scan all channels and
  rank matching AP candidates by signal instead of stopping at the first match.
  Existing retry bounds and antenna, power-save and static-IP settings are
  preserved; this does not add continuous roaming. (#96)
- TCP and HTTP source-IP admission now accepts shared CGNAT `100.64.0.0/10`,
  used by Tailscale, while keeping adjacent public ranges blocked and existing
  authentication unchanged. Routing and a return path are still required.
- Premature TX/CAD completion from invalid IRQ data. Completion now requires
  checked original transactions, valid status/LoRa IRQ data and the owning DIO,
  with bounded deadlines/recovery while preserving valid RX status.

## [v1.4.2](https://github.com/openhop-dev/openhop_modem/releases/tag/v1.4.2) - 2026-11-16

### Added

- Separate ESP32-P4 v3.1–v3.99 builds for EtherMesh-1W and ESP32-P4 Nano, with
  matching SDKs/bootloaders and checked board/revision metadata, while retaining
  the existing v0.1–v1.99 builds. (#88)
- Runtime host-protocol controls and capability queries for AGC, supported RF
  front-end settings, and SX1262 RX boost. Host-protocol changes are not persisted
  across reboot. (#81)
- DHCP classless static routes on ESP32 networking, including option 121 and
  option 249 fallback, plus route diagnostics in the WebUI and network API. (#86)
- Station G3 PA mode and external RX LNA controls on the WebUI home page, using
  the existing persistent settings and board safety warnings. (#89)

### Fixed

- USB replies left waiting in the ESP32 HWCDC transmit buffer until another
  request arrives. A bounded stalled-output watchdog kicks the FIFO on supported
  USB Serial/JTAG configurations without changing TinyUSB targets. (#82)
- RX-boost and AGC failure reporting so failed rollback or receive restart does
  not leave the host relying on a healthy cached radio state. (#81)
- Deferred RF requests surviving their originating TCP connection. Stale requests
  are discarded before changing RF state, and W5100S replies respect the
  transport's single-response capacity. (#81)
- Return routing to DHCP-advertised remote subnets without requiring a reverse
  proxy or source NAT. Route tables follow their accepted lease and interface;
  gateway-only renewals do not unnecessarily invalidate the TCP session. (#86)
- nRF52 main-loop watchdog recovery so a stalled battery-backed modem can reset
  instead of remaining unresponsive until a manual reset. The default timeout
  is 30 seconds, matching ESP32 builds. (#90, #91)
- nRF52 boot diagnostics now report captured reset flags and the observed
  watchdog timeout, reload channels and sleep/debug behavior, including settings
  inherited across a software reset. (#91)
