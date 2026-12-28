/**
 * @file NeighborTable.cpp
 * @brief The table of boards in range. It does not choose a parent.
 */
#include "NeighborTable.h"

#include <new>

namespace nowtree {
namespace internal {

namespace {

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
  if (entry != nullptr) {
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
  return entry;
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
