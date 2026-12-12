#include "radio_settings.h"
#include "radio_layout.h"
#ifdef ARDUINO_ARCH_ESP32
#include <Preferences.h>
#endif
namespace RadioSettings {
bool supported() {
#if defined(ARDUINO_ARCH_ESP32)
    return BOARD.supports_radio_selection && RadioLayout::valid() && RadioLayout::count() > 1;
#else
    return false;
#endif
}
uint8_t declaredMask() {
    if (!RadioLayout::valid()) return 0;
    uint8_t mask = 0;
    for (size_t i=0; i<RadioLayout::count(); ++i)
        if (RadioLayout::at(i).hardware->has_lora_radio) mask |= uint8_t(1U << i);
    return mask;
}
static uint8_t defaultMask() {
    return supported() ? uint8_t(declaredMask() & BOARD.radio_default_enabled_mask) : declaredMask();
}
static uint8_t active = defaultMask();
void load() {
    RadioLayout::clearConfiguredTcpPorts();
    uint16_t ports[RadioLayout::CAPACITY]{};
    if (savedTcpPorts(ports, RadioLayout::count()))
        RadioLayout::configureTcpPorts(ports, RadioLayout::count());
    active = defaultMask();
#ifdef ARDUINO_ARCH_ESP32
    if (!supported()) return;
    Preferences prefs;
    if (!prefs.begin("oh-radios", true)) return;
    const uint8_t stored = prefs.getUChar("enabled", 0xff);
    prefs.end();
    // 0 is an explicit valid selection. Corrupt/foreign bits are not owners.
    if ((stored & uint8_t(~declaredMask())) == 0) active = stored;
#endif
}
uint8_t activeMask() { return active; }
bool save(uint8_t mask) {
    if (!supported() || (mask & uint8_t(~declaredMask()))) return false;
#ifdef ARDUINO_ARCH_ESP32
    Preferences prefs;
    if (!prefs.begin("oh-radios", false)) return false;
    const bool ok = prefs.putUChar("enabled", mask) == sizeof(uint8_t) &&
                    prefs.getUChar("enabled", 0xff) == mask;
    prefs.end();
    return ok;
#else
    return false;
#endif
}
bool portsSupported() {
#ifdef ARDUINO_ARCH_ESP32
    return RadioLayout::valid() && RadioLayout::count() > 1;
#else
    return false;
#endif
}
bool parseTcpPort(const char* text, size_t length, uint16_t& port) {
    if (!text || !length || length > 5) return false;
    uint32_t value = 0;
    for (size_t i=0; i<length; ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
        value = value * 10 + uint32_t(text[i] - '0');
    }
    if (!value || value > 65535 || value == 80) return false;
    port = static_cast<uint16_t>(value);
    return true;
}
#ifdef ARDUINO_ARCH_ESP32
static bool readPorts(Preferences& prefs, uint16_t* ports, size_t count) {
    const size_t length = 2 + 2 * count;
    uint8_t bytes[2 + 2 * RadioLayout::CAPACITY]{};
    if (prefs.getBytesLength("ports") != length ||
        prefs.getBytes("ports", bytes, length) != length || bytes[0] != 1 || bytes[1] != count)
        return false;
    uint16_t candidate[RadioLayout::CAPACITY]{};
    for (size_t i=0; i<count; ++i)
        candidate[i] = uint16_t(bytes[2+2*i]) | (uint16_t(bytes[3+2*i]) << 8);
    if (!RadioLayout::validTcpPorts(candidate,count)) return false;
    for (size_t i=0; i<count; ++i) ports[i] = candidate[i];
    return true;
}
#endif
bool savedTcpPorts(uint16_t* ports, size_t count) {
    if (!portsSupported() || !ports || count != RadioLayout::count()) return false;
    for (size_t i=0; i<count; ++i) ports[i] = RadioLayout::plan().port(i);
#ifdef ARDUINO_ARCH_ESP32
    Preferences prefs;
    if (!prefs.begin("oh-radios",true)) return false;
    const bool valid = readPorts(prefs,ports,count);
    prefs.end();
    return valid;
#else
    return false;
#endif
}
bool saveTcpPorts(const uint16_t* ports, size_t count) {
    if (!portsSupported() || !RadioLayout::validTcpPorts(ports,count)) return false;
#ifdef ARDUINO_ARCH_ESP32
    uint8_t bytes[2 + 2 * RadioLayout::CAPACITY]{};
    bytes[0] = 1;
    bytes[1] = static_cast<uint8_t>(count);
    for (size_t i=0; i<count; ++i) {
        bytes[2+2*i] = static_cast<uint8_t>(ports[i]);
        bytes[3+2*i] = static_cast<uint8_t>(ports[i] >> 8);
    }
    Preferences prefs;
    if (!prefs.begin("oh-radios",false)) return false;
    const size_t length = 2 + 2 * count;
    uint16_t verify[RadioLayout::CAPACITY]{};
    bool ok = prefs.putBytes("ports",bytes,length) == length && readPorts(prefs,verify,count);
    for (size_t i=0; ok && i<count; ++i) ok = verify[i] == ports[i];
    prefs.end();
    // The complete NVS blob is atomic; active listeners change only on load.
    // Failed readback is not acknowledged and does not schedule a reboot.
    return ok;
#else
    return false;
#endif
}
bool enabled(size_t slot) { return slot < RadioLayout::count() && slot < RadioLayout::CAPACITY && (active & (1U << slot)); }
}
