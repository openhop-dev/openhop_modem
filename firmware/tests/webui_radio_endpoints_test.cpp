#include "webui_shared.h"
#include <cassert>
#include <iostream>
#include <fstream>
#include <string>
using namespace WebUiShared;

int main(int argc, char** argv) {
    Model m;
    m.board="Test dual radio";
    m.capabilities.writableManagement=true;
    m.capabilities.radioSelection=true;
    m.capabilities.tcpPortConfiguration=true;
    m.capabilities.httpFirmwareUpload=true;
    m.capabilities.updateAvailable=true;
    m.config.tcpPort=5055;
    m.config.tcpPortReadOnly=true;
    m.config.tcpToken="secret-test-fixture";
    m.connectedClientIp="198.51.100.99"; // Legacy primary projection must not summarize two radios.
    RadioEndpointModel first;
    first.id=0; first.label="RF1"; first.tcpPort=5055;
    first.ready=true; first.txReady=true;
    first.connectedClientIp="192.0.2.10";
    first.radio.available=true; first.radio.frequencyHz=910525000;
    first.counters.rxPackets=11;
    RadioEndpointModel second=first;
    second.id=1; second.label="RF2<&\""; second.tcpPort=5056;
    second.ready=false; second.txReady=false;
    second.connectedClientIp="192.0.2.20";
    second.radio.frequencyHz=915000000;
    second.counters.rxPackets=22;
    m.radios={first,second};
    m.tcpPorts={{first.id,first.label,first.tcpPort},{second.id,second.label,second.tcpPort}};
    const auto html=renderRootPage(m);
    const auto settings=renderSettingsPage(m);
    const auto networkPage=renderNetworkPage(m);
    if (argc>1) std::ofstream(argv[1]) << networkPage;
    assert(settings.find("action='/radios'")!=std::string::npos);
    assert(settings.find("name='rf0'")!=std::string::npos);
    assert(settings.find("name='rf1'")!=std::string::npos);
    assert(settings.find("Save &amp; Reboot")!=std::string::npos);
    assert(settings.find("does not cut electrical power")!=std::string::npos);
    const auto stats=renderStatsPage(m);
    for (const auto* text : {&html,&stats}) {
        assert(text->find("Forwarding is handled by openHop.")==std::string::npos);
        assert(text->find("RF2&lt;&amp;&quot;")!=std::string::npos);
        assert(text->find("5056")!=std::string::npos);
        assert(text->find("192.0.2.10")!=std::string::npos);
        assert(text->find("192.0.2.20")!=std::string::npos);
        assert(text->find("198.51.100.99")==std::string::npos);
        assert(text->find("Not ready")!=std::string::npos);
        assert(text->find(".k{display:block;")!=std::string::npos);
        assert(text->find("overflow-wrap:anywhere")!=std::string::npos);
        assert(text->find("minmax(min(100%,220px),1fr)")!=std::string::npos);
    }
    assert(html.find("Radio status")!=std::string::npos);
    assert(html.find("class='kv radio-status'")!=std::string::npos);
    assert(html.find("<details class='radio-endpoint' open>")==std::string::npos);
    for (const auto* label : {"Frequency", "Bandwidth", "Spreading factor", "RX packets", "TX packets", "CRC errors"}) {
        assert(html.find(label)==std::string::npos);
        assert(stats.find(label)!=std::string::npos);
    }
    assert(stats.find("Radio endpoints")!=std::string::npos);
    assert(stats.find("<details class='radio-endpoint' open>")!=std::string::npos);
    assert(stats.find(".radio-endpoint .inside{margin-top:.75em}")!=std::string::npos);
    assert(settings.find("class='cli-example'")==std::string::npos);
    const auto ota = renderOtaPage(m);
    assert(ota.find("class='cli-example'")!=std::string::npos);
    assert(ota.find("secret-test-fixture")==std::string::npos);
    const auto networkForm=[](const std::string& page) {
        const auto start=page.find("<form method='POST' action='/network'");
        assert(start!=std::string::npos);
        const auto end=page.find("</form>",start);
        assert(end!=std::string::npos);
        return page.substr(start,end-start);
    };
    const auto portForm=[](const std::string& page) {
        const auto start=page.find("<form method='POST' action='/tcp-ports'");
        assert(start!=std::string::npos && "editable per-radio TCP port form is missing");
        const auto end=page.find("</form>",start);
        assert(end!=std::string::npos);
        return page.substr(start,end-start);
    };
    const auto network=networkForm(networkPage);
    const auto ports=portForm(networkPage);
    assert(networkPage.find("<h2>Radio TCP ports</h2>")!=std::string::npos);
    assert(network.find("name='port'")==std::string::npos);
    assert(network.find("action='/tcp-ports'")==std::string::npos); // Not a nested form.
    assert(network.find("name='static'")!=std::string::npos);
    assert(network.find("Save network settings")!=std::string::npos);
    assert(ports.find("RF1 TCP port")!=std::string::npos);
    assert(ports.find("RF2&lt;&amp;&quot; TCP port")!=std::string::npos);
    assert(ports.find("name='ports_form' value='1'")!=std::string::npos);
    assert(ports.find("name='port0'")!=std::string::npos && ports.find("name='port1'")!=std::string::npos);
    assert(ports.find("value='5055'")!=std::string::npos && ports.find("value='5056'")!=std::string::npos);
    assert(ports.find(" readonly")==std::string::npos && ports.find("<output")==std::string::npos);
    assert(ports.find("min='1' max='65535' step='1' required")!=std::string::npos);
    assert(ports.find("Save TCP ports &amp; Reboot")!=std::string::npos);
    assert(networkPage.find("cannot be changed here")==std::string::npos);
    for (unsigned count : {3U,4U}) {
        auto larger=m;
        while(larger.radios.size()<count) {
            auto endpoint=first;
            endpoint.id=static_cast<uint8_t>(larger.radios.size());
            endpoint.label="RF"+std::to_string(endpoint.id+1);
            endpoint.tcpPort=static_cast<uint16_t>(6200+endpoint.id*13);
            endpoint.enabled=false;
            larger.radios.push_back(endpoint);
            larger.tcpPorts.push_back({endpoint.id,endpoint.label,endpoint.tcpPort});
        }
        const auto form=portForm(renderNetworkPage(larger));
        for (const auto& endpoint : larger.radios) {
            assert(form.find(htmlEscape(endpoint.label)+" TCP port")!=std::string::npos);
            assert(form.find("name='port"+std::to_string(endpoint.id)+"'")!=std::string::npos);
            assert(form.find("value='"+std::to_string(endpoint.tcpPort)+"'")!=std::string::npos);
        }
        assert(form.find(" readonly")==std::string::npos);
    }
    SetupModel setup;
    setup.tcpPort=5055; setup.tcpPortReadOnly=true;
    assert(renderSetupPage(setup).find("value='5055' readonly")!=std::string::npos);
    if (argc>1) {
        Model wifiModel=m;
        wifiModel.capabilities.wifi=true;
        std::ofstream(argv[1]) << networkPage << '\n' << renderNetworkPage(wifiModel);
    }
    const auto json=renderRadiosJson(m);
    assert(json.find("secret-test-fixture")==std::string::npos);
    const auto aggregate=renderStatsJson(m);
    assert(aggregate.find("\"radios\":[")!=std::string::npos);
    std::cout << json << '\n';
    m.radios[1].enabled=false;
    const auto disabled=renderRootPage(m);
    assert(disabled.find("Disabled")!=std::string::npos);
    assert(renderSettingsPage(m).find("name='rf1' value='1' checked")==std::string::npos);
    assert(renderSettingsPage(m).find("name='rf0' value='1' checked")!=std::string::npos);
    assert(renderRadiosJson(m).find("\"enabled\":false")!=std::string::npos);
    // Match production capability/primary projection wiring: a disabled RF1
    // keeps the legacy Error projection, but multi-radio Stats must not show it
    // as an additional unqualified single-radio failure.
    m.capabilities.radio=true;
    m.radio.available=true;
    for (const unsigned mask : {0U, 2U, 1U}) {
        m.radio.state=(mask & 1U) ? "RX/Idle" : "Error";
        for (size_t slot=0; slot<m.radios.size(); ++slot) {
            auto& endpoint=m.radios[slot];
            endpoint.enabled=(mask & (1U << slot)) != 0;
            endpoint.ready=endpoint.enabled;
            endpoint.radio.state=endpoint.enabled ? "RX/Idle" : "Disabled";
        }
        const auto selectionStats=renderStatsPage(m);
        assert(selectionStats.find("<h2>Radio</h2>")==std::string::npos &&
               "multi-radio Stats must not display a duplicate legacy primary error");
        assert(selectionStats.find("Radio endpoints")!=std::string::npos);
        if (mask != 3U) assert(selectionStats.find("Disabled")!=std::string::npos);
    }
    auto fixedFallback=m;
    fixedFallback.radios.clear(); // No runtime snapshots: declared port controls still exist.
    const auto fallbackPorts=portForm(renderNetworkPage(fixedFallback));
    assert(fallbackPorts.find("name='port0'")!=std::string::npos && fallbackPorts.find("name='port1'")!=std::string::npos);
    auto unavailable=m;
    unavailable.tcpPorts.clear();
    assert(renderNetworkPage(unavailable).find("Radio port information is unavailable")!=std::string::npos);
    assert(renderNetworkPage(unavailable).find("action='/tcp-ports'")==std::string::npos);
    m.radios.clear(); m.tcpPorts.clear(); m.config.tcpPortReadOnly=false;
    m.capabilities.tcpPortConfiguration=false;
    const auto legacyNetwork=networkForm(renderNetworkPage(m));
    assert(legacyNetwork.find("type='number' name='port'")!=std::string::npos);
    assert(legacyNetwork.find("value='5055'")!=std::string::npos);
    assert(legacyNetwork.find(" readonly")==std::string::npos);
    assert(legacyNetwork.find("<output")==std::string::npos);
    assert(renderStatsPage(m).find("<h2>Radio</h2>")!=std::string::npos); // Legacy section retained.
    assert(renderRootPage(m).find("Radio endpoints")==std::string::npos);
    assert(renderRootPage(m).find("Radio status")==std::string::npos);
    assert(renderNetworkPage(m).find("value='5055' readonly")==std::string::npos);
    assert(renderStatsJson(m).find("\"radios\"")==std::string::npos);
}
