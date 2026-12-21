// =============================================================
// w5100s_ethernet_transport.cpp — W5100S TCP transport for
// RAK4631 + RAK13800 / WisMesh Ethernet Gateway.
//
// This is deliberately protocol-compatible with the existing ESP32
// tcp_server.cpp: one client, optional shared-token AUTH, same openHop
// binary frame format, same TransportSource::TCP command path.
// =============================================================

#include "legacy_rak4631_build_flags.h"

#if defined(OPENHOP_ETHERNET_W5100S)

#include "w5100s_ethernet_transport.h"
#include "protocol.h"
#include "frame_parser.h"
#include "net_filter.h"
#include "compat.h"
#include "board_config.h"
#include "w5100s_bounded_rx.h"
#include <Arduino.h>
#include <SPI.h>
#include <RAK13800_W5100S.h>
#include <Dhcp.h>
#include <new>
#include <w5100.h>
#if defined(ARDUINO_ARCH_NRF52) || defined(NRF52_SERIES) || defined(ARDUINO_NRF52_ADAFRUIT)
#  include "nrf_gpio.h"
#endif

#ifndef OPENHOP_ETH_TCP_PORT
#  define OPENHOP_ETH_TCP_PORT 5055
#endif
#ifndef OPENHOP_ETH_TOKEN
#  define OPENHOP_ETH_TOKEN ""
#endif
#ifndef OPENHOP_ETH_HOSTNAME
#  define OPENHOP_ETH_HOSTNAME "openhop-rak4631-eth"
#endif
#ifndef OPENHOP_ETH_USE_DHCP
#  define OPENHOP_ETH_USE_DHCP 1
#endif
#ifndef OPENHOP_ETH_DHCP_TIMEOUT_MS
#  define OPENHOP_ETH_DHCP_TIMEOUT_MS 5000UL
#endif
#ifndef OPENHOP_ETH_DHCP_RESPONSE_TIMEOUT_MS
#  define OPENHOP_ETH_DHCP_RESPONSE_TIMEOUT_MS 1000UL
#endif
#ifndef OPENHOP_ETH_DHCP_RETRY_MS
#  define OPENHOP_ETH_DHCP_RETRY_MS 30000UL
#endif
#ifndef OPENHOP_ETH_DHCP_RETRY_TIMEOUT_MS
#  define OPENHOP_ETH_DHCP_RETRY_TIMEOUT_MS 250UL
#endif
#ifndef OPENHOP_ETH_DHCP_RETRY_RESPONSE_TIMEOUT_MS
#  define OPENHOP_ETH_DHCP_RETRY_RESPONSE_TIMEOUT_MS 100UL
#endif
#ifndef OPENHOP_ETH_STATIC_FALLBACK_ON_DHCP_FAIL
// Avoid claiming a hard-coded address on an unknown production LAN unless the
// builder explicitly opts in. With the default 0, DHCP failure leaves the
// transport offline and retries while link is up.
#  define OPENHOP_ETH_STATIC_FALLBACK_ON_DHCP_FAIL 0
#endif
#ifndef OPENHOP_ETH_STATIC_IP
#  define OPENHOP_ETH_STATIC_IP 192, 168, 1, 50
#endif
#ifndef OPENHOP_ETH_GATEWAY
#  define OPENHOP_ETH_GATEWAY 192, 168, 1, 1
#endif
#ifndef OPENHOP_ETH_SUBNET
#  define OPENHOP_ETH_SUBNET 255, 255, 255, 0
#endif
#ifndef OPENHOP_ETH_DNS
#  define OPENHOP_ETH_DNS 1, 1, 1, 1
#endif

#ifndef OPENHOP_ETH_POWER_PIN
#  define OPENHOP_ETH_POWER_PIN -1
#endif
#ifndef OPENHOP_ETH_RESET_PIN
#  define OPENHOP_ETH_RESET_PIN -1
#endif
#ifndef OPENHOP_ETH_CS_PIN
#  define OPENHOP_ETH_CS_PIN SS
#endif
#ifndef OPENHOP_ETH_RESET_LOW_MS
#  define OPENHOP_ETH_RESET_LOW_MS 100
#endif
#ifndef OPENHOP_ETH_POST_RESET_MS
#  define OPENHOP_ETH_POST_RESET_MS 1000
#endif
#ifndef OPENHOP_ETH_HARD_RESET_ON_BEGIN
// Official MeshCore RAK4631 Ethernet support does not pulse W5100S reset:
// toggling reset can drop PHY link and break PoE-powered boot. Keep reset
// deasserted by default; builders can opt in when debugging non-PoE setups.
#  define OPENHOP_ETH_HARD_RESET_ON_BEGIN 0
#endif
#ifndef OPENHOP_ETH_ASSUME_UNKNOWN_LINK_UP
// W5100S should be able to report cable link state. Treating Unknown as
// link-up can start the TCP path while the chip/bus is not ready; make the
// compatibility fallback explicit for local testing if needed.
#  define OPENHOP_ETH_ASSUME_UNKNOWN_LINK_UP 0
#endif

#if defined(ARDUINO_ARCH_NRF52) || defined(NRF52_SERIES) || defined(ARDUINO_NRF52_ADAFRUIT)
// W5100S Ethernet on SPIM3 (SPIM1 is reserved for I2C/TWI by the Adafruit
// nRF52 BSP — see nrfx_config.h). The SX1262 LoRa radio uses SPIM2 in
// main.cpp. Both use the WisBlock IO-slot pins defined in the board header.
static SPIClass OpenHopEthSpi(NRF_SPIM3, OPENHOP_ETH_SPI_MISO,
                           OPENHOP_ETH_SPI_SCK, OPENHOP_ETH_SPI_MOSI);

// RAK19018 PoE can brown out if WB_IO2 is not asserted early enough. The
// official firmware drives WB_IO2 high from a constructor before normal
// Arduino setup; do the same for the known RAK13800 power pin.
#  if defined(OPENHOP_ETH_POWER_PIN) && (OPENHOP_ETH_POWER_PIN == 34)
static void __attribute__((constructor(102))) openHopRak4631EarlyEthernetPower() {
    nrf_gpio_cfg_output(NRF_GPIO_PIN_MAP(1, 2));  // WB_IO2 = P1.02 / Arduino 34
    nrf_gpio_pin_set(NRF_GPIO_PIN_MAP(1, 2));
}
#  endif
#endif

// Forward decls from main.cpp, same as firmware/src/tcp_server.cpp.
extern void processHostCommand(uint8_t cmd, const uint8_t* payload, uint16_t len, TransportSource src);
extern void noteTransportFrameError(uint8_t err_code);

static void buildFrame(uint8_t* buf, uint16_t& outLen, uint8_t cmd,
                       const uint8_t* payload, uint16_t len) {
    uint16_t i = 0;
    buf[i++] = PROTO_SYNC;
    buf[i++] = cmd;
    buf[i++] = len & 0xFF;
    buf[i++] = (len >> 8) & 0xFF;
    if (len > 0 && payload) {
        memcpy(buf + i, payload, len);
        i += len;
    }
    uint16_t crc = crc16_ccitt(buf + 1, 3 + len);
    buf[i++] = crc & 0xFF;
    buf[i++] = (crc >> 8) & 0xFF;
    outLen = i;
}

namespace EthernetManager {
    static bool started = false;
    static bool gotIP = false;
    static bool dhcpMode = false;
    static char ipString[16] = "---";
    static uint32_t lastMaintainMs = 0;
    static uint32_t lastDhcpAttemptMs = 0;
    static bool lastLinkUp = false;
    static bool dhcpLeaseValid = false;
    static byte mac[6] = {0x02, 0x4f, 0x48, 0x4f, 0x50, 0x00};
    static char hostnameString[65] = OPENHOP_ETH_HOSTNAME;

    LinkState getLinkState() {
        if (!started) return LinkState::UNKNOWN;
        auto s = Ethernet.linkStatus();
        if (s == LinkON) return LinkState::UP;
        if (s == LinkOFF) return LinkState::DOWN;
        return LinkState::UNKNOWN;
    }

    static const char* linkStatusString() {
        switch (getLinkState()) {
            case LinkState::UP: return "up";
            case LinkState::DOWN: return "down";
            default: return "unknown";
        }
    }

    static bool linkStatusIsUp() {
        auto s = Ethernet.linkStatus();
#if OPENHOP_ETH_ASSUME_UNKNOWN_LINK_UP
        return s == LinkON || s == Unknown;
#else
        return s == LinkON;
#endif
    }

    static void clearIPString() {
        gotIP = false;
        strncpy(ipString, "---", sizeof(ipString));
        ipString[sizeof(ipString) - 1] = '\0';
    }

    static void refreshIPString() {
        // A cached/static localIP is not a usable TCP path if the cable/link is
        // down. Gate hasIP()/status on link state so the TCP server is not
        // started against a stale address after unplug/replug or DHCP failure.
        if (!linkStatusIsUp() || (dhcpMode && !dhcpLeaseValid)) {
            clearIPString();
            return;
        }

        IPAddress ip = Ethernet.localIP();
        if (ip == IPAddress((uint32_t)0)) {
            clearIPString();
            return;
        }
        gotIP = true;
        snprintf(ipString, sizeof(ipString), "%u.%u.%u.%u",
                 ip[0], ip[1], ip[2], ip[3]);
    }

#if OPENHOP_ETH_USE_DHCP
    static bool tryDhcp(const char* reason,
                        unsigned long timeoutMs = OPENHOP_ETH_DHCP_TIMEOUT_MS,
                        unsigned long responseTimeoutMs = OPENHOP_ETH_DHCP_RESPONSE_TIMEOUT_MS) {
        lastDhcpAttemptMs = millis();
        Serial.printf("[ETH] DHCP %s timeout=%lums response=%lums\n",
                      reason ? reason : "attempt",
                      timeoutMs, responseTimeoutMs);
        int ok = Ethernet.begin(mac, timeoutMs, responseTimeoutMs);
        dhcpLeaseValid = ok != 0;
        refreshIPString();
        if (ok != 0 && gotIP) {
            Serial.printf("[ETH] DHCP lease %s\n", ipString);
            return true;
        }
        dhcpLeaseValid = false;
        clearIPString();
        Serial.println("[ETH] DHCP failed; transport remains offline until retry/static config");
        return false;
    }
#endif

    static void makeMac() {
#if defined(ARDUINO_ARCH_NRF52) || defined(NRF52_SERIES) || defined(ARDUINO_NRF52_ADAFRUIT)
        // Same deterministic locally administered MAC pattern used by the
        // official MeshCore RAK4631 Ethernet implementation.
        uint32_t device_id = NRF_FICR->DEVICEID[0];
        mac[0] = 0x02;
        mac[1] = 0x92;
        mac[2] = 0x1F;
        mac[3] = (device_id >> 16) & 0xFF;
        mac[4] = (device_id >> 8) & 0xFF;
        mac[5] = device_id & 0xFF;
#else
        uint8_t chip[6] = {0};
        compatGetMac(chip);
        mac[0] = 0x02;
        mac[1] = chip[1] ^ 0x4F;
        mac[2] = chip[2] ^ 0x48;
        mac[3] = chip[3] ^ 0x4F;
        mac[4] = chip[4] ^ 0x50;
        mac[5] = chip[5];
#endif
    }

    static void powerAndReset() {
        if (OPENHOP_ETH_POWER_PIN >= 0) {
            pinMode(OPENHOP_ETH_POWER_PIN, OUTPUT);
            digitalWrite(OPENHOP_ETH_POWER_PIN, HIGH);
        }
        if (OPENHOP_ETH_RESET_PIN >= 0) {
            pinMode(OPENHOP_ETH_RESET_PIN, OUTPUT);
#if OPENHOP_ETH_HARD_RESET_ON_BEGIN
            digitalWrite(OPENHOP_ETH_RESET_PIN, LOW);
            delay(OPENHOP_ETH_RESET_LOW_MS);
#endif
            // Keep W5100S reset deasserted. This mirrors official MeshCore
            // RAK4631 Ethernet support and avoids dropping a PoE PHY link.
            digitalWrite(OPENHOP_ETH_RESET_PIN, HIGH);
        }
        delay(OPENHOP_ETH_POST_RESET_MS);
    }

    void begin(const char* hostname,
               bool useStaticIP,
               const IPAddress& staticIP,
               const IPAddress& gateway,
               const IPAddress& subnet,
               const IPAddress& dns1,
               const IPAddress& dns2) {
        (void)dns2;
        end();
        makeMac();
        powerAndReset();

        const char* effectiveHostname = (hostname && hostname[0]) ? hostname : OPENHOP_ETH_HOSTNAME;
        strncpy(hostnameString, effectiveHostname, sizeof(hostnameString));
        hostnameString[sizeof(hostnameString) - 1] = '\0';
        // Note: the W5100S library does not support DHCP option 12
        // (hostname), so the hostname is stored only for status
        // reporting via getIPString() and the WIFI_STATUS path.

#if defined(ARDUINO_ARCH_NRF52) || defined(NRF52_SERIES) || defined(ARDUINO_NRF52_ADAFRUIT)
        OpenHopEthSpi.begin();
        Ethernet.init(OpenHopEthSpi, OPENHOP_ETH_CS_PIN);
#else
        SPI.begin();
        Ethernet.init(SPI, OPENHOP_ETH_CS_PIN);
#endif

        started = true;
        lastLinkUp = linkStatusIsUp();
        Serial.printf("[ETH] W5100S init host=%s cs=%d pwr=%d rst=%d mac=%02X:%02X:%02X:%02X:%02X:%02X link=%s\n",
                      hostnameString, (int)OPENHOP_ETH_CS_PIN,
                      (int)OPENHOP_ETH_POWER_PIN, (int)OPENHOP_ETH_RESET_PIN,
                      mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                      linkStatusString());

        dhcpMode = false;
        dhcpLeaseValid = false;
        clearIPString();

#if OPENHOP_ETH_USE_DHCP
        if (useStaticIP) {
            IPAddress dns = dns1 == IPAddress((uint32_t)0) ? gateway : dns1;
            Ethernet.begin(mac, staticIP, dns, gateway, subnet);
        } else {
            dhcpMode = true;
            if (!linkStatusIsUp()) {
                Serial.println("[ETH] no usable link at boot; DHCP deferred until link is up");
            } else if (!tryDhcp("initial")) {
#  if OPENHOP_ETH_STATIC_FALLBACK_ON_DHCP_FAIL
                Serial.println("[ETH] using compile-time static fallback after DHCP failure");
                dhcpMode = false;
                IPAddress ip(OPENHOP_ETH_STATIC_IP);
                IPAddress gw(OPENHOP_ETH_GATEWAY);
                IPAddress mask(OPENHOP_ETH_SUBNET);
                IPAddress dns(OPENHOP_ETH_DNS);
                Ethernet.begin(mac, ip, dns, gw, mask);
#  else
                Serial.println("[ETH] static fallback disabled; will retry DHCP while link is up");
#  endif
            }
        }
#else
        {
            IPAddress ip(OPENHOP_ETH_STATIC_IP);
            IPAddress gw(OPENHOP_ETH_GATEWAY);
            IPAddress mask(OPENHOP_ETH_SUBNET);
            IPAddress dns(OPENHOP_ETH_DNS);
            Ethernet.begin(mac, ip, dns, gw, mask);
        }
#endif

        refreshIPString();
        Serial.printf("[ETH] local IP %s link=%s usable=%u\n", ipString,
                      linkStatusString(), isLinkUp() ? 1U : 0U);
    }

    void end() {
        started = false;
        gotIP = false;
        dhcpMode = false;
        lastMaintainMs = 0;
        lastDhcpAttemptMs = 0;
        lastLinkUp = false;
        dhcpLeaseValid = false;
        clearIPString();
    }

    void loop() {
        if (!started) return;
        uint32_t now = millis();
        if (now - lastMaintainMs >= 1000) {
            lastMaintainMs = now;
            const bool linkUp = linkStatusIsUp();
            if (linkUp != lastLinkUp) {
                lastLinkUp = linkUp;
                if (dhcpMode) {
                    // A lease cached by the W5100S is not proof that it is valid
                    // after reconnecting to the same or a different LAN.
                    dhcpLeaseValid = false;
                    lastDhcpAttemptMs = 0;
                    clearIPString();
                }
            }
#if OPENHOP_ETH_USE_DHCP
            if (dhcpMode && dhcpLeaseValid && linkUp) {
                const int maintainResult = Ethernet.maintain();
                if (maintainResult == DHCP_CHECK_REBIND_FAIL) {
                    dhcpLeaseValid = false;
                    clearIPString();
                }
            }
#endif
            refreshIPString();
        }

#if OPENHOP_ETH_USE_DHCP
        if (dhcpMode && !gotIP && linkStatusIsUp() &&
            (lastDhcpAttemptMs == 0 || now - lastDhcpAttemptMs >= OPENHOP_ETH_DHCP_RETRY_MS)) {
            // The library API is synchronous; bound reconnect work tightly so
            // radio/USB/TCP service is not paused for the five-second boot timeout.
            tryDhcp("retry", OPENHOP_ETH_DHCP_RETRY_TIMEOUT_MS,
                    OPENHOP_ETH_DHCP_RETRY_RESPONSE_TIMEOUT_MS);
        }
#endif
    }

    bool isLinkUp() {
        if (!started) return false;
        return linkStatusIsUp();
    }

    bool hasIP() {
        if (!started) return false;
        refreshIPString();
        return gotIP && linkStatusIsUp();
    }

    const char* getIPString() {
        if (started) refreshIPString();
        return ipString;
    }

    bool isDhcpMode() {
        return started && dhcpMode;
    }

    IPAddress getLocalIP() {
        return hasIP() ? Ethernet.localIP() : IPAddress((uint32_t)0);
    }

    IPAddress getSubnet() {
        return hasIP() ? Ethernet.subnetMask() : IPAddress((uint32_t)0);
    }

    IPAddress getGateway() {
        return hasIP() ? Ethernet.gatewayIP() : IPAddress((uint32_t)0);
    }

    IPAddress getDns1() {
        return hasIP() ? Ethernet.dnsServerIP() : IPAddress((uint32_t)0);
    }

    IPAddress getDns2() {
        // RAK13800-W5100S 1.0.2 stores only one live DNS server.
        return IPAddress((uint32_t)0);
    }

    const char* getHostname() {
        return hostnameString;
    }

    void getMac(uint8_t out[6]) {
        if (!out) return;
        memcpy(out, mac, sizeof(mac));
    }

    Snapshot getSnapshot() {
        Snapshot snap;
        snap.started = started;
        snap.linkState = getLinkState();
        snap.hasIP = hasIP();
        snap.useDhcp = isDhcpMode();
        if (snap.hasIP) {
            snap.localIP = Ethernet.localIP();
            snap.subnet = Ethernet.subnetMask();
            snap.gateway = Ethernet.gatewayIP();
            snap.dns1 = Ethernet.dnsServerIP();
        }
        snap.dns2 = getDns2();
        strncpy(snap.hostname, hostnameString, sizeof(snap.hostname));
        snap.hostname[sizeof(snap.hostname) - 1] = '\0';
        getMac(snap.mac);
        return snap;
    }
}

namespace TCPServer {
    enum class SendState : uint8_t { IDLE, COMMAND_PENDING, ACK_PENDING };
    constexpr size_t TX_CHUNK_BYTES = 256;
    constexpr size_t RX_BYTES_PER_LOOP = 256;
    constexpr uint32_t TX_DEADLINE_MS = 5000;

    alignas(EthernetServer) static uint8_t serverStorage[sizeof(EthernetServer)];
    static EthernetServer* server = nullptr;
    static EthernetClient client;
    static W5100sBoundedRx::Reader socketReader;
    static String requiredToken;
    static bool authenticated = false;
    static FrameParser parser;
    static uint32_t acceptedCount = 0;
    static uint32_t clientGeneration = 0;
    static uint32_t frameCount = 0;
    static bool lastIpUsable = false;
    static uint16_t listenerPort = 0;
    static uint8_t txBuffer[MAX_FRAME_SIZE];
    static size_t txLength = 0;
    static size_t txOffset = 0;
    static size_t txSendLength = 0;
    static uint32_t txStartedMs = 0;
    static SendState sendState = SendState::IDLE;
    static bool closeAfterTx = false;

    static void closeListenerSockets() {
        if (listenerPort == 0) return;
        W5100.getSPI()->beginTransaction(SPI_ETHERNET_SETTINGS);
        for (uint8_t socket = 0; socket < MAX_SOCK_NUM; ++socket) {
            if (EthernetServer::server_port[socket] != listenerPort) continue;
            W5100.writeSnCR(socket, Sock_CLOSE);
            EthernetServer::server_port[socket] = 0;
        }
        W5100.getSPI()->endTransaction();
    }

    static bool requiresAuth() {
        return requiredToken.length() > 0;
    }

    static void disconnectClient();

    static bool txBusy() {
        return txLength != 0 || sendState != SendState::IDLE;
    }

    static void resetTx() {
        txLength = 0;
        txOffset = 0;
        txSendLength = 0;
        txStartedMs = 0;
        sendState = SendState::IDLE;
        closeAfterTx = false;
    }

    static bool queueRaw(const uint8_t* data, size_t len) {
        if (!data || len == 0 || len > sizeof(txBuffer) || txBusy()) return false;
        memcpy(txBuffer, data, len);
        txLength = len;
        txOffset = 0;
        txStartedMs = millis();
        return true;
    }

    static void sendToClient(uint8_t cmd, const uint8_t* payload, uint16_t len) {
        if (!client || !socketReader.connected()) return;
        if (txBusy()) {
            Serial.println("[TCP/ETH] TX queue busy; closing client");
            disconnectClient();
            return;
        }
        uint16_t flen = 0;
        buildFrame(txBuffer, flen, cmd, payload, len);
        txLength = flen;
        txOffset = 0;
        txStartedMs = millis();
    }

    static void sendErrorToClient(uint8_t err) {
        sendToClient(CMD_ERROR, &err, 1);
    }

    static void boundedClose(EthernetClient& target) {
        const uint8_t socket = target.getSocketNumber();
        if (socket < MAX_SOCK_NUM) {
            W5100.getSPI()->beginTransaction(SPI_ETHERNET_SETTINGS);
            W5100.writeSnCR(socket, Sock_CLOSE);
            W5100.getSPI()->endTransaction();
        }
        target = EthernetClient();
    }

    static void disconnectClient() {
        if (client) {
            Serial.printf("[TCP/ETH] disconnect auth=%u frames=%lu\n",
                          authenticated ? 1U : 0U, (unsigned long)frameCount);
            boundedClose(client);
        }
        authenticated = false;
        socketReader.clear();
        frameCount = 0;
        parser.reset();
        resetTx();
    }

    static void writeOneChunk() {
        if (!txBusy()) return;
        if (!client || !socketReader.connected() ||
            static_cast<uint32_t>(millis() - txStartedMs) >= TX_DEADLINE_MS) {
            disconnectClient();
            return;
        }
        const uint8_t socket = client.getSocketNumber();
        if (socket >= MAX_SOCK_NUM) {
            disconnectClient();
            return;
        }
        bool receiveStalled = false;
        if (!socketReader.settled(millis(), receiveStalled)) {
            if (receiveStalled) disconnectClient();
            return;
        }

        // EthernetClient::write() in the pinned RAK driver can wait forever
        // for TX space or SEND_OK. Poll one W5100S state transition per loop.
        if (sendState != SendState::IDLE) {
            W5100.getSPI()->beginTransaction(SPI_ETHERNET_SETTINGS);
            const uint8_t status = W5100.readSnSR(socket);
            if (status != SnSR::ESTABLISHED && status != SnSR::CLOSE_WAIT) {
                W5100.getSPI()->endTransaction();
                disconnectClient();
                return;
            }
            if (sendState == SendState::COMMAND_PENDING) {
                if (W5100.readSnCR(socket) == 0) sendState = SendState::ACK_PENDING;
                W5100.getSPI()->endTransaction();
                return;
            }
            const uint8_t interrupts = W5100.readSnIR(socket);
            if (interrupts & SnIR::TIMEOUT) {
                W5100.writeSnIR(socket, SnIR::TIMEOUT);
                W5100.getSPI()->endTransaction();
                disconnectClient();
                return;
            }
            if (!(interrupts & SnIR::SEND_OK)) {
                W5100.getSPI()->endTransaction();
                return;
            }
            W5100.writeSnIR(socket, SnIR::SEND_OK);
            W5100.getSPI()->endTransaction();
            txOffset += txSendLength;
            txSendLength = 0;
            sendState = SendState::IDLE;
            if (txOffset == txLength) {
                const bool shouldClose = closeAfterTx;
                resetTx();
                if (shouldClose) disconnectClient();
            }
            return;
        }

        const size_t remaining = txLength - txOffset;
        const size_t amount = remaining < TX_CHUNK_BYTES ? remaining : TX_CHUNK_BYTES;
        W5100.getSPI()->beginTransaction(SPI_ETHERNET_SETTINGS);
        const uint8_t status = W5100.readSnSR(socket);
        const uint16_t freeBytes = W5100.readSnTX_FSR(socket);
        if ((status != SnSR::ESTABLISHED && status != SnSR::CLOSE_WAIT) ||
            freeBytes < amount) {
            W5100.getSPI()->endTransaction();
            if (status != SnSR::ESTABLISHED && status != SnSR::CLOSE_WAIT)
                disconnectClient();
            return;
        }
        uint16_t pointer = W5100.readSnTX_WR(socket);
        const uint16_t offset = pointer & W5100.SMASK;
        const uint16_t destination = offset + W5100.SBASE(socket);
        const uint8_t* data = txBuffer + txOffset;
        if (W5100.hasOffsetAddressMapping() || offset + amount <= W5100.SSIZE) {
            W5100.write(destination, data, amount);
        } else {
            const uint16_t first = W5100.SSIZE - offset;
            W5100.write(destination, data, first);
            W5100.write(W5100.SBASE(socket), data + first, amount - first);
        }
        pointer += amount;
        W5100.writeSnTX_WR(socket, pointer);
        W5100.writeSnIR(socket, SnIR::SEND_OK | SnIR::TIMEOUT);
        W5100.writeSnCR(socket, Sock_SEND);
        W5100.getSPI()->endTransaction();
        txSendLength = amount;
        sendState = SendState::COMMAND_PENDING;
    }

    static void onFrameOk(uint8_t cmd, const uint8_t* payload, uint16_t len, TransportSource src) {
        (void)src;
        frameCount++;
        Serial.printf("[TCP/ETH] frame cmd=0x%02X len=%u auth=%u\n",
                      cmd, (unsigned)len, authenticated ? 1U : 0U);

        if (requiresAuth() && !authenticated) {
            if (cmd == CMD_AUTH) {
                if (len == requiredToken.length() && memcmp(payload, requiredToken.c_str(), len) == 0) {
                    authenticated = true;
                    Serial.println("[TCP/ETH] auth OK");
                    sendToClient(CMD_AUTH_OK, nullptr, 0);
                } else {
                    Serial.println("[TCP/ETH] auth rejected");
                    sendErrorToClient(ERR_UNAUTHORIZED);
                    closeAfterTx = true;
                }
            } else {
                sendErrorToClient(ERR_UNAUTHORIZED);
                closeAfterTx = true;
            }
            return;
        }

        if (cmd == CMD_AUTH) {
            sendToClient(CMD_AUTH_OK, nullptr, 0);
            return;
        }

#if OPENHOP_GFSK_TX
        if (!requiresAuth() && gfskNeedsTcpToken(cmd, len)) {
            sendErrorToClient(ERR_UNAUTHORIZED);
            return;
        }
#endif
        processHostCommand(cmd, payload, len, TransportSource::TCP);
    }

    static void onFrameErr(uint8_t err_code, TransportSource src) {
        (void)src;
        Serial.printf("[TCP/ETH] frame parse error 0x%02X\n", err_code);
        noteTransportFrameError(err_code);
        sendErrorToClient(err_code);
    }

    void begin(uint16_t port, const String& token) {
        end();
        requiredToken = token;
        authenticated = false;
        parser.reset();
        listenerPort = port ? port : OPENHOP_ETH_TCP_PORT;
        server = new (serverStorage) EthernetServer(listenerPort);
        server->begin();
        lastIpUsable = EthernetManager::hasIP();
        Serial.printf("[TCP/ETH] listening on %u auth=%s\n",
                      (unsigned)(port ? port : OPENHOP_ETH_TCP_PORT),
                      requiresAuth() ? "required" : "open");
    }

    void end() {
        disconnectClient();
        if (server) {
            closeListenerSockets();
            server->~EthernetServer();
            server = nullptr;
        }
        listenerPort = 0;
        lastIpUsable = false;
    }

    void loop() {
        if (!server) return;

        const bool ipUsable = EthernetManager::hasIP();
        if (!ipUsable) {
            if (client || txBusy()) disconnectClient();
            if (lastIpUsable) closeListenerSockets();
            lastIpUsable = false;
            return;
        }

        if (!lastIpUsable) {
            // A DHCP retry after cable replug calls Ethernet.begin() again.
            // On W5100S that can invalidate/recreate sockets, so restart the
            // listener when the Ethernet path transitions back to usable.
            server->begin();
            lastIpUsable = true;
            Serial.println("[TCP/ETH] IP restored; listener restarted");
        }

        if (!client || !socketReader.connected()) {
            if (client || txBusy()) disconnectClient();
            EthernetClient incoming = server->accept();
            if (incoming) {
                IPAddress addr = incoming.remoteIP();
                if (!isLanAddress(addr)) {
                    Serial.printf("[TCP/ETH] rejecting non-LAN client %u.%u.%u.%u\n",
                                  addr[0], addr[1], addr[2], addr[3]);
                    boundedClose(incoming);
                    return;
                }
                client = incoming;
                if (++clientGeneration == 0) ++clientGeneration;
                socketReader.reset(client.getSocketNumber());
                parser.reset();
                resetTx();
                authenticated = false;
                frameCount = 0;
                acceptedCount++;
                Serial.printf("[TCP/ETH] accepted client %u.%u.%u.%u (#%lu, auth=%s)\n",
                              addr[0], addr[1], addr[2], addr[3],
                              (unsigned long)acceptedCount,
                              requiresAuth() ? "required" : "open");
            }
        }

        if (client && socketReader.connected()) {
            size_t processed = 0;
            while (processed < RX_BYTES_PER_LOOP && !txBusy()) {
                uint8_t byte = 0;
                const auto receive = socketReader.poll(millis(), byte);
                if (receive == W5100sBoundedRx::PollResult::BYTE) {
                    frameparser_feed(parser, byte, TransportSource::TCP, onFrameOk, onFrameErr);
                    ++processed;
                    continue;
                }
                if (receive == W5100sBoundedRx::PollResult::CLOSED ||
                    receive == W5100sBoundedRx::PollResult::STALLED) {
                    disconnectClient();
                }
                break;
            }
            writeOneChunk();
        }
    }

    bool isClientReady() {
        if (!EthernetManager::hasIP()) return false;
        if (!client || !socketReader.connected()) return false;
        return !requiresAuth() || authenticated;
    }

    uint32_t connectionGeneration() {
        return isClientReady() ? clientGeneration : 0;
    }

    bool isConnectionCurrent(uint32_t generation) {
        return generation != 0 && generation == clientGeneration && isClientReady();
    }

    bool canQueueResponse() {
        return isClientReady() && !txBusy();
    }

    String getClientIP() {
        if (!EthernetManager::hasIP()) return String();
        if (!client || !socketReader.connected()) return String();
        IPAddress addr = client.remoteIP();
        char buf[16];
        snprintf(buf, sizeof(buf), "%u.%u.%u.%u", addr[0], addr[1], addr[2], addr[3]);
        return String(buf);
    }

    void write(const uint8_t* data, size_t len) {
        if (!EthernetManager::hasIP()) return;
        if (!client || !socketReader.connected()) return;
        if (!queueRaw(data, len)) {
            Serial.println("[TCP/ETH] TX queue overflow; closing client");
            disconnectClient();
        }
    }
}

#endif  // OPENHOP_ETHERNET_W5100S
