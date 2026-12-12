#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include "radio_settings.h"
#include "radio_layout.h"
#include "runtime_stats.h"
#include "protocol.h"
#include <cassert>
#include <iostream>
void setup(); void loop();
static std::vector<uint8_t> frame(uint8_t command,const uint8_t* data=nullptr,uint16_t length=0) {
    std::vector<uint8_t> bytes{PROTO_SYNC,command,uint8_t(length),uint8_t(length>>8)};
    if(length)bytes.insert(bytes.end(),data,data+length);
    const auto crc=crc16_ccitt(bytes.data()+1,bytes.size()-1);
    bytes.push_back(crc);bytes.push_back(crc>>8);return bytes;
}
static void send(const std::shared_ptr<RadioSocketStub>& socket,const std::vector<uint8_t>& bytes) {
    socket->input.insert(socket->input.end(),bytes.begin(),bytes.end());
}
static void pump(){for(int i=0;i<6;++i)loop();}
int main(int argc,char** argv) {
    const unsigned mask=argc>1?std::strtoul(argv[1],nullptr,10):3;
    preferences["enabled"]={'c',mask};
    const uint16_t ports[]={6200,6317};
    assert(RadioSettings::saveTcpPorts(ports,2)); // Real persisted bytes, not an injected active table.
    assert(RadioLayout::port(0)==5055 && RadioLayout::port(1)==5056);
    assert(radioListeners.empty());
    setup(); // Actual cold load, owner construction and TCPServer::beginRadios.
    assert(radioListeners.size()==2 && radioListeners[6200].listening && radioListeners[6317].listening);
    assert(radioListeners.count(5055)==0 && radioListeners.count(5056)==0);
    const uint8_t token[]={'s','e','c','r','e','t'};
    for(unsigned id=0;id<2;++id) {
        auto socket=connectRadio(ports[id]);pump();
        send(socket,frame(CMD_AUTH,token,sizeof(token)));pump();
        socket->output.clear();
        send(socket,frame(CMD_GET_WIFI));pump();
        const auto& bytes=socket->output;
        assert(bytes.size()>=11 && bytes[0]==PROTO_SYNC && bytes[1]==CMD_WIFI_STATUS);
        assert((bytes[9]|(bytes[10]<<8))==ports[id]);
        RuntimeStats::RadioSnapshot snapshot{};
        assert(RuntimeStats::captureRadio(id,snapshot));
        assert(snapshot.id==id && snapshot.tcpPort==ports[id]);
        assert(snapshot.enabled==bool(mask&(1U<<id)));
    }
    const uint16_t pending[]={6411,6529};
    assert(RadioSettings::saveTcpPorts(pending,2));
    assert(RadioLayout::port(0)==6200 && RadioLayout::port(1)==6317);
    assert(radioListeners.size()==2 && radioListeners[6200].listening && radioListeners[6317].listening);
    std::cout<<"PASS real cold setup/listeners/authenticated wire/status: mask="<<mask<<" custom ports6200/6317, save does not rebind\n";
}
