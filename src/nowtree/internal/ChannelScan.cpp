/**
 * @file ChannelScan.cpp
 * @brief The results of a scan. It does not move the radio.
 */
#include "ChannelScan.h"

namespace nowtree {
namespace internal {

void ChannelScan::start(uint16_t channels) {
  waiting_ = channels;
  for (bool& found : hasFound_) {
    found = false;
  }
}

uint8_t ChannelScan::nextChannel() {
  for (uint8_t channel = 1; channel <= kMaxChannel; ++channel) {
    if ((waiting_ >> channel & 1U) != 0) {
      waiting_ = static_cast<uint16_t>(waiting_ & ~(1U << channel));
      return channel;
    }
  }
  return 0;
}

bool ChannelScan::isBetter(const RootInfo& a, const RootInfo& b) {
  return a.id == b.id ? a.seq > b.seq : isBetterRoot(a, b);
}

void ChannelScan::heard(uint8_t channel, const Neighbor& neighbor) {
  if (channel < 1 || channel > kMaxChannel) {
    return;
  }
  Neighbor& best = found_[channel];
  if (hasFound_[channel] && !isBetter(neighbor.root, best.root) &&
      (isBetter(best.root, neighbor.root) || neighbor.rssi <= best.rssi)) {
    return;
  }
  best = neighbor;
  hasFound_[channel] = true;
}

const Neighbor* ChannelScan::at(uint8_t channel) const {
  return channel >= 1 && channel <= kMaxChannel && hasFound_[channel] ? &found_[channel] : nullptr;
}

}  // namespace internal
}  // namespace nowtree
