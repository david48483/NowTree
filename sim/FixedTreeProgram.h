/**
 * @file
 * @brief A very simple program that sends messages up a tree that never changes.
 *
 * It checks the simulator, and it shows how to write a program. It is not the
 * NowTree protocol: the parent is given, and there is no encryption.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include "NodeHost.h"
#include "World.h"

namespace nowtree {
namespace sim {

/** @brief Settings of FixedTreeProgram. */
struct FixedTreeConfig {
  NodeIndex parent = kNoNode; /**< The parent, or kNoNode for the root. */
  uint8_t channel = 1;        /**< Channel to use, 1 to 13. */
  uint32_t networkId = 1;     /**< The first 4 bytes of each frame. */
  uint32_t intervalMs = 5000; /**< Time between two messages of one node. */
  size_t messageBytes = 55;   /**< Size of each frame, 16 or more. */
};

/**
 * @brief Sends one message in each interval, and passes on the messages of
 *        other nodes.
 *
 * A message that the parent did not confirm is dropped.
 */
class FixedTreeProgram : public INodeProgram, public IRadioListener {
 public:
  /**
   * @brief Creates the program.
   * @param host    The board. It must live longer than this object.
   * @param config  The settings.
   */
  FixedTreeProgram(NodeHost& host, const FixedTreeConfig& config);

  /**
   * @brief Makes a factory for World::addNode().
   * @param config  The settings.
   * @return The factory.
   */
  static ProgramFactory factory(const FixedTreeConfig& config);

  void start() override;
  void onTimer() override;
  void onFrame(const RadioFrame& frame) override;
  void onSendDone(bool delivered) override;

 private:
  /** @brief Sends the oldest waiting message if the radio is free. */
  void sendNext();

  NodeHost& host_;                           /**< The board. */
  FixedTreeConfig config_;                   /**< The settings. */
  uint64_t nextWakeMs_;                      /**< Time of the next message. */
  std::deque<std::vector<uint8_t>> waiting_; /**< Oldest first. */
  bool sending_;                             /**< true until onSendDone(). */
};

}  // namespace sim
}  // namespace nowtree
