/**
 * @file
 * @brief Runs the real network core on a simulated board.
 *
 * It does the job that the ESP32 code does on a real board: it passes events to
 * the core, wakes it at the right time, and plays the Wi-Fi part of a root. It
 * also writes down what happened, so that a scenario can check it.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "World.h"
#include "nowtree/internal/MeshCore.h"

namespace nowtree {
namespace sim {

class CoreProgram;

/** @brief A command that a node ran. */
struct CommandRecord {
  SimTime time = 0;             /**< When it ran. */
  GroupMask groups = kNoGroups; /**< Its groups, or kNoGroups. */
  std::vector<uint8_t> data;    /**< Its bytes. */
};

/** @brief A diagnostic event with the time of the simulation. */
struct DiagnosticRecord {
  SimTime time = 0;      /**< When it happened. */
  DiagnosticEvent event; /**< What happened. */
};

/** @brief The result of a command of the root. */
struct ResultRecord {
  uint32_t handle = 0;  /**< Number of the command. */
  GroupDelivery result; /**< How it ended. A command to one node uses only GroupDelivery::result. */
};

/** @brief What happened on one board. It stays when the board loses power. */
struct CoreLog {
  CoreProgram* program = nullptr;            /**< The program, or null while the board is off. */
  std::vector<CommandRecord> commands;       /**< Commands that a node ran. */
  std::vector<DiagnosticRecord> diagnostics; /**< All diagnostic events. */
  std::vector<ResultRecord> results;         /**< Results of the commands of a root. */
  std::vector<NodeEvent> nodeEvents;         /**< Nodes that came or went. Only in a root. */
  std::vector<NodePowerEvent> powerEvents;   /**< New power sources. Only in a root. */
  std::vector<size_t> statusSizes;           /**< Size of each status that a root got. */
  uint64_t timerCalls = 0;                   /**< How often the timer woke the core. */
  uint64_t onlineToRouterMs = 0;             /**< Time with a working router connection. */
  /** Sees each message that arrives, before the core. May be empty. */
  std::function<void(const RadioFrame&)> tap;
  bool refuseCommands = false; /**< Set it to play a full queue. */
};

/** @brief How to start the core. */
struct CoreProgramConfig {
  internal::CoreSettings settings;        /**< The settings. Name and password come from below. */
  std::string name = "home";              /**< Name of the network. */
  std::string password = "correct-horse"; /**< Password of the network. */
  size_t statusBytes = 16;                /**< Size of the status, 8 or more. 0 for no status. */
  /** Creates the encryption. Empty means SimCrypto, which is fast and not secure. */
  std::function<std::unique_ptr<ICrypto>()> makeCrypto;
};

/** @brief The core, its timer and its router connection on one board. */
class CoreProgram : public INodeProgram,
                    public IRadioListener,
                    public internal::ICoreEvents,
                    public internal::IRouterLink {
 public:
  /**
   * @brief Creates the program of one board.
   * @param host    The board.
   * @param config  How to start the core.
   * @param log     Gets what happens.
   */
  CoreProgram(NodeHost& host, const CoreProgramConfig& config, std::shared_ptr<CoreLog> log);
  ~CoreProgram() override;
  CoreProgram(const CoreProgram&) = delete;
  CoreProgram& operator=(const CoreProgram&) = delete;
  CoreProgram(CoreProgram&&) = delete;
  CoreProgram& operator=(CoreProgram&&) = delete;

  /**
   * @brief Makes a factory for World::addNode().
   * @param config  How to start the core.
   * @param log     Gets what happens.
   * @return The factory.
   */
  static ProgramFactory factory(const CoreProgramConfig& config,
                                const std::shared_ptr<CoreLog>& log);

  /** @brief Gives the core to read from. @return The core. */
  const internal::MeshCore& core() const { return core_; }

  /** @brief Gives the result of MeshCore::begin(). @return The error. */
  Error startError() const { return startError_; }

  /**
   * @brief Sends a command from this root.
   * @param target  The node.
   * @param data    The bytes.
   * @param[out] handle  Gets the number of the command.
   * @return The result of MeshCore::sendCommand().
   */
  Error sendCommand(const MacAddress& target, const std::vector<uint8_t>& data, uint32_t& handle);

  /**
   * @brief Sends a command to groups from this root.
   * @param groups  The groups.
   * @param data    The bytes.
   * @param[out] handle  Gets the number of the command.
   * @return The result of MeshCore::sendGroupCommand().
   */
  Error sendGroupCommand(GroupMask groups, const std::vector<uint8_t>& data, uint32_t& handle);

  /**
   * @brief Changes the groups of this node.
   * @param groups  The new groups.
   * @return The result of MeshCore::setGroups().
   */
  Error setGroups(GroupMask groups);

  /**
   * @brief Changes the size of the status of this node.
   * @param size  Number of bytes, 8 or more.
   * @return The result of MeshCore::setStatus().
   */
  Error setStatusSize(size_t size);

  /**
   * @brief Changes the round of the network.
   * @param round  The new round.
   * @return The result of MeshCore::setRound().
   */
  Error setRound(Round round);

  /**
   * @brief Deletes a node from this root.
   * @param id  The node.
   * @return The result of MeshCore::forgetNode().
   */
  Error forgetNode(const MacAddress& id);

  void start() override;
  void onTimer() override;
  void onRouterChanged(const Router& router) override;
  void onPowerSource(bool onBattery) override;

  void onFrame(const RadioFrame& frame) override;
  void onSendDone(bool delivered) override;

  void onStatus(const MacAddress& from, const uint8_t* data, size_t size) override;
  bool onCommand(GroupMask groups, const uint8_t* data, size_t size) override;
  void onNodeState(const NodeEvent& event) override;
  void onNodePower(const NodePowerEvent& event) override;
  void onDiagnostic(const DiagnosticEvent& event) override;
  void onCommandDone(uint32_t handle, Delivery result) override;
  void onGroupCommandDone(uint32_t handle, const GroupDelivery& result) override;

  void lookOn(uint8_t channel) override;
  void connect(uint8_t channel) override;
  void disconnect() override;

 private:
  /** @brief Reports changes to the measurements, and sets the timer again. */
  void afterEvent();

  /** @brief Gives the core a new status with a new number. */
  void nextStatus();

  /** @brief Plays the Wi-Fi hardware: ends a look, connects, or notices a loss. */
  void runRouter();

  /** @brief Gives the time of the board. @return Milliseconds. */
  uint64_t nowMs() const { return host_.clock().nowMs(); }

  NodeHost& host_;                  /**< The board. */
  CoreProgramConfig config_;        /**< How to start. */
  std::shared_ptr<CoreLog> log_;    /**< Gets what happens. */
  std::unique_ptr<ICrypto> crypto_; /**< The encryption. */
  internal::MeshCore core_;         /**< The code under test. */
  Error startError_;                /**< Result of begin(). */
  uint64_t statusId_;               /**< Number of the status that waits. */
  uint32_t statusesSeen_;           /**< MeshCore::statusCount() at the last event. */
  size_t statusBytes_;              /**< Size of the status. */
  bool running_;                    /**< false before and after the core runs. */
  uint8_t lookChannel_;             /**< Channel of the look, or 0. */
  bool lookFound_;                  /**< false if the router was away during the look. */
  bool connected_;                  /**< true while the router connection works. */
  uint8_t connectChannel_;          /**< Channel of the connection. */
  uint64_t connectedAtMs_;          /**< When it started. */
  uint64_t lookMs_;                 /**< End of the look, or kNever. */
  uint64_t connectMs_;              /**< Result of connect(), or kNever. */
  uint64_t lostMs_;                 /**< When a loss is noticed, or kNever. */
};

}  // namespace sim
}  // namespace nowtree
