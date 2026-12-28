/**
 * @file ChannelScan.h
 * @brief Collects what a scan found on each channel.
 *
 * It does not move the radio and does not send. MeshCore does that.
 */
#pragma once

#include <cstdint>

#include "CoreTypes.h"
#include "Messages.h"
#include "NeighborTable.h"

namespace nowtree {
namespace internal {

/**
 * @brief The results of one scan.
 */
class ChannelScan {
 public:
  /// Creates an empty scan.
  ChannelScan() : found_(), hasFound_(), waiting_(0) {}

  /**
   * @brief Deletes old results and starts again.
   * @param channels  The channels to visit. Bit n means channel n.
   */
  void start(uint16_t channels);

  /**
   * @brief Gives the next channel to visit.
   * @return A channel from 1 to 13, or 0 if all were visited.
   */
  uint8_t nextChannel();

  /**
   * @brief Saves an answer. Only the best one of each channel is kept.
   *
   * The best answer is about the best root. For the same root, the newest life
   * sign wins, and then the strongest signal.
   *
   * @param channel   Where it was heard.
   * @param neighbor  The board that answered.
   */
  void heard(uint8_t channel, const Neighbor& neighbor);

  /**
   * @brief Gives the best answer of one channel.
   * @param channel  The channel, 1 to 13.
   * @return The board that answered, or null.
   */
  const Neighbor* at(uint8_t channel) const;

  /**
   * @brief Tells which of two answers leads to the better part of the network.
   * @param a  First answer.
   * @param b  Second answer.
   * @return true if a has a better root, or newer news about the same root.
   */
  static bool isBetter(const RootInfo& a, const RootInfo& b);

 private:
  Neighbor found_[kMaxChannel + 1];  ///< Best answer of each channel.
  bool hasFound_[kMaxChannel + 1];   ///< False if nobody answered there.
  uint16_t waiting_;                 ///< Channels that were not visited yet.
};

}  // namespace internal
}  // namespace nowtree
