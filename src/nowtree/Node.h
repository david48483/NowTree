/**
 * @file
 * @brief The class for a normal board in the network.
 *
 * What only a root can do, like sending to groups, is not here. See Root.h.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

#include "Config.h"
#include "Error.h"
#include "Interfaces.h"
#include "Types.h"

namespace nowtree {

/**
 * @brief A board that reports a status, gets commands and passes on messages.
 *
 * It finds the network by itself, and finds it again after a problem. There is no
 * loop function to call. One program can run one Node or one Root, not both.
 *
 * Example:
 * @code
 * nowtree::Node node;
 *
 * void setup() {
 *   nowtree::NodeConfig config;
 *   config.network.name = "home";
 *   config.network.password = MESH_PASSWORD;
 *   node.onCommand([](const nowtree::Command& command) { handle(command); });
 *   node.begin(config);
 *   node.setStatus(&status, sizeof(status));  // Sent by itself in every round.
 * }
 * @endcode
 */
class Node {
 public:
  /// Makes a node that is not running. It takes almost no memory until begin().
  Node();

  /// Calls end().
  ~Node();

  // A running object cannot be copied or moved, because the radio points to it.
  Node(const Node&) = delete;
  Node& operator=(const Node&) = delete;
  Node(Node&&) = delete;
  Node& operator=(Node&&) = delete;

  /**
   * @brief Starts the node.
   *
   * It checks the settings, takes all memory and starts the radio. The network is
   * ready later. Look at state() to see when.
   *
   * The call takes longer the first time, because the key is made from the password.
   * After that, the saved key is used.
   *
   * @param config  The settings. The library makes its own copy.
   * @return Error::Ok              The node is running.
   * @return Error::InvalidConfig   A setting is wrong. The logger gets the details, and so does
   *         NodeConfig::validate().
   * @return Error::AlreadyRunning  begin() was called before.
   * @return Error::NoMemory        There is not enough free memory for these settings.
   * @return Error::RadioFailed     The radio did not start.
   * @return Error::StorageFailed   The key or the counter could not be read or saved.
   * @return Error::CryptoFailed    The key could not be made.
   * @return Error::NotSupported    The board cannot use one of the settings, for example V2.
   *
   * @note After an error nothing is running, and you can call it again.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  Error begin(const NodeConfig& config);

  /**
   * @brief Stops the node and frees all memory that begin() took.
   *
   * A receive() that waits returns false. Commands that were not read are deleted.
   * The call waits until your own functions return. After it, you can call begin()
   * again. If nothing is running, it does nothing.
   *
   * @note Do not call it from inside one of your on...() functions. It would wait
   *       for itself.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  void end();

  /**
   * @brief Sets the status that this node reports to the root.
   *
   * The library keeps a copy and sends it once per round. A new call replaces the old
   * status, even if it was not sent yet.
   *
   * Without a root the last status waits, and it is sent when a root is found.
   *
   * @param data  Status bytes. You can free them after this call.
   * @param size  Number of bytes. 1 to kMaxStatusBytesV1 with V1, and 1 to kMaxStatusBytesV2
   *                with V2. A larger status uses more radio time.
   * @return Error::Ok               The status was saved.
   * @return Error::InvalidArgument  data is null or size is 0.
   * @return Error::PayloadTooLarge  The size is above the limit, or a V1 board on the way to the
   * root cannot pass it on. For the second case, onDiagnostic() tells which one.
   * @return Error::NotRunning       begin() was not called.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  Error setStatus(const void* data, size_t size);

  /**
   * @brief Changes the groups of this node.
   *
   * The node tells the root soon after.
   *
   * @param groups  All groups of this node from now on, or kNoGroups.
   * @return Error::Ok          The groups were changed.
   * @return Error::NotRunning  begin() was not called. Use NodeConfig::groups before it.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  Error setGroups(GroupMask groups);

  /**
   * @brief Waits for the next command and copies it.
   *
   * The calling task sleeps until a command arrives, so it uses no processor time.
   * Use this or onCommand(), and not both. With onCommand() the queue is not used.
   *
   * @param[out] command  Gets the command. It is yours, and it stays valid. If the result is false,
   * it did not change.
   * @param timeoutMs  How long to wait, in milliseconds. 0 returns at once, and kWaitForever
   *                waits without a limit.
   * @return true if there is a new command. false if the time is over, the library is not
   *         running, end() was called, or onCommand() is set.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  bool receive(Command& command, uint32_t timeoutMs);

  /**
   * @brief Sets a function that gets each command, instead of receive().
   *
   * The library confirms a command when it is in line for your function, and not when
   * your function is done.
   *
   * Call it before begin(). The function runs in a task of its own, so slow code
   * does not stop the network. The next event waits until it returns. The command
   * is valid only until your function returns.
   *
   * @param handler  Your function, or null to remove it.
   * @return Error::Ok              The function is set.
   * @return Error::AlreadyRunning  begin() was called before. Nothing changed.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  Error onCommand(CommandHandler handler);

  /**
   * @brief Sets a function that gets each change in the network, with its reason.
   *
   * Use it to understand why a board moved to another channel or parent.
   *
   * Call it before begin(). The function runs in a task of its own, so slow code
   * does not stop the network. The next event waits until it returns. The event is
   * valid only until your function returns.
   *
   * @param handler  Your function, or null to remove it.
   * @return Error::Ok              The function is set.
   * @return Error::AlreadyRunning  begin() was called before. Nothing changed.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  Error onDiagnostic(DiagnosticHandler handler);

  /**
   * @brief Changes the logger while the node runs.
   *
   * When this function returns, the library does not use the old logger any more.
   * Before begin(), use CommonConfig::logger instead.
   *
   * @param logger  The new logger, or null for no log. It must stay alive until end()
   *                returns.
   * @return Error::Ok          The library uses the new logger.
   * @return Error::NotRunning  begin() was not called.
   *
   * @note Do not call it from inside ILogger::log().
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  Error setLogger(ILogger* logger);

  /**
   * @brief Tells the network where this board gets its power.
   *
   * The library does not measure this by itself. Call it when the power goes out and
   * when it is back. The network is told soon after, without waiting for the next
   * round. Other nodes prefer a parent with wall power.
   *
   * begin() starts with PowerSource::Mains.
   *
   * @param source  The power source from now on.
   * @return Error::Ok               The change was saved and will be sent.
   * @return Error::NotRunning       begin() was not called.
   * @return Error::InvalidArgument  The value is not in PowerSource.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  Error setPowerSource(PowerSource source);

  /**
   * @brief Tells what the node is doing now.
   *
   * @return The state. It is NodeState::Stopped before begin() and after end().
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  NodeState state() const;

  /**
   * @brief Gives the address of this board.
   *
   * Other boards see this address as the sender, and use it to send to this board.
   *
   * @return The address, or zero if the library is not running.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  MacAddress address() const;

  /**
   * @brief Gives the parent of this node.
   *
   * @return The parent, or zero if there is none.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  MacAddress parent() const;

  /**
   * @brief Gives the number of hops to the root, or to the temporary leader.
   *
   * @return Number of hops. It is 0 if this node is the leader or is not in a tree.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  uint8_t distance() const;

  /**
   * @brief Gives the channel of the radio.
   *
   * @return The channel, from 1 to 13, or 0 if the library is not running. During a scan
   *         it is the channel of the network, and not the one that is scanned.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  uint8_t channel() const;

  /**
   * @brief Gives the counters since begin().
   *
   * @return A copy of the counters. After end(), the last values stay.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  Stats stats() const;

  /**
   * @brief Copies the last diagnostic events, the oldest first.
   *
   * The library keeps the last kHistorySize events in memory. They are gone after a
   * restart of the board, but not after end().
   *
   * @param[out] events  Gets the events. Can be null if capacity is 0.
   * @param capacity  Number of events that fit. If there are more, the newest ones are copied.
   * @return Number of events that were copied.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  size_t history(DiagnosticEvent* events, size_t capacity) const;

  /**
   * @brief Tells why this board was last without a connection.
   *
   * The answer stays after the board is connected again.
   *
   * @return The reason, or DisconnectReason::None if there was no problem since begin().
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  DisconnectReason lastDisconnect() const;

 private:
  /// Hides the implementation, so that this file needs no hardware headers.
  class Impl;

  /// The implementation. It exists as long as this object.
  std::unique_ptr<Impl> impl_;
};

}  // namespace nowtree
