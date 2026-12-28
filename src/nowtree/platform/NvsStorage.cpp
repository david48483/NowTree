/**
 * @file NvsStorage.cpp
 * @brief Reads and writes values in the NVS partition.
 */
#include "NvsStorage.h"

#include <nvs_flash.h>

namespace nowtree {
namespace platform {

NvsStorage::~NvsStorage() {
  if (isOpen_) {
    nvs_close(handle_);
  }
}

bool NvsStorage::open() {
  if (!isOpen_) {
    // Arduino has done this already. Then the call does nothing. If the
    // partition is damaged, the library does not erase it, because the program
    // can have its own values there.
    isOpen_ = nvs_flash_init() == ESP_OK && nvs_open(space_, NVS_READWRITE, &handle_) == ESP_OK;
  }
  return isOpen_;
}

Error NvsStorage::read(const char* key, void* data, size_t capacity, size_t& size) {
  size = 0;
  if (!open()) {
    return Error::StorageFailed;
  }
  size_t found = capacity;
  switch (nvs_get_blob(handle_, key, data, &found)) {
    case ESP_OK:
      size = found;
      return Error::Ok;
    case ESP_ERR_NVS_NOT_FOUND:
      return Error::Ok;
    case ESP_ERR_NVS_INVALID_LENGTH:
      return Error::PayloadTooLarge;
    default:
      return Error::StorageFailed;
  }
}

Error NvsStorage::write(const char* key, const void* data, size_t size) {
  return open() && nvs_set_blob(handle_, key, data, size) == ESP_OK && nvs_commit(handle_) == ESP_OK
             ? Error::Ok
             : Error::StorageFailed;
}

Error NvsStorage::remove(const char* key) {
  if (!open()) {
    return Error::StorageFailed;
  }
  const esp_err_t result = nvs_erase_key(handle_, key);
  if (result == ESP_ERR_NVS_NOT_FOUND) {
    return Error::Ok;
  }
  return result == ESP_OK && nvs_commit(handle_) == ESP_OK ? Error::Ok : Error::StorageFailed;
}

}  // namespace platform
}  // namespace nowtree
