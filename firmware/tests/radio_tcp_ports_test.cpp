#include "radio_settings.h"
#include "radio_layout.h"
#include <Preferences.h>
#include <cassert>
#include <iostream>

int main() {
    assert(RadioSettings::portsSupported());
    RadioSettings::load();
    assert(RadioLayout::port(0)==5055 && RadioLayout::port(1)==5056);
    assert(preferenceBlobWrites==0); // Loading defaults does not migrate/rewrite NVS.
    const uint16_t chosen[]={6200,6300};
    assert(RadioSettings::saveTcpPorts(chosen,2));
    assert(RadioLayout::port(0)==5055 && RadioLayout::port(1)==5056); // Boot-only application.
    uint16_t saved[RadioLayout::CAPACITY]{};
    assert(RadioSettings::savedTcpPorts(saved,2) && saved[0]==6200 && saved[1]==6300);
    RadioSettings::load();
    assert(RadioLayout::port(0,7000)==6200 && RadioLayout::port(1)==6300);
    assert(RadioLayout::acceptsPrimaryPort(6200) && !RadioLayout::acceptsPrimaryPort(5055));
    assert(RadioSettings::save(2)); // Independent enablement; disabled IDs still retain their port.
    RadioSettings::load();
    assert(!RadioSettings::enabled(0) && RadioSettings::enabled(1));
    assert(RadioLayout::port(0)==6200 && RadioLayout::port(1)==6300);
    const auto original=preferenceBlobs["ports"];
    const auto writes=preferenceBlobWrites;
    for (const auto& invalid : {std::vector<uint16_t>{6200,6200}, {80,6300}, {6200,0}})
        assert(!RadioSettings::saveTcpPorts(invalid.data(),invalid.size()));
    assert(!RadioSettings::saveTcpPorts(chosen,1) && !RadioSettings::saveTcpPorts(nullptr,2));
    assert(preferenceBlobWrites==writes && preferenceBlobs["ports"]==original);
    const uint16_t swapped[]={6300,6200};
    assert(RadioSettings::saveTcpPorts(swapped,2)); // Validate tuple, not against old peer ports.
    RadioSettings::load();
    assert(RadioLayout::port(0)==6300 && RadioLayout::port(1)==6200);
    preferenceWrite=false;
    assert(!RadioSettings::saveTcpPorts(chosen,2));
    assert(RadioLayout::port(0)==6300 && RadioLayout::port(1)==6200);
    preferenceWrite=true;
    preferenceBlobReadFailure=true;
    assert(!RadioSettings::saveTcpPorts(chosen,2)); // An unchecked write is not success.
    assert(RadioLayout::port(0)==6300 && RadioLayout::port(1)==6200);
    preferenceBlobReadFailure=false;
    preferenceBlobs["ports"]={9,2,1,2,3,4};
    const auto beforeInvalidLoad=preferenceBlobWrites;
    RadioSettings::load();
    assert(RadioLayout::port(0)==5055 && RadioLayout::port(1)==5056);
    assert(preferenceBlobWrites==beforeInvalidLoad);
    preferenceBlobs["ports"]={1,3,1,2,3,4};
    RadioSettings::load();
    assert(RadioLayout::port(0)==5055 && RadioLayout::port(1)==5056);
    preferenceBlobs["ports"]={1,2,1};
    RadioSettings::load();
    assert(RadioLayout::port(0)==5055 && RadioLayout::port(1)==5056);
    const uint16_t limits[]={1,65535};
    assert(RadioSettings::saveTcpPorts(limits,2));
    RadioSettings::load();
    assert(RadioLayout::port(0)==1 && RadioLayout::port(1)==65535);
    uint16_t parsed=0;
    for(const char* raw:{"1","5055","65535"})
        assert(RadioSettings::parseTcpPort(raw,std::strlen(raw),parsed));
    for(const char* raw:{"","0","80","65536","-1","1.5","1e3"," 5055","5055x"})
        assert(!RadioSettings::parseTcpPort(raw,std::strlen(raw),parsed));
    std::cout<<"PASS per-radio TCP ports: checked persistence, cold load, independent mask, validation and failure states\n";
}
