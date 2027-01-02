#include <Arduino.h>
#include <Preferences.h>
#include <RadioLib.h>
#include <WiFi.h>
#include <cassert>
#include <iostream>
#include "radio_runtime.h"
#include "runtime_stats.h"
#include "tcp_server.h"

void setup();
void loop();
using Bytes = std::vector<uint8_t>;
using Socket = std::shared_ptr<RadioSocketStub>;

static Bytes frame(uint8_t cmd, const Bytes& data = {}) {
    Bytes b{PROTO_SYNC, cmd, uint8_t(data.size()), uint8_t(data.size() >> 8)};
    b.insert(b.end(), data.begin(), data.end());
    const auto crc = crc16_ccitt(b.data() + 1, b.size() - 1);
    b.push_back(crc);
    b.push_back(crc >> 8);
    return b;
}
static void pump() { for (int i = 0; i < 4; ++i) loop(); }
static Bytes request(Socket socket, uint8_t cmd, const Bytes& data = {}) {
    const auto bytes = frame(cmd, data);
    auto& input = socket ? socket->input : Serial.rx;
    auto& output = socket ? socket->output : Serial.tx;
    output.clear();
    input.insert(input.end(), bytes.begin(), bytes.end());
    pump();
    return output;
}
static Socket connectClient(uint16_t port) {
    auto socket = connectRadio(port);
    pump();
    assert(request(socket, CMD_AUTH, {'s','e','c','r','e','t'}) == frame(CMD_AUTH_OK));
    return socket;
}
#if OPENHOP_GFSK_RX
// Synthetic beacon from recrof/openhop-gdfu-plugin ab5cba4: profile 3,
// fixture target 01020304, board 1, fast-link bit. Offline injection here.
const Bytes beacon{0x47,0x44,0x46,0x55,0x01,0x01,0x03,0x00,0x01,0x02,0x03,0x04,
                   0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
                   0x00,0x00,0x00,0x00,0x00,0x02,0x01,0x01,0x02,0x2a,0x12,0x6c};
#endif

// Optional AF_UNIX stream port for the host probe. Never open a listener or
// a physical device. Both directions go through production framing/auth.
static int streamPort(int fd) {
    const size_t index = RadioLayout::count() - 1;
    auto client = connectRadio(RadioLayout::port(index, 6200));
    attachRadioSocket(client, fd);
    auto* chip = chips.at(RadioLayout::at(index).hardware->pin_lora_nss);
    for (;;) {
        uint8_t bytes[128];
        auto n = ::read(fd, bytes, sizeof(bytes));
        if (!n) break;
        assert(n > 0);
        client->input.insert(client->input.end(), bytes, bytes+n);
        pump();
#if OPENHOP_GFSK_RX
        if (chip->gfsk) {
            chip->incoming = beacon;
            chip->edge(RADIOLIB_SX126X_IRQ_RX_DONE);
            pump();
        }
#endif
    }
    assert(!chip->txStarts && !chip->scans);
#if OPENHOP_GFSK_RX
    assert(!chip->gfsk && chip->readCount > 0);
#endif
    return 0;
}
int main(int argc, char** argv) {
    const bool disabled = argc == 2;
    preferences["enabled"] = {'c', disabled ? 1U : 3U};
    setup();
    if (argc == 3 && !strcmp(argv[1], "stream")) return streamPort(atoi(argv[2]));
#if defined(BOARD_ETHERMESH_1W) && OPENHOP_GFSK_RX
    assert(RadioLayout::count() == 1 && gpio.at(27) == HIGH);
    const size_t bootWrites = gpioWrites.size();
    auto deniedClient = connectRadio(6200); pump();
    assert(request(deniedClient, 0xa0, {1,3,0x10,0x27,1,2,3,4}) == frame(CMD_ERROR, {ERR_UNAUTHORIZED}));
    assert(!chips.at(20)->gfsk && !deniedClient->open);
#endif
    auto a = connectClient(RadioLayout::port(0, 6200));
    auto b = RadioLayout::count() > 1 ? connectClient(RadioLayout::port(1)) : a;
    std::cout << "owners=" << RadioLayout::count() << " sizeof(RadioRuntime)=" << sizeof(RadioRuntime) << std::endl;
    if (disabled) {
        assert(request(b, CMD_GET_RF_CAPS) == frame(CMD_ERROR, {ERR_NO_RADIO}));
        assert(chips.size() == 1);
#if OPENHOP_GFSK_TX
        assert(request(b,CMD_GFSK_ENTER,{1,3,0x10,0x27,1,2,3,4,1}) == frame(CMD_ERROR,{ERR_NO_RADIO}));
        assert(request(b,CMD_GFSK_TX,{1,2,3,4,1,0,7}) == frame(CMD_ERROR,{ERR_UNAUTHORIZED}));
        assert(chips.size()==1 && !chips.begin()->second->txStarts);
#endif
#if OPENHOP_GFSK_RX
        RuntimeStats::RadioSnapshot disabledRadio{};
        assert(RuntimeStats::captureRadio(1, disabledRadio));
        assert(!strcmp(disabledRadio.rxDiagnostics.mode, "Disabled") && !disabledRadio.rxDiagnostics.activeHz);
#endif
        return 0;
    }
#if defined(BOARD_ETHERMESH_1W) && OPENHOP_GFSK_TX
    const std::string version = "v1.6.0-ethermesh_1w";
    assert(request(b, CMD_GET_VERSION) == frame(CMD_VERSION_RESP, Bytes(version.begin(), version.end())));
#endif
    const auto caps = request(b, CMD_GET_RF_CAPS);
    assert(caps.size() == 10 && caps[1] == CMD_RF_CAPS_RESP);
#if OPENHOP_GFSK_RX
    assert((caps[4] & 0x10) != 0);
    auto* chip = chips.at(RadioLayout::at(RadioLayout::count()-1).hardware->pin_lora_nss);
    // v1, 915 MHz preset, 10 s, opaque client cookie. No target identity.
    const Bytes enter{1, 3, 0x10, 0x27, 0x34, 0x12, 0x56, 0x78};
    const Bytes cookie(enter.begin()+4, enter.end());
    const Bytes idle = frame(0xa4, {1, 0, 0, 1, 0, 0, 0, 0});
    const Bytes active = frame(0xa4, {1, 1, 3, 1, 0x10, 0x27, 0, 0});
    Bytes duplex = enter;
    duplex.push_back(1);
#if OPENHOP_GFSK_TX
    assert((caps[4] & 0x20) && request(b,0xa0,duplex)==frame(CMD_ERROR,{ERR_INVALID_CONFIG})); // RX-only boot
#else
    assert(!(caps[4] & 0x20) && request(b,0xa0,duplex)==frame(CMD_ERROR,{ERR_INVALID_CONFIG}));
    assert(request(b,0xa6,{1})==frame(CMD_ERROR,{ERR_INVALID_CMD}));
#endif
    const auto old = request(b, CMD_GET_CONFIG);
    assert(request(b, 0xa0, enter) == active);
    assert(chip->freq == 915.0f && chip->tcxo == 1.8f && chip->boost && chip->action);
    assert(request(b, 0xa1) == active && request(b, CMD_GET_CONFIG) == old);
    assert(request(b, CMD_PING) == frame(CMD_PONG));
    assert(request(b, CMD_TX_REQUEST, {1}) == frame(CMD_ERROR, {ERR_RADIO_BUSY}));
    assert(request(b, CMD_CAD_REQUEST) == frame(CMD_ERROR, {ERR_RADIO_BUSY}));
    assert(request(b, 0xa3, cookie) == idle);
    assert(request(b, CMD_GET_CONFIG) == old);
    assert(request(b, CMD_TX_REQUEST, {1}) == frame(CMD_ERROR, {ERR_INVALID_CONFIG}));
    b->output.clear();
    chip->receive({0x12, 0x34}); pump();
    assert(b->output == frame(CMD_RX_PACKET, {0xc3,0xff,45,0,0xc3,0xff,0x12,0x34}));
    std::cout << "PASS enter/exit, boot RX-only and fresh LoRa" << std::endl;
    auto status = [](size_t id) {
        RuntimeStats::RadioSnapshot s{};
        assert(RuntimeStats::captureRadio(id, s));
        return s;
    };
    const size_t id = RadioLayout::count()-1;
    auto expectMode = [&](const char* mode, const char* activity) {
        const auto reads = chip->irqReads;
        auto view = status(id).rxDiagnostics;
        assert(!strcmp(view.mode, mode) && !strcmp(view.activity, activity));
        assert(chip->irqReads == reads); // reading management data never probes SPI
        return view;
    };
    assert(expectMode("LoRa", "RX / Idle").activeHz == status(id).radio.freq_hz);
    // After a handback a latched RX_DONE can outlive the DIO notification.
    // Exercise the real loop with neither an ISR nor an asserted pin. The
    // command guard must refuse first, then normal RX service owns the FIFO.
    {
        const auto rxBefore = status(id).status.rx_count;
        const auto txBefore = chip->txStarts;
        const auto beforeRead = chip->readCount;
        chip->dioOverride = 0;
        chip->irqStatus = 0xd4;
        chip->incoming = {0x71, 0x36};
        chip->irq = 0x16;
        const auto refused = frame(CMD_ERROR, {ERR_CHANNEL_BUSY});
        assert(request(b, CMD_GFSK_ENTER, enter) == refused);
        assert(!chip->gfsk && chip->irq == 0x16 && chip->readCount == beforeRead);
        b->output.clear();
        for (int i = 0; i < 50; ++i) { ++clockMs; loop(); }
        assert(b->output == frame(CMD_RX_PACKET, {0xc3,0xff,45,0,0xc3,0xff,0x71,0x36}));
        assert(chip->readCount == beforeRead+1 && status(id).status.rx_count == rxBefore+1);
        assert(chip->irq == 0 && !chip->gfsk && status(id).ready);
        assert(request(b, CMD_GFSK_ENTER, enter) == active);
        assert(request(b, CMD_GFSK_EXIT, cookie) == idle && request(b, CMD_GET_CONFIG) == old);
        assert(!status(id).txReady && chip->txStarts == txBefore);
        const auto diag = status(id).rxDiagnostics;
        assert(diag.enterBusy && !strcmp(diag.lastBusy.reason, "rx_done"));
        assert(diag.lastBusy.valid && diag.lastBusy.flags == 0x16 && !diag.lastBusy.dio1);
        assert(diag.loraRecovered == 1 && diag.restoreOk >= 2);
        if (id) assert(!status(0).rxDiagnostics.loraRecovered);
        chip->dioOverride = -1;
        std::cout << "PASS low DIO1 LoRa: refused, exact pending packet, rearm, enter and restore" << std::endl;
    }
    // A header that arrives while an expired preamble is being evaluated is
    // a fresh receive, not stale activity to clear on the way into GFSK.
    {
        chip->irq = RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED;
        const auto block = frame(CMD_ERROR, {ERR_CHANNEL_BUSY});
        assert(request(b, CMD_GFSK_ENTER, enter) == block);
        clockMs += 120;
        chip->duringAirtime = [&] { chip->irq |= RADIOLIB_SX126X_IRQ_HEADER_VALID; };
        assert(request(b, CMD_GFSK_ENTER, enter) == block && !chip->gfsk);
        chip->duringAirtime = nullptr;
        assert((chip->irq & RADIOLIB_SX126X_IRQ_HEADER_VALID) != 0);
        chip->receive({0x54}); pump();
        assert(request(b, CMD_GFSK_ENTER, enter) == active);
        assert(request(b, CMD_GFSK_EXIT, cookie) == idle);
        std::cout << "PASS header racing stale preamble cleanup remains protected" << std::endl;
    }
    // No unverified delivery when SPI, bitmap, level or FIFO is unreliable.
    {
        const auto block = frame(CMD_ERROR, {ERR_CHANNEL_BUSY});
        const auto starts = chip->rxStarts;
        const auto reads = chip->readCount;
        const auto packets = status(id).status.rx_count;
        chip->dioOverride = 0;
        chip->irq = 0x16;
        chip->irqStatus = 0;
        chip->incoming = {0x58};
        for (unsigned delta : {0,104,203,403,805}) {
            clockMs += delta;
            assert(request(b, CMD_GFSK_ENTER, enter) == block);
        }
        const auto d = status(id).rxDiagnostics;
        assert(!d.lastBusy.valid && d.lastBusy.spiResult && d.lastBusy.ageMs >= 1515);
        assert(!strcmp(d.lastBusy.reason, "spi_error") && d.lastBusy.flags == 0x16);
        chip->irqStatus = 0xd4; chip->irqDataOverride = 0x8016;
        assert(request(b, CMD_GFSK_ENTER, enter) == block);
        assert(!strcmp(status(id).rxDiagnostics.lastBusy.reason, "invalid_flags"));
        assert(chip->readCount == reads && chip->rxStarts == starts && chip->irq == 0x16);
        chip->irqDataOverride = -1;
        b->output.clear();
        chip->failures["bufferStatus"] = {-705};
        for (unsigned i=0; i<55; ++i) { ++clockMs; loop(); }
        assert(b->output == frame(CMD_RX_PACKET, {0xc3,0xff,45,0,0xc3,0xff,0x58}));
        assert(status(id).rxDiagnostics.fifoRetries == 1 && status(id).status.rx_count == packets+1);
        b->output.clear();
        // Permanently unreadable: cap FIFO attempts, never clear the IRQ to
        // get past ENTER. A real DIO level can still service the same frame.
        chip->irq = 0x16;
        chip->failures["bufferStatus"] = {-705, -705, -705, -705};
        for (unsigned i=0; i<200; ++i) { ++clockMs; loop(); }
        assert(chip->failures["bufferStatus"].size()==1 && chip->irq==0x16 && b->output.empty());
        assert(request(b, CMD_GFSK_ENTER, enter) == block && status(id).rxDiagnostics.fifoExhausted == 1);
        chip->failures["bufferStatus"].clear(); b->output.clear();
        chip->dioOverride = -1; pump();
        assert(b->output == frame(CMD_RX_PACKET, {0xc3,0xff,45,0,0xc3,0xff,0x58}));
        b->output.clear(); chip->dioOverride = 0;
        chip->irq = 0x56; // bad CRC
        for (unsigned i=0; i<40; ++i) { ++clockMs; loop(); }
        assert(b->output.empty() && chip->irq == 0 && status(id).status.rx_count == packets+2);
        chip->dioOverride = 1;
        assert(request(b, CMD_GFSK_ENTER, enter) == block);
        assert(!strcmp(status(id).rxDiagnostics.lastBusy.reason, "dio_without_rx_done"));
        chip->dioOverride = -1;
        chip->irq = RADIOLIB_SX126X_IRQ_HEADER_VALID;
        assert(request(b, CMD_GFSK_ENTER, enter) == block);
        const auto bound = status(id).rxDiagnostics.lastBusy.boundMs;
        assert(bound && !strcmp(status(id).rxDiagnostics.lastBusy.reason, "header"));
        clockMs += bound;
        assert(request(b, CMD_GFSK_ENTER, enter) == block);
        ++clockMs;
        assert(request(b, CMD_GFSK_ENTER, enter) == active);
        assert(status(id).rxDiagnostics.staleClears && request(b, CMD_GFSK_EXIT, cookie) == idle);
        std::cout << "PASS persistent bad SPI, invalid word, FIFO retry, CRC, DIO and exact stale bound" << std::endl;
    }
    const auto bad = frame(CMD_ERROR, {ERR_INVALID_CONFIG});
    const auto busy = frame(CMD_ERROR, {ERR_RADIO_BUSY});
    const auto denied = frame(CMD_ERROR, {ERR_UNAUTHORIZED});
    for (Bytes input : {Bytes{}, Bytes{1,3}, Bytes{1,3,1,0,1,2,3,4}, Bytes{1,3,0xff,0xff,1,2,3,4},
                        Bytes{1,4,0x10,0x27,1,2,3,4}, Bytes{1,3,0x10,0x27,0,0,0,0}})
        assert(request(b, 0xa0, input) == bad && !chip->gfsk);
    chip->irq = RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED;
    assert(request(b, 0xa0, enter) == frame(CMD_ERROR, {ERR_CHANNEL_BUSY}));
    assert(request(b, CMD_SET_RX_BOOST, {0}).empty());
    assert(request(b, 0xa0, enter) == busy); // pending write
    chip->irq = 0; pump();
    assert(!chip->boost);
    assert(request(b, CMD_CAD_REQUEST).empty());
    expectMode("LoRa", "CAD");
    assert(request(b, 0xa0, enter) == busy);
    chip->edge(RADIOLIB_SX126X_IRQ_CAD_DONE); pump();
    RadioConfig cfg{906125000,125000,7,5,10,0x12,24};
    const auto* raw = reinterpret_cast<const uint8_t*>(&cfg);
    const Bytes settings(raw, raw+sizeof(cfg));
    assert(request(b, CMD_SET_CONFIG, settings) == frame(CMD_CONFIG_RESP, settings));
    assert(request(b, CMD_SET_AUTO_CAD, {1}) == frame(CMD_SET_AUTO_CAD_RESP, {0}));
    for (uint8_t bad : {0, 4, 255}) {
        Bytes invalid = enter;
        invalid[1] = bad;
        assert(request(b, 0xa0, invalid) == frame(CMD_ERROR, {ERR_INVALID_CONFIG}));
        assert(!chip->gfsk && chip->freq == 906.125f);
    }
    for (uint8_t preset : {1, 2, 3}) {
        const uint32_t hz = preset == 1 ? 433175000 : preset == 2 ? 864100000 : 915000000;
        for (int tx = 0; tx <= OPENHOP_GFSK_TX; ++tx) {
            Bytes lease = tx ? duplex : enter;
            lease[1] = preset;
            const auto ack = frame(0xa4, {1,1,preset,uint8_t(tx ? 3 : 1),0x10,0x27,0,0});
            assert(request(b, 0xa0, lease) == ack);
            assert(request(b, 0xa1) == ack);
            const auto view = status(id).rxDiagnostics;
            assert(view.profile == preset && view.activeHz == hz && view.duplex == bool(tx));
            assert(chip->freq == (preset == 1 ? 433.175f : preset == 2 ? 864.1f : 915.0f));
            assert(request(b, 0xa3, cookie) == idle);
            assert(!chip->gfsk && chip->freq == 906.125f);
        }
    }
    clockMs = UINT32_MAX - 4500;
    assert(request(b, 0xa0, enter) == active && chip->gfsk && chip->boost);
    const auto before = chip->calls.size();
    assert(status(id).busy && !status(id).txReady);
    {
        auto view = expectMode("GFSK", "Listening");
        assert(view.activeHz == 915000000 && view.profile == 3 && view.remainingMs == 10000);
        assert(!view.duplex && !view.sessionRx && !view.sessionTx && !view.sessionDrops);
        assert(status(id).radio.freq_hz == 906125000);
        if (id) assert(!strcmp(status(0).rxDiagnostics.mode,"LoRa"));
    }
    for (uint8_t cmd : {CMD_SET_CONFIG, CMD_SET_CAD_PARAMS, CMD_RADIO_STANDBY, CMD_RADIO_RESUME,
                        CMD_SET_AUTO_CAD, CMD_SET_RX_BOOST, CMD_SET_FEM_STATE, CMD_SET_AGC_INTERVAL,
                        CMD_CAD_REQUEST, CMD_TX_REQUEST, CMD_RX_START, CMD_GET_FEM_STATE, CMD_GET_RX_BOOST})
        assert(request(b, cmd, {0}) == busy);
    assert(request(b, 0xa0, enter) == busy && request(b, 0xa3, {1,2,3,4}) == denied);
    if (a == b) assert(request(nullptr, 0xa3, cookie) == denied);
    clockMs += 9000;
    assert(expectMode("GFSK", "Listening").remainingMs == 1000);
    const Bytes renew{0x34,0x12,0x56,0x78,0x10,0x27};
    assert(request(b, 0xa2, renew) == active);
    assert(expectMode("GFSK", "Listening").remainingMs == 10000);
    clockMs += 9999; pump();
    assert(expectMode("GFSK", "Listening").remainingMs == 1);
    assert(chip->gfsk && chip->calls.size() == before);
    ++clockMs; pump();
    assert(!chip->gfsk && !chip->boost && chip->freq == 906.125f && chip->sf == 7 && chip->cr == 5);
    assert(request(b, 0xa2, renew) == denied && request(b, 0xa1) == idle);
    assert(status(id).txReady && status(id).autoCadEnabled);
    assert(expectMode("LoRa", "RX / Idle").activeHz == 906125000);
    auto checkLoRa = [&]() {
        b->output.clear(); chip->receive({0x55}); pump();
        assert(b->output == frame(CMD_RX_PACKET, {0xc3,0xff,45,0,0xc3,0xff,0x55}));
    };
    checkLoRa();
    assert(request(b, 0xa0, enter) == active);
    b->open = false;
    b = connectClient(RadioLayout::port(id, 6200));
    assert(!chip->gfsk && request(b, 0xa3, cookie) == denied);
    checkLoRa();
    assert(request(b, CMD_RADIO_STANDBY) == frame(CMD_RADIO_STANDBY_RESP, {0}));
    assert(request(b, 0xa0, enter) == active);
    assert(expectMode("GFSK", "Listening").activeHz == 915000000);
    const auto arms = chip->rxStarts;
    assert(request(b, 0xa3, cookie) == idle && status(id).standby && chip->rxStarts == arms);
    assert(!expectMode("Standby", "Suspended").activeHz);
    assert(request(b, CMD_RADIO_RESUME) == frame(CMD_RADIO_RESUME_RESP, {0}));
    checkLoRa();
    std::cout << "PASS exclusion, renewal, wrap, expiry, disconnect, standby and authorized LoRa" << std::endl;
    auto event = [&](const Bytes& bytes) {
        Bytes data = cookie;
        data.push_back(123); // RssiSync, -61.5 dBm (not RxStatus or RssiAvg)
        data.push_back(uint8_t(bytes.size()));
        data.insert(data.end(),bytes.begin(),bytes.end());
        return frame(0xa5, data);
    };
    assert(request(b, 0xa0, enter) == active);
    auto* primary = chips.at(RadioLayout::at(0).hardware->pin_lora_nss);
    const auto lora = status(id).status;
    auto inject = [&](const Bytes& bytes, uint16_t flags = RADIOLIB_SX126X_IRQ_RX_DONE) {
        chip->incoming = bytes;
        chip->edge(flags);
        pump();
    };
    a->output.clear(); b->output.clear(); Serial.tx.clear();
    chip->dioOverride = 0;
    chip->incoming = beacon;
    chip->failures["bufferStatus"] = {-705}; // transient failure must not lose this orphan
    chip->irq = RADIOLIB_SX126X_IRQ_RX_DONE; // no edge/level notification
    for (unsigned i=0; i<35; ++i) { ++clockMs; loop(); }
    assert(b->output == event(beacon) && Serial.tx.empty());
    assert(!id || a->output.empty());
    chip->dioOverride = -1;
    b->output.clear();
    assert(status(id).rxDiagnostics.gfskRecovered == 1);
    assert(!strcmp(status(id).rxDiagnostics.lastRecovery.reason, "gfsk_low_dio"));
    std::cout << "PASS low DIO1 beacon delivered once to lease owner" << std::endl;
    // Reset the lease clock after advancing it in the poll-only fixture.
    assert(request(b, CMD_GFSK_RENEW, renew) == active);
    b->output.clear();
    inject(beacon);
    assert(b->output == event(beacon) && Serial.tx.empty());
    if (id) assert(a->output.empty());
    b->output.clear();
    inject(beacon, RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_CRC_ERR);
    inject(beacon, RADIOLIB_SX126X_IRQ_CRC_ERR);
    inject(beacon, RADIOLIB_SX126X_IRQ_CAD_DONE);
    {
        const auto d = status(id).rxDiagnostics;
        assert(d.crcHistory.count==2 && d.gfskCrc==2 && d.sessionDrops==2 && d.sessionRx==2);
        assert(d.crcHistory.newest(0).flags==0x40 && d.crcHistory.newest(1).flags==0x42);
        assert(d.crcHistory.newest(1).fromEntry && !d.crcHistory.newest(0).fromEntry);
        assert(d.crcHistory.newest(0).edgeDelta==1 && d.crcHistory.newest(0).sequence==2);
        if (id) assert(status(0).rxDiagnostics.crcHistory.count==0);
    }
    assert(b->output.empty());
    inject(beacon);
    assert(b->output == event(beacon)); // identical legitimate retries are not deduplicated
    assert(status(id).status.rx_count == lora.rx_count && status(id).status.crc_errors == lora.crc_errors);
    b->output.clear();
    if (id) {
        primary->receive({0x98}); pump();
        assert(a->output == frame(CMD_RX_PACKET, {0xc3,0xff,45,0,0xc3,0xff,0x98}));
        assert(b->output.empty());
    }
    const Bytes maximum(255, 0x7d);
    inject(maximum);
    assert(b->output == event(maximum) && b->output.size() == MAX_FRAME_SIZE);
    assert(request(b, 0xa1) == frame(0xa4, {1,1,3,1,0x10,0x27,2,0}));
    assert(request(b, 0xa3, cookie) == frame(0xa4, {1,0,0,1,0,0,2,0}));
    assert(status(id).rxDiagnostics.crcHistory.count==2 && !status(id).rxDiagnostics.sessionDrops);
    checkLoRa();
    assert(request(nullptr, 0xa0, enter) == active);
    assert(request(id ? a : b, 0xa3, cookie) == denied);
    assert(!RFFrontEnd::primary().setAgcResetIntervalSec(19, false));
    a->output.clear(); b->output.clear(); Serial.tx.clear();
    primary->incoming = beacon; primary->edge(RADIOLIB_SX126X_IRQ_RX_DONE); pump();
    assert(Serial.tx == event(beacon) && a->output.empty() && b->output.empty());
    if (id) checkLoRa();
    clockMs += 10000;
    primary->edge(RADIOLIB_SX126X_IRQ_RX_DONE); Serial.tx.clear(); pump();
    assert(!primary->gfsk && Serial.tx.empty());
    primary->receive({0x15}); pump();
    assert(Serial.tx == frame(CMD_RX_PACKET, {0xc3,0xff,45,0,0xc3,0xff,0x15}));
    std::cout << "PASS owner-only beacon/CRC/retry/maximum, interleaved LoRa and USB expiry" << std::endl;
    const auto fault = frame(CMD_ERROR, {ERR_RADIO_FAULT});
    for (const char* step : {"standby", "beginFSK", "shaping", "gfskSync", "variable", "gfskCrc",
                             "whitening", "dio2", "currentLimit", "boost", "rx"}) {
        chip->failures[step] = {-1};
        assert(request(b, 0xa0, enter) == frame(CMD_ERROR, {ERR_RADIO_INIT}));
        assert(!chip->gfsk && !chip->boost && status(id).txReady);
        checkLoRa();
    }
    for (const char* step : {"beginLoRa", "dio2", "currentLimit", "boost", "standby", "frequency",
                             "bandwidth", "sf", "cr", "power", "sync", "preamble", "header", "crc", "iq", "ldro", "rx"}) {
        assert(request(b, 0xa0, enter) == active);
        chip->failures[step] = {-1};
        assert(request(b, 0xa3, cookie) == fault);
        assert(!expectMode("Error", "LoRa restore failed").activeHz);
        assert(!status(id).txReady && !status(id).ready && status(id).status.radio_state == 2);
        assert(request(b, CMD_PING) == frame(CMD_PONG));
        assert(request(b, 0xa1) == frame(0xa4, {1,2,0,1,0,0,0,0}));
        assert(request(b, CMD_TX_REQUEST, {1}) == fault && request(b, CMD_RADIO_RESUME) == fault);
        assert(request(b, CMD_SET_CONFIG, settings) == fault && request(b, 0xa0, enter) == fault);
        assert(request(b, 0xa3, cookie) == denied);
        assert(request(b, 0xa3, {0,0,0,0}) == idle); // explicit full recovery; no active lease
        assert(status(id).txReady && !chip->boost && !chip->gfsk);
        checkLoRa();
    }
    assert(request(b, 0xa0, enter) == active);
    const auto prevCrc = status(id).rxDiagnostics.gfskCrc;
    chip->failures["rx"] = {-1}; b->output.clear(); inject(beacon, 0x42);
    assert(status(id).rxDiagnostics.crcHistory.newest(0).sequence == prevCrc+1);
    assert(status(id).rxDiagnostics.crcHistory.newest(0).fromEntry);
    assert(!chip->gfsk && status(id).txReady && b->output.empty());
    checkLoRa();
    std::cout << "PASS partial entry, failed restore, explicit retry and RX rearm failures" << std::endl;
    assert(request(b, 0xa0, enter) == active);
    assert(request(b, 0xa2, {0x34,0x12,0x56,0x78,0,0}) == bad);
    assert(request(b, 0xa2, {9,8,7,6,0x10,0x27}) == denied);
    assert(request(b, 0xa3, {0,0,0,0}) == denied);
    assert(request(b, 0xa1, {1}) == bad);
    b->output.clear();
    const auto reads = chip->readCount;
    const auto previousErrors = status(id).rxDiagnostics.gfskCrc;
    chip->irqStatus = 0;
    inject(beacon, 0x42);
    chip->irqStatus = 0xd4;
    inject(beacon, 0x8042);
    assert(status(id).rxDiagnostics.gfskCrc == previousErrors && chip->readCount == reads);
    chip->irqStatus = 0;
    inject(beacon);
    assert(chip->readCount == reads && b->output.empty());
    chip->irqStatus = 0xd4; pump();
    assert(b->output == event(beacon));
    b->output.clear();
    for (const char* step : {"bufferStatus", "packetStatus", "fifo"}) {
        chip->failures[step] = {-1};
        inject(beacon);
    }
    chip->packetStatus = 0x12; inject(beacon); chip->packetStatus = 2;
    inject({});
    assert(b->output.empty() && chip->gfsk);
    assert(request(b, 0xa1) == frame(0xa4, {1,1,3,1,0x10,0x27,5,0}));
    b->output.clear(); b->capacity = 0;
    for (size_t i = 0; i < TCPServer::OUTPUT_QUEUE_FRAMES + 4; ++i) inject(beacon);
    assert(b->output.empty() && b->open);
    if (id) assert(request(a, CMD_PING) == frame(CMD_PONG));
    b->open = false;
    auto next = connectClient(RadioLayout::port(id,6200));
    assert(next->output == frame(CMD_AUTH_OK)); // no bytes from old owner
    assert(!chip->gfsk && status(id).txReady);
    assert(request(next, 0xa1) == frame(0xa4, {1,0,0,1,0,0,9,0}));
    b = next; checkLoRa();
    // A quiet GDFU lease (e.g. 20 s passive listen inside a 30 s borrow) must
    // never be displaced by another LAN client while the owner remains open.
    {
        const Bytes longEnter{1, 3, 0x30, 0x75, 0x34, 0x12, 0x56, 0x78};
        assert(request(b, 0xa0, longEnter) == frame(0xa4, {1, 1, 3, 1, 0x30, 0x75, 0, 0}));
        auto contender = connectRadio(RadioLayout::port(id, 6200), IPAddress(192, 168, 1, 3));
        const auto contenderAuth = frame(CMD_AUTH, {'s', 'e', 'c', 'r', 'e', 't'});
        contender->input.insert(contender->input.end(), contenderAuth.begin(), contenderAuth.end());
        clockMs += 20000;
        pump();
        assert(b->open && chip->gfsk && contender->reads == 0 && contender->output.empty());
        b->output.clear();
        inject(beacon);
        assert(b->output == event(beacon) && contender->output.empty());
        // Only an actual TCP disconnect releases the lease and admits contender.
        b->open = false;
        pump();
        assert(!chip->gfsk && status(id).txReady && contender->output == frame(CMD_AUTH_OK));
        assert(request(contender, 0xa1) == idle);
        b = contender;
        checkLoRa();
    }
    assert(chip->txStarts == 0 && primary->txStarts == 0);
#if OPENHOP_GFSK_TX
    const Bytes txActive=frame(0xa4,{1,1,3,3,0x10,0x27,0,0});
    const Bytes send{0x34,0x12,0x56,0x78,1,0,0x9a,0xbc};
    auto done = [&](uint16_t tag, uint8_t code, uint32_t us) {
        return frame(0xa7,{0x34,0x12,0x56,0x78,uint8_t(tag),uint8_t(tag>>8),code,
                           uint8_t(us),uint8_t(us>>8),uint8_t(us>>16),uint8_t(us>>24)});
    };
    assert(request(b,0xa0,enter)==active);
    assert(request(b,0xa6,send)==denied && chip->txStarts==0);
    assert(request(b,0xa3,cookie)==idle);
    assert(!chip->standbyXOSC);
    chip->failures["oscillator"]={-1};
    assert(request(b,0xa0,duplex)==frame(CMD_ERROR,{ERR_RADIO_INIT}));
    assert(!chip->standbyXOSC && !chip->gfsk && status(id).txReady);
    assert(request(b,0xa0,duplex)==txActive && chip->standbyXOSC);
    assert(request(nullptr,0xa6,send)==denied);
    auto wrong=send;wrong[0]++;
    assert(request(b,0xa6,wrong)==denied);
    assert(request(b,0xa6,Bytes(send.begin(),send.begin()+6))==bad);
    assert(request(b,0xa6,Bytes(262,0))==bad);
    auto zero=send;zero[4]=0;assert(request(b,0xa6,zero)==bad);
    assert(expectMode("GFSK", "Listening").duplex);
    assert(!chip->txStarts && request(b,0xa6,send).empty());
    assert(expectMode("GFSK", "Transmitting").sessionTx == 0);
    assert(chip->txStarts==1 && chip->transmitted==Bytes({0x9a,0xbc}) && chip->power==-9);
    if (id) {
        // A secondary GFSK launch must have the same short turnaround guard
        // as RF1. IRQ service for the other owner must still run during TX.
        a->output.clear(); Serial.tx.clear();
        const auto prior = status(0).status.rx_count;
        primary->receive({0x99});
        const auto ping = frame(CMD_PING);
        a->input.insert(a->input.end(), ping.begin(), ping.end());
        pump();
        assert(status(0).status.rx_count == prior + 1 && !primary->gfsk);
        assert(a->input.size() == ping.size()); // no slow host work before rearm
        assert(!primary->txStarts && b->output.empty());
    }
    chip->dioOverride=0;chip->edge(1);pump();assert(b->output.empty());
    chip->dioOverride=-1;chip->irqStatus=0; pump();assert(b->output.empty());
    chip->irqStatus=0xd4;chip->irqDataOverride=0x8001;pump();assert(b->output.empty());
    chip->irqDataOverride=-1;chip->irq=3;pump();assert(b->output.empty());
    chip->edge(1);clockMs++;pump();
    assert(b->output==done(1,0,1000) && chip->gfsk && chip->dioMask==0x242);
    if (id) {
        Bytes expected = frame(CMD_RX_PACKET, {0xc3,0xff,45,0,0xc3,0xff,0x99});
        assert(Serial.tx == expected);
        const auto pong = frame(CMD_PONG);
        expected.insert(expected.end(), pong.begin(), pong.end());
        assert(a->output == expected && a->input.empty());
    }
    const auto fast = status(id).rxDiagnostics.tx.last;
    assert(fast.dio1 && fast.status == 0 && fast.rearmed && !strcmp(fast.reason, "tx_done"));
    assert(expectMode("GFSK", "Listening").sessionTx == 1);
    b->output.clear();chip->receive({0x4a});pump();
    assert(b->output==frame(0xa5,{0x34,0x12,0x56,0x78,123,1,0x4a}));
    assert(request(b,0xa6,send)==bad); // same tag cannot be replayed
    auto nextTx=send;nextTx[4]=2;assert(request(b,0xa6,nextTx)==busy);
    clockMs+=101;nextTx.resize(261,0x55);assert(request(b,0xa6,nextTx).empty() && chip->transmitted.size()==255);
    chip->edge(0x201);clockMs+=51;pump();
    assert(b->output==done(2,ERR_TX_TIMEOUT,UINT32_MAX));
    clockMs+=101;nextTx[4]=3;assert(request(b,0xa6,nextTx).empty());
    b->open=false;chip->edge(1);pump();assert(!chip->gfsk && !chip->standbyXOSC && b->output.empty());
    b=connectClient(RadioLayout::port(id,6200));assert(request(b,0xa6,nextTx)==denied);
    assert(request(b,0xa0,duplex)==txActive);clockMs+=9950;
    assert(request(b,0xa6,send)==busy);clockMs+=50;pump();assert(!chip->gfsk);
    assert(request(b,0xa0,duplex)==txActive);chip->failures["rx"]={-1};
    assert(request(b,0xa6,send).empty());chip->edge(1);pump();
    assert(!chip->gfsk && b->output==done(1,ERR_RADIO_FAULT,UINT32_MAX));
    assert(status(id).txReady && request(b,0x11)==frame(0x12,settings));checkLoRa();
    // A late read in standby, a damaged response, or a failed staging step
    // cannot appear as an acknowledged switch to RX.
    for (const char* step : {"stage", "gfskTx", "badMode"}) {
        clockMs+=101; assert(request(b,0xa0,duplex)==txActive);
        if (std::string(step)=="badMode") {
            chip->modeStatus=0x24;
            assert(request(b,0xa6,send).empty());chip->edge(1);pump();
            chip->modeStatus=0xd4;
        } else {
            chip->failures[step]={-1}; request(b,0xa6,send);
        }
        assert(b->output==done(1,ERR_RADIO_FAULT,UINT32_MAX) && !chip->gfsk && status(id).txReady);
        const auto fault = status(id).rxDiagnostics.tx.last;
        assert(fault.status == ERR_RADIO_FAULT && !fault.rearmed);
        if (!strcmp(step, "badMode")) assert(fault.rearmAttempted && !strcmp(fault.reason, "tx_done"));
        else assert(!fault.rearmAttempted && !strcmp(fault.reason,
                    !strcmp(step, "stage") ? "stage_fault" : "launch_fault"));
    }
    clockMs+=101; assert(request(b,0xa0,duplex)==txActive);
    chip->irqStatus=0; const auto priorTx=chip->txStarts;
    assert(request(b,0xa6,send)==done(1,ERR_CHANNEL_BUSY,UINT32_MAX) && chip->txStarts==priorTx);
    chip->irqStatus=0xd4;nextTx.resize(7);assert(request(b,0xa6,nextTx).empty());
    clockMs+=10001;chip->edge(1);pump();assert(!chip->gfsk && !chip->standbyXOSC && b->output.empty());checkLoRa();
    std::cout << "PASS gated GFSK TX, edge validation, retry identity, restore, timeout and rearm" << std::endl;
    // No callback and DIO1 never rises, but the SX1262 completed the TX.
    // Exercise both owners through the real dispatcher and framed replies.
    for (bool usb : {true, false}) {
        if (usb && id != 0) continue; // USB is exercised on the primary below.
        auto route = usb ? Socket{} : b;
        auto& out = usb ? Serial.tx : b->output;
        auto& other = usb ? b->output : Serial.tx;
        clockMs += 101;
        assert(request(route, 0xa0, duplex) == txActive);
        const auto count = status(id).rxDiagnostics.gfskTx;
        const auto launches = chip->txStarts;
        chip->dioOverride = 0;
        other.clear();
        assert(request(route, 0xa6, send).empty());
        assert(chip->txStarts == launches + 1);
        chip->irq = RADIOLIB_SX126X_IRQ_TX_DONE; // no ISR timestamp
        ++clockMs;
        pump();
        assert(out == done(1, 0, UINT32_MAX));
        assert(chip->gfsk && chip->dioMask == 0x242 && other.empty());
        const auto snapshot = status(id).rxDiagnostics;
        assert(snapshot.gfskTx == count + 1);
        assert(!snapshot.tx.last.dio1 && !snapshot.tx.last.edgeDelta && snapshot.tx.last.rearmed);
        out.clear();
        pump();
        assert(out.empty() && other.empty());
        assert(request(route, 0xa6, send) == bad && chip->txStarts == launches + 1);
        chip->dioOverride = -1;
        assert(request(route, 0xa3, cookie) == idle);
        checkLoRa();
    }
    // A contradictory re-read cannot produce a terminal outcome, even when
    // the second word alone would be a legal hardware timeout.
    clockMs += 101;
    assert(request(b, 0xa0, duplex) == txActive);
    chip->dioOverride = 0;
    assert(request(b, 0xa6, send).empty());
    int samples = 0;
    chip->beforeIrqRead = [&] { chip->irq = ++samples == 1 ? 1 : 0x200; };
    ++clockMs; pump();
    chip->beforeIrqRead = nullptr;
    assert(samples == 2 && b->output.empty() && chip->irq == 0x200);
    assert(status(id).rxDiagnostics.tx.unstableReads == 1);
    ++clockMs; pump();
    assert(b->output == done(1, ERR_TX_TIMEOUT, UINT32_MAX));
    chip->dioOverride = -1;
    assert(request(b, 0xa3, cookie) == idle);

    // A stale latch after RadioLib's stage/IRQ clear must never qualify a
    // new transmit. Inject between the idle admission check and SetTx.
    clockMs += 101;
    assert(request(b, 0xa0, duplex) == txActive);
    const auto starts = chip->txStarts;
    chip->dioOverride = 0;
    chip->beforeIrqRead = [&] { if (chip->dioMask == 1) chip->irq = 1; };
    auto stale = request(b, 0xa6, send);
    chip->beforeIrqRead = nullptr;
    chip->dioOverride = -1;
    assert(stale == done(1, ERR_RADIO_FAULT, UINT32_MAX) && chip->txStarts == starts);
    const auto refused = status(id).rxDiagnostics.tx.last;
    assert(!strcmp(refused.reason, "prelaunch_fault") && refused.flags == 1 && !refused.rearmAttempted);
    assert(!chip->gfsk && status(id).txReady);
    checkLoRa();
    std::cout << "PASS low-DIO TX_DONE, single launch, owner and RX rearm" << std::endl;
    // Same command and tagged result across both transports. Keep a low
    // pin with/without a callback, a hardware timeout, a missing terminal,
    // failed reads and a real RX rearm fault distinguishable after handback.
    for (bool usb : {true, false}) {
        if (usb && id != 0) continue; // USB is exercised on the primary below.
        auto route = usb ? Socket{} : b;
        auto& out = usb ? Serial.tx : b->output;
        auto& other = usb ? b->output : Serial.tx;
        struct Case { uint16_t flags; uint32_t ms; int spi; bool failArm; uint8_t code; const char* reason; };
        const Case cases[] = {
            {1, 1, 0, false, 0, "low_dio_done"},
            {1, 50, 0, false, 0, "low_dio_done"},
            {0x200, 40, 0, false, ERR_TX_TIMEOUT, "chip_timeout"},
            {0, 50, 0, false, ERR_TX_TIMEOUT, "deadline"},
            {0x201, 50, 0, false, ERR_TX_TIMEOUT, "unexpected_irq"},
            {0x8001, 50, 0, false, ERR_TX_TIMEOUT, "invalid_irq"},
            {1, 50, -705, false, ERR_TX_TIMEOUT, "invalid_irq"},
            {1, 1, 0, true, ERR_RADIO_FAULT, "low_dio_done"},
        };
        for (const auto& c : cases) {
            clockMs += 101;
            assert(request(route, 0xa0, duplex) == txActive);
            const auto initial = status(id).rxDiagnostics;
            const auto launches = chip->txStarts;
            chip->dioOverride = 0;
            other.clear();
            assert(request(route, 0xa6, send).empty());
            const auto reads = chip->irqReads;
            chip->edge(c.flags); // callback does not confer success or timing
            for (int i=0; i<30; ++i) loop();
            assert(chip->irqReads == reads && out.empty());
            if (c.spi) chip->failures["irq"] = {c.spi};
            if (c.failArm) chip->failures["rx"] = {-1};
            clockMs += c.ms;
            pump();
            assert(out == done(1, c.code, UINT32_MAX) && other.empty());
            assert(chip->txStarts == launches + 1);
            const auto after = status(id).rxDiagnostics;
            const auto& tx = after.tx;
            const auto& last = tx.last;
            const bool confirmed = c.flags == 1 && !c.spi;
            assert(after.gfskTx == initial.gfskTx + confirmed);
            assert(tx.lowDioDone == initial.tx.lowDioDone + confirmed);
            assert(tx.chipTimeouts == initial.tx.chipTimeouts + (c.flags == 0x200));
            assert(tx.deadlines == initial.tx.deadlines + (!confirmed && c.flags != 0x200));
            assert(tx.radioFaults == initial.tx.radioFaults + c.failArm);
            assert(last.tag == 1 && last.status == c.code && !strcmp(last.reason, c.reason));
            assert(!last.dio1 && last.edgeDelta == 1 && last.elapsedMs == c.ms);
            assert(last.sampled && last.valid == (!c.spi && c.flags != 0x8001));
            assert(last.flags == c.flags && last.spiResult == c.spi);
            assert(last.rearmAttempted && last.rearmed == !c.failArm);
            chip->dioOverride = -1;
            if (!c.failArm) assert(request(route, 0xa3, cookie) == idle);
            assert(!chip->gfsk && status(id).txReady);
            checkLoRa();
            assert(status(id).rxDiagnostics.tx.last.atMs == last.atMs);
        }
        std::cout << "PASS " << (usb ? "USB" : "TCP")
                  << " low-DIO TX: local done, deadline, chip timeout, bad IRQ/SPI, rearm fault" << std::endl;
    }
    // The microsecond rate limit wraps independently of the millisecond
    // watchdog. An invalid second transfer cannot certify a first TX_DONE.
    clockMs = UINT32_MAX - 49;
    assert(request(b, 0xa0, duplex) == txActive);
    chip->dioOverride = 0;
    assert(request(b, 0xa6, send).empty());
    const auto polls = chip->irqReads;
    const auto invalid = status(id).rxDiagnostics.tx.invalidReads;
    chip->irq = 1;
    chip->failures["irq"] = {0, -707};
    clockSubUs = 199; pump();
    assert(chip->irqReads == polls && b->output.empty());
    clockSubUs = 200; pump();
    assert(chip->irqReads == polls + 2 && b->output.empty());
    assert(status(id).rxDiagnostics.tx.invalidReads == invalid + 1);
    chip->irq = 0;
    clockMs += 49; clockSubUs = 990; pump();
    assert(b->output.empty() && chip->irqReads == polls + 3);
    // Ten us later the deadline forces a final poll, despite the 200 us cap.
    ++clockMs; clockSubUs = 0;
    chip->irq = 1; pump();
    assert(b->output == done(1, 0, UINT32_MAX));
    assert(status(id).rxDiagnostics.tx.last.elapsedMs == 50);
    chip->dioOverride = -1;
    assert(request(b, 0xa3, cookie) == idle);
    checkLoRa();
    std::cout << "PASS checked second read, 200 us spacing, timer wrap and final IRQ poll" << std::endl;
    if (id) {
        assert(request(a, CMD_SET_CONFIG, settings)==frame(CMD_CONFIG_RESP,settings));
        for (auto route : {a, Socket{}}) {
            clockMs += 101;
            auto& output = route ? a->output : Serial.tx;
            auto& other = route ? Serial.tx : a->output;
            assert(request(route,0xa0,duplex)==txActive);
            const auto peerTx = chip->txStarts;
            assert(request(b,0xa6,send)==denied && !chip->gfsk);
            b->output.clear();other.clear();
            const auto launches = primary->txStarts;
            assert(request(route,0xa6,send).empty());
            primary->irq=1;primary->dioOverride=0;++clockMs;pump();
            assert(output==done(1,0,UINT32_MAX) && other.empty() && b->output.empty());
            assert(chip->txStarts==peerTx && primary->txStarts==launches+1);
            primary->dioOverride=-1;
            assert(request(route,0xa3,cookie)==idle && !primary->gfsk && status(0).txReady);
            checkLoRa();
        }
        std::cout << "PASS Duo RF1 USB/TCP and RF2 TCP isolation, IRQ progress, handback" << std::endl;
    }
#endif

#if defined(BOARD_ETHERMESH_1W)
    assert(chip->mod->nss == 20 && chip->mod->dio == 33 && chip->mod->rst == 26 && chip->mod->busy == 32);
    for (size_t i = bootWrites; i < gpioWrites.size(); ++i) assert(gpioWrites[i].first != 27);
    assert(gpio.at(27) == HIGH);
    std::cout << "PASS EtherMesh-1W token enforcement and RF_EN retained through PHY changes" << std::endl;
#endif
    std::cout << "PASS malformed controls, SPI/IRQ rejection and congested generation loss" << std::endl;
#else
    assert((caps[4] & 0x10) == 0);
    assert(request(a, 0xa0) == frame(CMD_ERROR, {ERR_INVALID_CMD}));
#endif
    std::cout << "PASS capability, routing and admission" << std::endl;
}
