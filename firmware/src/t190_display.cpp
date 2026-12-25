// Heltec Vision Master T190: portrait ST7789 dashboard, traffic history and
// active-low panel rail / active-high PWM backlight.
#if defined(BOARD_HELTEC_T190)
#include "tft_display.h"
#include "board_config.h"
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <time.h>

namespace {
constexpr int16_t W = 320, H = 170;
constexpr uint16_t BG = 0x0841, CARD = 0x10A3, WHITE = 0xFFFF;
constexpr uint16_t MUTED = 0x9CF3, CYAN = 0x07FF, GREEN = 0x07E0;
constexpr uint16_t AMBER = 0xFD20, RED = 0xF800, BLUE = 0x035F;
constexpr uint32_t DIM_AFTER_MS = 20000;
constexpr uint8_t BRIGHT = 255, DIM = 36;
SPIClass panelBus(HSPI);
Adafruit_ST7789 panel(&panelBus, BOARD.pin_tft_cs, BOARD.pin_tft_dc,
                      BOARD.pin_tft_rst);
uint8_t backlight = BRIGHT;
uint32_t brightnessTick = 0;
uint32_t graphLastRx = 0, graphLastTx = 0;
uint8_t graphRx[48] = {}, graphTx[48] = {}, graphHead = 0;
bool graphInitialized = false;
enum class Page : uint8_t { NONE, STATUS, RADIO, DIAGNOSTICS, ERROR };
Page currentPage = Page::NONE;
void clearPage(const char* title, const char* version);

bool beginPage(Page page, const char* title, const char* version) {
    if (currentPage == page) return false;
    currentPage = page;
    clearPage(title, version);
    return true;
}
void clearField(int16_t x, int16_t y, int16_t w, int16_t h) {
    panel.fillRect(x, y, w, h, CARD);
}

void setLight(uint8_t level) {
    backlight = level;
    analogWrite(BOARD.pin_tft_bl, level); // GPIO17, active high
}
void text(int16_t x, int16_t y, const char* s, uint16_t c = WHITE, uint8_t z = 1) {
    panel.setTextSize(z); panel.setTextColor(c, CARD); panel.setCursor(x, y);
    panel.print(s ? s : "");
}
void box(int16_t x, int16_t y, int16_t w, int16_t h) {
    panel.fillRoundRect(x, y, w, h, 6, CARD);
}
void top(const char* title, const char* version) {
    panel.fillRect(0, 0, W, 25, BLUE);
    text(9, 8, title, WHITE);
    if (version && *version) {
        int16_t x, y; uint16_t w, h; panel.getTextBounds(version, 0, 0, &x, &y, &w, &h);
        if (w < 100) text(W - w - 8, 8, version, MUTED);
    }
}
void clearPage(const char* title, const char* version) {
    panel.fillScreen(BG); top(title, version);
}
}

void OledDisplay::begin() {
    if (BOARD.pin_user_button >= 0) pinMode(BOARD.pin_user_button, INPUT_PULLUP);
    if (BOARD.pin_user_button2 >= 0) pinMode(BOARD.pin_user_button2, INPUT_PULLUP);
    pinMode(BOARD.pin_tft_power, OUTPUT);
    digitalWrite(BOARD.pin_tft_power, LOW); // VTFT_CTRL enables panel when low
    pinMode(BOARD.pin_tft_bl, OUTPUT);
    setLight(BRIGHT);
    delay(20);
    panelBus.begin(BOARD.pin_tft_scl, -1, BOARD.pin_tft_sda, BOARD.pin_tft_cs);
    panel.init(170, 320, SPI_MODE0);
    panel.setRotation(1);
    panel.setSPISpeed(20000000);
    panel.setTextWrap(false);
    panel.fillScreen(BG);
    _ready = true;
    _lastActivityMs = millis();
}
void OledDisplay::notifyActivity() {
    _lastActivityMs = millis();
    if (_ready && backlight != BRIGHT) setLight(BRIGHT);
}
void OledDisplay::service() {
    if (!_ready) return;
    uint32_t now = millis();
    uint8_t target = (uint32_t)(now - _lastActivityMs) >= DIM_AFTER_MS ? DIM : BRIGHT;
    if (target == backlight || (uint32_t)(now - brightnessTick) < 20) return;
    brightnessTick = now;
    if (backlight < target) setLight(backlight + (target - backlight < 10 ? target - backlight : 10));
    else setLight(backlight - (backlight - target < 10 ? backlight - target : 10));
}
void OledDisplay::setDisplayName(const char* n) {
    snprintf(_displayName, sizeof(_displayName), "%s", n ? n : "");
}
void OledDisplay::setRadioInfo(uint32_t f, uint8_t sf, uint32_t bw, uint8_t cr,
                               int8_t p, int16_t rssi, int16_t snr) {
    _freq_hz=f; _sf=sf; _bw_hz=bw; _cr=cr; _power_dbm=p;
    _last_rssi=rssi; _last_snr_x10=snr;
}
void OledDisplay::setStandby(bool on) { _standby = on; }
void OledDisplay::setWeather(const char* s) {
    snprintf(_weather, sizeof(_weather), "%s", s ? s : "weather unavailable");
}
static void displayClock(char* out, size_t capacity) {
    time_t now = time(nullptr); struct tm local{};
    if (now > 1700000000 && localtime_r(&now, &local)) strftime(out, capacity, "%H:%M %Z", &local);
    else snprintf(out, capacity, "NTP syncing");
}
void OledDisplay::showSplash() {
    if (!_ready) return;
    clearPage("OPENHOP  /  HELTEC VISION MASTER T190", nullptr);
    box(12, 39, 296, 94); text(28, 57, "openHop", CYAN, 4);
    text(30, 108, "SX1262 USB + Wi-Fi MODEM", WHITE, 1);
}
void OledDisplay::showStatus(uint32_t rx, uint32_t tx, const char* ssid,
                             const char* ip, const char* state, const char* ver,
                             uint16_t battery, float temperature) {
    if (!_ready) return;
    char b[72];
    const bool pageChanged = beginPage(Page::STATUS,
        _displayName[0] ? _displayName : "MODEM STATUS", ver);
    if (pageChanged) {
        box(8, 31, 304, 48); box(8, 86, 148, 72); box(164, 86, 148, 72);
        text(17,95,"RECEIVED",MUTED); text(173,95,"TRANSMITTED",MUTED);
    }
    clearField(14,36,292,24); clearField(14,61,292,16);
    snprintf(b,sizeof(b),"%s  %s",state?state:"---",_standby?"STANDBY":"ONLINE"); text(17,40,b,_standby?AMBER:GREEN,2);
    snprintf(b,sizeof(b),"%.12s  %.28s",ssid?ssid:"---",ip?ip:"---"); text(17,65,b,MUTED);
    clearField(14,108,136,42); clearField(170,108,136,42);
    snprintf(b,sizeof(b),"%lu",(unsigned long)rx); text(17,111,b,CYAN,3);
    snprintf(b,sizeof(b),"%lu",(unsigned long)tx); text(173,111,b,GREEN,3);
    char clock[20]; displayClock(clock,sizeof(clock));
    clearField(8,157,304,13);
    snprintf(b,sizeof(b),"%s  %s",clock,_weather); text(10,161,b,WHITE);
    (void)battery; (void)temperature;
}
void OledDisplay::showRadioConfig(uint32_t f,uint32_t bw,uint8_t sf,uint8_t cr,
                                  int8_t p,uint16_t sync,uint8_t pre,const char* ver) {
    if (!_ready) return;
    char b[64];
    if (!beginPage(Page::RADIO,"RADIO CONFIGURATION",ver)) return;
    box(8,31,304,126);
    snprintf(b,sizeof(b),"%.3f MHz",f/1e6); text(20,43,b,CYAN,3);
    snprintf(b,sizeof(b),"Bandwidth  %lu kHz",(unsigned long)(bw/1000)); text(20,83,b);
    snprintf(b,sizeof(b),"Spreading factor  SF%u",(unsigned)sf); text(20,101,b);
    snprintf(b,sizeof(b),"Coding 4/%u   TX power %d dBm",(unsigned)cr,(int)p); text(20,119,b);
    snprintf(b,sizeof(b),"Sync 0x%04X   Preamble %u",sync,(unsigned)pre); text(20,139,b);
}
void OledDisplay::showDiagnostics(uint32_t uptime,const char* ip,uint32_t usbIdle,
                                  uint32_t rx,uint32_t tx,uint32_t crc,
                                  uint16_t battery,float temperature,const char* ver) {
    if (!_ready) return;
    if (!graphInitialized) { graphLastRx=rx; graphLastTx=tx; graphInitialized=true; }
    uint32_t drx=rx-graphLastRx, dtx=tx-graphLastTx; graphLastRx=rx; graphLastTx=tx;
    graphRx[graphHead]=(uint8_t)(drx>15?15:drx); graphTx[graphHead]=(uint8_t)(dtx>15?15:dtx);
    graphHead=(uint8_t)((graphHead+1)%48);
    char b[72];
    const bool pageChanged = beginPage(Page::DIAGNOSTICS,"LIVE MODEM STATISTICS",ver);
    if (pageChanged) { box(8,30,184,111); box(200,30,112,111); }
    clearField(12,37,177,95); clearField(204,38,104,89);
    snprintf(b,sizeof(b),"RX %lu   TX %lu",(unsigned long)rx,(unsigned long)tx); text(16,39,b,WHITE);
    snprintf(b,sizeof(b),"CRC errors %lu",(unsigned long)crc); text(16,57,b,crc?AMBER:GREEN);
    if (_last_rssi == INT16_MIN) snprintf(b,sizeof(b),"RSSI -- dBm"); else snprintf(b,sizeof(b),"RSSI %d dBm",(int)_last_rssi); text(16,75,b,CYAN);
    if (_last_rssi == INT16_MIN) snprintf(b,sizeof(b),"SNR -- dB"); else snprintf(b,sizeof(b),"SNR %.1f dB",_last_snr_x10/10.0); text(16,91,b,CYAN);
    snprintf(b,sizeof(b),"SF%u BW%lu  %d dBm",(unsigned)_sf,(unsigned long)(_bw_hz/1000),(int)_power_dbm); text(16,107,b);
    snprintf(b,sizeof(b),"UP %lu:%02lu",(unsigned long)(uptime/3600),(unsigned long)((uptime/60)%60)); text(16,125,b,MUTED);
    if (battery == UINT16_MAX) snprintf(b,sizeof(b),"-- mV"); else snprintf(b,sizeof(b),"%u mV",battery); text(208,42,b,GREEN,2);
    if (isnan(temperature)) snprintf(b,sizeof(b),"Temp --"); else snprintf(b,sizeof(b),"Temp %.1f C",temperature); text(208,75,b);
    snprintf(b,sizeof(b),"USB idle %lus",(unsigned long)usbIdle); text(208,93,b);
    snprintf(b,sizeof(b),"Host %s",ip&&*ip?ip:"USB"); text(208,111,b,MUTED);
    if (pageChanged) box(8,147,304,17);
    clearField(10,149,300,14);
    for(uint8_t i=0;i<48;i++) { uint8_t j=(uint8_t)((graphHead+i)%48); int16_t x=13+i*6;
        int16_t rh=(int16_t)graphRx[j]*10/15, th=(int16_t)graphTx[j]*10/15;
        if(rh) panel.drawFastVLine(x,158-rh,rh,CYAN); if(th) panel.drawFastVLine(x+2,158-th,th,GREEN);
    }
    char clock[20]; displayClock(clock,sizeof(clock));
    text(12,165,"RX",CYAN); text(31,165,"TX",GREEN);
    clearField(52,164,258,12);
    snprintf(b,sizeof(b),"%s  %s",clock,_weather); text(54,165,b,WHITE);
}
void OledDisplay::showError(const char* msg) {
    if (!_ready) return;
    if (beginPage(Page::ERROR,"MODEM ERROR",nullptr)) box(8,34,304,100);
    clearField(14,45,292,76); text(18,58,msg?msg:"unknown",RED,2);
}
void OledDisplay::turnOff() {
    if (!_ready) return;
    _lastActivityMs = millis() - DIM_AFTER_MS - 1;
    setLight(DIM);
    currentPage = Page::NONE;
}
void OledDisplay::turnOn() { if (_ready) { _lastActivityMs=millis(); setLight(BRIGHT); } }
#endif
