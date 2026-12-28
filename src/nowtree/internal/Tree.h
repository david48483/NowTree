/**
 * @file Tree.h
 * @brief Chooses the root and the parent of this board.
 *
 * It works only with facts about neighbors. It does not send or read messages.
 * docs/PROTOCOL.md, section "The tree", explains the rules.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "CoreTypes.h"
#include "Diagnostics.h"
#include "NeighborTable.h"

namespace nowtree {
namespace internal {

/**
 * @brief What changed in the tree during one call.
 */
struct TreeChange {
  bool root = false;      ///< This board has another root, or leads now.
  bool parent = false;    ///< This board has another parent, or none.
  bool distance = false;  ///< The number of hops changed.
  bool lifeSign = false;  ///< A newer life sign of the root arrived.
};

/**
 * @brief The place of this board in the tree.
 *
 * Every board starts as the leader of its own tree, and then joins better ones.
 */
class Tree {
 public:
  /**
   * @brief Creates a tree with only this board. Call begin() first.
   * @param neighbors    The boards in range.
   * @param diagnostics  Gets every change with its reason.
   * @param random       Picks which child leaves a parent with too many.
   */
  Tree(NeighborTable& neighbors, Diagnostics& diagnostics, IRandom& random);

  /**
   * @brief Starts again as the leader of an own tree.
   * @param self    This board.
   * @param isRoot  True if it was set up as root.
   * @param config  How the tree is built.
   * @param now     The time.
   */
  void begin(const MacAddress& self, bool isRoot, const TreeConfig& config, uint64_t now);

  /**
   * @brief Sets the length of a round. All waiting times depend on it.
   * @param roundMs  The length in milliseconds.
   */
  void setRound(uint32_t roundMs) { roundMs_ = roundMs; }

  /**
   * @brief Publishes a new life sign. Only for a board that leads.
   * @param seq  A number that is higher than every earlier one, also after a restart.
   */
  void setOwnLifeSign(uint32_t seq) { root_.seq = seq; }

  /**
   * @brief Uses new facts about a neighbor.
   * @param id   The neighbor. NeighborTable::hear() was called before.
   * @param now  The time.
   * @return What changed.
   */
  TreeChange heard(const MacAddress& id, uint64_t now);

  /**
   * @brief Checks if the root or the parent was silent for too long.
   * @param now  The time.
   * @return What changed.
   */
  TreeChange check(uint64_t now);

  /**
   * @brief Tells when check() has something to do.
   * @return The time, or kNever.
   */
  uint64_t nextCheckMs() const;

  /**
   * @brief Notes that the parent confirmed a message, so it is alive.
   * @param now  The time.
   */
  void parentAnswered(uint64_t now);

  /**
   * @brief Leaves the parent, and does not come back to it for two rounds.
   * @param reason  Why, for the diagnostics.
   * @param now     The time.
   * @return What changed.
   */
  TreeChange leaveParent(DiagnosticReason reason, uint64_t now);

  /**
   * @brief Starts the waiting times again, after the whole tree moved.
   * @param now  The time.
   */
  void restartTimers(uint64_t now);

  /**
   * @brief Moves the waiting times by a time in which this board could not listen.
   *
   * restartTimers() would be wrong after a scan. A board that scans again and
   * again would never notice that the root is gone.
   * @param awayMs  The length of this time.
   */
  void skipTime(uint64_t awayMs);

  /**
   * @brief Tells if news about a root are newer than what this board knew about it.
   * @param root  The root.
   * @param now   The time.
   * @return false for this board itself, and for old news about a root that is gone.
   */
  bool isNews(const RootInfo& root, uint64_t now) const;

  /**
   * @brief Tells if a CHANNEL_MOVE of our root is a new one.
   *
   * Its number and the life signs come from the same counter. A countdown is
   * shorter than a round, so a real one is not older than the life sign before
   * the present one. Without this check, somebody could record a CHANNEL_MOVE
   * near the root, and use it later on a board that never heard it.
   * @param moveSeq  Number of the CHANNEL_MOVE.
   * @return false for an old one.
   */
  bool isNewMove(uint32_t moveSeq) const { return moveSeq >= previousSeq_; }

  /**
   * @brief Tells if this board is the root or the temporary leader.
   * @return true if it leads.
   */
  bool leads() const { return root_.id == self_; }

  /**
   * @brief Tells if this board knows a way to a root, or leads.
   * @return false while it looks for a new parent.
   */
  bool hasPath() const { return distance_ != kNoPath; }

  /**
   * @brief Tells if a real root leads this tree, and there is a way to it.
   * @return true if statuses can be sent. Also true for the root itself.
   */
  bool isConnected() const { return root_.real && hasPath(); }

  /**
   * @brief Gives the root or leader of this tree.
   * @return The root, with the life sign that this board publishes.
   */
  const RootInfo& root() const { return root_; }

  /**
   * @brief Gives the parent.
   * @return The parent, or zero.
   */
  const MacAddress& parent() const { return parent_; }

  /**
   * @brief Gives the number of hops to the root.
   * @return The hops, or kNoPath.
   */
  uint8_t distance() const { return distance_; }

  /**
   * @brief Tells when the last life sign of the root came through the parent.
   * @return The time.
   */
  uint64_t lifeSignMs() const { return lifeSignMs_; }

  /**
   * @brief Tells when this board became the leader.
   * @return The time. It has a meaning only while leads() is true.
   */
  uint64_t leadsSinceMs() const { return leadsSinceMs_; }

 private:
  /// Number of old roots to remember.
  static constexpr size_t kOldRoots = 8;

  /**
   * @brief A root that this board left, or that is gone.
   */
  struct OldRoot {
    MacAddress id;     ///< The root.
    uint32_t seq;      ///< Its last known life sign.
    uint64_t untilMs;  ///< The entry has no meaning after this time.
  };

  /**
   * @brief Applies all rules.
   * @param now     The time.
   * @param reason  Why the parent is left, if it cannot be used any more.
   * @return What changed.
   */
  TreeChange update(uint64_t now, DiagnosticReason reason);

  /**
   * @brief Joins the tree of a better root, if a neighbor knows one.
   * @param now             The time.
   * @param[in,out] change  Gets what changed.
   */
  void joinBetterRoot(uint64_t now, TreeChange& change);

  /**
   * @brief Keeps, replaces or loses the parent inside the same tree.
   * @param now             The time.
   * @param reason          Why the parent is left, if it cannot be used any more.
   * @param[in,out] change  Gets what changed.
   */
  void updateParent(uint64_t now, DiagnosticReason reason, TreeChange& change);

  /**
   * @brief Takes a neighbor as parent.
   * @param neighbor        The new parent.
   * @param reason          Why.
   * @param now             The time.
   * @param[in,out] change  Gets what changed.
   */
  void follow(const Neighbor& neighbor, DiagnosticReason reason, uint64_t now, TreeChange& change);

  /**
   * @brief Becomes the leader of an own tree.
   * @param now             The time.
   * @param[in,out] change  Gets what changed.
   */
  void lead(uint64_t now, TreeChange& change);

  /**
   * @brief Tells if a neighbor can be a new parent. It does not compare roots.
   * @param neighbor  The neighbor.
   * @param now       The time.
   * @return true if it can.
   */
  bool canFollow(const Neighbor& neighbor, uint64_t now) const;

  /**
   * @brief Tells if the present parent can stay the parent.
   * @param parent  The entry of the parent, or null.
   * @param now     The time.
   * @return true if it can.
   */
  bool canStay(const Neighbor* parent, uint64_t now) const;

  /**
   * @brief Gives the cost of a parent. Lower is better, and one hop costs 100.
   * @param neighbor  The parent.
   * @return The cost.
   */
  int cost(const Neighbor& neighbor) const;

  /**
   * @brief Remembers a root that this board leaves.
   * @param id   The root.
   * @param seq  Its last known life sign.
   * @param now  The time.
   */
  void remember(const MacAddress& id, uint32_t seq, uint64_t now);

  /**
   * @brief Gives the time after which a silent board counts as gone.
   * @return Milliseconds.
   */
  uint64_t silenceMs() const;

  NeighborTable& neighbors_;     ///< The boards in range.
  Diagnostics& diagnostics_;     ///< Gets every change.
  IRandom& random_;              ///< Picks which child leaves.
  MacAddress self_;              ///< This board.
  bool isRoot_;                  ///< True if set up as root.
  TreeConfig config_;            ///< How the tree is built.
  uint32_t roundMs_;             ///< Length of a round.
  RootInfo root_;                ///< The root, with the life sign that we publish.
  MacAddress parent_;            ///< The parent, or zero.
  uint32_t previousSeq_;         ///< The life sign before the one in root_.
  uint8_t distance_;             ///< Hops to the root, or kNoPath.
  uint8_t publishedDistance_;    ///< The lowest distance that we published with this life sign.
  uint32_t newestSeq_;           ///< The newest life sign that any neighbor showed.
  uint64_t newestSeqMs_;         ///< When it arrived.
  uint64_t lifeSignMs_;          ///< When the last one came through the parent.
  uint64_t leadsSinceMs_;        ///< When this board became the leader.
  bool wantsToLeave_;            ///< True if the parent has too many children.
  MacAddress blocked_;           ///< A parent that did not work, or zero.
  uint64_t blockedUntilMs_;      ///< Until when it is blocked.
  uint64_t nextSecondRootMs_;    ///< Next time to report a second root.
  OldRoot oldRoots_[kOldRoots];  ///< Roots that were left.
  size_t nextOldRoot_;           ///< Place of the next one.
};

}  // namespace internal
}  // namespace nowtree
