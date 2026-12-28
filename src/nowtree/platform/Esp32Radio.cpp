/**
 * @file Esp32Radio.cpp
 * @brief Calls ESP-NOW, and hides the differences between its versions.
 */
#include "Esp32Radio.h"

#include <WiFi.h>

#include <cstring>

#include "../internal/Os.h"

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
#include <esp_mac.h>
#else
#include <esp_system.h>
#endif

namespace nowtree {
namespace platform {
namespace {

/// Bytes of the network id at the start of each frame.
constexpr size_t kNetworkIdBytes = 4;

/// The highest channel that ESP-NOW can use in any country.
constexpr uint8_t kLastChannel = 13;

/// ESP-NOW tries again and again for a missing board, but not this long. After
/// it, the library does not wait for the result any more.
constexpr uint32_t kSendTimeoutMs = 1000;

/// Address for a frame to every board.
constexpr uint8_t kBroadcast[kMacBytes] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

/// The largest frame of this version of ESP-NOW.
#ifdef ESP_NOW_MAX_DATA_LEN_V2
constexpr size_t kMaxBytes = ESP_NOW_MAX_DATA_LEN_V2;
#else
constexpr size_t kMaxBytes = ESP_NOW_MAX_DATA_LEN;
#endif

/// The object that runs, or null. ESP-NOW does not tell its functions for whom
/// they are called, so this one global is needed. Protected by gate().
Esp32Radio* running = nullptr;

/**
 * @brief Protects the running object against events that come during end().
 * @return The mutex.
 */
internal::Mutex& gate() {
  static internal::Mutex mutex;
  return mutex;
}

/**
 * @brief Reads the network id of a frame.
 * @param data  At least 4 bytes, lowest byte first.
 * @return The id.
 */
uint32_t readNetworkId(const uint8_t* data) {
  return static_cast<uint32_t>(data[0]) | static_cast<uint32_t>(data[1]) << 8U |
         static_cast<uint32_t>(data[2]) << 16U | static_cast<uint32_t>(data[3]) << 24U;
}

#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(5, 0, 0)
/// Signal strength if the real one is not known. It is in the middle, so that
/// such a board can still be a parent.
constexpr int8_t kUnknownRssi = -70;

/// Bytes that Wi-Fi puts in front of the data of ESP-NOW: 24 bytes of the Wi-Fi
/// header, and 15 bytes of the ESP-NOW header.
constexpr size_t kAirHeaderBytes = 39;
/// Place of the receiver in the Wi-Fi header.
constexpr size_t kAirToOffset = 4;
/// Place of the sender in the Wi-Fi header.
constexpr size_t kAirFromOffset = 10;

/**
 * @brief Finds the signal strength of a frame.
 *
 * ESP-IDF 4 does not give it to the program. But the data is still in the buffer
 * of the radio, and the facts about the signal are at its start. Espressif reads
 * them in the same way in its own esp-now library.
 *
 * @param from        The board that sent the frame.
 * @param data        The data, inside the buffer.
 * @param[out] frame  Gets rssi, channel and broadcast.
 */
void readSignal(const uint8_t* from, const uint8_t* data, RadioFrame& frame) {
  const uint8_t* header = data - kAirHeaderBytes;
  if (std::memcmp(header + kAirFromOffset, from, kMacBytes) != 0) {
    // The buffer looks different from what we know. So do not trust it.
    wifi_second_chan_t second = WIFI_SECOND_CHAN_NONE;
    static_cast<void>(esp_wifi_get_channel(&frame.channel, &second));
    frame.rssi = kUnknownRssi;
    return;
  }
  wifi_pkt_rx_ctrl_t signal;
  std::memcpy(&signal, header - sizeof(signal), sizeof(signal));
  frame.rssi = static_cast<int8_t>(signal.rssi);
  frame.channel = static_cast<uint8_t>(signal.channel);
  frame.broadcast = std::memcmp(header + kAirToOffset, kBroadcast, kMacBytes) == 0;
}
#endif

}  // namespace

Esp32Radio::Esp32Radio()
    : wifiRuns_(false),
      oldAutoReconnect_(false),
      oldSleep_(WIFI_PS_NONE),
      listener_(nullptr),
      networkId_(0),
      maxFrameBytes_(0),
      channels_(0),
      sendTimer_(nullptr),
      sending_(false),
      sentAtMs_(0),
      heardOther_(false) {}

Esp32Radio::~Esp32Radio() {
  end();
  stopWifi();
}

// ---- Start and stop ----

Error Esp32Radio::startWifi() {
  {
    const internal::Lock lock(gate());
    if (running != nullptr) {
      return Error::RadioFailed;
    }
    running = this;
  }
  wifiRuns_ = true;
  oldAutoReconnect_ = WiFi.getAutoReconnect();
  oldSleep_ = WiFi.getSleep();
  // Arduino must never connect by itself. It would look for the router on other
  // channels, and the network would lose this board.
  WiFi.setAutoReconnect(false);
  // With power saving, the radio sleeps and misses frames.
  WiFi.setSleep(WIFI_PS_NONE);
  if (!WiFi.mode(WIFI_STA) || esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK ||
      esp_wifi_set_ps(WIFI_PS_NONE) != ESP_OK) {
    return Error::RadioFailed;
  }
  // The program may have used the Wi-Fi before.
  static_cast<void>(esp_wifi_disconnect());

  esp_timer_create_args_t timer = esp_timer_create_args_t();
  timer.callback = &Esp32Radio::sendTimedOut;
  timer.name = "nowtree-send";
  return esp_timer_create(&timer, &sendTimer_) == ESP_OK ? Error::Ok : Error::NoMemory;
}

void Esp32Radio::stopWifi() {
  if (!wifiRuns_) {
    return;
  }
  wifiRuns_ = false;
  if (sendTimer_ != nullptr) {
    static_cast<void>(esp_timer_stop(sendTimer_));
    static_cast<void>(esp_timer_delete(sendTimer_));
    sendTimer_ = nullptr;
  }
  WiFi.mode(WIFI_OFF);
  WiFi.setSleep(oldSleep_);
  WiFi.setAutoReconnect(oldAutoReconnect_);
  const internal::Lock lock(gate());
  running = nullptr;
}

Error Esp32Radio::begin(const RadioSettings& settings, IRadioListener& listener) {
  if (!wifiRuns_ || listener_ != nullptr) {
    return Error::RadioFailed;
  }
  if (settings.maxFrameBytes > kMaxBytes) {
    return Error::NotSupported;
  }
  // false: use exactly these rules, and not those that a router announces.
  if (esp_wifi_set_country_code(settings.countryCode, false) != ESP_OK) {
    return Error::NotSupported;
  }
  wifi_country_t country = wifi_country_t();
  if (esp_wifi_get_country(&country) != ESP_OK) {
    return Error::RadioFailed;
  }
  channels_ = 0;
  for (unsigned i = 0; i < country.nchan; ++i) {
    const unsigned channel = country.schan + i;
    if (channel >= 1 && channel <= kLastChannel) {
      channels_ = static_cast<uint16_t>(channels_ | 1U << channel);
    }
  }
  // The unit of ESP-IDF is a quarter of a dBm.
  if (settings.txPowerDbm != kMaxTxPower &&
      esp_wifi_set_max_tx_power(static_cast<int8_t>(settings.txPowerDbm * 4)) != ESP_OK) {
    return Error::NotSupported;
  }
  if (settings.channel > kLastChannel || (channels_ >> settings.channel & 1U) == 0) {
    return Error::NotSupported;
  }
  if (esp_wifi_set_channel(settings.channel, WIFI_SECOND_CHAN_NONE) != ESP_OK ||
      esp_now_init() != ESP_OK) {
    return Error::RadioFailed;
  }
  peers_.clear();
  sending_ = false;
  heardOther_ = false;
  {
    const internal::Lock lock(gate());
    networkId_ = settings.networkId;
    maxFrameBytes_ = settings.maxFrameBytes;
    listener_ = &listener;
  }
  if (!addPeer(kBroadcast) || esp_now_register_recv_cb(&Esp32Radio::received) != ESP_OK ||
      esp_now_register_send_cb(&Esp32Radio::sent) != ESP_OK) {
    end();
    return Error::RadioFailed;
  }
  return Error::Ok;
}

void Esp32Radio::end() {
  if (listener_ == nullptr) {
    return;
  }
  {
    // After this block no event can reach the listener any more.
    const internal::Lock lock(gate());
    listener_ = nullptr;
  }
  static_cast<void>(esp_timer_stop(sendTimer_));
  static_cast<void>(esp_now_unregister_recv_cb());
  static_cast<void>(esp_now_unregister_send_cb());
  static_cast<void>(esp_now_deinit());
  sending_ = false;
}

// ---- Address and channel ----

MacAddress Esp32Radio::address() const {
  MacAddress address = MacAddress();
  if (!wifiRuns_ || esp_wifi_get_mac(WIFI_IF_STA, address.bytes) != ESP_OK) {
    static_cast<void>(esp_read_mac(address.bytes, ESP_MAC_WIFI_STA));
  }
  return address;
}

Error Esp32Radio::setChannel(uint8_t channel) {
  if (listener_ == nullptr) {
    return Error::NotRunning;
  }
  if (channel > kLastChannel || (channels_ >> channel & 1U) == 0) {
    return Error::InvalidArgument;
  }
  return esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE) == ESP_OK ? Error::Ok
                                                                        : Error::RadioFailed;
}

uint8_t Esp32Radio::channel() const {
  uint8_t channel = 0;
  wifi_second_chan_t second = WIFI_SECOND_CHAN_NONE;
  if (listener_ == nullptr || esp_wifi_get_channel(&channel, &second) != ESP_OK) {
    return 0;
  }
  return channel;
}

// ---- Send ----

bool Esp32Radio::addPeer(const uint8_t* address) {
  esp_now_peer_info_t peer = esp_now_peer_info_t();
  std::memcpy(peer.peer_addr, address, kMacBytes);
  peer.channel = 0;  // The present channel.
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = false;  // The library encrypts the data itself.
  const esp_err_t result = esp_now_add_peer(&peer);
  return result == ESP_OK || result == ESP_ERR_ESPNOW_EXIST;
}

Error Esp32Radio::send(const MacAddress& to, const uint8_t* data, size_t size) {
  if (listener_ == nullptr) {
    return Error::NotRunning;
  }
  if (sending_) {
    return Error::QueueFull;
  }
  const internal::PeerList::Change change = peers_.use(to);
  if (change.remove) {
    static_cast<void>(esp_now_del_peer(change.removed.bytes));
  }
  if (change.add && !addPeer(to.bytes)) {
    peers_.forget(to);
    return Error::RadioFailed;
  }
  return transmit(to.bytes, data, size);
}

Error Esp32Radio::broadcast(const uint8_t* data, size_t size) {
  return transmit(kBroadcast, data, size);
}

Error Esp32Radio::transmit(const uint8_t* address, const uint8_t* data, size_t size) {
  if (listener_ == nullptr) {
    return Error::NotRunning;
  }
  if (size > maxFrameBytes_) {
    return Error::PayloadTooLarge;
  }
  if (sending_) {
    return Error::QueueFull;
  }
  sentAtMs_ = internal::osNowMs();
  sending_ = true;
  // Without this timer, one lost event of ESP-NOW would stop the board forever.
  static_cast<void>(esp_timer_stop(sendTimer_));
  static_cast<void>(esp_timer_start_once(sendTimer_, kSendTimeoutMs * 1000ULL));
  if (esp_now_send(address, data, size) != ESP_OK) {
    sending_ = false;
    static_cast<void>(esp_timer_stop(sendTimer_));
    return Error::RadioFailed;
  }
  return Error::Ok;
}

void Esp32Radio::finishSend(bool delivered) {
  const internal::Lock lock(gate());
  if (running == nullptr || running->listener_ == nullptr || !running->sending_.exchange(false)) {
    return;
  }
  static_cast<void>(esp_timer_stop(running->sendTimer_));
  running->listener_->onSendDone(delivered);
}

void Esp32Radio::sendTimedOut(void* argument) {
  static_cast<void>(argument);
  {
    const internal::Lock lock(gate());
    // The timer can fire at the moment when the next send starts.
    if (running == nullptr || internal::osNowMs() - running->sentAtMs_ < kSendTimeoutMs) {
      return;
    }
  }
  finishSend(false);
}

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)
void Esp32Radio::sent(const esp_now_send_info_t* info, esp_now_send_status_t status) {
  static_cast<void>(info);
#else
void Esp32Radio::sent(const uint8_t* to, esp_now_send_status_t status) {
  static_cast<void>(to);
#endif
  finishSend(status == ESP_NOW_SEND_SUCCESS);
}

// ---- Receive ----

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
void Esp32Radio::received(const esp_now_recv_info_t* info, const uint8_t* data, int size) {
  if (info == nullptr || info->src_addr == nullptr || info->des_addr == nullptr ||
      info->rx_ctrl == nullptr || size < static_cast<int>(kNetworkIdBytes)) {
    return;
  }
  RadioFrame frame = RadioFrame();
  std::memcpy(frame.from.bytes, info->src_addr, kMacBytes);
  frame.rssi = static_cast<int8_t>(info->rx_ctrl->rssi);
  frame.channel = static_cast<uint8_t>(info->rx_ctrl->channel);
  frame.broadcast = std::memcmp(info->des_addr, kBroadcast, kMacBytes) == 0;
#else
void Esp32Radio::received(const uint8_t* from, const uint8_t* data, int size) {
  if (size < static_cast<int>(kNetworkIdBytes)) {
    return;
  }
  RadioFrame frame = RadioFrame();
  std::memcpy(frame.from.bytes, from, kMacBytes);
  readSignal(from, data, frame);
#endif
  frame.data = data;
  frame.size = static_cast<size_t>(size);
  deliver(frame);
}

void Esp32Radio::deliver(const RadioFrame& frame) {
  const internal::Lock lock(gate());
  if (running == nullptr || running->listener_ == nullptr) {
    return;
  }
  // Drop foreign frames here, so that they never wake the library.
  if (readNetworkId(frame.data) != running->networkId_) {
    running->heardOther_ = true;
    return;
  }
  if (frame.size <= running->maxFrameBytes_) {
    running->listener_->onFrame(frame);
  }
}

}  // namespace platform
}  // namespace nowtree
