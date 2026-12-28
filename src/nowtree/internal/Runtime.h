/**
 * @file Runtime.h
 * @brief Runs the core in a task of its own, and connects it to the program.
 *
 * Node and Root are thin covers around this class. It knows tasks and queues,
 * but no hardware: that is behind Os.h and Platform.h. So the same code runs in
 * the tests on a computer.
 *
 * There are two tasks:
 * - The network task owns the core. It sleeps until there is an event or until
 *   the next deadline of the core. Nothing else calls the core or the radio.
 * - The user task calls the functions of the user. A slow function only delays
 *   the next one, and not the network.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "../Config.h"
#include "../Error.h"
#include "../Interfaces.h"
#include "../Types.h"
#include "CommandBook.h"
#include "CoreTypes.h"
#include "FrameRing.h"
#include "Inbox.h"
#include "MeshCore.h"
#include "Os.h"
#include "Platform.h"

namespace nowtree {
namespace internal {

/**
 * @brief The functions that the user has set.
 */
struct Handlers {
  StatusHandler status;          ///< See Root::onStatus().
  CommandHandler command;        ///< See Node::onCommand().
  NodeStateHandler nodeState;    ///< See Root::onNodeState().
  NodePowerHandler nodePower;    ///< See Root::onNodePower().
  DiagnosticHandler diagnostic;  ///< See onDiagnostic().
};

/**
 * @brief What the program can read at any time. The network task renews it.
 */
struct Snapshot {
  NodeState nodeState = NodeState::Stopped;                  ///< State of a node.
  RootState rootState = RootState::Stopped;                  ///< State of a root.
  MacAddress address = {};                                   ///< This board, or zero.
  MacAddress parent = {};                                    ///< The parent, or zero.
  uint8_t distance = 0;                                      ///< Hops to the root.
  uint8_t channel = 0;                                       ///< Channel of the network.
  DisconnectReason lastDisconnect = DisconnectReason::None;  ///< See lastDisconnect().
  Stats stats;                                               ///< Without droppedEvents.
};

/**
 * @brief One running node or root, with its tasks and queues.
 *
 * All public functions may be called from any task.
 */
class Runtime : private IRadioListener, private ICoreEvents, private IPlatformHost {
 public:
  /// Creates an object that is not running.
  Runtime();
  ~Runtime() override { end(); }
  Runtime(const Runtime&) = delete;             ///< Not allowed: tasks point to it.
  Runtime& operator=(const Runtime&) = delete;  ///< Not allowed: tasks point to it.
  Runtime(Runtime&&) = delete;                  ///< Not allowed: tasks point to it.
  Runtime& operator=(Runtime&&) = delete;       ///< Not allowed: tasks point to it.

  /**
   * @brief Starts as a node.
   * @param config  The settings.
   * @return See Node::begin().
   */
  Error begin(const NodeConfig& config);

  /**
   * @brief Starts as a root.
   * @param config  The settings.
   * @return See Root::begin().
   */
  Error begin(const RootConfig& config);

  /// Stops both tasks and frees the memory. See Node::end().
  void end();

  /**
   * @brief Sets one function of the user.
   * @tparam Handler  Type of the function.
   * @param place    Which one.
   * @param handler  The function, or null.
   * @return Error::Ok, or Error::AlreadyRunning. Then nothing changed.
   */
  template <typename Handler>
  Error setHandler(Handler Handlers::*place, Handler& handler) {
    const Lock lock(mutex_);
    if (life_ != Life::Stopped) {
      return Error::AlreadyRunning;
    }
    (handlers_.*place).swap(handler);
    return Error::Ok;
  }

  /**
   * @brief Changes the logger.
   * @param logger  The new one, or null.
   * @return Error::Ok or Error::NotRunning.
   */
  Error setLogger(ILogger* logger);

  /**
   * @brief See Node::setStatus().
   * @param data  The bytes.
   * @param size  Number of bytes.
   * @return See Node::setStatus().
   */
  Error setStatus(const void* data, size_t size);

  /**
   * @brief See Node::setGroups().
   * @param groups  All groups from now on.
   * @return See Node::setGroups().
   */
  Error setGroups(GroupMask groups);

  /**
   * @brief See Node::setPowerSource().
   * @param source  The power source.
   * @return See Node::setPowerSource().
   */
  Error setPowerSource(PowerSource source);

  /**
   * @brief See Root::setRoundInterval().
   * @param round  The new round.
   * @return See Root::setRoundInterval().
   */
  Error setRound(Round round);

  /**
   * @brief See Root::forgetNode().
   * @param id  The node.
   * @return See Root::forgetNode().
   */
  Error forgetNode(const MacAddress& id);

  /**
   * @brief See Root::send().
   * @param id      The node.
   * @param data    The bytes.
   * @param size    Number of bytes.
   * @param onDone  Gets the result. Can be empty.
   * @return See Root::send().
   */
  Error send(const MacAddress& id, const void* data, size_t size, DeliveryHandler& onDone);

  /**
   * @brief See Root::sendToGroups().
   * @param groups  The groups.
   * @param data    The bytes.
   * @param size    Number of bytes.
   * @param onDone  Gets the result. Can be empty.
   * @return See Root::sendToGroups().
   */
  Error sendToGroups(GroupMask groups, const void* data, size_t size, GroupDeliveryHandler& onDone);

  /**
   * @brief See Root::topology().
   * @param[out] nodes  Gets the nodes.
   * @param capacity    Number of nodes that fit.
   * @return See Root::topology().
   */
  size_t topology(TopologyEntry* nodes, size_t capacity);

  /**
   * @brief See Root::receive().
   * @param[out] event  Gets the status.
   * @param timeoutMs   Longest wait.
   * @return See Root::receive().
   */
  bool receive(StatusEvent& event, uint32_t timeoutMs);

  /**
   * @brief See Node::receive().
   * @param[out] command  Gets the command.
   * @param timeoutMs     Longest wait.
   * @return See Node::receive().
   */
  bool receive(Command& command, uint32_t timeoutMs);

  /**
   * @brief Gives the present state.
   * @return A copy, with the lost events in its counters.
   */
  Snapshot snapshot();

  /**
   * @brief See Node::history().
   * @param[out] events  Gets the events.
   * @param capacity     Number of events that fit.
   * @return See Node::history().
   */
  size_t history(DiagnosticEvent* events, size_t capacity);

 private:
  /**
   * @brief Where the object is between begin() and end().
   */
  enum class Life : uint8_t {
    Stopped,   ///< Nothing exists.
    Starting,  ///< begin() works.
    Running,   ///< Both tasks run.
    Stopping,  ///< end() works.
  };

  /**
   * @brief A call of the program that the network task must do.
   */
  struct Request {
    /**
     * @brief Which function was called.
     */
    enum class Kind : uint8_t {
      SetStatus,       ///< setStatus()
      SetGroups,       ///< setGroups()
      SetPowerSource,  ///< setPowerSource()
      SetRound,        ///< setRound()
      ForgetNode,      ///< forgetNode()
      Send,            ///< send()
      SendToGroups,    ///< sendToGroups()
      Topology,        ///< topology()
    };
    Kind kind;                          ///< Which function was called.
    const void* data;                   ///< Bytes of a status or command.
    size_t size;                        ///< Number of bytes.
    GroupMask groups;                   ///< New or target groups.
    PowerSource source;                 ///< New power source.
    Round round;                        ///< New round.
    MacAddress id;                      ///< Target node.
    DeliveryHandler* onDone;            ///< Of send().
    GroupDeliveryHandler* onGroupDone;  ///< Of sendToGroups().
    TopologyEntry* nodes;               ///< Of topology().
    size_t count;                       ///< Room in nodes. Then the result of topology().
    Error error;                        ///< The result.
  };

  /**
   * @brief A command that has no result yet, or whose result waits for the user.
   */
  struct Ticket {
    /**
     * @brief How far the command is.
     */
    enum class Step : uint8_t {
      Free,      ///< Not used.
      Starting,  ///< The core gets the command now. The handle is not known yet.
      Waiting,   ///< Sent. The core will tell the result.
      Done,      ///< The user task must tell the result to the user.
    };
    Step step = Step::Free;            ///< How far the command is.
    uint32_t handle = 0;               ///< Number that the core gave.
    uint32_t order = 0;                ///< The lowest order is told first.
    GroupDelivery result;              ///< Set when the step is Done.
    DeliveryHandler onDone;            ///< Function for a command to one node.
    GroupDeliveryHandler onGroupDone;  ///< Function for a command to groups.
  };

  // ---- Start and stop ----

  /**
   * @brief Checks and claims the start, and runs start().
   * @param check     Result of validate().
   * @param config    The settings that nodes and roots share.
   * @param wifi      The router, or null.
   * @param settings  The settings of the core. Only the special ones are filled.
   * @param places    Length of the queue for the program.
   * @return See Node::begin().
   */
  Error begin(const ConfigCheck& check, const CommonConfig& config, const WifiConfig* wifi,
              CoreSettings& settings, size_t places);

  /**
   * @brief Takes the memory and starts both tasks.
   * @param config  The settings that nodes and roots share.
   * @param wifi    The router, or null.
   * @param places  Length of the queue for the program.
   * @return See Node::begin(). After an error, call release().
   */
  Error start(const CommonConfig& config, const WifiConfig* wifi, size_t places);

  /// Waits for both tasks and frees everything.
  void release();

  /**
   * @brief Asks one task to stop.
   * @param flag    The flag that the task reads.
   * @param signal  The signal that the task waits for.
   */
  void stopTask(bool& flag, Signal& signal);

  // ---- Network task ----

  /**
   * @brief First function of the network task.
   * @param self  The Runtime.
   */
  static void networkTask(void* self);

  /// Starts the core, and then handles events until stopNetwork_ is set.
  void runNetwork();

  /**
   * @brief Handles everything that is waiting, except further frames.
   * @return Longest sleep in milliseconds before the next call. 0 if more frames wait.
   */
  uint32_t handleEvents();

  /**
   * @brief Does a call of the program.
   * @param[in,out] request  The call. Its result is filled.
   */
  void handle(Request& request);

  /**
   * @brief Gives a command to the core, and remembers who waits for its result.
   * @param[in,out] request  The call.
   */
  void handleSend(Request& request);

  /// Copies the state of the core for the program.
  void renewSnapshot();

  /**
   * @brief Saves the result of a command for the user task.
   * @param handle  Number of the command.
   * @param result  The result.
   */
  void finishTicket(uint32_t handle, const GroupDelivery& result);

  // ---- User task ----

  /**
   * @brief First function of the user task.
   * @param self  The Runtime.
   */
  static void userTask(void* self);

  /// Calls the functions of the user until stopUser_ is set.
  void runUser();

  /**
   * @brief Tells the next command result to the user.
   * @return false if there is none.
   */
  bool tellResult();

  /**
   * @brief Tells the next small event to the user or to the logger.
   * @return false if there is none.
   */
  bool tellNotice();

  /**
   * @brief Gives the next status or command to the function of the user.
   * @return false if there is none, or if the user calls receive().
   */
  bool tellItem();

  /**
   * @brief Writes a change in the network to the logger.
   * @param event  The change.
   */
  void logDiagnostic(const DiagnosticEvent& event);

  // ---- Calls of the program ----

  /**
   * @brief Gives a call to the network task and waits until it is done.
   * @param[in,out] request  The call. Its error is filled.
   */
  void call(Request& request);

  /**
   * @brief Both kinds of receive().
   * @tparam Item  StatusEvent or Command.
   * @param[out] item  Gets the item.
   * @param timeoutMs  Longest wait.
   * @return true if there was an item.
   */
  template <typename Item>
  bool receiveItem(Item& item, uint32_t timeoutMs);

  /**
   * @brief Sends a text to the logger, if there is one.
   * @param level  How important it is.
   * @param text   The text.
   */
  void log(LogLevel level, const char* text);

  /**
   * @brief Puts a small event in the queue of the user task.
   * @param notice  The event.
   */
  void addNotice(const Notice& notice);

  // ---- Events of the radio, the platform and the core ----

  void onFrame(const RadioFrame& frame) override;
  void onSendDone(bool delivered) override;
  void wake() override { wakeNetwork_.give(); }
  void note(LogLevel level, const char* text) override;
  void onStatus(const MacAddress& from, const uint8_t* data, size_t size) override;
  bool onCommand(GroupMask groups, const uint8_t* data, size_t size) override;
  void onNodeState(const NodeEvent& event) override;
  void onNodePower(const NodePowerEvent& event) override;
  void onDiagnostic(const DiagnosticEvent& event) override;
  void onCommandDone(uint32_t handle, Delivery result) override;
  void onGroupCommandDone(uint32_t handle, const GroupDelivery& result) override;

  // ---- Locks. Take them in this order: lifeMutex_ or callMutex_, then mutex_. ----

  Mutex lifeMutex_;       ///< Held during the whole begin() and end().
  Mutex callMutex_;       ///< Held during one call of the program, so there is one request.
  Mutex mutex_;           ///< Protects the shared data below. Held only for a moment.
  Mutex logMutex_;        ///< Protects logger_. Held while the logger works.
  Signal wakeNetwork_;    ///< The network task has something to do.
  Signal wakeUser_;       ///< The user task has something to do.
  Signal started_;        ///< The core started or failed.
  Signal answered_;       ///< The request is done.
  Signal itemReady_;      ///< receive() has something to do.
  Signal receiversGone_;  ///< The last receive() returned.

  // ---- Shared data. Protected by mutex_. ----

  Life life_;                                  ///< Where the object is.
  bool stopNetwork_;                           ///< The network task must end.
  bool stopUser_;                              ///< The user task must end.
  bool sendDone_;                              ///< The radio finished a send.
  bool delivered_;                             ///< Its result.
  Request* request_;                           ///< The call that waits, or null.
  FrameRing frames_;                           ///< Frames that arrived.
  Inbox inbox_;                                ///< Statuses or commands for the program.
  NoticeQueue notices_;                        ///< Small events for the program.
  Ticket tickets_[CommandBook::kMaxCommands];  ///< Commands without a result.
  uint32_t nextOrder_;                         ///< Order of the next result.
  size_t receivers_;                           ///< Calls of receive() that run now.
  uint32_t dropped_;                           ///< Events that the program lost.
  Snapshot snapshot_;                          ///< The present state.
  DiagnosticEvent history_[kHistorySize];      ///< The last events. It stays after end().
  size_t nextHistory_;                         ///< Place of the next event.
  size_t historyCount_;                        ///< Number of events.
  ILogger* logger_;                            ///< The logger, or null. Protected by logMutex_.

  // ---- Changed only while no task runs. ----

  Handlers handlers_;         ///< Functions of the user.
  CoreSettings settings_;     ///< Settings of the core.
  Error startError_;          ///< Result of the start of the core.
  size_t maxFrameBytes_;      ///< Size of frame_.
  uint8_t* frame_;            ///< The frame that the core gets now.
  StatusEvent* statusEvent_;  ///< The status that the user gets now, or null.
  CoreParts parts_;           ///< Radio, storage and so on.
  IPlatform* platform_;       ///< Holds the ready parts, or null.
  MeshCore* core_;            ///< The network logic, or null.
  Task network_;              ///< Runs the core.
  Task user_;                 ///< Runs the functions of the user.
};

}  // namespace internal
}  // namespace nowtree
