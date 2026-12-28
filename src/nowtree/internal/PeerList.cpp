/**
 * @file PeerList.cpp
 * @brief Keeps the boards in the order of use. It does not call ESP-NOW.
 */
#include "PeerList.h"

namespace nowtree {
namespace internal {

constexpr size_t PeerList::kPlaces;

PeerList::Change PeerList::use(const MacAddress& peer) {
  Change change = Change();
  size_t place = 0;
  while (place < count_ && peers_[place] != peer) {
    ++place;
  }
  if (place == count_) {
    change.add = true;
    if (count_ < kPlaces) {
      ++count_;
    } else {
      place = kPlaces - 1;
      change.remove = true;
      change.removed = peers_[place];
    }
  }
  for (; place > 0; --place) {
    peers_[place] = peers_[place - 1];
  }
  peers_[0] = peer;
  return change;
}

void PeerList::forget(const MacAddress& peer) {
  size_t kept = 0;
  for (size_t i = 0; i < count_; ++i) {
    if (peers_[i] != peer) {
      peers_[kept] = peers_[i];
      ++kept;
    }
  }
  count_ = kept;
}

}  // namespace internal
}  // namespace nowtree
