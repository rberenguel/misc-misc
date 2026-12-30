// Minimal deep-sleep stub for the secondary ESP32-U4WDH audio MCU on the
// Waveshare ESP32-S3-Knob-Touch-LCD-1.8. Shuts down BT/Wi-Fi and enters
// indefinite deep sleep (~10 uA) for multi-day battery standby.
#include <Arduino.h>
#include <esp_bt.h>
#include <esp_sleep.h>
#include <esp_wifi.h>

void setup() {
    esp_wifi_stop();
    esp_bt_controller_disable();
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_deep_sleep_start();
}

void loop() {}
