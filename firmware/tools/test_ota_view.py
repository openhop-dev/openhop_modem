#!/usr/bin/env python3
"""Exercise the registered OTA view and ESP32 page writes without a radio or flash."""
import os
from pathlib import Path
import re
import subprocess
import tempfile

FW = Path(__file__).resolve().parents[1]
source = (FW / 'src/ota_manager.cpp').read_text()

def function(name):
    blocks = re.findall(r'^static void '+name+r'\([^\n]*\) \{.*?^\}', source, re.M|re.S)
    assert len(blocks) == 1, name
    return blocks[0]

routes = re.findall(r'httpServer->on\("/ota",\s*HTTP_GET,\s*handleOtaPage\);', source)
assert len(routes) == 1, 'missing GET /ota'
assert 'GithubOta::bind(*httpServer, checkAuth);' in source
assert 'GithubOta::discardIncomplete();' in source
assert 'httpServer->on("/update", HTTP_POST, handleUpdateResult, handleUpdateUpload);' in source
handlers = ['handleRoot','handleSettingsPage','handleNetworkPage','handleStats','handleOtaPage']
code = r"""
#include "webui_shared.h"
#include <cassert>
#include <iostream>
#include <cstring>
#include <string>
static bool allow = false;
static unsigned captures = 0;
static bool checkAuth() { return allow; }
struct { const char* name; const char* fw_suffix; } BOARD{"Test Station", "test_station"};
static std::string hostname = "my-station";
namespace GithubOta { const char* versionTag() {return "v1.6.0";} }
struct Server {
    size_t size = 0;
    std::string body;
    void setContentLength(size_t n) { assert(n && !size); size = n; }
    void send(int code, const char* mime) {
        assert(size && code==200 && !strcmp(mime, "text/html; charset=utf-8"));
    }
    void sendContent(const char* s, size_t n) { assert(n==size && body.empty()); body.assign(s,n); }
} server;
Server* httpServer=&server;
static WebUiShared::Model buildWebUiModel() {
    ++captures;
    WebUiShared::Model m;
    m.board=BOARD.name;m.hostname=hostname;m.firmware="v1.6.0-test_station";
    m.capabilities.writableManagement=true;
    m.capabilities.mdns=m.capabilities.httpFirmwareUpload=m.capabilities.updateAvailable=true;
    return m;
}
""" + '\n'.join(function(h) for h in ['sendHtml',*handlers]) + r"""
int main() {
    for(auto handler: {handleRoot,handleSettingsPage,handleNetworkPage,handleStats,handleOtaPage}) {
        server=Server{}; captures=0; allow=false; handler();assert(!server.size && !captures);
        allow=true; handler();assert(!server.body.empty());
        const bool ota = handler==handleOtaPage;
        assert(captures==(ota?0U:1U));
        const auto& page=server.body;
        assert(page.find("aria-controls='restart-confirm'")!=std::string::npos);
        assert((page.find("src='/ota.js'")!=std::string::npos)==ota);
        assert((page.find("action='/update'")!=std::string::npos)==ota);
        if(ota) assert(page==WebUiShared::renderOtaPage(buildWebUiModel()));
        std::cout << server.size << " bytes; no second full response copy\n";
    }
}
"""
with tempfile.TemporaryDirectory() as folder:
    p = Path(folder) / 'view.cpp'
    p.write_text(code)
    binary = p.with_suffix('')
    subprocess.run([os.environ.get('CXX', 'g++'),'-std=c++17','-Wall','-Wextra','-Werror',
                    '-I'+str(FW/'include'), str(p), str(FW/'src/webui_shared.cpp'), '-o',str(binary)], check=True)
    subprocess.run([str(binary)],check=True)
