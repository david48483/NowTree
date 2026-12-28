/**
 * @file NeighborTable.cpp
 * @brief The table of boards in range. It does not choose a parent.
 */
#include "NeighborTable.h"

#include <new>

namespace nowtree {
namespace internal {

namespace {

/// Cost of one failed message, in hundredths. Three in a row cost almost a hop.
constexpr uint32_t kFailCost = 3000;

/// A message that arrived takes this much away. So the cost grows if more than
/// one of eleven messages fails.
constexpr uint32_t kArrivedCost = 300;

/// The highest cost of failed messages. It is more than two hops.
constexpr uint32_t kMaxFailCost = 24000;

/// The cost falls by one hundredth in this time, so by 5 in a minute.
constexpr uint64_t kFadeMs = 120;

/**
 * @brief Lets the cost of failed messages fade.
 * @param cost     The cost, in hundredths.
 * @param sinceMs  Time since the last change.
 * @return The new cost.
 */
uint16_t fade(uint16_t cost, uint64_t sinceMs) {
  const uint64_t less = sinceMs / kFadeMs;
  return less < cost ? static_cast<uint16_t>(cost - less) : static_cast<uint16_t>(0);
}

/**
 * @brief Decides which of two boards is more useful as a parent.
 * @param a  First board.
 * @param b  Second board.
 * @return true if a is more useful.
 */
bool isMoreUseful(const Neighbor& a, const Neighbor& b) {
  if (a.root.id != b.root.id) {
    return isBetterRoot(a.root, b.root);
  }
  if (a.distance != b.distance) {
    return a.distance < b.distance;
  }
  return a.rssi > b.rssi;
}

}  // namespace

bool isBetterRoot(const RootInfo& a, const RootInfo& b) {
  if (a.real != b.real) {
    return a.real;
  }
  return a.id < b.id;
}

Error NeighborTable::begin(const MacAddress& self, size_t capacity) {
  end();
  entries_ = new (std::nothrow) Neighbor[capacity]();
  if (entries_ == nullptr) {
    return Error::NoMemory;
  }
  capacity_ = capacity;
  self_ = self;
  return Error::Ok;
}

void NeighborTable::end() {
  delete[] entries_;
  entries_ = nullptr;
  capacity_ = 0;
  count_ = 0;
  parent_ = MacAddress();
}

Neighbor* NeighborTable::hear(const Neighbor& news) {
  Neighbor* entry = find(news.id);
  int8_t rssi = news.rssi;
  uint16_t failCost = 0;
  if (entry != nullptr) {
    failCost = fade(entry->failCost, news.heardMs - entry->heardMs);
    // One message can be unusually weak or strong, so it counts for a quarter.
    rssi = static_cast<int8_t>((entry->rssi * 3 + news.rssi) / 4);
  } else {
    entry = makePlace(news);
    if (entry == nullptr) {
      return nullptr;
    }
  }
  *entry = news;
  entry->rssi = rssi;
  entry->failCost = failCost;
  return entry;
}

void NeighborTable::sent(const MacAddress& id, bool delivered) {
  Neighbor* entry = find(id);
  if (entry == nullptr) {
    return;
  }
  uint32_t cost = entry->failCost;
  if (!delivered) {
    cost = cost + kFailCost < kMaxFailCost ? cost + kFailCost : kMaxFailCost;
  } else {
    cost = cost > kArrivedCost ? cost - kArrivedCost : 0;
  }
  entry->failCost = static_cast<uint16_t>(cost);
}

void NeighborTable::hearChild(const MacAddress& id, int8_t rssi, uint64_t now) {
  Neighbor* entry = find(id);
  if (entry == nullptr) {
    Neighbor news = Neighbor();
    news.id = id;
    news.rssi = rssi;
    news.distance = kNoPath;
    news.parent = self_;
    entry = makePlace(news);
    if (entry == nullptr) {
      return;
    }
    *entry = news;
  }
  entry->parent = self_;
  entry->heardMs = now;
}

Neighbor* NeighborTable::makePlace(const Neighbor& news) {
  if (count_ < capacity_) {
    ++count_;
    return &entries_[count_ - 1];
  }
  Neighbor* worst = nullptr;
  for (size_t i = 0; i < count_; ++i) {
    Neighbor& entry = entries_[i];
    if (isChild(entry) || entry.id == parent_) {
      continue;
    }
    if (worst == nullptr || isMoreUseful(*worst, entry)) {
      worst = &entry;
    }
  }
  // A child is always worth a place, because messages must reach it.
  return worst != nullptr && (isChild(news) || isMoreUseful(news, *worst)) ? worst : nullptr;
}

Neighbor* NeighborTable::find(const MacAddress& id) {
  for (size_t i = 0; i < count_; ++i) {
    if (entries_[i].id == id) {
      return &entries_[i];
    }
  }
  return nullptr;
}

const Neighbor* NeighborTable::find(const MacAddress& id) const {
  for (size_t i = 0; i < count_; ++i) {
    if (entries_[i].id == id) {
      return &entries_[i];
    }
  }
  return nullptr;
}

void NeighborTable::remove(const MacAddress& id) {
  Neighbor* entry = find(id);
  if (entry != nullptr) {
    --count_;
    *entry = entries_[count_];
  }
}

void NeighborTable::removeOlderThan(uint64_t oldestMs) {
  size_t i = 0;
  while (i < count_) {
    if (entries_[i].heardMs < oldestMs) {
      --count_;
      entries_[i] = entries_[count_];
    } else {
      ++i;
    }
  }
}

size_t NeighborTable::childCount() const {
  size_t children = 0;
  for (size_t i = 0; i < count_; ++i) {
    children += isChild(entries_[i]) ? 1 : 0;
  }
  return children;
}

}  // namespace internal
}  // namespace nowtree
