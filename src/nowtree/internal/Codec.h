/**
 * @file Codec.h
 * @brief Turns messages into bytes, and bytes into messages.
 *
 * The codec does not encrypt, does not check signatures and does not know the
 * tree. Every message has kTagBytes free bytes at its end for the signature.
 *
 * Order of work when a message arrives:
 * 1. inspect() rejects messages that are not for us. It needs no decryption.
 * 2. FrameSecurity::open() checks the signature and decrypts.
 * 3. decodeHeader() and decode() read the fields.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "Messages.h"

namespace nowtree {
namespace internal {

/**
 * @brief Result of a codec function.
 */
enum class CodecResult : uint8_t {
  Ok,              ///< The function worked.
  TooShort,        ///< The message has fewer bytes than its type needs.
  TooLong,         ///< The message has more bytes than its type or the radio allows.
  OtherNetwork,    ///< The message belongs to another network.
  OtherVersion,    ///< The sender uses another protocol version.
  UnknownType,     ///< This version does not know the message type. Ignore the message.
  WrongType,       ///< The message is valid, but it is not of the type that was asked for.
  InvalidField,    ///< A field has a value that is not allowed.
  BufferTooSmall,  ///< The output buffer cannot hold the message.
};

/**
 * @brief Facts about a message that are visible without the key.
 *
 * Do not trust them before FrameSecurity::open() accepts the message.
 */
struct FrameInfo {
  MessageType type;    ///< Type of the message.
  MessageScope scope;  ///< Who signed the message.
  size_t headerBytes;  ///< Size of the readable header. The encrypted part starts after it.
  MacAddress origin;   ///< The node that signed the message.
  uint32_t counter;    ///< Message number of that node.
};

/**
 * @brief Checks a received message before any decryption.
 *
 * The checks run in this order: network, version, type, size. A message from
 * another network is rejected after 4 bytes.
 *
 * @param frame          Received bytes.
 * @param size           Number of received bytes.
 * @param networkId      Id of our network.
 * @param maxFrameBytes  Largest message that our radio setting allows.
 * @param[out] info      Filled only when the result is Ok.
 * @return CodecResult::Ok            The message may be ours. Check its signature next.
 * @return CodecResult::TooShort      The message is cut.
 * @return CodecResult::TooLong       The message is too big for its type or for the radio.
 * @return CodecResult::OtherNetwork  The message is from another network.
 * @return CodecResult::OtherVersion  The sender uses another protocol version.
 * @return CodecResult::UnknownType   The type is reserved or from a newer release.
 */
CodecResult inspect(const uint8_t* frame, size_t size, uint32_t networkId, size_t maxFrameBytes,
                    FrameInfo& info);

/**
 * @brief Lowers the ttl of a message that is passed on.
 *
 * The signature stays valid, because it does not cover the ttl.
 *
 * @param frame  Message to change. It must be an end-to-end message.
 * @param size   Size of the message in bytes.
 * @return true if the message may be sent. false if no hops are left, or if
 *         the message must not be passed on.
 */
bool decrementTtl(uint8_t* frame, size_t size);

/**
 * @brief Builds the destination field of a group command.
 * @param groups  Target groups. Bit n means group n.
 * @return A destination that can never be the address of a device.
 */
MacAddress groupDestination(uint32_t groups);

/**
 * @brief Reads the groups from the destination field of a group command.
 * @param destination  The destination field.
 * @param[out] groups  Target groups. Changed only when the result is true.
 * @return true if the field holds groups, false if it is a device address.
 */
bool readGroupDestination(const MacAddress& destination, uint32_t& groups);

/**
 * @brief Reads the header of an end-to-end message.
 * @param frame        The message.
 * @param size         Size of the message in bytes.
 * @param[out] header  Filled only when the result is Ok.
 * @return CodecResult::Ok         The header was read.
 * @return CodecResult::TooShort   The message is cut.
 * @return CodecResult::WrongType  The message is not an end-to-end message.
 */
CodecResult decodeHeader(const uint8_t* frame, size_t size, EndToEndHeader& header);

/**
 * @brief Reads the header of a local message.
 * @param frame        The message.
 * @param size         Size of the message in bytes.
 * @param[out] header  Filled only when the result is Ok.
 * @return CodecResult::Ok         The header was read.
 * @return CodecResult::TooShort   The message is cut.
 * @return CodecResult::WrongType  The message is not a local message.
 */
CodecResult decodeHeader(const uint8_t* frame, size_t size, LocalHeader& header);

/**
 * @name Reading the content of a message
 *
 * Each function reads one message type from decrypted bytes. The size includes
 * the kTagBytes at the end. Pointers in the result point into the frame, so
 * they are valid only as long as the frame is.
 *
 * All of them return:
 * - CodecResult::Ok when the message was read.
 * - CodecResult::WrongType when the frame holds another type.
 * - CodecResult::TooShort or CodecResult::TooLong when the size is wrong.
 * - CodecResult::InvalidField when a value is not allowed.
 *
 * The output is filled only when the result is Ok.
 * @{
 */

/**
 * @brief Reads a STATUS message.
 * @param frame         Decrypted message.
 * @param size          Size of the message in bytes.
 * @param[out] message  The content.
 * @return See the group description.
 */
CodecResult decode(const uint8_t* frame, size_t size, StatusMessage& message);

/**
 * @brief Reads a JOIN message.
 * @param frame         Decrypted message.
 * @param size          Size of the message in bytes.
 * @param[out] message  The content.
 * @return See the group description.
 */
CodecResult decode(const uint8_t* frame, size_t size, JoinMessage& message);

/**
 * @brief Reads a CMD message.
 * @param frame         Decrypted message.
 * @param size          Size of the message in bytes.
 * @param[out] message  The content.
 * @return See the group description.
 */
CodecResult decode(const uint8_t* frame, size_t size, CommandMessage& message);

/**
 * @brief Reads an ASSIGN message.
 * @param frame         Decrypted message.
 * @param size          Size of the message in bytes.
 * @param[out] message  The content.
 * @return See the group description.
 */
CodecResult decode(const uint8_t* frame, size_t size, AssignMessage& message);

/**
 * @brief Reads a CMD_ACK message.
 * @param frame         Decrypted message.
 * @param size          Size of the message in bytes.
 * @param[out] message  The content.
 * @return See the group description.
 */
CodecResult decode(const uint8_t* frame, size_t size, CommandAckMessage& message);

/**
 * @brief Reads a GROUP_CMD message.
 * @param frame         Decrypted message.
 * @param size          Size of the message in bytes.
 * @param[out] message  The content. Read the groups with readGroupDestination().
 * @return See the group description.
 */
CodecResult decode(const uint8_t* frame, size_t size, GroupCommandMessage& message);

/**
 * @brief Reads a BETTER_ROOT message.
 * @param frame         Decrypted message.
 * @param size          Size of the message in bytes.
 * @param[out] message  The content.
 * @return See the group description.
 */
CodecResult decode(const uint8_t* frame, size_t size, BetterRootMessage& message);

/**
 * @brief Reads a BEACON or a PROBE_REPLY message.
 * @param frame         Decrypted message.
 * @param size          Size of the message in bytes.
 * @param[out] message  The content.
 * @return See the group description.
 */
CodecResult decode(const uint8_t* frame, size_t size, BeaconMessage& message);

/**
 * @brief Reads a CHANNEL_MOVE message.
 * @param frame         Decrypted message.
 * @param size          Size of the message in bytes.
 * @param[out] message  The content.
 * @return See the group description.
 */
CodecResult decode(const uint8_t* frame, size_t size, ChannelMoveMessage& message);

/**
 * @brief Reads a LAST_NUMBER message.
 * @param frame         Decrypted message.
 * @param size          Size of the message in bytes.
 * @param[out] message  The content.
 * @return See the group description.
 */
CodecResult decode(const uint8_t* frame, size_t size, LastNumberMessage& message);

/** @} */

/**
 * @brief The place where an encode function puts its result.
 */
struct FrameBuffer {
  uint8_t* data;    ///< Buffer for the message.
  size_t capacity;  ///< Size of the buffer in bytes. A message is never larger than this.
  size_t size;      ///< Size of the message, with room for the signature. 0 after an error.
};

/**
 * @name Writing a message
 *
 * Each function writes one message type. The result is not signed yet. Pass it
 * to FrameSecurity::seal() before you send it.
 *
 * All of them return:
 * - CodecResult::Ok when the message was written.
 * - CodecResult::TooLong when the content is larger than the type allows.
 * - CodecResult::InvalidField when a value is not allowed.
 * - CodecResult::BufferTooSmall when FrameBuffer::capacity is too small.
 * @{
 */

/**
 * @brief Writes a STATUS message.
 *
 * Set FrameBuffer::capacity to the size limit of the path to the root. This
 * keeps large messages away from V1 nodes.
 *
 * @param header   Header fields.
 * @param message  The content.
 * @param[in,out] out  Where to write.
 * @return See the group description.
 */
CodecResult encode(const EndToEndHeader& header, const StatusMessage& message, FrameBuffer& out);

/**
 * @brief Writes a JOIN message.
 * @param header   Header fields.
 * @param message  The content.
 * @param[in,out] out  Where to write.
 * @return See the group description.
 */
CodecResult encode(const EndToEndHeader& header, const JoinMessage& message, FrameBuffer& out);

/**
 * @brief Writes a CMD message.
 * @param header   Header fields.
 * @param message  The content.
 * @param[in,out] out  Where to write.
 * @return See the group description.
 */
CodecResult encode(const EndToEndHeader& header, const CommandMessage& message, FrameBuffer& out);

/**
 * @brief Writes an ASSIGN message.
 * @param header   Header fields.
 * @param message  The content.
 * @param[in,out] out  Where to write.
 * @return See the group description.
 */
CodecResult encode(const EndToEndHeader& header, const AssignMessage& message, FrameBuffer& out);

/**
 * @brief Writes a CMD_ACK message.
 * @param header   Header fields.
 * @param message  The content.
 * @param[in,out] out  Where to write.
 * @return See the group description.
 */
CodecResult encode(const EndToEndHeader& header, const CommandAckMessage& message,
                   FrameBuffer& out);

/**
 * @brief Writes a GROUP_CMD message.
 * @param header   Header fields. Build the destination with groupDestination().
 * @param message  The content.
 * @param[in,out] out  Where to write.
 * @return See the group description.
 */
CodecResult encode(const EndToEndHeader& header, const GroupCommandMessage& message,
                   FrameBuffer& out);

/**
 * @brief Writes a BETTER_ROOT message.
 * @param header   Header fields.
 * @param message  The content.
 * @param[in,out] out  Where to write.
 * @return See the group description.
 */
CodecResult encode(const EndToEndHeader& header, const BetterRootMessage& message,
                   FrameBuffer& out);

/**
 * @brief Writes a BEACON message.
 * @param header   Header fields.
 * @param message  The content.
 * @param[in,out] out  Where to write.
 * @return See the group description.
 */
CodecResult encodeBeacon(const LocalHeader& header, const BeaconMessage& message, FrameBuffer& out);

/**
 * @brief Writes a PROBE_REPLY message.
 * @param header   Header fields.
 * @param message  The content. Its ackSize must be 0.
 * @param[in,out] out  Where to write.
 * @return See the group description.
 */
CodecResult encodeProbeReply(const LocalHeader& header, const BeaconMessage& message,
                             FrameBuffer& out);

/**
 * @brief Writes a PROBE message.
 * @param header   Header fields.
 * @param message  Empty. It only selects the message type.
 * @param[in,out] out  Where to write.
 * @return See the group description.
 */
CodecResult encode(const LocalHeader& header, const ProbeMessage& message, FrameBuffer& out);

/**
 * @brief Writes a CHANNEL_MOVE message.
 * @param header   Header fields.
 * @param message  The content.
 * @param[in,out] out  Where to write.
 * @return See the group description.
 */
CodecResult encode(const LocalHeader& header, const ChannelMoveMessage& message, FrameBuffer& out);

/**
 * @brief Writes a LAST_NUMBER message.
 * @param header   Header fields.
 * @param message  The content.
 * @param[in,out] out  Where to write.
 * @return See the group description.
 */
CodecResult encode(const LocalHeader& header, const LastNumberMessage& message, FrameBuffer& out);

/** @} */

}  // namespace internal
}  // namespace nowtree
