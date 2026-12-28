/**
 * @file MeshCore.h
 * @brief The whole network logic of one board, without hardware.
 *
 * It connects the parts of the core: Tree chooses the parent, NodeRegistry and
 * CommandBook do the work of a root, ChannelScan collects the results of a scan.
 *
 * It has no thread and no timer. The platform calls it for each event, always
 * from the same task, and wakes it at nextWakeMs().
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "../Error.h"
#include "Branches.h"
#include "ChannelScan.h"
#include "Codec.h"
#include "CommandBook.h"
#include "CoreTypes.h"
#include "Diagnostics.h"
#include "FrameRing.h"
#include "FrameSecurity.h"
#include "MessageCounter.h"
#include "Messages.h"
#include "NeighborTable.h"
#include "NodeRegistry.h"
#include "ReplayGuard.h"
#include "Tree.h"

namespace nowtree {
namespace internal {

/**
 * @brief One board of the network, as a node or as a root.
 *
 * Every function that starts with "handle" or "router" is an event. After each
 * event, ask nextWakeMs() again.
 *
 * The code is in several files: MeshCore.cpp (start and settings),
 * MeshCoreReceive.cpp, MeshCoreSend.cpp, MeshCoreChannel.cpp and
 * MeshCoreRoot.cpp.
 */
// The fields are in the order of their topics. A better order for the memory
// would save only 80 bytes.
// NOLINTNEXTLINE(clang-analyzer-optin.performance.Padding)
class MeshCore {
 public:
  /**
   * @brief Connects the core to its parts. It takes no memory before begin().
   * @param parts   Radio, storage and so on. They must live longer.
   * @param events  Gets everything that happens. It must live longer.
   * @param router  The Wi-Fi connection of a root, or null.
   */
  MeshCore(const CoreParts& parts, ICoreEvents& events, IRouterLink* router);
  ~MeshCore() { end(); }
  MeshCore(const MeshCore&) = delete;             ///< Not allowed: it owns memory.
  MeshCore& operator=(const MeshCore&) = delete;  ///< Not allowed: it owns memory.
  MeshCore(MeshCore&&) = delete;                  ///< Not allowed: it owns memory.
  MeshCore& operator=(MeshCore&&) = delete;       ///< Not allowed: it owns memory.

  /**
   * @brief Takes all memory, makes the key and starts the radio.
   * @param settings  Checked settings.
   * @param listener  Gets the events of the radio. It passes them to handleFrame()
   *                  and handleSendDone().
   * @return Error::Ok              The core is running.
   * @return Error::AlreadyRunning  begin() was called before.
   * @return Error::NoMemory        There is not enough free memory.
   * @return Error::StorageFailed   The counter or the indexes could not be saved.
   * @return Error::CryptoFailed    The key could not be made.
   * @return Error::NotSupported    The radio cannot use these settings.
   * @return Error::RadioFailed     The radio did not start.
   */
  Error begin(const CoreSettings& settings, IRadioListener& listener);

  /// Stops the radio, cancels all commands and frees the memory.
  void end();

  /**
   * @brief Handles a frame from the radio.
   * @param frame  The frame. It is used only during the call.
   */
  void handleFrame(const RadioFrame& frame);

  /**
   * @brief Handles the end of the last send.
   * @param delivered  See IRadioListener::onSendDone().
   */
  void handleSendDone(bool delivered);

  /// Handles the time of nextWakeMs(). An early call does no harm.
  void handleTimer();

  /**
   * @brief Tells when to call handleTimer().
   * @return Time of the clock in milliseconds, or kNever.
   */
  uint64_t nextWakeMs() const;

  /**
   * @brief Handles the result of IRouterLink::lookOn().
   * @param found  True if the router is on this channel.
   */
  void routerLookDone(bool found);

  /**
   * @brief Handles the result of IRouterLink::connect().
   * @param connected  True if the root is connected now.
   */
  void routerConnectDone(bool connected);

  /// Handles the loss of a working connection to the router.
  void routerLost();

  /// Notes that messages of another network are in the air. Used for lastDisconnect().
  void noteOtherNetwork() { heardOtherNetwork_ = true; }

  /**
   * @brief Sets the status of this node. See Node::setStatus().
   * @param data  The bytes. They are copied.
   * @param size  Number of bytes.
   * @return See Node::setStatus().
   */
  Error setStatus(const void* data, size_t size);

  /**
   * @brief Changes the groups of this node.
   * @param groups  All groups from now on.
   * @return Error::Ok or Error::NotRunning.
   */
  Error setGroups(GroupMask groups);

  /**
   * @brief Changes the power source of this board.
   * @param source  The power source from now on.
   * @return Error::Ok, Error::NotRunning or Error::InvalidArgument.
   */
  Error setPowerSource(PowerSource source);

  /**
   * @brief Changes the round of the whole network. Only for a root.
   * @param round  The new round.
   * @return Error::Ok, Error::NotRunning or Error::InvalidArgument.
   */
  Error setRound(Round round);

  /**
   * @brief Sends a command to one node. See Root::send().
   * @param id    The node.
   * @param data  The bytes. They are copied.
   * @param size  Number of bytes.
   * @param[out] handle  Gets the number for ICoreEvents::onCommandDone().
   * @return See Root::send().
   */
  Error sendCommand(const MacAddress& id, const void* data, size_t size, uint32_t& handle);

  /**
   * @brief Sends a command to groups. See Root::sendToGroups().
   * @param groups  The groups.
   * @param data    The bytes. They are copied.
   * @param size    Number of bytes.
   * @param[out] handle  Gets the number for ICoreEvents::onGroupCommandDone().
   * @return See Root::sendToGroups().
   */
  Error sendGroupCommand(GroupMask groups, const void* data, size_t size, uint32_t& handle);

  /**
   * @brief Deletes a node from the root. See Root::forgetNode().
   * @param id  The node.
   * @return See Root::forgetNode().
   */
  Error forgetNode(const MacAddress& id);

  /**
   * @brief Copies what the root knows about each node. See Root::topology().
   * @param[out] nodes  Gets the nodes. Can be null if capacity is 0.
   * @param capacity    Number of nodes that fit.
   * @return Number of nodes that the root knows.
   */
  size_t topology(TopologyEntry* nodes, size_t capacity) const;

  /**
   * @brief Tells what a node is doing.
   * @return The state.
   */
  NodeState nodeState() const;

  /**
   * @brief Tells what a root is doing.
   * @return The state.
   */
  RootState rootState() const;

  /**
   * @brief Gives the address of this board.
   * @return The address that the radio had at begin().
   */
  MacAddress address() const { return self_; }

  /**
   * @brief Gives the parent.
   * @return The parent, or zero.
   */
  MacAddress parent() const { return tree_.parent(); }

  /**
   * @brief Gives the root or leader of this tree.
   * @return Its address.
   */
  MacAddress rootId() const { return tree_.root().id; }

  /**
   * @brief Gives the hops to the root.
   * @return The hops, or 0 without a path.
   */
  uint8_t distance() const { return tree_.hasPath() ? tree_.distance() : static_cast<uint8_t>(0); }

  /**
   * @brief Gives the channel of the network, also during a scan.
   * @return The channel, or 0 if the core is not running.
   */
  uint8_t channel() const { return mode_ == Mode::Stopped ? static_cast<uint8_t>(0) : home_; }

  /**
   * @brief Gives the counters.
   * @return The counters since begin().
   */
  const Stats& stats() const { return stats_; }

  /**
   * @brief Tells if this board was set up for large messages.
   * @return true for ESP-NOW V2.
   */
  bool usesLargeMessages() const { return settings_.largeMessages; }

  /**
   * @brief Copies the last diagnostic events.
   * @param[out] events  Gets the events.
   * @param capacity     Number of events that fit.
   * @return Number of events that were copied.
   */
  size_t history(DiagnosticEvent* events, size_t capacity) const {
    return diagnostics_.history(events, capacity);
  }

  /**
   * @brief Tells why this board was last without a connection.
   * @return The reason.
   */
  DisconnectReason lastDisconnect() const { return lastDisconnect_; }

  /**
   * @brief Counts the STATUS messages that this node wrote.
   * @return The count since begin().
   */
  uint32_t statusCount() const { return statusCount_; }

 private:
  /**
   * @brief What the radio is used for.
   */
  enum class Mode : uint8_t {
    Stopped,     ///< begin() was not called.
    RouterBoot,  ///< A root looks for its router before it joins the network.
    Scanning,    ///< Visits channels and asks who is there.
    Telling,     ///< Tells other islands about a better root.
    Announcing,  ///< A new root visits all channels and calls the nodes.
    Active,      ///< Works on the channel of the network.
  };

  /**
   * @brief What the message in the air is.
   */
  enum class InFlight : uint8_t {
    Nothing,      ///< The radio is free.
    Other,        ///< The result does not matter.
    ToParent,     ///< The first message of the up queue.
    Down,         ///< The first message of the down queue.
    ParentProbe,  ///< A PROBE to the parent.
    Tell,         ///< A BETTER_ROOT to another island.
  };

  /**
   * @brief State of the connection to the router.
   */
  enum class RouterState : uint8_t {
    None,        ///< No router is set, or another root leads.
    Searching,   ///< Looks on one channel after the other.
    Confirming,  ///< Found it on another channel, and looks there a second time.
    Moving,      ///< The network moves to the channel of the router.
    Connecting,  ///< Waits for the connection.
    Connected,   ///< The connection works.
  };

  /**
   * @brief A PROBE that waits for its answer.
   */
  struct PendingReply {
    MacAddress to;    ///< Who asked, or zero for a free place.
    uint64_t dueMs;   ///< When to answer.
    uint64_t doneMs;  ///< When it was answered, or 0.
  };

  /**
   * @brief A LAST_NUMBER that waits, for a node that lost its counter.
   */
  struct PendingNumber {
    MacAddress to;    ///< The next board, or zero for a free place.
    MacAddress node;  ///< The node that lost its counter.
    uint32_t seen;    ///< Number of the message that showed it.
    uint64_t dueMs;   ///< When to send.
    uint64_t doneMs;  ///< When it was sent, or 0.
  };

  /**
   * @brief Counts old messages of one board.
   */
  struct OldSender {
    MacAddress id;  ///< The board, or zero.
    uint8_t count;  ///< Old messages in a row.
  };

  // ---- MeshCore.cpp ----

  /**
   * @brief Takes the memory of all parts.
   * @return Error::Ok, Error::NoMemory or Error::StorageFailed.
   */
  Error allocate();

  /**
   * @brief Makes the key and gives it to the encryption.
   * @return Error::Ok, Error::NoMemory or Error::CryptoFailed.
   */
  Error loadKey();

  /// Reads the last channel from the storage into home_.
  void loadChannel();

  /**
   * @brief Does everything that is due now.
   * @param now  The time.
   */
  void work(uint64_t now);

  /**
   * @brief Does the work that needs no radio: timeouts, new statuses, life signs.
   * @param now  The time.
   */
  void runTimers(uint64_t now);

  /**
   * @brief Reacts to a change in the tree.
   * @param change  What changed.
   * @param now     The time.
   */
  void applyChange(const TreeChange& change, uint64_t now);

  /**
   * @brief Starts the duties of a leader or root.
   * @param now  The time.
   */
  void startLeading(uint64_t now);

  /**
   * @brief Uses another round length.
   * @param roundMs  The length in milliseconds.
   * @param now      The time.
   */
  void useRound(uint32_t roundMs, uint64_t now);

  /**
   * @brief Moves a time forward, never back.
   * @param[in,out] timerMs  The time to change.
   * @param newMs            The new time, if it is earlier.
   */
  static void setEarlier(uint64_t& timerMs, uint64_t newMs);

  /**
   * @brief Gives a random time from now on.
   * @param now     The time.
   * @param spanMs  Longest wait.
   * @return A time from now to now + spanMs.
   */
  uint64_t soon(uint64_t now, uint32_t spanMs);

  /**
   * @brief Gives the time over which neighbors spread an answer to the same event.
   * @return A quarter of a round.
   */
  uint32_t spreadMs() const { return roundMs_ / 4; }

  /**
   * @brief Gives the time after which a silent node counts as gone.
   * @return Milliseconds. The extra half round covers a late message.
   */
  uint64_t silentAfterMs() const {
    const uint32_t longest = quickRounds_ > 0 && oldRoundMs_ > roundMs_ ? oldRoundMs_ : roundMs_;
    return static_cast<uint64_t>(settings_.tree.missedRounds) * longest + longest / 2;
  }

  /**
   * @brief Tells if messages above 250 bytes can reach the root from here.
   * @return true if this board and its whole path accept them.
   */
  bool pathIsLarge() const;

  /// Reports which board blocks large messages, but not again and again.
  void reportSmallPath();

  // ---- MeshCoreReceive.cpp ----

  /**
   * @brief Counts and reports a message that was not accepted.
   * @param from    The board that sent it.
   * @param reason  What was wrong.
   */
  void reject(const MacAddress& from, DiagnosticReason reason);

  /**
   * @brief Checks the number of a message.
   * @param info  Facts about the message.
   * @param from  The board that sent it.
   * @return true if the message is new.
   */
  bool isFresh(const FrameInfo& info, const MacAddress& from);

  /**
   * @brief Finds out if the writer of a message lost its counter, and plans to tell it.
   * @param info   Facts about the message. Its signature is correct.
   * @param frame  The frame.
   * @param now    The time.
   */
  void checkLostCounter(const FrameInfo& info, const RadioFrame& frame, uint64_t now);

  /**
   * @brief Plans a LAST_NUMBER, if none was sent just now.
   * @param to     The next board on the way to the node, or the node itself.
   * @param node   The node that lost its counter.
   * @param seen   Number of the message that showed it.
   * @param dueMs  When to send.
   * @param now    The time.
   */
  void planLastNumber(const MacAddress& to, const MacAddress& node, uint32_t seen, uint64_t dueMs,
                      uint64_t now);

  /**
   * @brief Handles a LAST_NUMBER: skips our old numbers, or tells the node.
   * @param frame  The frame.
   * @param plain  Its readable bytes.
   * @param now    The time.
   */
  void onLastNumber(const RadioFrame& frame, const uint8_t* plain, uint64_t now);

  /**
   * @brief Handles a BEACON or PROBE_REPLY.
   * @param frame  The frame.
   * @param plain  Its readable bytes.
   * @param now    The time.
   */
  void onBeacon(const RadioFrame& frame, const uint8_t* plain, uint64_t now);

  /**
   * @brief Handles a beacon of a root that only visits this channel.
   * @param neighbor  The root.
   * @param channel   The channel where it will stay.
   * @param now       The time.
   */
  void onVisitor(const Neighbor& neighbor, uint8_t channel, uint64_t now);

  /**
   * @brief Uses the parts of a beacon that only matter if the parent sent it.
   * @param beacon  Its content.
   * @param now     The time.
   */
  void onParentBeacon(const BeaconMessage& beacon, uint64_t now);

  /**
   * @brief Handles a PROBE.
   * @param frame  The frame.
   * @param now    The time.
   */
  void onProbe(const RadioFrame& frame, uint64_t now);

  /**
   * @brief Handles a CHANNEL_MOVE.
   * @param frame  The frame.
   * @param plain  Its readable bytes.
   * @param now    The time.
   */
  void onChannelMove(const RadioFrame& frame, const uint8_t* plain, uint64_t now);

  /**
   * @brief Handles a message that goes to the root or leader.
   * @param frame  The frame.
   * @param info   Facts about it.
   * @param plain  Its readable bytes.
   * @param now    The time.
   */
  void onUpward(const RadioFrame& frame, const FrameInfo& info, const uint8_t* plain, uint64_t now);

  /**
   * @brief Handles a CMD or ASSIGN: uses it, or passes it on.
   * @param frame  The frame.
   * @param info   Facts about it.
   * @param plain  Its readable bytes.
   * @param now    The time.
   */
  void onRouted(const RadioFrame& frame, const FrameInfo& info, const uint8_t* plain, uint64_t now);

  /**
   * @brief Handles a GROUP_CMD: uses it, and passes it on if needed.
   * @param frame  The frame.
   * @param plain  Its readable bytes.
   * @param now    The time.
   */
  void onGroupCommand(const RadioFrame& frame, const uint8_t* plain, uint64_t now);

  /**
   * @brief Gives a command to the program, one time only.
   * @param commandId  Id of the command.
   * @param groups     Its groups, or kNoGroups.
   * @param data       Its bytes.
   * @param size       Number of bytes.
   * @return true if the program got it, now or earlier. Then it can be confirmed.
   */
  bool runCommand(uint16_t commandId, GroupMask groups, const uint8_t* data, size_t size);

  /**
   * @brief Uses an index from the root, if it answers a JOIN since our start.
   * @param message  The ASSIGN.
   * @param now      The time.
   */
  void onAssign(const AssignMessage& message, uint64_t now);

  /**
   * @brief Uses news about a better root on another channel. Only for a leader.
   * @param root     The better root.
   * @param channel  Its channel.
   * @param now      The time.
   */
  void onBetterRoot(const RootInfo& root, uint8_t channel, uint64_t now);

  // ---- MeshCoreSend.cpp ----

  /**
   * @brief Starts the next message that is due, if there is one.
   * @param now  The time.
   */
  void sendNext(uint64_t now);

  /**
   * @brief Gives the header of an own end-to-end message.
   * @param destination  The target, or zero for the root.
   * @param[out] header  Gets the header with a new message number.
   * @return false if no number could be reserved.
   */
  bool makeHeader(const MacAddress& destination, EndToEndHeader& header);

  /**
   * @brief Gives the header of an own local message.
   * @param flags        Flags of the message.
   * @param[out] header  Gets the header with a new message number.
   * @return false if no number could be reserved.
   */
  bool makeHeader(uint8_t flags, LocalHeader& header);

  /**
   * @brief Gives the send buffer to an encode function.
   * @return The buffer.
   */
  FrameBuffer sendBuffer() const;

  /**
   * @brief Encrypts a message of our own and starts to send it.
   * @param frame   The message, in the send buffer.
   * @param to      The next board, or zero for everyone.
   * @param kind    What to do with the result.
   * @return true if the radio took it.
   */
  bool sealAndSend(const FrameBuffer& frame, const MacAddress& to, InFlight kind);

  /**
   * @brief Starts to send a finished message.
   * @param size  Size of the message in the send buffer.
   * @param to    The next board, or zero for everyone.
   * @param kind  What to do with the result.
   * @return true if the radio took it.
   */
  bool transmit(size_t size, const MacAddress& to, InFlight kind);

  /**
   * @brief Encrypts an own message and puts it in the queue to the parent.
   * @param frame  The message, in the send buffer.
   * @return false if it did not fit.
   */
  bool sealAndQueue(const FrameBuffer& frame);

  /**
   * @brief Sends a BEACON.
   * @return true if the radio took it.
   */
  bool sendBeacon();

  /**
   * @brief Sends a PROBE_REPLY.
   * @param to  The board that asked.
   * @return true if the radio took it.
   */
  bool sendProbeReply(const MacAddress& to);

  /**
   * @brief Sends a LAST_NUMBER.
   * @param number  What to send, and to whom.
   * @return true if the radio took it.
   */
  bool sendLastNumber(const PendingNumber& number);

  /**
   * @brief Fills the content and flags that BEACON and PROBE_REPLY share.
   * @param[out] message  Gets the content, without acknowledgement bits.
   * @return The flags.
   */
  uint8_t describe(BeaconMessage& message) const;

  /**
   * @brief Sends a PROBE.
   * @param to    One board, or zero for everyone.
   * @param kind  What to do with the result.
   * @return true if the radio took it.
   */
  bool sendProbe(const MacAddress& to, InFlight kind);

  /**
   * @brief Sends a CHANNEL_MOVE for the present countdown.
   * @param now  The time.
   * @return true if the radio took it.
   */
  bool sendChannelMove(uint64_t now);

  /**
   * @brief Sends a BETTER_ROOT to a board on another channel.
   * @param to  The board.
   * @return true if the radio took it.
   */
  bool sendTell(const MacAddress& to);

  /**
   * @brief Sends the first message of the down queue.
   * @return true if the radio took it.
   */
  bool sendDown();

  /**
   * @brief Sends the first message of the queue to the parent.
   * @return true if the radio took it.
   */
  bool sendUp();

  /**
   * @brief Puts a STATUS in the queue to the parent.
   * @param now  The time.
   */
  void queueStatus(uint64_t now);

  /// Puts a JOIN in the queue to the parent.
  void queueJoin();

  /**
   * @brief Puts a CMD_ACK in the queue to the parent.
   * @param commandId  The command.
   */
  void queueCommandAck(uint16_t commandId);

  /**
   * @brief Puts a BETTER_ROOT in the queue to the own leader.
   * @param root     The better root.
   * @param channel  Its channel.
   */
  void queueBetterRoot(const RootInfo& root, uint8_t channel);

  // ---- MeshCoreChannel.cpp ----

  /**
   * @brief Moves the radio. Nothing may be in the air.
   * @param channel  The channel.
   */
  void tune(uint8_t channel);

  /**
   * @brief Makes a channel the channel of the network, and saves it.
   * @param channel  The channel.
   * @param reason   Why, for the diagnostics.
   * @param root     The root that this board follows, or zero.
   */
  void changeHome(uint8_t channel, DiagnosticReason reason, const MacAddress& root);

  /**
   * @brief Starts to visit channels and ask who is there.
   * @param channels  The channels. Bit n means channel n.
   * @param now       The time.
   */
  void startScan(uint16_t channels, uint64_t now);

  /**
   * @brief Does the next step while the mode is not Active.
   * @param now  The time.
   */
  void stepMode(uint64_t now);

  /**
   * @brief Does the next step of a scan.
   * @param now  The time.
   */
  void stepScan(uint64_t now);

  /**
   * @brief Decides what to do with the results of a scan.
   * @param now  The time.
   */
  void finishScan(uint64_t now);

  /// Saves why this board found no network, for lastDisconnect().
  void noteDisconnect();

  /**
   * @brief Does the next step of telling other islands.
   * @param now  The time.
   */
  void stepTelling(uint64_t now);

  /**
   * @brief Goes to the channel that the scan chose.
   * @param now  The time.
   */
  void finishTelling(uint64_t now);

  /**
   * @brief Does the next step of announcing a new root.
   * @param now  The time.
   */
  void stepAnnouncing(uint64_t now);

  /**
   * @brief Starts to visit all channels as a new root.
   * @param channel  Where the network will be.
   * @param reason   Why, for the diagnostics.
   * @param now      The time.
   */
  void startAnnouncing(uint8_t channel, DiagnosticReason reason, uint64_t now);

  /**
   * @brief Starts normal work on the channel of the network.
   * @param now  The time.
   */
  void becomeActive(uint64_t now);

  /**
   * @brief Starts the countdown to another channel. Only for a leader or root.
   * @param channel  The new channel.
   * @param reason   Why, for the diagnostics.
   * @param root     The root that waits there, or zero.
   * @param now      The time.
   */
  void startMove(uint8_t channel, DiagnosticReason reason, const MacAddress& root, uint64_t now);

  /**
   * @brief Ends the countdown and moves.
   * @param now  The time.
   */
  void finishMove(uint64_t now);

  /**
   * @brief Tells if this board may use a channel.
   * @param channel  The channel.
   * @return true if it may.
   */
  bool isAllowed(uint8_t channel) const {
    return channel >= 1 && channel <= kMaxChannel && (channels_ >> channel & 1U) != 0;
  }

  /**
   * @brief Plans the next scan of a temporary leader.
   * @param now  The time.
   */
  void planLeaderScan(uint64_t now);

  // ---- MeshCoreRoot.cpp ----

  /**
   * @brief Uses a message that reached this root.
   * @param header  Its header.
   * @param type    Its type.
   * @param plain   Its readable bytes.
   * @param size    Its size.
   * @param now     The time.
   */
  void receiveAsRoot(const EndToEndHeader& header, MessageType type, const uint8_t* plain,
                     size_t size, uint64_t now);

  /**
   * @brief Notes that a node reported.
   * @param index   The node.
   * @param header  Header of its message.
   * @param parent  The parent in its message.
   * @param now     The time.
   */
  void noteNode(size_t index, const EndToEndHeader& header, const MacAddress& parent, uint64_t now);

  /**
   * @brief Finds nodes that were silent for too long.
   * @param now  The time.
   */
  void checkNodes(uint64_t now);

  /**
   * @brief Sends the next ASSIGN or command of the root.
   * @param now  The time.
   * @return true if the radio took a message.
   */
  bool sendAsRoot(uint64_t now);

  /**
   * @brief Sends an ASSIGN to the next node that waits for one.
   * @return true if the radio took a message.
   */
  bool sendAssign();

  /**
   * @brief Checks what all commands need.
   * @param data  The bytes.
   * @param size  Number of bytes.
   * @return Error::Ok, or why the command cannot be sent.
   */
  Error checkCommand(const void* data, size_t size) const;

  /**
   * @brief Gives a new command id.
   * @param[out] commandId  Gets the id. Never 0.
   * @return false if no number could be reserved.
   */
  bool makeCommandId(uint16_t& commandId);

  /**
   * @brief Starts to look for the router on all channels.
   * @param firstMs  When to look on the first one.
   */
  void searchRouter(uint64_t firstMs);

  /**
   * @brief Looks on the next channel. Nothing may be in the air.
   * @param now  The time.
   */
  void lookForRouter(uint64_t now);

  /**
   * @brief Looks on the next channel before the root is active.
   * @param now  The time.
   */
  void stepRouterBoot(uint64_t now);

  /// Stops all work with the router, because another root leads.
  void leaveRouter();

  /**
   * @brief Connects to the router on the present channel.
   */
  void connectRouter();

  // ---- Parts ----

  CoreParts parts_;          ///< Radio, storage and so on.
  ICoreEvents& events_;      ///< Gets everything that happens.
  IRouterLink* router_;      ///< The Wi-Fi connection, or null.
  Diagnostics diagnostics_;  ///< History of changes.
  FrameSecurity security_;   ///< Encrypts and checks.
  MessageCounter counter_;   ///< Numbers of our messages.
  ReplayGuard guard_;        ///< Numbers of the others.
  NeighborTable neighbors_;  ///< Boards in range.
  Tree tree_;                ///< Our place in the tree.
  Branches branches_;        ///< Groups below us.
  NodeRegistry registry_;    ///< All nodes. Only a root uses it.
  CommandBook commands_;     ///< Commands without a result. Only a root uses it.
  ChannelScan scan_;         ///< Results of the last scan.
  FrameRing up_;             ///< Messages to the parent.
  FrameRing down_;           ///< Messages to children.

  // ---- Memory and settings ----

  CoreSettings settings_;            ///< The settings. The name and password are not kept.
  MacAddress self_;                  ///< This board.
  uint32_t networkId_;               ///< Id of the network.
  size_t maxFrameBytes_;             ///< 250 or 1470.
  uint8_t* buffers_;                 ///< One block for the three buffers below.
  uint8_t* received_;                ///< A received message, readable.
  uint8_t* sending_;                 ///< The message that is written now.
  uint8_t* status_;                  ///< The status of the program.
  size_t statusSize_;                ///< Its size, or 0.
  GroupMask groups_;                 ///< Our groups.
  bool onBattery_;                   ///< True if this board runs on battery.
  Stats stats_;                      ///< Counters.
  DisconnectReason lastDisconnect_;  ///< Why there was no connection.
  bool heardOtherNetwork_;           ///< Another network was heard.
  bool heardOtherVersion_;           ///< Another protocol version was heard.
  bool heardWeakSignal_;             ///< Our network was heard, but too weak.
  uint32_t statusCount_;             ///< Statuses that we wrote.

  // ---- Radio ----

  Mode mode_;              ///< What the radio is used for.
  InFlight inFlight_;      ///< What is in the air.
  MacAddress inFlightTo_;  ///< Who should get it.
  uint64_t radioRetryMs_;  ///< No send before this time, after a radio error.
  uint16_t channels_;      ///< Channels that we may use.
  uint8_t home_;           ///< Channel of the network.
  bool homeWasSaved_;      ///< True if home_ came from the storage.

  // ---- Times of an active board ----

  uint32_t roundMs_;          ///< Length of a round.
  uint64_t beaconMs_;         ///< Next BEACON.
  uint64_t lifeSignMs_;       ///< Next life sign of a leader or root.
  uint64_t statusMs_;         ///< Next STATUS.
  uint64_t joinMs_;           ///< Next JOIN.
  uint64_t probeParentMs_;    ///< When to ask the parent, because its BEACON is missing.
  bool wantsParentProbe_;     ///< The parent must be asked now.
  uint64_t scanMs_;           ///< Next scan.
  uint32_t scanWaitMs_;       ///< Present wait between two scans of a leader.
  uint64_t upMs_;             ///< No message to the parent before this time.
  uint8_t upFailures_;        ///< Failed sends to the parent in a row.
  uint32_t parentNumber_;     ///< Our message number when we chose the present parent.
  uint64_t downMs_;           ///< No message to children before this time.
  uint8_t downFailures_;      ///< Failed sends of the first message in down_.
  PendingReply replies_[4];   ///< Boards that wait for a PROBE_REPLY.
  PendingNumber numbers_[4];  ///< Nodes that lost their counter.

  // ---- Index and acknowledgement of a node ----

  bool hasIndex_;                     ///< True after an ASSIGN.
  uint16_t index_;                    ///< Our index in the acknowledgement bits.
  uint8_t indexEpoch_;                ///< Its epoch.
  uint64_t indexMs_;                  ///< When it arrived.
  uint8_t joinTries_;                 ///< JOIN messages without an answer.
  bool statusBit_;                    ///< Alternating bit of the next STATUS.
  bool waitsForAck_;                  ///< A STATUS with this bit was sent.
  uint8_t missingAcks_;               ///< Statuses since the last acknowledgement.
  uint8_t parentEpoch_;               ///< Epoch in the last BEACON of the parent.
  uint8_t parentAcks_[kMaxAckBytes];  ///< Acknowledgement bits in that BEACON.
  size_t parentAckSize_;              ///< Number of bytes in parentAcks_.
  uint64_t startId_;                  ///< Random number of this start. It goes into each JOIN.
  MacAddress provenRoot_;             ///< The last root that answered it. Only it can command us.
  uint16_t lastGroupCommand_;         ///< Last group command that we ran.
  uint16_t recentCommands_[8];        ///< Ids of the last commands that we ran. 0 is empty.
  size_t nextRecent_;                 ///< Place of the next one.
  MacAddress commandRoot_;            ///< The root that these ids belong to.
  OldSender oldSenders_[8];           ///< Boards that sent old messages.
  size_t nextOldSender_;              ///< Place of the next one.
  MacAddress smallBoard_;             ///< The board of the last LargeStatusBlocked report.
  uint64_t smallBoardMs_;             ///< When it may be reported again.

  // ---- Scan, telling and announcing ----

  uint64_t stepMs_;                ///< Next step of the present mode.
  uint64_t awayMs_;                ///< When the last scan started.
  uint8_t step_;                   ///< Number of the step.
  uint8_t visited_;                ///< Channel of the present step.
  bool isBoot_;                    ///< True until the board was active one time.
  uint16_t tellChannels_;          ///< Channels that must be told.
  RootInfo tellRoot_;              ///< The better root.
  uint8_t tellChannel_;            ///< Its channel.
  uint8_t targetChannel_;          ///< Where to go after the mode ends.
  DiagnosticReason targetReason_;  ///< Why.
  bool moveIsland_;                ///< Go there with a countdown, together with the children.

  // ---- Channel move ----

  bool moving_;                  ///< A countdown runs.
  uint8_t moveChannel_;          ///< The new channel.
  uint32_t moveSeq_;             ///< Number of the last move.
  uint64_t moveMs_;              ///< End of the countdown, or when the last one ended.
  uint8_t moveRepeats_;          ///< Copies of CHANNEL_MOVE that we still send.
  uint64_t moveRepeatMs_;        ///< When to send the next copy.
  DiagnosticReason moveReason_;  ///< Why.
  MacAddress moveRoot_;          ///< The root that waits there, or zero.
  Neighbor visitor_;             ///< The last root that visited this channel.
  uint8_t visitorChannel_;       ///< Where it stays.
  uint64_t toldLeaderMs_;        ///< When we last told our leader about a better root.

  // ---- Router of a root ----

  RouterState routerState_;  ///< State of the connection.
  bool looking_;             ///< The radio is away to look for the router.
  uint64_t routerMs_;        ///< Next step, or the latest end of a look.
  uint16_t routerChannels_;  ///< Channels that were not visited in this search.
  uint8_t routerChannel_;    ///< Channel of the present step.
  uint32_t routerWaitMs_;    ///< Wait after a search without success.
  size_t nextAssign_;        ///< Where to look for the next node without an index.
  uint8_t quickRounds_;      ///< Life signs that still use the shorter one of two rounds.
  uint32_t oldRoundMs_;      ///< The round before the last setRound().
};

}  // namespace internal
}  // namespace nowtree
