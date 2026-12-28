/**
 * @file
 * @brief What a simulated board gives to the program that runs on it.
 *
 * A board has a radio, a clock, random numbers and storage. The program is
 * the code under test. This file does not contain a mesh protocol.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "EventQueue.h"
#include "Metrics.h"
#include "SimRadio.h"
#include "SimRandom.h"
#include "nowtree/Interfaces.h"

namespace nowtree {
namespace sim {

/** @brief The clock of one board. It starts at 0 each time the board starts. */
class SimClock : public IClock {
 public:
  /**
   * @brief Creates a clock.
   * @param events  Gives the simulated time. It must live longer.
   */
  explicit SimClock(const EventQueue& events) : events_(events), startedAt_(0) {}

  /** @brief Sets the clock to 0. */
  void restart() { startedAt_ = events_.now(); }

  /** @brief Gives the moment when the clock was 0. @return Simulated time. */
  SimTime startedAt() const { return startedAt_; }

  uint64_t nowMs() const override { return (events_.now() - startedAt_) / kMillisecond; }

 private:
  const EventQueue& events_; /**< Gives the simulated time. */
  SimTime startedAt_;        /**< When the board started. */
};

/** @brief The random numbers of one board. */
class SimNodeRandom : public IRandom {
 public:
  /**
   * @brief Creates one stream of numbers.
   * @param seed    Seed of the simulation.
   * @param stream  Number of the stream.
   */
  SimNodeRandom(uint64_t seed, uint64_t stream) : random_(seed, stream) {}

  uint32_t next() override { return static_cast<uint32_t>(random_.next() >> 32); }

 private:
  SimRandom random_; /**< The generator. */
};

/** @brief The storage of one board, in memory. It survives a power loss. */
class SimStorage : public IStorage {
 public:
  Error read(const char* key, void* data, size_t capacity, size_t& size) override;
  Error write(const char* key, const void* data, size_t size) override;
  Error remove(const char* key) override;

  /** @brief Counts the writes. Real flash wears out. @return The count. */
  uint64_t writes() const { return writes_; }

 private:
  std::map<std::string, std::vector<uint8_t>> values_; /**< Saved values. */
  uint64_t writes_ = 0;                                /**< Number of writes. */
};

/** @brief The Wi-Fi router of one network. */
struct Router {
  bool on = false;     /**< true if it has power. */
  uint8_t channel = 1; /**< Its channel. A router can change it at any time. */
};

/**
 * @brief The code that runs on a simulated board.
 *
 * The object is created when the board gets power and destroyed when it loses
 * power. So everything that is not in storage is lost, like on a real board.
 */
class INodeProgram {
 public:
  virtual ~INodeProgram() = default;

  /** @brief Called once after the board got power. */
  virtual void start() = 0;

  /** @brief Called at the time that NodeHost::wakeAt() set. */
  virtual void onTimer() = 0;

  /**
   * @brief Called when the router turns on or off, or changes its channel.
   *
   * Only a root has a Wi-Fi connection. Other programs ignore it.
   *
   * @param router  The new state.
   */
  virtual void onRouterChanged(const Router& router) { static_cast<void>(router); }

  /**
   * @brief Called when the board changes between mains power and battery.
   * @param onBattery  true if it runs on battery now.
   */
  virtual void onPowerSource(bool onBattery) { static_cast<void>(onBattery); }
};

/**
 * @brief One simulated board.
 *
 * World creates it. A program uses it to reach the interfaces of the library,
 * and to report what happens. The reports are only for the measurements.
 */
class NodeHost {
 public:
  /**
   * @brief Creates a board without power.
   * @param events         Event list. It must live longer than this object.
   * @param medium         The air. It must live longer than this object.
   * @param metrics        Gets the reports. It must live longer.
   * @param router         The router of this network. It must live longer.
   * @param network        Number of the network.
   * @param position       Where the board is.
   * @param maxFrameBytes  Largest frame of the board.
   * @param seed           Seed of the simulation.
   */
  NodeHost(EventQueue& events, Medium& medium, Metrics& metrics, const Router& router,
           uint32_t network, const Position& position, size_t maxFrameBytes, uint64_t seed);
  ~NodeHost();
  NodeHost(const NodeHost&) = delete;
  NodeHost& operator=(const NodeHost&) = delete;
  NodeHost(NodeHost&&) = delete;
  NodeHost& operator=(NodeHost&&) = delete;

  /** @brief Gives the number of this board. @return The number. */
  NodeIndex node() const { return radio_.node(); }

  /** @brief Gives the number of the network. @return The number. */
  uint32_t network() const { return network_; }

  /** @brief Gives the radio. @return The radio. */
  SimRadio& radio() { return radio_; }

  /** @brief Gives the clock. @return The clock. */
  SimClock& clock() { return clock_; }

  /** @brief Gives the random numbers. @return The generator. */
  SimNodeRandom& random() { return random_; }

  /** @brief Gives the storage. @return The storage. */
  SimStorage& storage() { return storage_; }

  /** @brief Gives the router of this network. @return Its state now. */
  const Router& router() const { return router_; }

  /** @brief Tells if the board runs on battery. @return true for battery. */
  bool onBattery() const { return onBattery_; }

  /** @brief Tells if the board has power. @return true if it runs. */
  bool isOn() const { return program_ != nullptr; }

  /**
   * @brief Sets the only timer of the board. It replaces the old time.
   * @param timeMs  When to call onTimer(), in the time of clock(). A time in
   *                the past calls it as soon as possible, but not from here.
   */
  void wakeAt(uint64_t timeMs);

  /** @brief Turns the timer off. */
  void cancelWake();

  /**
   * @brief Counts how often the program had to run.
   * @return Calls of onTimer() and of the radio listener, since time 0.
   */
  uint64_t wakeUps() const { return timerCalls_ + radio_.wakeUps(); }

  /**
   * @brief Reports the parent of this node.
   * @param parent  The parent, or an address of zeros if there is none.
   */
  void reportParent(const MacAddress& parent);

  /**
   * @brief Reports that this node created a message.
   * @param id  Any number that this node does not use again, also not after a
   *            restart.
   */
  void reportCreated(uint64_t id);

  /**
   * @brief Reports that a message reached its goal, which is this node.
   * @param origin  The node that created the message.
   * @param id      The number that it used in reportCreated().
   */
  void reportArrived(const MacAddress& origin, uint64_t id);

  /**
   * @brief Gives power to the board and starts its program.
   *
   * Only World calls this and the functions below.
   *
   * @param program  The program. The board must be off.
   */
  void powerOn(std::unique_ptr<INodeProgram> program);

  /** @brief Takes the power away and destroys the program. */
  void powerOff();

  /** @brief Tells the program that the router changed. */
  void routerChanged();

  /**
   * @brief Changes the power source and tells the program.
   * @param onBattery  true for battery.
   */
  void setOnBattery(bool onBattery);

 private:
  EventQueue& events_;                    /**< Event list. */
  Metrics& metrics_;                      /**< Gets the reports. */
  const Router& router_;                  /**< Router of this network. */
  uint32_t network_;                      /**< Number of the network. */
  SimRadio radio_;                        /**< The radio. */
  SimClock clock_;                        /**< The clock. */
  SimNodeRandom random_;                  /**< The random numbers. */
  SimStorage storage_;                    /**< The storage. */
  bool onBattery_;                        /**< true if on battery. */
  EventId timer_;                         /**< The timer, or kNoEvent. */
  uint64_t timerCalls_;                   /**< Calls of onTimer(). */
  std::unique_ptr<INodeProgram> program_; /**< Null while the board is off. */
};

}  // namespace sim
}  // namespace nowtree
