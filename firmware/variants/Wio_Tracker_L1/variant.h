#pragma once
#include "WVariant.h"

// Identity GPIO map. Wire uses physical P0.06/P0.05, not Arduino D14/D15.
#define PIN_GNSS_WAKEUP 41
#define USE_LFXO
#define VARIANT_MCK (64000000ul)
#define PINS_COUNT 48
#define NUM_DIGITAL_PINS 48
#define NUM_ANALOG_INPUTS 0
#define NUM_ANALOG_OUTPUTS 0
#define PIN_SERIAL1_RX 26
#define PIN_SERIAL1_TX 27
#define PIN_SERIAL2_RX (-1)
#define PIN_SERIAL2_TX (-1)
#define WIRE_INTERFACES_COUNT 1
#define PIN_WIRE_SDA 6
#define PIN_WIRE_SCL 5
#define SPI_INTERFACES_COUNT 1
#define PIN_SPI_MISO 3
#define PIN_SPI_MOSI 28
#define PIN_SPI_SCK 30
#define PIN_SPI_NSS 46
#define LED_BUILTIN 47
#define LED_STATE_ON HIGH
