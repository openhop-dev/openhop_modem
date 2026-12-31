#!/usr/bin/env python3
"""Execute both TCP admission callbacks; no network or live devices."""
import os
from pathlib import Path
import subprocess
import tempfile

FW = Path(__file__).resolve().parents[1]


def callback(path):
    source = (FW / 'src' / path).read_text()
    start = source.index('static void onFrameOk(')
    end = '\n}' if path == 'tcp_server.cpp' else '\n    }'
    return source[start:source.index(end, start) + len(end)]


prefix = r"""
#include "response_route.h"
#include <cassert>
#include <cstring>
#include <string>
#include <cstdio>
struct Log { void println(const char*) {} template<class... Ts> void printf(Ts...) {} } Serial;
struct Session { bool authenticated=false, closing=false; int frameCount=0, parsedFrameCount=0;
    uint8_t radio=1; uint32_t generation=3; };
std::string requiredToken;
bool authenticated=false,closeAfterTx=false;
int frameCount=0, sent=0, errors=0, requests=0;
bool requiresAuth(){ return !requiredToken.empty(); }
bool isRouteCurrent(const ResponseRoute& r){ return r.radio==1 && r.generation==3; }
void sendErrorToClient(uint8_t code) {assert(code==ERR_UNAUTHORIZED); ++errors;}
void sendErrorToClient(Session&,uint8_t code) {sendErrorToClient(code);}
void sendToClient(uint8_t c,const uint8_t*,uint16_t) {assert(c==CMD_AUTH_OK); ++sent;}
void sendToClient(Session&,uint8_t c,const uint8_t*p,uint16_t l){sendToClient(c,p,l);}
void processHostCommand(uint8_t,const uint8_t*,uint16_t,TransportSource t){assert(t==TransportSource::TCP);++requests;}
void command(uint8_t c,const uint8_t*p,uint16_t n,const ResponseRoute&r){processHostCommand(c,p,n,r.transport);}
auto commandHandler=&command;
"""
main = r"""
int main(){
    Session session;
    auto frame = [&](uint8_t cmd,uint16_t len){
        const uint8_t data[]={1,3,0x88,0x13,1,2,3,4,1};
        onFrameOk(cmd,data,len,TransportSource::TCP EXTRA);
    };
    frame(CMD_AUTH,0);assert(sent==1);
    frame(CMD_GFSK_ENTER,8);assert(requests==1);
    frame(CMD_GFSK_ENTER,9);assert(requests==1 && errors==1);
    frame(CMD_GFSK_TX,7);assert(requests==1 && errors==2);
    requiredToken="\x01\x03";
    frame(CMD_GFSK_ENTER,9);assert(requests==1 && errors==3);
    closeAfterTx=false;session={};
    frame(CMD_AUTH,2);assert(sent==2);
    frame(CMD_GFSK_ENTER,9);frame(CMD_GFSK_TX,7);assert(requests==3 && errors==3);
}
"""
with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
    for name in ['tcp_server.cpp', 'w5100s_ethernet_transport.cpp']:
        code = prefix + callback(name) + main.replace(' EXTRA', ', &session' if name=='tcp_server.cpp' else '')
        exe = Path(tmp) / 'test'
        subprocess.run(['g++', '-std=c++17', '-I'+str(FW/'include'), '-DOPENHOP_GFSK_RX=1',
                        '-DOPENHOP_GFSK_TX=1', '-x', 'c++', '-', '-o', exe], text=True, input=code, check=True)
        subprocess.run([exe], check=True)
        print('PASS TCP duplex token policy:',name,flush=True)
