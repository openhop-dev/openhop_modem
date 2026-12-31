#pragma once
#include <RadioLib.h>
#include "radio_layout.h"
#include "protocol.h"

// Preserve OpenHop's preamble-aware receive mask and SX126x patch on every chip.
class OpenHopSX1262 : public SX1262 {
public:
    using SX1262::SX1262;
#if defined(BOARD_WIO_TRACKER_L1_PRO_1W)
    // RadioLib calls this virtual setter inside both begin and beginFSK.
    // Its optimization table can command more than the external PA tolerates.
    int16_t setOutputPower(int8_t power) override {
        return SX1262::setOutputPower(power > 12 ? 12 : power, false);
    }
#endif
    int16_t startReceive() override;
    int16_t applyRegisterPatch08B5();
    struct IrqSample { int16_t spiResult; uint16_t flags; bool valid; };
    IrqSample readIrqChecked();
    bool dio1Asserted();
#if OPENHOP_GFSK_RX
    // begin()/beginFSK() reset the silicon but not RadioLib's frequency cache.
    void invalidateCalibration() { freqMHz = 0; }
    bool beginGfskRx(uint32_t frequencyHz, float tcxo);
    bool readPendingFifo(uint8_t* payload, uint8_t& length, uint8_t* gfskRssi);
    bool armGfskRx();
#if OPENHOP_GFSK_TX
    bool stageGfskTx(const uint8_t* data, size_t len);
    bool launchGfskTx();
    bool confirmGfskRx();
#endif
    bool readGfsk(uint8_t (&payload)[MAX_LORA_PAYLOAD], uint8_t& length, uint8_t& rssiSync);
#endif
private:
    static int16_t strictIrqStatus(uint8_t status);
};
class RadioHardware {
public:
    static RadioHardware* create(const RadioDescriptor& descriptor);
    static bool validBindings();
    static void prepareBoot(uint8_t enabledMask = 0xff);
    static void enableRails(uint8_t enabledMask = 0xff);
    ~RadioHardware();
    OpenHopSX1262& chip() { return *chip_; }
private:
    RadioHardware(Module* module, OpenHopSX1262* chip) : module_(module), chip_(chip) {}
    Module* module_;
    OpenHopSX1262* chip_;
};
