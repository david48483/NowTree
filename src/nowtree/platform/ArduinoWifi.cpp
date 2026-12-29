/**
 * @file ArduinoWifi.cpp
 * @brief Esp32Wifi for programs with Arduino.
 */
#ifdef ARDUINO

#include <WiFi.h>

#include <cstring>

#include "Esp32Wifi.h"

namespace nowtree {
namespace platform {
namespace {

/// Gets the events, or null before the first listen().
Esp32Wifi::Listener listener = nullptr;

/**
 * @brief Called by Arduino for each Wi-Fi event.
 * @param event  The event.
 */
void wifiEvent(arduino_event_t* event) {
  switch (event->event_id) {
    case ARDUINO_EVENT_WIFI_SCAN_DONE:
      listener(Esp32Wifi::Event::ScanDone, 0);
      break;
    case ARDUINO_EVENT_WIFI_STA_CONNECTED:
      listener(Esp32Wifi::Event::Joined, 0);
      break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
      listener(Esp32Wifi::Event::HasAddress, 0);
      break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      listener(Esp32Wifi::Event::Disconnected, event->event_info.wifi_sta_disconnected.reason);
      break;
    default:
      break;
  }
}

}  // namespace

Esp32Wifi::Esp32Wifi() : oldAutoReconnect_(false), oldSleep_(WIFI_PS_NONE) {}

bool Esp32Wifi::start() {
  oldAutoReconnect_ = WiFi.getAutoReconnect();
  oldSleep_ = WiFi.getSleep();
  // Arduino must never connect by itself. It would look for the router on other
  // channels, and the network would lose this board.
  WiFi.setAutoReconnect(false);
  // With power saving, the radio sleeps and misses frames.
  WiFi.setSleep(WIFI_PS_NONE);
  return WiFi.mode(WIFI_STA) && esp_wifi_set_storage(WIFI_STORAGE_RAM) == ESP_OK &&
         esp_wifi_set_ps(WIFI_PS_NONE) == ESP_OK;
}

void Esp32Wifi::stop() {
  WiFi.mode(WIFI_OFF);
  WiFi.setSleep(oldSleep_);
  WiFi.setAutoReconnect(oldAutoReconnect_);
}

void Esp32Wifi::listen(Listener function) {
  if (listener != nullptr) {
    return;
  }
  // It stays registered forever. Arduino 2 has no safe way to remove a
  // function while events arrive.
  listener = function;
  WiFi.onEvent(&wifiEvent, ARDUINO_EVENT_WIFI_SCAN_DONE);
  WiFi.onEvent(&wifiEvent, ARDUINO_EVENT_WIFI_STA_CONNECTED);
  WiFi.onEvent(&wifiEvent, ARDUINO_EVENT_WIFI_STA_GOT_IP);
  WiFi.onEvent(&wifiEvent, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
}

bool Esp32Wifi::startScan(const char* name, uint8_t channel, uint32_t longestMs) {
  // true: do not wait, and also find a router that hides its name.
  return WiFi.scanNetworks(true, true, false, longestMs, channel, name) != WIFI_SCAN_FAILED;
}

bool Esp32Wifi::findRouter(const char* name, uint8_t channel, uint8_t (&id)[kMacBytes]) {
  const int16_t count = WiFi.scanComplete();
  int32_t best = INT32_MIN;
  bool found = false;
  for (int16_t i = 0; i < count; ++i) {
    const uint8_t index = static_cast<uint8_t>(i);
    const uint8_t* address = WiFi.BSSID(index);
    // A strong router can be heard on the next channel too.
    if (address != nullptr && WiFi.channel(index) == channel && WiFi.RSSI(index) > best &&
        WiFi.SSID(index) == name) {
      best = WiFi.RSSI(index);
      std::memcpy(id, address, kMacBytes);
      found = true;
    }
  }
  return found;
}

void Esp32Wifi::clearScan() {
  WiFi.scanDelete();
}

}  // namespace platform
}  // namespace nowtree

#endif
