/**
 * @file Tree.cpp
 * @brief The rules of the tree. It does not send messages.
 *
 * The rules are in docs/PROTOCOL.md, section "The tree".
 */
#include "Tree.h"

namespace nowtree {
namespace internal {
namespace {

/// A new parent must be this much better. A smaller step would let the tree
/// jump back and forth when signals change a little.
constexpr int kClearlyBetter = 40;

/// Cost of one hop. Each hop sends every message again, so hops matter most.
constexpr int kHopCost = 100;

/// Cost of a parent on battery. It is above kClearlyBetter, so a node leaves a
/// parent on battery if an equal one has wall power.
constexpr int kBatteryCost = 50;

/// Cost of each child that a parent already has.
constexpr int kChildCost = 2;

/// Signals closer than this to the limit are weak, and cost 5 for each dB.
constexpr int kWeakSignalDb = 10;

/// A parent may be this much weaker than a new parent, before we leave it.
constexpr int kKeepSignalDb = 6;

/// News about an old root are compared with our memory for this long. A root
/// with erased storage can start at a lower number, so the memory must end.
constexpr uint64_t kOldRootMs = 600000;

/// Time between two reports about a second root.
constexpr uint64_t kSecondRootMs = 600000;

}  // namespace

constexpr size_t Tree::kOldRoots;

Tree::Tree(NeighborTable& neighbors, Diagnostics& diagnostics, IRandom& random)
    : neighbors_(neighbors),
      diagnostics_(diagnostics),
      random_(random),
      self_(),
      isRoot_(false),
      config_(),
      roundMs_(5000),
      root_(),
      parent_(),
      previousSeq_(0),
      distance_(0),
      publishedDistance_(0),
      newestSeq_(0),
      newestSeqMs_(0),
      lifeSignMs_(0),
      leadsSinceMs_(0),
      wantsToLeave_(false),
      blocked_(),
      blockedUntilMs_(0),
      nextSecondRootMs_(0),
      oldRoots_(),
      nextOldRoot_(0) {}

void Tree::begin(const MacAddress& self, bool isRoot, const TreeConfig& config, uint64_t now) {
  self_ = self;
  isRoot_ = isRoot;
  config_ = config;
  root_ = RootInfo{isRoot, self, 0};
  parent_ = MacAddress();
  neighbors_.setParent(parent_);
  distance_ = 0;
  leadsSinceMs_ = now;
  blockedUntilMs_ = 0;
  nextSecondRootMs_ = 0;
  for (OldRoot& old : oldRoots_) {
    old = OldRoot();
  }
}

uint64_t Tree::silenceMs() const {
  // Each hop repeats the life sign after a random wait, so two of them can be
  // more than a round apart. The extra half round covers this.
  return static_cast<uint64_t>(config_.missedRounds) * roundMs_ + roundMs_ / 2;
}

TreeChange Tree::heard(const MacAddress& id, uint64_t now) {
  const Neighbor* neighbor = neighbors_.find(id);
  if (neighbor == nullptr) {
    return TreeChange();
  }
  if (!leads() && neighbor->root.id == root_.id && neighbor->root.seq > newestSeq_) {
    newestSeq_ = neighbor->root.seq;
    newestSeqMs_ = now;
  }
  if (isRoot_ && leads() && neighbor->root.real && neighbor->root.id != self_ &&
      self_ < neighbor->root.id && now >= nextSecondRootMs_) {
    // This root wins, but the user must know that there are two.
    nextSecondRootMs_ = now + kSecondRootMs;
    diagnostics_.report(DiagnosticType::SecondRootFound, DiagnosticReason::None, neighbor->root.id);
  }
  return update(now, DiagnosticReason::Silent);
}

TreeChange Tree::check(uint64_t now) {
  return update(now, DiagnosticReason::Silent);
}

uint64_t Tree::nextCheckMs() const {
  if (leads()) {
    return kNever;
  }
  const uint64_t rootGoneMs = newestSeqMs_ + silenceMs();
  const Neighbor* parent = parent_.isZero() ? nullptr : neighbors_.find(parent_);
  if (parent == nullptr) {
    return rootGoneMs;
  }
  const uint64_t parentGoneMs = parent->heardMs + silenceMs();
  return parentGoneMs < rootGoneMs ? parentGoneMs : rootGoneMs;
}

void Tree::parentAnswered(uint64_t now) {
  Neighbor* parent = neighbors_.find(parent_);
  if (parent != nullptr) {
    parent->heardMs = now;
  }
}

TreeChange Tree::leaveParent(DiagnosticReason reason, uint64_t now) {
  if (parent_.isZero()) {
    return TreeChange();
  }
  blocked_ = parent_;
  blockedUntilMs_ = now + 2ULL * roundMs_;
  return update(now, reason);
}

void Tree::restartTimers(uint64_t now) {
  newestSeqMs_ = now;
  lifeSignMs_ = now;
  parentAnswered(now);
}

void Tree::skipTime(uint64_t awayMs) {
  newestSeqMs_ += awayMs;
  lifeSignMs_ += awayMs;
  Neighbor* parent = neighbors_.find(parent_);
  if (parent != nullptr) {
    parent->heardMs += awayMs;
  }
}

bool Tree::isNews(const RootInfo& root, uint64_t now) const {
  if (root.id == self_) {
    return false;
  }
  for (const OldRoot& old : oldRoots_) {
    if (old.id == root.id && now < old.untilMs && root.seq <= old.seq) {
      return false;
    }
  }
  return true;
}

void Tree::remember(const MacAddress& id, uint32_t seq, uint64_t now) {
  OldRoot* place = nullptr;
  for (OldRoot& old : oldRoots_) {
    if (old.id == id) {
      place = &old;
    }
  }
  if (place == nullptr) {
    place = &oldRoots_[nextOldRoot_];
    nextOldRoot_ = (nextOldRoot_ + 1) % kOldRoots;
  }
  *place = OldRoot{id, seq, now + kOldRootMs};
}

bool Tree::canFollow(const Neighbor& neighbor, uint64_t now) const {
  if (neighbor.distance >= config_.maxHops || neighbor.parent == self_ ||
      neighbor.root.id == self_ || neighbor.rssi < config_.minRssi) {
    return false;
  }
  if (neighbor.id == blocked_ && now < blockedUntilMs_) {
    return false;
  }
  if (neighbor.childCount >= config_.maxChildren && neighbor.id != parent_) {
    return false;
  }
  return now < neighbor.heardMs + silenceMs();
}

bool Tree::canStay(const Neighbor* parent, uint64_t now) const {
  return parent != nullptr && parent->root.id == root_.id && parent->parent != self_ &&
         parent->distance < config_.maxHops && now < parent->heardMs + silenceMs() &&
         parent->rssi >= config_.minRssi - kKeepSignalDb &&
         !(parent->id == blocked_ && now < blockedUntilMs_);
}

int Tree::cost(const Neighbor& neighbor) const {
  int result = neighbor.distance * kHopCost;
  const int margin = neighbor.rssi - config_.minRssi;
  if (margin < kWeakSignalDb) {
    result += (kWeakSignalDb - margin) * 5;
  }
  // The signal shows only how well this board hears the neighbor.
  result += neighbor.failCost / 100;
  if (neighbor.onBattery) {
    result += kBatteryCost;
  }
  // This board would be a child too, so it does not count itself.
  const int others = neighbor.childCount - (neighbor.id == parent_ ? 1 : 0);
  return result + others * kChildCost;
}

void Tree::lead(uint64_t now, TreeChange& change) {
  change.root = true;
  change.parent = change.parent || !parent_.isZero();
  change.distance = true;
  root_ = RootInfo{isRoot_, self_, 0};
  parent_ = MacAddress();
  neighbors_.setParent(parent_);
  distance_ = 0;
  leadsSinceMs_ = now;
}

void Tree::follow(const Neighbor& neighbor, DiagnosticReason reason, uint64_t now,
                  TreeChange& change) {
  const bool sameRoot = neighbor.root.id == root_.id;
  const uint8_t distance = static_cast<uint8_t>(neighbor.distance + 1);
  change.lifeSign = change.lifeSign || !sameRoot || neighbor.root.seq > root_.seq;
  change.root = change.root || !sameRoot;
  change.distance = change.distance || distance != distance_;
  if (neighbor.id != parent_) {
    change.parent = true;
    wantsToLeave_ = false;
    diagnostics_.report(DiagnosticType::ParentChanged, reason, neighbor.id);
  }
  if (!sameRoot) {
    previousSeq_ = neighbor.root.seq;
  } else if (neighbor.root.seq > root_.seq) {
    previousSeq_ = root_.seq;
  }
  root_ = neighbor.root;
  parent_ = neighbor.id;
  neighbors_.setParent(parent_);
  distance_ = distance;
  publishedDistance_ = distance;
  lifeSignMs_ = now;
  if (!sameRoot || root_.seq > newestSeq_) {
    newestSeq_ = root_.seq;
    newestSeqMs_ = now;
  }
}

TreeChange Tree::update(uint64_t now, DiagnosticReason reason) {
  TreeChange change;
  if (!leads() && now >= newestSeqMs_ + silenceMs()) {
    remember(root_.id, newestSeq_, now);
    if (root_.real) {
      diagnostics_.report(DiagnosticType::RootLost, DiagnosticReason::Silent, root_.id);
    }
    if (!parent_.isZero()) {
      diagnostics_.report(DiagnosticType::ParentChanged, DiagnosticReason::Silent);
    }
    lead(now, change);
  }
  joinBetterRoot(now, change);
  if (!leads()) {
    updateParent(now, reason, change);
  }
  return change;
}

void Tree::joinBetterRoot(uint64_t now, TreeChange& change) {
  const Neighbor* best = nullptr;
  for (size_t i = 0; i < neighbors_.count(); ++i) {
    const Neighbor& neighbor = neighbors_.at(i);
    if (!canFollow(neighbor, now) || !isBetterRoot(neighbor.root, root_) ||
        !isNews(neighbor.root, now)) {
      continue;
    }
    if (best == nullptr || isBetterRoot(neighbor.root, best->root) ||
        (neighbor.root.id == best->root.id && cost(neighbor) < cost(*best))) {
      best = &neighbor;
    }
  }
  if (best == nullptr) {
    return;
  }
  const bool hadIsland =
      leads() && neighbors_.childCount() > 0 && now >= leadsSinceMs_ + 2ULL * roundMs_;
  if (!leads()) {
    // Old news about the root that we leave could still go around.
    remember(root_.id, newestSeq_, now);
  }
  if (isRoot_ && leads()) {
    diagnostics_.report(DiagnosticType::SecondRootFound, DiagnosticReason::BetterRoot,
                        best->root.id);
  }
  if (best->root.real) {
    diagnostics_.report(DiagnosticType::RootFound, DiagnosticReason::BetterRoot, best->root.id);
  }
  if (hadIsland) {
    diagnostics_.report(DiagnosticType::IslandsMerged, DiagnosticReason::BetterRoot, best->root.id);
  }
  follow(*best, DiagnosticReason::BetterRoot, now, change);
}

void Tree::updateParent(uint64_t now, DiagnosticReason reason, TreeChange& change) {
  const Neighbor* parent = parent_.isZero() ? nullptr : neighbors_.find(parent_);
  bool stays = canStay(parent, now);

  // A neighbor is safe if its news did not come through this board. That is
  // sure if its life sign is newer than ours, or if it is closer to the root
  // with the same life sign. Any other choice could make a loop.
  const Neighbor* best = nullptr;
  for (size_t i = 0; i < neighbors_.count(); ++i) {
    const Neighbor& neighbor = neighbors_.at(i);
    const bool safe = neighbor.root.seq > root_.seq ||
                      (neighbor.root.seq == root_.seq && neighbor.distance < publishedDistance_);
    if (neighbor.root.id == root_.id && neighbor.id != parent_ && safe &&
        canFollow(neighbor, now) && (best == nullptr || cost(neighbor) < cost(*best))) {
      best = &neighbor;
    }
  }

  // The parent talks, but it is cut off from the root and others are not.
  if (stays && best != nullptr && parent->root.seq <= root_.seq && best->root.seq > root_.seq &&
      now >= lifeSignMs_ + 5ULL * roundMs_ / 2) {
    stays = false;
  }
  if (!stays) {
    if (best != nullptr) {
      follow(*best, reason, now, change);
    } else if (!parent_.isZero()) {
      diagnostics_.report(DiagnosticType::ParentChanged, reason);
      parent_ = MacAddress();
      neighbors_.setParent(parent_);
      distance_ = kNoPath;
      change.parent = true;
      change.distance = true;
    }
    return;
  }

  if (parent->root.seq > root_.seq) {
    // Many boards can join one parent at the same moment. Then some of them
    // leave again, so that about maxChildren stay.
    wantsToLeave_ = parent->childCount > config_.maxChildren &&
                    randomBelow(random_, parent->childCount) <
                        static_cast<uint32_t>(parent->childCount - config_.maxChildren);
    follow(*parent, reason, now, change);
  } else if (parent->root.seq == root_.seq && parent->distance + 1 < distance_) {
    follow(*parent, reason, now, change);
  }
  if (best != nullptr && (wantsToLeave_ || cost(*best) + kClearlyBetter <= cost(*parent)) &&
      (best->root.seq > root_.seq ||
       (best->root.seq == root_.seq && best->distance < publishedDistance_))) {
    follow(*best, DiagnosticReason::BetterParent, now, change);
  }
}

}  // namespace internal
}  // namespace nowtree
