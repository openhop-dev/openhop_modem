// Heltec WiFi LoRa 32 V4.3 R8 (ESP32-S3R8); keep GPIO33-37 free.
#pragma once

inline const BoardConfig BOARD = {
    .name        = "Heltec V4.3 R8",
    .fw_suffix   = "heltec-v43-r8",
    .mdns_prefix = "heltec-v43-r8",

    // SX1262 control + SPI pins. Unlike V3, the V4 variant is repo-local, so
    // bind SPI explicitly to the Heltec V4 pins from pins_arduino.h.
    .pin_lora_nss  = 8,
    .pin_lora_rst  = 12,
    .pin_lora_busy = 13,
    .pin_lora_dio1 = 14,
    .pin_lora_sck  = 9,
    .pin_lora_miso = 11,
    .pin_lora_mosi = 10,

    .rf_switch = {
        .en_pin            = -1,
        .en_low_hold_ms    = 0,
        .rx_pin            = -1,
        .tx_pin            = -1,
        .dio2_as_rf_switch = true,  // DIO2 drives the SX1262/FEM TX/RX path
    },

    // Built-in 0.96" SSD1306 OLED on the VEXT rail.
    .pin_i2c_sda      = 17,
    .pin_i2c_scl      = 18,
    .pin_i2c_oled_rst = 21,
    .pin_vext_enable_low = 40,

    .pin_user_button         = 0,
    .user_button_active_low  = true,

    // R8: always-connected divider, MeshCore R8 calibration.
    .battery = {
        .pin = 1,
        .enable_pin = -1,
        .enable_active_high = true,
        .multiplier = 5.0715f,
    },

    // Keep the firmware's host-visible setting equivalent to Heltec V3/bare
    // SX1262. V4.3's front-end can amplify RF output, but RadioLib still
    // configures SX1262 output power, so clamp the chip command to 22 dBm.
    .max_tx_power_dbm = 22,

    .use_dio3_tcxo = true,
    .tcxo_voltage  = 1.8f,
    .sx126x_current_limit_ma = 140,

    // Goal by default: radio.rxgain on + radio.fem.rxgain off.
    .sx126x_rx_boosted_gain = true,
    .sx126x_register_patch = true,

    .has_lora_radio = true,
    .has_wifi       = true,
    .has_network    = true,

    .pin_protocol_uart_rx = -1,
    .pin_protocol_uart_tx = -1,
    .protocol_uart_baud   = 921600,

    // R8 GNSS power only; no separate reset.
    .pin_gps_uart_rx = 39,
    .pin_gps_uart_tx = 38,
    .gps_uart_baud   = 9600,
    .pin_gps_enable = 42,
    .gps_enable_active_high = false,
    .pin_gps_reset = -1,
    .gps_reset_active_high = false,
    .gps_send_casic_config = false,

    .ethernet = { .enabled = false },

    // Heltec V4.3 KCT8103L front-end support:
    //   GPIO7 VFEM_Ctrl / LDO enable: HIGH = front-end rail on
    //   GPIO2 KCT8103L CSD/chip enable: HIGH = PA/FEM enabled
    //   GPIO5 KCT8103L CTX: HIGH = RX LNA bypass, LOW = RX LNA on
    // GPIO46 is the R8 LED and is intentionally not driven here.
    // SX1262 DIO2 remains the automatic TX/RX path-select line.
    .static_gpios = {
        { 7, true },
        { 2, true },
        { 5, true },  // boot default; RFFrontEnd applies the saved web UI setting
    },
    .static_gpio_count = 3,
};
