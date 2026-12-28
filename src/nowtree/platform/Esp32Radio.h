/**
 * @file Esp32Radio.h
 * @brief The default radio of the library: ESP-NOW.
 *
 * It also starts and stops the Wi-Fi of the board, because ESP-NOW is a part of
 * it. It does not connect to a router, see Esp32RouterLink.h for that.
 */
#pragma once

#include <esp_idf_version.h>
#include <esp_now.h>
#include <esp_timer.h>
#include <esp_wifi.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "../Interfaces.h"
#include "../internal/PeerList.h"

namespace nowtree {
namespace platform {

/**
 * @brief IRadio with ESP-NOW.
 *
 * ESP-NOW has one receive function for the whole board. So only one object can
 * run at a time, and a program that uses ESP-NOW by itself cannot use the
 * library at the same moment.
 */
class Esp32Radio : public IRadio {
 public:
  /// Creates an object that does not run.
  Esp32Radio();
  ~Esp32Radio() override;
  Esp32Radio(const Esp32Radio&) = delete;             ///< Not allowed: ESP-NOW points to it.
  Esp32Radio& operator=(const Esp32Radio&) = delete;  ///< Not allowed: ESP-NOW points to it.
  Esp32Radio(Esp32Radio&&) = delete;                  ///< Not allowed: ESP-NOW points to it.
  Esp32Radio& operator=(Esp32Radio&&) = delete;       ///< Not allowed: ESP-NOW points to it.

  /**
   * @brief Starts the Wi-Fi of the board, without a connection. Call it before begin().
   *
   * The random generator of the chip is good only while the Wi-Fi runs. The
   * library needs it before it calls begin().
   *
   * @return Error::Ok           The Wi-Fi runs.
   * @return Error::RadioFailed  It did not start, or another object uses it.
   * @return Error::NoMemory     There is not enough free memory.
   */
  Error startWifi();

  /// Stops the Wi-Fi. It is safe to call this when it does not run.
  void stopWifi();

  /**
   * @brief Tells if frames of another network arrived since the last call.
   * @return true if there were some.
   */
  bool heardOtherNetwork() { return heardOther_.exchange(false); }

  Error begin(const RadioSettings& settings, IRadioListener& listener) override;
  void end() override;
  MacAddress address() const override;
  uint16_t allowedChannels() const override { return channels_; }
  Error setChannel(uint8_t channel) override;
  uint8_t channel() const override;
  Error send(const MacAddress& to, const uint8_t* data, size_t size) override;
  Error broadcast(const uint8_t* data, size_t size) override;

 private:
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
  /**
   * @brief Called by ESP-NOW for each frame.
   * @param info  Address and signal.
   * @param data  The bytes.
   * @param size  Number of bytes.
   */
  static void received(const esp_now_recv_info_t* info, const uint8_t* data, int size);
#else
  /**
   * @brief Called by ESP-NOW for each frame.
   * @param from  The board that sent it.
   * @param data  The bytes.
   * @param size  Number of bytes.
   */
  static void received(const uint8_t* from, const uint8_t* data, int size);
#endif

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)
  /**
   * @brief Called by ESP-NOW after each send.
   * @param info    Not used.
   * @param status  The result.
   */
  static void sent(const esp_now_send_info_t* info, esp_now_send_status_t status);
#else
  /**
   * @brief Called by ESP-NOW after each send.
   * @param to      Not used.
   * @param status  The result.
   */
  static void sent(const uint8_t* to, esp_now_send_status_t status);
#endif

  /**
   * @brief Called if ESP-NOW did not tell the result of a send.
   * @param argument  Not used.
   */
  static void sendTimedOut(void* argument);

  /**
   * @brief Checks a frame and gives it to the object that runs.
   * @param frame  The frame.
   */
  static void deliver(const RadioFrame& frame);

  /**
   * @brief Tells the listener that a send is finished, one time only.
   * @param delivered  The result.
   */
  static void finishSend(bool delivered);

  /**
   * @brief Registers a board in ESP-NOW.
   * @param address  The board.
   * @return false if ESP-NOW refused it.
   */
  static bool addPeer(const uint8_t* address);

  /**
   * @brief Sends to a registered board.
   * @param address  The board, or the broadcast address.
   * @param data     The bytes.
   * @param size     Number of bytes.
   * @return See send().
   */
  Error transmit(const uint8_t* address, const uint8_t* data, size_t size);

  bool wifiRuns_;                   ///< True after startWifi().
  bool oldAutoReconnect_;           ///< Setting of the program, for stopWifi().
  wifi_ps_type_t oldSleep_;         ///< Setting of the program, for stopWifi().
  IRadioListener* listener_;        ///< Gets the events, or null.
  uint32_t networkId_;              ///< Other frames are dropped.
  size_t maxFrameBytes_;            ///< Largest frame.
  uint16_t channels_;               ///< Channels that the country allows.
  internal::PeerList peers_;        ///< Boards that are registered in ESP-NOW.
  esp_timer_handle_t sendTimer_;    ///< Watches each send.
  std::atomic<bool> sending_;       ///< True while a frame is in the air.
  std::atomic<uint32_t> sentAtMs_;  ///< When that send started.
  std::atomic<bool> heardOther_;    ///< Another network was heard.
};

}  // namespace platform
}  // namespace nowtree
