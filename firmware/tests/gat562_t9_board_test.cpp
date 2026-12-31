#include "board_config.h"
#include <cassert>
#include <cstring>

int main() {
    const auto& b = BOARD;
    assert(std::strcmp(b.fw_suffix, "gat562_30s_t9") == 0);
    assert(b.has_lora_radio && !b.has_network && !b.has_wifi);
    assert(b.pin_protocol_uart_rx < 0 && b.pin_protocol_uart_tx < 0);
    assert(b.pin_gps_uart_rx < 0 && b.pin_gps_uart_tx < 0);
    assert(b.pin_lora_nss == 42 && b.pin_lora_rst == 38);
    assert(b.pin_lora_busy == 46 && b.pin_lora_dio1 == 47);
    assert(b.pin_lora_sck == 43 && b.pin_lora_miso == 45 && b.pin_lora_mosi == 44);
    assert(b.rf_switch.dio2_as_rf_switch && b.use_dio3_tcxo && b.tcxo_voltage == 1.8f);
    assert(b.static_gpio_count == 1 && b.static_gpios[0].pin == 37 && b.static_gpios[0].level_high);
    assert(b.max_tx_power_dbm == 22 && b.sx126x_current_limit_ma == 140);
    assert(b.sx126x_rx_boosted_gain && b.sx126x_register_patch);
    assert(b.pin_i2c_sda == 13 && b.pin_i2c_scl == 14);
    assert(b.pin_user_button == 26 && b.user_button_active_low);
    assert(b.battery.pin == 5 && b.battery.enable_pin < 0);
}
