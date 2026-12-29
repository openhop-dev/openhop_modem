#include <Arduino.h>
#include "variant.h"

const uint32_t g_ADigitalPinMap[] = {
    0xff, 0xff, 2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13,
    14,   15,   16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27,
    28,   29,   30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41,
    42,   43,   44, 45, 46, 47
};

void initVariant() {
    // L76K standby, not a supply disconnect. No GPS UART is started.
    pinMode(PIN_GNSS_WAKEUP, OUTPUT);
    digitalWrite(PIN_GNSS_WAKEUP, LOW);
}
