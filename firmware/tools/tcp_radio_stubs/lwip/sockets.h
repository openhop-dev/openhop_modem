#pragma once
#include "../socket_port.h"
// Match Arduino/lwIP's public send/setsockopt boundaries.
#define send radioSocketSend
#define setsockopt radioSocketSetSockOpt
