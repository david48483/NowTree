/**
 * @file ReplayGuard.h
 * @brief Rejects messages that were already received.
 *
 * An attacker can record a signed message and send it again. The signature is
 * still correct, so only the message number shows that it is old. This file
 * does not check signatures, see FrameSecurity.h for that.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "../Error.h"
#include "../MacAddress.h"
#include "Messages.h"

namespace nowtree {
namespace internal {

/**
 * @brief Answer of ReplayGuard::accept().
 */
enum class ReplayResult : uint8_t {
  Fresh,      ///< The message is new.
  Replayed,   ///< The message is old or was already received. Drop it.
  TableFull,  ///< The sender is unknown and there is no room for it. Drop the message.
};

/**
 * @brief Remembers the highest message number of each sender.
 *
 * End-to-end and local messages have separate numbers here. A node can hear a
 * BEACON directly, and only later get an older STATUS of the same sender over
 * a longer path. With one shared number, that STATUS would be lost.
 *
 * The memory of this object is lost at a restart. Until a sender is heard
 * again, a recorded message of that sender can be accepted once.
 */
class ReplayGuard {
 public:
  /// Creates an empty guard. Call begin() before accept().
  ReplayGuard() : entries_(nullptr), capacity_(0), count_(0) {}
  ~ReplayGuard() { end(); }
  ReplayGuard(const ReplayGuard&) = delete;             ///< Not allowed: it owns memory.
  ReplayGuard& operator=(const ReplayGuard&) = delete;  ///< Not allowed: it owns memory.
  ReplayGuard(ReplayGuard&&) = delete;                  ///< Not allowed: it owns memory.
  ReplayGuard& operator=(ReplayGuard&&) = delete;       ///< Not allowed: it owns memory.

  /**
   * @brief Takes the memory for all senders and forgets old ones.
   * @param maxSenders  Most senders to remember. Each one needs 16 bytes.
   * @return Error::Ok        accept() can be used.
   * @return Error::NoMemory  There is not enough free memory.
   */
  Error begin(size_t maxSenders);

  /// Frees the memory. It is safe to call this more than once.
  void end();

  /**
   * @brief Decides if a message is new, and remembers its number.
   *
   * Call this only for a message with a correct signature. If not, a fake
   * message with a high number would block the real sender.
   *
   * @param sender   The node that signed the message.
   * @param scope    Scope of the message.
   * @param counter  Number of the message.
   * @return ReplayResult::Fresh      Use the message.
   * @return ReplayResult::Replayed   Drop the message.
   * @return ReplayResult::TableFull  Drop the message. An old sender is never
   *                                  removed to make room, because its recorded
   *                                  messages would be accepted again.
   */
  ReplayResult accept(const MacAddress& sender, MessageScope scope, uint32_t counter);

  /**
   * @brief Gives the highest number of a sender, of both kinds of messages.
   * @param sender  The node.
   * @return The number, or 0 if the sender is unknown.
   */
  uint32_t highest(const MacAddress& sender) const;

  /**
   * @brief Uses what another board knows about the end-to-end messages of a sender.
   *
   * It only makes this guard stricter, never weaker. It does nothing if there
   * is no room for the sender.
   *
   * @param sender   The node.
   * @param counter  End-to-end messages up to this number are old.
   */
  void raise(const MacAddress& sender, uint32_t counter);

  /**
   * @brief Forgets one sender.
   *
   * This is for a node that was removed.
   *
   * @param sender  The node to forget.
   * @return true if the node was known.
   */
  bool forget(const MacAddress& sender);

  /**
   * @brief Tells how many senders are known.
   * @return Number of senders, up to the maxSenders of begin().
   */
  size_t count() const { return count_; }

 private:
  /**
   * @brief What is known about one sender. 0 means: no message yet.
   */
  struct Entry {
    MacAddress sender;         ///< The node.
    uint32_t highestEndToEnd;  ///< Highest number of its end-to-end messages.
    uint32_t highestLocal;     ///< Highest number of its local messages.
  };

  /**
   * @brief Finds a sender.
   * @param sender  The node to find.
   * @return Its entry, or null if it is unknown.
   */
  Entry* find(const MacAddress& sender) const;

  /**
   * @brief Finds a sender, or adds it.
   * @param sender  The node.
   * @return Its entry, or null if there is no room.
   */
  Entry* findOrAdd(const MacAddress& sender);

  Entry* entries_;   ///< Known senders come first, in no special order.
  size_t capacity_;  ///< Number of entries in memory.
  size_t count_;     ///< Number of used entries.
};

}  // namespace internal
}  // namespace nowtree
