// =============================================================
// main.cpp — openHop Modem firmware
// Serial + Wi-Fi/TCP + Ethernet/TCP bridge to SX1262 for openHop Core on RPi.
//
// Supported boards: see README.md and firmware/include/boards/.
// Selected at compile time via -DBOARD_<name> in platformio.ini.
//
// All MeshCore protocol logic runs on the host in openHop Core.
// =============================================================

#include <Arduino.h>
#include <SPI.h>
#include <RadioLib.h>
#include <stdarg.h>
#include "legacy_rak4631_build_flags.h"
#include "protocol.h"
#include "board_config.h"
#include "rak3401_ready_led.h"
#include "bootloader_manager.h"
#include "frame_parser.h"
#include "compat.h"
#include "rf_frontend.h"
#include "rf_request_queue.h"
#include "rx_boost_control.h"
#include "agc_maintenance.h"
#include "station_g3_power.h"
#include "environment_sensor.h"
#include "runtime_stats.h"
#include "battery_monitor.h"
#include "pa_ramp.h"
#include "tbeam_1w_fan.h"
#include "gps_manager.h"
#if defined(BOARD_HELTEC_T114)
#  include "node_state.h"
#endif

// Network / OLED / OTA stack only exists on ESP32 boards. The
// nRF52840-based Heltec T114 build excludes those .cpp files via
// platformio.ini's build_src_filter and these headers via the
// #ifdef below.
#ifdef ARDUINO_ARCH_ESP32
#  include <WiFi.h>
#  include <Wire.h>
#  include <esp_task_wdt.h>
#  include <esp_system.h>
#  include <esp_mac.h>
#  if defined(BOARD_HELTEC_TRACKER_V2)
#    include "tft_display.h"
#  else
#    include "oled_display.h"
#  endif
#  include "wifi_manager.h"
#  include "tcp_server.h"
#  include "ota_manager.h"
#  include "ethernet_manager.h"
#  include "dhcp_routes.h"
#  include "runtime_stats.h"
#  include "gps_manager.h"
#  include "pmu_manager.h"
#  if ARDUINO_USB_MODE && ARDUINO_USB_CDC_ON_BOOT && SOC_USB_SERIAL_JTAG_SUPPORTED
#    include "hal/usb_serial_jtag_ll.h"
#    include "usb_tx_stall_watch.h"
#    define OPENHOP_HWCDC_TX_KICK 1
#  endif
#else
// nRF52 builds exclude the ESP32 Wi-Fi/OTA/display managers via
// platformio.ini's build_src_filter. Most nRF52 targets are
// USB/UART-only; RAK4631 enables a separate W5100S Ethernet TCP
// transport under OPENHOP_ETHERNET_W5100S. Provide drop-in stub
// namespaces for the rest so call sites compile unchanged.
#include <IPAddress.h>
#if defined(OPENHOP_ETHERNET_W5100S)
#  ifndef OPENHOP_ETH_TCP_PORT
#    define OPENHOP_ETH_TCP_PORT 5055
#  endif
#  ifndef OPENHOP_ETH_TOKEN
#    define OPENHOP_ETH_TOKEN ""
#  endif
#  ifndef OPENHOP_ETH_HOSTNAME
#    define OPENHOP_ETH_HOSTNAME "openhop-rak4631-eth"
#  endif
#endif
#if defined(OPENHOP_ETHERNET_W5100S)
#  include "rak4631_config.h"
namespace WifiManager {
    enum class Mode : uint8_t { OFFLINE = 0, STA_CONNECTING = 1,
                                STA_CONNECTED = 2, AP_CONFIG = 3 };
    struct Config {
        String   ssid;
        String   password;
        String   hostname;
        bool     useStaticIP = false;
        IPAddress staticIP;
        IPAddress gateway;
        IPAddress subnet;
        IPAddress dns1;
        IPAddress dns2;
        String   tcpToken;
        uint16_t tcpPort = 0;
        bool     wifiExternalAntenna = false;
        bool     gpsEnabled = false;
        String   httpPassword;
    };

    inline IPAddress toIPAddress(const Rak4631Config::IPv4Address& address) {
        return IPAddress(address.octets[0], address.octets[1],
                         address.octets[2], address.octets[3]);
    }

    inline Rak4631Config::IPv4Address fromIPAddress(const IPAddress& address) {
        return Rak4631Config::IPv4Address{{address[0], address[1], address[2], address[3]}};
    }

    inline Config& activeConfig() {
        static Config config;
        return config;
    }

    inline void loadConfigOnly() {
        Rak4631Config::begin();
        const auto& stored = Rak4631Config::getConfig();
        Config& config = activeConfig();
        config.hostname = stored.hostname;
        config.useStaticIP = stored.useStaticIP;
        config.staticIP = toIPAddress(stored.staticIP);
        config.gateway = toIPAddress(stored.gateway);
        config.subnet = toIPAddress(stored.subnet);
        config.dns1 = toIPAddress(stored.dns1);
        config.dns2 = toIPAddress(stored.dns2);
        config.tcpToken = stored.tcpToken;
        config.tcpPort = stored.tcpPort;
        config.gpsEnabled = stored.gpsEnabled;
        config.httpPassword = stored.httpPassword;
    }

    inline void  checkResetButton()  {}
    inline void  begin()             { loadConfigOnly(); }
    inline void  loop()              {}
    inline bool  isSTAConnected()    { return false; }
    inline bool  isAPActive()        { return false; }
    inline bool  hasWifiAntennaSwitch() { return false; }
    inline void  applyWifiAntennaSwitch() {}
    inline const char* getSSID()     { return "---"; }
    inline const char* getIPString() { return "---"; }
    inline const char* getHostname() { return Rak4631Config::getEffectiveHostname(); }
    inline Mode  getMode()           { return Mode::OFFLINE; }
    inline const Config& getConfig() { return activeConfig(); }

    inline bool saveConfig(const Config& config) {
        if (config.hostname.length() > Rak4631Config::MAX_TEXT_LENGTH ||
            config.tcpToken.length() > Rak4631Config::MAX_TEXT_LENGTH ||
            config.httpPassword.length() > Rak4631Config::MAX_TEXT_LENGTH) {
            return false;
        }
        Rak4631Config::Config stored = Rak4631Config::getConfig();
        snprintf(stored.hostname, sizeof(stored.hostname), "%s", config.hostname.c_str());
        stored.useStaticIP = config.useStaticIP;
        stored.staticIP = fromIPAddress(config.staticIP);
        stored.gateway = fromIPAddress(config.gateway);
        stored.subnet = fromIPAddress(config.subnet);
        stored.dns1 = fromIPAddress(config.dns1);
        stored.dns2 = fromIPAddress(config.dns2);
        stored.tcpPort = config.tcpPort;
        snprintf(stored.tcpToken, sizeof(stored.tcpToken), "%s", config.tcpToken.c_str());
        snprintf(stored.httpPassword, sizeof(stored.httpPassword), "%s",
                 config.httpPassword.c_str());
        stored.gpsEnabled = config.gpsEnabled;
        return Rak4631Config::saveConfig(stored);
    }
    inline void factoryReset() {
        if (Rak4631Config::factoryReset()) {
            delay(200);
            NVIC_SystemReset();
        }
    }
}
#else
// Keep USB-only nRF52 targets on their existing no-op network stub.
namespace WifiManager {
    enum class Mode : uint8_t { OFFLINE = 0, STA_CONNECTING = 1,
                                STA_CONNECTED = 2, AP_CONFIG = 3 };
    struct Config {
        String   ssid;
        String   password;
        String   hostname;
        bool     useStaticIP = false;
        IPAddress staticIP;
        IPAddress gateway;
        IPAddress subnet;
        IPAddress dns1;
        IPAddress dns2;
        String   tcpToken;
        uint16_t tcpPort = 0;
        bool     wifiExternalAntenna = false;
        bool     gpsEnabled = false;
    };
    inline void  checkResetButton()  {}
    inline void  begin()             {}
    inline void  loop()              {}
    inline void  loadConfigOnly()    {}
    inline bool  isSTAConnected()    { return false; }
    inline bool  isAPActive()        { return false; }
    inline bool  hasWifiAntennaSwitch() { return false; }
    inline void  applyWifiAntennaSwitch() {}
    inline const char* getSSID()     { return "---"; }
    inline const char* getIPString() { return "---"; }
#if defined(OPENHOP_ETHERNET_W5100S)
    inline const char* getHostname() { return OPENHOP_ETH_HOSTNAME; }
#else
    inline const char* getHostname() { return "---"; }
#endif
    inline Mode  getMode()           { return Mode::OFFLINE; }
    inline const Config& getConfig() {
        static Config c = []() {
            Config cfg;
#if defined(OPENHOP_ETHERNET_W5100S)
            cfg.hostname = OPENHOP_ETH_HOSTNAME;
            cfg.tcpToken = OPENHOP_ETH_TOKEN;
            cfg.tcpPort = OPENHOP_ETH_TCP_PORT;
#endif
            return cfg;
        }();
        return c;
    }
    inline void  saveConfig(const Config&) {}
    inline void  factoryReset()      {}
}
#endif
#if defined(OPENHOP_ETHERNET_W5100S)
#  include "w5100s_ethernet_transport.h"
#  include "w5100s_http_server.h"
#else
namespace TCPServer {
    inline void begin(uint16_t, const String&) {}
    inline void loop() {}
    inline void end()  {}
    inline bool isClientReady() { return false; }
    inline uint32_t connectionGeneration() { return 0; }
    inline bool isConnectionCurrent(uint32_t) { return false; }
    inline bool canQueueResponse() { return false; }
    inline void write(const uint8_t*, size_t) {}
    inline String getClientIP() { return String(); }
}
#endif
namespace OTAManager {
    inline void begin(const String&, const String&) {}
    inline void loop() {}
    inline void notifyValidFrame() {}
}
#if !defined(OPENHOP_ETHERNET_W5100S)
namespace EthernetManager {
    inline void begin(const char* = nullptr,
                      bool = false,
                      const IPAddress& = IPAddress((uint32_t)0),
                      const IPAddress& = IPAddress((uint32_t)0),
                      const IPAddress& = IPAddress((uint32_t)0),
                      const IPAddress& = IPAddress((uint32_t)0),
                      const IPAddress& = IPAddress((uint32_t)0)) {}
    inline void end()   {}
    inline void loop()  {}
    inline bool isLinkUp() { return false; }
    inline bool hasIP()    { return false; }
    inline const char* getIPString() { return "---"; }
}
#endif
// Per-board display driver on nRF52 boards. T114 ships with an
// LH114T-IF03 TFT-LCD (ST7789, 135×240); the XIAO nRF52840 +
// Wio-SX1262 kit ships with no display at all. The class name
// stays `OledDisplay` regardless so main.cpp's call sites
// compile unchanged.
#if defined(BOARD_HELTEC_T114)
#  include "tft_display.h"
#else
#  include "display_stub.h"
#endif
// Tiny WiFi.* stand-in — only methods main.cpp actually calls when
// has_wifi happens to be true; the firmware branches gate them on
// runtime state which is always false on the T114.
struct _WiFiStub {
    inline IPAddress localIP()    { return IPAddress(); }
    inline IPAddress softAPIP()   { return IPAddress(); }
    inline void setHostname(const char*) {}
    inline void macAddress(uint8_t mac[6]) { compatGetMac(mac); }
};
static _WiFiStub WiFi;
#endif

// ─── Version ─────────────────────────────────────────────────
// Base version is shared by every board; the board's fw_suffix
// distinguishes one binary from another (e.g. "v1.4.2-ikoka").
#define FW_VERSION_BASE "v1.4.2-08b5-3400us"
static String fwVersion;   // populated in setup()

// ─── Task watchdog — self-heal on loop() hang ───────────────
// A 30 s deadline is comfortably longer than any legitimate loop() burst
// (OTA HTTP upload chunks, CAD scans, OLED redraw) but short enough to
// reboot automatically if ArduinoOTA / WebServer / WifiManager deadlocks.
static constexpr uint32_t LOOP_WDT_TIMEOUT_S = 30;

// ─── Hardware setup ──────────────────────────────────────────
class OpenHopSX1262 : public SX1262 {
public:
    using SX1262::SX1262;

    int16_t startReceive() override {
        // RadioLib's default RX IRQ set omits PREAMBLE_DETECTED. The passive
        // reception guard needs that flag latched before HEADER_VALID so a
        // TX/CAD request cannot abort a frame during its preamble.
        return SX1262::startReceive(
            RADIOLIB_SX126X_RX_TIMEOUT_INF,
            RADIOLIB_IRQ_RX_DEFAULT_FLAGS |
                (1UL << RADIOLIB_IRQ_PREAMBLE_DETECTED),
            RADIOLIB_IRQ_RX_DEFAULT_MASK,
            0);
    }

    int16_t readRegister08B5(uint8_t& value) {
        return readRegister(0x08B5, &value, 1);
    }

    int16_t applyRegisterPatch08B5() {
        uint8_t value = 0;
        int16_t state = readRegister08B5(value);
        if (state != RADIOLIB_ERR_NONE) return state;
        value |= 0x01;
        return writeRegister(0x08B5, &value, 1);
    }
};

// SX1262 / E22P pin map comes from BOARD (see boards/<name>.h).
#if defined(BOARD_PHOTON_1W_XIAO_ESP32C6)
static SPIClass loraSpi(0);
OpenHopSX1262 radio = new Module(BOARD.pin_lora_nss, BOARD.pin_lora_dio1,
                              BOARD.pin_lora_rst, BOARD.pin_lora_busy,
                              loraSpi);
#elif defined(BOARD_RAK4631_WISMESH_ETH) || defined(BOARD_RAK4631_USB)
// The RAK4631 internal SX1262 uses its own nRF52 SPIM instance on
// P1.11/P1.13/P1.12. On the Ethernet variant this also keeps global SPI free
// for RAK13800/W5100S; the USB-only variant retains the proven radio path.
static SPIClass loraSpi(NRF_SPIM2, 45, 43, 44);  // MISO, SCK, MOSI
OpenHopSX1262 radio = new Module(BOARD.pin_lora_nss, BOARD.pin_lora_dio1,
                              BOARD.pin_lora_rst, BOARD.pin_lora_busy,
                              loraSpi);
#else
OpenHopSX1262 radio = new Module(BOARD.pin_lora_nss, BOARD.pin_lora_dio1,
                              BOARD.pin_lora_rst, BOARD.pin_lora_busy);
#endif

// Single instance regardless of build — on ESP32 this is the real
// SSD1306 driver from oled_display.cpp; on nRF52 it's a no-op stub
// defined above so call sites compile unchanged.
OledDisplay oled;

// ─── Default config: EU/UK (Narrow), Switzerland preset ──────
static RadioConfig currentConfig = {
    .freq_hz      = 869618000,
    .bandwidth_hz = 62500,
    .sf           = 8,
    .cr           = 8,
    .power_dbm    = 22,
    .syncword     = 0x12,
    .preamble_len = 16
};

static StatusResp  status        = {};
// Hard-standby flag set by CMD_RADIO_STANDBY. While true, loop()
// will NOT call startReceive() after a TX/CAD/RX completion, and
// the radio sits in idle. Cleared by CMD_RADIO_RESUME (which
// re-applies the config and re-enters RX).
static bool radioStandby  = false;
static bool autoCadEnabled = false;   // pre-TX CAD; enabled via CMD_SET_AUTO_CAD, persisted in NodeState

// Single DIO1 ISR flag — interpreted as RX_DONE when !isTxActive, otherwise as TX_DONE.
// A single flag avoids the race where an IRQ that fires at the tail of a TX
// could leak into the next RX handler or vice-versa.
static volatile bool dio1Flag    = false;
static volatile uint32_t dio1IrqCount = 0;
static bool        radioReady    = false;
static bool        isTxActive    = false;
static RxBoostControl::State rxBoost;
static bool        radioTxReady  = false;

// ─── Noise floor sampling ────────────────────────────────────
#define NUM_NOISE_FLOOR_SAMPLES 20
static float    noiseFloor       = -99.0f;
static float    noiseFloorSum    = 0.0f;
static int      noiseFloorCount  = 0;
static uint32_t lastPacketTime   = 0;
static uint32_t lastNoiseSample  = 0;
static AgcMaintenance::Schedule agcMaintenanceSchedule;
#if defined(BOARD_STATION_G2) || defined(BOARD_STATION_G3)
// openHop repeaters can defer forwarding by several packet airtimes. Keep
// periodic maintenance out of that response window after this modem transmits.
static uint32_t lastTxCompleteMs = 0;
static uint32_t agcResetCount = 0;
static uint32_t lastSuccessfulAgcResetMs = 0;
static uint32_t lastAgcSuccessLogMs = 0;
#endif

// ─── CAD parameters (set by host via CMD_SET_CAD_PARAMS) ─────
// When cadCustom == false we call scanChannel() with RadioLib's defaults;
// host can override by programming peak/min/symbols/exit_mode.
static bool    cadCustom   = false;
static uint8_t cadSymNum   = 0x01;  // RADIOLIB_SX126X_CAD_ON_2_SYMB — matches openHop Core
static uint8_t cadDetPeak  = 22;    // openHop Core default for SF7-SF8
static uint8_t cadDetMin   = 10;    // AN1200.48 recommendation
static uint8_t cadExitMode = 0x00;  // RADIOLIB_SX126X_CAD_GOTO_STDBY

// ─── Reception-in-progress guard ─────────────────────────────
// PREAMBLE_DETECTED / HEADER_VALID latch in the chip's IRQ status while a
// frame is being received (DIO1 only fires on terminal IRQs, so the flags
// stay readable here; readData() clears them once the frame completes).
// Lets the TX path defer to an ongoing reception instead of aborting it —
// CAD cannot do that: startChannelScan() drops to standby first, and its
// 2-symbol scan is unreliable mid-payload anyway. Parity with MeshCore
// CustomSX1262::isReceiving(). The millis bound keeps stale flags — a
// reception the RX path never got to consume — from wedging TX forever,
// like MeshCore's _maxPayloadMillis.
static uint32_t rxActivityAt = 0;
static bool     rxHeaderSeen = false;

// True while the chip reports a reception in progress. The live IRQ flags
// are the source of truth (MeshCore CustomSX1262::isReceiving), and each
// stage carries its own staleness bound so a stray flag cannot hold TX off:
// a lone preamble must turn into a valid header within about one preamble +
// header airtime, a valid header into a frame within a worst-case payload
// airtime.
static bool isReceivingPacket() {
    uint32_t irq = radio.getIrqFlags();
    bool header   = (irq & RADIOLIB_SX126X_IRQ_HEADER_VALID) != 0;
    bool preamble = (irq & RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED) != 0;
    uint32_t now = millis();

    if (!header && rxHeaderSeen) {
        // The header flag went away without us clearing it: the frame ended
        // or was aborted, and the state must follow the chip.
        rxActivityAt = 0;
        rxHeaderSeen = false;
        return false;
    }
    if (header) {
        if (!rxHeaderSeen) { rxHeaderSeen = true; rxActivityAt = now; }
        // Worst-case airtime of a max-size frame at current settings, padded 50%.
        uint32_t maxMs = (uint32_t)(radio.getTimeOnAir(MAX_LORA_PAYLOAD) / 1000) * 3 / 2 + 100;
        if (now - rxActivityAt > maxMs) {
            radio.clearIrqFlags(RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED |
                                RADIOLIB_SX126X_IRQ_HEADER_VALID);
            rxActivityAt = 0;
            rxHeaderSeen = false;
            return false;
        }
        return true;
    }
    if (preamble) {
        if (rxActivityAt == 0) rxActivityAt = now;
        uint32_t preMs = (uint32_t)(radio.getTimeOnAir(1) / 1000) * 3 / 2 + 100;
        if (now - rxActivityAt > preMs) {
            radio.clearIrqFlags(RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED);
            rxActivityAt = 0;
            return false;
        }
        return true;
    }
    rxActivityAt = 0;
    rxHeaderSeen = false;
    return false;
}

// ─── Transport state ─────────────────────────────────────────
static FrameParser serialParser;
static FrameParser uartParser;        // protocol UART (Serial2 on nRF52)
static bool        uartEnabled = false;
static bool        tcpStarted    = false;
static bool        otaStarted    = false;
static String      deviceHostname;   // e.g. "heltec-ab12cd" (no .local)

// Hardware UART used for the protocol when BOARD.pin_protocol_uart_*
// is wired. nRF52 (T114) → Serial2 on the variant's PIN_SERIAL2_*.
// ESP32 (Arduino-ESP32) doesn't auto-instantiate Serial2 the same
// way, but every supported ESP32 board in this firmware speaks the
// protocol over USB-CDC anyway, so we leave the UART path as
// nRF52-only for now.
#ifdef ARDUINO_ARCH_ESP32
#  define PROTO_UART  Serial1
#else
#  define PROTO_UART  Serial2
#endif

// Timing
static uint32_t lastOledUpdate = 0;

// OLED sleep timer + screen cycle
enum class Screen : uint8_t { SLEEP = 0, STATUS = 1, RADIO = 2, DIAGNOSTICS = 3 };
static Screen   currentScreen  = Screen::SLEEP;
static constexpr uint32_t OLED_WAKE_DURATION_MS = 30000;
static constexpr uint32_t PRG_DEBOUNCE_MS       = 200;
// openHop splash holds for at least SPLASH_HOLD_MS while setup() runs Wi-Fi /
// Ethernet / radio init in parallel. End-of-setup waits out any remainder.
static constexpr uint32_t SPLASH_HOLD_MS        = 5000;
// Boards without a usable PRG/BOOT button (pin_user_button < 0) cycle
// STATUS→RADIO→DIAGNOSTICS→STATUS automatically every SCREEN_AUTO_CYCLE_MS.
// Boards with a working button keep the manual short-tap cycle and ignore this.
static constexpr uint32_t SCREEN_AUTO_CYCLE_MS  = 4000;
static uint32_t oledWakeUntil    = 0;
static uint32_t prgIgnoreUntil   = 0;
static uint32_t splashStartedMs  = 0;
static uint32_t lastAutoCycleMs  = 0;

// Worst-case loop() iteration time observed since boot. Reported via
// CMD_GET_DEBUG so we can spot watchdog-bait blocking calls without
// a serial cable. Reset on overflow doesn't matter — value is rolling
// max in microseconds.
static uint32_t maxLoopUs = 0;

// Host-link health for the DIAGNOSTICS screen: millis() of the last USB
// frame that parsed cleanly. 0 = no frame yet since boot.
static uint32_t lastUsbCmdMs = 0;

namespace RuntimeStats {
Snapshot capture() {
    Snapshot snap = {};
    snap.status = status;
    snap.status.uptime_sec = millis() / 1000;
    // StatusResp reserves state 2 for errors; standby remains a healthy idle
    // state and is exposed separately in this richer runtime snapshot.
    snap.status.radio_state = isTxActive ? 1 : (rxBoost.fault ? 2 : 0);
    snap.status.temp_c = RuntimeStatsValues::cpuTemperatureC(
        compatReadCpuTemperature());
    snap.status.noise_floor_x10 = (int16_t)(noiseFloor * 10.0f);
    snap.status.battery_mv = BatteryMonitor::readMilliVolts(BOARD.battery);
    snap.hasBoardTemperature = BOARD.thermistor.ntc_pin >= 0;
    snap.boardTemperatureC = TBeam1WFan::temperatureC();
    snap.hasBoardFan = BOARD.thermistor.fan_pin >= 0;
    snap.boardFanEnabled = TBeam1WFan::isEnabled();
    snap.radio = currentConfig;
    snap.firmwareVersion = fwVersion;
    snap.radioStandby = radioStandby;
    snap.autoCadEnabled = autoCadEnabled;
    if (radioReady) {
        uint8_t value = 0;
        if (radio.readRegister08B5(value) == RADIOLIB_ERR_NONE) {
            snap.sx126xRegister08B5 = value;
            snap.sx126xRegister08B5Valid = true;
        }
    }
    snap.hasBatteryChargeRatePctPerHour = BOARD.battery.fuel_gauge_i2c_addr != 0 &&
        BOARD.battery.fuel_gauge_crate_reg != 0;
    if (snap.hasBatteryChargeRatePctPerHour) {
        snap.batteryChargeRatePctPerHourValid =
            BatteryMonitor::readChargeRatePctPerHour(
                BOARD.battery, snap.batteryChargeRatePctPerHour);
    }
    StationG3Power::Snapshot power = StationG3Power::snapshot();
    snap.stationG3PowerMonitorAvailable = power.available;
    snap.stationG3PowerValid = power.valid;
    snap.stationG3InputVoltageV = power.inputVoltageV;
    snap.stationG3CurrentMa = power.currentMa;
    snap.stationG3PowerW = power.powerW;
    snap.stationG3MinimumInputVoltageV = power.minimumInputVoltageV;
    snap.stationG3MaximumCurrentMa = power.maximumCurrentMa;
#if defined(BOARD_STATION_G2) || defined(BOARD_STATION_G3)
    snap.agcResetCount = agcResetCount;
    snap.lastAgcResetMsAgo = agcResetCount > 0
        ? (uint32_t)(millis() - lastSuccessfulAgcResetMs) : 0;
    snap.environment = EnvironmentSensor::snapshot();
#endif
    return snap;
}
}

// ─── ISR callback ────────────────────────────────────────────
#if defined(ESP32)
IRAM_ATTR
#endif
void onDio1Rise() {
    dio1Flag = true;
    dio1IrqCount = dio1IrqCount + 1;
}

// ─── E22 RF switch boot sequence ────────────────────────────
// Some carrier boards (Ebyte E22P series, see datasheet §4.2) need
// their EN pin held LOW for several seconds at power-up so the LDOs
// and PA bias can settle before RF traffic starts. After the hold,
// EN goes HIGH and stays there forever — never toggled by the radio
// path. Boards without an external switch (en_pin == -1) skip both
// steps entirely.
static uint32_t enLowStartedMs = 0;

static void rfSwitchEnLowAtBoot() {
    // Boards without a LoRa front end (e.g. ESP32-P4-Nano on day one)
    // list pin numbers for documentation but the module is not actually
    // wired — skip every RF-switch action so we don't drive a pin into
    // an unused circuit and don't pay the multi-second settle delay.
    if (!BOARD.has_lora_radio) return;
    if (BOARD.rf_switch.en_pin < 0) return;
    pinMode(BOARD.rf_switch.en_pin, OUTPUT);
    digitalWrite(BOARD.rf_switch.en_pin, LOW);
    enLowStartedMs = millis();
}

static void writeOutputPin(int8_t pin, bool high) {
    if (pin < 0) return;
    pinMode(pin, OUTPUT);
    digitalWrite(pin, high ? HIGH : LOW);
}

static void setTxLed(bool on) {
    if (BOARD.pin_lora_tx_led < 0) return;
    bool high = on ? BOARD.lora_tx_led_active_high
                   : !BOARD.lora_tx_led_active_high;
    writeOutputPin(BOARD.pin_lora_tx_led, high);
}

static void txLedInitAtBoot() {
    setTxLed(false);
}

#if defined(BOARD_RAK3401)
static Rak3401ReadyLed rak3401ReadyLed;
#endif

static void rak3401ReadyLedOffAtBoot() {
#if defined(BOARD_RAK3401)
    writeOutputPin(PIN_LED1, false);
#endif
}

static void startRak3401ReadyLedHeartbeat() {
#if defined(BOARD_RAK3401)
    // Briefly light the RAK19007 green user LED after radio init, then leave
    // it dark apart from the same 50 ms heartbeat once per minute.
    rak3401ReadyLed.begin(millis());
    writeOutputPin(PIN_LED1, rak3401ReadyLed.isLit());
#endif
}

static void updateRak3401ReadyLedHeartbeat() {
#if defined(BOARD_RAK3401)
    if (rak3401ReadyLed.update(millis())) {
        writeOutputPin(PIN_LED1, rak3401ReadyLed.isLit());
    }
#endif
}
static void rfSwitchEnHighAfterSettle() {
    if (!BOARD.has_lora_radio) return;
    if (BOARD.rf_switch.en_pin < 0) return;
    uint32_t elapsed = millis() - enLowStartedMs;
    if (elapsed < BOARD.rf_switch.en_low_hold_ms) {
        uint32_t remaining = BOARD.rf_switch.en_low_hold_ms - elapsed;
        // Feed the watchdog every second while we wait so the 30 s
        // task watchdog stays happy on long holds.
        while (remaining > 0) {
            uint32_t step = remaining > 1000 ? 1000 : remaining;
            delay(step);
            compatWdtReset();
            remaining -= step;
        }
    }
    digitalWrite(BOARD.rf_switch.en_pin, HIGH);
    delay(20);   // small post-rise settle before we hit the SPI bus
}

static void configureStaticGpios() {
    if (!BOARD.has_lora_radio) return;
    uint8_t count = BOARD.static_gpio_count;
    if (count > (sizeof(BOARD.static_gpios) / sizeof(BOARD.static_gpios[0]))) {
        count = sizeof(BOARD.static_gpios) / sizeof(BOARD.static_gpios[0]);
    }
    for (uint8_t i = 0; i < count; ++i) {
        const auto& gpio = BOARD.static_gpios[i];
        if (gpio.pin < 0) continue;
        pinMode(gpio.pin, OUTPUT);
        digitalWrite(gpio.pin, gpio.level_high ? HIGH : LOW);
    }
    RFFrontEnd::begin();
}

static void rfSwitchConfigureRadio() {
    // DIO2 + explicit RX/TX pins are independent — the Wio-SX1262 board uses
    // both: DIO2 drives the TX path internally while RXEN (an external GPIO)
    // gates the LNA on the RX path. Older boards (Heltec V3 / T3S3 / RAK3112)
    // only set dio2_as_rf_switch and leave rx_pin/tx_pin == -1, so the second
    // call becomes a no-op for them.
    if (BOARD.rf_switch.dio2_as_rf_switch) {
        int state = radio.setDio2AsRfSwitch(true);
        Serial.printf("[INFO] setDio2AsRfSwitch(true) -> %d\n", state);
    }
    if (BOARD.rf_switch.rx_pin >= 0 || BOARD.rf_switch.tx_pin >= 0) {
        uint32_t rx = BOARD.rf_switch.rx_pin >= 0
                          ? (uint32_t)BOARD.rf_switch.rx_pin
                          : RADIOLIB_NC;
        uint32_t tx = BOARD.rf_switch.tx_pin >= 0
                          ? (uint32_t)BOARD.rf_switch.tx_pin
                          : RADIOLIB_NC;
        radio.setRfSwitchPins(rx, tx);
        Serial.printf("[INFO] setRfSwitchPins(rx=%lu tx=%lu)\n",
                      (unsigned long)rx, (unsigned long)tx);
    }
}

bool startReceive();

// Every boosted-gain write goes through RxBoostControl::set so a failed
// write, rollback, or RX restart leaves rxBoost.fault set rather than a
// cached mode the chip may not be in. settleMs is a pause after standby.
static RxBoostControl::Result setRxBoostedGain(bool enabled, bool resumeRx,
                                               uint32_t settleMs = 0) {
    const auto result = RxBoostControl::set(
        rxBoost, enabled, resumeRx, (int16_t)RADIOLIB_ERR_NONE,
        [settleMs]() {
            const int16_t state = radio.standby();
            if (settleMs != 0) delay(settleMs);
            return state;
        },
        [](bool on) {
            const int16_t state = radio.setRxBoostedGainMode(on);
            Serial.printf("[INFO] setRxBoostedGainMode(%s) -> %d\n",
                          on ? "true" : "false", state);
            return state;
        },
        []() { return startReceive(); });
    if (result.standbyState != RADIOLIB_ERR_NONE) {
        Serial.printf("[RXBOOST] standby failed: %d\n", result.standbyState);
    }
    if (result.rollbackAttempted && result.rollbackState != RADIOLIB_ERR_NONE) {
        Serial.printf("[RXBOOST] rollback failed: %d\n", result.rollbackState);
    }
    if (result.rxRestartAttempted && !result.rxRestarted) {
        Serial.println("[RXBOOST] RX restart failed");
    }
    return result;
}

static void configureBoardRadioOptions() {
    if (BOARD.sx126x_current_limit_ma > 0) {
        int state = radio.setCurrentLimit(BOARD.sx126x_current_limit_ma);
        Serial.printf("[INFO] setCurrentLimit(%d mA) -> %d\n",
                      (int)BOARD.sx126x_current_limit_ma, state);
    }

    rxBoost = RxBoostControl::State();
    if (BOARD.sx126x_rx_boosted_gain) {
        // setup() starts RX after the config is applied.
        setRxBoostedGain(true, false);
    }

    if (BOARD.sx126x_register_patch) {
        int state = radio.applyRegisterPatch08B5();
        Serial.printf("[INFO] SX126x register patch 0x08B5 -> %d\n", state);
    }
}

// ─── Frame output ────────────────────────────────────────────
static void writeFrame(uint8_t cmd, const uint8_t* payload, uint16_t len,
                       bool toSerial, bool toTCP, bool toUart) {
    uint8_t buf[MAX_FRAME_SIZE];
    uint16_t i = 0;
    buf[i++] = PROTO_SYNC;
    buf[i++] = cmd;
    buf[i++] = len & 0xFF;
    buf[i++] = (len >> 8) & 0xFF;
    if (len > 0 && payload) {
        memcpy(buf + i, payload, len);
        i += len;
    }
    uint16_t crc = crc16_ccitt(buf + 1, 3 + len);
    buf[i++] = crc & 0xFF;
    buf[i++] = (crc >> 8) & 0xFF;

    if (toSerial) {
        // Skip Serial.flush(): on ESP32-S3 TinyUSB, flush blocks indefinitely
        // when the host stops reading from /dev/ttyACM. USB-CDC is buffered by
        // the stack and delivered asynchronously — not calling flush is the
        // recommended pattern and was identified as one cause of loop() hang
        // in v0.5.4.
        Serial.write(buf, i);
    }
    if (toTCP) {
        TCPServer::write(buf, i);
    }
    if (toUart && uartEnabled) {
        PROTO_UART.write(buf, i);
    }
}

// HWCDC (arduino-esp32 3.3.x) can leave written bytes in its TX ring buffer
// with nothing telling the USB Serial/JTAG FIFO to send them, so a reply sits
// on the modem until the next Serial write. Re-arming the IN_EMPTY interrupt
// alone does not release it; a FIFO flush does, as HWCDC::write() and
// HWCDC::flush() do. Kick the FIFO when bytes have been waiting too long.
#if defined(OPENHOP_HWCDC_TX_KICK)
static UsbTxStallWatch usbTxStallWatch(20);
#endif

static void kickStalledUsbSerialTx() {
#if defined(OPENHOP_HWCDC_TX_KICK)
    if (!usbTxStallWatch.update(Serial.availableForWrite(), millis())) return;
    usb_serial_jtag_ll_txfifo_flush();
    usb_serial_jtag_ll_ena_intr_mask(USB_SERIAL_JTAG_INTR_SERIAL_IN_EMPTY);
#endif
}

void sendFrame(uint8_t cmd, const uint8_t* payload, uint16_t len, TransportSource dest) {
    writeFrame(cmd, payload, len,
               dest == TransportSource::USB,
               dest == TransportSource::TCP,
               dest == TransportSource::UART);
}

void sendError(uint8_t errCode, TransportSource dest) {
    sendFrame(CMD_ERROR, &errCode, 1, dest);
}

void broadcastFrame(uint8_t cmd, const uint8_t* payload, uint16_t len) {
    // Async events (RX_PACKET, TX_DONE, TX_FAIL): fan out to every
    // active host transport so whichever one the controller is
    // listening on receives the event.
    writeFrame(cmd, payload, len,
               /*toSerial=*/true,
               /*toTCP=*/TCPServer::isClientReady(),
               /*toUart=*/uartEnabled);
}

// ─── Remote log → host (CMD_LOG_MSG) ─────────────────────────
// Sends the formatted line up the UART (when enabled) so the P4
// controller can aggregate sector logs in its central LogBuf.
// Always also lands on local Serial (USB-CDC) — operator at the
// console doesn't lose anything when logRemote is used.
//
// Levels: 0=INFO, 1=WARN, 2=ERR (matches LogBuf::Level on P4).
//
// Payload format on the wire (CMD_LOG_MSG = 0x80):
//   level(1) | text(N≤200, no NUL terminator)
static void logRemote(uint8_t level, const char* fmt, ...) {
    char text[200];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof(text)) n = sizeof(text) - 1;

    // Local USB-CDC mirror, prefixed so dual-port debugging matches
    // the dashboard's source labels.
    const char* tag = (level == 2) ? "ERR " : (level == 1) ? "WARN" : "INFO";
    Serial.printf("[%s] %s\n", tag, text);

    if (!uartEnabled) return;
    uint8_t frame[1 + (int)sizeof(text)];
    frame[0] = level;
    memcpy(frame + 1, text, (size_t)n);
    // Send only over UART — P4 is the consumer; USB host already
    // got the same line via the Serial.printf above. TCP path is
    // unused on T114 (has_network=false) so explicit .write below.
    {
        uint8_t buf[8 + sizeof(frame)];
        uint16_t i = 0;
        buf[i++] = PROTO_SYNC;
        buf[i++] = CMD_LOG_MSG;
        uint16_t len = (uint16_t)(1 + n);
        buf[i++] = len & 0xFF;
        buf[i++] = (len >> 8) & 0xFF;
        memcpy(buf + i, frame, len); i += len;
        uint16_t crc = crc16_ccitt(buf + 1, 3 + len);
        buf[i++] = crc & 0xFF;
        buf[i++] = (crc >> 8) & 0xFF;
        PROTO_UART.write(buf, i);
    }
}

#define LOG_R_INFO(...) logRemote(0, __VA_ARGS__)
#define LOG_R_WARN(...) logRemote(1, __VA_ARGS__)
#define LOG_R_ERR(...)  logRemote(2, __VA_ARGS__)

// ─── WIFI_STATUS response builder ───────────────────────────
// Payload: mode(1) ip(4,BE) port(2,LE) ssid_len(1) ssid(N) host_len(1) host(M)
static uint16_t buildWifiStatusPayload(uint8_t* out) {
    uint16_t i = 0;

    const bool ethHasIP = EthernetManager::hasIP();

    uint8_t mode;
    switch (WifiManager::getMode()) {
        case WifiManager::Mode::STA_CONNECTED:  mode = 2; break;
        case WifiManager::Mode::STA_CONNECTING: mode = 1; break;
        case WifiManager::Mode::AP_CONFIG:      mode = 3; break;
        default:                                mode = ethHasIP ? 2 : 0; break;
    }
    out[i++] = mode;

    IPAddress ip = WifiManager::isSTAConnected() ? WiFi.localIP()
                 : WifiManager::isAPActive()     ? WiFi.softAPIP()
                                                 : IPAddress((uint32_t)0);
    if (ip == IPAddress((uint32_t)0) && ethHasIP) {
        if (!ip.fromString(EthernetManager::getIPString())) {
            ip = IPAddress((uint32_t)0);
        }
    }
    out[i++] = ip[0];  // big-endian dotted quad
    out[i++] = ip[1];
    out[i++] = ip[2];
    out[i++] = ip[3];

    uint16_t port = WifiManager::getConfig().tcpPort;
    out[i++] = port & 0xFF;
    out[i++] = (port >> 8) & 0xFF;

    const char* ssid = ethHasIP && !WifiManager::isSTAConnected() && !WifiManager::isAPActive()
        ? "ethernet"
        : WifiManager::getSSID();
    uint8_t ssid_len = ssid ? (uint8_t)strnlen(ssid, 32) : 0;
    out[i++] = ssid_len;
    if (ssid_len) { memcpy(out + i, ssid, ssid_len); i += ssid_len; }

    const char* host = WifiManager::getHostname();
    uint8_t host_len = host ? (uint8_t)strnlen(host, 32) : 0;
    if (host_len > 32) host_len = 32;
    out[i++] = host_len;
    if (host_len) { memcpy(out + i, host, host_len); i += host_len; }

    return i;
}

// ─── SET_WIFI payload parser ────────────────────────────────
// Layout: ssid_len(1) ssid(N) pass_len(1) pass(M) port(2,LE)
//         tok_len(1) tok(K) [host_len(1) host(H)]
// Only meaningful when the firmware actually has a Wi-Fi stack;
// the nRF52 build (Heltec T114) doesn't, so the parser is gone
// from the binary entirely.
#ifdef ARDUINO_ARCH_ESP32
static bool parseSetWifi(const uint8_t* p, uint16_t len, WifiManager::Config& out) {
    out = WifiManager::getConfig();   // preserve static IP settings by default
    uint16_t i = 0;

    if (i + 1 > len) return false;
    uint8_t slen = p[i++];
    if (slen == 0 || slen > 32 || i + slen > len) return false;
    out.ssid = String((const char*)(p + i), slen);
    i += slen;

    if (i + 1 > len) return false;
    uint8_t plen = p[i++];
    if (plen > 64 || i + plen > len) return false;
    out.password = plen ? String((const char*)(p + i), plen) : String();
    i += plen;

    if (i + 2 > len) return false;
    uint16_t port = p[i] | ((uint16_t)p[i+1] << 8);
    i += 2;
    if (port == 0) return false;
    out.tcpPort = port;

    if (i + 1 > len) return false;
    uint8_t tlen = p[i++];
    if (tlen > 64 || i + tlen > len) return false;
    out.tcpToken = tlen ? String((const char*)(p + i), tlen) : String();
    i += tlen;

    if (i < len) {
        if (i + 1 > len) return false;
        uint8_t hlen = p[i++];
        if (hlen > 32 || i + hlen > len) return false;
        out.hostname = hlen ? String((const char*)(p + i), hlen) : String();
        i += hlen;
    }

    if (i != len) return false;

    out.useStaticIP = false;   // USB provisioning = DHCP only
    return true;
}
#endif

// ─── Radio configuration ────────────────────────────────────
bool applyConfig(const RadioConfig& cfg) {
    // Invalidate before the first mutation: a partial apply must prohibit TX.
    radioTxReady = false;
    int state = radio.standby();
    if (state != RADIOLIB_ERR_NONE) return false;

    state = radio.setFrequency(cfg.freq_hz / 1e6f);
    if (state != RADIOLIB_ERR_NONE) return false;

    state = radio.setBandwidth(cfg.bandwidth_hz / 1000.0f);
    if (state != RADIOLIB_ERR_NONE) return false;

    state = radio.setSpreadingFactor(cfg.sf);
    if (state != RADIOLIB_ERR_NONE) return false;

    state = radio.setCodingRate(cfg.cr);
    if (state != RADIOLIB_ERR_NONE) return false;

    // Board-specific RadioLib/SX1262 command-power ceiling. External PA gain
    // is antenna-side output and must not be passed to setOutputPower().
    int8_t pwr = cfg.power_dbm;
    if (pwr > BOARD.max_tx_power_dbm) pwr = BOARD.max_tx_power_dbm;
    int currentLimitBefore = (int)radio.getCurrentLimit();
    const uint8_t rampSetting = BOARD.pa_ramp_time_us == 1700
        ? RADIOLIB_SX126X_PA_RAMP_1700U : 0;
    state = applyOutputPowerAndRamp(radio, pwr, rampSetting);
    int currentLimitAfter = (int)radio.getCurrentLimit();
    LOG_R_INFO("applyConfig board=%s fw=%s pwr_req=%d pwr=%d max=%d setOutputPower=%d ocp_before=%dmA ocp_after=%dmA",
               BOARD.name, fwVersion.c_str(), (int)cfg.power_dbm, (int)pwr,
               (int)BOARD.max_tx_power_dbm, state, currentLimitBefore,
               currentLimitAfter);
    if (state != RADIOLIB_ERR_NONE) return false;

    state = radio.setPaRampTime(RADIOLIB_SX126X_PA_RAMP_3400U);
    if (state != RADIOLIB_ERR_NONE) return false;

    state = radio.setSyncWord(cfg.syncword);
    if (state != RADIOLIB_ERR_NONE) return false;

    state = radio.setPreambleLength(cfg.preamble_len);
    if (state != RADIOLIB_ERR_NONE) return false;

    if (radio.explicitHeader() != RADIOLIB_ERR_NONE) return false;
    if (radio.setCRC(1) != RADIOLIB_ERR_NONE) return false;
    if (radio.invertIQ(false) != RADIOLIB_ERR_NONE) return false;

    // Auto-LDRO mirrors openHop Core sx1262_wrapper.py — without this,
    // SF11/SF12 presets are modulation-incompatible with openHop Core.
    if (radio.autoLDRO() != RADIOLIB_ERR_NONE) return false;
    radioTxReady = true;

    // Push the live config to the TFT cache so the next status
    // refresh shows what the radio is actually running.
    oled.setRadioInfo(cfg.freq_hz, cfg.sf, cfg.bandwidth_hz, cfg.cr, pwr,
                     status.last_rssi, status.last_snr);
    return true;
}

bool startReceive() {
    // Hard standby blocks every code path that would put the
    // radio into RX. The flag is cleared by CMD_RADIO_RESUME
    // which re-runs applyConfig() and then calls this function
    // again with radioStandby=false.
    if (radioStandby) return true;
    RFFrontEnd::prepareReceive();
    return radio.startReceive() == RADIOLIB_ERR_NONE;
}

// ─── Handle received LoRa packet ────────────────────────────
void handleLoRaRx() {
    int len = radio.getPacketLength();
    if (len <= 0 || len > MAX_LORA_PAYLOAD) {
        startReceive();
        return;
    }

    uint8_t rxBuf[MAX_LORA_PAYLOAD];
    int state = radio.readData(rxBuf, len);
    if (state != RADIOLIB_ERR_NONE) {
        status.crc_errors++;
        startReceive();
        return;
    }

    int16_t rssi = (int16_t)radio.getRSSI();
    int16_t snr  = (int16_t)(radio.getSNR() * 10.0f);
    int16_t signal_rssi = rssi;

    status.rx_count++;
    status.last_rssi = rssi;
    status.last_snr  = snr;

    // TFT cache — display the freshest received-packet quality
    // alongside the rest of the radio state on the next status
    // refresh. Config fields stay at whatever applyConfig set.
    oled.setRadioInfo(currentConfig.freq_hz, currentConfig.sf,
                     currentConfig.bandwidth_hz, currentConfig.cr,
                     currentConfig.power_dbm,
                     rssi, snr);

    uint8_t rxPayload[6 + MAX_LORA_PAYLOAD];
    rxPayload[0] = rssi & 0xFF;
    rxPayload[1] = (rssi >> 8) & 0xFF;
    rxPayload[2] = snr & 0xFF;
    rxPayload[3] = (snr >> 8) & 0xFF;
    rxPayload[4] = signal_rssi & 0xFF;
    rxPayload[5] = (signal_rssi >> 8) & 0xFF;
    memcpy(rxPayload + 6, rxBuf, len);

    lastPacketTime = millis();
    startReceive();

    // Only broadcast the frame AFTER we startReceive() so we don't delay being ready for the next RX packet.
    broadcastFrame(CMD_RX_PACKET, rxPayload, 6 + len);
}

// ─── RF requests ────────────────────────────────────────────
// Switching the FEM LNA or PA mid-packet would corrupt the frame on air, and
// an RX boost write has to drop the radio to standby, so a SET_FEM_STATE or
// SET_RX_BOOST that arrives during a reception waits for it to finish
// instead of being rejected. TX needs no check here: TX_REQUEST holds the
// loop until TX_DONE, so a request sent during TX is read after it.
static constexpr uint8_t RF_REQUEST_QUEUE_DEPTH = 4;
struct RfRequestSource {
    TransportSource transport;
    uint32_t tcpGeneration;
};
static RfRequests::Queue<RfRequestSource, RF_REQUEST_QUEUE_DEPTH> rfRequests;

static bool isRfRequestCurrent(const RfRequestSource& src) {
    return src.transport != TransportSource::TCP ||
           TCPServer::isConnectionCurrent(src.tcpGeneration);
}

static void answerFemRequest(const RfRequests::Request<RfRequestSource>& req) {
    RFFrontEnd::FemState fem;
    if (req.kind == RfRequests::Kind::Set) {
        if (!RFFrontEnd::setFemState(req.apply, req.value, false, fem)) {
            sendError(ERR_UNSUPPORTED, req.src.transport);
            return;
        }
    } else {
        fem = RFFrontEnd::getFemState();
    }
    uint8_t buf[2] = { fem.capability, fem.value };
    sendFrame(CMD_FEM_STATE_RESP, buf, sizeof(buf), req.src.transport);
}

static void answerRxBoostRequest(const RfRequests::Request<RfRequestSource>& req) {
    const RxBoostControl::Reply reply = req.kind == RfRequests::Kind::Set
        ? RxBoostControl::replyFor(
              rxBoost, setRxBoostedGain(req.value != 0, !radioStandby).outcome)
        : RxBoostControl::replyForGet(rxBoost);
    if (reply.error != 0) {
        sendError(reply.error, req.src.transport);
        return;
    }
    sendFrame(CMD_RX_BOOST_RESP, &reply.enabled, 1, req.src.transport);
}

static void answerRfRequest(const RfRequests::Request<RfRequestSource>& req) {
    // Cancel before RF mutation as well as before sending any reply. The TCP
    // slot may already belong to a different, possibly unauthenticated client.
    if (!isRfRequestCurrent(req.src)) return;
    if (req.kind == RfRequests::Kind::Error) {
        sendError(req.value, req.src.transport);
    } else if (req.target == RfRequests::Target::Fem) {
        answerFemRequest(req);
    } else {
        answerRxBoostRequest(req);
    }
}

static void discardStaleRfRequests() {
    rfRequests.discardIf([](const RfRequests::Request<RfRequestSource>& req) {
        return !isRfRequestCurrent(req.src);
    });
}

static void processRfRequests() {
    discardStaleRfRequests();
    if (rfRequests.size() == 0) return;
    rfRequests.drain(
        []() { return !radioStandby && isReceivingPacket(); },
        answerRfRequest,
        [](const RfRequests::Request<RfRequestSource>& req) {
            return req.src.transport != TransportSource::TCP ||
                   TCPServer::canQueueResponse();
        });
}

static void submitRfRequest(RfRequests::Kind kind, RfRequests::Target target,
                            uint8_t apply, uint8_t value, TransportSource src) {
    const RfRequestSource origin{src, src == TransportSource::TCP
        ? TCPServer::connectionGeneration() : 0};
    if (!isRfRequestCurrent(origin)) return;
    discardStaleRfRequests();
    if (!rfRequests.push({ kind, target, apply, value, origin })) {
        sendError(ERR_RADIO_BUSY, src);
        return;
    }
    processRfRequests();
}

// ─── Host command dispatch ──────────────────────────────────
void processHostCommand(uint8_t cmd, const uint8_t* payload, uint16_t len,
                        TransportSource src) {
    // Any successfully-processed host frame counts toward OTA sanity.
    OTAManager::notifyValidFrame();

    // Boards without a LoRa radio, or boards where SX1262 init failed,
    // ack the non-radio commands (PING, GET_VERSION, GET_WIFI, AUTH, …)
    // but refuse anything that would touch the SX1262. The host can still
    // probe the modem and configure Wi-Fi via the existing flow.
    if (!BOARD.has_lora_radio || !radioReady) {
        switch (cmd) {
        case CMD_TX_REQUEST:  case CMD_SET_CONFIG:  case CMD_GET_CONFIG:
        case CMD_GET_RF_CAPS: case CMD_SET_AGC_INTERVAL: case CMD_GET_AGC_INTERVAL:
        case CMD_SET_FEM_STATE: case CMD_GET_FEM_STATE:
        case CMD_SET_RX_BOOST: case CMD_GET_RX_BOOST:
        case CMD_STATUS_REQ:  case CMD_NOISE_REQ:   case CMD_CAD_REQUEST:
        case CMD_RX_START:    case CMD_SET_CAD_PARAMS:
            sendError(ERR_NO_RADIO, src);
            return;
        default:
            break;  // PING / GET_VERSION / WiFi / AUTH stay live
        }
    }

    switch (cmd) {

    case CMD_TX_REQUEST: {
        if (!radioTxReady) {
            sendError(ERR_INVALID_CONFIG, src);
            break;
        }
        if (len == 0 || len > MAX_LORA_PAYLOAD) {
            sendError(ERR_PAYLOAD_TOO_BIG, src);
            break;
        }
        // Reception guard, independent of auto-CAD: a frame being received
        // is authoritative — refuse rather than trample it. The radio stays
        // untouched (standby or startReceive() here would abort the frame);
        // its terminal IRQ delivers it to the host, and the host retries the
        // TX within its LBT budget on ERR_CHANNEL_BUSY.
        if (isReceivingPacket()) {
            sendError(ERR_CHANNEL_BUSY, src);
            break;
        }
        // v0.5.7: non-blocking TX with our own timeout.
        // The previous radio.transmit() was synchronous and could wait
        // indefinitely when SX1262 lost the TX_DONE IRQ (observed after CAD
        // timeouts), which in turn blocked loop() long enough for the 30 s
        // task watchdog to reboot the firmware every minute.
        isTxActive = true;

        // ─── Auto-CAD before TX (when enabled by controller) ──
        // Up to CAD_AUTO_RETRIES of CAD-with-backoff. If the
        // channel is busy after every retry, we bail with
        // ERR_CHANNEL_BUSY instead of trampling a neighbour.
        // Local decision (lowest latency vs P4-managed equivalent).
        // All channel checks run BEFORE the standby that stages the
        // TX: standby() aborts an in-progress reception, so the old
        // order destroyed the very reception it was about to probe.
        if (autoCadEnabled) {
            // 2 retries (3 scans total) + tightened jitter caps
            // worst-case main-loop blocking around ~750 ms.
            // Important because the loop also drains the UART RX
            // ring — at 921600 baud the controller can push
            // ~46 KB/s and our SERIAL_BUFFER_SIZE is 512 B.
            constexpr uint8_t  CAD_AUTO_RETRIES   = 2;
            constexpr uint32_t CAD_TIMEOUT_MS     = 200;   // worst-case SF12 ≈ 100 ms
            bool channel_clear = false;
            bool reception_busy = false;
            for (uint8_t attempt = 0; attempt < CAD_AUTO_RETRIES; attempt++) {
                // Passive guard first: a latched in-progress reception
                // is authoritative — return busy without a scan, standby,
                // or RX restart that would abort/discard the frame.
                if (isReceivingPacket()) {
                    reception_busy = true;
                    break;
                }
                ChannelScanConfig_t cfg = {};
                cfg.cad.symNum    = cadSymNum;
                cfg.cad.detPeak   = cadDetPeak;
                cfg.cad.detMin    = cadDetMin;
                cfg.cad.exitMode  = cadExitMode;
                cfg.cad.irqFlags  = RADIOLIB_IRQ_CAD_DEFAULT_FLAGS;
                cfg.cad.irqMask   = RADIOLIB_IRQ_CAD_DEFAULT_MASK;
                dio1Flag = false;
                if (radio.startChannelScan(cfg) != RADIOLIB_ERR_NONE) {
                    dio1Flag = false;
                    break;
                }
                uint32_t cad_t0 = millis();
                uint16_t irq = 0;
                while ((millis() - cad_t0) < CAD_TIMEOUT_MS) {
                    irq = radio.getIrqFlags();
                    if (irq & RADIOLIB_SX126X_IRQ_CAD_DONE) break;
                    compatWdtReset();
                    delay(2);
                }
                radio.clearIrqFlags(RADIOLIB_SX126X_IRQ_CAD_DONE |
                                    RADIOLIB_SX126X_IRQ_CAD_DETECTED);
                dio1Flag = false;
                // A stale RX_DONE software flag must never count as CAD
                // completion. Only the chip's CAD_DONE flag proves the scan
                // finished and makes a clear/busy verdict meaningful.
                if (!(irq & RADIOLIB_SX126X_IRQ_CAD_DONE)) break;
                bool busy = (irq & RADIOLIB_SX126X_IRQ_CAD_DETECTED) != 0;
                if (!busy) { channel_clear = true; break; }
                // Random backoff 50-200 ms to prevent step-locking with
                // another sector that retried at the same time. (The old
                // delay(20 + (millis() & 0x1F)) waited 20-51 ms despite
                // its comment; micros() is the jitter source because
                // Arduino random() is unseeded — and identical — on the
                // nRF52 targets.)
                delay(50 + (micros() % 150));
            }
            // The passive guard already answered without changing radio
            // state; leave RX and its terminal IRQ untouched for loop().
            if (reception_busy) {
                isTxActive = false;
                sendError(ERR_CHANNEL_BUSY, src);
                break;
            }
            if (!channel_clear) {
                LOG_R_WARN("auto-CAD: channel busy after retries, abort TX");
                isTxActive = false;
                sendError(ERR_CHANNEL_BUSY, src);
                startReceive();
                break;
            }
        }

        radio.standby();
        delay(1);

        // If the operator enabled the V4.3 external RX LNA, it must be
        // treated as an RX-only state. Restore CTX HIGH before TX so the
        // KCT8103L front-end leaves the receive-LNA path.
        RFFrontEnd::prepareTransmit();

        dio1Flag = false;
        uint32_t irqStart = dio1IrqCount;
        setTxLed(true);
        int state = radio.startTransmit((uint8_t*)payload, len);
        LOG_R_INFO("TX_REQUEST len=%u src=%u state=%d",
                   (unsigned)len, (unsigned)src, state);
        if (state != RADIOLIB_ERR_NONE) {
            LOG_R_ERR("startTransmit() failed, state=%d", state);
            isTxActive = false;
            radio.finishTransmit();
            setTxLed(false);
            sendError(ERR_TX_TIMEOUT, src);
            startReceive();
            break;
        }

        // Worst-case airtime for SF12/BW7.8k at 255 B ≈ 20 s, but the
        // sector controller upstream caps a per-sector slot at ~4 s.
        // Aligning closely (4500 ms) so a wedged-radio LOG_R_ERR
        // ("hard timeout") still reaches the controller right after
        // its own TIMEOUT log — useful for distinguishing "modem is
        // stuck waiting on DIO1" from "modem finished but TX_DONE
        // didn't make it back through UART".
        const uint32_t TX_TIMEOUT_MS = 4500;
        uint32_t txStart = millis();
        while (!dio1Flag && (millis() - txStart) < TX_TIMEOUT_MS) {
            compatWdtReset();   // keep watchdog happy while we poll
            delay(2);
        }

        bool txOk = dio1Flag;
        radio.finishTransmit();
        setTxLed(false);
        dio1Flag = false;
        isTxActive = false;
        lastPacketTime = millis();
#if defined(BOARD_STATION_G2) || defined(BOARD_STATION_G3)
        lastTxCompleteMs = lastPacketTime;
#endif

        if (txOk) {
            status.tx_count++;
            uint32_t airtime_us = radio.getTimeOnAir(len);
            uint8_t resp[4];
            resp[0] = airtime_us & 0xFF;
            resp[1] = (airtime_us >> 8) & 0xFF;
            resp[2] = (airtime_us >> 16) & 0xFF;
            resp[3] = (airtime_us >> 24) & 0xFF;
            sendFrame(CMD_TX_DONE, resp, 4, src);
            LOG_R_INFO("TX_DONE airtime=%lu us, sent via src=%u",
                       (unsigned long)airtime_us, (unsigned)src);
        } else {
            // Hard TX timeout — the SX1262 is likely stuck in a bad state.
            // Rebuild from scratch: standby → re-apply full config → RX.
            LOG_R_ERR("TX hard timeout (%u bytes, dio1_delta=%lu) — resetting radio",
                      (unsigned)len, (unsigned long)(dio1IrqCount - irqStart));
            radio.standby();
            delay(5);
            applyConfig(currentConfig);
            sendError(ERR_TX_TIMEOUT, src);
        }
        startReceive();
        break;
    }

    case CMD_CAD_REQUEST: {
        // Passive guard first: a reception in progress IS a busy verdict,
        // and the standby below would abort the very frame this request is
        // probing for. Answer busy without touching the radio — the frame's
        // terminal IRQ will deliver it to the host.
        if (isReceivingPacket()) {
            uint8_t result[1] = {1};
            sendFrame(CMD_CAD_RESP, result, 1, src);
            break;
        }
        // v0.5.8: non-blocking CAD with our own timeout.
        // The previous radio.scanChannel() was synchronous and would block
        // until CAD_DONE IRQ arrived. When SX1262 dropped that IRQ (first
        // scan after setCAD, or generally unreliable behaviour at SF8/BW62k)
        // loopTask sat in scanChannel for tens of seconds without feeding
        // the task watchdog — reboot cycle every ~60 s.
        radio.standby();
        delay(1);

        dio1Flag = false;
        int state;
        if (cadCustom) {
            // v0.5.9: IRQ flags & mask MUST be set — zero-initialised cfg
            // made RadioLib call setDioIrqParams(0, 0), so CAD_DONE/DETECTED
            // never routed to DIO1 and our dio1Flag polling always timed
            // out. That turned every CAD into ERR_CAD_FAILED.
            ChannelScanConfig_t cfg = {};
            cfg.cad.symNum   = cadSymNum;
            cfg.cad.detPeak  = cadDetPeak;
            cfg.cad.detMin   = cadDetMin;
            cfg.cad.exitMode = cadExitMode;
            cfg.cad.timeout  = 0;
            cfg.cad.irqFlags = RADIOLIB_IRQ_CAD_DEFAULT_FLAGS;
            cfg.cad.irqMask  = RADIOLIB_IRQ_CAD_DEFAULT_MASK;
            state = radio.startChannelScan(cfg);
        } else {
            state = radio.startChannelScan();   // overload already sets flags
        }

        if (state != RADIOLIB_ERR_NONE) {
            dio1Flag = false;
            sendError(ERR_CAD_FAILED, src);
            startReceive();
            break;
        }

        // 500 ms easily covers a legitimate CAD scan at any SF+symNum we use.
        const uint32_t CAD_TIMEOUT_MS = 500;
        uint32_t cadStart = millis();
        uint16_t cadIrq = 0;
        while ((millis() - cadStart) < CAD_TIMEOUT_MS) {
            cadIrq = radio.getIrqFlags();
            if (cadIrq & RADIOLIB_SX126X_IRQ_CAD_DONE) break;
            compatWdtReset();
            delay(1);
        }

        if (!(cadIrq & RADIOLIB_SX126X_IRQ_CAD_DONE)) {
            // CAD_DONE never fired — treat as failure and clean up the chip
            // before the next request. Don't block the repeater's LBT
            // forever; reporting failure lets the host decide.
            LOG_R_WARN("CAD IRQ timeout — resetting radio");
            radio.standby();
            delay(5);
            applyConfig(currentConfig);
            dio1Flag = false;
            sendError(ERR_CAD_FAILED, src);
            startReceive();
            break;
        }

        radio.clearIrqFlags(RADIOLIB_SX126X_IRQ_CAD_DONE |
                            RADIOLIB_SX126X_IRQ_CAD_DETECTED);
        dio1Flag = false;
        uint8_t result[1];
        result[0] = (cadIrq & RADIOLIB_SX126X_IRQ_CAD_DETECTED) ? 1 : 0;
        sendFrame(CMD_CAD_RESP, result, 1, src);
        // Back to RX right away: the scan parked the radio in standby, and
        // the host probes every ~200 ms for its whole LBT budget — without
        // this the modem is deaf between probes, so it can neither receive
        // the traffic it is deferring to nor arm the passive guard above.
        startReceive();
        break;
    }

    case CMD_SET_CAD_PARAMS: {
        if (len != 4) {
            sendError(ERR_INVALID_CONFIG, src);
            break;
        }
        cadSymNum   = payload[0];
        cadDetPeak  = payload[1];
        cadDetMin   = payload[2];
        cadExitMode = payload[3];
        cadCustom   = true;

        // Ack before letting the chip settle. A blocking primer scan here
        // was attempted in an earlier v0.5.5 draft and itself hung — the
        // SX1262 can miss CAD_DONE during the regs-write window and leave
        // scanChannel() waiting forever. A short settle delay is enough
        // for the register write to commit; the first real CAD_REQUEST
        // from the host will then behave normally.
        sendFrame(CMD_CAD_PARAMS_RESP, payload, 4, src);
        delay(30);
        break;
    }

    case CMD_RX_START: {
        startReceive();
        sendFrame(CMD_RX_STARTED, nullptr, 0, src);
        break;
    }

    case CMD_SET_CONFIG: {
        if (len != sizeof(RadioConfig)) {
            sendError(ERR_INVALID_CONFIG, src);
            break;
        }
        memcpy(&currentConfig, payload, sizeof(RadioConfig));
        LOG_R_INFO("SET_CONFIG recv src=%u board=%s fw=%s freq=%lu bw=%lu sf=%u cr=%u pwr_req=%d sync=0x%04X pre=%u",
                   (unsigned)src, BOARD.name, fwVersion.c_str(),
                   (unsigned long)currentConfig.freq_hz,
                   (unsigned long)currentConfig.bandwidth_hz,
                   (unsigned)currentConfig.sf, (unsigned)currentConfig.cr,
                   (int)currentConfig.power_dbm,
                   (unsigned)currentConfig.syncword,
                   (unsigned)currentConfig.preamble_len);
        if (applyConfig(currentConfig)) {
            sendFrame(CMD_CONFIG_RESP, (uint8_t*)&currentConfig, sizeof(RadioConfig), src);
            startReceive();
        } else {
            sendError(ERR_INVALID_CONFIG, src);
        }
        break;
    }

    case CMD_GET_CONFIG: {
        sendFrame(CMD_CONFIG_RESP, (uint8_t*)&currentConfig, sizeof(RadioConfig), src);
        break;
    }

    case CMD_GET_RF_CAPS: {
        uint32_t bits = RF_CAP_AGC | RF_CAP_RX_BOOSTED_GAIN;
        const RFFrontEnd::FemState fem = RFFrontEnd::getFemState();
        if ((fem.capability & FEM_STATE_RX_LNA) != 0) bits |= RF_CAP_FEM_RX_LNA;
        if ((fem.capability & FEM_STATE_TX_PA) != 0) bits |= RF_CAP_FEM_TX_PA;
        uint8_t buf[4];
        memcpy(buf, &bits, sizeof(buf));
        sendFrame(CMD_RF_CAPS_RESP, buf, sizeof(buf), src);
        break;
    }

    case CMD_GET_AGC_INTERVAL: {
        uint16_t sec = RFFrontEnd::getAgcResetIntervalSec();
        uint8_t buf[2];
        memcpy(buf, &sec, sizeof(buf));
        sendFrame(CMD_AGC_INTERVAL_RESP, buf, sizeof(buf), src);
        break;
    }

    case CMD_SET_AGC_INTERVAL: {
        if (len != sizeof(uint16_t)) {
            sendError(ERR_INVALID_CONFIG, src);
            break;
        }
        if (isTxActive) {
            sendError(ERR_RADIO_BUSY, src);
            break;
        }
        uint16_t sec = 0;
        memcpy(&sec, payload, sizeof(sec));
        if (sec > RFFrontEnd::MAX_AGC_RESET_INTERVAL_SEC) {
            sendError(ERR_INVALID_CONFIG, src);
            break;
        }
        if (!RFFrontEnd::setAgcResetIntervalSec(sec, false)) {
            sendError(ERR_UNSUPPORTED, src);
            break;
        }
        agcMaintenanceSchedule.recordAttempt(millis());
        uint8_t buf[2];
        sec = RFFrontEnd::getAgcResetIntervalSec();
        memcpy(buf, &sec, sizeof(buf));
        sendFrame(CMD_AGC_INTERVAL_RESP, buf, sizeof(buf), src);
        break;
    }

    case CMD_GET_FEM_STATE:
        submitRfRequest(RfRequests::Kind::Get, RfRequests::Target::Fem, 0, 0, src);
        break;

    case CMD_SET_FEM_STATE:
        if (len != 2) {
            submitRfRequest(RfRequests::Kind::Error, RfRequests::Target::Fem,
                            0, ERR_INVALID_CONFIG, src);
            break;
        }
        submitRfRequest(RfRequests::Kind::Set, RfRequests::Target::Fem,
                        payload[0], payload[1], src);
        break;

    case CMD_GET_RX_BOOST:
        submitRfRequest(RfRequests::Kind::Get, RfRequests::Target::RxBoost, 0, 0, src);
        break;

    case CMD_SET_RX_BOOST:
        if (len != 1 || (payload[0] != 0 && payload[0] != 1)) {
            submitRfRequest(RfRequests::Kind::Error, RfRequests::Target::RxBoost,
                            0, ERR_INVALID_CONFIG, src);
            break;
        }
        submitRfRequest(RfRequests::Kind::Set, RfRequests::Target::RxBoost,
                        0, payload[0], src);
        break;

    case CMD_STATUS_REQ: {
        const RuntimeStats::Snapshot live = RuntimeStats::capture();
        status = live.status;
        sendFrame(CMD_STATUS_RESP, (uint8_t*)&status, sizeof(StatusResp), src);
        break;
    }

    case CMD_NOISE_REQ: {
        int16_t nf = (int16_t)(noiseFloor * 10.0f);
        uint8_t resp[2];
        resp[0] = nf & 0xFF;
        resp[1] = (nf >> 8) & 0xFF;
        sendFrame(CMD_NOISE_RESP, resp, 2, src);
        break;
    }

    case CMD_GET_WIFI: {
        uint8_t buf[200];
        uint16_t n = buildWifiStatusPayload(buf);
        sendFrame(CMD_WIFI_STATUS, buf, n, src);
        break;
    }

    case CMD_SET_WIFI: {
#ifndef ARDUINO_ARCH_ESP32
        sendError(ERR_INVALID_CMD, src);   // no Wi-Fi stack on this build
        break;
#else
        // Remote provisioning over USB — eliminates the need to physically
        // connect to the Heltec's AP portal.
        WifiManager::Config newCfg;
        if (!parseSetWifi(payload, len, newCfg)) {
            sendError(ERR_INVALID_WIFI, src);
            break;
        }

        // Ack with the pending config so the host can log it BEFORE reboot.
        WifiManager::saveConfig(newCfg);
        uint8_t buf[200];
        uint16_t n = buildWifiStatusPayload(buf);
        sendFrame(CMD_WIFI_STATUS, buf, n, src);

        if (src == TransportSource::USB) Serial.flush();
        delay(200);
        ESP.restart();
        break;  // unreached
#endif
    }

    case CMD_GET_VERSION: {
        const char* v = fwVersion.c_str();
        sendFrame(CMD_VERSION_RESP, (const uint8_t*)v, (uint16_t)strlen(v), src);
        break;
    }

    case CMD_GET_DEBUG: {
        // Snapshot for crash-loop diagnosis without a serial cable.
        // Layout: reset_reason(1B) | uptime_ms(4B LE) | free_heap(4B)
        //         | min_free_heap(4B) | last_loop_us(4B)
        uint8_t buf[17];
        buf[0] = (uint8_t)compatResetReason();
        uint32_t up_ms     = millis();
        uint32_t freeHeap  = compatFreeHeap();
        uint32_t minHeap   = compatMinFreeHeap();
        memcpy(&buf[1],  &up_ms,    4);
        memcpy(&buf[5],  &freeHeap, 4);
        memcpy(&buf[9],  &minHeap,  4);
        memcpy(&buf[13], &maxLoopUs, 4);
        sendFrame(CMD_DEBUG_RESP, buf, sizeof(buf), src);
        break;
    }

    case CMD_PING: {
        sendFrame(CMD_PONG, nullptr, 0, src);
        break;
    }

    case CMD_SET_AUTO_CAD: {
        // Enables/disables on-modem auto-CAD: when on, every
        // CMD_TX_REQUEST runs a CAD scan (with backoff retries)
        // before startTransmit. Setting persisted in LittleFS so
        // it survives modem reboot independent of the controller.
        if (len < 1) { sendError(ERR_INVALID_CMD, src); break; }
        bool on = payload[0] != 0;
        autoCadEnabled = on;
#if defined(BOARD_HELTEC_T114)
        NodeState::setAutoCad(on);
#endif
        LOG_R_INFO("auto-CAD %s", on ? "ON" : "OFF");
        uint8_t status = 0;
        sendFrame(CMD_SET_AUTO_CAD_RESP, &status, 1, src);
        break;
    }
    case CMD_SET_DISPLAY_NAME: {
        // Controller pushes the per-sector display name (≤ 16 ASCII
        // bytes). Stored in the OledDisplay instance + LittleFS so
        // the modem keeps it across reboots.
        char buf[24] = {0};
        uint16_t copy = len < sizeof(buf) - 1 ? len : sizeof(buf) - 1;
        memcpy(buf, payload, copy);
        oled.setDisplayName(buf);
#if defined(BOARD_HELTEC_T114)
        NodeState::setDisplayName(buf);
#endif
        LOG_R_INFO("display name → '%s'", buf);
        uint8_t status = 0;
        sendFrame(CMD_SET_DISPLAY_NAME_RESP, &status, 1, src);
        break;
    }
    case CMD_RADIO_STANDBY: {
        RFFrontEnd::prepareStandby();
        radio.standby();
        radioStandby = true;
        oled.setStandby(true);
#if defined(BOARD_HELTEC_T114)
        NodeState::setStandby(true);
#endif
        LOG_R_INFO("radio STANDBY");
        uint8_t status = 0;
        sendFrame(CMD_RADIO_STANDBY_RESP, &status, 1, src);
        break;
    }
    case CMD_RADIO_RESUME: {
        radioStandby = false;
        oled.setStandby(false);
#if defined(BOARD_HELTEC_T114)
        NodeState::setStandby(false);
#endif
        bool ok = applyConfig(currentConfig) && startReceive();
        LOG_R_INFO("radio RESUME (ok=%d)", (int)ok);
        uint8_t status = ok ? 0 : 1;
        sendFrame(CMD_RADIO_RESUME_RESP, &status, 1, src);
        break;
    }
    case CMD_ENTER_BOOTLOADER: {
#ifdef NRF52_SERIES
        // Preserve the protocol command's established Adafruit USB bootloader
        // transition (GPREGRET 0x57), but let the BSP perform the shutdown and
        // reset sequence rather than writing GPREGRET directly. The tested RAK
        // bootloader exposes serial DFU, not a UF2 mass-storage disk.
        sendFrame(CMD_PONG, nullptr, 0, src);
        LOG_R_INFO("ENTER_BOOTLOADER requested — entering USB serial DFU bootloader");
        delay(100);
        BootloaderManager::enterUf2Dfu();
#else
        sendError(ERR_INVALID_CMD, src);
#endif
        break;
    }

    // ─── OTA (skeleton — flash writer not yet implemented) ───
    // Wire format and orchestration on the controller side are
    // ready; the actual nRF52 dual-bank flash writer + bootloader
    // settings page commit needs a sacrificial-board test pass
    // before going live. Every handler below answers with
    // ERR_OTA_UNSUPPORTED so an over-eager controller doesn't
    // brick a modem trying to push bytes into nowhere.
    case CMD_OTA_BEGIN: {
        LOG_R_WARN("OTA_BEGIN received — flash writer not implemented");
        uint8_t status = 3;   // unsupported
        sendFrame(CMD_OTA_BEGIN_RESP, &status, 1, src);
        break;
    }
    case CMD_OTA_CHUNK: {
        uint8_t status = 1;   // bad_offset (no session active)
        sendFrame(CMD_OTA_CHUNK_RESP, &status, 1, src);
        break;
    }
    case CMD_OTA_VERIFY: {
        uint8_t resp[1 + 32] = {1};   // 1 = no buffer; sha256 zeros
        sendFrame(CMD_OTA_VERIFY_RESP, resp, sizeof(resp), src);
        break;
    }
    case CMD_OTA_APPLY: {
        uint8_t status = 1;
        sendFrame(CMD_OTA_APPLY_RESP, &status, 1, src);
        break;
    }
    case CMD_OTA_ABORT: {
        sendFrame(CMD_PONG, nullptr, 0, src);
        break;
    }

    case CMD_WIFI_RESET: {
        sendFrame(CMD_WIFI_RESET, nullptr, 0, src);
        if (src == TransportSource::USB) Serial.flush();
        delay(200);
        WifiManager::factoryReset();   // does not return
        break;
    }

    default:
        sendError(ERR_INVALID_CMD, src);
        break;
    }
}

// ─── Serial-side parser callbacks ───────────────────────────
static void onSerialFrameOk(uint8_t cmd, const uint8_t* payload, uint16_t len,
                            TransportSource src) {
    lastUsbCmdMs = millis();
    processHostCommand(cmd, payload, len, src);
}

static void onSerialFrameErr(uint8_t err_code, TransportSource src) {
    if (err_code == ERR_CRC_MISMATCH) status.crc_errors++;
    LOG_R_ERR("frame parse error 0x%02X (src=%u)",
              (unsigned)err_code, (unsigned)src);
    sendError(err_code, src);
}

void noteTransportFrameError(uint8_t err_code) {
    if (err_code == ERR_CRC_MISMATCH) status.crc_errors++;
}

// ─── Setup ───────────────────────────────────────────────────
void setup() {
#if defined(BOARD_RAK4631_WISMESH_ETH)
    // The RAK application does not run the Bluefruit SOC event task. Disable a
    // bootloader-inherited SoftDevice before USB starts so InternalFS writes are
    // synchronous instead of waiting forever for an undelivered flash event.
    Rak4631Config::prepareFlashRuntime();
#endif
    // PRG held ≥5s at boot → wipe Wi-Fi NVS and reboot. Must come before
    // other init so button sampling is clean.
    WifiManager::checkResetButton();

    // Drive the E22 EN pin LOW immediately so the LDOs and PA bias
    // see a clean, deliberate power-up — no-op on boards with
    // en_pin == -1. Counter starts now; rfSwitchEnHighAfterSettle()
    // below makes sure the full board.en_low_hold_ms has elapsed
    // before SPI traffic begins.
    rfSwitchEnLowAtBoot();
    txLedInitAtBoot();
    rak3401ReadyLedOffAtBoot();

#if defined(BOARD_HELTEC_T114)
    // Restore non-volatile T114 state BEFORE radio init so we know
    // whether to enter standby on boot. Display name will be picked
    // up by the OLED at the first show*() call.
    NodeState::begin();
    radioStandby   = NodeState::getStandby();
    autoCadEnabled = NodeState::getAutoCad();
#endif

    Serial.begin(921600);
#if defined(OPENHOP_HWCDC_TX_KICK)
    // Nothing has been written yet, so this is the empty TX buffer size.
    usbTxStallWatch.prime(Serial.availableForWrite());
#endif
    // On boards with native USB-CDC (Ikoka, LilyGO T3-S3) the first
    // Serial output races against the host opening the CDC endpoint —
    // anything printed before the host attaches is silently dropped.
    // Wait up to 3 s for `Serial` to report itself as connected so the
    // [BOOT] reset_reason banner reliably reaches the operator. Boards
    // with a UART bridge fall through immediately — Serial is always
    // truthy on hardware UART.
    {
        uint32_t t0_serial = millis();
        while (!Serial && (millis() - t0_serial) < 3000) delay(10);
    }
    delay(200);

    // Optional protocol UART — used by sector-array controllers
    // that wire the modem over a hard link instead of USB-CDC.
    // Stays disabled when BOARD.pin_protocol_uart_rx is -1 (every
    // board except T114 in the current fleet); on T114 the pins
    // come from the variant's Serial2 (P0.09 / P0.10).
    if (BOARD.pin_protocol_uart_rx >= 0 && BOARD.pin_protocol_uart_tx >= 0) {
#ifdef ARDUINO_ARCH_ESP32
        PROTO_UART.begin(BOARD.protocol_uart_baud, SERIAL_8N1,
                         BOARD.pin_protocol_uart_rx,
                         BOARD.pin_protocol_uart_tx);
#else
        // nRF52 BSP: pins are baked into Serial2 from variant.h.
        PROTO_UART.begin(BOARD.protocol_uart_baud);
#endif
        uartEnabled = true;
        Serial.printf("[BOOT] protocol UART up @ %lu baud (rx=%d tx=%d)\n",
                      (unsigned long)BOARD.protocol_uart_baud,
                      (int)BOARD.pin_protocol_uart_rx,
                      (int)BOARD.pin_protocol_uart_tx);
    }

    fwVersion = String(FW_VERSION_BASE) + "-" + BOARD.fw_suffix;

    // Print the reason this boot started. Nordic RESETREAS is a bitmask
    // saved by the core before setup(); ESP32 reports an enum instead.
    // Keep all Nordic bits visible, including combined/unknown reasons.
    {
#if defined(NRF52_SERIES) || defined(ARDUINO_ARCH_NRF52) || defined(ARDUINO_NRF52_ADAFRUIT)
        const uint32_t rr = compatResetReason();
        Serial.printf("[BOOT] reset_reason=0x%08lX (nRF52: pin=%u watchdog=%u software=%u lockup=%u)\n",
                      (unsigned long)rr,
                      (unsigned)((rr & POWER_RESETREAS_RESETPIN_Msk) != 0),
                      (unsigned)((rr & POWER_RESETREAS_DOG_Msk) != 0),
                      (unsigned)((rr & POWER_RESETREAS_SREQ_Msk) != 0),
                      (unsigned)((rr & POWER_RESETREAS_LOCKUP_Msk) != 0));
#else
        const char* labels[] = {
            "?", "POWERON", "EXT", "SW", "PANIC",
            "INT_WDT", "TASK_WDT", "WDT", "DEEPSLEEP",
            "BROWNOUT", "SDIO", "USB"
        };
        int rr = compatResetReason();
        const char* lbl = (rr >= 0 && (size_t)rr < sizeof(labels)/sizeof(labels[0]))
                              ? labels[rr] : "OTHER";
        Serial.printf("[BOOT] reset_reason=%d (%s)\n", rr, lbl);
#endif
    }

    // On boards with a PMU (LilyGO T-Beam-S3 Supreme), the OLED/LoRa/GNSS
    // rails are unpowered until this runs — must come before oled.begin(),
    // SPI.begin()/radio.begin(), and GPSManager::begin() below. No-op on
    // every other board (BOARD.pmu.enabled defaults to false). PmuManager
    // only exists on ESP32 builds (see the #ifdef ARDUINO_ARCH_ESP32 include
    // block above) — no nRF52 board has a PMU today.
#ifdef ARDUINO_ARCH_ESP32
    PmuManager::begin();
#endif

    // Boot splash: show openHop logo for at least SPLASH_HOLD_MS while the
    // rest of setup() (Wi-Fi connect, Ethernet bring-up, radio init)
    // proceeds in the background. We just record when it went up;
    // the wait-until-elapsed happens at the end of setup().
    oled.begin();
    EnvironmentSensor::begin();
    StationG3Power::begin();
#if defined(BOARD_HELTEC_T114)
    // Push restored state onto the OLED before showSplash so the
    // boot screen already has the right name + standby tag.
    oled.setDisplayName(NodeState::getDisplayName());
    oled.setStandby(radioStandby);
#endif
    oled.showSplash();
    splashStartedMs = millis();

    // Wait out the remaining EN-LOW hold (5 s on Ikoka; 0 on Heltec)
    // and raise EN HIGH for the rest of the device's lifetime. After
    // this point the RF switch is enabled; SX1262's DIO2 (or our
    // rx_pin / tx_pin GPIOs) will drive the actual TX/RX selection.
    configureStaticGpios();
    TBeam1WFan::begin();
    // Static GPIOs establish CTRL/LNA LOW before this raises GPIO40, the
    // radio/PA LDO enable on the T-Beam 1W.
    rfSwitchEnHighAfterSettle();

    // ─── SX1262 init (skipped when board has no LoRa hardware) ──
    // ESP32-P4-NANO ships without a LoRa front end on day one — the
    // module is added later. Until then BOARD.has_lora_radio == false
    // and the firmware runs as a plain openHop Repeater bridge over
    // Wi-Fi / Ethernet, returning ERR_NO_RADIO for radio commands so
    // the host can still probe the modem.
    if (BOARD.has_lora_radio) {
        // Bring up the SPI bus for the SX1262 BEFORE radio.begin(). When
        // BOARD.pin_lora_sck/miso/mosi are -1 the board variant's default
        // SPI pins already match the LoRa wiring (Heltec V3, XIAO ESP32-S3
        // for Ikoka) and we leave the bus alone. When they're set the
        // board has remapped SPI (LilyGO T3-S3 etc.) and we must call
        // SPI.begin() with the explicit pins or RadioLib's first SPI
        // transfer fails.
        if (BOARD.pin_lora_sck >= 0 || BOARD.pin_lora_miso >= 0 || BOARD.pin_lora_mosi >= 0) {
#ifdef ARDUINO_ARCH_ESP32
#if defined(BOARD_PHOTON_1W_XIAO_ESP32C6)
            // Seeed XIAO ESP32-C6 Photon variant matches MeshCore's
            // working C6 port, which uses SPIClass(0) for the LoRa bus.
            loraSpi.begin(BOARD.pin_lora_sck, BOARD.pin_lora_miso,
                          BOARD.pin_lora_mosi);
#else
            // ESP32-S3/P4 GPIO matrix: rebind SPI to specific pins
            SPI.begin(BOARD.pin_lora_sck, BOARD.pin_lora_miso,
                      BOARD.pin_lora_mosi, BOARD.pin_lora_nss);
#endif
#else
            // nRF52 BSP: SPI peripheral has fixed pins on its selected
            // instance. RAK4631 WisMesh uses a dedicated LoRa SPI instance;
            // global SPI remains the W5100S Ethernet bus.
#  if defined(BOARD_RAK4631_WISMESH_ETH) || defined(BOARD_RAK4631_USB)
            loraSpi.begin();
#  else
            SPI.begin();
#  endif
#endif
        }

        LOG_R_INFO("radio.begin nss=%d dio1=%d rst=%d busy=%d spi=(%d,%d,%d)",
                   (int)BOARD.pin_lora_nss, (int)BOARD.pin_lora_dio1,
                   (int)BOARD.pin_lora_rst, (int)BOARD.pin_lora_busy,
                   (int)BOARD.pin_lora_sck, (int)BOARD.pin_lora_miso,
                   (int)BOARD.pin_lora_mosi);
        // RadioLib's no-argument SX1262::begin() assumes a 1.6 V TCXO.
        // Supply the board policy during initialization so targets such as
        // RAK3401 bring up their 1.8 V TCXO before the first radio commands.
        const float initialTcxoVoltage = BOARD.use_dio3_tcxo
                                             ? BOARD.tcxo_voltage
                                             : 0.0f;
        int state = radio.begin(434.0f, 125.0f, 9, 7,
                                RADIOLIB_SX126X_SYNC_WORD_PRIVATE,
                                10, 8, initialTcxoVoltage);
        LOG_R_INFO("radio.begin (TCXO=%.1f V) -> %d", initialTcxoVoltage, state);
        if (state != RADIOLIB_ERR_NONE) {
            oled.showError("SX1262 init fail!");
            while (Serial.availableForWrite() == 0) delay(10);
            sendError(ERR_RADIO_INIT, TransportSource::USB);
            Serial.println("[BOOT] SX1262 init failed — continuing with Wi-Fi/config portal only");
            radioReady = false;
        } else {
        rfSwitchConfigureRadio();
        configureBoardRadioOptions();

        if (!applyConfig(currentConfig)) {
            oled.showError("Config fail!");
            sendError(ERR_INVALID_CONFIG, TransportSource::USB);
            while (true) delay(1000);
        }

        radio.setDio1Action(onDio1Rise);
        LOG_R_INFO("DIO1 IRQ attached on GPIO%d", (int)BOARD.pin_lora_dio1);

        if (!startReceive()) {
            oled.showError("RX start fail!");
            while (true) delay(1000);
        }

        radioReady = true;
        agcMaintenanceSchedule.recordAttempt(millis());
        startRak3401ReadyLedHeartbeat();
        }
    } else {
        Serial.println("[BOOT] no LoRa radio on this board — running as Wi-Fi/Ethernet bridge only");
        radioReady = false;
    }

    // ─── Network bring-up: Ethernet preferred, Wi-Fi fallback ──
    // On boards with both interfaces present (ESP32-P4-Nano), bringing
    // up Wi-Fi *and* Ethernet *and* the radio at the same time crashes
    // the C6 SDIO bridge from cumulative noise (see lesson_p4_nano_*).
    // Strategy: try Ethernet first; if a cable is plugged we keep ETH
    // and skip Wi-Fi; if no link we tear EMAC back down (so the RMII
    // GPIOs are released) and fall back to Wi-Fi. Boards without
    // Ethernet (`ethernet.enabled = false`) skip straight to Wi-Fi.
    // Initialize the DHCP option 121 module before either interface starts.
    // Its lifecycle hooks register on the lwIP core at DHCP PCB creation.
#ifdef ARDUINO_ARCH_ESP32
    DhcpRoutes::begin();
#endif
    WifiManager::loadConfigOnly();
    const auto& netCfg = WifiManager::getConfig();
    bool useEthernet = false;
    if (BOARD.ethernet.enabled) {
#if defined(OPENHOP_ETHERNET_W5100S)
        // Start from a clean, independent HTTP socket lifecycle. begin() is
        // safe before DHCP succeeds; its loop restarts port 80 when the
        // W5100S path becomes usable after a cable/DHCP transition.
        W5100sHttpServer::end();
#endif
        EthernetManager::begin(WifiManager::getHostname(),
                               netCfg.useStaticIP,
                               netCfg.staticIP,
                               netCfg.gateway,
                               netCfg.subnet,
                               netCfg.dns1,
                               netCfg.dns2);   // waits up to 5 s for link + DHCP
#if defined(OPENHOP_ETHERNET_W5100S)
        W5100sHttpServer::begin();
#endif
        if (EthernetManager::isLinkUp()) {
            useEthernet = true;
            Serial.println("[NET] Ethernet link up — Wi-Fi will be skipped");
        } else {
#if defined(OPENHOP_ETHERNET_W5100S)
            // W5100S is the only network path on this nRF52 target. Keep the
            // transport initialized so loop() can detect a later cable insert
            // and retry DHCP, rather than permanently disabling Ethernet at boot.
            Serial.println("[NET] no Ethernet link — keeping W5100S active for link/DHCP retry");
#else
            Serial.println("[NET] no Ethernet link — falling back to Wi-Fi");
            EthernetManager::end();   // free RMII pins so Wi-Fi can run cleanly
#endif
        }
    }

    if (!useEthernet && BOARD.has_wifi) {
        WifiManager::begin();
    } else {
        // Either Ethernet won, or Wi-Fi is compile-time disabled. The
        // saved config was loaded above for hostname/TCP setup.
    }
    deviceHostname = WifiManager::getHostname();

    bool netUp = WifiManager::isSTAConnected() || EthernetManager::hasIP();
    if (netUp) {
        const auto& wcfg = WifiManager::getConfig();
        // Diagnostic mode (has_wifi == false): ignore the saved token
        // so we can probe the TCP server without re-authenticating.
        // Restore normal auth once Wi-Fi comes back.
#if defined(OPENHOP_ETHERNET_W5100S)
        String token = wcfg.tcpToken;
#else
        String token = BOARD.has_wifi ? wcfg.tcpToken : String();
#endif
        uint16_t port = wcfg.tcpPort ? wcfg.tcpPort : 5055;
        TCPServer::begin(port, token);
        tcpStarted = true;

        OTAManager::begin(deviceHostname, token);
        otaStarted = true;
    }

    // Hold the splash for the rest of SPLASH_HOLD_MS if init finished
    // earlier than that. STA connection is asynchronous; the main loop
    // services its connection deadline after this short display hold.
    while (millis() - splashStartedMs < SPLASH_HOLD_MS) {
        delay(50);
    }

    oled.showStatus(0, 0,
                    BOARD.has_wifi ? WifiManager::getSSID() : "---",
                    EthernetManager::hasIP() ? EthernetManager::getIPString()
                                             : (BOARD.has_wifi ? WifiManager::getIPString() : "---"),
                    "BOOT", fwVersion.c_str());
    currentScreen = Screen::STATUS;
    oledWakeUntil = millis() + OLED_WAKE_DURATION_MS;
    lastAutoCycleMs = millis();   // first auto-cycle fires SCREEN_AUTO_CYCLE_MS after splash

#if defined(ARDUINO_ARCH_ESP32) || \
    (defined(OPENHOP_RAK4631_GPS_SERIAL_ENABLE) && OPENHOP_RAK4631_GPS_SERIAL_ENABLE)
    GPSManager::begin(WifiManager::getConfig().gpsEnabled);
#endif

    // Arm the task watchdog LAST — everything above may legitimately take
    // many seconds (radio/PMU/Ethernet initialization). From now on, any loop()
    // iteration that doesn't complete within LOOP_WDT_TIMEOUT_S triggers a
    // panic reboot. If the bootloader is OTA-aware, the rolled-back slot
    // would take over; on stock Arduino bootloader, the same image reboots.
    // ESP-IDF 5.x autostarts the task WDT on the IDLE tasks; we just
    // adjust the timeout + enable panic so a stuck loop() reboots.
    // nRF52 starts the WDT peripheral with the same timeout; it resets the
    // chip directly, and compatWdtReset() feeds it.
#ifdef ARDUINO_ARCH_ESP32
    {
        esp_task_wdt_config_t wdt_cfg = {
            .timeout_ms     = LOOP_WDT_TIMEOUT_S * 1000U,
            .idle_core_mask = 0,
            .trigger_panic  = true,
        };
        esp_task_wdt_reconfigure(&wdt_cfg);
    }
    esp_task_wdt_add(NULL);
#else
    compatWdtStart(LOOP_WDT_TIMEOUT_S);
#endif

#if defined(NRF52_SERIES) || defined(ARDUINO_ARCH_NRF52) || defined(ARDUINO_NRF52_ADAFRUIT)
    // A soft reset may inherit a different, locked timeout/configuration.
    // Report observed registers rather than claiming the requested defaults.
    const uint32_t wdtRunning = NRF_WDT->RUNSTATUS;
    const uint32_t wdtReload = NRF_WDT->CRV;
    const uint32_t wdtChannels = NRF_WDT->RREN;
    const uint32_t wdtConfig = NRF_WDT->CONFIG;
    Serial.printf("[BOOT] firmware %s on %s ready (loop WDT %s, timeout=%lums, RR=0x%02lX, sleep=%s, debug=%s)\n",
                  fwVersion.c_str(), BOARD.name,
                  (wdtRunning & Nrf52LoopWatchdog::RUNSTATUS_RUNNING) ? "running" : "inactive",
                  (unsigned long)Nrf52LoopWatchdog::timeoutMilliseconds(wdtReload),
                  (unsigned long)wdtChannels,
                  (wdtConfig & WDT_CONFIG_SLEEP_Msk) ? "run" : "pause",
                  (wdtConfig & WDT_CONFIG_HALT_Msk) ? "run" : "pause");
#else
    Serial.printf("[BOOT] firmware %s on %s ready (loop WDT %us)\n",
                  fwVersion.c_str(), BOARD.name, (unsigned)LOOP_WDT_TIMEOUT_S);
#endif
}

// ─── Noise floor sampling ────────────────────────────────────
void sampleNoiseFloor() {
    if (!radioReady || isTxActive) return;
    if (millis() - lastPacketTime < 500) return;
    if (dio1Flag) return;  // don't read RSSI while an RX packet is incoming
    if (millis() - lastNoiseSample < 10) return;
    lastNoiseSample = millis();

    // RadioLib's no-arg SX126x::getRSSI() returns the last packet RSSI.
    // For ambient/noise telemetry we must read instantaneous RSSI instead;
    // otherwise a strong RX packet can pin the reported noise floor around
    // that packet's RSSI until another radio state transition clears it.
    float instRssi = radio.getRSSI(false);
    if (instRssi < -150.0f || instRssi > -30.0f) return;

    noiseFloorCount++;
    noiseFloorSum += instRssi;

    if (noiseFloorCount >= NUM_NOISE_FLOOR_SAMPLES) {
        float newFloor = noiseFloorSum / NUM_NOISE_FLOOR_SAMPLES;
        if (newFloor < -150.0f) newFloor = -150.0f;
        if (newFloor > -50.0f)  newFloor = -50.0f;
        noiseFloor = newFloor;
        noiseFloorSum = 0.0f;
        noiseFloorCount = 0;
    }
}

void maybeResetAgc() {
    AgcMaintenance::Conditions conditions;
    conditions.radioReady = radioReady;
    conditions.intentionalStandby = radioStandby;
    conditions.txActive = isTxActive;
    conditions.dio1Pending = dio1Flag;
    conditions.intervalSec = RFFrontEnd::getAgcResetIntervalSec();
    conditions.nowMs = millis();
    conditions.lastPacketMs = lastPacketTime;

#if defined(BOARD_STATION_G2) || defined(BOARD_STATION_G3)
    conditions.lastTxCompleteMs = lastTxCompleteMs;
    conditions.postTxQuietMs = AgcMaintenance::STATION_POST_TX_QUIET_MS;
    if (!AgcMaintenance::shouldAttempt(
            agcMaintenanceSchedule, conditions,
            []() { return isReceivingPacket() || dio1Flag; })) return;

    // SetSleep is valid only from SX126x standby. Bypass the external LNA,
    // enter radio standby explicitly, then let RadioLib perform its warm-sleep
    // AGC calibration. Always use OpenHop's RX path afterward so failures also
    // get a best-effort recovery and the configured front end is restored.
    const auto result = AgcMaintenance::run(
        RADIOLIB_ERR_NONE,
        []() { RFFrontEnd::prepareStandby(); },
        []() { return radio.standby(); },
        []() {
            int16_t state = radio.resetAGC();

            if (BOARD.sx126x_register_patch) {
                const int16_t patchState =
                    radio.applyRegisterPatch08B5();

                if (patchState != RADIOLIB_ERR_NONE) {
                    Serial.printf(
                        "[AGC] 0x08B5 patch failed: %d\n",
                        patchState);
                }

                if (state == RADIOLIB_ERR_NONE) {
                    state = patchState;
                }
            }

            return state;
        },
        []() { return startReceive(); });
    const uint32_t attemptedAt = millis();
    agcMaintenanceSchedule.recordAttempt(attemptedAt);
    if (result.standbyState != RADIOLIB_ERR_NONE) {
        Serial.printf("[AGC] standby failed: %d\n", result.standbyState);
    }
    if (result.resetAttempted && result.resetState != RADIOLIB_ERR_NONE) {
        Serial.printf("[AGC] reset failed: %d\n", result.resetState);
    }
    if (!result.rxRestarted) {
        Serial.println("[AGC] RX restart failed");
    }
    RxBoostControl::noteAgcReset(
        rxBoost, result.resetAttempted,
        result.resetState == RADIOLIB_ERR_NONE, result.rxRestarted);
    if (!result.succeeded(RADIOLIB_ERR_NONE)) return;

    lastSuccessfulAgcResetMs = attemptedAt;
    ++agcResetCount;
    noiseFloorSum = 0.0f;
    noiseFloorCount = 0;
    if (agcResetCount == 1 ||
        (uint32_t)(attemptedAt - lastAgcSuccessLogMs) >= 60000U) {
        Serial.printf("[AGC] SX1262 AGC reset; RX restarted (count=%lu)\n",
                      (unsigned long)agcResetCount);
        lastAgcSuccessLogMs = attemptedAt;
    }
#else
    // Preamble or header can be on the air before DIO1 latches. Standby
    // would drop that frame, so wait and retry on a later loop.
    if (!AgcMaintenance::shouldAttempt(
            agcMaintenanceSchedule, conditions,
            []() { return isReceivingPacket(); })) return;

    // A strong out-of-band signal can clamp the SX1262 noise floor.
    // A brief RX restart clears it without disturbing TX or packet IRQs.
    // The boosted-gain register is written again because the restart
    // drops the chip through standby.
    setRxBoostedGain(rxBoost.enabled, true, 2);
    agcMaintenanceSchedule.recordAttempt(millis());
    noiseFloorSum = 0.0f;
    noiseFloorCount = 0;
    LOG_R_INFO("agc.reset.interval fired after %u s",
               (unsigned)conditions.intervalSec);
#endif
}

// ─── Main loop ───────────────────────────────────────────────
void loop() {
    // Track per-iteration time for watchdog-bait detection. Stored as
    // rolling max in microseconds; queryable via CMD_GET_DEBUG.
    static uint32_t loopStartUs = 0;
    if (loopStartUs != 0) {
        uint32_t dt = (uint32_t)micros() - loopStartUs;
        if (dt > maxLoopUs) maxLoopUs = dt;
    }
    loopStartUs = (uint32_t)micros();

    compatWdtReset();   // feed the loop watchdog every pass
    updateRak3401ReadyLedHeartbeat();

    // DIO1 during TX is consumed by the TX handler's own wait loop; in
    // loop() we only act on it when the radio is in RX mode.
    if (dio1Flag && !isTxActive) {
        dio1Flag = false;
        handleLoRaRx();
    }

    // Invalidate stale TCP ownership before any USB/UART callback can drain
    // deferred RF work. Socket.connected() alone can survive a STA outage.
    if (BOARD.has_wifi) WifiManager::loop();
#ifdef ARDUINO_ARCH_ESP32
    const uint32_t invalidSTA = WifiManager::consumeSTAInvalidation();
    if (invalidSTA) {
        // A real outage remains invalid even after same-address recovery.
        // WifiManager excludes gateway-only DHCP changes at the producer.
        TCPServer::invalidateInterface(IPAddress(invalidSTA));
    }
#endif

    kickStalledUsbSerialTx();
    while (Serial.available()) {
        uint8_t b = (uint8_t)Serial.read();
        frameparser_feed(serialParser, b, TransportSource::USB,
                         onSerialFrameOk, onSerialFrameErr);
    }

    if (uartEnabled) {
        while (PROTO_UART.available()) {
            uint8_t b = (uint8_t)PROTO_UART.read();
            frameparser_feed(uartParser, b, TransportSource::UART,
                             onSerialFrameOk, onSerialFrameErr);
        }
    }

    if (tcpStarted) TCPServer::loop();
#if defined(OPENHOP_ETHERNET_W5100S)
    W5100sHttpServer::loop();
#endif
    if (otaStarted) OTAManager::loop();
#if defined(ARDUINO_ARCH_ESP32) || \
    (defined(OPENHOP_RAK4631_GPS_SERIAL_ENABLE) && OPENHOP_RAK4631_GPS_SERIAL_ENABLE)
    GPSManager::loop();
#endif

    processRfRequests();
    sampleNoiseFloor();
    maybeResetAgc();
    EthernetManager::loop();
    // Low-priority I2C telemetry runs only after radio IRQs and all host
    // transports have been drained for this iteration.
    StationG3Power::loop();
    EnvironmentSensor::loop();
    BatteryMonitor::loop(BOARD.battery);

    // Lazy TCP + OTA start if STA or Ethernet came up after boot.
    bool netUp = WifiManager::isSTAConnected() || EthernetManager::hasIP();
    if (!tcpStarted && netUp) {
        const auto& wcfg = WifiManager::getConfig();
#if defined(OPENHOP_ETHERNET_W5100S)
        String token = wcfg.tcpToken;
#else
        String token = BOARD.has_wifi ? wcfg.tcpToken : String();
#endif
        uint16_t port = wcfg.tcpPort ? wcfg.tcpPort : 5055;
        TCPServer::begin(port, token);
        tcpStarted = true;
    }
    if (!otaStarted && netUp) {
        const auto& wcfg = WifiManager::getConfig();
#if defined(OPENHOP_ETHERNET_W5100S)
        String token = wcfg.tcpToken;
#else
        String token = BOARD.has_wifi ? wcfg.tcpToken : String();
#endif
        OTAManager::begin(deviceHostname, token);
        otaStarted = true;
    }

    // PRG short-tap: cycle SLEEP → STATUS → RADIO → DIAGNOSTICS → STATUS → …
    // (Wi-Fi setup reset on 5 s hold-at-boot is handled in setup()/checkResetButton.)
    // Boards with pin_user_button < 0 (e.g. ESP32-P4-Nano where the BOOT
    // button shares a pin with RMII Ethernet TXD1) skip polling entirely.
    bool btn = false;
    if (BOARD.pin_user_button >= 0) {
        btn = (digitalRead(BOARD.pin_user_button) == (BOARD.user_button_active_low ? LOW : HIGH));
    }

    if (btn && millis() > prgIgnoreUntil) {
        prgIgnoreUntil = millis() + PRG_DEBOUNCE_MS;
        oledWakeUntil  = millis() + OLED_WAKE_DURATION_MS;
        switch (currentScreen) {
            case Screen::SLEEP:
                oled.turnOn();
                currentScreen = Screen::STATUS;
                break;
            case Screen::STATUS:
                currentScreen = Screen::RADIO;
                break;
            case Screen::RADIO:
                currentScreen = Screen::DIAGNOSTICS;
                break;
            case Screen::DIAGNOSTICS:
                currentScreen = Screen::STATUS;
                break;
        }
        lastOledUpdate = 0;  // force immediate refresh on next render pass
    }

    // Auto-cycle for boards without a working user button. Keeps the
    // panel awake (continually pushes oledWakeUntil forward) and steps
    // through STATUS → RADIO → DIAGNOSTICS every SCREEN_AUTO_CYCLE_MS.
    if (BOARD.pin_user_button < 0) {
        oledWakeUntil = millis() + OLED_WAKE_DURATION_MS;
        if (currentScreen != Screen::SLEEP &&
            millis() - lastAutoCycleMs >= SCREEN_AUTO_CYCLE_MS) {
            lastAutoCycleMs = millis();
            switch (currentScreen) {
                case Screen::STATUS:      currentScreen = Screen::RADIO; break;
                case Screen::RADIO:       currentScreen = Screen::DIAGNOSTICS; break;
                case Screen::DIAGNOSTICS: currentScreen = Screen::STATUS; break;
                default:                  currentScreen = Screen::STATUS; break;
            }
            lastOledUpdate = 0;  // force immediate redraw on next render pass
        }
    }

    if (currentScreen != Screen::SLEEP) {
        if ((int32_t)(millis() - oledWakeUntil) >= 0) {
            oled.turnOff();
            currentScreen = Screen::SLEEP;
        } else if (millis() - lastOledUpdate > 2000) {
            lastOledUpdate = millis();
            if (currentScreen == Screen::STATUS) {
                // Prefer the interface that actually has an IP. When
                // Wi-Fi is disabled at compile time (P4-Nano diag mode)
                // the IP comes from Ethernet — show ETH status + IP +
                // link-up tag so the panel reflects reality.
                const char* stateTag;
                const char* ssid;
                const char* ip;
                if (BOARD.has_wifi && WifiManager::isAPActive()) {
                    stateTag = "AP";
                    ssid     = WifiManager::getSSID();
                    ip       = WifiManager::getIPString();
                } else if (BOARD.has_wifi && WifiManager::isSTAConnected()) {
                    stateTag = "WiFi";
                    ssid     = WifiManager::getSSID();
                    ip       = WifiManager::getIPString();
                } else if (EthernetManager::hasIP()) {
                    stateTag = "ETH";
                    ssid     = "ethernet";
                    ip       = EthernetManager::getIPString();
                } else if (EthernetManager::isLinkUp()) {
                    stateTag = "ETHL";   // link up but no IP yet (DHCP pending / static fail)
                    ssid     = "ethernet";
                    ip       = "no-ip";
                } else {
                    stateTag = "...";
                    ssid     = BOARD.has_wifi ? WifiManager::getSSID()    : "---";
                    ip       = BOARD.has_wifi ? WifiManager::getIPString(): "---";
                }
                uint16_t batteryMv = BatteryMonitor::readMilliVolts(BOARD.battery);
                const float boardTemperatureC = TBeam1WFan::temperatureC();
                status.battery_mv = batteryMv;
                oled.showStatus(status.rx_count, status.tx_count,
                                ssid, ip, stateTag, fwVersion.c_str(), batteryMv,
                                boardTemperatureC);
            } else if (currentScreen == Screen::RADIO) {
                oled.showRadioConfig(currentConfig.freq_hz,
                                     currentConfig.bandwidth_hz,
                                     currentConfig.sf,
                                     currentConfig.cr,
                                     currentConfig.power_dbm,
                                     currentConfig.syncword,
                                     currentConfig.preamble_len,
                                     fwVersion.c_str());
            } else {  // Screen::DIAGNOSTICS
                uint32_t uptime = millis() / 1000;
                String ip = TCPServer::getClientIP();
                uint32_t usb_idle = (lastUsbCmdMs == 0)
                    ? UINT32_MAX
                    : (millis() - lastUsbCmdMs) / 1000;
                const uint16_t batteryMv =
                    BatteryMonitor::readMilliVolts(BOARD.battery);
                const float boardTemperatureC = TBeam1WFan::temperatureC();
                oled.showDiagnostics(uptime, ip.c_str(), usb_idle,
                                     status.rx_count, status.tx_count,
                                     status.crc_errors, batteryMv,
                                     boardTemperatureC, fwVersion.c_str());
            }
        }
    }
}
