#!/usr/bin/env python3
"""Run the real L1 variant and OLED service against recording Arduino boundaries."""
from pathlib import Path
import subprocess
import tempfile
import sys
from unittest.mock import patch

import build_firmware_assets as builder
import package_release_assets as release

FW = Path(__file__).resolve().parents[1]
SOURCE = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#define F(x) x
#define HEX 16
constexpr int LOW=0, INPUT_PULLUP=2, OUTPUT=3;
constexpr int SH110X_DISPLAYON=175, SH110X_DISPLAYOFF=174, SH110X_WHITE=1;
int level=1, mode[48], gps=-1, addr=0x3d, frames=0, command=0;
void pinMode(int p, int m) { mode[p]=m; }
void digitalWrite(int p, int v) { assert(p==41); gps=v; }
int digitalRead(int p) { assert(p==37); return level; }
uint32_t millis() { return 0; }
#include "variant.cpp"
struct Bus {
    int probe=0;
    void begin() { assert(PIN_WIRE_SDA==6 && PIN_WIRE_SCL==5); }
    void beginTransmission(int a) { probe=a; }
    int endTransmission() { return probe!=addr; }
} Wire;
std::string frame;
struct Adafruit_SH1106G {
    int x=0;
    Adafruit_SH1106G(int w,int h,Bus* b,int rst) { assert(w==128 && h==64 && b==&Wire && rst==-1); }
    bool begin(int a,bool reset) { assert(a==addr && !reset); return true; }
    void setTextWrap(bool) {}
    void setTextColor(int) {}
    void clearDisplay() { frame.clear(); }
    void drawBitmap(int,int,const uint8_t*,int,int,int) { frame="logo"; }
    void drawFastHLine(int,int,int,int) {}
    void oled_command(int c) { command=c; }
    void display() { ++frames; }
    void setCursor(int col,int y) { assert(y+8<=64); x=col; frame+='|'; }
    void print(std::string s) { frame+=s; x+=6*s.size(); assert(x<=128); }
    void print(const char* s) { print(std::string(s)); }
    void print(char c) { print(std::string(1,c)); }
    template<class T> void print(T n) { print(std::to_string(n)); }
    void print(uint16_t n,int) { char b[8]; snprintf(b,sizeof b,"%X",n); print(std::string(b)); }
    void print(double n,int) { char b[24]; snprintf(b,sizeof b,"%.1f",n); print(std::string(b)); }
};
#include "t9_display.h"
void has(const char* s) { assert(frame.find(s)!=std::string::npos); }
int main() {
    initVariant();
    assert(mode[41]==OUTPUT && gps==LOW && BOARD.pin_gps_uart_rx==-1 && BOARD.pin_gps_uart_tx==-1);
    assert(BOARD.pin_i2c_sda==6 && BOARD.pin_i2c_scl==5 && BOARD.user_button_active_low);
#ifdef BOARD_WIO_TRACKER_L1_PRO_1W
    assert(BOARD.rf_switch.en_pin==14 && BOARD.rf_switch.rx_pin==-1 && BOARD.max_tx_power_dbm==12);
#else
    assert(BOARD.rf_switch.en_pin==-1 && BOARD.rf_switch.rx_pin==40 && BOARD.max_tx_power_dbm==22);
#endif
    RadioConfig c{}; StatusResp s{};
    OledDisplay oled;
    oled.begin(); assert(mode[37]==INPUT_PULLUP && Wire.probe==0x3d && !mode[14]);
    oled.showSplash(); has("logo");
    auto tick=[&](uint32_t t,int v=1){ level=v; oled.service(t,c,s,s.rx_count?1000:0); };
    auto tap=[&](int t){ tick(t,0); tick(t+31,0); tick(t+50); tick(t+81); };
    tick(1499); has("logo"); tick(1500); has("USB: waiting"); has("No packets yet");
    s.rx_count=10; s.tx_count=7; s.last_rssi=-102; s.last_snr=-35;
    tick(3500); has("USB: 2s"); has("RX 10"); has("TX 7"); has("-102 dBm  -3.5 dB");
    c.freq_hz=869618000; c.bandwidth_hz=62500; c.sf=8; c.cr=8; c.power_dbm=12;
    tap(3600); has("869618000 Hz"); has("SF8  BW 62500 Hz"); has("CR 4/8  TX 12 dBm");
    c.freq_hz=915000000; c.sf=10; c.cr=5; c.bandwidth_hz=125000; c.power_dbm=5;
    tick(5681); has("915000000 Hz"); has("SF10  BW 125000 Hz"); has("CR 4/5  TX 5 dBm");
    tap(5800); has("Turn screen off?"); tick(6000,0); tick(6031,0); tick(7031,0);
    assert(command==SH110X_DISPLAYOFF); tick(7100); tick(7140); oled.setStandby(true);
    tap(7200); assert(command==SH110X_DISPLAYON); has("Standby");
    int before=frames; addr=0; OledDisplay absent; absent.begin(); absent.showSplash();
    absent.service(9000,c,s,0); assert(frames==before);
    addr=0x3c; OledDisplay alt; alt.begin(); alt.showSplash(); assert(frames==before+1);
}
"""

targets = builder.discover_envs()
models = {"wio_tracker_l1_pro", "wio_tracker_l1_pro_1w"}
for model in models:
    assert targets.count(model) == release.discover_platformio_envs().count(model) == 1
    assert builder.ENV_METADATA[model]["chip_family"] == "NRF52"
    for path in (f"include/boards/{model}.h", f"boards/{model}.json"):
        with patch.object(builder, "git_changed_files", return_value=["firmware/" + path]):
            assert builder.select_envs("auto", targets, None, None) == [model]
for path in ("variants/Wio_Tracker_L1/variant.h", "variants/Wio_Tracker_L1/variant.cpp",
             "tools/test_wio_l1_display.py"):
    with patch.object(builder, "git_changed_files", return_value=["firmware/" + path]):
        assert set(builder.select_envs("auto", targets, None, None)) == models

# The build workflow supplies the actual staged asset directory before upload.
for directory in sys.argv[1:]:
    assets = Path(directory)
    assert assets.name in models
    release.checksummed_files(assets)
    print("PASS DFU identity", assets.name)

with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    for header in ('Wire.h', 'Arduino.h', 'WVariant.h', 'Adafruit_SH110X.h'):
        (d / header).touch()
    for board in ('BOARD_WIO_TRACKER_L1_PRO', 'BOARD_WIO_TRACKER_L1_PRO_1W'):
        subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        '-Wno-missing-field-initializers', '-D'+board, '-DWIO_L1_OLED',
                        '-I', d, '-I', FW/'include', '-I', FW/'variants/Wio_Tracker_L1',
                        '-x', 'c++', '-', '-o', d/'test'], input=SOURCE, text=True, check=True)
        subprocess.run([d/'test'], check=True, cwd=d)
        print('PASS', board)
