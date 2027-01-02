#!/usr/bin/env python3
"""Verify production USB provisioning/recovery and HTTP/OTA Wi-Fi radio controls."""
import os
from pathlib import Path
import subprocess
import tempfile
from test_multi_radio_management import function

FW = Path(__file__).resolve().parents[1]


def find_arduinojson() -> Path:
    override = os.environ.get('OPENHOP_ARDUINOJSON_INCLUDE')
    if override:
        path = Path(override)
        assert (path / 'ArduinoJson.h').exists(), path
        return path
    for env in ('ethermesh_duo', 'heltec_v3', 'photon_1w_xiao_esp32c6', 'ethermesh_1w'):
        candidate = FW / '.pio/libdeps' / env / 'ArduinoJson/src'
        if (candidate / 'ArduinoJson.h').exists():
            return candidate
    raise AssertionError('real locally resolved ArduinoJson required; set OPENHOP_ARDUINOJSON_INCLUDE or run pio')


def run_usb_protocol_tests(out: Path) -> None:
    ports = (FW / 'tools/radio_runtime_stubs/main_device_ports.cpp').read_text()
    old_wifi = '''namespace WifiManager {
Config cfg=[](){Config c{};c.hostname="test-modem";c.tcpToken="secret";c.tcpPort=6200;return c;}();
void checkResetButton(){} void loadConfigOnly(){} void begin(){} void loop(){}
uint32_t consumeSTAInvalidation(){return 0;}
Mode getMode(){return Mode::OFFLINE;} const char* getSSID(){return "---";}
const char* getIPString(){return "---";} const char* getHostname(){return "test-modem";}
bool isSTAConnected(){return false;} bool isAPActive(){return false;}
bool hasWifiAntennaSwitch(){return false;} void applyWifiAntennaSwitch(){}
const Config& getConfig(){return cfg;} void saveConfig(const Config& c){cfg=c;} void factoryReset(){}
}'''
    new_wifi = '''namespace WifiManager {
Config cfg=[](){
 Config c{};
 c.ssid="MeshSite-2G";
 c.password="saved-psk";
 c.hostname="elsje-v3";
 c.useStaticIP=true;
 c.staticIP=IPAddress(192,168,10,50);
 c.gateway=IPAddress(192,168,10,1);
 c.subnet=IPAddress(255,255,255,0);
 c.dns1=IPAddress(1,1,1,1);
 c.dns2=IPAddress(8,8,8,8);
 c.tcpToken="secret";
 c.tcpPort=5055;
 c.wifiPowerSave=false;
 c.wifiEnabled=true;
 return c;
}();
int saves=0,factoryResets=0;
Mode activeMode=Mode::STA_CONNECTED;
void checkResetButton(){} void loadConfigOnly(){} void begin(){activeMode=cfg.wifiEnabled?Mode::STA_CONNECTED:Mode::OFFLINE;} void loop(){}
uint32_t consumeSTAInvalidation(){return 0;}
Mode getMode(){return activeMode;}
const char* getSSID(){return cfg.ssid.length()?cfg.ssid.c_str():"---";}
const char* getIPString(){return activeMode==Mode::STA_CONNECTED?"192.168.10.50":"---";}
const char* getHostname(){return cfg.hostname.length()?cfg.hostname.c_str():"test-modem";}
bool isSTAConnected(){return activeMode==Mode::STA_CONNECTED;} bool isAPActive(){return activeMode==Mode::AP_CONFIG;}
bool hasWifiAntennaSwitch(){return false;} void applyWifiAntennaSwitch(){}
const Config& getConfig(){return cfg;}
void saveConfig(const Config& c){cfg=c;++saves;}
void factoryReset(){++factoryResets;cfg=Config{};cfg.tcpPort=5055;cfg.wifiPowerSave=true;cfg.wifiEnabled=true;activeMode=Mode::AP_CONFIG;ESP.restart();}
}'''
    assert ports.count(old_wifi) == 1
    ports = ports.replace(old_wifi, new_wifi)
    ports = ports.replace('bool isLinkUp(){return true;} bool hasIP(){return true;}',
                          'bool link=false; bool isLinkUp(){return link;} bool hasIP(){return link;}')
    ports_path = out / 'usb_ports.cpp'
    ports_path.write_text(ports)

    driver = out / 'usb_driver.cpp'
    driver.write_text(r'''
#include <Arduino.h>
#include "board_config.h"
#include "protocol.h"
#include "wifi_manager.h"
#include <cassert>
#include <iostream>
#include <vector>

void setup();
void loop();
namespace WifiManager { extern Config cfg; extern int saves, factoryResets; extern Mode activeMode; }

static std::vector<uint8_t> frame(uint8_t cmd, const std::vector<uint8_t>& payload = {}) {
    std::vector<uint8_t> bytes{PROTO_SYNC, cmd, uint8_t(payload.size()), uint8_t(payload.size() >> 8)};
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    const auto crc = crc16_ccitt(bytes.data() + 1, bytes.size() - 1);
    bytes.push_back(uint8_t(crc));
    bytes.push_back(uint8_t(crc >> 8));
    return bytes;
}

struct ParsedFrame {
    uint8_t cmd;
    std::vector<uint8_t> payload;
};

static std::vector<ParsedFrame> drainSerialTx() {
    std::vector<ParsedFrame> out;
    size_t pos = 0;
    while (pos < Serial.tx.size()) {
        assert(Serial.tx[pos] == PROTO_SYNC);
        assert(pos + 6 <= Serial.tx.size());
        const uint8_t cmd = Serial.tx[pos + 1];
        const size_t len = Serial.tx[pos + 2] | (size_t(Serial.tx[pos + 3]) << 8);
        assert(pos + 6 + len <= Serial.tx.size());
        const uint16_t got = Serial.tx[pos + 4 + len] | (uint16_t(Serial.tx[pos + 5 + len]) << 8);
        const uint16_t exp = crc16_ccitt(Serial.tx.data() + pos + 1, 3 + len);
        assert(got == exp);
        out.push_back({cmd, std::vector<uint8_t>(Serial.tx.begin() + pos + 4, Serial.tx.begin() + pos + 4 + len)});
        pos += 6 + len;
    }
    Serial.tx.clear();
    return out;
}

static ParsedFrame sendUsb(uint8_t cmd, const std::vector<uint8_t>& payload = {}) {
    Serial.tx.clear();
    const auto bytes = frame(cmd, payload);
    Serial.rx.insert(Serial.rx.end(), bytes.begin(), bytes.end());
    for (int i = 0; i < 4; ++i) loop();
    auto replies = drainSerialTx();
    assert(!replies.empty());
    return replies.back();
}

int main() {
    setup();
    if (!BOARD.has_wifi) {
        auto r1 = sendUsb(CMD_GET_WIFI_ENABLED);
        assert(r1.cmd == CMD_ERROR && r1.payload == std::vector<uint8_t>{ERR_UNSUPPORTED} && ESP.restarts == 0);
        auto r2 = sendUsb(CMD_SET_WIFI_ENABLED, {0});
        assert(r2.cmd == CMD_ERROR && r2.payload == std::vector<uint8_t>{ERR_UNSUPPORTED} && ESP.restarts == 0);
        std::cout << "PASS non-Wi-Fi board rejects GET/SET_WIFI_ENABLED with ERR_UNSUPPORTED\n";
        return 0;
    }

    // 1. Query initial enabled state over USB.
    auto get1 = sendUsb(CMD_GET_WIFI_ENABLED);
    assert(get1.cmd == CMD_WIFI_ENABLED_RESP && get1.payload == std::vector<uint8_t>{1});

    // Malformed GET/SET payloads fail closed without saving or restarting.
    auto badGet = sendUsb(CMD_GET_WIFI_ENABLED, {0});
    assert(badGet.cmd == CMD_ERROR && badGet.payload == std::vector<uint8_t>{ERR_INVALID_WIFI} && ESP.restarts == 0);
    for (const auto& bad : std::vector<std::vector<uint8_t>>{{}, {2}, {0, 1}}) {
        auto resp = sendUsb(CMD_SET_WIFI_ENABLED, bad);
        assert(resp.cmd == CMD_ERROR && resp.payload == std::vector<uint8_t>{ERR_INVALID_WIFI} && ESP.restarts == 0);
    }

    // 2. Disable Wi-Fi over USB; confirm saved Wi-Fi config is retained and reboot fires.
    auto offResp = sendUsb(CMD_SET_WIFI_ENABLED, {0});
    assert(offResp.cmd == CMD_WIFI_ENABLED_RESP && offResp.payload == std::vector<uint8_t>{0});
    assert(ESP.restarts == 1 && !WifiManager::cfg.wifiEnabled);
    assert(WifiManager::cfg.ssid == "MeshSite-2G" && WifiManager::cfg.password == "saved-psk");
    assert(WifiManager::cfg.useStaticIP && WifiManager::cfg.staticIP == IPAddress(192,168,10,50));
    assert(WifiManager::cfg.tcpToken == "secret" && WifiManager::cfg.tcpPort == 5055);
    assert(!WifiManager::cfg.wifiPowerSave && WifiManager::cfg.hostname == "elsje-v3");

    // Simulate boot in WIFI_OFF mode: USB commands, status, provisioning and recovery all work.
    WifiManager::activeMode = WifiManager::Mode::OFFLINE;
    ESP.restarts = 0;
    assert(sendUsb(CMD_PING).cmd == CMD_PONG);
    auto getOff = sendUsb(CMD_GET_WIFI_ENABLED);
    assert(getOff.cmd == CMD_WIFI_ENABLED_RESP && getOff.payload == std::vector<uint8_t>{0});
    auto wifiStatus = sendUsb(CMD_GET_WIFI);
    assert(wifiStatus.cmd == CMD_WIFI_STATUS && wifiStatus.payload.size() > 9);
    assert(wifiStatus.payload[0] == 0); // OFFLINE while retaining saved SSID in status payload
    const uint8_t ssidLen = wifiStatus.payload[7];
    assert(std::string(reinterpret_cast<const char*>(&wifiStatus.payload[8]), ssidLen) == "MeshSite-2G");

    // 3. Re-enable Wi-Fi over USB via CMD_SET_WIFI_ENABLED(1): retained credentials untouched.
    auto onResp = sendUsb(CMD_SET_WIFI_ENABLED, {1});
    assert(onResp.cmd == CMD_WIFI_ENABLED_RESP && onResp.payload == std::vector<uint8_t>{1});
    assert(ESP.restarts == 1 && WifiManager::cfg.wifiEnabled);
    assert(WifiManager::cfg.ssid == "MeshSite-2G" && WifiManager::cfg.password == "saved-psk");
    assert(WifiManager::cfg.useStaticIP && WifiManager::cfg.staticIP == IPAddress(192,168,10,50));

    // 4. USB provisioning recovery (CMD_SET_WIFI) while Wi-Fi is disabled automatically re-enables Wi-Fi.
    WifiManager::cfg.wifiEnabled = false;
    WifiManager::activeMode = WifiManager::Mode::OFFLINE;
    ESP.restarts = 0;
    std::vector<uint8_t> setWifiPayload{
        7, 'N','e','w','M','e','s','h',
        8, 'n','e','w','-','p','a','s','s',
        0xBF, 0x13, // port 5055 LE
        4, 't','o','k','2',
        7, 'n','e','w','h','o','s','t'
    };
    auto setWifiResp = sendUsb(CMD_SET_WIFI, setWifiPayload);
    assert(setWifiResp.cmd == CMD_WIFI_STATUS && ESP.restarts == 1);
    assert(WifiManager::cfg.wifiEnabled && WifiManager::cfg.ssid == "NewMesh" && WifiManager::cfg.password == "new-pass");
    assert(WifiManager::cfg.tcpToken == "tok2" && WifiManager::cfg.hostname == "newhost");

    // 5. USB factory reset recovery (CMD_WIFI_RESET) while Wi-Fi is disabled restores default wifiEnabled=true.
    WifiManager::cfg.wifiEnabled = false;
    WifiManager::activeMode = WifiManager::Mode::OFFLINE;
    ESP.restarts = 0;
    auto resetResp = sendUsb(CMD_WIFI_RESET);
    assert(resetResp.cmd == CMD_WIFI_RESET && WifiManager::factoryResets == 1 && ESP.restarts == 1);
    assert(WifiManager::cfg.wifiEnabled && WifiManager::cfg.ssid.empty());
    std::cout << "PASS USB protocol GET/SET_WIFI_ENABLED, retained config, SET_WIFI provisioning, and WIFI_RESET recovery\n";
    return 0;
}
''')

    sources = [
        FW / 'src/main.cpp',
        FW / 'src/radio_settings.cpp',
        FW / 'src/radio_runtime.cpp',
        FW / 'src/radio_hardware.cpp',
        FW / 'src/rf_frontend.cpp',
        FW / 'src/tcp_server.cpp',
        FW / 'src/frame_parser.cpp',
        ports_path,
        driver,
    ]
    for board in ('BOARD_HELTEC_V3', 'BOARD_ETHERMESH_DUO'):
        exe = out / f'usb_{board}'
        subprocess.run([
            'g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-Wno-missing-field-initializers',
            '-DARDUINO_ARCH_ESP32', f'-D{board}',
            f'-I{FW / "tools/radio_runtime_stubs"}',
            f'-I{FW / "include"}',
            *[str(s) for s in sources],
            '-o', str(exe),
        ], check=True)
        subprocess.run([str(exe)], check=True)


def run_http_ota_config_tests(out: Path, arduinojson: Path) -> None:
    source = (FW / 'src/ota_manager.cpp').read_text()
    assert 'httpServer->on("/wifi",    HTTP_POST, handleWifiSave);' in source

    extracted = '\n'.join(
        function(source, sig)
        for sig in (
            'static String jsonEscape(',
            'static String jsonQuote(',
            'static String boolJson(',
            'static String ipJson(',
            'static bool parseJsonIp(',
            'static String buildConfigJson(',
            'static bool knownConfigFields(',
            'static bool applyConfigPatch(',
            'static bool otaPendingVerify(',
            'static void handleApiConfigGet(',
            'static void handleApiConfigPost(',
            'static IPAddress parseIPArg(',
            'static void handleNetworkSave(',
            'static void handleWifiSave(',
        )
    )
    rf_struct = source[source.index('struct RfConfigPatch {'):source.index('static bool knownConfigFields(')]

    code = r'''
#include <Arduino.h>
#include <ArduinoJson.h>
#include "board_config.h"
#include "radio_layout.h"
#include "radio_settings.h"
#include "wifi_manager.h"
#include <cassert>
#include <iostream>
#include <vector>

static constexpr uint8_t MAX_TCP_TOKEN_LEN = 64;
static String hostname = "elsje-v3";
static bool markedValid = true;
using esp_err_t = int;
constexpr int ESP_OK = 0;
enum esp_ota_img_states_t { ESP_OTA_IMG_PENDING_VERIFY, ESP_OTA_IMG_VALID };
struct esp_partition_t {};
static esp_partition_t runningPart;
static esp_ota_img_states_t currentOtaState = ESP_OTA_IMG_VALID;
static const esp_partition_t* esp_ota_get_running_partition() { return &runningPart; }
static esp_err_t esp_ota_get_state_partition(const esp_partition_t*, esp_ota_img_states_t* s) {
    *s = currentOtaState;
    return ESP_OK;
}

namespace GPSManager { bool hasGpsPins() { return false; } }
namespace RFFrontEnd {
bool hasHeltecV43LnaControl() { return false; }
bool isExternalLnaEnabled() { return false; }
bool isFemLnaBypassed() { return true; }
bool hasAgcResetIntervalControl() { return false; }
uint16_t getAgcResetIntervalSec() { return 0; }
bool setAgcResetIntervalSec(uint16_t, bool) { return true; }
bool setFemLnaBypassed(bool, bool) { return true; }
bool hasPaModeControl() { return false; }
bool isPaHighPowerEnabled() { return false; }
bool hasStationG3LnaControl() { return false; }
bool isStationG3LnaEnabled() { return false; }
bool setStationG3RfConfig(bool, bool, bool) { return true; }
}
namespace WifiManager {
static Config config{};
static int saves = 0;
const Config& getConfig() { return config; }
bool hasWifiAntennaSwitch() { return false; }
void saveConfig(const Config& next) { config = next; ++saves; }
}

struct Http {
    struct Client { IPAddress remoteIP() { return IPAddress(192, 168, 10, 5); } };
    Client client() { return {}; }
    std::vector<std::pair<String, String>> fields;
    String body;
    int args() { return static_cast<int>(fields.size()); }
    String argName(int i) { return fields.at(i).first; }
    String arg(int i) { return fields.at(i).second; }
    bool hasArg(const char* name) {
        for (const auto& f : fields) if (f.first == name) return true;
        return false;
    }
    String arg(const char* name) {
        if (std::string(name) == "plain") return body;
        for (const auto& f : fields) if (f.first == name) return f.second;
        return "";
    }
    void send(int code, const char*, const String& text);
} http, *httpServer = &http;

static bool authorized = true;
static int status = 0, replies = 0;
static String response;
static bool checkAuth() { return authorized; }
static void sendJson(int code, const String& text) { status = code; response = text; ++replies; }
static void sendJsonError(int code, const String& text) { sendJson(code, String("{\"error\":\"") + text + "\"}"); }
void Http::send(int code, const char*, const String& text) { sendJson(code, text); }
static void sendSimplePage(const String&, const String&, const String& text) { sendJson(200, text); }
''' + rf_struct + '\n' + extracted + r'''

static void reset(const char* body = "") {
    http.fields.clear();
    http.body = body;
    status = 0;
    replies = 0;
    response = "";
    ESP.restarts = 0;
    WifiManager::saves = 0;
}

static WifiManager::Config seededConfig() {
    WifiManager::Config c{};
    c.ssid = "Elsje-Harbour";
    c.password = "harbour-psk";
    c.hostname = "elsje-v3";
    c.useStaticIP = true;
    c.staticIP = IPAddress(192, 168, 20, 42);
    c.subnet = IPAddress(255, 255, 255, 0);
    c.gateway = IPAddress(192, 168, 20, 1);
    c.dns1 = IPAddress(1, 1, 1, 1);
    c.dns2 = IPAddress(9, 9, 9, 9);
    c.tcpPort = 5055;
    c.tcpToken = "elsje-token";
    c.wifiPowerSave = false;
    c.wifiEnabled = true;
    return c;
}

int main() {
    RadioSettings::load();
    WifiManager::config = seededConfig();

    if (!BOARD.has_wifi) {
        reset();
        handleApiConfigGet();
        assert(status == 200 && response.find("wifi_enabled") == std::string::npos);
        reset("{\"wifi_enabled\":false}");
        handleApiConfigPost();
        assert(status == 400 && WifiManager::saves == 0 && ESP.restarts == 0);
        reset();
        http.fields = {{"wifi_form", "1"}};
        handleWifiSave();
        assert(status == 400 && WifiManager::saves == 0 && ESP.restarts == 0);
        std::cout << "PASS non-Wi-Fi board omits wifi_enabled and rejects POST /wifi and POST /api/config wifi_enabled\n";
        return 0;
    }

    // Auth gate on POST /wifi.
    authorized = false;
    reset();
    http.fields = {{"wifi_form", "1"}};
    handleWifiSave();
    assert(replies == 0 && WifiManager::saves == 0 && ESP.restarts == 0 && WifiManager::config.wifiEnabled);
    authorized = true;

    // Missing marker or invalid fields on POST /wifi fail closed (never disable Wi-Fi by accident).
    for (const auto& bad : std::vector<std::vector<std::pair<String, String>>>{
            {},
            {{"wifi_enabled", "0"}},
            {{"wifi_form", "0"}},
            {{"wifi_form", "1"}, {"wifi_enabled", "2"}},
            {{"wifi_form", "1"}, {"wifi_enabled", "1"}, {"wifi_enabled", "0"}},
            {{"wifi_form", "1"}, {"extra", "1"}}}) {
        reset();
        http.fields = bad;
        handleWifiSave();
        assert(status == 400 && WifiManager::saves == 0 && ESP.restarts == 0 && WifiManager::config.wifiEnabled);
    }

    // Newly booted OTA slot still in PENDING_VERIFY blocks disabling Wi-Fi with HTTP 409 so it cannot roll back.
    markedValid = false;
    currentOtaState = ESP_OTA_IMG_PENDING_VERIFY;
    reset();
    http.fields = {{"wifi_form", "1"}};
    handleWifiSave();
    assert(status == 409 && WifiManager::saves == 0 && ESP.restarts == 0 && WifiManager::config.wifiEnabled);
    reset("{\"wifi_enabled\":false}");
    handleApiConfigPost();
    assert(status == 409 && WifiManager::saves == 0 && ESP.restarts == 0 && WifiManager::config.wifiEnabled);

    // Once OTA slot is verified, POST /wifi disables Wi-Fi, returns recovery instructions, and retains ALL saved Wi-Fi fields.
    markedValid = true;
    currentOtaState = ESP_OTA_IMG_VALID;
    reset();
    http.fields = {{"wifi_form", "1"}};
    handleWifiSave();
    assert(status == 200 && WifiManager::saves == 1 && ESP.restarts == 1 && !WifiManager::config.wifiEnabled);
    assert(response.find("CMD_SET_WIFI_ENABLED") != std::string::npos);
    assert(response.find("5 seconds at boot") != std::string::npos);
    assert(WifiManager::config.ssid == "Elsje-Harbour" && WifiManager::config.password == "harbour-psk");
    assert(WifiManager::config.useStaticIP && WifiManager::config.staticIP == IPAddress(192, 168, 20, 42));
    assert(WifiManager::config.gateway == IPAddress(192, 168, 20, 1) && WifiManager::config.subnet == IPAddress(255, 255, 255, 0));
    assert(WifiManager::config.tcpToken == "elsje-token" && WifiManager::config.tcpPort == 5055 && !WifiManager::config.wifiPowerSave);

    // POST /network must never clobber wifiEnabled.
    reset();
    http.fields = {{"port", "5155"}};
    handleNetworkSave();
    assert(status == 200 && !WifiManager::config.wifiEnabled && WifiManager::config.tcpPort == 5155);

    // GET /api/config reflects wifi_enabled=false; POST /api/config re-enables Wi-Fi while retaining credentials.
    reset();
    handleApiConfigGet();
    assert(status == 200);
    JsonDocument doc;
    assert(!deserializeJson(doc, response));
    assert(doc["wifi_enabled"].is<bool>() && !doc["wifi_enabled"].as<bool>());

    reset("{\"wifi_enabled\":\"yes\"}");
    handleApiConfigPost();
    assert(status == 400 && WifiManager::saves == 0 && ESP.restarts == 0);

    reset("{\"wifi_enabled\":true}");
    handleApiConfigPost();
    assert(status == 200 && WifiManager::saves == 1 && ESP.restarts == 1 && WifiManager::config.wifiEnabled);
    assert(WifiManager::config.ssid == "Elsje-Harbour" && WifiManager::config.password == "harbour-psk");

    // POST /wifi with checkbox checked also keeps Wi-Fi enabled and retains config.
    WifiManager::config.wifiEnabled = false;
    reset();
    http.fields = {{"wifi_form", "1"}, {"wifi_enabled", "1"}};
    handleWifiSave();
    assert(status == 200 && WifiManager::saves == 1 && ESP.restarts == 1 && WifiManager::config.wifiEnabled);
    assert(WifiManager::config.ssid == "Elsje-Harbour" && WifiManager::config.password == "harbour-psk");
    std::cout << "PASS HTTP POST /wifi & /api/config: auth, form validation, OTA 409 guard, and full Wi-Fi config retention\n";
    return 0;
}
'''

    cpp = out / 'http_wifi.cpp'
    cpp.write_text(code)
    for board in ('BOARD_HELTEC_V3', 'BOARD_ETHERMESH_DUO'):
        exe = out / f'http_{board}'
        subprocess.run([
            'g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-Wno-missing-field-initializers',
            '-DARDUINO_ARCH_ESP32', f'-D{board}',
            '-DARDUINOJSON_ENABLE_ARDUINO_STRING=0',
            '-DARDUINOJSON_ENABLE_ARDUINO_STREAM=0',
            '-DARDUINOJSON_ENABLE_PROGMEM=0',
            f'-I{FW / "tools/radio_runtime_stubs"}',
            f'-I{FW / "include"}',
            f'-I{arduinojson}',
            str(cpp),
            str(FW / 'src/radio_settings.cpp'),
            '-o', str(exe),
        ], check=True)
        subprocess.run([str(exe)], check=True)


def main() -> None:
    arduinojson = find_arduinojson()
    with tempfile.TemporaryDirectory(prefix='openhop-wifi-enabled-', dir=os.environ.get('TMPDIR')) as directory:
        out = Path(directory)
        run_usb_protocol_tests(out)
        run_http_ota_config_tests(out, arduinojson)


if __name__ == '__main__':
    main()
