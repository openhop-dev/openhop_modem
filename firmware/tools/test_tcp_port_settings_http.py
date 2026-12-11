#!/usr/bin/env python3
"""Run registered port handlers with real codec/storage and only HTTP/NVS SDK ports replaced."""
from pathlib import Path
import os
import subprocess
import tempfile
from test_multi_radio_management import function

FW = Path(__file__).resolve().parents[1]


def main():
    source = (FW / 'src/ota_manager.cpp').read_text()
    code = r'''
#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include "wifi_manager.h"
#include "radio_layout.h"
#include "radio_settings.h"
#include <cassert>
#include <iostream>
#include <vector>
struct Http {
 struct Client{IPAddress remoteIP(){return IPAddress(192,0,2,10);}};
 Client client(){return {};}
 void send(int code,const char* type,const String& text);
 std::vector<std::pair<String,String>> fields;
 String body;
 int args(){return static_cast<int>(fields.size());}
 String argName(int i){return fields.at(i).first;}
 String arg(int i){return fields.at(i).second;}
 bool hasArg(const char* name){for(const auto& f:fields)if(f.first==name)return true;return false;}
 String arg(const char* name){if(std::string(name)=="plain")return body;for(const auto& f:fields)if(f.first==name)return f.second;return "";}
} http,*httpServer=&http;
static bool authorized=true;
static int status=0,replies=0;
static String response;
bool checkAuth(){return authorized;}
void sendJson(int code,const String& text){status=code;response=text;++replies;}
void sendJsonError(int code,const String& text){sendJson(code,text);}
void Http::send(int code,const char*,const String& text){sendJson(code,text);}
void sendSimplePage(const String&,const String&,const String& text){sendJson(200,text);}
namespace WifiManager {
static Config config{};
static int saves=0;
const Config& getConfig(){return config;}
bool hasWifiAntennaSwitch(){return false;}
void saveConfig(const Config& next){config=next;++saves;}
}
'''
    for signature in ('static String tcpPortArrayJson(', 'static void saveTcpPortSettings(',
                      'static void handleApiTcpPorts(', 'static void handleTcpPortsSave(',
                      'static void handleApiTcpPortsPost(', 'static IPAddress parseIPArg(',
                      'static void handleNetworkSave('):
        if signature in source:
            assert source.count(signature) == 1
            code += function(source, signature) + '\n'
    for path, method, handler, name in (
            ('/tcp-ports', 'HTTP_POST', 'handleTcpPortsSave', 'formRequest'),
            ('/api/tcp-ports', 'HTTP_POST', 'handleApiTcpPortsPost', 'jsonRequest'),
            ('/api/tcp-ports', 'HTTP_GET', 'handleApiTcpPorts', 'getRequest')):
        registered = f'httpServer->on("{path}", {method}, {handler});' in source
        code += f'void {name}(){{' + (f'{handler}();' if registered else 'sendJsonError(404,"Not found");') + '}\n'
    code += r'''
void reset(const char* body="") {http.fields.clear();http.body=body;status=0;replies=0;response="";ESP.restarts=0;WifiManager::saves=0;}
void legacyNetworkCases(){
 reset();WifiManager::config.tcpPort=6060;http.fields={{"port","6123"}};handleNetworkSave();
 assert(status==200 && ESP.restarts==1 && WifiManager::saves==1 && WifiManager::config.tcpPort==6123);
 reset();handleNetworkSave();assert(status==200 && WifiManager::config.tcpPort==6123);
 for(const char* bad:{"0","80","65536","6123junk","-1","1e3"}) {
  reset();http.fields={{"port",bad}};handleNetworkSave();
  assert(status==400 && ESP.restarts==0 && WifiManager::saves==0 && WifiManager::config.tcpPort==6123);
 }
 std::cout<<"PASS actual legacy Network save assigns and validates its scalar TCP port\n";
}
void invalidJson(const char* body) {
 const auto before=preferenceBlobs["ports"];const auto writes=preferenceBlobWrites;
 reset(body);jsonRequest();
 assert(status==400 && ESP.restarts==0 && preferenceBlobWrites==writes && preferenceBlobs["ports"]==before);
 assert(RadioLayout::port(0)==5055 && RadioLayout::port(1)==5056);
}
int main(){
 RadioSettings::load();
 if(!RadioSettings::portsSupported()) {
  reset("{\"tcp_ports\":[6200]}");jsonRequest();assert(status==400 && ESP.restarts==0 && preferenceBlobWrites==0);
  std::cout<<"PASS unsupported dedicated port writer does not shadow legacy scalar settings\n";legacyNetworkCases();return 0;
 }
 const auto oldMask=RadioSettings::activeMask();
 reset("{\"tcp_ports\":[6200,6300]}");jsonRequest();
 assert(status==200 && ESP.restarts==1 && "registered JSON port save must succeed");
 JsonDocument reply;deserializeJson(reply,response);
 assert(reply["tcp_ports"][0].as<unsigned>()==6200 && reply["tcp_ports"][1].as<unsigned>()==6300);
 assert(reply["rebooting"].as<bool>());
 assert(RadioLayout::port(0)==5055 && RadioLayout::port(1)==5056 && RadioSettings::activeMask()==oldMask);
 uint16_t saved[4]{};assert(RadioSettings::savedTcpPorts(saved,2) && saved[0]==6200 && saved[1]==6300);
 for(const char* body:{"", "[]", "null", "{}", "bad", "{\"ports\":[6200,6300]}",
  "{\"tcp_ports\":[6200]}","{\"tcp_ports\":[6200,6300,6400]}",
  "{\"tcp_ports\":[true,6300]}","{\"tcp_ports\":[\"6200\",6300]}","{\"tcp_ports\":[null,6300]}",
  "{\"tcp_ports\":[6200.5,6300]}","{\"tcp_ports\":[-1,6300]}","{\"tcp_ports\":[65536,6300]}",
  "{\"tcp_ports\":[0,6300]}","{\"tcp_ports\":[80,6300]}","{\"tcp_ports\":[6200,6200]}",
  "{\"tcp_ports\":[6200,6300],\"typo\":1}"}) invalidJson(body);
 authorized=false;const auto writes=preferenceBlobWrites;
 reset("{\"tcp_ports\":[6200,6300]}");jsonRequest();assert(replies==0 && preferenceBlobWrites==writes && ESP.restarts==0);
 reset();getRequest();assert(replies==0);
 authorized=true;
 for(auto fields:std::vector<std::vector<std::pair<String,String>>>{
  {}, {{"ports_form","1"}}, {{"port0","6200"},{"port1","6300"}},
  {{"ports_form","1"},{"port0","6200"},{"port0","6300"}},
  {{"ports_form","1"},{"port0","6200"},{"port2","6300"}},
  {{"ports_form","1"},{"port0","6200junk"},{"port1","6300"}},
  {{"ports_form","1"},{"port0","80"},{"port1","6300"}},
  {{"ports_form","1"},{"port0","6200"},{"port1","6200"}}}) {
   const auto before=preferenceBlobs["ports"];reset();http.fields=fields;formRequest();
   assert(status==400 && ESP.restarts==0 && preferenceBlobs["ports"]==before);
 }
 reset();http.fields={{"ports_form","1"},{"port0","6300"},{"port1","6200"}};formRequest();
 assert(status==200 && ESP.restarts==1 && RadioLayout::port(0)==5055);
 reset();getRequest();assert(status==200);deserializeJson(reply,response);
 assert(reply["tcp_ports"][0].as<unsigned>()==5055); // GET is active state, not pending saved values.
 preferenceWrite=false;reset("{\"tcp_ports\":[6200,6300]}");jsonRequest();assert(status==500 && ESP.restarts==0);
 preferenceWrite=true;preferenceBlobReadFailure=true;
 reset("{\"tcp_ports\":[6200,6300]}");jsonRequest();assert(status==500 && ESP.restarts==0 && RadioLayout::port(0)==5055);
 preferenceBlobReadFailure=false;
 RadioSettings::load();reset();getRequest();deserializeJson(reply,response);
 assert(status==200 && reply["tcp_ports"][0].as<unsigned>()==6200 && reply["tcp_ports"][1].as<unsigned>()==6300);
 assert(RadioLayout::port(0)==6200 && RadioLayout::port(1)==6300);
 std::cout<<"PASS registered authenticated port form/JSON: typed tuples, validation, checked writes, pending/active and reboot ordering\n";
}
'''
    dependency = FW / '.pio/libdeps/ethermesh_duo_v3/ArduinoJson/src'
    assert (dependency / 'ArduinoJson.h').exists(), 'Use the existing resolved ArduinoJson dependency'
    with tempfile.TemporaryDirectory(prefix='radio-port-http-', dir=os.environ.get('TMPDIR')) as directory:
        cpp = Path(directory) / 'http.cpp'
        cpp.write_text(code)
        for board in ('BOARD_ETHERMESH_DUO', 'BOARD_ESP32_P4_NANO'):
            exe = Path(directory) / board
            command = ['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                       '-Wno-missing-field-initializers', '-DARDUINO_ARCH_ESP32', '-D' + board,
                       '-DARDUINOJSON_ENABLE_ARDUINO_STRING=0', '-DARDUINOJSON_ENABLE_ARDUINO_STREAM=0',
                       '-DARDUINOJSON_ENABLE_PROGMEM=0', '-I' + str(FW / 'tools/radio_runtime_stubs'),
                       '-I' + str(FW / 'include'), '-I' + str(dependency), str(cpp),
                       str(FW / 'src/radio_settings.cpp'), '-o', str(exe)]
            subprocess.run(command, check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    main()
