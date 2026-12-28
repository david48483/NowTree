/**
 * @file
 * @brief The values and events that the library shares with your program.
 *
 * It contains limits, groups, states and events. It does not contain settings,
 * see Config.h for those.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

#include "MacAddress.h"

namespace nowtree {

/// The largest status with EspNowVersion::V1, in bytes.
constexpr size_t kMaxStatusBytesV1 = 211;

/// The largest status with EspNowVersion::V2, in bytes.
constexpr size_t kMaxStatusBytesV2 = 1431;

/// The largest command, in bytes. It fits in one V1 message, even for a node
/// that is 16 hops away. So the limit does not change when the tree changes.
constexpr size_t kMaxCommandBytes = 120;

/// Number of groups in a network. The group numbers are 0 to 31.
constexpr uint8_t kGroupCount = 32;

/// Number of events that history() keeps.
constexpr size_t kHistorySize = 32;

/// Timeout value for receive(): wait until a message arrives.
constexpr uint32_t kWaitForever = 0xFFFFFFFF;

/**
 * @brief A set of groups. Each bit is one group, and bit 0 is group 0.
 *
 * Use group() to make it, and | to add more groups.
 */
using GroupMask = uint32_t;

/// No group at all.
constexpr GroupMask kNoGroups = 0;

/**
 * @brief Makes a set with one group.
 *
 * Example:
 * @code
 * config.groups = nowtree::group(2) | nowtree::group(7);
 * @endcode
 *
 * @param number  Group number, from 0 to 31.
 * @return A set with this group, or kNoGroups if the number is above 31.
 *
 * @note Safe to call from any task.
 */
constexpr GroupMask group(uint8_t number) {
  return number < kGroupCount ? GroupMask{1} << number : kNoGroups;
}

/**
 * @brief Time between two status reports of a node. This time is one round.
 *
 * A longer round uses less radio time, so more nodes fit in the network. But it
 * also takes longer to notice that a node is gone.
 */
enum class Round : uint8_t {
  /// 5 seconds. Good for up to about 100 nodes.
  Seconds5 = 5,
  /// 10 seconds. Good for more than 100 nodes.
  Seconds10 = 10,
  /// 15 seconds.
  Seconds15 = 15,
  /// 30 seconds.
  Seconds30 = 30,
  /// 60 seconds.
  Seconds60 = 60,
};

/**
 * @brief Where a board gets its power from.
 */
enum class PowerSource : uint8_t {
  /// Wall power. This is the normal case.
  Mains,
  /// A backup battery, for example when the power is out.
  Battery,
};

/**
 * @brief Gives the name of a power source.
 * @param source  The power source to describe.
 * @return A short text in English. It is never null and stays valid forever.
 * @note Safe to call from any task.
 */
const char* toString(PowerSource source);

/**
 * @brief What a node is doing now.
 */
enum class NodeState : uint8_t {
  /// begin() was not called, or end() was called.
  Stopped,
  /// The node looks for the network on all channels.
  Searching,
  /// The node is in a tree, but the root is missing. A normal node is the
  /// temporary leader. A status waits until the root is back.
  WithoutRoot,
  /// The node is in the tree of the root. Status and commands work.
  Connected,
  /// The network moves to another channel.
  ChangingChannel,
};

/**
 * @brief Gives the name of a node state.
 * @param state  The state to describe.
 * @return A short text in English. It is never null and stays valid forever.
 * @note Safe to call from any task.
 */
const char* toString(NodeState state);

/**
 * @brief What a root is doing now.
 */
enum class RootState : uint8_t {
  /// begin() was not called, or end() was called.
  Stopped,
  /// The root looks for the router and collects the network.
  Starting,
  /// The root leads the network. The router is connected, or no router is set.
  Running,
  /// The root leads the network, but the router is missing. The root stays on
  /// the same channel and tries again.
  WithoutRouter,
  /// The network moves to another channel.
  ChangingChannel,
  /// Another root leads the network. Two roots have the same network name and
  /// password, and the one with the lower address wins. This one is a node now.
  Replaced,
};

/**
 * @brief Gives the name of a root state.
 * @param state  The state to describe.
 * @return A short text in English. It is never null and stays valid forever.
 * @note Safe to call from any task.
 */
const char* toString(RootState state);

/**
 * @brief How a command to one node ended.
 */
enum class Delivery : uint8_t {
  /// The node got the command and confirmed it.
  Acknowledged,
  /// The node did not confirm after all tries. It is possible that the node got
  /// the command, and only the confirmation was lost.
  TimedOut,
  /// There is no path to the node now. The command was not sent.
  Unreachable,
  /// end() was called before there was a result.
  Cancelled,
};

/**
 * @brief Gives the name of a delivery result.
 * @param delivery  The result to describe.
 * @return A short text in English. It is never null and stays valid forever.
 * @note Safe to call from any task.
 */
const char* toString(Delivery delivery);

/**
 * @brief How a command to groups ended.
 *
 * Example:
 * @code
 * void done(const nowtree::GroupDelivery& d) {
 *   Serial.printf("%u of %u nodes\n", d.acknowledged, d.targets);
 * }
 * @endcode
 */
struct GroupDelivery {
  /// Acknowledged if every target confirmed. If not, the reason for the rest.
  /// With no target at all, it is Unreachable.
  Delivery result = Delivery::Cancelled;
  /// Number of online nodes in the groups when the command was sent.
  uint16_t targets = 0;
  /// Number of targets that confirmed the command.
  uint16_t acknowledged = 0;
};

/**
 * @brief A status that the root got from a node.
 *
 * The object holds its own copy of the data. It is about 1.5 KB, so that it fits
 * every status. In a task with a small stack, make it static.
 *
 * Example:
 * @code
 * static nowtree::StatusEvent event;
 * while (root.receive(event, nowtree::kWaitForever)) {
 *   saveToMyDatabase(event.from, event.data, event.size);
 * }
 * @endcode
 */
struct StatusEvent {
  /// The node that sent the status.
  MacAddress from = {};
  /// Number of bytes in data, from 1 to RootReceiveConfig::maxStatusBytes.
  size_t size = 0;
  /// The status bytes. Bytes after size have no meaning.
  uint8_t data[kMaxStatusBytesV2] = {};
};

/**
 * @brief A command that a node got from the root.
 *
 * The object holds its own copy of the data.
 *
 * Example:
 * @code
 * node.onCommand([](const nowtree::Command& command) {
 *   if (command.size == 1) setLamp(command.data[0] != 0);
 * });
 * @endcode
 */
struct Command {
  /// The groups to which the root sent it, or kNoGroups if it was sent to this
  /// node only.
  GroupMask groups = kNoGroups;
  /// Number of bytes in data, from 1 to kMaxCommandBytes.
  size_t size = 0;
  /// The command bytes. Bytes after size have no meaning.
  uint8_t data[kMaxCommandBytes] = {};
};

/**
 * @brief Tells the root that a node came online or went offline.
 *
 * Example:
 * @code
 * root.onNodeState([](const nowtree::NodeEvent& event) {
 *   Serial.println(event.online ? "A node is online" : "A node is offline");
 * });
 * @endcode
 */
struct NodeEvent {
  /// The node.
  MacAddress id = {};
  /// true if the node reports, false if the root did not hear it for
  /// TreeConfig::missedRounds rounds.
  bool online = false;
};

/**
 * @brief Tells the root that a node changed its power source.
 *
 * Example:
 * @code
 * root.onNodePower([](const nowtree::NodePowerEvent& event) {
 *   if (event.source == nowtree::PowerSource::Battery) warnAboutPower(event.id);
 * });
 * @endcode
 */
struct NodePowerEvent {
  /// The node.
  MacAddress id = {};
  /// The new power source.
  PowerSource source = PowerSource::Mains;
};

/**
 * @brief What happened in the network.
 */
enum class DiagnosticType : uint8_t {
  /// This board moved to another channel. Look at oldChannel and newChannel.
  ChannelChanged,
  /// This node has a new parent. node is the new parent, or zero if there is none.
  ParentChanged,
  /// The root is gone. node is the old root.
  RootLost,
  /// A root was found. node is the root.
  RootFound,
  /// The root lost the connection to the router.
  RouterLost,
  /// The root is connected to the router.
  RouterFound,
  /// Two separate parts of the network became one. node is the common root.
  IslandsMerged,
  /// A message of another board was not accepted. node is that board.
  NodeRejected,
  /// This board has a new power source. Look at powerSource.
  PowerSourceChanged,
  /// Two roots have the same network name and password. node is the other root.
  SecondRootFound,
  /// A large status was not sent, because a board on the way to the root only
  /// supports V1. node is that board.
  LargeStatusBlocked,
};

/**
 * @brief Gives the name of a diagnostic type.
 * @param type  The type to describe.
 * @return A short text in English. It is never null and stays valid forever.
 * @note Safe to call from any task.
 */
const char* toString(DiagnosticType type);

/**
 * @brief Why it happened.
 */
enum class DiagnosticReason : uint8_t {
  /// The type says everything. There is no other reason.
  None,
  /// The router changed its channel, so the network moves too.
  RouterMoved,
  /// This node follows the root, or the leader, to its channel.
  FollowedRoot,
  /// This node lost the network, and found it again on another channel.
  FoundByScan,
  /// The new parent is clearly better than the old one.
  BetterParent,
  /// Several messages in a row to the parent were not confirmed.
  SendFailed,
  /// The board was not heard for TreeConfig::missedRounds rounds.
  Silent,
  /// This node got its own message back, so the tree had a loop.
  LoopFound,
  /// A better root was found: a real root instead of a temporary leader, or the
  /// one with the lower address.
  BetterRoot,
  /// The other board uses another version of the radio protocol.
  WrongProtocolVersion,
  /// The message is fake or damaged. Its tag is wrong.
  WrongTag,
  /// The message counter is old. Someone repeats an old message, or the saved
  /// data of the board was erased. In the second case, the board soon gets its
  /// last number from a neighbor.
  OldCounter,
  /// There is no room for another node. See RootConfig::maxNodes.
  TableFull,
};

/**
 * @brief Gives the name of a diagnostic reason.
 * @param reason  The reason to describe.
 * @return A short text in English. It is never null and stays valid forever.
 * @note Safe to call from any task.
 */
const char* toString(DiagnosticReason reason);

/**
 * @brief One change in the network, with its reason.
 *
 * Example:
 * @code
 * node.onDiagnostic([](const nowtree::DiagnosticEvent& event) {
 *   Serial.printf("%s: %s\n", nowtree::toString(event.type), nowtree::toString(event.reason));
 * });
 * @endcode
 */
struct DiagnosticEvent {
  /// When it happened, in milliseconds since this board started.
  uint64_t timeMs = 0;
  /// What happened.
  DiagnosticType type = DiagnosticType::ChannelChanged;
  /// Why it happened.
  DiagnosticReason reason = DiagnosticReason::None;
  /// The other board, or zero if there is none. The type says which board it is.
  MacAddress node = {};
  /// The channel before the change, from 1 to 13. Only for ChannelChanged, else 0.
  uint8_t oldChannel = 0;
  /// The channel after the change, from 1 to 13. Only for ChannelChanged, else 0.
  uint8_t newChannel = 0;
  /// The new power source. Only for PowerSourceChanged.
  PowerSource powerSource = PowerSource::Mains;
};

/**
 * @brief Answers the question "why am I not connected?".
 */
enum class DisconnectReason : uint8_t {
  /// The board was not disconnected since begin().
  None,
  /// No board of this network answered on any channel.
  NoAnswer,
  /// Other messages were heard, but none of this network. Often the name or the
  /// password is wrong. It can also be the network of a neighbor.
  OtherNetworkOnly,
  /// The network was found, but it uses another version of the radio protocol.
  WrongProtocolVersion,
  /// The network was found, but the signal is below TreeConfig::minRssi.
  WeakSignal,
};

/**
 * @brief Gives a short text that says why the board is not connected.
 * @param reason  The reason to describe.
 * @return A text in English. It is never null and stays valid forever.
 * @note Safe to call from any task.
 */
const char* toString(DisconnectReason reason);

/**
 * @brief Counters since begin(). They help to see how well the network works.
 *
 * Example:
 * @code
 * nowtree::Stats stats = node.stats();
 * Serial.printf("%u of %u failed\n", (unsigned)stats.failedFrames, (unsigned)stats.sentFrames);
 * @endcode
 */
struct Stats {
  /// Frames that this board sent, with the ones that it passed on for others.
  uint32_t sentFrames = 0;
  /// Frames that this board sent and nobody confirmed.
  uint32_t failedFrames = 0;
  /// Frames of this network that this board got.
  uint32_t receivedFrames = 0;
  /// Frames of this network that were not accepted: fake, damaged or old.
  uint32_t rejectedFrames = 0;
  /// Messages that your program lost because it did not read them in time.
  uint32_t droppedEvents = 0;
};

/**
 * @brief What the root knows about one node.
 *
 * Example:
 * @code
 * static nowtree::TopologyEntry nodes[32];
 * size_t count = root.topology(nodes, 32);
 * @endcode
 */
struct TopologyEntry {
  /// The node.
  MacAddress id = {};
  /// The parent of the node. Its messages to the root go through it.
  MacAddress parent = {};
  /// The groups of the node.
  GroupMask groups = kNoGroups;
  /// Number of hops to the root. 1 means that the root is the parent. 0 means
  /// that the path is not known.
  uint8_t distance = 0;
  /// true if the node reports.
  bool online = false;
  /// The power source of the node.
  PowerSource powerSource = PowerSource::Mains;
  /// Time since the last status of this node, in milliseconds.
  uint32_t statusAgeMs = 0;
};

/// Your function that gets each status. See Root::onStatus().
using StatusHandler = std::function<void(const StatusEvent&)>;

/// Your function that gets each command. See Node::onCommand().
using CommandHandler = std::function<void(const Command&)>;

/// Your function that hears when a node comes or goes. See Root::onNodeState().
using NodeStateHandler = std::function<void(const NodeEvent&)>;

/// Your function that hears about power changes. See Root::onNodePower().
using NodePowerHandler = std::function<void(const NodePowerEvent&)>;

/// Your function that gets each diagnostic event. See Node::onDiagnostic().
using DiagnosticHandler = std::function<void(const DiagnosticEvent&)>;

/// Your function that gets the result of a command to one node. See Root::send().
using DeliveryHandler = std::function<void(Delivery)>;

/// Your function that gets the result of a command to groups. See Root::sendToGroups().
using GroupDeliveryHandler = std::function<void(const GroupDelivery&)>;

}  // namespace nowtree
