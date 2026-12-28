/**
 * @file Esp32Platform.cpp
 * @brief Puts the ready parts for ESP32 boards together.
 */
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <new>

#include "../internal/MeshCore.h"
#include "../internal/Platform.h"
#include "Esp32Radio.h"
#include "Esp32RouterLink.h"
#include "MbedtlsCrypto.h"
#include "NvsStorage.h"

namespace nowtree {
namespace platform {
namespace {

/**
 * @brief The timer of the board.
 */
class Esp32Clock : public IClock {
 public:
  uint64_t nowMs() const override { return static_cast<uint64_t>(esp_timer_get_time()) / 1000U; }
};

/**
 * @brief The random generator of the chip.
 */
class Esp32Random : public IRandom {
 public:
  uint32_t next() override { return esp_random(); }
};

/// Lets other tasks run during a long calculation. The watchdog of the board
/// restarts it if one task works for 5 seconds without a break.
void shortBreak() {
  vTaskDelay(1);
}

/**
 * @brief The ready parts. A part that the user replaced is not started.
 */
class Esp32Platform : public internal::IPlatform {
 public:
  /// Creates all parts. None of them does anything yet.
  Esp32Platform() : router_(radio_), crypto_(&shortBreak), hasRouter_(false) {}

  Error begin(const CommonConfig& config, const WifiConfig* wifi, internal::IPlatformHost& host,
              internal::CoreParts& parts, internal::IRouterLink*& router) override {
    const PlatformConfig& own = config.platform;
    parts.radio = own.radio != nullptr ? own.radio : &radio_;
    parts.storage = own.storage != nullptr ? own.storage : &storage_;
    parts.crypto = own.crypto != nullptr ? own.crypto : &crypto_;
    parts.clock = own.clock != nullptr ? own.clock : &clock_;
    parts.random = own.random != nullptr ? own.random : &random_;
    router = nullptr;
    if (own.radio != nullptr) {
      if (wifi != nullptr) {
        host.note(LogLevel::Error, "A root with its own radio cannot use wifi.ssid.");
        return Error::NotSupported;
      }
      return Error::Ok;
    }
    const Error error = radio_.startWifi();
    if (error == Error::Ok && wifi != nullptr) {
      router_.begin(*wifi, *parts.clock, host);
      hasRouter_ = true;
      router = &router_;
    }
    return error;
  }

  void end() override {
    hasRouter_ = false;
    router_.end();
    radio_.end();
    radio_.stopWifi();
  }

  bool heardOtherNetwork() override { return radio_.heardOtherNetwork(); }

  void service(internal::MeshCore& core) override {
    if (hasRouter_) {
      router_.service(core);
    }
  }

  uint64_t nextServiceMs() const override {
    return hasRouter_ ? router_.nextServiceMs() : internal::kNever;
  }

 private:
  Esp32Radio radio_;        ///< ESP-NOW.
  Esp32RouterLink router_;  ///< The Wi-Fi connection.
  NvsStorage storage_;      ///< Flash memory.
  MbedtlsCrypto crypto_;    ///< Encryption.
  Esp32Clock clock_;        ///< Time.
  Esp32Random random_;      ///< Random numbers.
  bool hasRouter_;          ///< True if router_ is used.
};

}  // namespace
}  // namespace platform

namespace internal {

IPlatform* makePlatform() {
  return new (std::nothrow) platform::Esp32Platform;
}

}  // namespace internal
}  // namespace nowtree
