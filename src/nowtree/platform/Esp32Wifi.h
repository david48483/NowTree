/**
 * @file Esp32Wifi.h
 * @brief Starts the Wi-Fi of the board, looks for a router and tells about events.
 *
 * This is the only part of the library that depends on how the program is made:
 * ArduinoWifi.cpp is for programs with Arduino, because Arduino manages the Wi-Fi
 * itself and takes the results of every scan. IdfWifi.cpp is for programs that
 * have only ESP-IDF. The compiler uses one of the two files.
 */
#pragma once

#include <esp_netif.h>
#include <esp_wifi.h>

#include <cstdint>

#include "../Types.h"

namespace nowtree {
namespace platform {

/**
 * @brief The Wi-Fi of the board, as a station.
 *
 * A board has one Wi-Fi, so only one object can run at a time. Esp32Radio takes
 * care of this.
 */
class Esp32Wifi {
 public:
  /**
   * @brief Things that the Wi-Fi reports.
   */
  enum class Event : uint8_t {
    ScanDone,      ///< A scan ended.
    Joined,        ///< The router accepted this board.
    HasAddress,    ///< The router gave this board an address.
    Disconnected,  ///< There is no connection any more.
  };

  /**
   * @brief Gets the events. It runs in a task of the system, so it must be short.
   *
   * The second value is the reason of Event::Disconnected, and 0 for the others.
   */
  using Listener = void (*)(Event event, uint8_t reason);

  /// Creates an object that does nothing yet.
  Esp32Wifi();

  /**
   * @brief Starts the Wi-Fi without a connection and without power saving.
   * @return false if it did not start. Then call stop().
   */
  bool start();

  /// Stops the Wi-Fi, and brings back the settings that the program had before.
  void stop();

  /**
   * @brief Sends all events to a function. Call it after start().
   *
   * The function can get events until the program ends, so it must know by
   * itself if somebody still needs them.
   *
   * @param listener  The function. It must be the same one in every call.
   */
  static void listen(Listener listener);

  /**
   * @brief Starts to look for a router on one channel. Event::ScanDone tells the end.
   * @param name       Name of the router. It can be hidden.
   * @param channel    The channel.
   * @param longestMs  Longest time of the look.
   * @return false if the scan did not start.
   */
  static bool startScan(const char* name, uint8_t channel, uint32_t longestMs);

  /**
   * @brief Finds the strongest router in the results of the scan.
   * @param name     Name of the router.
   * @param channel  Only a router on this channel counts.
   * @param[out] id  Gets the address of the router. Without a router it does not change.
   * @return true if there is one.
   */
  static bool findRouter(const char* name, uint8_t channel, uint8_t (&id)[kMacBytes]);

  /// Frees the memory of the results.
  static void clearScan();

 private:
#ifdef ARDUINO
  bool oldAutoReconnect_;  ///< Setting of the program, for stop().
#else
  esp_netif_t* netif_;  ///< The network interface that start() made, or null.
  bool ownsDriver_;     ///< True if start() loaded the Wi-Fi driver.
#endif
  wifi_ps_type_t oldSleep_;  ///< Setting of the program, for stop().
};

}  // namespace platform
}  // namespace nowtree
