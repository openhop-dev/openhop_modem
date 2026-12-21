#pragma once
#include <stdint.h>

// Cooperative-loop snapshots only: no SPI, interrupt mutation or lease secret
// is involved in reading diagnostics. Timestamps use unsigned millis() ticks.
struct RxObservation {
    const char* reason = "none";
    uint32_t atMs = 0, ageMs = 0, boundMs = 0;
    int16_t spiResult = 0;
    uint16_t flags = 0;
    bool valid = false, dio1 = false;
};

// GFSK RX only. Sampled before rearm; no FIFO or packet-status transaction.
// Sequence and timestamps wrap modulo 2^32. Ring order is positional, not
// sorted by tick. An entry resets the ISR baseline, not the retained history.
struct GfskCrcEvent {
    uint32_t sequence, atMs, edgeDelta;
    uint16_t flags;
    int16_t spiResult;
    uint8_t profile;
    bool valid, dio1, fromEntry;
};

struct GfskCrcHistory {
    static constexpr uint8_t capacity = 8;
    GfskCrcEvent events[capacity]{};
    uint32_t baseline = 0;
    uint8_t next = 0, count = 0;
    bool first = true;

    void begin(uint32_t edges) { baseline = edges; first = true; }
    void record(const RxObservation& sample, uint8_t profile, uint32_t sequence, uint32_t edges) {
        events[next] = {sequence, sample.atMs, edges - baseline, sample.flags, sample.spiResult,
                        profile, sample.valid, sample.dio1, first};
        baseline = edges;
        first = false;
        next = (next + 1U) % capacity;
        if (count < capacity) ++count;
    }
    const GfskCrcEvent& newest(unsigned age) const {
        return events[(next + capacity - 1U - age) % capacity];
    }
};

#if OPENHOP_GFSK_TX
// One per-owner observation, retained across handback. No cookie or payload.
struct GfskTxObservation {
    const char* reason = nullptr;
    uint32_t atMs = 0, elapsedMs = 0, edgeDelta = 0;
    uint16_t tag = 0, flags = 0;
    int16_t spiResult = 0;
    uint8_t status = 0;
    bool sampled = false, valid = false, dio1 = false;
    bool rearmAttempted = false, rearmed = false;
};

struct GfskTxDiagnostics {
    GfskTxObservation last;
    uint32_t lowDioDone = 0, chipTimeouts = 0, deadlines = 0;
    uint32_t radioFaults = 0, invalidReads = 0, unstableReads = 0;
};
#endif

struct RxDiagnostics {
#if OPENHOP_GFSK_TX
    GfskTxDiagnostics tx;
#endif
    GfskCrcHistory crcHistory;
    // The active PHY is distinct from the retained LoRa configuration. These
    // fields are materialized only on a snapshot, not by the ISR or RF path.
    const char* mode = "Unavailable";
    const char* activity = "Not ready";
    uint32_t activeHz = 0;
    uint32_t sessionRx = 0, sessionTx = 0, sessionDrops = 0;
    uint16_t remainingMs = 0;
    uint8_t profile = 0;
    bool duplex = false;
    uint32_t gfskTx = 0;
    RxObservation last, lastBusy, lastInvalid, lastRecovery;
    uint32_t nowMs = 0, lastLoRaMs = 0, edges = 0, invalidReads = 0;
    uint32_t enterBusy = 0, staleClears = 0, dioMismatch = 0;
    uint32_t loraRecovered = 0, fifoRetries = 0, rxRearms = 0, rearmFailures = 0;
    uint32_t fifoExhausted = 0;
    uint32_t gfskRecovered = 0, gfskDelivered = 0, gfskCrc = 0, gfskDrops = 0;
    uint32_t restoreOk = 0, restoreFailed = 0;
    bool gfsk = false, pending = false;
};
