/**
 * @file Esp32RouterLink.cpp
 * @brief Looks for the router, connects, and notices when it is gone.
 *
 * The scan uses the functions of Arduino, because Arduino takes the results of
 * every scan for itself. The connection uses ESP-IDF, because it must stay on
 * one channel and with one router.
 */
#include "Esp32RouterLink.h"

#include <esp_wifi.h>

#include <cstring>

#include "../internal/MeshCore.h"
#include "../internal/Os.h"

namespace nowtree {
namespace platform {
namespace {

using internal::kNever;

/// Longest time of a look on one channel. Routers answer within some
/// milliseconds, but Arduino always stays at least 100.
constexpr uint32_t kLookMs = 120;

/// Longest time until the router gives this board an address.
constexpr uint64_t kConnectMs = 15000;

/// Longest time until the Wi-Fi has closed a connection.
constexpr uint64_t kLeaveMs = 300;

/// Bit in events_: a scan ended.
constexpr uint32_t kScanDone = 1U << 0U;
/// Bit in events_: the router accepted this board.
constexpr uint32_t kJoined = 1U << 1U;
/// Bit in events_: this board has an address.
constexpr uint32_t kHasAddress = 1U << 2U;
/// Bit in events_: there is no connection any more.
constexpr uint32_t kDisconnected = 1U << 3U;

/// The link that listens, or null. Protected by gate().
Esp32RouterLink* listening = nullptr;

/// True after wifiEvent() was registered. Protected by gate().
bool isRegistered = false;

/**
 * @brief Protects the listening link against events that come during end().
 * @return The mutex.
 */
internal::Mutex& gate() {
  static internal::Mutex mutex;
  return mutex;
}

/**
 * @brief Copies a text and fills the rest with zeros.
 * @tparam Size        Size of the target.
 * @param text         The text. It must be shorter than the target.
 * @param[out] target  Gets the text.
 */
template <size_t Size>
void copyText(const std::string& text, char (&target)[Size]) {
  std::memset(target, 0, Size);
  std::memcpy(target, text.data(), text.size() < Size ? text.size() : Size - 1);
}

}  // namespace

Esp32RouterLink::Esp32RouterLink(Esp32Radio& radio)
    : radio_(radio),
      clock_(nullptr),
      host_(nullptr),
      ssid_(),
      password_(),
      events_(0),
      reason_(0),
      state_(State::Idle),
      channel_(0),
      dueMs_(kNever),
      looking_(false),
      lookFailed_(false),
      lookChannel_(0),
      channelBefore_(0),
      hasRouterId_(false),
      routerId_() {}

void Esp32RouterLink::begin(const WifiConfig& wifi, IClock& clock, internal::IPlatformHost& host) {
  copyText(wifi.ssid, ssid_);
  copyText(wifi.password, password_);
  clock_ = &clock;
  host_ = &host;
  const internal::Lock lock(gate());
  listening = this;
  if (!isRegistered) {
    // It stays registered forever. Arduino 2 has no safe way to remove a
    // function while events arrive.
    isRegistered = true;
    WiFi.onEvent(&Esp32RouterLink::wifiEvent, ARDUINO_EVENT_WIFI_SCAN_DONE);
    WiFi.onEvent(&Esp32RouterLink::wifiEvent, ARDUINO_EVENT_WIFI_STA_CONNECTED);
    WiFi.onEvent(&Esp32RouterLink::wifiEvent, ARDUINO_EVENT_WIFI_STA_GOT_IP);
    WiFi.onEvent(&Esp32RouterLink::wifiEvent, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  }
}

void Esp32RouterLink::end() {
  if (host_ == nullptr) {
    return;
  }
  {
    const internal::Lock lock(gate());
    listening = nullptr;
  }
  host_ = nullptr;
  WiFi.scanDelete();
  // The compiler may remove a normal memset() here.
  volatile char* secret = password_;
  for (size_t i = 0; i < sizeof(password_); ++i) {
    secret[i] = '\0';
  }
}

void Esp32RouterLink::wifiEvent(arduino_event_t* event) {
  const internal::Lock lock(gate());
  if (listening == nullptr) {
    return;
  }
  uint32_t bit = 0;
  switch (event->event_id) {
    case ARDUINO_EVENT_WIFI_SCAN_DONE:
      bit = kScanDone;
      break;
    case ARDUINO_EVENT_WIFI_STA_CONNECTED:
      bit = kJoined;
      break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
      bit = kHasAddress;
      break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      listening->reason_ = event->event_info.wifi_sta_disconnected.reason;
      bit = kDisconnected;
      break;
    default:
      return;
  }
  listening->events_.fetch_or(bit);
  listening->host_->wake();
}

// ---- Look ----

void Esp32RouterLink::lookOn(uint8_t channel) {
  channelBefore_ = radio_.channel();
  lookChannel_ = channel;
  looking_ = true;
  hasRouterId_ = false;
  events_.fetch_and(~kScanDone);
  // true: do not wait, and also find a router that hides its name.
  if (WiFi.scanNetworks(true, true, false, kLookMs, channel, ssid_) == WIFI_SCAN_FAILED) {
    // Most of the time, the Wi-Fi still tries to connect.
    static_cast<void>(esp_wifi_disconnect());
    lookFailed_ = true;
    dueMs_ = 0;
  }
}

bool Esp32RouterLink::findRouter() {
  const int16_t count = WiFi.scanComplete();
  int32_t best = INT32_MIN;
  for (int16_t i = 0; i < count; ++i) {
    const uint8_t index = static_cast<uint8_t>(i);
    const uint8_t* id = WiFi.BSSID(index);
    // A strong router can be heard on the next channel too.
    if (id != nullptr && WiFi.channel(index) == lookChannel_ && WiFi.RSSI(index) > best &&
        WiFi.SSID(index) == ssid_) {
      best = WiFi.RSSI(index);
      std::memcpy(routerId_, id, sizeof(routerId_));
      hasRouterId_ = true;
    }
  }
  return hasRouterId_;
}

void Esp32RouterLink::finishLook(internal::MeshCore& core) {
  const bool found = !lookFailed_ && findRouter();
  looking_ = false;
  lookFailed_ = false;
  dueMs_ = kNever;
  WiFi.scanDelete();
  static_cast<void>(radio_.setChannel(channelBefore_));
  core.routerLookDone(found);
}

// ---- Connection ----

void Esp32RouterLink::connect(uint8_t channel) {
  channel_ = channel;
  looking_ = false;
  state_ = State::Connecting;
  events_.fetch_and(~(kJoined | kHasAddress | kDisconnected));
  reason_ = 0;
  dueMs_ = clock_->nowMs() + kConnectMs;

  wifi_config_t config = wifi_config_t();
  std::memcpy(config.sta.ssid, ssid_, sizeof(config.sta.ssid));
  std::memcpy(config.sta.password, password_, sizeof(config.sta.password));
  config.sta.scan_method = WIFI_FAST_SCAN;
  config.sta.channel = channel;
  if (hasRouterId_ && lookChannel_ == channel) {
    // Several routers can have the same name. Use the one on our channel.
    config.sta.bssid_set = true;
    std::memcpy(config.sta.bssid, routerId_, sizeof(config.sta.bssid));
  }
  config.sta.threshold.authmode = password_[0] == '\0' ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
  config.sta.pmf_cfg.capable = true;
  config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
  if (esp_wifi_set_config(WIFI_IF_STA, &config) != ESP_OK || esp_wifi_connect() != ESP_OK) {
    dueMs_ = 0;  // service() reports the failure.
  }
}

void Esp32RouterLink::disconnect() {
  state_ = State::Idle;
  looking_ = false;
  lookFailed_ = false;
  dueMs_ = kNever;
  static_cast<void>(esp_wifi_disconnect());
}

void Esp32RouterLink::leave(State next) {
  state_ = next;
  dueMs_ = clock_->nowMs() + kLeaveMs;
  // Also after a disconnect. Arduino always tries one more time by itself after
  // the first failure, and this stops it.
  static_cast<void>(esp_wifi_disconnect());
}

void Esp32RouterLink::explainFailure() {
  switch (reason_) {
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
      host_->note(LogLevel::Error, "The router refused this board. Check wifi.password.");
      break;
    default:
      host_->note(LogLevel::Warning, "The connection to the router failed. The root tries again.");
      break;
  }
}

void Esp32RouterLink::service(internal::MeshCore& core) {
  if (looking_) {
    if (lookFailed_ || (events_.fetch_and(~kScanDone) & kScanDone) != 0) {
      finishLook(core);
    }
    return;
  }
  const uint32_t events = events_.exchange(0);
  const bool isLate = clock_->nowMs() >= dueMs_;
  const bool isDisconnected = (events & kDisconnected) != 0;
  switch (state_) {
    case State::Idle:
      if ((events & kJoined) != 0) {
        // Nobody asked for this connection. See leave().
        static_cast<void>(esp_wifi_disconnect());
      }
      break;
    case State::Connecting:
      if (isDisconnected || isLate) {
        explainFailure();
        leave(State::Failing);
      } else if ((events & kHasAddress) != 0) {
        if (radio_.channel() != channel_) {
          leave(State::Failing);
          break;
        }
        state_ = State::Connected;
        dueMs_ = kNever;
        core.routerConnectDone(true);
      }
      break;
    case State::Connected:
      // A router can take its boards along to another channel. Then the
      // connection still works, but the network would stay behind. So close it,
      // and let the core move everyone together. No event tells about this in
      // ESP-IDF 4. But the core has work in every round, and then we look.
      if (isDisconnected || radio_.channel() != channel_) {
        leave(State::Losing);
      }
      break;
    case State::Failing:
    case State::Losing:
      if (isDisconnected || isLate) {
        const bool wasConnected = state_ == State::Losing;
        state_ = State::Idle;
        dueMs_ = kNever;
        static_cast<void>(radio_.setChannel(channel_));
        if (wasConnected) {
          core.routerLost();
        } else {
          core.routerConnectDone(false);
        }
      }
      break;
  }
}

}  // namespace platform
}  // namespace nowtree
