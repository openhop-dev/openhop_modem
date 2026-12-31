#pragma once
// GAT-IoT T9: native USB only. Power is chip drive, not connector output.
inline const BoardConfig BOARD = {
    "GAT562 30S T9",
    "gat562_30s_t9",
    "openhop-gatt9",

    // SX1262 internal LoRa bus/control pins.
    42,  // pin_lora_nss  = P1.10
    38,  // pin_lora_rst  = P1.06
    46,  // pin_lora_busy = P1.14
    47,  // pin_lora_dio1 = P1.15
    43,  // pin_lora_sck  = P1.11
    45,  // pin_lora_miso = P1.13
    44,  // pin_lora_mosi = P1.12

    // DIO2 controls RF switching.
    {-1, 0, -1, -1, true},

    -1,    // pin_lora_tx_led
    true,  // lora_tx_led_active_high

    // SSD1306 on the primary Wire bus.
    13,  // pin_i2c_sda
    14,  // pin_i2c_scl
    -1,  // pin_i2c_oled_rst
    -1,  // pin_vext_enable_low

    -1,    // pin_tft_sda
    -1,    // pin_tft_scl
    -1,    // pin_tft_dc
    -1,    // pin_tft_rst
    -1,    // pin_tft_cs
    -1,    // pin_tft_bl
    true,  // tft_bl_active_high
    -1,    // pin_tft_power
    true,  // tft_power_active_high

    26,    // joystick center (GAT-IoT TB_PRESS)
    true,  // user_button_active_low

    // T9 V1.3 ADC_VBAT: VBAT_S -> R6 1M -> P0.05/AIN3 -> R7 1.5M -> GND.
    // Nominal divider compensation 5/3, not a calibrated fuel gauge.
    {5, -1, true, 0.0f, 0, 0x02, 0, 3000, 12, 5, 3, 8, 2500, 4500, 5},

    22,  // max_tx_power_dbm — SX1262 PA_BOOST ceiling

    true,  // use_dio3_tcxo
    1.8f,  // tcxo_voltage

    140,   // sx126x_current_limit_ma — SX1262 PA_BOOST/RF switch path
    true,  // sx126x_rx_boosted_gain — improve weak-packet receive margin
    true,  // sx126x_register_patch — same SX126x sensitivity patch as tracker boards

    true,   // has_lora_radio
    false,  // has_wifi — nRF52840 has BLE but no Wi-Fi
    {},     // wifi_antenna_switch
    false,  // has_network — USB-CDC transport only

    // No dedicated UART: the openHop protocol runs on native USB-CDC Serial.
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

    // No Ethernet PHY or W5100S transport in the USB-only build.
    {false, BoardConfig::EthernetPhy::NONE, -1, -1, -1, -1, false, false,
     {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}},

    {},  // pmu — unused

    // P1.05 powers the SX1262 before SPI initialization.
    {{37, true}, {-1, false}, {-1, false}, {-1, false}},
    1,
};
