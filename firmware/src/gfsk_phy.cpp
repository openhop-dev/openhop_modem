#include "protocol.h"
#if OPENHOP_GFSK_RX
#include "radio_hardware.h"

bool OpenHopSX1262::beginGfskRx(uint32_t frequencyHz, float tcxo) {
    invalidateCalibration();
    uint8_t sync[] = {0x13, 0x37};
    // RadioLib caches the packet parameters and reissues them at each RX arm.
    // 32 preamble bits + 16 sync bits select the 16-bit preamble detector.
    return beginFSK(static_cast<float>(frequencyHz / 1000000.0), 80.0f, 28.0f, 187.2f, 10, 32, tcxo) == RADIOLIB_ERR_NONE &&
           setDataShaping(RADIOLIB_SHAPING_0_5) == RADIOLIB_ERR_NONE &&
           setSyncWord(sync, sizeof(sync)) == RADIOLIB_ERR_NONE &&
           variablePacketLengthMode(255) == RADIOLIB_ERR_NONE &&
           setCRC(2, 0x1d0f, 0x1021, false) == RADIOLIB_ERR_NONE &&
           // GDFU leaves the SX1262 whitening seed at reset (0x100 on the
           // reference radio). RadioLib's FSK initialization changes it.
           setWhitening(true, 0x0100) == RADIOLIB_ERR_NONE;
}

#if OPENHOP_GFSK_TX
bool OpenHopSX1262::stageGfskTx(const uint8_t* data, size_t len) {
    RadioModeConfig_t cfg{};
    cfg.transmit = {data, len, 0};
    return standby() == RADIOLIB_ERR_NONE &&
           stageMode(RADIOLIB_RADIO_MODE_TX, &cfg) == RADIOLIB_ERR_NONE;
}
bool OpenHopSX1262::launchGfskTx() {
    // Mirror RadioLib launchMode's per-module switch transition (including
    // external RXEN/CTRL) even though we issue the bounded SetTx ourselves.
    getMod()->setRfSwitchState(txMode);
    // Use a finite 40 ms chip watchdog (64 ticks/ms), not launchMode's
    // unbounded SetTx and BUSY loop. Longest permitted packet is <27 ms.
    return setTx(40U * 64U) == RADIOLIB_ERR_NONE;
}
bool OpenHopSX1262::confirmGfskRx() {
    const uint8_t s = getStatus();
    return (s & 0x70U) == RADIOLIB_SX126X_STATUS_MODE_RX && strictIrqStatus(s) == RADIOLIB_ERR_NONE;
}
#endif

bool OpenHopSX1262::armGfskRx() {
    constexpr uint32_t terminal = (1UL << RADIOLIB_IRQ_RX_DONE) | (1UL << RADIOLIB_IRQ_CRC_ERR) |
                                  (1UL << RADIOLIB_IRQ_TIMEOUT);
    return SX1262::startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF, terminal, terminal, 0) == RADIOLIB_ERR_NONE;
}

bool OpenHopSX1262::readGfsk(uint8_t (&payload)[MAX_LORA_PAYLOAD], uint8_t& length, uint8_t& rssiSync) {
    // Capture RxStatus before stopping continuous RX. SetStandby aborts
    // the next reception and can change a clean 0x02 into 0x06. Keep the
    // exact success check, then freeze the FIFO before reading its offset.
    // RadioLib's getRSSI() uses the first byte (LoRa RssiPkt); in GFSK that
    // byte is RxStatus and the *second* byte is RssiSync in -0.5 dBm units.
    uint8_t buffer[2]{}, status[3]{};
    if (getMod()->SPIreadStream(RADIOLIB_SX126X_CMD_GET_PACKET_STATUS, status, 3) != RADIOLIB_ERR_NONE ||
        status[0] != RADIOLIB_SX126X_GFSK_RX_STATUS_PACKET_RECEIVED ||
        standby() != RADIOLIB_ERR_NONE ||
        getMod()->SPIreadStream(RADIOLIB_SX126X_CMD_GET_RX_BUFFER_STATUS, buffer, 2) != RADIOLIB_ERR_NONE ||
        !buffer[0]) return false;
    length = buffer[0];
    rssiSync = status[1];
    return readBuffer(payload, length, buffer[1]) == RADIOLIB_ERR_NONE;
}
#endif
