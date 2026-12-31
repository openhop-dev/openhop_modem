#include "protocol.h"
#if OPENHOP_GFSK_RX
#include "radio_runtime.h"
#include "pa_ramp.h"

namespace {
constexpr uint8_t version = 1;
uint16_t read16(const uint8_t* p) { return p[0] | (uint16_t(p[1]) << 8); }
uint32_t read32(const uint8_t* p) { return read16(p) | (uint32_t(read16(p + 2)) << 16); }
bool validTtl(uint16_t ms) { return ms >= 1000 && ms <= 30000; }
}

bool RadioRuntime::enterGfsk(const ResponseRoute& route, uint32_t cookie, uint16_t ttl, uint8_t preset) {
    // The LoRa config, host authorization, CAD and standby remain in
    // place. Lock their writers BEFORE the first fallible hardware change.
    gfsk_.savedBoost = rxBoost_.enabled; // retain across recovery retries
#if OPENHOP_GFSK_TX
    gfskTx_.savedXosc = chip().standbyXOSC;
#endif
    resetRxPoll();
    gfsk_.mode = Mode::GfskRx;
    gfsk_.route = route;
    gfsk_.preset = preset;
    gfsk_.cookie = cookie;
    gfsk_.ttl = ttl;
    gfsk_.drops = 0;
    ready_ = txReady_ = configApplied_ = false;
    const auto& h = *descriptor_.hardware;
    frontEnd_->prepareStandby();
    chip().clearDio1Action();
    irqPending_ = false;
    if (chip().standby() != RADIOLIB_ERR_NONE ||
        !chip().beginGfskRx(gfskFrequencyHz(preset), h.use_dio3_tcxo ? h.tcxo_voltage : 0.0f) ||
        !applyBoardOptions(true, true)) return false;
#if OPENHOP_GFSK_TX
    // Request minimum chip drive; external PA gain is board-dependent.
    const uint8_t ramp = h.pa_ramp_time_us == 1700 ? RADIOLIB_SX126X_PA_RAMP_1700U : 0;
    // Leaving the TCXO off in standby costs ~5.8 ms from TX_DONE to RX.
    // Keep it running for both the hardware fallback and the RX stage.
    if (gfskTx_.allowed && (applyOutputPowerAndRamp(chip(), -9, ramp) != RADIOLIB_ERR_NONE ||
                            chip().setStandbyXOSC(true) != RADIOLIB_ERR_NONE)) return false;
#endif
    bindIrq();
    frontEnd_->prepareReceive();
    rxDiag_.crcHistory.begin(irqCount_);
    if (!chip().armGfskRx()) return false;
    gfsk_.since = millis();
    gfsk_.rxBase = rxDiag_.gfskDelivered;
    gfsk_.txBase = rxDiag_.gfskTx;
    gfsk_.dropBase = rxDiag_.gfskDrops;
    ready_ = true;
    return current(route);
}

bool RadioRuntime::gfskLive() {
    if (gfsk_.mode != Mode::GfskRx) return false;
#if OPENHOP_GFSK_TX
    if (gfskTx_.air) return true; // finish the bounded physical TX before restoration
#endif
    if (current(gfsk_.route) && uint32_t(millis() - gfsk_.since) < gfsk_.ttl) return true;
    restoreLoRa();
    return false;
}

#if OPENHOP_GFSK_TX
// TX never runs in the parser callback. One accepted request uses the existing
// LoRa TX scratch buffer; the lease already excludes LoRa, CAD and RF setters.
void RadioRuntime::queueGfskTx(const uint8_t* p, uint16_t len, const ResponseRoute& r) {
    if (!p || len < 7 || len > MAX_LORA_PAYLOAD + 6) { error(ERR_INVALID_CONFIG, r); return; }
    if (!gfskTx_.allowed || gfsk_.mode != Mode::GfskRx || gfsk_.route.transport != r.transport ||
        gfsk_.route.generation != r.generation || read32(p) != gfsk_.cookie) {
        error(ERR_UNAUTHORIZED, r); return;
    }
    const uint16_t tag = read16(p+4);
    if (!tag || tag <= gfskTx_.tag) { error(ERR_INVALID_CONFIG, r); return; }
    const uint32_t now = millis();
    if (!ready_ || gfskTx_.air || gfskTx_.queued || replyPending_ || !hooks_.canReply || !hooks_.canReply(r) ||
        (gfskTx_.cooling && uint32_t(now - gfskTx_.startMs) < 100) ||
        uint32_t(now - gfsk_.since) >= uint32_t(gfsk_.ttl - 60)) {
        error(ERR_RADIO_BUSY, r); return;
    }
    txLength_ = len-6;
    memcpy(txPayload_, p+6, txLength_);
    gfskTx_.tag = tag;
    gfskTx_.queued = true;
}

void RadioRuntime::finishGfskTx(uint8_t status, const char* reason, uint32_t us) {
    // Record the local outcome even if the original route expired during TX.
    auto& tx = rxDiag_.tx;
    tx.last.reason = reason;
    tx.last.status = status;
    tx.last.tag = gfskTx_.tag;
    if (status == ERR_RADIO_FAULT) ++tx.radioFaults;
    gfskTx_.air = gfskTx_.queued = false;
    const auto route = gfsk_.route;
    uint8_t result[11]{};
    for (size_t i=0; i<4; ++i) {
        result[i] = uint8_t(gfsk_.cookie >> (8*i));
        result[7+i] = uint8_t(us >> (8*i));
    }
    result[4] = uint8_t(gfskTx_.tag);
    result[5] = uint8_t(gfskTx_.tag >> 8);
    result[6] = status;
    if (!gfskLive()) return; // expired/lost destination: restore, never redirect
    if (status == ERR_RADIO_FAULT) restoreLoRa();
    reply(CMD_GFSK_TX_RESULT, result, sizeof(result), route);
}

void RadioRuntime::serviceGfskTx() {
    auto& tx = rxDiag_.tx;
    auto& last = tx.last;
    auto readIrq = [&]() {
        const auto sample = chip().readIrqChecked();
        if (!sample.valid) ++tx.invalidReads;
        return sample;
    };
    auto snapshot = [&](const OpenHopSX1262::IrqSample& sample, bool dio1) {
        last.atMs = millis();
        last.sampled = true;
        last.flags = sample.flags;
        last.spiResult = sample.spiResult;
        last.valid = sample.valid;
        last.dio1 = dio1;
    };
    if (gfskTx_.queued) {
        if (!gfskLive()) return;
        last = {};
        last.atMs = millis();
        if (uint32_t(last.atMs-gfsk_.since) >= uint32_t(gfsk_.ttl-60) || replyPending_ ||
            !hooks_.canReply(gfsk_.route)) { finishGfskTx(ERR_RADIO_BUSY, "queue_busy"); return; }
        const auto irq = readIrq();
        const bool busyPin = chip().dio1Asserted();
        if (!irq.valid || irq.flags || busyPin) {
            snapshot(irq, busyPin);
            finishGfskTx(ERR_CHANNEL_BUSY, "channel_busy"); return;
        }
        frontEnd_->prepareStandby();
        if (!chip().stageGfskTx(txPayload_, txLength_)) {
            finishGfskTx(ERR_RADIO_FAULT, "stage_fault"); return;
        }
        if (!gfskLive()) return;
        // Stage clears the old IRQs. Verify that baseline before arming the
        // low-pin poller: a persistent old TX_DONE must not qualify this tag.
        const auto staged = readIrq();
        const bool stagedPin = chip().dio1Asserted();
        if (!staged.valid || staged.flags || stagedPin ||
            uint32_t(millis()-gfsk_.since) >= uint32_t(gfsk_.ttl-50)) {
            snapshot(staged, stagedPin);
            finishGfskTx(ERR_RADIO_FAULT, "prelaunch_fault"); return;
        }
        irqPending_ = false;
        gfskTx_.edgeBase = irqCount_;
        gfskTx_.startMs = millis();
        gfskTx_.lastPollUs = micros();
        gfskTx_.queued = false;
        gfskTx_.cooling = gfskTx_.air = true;
        frontEnd_->prepareTransmit();
        if (!chip().launchGfskTx()) finishGfskTx(ERR_RADIO_FAULT, "launch_fault");
        return;
    }
    // Only while a GFSK TX is in flight. No SPI in the ISR or busy wait.
    // The hardware can latch TIMEOUT without routing it to DIO1. Always
    // take a final sample at the existing guard, even inside the poll gap.
    constexpr uint32_t pollUs = 200;
    const bool dio1 = chip().dio1Asserted();
    const bool deadline = uint32_t(millis() - gfskTx_.startMs) >= 50;
    if (!dio1) {
        const uint32_t nowUs = micros();
        if (!deadline && uint32_t(nowUs - gfskTx_.lastPollUs) < pollUs) return;
        gfskTx_.lastPollUs = nowUs;
    }
    auto irq = readIrq();
    // Only an exact TX terminal belongs here. A low pin also requires a
    // matching second transaction; never substitute a different terminal.
    constexpr auto done = RADIOLIB_SX126X_IRQ_TX_DONE;
    constexpr auto timeout = RADIOLIB_SX126X_IRQ_TIMEOUT;
    bool terminal = irq.valid && (irq.flags == done || irq.flags == timeout);
    bool unstable = false;
    if (terminal && !dio1) {
        const auto first = irq.flags;
        irq = readIrq();
        unstable = irq.valid && irq.flags != first;
        if (unstable) ++tx.unstableReads;
        terminal = irq.valid && !unstable;
    }
    if (!terminal && !deadline) return;
    const bool sent = terminal && irq.flags == done;
    snapshot(irq, dio1); // RX rearm clears the hardware latch
    last.elapsedMs = last.atMs - gfskTx_.startMs;
    last.edgeDelta = irqCount_ - gfskTx_.edgeBase;
    const uint32_t edge = edgeUs_;
    irqPending_ = false;
    if (sent) ++counters_.tx_count;
    lastTxMs_ = lastPacketMs_ = last.atMs;
    frontEnd_->prepareReceive();
    // RadioLib's RX stage enters standby, clears IRQs, reinstates 255-byte
    // variable packet mode and switches DIO1 back to the RX mask.
    const bool rearmed = chip().armGfskRx() && chip().confirmGfskRx();
    const uint32_t turnaround = (sent && dio1 && last.edgeDelta) ? uint32_t(micros()-edge) : UINT32_MAX;
    last.rearmAttempted = true;
    last.rearmed = rearmed;
    const char* reason;
    if (sent) {
        ++rxDiag_.gfskTx;
        if (!dio1) ++tx.lowDioDone;
        reason = dio1 ? "tx_done" : "low_dio_done";
    } else if (terminal) {
        ++tx.chipTimeouts;
        reason = "chip_timeout";
    } else {
        ++tx.deadlines;
        reason = !irq.valid ? "invalid_irq" : unstable ? "unstable_irq" :
                 irq.flags ? "unexpected_irq" : "deadline";
    }
    if (!rearmed) {
        ++rxDiag_.rearmFailures;
        finishGfskTx(ERR_RADIO_FAULT, reason); return;
    }
    finishGfskTx(sent ? 0 : ERR_TX_TIMEOUT, reason, turnaround);
}
#endif

void RadioRuntime::serviceGfsk() {
#if OPENHOP_GFSK_TX
    if (gfskTx_.queued || gfskTx_.air) { serviceGfskTx(); return; }
#endif
    if (!gfskLive()) return;
    const bool notified = irqPending_;
    irqPending_ = false;
    const bool asserted = chip().dio1Asserted();
    const uint16_t flags = pollRx(asserted, notified, true);
    constexpr uint16_t done = RADIOLIB_SX126X_IRQ_RX_DONE;
    constexpr uint16_t terminal = done | RADIOLIB_SX126X_IRQ_CRC_ERR | RADIOLIB_SX126X_IRQ_TIMEOUT;
    if (!(flags & terminal)) return;

    struct Packet {
        uint8_t cookie[4], rssiSync, length, payload[MAX_LORA_PAYLOAD];
    } packet{};
    static_assert(sizeof(packet) + 6 == MAX_FRAME_SIZE, "GFSK event must fit the existing envelope");
    bool received = false;
    if (flags == done) {
        if (asserted) {
            received = chip().readGfsk(packet.payload, packet.length, packet.rssiSync);
        } else {
            if (!copyPending(flags, packet.payload, packet.length, &packet.rssiSync)) return;
            received = true;
        }
    }
    if (flags & RADIOLIB_SX126X_IRQ_CRC_ERR) {
        // CRC packets never take the copy path. last is exactly the checked
        // pollRx sample here; armGfskRx below will clear its hardware flags.
        ++rxDiag_.gfskCrc;
        rxDiag_.crcHistory.record(rxDiag_.last, gfsk_.preset, rxDiag_.gfskCrc, irqCount_);
    }
    if (!chip().armGfskRx()) {
        ++rxDiag_.rearmFailures;
        ++rxDiag_.gfskDrops;
        if (gfsk_.drops != UINT16_MAX) ++gfsk_.drops;
        restoreLoRa();
        return;
    }
    if (!gfskLive()) return;
    // Never use LoRa broadcast or the deferred command-reply slot for events.
    if (!received || !hooks_.reply || !hooks_.canReply || !hooks_.canReply(gfsk_.route)) {
        ++rxDiag_.gfskDrops;
        if (gfsk_.drops != UINT16_MAX) ++gfsk_.drops;
        return;
    }
    for (size_t i = 0; i < 4; ++i) packet.cookie[i] = uint8_t(gfsk_.cookie >> (8 * i));
    ++rxDiag_.gfskDelivered;
    if (!asserted) ++rxDiag_.gfskRecovered;
    hooks_.reply(gfsk_.route, CMD_GFSK_RX, reinterpret_cast<const uint8_t*>(&packet), 6 + packet.length);
}

bool RadioRuntime::restoreLoRa() {
    gfsk_.restoring = true;
#if OPENHOP_GFSK_TX
    gfskTx_.queued = gfskTx_.air = gfskTx_.allowed = false;
    gfskTx_.tag = 0;
    // begin() resets the chip, not this RadioLib setting. Restore before
    // begin() so it programs the saved fallback even after a partial entry.
    chip().standbyXOSC = gfskTx_.savedXosc;
#endif
    rxCandidate_ = 0;
    gfsk_.cookie = 0;
    gfsk_.route = {};
    gfsk_.mode = Mode::RestoreFault;
    ready_ = txReady_ = configApplied_ = false;
    frontEnd_->prepareStandby();
    chip().clearDio1Action();
    irqPending_ = rxActivity_ = rxHeader_ = false;
    const auto& h = *descriptor_.hardware;
    // applyConfig alone cannot change packet type. Re-run chip startup, not
    // carrier startup (the peer may still be using shared rails and SPI).
    chip().invalidateCalibration();
    if (chip().begin(config_.freq_hz / 1e6f, 125.0f, 9, 7, RADIOLIB_SX126X_SYNC_WORD_PRIVATE,
                     10, 8, h.use_dio3_tcxo ? h.tcxo_voltage : 0.0f) == RADIOLIB_ERR_NONE &&
        applyBoardOptions(gfsk_.savedBoost, true)) {
        bindIrq();
        gfsk_.mode = Mode::LoRa;
        if (applyConfig(config_) && startReceive()) {
            gfsk_.restoring = false;
            ++rxDiag_.restoreOk;
            agcSchedule_.recordAttempt(millis());
            lastPacketMs_ = millis();
            return true;
        }
    }
    gfsk_.restoring = false;
    ++rxDiag_.restoreFailed;
    gfsk_.mode = Mode::RestoreFault;
    configApplied_ = false;
    fault();
    return false;
}

void RadioRuntime::gfskStatus(const ResponseRoute& r) {
    const bool active = gfsk_.mode == Mode::GfskRx;
    const uint16_t left = gfskRemainingMs(millis());
    uint8_t flags = 1;
#if OPENHOP_GFSK_TX
    if (active && gfskTx_.allowed) flags |= 2;
#endif
    const uint8_t data[] = {version, uint8_t(gfsk_.mode), uint8_t(active ? gfsk_.preset : 0), flags,
                            uint8_t(left), uint8_t(left >> 8), uint8_t(gfsk_.drops), uint8_t(gfsk_.drops >> 8)};
    reply(CMD_GFSK_STATUS_RESP, data, sizeof(data), r);
}

void RadioRuntime::gfskCommand(uint8_t cmd, const uint8_t* p, uint16_t len, const ResponseRoute& r) {
    if (!optionsReady_) { error(ERR_NO_RADIO, r); return; }
    if (cmd == CMD_GFSK_STATUS) {
        if (len) error(ERR_INVALID_CONFIG, r);
        else gfskStatus(r);
        return;
    }
#if OPENHOP_GFSK_TX
    if (gfskTx_.air || gfskTx_.queued) { error(ERR_RADIO_BUSY, r); return; }
    const bool duplex = p && len == 9 && p[8] == 1;
#else
    constexpr bool duplex = false;
#endif
    if (cmd == CMD_GFSK_ENTER) {
        if (!p || (len != 8 && !duplex) || p[0] != version || !gfskFrequencyHz(p[1]) ||
            !validTtl(read16(p + 2)) || !read32(p + 4)) { error(ERR_INVALID_CONFIG, r); return; }
        if (gfsk_.mode == Mode::RestoreFault) { error(ERR_RADIO_FAULT, r); return; }
        if (busy() || queuedRequests()) { error(ERR_RADIO_BUSY, r); return; }
        if (receiving()) {
            rxDiag_.lastBusy = rxDiag_.last; // survive subsequent service/handback
            ++rxDiag_.enterBusy;
            error(ERR_CHANNEL_BUSY, r);
            return;
        }
        if (!ready_ || !configApplied_ || rxBoost_.fault) { error(ERR_RADIO_FAULT, r); return; }
#if OPENHOP_GFSK_TX
        if (duplex && (!txReady_ || !hostConfigured_ || standby_ || config_.power_dbm < -9)) {
            error(ERR_INVALID_CONFIG,r); return;
        }
        gfskTx_.allowed = duplex;
#endif
        if (!enterGfsk(r, read32(p + 4), read16(p + 2), p[1])) {
            error(restoreLoRa() ? ERR_RADIO_INIT : ERR_RADIO_FAULT, r);
            return;
        }
    } else {
        const bool renew = cmd == CMD_GFSK_RENEW;
        if (!p || len != (renew ? 6 : 4) || (renew && !validTtl(read16(p + 4)))) {
            error(ERR_INVALID_CONFIG, r); return;
        }
        // A failed restore has no live controller. Only a zero-cookie EXIT
        // can request another complete LoRa initialization in that state.
        const bool retry = !renew && gfsk_.mode == Mode::RestoreFault && !read32(p);
        if (!retry && (gfsk_.mode != Mode::GfskRx || r.transport != gfsk_.route.transport ||
            r.generation != gfsk_.route.generation || read32(p) != gfsk_.cookie)) {
            error(ERR_UNAUTHORIZED, r); return;
        }
        if (renew) {
            gfsk_.ttl = read16(p + 4);
            gfsk_.since = millis();
        } else if (!restoreLoRa()) { error(ERR_RADIO_FAULT, r); return; }
    }
    gfskStatus(r);
}
#endif
