#include <Arduino.h>
#include <Preferences.h>
#include "radio_layout.h"
#include "radio_settings.h"
#include <cassert>
#include <iostream>
int main(){
    RadioSettings::load();
    if(NRADIO_COUNT==1){
        assert(!RadioSettings::portsSupported());
        assert(RadioLayout::port(0,6200)==6200 && RadioLayout::acceptsPrimaryPort(6200));
        const uint16_t value[]={6200};assert(!RadioSettings::saveTcpPorts(value,1));
    }else{
        assert(RadioSettings::portsSupported()); // Not tied to enable-selection capability.
        const uint16_t chosen[]={6101,6213,6329,6449};
        const auto mask=RadioSettings::activeMask();
        assert(RadioSettings::saveTcpPorts(chosen,NRADIO_COUNT));
        for(size_t i=0;i<NRADIO_COUNT;++i)assert(RadioLayout::port(i)==5055+i);
        RadioSettings::load();
        for(size_t i=0;i<NRADIO_COUNT;++i)assert(RadioLayout::port(i)==chosen[i]);
        assert(RadioSettings::activeMask()==mask);
        if(RadioSettings::supported()){
            assert(RadioSettings::save(0));RadioSettings::load();
            assert(RadioSettings::activeMask()==0);
            for(size_t i=0;i<NRADIO_COUNT;++i)assert(RadioLayout::port(i)==chosen[i]);
        }
        const auto writes=preferenceBlobWrites;
        preferenceBlobs["ports"][1]=NRADIO_COUNT-1;
        RadioSettings::load();
        for(size_t i=0;i<NRADIO_COUNT;++i)assert(RadioLayout::port(i)==5055+i);
        assert(preferenceBlobWrites==writes);
    }
    std::cout<<"PASS port policy count="<<NRADIO_COUNT<<" selectable="<<NRADIO_SELECTABLE<<"\n";
}
