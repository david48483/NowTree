/**
 * @file IdfWifi.cpp
 * @brief Esp32Wifi for programs that have only ESP-IDF.
 */
#ifndef ARDUINO

#include <esp_event.h>
#include <esp_wifi_default.h>
#include <nvs_flash.h>

#include <cstring>

#include "Esp32Wifi.h"

namespace nowtree {
namespace platform {
namespace {

/// Arduino also stays at least this long on a channel.
constexpr uint32_t kShortestScanMs = 100;

/// Gets the events, or null before the first listen().
Esp32Wifi::Listener listener = nullptr;

/**
 * @brief Called by ESP-IDF for each event.
 * @param argument  Not used.
 * @param base      WIFI_EVENT or IP_EVENT.
 * @param id        The event.
 * @param data      Facts about the event.
 */
void systemEvent(void* argument, esp_event_base_t base, int32_t id, void* data) {
  static_cast<void>(argument);
  if (base == IP_EVENT) {
    listener(Esp32Wifi::Event::HasAddress, 0);
  } else if (id == WIFI_EVENT_SCAN_DONE) {
    listener(Esp32Wifi::Event::ScanDone, 0);
  } else if (id == WIFI_EVENT_STA_CONNECTED) {
    listener(Esp32Wifi::Event::Joined, 0);
  } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
    listener(Esp32Wifi::Event::Disconnected,
             static_cast<const wifi_event_sta_disconnected_t*>(data)->reason);
  }
}

/**
 * @brief Makes the network interface that gets an address from the router.
 *
 * ESP-IDF has one function for all of this, but it restarts the board if there
 * is not enough memory.
 *
 * @return The interface, or null.
 */
esp_netif_t* makeNetif() {
  const esp_netif_config_t config = ESP_NETIF_DEFAULT_WIFI_STA();
  esp_netif_t* netif = esp_netif_new(&config);
  if (netif == nullptr) {
    return nullptr;
  }
  if (esp_netif_attach_wifi_station(netif) != ESP_OK) {
    esp_netif_destroy(netif);
    return nullptr;
  }
  if (esp_wifi_set_default_wifi_sta_handlers() != ESP_OK) {
    esp_netif_destroy_default_wifi(netif);
    return nullptr;
  }
  return netif;
}

}  // namespace

Esp32Wifi::Esp32Wifi() : netif_(nullptr), ownsDriver_(false), oldSleep_(WIFI_PS_NONE) {}

bool Esp32Wifi::start() {
  // The program may have done some of these steps already. That is fine.
  const bool hasFlash = nvs_flash_init() == ESP_OK;
  if (esp_netif_init() != ESP_OK) {
    return false;
  }
  const esp_err_t loop = esp_event_loop_create_default();
  if (loop != ESP_OK && loop != ESP_ERR_INVALID_STATE) {
    return false;
  }
  if (esp_netif_get_handle_from_ifkey("WIFI_STA_DEF") == nullptr) {
    netif_ = makeNetif();
    if (netif_ == nullptr) {
      return false;
    }
  }
  wifi_mode_t mode = WIFI_MODE_NULL;
  if (esp_wifi_get_mode(&mode) == ESP_ERR_WIFI_NOT_INIT) {
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    // The driver does not start if it should use a flash memory that is damaged.
    config.nvs_enable = hasFlash ? 1 : 0;
    if (esp_wifi_init(&config) != ESP_OK) {
      return false;
    }
    ownsDriver_ = true;
  } else {
    static_cast<void>(esp_wifi_get_ps(&oldSleep_));
  }
  // With power saving, the radio sleeps and misses frames.
  return esp_wifi_set_storage(WIFI_STORAGE_RAM) == ESP_OK &&
         esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK && esp_wifi_start() == ESP_OK &&
         esp_wifi_set_ps(WIFI_PS_NONE) == ESP_OK;
}

void Esp32Wifi::stop() {
  static_cast<void>(esp_wifi_stop());
  if (ownsDriver_) {
    static_cast<void>(esp_wifi_deinit());
    ownsDriver_ = false;
  } else {
    static_cast<void>(esp_wifi_set_ps(oldSleep_));
  }
  if (netif_ != nullptr) {
    esp_netif_destroy_default_wifi(netif_);
    netif_ = nullptr;
  }
}

void Esp32Wifi::listen(Listener function) {
  if (listener != nullptr) {
    return;
  }
  listener = function;
  static_cast<void>(
      esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &systemEvent, nullptr));
  static_cast<void>(
      esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &systemEvent, nullptr));
}

bool Esp32Wifi::startScan(const char* name, uint8_t channel, uint32_t longestMs) {
  wifi_scan_config_t config = wifi_scan_config_t();
  // ESP-IDF does not change the name. It only forgot to say so before version 6.
  config.ssid = reinterpret_cast<uint8_t*>(const_cast<char*>(name));
  config.channel = channel;
  config.show_hidden = true;
  config.scan_type = WIFI_SCAN_TYPE_ACTIVE;
  config.scan_time.active.min = kShortestScanMs;
  config.scan_time.active.max = longestMs;
  return esp_wifi_scan_start(&config, false) == ESP_OK;
}

bool Esp32Wifi::findRouter(const char* name, uint8_t channel, uint8_t (&id)[kMacBytes]) {
  int best = INT32_MIN;
  bool found = false;
  // Each call gives one result and frees its memory.
  wifi_ap_record_t record = wifi_ap_record_t();
  while (esp_wifi_scan_get_ap_record(&record) == ESP_OK) {
    // A strong router can be heard on the next channel too.
    if (record.primary == channel && record.rssi > best &&
        std::strncmp(reinterpret_cast<const char*>(record.ssid), name, sizeof(record.ssid)) == 0) {
      best = record.rssi;
      std::memcpy(id, record.bssid, kMacBytes);
      found = true;
    }
  }
  return found;
}

void Esp32Wifi::clearScan() {
  static_cast<void>(esp_wifi_clear_ap_list());
}

}  // namespace platform
}  // namespace nowtree

#endif
