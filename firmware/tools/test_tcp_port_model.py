#!/usr/bin/env python3
"""Execute actual port-model binding, including absent radio-runtime snapshots."""
from pathlib import Path
import os
import subprocess
import tempfile
from test_multi_radio_management import function

FW = Path(__file__).resolve().parents[1]


def main():
    source = (FW / 'src/ota_manager.cpp').read_text()
    assert source.count('static void populateTcpPortModels(') == 1
    assert 'populateTcpPortModels(model);' in function(source, 'static WebUiShared::Model buildWebUiModel(')
    code = '''#include "radio_layout.h"\n#include "radio_settings.h"\n#include "webui_shared.h"\n#include <cassert>\n#include <iostream>\n'''
    code += function(source, 'static void populateTcpPortModels(')
    code += r'''
int main(){
 RadioSettings::load();
 WebUiShared::Model model;model.capabilities.writableManagement=true;
 if(!RadioSettings::portsSupported()) {
  populateTcpPortModels(model);assert(!model.capabilities.tcpPortConfiguration && model.tcpPorts.empty());
  std::cout<<"PASS legacy scalar editor retained\n";return 0;
 }
 const uint16_t chosen[]={6200,6317};assert(RadioSettings::saveTcpPorts(chosen,2));RadioSettings::load();
 populateTcpPortModels(model);
 assert(model.radios.empty() && model.capabilities.tcpPortConfiguration && model.tcpPorts.size()==2);
 assert(model.tcpPorts[0].id==0 && model.tcpPorts[0].port==6200);
 assert(model.tcpPorts[1].id==1 && model.tcpPorts[1].port==6317);
 const auto html=WebUiShared::renderNetworkPage(model);
 assert(html.find("action='/tcp-ports'")!=std::string::npos);
 assert(html.find("value='6200'")!=std::string::npos && html.find("value='6317'")!=std::string::npos);
 std::cout<<"PASS actual port-model binding from declared layout and cold-loaded values without runtime snapshots\n";
}
'''
    with tempfile.TemporaryDirectory(prefix='tcp-port-model-', dir=os.environ.get('TMPDIR')) as directory:
        cpp = Path(directory) / 'model.cpp'
        cpp.write_text(code)
        for board in ('BOARD_ETHERMESH_DUO', 'BOARD_ESP32_P4_NANO'):
            exe = Path(directory) / board
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-Wno-missing-field-initializers', '-DARDUINO_ARCH_ESP32', '-D' + board,
                            '-I' + str(FW / 'tools/radio_runtime_stubs'), '-I' + str(FW / 'include'),
                            str(cpp), str(FW / 'src/radio_settings.cpp'), str(FW / 'src/webui_shared.cpp'),
                            '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    main()
