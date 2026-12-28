/**
 * @file
 * @brief The radio of one simulated node, behind the IRadio interface.
 *
 * It connects the addresses and rules of IRadio to the node numbers of
 * Medium.h. It does not calculate collisions or loss.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

#include "Medium.h"
#include "nowtree/Interfaces.h"

namespace nowtree {
namespace sim {

/**
 * @brief Gives the address of a simulated node.
 *
 * A lower node number gives a lower address. The first byte marks the address
 * as a private one, so it is never the address of a real board.
 *
 * @param node  The node.
 * @return The address.
 */
MacAddress addressOf(NodeIndex node);

/**
 * @brief Finds the node of an address.
 * @param address  The address.
 * @return The node, or kNoNode if addressOf() did not make this address.
 */
NodeIndex nodeOf(const MacAddress& address);

/**
 * @brief A radio that sends into the simulated air.
 *
 * The sending power in RadioSettings is ignored. The range of all nodes comes
 * from RadioConfig.
 */
class SimRadio : public IRadio, public IMediumClient {
 public:
  /** @brief Gets called after the radio moved to another channel. */
  using ChannelCallback = std::function<void(uint8_t oldChannel, uint8_t newChannel)>;

  /**
   * @brief Creates a radio that is not running, and adds a node to the air.
   * @param medium         The air. It must live longer than this object.
   * @param position       Where the node is.
   * @param maxFrameBytes  Largest frame of this board: 250 or 1470.
   * @param onChannel      Called after each channel change.
   */
  SimRadio(Medium& medium, const Position& position, size_t maxFrameBytes,
           ChannelCallback onChannel);

  /** @brief Gives the number of this node. @return The number. */
  NodeIndex node() const { return node_; }

  /** @brief Tells if begin() was called. @return true if the radio runs. */
  bool isRunning() const { return listener_ != nullptr; }

  /** @brief Counts the calls to the listener. @return The count. */
  uint64_t wakeUps() const { return wakeUps_; }

  Error begin(const RadioSettings& settings, IRadioListener& listener) override;
  void end() override;
  MacAddress address() const override { return addressOf(node_); }
  uint16_t allowedChannels() const override { return allowedChannels_; }
  Error setChannel(uint8_t channel) override;
  uint8_t channel() const override;
  Error send(const MacAddress& to, const uint8_t* data, size_t size) override;
  Error broadcast(const uint8_t* data, size_t size) override;

  void onReceive(const ReceivedFrame& frame) override;
  void onSendDone(bool delivered) override;

 private:
  /**
   * @brief Checks a frame and gives it to the air.
   * @param to    The receiver, kEveryone or kNoNode.
   * @param data  The bytes to send.
   * @param size  Number of bytes.
   * @return The same errors as send().
   */
  Error sendTo(NodeIndex to, const uint8_t* data, size_t size);

  Medium& medium_;            /**< The air. */
  size_t boardMaxBytes_;      /**< Largest frame of this board. */
  ChannelCallback onChannel_; /**< Called after a channel change. */
  NodeIndex node_;            /**< Number of this node. */
  IRadioListener* listener_;  /**< Gets the events. Null if not running. */
  uint32_t networkId_;        /**< Other networks are dropped. */
  size_t maxFrameBytes_;      /**< Largest frame from the settings. */
  uint16_t allowedChannels_;  /**< One bit for each channel. */
  uint64_t wakeUps_;          /**< Calls to the listener. */
};

}  // namespace sim
}  // namespace nowtree
