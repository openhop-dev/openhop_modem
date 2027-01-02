#include "webui_shared.h"

#include <cassert>
#include <iostream>
#include <string>

using namespace WebUiShared;

namespace {

void assertContains(const std::string& text, const std::string& expected) {
    if (text.find(expected) == std::string::npos) {
        std::cerr << "missing expected substring: " << expected << "\nfrom: " << text << "\n";
        assert(false);
    }
}

void assertNotContains(const std::string& text, const std::string& unexpected) {
    if (text.find(unexpected) != std::string::npos) {
        std::cerr << "unexpected substring: " << unexpected << "\nin: " << text << "\n";
        assert(false);
    }
}

Model makeEspModel() {
    Model model;
    model.board = "Heltec WiFi LoRa 32 V3";
    model.firmware = "1.2.3";
    model.hostname = "heltec-test";
    model.capabilities.wifi = true;
    model.capabilities.mdns = true;
    model.capabilities.wifiReset = true;
    model.capabilities.radio = true;
    model.capabilities.updateAvailable = true;
    model.capabilities.httpFirmwareUpload = true;
    model.capabilities.writableManagement = true;
    model.capabilities.exposeTcpToken = true;
    model.network.interfaceName = "Wi-Fi";
    model.network.live = true;
    model.network.currentIp = "192.168.1.42";
    model.network.subnet = "255.255.255.0";
    model.network.gateway = "192.168.1.1";
    model.network.dns1 = "1.1.1.1";
    model.network.dns2 = "8.8.8.8";
    model.network.hasWifiRssi = true;
    model.network.wifiRssiDbm = -51;
    model.config.tcpPort = 5055;
    model.radio.available = true;
    model.radio.state = "RX/Idle";
    model.radio.frequencyHz = 869618000;
    model.radio.bandwidthHz = 62500;
    model.radio.spreadingFactor = 8;
    model.radio.codingRate = 8;
    model.radio.txPowerDbm = 22;
    model.radio.syncword = 0x12;
    model.radio.preambleLength = 16;
    model.counters.rxPackets = 1234;
    model.counters.txPackets = 5678;
    model.counters.crcErrors = 9;
    model.counters.lastRssiDbm = -87;
    model.dieTemperatureC = 24;
    return model;
}

void testTextOnlyHeader() {
    const auto m = makeEspModel();
    const auto check = [](const std::string& page) {
        assertNotContains(page, "<img");
        assertNotContains(page, "data:image/");
        assertContains(page, ">openHop Modem</strong>");
        const auto lock = page.find("<meta name='darkreader-lock'>");
        const auto init = page.find("localStorage.ohTheme");
        assert(lock < init && init < page.find("<style>") && init < page.find("</head>"));
        assert(lock == page.rfind("<meta name='darkreader-lock'>"));
        assertContains(page, "color-scheme:dark");
        assertContains(page, "color-scheme:light");
        assertContains(page, "<button id='theme' type='button' hidden>");
        assert(page.find("id='theme'") < page.find("<form"));
        assert(page.find("id='theme'") == page.rfind("id='theme'"));
        assertNotContains(page, "prefers-color-scheme");
    };
    check(renderSetupPage({}));
    for (auto render : {renderRootPage, renderSettingsPage, renderNetworkPage,
                        renderStatsPage, renderOtaPage}) check(render(m));
}

void testSidebarActions() {
    Model m = makeEspModel();
    m.board = "Test <1>&";
    for (auto render : {renderRootPage, renderSettingsPage, renderNetworkPage,
                        renderStatsPage, renderOtaPage}) {
        const auto html = render(m);
        const auto aside = html.substr(html.find("<aside>"), html.find("</aside>") - html.find("<aside>"));
        assertContains(aside, "Restart modem</button>");
        assertContains(aside, "href='https://github.com/openhop-dev/openhop_modem' target='_blank' rel='noopener noreferrer'");
        assert(aside.find("Restart modem") < aside.find("GitHub"));
        assert(aside.find("GitHub") < aside.find("<footer>"));
        assertNotContains(aside, "<form");
        assertContains(html, "<dialog id='restart-confirm'");
        assertContains(html, "Restarting Test &lt;1&gt;&amp; will disconnect clients");
        assertContains(html, "autofocus>Cancel</button>");
        const auto submit = html.find("<form method='POST' action='/reboot'");
        assert(html.find("<dialog") < submit && submit < html.find("</dialog>"));
        assert(html.find("action='/reboot'") == html.rfind("action='/reboot'"));
    }
    m.capabilities.writableManagement = false;
    for (auto render : {renderRootPage, renderSettingsPage, renderNetworkPage,
                        renderStatsPage, renderOtaPage}) {
        const auto html = render(m);
        assertNotContains(html, "Restart modem</button>");
        assertNotContains(html, "action='/reboot'");
        assertContains(html, "https://github.com/openhop-dev/openhop_modem");
    }
    const auto setup = renderSetupPage({});
    assertNotContains(setup, "github.com");
    assertNotContains(setup, "restart-confirm");
}

void testOfflineDashboard() {
    Model m = makeEspModel();
    m.firmware = "v1.6.0-test<&";
    const auto dashboard = renderRootPage(m);
    const auto stats = renderStatsPage(m);
    const auto setup = renderSetupPage({});
    const auto settings = renderSettingsPage(m);
    const auto network = renderNetworkPage(m);
    for (const auto* page : {&dashboard, &stats, &setup, &network, &settings}) {
        assertContains(*page, "color-scheme:dark");
        assertContains(*page, "#05070d");
        assertContains(*page, "#0d121f");
        assertContains(*page, "#60a5fa");
        assertNotContains(*page, "@import");
        assertNotContains(*page, "<script src=");
        assertNotContains(*page, "<link rel='stylesheet'");
    }
    assertContains(dashboard, "v1.6.0-test&lt;&amp;");
    assertContains(dashboard, "href='/stats'");
    assertContains(dashboard, "<aside");
    assertContains(dashboard, "href='/settings'");
    assertContains(dashboard, "href='/network'");
    assertNotContains(dashboard.substr(dashboard.find("<main>")), "<form");
    assertContains(stats, "href='/'");
    assertContains(stats, "<h2>Radio</h2>");
    assertContains(stats, "<h2>Counters</h2>");
    assertContains(stats, "<h2>Network</h2>");
    for (const auto* page : {&dashboard, &stats, &network, &settings}) {
        assertContains(*page, "<aside>");
        assertContains(*page, "<summary>Menu</summary>");
        assertContains(*page, "href='/network'");
        assertContains(*page, "href='/settings'");
        assertContains(*page, "href='/stats'");
        assertContains(*page, "href='/ota'");
        assertNotContains(*page, "/ota.js");
        assertNotContains(*page, "action='/update'");
        assertNotContains(*page, "gh-check");
    }
    assertContains(settings, "href='/settings' aria-current='page'");
    assertContains(network, "href='/network' aria-current='page'");
    assertContains(settings, "<h2>Maintenance</h2>");
    assertContains(settings, "action='/reboot'");
    assertNotContains(settings, "action='/network'");
    assertContains(network, "action='/network'");
    assertNotContains(network, "action='/update'");
    assertNotContains(stats.substr(stats.find("<main>")), "<form");
    assertContains(network, "id='save-status'");
    assertContains(network, "[hidden]{display:none");
    assertContains(setup, "action='/save'");
    assertNotContains(setup, "href='/stats'");
    assertNotContains(setup, "href='/ota'");
    m.hostname = "lab<&";
    const auto ota = renderOtaPage(m);
    assertContains(ota, "href='/ota' aria-current='page'");
    assertContains(ota, "<h1>OTA</h1>");
    assertContains(ota, "v1.6.0-test&lt;&amp;");
    assertContains(ota, "lab&lt;&amp;.local/update");
    assertContains(ota, "id='gh-check'");
    assertContains(ota, "src='/ota.js'");
    assertContains(ota, "id='gh-manual'");
    assertContains(ota, "action='/update'");
    assertContains(ota, "enctype='multipart/form-data'");
    assertNotContains(ota, "action='/network'");
    assertNotContains(ota.substr(ota.find("<main>")), "action='/reboot'");
    assertNotContains(ota, "http-equiv='refresh'");
    // Only the shared theme is inline; the updater itself stays external.
    assertNotContains(ota, "<script>");
    assertContains(ota, "<script id='appearance'>");
    assertContains(ota, "<script id='theme-switch'>");
    assertNotContains(ota.substr(ota.find("<main>")), "localStorage");
    // Count the shared restart dialog in the allocation budget. No second page-sized buffer.
    assert(ota.size() <= 11264 && settings.size() < 11264);
    assert(ota.capacity() <= 11520 && settings.capacity() <= 12288);
    assert(dashboard.capacity() <= 10752 && network.size() <= 16384);
    assert(network.capacity() <= 16384);
    assert(stats.capacity() <= 13312);
    m.capabilities.updateAvailable = false;
    assert(renderOtaPage(m).empty());
    assertNotContains(renderRootPage(m), "href='/ota'");
}

void testEscapingHelpers() {
    assert(htmlEscape("<&>\"'") == "&lt;&amp;&gt;&quot;&#39;");
    assert(jsonEscape("\"\\\n\r\t\b\f\x01") == "\\\"\\\\\\n\\r\\t\\b\\f\\u0001");
}

void testSetupPageEscapesUserAndScanValues() {
    SetupModel setup;
    setup.savedSsid = "A'&<";
    setup.password = "p'\"<&";
    setup.hostname = "h'\"<&";
    setup.tcpPort = 5055;
    setup.networks.push_back({"A'&<", -42});

    const std::string html = renderSetupPage(setup);
    assertContains(html, "value='A&#39;&amp;&lt;' selected");
    assertContains(html, "value='p&#39;&quot;&lt;&amp;'");
    assertContains(html, "value='h&#39;&quot;&lt;&amp;'");
    assertNotContains(html, "value='A'&<'");
}

void testJsonUsesNullForUnavailableValuesAndEscapesStrings() {
    Model model = makeEspModel();
    model.board = "board\"\\\n";
    model.battery.available = true;
    model.battery.voltageValid = false;
    model.connectedClientIp.clear();
    model.network.subnet.clear();
    model.uptimeSec = 90061;

    const std::string system = renderSystemJson(model);
    assertContains(system, "\"board\":\"board\\\"\\\\\\n\"");
    assertContains(system, "\"connected_client_ip\":null");
    assertContains(system, "\"battery_voltage_mv\":null");
    assertContains(system, "\"uptime\":\"1d 01:01:01\"");

    const std::string network = renderNetworkJson(model);
    assertContains(network, "\"subnet\":null");
}

void testEspRootPreservesCurrentControls() {
    Model model = makeEspModel();
    model.capabilities.wifiAntennaSelection = true;
    model.capabilities.gps = true;
    model.gps.available = true;

    const std::string html = renderSettingsPage(model);
    assertNotContains(html, "firmware.bin");
    assertContains(renderOtaPage(model), "firmware.bin");
    assertContains(renderOtaPage(model), "action='/update'");
    const std::string network = renderNetworkPage(model);
    assertContains(network, "Wi-Fi Radio");
    assertContains(network, "action='/wifi'");
    assertContains(network, "name='wifi_form' value='1'");
    assertContains(network, "id='wifi_enabled' name='wifi_enabled' value='1' checked");
    assertContains(network, "<dialog id='wifi-off-confirm'");
    assertContains(network, "CMD_SET_WIFI_ENABLED");
    assertContains(network, "CMD_SET_WIFI");
    assertContains(network, "5 seconds at boot");
    assertContains(network, "Wi-Fi Setup Mode");
    assertContains(network, "wifi_ant_ext");
    assertContains(renderStatsPage(model), "Wi-Fi radio</span><span class='v'>Enabled");
    assertContains(renderConfigJson(model), "\"wifi_enabled\":true");
    assertContains(renderNetworkJson(model), "\"wifi_enabled\":true");
    model.config.wifiEnabled = false;
    const std::string disabledNet = renderNetworkPage(model);
    assertContains(disabledNet, "id='wifi_enabled' name='wifi_enabled' value='1'><label");
    assertContains(renderRootPage(model), "<dt>Wi-Fi radio</dt><dd>Disabled</dd>");
    assertContains(renderStatsPage(model), "Wi-Fi radio</span><span class='v'>Disabled");
    assertContains(renderConfigJson(model), "\"wifi_enabled\":false");
    assertContains(renderNetworkJson(model), "\"wifi_enabled\":false");
    model.config.wifiEnabled = true;
    assertContains( html, "<summary>GPS</summary>");
    assertContains(renderRootPage(model), "heltec-test.local");
    assertNotContains(html, "Ethernet OTA unavailable");
}

void testEthernetRootHasOnlyEthernetControlsAndHonestOtaStatus() {
    Model model = makeEspModel();
    model.board = "RAK4631 WisMesh Ethernet";
    model.hostname = "rak-gateway";
    model.capabilities = {};
    model.capabilities.ethernet = true;
    model.capabilities.radio = true;
    model.capabilities.battery = true;
    model.capabilities.gps = false;
    model.capabilities.updateAvailable = false;
    model.capabilities.httpFirmwareUpload = false;
    model.capabilities.writableManagement = true;
    model.capabilities.bleDfu = true;
    model.dfuBluetoothAddress = "C1:23:45:67:89:AC";
    model.updateUnavailableReason =
        "Ethernet firmware update is unavailable until the installed bootloader handoff is verified.";
    model.network.interfaceName = "Ethernet";
    model.network.linkState = "up";
    model.network.mac = "AA:BB:CC:DD:EE:FF";
    model.network.tcpStatus = "connected";
    model.network.currentIp = "10.0.0.20";
    model.network.subnet = "255.255.255.0";
    model.network.gateway = "10.0.0.1";
    model.network.dns1 = "10.0.0.1";
    model.network.dns2.clear();
    model.config.useStaticIp = false;
    model.battery.available = true;
    model.battery.voltageValid = false;

    const std::string html = renderSettingsPage(model);
    const auto root = renderRootPage(model);
    const auto network = renderNetworkPage(model);
    assert(root.capacity() <= 11776);
    assert(root.size() <= 16384 && network.size() <= 16384);
    // The W5100S server rejects any single response over 16 KiB.
    assert(html.size() <= 16384);
    assert(renderStatsPage(model).size() <= 16384);
    assert(renderOtaPage(model).empty());
    for (const auto* view : {&html, &root, &network}) {
        assertNotContains(*view, "href='/ota'");
        assertNotContains(*view, "/ota.js");
    }
    assertContains(html, "Ethernet OTA unavailable");
    assertContains(html, model.updateUnavailableReason);
    assertContains(root, "DHCP mode");
    assertContains(root, "10.0.0.20");
    assertContains(network, "255.255.255.0");
    assertContains(network, "10.0.0.1");
    assertContains(root, "AA:BB:CC:DD:EE:FF");
    assertContains(root, "rak-gateway");
    assertContains(root, "connected");
    assertContains(root, "Battery</span><span class='v'>unknown");
    assertNotContains(network, "Wi-Fi Setup Mode");
    assertNotContains(network, "Wi-Fi Radio");
    assertNotContains(network, "action='/wifi'");
    assertNotContains(network, "wifi-off-confirm");
    assertNotContains(network, "wifi_ant_ext");
    assertNotContains(root, "Wi-Fi signal");
    assertNotContains(root, "rak-gateway.local");
    assertNotContains(html, "type='file'");
    assertNotContains(html, "<summary>GPS</summary>");
    assertContains(network, "action='/hostname'");
    assertContains(network, "action='/network'");
    assertContains(network, "data-reboot-save='hostname'");
    assertContains(network, "data-reboot-save='network'");
    assertContains(network, "new URLSearchParams(new FormData(form))");
    assertContains(network, "headers:{'Content-Type':'application/x-www-form-urlencoded'}");
    assertContains(network, "location.replace(target)");
    assertContains(network, "Settings saved. Modem is rebooting");
    assertContains(network, "name='port'");
    assertContains(network, "value='5055'");
    assertContains(html, "action='/token'");
    assertContains(html, "action='/auth'");
    assertContains(html, "action='/reboot'");
    assertContains(html, "action='/dfu/ble'");
    assertContains(html, "Expected <code>4631_DFU</code> address: <code>C1:23:45:67:89:AC</code>");
    assertContains(html, "different from the application address");
    assertContains(html, "Ethernet and port 5055 will disconnect");
    assertContains(html, "return confirm(");

    model.config.tcpToken = "do-not-export";
    model.config.tcpTokenSet = true;
    const std::string config = renderConfigJson(model);
    assertNotContains(config, "do-not-export");
    assertNotContains(config, "\"tcp_token\"");
    assertContains(config, "\"tcp_token_set\":true");
    assertNotContains(config, "wifi_enabled");
    assertNotContains(renderNetworkJson(model), "wifi_enabled");
}

void testCapabilitiesControlOptionalSectionsAndFields() {
    Model model = makeEspModel();
    model.capabilities.radio = false;
    model.radio.available = false;
    model.capabilities.battery = false;
    model.capabilities.gps = false;
    model.capabilities.heltecV43Controls = false;

    const std::string stats = renderStatsPage(model);
    assertNotContains(stats, "<h2>Radio</h2>");
    assertNotContains(stats, "Battery</span>");
    assertNotContains(stats, "GPS fix");

    const std::string config = renderConfigJson(model);
    assertNotContains(config, "wifi_external_antenna");
    assertContains(config, "\"wifi_enabled\":true");
    assertNotContains(config, "heltec_v43_external_lna_enabled");
    assertContains(config, "\"gps_available\":false");
}

void testStatsRenderIntegralValuesWithoutFormatFragments() {
    const std::string stats = renderStatsPage(makeEspModel());
    assertContains(stats, "Spreading factor</span><span class='v'>SF8");
    assertContains(stats, "Coding rate</span><span class='v'>4/8");
    assertContains(stats, "TX power</span><span class='v'>22 dBm");
    assertContains(stats, "Preamble</span><span class='v'>16");
    assertNotContains(stats, "Auto CAD");
    assertContains(stats, "RX packets</span><span class='v'>1234");
    assertContains(stats, "TX packets</span><span class='v'>5678");
    assertContains(stats, "CRC errors</span><span class='v'>9");
    assertContains(stats, "Last RSSI</span><span class='v'>-87 dBm");
    assertContains(stats, "Die temperature</span><span class='v'>24 C");
    assertContains(stats, "Port</span><span class='v'>5055");
    assertNotContains(stats, "<span class='v'>lu");
    assertNotContains(stats, "<span class='v'>ld");
}

void testOptionalBoardTemperatureRendering() {
    Model model = makeEspModel();
    model.boardTemperatureAvailable = true;
    model.boardTemperatureC = 46.5f;
    model.capabilities.boardTemperature = true;
    model.capabilities.boardFan = true;
    model.boardFanEnabled = true;
    const std::string stats = renderStatsPage(model);
    assertContains(stats, "Board temperature</span><span class='v'>46.5 C");
    assertContains(stats, "Cooling fan</span><span class='v'>ON");
    assertContains(renderStatsJson(model), "\"board_fan_enabled\":true");

    model.boardTemperatureAvailable = false;
    model.capabilities.boardTemperature = false;
    model.capabilities.boardFan = false;
    assertNotContains(renderStatsPage(model), "Board temperature</span>");
    assertNotContains(renderStatsPage(model), "Cooling fan</span>");
}

void testStationG3RfFrontEndPanel() {
    Model model = makeEspModel();
    model.capabilities.stationG3RfControls = true;
    model.capabilities.stationAgcControls = true;
    model.config.stationG3PaHighPowerEnabled = true;
    model.config.stationG3LnaEnabled = false;
    const std::string html = renderSettingsPage(model);
    assertContains(html, "<summary>Station G3 RF Front-End</summary>");
    assertContains(html, "<summary>Station AGC Recovery</summary>");
    assert(html.capacity() <= 13312);
    assertContains(html, "action='/rf-pa'");
    assertContains(html, "id='g3_pa_high' name='g3_pa_high' value='1' checked");
    assertContains(html, "id='g3_lna_on' name='g3_lna_on' value='1'><label");

    model.capabilities.stationG3RfControls = false;
    assertNotContains(renderSettingsPage(model), "Station G3 RF Front-End");
}

void testSingleSlotBuffers() {
    // A theme must not double a response allocation on a populated modem.
    auto m = makeEspModel();
    m.firmware = "v1.6.0-heltec_v43";
    m.hostname = m.config.hostname = std::string(63, 'x');
    m.network.currentIp = m.network.gateway = m.network.dns1 = m.network.dns2 = "198.100.200.221";
    m.capabilities.wifiAntennaSelection = true;
    assert(renderNetworkPage(m).capacity() <= 16384);
    m.capabilities = {};
    m.capabilities.bleDfu = m.capabilities.ethernet = m.capabilities.radio = true;
    m.capabilities.battery = m.capabilities.gps = m.capabilities.writableManagement = true;
    m.board = "RAK4631 WisMesh Ethernet";
    m.firmware = "v1.6.0-rak4631_wismesh_eth";
    m.network.interfaceName = "Ethernet";
    m.network.hasWifiRssi = false;
    m.network.mac = "02:00:00:00:00:01";
    m.dfuBluetoothAddress = m.network.mac;
    m.gps.enabled = m.gps.fixValid = true;
    m.updateUnavailableReason = "Stock bootloader does not support Ethernet OTA. Use the USB recovery path.";
    m.radios.resize(1);
#if OPENHOP_GFSK_RX
    auto& d = m.radios.front().rxDiagnostics;
    d.mode = "GFSK";
    d.activity = "Listening";
    d.gfsk = d.duplex = true;
    d.activeHz = 915000000;
    d.gfskCrc = d.sessionRx = d.sessionTx = d.gfskDelivered = UINT32_MAX;
    for (unsigned i = 0; i < d.crcHistory.capacity; ++i)
        d.crcHistory.record({"crc", UINT32_MAX - i, 0, 0, 0, 66, true, false}, 3, UINT32_MAX - i, i);
#if OPENHOP_GFSK_TX
    d.tx.last.reason = "low_dio_done";
    d.tx.last.sampled = d.tx.last.rearmAttempted = d.tx.last.rearmed = true;
#endif
#endif
    assert(renderRootPage(m).capacity() <= 11776);
    assert(renderSettingsPage(m).capacity() <= 13312);
    assert(renderStatsPage(m).capacity() <= 16384);
}

}  // namespace

int main() {
    testTextOnlyHeader();
    testSidebarActions();
    testOfflineDashboard();
    testEscapingHelpers();
    testSetupPageEscapesUserAndScanValues();
    testJsonUsesNullForUnavailableValuesAndEscapesStrings();
    testEspRootPreservesCurrentControls();
    testEthernetRootHasOnlyEthernetControlsAndHonestOtaStatus();
    testCapabilitiesControlOptionalSectionsAndFields();
    testStatsRenderIntegralValuesWithoutFormatFragments();
    testOptionalBoardTemperatureRendering();
    testStationG3RfFrontEndPanel();
    testSingleSlotBuffers();
    std::cout << "webui shared renderer tests passed\n";
    return 0;
}
