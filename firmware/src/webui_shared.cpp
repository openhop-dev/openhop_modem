#include "webui_shared.h"

#include <cstdio>
#include <type_traits>

namespace WebUiShared {
namespace {

std::string quote(const std::string& value) { return "\"" + jsonEscape(value) + "\""; }
std::string boolean(bool value) { return value ? "true" : "false"; }
std::string nullableString(const std::string& value) { return value.empty() ? "null" : quote(value); }

template <typename T>
std::string number(T value) {
    static_assert(std::is_integral<T>::value && !std::is_same<T, bool>::value,
                  "number() requires a non-boolean integer");
    using Unsigned = typename std::make_unsigned<T>::type;
    const bool negative = std::is_signed<T>::value && value < 0;
    Unsigned magnitude = static_cast<Unsigned>(value);
    if (negative) magnitude = static_cast<Unsigned>(0) - magnitude;

    char buffer[32];
    char* cursor = buffer + sizeof(buffer);
    *--cursor = '\0';
    do {
        *--cursor = static_cast<char>('0' + (magnitude % 10));
        magnitude = static_cast<Unsigned>(magnitude / 10);
    } while (magnitude != 0);
    if (negative) *--cursor = '-';
    return cursor;
}

std::string fixed(double value, int precision) {
    char buffer[48];
    std::snprintf(buffer, sizeof(buffer), "%.*f", precision, value);
    return buffer;
}

std::string uptime(uint32_t seconds) {
    const uint32_t days = seconds / 86400;
    const uint32_t hours = (seconds % 86400) / 3600;
    const uint32_t minutes = (seconds % 3600) / 60;
    const uint32_t secs = seconds % 60;
    char buffer[40];
    if (days) {
        std::snprintf(buffer, sizeof(buffer), "%lud %02lu:%02lu:%02lu",
                      static_cast<unsigned long>(days),
                      static_cast<unsigned long>(hours),
                      static_cast<unsigned long>(minutes),
                      static_cast<unsigned long>(secs));
    } else {
        std::snprintf(buffer, sizeof(buffer), "%02lu:%02lu:%02lu",
                      static_cast<unsigned long>(hours),
                      static_cast<unsigned long>(minutes),
                      static_cast<unsigned long>(secs));
    }
    return buffer;
}

std::string hexSyncword(uint16_t value) {
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "0x%x", static_cast<unsigned>(value));
    return buffer;
}

std::string preferredIp(bool useStatic, const std::string& saved, const std::string& live) {
    if (useStatic && !saved.empty()) return saved;
    if (!useStatic && !live.empty()) return live;
    return saved;
}

std::string display(const std::string& value, const char* unavailable = "unknown") {
    return value.empty() ? unavailable : htmlEscape(value);
}

void appendKv(std::string& body, const char* key, const std::string& value) {
    body += "<div class='kv'><span class='k'>";
    body += key;
    body += "</span><span class='v'>";
    body += value;
    body += "</span></div>";
}


// Shared by management and stats so endpoint markup has the same layout on both.
const char* managementLayoutCss() {
    return ".grid{grid-template-columns:repeat(auto-fit,minmax(min(100%,220px),1fr))}"
           ".grid>*{min-width:0}"
           ".kv{border:1px solid #ddd;border-radius:8px;background:#fff;padding:.7em .8em}"
           ".k{display:block;color:#666;font-size:.9em;margin-bottom:.2em}"
           ".v{display:block;font-weight:600;overflow-wrap:anywhere}"
           ".radio-endpoint{border:1px solid #ddd;border-radius:8px;padding:.8em;margin:0 0 1em;background:#fff}"
           ".radio-endpoint>summary{cursor:pointer;font-weight:700}"
           ".radio-endpoint .inside{margin-top:.75em}"
           ".summary p{display:grid;grid-template-columns:11.5em minmax(0,1fr);gap:.15em .6em;overflow-wrap:anywhere}"
           ".summary strong{min-width:0;white-space:nowrap}.summary p.m{display:block}"
           ".cli-alternative{margin-top:1.25em}"
           ".cli-example{display:block;max-width:100%;margin-top:.45em;padding:.7em .8em;white-space:pre;overflow-x:auto}"
           "@media(max-width:480px){.summary p{grid-template-columns:minmax(0,1fr)}}";
}

#if OPENHOP_GFSK_RX
// Use only the cached per-owner snapshot. Saved LoRa settings are not
// observations of the current GFSK frequency.
std::string operatingText(const RxDiagnostics& d) {
    std::string text = d.gfsk ? "GFSK (GDFU profile)" : htmlEscape(d.mode);
    text += " &middot; " + htmlEscape(d.activity);
    if (d.activeHz) text += " &middot; " + fixed(d.activeHz / 1e6, 3) + " MHz";
    return text;
}

std::string liveMode(const RadioEndpointModel& e) {
    return "<span data-mode='" + number(e.id) + "'>" + operatingText(e.rxDiagnostics) + "</span>";
}

// Never reload the settings form. Poll serially, and stop while hidden.
constexpr char modeRefresh[] = R"HTML(<script>(()=>{
const rows=document.querySelectorAll('[data-mode]');
async function refresh(){
  if(document.hidden){setTimeout(refresh,3000);return;}
  const ctrl=new AbortController(), timer=setTimeout(()=>ctrl.abort(),4000);
  try{
    const res=await fetch('/api/radios',{cache:'no-store',signal:ctrl.signal});
    if(!res.ok)throw Error();
    const radios=await res.json();
    for(const el of rows){
      const op=radios.find(r=>String(r.id)===el.dataset.mode)?.operating;
      if(!op)throw Error();
      const mode=op.session?'GFSK (GDFU profile)':op.mode;
      const freq=op.active_frequency_hz?' · '+(op.active_frequency_hz/1e6).toFixed(3)+' MHz':'';
      el.textContent=mode+' · '+op.activity+freq;
    }
  }catch{for(const el of rows)el.textContent='Status unavailable · retrying';}
  finally{clearTimeout(timer);setTimeout(refresh,3000);}
}
if(rows.length)setTimeout(refresh,3000);
})();</script>)HTML";

void appendGfskStats(std::string& body, const RadioEndpointModel& e) {
    const auto& d = e.rxDiagnostics;
    if (!e.enabled) return;
    body += "<details class='radio-endpoint' data-gfsk='" + number(e.id) + "'><summary>";
    body += htmlEscape(e.label) + " GFSK diagnostics</summary><div class='inside'>";
    if (d.gfsk) {
        body += d.duplex ? "Duplex" : "RX only";
        body += " &middot; Lease: " + fixed(d.remainingMs / 1000.0, 1) + " s left";
        body += "<p>Session: " + number(d.sessionRx) + " RX / " + number(d.sessionTx) +
                " local TX / " + number(d.sessionDrops) + " drops</p>";
    }
    body += "<p>Since boot: " + number(d.gfskDelivered) + " RX / " + number(d.gfskTx) +
            " local TX / " + number(d.gfskDrops) + " drops / " + number(d.gfskCrc) + " PHY CRC errors</p>";
    body += "<p class='m'>CRC rejects also count as drops. Local TX does not confirm an ACK.</p>";
    body += "<p>Low-DIO RX: " + number(d.loraRecovered) + " LoRa / " + number(d.gfskRecovered) +
            " GFSK &middot; Invalid IRQ: " + number(d.invalidReads) + " &middot; DIO mismatches: " + number(d.dioMismatch) + "</p>";
    body += "<strong>Recent GFSK CRC events</strong>";
    if (!d.crcHistory.count) body += "<p class='m'>No CRC events since boot.</p>";
    for (unsigned i = 0; i < d.crcHistory.count; ++i) {
        const auto& ev = d.crcHistory.newest(i);
        char flags[8];
        std::snprintf(flags, sizeof(flags), "0x%04X", unsigned(ev.flags));
        body += "<p>#" + number(ev.sequence) + " at " + number(ev.atMs) + " ms &middot; Profile " + number(ev.profile);
        body += " &middot; IRQ " + std::string(flags) + (ev.valid ? "" : " invalid");
        body += ev.dio1 ? " &middot; DIO1 high" : " &middot; DIO1 low";
        body += " &middot; SPI " + number(ev.spiResult) + " &middot; " + number(ev.edgeDelta);
        body += ev.fromEntry ? " interrupts since entry</p>" : " interrupts since prior CRC</p>";
    }
    body += "</div></details>";
}
#endif

std::string radioEndpointsHtml(const Model& m, bool detailed = false) {
    if (m.radios.size() < 2) return "";
    std::string out = detailed ? "<h3>Radio endpoints</h3>" : "<h3>Radio status</h3><div class='grid'>";
    for (const auto& endpoint : m.radios) {
        if (!detailed) {
            out += "<div class='kv radio-status'><span class='k'>" + htmlEscape(endpoint.label) +
                   " &mdash; TCP " + number(endpoint.tcpPort) + "</span><span class='v'>" +
#if OPENHOP_GFSK_RX
                   liveMode(endpoint) +
#else
                   (!endpoint.enabled ? "Disabled" : endpoint.ready ? htmlEscape(endpoint.radio.state) : "Initialization failed (Not ready)") +
#endif
                   "</span><div class='m'>Client: " +
                   (endpoint.connectedClientIp.empty() ? "none" : htmlEscape(endpoint.connectedClientIp)) +
                   "</div><div class='m'>TX configuration: " +
                   (endpoint.txReady ? "Valid" : "Not ready") + "</div></div>";
            continue;
        }
        out += "<details class='radio-endpoint' open><summary>" + htmlEscape(endpoint.label) + " &mdash; TCP " + number(endpoint.tcpPort) + "</summary><div class='inside grid'>";
#if OPENHOP_GFSK_RX
        if (endpoint.enabled) appendKv(out, "State", operatingText(endpoint.rxDiagnostics));
        else
#endif
            appendKv(out, "State", !endpoint.enabled ? "Disabled" : endpoint.ready ? htmlEscape(endpoint.radio.state) : "Initialization failed (Not ready)");
        appendKv(out, "Client", endpoint.connectedClientIp.empty() ? "none" : htmlEscape(endpoint.connectedClientIp));
#if OPENHOP_GFSK_RX
        if (endpoint.enabled && endpoint.rxDiagnostics.gfsk) appendKv(out, "Saved LoRa frequency", fixed(endpoint.radio.frequencyHz / 1000000.0, 3) + " MHz");
        else
#endif
            appendKv(out, "Frequency", fixed(endpoint.radio.frequencyHz / 1000000.0, 3) + " MHz");
        appendKv(out, "Bandwidth", fixed(endpoint.radio.bandwidthHz / 1000.0, 1) + " kHz");
        appendKv(out, "Spreading factor", "SF" + number(endpoint.radio.spreadingFactor));
        appendKv(out, "TX configuration", endpoint.txReady ? "Valid" : "Not ready");
        appendKv(out, "RX packets", number(endpoint.counters.rxPackets));
        appendKv(out, "TX packets", number(endpoint.counters.txPackets));
        appendKv(out, "CRC errors", number(endpoint.counters.crcErrors));
        out += "</div></details>";
    }
    if (!detailed) out += "</div>";
    return out;
}

}  // namespace

std::string htmlEscape(const std::string& value) {
    std::string out;
    out.reserve(value.size() + 8);
    for (unsigned char c : value) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out += static_cast<char>(c); break;
        }
    }
    return out;
}

std::string jsonEscape(const std::string& value) {
    std::string out;
    out.reserve(value.size() + 8);
    static constexpr char HEX[] = "0123456789abcdef";
    for (unsigned char c : value) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out += HEX[c >> 4];
                    out += HEX[c & 0x0f];
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

std::string renderSetupPage(const SetupModel& m) {
    std::string body;
    body.reserve(6144);
    body += "<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'><title>openHop Modem Setup</title><style>body{font-family:system-ui,sans-serif;max-width:480px;margin:1em auto;padding:0 1em;color:#222}h1{font-size:1.3em}label{display:block;margin-top:1em;font-weight:600}input,select{width:100%;padding:.5em;box-sizing:border-box;font-size:1em}input[type=checkbox]{width:auto;margin-right:.5em}button{margin-top:1.5em;padding:.75em;width:100%;background:#3a7;color:#fff;border:0;font-size:1em;border-radius:4px}.hint{color:#666;font-size:.85em;font-weight:400}hr{margin:2em 0;border:0;border-top:1px solid #ddd}</style></head><body><h1>openHop Modem Setup</h1><form method='POST' action='/save'><label>Wi-Fi SSID</label><select name='ssid'><option value=''>-- select --</option>";
    for (const auto& network : m.networks) {
        const std::string ssid = htmlEscape(network.ssid);
        body += "<option value='" + ssid + "'";
        if (network.ssid == m.savedSsid) body += " selected";
        body += ">" + ssid + " (" + number(network.rssiDbm) + " dBm)</option>";
    }
    body += "</select><label>or manual SSID <span class='hint'>(overrides dropdown)</span></label><input type='text' name='ssid_manual' autocomplete='off'><label>Wi-Fi password</label><input type='password' name='password' value='" + htmlEscape(m.password) + "'>";
    if (m.wifiAntennaSelection) {
        body += "<label><input type='checkbox' name='wifi_ant_ext' value='1'";
        if (m.wifiExternalAntenna) body += " checked";
        body += "> Use external Wi-Fi antenna</label>";
    }
    if (m.heltecV43Controls) {
        body += "<label><input type='checkbox' name='v43_lna_on' value='1'";
        if (m.heltecV43ExternalLnaEnabled) body += " checked";
        body += "> Enable Heltec V4.3 external FEM RX LNA <span class='hint'>(RX only; TX always bypasses LNA)</span></label><label>agc.reset.interval seconds <span class='hint'>(0 disables; periodically resets AGC during long idle periods)</span><input name='agc_reset_interval_sec' type='number' min='0' max='3600' step='1' value='" + number(m.agcResetIntervalSec) + "'></label>";
    }
    body += "<label><input type='checkbox' name='static' value='1'";
    if (m.useStaticIp) body += " checked";
    body += "> Use static IP (otherwise DHCP)</label><label>Static IP</label><input type='text' name='ip' value='" + htmlEscape(m.staticIp) + "' placeholder='192.168.1.42'><label>Gateway</label><input type='text' name='gw' value='" + htmlEscape(m.gateway) + "' placeholder='192.168.1.1'><label>Subnet mask</label><input type='text' name='sn' value='" + htmlEscape(m.subnet) + "' placeholder='255.255.255.0'><label>DNS 1</label><input type='text' name='dns1' value='" + htmlEscape(m.dns1) + "' placeholder='1.1.1.1'><label>DNS 2</label><input type='text' name='dns2' value='" + htmlEscape(m.dns2) + "' placeholder='8.8.8.8'><hr><label>Hostname <span class='hint'>(optional; blank = default mDNS name)</span></label><input type='text' name='hostname' autocomplete='off' maxlength='32' value='" + htmlEscape(m.hostname) + "' placeholder='ethermesh-1w'><label>TCP port</label><input type='number' name='port' min='1' max='65535' value='" + number(m.tcpPort) + "'" + std::string(m.tcpPortReadOnly ? " readonly" : "") + "><label>TCP auth token <span class='hint'>(optional; empty = no auth)</span></label><input type='text' name='token' autocomplete='off' value='" + htmlEscape(m.tcpToken) + "'><button type='submit'>Save &amp; Restart</button></form></body></html>";
    return body;
}

std::string renderRootPage(const Model& m) {
    const std::string title = htmlEscape(m.board + " openHop Modem");
    const std::string ip = display(m.network.currentIp);
    const std::string host = htmlEscape(m.hostname);
    const std::string ipValue = htmlEscape(preferredIp(m.config.useStaticIp, m.config.staticIp, m.network.currentIp));
    const std::string subnetValue = htmlEscape(preferredIp(m.config.useStaticIp, m.config.subnet, m.network.subnet));
    const std::string gatewayValue = htmlEscape(preferredIp(m.config.useStaticIp, m.config.gateway, m.network.gateway));
    const std::string dns1Value = htmlEscape(preferredIp(m.config.useStaticIp, m.config.dns1, m.network.dns1));
    const std::string dns2Value = htmlEscape(preferredIp(m.config.useStaticIp, m.config.dns2, m.network.dns2));
    std::string leaseHint;
    if (m.config.useStaticIp) leaseHint = "Static mode is saved. These values are what the modem will use after reboot.";
    else if (m.network.live) leaseHint = "DHCP is active. These fields show the live lease from " + htmlEscape(m.network.interfaceName) + ".";
    else leaseHint = "DHCP is active. No live lease is available yet, so the fields are blank.";

    std::string body;
    body.reserve(9000);
    body += "<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'><title>" + title + "</title><style>body{font-family:system-ui,sans-serif;max-width:760px;margin:1.25em auto;padding:0 1em;color:#222;line-height:1.45}h2{margin:.2em 0 .35em}p{margin:.45em 0}.m{color:#666;font-size:.92em}.summary{background:#f7f7f7;border:1px solid #ddd;border-radius:8px;padding:.8em 1em;margin:1em 0 1.2em}.summary strong{display:inline-block;min-width:4.5em}.chips{margin-top:.55em}.chip{display:inline-block;background:#efefef;border:1px solid #ddd;border-radius:999px;padding:.2em .6em;margin:0 .35em .35em 0;font-size:.9em}details{border:1px solid #ddd;border-radius:8px;padding:.65em .8em;margin:0 0 .9em;background:#fff}summary{cursor:pointer;font-weight:700;list-style:none}summary::-webkit-details-marker{display:none}.inside{margin-top:.8em}.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:.75em 1em}label{display:block;margin-top:.8em;font-weight:600}input{width:100%;padding:.55em;box-sizing:border-box;font-size:1em;border:1px solid #ccc;border-radius:6px}input[type=file]{padding:.3em 0;border:0}input[type=checkbox]{width:auto;margin-right:.45em}.checkline{display:flex;align-items:center;gap:.35em;margin-top:.8em}button{margin-top:.9em;padding:.6em 1em;background:#2f6f5e;color:#fff;border:0;border-radius:6px;cursor:pointer}button.danger{background:#b3261e}button:disabled{background:#999;cursor:not-allowed}code{font-family:ui-monospace,SFMono-Regular,monospace;background:#f3f3f3;padding:.1em .35em;border-radius:4px}@media (max-width:640px){body{padding:0 .75em}}";
    body += managementLayoutCss();
    body += "</style></head><body><h2>" + title + "</h2><div class='summary'>";
    if (m.capabilities.mdns) body += "<p><strong>mDNS</strong> " + host + ".local</p>";
    else body += "<p><strong>Hostname</strong> " + host + "</p>";
    body += "<p><strong>IP</strong> " + ip + "</p><p><strong>Interface</strong> " + htmlEscape(m.network.interfaceName) + "</p>";
    if (m.radios.size() < 2) {
        body += "<p><strong>Current connection</strong> " + (m.connectedClientIp.empty() ? "none" : htmlEscape(m.connectedClientIp)) + "</p>";
#if OPENHOP_GFSK_RX
        if (!m.radios.empty()) body += "<p><strong>Radio mode</strong>" + liveMode(m.radios.front()) + "</p>";
#endif
    }
    if (m.capabilities.ethernet) {
        body += "<p><strong>Link</strong> " + display(m.network.linkState) + "</p><p><strong>MAC</strong> " + display(m.network.mac) + "</p><p><strong>TCP status</strong> " + display(m.network.tcpStatus) + "</p>";
    }
    body += "<div class='chips'><span class='chip'>" + std::string(m.config.tcpTokenSet ? "openHop protected" : "openHop open") + "</span><span class='chip'>" + std::string(m.config.useStaticIp ? "Static network saved" : "DHCP mode") + "</span></div><p class='m'><a href='/stats'>View stats page</a></p></div>";

    body += radioEndpointsHtml(m);
#if OPENHOP_GFSK_RX
    if (!m.radios.empty()) body += modeRefresh;
#endif

    if (m.capabilities.httpFirmwareUpload && m.capabilities.updateAvailable) {
        body += "<details open><summary>OTA Update</summary><div class='inside'><p>Upload an app-only <code>firmware.bin</code> over the LAN.</p><form method='POST' action='/update' enctype='multipart/form-data'><input type='file' name='firmware' accept='.bin' required><br><button type='submit'>Upload firmware.bin</button></form><p class='m cli-alternative'>CLI alternative: <code class='cli-example'>curl -u admin:&lt;password&gt; &#92;&#10;  -F firmware=@firmware.bin &#92;&#10;  http://" + host + (m.capabilities.mdns ? ".local" : "") + "/update</code></p></div></details>";
    } else {
        body += "<details open><summary>Ethernet OTA unavailable</summary><div class='inside'><p>" + htmlEscape(m.updateUnavailableReason.empty() ? "Firmware update is unavailable on this platform." : m.updateUnavailableReason) + "</p><button type='button' disabled>Firmware update unavailable</button></div></details>";
    }

    if (!m.capabilities.writableManagement && m.capabilities.ethernet) {
        body += "<details open><summary>Network Status</summary><div class='inside'><div class='grid'>";
        appendKv(body, "Mode", m.config.useStaticIp ? "Static" : "DHCP");
        appendKv(body, "IP", display(m.network.currentIp));
        appendKv(body, "Subnet", display(m.network.subnet));
        appendKv(body, "Gateway", display(m.network.gateway));
        appendKv(body, "DNS 1", display(m.network.dns1, "none"));
        appendKv(body, "DNS 2", display(m.network.dns2, "none"));
        for (const auto& route : m.network.dhcpRoutes) appendKv(body, "DHCP route", route);
        body += "</div></div></details>";
    }
    if (m.capabilities.writableManagement) {
    if (m.capabilities.radioSelection && !m.radios.empty()) {
        body += "<details><summary>Radios</summary><div class='inside'><form method='POST' action='/radios' data-reboot-save='radios'><input type='hidden' name='radio_form' value='1'>";
        for (const auto& endpoint : m.radios) {
            const std::string field = "rf" + number(endpoint.id);
            body += "<div class='checkline'><input type='checkbox' id='" + field + "' name='" + field + "' value='1'" + (endpoint.enabled ? " checked" : "") + "><label for='" + field + "'>Enable " + htmlEscape(endpoint.label) + "</label></div>";
        }
        body += "<button type='submit'>Save &amp; Reboot</button></form><p class='m'>Software disabling skips the radio driver but does not cut electrical power. All declared radios may be disabled; management remains available. Changes apply after reboot.</p></div></details>";
    }
    body += "<details><summary>Hostname</summary><div class='inside'><p>Controls the " + std::string(m.capabilities.mdns ? "mDNS / OTA hostname the modem advertises on the network." : "hostname shown by the modem on the network.") + "</p><form method='POST' action='/hostname' data-reboot-save='hostname'><label>" + std::string(m.capabilities.mdns ? "mDNS / OTA hostname" : "Hostname") + "</label><input type='text' name='hostname' autocomplete='off' maxlength='64' value='" + htmlEscape(m.config.hostname) + "' placeholder='leave blank for default'><button type='submit'>Save hostname</button></form><p class='m'>Blank resets to the board default. Reboot required.</p></div></details>";
    body += "<details><summary>Network</summary><div class='inside'><p>" + leaseHint + "</p><form method='POST' action='/network' data-reboot-save='network'><div class='checkline'><input type='checkbox' id='static' name='static' value='1'" + std::string(m.config.useStaticIp ? " checked" : "") + "><label for='static'>Use static IP instead of DHCP</label></div><div class='grid'><div><label>Static IP</label><input type='text' name='ip' value='" + ipValue + "' placeholder='192.168.1.42'></div><div><label>Subnet mask</label><input type='text' name='sn' value='" + subnetValue + "' placeholder='255.255.255.0'></div><div><label>Gateway</label><input type='text' name='gw' value='" + gatewayValue + "' placeholder='192.168.1.1'></div><div><label>DNS 1</label><input type='text' name='dns1' value='" + dns1Value + "' placeholder='1.1.1.1'></div><div><label>DNS 2</label><input type='text' name='dns2' value='" + dns2Value + "' placeholder='8.8.8.8'></div><div><label>Current source</label><div class='chip'>" + htmlEscape(m.network.interfaceName) + "</div></div></div>";
    if (m.capabilities.ethernet) {
        body += "<div class='grid'><div><label>Link</label><div class='chip'>" + display(m.network.linkState) + "</div></div><div><label>MAC</label><div class='chip'>" + display(m.network.mac) + "</div></div><div><label>TCP status</label><div class='chip'>" + display(m.network.tcpStatus) + "</div></div></div>";
    }
    if (m.capabilities.wifiAntennaSelection) {
        body += "<div class='checkline'><input type='checkbox' id='wifi_ant_ext' name='wifi_ant_ext' value='1'" + std::string(m.config.wifiExternalAntenna ? " checked" : "") + "><label for='wifi_ant_ext'>Use external Wi-Fi antenna</label></div>";
    }
    if (m.capabilities.wifi) {
        body += "<div class='checkline'><input type='checkbox' id='wifi_ps' name='wifi_ps' value='1'" + std::string(m.config.wifiPowerSave ? " checked" : "") + "><label for='wifi_ps' title='Disable for lower latency, higher power draw'>Wi-Fi power save</label></div>";
    }
    if (!m.capabilities.tcpPortConfiguration && !m.config.tcpPortReadOnly) {
        body += "<label>openHop TCP port</label><input type='number' name='port' min='1' max='65535' value='" + number(m.config.tcpPort) + "'><p class='m'>Port 80 is reserved for this management server.</p>";
    }
    body += "<button type='submit'>Save network settings</button></form>";
    if (m.capabilities.tcpPortConfiguration) {
        body += "<h3>Radio TCP ports</h3><p class='m'>Set a different TCP listener port for each radio, including disabled slots. Saving restarts the modem. Update each controller to match any changed port; HTTP management stays on port 80.</p>";
        if (m.tcpPorts.empty()) {
            body += "<p class='m'>Radio port information is unavailable. Reload before changing TCP ports.</p>";
        } else {
            body += "<form method='POST' action='/tcp-ports' data-reboot-save='tcp-ports'><input type='hidden' name='ports_form' value='1'><div class='grid'>";
            for (const auto& endpoint : m.tcpPorts) {
                const std::string id = "tcp-port-" + number(endpoint.id);
                body += "<div><label for='" + id + "'>" + htmlEscape(endpoint.label) + " TCP port</label><input id='" + id + "' name='port" + number(endpoint.id) + "' data-radio-port='" + number(endpoint.id) + "' type='number' min='1' max='65535' step='1' required value='" + number(endpoint.port) + "'></div>";
            }
            body += "</div><button type='submit'>Save TCP ports &amp; Reboot</button></form>";
        }
    }
    body += "</div></details>";
    }
    if (m.capabilities.stationAgcControls && m.capabilities.writableManagement) {
        body += "<details open><summary>Station AGC Recovery</summary><div class='inside'>"
                "<p>Optional workaround for receiver deafness. Each reset briefly interrupts reception; "
                "disabled by default. The recommended interval for affected stations is 4 seconds.</p>"
                "<form method='POST' action='/agc-reset'>"
                "<label>AGC reset interval (seconds; 0 disables)"
                "<input name='agc_reset_interval_sec' type='number' min='0' max='3600' step='1' required value='";
        body += number(m.config.agcResetIntervalSec);
        body += "'></label><button type='submit'>Save AGC interval</button>"
                "</form><p class='m'>Applies immediately and persists across reboots. "
                "Resets are deferred during active reception and for 10 seconds after TX.</p>"
                "</div></details>";
    }
    if (m.capabilities.stationG3RfControls && m.capabilities.writableManagement) {
        body += "<details open><summary>Station G3 RF Front-End</summary><div class='inside'>"
                "<p>Configure the Station G3 PA level on GPIO9 and receive-only external LNA on GPIO10.</p>"
                "<form method='POST' action='/rf-pa'>"
                "<div class='checkline'><input type='checkbox' id='g3_pa_high' name='g3_pa_high' value='1'";
        if (m.config.stationG3PaHighPowerEnabled) body += " checked";
        body += "><label for='g3_pa_high'>Enable higher PA mode</label></div>"
                "<div class='checkline'><input type='checkbox' id='g3_lna_on' name='g3_lna_on' value='1'";
        if (m.config.stationG3LnaEnabled) body += " checked";
        body += "><label for='g3_lna_on'>Enable Station G3 external RX LNA</label></div>"
                "<button type='submit'>Save RF front-end settings</button>"
                "</form><p class='m'>The external LNA is receive-only and is always bypassed before transmit. "
                "Disable it when local RF noise reduces SNR.</p>"
                "<p class='m'><strong>RF safety:</strong> remove the PA PL1 and LNA P jumpers for GPIO control. "
                "PA PL2 remains a physical jumper. Higher PA mode can produce substantially more antenna power; "
                "use a suitable antenna/load and comply with regional limits. The lower PA mode is the default.</p>"
                "</div></details>";
    }
    if (m.capabilities.heltecV43Controls) {
        body += "<details open><summary>Heltec V4.3 RF Front-End</summary><div class='inside'><p>Toggle the KCT8103L external RX LNA for receive only. The firmware always bypasses the FEM LNA during transmit so the TX path remains available.</p><form method='POST' action='/rf-lna'><div class='checkline'><input type='checkbox' id='v43_lna_on' name='v43_lna_on' value='1'" + std::string(m.config.heltecV43ExternalLnaEnabled ? " checked" : "") + "><label for='v43_lna_on'>Enable external FEM RX LNA</label></div><label>agc.reset.interval (seconds, 0 disables)<input name='agc_reset_interval_sec' type='number' min='0' max='3600' step='1' value='" + number(m.config.agcResetIntervalSec) + "'></label><p class='m'>Periodically restarts RX gain control during long idle periods to prevent strong out-of-band interference from clamping the noise floor.</p><button type='submit'>Save RF front-end settings</button></form><p class='m'>Settings apply immediately and persist across reboots. Unchecked LNA = GPIO5/CTX HIGH, external LNA bypassed.</p></div></details>";
    }
    if (m.capabilities.gps && m.capabilities.writableManagement) {
        body += "<details open><summary>GPS</summary><div class='inside'><p>Turn the onboard GPS receiver interface on only when location data is needed. Default is off to save battery.</p><form method='POST' action='/gps'><div class='checkline'><input type='checkbox' id='gps_enabled' name='gps_enabled' value='1'" + std::string(m.config.gpsEnabled ? " checked" : "") + "><label for='gps_enabled'>Enable GPS</label></div><button type='submit'>Save GPS setting</button></form><p class='m'>Saved atomically and applied after reboot.</p></div></details>";
    }
    if (m.capabilities.ethernet && (m.capabilities.battery || m.capabilities.gps)) {
        body += "<details open><summary>Device Status</summary><div class='inside'><div class='grid'>";
        if (m.capabilities.battery) {
            appendKv(body, "Battery", m.battery.voltageValid
                ? fixed(m.battery.voltageMv / 1000.0, 3) + " V" : "unknown");
        }
        if (m.capabilities.gps) {
            appendKv(body, "GPS fix", !m.gps.enabled ? "disabled" :
                (m.gps.fixValid ? "valid" : (m.gps.seen ? "no fix" : "waiting")));
        }
        body += "</div></div></details>";
    }
    if (m.capabilities.writableManagement) {
    body += "<details><summary>openHop Token</summary><div class='inside'><p>This token must match the <code>token</code> value in openHop so openHop can connect to the radio.</p><form method='POST' action='/token'><label>New openHop token</label><input type='password' name='token' autocomplete='new-password' maxlength='64'><label>Confirm openHop token</label><input type='password' name='confirm' autocomplete='new-password' maxlength='64'><button type='submit'>Save openHop token</button></form><p class='m'>Current mode: <span class='chip'>" + std::string(m.config.tcpTokenSet ? "Protected" : "Open") + "</span>. Leave both fields blank to clear it. Reboot required.</p></div></details><details><summary>HTTP Password</summary><div class='inside'><p>Protects this web page and management actions. Username: <code>admin</code>.</p><form method='POST' action='/auth'><label>New password</label><input type='password' name='password' autocomplete='new-password' required minlength='1' maxlength='64'><label>Confirm password</label><input type='password' name='confirm' autocomplete='new-password' required minlength='1' maxlength='64'><button type='submit'>Save password</button></form><p class='m'>Password changes take effect on the next request.</p></div></details>";
    if (m.capabilities.wifiReset) body += "<details><summary>Wi-Fi Setup Mode</summary><div class='inside'><p>Clear the saved modem configuration and reboot into the open <code>openHop-Modem-XXXX</code> setup AP.</p><form method='POST' action='/wifi-reset' onsubmit=\"return confirm('Clear saved modem configuration and reboot into Wi-Fi setup AP?');\"><button class='danger' type='submit'>Enter Wi-Fi Setup Mode</button></form><p class='m'>Use this before moving the modem to a different Wi-Fi network.</p></div></details>";
    body += "<details><summary>Reboot</summary><div class='inside'><p>Restart the modem without changing any settings.</p><form method='POST' action='/reboot'><button type='submit'>Reboot modem</button></form></div></details>";
    }
    if (m.capabilities.bleDfu) {
        body += "<details><summary>Bluetooth DFU</summary><div class='inside'><p>Enter the installed Nordic Bluetooth DFU bootloader. Ethernet and port 5055 will disconnect. Then use a Nordic-compatible DFU app to select <code>4631_DFU</code> and upload the nRF52 <code>firmware.zip</code>.</p>";
        if (!m.dfuBluetoothAddress.empty())
            body += "<p class='m'>Expected <code>4631_DFU</code> address: <code>" + htmlEscape(m.dfuBluetoothAddress) + "</code>. The DFU bootloader advertises an address different from the application address.</p>";
        body += "<form method='POST' action='/dfu/ble' onsubmit=\"return confirm('Enter Bluetooth DFU? Ethernet and port 5055 will disconnect until DFU completes or the device resets.');\"><button class='danger' type='submit'>Enter Bluetooth DFU</button></form><p class='m'>This action only enters DFU mode; it does not upload firmware over Ethernet.</p></div></details>";
    }
    if (m.capabilities.writableManagement) {
        body += "<div id='save-status' class='summary' hidden></div><script>(()=>{for(const form of document.querySelectorAll('form[data-reboot-save]')){form.addEventListener('submit',async event=>{event.preventDefault();const fields=new FormData(form);let target=location.origin+'/';if(form.dataset.rebootSave==='network'&&fields.has('static')){const ip=String(fields.get('ip')||'').trim();if(ip)target=location.protocol+'//'+ip+'/';}const status=document.getElementById('save-status');status.hidden=false;status.textContent='Saving settings...';for(const button of form.querySelectorAll('button'))button.disabled=true;try{const response=await fetch(form.action,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(new FormData(form)),credentials:'same-origin'});const message=await response.text();if(!response.ok)throw new Error(message||('HTTP '+response.status));status.textContent='Settings saved. Modem is rebooting. Returning to the main page...';if(form.dataset.rebootSave==='radios'||form.dataset.rebootSave==='tcp-ports'){const portSave=form.dataset.rebootSave==='tcp-ports';const wanted=portSave?Array.from(form.querySelectorAll('input[data-radio-port]'),input=>({id:Number(input.dataset.radioPort),tcp_port:Number(fields.get(input.name))})):Array.from(form.querySelectorAll('input[type=checkbox]'),input=>({id:Number(input.name.slice(2)),enabled:fields.has(input.name)}));const deadline=Date.now()+90000;status.textContent='Settings saved. Waiting for the modem to restart...';await new Promise(resolve=>setTimeout(resolve,1500));while(Date.now()<deadline){const controller=new AbortController();const timer=setTimeout(()=>controller.abort(),2500);try{const check=await fetch('/api/radios',{credentials:'same-origin',cache:'no-store',signal:controller.signal});if(check.ok){const radios=await check.json();if(Array.isArray(radios)&&radios.length===wanted.length&&wanted.every(w=>radios.some(r=>r.id===w.id&&(portSave?r.tcp_port===w.tcp_port:r.enabled===w.enabled)))){location.replace(target);return;}}}catch(error){}finally{clearTimeout(timer);}await new Promise(resolve=>setTimeout(resolve,1500));}status.textContent='Settings were saved, but automatic reconnection timed out. ';const link=document.createElement('a');link.href=target;link.textContent='Open modem page';status.appendChild(link);for(const button of form.querySelectorAll('button'))button.disabled=false;}else{setTimeout(()=>location.replace(target),7000);}}catch(error){status.textContent='Save failed: '+error.message;for(const button of form.querySelectorAll('button'))button.disabled=false;}});}})();</script>";
    }
    body += "</body></html>";
    return body;
}

std::string renderStatsPage(const Model& m) {
    std::string body;
    body.reserve(7000);
    body += "<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'><meta http-equiv='refresh' content='5'><title>Modem Stats</title><style>body{font-family:system-ui,sans-serif;max-width:760px;margin:1.25em auto;padding:0 1em;color:#222;line-height:1.45}h2{margin:.2em 0 .35em}h3{margin:1.2em 0 .45em}.m{color:#666;font-size:.92em}.card{background:#f7f7f7;border:1px solid #ddd;border-radius:8px;padding:.8em 1em;margin:1em 0}.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:.75em 1em}.kv{border:1px solid #ddd;border-radius:8px;background:#fff;padding:.7em .8em}.k{display:block;color:#666;font-size:.9em;margin-bottom:.2em}.v{font-weight:600}.actions{margin:1em 0}.actions a{margin-right:1em}code{font-family:ui-monospace,SFMono-Regular,monospace;background:#f3f3f3;padding:.1em .35em;border-radius:4px}@media (max-width:640px){body{padding:0 .75em}}";
    body += managementLayoutCss();
    body += "</style></head><body><h2>" + htmlEscape(m.board + " openHop Modem") + " Stats</h2><div class='actions'><a href='/'>Back to main page</a></div><p class='m'>Auto-refreshes every 5 seconds.</p><div class='card'><div class='grid'>";
    appendKv(body, "Firmware", htmlEscape(m.firmware));
    appendKv(body, "Hostname", htmlEscape(m.hostname) + (m.capabilities.mdns ? ".local" : ""));
    appendKv(body, "Current IP", display(m.network.currentIp));
    if (m.radios.size() < 2) appendKv(body, "Connected client", m.connectedClientIp.empty() ? "none" : htmlEscape(m.connectedClientIp));
    appendKv(body, "Interface", htmlEscape(m.network.interfaceName));
    if (m.network.hasWifiRssi) appendKv(body, "Wi-Fi signal", number(m.network.wifiRssiDbm) + " dBm");
    if (m.capabilities.ethernet) {
        appendKv(body, "Ethernet link", display(m.network.linkState));
        appendKv(body, "MAC", display(m.network.mac));
        appendKv(body, "TCP status", display(m.network.tcpStatus));
    }
    appendKv(body, "Uptime", uptime(m.uptimeSec));
    if (m.capabilities.battery) appendKv(body, "Battery", m.battery.voltageValid ? fixed(m.battery.voltageMv / 1000.0, 3) + " V" : "unknown");
    if (m.battery.chargeRateAvailable) appendKv(body, "Battery charge rate", m.battery.chargeRateValid ? fixed(m.battery.chargeRatePctPerHour, 3) + " %/hr" : "unknown");
    if (m.capabilities.gps && m.gps.enabled) {
        appendKv(body, "GPS fix", m.gps.fixValid ? "valid" : (m.gps.seen ? "no fix" : "waiting"));
        if (m.gps.fixValid) appendKv(body, "GPS location", fixed(m.gps.latitude, 6) + ", " + fixed(m.gps.longitude, 6));
    }
    body += "</div></div>";
    body += radioEndpointsHtml(m, true);
    // Multi-radio pages already expose each owner's state and parameters.
    // The legacy primary projection can be Error when RF1 is disabled normally.
    if (m.radios.size() < 2 && m.capabilities.radio && m.radio.available) {
        body += "<h3>Radio</h3><div class='grid'>";
#if OPENHOP_GFSK_RX
        if (!m.radios.empty()) appendKv(body, "State", operatingText(m.radios.front().rxDiagnostics));
        else
#endif
            appendKv(body, "State", htmlEscape(m.radio.state));
#if OPENHOP_GFSK_RX
        if (!m.radios.empty() && m.radios.front().rxDiagnostics.gfsk) appendKv(body, "Saved LoRa frequency", fixed(m.radio.frequencyHz / 1000000.0, 3) + " MHz");
        else
#endif
            appendKv(body, "Frequency", fixed(m.radio.frequencyHz / 1000000.0, 3) + " MHz");
        appendKv(body, "Bandwidth", fixed(m.radio.bandwidthHz / 1000.0, 1) + " kHz");
        appendKv(body, "Spreading factor", "SF" + number(m.radio.spreadingFactor));
        appendKv(body, "Coding rate", "4/" + number(m.radio.codingRate));
        appendKv(body, "TX power", number(m.radio.txPowerDbm) + " dBm");
        appendKv(body, "Syncword", hexSyncword(m.radio.syncword));
        appendKv(body, "Preamble", number(m.radio.preambleLength));
        body += "</div>";
    }
    body += "<h3>Counters</h3><div class='grid'>";
    appendKv(body, "RX packets", number(m.counters.rxPackets)); appendKv(body, "TX packets", number(m.counters.txPackets)); appendKv(body, "CRC errors", number(m.counters.crcErrors)); appendKv(body, "Last RSSI", number(m.counters.lastRssiDbm) + " dBm"); appendKv(body, "Last SNR", fixed(m.counters.lastSnrDb, 1) + " dB"); appendKv(body, "Noise floor", fixed(m.counters.noiseFloorDbm, 1) + " dBm"); appendKv(body, "Die temperature", number(m.dieTemperatureC) + " C"); if (m.capabilities.boardTemperature) appendKv(body, "Board temperature", m.boardTemperatureAvailable ? fixed(m.boardTemperatureC, 1) + " C" : "unknown"); if (m.capabilities.boardFan) appendKv(body, "Cooling fan", m.boardFanEnabled ? "ON" : "OFF");
    body += "</div><h3>Network</h3><div class='grid'>";
    appendKv(body, "Mode", m.config.useStaticIp ? "Static" : "DHCP"); appendKv(body, "Port", number(m.config.tcpPort));
    if (m.network.hasWifiRssi) appendKv(body, "Wi-Fi RSSI", number(m.network.wifiRssiDbm) + " dBm");
    if (m.capabilities.wifiAntennaSelection) appendKv(body, "Wi-Fi antenna", m.config.wifiExternalAntenna ? "External" : "Internal");
    if (m.capabilities.heltecV43Controls) appendKv(body, "Heltec V4.3 external LNA", m.config.heltecV43ExternalLnaEnabled ? "Enabled" : "Bypassed");
    appendKv(body, "Gateway", display(m.network.gateway, "none")); appendKv(body, "Subnet", display(m.network.subnet, "none")); appendKv(body, "DNS 1", display(m.network.dns1, "none")); appendKv(body, "DNS 2", display(m.network.dns2, "none"));
    for (const auto& route : m.network.dhcpRoutes) appendKv(body, "DHCP route", route);
    body += "</div>";
#if OPENHOP_GFSK_RX
    for (const auto& e : m.radios) appendGfskStats(body, e);
    // Keep the native disclosure open across the existing Stats refresh.
    if (!m.radios.empty()) body += R"HTML(<script>
for(const el of document.querySelectorAll('[data-gfsk]')){
  const key='gfsk.'+el.dataset.gfsk;
  try{el.open=sessionStorage.getItem(key)==='1';}catch{}
  el.ontoggle=()=>{try{sessionStorage.setItem(key,el.open?'1':'0');}catch{}};
}
</script>)HTML";
#endif
    body += "</body></html>";
    return body;
}

std::string renderSystemJson(const Model& m) {
    std::string out = "{\"board\":" + quote(m.board) + ",\"firmware\":" + quote(m.firmware) + ",\"hostname\":" + quote(m.hostname);
    out += ",\"mdns\":" + (m.capabilities.mdns ? quote(m.hostname + ".local") : std::string("null"));
    out += ",\"interface\":" + quote(m.network.interfaceName) + ",\"current_ip\":" + quote(m.network.currentIp) + ",\"connected_client_ip\":" + nullableString(m.connectedClientIp) + ",\"uptime_sec\":" + number(m.uptimeSec) + ",\"uptime\":" + quote(uptime(m.uptimeSec)) + ",\"die_temperature_c\":" + number(m.dieTemperatureC);
    if (m.capabilities.boardTemperature) out += ",\"board_temperature_c\":" + (m.boardTemperatureAvailable ? fixed(m.boardTemperatureC, 1) : "null");
    if (m.capabilities.boardFan) out += ",\"board_fan_enabled\":" + std::string(m.boardFanEnabled ? "true" : "false");
    out += ",\"battery_voltage_mv\":" + (m.battery.voltageValid ? number(m.battery.voltageMv) : "null") + ",\"battery_voltage_v\":" + (m.battery.voltageValid ? fixed(m.battery.voltageMv / 1000.0, 3) : "null");
    if (m.battery.chargeRateAvailable) out += ",\"battery_charge_rate_pct_per_hour\":" + (m.battery.chargeRateValid ? fixed(m.battery.chargeRatePctPerHour, 3) : "null");
    return out + "}";
}

std::string renderRadioJson(const Model& m) {
    std::string out = "{\"state\":" + quote(m.radio.state) + ",\"standby\":" + boolean(m.radio.standby) + ",\"auto_cad_enabled\":" + boolean(m.radio.autoCadEnabled) + ",\"frequency_hz\":" + number(m.radio.frequencyHz) + ",\"frequency_mhz\":" + fixed(m.radio.frequencyHz / 1000000.0, 3) + ",\"bandwidth_hz\":" + number(m.radio.bandwidthHz) + ",\"bandwidth_khz\":" + fixed(m.radio.bandwidthHz / 1000.0, 1) + ",\"spreading_factor\":" + number(m.radio.spreadingFactor) + ",\"coding_rate\":" + number(m.radio.codingRate) + ",\"tx_power_dbm\":" + number(m.radio.txPowerDbm) + ",\"syncword\":" + quote(hexSyncword(m.radio.syncword)) + ",\"syncword_value\":" + number(m.radio.syncword) + ",\"preamble_len\":" + number(m.radio.preambleLength);
    if (m.capabilities.heltecV43Controls) out += ",\"heltec_v43_external_lna_enabled\":" + boolean(m.config.heltecV43ExternalLnaEnabled) + ",\"heltec_v43_fem_lna_bypassed\":" + boolean(m.config.heltecV43FemLnaBypassed) + ",\"agc_reset_interval_sec\":" + number(m.config.agcResetIntervalSec);
    return out + "}";
}

#if OPENHOP_GFSK_RX
static std::string rxObservationJson(const RxObservation& s) {
    return "{\"reason\":" + quote(s.reason) + ",\"at_ms\":" + number(s.atMs) +
        ",\"age_ms\":" + number(s.ageMs) + ",\"bound_ms\":" + number(s.boundMs) +
        ",\"spi_result\":" + number(s.spiResult) + ",\"flags\":" + number(s.flags) +
        ",\"irq_valid\":" + boolean(s.valid) + ",\"dio1\":" + boolean(s.dio1) + "}";
}
static std::string operatingJson(const RxDiagnostics& d) {
    std::string out = "{\"mode\":" + quote(d.mode) + ",\"activity\":" + quote(d.activity);
    out += ",\"active_frequency_hz\":" + (d.activeHz ? number(d.activeHz) : "null");
    out += ",\"session\":";
    if (!d.gfsk) return out + "null}";
    out += "{\"profile\":" + number(d.profile) + ",\"duplex\":" + boolean(d.duplex);
    out += ",\"remaining_ms\":" + number(d.remainingMs) + ",\"rx\":" + number(d.sessionRx);
    out += ",\"tx\":" + number(d.sessionTx) + ",\"drops\":" + number(d.sessionDrops);
    return out + "}}";
}

static void appendCrcHistory(std::string& out, const GfskCrcHistory& history) {
    out += ",\"crc_history\":[";
    for (unsigned i = 0; i < history.count; ++i) {
        const auto& e = history.newest(i);
        if (i) out += ',';
        out += "{\"sequence\":" + number(e.sequence) + ",\"at_ms\":" + number(e.atMs);
        out += ",\"mode\":\"GFSK\",\"profile\":" + number(e.profile);
        out += ",\"flags\":" + number(e.flags) + ",\"dio1\":" + boolean(e.dio1);
        out += ",\"irq_valid\":" + boolean(e.valid) + ",\"spi_result\":" + number(e.spiResult);
        out += ",\"edge_delta\":" + number(e.edgeDelta) + ",\"from_entry\":" + boolean(e.fromEntry) + "}";
    }
    out += ']';
}

static std::string rxDiagnosticsJson(const RxDiagnostics& d) {
    std::string out = "{\"now_ms\":" + number(d.nowMs);
    out += ",\"last\":" + rxObservationJson(d.last);
    out += ",\"last_enter_busy\":" + rxObservationJson(d.lastBusy);
    out += ",\"last_invalid\":" + rxObservationJson(d.lastInvalid);
    out += ",\"last_recovery\":" + rxObservationJson(d.lastRecovery);
    out += ",\"fifo_exhausted\":" + number(d.fifoExhausted);
    out += ",\"gfsk\":" + boolean(d.gfsk) + ",\"pending\":" + boolean(d.pending);
    out += ",\"last_lora_ms\":" + number(d.lastLoRaMs);
    out += ",\"edges\":" + number(d.edges) + ",\"invalid_reads\":" + number(d.invalidReads);
    out += ",\"enter_busy\":" + number(d.enterBusy) + ",\"stale_clears\":" + number(d.staleClears);
    out += ",\"dio_mismatch\":" + number(d.dioMismatch) + ",\"fifo_retries\":" + number(d.fifoRetries);
    out += ",\"rx_rearms\":" + number(d.rxRearms) + ",\"rearm_failures\":" + number(d.rearmFailures);
    out += ",\"lora_recovered\":" + number(d.loraRecovered);
    out += ",\"gfsk_recovered\":" + number(d.gfskRecovered);
    out += ",\"gfsk_delivered\":" + number(d.gfskDelivered);
    out += ",\"gfsk_crc\":" + number(d.gfskCrc) + ",\"gfsk_drops\":" + number(d.gfskDrops);
    out += ",\"restore_ok\":" + number(d.restoreOk) + ",\"restore_failed\":" + number(d.restoreFailed);
    out += ",\"gfsk_tx\":" + number(d.gfskTx);
    appendCrcHistory(out, d.crcHistory);
    return out + "}";
}
#endif

std::string renderRadiosJson(const Model& m) {
    std::string out = "[";
    for (size_t i = 0; i < m.radios.size(); ++i) {
        if (i) out += ",";
        const auto& endpoint = m.radios[i];
        Model view;
        view.radio = endpoint.radio;
        view.counters = endpoint.counters;
        out += "{\"id\":" + number(endpoint.id) + ",\"label\":" + quote(endpoint.label);
        out += ",\"tcp_port\":" + number(endpoint.tcpPort);
        out += ",\"present\":" + boolean(endpoint.radio.available);
        out += ",\"enabled\":" + boolean(endpoint.enabled);
        out += ",\"ready\":" + boolean(endpoint.ready);
        out += ",\"tx_ready\":" + boolean(endpoint.txReady);
        out += ",\"busy\":" + boolean(endpoint.busy);
        out += ",\"connected_client_ip\":" + nullableString(endpoint.connectedClientIp);
        out += ",\"radio\":" + renderRadioJson(view);
#if OPENHOP_GFSK_RX
        out += ",\"operating\":" + operatingJson(endpoint.rxDiagnostics);
        out += ",\"rx_diagnostics\":" + rxDiagnosticsJson(endpoint.rxDiagnostics);
#endif
        out += ",\"counters\":" + renderCountersJson(view) + "}";
    }
    return out + "]";
}

std::string renderCountersJson(const Model& m) {
    return "{\"rx_packets\":" + number(m.counters.rxPackets) + ",\"tx_packets\":" + number(m.counters.txPackets) + ",\"crc_errors\":" + number(m.counters.crcErrors) + ",\"last_rssi_dbm\":" + number(m.counters.lastRssiDbm) + ",\"last_snr_db\":" + fixed(m.counters.lastSnrDb, 1) + ",\"noise_floor_dbm\":" + fixed(m.counters.noiseFloorDbm, 1) + "}";
}

std::string renderNetworkJson(const Model& m) {
    std::string out = "{\"mode\":" + quote(m.config.useStaticIp ? "static" : "dhcp") + ",\"use_static_ip\":" + boolean(m.config.useStaticIp) + ",\"interface\":" + quote(m.network.interfaceName) + ",\"live\":" + boolean(m.network.live) + ",\"current_ip\":" + quote(m.network.currentIp) + ",\"subnet\":" + nullableString(m.network.subnet) + ",\"gateway\":" + nullableString(m.network.gateway) + ",\"dns1\":" + nullableString(m.network.dns1) + ",\"dns2\":" + nullableString(m.network.dns2);
    if (m.network.hasWifiRssi) out += ",\"wifi_rssi_dbm\":" + number(m.network.wifiRssiDbm);
    if (m.capabilities.ethernet) out += ",\"link\":" + nullableString(m.network.linkState) + ",\"mac\":" + nullableString(m.network.mac) + ",\"tcp_status\":" + nullableString(m.network.tcpStatus);
    out += ",\"tcp_port\":" + number(m.config.tcpPort) + ",\"pymc_token_set\":" + boolean(m.config.tcpTokenSet) + ",\"dhcp_routes\":[";
    for (size_t i = 0; i < m.network.dhcpRoutes.size(); i++) {
        if (i) out += ",";
        out += quote(m.network.dhcpRoutes[i]);
    }
    out += "],\"saved\":{\"static_ip\":" + nullableString(m.config.staticIp) + ",\"subnet\":" + nullableString(m.config.subnet) + ",\"gateway\":" + nullableString(m.config.gateway) + ",\"dns1\":" + nullableString(m.config.dns1) + ",\"dns2\":" + nullableString(m.config.dns2) + "}}";
    return out;
}

std::string renderConfigJson(const Model& m) {
    std::string out = "{\"hostname\":" + quote(m.config.hostname) + ",\"effective_hostname\":" + quote(m.hostname);
    if (m.capabilities.exposeTcpToken) out += ",\"tcp_token\":" + quote(m.config.tcpToken);
    else out += ",\"tcp_token_set\":" + boolean(m.config.tcpTokenSet);
    out += ",\"tcp_port\":" + number(m.config.tcpPort) + ",\"use_static_ip\":" + boolean(m.config.useStaticIp) + ",\"static_ip\":" + nullableString(m.config.staticIp) + ",\"subnet\":" + nullableString(m.config.subnet) + ",\"gateway\":" + nullableString(m.config.gateway) + ",\"dns1\":" + nullableString(m.config.dns1) + ",\"dns2\":" + nullableString(m.config.dns2);
    if (m.capabilities.wifiAntennaSelection) out += ",\"wifi_external_antenna\":" + boolean(m.config.wifiExternalAntenna);
    if (m.capabilities.heltecV43Controls) out += ",\"heltec_v43_external_lna_enabled\":" + boolean(m.config.heltecV43ExternalLnaEnabled) + ",\"heltec_v43_fem_lna_bypassed\":" + boolean(m.config.heltecV43FemLnaBypassed) + ",\"agc_reset_interval_sec\":" + number(m.config.agcResetIntervalSec);
    out += ",\"gps_enabled\":" + boolean(m.config.gpsEnabled) + ",\"gps_available\":" + boolean(m.capabilities.gps) + "}";
    return out;
}

std::string renderGpsJson(const Model& m) {
    const auto& g = m.gps;
    std::string out = "{\"enabled\":" + boolean(g.enabled) + ",\"available\":" + boolean(g.available) + ",\"seen\":" + boolean(g.seen) + ",\"fix\":{\"valid\":" + boolean(g.fixValid) + ",\"quality\":" + number(g.fixQuality) + "},\"position\":{\"latitude\":" + (g.fixValid ? fixed(g.latitude, 6) : "null") + ",\"longitude\":" + (g.fixValid ? fixed(g.longitude, 6) : "null") + ",\"altitude_m\":" + (g.altitudeValid ? fixed(g.altitudeM, 1) : "null") + "},\"satellites\":{\"used_count\":" + number(g.satellitesUsed) + ",\"in_view_count\":" + number(g.satellitesInView) + ",\"in_view\":[";
    for (size_t i = 0; i < g.satellites.size(); ++i) {
        if (i) out += ',';
        const auto& sat = g.satellites[i];
        out += "{\"prn\":" + quote(sat.prn) + ",\"elevation_degrees\":" + (sat.elevationValid ? number(sat.elevationDegrees) : "null") + ",\"azimuth_degrees\":" + (sat.azimuthValid ? number(sat.azimuthDegrees) : "null") + ",\"snr_db\":" + (sat.snrValid ? fixed(sat.snrDb, 1) : "null") + "}";
    }
    out += "],\"time\":{\"utc_time\":" + nullableString(g.utcTime) + ",\"date\":" + nullableString(g.date) + ",\"datetime_utc\":" + nullableString(g.datetimeUtc) + "},\"motion\":{\"speed_kmh\":" + (g.speedValid ? fixed(g.speedKmh, 2) : "null") + ",\"course_degrees\":" + (g.courseValid ? fixed(g.courseDegrees, 2) : "null") + "},\"nmea\":{\"last_sentence_type\":" + nullableString(g.lastSentenceType) + ",\"valid_sentence_count\":" + number(g.validSentenceCount) + ",\"invalid_checksum_count\":" + number(g.invalidChecksumCount) + ",\"raw_byte_count\":" + number(g.rawByteCount) + ",\"config_command_count\":" + number(g.configCommandCount) + ",\"uart_rx_pin\":" + number(g.uartRxPin) + ",\"uart_tx_pin\":" + number(g.uartTxPin) + ",\"uart_baud\":" + number(g.uartBaud) + ",\"enable_pin\":" + number(g.enablePin) + ",\"reset_pin\":" + number(g.resetPin) + ",\"age_ms\":" + (g.ageValid ? number(g.ageMs) : "null") + "}}";
    return out;
}

std::string renderStatsJson(const Model& m) {
    std::string out = "{\"battery_voltage_mv\":" + (m.battery.voltageValid ? number(m.battery.voltageMv) : "null") + ",\"battery_voltage_v\":" + (m.battery.voltageValid ? fixed(m.battery.voltageMv / 1000.0, 3) : "null");
    if (m.battery.chargeRateAvailable) out += ",\"solar_charge_rate_percent_per_hour\":" + (m.battery.chargeRateValid ? fixed(m.battery.chargeRatePctPerHour, 3) : "null");
    out += ",\"system\":" + renderSystemJson(m) + ",\"radio\":" + renderRadioJson(m) + ",\"counters\":" + renderCountersJson(m) + ",\"network\":" + renderNetworkJson(m) + ",\"gps\":" + renderGpsJson(m);
    if (m.radios.size() > 1) out += ",\"radios\":" + renderRadiosJson(m);
    out += "}";
    return out;
}

std::string renderTempJson(const Model& m) {
    std::string out = "{\"die_temperature_c\":" + number(m.dieTemperatureC);
    if (m.capabilities.boardTemperature) out += ",\"board_temperature_c\":" + (m.boardTemperatureAvailable ? fixed(m.boardTemperatureC, 1) : "null");
    if (m.capabilities.boardFan) out += ",\"board_fan_enabled\":" + std::string(m.boardFanEnabled ? "true" : "false");
    out += ",\"battery_voltage_mv\":" + (m.battery.voltageValid ? number(m.battery.voltageMv) : "null") + ",\"battery_voltage_v\":" + (m.battery.voltageValid ? fixed(m.battery.voltageMv / 1000.0, 3) : "null");
    if (m.battery.chargeRateAvailable) out += ",\"battery_charge_rate_pct_per_hour\":" + (m.battery.chargeRateValid ? fixed(m.battery.chargeRatePctPerHour, 3) : "null");
    return out + ",\"firmware\":" + quote(m.firmware) + ",\"hostname\":" + quote(m.hostname) + "}";
}

}  // namespace WebUiShared
