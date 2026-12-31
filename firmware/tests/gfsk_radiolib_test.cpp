// Host control-flow and MOSI proof, not RF qualification. Model only the HAL.
#include "radio_runtime.h"
#include <cassert>
#include <iostream>
#include "chip.inc"
#if OPENHOP_GFSK_TX
#include "webui_shared.h"
#endif

using Bytes = std::vector<uint8_t>;
struct Recorder : RadioLibHal {
    Recorder(): RadioLibHal(0, 1, 0, 1, 1, 2) {}
    uint32_t us = 0;
    int rxGate = -1;
    uint8_t ramp = 0xff;
    uint8_t type = 1, irq = 0, irqStatus = 0x24;
    bool gfskListening = false, holdDioLow = false;
    void (*edge)() = nullptr;
    std::map<unsigned, uint8_t> reg;
    std::vector<Bytes> trace;
    void pinMode(uint32_t, uint32_t) override {}
    void digitalWrite(uint32_t pin, uint32_t level) override {
        if (BOARD.rf_switch.rx_pin >= 0 && pin == uint32_t(BOARD.rf_switch.rx_pin)) rxGate = level;
        if (pin == uint32_t(BOARD.pin_lora_rst) && !level) { reg.clear(); type = 1; irq = 0; }
    }
    uint32_t digitalRead(uint32_t pin) override { return pin == uint32_t(BOARD.pin_lora_dio1) && !holdDioLow && irq; }
    void attachInterrupt(uint32_t, void (*cb)(), uint32_t) override { edge = cb; }
    void detachInterrupt(uint32_t) override { edge = nullptr; }
    void delay(RadioLibTime_t ms) override { us += ms * 1000; }
    void delayMicroseconds(RadioLibTime_t n) override { us += n; }
    RadioLibTime_t millis() override { return us / 1000; }
    RadioLibTime_t micros() override { return us++; }
    void yield() override { ++us; }
    long pulseIn(uint32_t, uint32_t, RadioLibTime_t) override { return 0; }
    void spiBegin() override {}
    void spiEnd() override {}
    void spiBeginTransaction() override {}
    void spiEndTransaction() override {}
    void spiTransfer(uint8_t* out, size_t n, uint8_t* in) override {
#if defined(BOARD_WIO_TRACKER_L1_PRO_1W)
        // Inspect every command, including intermediate begin/FSK/restore writes.
        if (out[0] == 0x95) assert(n == 5 && out[1] == 4 && out[2] == 7 && out[3] == 0 && out[4] == 1);
        if (out[0] == 0x8e) assert(n == 3 && int8_t(out[1]) >= -9 && int8_t(out[1]) <= 12);
#endif
        trace.emplace_back(out, out+n);
        memset(in, 0, n);
        if (n > 1) in[1] = 0x24;
        const unsigned addr = n > 2 ? (unsigned(out[1]) << 8) | out[2] : 0;
        switch (out[0]) {
#if OPENHOP_GFSK_TX
        case 0x8e: ramp=out[2]; break;
        case 0x83:
            assert(type==0 && n==4 && !gfskListening);
            if (BOARD.rf_switch.rx_pin >= 0) assert(rxGate == 0);
            if (BOARD.pa_ramp_time_us == 1700) assert(ramp == RADIOLIB_SX126X_PA_RAMP_1700U);
            break;
#else
        case 0x83: assert(false && "SetTx in RX bench"); break;
#endif
        case 0xc0: if (n>1 && gfskListening) in[1]=0x54; if (n > 2) in[2] = 0x24; break;
        case 0x8a: type = out[1]; break;
        case 0x11: in[2] = type; break;
        case 0x0d: for (size_t i=3; i<n; ++i) reg[addr+i-3] = out[i]; break;
        case 0x1d:
            for (size_t i=4; i<n; ++i) in[i] = reg[addr+i-4];
            if (addr == 0x320 && n >= 10) memcpy(in+4, "SX1261", 6);
            break;
        case 0x82: gfskListening = type == 0; break;
        case 0x80: gfskListening = false; break;
        case 0x02: irq = 0; break;
        case 0x12: assert(n == 4); in[1] = irqStatus; in[3] = irq; break;
        case 0x13: assert(n == 4); in[2] = 2; in[3] = 37; break;
        // A completed GFSK packet is intact, but SetStandby aborts the next
        // continuous receive. Sampling afterwards can report 0x06, not 0x02.
        case 0x14: assert(n == 5); in[2] = gfskListening ? 2 : 6; in[3] = 119; in[4] = 150; break;
        case 0x1e: assert(n == 5 && out[1] == 37); in[3] = 0x55; in[4] = 0xaa; break;
        }
    }
    void expect(Bytes expected) const {
        for (auto i = trace.rbegin(); i != trace.rend(); ++i) {
            if (i->front() != expected.front()) continue;
            for (auto b : *i) printf("%02x ", int(b));
            puts(""); fflush(stdout);
            assert(*i == expected);
            return;
        }
        assert(false && "missing command");
    }
} recorder;

RadioHardware* RadioHardware::create(const RadioDescriptor& d) {
    const auto& h = *d.hardware;
    auto* module = new Module(&recorder, h.pin_lora_nss, h.pin_lora_dio1, h.pin_lora_rst, h.pin_lora_busy);
    return new RadioHardware(module, new OpenHopSX1262(module));
}
RadioHardware::~RadioHardware() { delete chip_; delete module_; }
static bool current(const ResponseRoute& r) { return !r.radio && r.generation == 8; }
static Bytes result;
static void reply(const ResponseRoute&, uint8_t cmd, const uint8_t* p, uint16_t len) {
    if (cmd==0xa7 && len==11 && p[6]==0) assert(recorder.gfskListening);
    result = {cmd};
    if (len) result.insert(result.end(), p, p+len);
}
int main() {
    RadioRuntime owner(0, RadioLayout::at(0), {current, current, reply, nullptr, nullptr});
#if defined(BOARD_WIO_TRACKER_L1_PRO) || defined(BOARD_WIO_TRACKER_L1_PRO_1W)
    assert(BOARD.pin_lora_nss == 46 && BOARD.pin_lora_rst == 39 && BOARD.pin_lora_busy == 42);
    assert(BOARD.pin_lora_dio1 == 7 && BOARD.pin_lora_sck == 30 && BOARD.pin_lora_miso == 3 && BOARD.pin_lora_mosi == 28);
    assert(!BOARD.has_network && BOARD.pin_user_button == 37 && BOARD.pin_gps_uart_rx == -1);
    assert(BOARD.rf_switch.dio2_as_rf_switch && BOARD.rf_switch.tx_pin == -1);
#if defined(BOARD_WIO_TRACKER_L1_PRO_1W)
    assert(BOARD.max_tx_power_dbm == 12 && BOARD.rf_switch.en_pin == 14 && BOARD.rf_switch.rx_pin == -1);
#else
    assert(BOARD.max_tx_power_dbm == 22 && BOARD.rf_switch.en_pin == -1 && BOARD.rf_switch.rx_pin == 40);
#endif
#endif
    assert(owner.begin());
#if defined(BOARD_WIO_TRACKER_L1_PRO_1W)
    recorder.expect({0x95,4,7,0,1});
    recorder.expect({0x8e,12,4});
#endif
    Bytes originalFrequency;
    for (const auto& transaction : recorder.trace)
        if (transaction[0] == 0x86) originalFrequency = transaction;
    assert(originalFrequency.size() == 5);
    const ResponseRoute ownerRoute{TransportSource::TCP,0,8};
    const uint8_t enter[] = {1,3,0x10,0x27,1,2,3,4};
    recorder.trace.clear();
    assert(owner.command(0xa0, enter, sizeof(enter), ownerRoute));
    assert(result == Bytes({0xa4,1,1,3,1,0x10,0x27,0,0}));
    recorder.expect({0x8a,0});
    recorder.expect({0x98,0xe1,0xe9}); // calibrate even on a 915 MHz LoRa boot
    recorder.expect({0x86,0x39,0x30,0,0});
    recorder.expect({0x8b,0,0x32,0,9,0x12,0,0x72,0xb0});
    recorder.expect({0x9d,1});
    auto checkRx = []() {
        recorder.expect({0x8c,0,32,5,16,0,1,255,2,1});
        recorder.expect({0x08,2,0x42,2,0x42,0,0,0,0});
        recorder.expect({0x82,255,255,255});
        auto& r = recorder.reg;
        assert(r[0x6c0]==0x13 && r[0x6c1]==0x37 && (r[0x6b8]&1) && r[0x6b9]==0);
        assert(r[0x6bc]==0x1d && r[0x6bd]==0x0f && r[0x6be]==0x10 && r[0x6bf]==0x21);
        assert(r[0x8ac]==0x96);
        if (BOARD.rf_switch.rx_pin >= 0) assert(recorder.rxGate == 1);
        if (BOARD.sx126x_register_patch) assert(r[0x8b5]&1);
        if (BOARD.sx126x_current_limit_ma) assert(r[0x8e7]==BOARD.sx126x_current_limit_ma/2.5f);
    };
    checkRx();
    recorder.trace.clear();
    recorder.irq = 2;
    assert(recorder.edge); recorder.edge(); owner.serviceIrq();
    assert(result == Bytes({0xa5,1,2,3,4,119,2,0x55,0xaa}));
    checkRx();
    recorder.trace.clear();
    assert(owner.command(0xa3, enter+4, 4, ownerRoute));
    assert(result == Bytes({0xa4,1,0,0,1,0,0,0,0}));
    recorder.expect({0x8a,1});
#if !defined(BOARD_ETHERMESH_DUO)
    assert(owner.config().freq_hz == 869618000);
    recorder.expect({0x98,0xd7,0xdb});
#else
    recorder.expect({0x98,0xe1,0xe9});
#endif
    recorder.expect(originalFrequency);
    recorder.expect({0x82,255,255,255});
    assert(recorder.edge && owner.ready() && !owner.txReady());
#if OPENHOP_GFSK_TX
    const RadioConfig cfg{910525000,62500,7,5,18,0x12,32};
    assert(owner.command(0x10,reinterpret_cast<const uint8_t*>(&cfg),sizeof(cfg),ownerRoute));
    assert(result.front()==0x12 && owner.txReady());
    for (uint8_t preset : {1, 2}) {
        clockMs += 101;
        const uint8_t lease[] = {1,preset,0x10,0x27,1,2,3,4,1};
        recorder.trace.clear();
        assert(owner.command(CMD_GFSK_ENTER, lease, sizeof(lease), ownerRoute));
        assert(result == Bytes({0xa4,1,1,preset,3,0x10,0x27,0,0}));
        const uint32_t hz = preset == 1 ? 433175000u : 864100000u;
        const uint32_t target = (uint64_t(hz) << 25) / 32000000u;
        uint32_t word = 0;
        for (const auto& t : recorder.trace) if (t[0] == 0x86 && t.size() == 5)
            word = uint32_t(t[1]) << 24 | uint32_t(t[2]) << 16 | uint32_t(t[3]) << 8 | t[4];
        // RadioLib accepts float MHz, so allow one float ULP at 864 MHz.
        assert(word + 64 >= target && word <= target + 64);
        recorder.expect(preset == 1 ? Bytes{0x98,0x6b,0x6f} : Bytes{0x98,0xd7,0xdb});
        const uint8_t packet[] = {1,2,3,4,1,0,0x55};
        result.clear();
        assert(owner.command(CMD_GFSK_TX, packet, sizeof(packet), ownerRoute));
        owner.serviceIrq();
        recorder.expect({0x83,0,10,0});
        recorder.irq=1; recorder.edge(); owner.serviceIrq();
        assert(result.front()==CMD_GFSK_TX_RESULT && result.at(7)==0 && recorder.gfskListening);
        assert(owner.command(CMD_GFSK_EXIT, enter+4, 4, ownerRoute));
        assert(owner.txReady() && owner.config().freq_hz == cfg.freq_hz);
    }
    clockMs += 101;
    const uint8_t dual[]={1,3,0x10,0x27,1,2,3,4,1};
    assert(owner.command(0xa0,dual,sizeof(dual),ownerRoute));
    assert(result==Bytes({0xa4,1,1,3,3,0x10,0x27,0,0}));
    recorder.expect({0x93,0x30}); // TX_DONE falls back to crystal, not RC
    recorder.expect({0x80,1});
    recorder.trace.clear();result.clear();
    const uint8_t tx[]={1,2,3,4,1,0,0xde,0xad,0x74};
    assert(owner.command(0xa6,tx,sizeof(tx),ownerRoute));
    assert(!strcmp(owner.rxDiagnostics().activity, "TX queued"));
    owner.serviceIrq();assert(result.empty());
    assert(!strcmp(owner.rxDiagnostics().activity, "Transmitting"));
    recorder.expect({0x8c,0,32,5,16,0,1,3,2,1});
    recorder.expect({0x0e,0,0xde,0xad,0x74});recorder.expect({0x83,0,10,0});
    recorder.irq=1;recorder.edge();owner.serviceIrq();
    assert(result==Bytes({0xa7,1,2,3,4,1,0,0,0,0,0,0}));checkRx();
    for (const auto& t : recorder.trace) if (t.front()==0x80) assert(t[1]==1);
    recorder.irq=2;recorder.edge();owner.serviceIrq();
    assert(result==Bytes({0xa5,1,2,3,4,119,2,0x55,0xaa}));
    // Real SPI command sequence: a low DIO1 requires two matching terminal
    // reads before clearing. Never manufacture an ISR turnaround timestamp.
    clockMs += 101;
    recorder.holdDioLow = true;
    const uint8_t tx2[]={1,2,3,4,2,0,0x55};
    result.clear(); recorder.trace.clear();
    assert(owner.command(0xa6,tx2,sizeof(tx2),ownerRoute));
    owner.serviceIrq();
    assert(result.empty() && recorder.trace.back().front()==0x83);
    const auto launched = recorder.trace.size();
    for (unsigned i=0; i<100; ++i) owner.serviceIrq();
    assert(recorder.trace.size()==launched);
    ++clockMs;
    recorder.irq=1;
    recorder.irqStatus=0x00; // invalid status even with a good-looking word
    owner.serviceIrq();
    assert(result.empty() && recorder.trace.size()==launched+1 && recorder.irq==1);
    recorder.irqStatus=0x34;
    ++clockMs;
    owner.serviceIrq();
    assert(result==Bytes({0xa7,1,2,3,4,2,0,0,255,255,255,255}));
    assert(recorder.trace.at(launched+1).front()==0x12 && recorder.trace.at(launched+2).front()==0x12);
    unsigned launches=0, clears=0, arms=0;
    for (size_t i=0; i<recorder.trace.size(); ++i) {
        const auto cmd=recorder.trace[i][0];
        if (cmd==0x83) ++launches;
        if (i>=launched && cmd==0x02) { assert(i>launched+2); ++clears; }
        if (i>=launched && cmd==0x82) ++arms;
    }
    assert(launches==1 && arms==1 && clears && recorder.gfskListening);
    const auto transfers = recorder.trace.size();
    WebUiShared::Model model;
    model.capabilities.radio=true;
    model.radios.resize(1);
    model.radios[0].rxDiagnostics=owner.rxDiagnostics();
    const auto json=WebUiShared::renderRadiosJson(model);
    assert(recorder.trace.size()==transfers);
    std::cout << "TX_SNAPSHOT " << json << std::endl;
    assert(WebUiShared::renderStatsPage(model).find("Low-DIO TX: 1")!=std::string::npos);
    // The expanded diagnostics plus the sidebar and a full DHCP route table
    // must fit without doubling the response string on a busy 1W modem.
    model.capabilities.writableManagement = model.capabilities.ethernet = true;
    model.capabilities.updateAvailable = model.capabilities.httpFirmwareUpload = true;
    model.board = BOARD.name;
    model.firmware = std::string("v1.6.0-") + BOARD.fw_suffix;
    model.hostname.assign(63, 'x');
    model.radio.available = true;
    model.network.dhcpRoutes.assign(8, "192.0.2.128/25 via 192.0.2.1");
    model.network.dhcpRoutes.push_back("0.0.0.0/0 via 192.0.2.1");
    auto& historyForPage = model.radios.front().rxDiagnostics.crcHistory;
    for (unsigned i = 0; i < historyForPage.capacity; ++i)
        historyForPage.record({"gfsk_poll", 18570000U+i, 0, 0, 0, 66, true, false}, 3, 1000+i, i);
    const auto page = WebUiShared::renderStatsPage(model);
    assert(page.find("0.0.0.0/0 via 192.0.2.1") != std::string::npos);
    assert(page.capacity() <= 16384);
    assert(recorder.trace.size()==transfers);
    recorder.holdDioLow = false;
    recorder.irqStatus=0x24;
    recorder.irq=2;recorder.edge();owner.serviceIrq();
    assert(result==Bytes({0xa5,1,2,3,4,119,2,0x55,0xaa}));
    assert(owner.command(0xa3,enter+4,4,ownerRoute));assert(owner.txReady());
    recorder.expect({0x93,0x20}); // LoRa restores the original oscillator policy
    std::cout << "PASS SPI TX length/FIFO, finite timeout, rearm before host and response RX\n";
#endif
    // Real driver transfer order, modeled DIO1 stuck low across both PHYs.
    recorder.holdDioLow = true;
    auto runPoll = [&] {
        clockMs += 21;
        owner.serviceIrq();
        const size_t probes = recorder.trace.size();
        for (int i=0; i<50; ++i) owner.serviceIrq();
        assert(recorder.trace.size() == probes); // no hot reread loop
        clockMs += 2;
        owner.serviceIrq();
    };
    const auto rxBefore = owner.status().rx_count;
    recorder.irq = 0x16;
    result.clear();
    assert(owner.command(CMD_GFSK_ENTER, enter, sizeof(enter), ownerRoute));
    assert(result == Bytes({CMD_ERROR, ERR_CHANNEL_BUSY}));
    recorder.trace.clear();
    runPoll();
    assert(owner.status().rx_count == rxBefore+1 && recorder.irq==0 && owner.ready());
    assert(owner.rxDiagnostics().loraRecovered==1);
    bool fifo = false;
    for (const auto& cmd: recorder.trace) {
        if (cmd[0]==0x1e) { assert(cmd[1]==37 && !fifo); fifo=true; }
        if (cmd[0]==0x80 || cmd[0]==0x02 || cmd[0]==0x82) assert(fifo);
    }
    assert(fifo);
    assert(owner.command(CMD_GFSK_ENTER, enter, sizeof(enter), ownerRoute));
    assert(result.front()==CMD_GFSK_STATUS_RESP && recorder.gfskListening);
    recorder.irq=2;result.clear();
    runPoll();
    assert(result==Bytes({0xa5,1,2,3,4,119,2,0x55,0xaa}));
    assert(owner.rxDiagnostics().gfskRecovered==1);
    checkRx();
    assert(owner.command(CMD_GFSK_EXIT, enter+4, 4, ownerRoute));
    assert(owner.ready() && !recorder.gfskListening && recorder.edge);
    std::cout << "PASS RadioLib low-DIO1, bounded polling, FIFO before clear, rearm and restore\n";
    // CRC evidence must be the checked terminal sample, not a later GET or
    // an extra packet-status/FIFO read. Exercise high/low DIO and ring wrap.
    const auto delivered = owner.rxDiagnostics().gfskDelivered;
    clockMs = UINT32_MAX - 35U;
    assert(owner.command(CMD_GFSK_ENTER, enter, sizeof(enter), ownerRoute));
    for (unsigned i=0; i<12; ++i) {
        recorder.holdDioLow = (i & 2) != 0;
        recorder.irq = (i & 1) ? 0x40 : 0x42;
        const auto raw = recorder.irq;
        recorder.trace.clear(); result.clear();
        for (unsigned j=0; j<=i; ++j) recorder.edge();
        clockMs+=12;owner.serviceIrq();
        if (recorder.holdDioLow) { clockMs+=2; owner.serviceIrq(); }
        const auto d = owner.rxDiagnostics();
        const auto& ev = d.crcHistory.newest(0);
        assert(d.gfskCrc==i+1 && d.gfskDrops==i+1 && d.sessionDrops==i+1 && !d.sessionTx);
        assert(ev.atMs==clockMs && ev.sequence==i+1 && ev.profile==3 && ev.flags==raw);
        assert(ev.valid && !ev.spiResult && ev.dio1!=recorder.holdDioLow && ev.fromEntry==(i==0));
        assert(ev.edgeDelta==i+1+(i>0 ? 1U:0U)); // previous clean packet also notified
        unsigned reads=0, arms=0;
        for(const auto& cmd:recorder.trace) {
            assert(cmd[0]!=0x14 && cmd[0]!=0x13 && cmd[0]!=0x1e && cmd[0]!=0x83);
            reads+=cmd[0]==0x12; arms+=cmd[0]==0x82;
        }
        assert(arms==1 && reads==(recorder.holdDioLow ? 2U:1U));
        assert(result.empty() && recorder.gfskListening);
        recorder.irq=2; recorder.edge(); clockMs+=11; owner.serviceIrq();
        if(recorder.holdDioLow) {clockMs+=2;owner.serviceIrq();}
        assert(result==Bytes({0xa5,1,2,3,4,119,2,0x55,0xaa}));
    }
    recorder.holdDioLow=false;
    for(unsigned i=0;i<1000;++i){recorder.edge();++clockMs;owner.serviceIrq();}
    assert(owner.command(CMD_GFSK_EXIT, enter+4, 4, ownerRoute));
    const auto history=owner.rxDiagnostics();
    assert(history.gfskCrc==12 && history.gfskDrops==12 && history.gfskDelivered==delivered+12);
    assert(history.crcHistory.count==8 && !history.gfsk);
    for(unsigned i=0;i<8;++i) assert(history.crcHistory.newest(i).sequence==12-i);
    GfskCrcHistory wrap{};
    wrap.begin(UINT32_MAX-3);
    wrap.record({"gfsk_poll",12,0,0,0,0x40,true,false},3,0,4);
    assert(wrap.newest(0).sequence==0 && wrap.newest(0).edgeDelta==8);
    std::cout << "PASS CRC ring: 0x40/42, DIO high/low, exact reads, no FIFO, wrap, handback, 1000 empty edges\n";
    std::cout << "PASS RadioLib GFSK SPI setup, packet read, rearm and LoRa reinitialization\n";
}
