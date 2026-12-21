# Changelog

Notable user-facing changes to openHop Modem are recorded here. Use a published
release and its matching firmware assets for installation.

For earlier releases, see [GitHub Releases](https://github.com/openhop-dev/openhop_modem/releases).

## v1.6.0 - Unreleased

### Added

- SX1262 modems can temporarily switch from LoRa to the 915 MHz GDFU profile
  for discovery and firmware transfers with a compatible host. Sessions are
  receive-only by default. Half-duplex operation requires an explicit grant
  and, over TCP, an authenticated connection with a configured token. USB
  controls the primary radio. TCP selects the radio by port, including on Duo.
- A light/dark switch next to **openHop Modem** in the WebUI. Dark is the
  default, and each browser remembers its choice for that modem address.
- Radio mode and active frequency in the management summary, with session
  counters, receiver recovery information and the last eight GFSK CRC events
  in Stats and the authenticated radio API.

### Fixed

- Check latched RX interrupts and GFSK TX completion when DIO1 stays low,
  preserving pending packets and avoiding false timeouts.
- Honor a saved TCP token on Ethernet-only startup and
  reconnect. Check that the controller has the same token before upgrading.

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
