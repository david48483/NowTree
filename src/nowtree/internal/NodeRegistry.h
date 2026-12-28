/**
 * @file NodeRegistry.h
 * @brief What the root knows about every node. Only a root uses it.
 *
 * It does not send messages. It saves the index of each node, so that a restart
 * of the root does not change it.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "../Error.h"
#include "CoreTypes.h"
#include "Messages.h"

namespace nowtree {
namespace internal {

/// Name of the first saved value. It holds the epoch.
constexpr char kRegistryStorageKey[] = "nodes";

/**
 * @brief One node, as the root knows it. Its place in the table is its index.
 */
struct RegistryEntry {
  MacAddress id;              ///< The node, or zero for a free place.
  MacAddress parent;          ///< Its parent, or zero if it is not known.
  GroupMask groups;           ///< Its groups.
  uint64_t heardMs;           ///< Time of its last message.
  uint64_t startId;           ///< From its last JOIN. The ASSIGN gives it back.
  uint16_t lastGroupCommand;  ///< Last group command that it ran.
  bool heard;                 ///< True if it was heard since the root started.
  bool online;                ///< True if it reports.
  bool onBattery;             ///< True if it runs on battery.
  bool statusBit;             ///< The alternating bit of its last status.
  bool needsAssign;           ///< True if it waits for its index.
  bool groupTarget;           ///< CommandBook: the present group command is for this node.
  bool groupDone;             ///< CommandBook: the node ran the present group command.
  uint8_t groupTries;         ///< CommandBook: direct copies of it that were sent.
  uint64_t groupDueMs;        ///< CommandBook: when the next copy may be sent.
};

/**
 * @brief The table of all nodes, with their indexes and the paths to them.
 */
class NodeRegistry {
 public:
  /// Result of a search that found nothing.
  static constexpr size_t kNotFound = SIZE_MAX;

  /// Creates an empty table without memory. Call begin() first.
  NodeRegistry()
      : storage_(nullptr),
        entries_(nullptr),
        capacity_(0),
        used_(0),
        epoch_(0),
        changedChunks_(0),
        root_() {}
  ~NodeRegistry() { end(); }
  NodeRegistry(const NodeRegistry&) = delete;             ///< Not allowed: it owns memory.
  NodeRegistry& operator=(const NodeRegistry&) = delete;  ///< Not allowed: it owns memory.
  NodeRegistry(NodeRegistry&&) = delete;                  ///< Not allowed: it owns memory.
  NodeRegistry& operator=(NodeRegistry&&) = delete;       ///< Not allowed: it owns memory.

  /**
   * @brief Takes the memory and loads the saved indexes.
   *
   * If the saved data is missing or damaged, a new epoch starts. Then every
   * node asks for a new index.
   *
   * @param storage   Holds the indexes. It must live longer than this object.
   * @param random    Picks a new epoch.
   * @param root      The address of the root.
   * @param capacity  Most nodes, 1 to 512.
   * @return Error::Ok             The table is ready.
   * @return Error::NoMemory       There is not enough free memory.
   * @return Error::StorageFailed  A new epoch could not be saved.
   */
  Error begin(IStorage& storage, IRandom& random, const MacAddress& root, size_t capacity);

  /// Frees the memory. It is safe to call this more than once.
  void end();

  /**
   * @brief Finds a node.
   * @param id  The node.
   * @return Its index, or kNotFound.
   */
  size_t find(const MacAddress& id) const;

  /**
   * @brief Finds a node, or gives it a free index.
   * @param id  The node.
   * @return Its index, or kNotFound if the table is full.
   */
  size_t add(const MacAddress& id);

  /**
   * @brief Changes the groups of a node, and saves them with the next save().
   * @param index   The node.
   * @param groups  Its groups.
   */
  void setGroups(size_t index, GroupMask groups);

  /**
   * @brief Deletes a node. Its index becomes free.
   * @param index  The node.
   */
  void remove(size_t index);

  /**
   * @brief Writes all changes to the storage.
   *
   * An index must be saved before a node hears about it. If not, a restart could
   * give the same index to two nodes.
   *
   * @return Error::Ok             Everything is saved.
   * @return Error::StorageFailed  Some changes are not saved. They are tried again next time.
   */
  Error save();

  /**
   * @brief Finds the path from the root to a node.
   * @param index       The node.
   * @param maxHops     Longest path.
   * @param[out] route  Gets the path. The last hop is the node itself.
   * @return false if the path is not known or too long.
   */
  bool findRoute(size_t index, uint8_t maxHops, Route& route) const;

  /**
   * @brief Writes the acknowledgement bits for a BEACON.
   * @param[out] bits  Gets one bit for each index.
   * @return Number of bytes that are used. It covers the highest used index.
   */
  size_t writeAckBits(uint8_t (&bits)[kMaxAckBytes]) const;

  /**
   * @brief Gives one place of the table.
   * @param index  A number below size().
   * @return The entry. Its id is zero if the place is free.
   */
  RegistryEntry& at(size_t index) { return entries_[index]; }

  /**
   * @brief Gives one place of the table, to read only.
   * @param index  A number below size().
   * @return The entry. Its id is zero if the place is free.
   */
  const RegistryEntry& at(size_t index) const { return entries_[index]; }

  /**
   * @brief Tells how far the used places go.
   * @return The highest used index plus 1.
   */
  size_t size() const { return used_; }

  /**
   * @brief Gives the epoch. An index is valid only in its epoch.
   * @return 1 to 255.
   */
  uint8_t epoch() const { return epoch_; }

 private:
  /// Number of nodes that are saved together as one value.
  static constexpr size_t kChunkNodes = 16;
  /// Bytes of one saved node: address and groups.
  static constexpr size_t kSavedNodeBytes = kMacBytes + 4;

  /**
   * @brief Loads all chunks.
   * @return false if something is missing or damaged.
   */
  bool load();

  /**
   * @brief Marks a node as changed, so that save() writes it.
   * @param index  The node.
   */
  void markChanged(size_t index);

  /// Sets used_ to the highest used index plus 1.
  void updateUsed();

  IStorage* storage_;       ///< Holds the indexes.
  RegistryEntry* entries_;  ///< The table.
  size_t capacity_;         ///< Number of places.
  size_t used_;             ///< Highest used index plus 1.
  uint8_t epoch_;           ///< The epoch.
  uint32_t changedChunks_;  ///< One bit for each chunk that is not saved.
  MacAddress root_;         ///< The address of the root.
};

}  // namespace internal
}  // namespace nowtree
