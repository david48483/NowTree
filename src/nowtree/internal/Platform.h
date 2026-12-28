/**
 * @file Platform.h
 * @brief The ready radio, storage and so on, as one object.
 *
 * It only describes the object. The one for the boards is in
 * platform/Esp32Platform.cpp. Tests on a computer use sim/HostPlatform.cpp.
 */
#pragma once

#include <cstdint>

#include "../Config.h"
#include "../Error.h"
#include "CoreTypes.h"

namespace nowtree {
namespace internal {

class MeshCore;

/**
 * @brief What a platform can ask from the running library. Any task may call it.
 */
class IPlatformHost {
 public:
  virtual ~IPlatformHost() = default;

  /// Wakes the network task. It calls IPlatform::service() soon.
  virtual void wake() = 0;

  /**
   * @brief Sends a text to the logger of the user.
   * @param level  How important it is.
   * @param text   The text. It must stay valid forever, and have no secrets.
   */
  virtual void note(LogLevel level, const char* text) = 0;
};

/**
 * @brief Makes and holds everything that the user did not replace.
 */
class IPlatform {
 public:
  virtual ~IPlatform() = default;

  /**
   * @brief Makes the missing parts and prepares the hardware.
   * @param config       Checked settings. Its platform part has the parts of the user.
   * @param wifi         The router, or null if there is none.
   * @param host         Gets events until end() returns.
   * @param[out] parts   Gets all parts, the ready ones and those of the user.
   * @param[out] router  Gets the Wi-Fi connection, or null if there is no router.
   * @return Error::Ok, Error::RadioFailed, Error::StorageFailed or Error::NotSupported.
   *         After an error, end() is still needed.
   */
  virtual Error begin(const CommonConfig& config, const WifiConfig* wifi, IPlatformHost& host,
                      CoreParts& parts, IRouterLink*& router) = 0;

  /// Stops the hardware. After it, the host is not called any more.
  virtual void end() = 0;

  /**
   * @brief Tells if messages of another network were heard since the last call.
   * @return true if there were some. The radio drops them, so the core does not know.
   */
  virtual bool heardOtherNetwork() = 0;

  /**
   * @brief Gives new results of the router to the core. Only the network task calls it.
   * @param core  The core.
   */
  virtual void service(MeshCore& core) = 0;

  /**
   * @brief Tells when service() must run, even without an event.
   * @return Time of the clock in CoreParts, or kNever.
   */
  virtual uint64_t nextServiceMs() const = 0;
};

/**
 * @brief Makes the platform of this board.
 * @return The object, or null without memory. Delete it after use.
 */
IPlatform* makePlatform();

}  // namespace internal
}  // namespace nowtree
