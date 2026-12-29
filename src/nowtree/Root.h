/**
 * @file
 * @brief The class for the board that leads the network.
 *
 * It does not upload anything to the internet. Your program does that.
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
 * @brief The board that collects every status and sends the commands.
 *
 * Use one root in a network. It can connect to a router. Then the whole network
 * moves to the channel of the router. The library does not know MQTT, HTTP or a
 * database. Your program decides what to do with a status.
 *
 * Example:
 * @code
 * nowtree::Root root;
 *
 * void setup() {
 *   nowtree::RootConfig config;
 *   config.network.name = "home";
 *   config.network.password = MESH_PASSWORD;
 *   root.onStatus([](const nowtree::StatusEvent& event) { save(event); });
 *   root.begin(config);
 * }
 * @endcode
 */
class Root {
 public:
  /// Makes a root that is not running. It takes almost no memory until begin().
  Root();

  /// Calls end().
  ~Root();

  // A running object cannot be copied or moved, because the radio points to it.
  Root(const Root&) = delete;
  Root& operator=(const Root&) = delete;
  Root(Root&&) = delete;
  Root& operator=(Root&&) = delete;

  /**
   * @brief Starts the root.
   *
   * It checks the settings, takes all memory and starts the radio. The network is
   * ready later. Look at state() to see when. The root also connects to the router.
   *
   * The call takes longer the first time, because the key is made from the password.
   * After that, the saved key is used.
   *
   * @param config  The settings. The library makes its own copy.
   * @return Error::Ok              The root is running.
   * @return Error::InvalidConfig   A setting is wrong. The logger gets the details, and so does
   *         RootConfig::validate().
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
  Error begin(const RootConfig& config);

  /**
   * @brief Stops the root and frees all memory that begin() took.
   *
   * A receive() that waits returns false. A command without a result ends with Delivery::Cancelled.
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
   * @brief Sends a command to one node.
   *
   * The function does not wait. If the node does not confirm, the root sends the
   * command again, up to DeliveryConfig::commandRetries times. The node still gets
   * it only once.
   *
   * At most 16 commands can wait for their result, together with those to groups.
   *
   * @param id  The node.
   * @param data  Command bytes. You can free them after this call.
   * @param size  Number of bytes, from 1 to kMaxCommandBytes.
   * @param onDone  Gets the result, in the task of your on...() functions. Can be null. It is
   *                not called if this function returns an error.
   * @return Error::Ok               The command waits to be sent. onDone will get the result.
   * @return Error::InvalidArgument  data is null or size is 0.
   * @return Error::PayloadTooLarge  The size is above kMaxCommandBytes.
   * @return Error::UnknownNode      The root does not know this node.
   * @return Error::QueueFull        Too many commands are waiting. Try again later.
   * @return Error::NotRunning       begin() was not called, or another root leads the network.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  Error send(const MacAddress& id, const void* data, size_t size, DeliveryHandler onDone = nullptr);

  /**
   * @brief Sends a command to all nodes in one or more groups.
   *
   * A node that is in several of the groups gets the command only once. The nodes
   * confirm with their next status, so the result can take a whole round.
   *
   * Commands to groups run one after the other. If you send them faster than the nodes
   * report, they fill the 16 places, and then send() returns Error::QueueFull too.
   *
   * @param groups  The groups, for example group(2) | group(7).
   * @param data  Command bytes. You can free them after this call.
   * @param size  Number of bytes, from 1 to kMaxCommandBytes.
   * @param onDone  Gets the result, in the task of your on...() functions. Can be null. It is
   *                not called if this function returns an error.
   * @return Error::Ok               The command waits to be sent. onDone will get the result.
   * @return Error::InvalidArgument  groups is kNoGroups, data is null, or size is 0.
   * @return Error::PayloadTooLarge  The size is above kMaxCommandBytes.
   * @return Error::QueueFull        Too many commands are waiting. Try again later.
   * @return Error::NotRunning       begin() was not called, or another root leads the network.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  Error sendToGroups(GroupMask groups, const void* data, size_t size,
                     GroupDeliveryHandler onDone = nullptr);

  /**
   * @brief Waits for the next status and copies it.
   *
   * The calling task sleeps until a status arrives, so it uses no processor time.
   * Use this or onStatus(), and not both. With onStatus() the queue is not used.
   *
   * @param[out] event  Gets the status. It is yours, and it stays valid. If the result is false,
   *                it did not change.
   * @param timeoutMs  How long to wait, in milliseconds. 0 returns at once, and kWaitForever
   *                waits without a limit.
   * @return true if there is a new status. false if the time is over, the library is not
   *         running, end() was called, or onStatus() is set.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  bool receive(StatusEvent& event, uint32_t timeoutMs);

  /**
   * @brief Sets a function that gets each status, instead of receive().
   *
   * This is the simple way. If your code is slow, receive() in your own task is better.
   *
   * Call it before begin(). The function runs in a task of its own, so slow code
   * does not stop the network. The next event waits until it returns. The status is
   * valid only until your function returns.
   *
   * @param handler  Your function, or null to remove it.
   * @return Error::Ok              The function is set.
   * @return Error::AlreadyRunning  begin() was called before. Nothing changed.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  Error onStatus(StatusHandler handler);

  /**
   * @brief Sets a function that hears when a node comes online or goes offline.
   *
   * A node is offline when the root did not hear it for TreeConfig::missedRounds rounds.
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
  Error onNodeState(NodeStateHandler handler);

  /**
   * @brief Sets a function that hears when a node changes its power source.
   *
   * See Node::setPowerSource().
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
  Error onNodePower(NodePowerHandler handler);

  /**
   * @brief Changes the time between two status reports of each node.
   *
   * The root tells it to all nodes with its next message.
   *
   * @param interval  The new time. Half the time means twice the radio time.
   * @return Error::Ok               The time was changed.
   * @return Error::InvalidArgument  The value is not in Round.
   * @return Error::NotRunning       begin() was not called.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  Error setRoundInterval(Round interval);

  /**
   * @brief Deletes what the root knows about a node.
   *
   * Use it when a board was removed. A board whose saved data was erased does not
   * need it: its neighbors tell it the last message number, and it joins again.
   *
   * After the call, someone who recorded old messages of this node could send them
   * again. If you think that this can happen, change the network password instead.
   *
   * @param id  The node.
   * @return Error::Ok             The node was deleted. It can join again.
   * @return Error::UnknownNode    The root does not know this node.
   * @return Error::StorageFailed  The change could not be saved.
   * @return Error::NotRunning     begin() was not called.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  Error forgetNode(const MacAddress& id);

  /**
   * @brief Copies what the root knows about each node.
   *
   * The order has no meaning and can change between calls.
   *
   * @param[out] nodes  Gets the nodes. Can be null if capacity is 0.
   * @param capacity  Number of nodes that fit.
   * @return Number of nodes that the root knows. It can be more than capacity. Then only
   *         capacity nodes were copied.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  size_t topology(TopologyEntry* nodes, size_t capacity) const;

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
   * @brief Changes the logger while the root runs.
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
   * @brief Tells what the root is doing now.
   *
   * @return The state. It is RootState::Stopped before begin() and after end().
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  RootState state() const;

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
   * @brief Gives the parent of this board.
   *
   * A root has a parent only in RootState::Replaced, when another root leads.
   *
   * @return The parent, or zero if there is none.
   *
   * @note Safe to call from any task. Do not call it from an interrupt.
   */
  MacAddress parent() const;

  /**
   * @brief Gives the number of hops to the root that leads the network.
   *
   * @return 0 if this board leads the network or is not running. More than 0 only in
   *         RootState::Replaced.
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
