#pragma once
#include <stddef.h>
#include <stdint.h>

// Independent records: enabled mask and per-radio TCP ports apply only at boot.
namespace RadioSettings {
bool supported();
uint8_t declaredMask();
void load();
uint8_t activeMask();
bool enabled(size_t slot);
bool save(uint8_t mask);

bool portsSupported();
bool parseTcpPort(const char* text, size_t length, uint16_t& port);
bool savedTcpPorts(uint16_t* ports, size_t count);
bool saveTcpPorts(const uint16_t* ports, size_t count);
}
