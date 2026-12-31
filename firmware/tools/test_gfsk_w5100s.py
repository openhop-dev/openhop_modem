#!/usr/bin/env python3
"""Exercise W5100S GET routing, cached owner projection and actual renderer."""
import json
from pathlib import Path
import subprocess
import tempfile

FW = Path(__file__).resolve().parents[1]
source = (FW / 'src/w5100s_http_server.cpp').read_text()
start = source.rindex('#if OPENHOP_GFSK_RX', 0, source.index('void appendRadioSnapshot('))
end = source.index('\nvoid dispatch()', start)
fixture = r'''
#include "webui_shared.h"
#include "runtime_stats.h"
#include "w5100s_http_server.h"
#include <cassert>
#include <iostream>
namespace RuntimeStats {
int calls=0;
bool captureRadio(size_t index, RadioSnapshot& snap) {
    assert(index==0); ++calls;
    snap.label="RF1";snap.tcpPort=5511;snap.ready=snap.enabled=snap.present=snap.busy=true;
    auto& d=snap.rxDiagnostics;
    d.gfsk=true; d.mode="GFSK"; d.activity="Listening"; d.duplex=true;
    d.activeHz=915000000; d.profile=3; d.remainingMs=1234; d.sessionTx=9;
    d.tx.last.reason="low_dio_done"; d.tx.last.sampled=true; d.tx.last.tag=23;
    d.tx.last.rearmAttempted=d.tx.last.rearmed=true;d.tx.last.valid=true;
    for(int i=0;i<8;++i) d.crcHistory.record({"crc",UINT32_MAX,0,0,0,0x42,true,false},3,UINT32_MAX-i,UINT32_MAX);
    return true;
}
}
namespace W5100sHttpServer {
std::string body;
void queueResponse(int status,const char*,std::string text){
    assert(status==200 && text.size()<=16384);body=std::move(text);
}
void queueError(int,const char*){assert(false);}
WebUiShared::Model buildModel(){
    WebUiShared::Model m;
    m.board="RAK4631 WisMesh Ethernet";m.firmware="v1.6.0-rak4631_wismesh_eth";
    m.capabilities.radio=m.capabilities.ethernet=m.capabilities.bleDfu=true;
    m.capabilities.writableManagement=m.capabilities.battery=m.capabilities.gps=true;
    m.connectedClientIp="192.0.2.11";m.hostname="sample";
    m.radio.available=true;m.radio.frequencyHz=869618000;m.config.tcpPort=5511;
    m.config.tcpToken="not-in-response";return m;
}
//PRODUCTION
}
int main(){
    using namespace W5100sHttpServer;
    const auto get=[](const char* path){
        body.clear();dispatchReadOnly(classifyRoute(HttpRequest::Method::GET,path));
        assert(!body.empty() && body.find("not-in-response")==std::string::npos);
    };
    get("/settings");get("/network");assert(RuntimeStats::calls==0);
    get("/");assert(body.find("GFSK (GDFU profile)")!=std::string::npos && body.find("/api/radios")!=std::string::npos);
    get("/stats");assert(body.find("Saved LoRa frequency")!=std::string::npos && body.find("low_dio_done")!=std::string::npos);
    get("/api/radios");assert(RuntimeStats::calls==3);std::cout<<body;
}
'''
with tempfile.TemporaryDirectory(prefix='w5100s-gfsk-') as folder:
    out = Path(folder)
    test = out / 'test.cpp'
    test.write_text(fixture.replace('//PRODUCTION',source[start:end]))
    for filename in ['tests/w5100s_http_server_routes_test.cpp', test]:
        exe = out / 'http'
        subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-DOPENHOP_GFSK_RX=1',
                        '-DOPENHOP_GFSK_TX=1','-Iinclude','-Itools/radio_runtime_stubs',
                        'src/w5100s_http_server.cpp','src/webui_shared.cpp',filename,'-o',exe],cwd=FW,check=True)
        result = subprocess.check_output([exe],cwd=FW)
    radio, = json.loads(result)
    assert radio['id']==0 and radio['tcp_port']==5511 and not radio['tx_ready']
    assert radio['operating']['active_frequency_hz']==915000000
    assert radio['operating']['session']['duplex'] and radio['operating']['session']['tx']==9
    assert radio['radio']['frequency_hz']==869618000 and radio['connected_client_ip']=='192.0.2.11'
    assert len(radio['rx_diagnostics']['crc_history'])==8
    print('PASS W5100S owner snapshot: radio/active mode, full CRC ring, 16 KiB cap, GET only')
