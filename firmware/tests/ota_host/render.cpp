// Sample LAN metadata only. Use the real renderer, not an alternate HTML fixture.
#include "webui_shared.h"
#include <iostream>
using namespace WebUiShared;
int main(int argc,char** argv) {
    Model m;
    const bool rak=argc>1 && std::string(argv[1])=="rak";
    m.board=rak?"RAK4631 WisMesh Ethernet":"LilyGO T-LoRa T3-S3";
    m.firmware=rak?"v1.5.0-rak4631_wismesh_eth":"v1.4.2-lilygo_t3s3";
    m.hostname="ridge-modem";
    m.capabilities.mdns=m.capabilities.wifi=m.capabilities.wifiReset=!rak;
    m.capabilities.writableManagement=m.capabilities.radio=true;
    m.capabilities.httpFirmwareUpload=m.capabilities.updateAvailable=!rak;
    m.capabilities.bleDfu=m.capabilities.ethernet=rak;
    m.network.live=true;
    m.network.currentIp="192.0.2.42"; m.network.interfaceName=rak?"Ethernet":"Wi-Fi";
    m.network.linkState="Up"; m.network.subnet="255.255.255.0";m.network.gateway="192.0.2.1";
    m.connectedClientIp="192.0.2.10";m.config.tcpTokenSet=true;
    m.config.hostname=m.hostname;m.config.tcpPort=5055;
    m.radio.available=true;m.radio.state="RX/Idle";m.radio.frequencyHz=910525000;
    std::cout << (rak ? renderSettingsPage(m) : renderOtaPage(m));
}
