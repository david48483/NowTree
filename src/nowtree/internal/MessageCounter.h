/**
 * @file MessageCounter.h
 * @brief Gives every message of this node a number that is never used again.
 *
 * The number is part of the encryption. If a number were used twice with the
 * same key, the encryption would be broken. This file does not check the
 * numbers of other nodes, see ReplayGuard.h for that.
 */
#pragma once

#include <cstdint>

#include "../Error.h"
#include "../Interfaces.h"

namespace nowtree {
namespace internal {

/**
 * @brief How many numbers are reserved with one write to the storage.
 *
 * Flash memory wears out, so the counter is not saved for each message. A
 * restart skips the reserved numbers that were not used. With 1024 numbers,
 * the 32 bit counter is enough for 4 million restarts.
 */
constexpr uint32_t kCounterStep = 1024;

/// Name of the saved counter in IStorage.
constexpr char kCounterStorageKey[] = "counter";

/**
 * @brief A counter that never goes back, also when the power goes off.
 *
 * The storage holds a limit. All numbers up to the limit may be used already.
 * The limit is always saved before the first number below it is given out.
 *
 * Use one object for all messages of a node, because all of them share one key.
 */
class MessageCounter {
 public:
  /**
   * @brief Connects to the storage. Call begin() before next().
   * @param storage  Must live longer than this object.
   */
  explicit MessageCounter(IStorage& storage)
      : storage_(storage), last_(0), limit_(0), ready_(false) {}

  /**
   * @brief Reads the saved limit and reserves the first numbers.
   *
   * If the storage cannot be read, the counter does not start from zero. It
   * reports the error, because old numbers could be used again.
   *
   * @return Error::Ok             next() can be used.
   * @return Error::StorageFailed  The limit could not be read or saved, or the
   *                               saved value is damaged.
   * @return Error::CryptoFailed   All numbers are used.
   */
  Error begin();

  /**
   * @brief Gives the next number.
   *
   * One of each kCounterStep calls writes to the storage and takes longer. After
   * a storage error the call can be repeated.
   *
   * @param[out] value  Gets the number, 1 or more. Changed only when the result is Ok.
   * @return Error::Ok             The number is yours. Use it for one message only.
   * @return Error::NotRunning     begin() did not succeed.
   * @return Error::StorageFailed  No number could be reserved. Do not send.
   * @return Error::CryptoFailed   All numbers are used. Do not send.
   */
  Error next(uint32_t& value);

 private:
  /**
   * @brief Saves a higher limit, and uses it only after it is safe.
   * @return Error::Ok, Error::StorageFailed or Error::CryptoFailed.
   */
  Error reserve();

  IStorage& storage_;  ///< Holds the limit.
  uint32_t last_;      ///< The last number that was given out or skipped.
  uint32_t limit_;     ///< The highest number that may be given out now.
  bool ready_;         ///< True after begin() succeeded.
};

}  // namespace internal
}  // namespace nowtree
