#include "webui_shared.h"

#include <cstdio>
#include <type_traits>

namespace WebUiShared {

// Read the preference before paint, never from the OS. Storage can be
// unavailable in private windows, so it must not be needed for switching.
const char pageHead[] =
    "<!DOCTYPE html><html lang='en'><head><meta charset='utf-8'><meta name='darkreader-lock'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<script id='appearance'>try{if(localStorage.ohTheme=='light')document.documentElement.classList.add('light')}catch{}</script>"
    "<style>"
    ":root{color-scheme:dark;--bg:#05070d;--box:#0d121f;--line:#1f2937;--edge:#374151;--dim:#94a3b8;--blue:#60a5fa;--ink:#f8fafc;"
    "--fg:#cbd5e1;--act:#93c5fd;--ok:#86efac;--warn:#fcd34d;--bad:#fca5a5}"
    ":root.light{color-scheme:light;--bg:#f3f6fb;--box:#fff;--line:#d8e1ed;--edge:#77889b;--dim:#4b5c72;--blue:#1555a8;--ink:#101d32;"
    "--fg:#30435b;--act:#144797;--ok:#08603d;--warn:#783b05;--bad:#991b1b}"
    "body{background:var(--bg);color:var(--fg);margin:0;font:15px/1.45 system-ui,sans-serif;overflow-wrap:anywhere;font-variant-numeric:tabular-nums}"
    "a,[data-mode]{color:var(--blue)}</style>";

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


// Repeater dark palette, inline for the setup AP and W5100S. Only append
// the styles needed by the requested page. No asset server or PSRAM required.
constexpr char baseCss[] =
    "*{box-sizing:border-box}"
    "[hidden]{display:none!important}"
    "h1,h2,h3{color:var(--ink);font-weight:600;margin:22px 0 10px;font-size:18px}"
    "h1{font-size:26px;margin:0}"
    "p{margin:.55em 0}"
    ".m,.hint,.k,dt{color:var(--dim);font-size:14px;font-weight:400}"
    ":focus-visible{outline:2px solid var(--blue);outline-offset:2px}"
    "header{display:flex;align-items:center;gap:4px}"
    ".brand{margin-right:auto;font-size:16px;color:var(--ink)}"
    "#theme{margin:0;padding:10px;line-height:0;border:0;border-radius:8px;cursor:pointer;color:inherit;background:none}"
    "#theme:hover{background:var(--line)}"
    "svg{width:20px;height:20px;stroke:currentColor;stroke-width:1.8;fill:none;stroke-linecap:round;stroke-linejoin:round}";

// The icon and accessible name describe the action. Only clicks persist.
constexpr char brandHeader[] =
    "<header><strong class='brand'>openHop Modem</strong>"
    "<button id='theme' type='button' hidden><svg viewBox='0 0 24 24' aria-hidden='true'><path/></svg></button>"
    "<script id='theme-switch'>{const b=document.getElementById('theme'),c=document.documentElement.classList;"
    "const icon=l=>{b.title=b.ariaLabel=l?'Switch to dark mode':'Switch to light mode';"
    "b.querySelector('path').setAttribute('d',l?'M21 13A9 9 0 1 1 11 3A8 8 0 0 0 21 13Z':"
    "'M17 12a5 5 0 1 1-10 0a5 5 0 1 1 10 0M12 2v2m0 16v2M2 12h2m16 0h2M5 5l1 1m12 12 1 1M5 19l1-1m12-12 1-1')};"
    "icon(c.contains('light'));b.hidden=false;b.onclick=()=>{let l=c.toggle('light');icon(l);"
    "try{localStorage.ohTheme=l?'light':'dark'}catch{}}}</script></header>";

constexpr char formCss[] =
    "code{background:var(--bg);border-radius:4px;padding:2px 4px}"
    "input,select,button{font:inherit;border:1px solid var(--edge);border-radius:7px;background:var(--bg);color:var(--ink);padding:9px 11px;max-width:100%}"
    "input,select{width:100%;min-width:0;font-size:16px}"
    "button{background:#60a5fa26;color:var(--act);border-color:#60a5fa80;font-weight:600;margin:12px 0 4px;cursor:pointer}"
    "button:enabled:hover{border-color:currentColor}"
    "button:enabled:active{filter:brightness(.9)}"
    "button:disabled{color:var(--dim);background:var(--line);border-color:var(--edge);cursor:not-allowed}";

constexpr char fieldsCss[] =
    "label{display:block;margin:.8em 0 .3em;font-weight:500}"
    "input::placeholder{color:var(--dim)}"
    "input[type=checkbox]{width:17px;height:17px;accent-color:var(--blue);vertical-align:middle;margin:0 6px 0 0;flex:none}"
    ".checkline{display:flex;align-items:center;margin-top:10px}"
    ".checkline label{margin:0}"
    "input[readonly]{color:var(--dim)}";

constexpr char layoutCss[] =
    ".kv,details,.summary{background:var(--box);border:1px solid var(--line);border-radius:10px}"
    "details{margin-bottom:9px}"
    "summary{cursor:pointer;font-weight:600;list-style:none;padding:15px 17px;border-radius:inherit;display:flex;align-items:center;justify-content:space-between;gap:12px;color:var(--ink)}"
    "summary::-webkit-details-marker{display:none}"
    "summary:after{content:'';width:7px;height:7px;border:solid var(--dim);border-width:0 1.5px 1.5px 0;transform:rotate(45deg);margin:0 3px 4px;flex:none}"
    "details[open]>summary:after{transform:rotate(225deg);border-color:var(--blue);margin:5px 3px 0}"
    ".inside{padding:0 17px 14px}";

constexpr char gridCss[] =
    ".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,220px),1fr));gap:10px}"
    ".grid>*,section{min-width:0}";

constexpr char valuesCss[] =
    ".kv{padding:13px 16px}"
    ".k{display:block;margin-bottom:4px}"
    ".v{display:block;color:var(--ink);font-weight:600}"
    ".radio-endpoint .inside{margin-top:.75em}"
    ".inside .kv{background:var(--bg)}";

constexpr char menuCss[] =
    "aside{position:fixed;inset:0 auto 0 0;width:236px;border-right:1px solid var(--line);padding:21px 16px 18px;display:flex;flex-direction:column;overflow:auto;background:var(--bg)}"
    "aside .brand{padding-left:4px}"
    "nav{display:grid;gap:6px;margin:17px 0 24px}"
    "aside a{text-decoration:none;color:inherit}nav a{gap:13px;padding:12px 14px;border-radius:9px;font-weight:500}"
    "nav a:hover,summary:hover{background:var(--line)}"
    "nav [aria-current]{background:#60a5fa20;color:var(--act);font-weight:600}"
    ".tools{margin-top:auto;display:grid;gap:8px}"
    "nav a,.tools>*,dialog button{display:flex;align-items:center}.tools>*,dialog button{justify-content:center;gap:8px;padding:0 10px;margin:0;min-height:42px;border:1px solid var(--edge);border-radius:7px;background:var(--box);color:inherit;font:inherit;font-size:14px;font-weight:600;cursor:pointer}"
    ".tools svg{width:16px;height:16px}.tools a svg{color:var(--dim)}"
    ".tools a:hover,dialog button:hover{border-color:#64748b;background:var(--line)}"
    "#restart{color:var(--warn);background:#f59e0b20;border-color:#f59e0b73}"
    "#restart:hover{background:#f59e0b32;border-color:#d59832}"
    "dialog:not([open]){display:none}"
    "dialog{width:min(390px,100% - 32px);padding:22px;border-radius:12px;background:var(--box);color:inherit;border:1px solid var(--edge)}"
    "dialog::backdrop{background:#020409bf}dialog h2{margin:0 0 10px;font-size:20px;line-height:1.3}"
    "dialog p{margin:0}dialog form,.dialog-actions{display:flex;flex-wrap:wrap;justify-content:end;gap:10px;margin-top:22px}"
    "dialog button{background:var(--bg);padding:0 15px}dialog button[type=submit]{background:#fcd34d;border-color:#fcd34d;color:#221703}"
    ".tools :disabled,dialog :disabled{opacity:.55;cursor:wait}"
    "@media(max-width:760px){.tools,aside footer{grid-column:1/-1;margin-top:14px}"
    "aside details:not([open])~.tools,aside details:not([open])~footer{display:none}"
    ".tools:has(button){grid-template-columns:1.55fr 1fr}.tools>*,dialog button{min-height:44px}aside footer{padding:12px 8px 2px}}"
    "@media(max-width:360px){#restart svg{display:none}dialog{padding:17px}dialog button{padding:0 12px}}"
    "aside footer{margin-top:16px;border-top:1px solid var(--line);padding:16px 8px 0}"
    "footer span{display:block}"
    "main{margin-left:236px;padding:32px 4vw 48px;max-width:1100px}"
    "aside details{display:none}"
    ".top{display:flex;align-items:baseline;gap:8px;justify-content:space-between;flex-wrap:wrap;margin-bottom:20px}"
    "@media(max-width:760px){aside{position:static;width:auto;display:grid;grid-template-columns:1fr auto;padding:12px;border:0;border-bottom:1px solid var(--line);align-items:center}aside header{margin-right:6px}aside .brand{padding:0}aside details{display:block;margin:0}aside summary{padding:10px 9px;font-size:14px}nav{grid-column:1/-1;margin:12px 0 0}aside details:not([open])+nav{display:none}main{margin:0;padding:19px 14px}h1{font-size:23px}}";

constexpr char chipCss[] =
    ".chip{display:inline-block;background:var(--line);border-radius:6px;padding:4px 9px;font-size:14px;font-weight:500}";

constexpr char overviewCss[] =
    ".good{background:#22c55e26;color:var(--ok)}"
    ".open{background:#f59e0b26;color:var(--warn)}"
    ".columns{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,320px),1fr));gap:16px}"
    "section{padding:19px 21px;border-radius:12px;background:var(--box);border:1px solid var(--line);margin-bottom:16px}"
    ".columns section{margin:0}"
    "section h2{margin:0;font-size:17px}"
    "dl{display:grid;grid-template-columns:auto minmax(0,1fr);margin:12px 0 0}"
    "dt,dd{padding:12px 0;border-top:1px solid var(--line)}"
    "dd{margin:0;padding-left:12px;text-align:right;color:var(--ink);font-weight:500}"
    ".chips{display:flex;gap:6px;flex-wrap:wrap}"
    ".summary{display:flex;align-items:center;justify-content:space-between;flex-wrap:wrap;gap:12px}"
    ".summary h2{font-size:20px}"
    ".summary .m{display:block;margin-top:3px}"
    ".signal{color:var(--blue);font-weight:600;margin:14px 0;font-size:17px;text-wrap:balance}"
    "@media(max-width:480px){section{padding:15px}dt,dd{font-size:14px}}";

constexpr char managementCss[] =
    ".danger{background:#f8717126;color:var(--bad);border-color:#f8717180}"
    ".restart{background:#f59e0b26;color:var(--warn);border-color:#f59e0b80}"
    "#save-status{padding:14px;position:sticky;bottom:10px;border-color:var(--blue)}";

constexpr char otaCss[] =
    "input[type=file]{font-size:14px;padding:6px;margin-top:5px;color:var(--dim)}"
    "form[enctype] button{width:100%}"
    "::file-selector-button{border:0;padding:7px 10px;border-radius:5px;color:var(--ink);background:var(--line);margin-right:10px;cursor:pointer}"
    "fieldset{border:0;min-width:0;padding:0;margin:0}"
    ".cli-example{display:block;max-width:100%;overflow:auto;white-space:pre;padding:10px}"
    "details details{border:0;margin:6px 0}details details summary{padding:8px 0;font-size:14px;color:var(--blue)}"
    "#firmware{padding:18px;background:var(--box);border:1px solid var(--line);border-radius:10px;margin-bottom:16px}"
    "#firmware h2{margin:0 auto 0 0}#gh-check{margin:0}"
    ".bar{display:flex;align-items:center;flex-wrap:wrap;gap:10px}"
    "#gh-options>*{margin-top:10px}#gh-name{color:var(--ink);font:14px monospace}"
    "#gh-install{color:var(--ok);background:#22c55e26;border-color:#22c55e80}"
    "#gh-message{margin:12px 0 0}#gh-name:empty{display:none}"
    "@media(max-width:510px){.bar button{width:100%}}";

enum class Page { Dashboard, Settings, Network, Stats, Ota, Setup };

bool supportsOta(const Model& m) {
    return m.capabilities.httpFirmwareUpload && m.capabilities.updateAvailable;
}

void navLink(std::string& out, bool selected, const char* url, const char* label, const char* path) {
    out += "<a href='";
    out += url;
    out += selected ? "' aria-current='page'>" : "'>";
    out += "<svg aria-hidden='true' viewBox='0 0 24 24'><path d='";
    out += path;
    out += "'/></svg>";
    out += label;
    out += "</a>";
}

// Opening the dialog never submits. Only the explicit second action posts
// an empty body, as required by the W5100S and ESP management routes.
constexpr char restartTrigger[] =
    "type='button' aria-haspopup='dialog' aria-controls='restart-confirm' "
    "onclick=\"document.getElementById('restart-confirm').showModal()\">";

void sidebarActions(std::string& body, const Model& m) {
    body += "<div class='tools'>";
    if (m.capabilities.writableManagement) {
        body += "<button id='restart' ";
        body += restartTrigger;
        body += "<svg aria-hidden='true' viewBox='0 0 24 24'><path d='M3 4v6h6M3.6 10A8.5 8.5 0 1 1 4 16'/></svg>Restart modem</button>";
    }
    body += "<a href='https://github.com/openhop-dev/openhop_modem' target='_blank' rel='noopener noreferrer'>GitHub"
            "<svg aria-hidden='true' viewBox='0 0 24 24'><path d='M5 19 19 5M6 5h13v13'/></svg></a></div>";
}

void restartDialog(std::string& body, const Model& m) {
    body += "<dialog id='restart-confirm' aria-labelledby='restart-title' aria-describedby='restart-note'>"
            "<h2 id='restart-title'>Restart modem?</h2><p id='restart-note'>Restarting ";
    body += htmlEscape(m.board);
    body += " will disconnect clients and interrupt any active transfer.</p>"
            "<form method='POST' action='/reboot' id='restart-post' onsubmit=\"this.querySelector('[type=submit]').disabled=true\">"
            "<button type='button' onclick=\"this.closest('dialog').close()\" autofocus>Cancel</button>"
            "<button type='submit'>Restart modem</button></form></dialog>";
}

// Only include the current view. The setup AP has no management routes.
void pageStart(std::string& body, const std::string& title, Page page, const Model* model = nullptr) {
    body += pageHead;
    if (page == Page::Stats) body += "<noscript><meta http-equiv='refresh' content='5'></noscript>";
    if (model && model->capabilities.writableManagement)
        body += "<noscript><style>[aria-controls=restart-confirm]{display:none!important}</style></noscript>";
    body += "<title>" + title + "</title><style>";
    body += baseCss;
    if (page == Page::Setup) {
        body += formCss;
        body += fieldsCss;
        body += "body{max-width:520px;margin:20px auto;padding:0 16px}header{margin-bottom:16px}form button{width:100%}";
    } else {
        // Avoid embedding unused forms, status grids or diagnostic styles.
        body += layoutCss;
        body += menuCss;
        if (page == Page::Dashboard || page == Page::Network || page == Page::Stats) body += gridCss;
        if (page == Page::Dashboard || page == Page::Stats ||
            (page == Page::Network && model && !model->capabilities.writableManagement)) body += valuesCss;
        if (page != Page::Stats && page != Page::Ota) body += chipCss;
        if (page == Page::Dashboard) body += overviewCss;
        if (page == Page::Stats) body += ".grid{margin-bottom:16px}.v{font-size:16px;text-wrap:balance}"
                                         "@media(min-width:1100px){main>h2:first-of-type+.grid>.kv:first-child{grid-column:span 2}}";
        if (page == Page::Settings || page == Page::Network) {
            body += formCss;
            body += fieldsCss;
            body += managementCss;
        } else if (page == Page::Ota) {
            body += formCss;
            body += otaCss;
        }
    }
    body += "</style></head><body>";
    if (page != Page::Setup) body += "<aside>";
    body += brandHeader;
    if (page == Page::Setup) return;
    body += "<details><summary>Menu</summary></details><nav aria-label='Modem'>";
    navLink(body, page == Page::Dashboard, "/", "Dashboard", "M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z");
    navLink(body, page == Page::Settings, "/settings", "Settings", "M3 6h8m4 0h6M3 12h2m4 0h12M3 18h11m4 0h3M11 4h4v4h-4zM5 10h4v4H5zM14 16h4v4h-4z");
    navLink(body, page == Page::Network, "/network", "Network", "M9 3h6v5H9zM3 16h6v5H3zM15 16h6v5h-6zM12 8v4M6 16v-4h12v4");
    navLink(body, page == Page::Stats, "/stats", "Stats", "M3 3v18h18M8 16v-5m5 5V5m5 11V9");
    if (model && supportsOta(*model)) {
        navLink(body, page == Page::Ota, "/ota", "OTA", "M12 3v12m-5-5 5 5 5-5M4 15v5h16v-5");
    }
    body += "</nav>";
    if (model) {
        sidebarActions(body, *model);
        body += "<footer>" + htmlEscape(model->board) + "<span class='m'>" + htmlEscape(model->firmware) + "</span></footer>";
    }
    body += "</aside>";
    if (model && model->capabilities.writableManagement) restartDialog(body, *model);
    body += "<main>";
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
#if OPENHOP_GFSK_TX
    const auto& tx = d.tx;
    body += "<p>Low-DIO TX: " + number(tx.lowDioDone) + " &middot; Chip timeouts: " + number(tx.chipTimeouts) +
            " &middot; Deadlines: " + number(tx.deadlines) + " &middot; TX faults: " + number(tx.radioFaults) + "</p>";
    if (tx.last.reason) {
        const auto& s = tx.last;
        char code[8];
        std::snprintf(code, sizeof(code), "0x%02X", unsigned(s.status));
        body += "<p>Last TX #" + number(s.tag) + ": " + htmlEscape(s.reason) + " (" + code + ")";
        if (s.sampled) {
            std::snprintf(code, sizeof(code), "0x%04X", unsigned(s.flags));
            body += " &middot; IRQ " + std::string(code) + (s.valid ? "" : " invalid");
            body += s.dio1 ? " &middot; DIO1 high" : " &middot; DIO1 low";
            body += " &middot; SPI " + number(s.spiResult) + " &middot; Edges: " + number(s.edgeDelta);
        }
        if (s.rearmAttempted) {
            body += " &middot; " + number(s.elapsedMs) + " ms";
            body += s.rearmed ? " &middot; RX rearmed" : " &middot; RX rearm failed";
        }
        body += "</p>";
    }
#endif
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

// Append directly; a second string containing the radio bank costs several KiB.
void appendRadioEndpoints(std::string& out, const Model& m, bool detailed = false) {
    if (m.radios.size() < 2) return;
    out += detailed ? "<h2>Radio endpoints</h2>" : "<h2>Radio status</h2><div class='grid'>";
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
    pageStart(body, "openHop Modem Setup", Page::Setup);
    body += "<h1>Modem setup</h1><form method='POST' action='/save'><label for='ssid'>Wi-Fi SSID</label>"
            "<select id='ssid' name='ssid'><option value=''>-- select --</option>";
    for (const auto& network : m.networks) {
        const std::string ssid = htmlEscape(network.ssid);
        body += "<option value='" + ssid + "'";
        if (network.ssid == m.savedSsid) body += " selected";
        body += ">" + ssid + " (" + number(network.rssiDbm) + " dBm)</option>";
    }
    body += "</select><label for='cfg-ssid_manual'>or manual SSID <span class='hint'>(overrides dropdown)</span></label><input id='cfg-ssid_manual' type='text' name='ssid_manual' autocomplete='off'><label for='cfg-password'>Wi-Fi password</label><input id='cfg-password' type='password' name='password' value='" + htmlEscape(m.password) + "'>";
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
    body += "> Use static IP (otherwise DHCP)</label><label for='cfg-ip'>Static IP</label><input id='cfg-ip' type='text' name='ip' value='" + htmlEscape(m.staticIp) + "' placeholder='192.168.1.42'><label for='cfg-gw'>Gateway</label><input id='cfg-gw' type='text' name='gw' value='" + htmlEscape(m.gateway) + "' placeholder='192.168.1.1'><label for='cfg-sn'>Subnet mask</label><input id='cfg-sn' type='text' name='sn' value='" + htmlEscape(m.subnet) + "' placeholder='255.255.255.0'><label for='cfg-dns1'>DNS 1</label><input id='cfg-dns1' type='text' name='dns1' value='" + htmlEscape(m.dns1) + "' placeholder='1.1.1.1'><label for='cfg-dns2'>DNS 2</label><input id='cfg-dns2' type='text' name='dns2' value='" + htmlEscape(m.dns2) + "' placeholder='8.8.8.8'><hr><label for='cfg-hostname'>Hostname <span class='hint'>(optional; blank = default mDNS name)</span></label><input id='cfg-hostname' type='text' name='hostname' autocomplete='off' maxlength='32' value='" + htmlEscape(m.hostname) + "' placeholder='ethermesh-1w'><label for='cfg-port'>TCP port</label><input id='cfg-port' type='number' name='port' min='1' max='65535' value='" + number(m.tcpPort) + "'" + std::string(m.tcpPortReadOnly ? " readonly" : "") + "><label for='cfg-token'>TCP auth token <span class='hint'>(optional; empty = no auth)</span></label><input id='cfg-token' type='text' name='token' autocomplete='off' value='" + htmlEscape(m.tcpToken) + "'><button type='submit'>Save &amp; Restart</button></form></body></html>";
    return body;
}

std::string renderRootPage(const Model& m) {
    std::string body;
    // Even one live endpoint brings the refresh script and mode fields.
    body.reserve(m.radios.empty() && !m.capabilities.ethernet ? 10752 : 11776);
    pageStart(body, htmlEscape(m.board + " openHop Modem"), Page::Dashboard, &m);
    body += "<div class='top'><h1>Dashboard</h1><span class='m'>Uptime &nbsp;" + uptime(m.uptimeSec) + "</span></div>";
    body += "<section class='summary'><div><h2>" + htmlEscape(m.board) + "</h2><span class='m'>";
    body += htmlEscape(m.hostname) + (m.capabilities.mdns ? ".local" : "") + "</span></div>";
    body += "<div class='chips'>";
    body += m.config.tcpTokenSet ? "<span class='chip good'>openHop protected</span> "
                                 : "<span class='chip open'>openHop open</span> ";
    body += "<span class='chip'>" + std::string(m.config.useStaticIp ? "Static network saved" : "DHCP mode") + "</span></div></section>";
    body += "<div class='columns'>";
    if (m.radios.size() < 2) {
        body += "<section><h2>Radio mode</h2><p class='signal'>";
#if OPENHOP_GFSK_RX
        if (!m.radios.empty()) body += liveMode(m.radios.front());
        else
#endif
        if (!m.radio.available) body += "Unavailable";
        else {
            body += "LoRa &middot; " + htmlEscape(m.radio.state);
            if (m.radio.frequencyHz) body += " &middot; " + fixed(m.radio.frequencyHz / 1e6, 3) + " MHz";
        }
        body += "</p><dl><dt>Current connection</dt><dd>" + display(m.connectedClientIp, "none") + "</dd>";
        body += "<dt>TCP port</dt><dd>" + number(m.radios.empty() ? m.config.tcpPort : m.radios.front().tcpPort) + "</dd>";
        if (m.capabilities.ethernet) body += "<dt>TCP status</dt><dd>" + display(m.network.tcpStatus) + "</dd>";
        body += "</dl></section>";
    } else {
        body += "<section><h2>Device</h2><dl><dt>Hostname</dt><dd>" + htmlEscape(m.hostname) + "</dd>";
        body += "<dt>Firmware</dt><dd>" + htmlEscape(m.firmware) + "</dd><dt>Radio slots</dt><dd>" + number(m.radios.size()) + "</dd></dl></section>";
    }
    body += "<section><h2>Network</h2><dl><dt>Interface</dt><dd>" + display(m.network.interfaceName) + "</dd>";
    body += "<dt>IP address</dt><dd>" + display(m.network.currentIp) + "</dd>";
    if (m.capabilities.ethernet) {
        body += "<dt>Link</dt><dd>" + display(m.network.linkState) + "</dd><dt>MAC</dt><dd>" + display(m.network.mac) + "</dd>";
    }
    if (m.capabilities.wifi && !m.config.wifiEnabled) body += "<dt>Wi-Fi radio</dt><dd>Disabled</dd>";
    if (m.capabilities.wifi && m.network.hasWifiRssi) body += "<dt>Wi-Fi signal</dt><dd>" + number(m.network.wifiRssiDbm) + " dBm</dd>";
    body += "</dl></section></div>";
    appendRadioEndpoints(body, m);
#if OPENHOP_GFSK_RX
    if (!m.radios.empty()) body += modeRefresh;
#endif
    if (m.capabilities.ethernet && (m.capabilities.battery || m.capabilities.gps)) {
        body += "<details open style='margin-top:16px'><summary>Device Status</summary><div class='inside'><div class='grid'>";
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
    body += "</main></body></html>";
    return body;
}

static void appendSaveStatus(std::string& body);

std::string renderOtaPage(const Model& m) {
    if (!supportsOta(m)) return {};
    std::string body;
    body.reserve(11520);
    pageStart(body, htmlEscape(m.board + " OTA"), Page::Ota, &m);
    body += "<div class='top'><h1>OTA</h1><span class='m'>" + htmlEscape(m.board) + "</span></div>";
    body += "<section id='firmware'><div class='bar'><h2>GitHub releases</h2>"
            "<button type='button' id='gh-check' disabled>Check for updates</button></div>"
            "<p>Installed: <strong id='gh-build'>";
    body += htmlEscape(m.firmware);
    body += "</strong></p><p class='m' id='gh-message' role='status'>"
            "Your browser checks for a stable release for this board. Nothing installs automatically.</p>"
            "<p id='gh-name'></p><div class='bar' id='gh-options'>"
            "<button type='button' id='gh-pull' hidden>Download &amp; verify</button>"
            "<button type='button' id='gh-install' hidden>Install &amp; restart</button>"
            "<a hidden id='gh-save'>Save OTA file</a>"
            "<a hidden id='gh-notes' target='_blank' rel='noopener noreferrer'>Release notes</a></div>"
            "<noscript>Enable JavaScript for GitHub checks or use a local file below.</noscript></section>"
            "<details open><summary>Local firmware upload</summary><div class='inside'>"
            "<p>Use an app-only <code>firmware.bin</code> for this board, not a factory image or ZIP. "
            "Uploading restarts the modem and disconnects clients.</p>"
            "<form method='POST' action='/update' enctype='multipart/form-data'><fieldset id='gh-manual'>"
            "<input type='file' name='firmware' accept='.bin' required aria-label='Application image'>"
            "<button type='submit'>Upload &amp; restart</button></fieldset></form>"
            "<details class='m'><summary>CLI alternative</summary><code class='cli-example'>"
            "curl -u admin:&lt;password&gt; &#92;&#10;  -F firmware=@firmware.bin &#92;&#10;  http://";
    body += htmlEscape(m.hostname);
    if (m.capabilities.mdns) body += ".local";
    body += "/update</code></details></div></details><script defer src='/ota.js'></script></main></body></html>";
    return body;
}

std::string renderSettingsPage(const Model& m) {
    std::string body;
    // Radio selection carries a reconnect client. RF controls and the
    // WisMesh DFU instructions also exceed the basic settings allocation.
    const auto& caps = m.capabilities;
    const bool extended = caps.stationG3RfControls || caps.heltecV43Controls || caps.bleDfu;
    body.reserve(caps.radioSelection ? 14848 : (extended ? 13312 : 12288));
    pageStart(body, htmlEscape(m.board + " Settings"), Page::Settings, &m);
    body += "<div class='top'><h1>Settings</h1><span class='m'>" + htmlEscape(m.board) + "</span></div>";
    if (m.capabilities.writableManagement && m.capabilities.radioSelection && !m.radios.empty()) {
        body += "<details open><summary>Radios</summary><div class='inside'><form method='POST' action='/radios' data-reboot-save='radios'><input type='hidden' name='radio_form' value='1'>";
        for (const auto& endpoint : m.radios) {
            const std::string field = "rf" + number(endpoint.id);
            body += "<div class='checkline'><input type='checkbox' id='" + field + "' name='" + field + "' value='1'" + (endpoint.enabled ? " checked" : "") + "><label for='" + field + "'>Enable " + htmlEscape(endpoint.label) + "</label></div>";
        }
        body += "<button type='submit'>Save &amp; Reboot</button></form><p class='m'>Software disabling skips the radio driver but does not cut electrical power. All declared radios may be disabled; management remains available. Changes apply after reboot.</p></div></details>";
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
    if (m.capabilities.writableManagement) {
        body += "<h2>Access</h2>";
        body += "<details><summary>openHop Token</summary><div class='inside'><p>This token must match the <code>token</code> value in openHop so openHop can connect to the radio.</p><form method='POST' action='/token'><label for='cfg-token'>New openHop token</label><input id='cfg-token' type='password' name='token' autocomplete='new-password' maxlength='64'><label for='repeat-token'>Confirm openHop token</label><input id='repeat-token' type='password' name='confirm' autocomplete='new-password' maxlength='64'><button type='submit'>Save openHop token</button></form><p class='m'>Current mode: <span class='chip'>";
        body += m.config.tcpTokenSet ? "Protected" : "Open";
        body += "</span>. Leave both fields blank to clear it. Reboot required.</p></div></details><details><summary>HTTP Password</summary><div class='inside'><p>Protects this web page and management actions. Username: <code>admin</code>.</p><form method='POST' action='/auth'><label for='cfg-password'>New password</label><input id='cfg-password' type='password' name='password' autocomplete='new-password' required minlength='1' maxlength='64'><label for='repeat-password'>Confirm password</label><input id='repeat-password' type='password' name='confirm' autocomplete='new-password' required minlength='1' maxlength='64'><button type='submit'>Save password</button></form><p class='m'>Password changes take effect on the next request.</p></div></details>";
    }
    body += "<h2>Maintenance</h2>";
    if (!supportsOta(m)) {
        body += "<details open><summary>Ethernet OTA unavailable</summary><div class='inside'><p>" + htmlEscape(m.updateUnavailableReason.empty() ? "Firmware update is unavailable on this platform." : m.updateUnavailableReason) + "</p><button type='button' disabled>Firmware update unavailable</button></div></details>";
    }
    if (m.capabilities.bleDfu) {
        body += "<details><summary>Bluetooth DFU</summary><div class='inside'><p>Enter the installed Nordic Bluetooth DFU bootloader. Ethernet and port 5055 will disconnect. Then use a Nordic-compatible DFU app to select <code>4631_DFU</code> and upload the nRF52 <code>firmware.zip</code>.</p>";
        if (!m.dfuBluetoothAddress.empty())
            body += "<p class='m'>Expected <code>4631_DFU</code> address: <code>" + htmlEscape(m.dfuBluetoothAddress) + "</code>. The DFU bootloader advertises an address different from the application address.</p>";
        body += "<form method='POST' action='/dfu/ble' onsubmit=\"return confirm('Enter Bluetooth DFU? Ethernet and port 5055 will disconnect until DFU completes or the device resets.');\"><button class='danger' type='submit'>Enter Bluetooth DFU</button></form><p class='m'>This action only enters DFU mode; it does not upload firmware over Ethernet.</p></div></details>";
    }
    if (m.capabilities.writableManagement) {
        body += "<details><summary>Reboot</summary><div class='inside'><p>Restart the modem without changing any settings.</p>"
                "<button class='danger' ";
        body += restartTrigger;
        body += "Reboot modem</button>"
                "<noscript><label><input form='restart-post' type='checkbox' required> Confirm restart and disconnect clients</label>"
                "<button class='danger' form='restart-post' type='submit'>Restart modem</button></noscript></div></details>";
    }
    if (m.capabilities.writableManagement && m.capabilities.radioSelection && !m.radios.empty()) appendSaveStatus(body);
    body += "</main></body></html>";
    return body;
}

std::string renderNetworkPage(const Model& m) {
    std::string body;
    // Leave room for long hostnames, full IPv4 fields and Wi-Fi controls.
    body.reserve(m.capabilities.wifi ? 16384 : (m.capabilities.tcpPortConfiguration ? 15360 : 14336));
    pageStart(body, htmlEscape(m.board + " Network"), Page::Network, &m);
    body += "<div class='top'><h1>Network</h1><span class='m'>" + display(m.network.currentIp) + "</span></div>";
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
        const std::string ipValue = htmlEscape(preferredIp(m.config.useStaticIp, m.config.staticIp, m.network.currentIp));
        const std::string subnetValue = htmlEscape(preferredIp(m.config.useStaticIp, m.config.subnet, m.network.subnet));
        const std::string gatewayValue = htmlEscape(preferredIp(m.config.useStaticIp, m.config.gateway, m.network.gateway));
        const std::string dns1Value = htmlEscape(preferredIp(m.config.useStaticIp, m.config.dns1, m.network.dns1));
        const std::string dns2Value = htmlEscape(preferredIp(m.config.useStaticIp, m.config.dns2, m.network.dns2));
        std::string leaseHint;
        if (m.config.useStaticIp) leaseHint = "Static mode is saved. These values are what the modem will use after reboot.";
        else if (m.network.live) leaseHint = "DHCP is active. These fields show the live lease from " + htmlEscape(m.network.interfaceName) + ".";
        else leaseHint = "DHCP is active. No live lease is available yet, so the fields are blank.";
        body += "<details><summary>Hostname</summary><div class='inside'><p>Controls the ";
        body += m.capabilities.mdns ? "mDNS / OTA hostname the modem advertises on the network." : "hostname shown by the modem on the network.";
        body += "</p><form method='POST' action='/hostname' data-reboot-save='hostname'><label for='cfg-hostname'>";
        body += m.capabilities.mdns ? "mDNS / OTA hostname" : "Hostname";
        body += "</label><input id='cfg-hostname' type='text' name='hostname' autocomplete='off' maxlength='64' value='";
        body += htmlEscape(m.config.hostname);
        body += "' placeholder='leave blank for default'><button type='submit'>Save hostname</button></form><p class='m'>Blank resets to the board default. Reboot required.</p></div></details>";
        body += "<details open><summary>IP and TCP</summary><div class='inside'><p>";
        body += leaseHint;
        body += "</p><form method='POST' action='/network' data-reboot-save='network'><div class='checkline'><input type='checkbox' id='static' name='static' value='1'";
        body += m.config.useStaticIp ? " checked" : "";
        body += "><label for='static'>Use static IP instead of DHCP</label></div><div class='grid'><div><label for='cfg-ip'>Static IP</label><input id='cfg-ip' type='text' name='ip' value='";
        body += ipValue;
        body += "' placeholder='192.168.1.42'></div><div><label for='cfg-sn'>Subnet mask</label><input id='cfg-sn' type='text' name='sn' value='";
        body += subnetValue;
        body += "' placeholder='255.255.255.0'></div><div><label for='cfg-gw'>Gateway</label><input id='cfg-gw' type='text' name='gw' value='";
        body += gatewayValue;
        body += "' placeholder='192.168.1.1'></div><div><label for='cfg-dns1'>DNS 1</label><input id='cfg-dns1' type='text' name='dns1' value='";
        body += dns1Value;
        body += "' placeholder='1.1.1.1'></div><div><label for='cfg-dns2'>DNS 2</label><input id='cfg-dns2' type='text' name='dns2' value='";
        body += dns2Value;
        body += "' placeholder='8.8.8.8'></div><div><label>Current source</label><div class='chip'>";
        body += htmlEscape(m.network.interfaceName);
        body += "</div></div></div>";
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
            body += "<label for='cfg-port'>openHop TCP port</label><input id='cfg-port' type='number' name='port' min='1' max='65535' value='" + number(m.config.tcpPort) + "'><p class='m'>Port 80 is reserved for this management server.</p>";
        }
        body += "<button type='submit'>Save network settings</button></form>";
        if (m.capabilities.tcpPortConfiguration) {
            body += "<h2>Radio TCP ports</h2><p class='m'>Set a different TCP listener port for each radio, including disabled slots. Saving restarts the modem. Update each controller to match any changed port; HTTP management stays on port 80.</p>";
            if (m.tcpPorts.empty()) {
                body += "<p class='m'>Radio port information is unavailable. Reload before changing TCP ports.</p>";
            } else {
                body += "<form method='POST' action='/tcp-ports' data-reboot-save='tcp-ports'><input type='hidden' name='ports_form' value='1'><div class='grid'>";
                for (const auto& endpoint : m.tcpPorts) {
                    const std::string id = "tcp-port-" + number(endpoint.id);
                    body += "<div><label for='" + id + "'>" + htmlEscape(endpoint.label) + " TCP port</label><input id='" + id + "' name='port" + number(endpoint.id) + "' data-radio-port='" + number(endpoint.id) + "' type='number' min='1' max='65535' step='1' required value='" + number(endpoint.port) + "'></div>";
                }
                body += "</div><button class='restart' type='submit'>Save TCP ports &amp; Reboot</button></form>";
            }
        }
        body += "</div></details>";
        if (m.capabilities.wifi) {
            body += "<details open><summary>Wi-Fi Radio</summary><div class='inside'>"
                    "<p>Turn the 2.4 GHz radio off (<code>WIFI_OFF</code>; no STA or setup AP) for USB-only use while retaining saved Wi-Fi settings.</p>"
                    "<form method='POST' action='/wifi' id='wifi-form'><input type='hidden' name='wifi_form' value='1'>"
                    "<div class='checkline'><input type='checkbox' id='wifi_enabled' name='wifi_enabled' value='1'";
            if (m.config.wifiEnabled) body += " checked";
            body += "><label for='wifi_enabled'>Enable Wi-Fi radio</label></div>"
                    "<button class='restart' type='submit'>Save Wi-Fi radio &amp; Restart</button></form>"
                    "<p class='m'><strong>Warning:</strong> Disabling stops wireless TCP, WebUI, and Wi-Fi OTA";
            if (m.capabilities.ethernet) body += " unless Ethernet is active";
            body += "; restore via USB (<code>CMD_SET_WIFI_ENABLED</code> / <code>CMD_SET_WIFI</code>) or hold PRG/user for 5 seconds at boot.</p>"
                    "<dialog id='wifi-off-confirm'><h2>Disable Wi-Fi radio?</h2>"
                    "<p>Wi-Fi STA, setup AP, wireless TCP, WebUI, and Wi-Fi OTA stop after restart; saved Wi-Fi config is retained. "
                    "Restore over USB (<code>CMD_SET_WIFI_ENABLED</code>=<code>1</code> or <code>CMD_SET_WIFI</code>)";
            if (m.capabilities.ethernet) body += ", over Ethernet,";
            body += " or hold PRG/user for 5 seconds at boot to factory-reset into the setup AP.</p>"
                    "<div class='dialog-actions'><button type='button' onclick=\"this.closest('dialog').close()\" autofocus>Cancel</button>"
                    "<button type='button' id='wifi-off-yes' class='danger'>Disable Wi-Fi &amp; Restart</button></div></dialog>"
                    "<script>(()=>{const f=document.getElementById('wifi-form'),c=document.getElementById('wifi_enabled'),d=document.getElementById('wifi-off-confirm'),y=document.getElementById('wifi-off-yes');"
                    "if(!f||!c||!d||!y)return;let ok=false;f.addEventListener('submit',e=>{if(c.checked||ok)return;e.preventDefault();d.showModal?d.showModal():confirm(d.innerText)&&(ok=true,f.submit());});"
                    "y.onclick=()=>{ok=y.disabled=true;f.submit();};})();</script></div></details>";
        }
        if (m.capabilities.wifiReset) body += "<details><summary>Wi-Fi Setup Mode</summary><div class='inside'><p>Clear the saved modem configuration and reboot into the open <code>openHop-Modem-XXXX</code> setup AP.</p><form method='POST' action='/wifi-reset' onsubmit=\"return confirm('Clear saved modem configuration and reboot into Wi-Fi setup AP?');\"><button class='danger' type='submit'>Enter Wi-Fi Setup Mode</button></form><p class='m'>Use this before moving the modem to a different Wi-Fi network.</p></div></details>";
        appendSaveStatus(body);
    }
    body += "</main></body></html>";
    return body;
}

static void appendSaveStatus(std::string& body) {
        body += "<div id='save-status' class='summary' hidden></div><script>(()=>{for(const form of document.querySelectorAll('form[data-reboot-save]')){form.addEventListener('submit',async event=>{event.preventDefault();const fields=new FormData(form);let target=location.origin+'/';if(form.dataset.rebootSave==='network'&&fields.has('static')){const ip=String(fields.get('ip')||'').trim();if(ip)target=location.protocol+'//'+ip+'/';}const status=document.getElementById('save-status');status.hidden=false;status.textContent='Saving settings...';for(const button of form.querySelectorAll('button'))button.disabled=true;try{const response=await fetch(form.action,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(new FormData(form)),credentials:'same-origin'});const message=await response.text();if(!response.ok)throw new Error(message||('HTTP '+response.status));status.textContent='Settings saved. Modem is rebooting. Returning to the main page...';if(form.dataset.rebootSave==='radios'||form.dataset.rebootSave==='tcp-ports'){const portSave=form.dataset.rebootSave==='tcp-ports';const wanted=portSave?Array.from(form.querySelectorAll('input[data-radio-port]'),input=>({id:Number(input.dataset.radioPort),tcp_port:Number(fields.get(input.name))})):Array.from(form.querySelectorAll('input[type=checkbox]'),input=>({id:Number(input.name.slice(2)),enabled:fields.has(input.name)}));const deadline=Date.now()+90000;status.textContent='Settings saved. Waiting for the modem to restart...';await new Promise(resolve=>setTimeout(resolve,1500));while(Date.now()<deadline){const controller=new AbortController();const timer=setTimeout(()=>controller.abort(),2500);try{const check=await fetch('/api/radios',{credentials:'same-origin',cache:'no-store',signal:controller.signal});if(check.ok){const radios=await check.json();if(Array.isArray(radios)&&radios.length===wanted.length&&wanted.every(w=>radios.some(r=>r.id===w.id&&(portSave?r.tcp_port===w.tcp_port:r.enabled===w.enabled)))){location.replace(target);return;}}}catch(error){}finally{clearTimeout(timer);}await new Promise(resolve=>setTimeout(resolve,1500));}status.textContent='Settings were saved, but automatic reconnection timed out. ';const link=document.createElement('a');link.href=target;link.textContent='Open modem page';status.appendChild(link);for(const button of form.querySelectorAll('button'))button.disabled=false;}else{setTimeout(()=>location.replace(target),7000);}}catch(error){status.textContent='Save failed: '+error.message;for(const button of form.querySelectorAll('button'))button.disabled=false;}});}})();</script>";
}

std::string renderStatsPage(const Model& m) {
    std::string body;
    // Keep reserves proportional to populated rows rather than doubling
    // the whole page buffer for a second radio or a busy diagnostic ring.
    size_t budget = 13312 + 128 * m.network.dhcpRoutes.size();
    if (m.radios.size() > 1) budget += 1280;
#if OPENHOP_GFSK_RX
    for (const auto& r : m.radios) budget += 192 * r.rxDiagnostics.crcHistory.count;
#endif
    body.reserve(budget);
    pageStart(body, htmlEscape(m.board + " openHop Modem Stats"), Page::Stats, &m);
    body += "<div class='top'><h1>Stats</h1><span class='m'>" + htmlEscape(m.board) + " &middot; Refreshes every 5 seconds</span></div>"
            "<div class='card'><div class='grid'>";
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
    appendRadioEndpoints(body, m, true);
    // Multi-radio pages already expose each owner's state and parameters.
    // The legacy primary projection can be Error when RF1 is disabled normally.
    if (m.radios.size() < 2 && m.capabilities.radio && m.radio.available) {
        body += "<h2>Radio</h2><div class='grid'>";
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
    body += "<h2>Counters</h2><div class='grid'>";
    appendKv(body, "RX packets", number(m.counters.rxPackets)); appendKv(body, "TX packets", number(m.counters.txPackets)); appendKv(body, "CRC errors", number(m.counters.crcErrors)); appendKv(body, "Last RSSI", number(m.counters.lastRssiDbm) + " dBm"); appendKv(body, "Last SNR", fixed(m.counters.lastSnrDb, 1) + " dB"); appendKv(body, "Noise floor", fixed(m.counters.noiseFloorDbm, 1) + " dBm"); appendKv(body, "Die temperature", number(m.dieTemperatureC) + " C"); if (m.capabilities.boardTemperature) appendKv(body, "Board temperature", m.boardTemperatureAvailable ? fixed(m.boardTemperatureC, 1) + " C" : "unknown"); if (m.capabilities.boardFan) appendKv(body, "Cooling fan", m.boardFanEnabled ? "ON" : "OFF");
    body += "</div><h2>Network</h2><div class='grid'>";
    appendKv(body, "Mode", m.config.useStaticIp ? "Static" : "DHCP"); appendKv(body, "Port", number(m.config.tcpPort));
    if (m.capabilities.wifi) appendKv(body, "Wi-Fi radio", m.config.wifiEnabled ? "Enabled" : "Disabled");
    if (m.network.hasWifiRssi) appendKv(body, "Wi-Fi RSSI", number(m.network.wifiRssiDbm) + " dBm");
    if (m.capabilities.wifiAntennaSelection) appendKv(body, "Wi-Fi antenna", m.config.wifiExternalAntenna ? "External" : "Internal");
    if (m.capabilities.heltecV43Controls) appendKv(body, "Heltec V4.3 external LNA", m.config.heltecV43ExternalLnaEnabled ? "Enabled" : "Bypassed");
    appendKv(body, "Gateway", display(m.network.gateway, "none")); appendKv(body, "Subnet", display(m.network.subnet, "none")); appendKv(body, "DNS 1", display(m.network.dns1, "none")); appendKv(body, "DNS 2", display(m.network.dns2, "none"));
    for (const auto& route : m.network.dhcpRoutes) appendKv(body, "DHCP route", route);
    body += "</div>";
#if OPENHOP_GFSK_RX
    for (const auto& e : m.radios) appendGfskStats(body, e);
    // Keep the native disclosure open across the Stats refresh.
    if (!m.radios.empty()) body += R"HTML(<script>
for(const el of document.querySelectorAll('[data-gfsk]')){
  const key='gfsk.'+el.dataset.gfsk;
  try{el.open=sessionStorage.getItem(key)==='1';}catch{}
  el.ontoggle=()=>{try{sessionStorage.setItem(key,el.open?'1':'0');}catch{}};
}
</script>)HTML";
#endif
    // A timed navigation must not dismiss the confirmation or the phone menu.
    body += "<script>setInterval(()=>{if(!document.querySelector('dialog[open],aside details[open]'))location.reload()},5000)</script>";
    body += "</main></body></html>";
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

#if OPENHOP_GFSK_TX
static void appendTxDiagnostics(std::string& out, const GfskTxDiagnostics& tx) {
    out += ",\"tx_diagnostics\":{\"low_dio_done\":" + number(tx.lowDioDone);
    out += ",\"chip_timeouts\":" + number(tx.chipTimeouts) + ",\"deadlines\":" + number(tx.deadlines);
    out += ",\"radio_faults\":" + number(tx.radioFaults) + ",\"invalid_reads\":" + number(tx.invalidReads);
    out += ",\"unstable_reads\":" + number(tx.unstableReads) + ",\"last\":";
    const auto& s = tx.last;
    if (!s.reason) { out += "null}"; return; }
    out += "{\"reason\":" + quote(s.reason) + ",\"at_ms\":" + number(s.atMs);
    out += ",\"elapsed_ms\":" + number(s.elapsedMs) + ",\"edge_delta\":" + number(s.edgeDelta);
    out += ",\"tag\":" + number(s.tag) + ",\"status\":" + number(s.status);
    out += ",\"sampled\":" + boolean(s.sampled) + ",\"flags\":" + number(s.flags);
    out += ",\"spi_result\":" + number(s.spiResult) + ",\"irq_valid\":" + boolean(s.valid);
    out += ",\"dio1\":" + boolean(s.dio1) + ",\"rearm_attempted\":" + boolean(s.rearmAttempted);
    out += ",\"rearmed\":" + boolean(s.rearmed) + "}}";
}
#endif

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
#if OPENHOP_GFSK_TX
        appendTxDiagnostics(out, endpoint.rxDiagnostics.tx);
#endif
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
    if (m.capabilities.wifi) out += ",\"wifi_enabled\":" + boolean(m.config.wifiEnabled);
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
    if (m.capabilities.wifi) out += ",\"wifi_power_save\":" + boolean(m.config.wifiPowerSave) + ",\"wifi_enabled\":" + boolean(m.config.wifiEnabled);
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
