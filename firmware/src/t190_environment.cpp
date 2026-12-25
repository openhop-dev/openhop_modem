#if defined(BOARD_HELTEC_T190)
#include "t190_environment.h"
#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoJson.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <time.h>
#include <string>

namespace T190Environment {
namespace {
portMUX_TYPE summaryMux = portMUX_INITIALIZER_UNLOCKED;
char summary[48] = "weather: waiting for Wi-Fi";
TaskHandle_t refreshTask = nullptr;
volatile bool refreshStarted = false;
uint32_t lastAttempt = 0;

esp_err_t collectResponse(esp_http_client_event_t* event) {
    if (event->event_id == HTTP_EVENT_ON_DATA && event->user_data && event->data && event->data_len > 0) {
        auto* body = static_cast<std::string*>(event->user_data);
        const size_t count = static_cast<size_t>(event->data_len);
        if (body->size() + count > 2048) return ESP_FAIL;
        body->append(static_cast<const char*>(event->data), count);
    }
    return ESP_OK;
}

bool getJson(const String& url, JsonDocument& doc) {
    std::string response;
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.event_handler = collectResponse;
    config.user_data = &response;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.timeout_ms = 5000;
    config.buffer_size = 1024;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return false;
    const esp_err_t result = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    return result == ESP_OK && status == 200 &&
           deserializeJson(doc, response) == DeserializationError::Ok;
}

void setSummary(const char* text) {
    portENTER_CRITICAL(&summaryMux);
    snprintf(summary, sizeof(summary), "%s", text ? text : "weather unavailable");
    portEXIT_CRITICAL(&summaryMux);
}

void refreshTaskMain(void*) {
    // HTTPS requests run off the radio/protocol loop; their bounded network
    // timeouts therefore cannot delay SX1262 IRQ or modem servicing.
    for (;;) {
        if (WiFi.status() != WL_CONNECTED) {
            setSummary("weather: Wi-Fi offline");
            vTaskDelay(pdMS_TO_TICKS(15000));
            continue;
        }

        JsonDocument geo;
        if (!getJson("https://ipapi.co/json/", geo)) {
            setSummary("weather: location lookup failed");
            vTaskDelay(pdMS_TO_TICKS(300000));
            continue;
        }
        const double lat = geo["latitude"] | 0.0;
        const double lon = geo["longitude"] | 0.0;
        const char* zone = geo["timezone"] | "UTC";
        const char* city = geo["city"] | "Approx. location";
        if (lat == 0.0 && lon == 0.0) {
            setSummary("weather: location unavailable");
            vTaskDelay(pdMS_TO_TICKS(300000));
            continue;
        }
        setenv("TZ", zone, 1);
        tzset();

        char url[256];
        snprintf(url, sizeof(url),
                 "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,relative_humidity_2m,precipitation,weather_code,wind_speed_10m&timezone=auto",
                 lat, lon);
        JsonDocument weather;
        if (!getJson(url, weather)) {
            setSummary("weather: forecast unavailable");
            vTaskDelay(pdMS_TO_TICKS(300000));
            continue;
        }
        JsonObject current = weather["current"].as<JsonObject>();
        const float temp = current["temperature_2m"] | NAN;
        const int humidity = current["relative_humidity_2m"] | -1;
        const float rain = current["precipitation"] | 0.0f;
        const float wind = current["wind_speed_10m"] | 0.0f;
        const int code = current["weather_code"] | -1;
        const char* condition = code == 0 ? "clear" : code <= 3 ? "cloudy" :
            code <= 48 ? "fog" : code <= 67 ? "rain" : code <= 77 ? "snow" :
            code <= 82 ? "showers" : code <= 86 ? "snow" : "storm";
        char line[48];
        snprintf(line, sizeof(line), "%.8s %.0fC %s H%d R%.0f W%.0f", city, temp, condition, humidity, rain, wind);
        setSummary(line);
        vTaskDelay(pdMS_TO_TICKS(900000));
    }
}
}

void begin() {
    configTime(0, 0, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
}

void loop() {
    if (!refreshStarted && WiFi.status() == WL_CONNECTED && millis() - lastAttempt > 10000) {
        lastAttempt = millis();
        refreshStarted = xTaskCreatePinnedToCore(refreshTaskMain, "t190-weather", 6144,
                                                  nullptr, 1, &refreshTask, 0) == pdPASS;
    }
}

void getSummary(char* out, size_t capacity) {
    if (!out || capacity == 0) return;
    portENTER_CRITICAL(&summaryMux);
    snprintf(out, capacity, "%s", summary);
    portEXIT_CRITICAL(&summaryMux);
}
}
#endif
