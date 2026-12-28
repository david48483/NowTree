/**
 * @file Messages.h
 * @brief The radio messages of NowTree, as plain C++ values.
 *
 * This file only holds data. Codec.h turns these values into bytes and back.
 * The byte layout of each message is in docs/PROTOCOL.md.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "../Interfaces.h"
#include "../MacAddress.h"

namespace nowtree {
namespace internal {

/// Version of the radio protocol, 0 to 7. Nodes with another version are rejected.
constexpr uint8_t kProtocolVersion = 1;

/// Size of the header of an end-to-end message, in bytes.
constexpr size_t kEndToEndHeaderBytes = 23;

/// Size of the header of a local message, in bytes.
constexpr size_t kLocalHeaderBytes = 16;

/// Position of the ttl byte in an end-to-end message.
constexpr size_t kTtlOffset = 6;

/// Largest ESP-NOW V1 message, in bytes. Only STATUS may be larger, and only in V2.
constexpr size_t kMaxFrameBytesV1 = 250;

/// Largest ESP-NOW V2 message, in bytes.
constexpr size_t kMaxFrameBytesV2 = 1470;

/// Most hops that a command route can hold.
constexpr size_t kMaxRouteHops = 16;

/// Most bytes of acknowledgement bits in a BEACON. This is one bit for each of 512 nodes.
constexpr size_t kMaxAckBytes = 64;

/// Highest Wi-Fi channel in the 2.4 GHz band that a message may name.
constexpr uint8_t kMaxChannel = 13;

/**
 * @brief The kind of a message. It uses the low 5 bits of the verType byte.
 *
 * Never change a number after a release. Old nodes would read it wrong.
 */
enum class MessageType : uint8_t {
  Status = 1,        ///< A node reports its status to the root.
  Join = 2,          ///< A node asks the root to add it.
  Command = 3,       ///< The root sends data to one node.
  CommandAck = 4,    ///< A node confirms a Command.
  GroupCommand = 5,  ///< The root sends data to groups.
  BetterRoot = 6,    ///< A node tells a leader about a better root.
  Assign = 7,        ///< The root gives a node its index.
  Beacon = 8,        ///< A node tells its neighbors about the tree.
  Probe = 9,         ///< A node asks who is on this channel.
  ProbeReply = 10,   ///< The answer to a Probe.
  ChannelMove = 11,  ///< The network moves to another channel soon.
  LastNumber = 12,   ///< Tells a node that lost its counter which numbers it used before.

  // Kept for file transfer. This version does not read or write them.
  QuietWindow = 16,  ///< Reserved: the network stays quiet for a while.
  FileOffer = 17,    ///< Reserved: describes a file.
  FileChunk = 18,    ///< Reserved: one part of a file.
  FileMissing = 19,  ///< Reserved: asks for missing parts.
  OtaActivate = 20,  ///< Reserved: starts new firmware.
};

/**
 * @brief Who signs a message.
 */
enum class MessageScope : uint8_t {
  EndToEnd,  ///< The first sender signs it. Other nodes pass it on unchanged, except for ttl.
  Local,     ///< Every node writes and signs its own. It is never passed on.
};

/// Flag in an end-to-end header: the alternating status bit.
constexpr uint8_t kFlagStatusBit = 0x01;
/// Flag in an end-to-end header: the sender wants an acknowledgement now.
constexpr uint8_t kFlagAckNow = 0x02;
/// Flag in an end-to-end header: the sender runs on battery.
constexpr uint8_t kFlagOnBattery = 0x04;

/// Bits of the BEACON flags that hold the round length. See RoundCode.
constexpr uint8_t kBeaconRoundMask = 0x07;
/// Flag in a BEACON: the sender runs on battery.
constexpr uint8_t kBeaconFlagOnBattery = 0x08;
/// Flag in a BEACON: the sender and its whole path to the root accept V2 sized messages.
constexpr uint8_t kBeaconFlagLargeMessages = 0x10;

/**
 * @brief Round length as it is sent in the BEACON flags.
 */
enum class RoundCode : uint8_t {
  Seconds5 = 0,   ///< One round is 5 seconds.
  Seconds10 = 1,  ///< One round is 10 seconds.
  Seconds15 = 2,  ///< One round is 15 seconds.
  Seconds30 = 3,  ///< One round is 30 seconds.
  Seconds60 = 4,  ///< One round is 60 seconds.
};

/**
 * @brief Header of a message that travels between a node and the root.
 */
struct EndToEndHeader {
  uint32_t networkId;      ///< The network that the message belongs to.
  uint8_t flags;           ///< Any of the kFlag... values.
  uint8_t ttl;             ///< Hops left. The only field that is not signed.
  MacAddress origin;       ///< The node that wrote the message.
  MacAddress destination;  ///< The target. All zeros means the current root.
  uint32_t counter;        ///< Message number of the origin. It is never used twice.
};

/**
 * @brief Header of a message that only neighbors hear.
 */
struct LocalHeader {
  uint32_t networkId;  ///< The network that the message belongs to.
  uint8_t flags;       ///< Any of the kBeacon... values. 0 in Probe and ChannelMove.
  MacAddress sender;   ///< The node that wrote the message.
  uint32_t counter;    ///< Message number of the sender. It is never used twice.
};

/**
 * @brief Content of a STATUS message.
 */
struct StatusMessage {
  MacAddress parent;          ///< Current parent of the origin. The root builds routes from it.
  uint16_t lastGroupCommand;  ///< Id of the last group command that the origin ran.
  const uint8_t* data;        ///< Status bytes of the user. Points into the message buffer.
  size_t dataSize;            ///< Number of status bytes. 0 if the user did not set a status yet.
};

/**
 * @brief Content of a JOIN message.
 */
struct JoinMessage {
  MacAddress parent;          ///< Current parent of the origin.
  uint16_t lastGroupCommand;  ///< Id of the last group command that the origin ran.
  uint32_t groups;            ///< Groups of the origin. Bit n means group n.
  uint16_t capabilities;      ///< What the origin supports. The codec does not check it.
  uint64_t startId;           ///< Random number that the origin chose at its start.
};

/**
 * @brief The path of a message from the root down to one node.
 */
struct Route {
  uint8_t hopCount;                ///< Number of used entries, 0 to kMaxRouteHops.
  MacAddress hops[kMaxRouteHops];  ///< The nodes on the path, in the order of travel.
};

/**
 * @brief Content of a CMD message.
 */
struct CommandMessage {
  Route route;          ///< Path to the target.
  uint16_t commandId;   ///< Id of the command. A retry keeps the same id.
  const uint8_t* data;  ///< Command bytes of the user. Points into the message buffer.
  size_t dataSize;      ///< Number of command bytes.
};

/**
 * @brief Content of an ASSIGN message.
 */
struct AssignMessage {
  Route route;         ///< Path to the target.
  uint16_t index;      ///< Index of the target in the acknowledgement bits.
  uint8_t indexEpoch;  ///< The index is valid only while the root uses this epoch.
  uint64_t startId;    ///< The one from the JOIN. It shows the target that this answer is new.
};

/**
 * @brief Content of a CMD_ACK message.
 */
struct CommandAckMessage {
  uint16_t commandId;  ///< Id of the command that arrived.
};

/**
 * @brief Content of a GROUP_CMD message. The groups are in the destination field.
 */
struct GroupCommandMessage {
  uint16_t commandId;   ///< Id of the command. A retry keeps the same id.
  const uint8_t* data;  ///< Command bytes of the user. Points into the message buffer.
  size_t dataSize;      ///< Number of command bytes.
};

/**
 * @brief Content of a BETTER_ROOT message.
 */
struct BetterRootMessage {
  bool realRoot;      ///< True for a device that was set up as root, false for a leader.
  MacAddress rootId;  ///< Address of the better root.
  uint32_t rootSeq;   ///< Last life sign of the better root.
  uint8_t channel;    ///< Channel of the better root, 1 to kMaxChannel.
};

/**
 * @brief Content of a BEACON or a PROBE_REPLY message.
 *
 * A PROBE_REPLY has no acknowledgement bits, so ackSize must be 0 there.
 */
struct BeaconMessage {
  bool realRoot;           ///< True if the root was set up as root, false for a leader.
  MacAddress rootId;       ///< Address of the root of this tree.
  uint32_t rootSeq;        ///< Life sign of the root. Only the root increases it.
  uint8_t distance;        ///< Hops from the sender to the root.
  uint8_t channel;         ///< Channel of the sender, 1 to kMaxChannel.
  uint8_t childCount;      ///< Number of children of the sender.
  uint8_t indexEpoch;      ///< Epoch of the node indexes. See AssignMessage.
  MacAddress parent;       ///< Parent of the sender. All zeros if it has none.
  const uint8_t* ackBits;  ///< One bit for each node index. Points into the message buffer.
  size_t ackSize;          ///< Size of ackBits in bytes, 0 to kMaxAckBytes.
};

/**
 * @brief A PROBE message. It has a header and nothing else.
 */
struct ProbeMessage {};

/**
 * @brief Content of a CHANNEL_MOVE message.
 */
struct ChannelMoveMessage {
  uint8_t channel;       ///< The new channel, 1 to kMaxChannel.
  uint32_t moveSeq;      ///< Number of the move. A lower number is an old move.
  uint16_t remainingMs;  ///< Time until the move, in milliseconds.
};

/**
 * @brief Content of a LAST_NUMBER message.
 */
struct LastNumberMessage {
  MacAddress node;   ///< The node that lost its counter.
  uint32_t seen;     ///< Number of the message that showed it. The node checks that it is new.
  uint32_t highest;  ///< Highest number of this node that the sender knows. Larger than seen.
};

}  // namespace internal
}  // namespace nowtree
