#pragma once

// Seeed Wio Tracker L1 Pro 1W: raw GPIO numbers via Wio_Tracker_L1/variant.cpp.
inline const BoardConfig BOARD = {
    "Seeed Wio Tracker L1 Pro 1W", "wio_tracker_l1_pro_1w", "l1-pro-1w",
    46, 39, 42, 7,  // NSS, RESET, BUSY, DIO1
    30, 3, 28,      // SCK, MISO, MOSI
    {14, 0, -1, -1, true}, // radio + PA rail P0.14, DIO2 only
    -1, true,       // no TX LED
    6, 5, -1, -1, // SH1106 SDA/SCL; no reset or VEXT
    -1, -1, -1, -1, -1, -1, true, -1, true, // no TFT
    37, true,       // joystick center P1.05, active low
    {-1, -1, true, 0.0f}, // no battery sensing
    12, // SX1262 drive ceiling (dBm)
    true, 1.8f, // DIO3 TCXO
    140,    // sx126x_current_limit_ma
    true,   // sx126x_rx_boosted_gain
    false,  // sx126x_register_patch

    true,   // has_lora_radio
    false,  // has_wifi — nRF52 has BLE but not Wi-Fi
    {},     // wifi_antenna_switch
    false,  // has_network — no WiFi/TCP/OTA stack on this build

    // No dedicated protocol UART — USB-CDC only.
    -1,      // pin_protocol_uart_rx
    -1,      // pin_protocol_uart_tx
    921600,  // protocol_uart_baud

    -1,     // pin_gps_uart_rx
    -1,     // pin_gps_uart_tx
    9600,   // gps_uart_baud
    -1,     // pin_gps_enable
    true,   // gps_enable_active_high
    -1,     // pin_gps_reset
    false,  // gps_reset_active_high
    true,   // gps_send_casic_config

    {false, BoardConfig::EthernetPhy::NONE, -1, -1, -1, -1, false, false,
     {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}},

    {},  // pmu — no PMU chip on this board

    {{-1, false}, {-1, false}, {-1, false}, {-1, false}},
    0,
};
