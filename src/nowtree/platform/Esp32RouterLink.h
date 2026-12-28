/**
 * @file Esp32RouterLink.h
 * @brief The Wi-Fi connection of a root.
 *
 * It looks for the router and connects when the core asks. It never decides by
 * itself to change the channel, because the whole network must move together.
 */
#pragma once

#include <WiFi.h>

#include <atomic>
#include <cstdint>

#include "../Config.h"
#include "../internal/CoreTypes.h"
#include "../internal/Platform.h"
#include "Esp32Radio.h"

namespace nowtree {
namespace platform {

/**
 * @brief IRouterLink with the Wi-Fi of the board.
 *
 * The Wi-Fi events come from another task. They only set a flag and wake the
 * network task, which then calls service().
 */
class Esp32RouterLink : public internal::IRouterLink {
 public:
  /**
   * @brief Creates an object that does nothing yet.
   * @param radio  Uses the same antenna. The link brings it back to its channel.
   */
  explicit Esp32RouterLink(Esp32Radio& radio);
  ~Esp32RouterLink() override { end(); }
  Esp32RouterLink(const Esp32RouterLink&) = delete;             ///< Not allowed: events use it.
  Esp32RouterLink& operator=(const Esp32RouterLink&) = delete;  ///< Not allowed: events use it.
  Esp32RouterLink(Esp32RouterLink&&) = delete;                  ///< Not allowed: events use it.
  Esp32RouterLink& operator=(Esp32RouterLink&&) = delete;       ///< Not allowed: events use it.

  /**
   * @brief Starts to listen to Wi-Fi events. The Wi-Fi must run already.
   * @param wifi   Name and password of the router. They are copied.
   * @param clock  Tells the time. It must live longer.
   * @param host   Is woken after each event.
   */
  void begin(const WifiConfig& wifi, IClock& clock, internal::IPlatformHost& host);

  /// Stops to listen, and deletes the password from memory.
  void end();

  /**
   * @brief See internal::IPlatform::service().
   * @param core  Gets the results.
   */
  void service(internal::MeshCore& core);

  /**
   * @brief See internal::IPlatform::nextServiceMs().
   * @return The time, or kNever.
   */
  uint64_t nextServiceMs() const { return dueMs_; }

  void lookOn(uint8_t channel) override;
  void connect(uint8_t channel) override;
  void disconnect() override;

 private:
  /**
   * @brief State of the connection.
   */
  enum class State : uint8_t {
    Idle,        ///< No connection is wanted.
    Connecting,  ///< Waits for an address from the router.
    Connected,   ///< The connection works.
    Failing,     ///< connect() failed. The Wi-Fi closes, and then the core is told.
    Losing,      ///< The connection broke. The Wi-Fi closes, and then the core is told.
  };

  /**
   * @brief Called by Arduino for each Wi-Fi event.
   * @param event  The event.
   */
  static void wifiEvent(arduino_event_t* event);

  /**
   * @brief Finishes a look.
   * @param core  Gets the result.
   */
  void finishLook(internal::MeshCore& core);

  /**
   * @brief Closes a connection that does not work.
   * @param next  Failing or Losing.
   */
  void leave(State next);

  /**
   * @brief Finds our router in the results of the scan, and remembers its address.
   * @return true if it is on the channel of the look.
   */
  bool findRouter();

  /// Tells the user why the router did not accept us.
  void explainFailure();

  Esp32Radio& radio_;              ///< Uses the same antenna.
  IClock* clock_;                  ///< Tells the time.
  internal::IPlatformHost* host_;  ///< Is woken after each event.
  char ssid_[33];                  ///< Name of the router, with an ending zero.
  char password_[65];              ///< Password of the router, with an ending zero.
  std::atomic<uint32_t> events_;   ///< Events that service() did not see yet.
  std::atomic<uint8_t> reason_;    ///< Reason of the last disconnect.
  State state_;                    ///< State of the connection.
  uint8_t channel_;                ///< Channel of the connection.
  uint64_t dueMs_;                 ///< Latest end of the present step, or kNever.
  bool looking_;                   ///< A look runs.
  bool lookFailed_;                ///< The scan did not start.
  uint8_t lookChannel_;            ///< Channel of the last look.
  uint8_t channelBefore_;          ///< Channel of the radio before the look.
  bool hasRouterId_;               ///< The last look found the router.
  uint8_t routerId_[kMacBytes];    ///< Its address.
};

}  // namespace platform
}  // namespace nowtree
