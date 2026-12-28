/**
 * @file Branches.h
 * @brief Remembers which groups are below this node in the tree.
 *
 * A node passes a group command on only if someone below it needs it. This file
 * only answers that question. It does not send.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "../MacAddress.h"
#include "../Types.h"

namespace nowtree {
namespace internal {

/**
 * @brief The nodes below this one, as far as their messages passed through here.
 *
 * A wrong "yes" costs one extra message. A wrong "no" would lose a command until
 * the root repeats it. So every doubt is a "yes": a node whose groups are not
 * known yet, and a full table.
 */
class Branches {
 public:
  /// Creates an empty table.
  Branches() : entries_(), overflowUntilMs_(0) {}

  /**
   * @brief Notes a STATUS that passed through this node.
   * @param origin  The node that wrote it.
   * @param now     The time.
   * @param keepMs  How long the note stays valid.
   */
  void sawStatus(const MacAddress& origin, uint64_t now, uint64_t keepMs);

  /**
   * @brief Notes a JOIN that passed through this node.
   * @param origin  The node that wrote it.
   * @param groups  Its groups.
   * @param now     The time.
   * @param keepMs  How long the note stays valid.
   */
  void sawJoin(const MacAddress& origin, GroupMask groups, uint64_t now, uint64_t keepMs);

  /**
   * @brief Tells if a group command must be passed on.
   * @param groups  Groups of the command.
   * @param now     The time.
   * @return true if a node below could be in one of the groups.
   */
  bool needs(GroupMask groups, uint64_t now) const;

  /// Forgets everything.
  void clear();

 private:
  /// Most nodes to remember. A node near the root of a large network has more,
  /// and then it passes on every group command.
  static constexpr size_t kMaxNodes = 64;

  /**
   * @brief One node below this one.
   */
  struct Entry {
    MacAddress id;     ///< The node.
    bool groupsKnown;  ///< False until its JOIN passes through here.
    GroupMask groups;  ///< Its groups.
    uint64_t untilMs;  ///< The entry is free after this time.
  };

  /**
   * @brief Finds a node, or a free place for it.
   * @param id   The node.
   * @param now  The time.
   * @return The entry with a new id, or null if the table is full.
   */
  Entry* findOrAdd(const MacAddress& id, uint64_t now);

  Entry entries_[kMaxNodes];  ///< The table.
  uint64_t overflowUntilMs_;  ///< Until then, some node below did not fit.
};

}  // namespace internal
}  // namespace nowtree
