#pragma once
#include <Wire.h>
#ifdef WIO_L1_OLED
#include <Adafruit_SH110X.h>
#else
#include <Adafruit_SSD1306.h>
#endif
#include "splash_logo.h"
#include "t9_pages.h"
#include "protocol.h"
#include "board_config.h"

class OledDisplay {
#ifdef WIO_L1_OLED
    Adafruit_SH1106G panel{128, 64, &Wire, -1};
    static constexpr uint16_t ink = SH110X_WHITE;
    void power(bool on) { panel.oled_command(on ? SH110X_DISPLAYON : SH110X_DISPLAYOFF); }
#else
    Adafruit_SSD1306 panel{128, 64, &Wire, -1};
    static constexpr uint16_t ink = SSD1306_WHITE;
    void power(bool on) { panel.ssd1306_command(on ? SSD1306_DISPLAYON : SSD1306_DISPLAYOFF); }
#endif
    T9Pages ui;
    bool ready = false, standby = false;
    uint32_t painted = 0;
public:
    void begin() {
        pinMode(BOARD.pin_user_button, INPUT_PULLUP);
        Wire.begin(); // variant supplies the physical pins
#ifdef WIO_L1_OLED
        // Match MeshCore's address preference and alternate SA0 strap.
        constexpr uint8_t addresses[] = {0x3d, 0x3c};
        for (uint8_t address : addresses) {
            Wire.beginTransmission(address);
            if (Wire.endTransmission() == 0) {
                ready = panel.begin(address, false);
                break;
            }
        }
#else
        Wire.beginTransmission(0x3c);
        ready = Wire.endTransmission() == 0 &&
                panel.begin(SSD1306_SWITCHCAPVCC, 0x3c, false, false);
#endif
        if (!ready) return;
        panel.setTextWrap(false);
        panel.setTextColor(ink);
    }
    void showSplash() {
        if (!ready) return;
        panel.clearDisplay();
        panel.drawBitmap(32, 0, SPLASH_LOGO, 64, 64, ink);
        panel.display();
        ui.entered = millis();
    }
    void setStandby(bool value) { standby = value; }
    void setDisplayName(const char*) {}
    void setRadioInfo(uint32_t, uint8_t, uint32_t, uint8_t, int8_t, int16_t, int16_t) {}

    void service(uint32_t now, const RadioConfig& c, const StatusResp& s, uint32_t lastUsb) {
        if (!ready) return;
        const auto old = ui.page;
        ui.tick(now, digitalRead(BOARD.pin_user_button) == LOW);
        if (ui.page == T9Pages::Off) {
            if (old != ui.page) power(false);
            return;
        }
        if (ui.page == T9Pages::Splash ||
            (old == ui.page && (ui.page == T9Pages::Confirm || now - painted < 2000))) return;
        painted = now;
        panel.clearDisplay();
        panel.setCursor(0, 0);
        panel.print(F("openHop Modem"));
        panel.setCursor(98, 0);
        panel.print(ui.page == T9Pages::Radio ? "RADIO" : ui.page == T9Pages::Confirm ? "OLED" : "  USB");
        panel.drawFastHLine(0, 10, 128, ink);
        panel.setCursor(0, 15);
        if (ui.page == T9Pages::Confirm) {
            panel.print(F("Turn screen off?"));
            panel.setCursor(0, 29); panel.print(F("Hold 1s: Yes"));
            panel.setCursor(0, 40); panel.print(F("Tap:     Cancel"));
            panel.setCursor(0, 55); panel.print(F("Press center to wake"));
        } else if (ui.page == T9Pages::Radio) {
            panel.print(c.freq_hz); panel.print(F(" Hz"));
            panel.setCursor(0, 25); panel.print(F("SF")); panel.print(c.sf);
            panel.print(F("  BW ")); panel.print(c.bandwidth_hz); panel.print(F(" Hz"));
            panel.setCursor(0, 35); panel.print(F("CR 4/")); panel.print(c.cr);
            panel.print(F("  TX ")); panel.print(c.power_dbm); panel.print(F(" dBm"));
            panel.setCursor(0, 45); panel.print(F("Sync ")); panel.print(c.syncword, HEX);
            panel.print(F("  Pre ")); panel.print(c.preamble_len);
            panel.setCursor(0, 55); panel.print(F("Tap: screen off?"));
        } else {
            panel.print(standby ? "Standby" : s.radio_state == 2 ? "Error" : s.radio_state == 1 ? "TX" : "RX");
            panel.setCursor(48, 15);
            if (!lastUsb) panel.print(F("USB: waiting"));
            else { panel.print(F("USB: ")); panel.print((now-lastUsb)/1000); panel.print('s'); }
            panel.setCursor(0, 25); panel.print(F("RX ")); panel.print(s.rx_count);
#ifndef WIO_L1_OLED
            panel.setCursor(78, 25);
            if (s.battery_mv == UINT16_MAX) panel.print(F("BAT --"));
            else {
                const unsigned cv = (s.battery_mv + 5u) / 10u;
                panel.print(cv / 100); panel.print('.');
                if (cv % 100 < 10) panel.print('0');
                panel.print(cv % 100); panel.print('V');
            }
#endif
            panel.setCursor(0, 35); panel.print(F("TX ")); panel.print(s.tx_count);
            panel.setCursor(0, 45);
            if (s.rx_count) {
                panel.print(s.last_rssi); panel.print(F(" dBm  "));
                panel.print(s.last_snr / 10.0, 1); panel.print(F(" dB"));
            } else panel.print(F("No packets yet"));
            panel.setCursor(0, 55); panel.print(F("Tap center: radio"));
        }
        panel.display();
        if (old == T9Pages::Off) power(true);
    }
};
