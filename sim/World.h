/**
 * @file
 * @brief A whole simulation: boards, air, routers and measurements.
 *
 * Tests and scenarios start here. docs/SIMULATOR.md has a full example. This
 * file does not decide if a scenario passed.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "EventQueue.h"
#include "Medium.h"
#include "Metrics.h"
#include "NodeHost.h"
#include "RadioModel.h"

namespace nowtree {
namespace sim {

/** @brief Largest ESP-NOW frame of a board with version 1. */
const size_t kFrameBytesV1 = 250;

/** @brief Largest ESP-NOW frame of a board with version 2. */
const size_t kFrameBytesV2 = 1470;

/** @brief Creates the program of a board, each time the board gets power. */
using ProgramFactory = std::function<std::unique_ptr<INodeProgram>(NodeHost& host)>;

/**
 * @brief One simulation.
 *
 * The same seed and the same calls always give the same result.
 *
 * Change the world only between runs, or from an event in events(). Do not
 * change it from inside a program.
 *
 * @code
 * World world(1);
 * NodeIndex root = world.addNode({0, 0}, makeRoot);
 * world.powerOn(root);
 * world.events().at(60 * kSecond, [&] { world.powerOff(root); });
 * world.run(120 * kSecond);
 * @endcode
 */
class World {
 public:
  /**
   * @brief Creates an empty world.
   * @param seed    Decides every random number.
   * @param config  Radio settings.
   */
  explicit World(uint64_t seed, const RadioConfig& config = RadioConfig());

  /**
   * @brief Adds a board. It has no power yet.
   * @param position       Where it is.
   * @param factory        Creates its program.
   * @param network        Number of its network. It only selects the router
   *                       and groups the measurements.
   * @param maxFrameBytes  kFrameBytesV1 or kFrameBytesV2.
   * @return The number of the board. The first one is 0.
   */
  NodeIndex addNode(const Position& position, ProgramFactory factory, uint32_t network = 0,
                    size_t maxFrameBytes = kFrameBytesV1);

  /** @brief Gives the number of boards. @return The count. */
  size_t size() const { return hosts_.size(); }

  /**
   * @brief Gives one board.
   * @param node  Its number.
   * @return The board.
   */
  NodeHost& host(NodeIndex node) { return *hosts_[node]; }

  /**
   * @brief Gives one board to read from.
   * @param node  Its number.
   * @return The board.
   */
  const NodeHost& host(NodeIndex node) const { return *hosts_[node]; }

  /**
   * @brief Gives power to a board. Nothing happens if it is on.
   * @param node  The board.
   */
  void powerOn(NodeIndex node);

  /** @brief Gives power to every board at the same moment. */
  void powerOnAll();

  /**
   * @brief Takes power from a board. Nothing happens if it is off.
   * @param node  The board. Only its storage survives.
   */
  void powerOff(NodeIndex node);

  /**
   * @brief Moves a board.
   * @param node      The board.
   * @param position  Its new place.
   */
  void move(NodeIndex node, const Position& position);

  /**
   * @brief Changes the power source of a board. The board keeps running.
   * @param node       The board.
   * @param onBattery  true for battery, false for mains.
   */
  void setOnBattery(NodeIndex node, bool onBattery);

  /**
   * @brief Turns the router of a network on. It can use another channel now.
   * @param channel  Its channel, 1 to 13.
   * @param network  Number of the network.
   */
  void routerOn(uint8_t channel, uint32_t network = 0);

  /**
   * @brief Turns the router of a network off.
   * @param network  Number of the network.
   */
  void routerOff(uint32_t network = 0);

  /**
   * @brief Moves the router of a network to another channel.
   * @param channel  Its new channel, 1 to 13.
   * @param network  Number of the network.
   */
  void setRouterChannel(uint8_t channel, uint32_t network = 0);

  /**
   * @brief Gives the router of a network.
   * @param network  Number of the network.
   * @return Its state now.
   */
  const Router& router(uint32_t network = 0) { return routers_[network]; }

  /**
   * @brief Tells if all boards of a network with power use one channel.
   * @param network  Number of the network.
   * @return true if they do. Also true if no radio runs.
   */
  bool isOnOneChannel(uint32_t network = 0) const;

  /** @brief Runs the simulation. @param duration  Time to add, in microseconds. */
  void run(SimTime duration) { events_.runUntil(events_.now() + duration); }

  /**
   * @brief Starts a new measurement from now, also for the radio counters.
   *
   * Use it after the network is ready, so that the start does not count.
   */
  void restartMeasurement();

  /**
   * @brief Gives the part of the time in which the air at a board was not free.
   * @param node  The board.
   * @return 0 to 1, since restartMeasurement(). Waiting time does not count.
   */
  double busyShare(NodeIndex node) const;

  /**
   * @brief Gives the channel use at a board, calculated like the cost tables.
   *
   * It includes the average wait before each frame. Hidden senders can overlap,
   * so in a very busy network it can be above 1.
   *
   * @param node  The board.
   * @return Part of the time, since restartMeasurement().
   */
  double channelUse(NodeIndex node) const;

  /** @brief Gives the event list. @return Use it to plan changes. */
  EventQueue& events() { return events_; }

  /** @brief Gives the time now. @return Microseconds since the start. */
  SimTime now() const { return events_.now(); }

  /** @brief Gives the air. @return Use it to add walls and loss. */
  Medium& medium() { return medium_; }

  /** @brief Gives the air to read from. @return The air. */
  const Medium& medium() const { return medium_; }

  /** @brief Gives the measurements. @return The measurements. */
  const Metrics& metrics() const { return metrics_; }

 private:
  /**
   * @brief Changes a router and tells every board of its network.
   * @param network  Number of the network.
   * @param router   The new state.
   * @param type     What changed, for the timeline.
   */
  void changeRouter(uint32_t network, const Router& router, TimelineType type);

  // The order matters. The boards use everything above them, so they must be
  // destroyed first.
  uint64_t seed_;                                /**< Seed of all random numbers. */
  EventQueue events_;                            /**< Event list. */
  Medium medium_;                                /**< The air. */
  Metrics metrics_;                              /**< The measurements. */
  std::map<uint32_t, Router> routers_;           /**< Router of each network. */
  std::vector<ProgramFactory> factories_;        /**< One for each board. */
  std::vector<std::unique_ptr<NodeHost>> hosts_; /**< All boards. */
};

}  // namespace sim
}  // namespace nowtree
