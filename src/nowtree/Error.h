/**
 * @file
 * @brief The error codes of the library.
 *
 * Every function that can fail returns an Error. The library never throws an
 * exception and never stops the program. This file does not contain the result
 * of a command, see Delivery in Types.h for that.
 */
#pragma once

#include <cstdint>

namespace nowtree {

/**
 * @brief The result of a call to the library.
 *
 * Example:
 * @code
 * nowtree::Error error = node.begin(config);
 * if (error != nowtree::Error::Ok) {
 *   Serial.println(nowtree::toString(error));
 * }
 * @endcode
 */
enum class Error : uint8_t {
  /// The call worked.
  Ok,
  /// A setting is missing, out of range, or does not fit another setting.
  /// Call validate() on the config to see which one.
  InvalidConfig,
  /// A function got a wrong value, for example a null pointer.
  InvalidArgument,
  /// There is not enough free memory.
  NoMemory,
  /// The library is already running. Call end() first.
  AlreadyRunning,
  /// The library is not running. Call begin() first.
  NotRunning,
  /// The radio did not start, or did not accept the request.
  RadioFailed,
  /// Saved data could not be read or written.
  StorageFailed,
  /// The encryption code reported a failure.
  CryptoFailed,
  /// The data is too large for one message.
  PayloadTooLarge,
  /// The root does not know a node with this id.
  UnknownNode,
  /// Too many messages are waiting. Try again later.
  QueueFull,
  /// This board, or this version of its software, cannot do what was asked.
  NotSupported,
};

/**
 * @brief Gives a short text that says what happened and what to do.
 *
 * @param error  The error to describe.
 * @return A text in English. It is never null and stays valid forever.
 *
 * @note Safe to call from any task.
 */
const char* toString(Error error);

}  // namespace nowtree
