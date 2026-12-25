#pragma once
#if defined(BOARD_HELTEC_T190)
#include <stddef.h>
namespace T190Environment {
void begin();
void loop();
void getSummary(char* out, size_t capacity);
}
#endif
