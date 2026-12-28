/**
 * @file NeighborTable.h
 * @brief What this board knows about the boards in its range.
 *
 * It does not choose a parent, see Tree.h for that.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "../Error.h"
#include "../MacAddress.h"
#include "CoreTypes.h"

namespace nowtree {
namespace internal {

/**
 * @brief Identifies a root, and tells how new the news about it is.
 */
struct RootInfo {
  bool real;      ///< True for a board that was set up as root, false for a leader.
  MacAddress id;  ///< Its address.
  uint32_t seq;   ///< Its last life sign. A higher number is newer.
};

/**
 * @brief Decides which of two roots leads the network.
 *
 * A real root wins against a temporary leader. After that, the lower address
 * wins. All boards use the same rule, so all choose the same root.
 *
 * @param a  First root.
 * @param b  Second root.
 * @return true if a is a different root, and better than b.
 */
bool isBetterRoot(const RootInfo& a, const RootInfo& b);

/**
 * @brief One board in range, as its last message described it.
 */
struct Neighbor {
  MacAddress id;       ///< The board.
  MacAddress parent;   ///< Its parent, or zero.
  RootInfo root;       ///< The root of its tree.
  uint64_t heardMs;    ///< Time of its last message.
  int8_t rssi;         ///< Average signal in dBm.
  uint8_t distance;    ///< Its hops to the root, or kNoPath.
  uint8_t childCount;  ///< Number of its children.
  bool onBattery;      ///< True if it runs on battery.
  bool largeMessages;  ///< True if its whole path to the root accepts large messages.
  uint16_t failCost;   ///< Cost of failed messages to it, in hundredths. See sent().
};

/**
 * @brief A table of neighbors with a fixed size.
 *
 * When it is full, a new neighbor replaces the least useful one. Children and
 * the parent are never replaced.
 */
class NeighborTable {
 public:
  /// Creates an empty table without memory. Call begin() first.
  NeighborTable() : entries_(nullptr), capacity_(0), count_(0), self_(), parent_() {}
  ~NeighborTable() { end(); }
  NeighborTable(const NeighborTable&) = delete;             ///< Not allowed: it owns memory.
  NeighborTable& operator=(const NeighborTable&) = delete;  ///< Not allowed: it owns memory.
  NeighborTable(NeighborTable&&) = delete;                  ///< Not allowed: it owns memory.
  NeighborTable& operator=(NeighborTable&&) = delete;       ///< Not allowed: it owns memory.

  /**
   * @brief Takes the memory.
   * @param self      This board.
   * @param capacity  Most neighbors to remember.
   * @return Error::Ok        The table is ready.
   * @return Error::NoMemory  There is not enough free memory.
   */
  Error begin(const MacAddress& self, size_t capacity);

  /// Frees the memory. It is safe to call this more than once.
  void end();

  /**
   * @brief Saves what a neighbor told about itself in a BEACON or PROBE_REPLY.
   * @param news  The neighbor. Its rssi is the signal of this one message.
   * @return Its entry, or null if every place holds a more useful board. The
   *         pointer is valid until the next call that changes the table.
   */
  Neighbor* hear(const Neighbor& news);

  /**
   * @brief Saves that a neighbor uses this board as parent.
   *
   * A STATUS or JOIN can arrive before the next BEACON of the child.
   *
   * @param id    The child.
   * @param rssi  Signal of its message in dBm.
   * @param now   The time.
   */
  void hearChild(const MacAddress& id, int8_t rssi, uint64_t now);

  /**
   * @brief Remembers if a message to a neighbor arrived.
   *
   * The signal of a neighbor tells how well this board hears it. The other
   * direction can be much worse, and only failed messages show that. They stay in
   * the memory after this board chose another parent, and fade slowly.
   *
   * @param id         The neighbor. An unknown one is ignored.
   * @param delivered  True if the neighbor confirmed the message.
   */
  void sent(const MacAddress& id, bool delivered);

  /**
   * @brief Finds a neighbor.
   * @param id  The neighbor.
   * @return Its entry, or null.
   */
  Neighbor* find(const MacAddress& id);

  /**
   * @brief Finds a neighbor, to read only.
   * @param id  The neighbor.
   * @return Its entry, or null.
   */
  const Neighbor* find(const MacAddress& id) const;

  /**
   * @brief Removes one neighbor.
   * @param id  The neighbor. An unknown one is ignored.
   */
  void remove(const MacAddress& id);

  /// Removes all neighbors, for example after a channel change by scan.
  void clear() { count_ = 0; }

  /**
   * @brief Removes neighbors that were silent for too long.
   * @param oldestMs  Neighbors that were last heard before this time are removed.
   */
  void removeOlderThan(uint64_t oldestMs);

  /**
   * @brief Tells which board is the parent, so that it is never replaced.
   * @param parent  The parent, or zero.
   */
  void setParent(const MacAddress& parent) { parent_ = parent; }

  /**
   * @brief Counts the neighbors that use this board as parent.
   * @return The count.
   */
  size_t childCount() const;

  /**
   * @brief Tells if a neighbor uses this board as parent.
   * @param neighbor  The neighbor.
   * @return true for a child.
   */
  bool isChild(const Neighbor& neighbor) const { return neighbor.parent == self_; }

  /**
   * @brief Tells how many neighbors are known.
   * @return The count.
   */
  size_t count() const { return count_; }

  /**
   * @brief Gives one neighbor.
   * @param index  A number below count(). The order has no meaning.
   * @return The neighbor.
   */
  const Neighbor& at(size_t index) const { return entries_[index]; }

 private:
  /**
   * @brief Makes a place for a new neighbor.
   * @param news  The new neighbor.
   * @return An entry to overwrite, or null if all others are more useful.
   */
  Neighbor* makePlace(const Neighbor& news);

  Neighbor* entries_;  ///< The used entries come first.
  size_t capacity_;    ///< Number of entries in memory.
  size_t count_;       ///< Number of used entries.
  MacAddress self_;    ///< This board.
  MacAddress parent_;  ///< The parent, or zero.
};

}  // namespace internal
}  // namespace nowtree
