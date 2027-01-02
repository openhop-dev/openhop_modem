# Binary modem protocol

This reference describes the existing v0.8 wire contract, not a v0.8 firmware
release requirement. Command constants and packed structures live in
[protocol.h](../firmware/include/protocol.h); actual board support and handlers
remain authoritative. Probe capabilities rather than comparing version strings.

For a complete connection/recovery lifecycle or a non-openHop adapter, start
with [TCP client integration](tcp-client-integration.md). A TCP port selects the
radio; frames contain neither a radio selector nor a request ID. USB/UART is
primary-radio-only.

## GFSK packet sessions

All current SX1262 modem builds include GFSK session v1 over the existing
framed protocol. Ordinary clients stay in LoRa without negotiation. A board
name is not a capability check: probe the selected, enabled radio. The host selects
the preset explicitly; verify the installed radio, filters, antenna and regional
rules before use. Build support does not certify the physical RF path.

| Connection | Radio selection |
|---|---|
| USB serial or wired protocol UART where fitted | Primary only, including serial-only nRF52 boards. |
| Wi-Fi or Ethernet TCP | One configured port per radio; W5100S has one port. |
| EtherMesh-Duo | RF1 over USB or its TCP port (default `5055`); enabled RF2 over its TCP port (default `5056`). |

A disabled port's radio cannot be revived by a session request. Never move a
session to a different port or transport. Select the [matching P4 image](p4-silicon.md)
by board and chip revision, not the displayed suffix.

A compatible controller can temporarily switch its radio to a supported
GDFU profile. Discovery is receive-only. Sending requires an explicit duplex
request. The modem moves opaque packets. The host handles target selection, image
validation, update policy, retries and confirmation of installation. These
commands never flash the modem itself. Never substitute a LoRa TX request.
If a Repeater owns the port, use its radio lease rather than a second client.

**Upgrading an Ethernet-only modem:** the listener now enforces
any stored TCP token, including after a late link-up. Configure the same
token at the controller before upgrading. An open listener permits RX sessions
but rejects GFSK TX. TCP has no transport encryption; use a trusted network.

### Packet and session contract

1. Use the existing framing and TCP authentication. Probe `GET_RF_CAPS` on
   **the intended port** (or primary serial interface). Require bit 4
   (`RF_CAP_GFSK_RX = 0x00000010`) in the four-byte reply. Missing bit, error
   or no reply means do not proceed. Check `GFSK_STATUS` for mode 0 first.
2. Use a new random nonzero 32-bit cookie per borrow. Send one command at a
   time. The same radio, transport, TCP connection generation (if applicable)
   and cookie are required for renewal and release. The cookie distinguishes
   sessions, not users; it is not authentication or the updater's target ID.
   USB has no connection generation: keep exclusive control of the serial port.
3. Renew before the deadline or explicitly exit. A renewal **replaces** the
   remaining interval. Permitted TTL: 1,000–30,000 ms inclusive. Packet activity,
   status requests and PING do not extend the session. Temporary state lives in
   RAM only. The cooperative loop checks for expiry and TCP loss independently
   of packet reception. It does not provide hard real-time timing guarantees.

All multibyte fields below are little-endian. No changes to `RadioConfig`,
`StatusResp`, or LoRa packet formats. Successful session controls return `0xA4`;
errors use `CMD_ERROR` with the existing one-byte code.

| Byte | Direction / name | Exact payload |
|---|---|---|
| `A0` | host `GFSK_ENTER` | `version:u8=1, preset:u8 (1, 2 or 3), ttl_ms:u16, cookie:u32` |
| `A1` | host `GFSK_STATUS` | empty; never returns a cookie |
| `A2` | host `GFSK_RENEW` | `cookie:u32, ttl_ms:u16` |
| `A3` | host `GFSK_EXIT` | `cookie:u32` (special recovery below) |
| `A4` | modem `GFSK_STATUS_RESP` | `version:u8=1, mode:u8, preset:u8, features:u8, remaining_ms:u16, drops:u16` |
| `A5` | modem `GFSK_RX` | `cookie:u32, rssi_sync:u8, length:u8, packet:length bytes` |

Modes: `0` LoRa, `1` GFSK RX, `2` LoRa restore fault. Preset and time are zero
outside mode 1. Features `1` means RX-only, `3` enables duplex. `drops` saturates at 65535 and
is retained until the next admitted entry. It counts terminal errors (including
PHY CRC), invalid/empty reads, failed rearm and events refused for lack of
output capacity, not on-air packet loss. Discard stale events by cookie. There
is no replay queue: an event already in the TCP stream can precede an EXIT
response, but the connection's output is discarded on disconnect.

Packet length is 1–255. `rssi_sync` is the SX1262 GFSK RssiSync byte; dBm =
`-rssi_sync / 2.0`. There is no LoRa SNR. Only the requesting transport gets
these events. The modem passes duplicate packets unchanged, and does not
validate an application CRC or infer that a target is present.

The host chooses a preset for each RX or duplex session. The modem does not
infer it from LoRa settings or scan other bands. Match the target bootloader:

| ID | Band | Center frequency | Over-the-air validation |
|---|---|---|---|
| 1 | 433 MHz | 433.175 MHz | Untested |
| 2 | 868 MHz | 864.100 MHz | Untested |
| 3 | 915 MHz | 915.000 MHz | Successful transfers |

These [preset IDs and frequencies](https://github.com/jbrazio/gdfu-bootloader/blob/v2026.12.3/src/radio/gdfu_radio_profile.c)
apply to this modem firmware. Capability bits do not enumerate presets. Older
modems may reject IDs 1 and 2. Treat rejection as unsupported; never retry on
another band automatically. The examples below use ID 3.

All three use the **beacon** settings of the
[GDFU target](https://github.com/jbrazio/gdfu-bootloader/blob/be9fbb88f3e09c5b73e5dac8d844fd4b1bc8e3ef/docs/PROTOCOL_DFU_GFSK.md):
80 kbit/s, ±28 kHz, Gaussian BT 0.5, 187.2 kHz RX bandwidth,
32-bit preamble, 16-bit detector, sync `13 37`, no addressing, variable length,
two-byte **non-inverted** PHY CRC (initial `1D0F`, polynomial `1021`), whitening
seed `0100`, boosted RX. The native SX1262 peer retains its reset whitening
seed; the modem sets this explicitly after RadioLib initialization. Sample
GFSK packet status before entering standby: stopping continuous receive can
set the abort bit even after a clean packet. Other presets and fast-link
operation are not enabled.

Example complete frames, including outer CRC, with a fixed test cookie:

```text
ENTER 10 s   aa a0 08 00 01 03 10 27 34 12 56 78 bc c7
ACTIVE       aa a4 08 00 01 01 03 01 10 27 00 00 21 6f
STATUS       aa a1 00 00 30 46
RENEW 10 s   aa a2 06 00 34 12 56 78 10 27 99 5b
EXIT         aa a3 04 00 34 12 56 78 7f 7a
```

### Optional half-duplex TX

Use a suitable antenna or rated load, and only permitted frequencies, power
and airtime. The SX1262 drive request is fixed at **−9 dBm**. This is not
the radiated power of a board with a PA. The modem preserves the carrier’s
RF switch and PA ramp policy. LoRa CAD and automatic regulatory
airtime management do not apply to this GFSK profile.

1. Confirm `GET_RF_CAPS & 0x30 == 0x30` (bit 5 is `RF_CAP_GFSK_TX`). TCP
   requires a configured token and authenticated session. Serial requires
   exclusive physical control. Boot RX presets, standby and radio faults do
   not qualify; first establish a valid, TX-ready host LoRa configuration.
2. Append exactly `01` to the **eight** bytes of `A0` to request duplex.
   Require `mode=1, features=3` in `A4`. Ordinary eight-byte `A0` always stays
   RX-only, including on this build. The LoRa TX-ready indicator remains off
   while borrowed. No command extends TTL other than explicit renewal.
3. Send `A6` with `cookie:u32, tag:u16, raw:1..255 bytes` (no inner length).
   Use a fresh strictly increasing nonzero tag per request in this lease,
   including after a failed attempt. Send one at a time, at least 100 ms
   between starts, with more than 60 ms left. The tag is local, not on air.
   Immediate rejection uses `CMD_ERROR`; never retry an ambiguous result
   blindly. No target selection or application protocol parsing happens here.
4. Parse `A7` as `cookie:u32, tag:u16, status:u8, rearm_us:u32`. Zero means
   checked local TX_DONE, successful automatic RX rearm and chip RX mode,
   **not a remote ACK**. Time is from the DIO interrupt handler to the RX
   status check, not remote response time or antenna-level timing. `FFFFFFFF`
   means unavailable. Nonzero codes include busy, channel busy, TX timeout
   and radio fault; a radio fault attempts LoRa restoration. Check `A1`
   before proceeding. Ignore stale cookies and handle `A5` independently.
5. The chip timeout is 40 ms and the software guard is 50 ms. During the
   bounded on-air operation the loop services all radio IRQs before resuming
   normal host I/O. A peer can still see extra latency. Finish an in-flight operation before releasing the radio; do not
   deliver its result to a replacement connection. Re-arm locally before
   writing to the host. XOSC standby and TX fallback stay active in the duplex
   lease to avoid a cold oscillator start; LoRa initialization restores the
   previous setting. The radio's TX count includes checked GFSK TX_DONEs.

For GFSK duplex TX only, the staged IRQ word must be clear before
`SetTx`. DIO1 high uses one checked terminal read. While DIO1 is low the
cooperative loop polls at most once per 200 µs, plus a final sample at the
50 ms deadline. A candidate `TX_DONE` (`0x0001`) or chip `TIMEOUT` (`0x0200`)
with DIO1 low needs a second matching, valid read in the same pass. Invalid,
mixed or changing words are not confirmation. Low-pin completions report
`FFFFFFFF` for `rearm_us`, even if there was an ISR notification. No packet
is replayed, no guard is extended, and LoRa TX/CAD still require DIO1.

Do **not** infer a failed on-air transmission from `04` or `10`. A receiver
may already have acted on a packet such as START. Reconcile the target's
state independently before deciding how to recover.

Offline frame examples (a two-byte opaque test packet, illustrative timing):

```text
ENTER TX    aa a0 09 00 01 03 10 27 34 12 56 78 01 c3 dd
TX          aa a6 08 00 34 12 56 78 01 00 9a bc 54 57
RESULT      aa a7 0b 00 34 12 56 78 01 00 00 bc 02 00 00 a5 a3
```

### Recovery and limits

Busy TX/CAD, deferred work or another session rejects entry (`ERR_RADIO_BUSY`);
an in-progress LoRa reception or unreadable guard gives `ERR_CHANNEL_BUSY`.
A confirmed refusal did not start a session. Do not issue EXIT for that
attempt. Only retry entry for a confirmed channel-busy refusal, with a bounded
wait on the same connection. On a lost or conflicting response, reconcile
ownership and state before continuing. Never automatically resend a firmware
START or a TX with an unknown outcome.
Expect `ERR_NO_RADIO` for disabled/uninitialized slots, `ERR_INVALID_CONFIG`
for malformed controls and `ERR_UNAUTHORIZED` for a wrong or stale owner.
During the borrow, normal RF mutations and queued FEM/gain queries are refused.
The retained configuration, standby intent, noise and RX counters describe LoRa;
use `GFSK_STATUS` for the current PHY. Device queries and peer radios remain
available. Enter/exit reset the selected chip synchronously; test latency and
RF interference on hardware before relying on simultaneous operation.

EXIT, expiry, lost connection, failed entry and failed RX rearm all attempt a
full LoRa initialization with the retained board settings, gain, configuration,
standby/RX intent and original TX authorization. Failed entry with successful
rollback returns `ERR_RADIO_INIT`. If restoration fails, mode 2 holds the radio
not ready, with TX blocked and legacy `radio_state=2`. Only in that state can
an admitted controller use `GFSK_EXIT` with four zero bytes to retry a complete
restore. Do not resume mesh work until mode 0 and the intended radio state are
confirmed. Verify fresh LoRa reception separately. A reboot uses normal boot
policy, not the temporary session.

### Radio mode and CRC diagnostics

On network boards, authenticated `GET /api/radios` adds an `operating`
object per radio. Serial-only hosts use `GFSK_STATUS` and framed results. Read `mode`, `activity` and `active_frequency_hz`
(null when not operating). `radio` remains the retained LoRa profile, not
the active GFSK frequency. `tx_ready` describes LoRa readiness. For GFSK,
`operating.session` gives `profile` (preset ID above), `duplex`, `remaining_ms`
(modem TTL, not the host lease), `rx`, `tx` and `drops`. It is null outside
a GFSK session. Session counts start at entry, not renewal. RX counts events
passed to the reply hook; TX counts local TX_DONE, not remote ACKs. The
GDFU profile identifies a packet preset, not an update or target identity.
Short-lived queued, on-air and synchronous restore states may fall between
management samples. The dashboard updates only its radio rows; Stats shows
saved settings and separate boot counters, including `rx_diagnostics.gfsk_tx`.

On duplex builds `tx_diagnostics` on the same endpoint reports boot-wide
`low_dio_done`, `chip_timeouts`, `deadlines`, `radio_faults`, `invalid_reads`
and `unstable_reads` (a contradictory but valid confirmation read). Read
counts are transactions, not packets. `last` is null before an outcome and
retains the last local queued TX outcome across handback. It has no cookie or
packet data; `tag` is lease-local, `at_ms` and `edge_delta` wrap, `elapsed_ms`
starts at launch, and `status` is the local A7 code even if the session lost
its reply route. `sampled`, `irq_valid`, `spi_result`, `flags` and `dio1`
describe the last checked sample **before** RX rearm. Interpret flags only
when sampled and valid. DIO1 is the sampled level, not an electrical trace.

- `tx_done` / `low_dio_done`: checked local completion. `rearm_attempted`
  and `rearmed` distinguish an RX restart failure (`10`) from success (`00`).
  A local completion and a radio fault can both count for the same request.
- `chip_timeout`: checked hardware timeout. `deadline`, `unexpected_irq`,
  `invalid_irq` and `unstable_irq` describe the final software guard sample
  without a confirmed terminal. All retain `04` if RX rearm succeeded.
- `queue_busy`, `channel_busy`, `stage_fault`, `prelaunch_fault` and
  `launch_fault` occur before normal completion monitoring. An error from
  the launch command alone does not prove the radio stayed silent.

`rx_diagnostics.crc_history` holds the last eight GFSK PHY CRC events per
radio, newest first. The RX service snapshots the checked IRQ before rearm;
there is no extra SPI transaction, FIFO read or ISR logging. Each item has
`sequence` (boot CRC total at event), `at_ms` (sample tick, not IRQ time),
`mode`, `profile`, `flags`, `irq_valid`, `spi_result`, `dio1`, `edge_delta`
and `from_entry`. The delta counts ISR notifications, not packets, from the
last CRC in this session or, for the first, from just before the entry RX arm.
Sequence, ticks and deltas use unsigned 32-bit arithmetic. Ring order does
not depend on numeric sorting. A new entry resets the delta baseline only;
renewal and LoRa handback retain history. Reboot clears all entries.

A rejected PHY CRC can also contribute to drops. Do not add the two or use
them as a target loss estimate. No failed payloads, lengths, RSSI values,
peer IDs, tokens or lease cookies are recorded. This is separate from modem
frame CRC, ordinary LoRa errors and application CRC32.

### Offline checks and passive bench probe

`OPENHOP_GFSK_RX` and `OPENHOP_GFSK_TX` are common PlatformIO flags
for ESP32 and nRF52. The native tests also exercise
receive-only configurations, independent owners and unsupported builds.
`test_gfsk_profiles.py` checks the actual resolved PlatformIO flags; set
`PIO` to the executable if it is not on PATH.

Run from `firmware/`. `test_gfsk_session.py` runs the complete host firmware
harness with recording ports. `test_gfsk_radiolib.py` needs the resolved Duo
RadioLib source (or `OPENHOP_RADIOLIB` pointing to the library root). It checks
the emitted SPI bytes, not RF. For the last two commands use an environment
with openHop Core installed, or its `src` on `PYTHONPATH` with dependencies:

```sh
python3 tools/test_gfsk_profiles.py
python3 tools/test_gfsk_tcp_auth.py
python3 tools/test_gfsk_w5100s.py
python3 tools/test_gfsk_session.py
python3 tools/test_gfsk_radiolib.py
python3 tools/test_gfsk_radiolib.py --board ethermesh_1w --tx
python3 tools/test_gfsk_radiolib.py --board ethermesh_duo --tx
python3 tools/test_gfsk_radiolib.py --board lilygo_tbeam_1w --tx
python3 tools/test_gfsk_probe.py
python3 tools/gfsk_probe.py
```

The probe is offline by default. With a separately approved **unowned** bench
modem, `--host HOST --port PORT --unowned` opens one TCP connection, borrows
for up to 30 seconds, listens for 12 seconds and checks EXIT and the previous
configuration. Add `--ask-token` if required. TCP is plaintext; use a trusted
lab network. `--hex` exposes packet contents, including possible identifiers.
On a stream error close the connection and independently check restoration.
Never use GDFU START for discovery: it can erase the target before an ACK.

## Deferred RF controls

FEM and RX-boost GET/SET requests share a four-entry queue. Setters wait for
reception to finish; queued replies and validation errors retain arrival order.
The existing full-queue exception remains: `ERR_RADIO_BUSY` is returned
immediately when all four slots are occupied.
Queued TCP requests belong to the connection that submitted them. Disconnect,
interface invalidation, or server restart cancels pending work from that
connection without applying it or forwarding its reply to a replacement client.
Canceled entries are reclaimed even while another request is waiting for RX.
USB/UART requests are unaffected. Reconnecting hosts must submit their desired
runtime settings again; no wire-format or NVS behavior changes.

On W5100S, deferred requests also wait until the previous TCP response has
finished sending before applying the next request. This preserves response
order without overflowing the transport's single asynchronous frame buffer.

## Frame format

```
┌──────┬──────┬───────┬──────────┬───────┐
│ SYNC │ CMD  │  LEN  │ PAYLOAD  │  CRC  │
│ 0xAA │ 1B   │ 2B LE │ variable │ 2B LE │
└──────┴──────┴───────┴──────────┴───────┘
CRC-16/CCITT (poly 0x1021, init 0xFFFF) over CMD+LEN+PAYLOAD, excluding SYNC.
```

TX packet data is limited to 255 bytes. An RX frame adds six metadata bytes, so
its frame payload can be 261 bytes. Parse the length incrementally, validate CRC
and keep asynchronous RX/log events separate from command replies.

## Host to modem

| CMD | Name | Payload |
| ------ | ------------------- | --------------------------------------- |
| 0x01 | TX_REQUEST | Raw LoRa data (1–255 B) |
| 0x10 | SET_CONFIG | `RadioConfig` (14 B) |
| 0x11 | GET_CONFIG | — |
| 0x14 | GET_RF_CAPS | — (v0.8) |
| 0x16 | SET_AGC_INTERVAL | uint16 LE seconds, 0 disables (v0.8) |
| 0x17 | GET_AGC_INTERVAL | — (v0.8) |
| 0x19 | SET_FEM_STATE | apply mask + value mask (v0.8) |
| 0x1A | GET_FEM_STATE | — (v0.8) |
| 0x1C | SET_RX_BOOST | 1 B: 0 = power-saving, 1 = boosted |
| 0x1D | GET_RX_BOOST | — (v0.8) |
| 0x20 | STATUS_REQ | — |
| 0x22 | NOISE_REQ | — |
| 0x30 | CAD_REQUEST | — (Listen Before Talk) |
| 0x31 | RX_START | — (restart RX continuous mode) |
| 0x34 | SET_CAD_PARAMS | 4 B: symNum / detPeak / detMin / exit |
| 0x40 | RADIO_STANDBY | — (v0.7; chip → standby, frees the bus) |
| 0x41 | SET_WIFI | ssid+pass+port+token (variable) |
| 0x42 | RADIO_RESUME | — (v0.7; chip → RX continuous) |
| 0x48 | SET_DISPLAY_NAME | display-name bytes; primary owner only |
| 0x4A | SET_AUTO_CAD | 1 B: enable/disable auto-CAD before TX |
| 0x50 | AUTH | token bytes (TCP only) |
| 0x60 | WIFI_RESET | — |
| 0x61 | GET_WIFI | — |
| 0x63 | SET_WIFI_ENABLED | 1 B: `0` = disable Wi-Fi (`WIFI_OFF`), `1` = enable Wi-Fi (retains saved config + reboots) |
| 0x64 | GET_WIFI_ENABLED | — |
| 0x70 | GET_VERSION | — |
| 0x72 | GET_DEBUG | — (reset reason / heap / max-loop time) |
| 0x74 | ENTER_BOOTLOADER | — (v0.7; nRF52 → Adafruit DFU) |
| 0x90 | OTA_BEGIN | declared size + sha256; unsupported |
| 0x92 | OTA_CHUNK | declared offset + data; no staging writer |
| 0x94 | OTA_VERIFY | — (v0.7) |
| 0x96 | OTA_APPLY | reserved; no activation implemented |
| 0x98 | OTA_ABORT | — (v0.7) |
| 0xA0–0xA3 | GFSK_ENTER / STATUS / RENEW / EXIT | [GFSK session controls](#packet-and-session-contract) |
| 0xA6 | GFSK_TX | [Cookie, tag and packet](#optional-half-duplex-tx) |
| 0xFF | PING | — |

v0.8 frame commands probe and set the AGC reset interval on every radio board, the FEM RX LNA on Heltec V4.3 and Station G3, the FEM TX PA on Station G3, and SX1262 boosted RX gain on every radio board; other boards report those bits clear, reject the matching set with `ERR_UNSUPPORTED` (`0x0F`), and these frame writes are not stored in NVS.

The `CMD_OTA_*` constants describe reserved compatibility commands, not an
implemented update path. The current device dispatcher returns unsupported or
failure statuses for BEGIN/CHUNK/VERIFY/APPLY; ABORT returns PONG without staging
an image. Do not use this table as evidence of a working in-app flash writer.
Use board-supported HTTP OTA on ESP32 or the matching nRF52 bootloader flow in
[INSTALL.md](../INSTALL.md#1d-ota-updates-after-the-first-flash).

The RAK4631 Ethernet target additionally has no HTTP `/update` activation route.
Its supported remote update path is Bluetooth DFU with `firmware.zip`; keep USB
DFU available for recovery. Safe staged activation would require a separately
verified bootloader design.

## Modem to host

| CMD | Name | Payload |
| ------ | ------------------- | --------------------------------------- |
| 0x02 | TX_DONE | `airtime_us` (4 B LE) |
| 0x03 | TX_FAIL | — |
| 0x04 | RX_PACKET | RSSI(2) + SNR(2) + sigRSSI(2) + data |
| 0x12 | CONFIG_RESP | `RadioConfig` (14 B) |
| 0x15 | RF_CAPS_RESP | uint32 LE capability bits (including optional GFSK RX `0x10` and TX `0x20`) |
| 0x18 | AGC_INTERVAL_RESP | uint16 LE effective seconds (v0.8) |
| 0x1B | FEM_STATE_RESP | capability mask + value mask (v0.8) |
| 0x1E | RX_BOOST_RESP | 1 B: 0 = power-saving, 1 = boosted |
| 0x21 | STATUS_RESP | `StatusResp` (26 B) |
| 0x23 | NOISE_RESP | int16 LE (dBm × 10) |
| 0x32 | CAD_RESP | 1 B (0=clear, 1=busy) |
| 0x33 | RX_STARTED | — |
| 0x35 | CAD_PARAMS_RESP | echoes the 4-byte config |
| 0x44 | RADIO_STANDBY_RESP | 1 B status: 0=ok, 1=fail |
| 0x46 | RADIO_RESUME_RESP | 1 B status: 0=ok, 1=fail |
| 0x49 | SET_DISPLAY_NAME_RESP | 1 B status |
| 0x4B | SET_AUTO_CAD_RESP | 1 B status: 0=ok |
| 0x51 | AUTH_OK | — |
| 0x62 | WIFI_STATUS | mode + ip + port + ssid + hostname |
| 0x65 | WIFI_ENABLED_RESP | 1 B: `0` = disabled (`WIFI_OFF`), `1` = enabled |
| 0x71 | VERSION_RESP | ASCII version string |
| 0x73 | DEBUG_RESP | reset(1) + uptime_ms(4) + heap(4) + min_heap(4) + max_loop_us(4) |
| 0x80 | LOG_MSG | async log line (v0.7; level + utf-8) |
| 0x91 | OTA_BEGIN_RESP | 1 B status; 3=unsupported |
| 0x93 | OTA_CHUNK_RESP | 1 B status; no active staging session |
| 0x95 | OTA_VERIFY_RESP | status(1) + hash(32); current handler fails |
| 0x97 | OTA_APPLY_RESP | 1 B status; current handler fails |
| 0xA4 | GFSK_STATUS_RESP | Version, mode, preset, features, remaining ms, drops (8 B) |
| 0xA5 | GFSK_RX | Cookie, RssiSync, length, packet (7–261 B) |
| 0xA7 | GFSK_TX_RESULT | Cookie, tag, status, rearm time (11 B) |
| 0xFE | ERROR | error code (1 B; `0x0B` = `ERR_NO_RADIO`, `0x0E` = `ERR_CHANNEL_BUSY`, `0x0F` = `ERR_UNSUPPORTED`, `0x10` = `ERR_RADIO_FAULT`) |
| 0xFF | PONG | — |

`TX_FAIL` remains defined for compatibility; the current shared runtime reports
RF failures through `ERROR`. `TX_DONE` means local completion, not a peer ACK.
`RADIO_RESUME` clears intentional standby; `RX_START` alone does not.

## Default radio parameters

The common receive preset uses 869.618 MHz, 62.5 kHz bandwidth, SF8, CR4/8,
syncword `0x12` and a 16-symbol preamble. Boards may override the boot receive
frequency; Duo declares 915 MHz for its fitted band. The nominal configuration
power field is 22 dBm, with board-specific chip-drive limits applied separately.
A receive preset is not TX authorization. Explicit legal `SET_CONFIG` must
succeed before transmitting. Do not assume one global frequency or PA output
for all boards.

The shared runtime uses explicit LoRa headers, enabled PHY CRC, standard
(non-inverted) IQ and automatic LDRO. These PHY choices are not additional
host-selectable controls. See [RadioConfig](../firmware/include/protocol.h) and
[the runtime application path](../firmware/src/radio_runtime.cpp) for the exact
packed configuration and setter behavior.
