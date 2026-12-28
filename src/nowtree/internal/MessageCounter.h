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

/**
 * @brief Highest random value for the first limit of a new device.
 *
 * A device whose storage was erased looks like a new one. If it counted from 1
 * again, it would use its old numbers a second time. A random start makes this
 * very unlikely. Half of all numbers always stay free after the start.
 */
constexpr uint32_t kMaxRandomStart = 0x7FFFFFFF;

/**
 * @brief How many numbers a node skips above the number that a neighbor remembers.
 *
 * The neighbor may have missed the last messages from before the loss. A node
 * needs weeks to use this many numbers. A random part of the same size comes on
 * top, so that two losses with the same old news do not lead to the same place.
 */
constexpr uint32_t kNumbersAfterLoss = 1U << 20;

/**
 * @brief Highest number of a neighbor that MessageCounter::skipPast() accepts.
 *
 * At least a billion numbers stay free above it. So nobody, not even somebody
 * who knows the key, can use up the numbers of a node with one message.
 */
constexpr uint32_t kMaxSkipPast = 0xBFFFFFFF;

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
   * @param storage  Holds the limit. Must live longer than this object.
   * @param random   Picks the start of a new device. It must give other values
   *                 after each restart. Must live longer than this object.
   */
  MessageCounter(IStorage& storage, IRandom& random)
      : storage_(storage), random_(random), start_(0), last_(0), limit_(0), ready_(false) {}

  /**
   * @brief Reads the saved limit and reserves the first numbers.
   *
   * Without a saved limit, the counter starts at a random number. If the
   * storage cannot be read, the counter does not start at all, because the
   * saved limit may still be there.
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

  /**
   * @brief Tells if next() gave this number since begin() or the last skip.
   *
   * It proves that an answer with this number is new: no number is used twice.
   *
   * @param value  The number.
   * @return true if it was given out.
   */
  bool isRecent(uint32_t value) const { return ready_ && value > start_ && value <= last_; }

  /**
   * @brief Goes above the numbers that this node used before it lost its storage.
   *
   * The counter only goes up. It writes to the storage one time.
   *
   * @param highest  A number that was used before.
   * @param[out] skipped  True if the counter changed. False if it was above already.
   * @return Error::Ok             The counter is above the number.
   * @return Error::NotRunning     begin() did not succeed.
   * @return Error::StorageFailed  The new limit could not be saved. Nothing changed.
   * @return Error::CryptoFailed   The number is above kMaxSkipPast. Nothing changed.
   */
  Error skipPast(uint32_t highest, bool& skipped);

 private:
  /**
   * @brief Saves a higher limit, and uses it only after it is safe.
   * @return Error::Ok, Error::StorageFailed or Error::CryptoFailed.
   */
  Error reserve();

  IStorage& storage_;  ///< Holds the limit.
  IRandom& random_;    ///< Picks the start of a new device.
  uint32_t start_;     ///< Numbers above it were given out since the start or the last skip.
  uint32_t last_;      ///< The last number that was given out or skipped.
  uint32_t limit_;     ///< The highest number that may be given out now.
  bool ready_;         ///< True after begin() succeeded.
};

}  // namespace internal
}  // namespace nowtree
