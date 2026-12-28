/**
 * @file Codec.cpp
 * @brief Byte layout of every message. See docs/PROTOCOL.md for the tables.
 *
 * This file does not encrypt and does not keep any state.
 */
#include "Codec.h"

#include "ByteIo.h"

namespace nowtree {
namespace internal {
namespace {

/// Bytes at the start of every message: networkId and verType.
constexpr size_t kPrefixBytes = 5;
/// Position of the byte that holds the version and the type.
constexpr size_t kVerTypeOffset = 4;
/// Number of low bits in verType that hold the type.
constexpr unsigned kTypeBits = 5;
/// Mask for the type in verType.
constexpr uint8_t kTypeMask = 0x1F;
/// Bytes of a STATUS after the header, without user data: parent and lastGroupCommand.
constexpr size_t kStatusFixedBytes = 8;
/// Bytes of a BEACON after the header, without acknowledgement bits.
constexpr size_t kBeaconFixedBytes = 21;
/// First byte of a group destination. An odd first byte is a multicast address,
/// so it can never be the address of a device.
constexpr uint8_t kGroupMark0 = 0xFF;
/// Second byte of a group destination.
constexpr uint8_t kGroupMark1 = 0x47;

/**
 * @brief Fixed facts about one message type.
 */
struct Layout {
  MessageScope scope;      ///< Decides which header the message has.
  size_t minContentBytes;  ///< Smallest size between the header and the signature.
  size_t maxFrameBytes;    ///< Largest size of the whole message.
};

/**
 * @brief Gives the header size for a scope.
 * @param scope  Who signs the message.
 * @return Size in bytes.
 */
size_t headerBytes(MessageScope scope) {
  return scope == MessageScope::EndToEnd ? kEndToEndHeaderBytes : kLocalHeaderBytes;
}

/**
 * @brief Describes a message whose size never changes.
 * @param scope         Who signs the message.
 * @param contentBytes  Size between the header and the signature.
 * @return The layout.
 */
Layout fixedLayout(MessageScope scope, size_t contentBytes) {
  const Layout layout = {scope, contentBytes, headerBytes(scope) + contentBytes + kTagBytes};
  return layout;
}

/**
 * @brief Finds the layout of a message type.
 * @param type         Type number from the message.
 * @param[out] layout  Filled only when the result is true.
 * @return false for reserved and unknown types.
 */
bool findLayout(uint8_t type, Layout& layout) {
  const MessageScope endToEnd = MessageScope::EndToEnd;
  const MessageScope local = MessageScope::Local;
  switch (static_cast<MessageType>(type)) {
    case MessageType::Status:
      layout = Layout{endToEnd, kStatusFixedBytes, kMaxFrameBytesV2};
      return true;
    case MessageType::Join:
      layout = fixedLayout(endToEnd, 22);
      return true;
    case MessageType::Command:
      layout = Layout{endToEnd, 3, kMaxFrameBytesV1};
      return true;
    case MessageType::CommandAck:
      layout = fixedLayout(endToEnd, 2);
      return true;
    case MessageType::GroupCommand:
      layout = Layout{endToEnd, 2, kMaxFrameBytesV1};
      return true;
    case MessageType::BetterRoot:
      layout = fixedLayout(endToEnd, 12);
      return true;
    case MessageType::Assign:
      layout =
          Layout{endToEnd, 12, kEndToEndHeaderBytes + 12 + kMaxRouteHops * kMacBytes + kTagBytes};
      return true;
    case MessageType::Beacon:
      layout = Layout{local, kBeaconFixedBytes,
                      kLocalHeaderBytes + kBeaconFixedBytes + kMaxAckBytes + kTagBytes};
      return true;
    case MessageType::Probe:
      layout = fixedLayout(local, 0);
      return true;
    case MessageType::ProbeReply:
      layout = fixedLayout(local, kBeaconFixedBytes);
      return true;
    case MessageType::ChannelMove:
      layout = fixedLayout(local, 7);
      return true;
    case MessageType::LastNumber:
      layout = fixedLayout(local, 14);
      return true;
    case MessageType::QuietWindow:
    case MessageType::FileOffer:
    case MessageType::FileChunk:
    case MessageType::FileMissing:
    case MessageType::OtaActivate:
      return false;
  }
  return false;
}

/**
 * @brief Checks the type and size of a message and finds its layout.
 * @param frame        The message.
 * @param size         Size of the message in bytes.
 * @param[out] type    Type of the message. Filled only when the result is Ok.
 * @param[out] layout  Layout of the type. Filled only when the result is Ok.
 * @return CodecResult::Ok, TooShort, TooLong or UnknownType.
 */
CodecResult checkFrame(const uint8_t* frame, size_t size, MessageType& type, Layout& layout) {
  if (frame == nullptr || size < kPrefixBytes) {
    return CodecResult::TooShort;
  }
  const uint8_t number = frame[kVerTypeOffset] & kTypeMask;
  Layout found = Layout();
  if (!findLayout(number, found)) {
    return CodecResult::UnknownType;
  }
  if (size < headerBytes(found.scope) + found.minContentBytes + kTagBytes) {
    return CodecResult::TooShort;
  }
  if (size > found.maxFrameBytes) {
    return CodecResult::TooLong;
  }
  type = static_cast<MessageType>(number);
  layout = found;
  return CodecResult::Ok;
}

/**
 * @brief Checks that a message has the wanted type and finds its content.
 * @param frame          The message.
 * @param size           Size of the message in bytes.
 * @param wanted         The type that the caller can read.
 * @param[out] content   Start of the content.
 * @param[out] contentSize  Size of the content in bytes, without the signature.
 * @return CodecResult::Ok, TooShort, TooLong, UnknownType or WrongType.
 */
CodecResult findContent(const uint8_t* frame, size_t size, MessageType wanted,
                        const uint8_t*& content, size_t& contentSize) {
  MessageType type = MessageType::Status;
  Layout layout = Layout();
  const CodecResult result = checkFrame(frame, size, type, layout);
  if (result != CodecResult::Ok) {
    return result;
  }
  if (type != wanted) {
    return CodecResult::WrongType;
  }
  const size_t header = headerBytes(layout.scope);
  content = frame + header;
  contentSize = size - header - kTagBytes;
  return CodecResult::Ok;
}

/**
 * @brief Tells if a channel number is allowed.
 * @param channel  Channel number.
 * @return true for 1 to kMaxChannel.
 */
bool validChannel(uint8_t channel) {
  return channel >= 1 && channel <= kMaxChannel;
}

/**
 * @brief Writes the verType byte.
 * @param writer  Where to write.
 * @param type    Type of the message.
 */
void writeVerType(ByteWriter& writer, MessageType type) {
  writer.u8(static_cast<uint8_t>((static_cast<unsigned>(kProtocolVersion) << kTypeBits) |
                                 static_cast<unsigned>(type)));
}

/**
 * @brief Writes the header of an end-to-end message.
 * @param writer  Where to write.
 * @param type    Type of the message.
 * @param header  Header fields.
 */
void writeHeader(ByteWriter& writer, MessageType type, const EndToEndHeader& header) {
  writer.u32(header.networkId);
  writeVerType(writer, type);
  writer.u8(header.flags);
  writer.u8(header.ttl);
  writer.id(header.origin);
  writer.id(header.destination);
  writer.u32(header.counter);
}

/**
 * @brief Writes the header of a local message.
 * @param writer  Where to write.
 * @param type    Type of the message.
 * @param header  Header fields.
 */
void writeHeader(ByteWriter& writer, MessageType type, const LocalHeader& header) {
  writer.u32(header.networkId);
  writeVerType(writer, type);
  writer.u8(header.flags);
  writer.id(header.sender);
  writer.u32(header.counter);
}

/**
 * @brief Adds room for the signature and stores the final size.
 * @param writer         Writer that already holds the header and the content.
 * @param maxFrameBytes  Largest size that the message type allows.
 * @param[in,out] out    Its size is set on success.
 * @return CodecResult::Ok, TooLong or BufferTooSmall.
 */
CodecResult finish(ByteWriter& writer, size_t maxFrameBytes, FrameBuffer& out) {
  const uint8_t emptyTag[kTagBytes] = {0};
  writer.bytes(emptyTag, sizeof(emptyTag));
  if (!writer.ok()) {
    return CodecResult::BufferTooSmall;
  }
  if (writer.size() > maxFrameBytes) {
    return CodecResult::TooLong;
  }
  out.size = writer.size();
  return CodecResult::Ok;
}

/**
 * @brief Checks the pointer and size of variable data before it is written.
 * @param data           The data.
 * @param size           Size of the data in bytes.
 * @param usedBytes      Size of the rest of the message, with header and signature.
 * @param maxFrameBytes  Largest size that the message type allows.
 * @return CodecResult::Ok, TooLong or InvalidField.
 */
CodecResult checkData(const uint8_t* data, size_t size, size_t usedBytes, size_t maxFrameBytes) {
  if (data == nullptr && size > 0) {
    return CodecResult::InvalidField;
  }
  // Written as a subtraction, so that a huge size cannot overflow the sum.
  return size > maxFrameBytes - usedBytes ? CodecResult::TooLong : CodecResult::Ok;
}

/**
 * @brief Writes a route.
 * @param writer  Where to write.
 * @param route   The route. Its hopCount must be valid.
 */
void writeRoute(ByteWriter& writer, const Route& route) {
  writer.u8(route.hopCount);
  for (size_t i = 0; i < route.hopCount; ++i) {
    writer.id(route.hops[i]);
  }
}

/**
 * @brief Reads a route.
 * @param reader      Where to read.
 * @param[out] route  The route.
 * @return false if the route has too many hops.
 */
bool readRoute(ByteReader& reader, Route& route) {
  route.hopCount = reader.u8();
  if (route.hopCount > kMaxRouteHops) {
    return false;
  }
  for (size_t i = 0; i < route.hopCount; ++i) {
    route.hops[i] = reader.id();
  }
  return true;
}

/**
 * @brief Writes a BEACON or a PROBE_REPLY. They differ only in type and size limit.
 * @param type         MessageType::Beacon or MessageType::ProbeReply.
 * @param maxAckBytes  Most acknowledgement bytes that the type allows.
 * @param header       Header fields.
 * @param message      The content.
 * @param[in,out] out  Where to write.
 * @return CodecResult::Ok, TooLong, InvalidField or BufferTooSmall.
 */
CodecResult writeBeacon(MessageType type, size_t maxAckBytes, const LocalHeader& header,
                        const BeaconMessage& message, FrameBuffer& out) {
  out.size = 0;
  if (message.ackSize > maxAckBytes) {
    return CodecResult::TooLong;
  }
  if (!validChannel(message.channel) || (message.ackBits == nullptr && message.ackSize > 0) ||
      (header.flags & kBeaconRoundMask) > static_cast<uint8_t>(RoundCode::Seconds60)) {
    return CodecResult::InvalidField;
  }
  ByteWriter writer(out.data, out.capacity);
  writeHeader(writer, type, header);
  writer.u8(message.realRoot ? 1 : 0);
  writer.id(message.rootId);
  writer.u32(message.rootSeq);
  writer.u8(message.distance);
  writer.u8(message.channel);
  writer.u8(message.childCount);
  writer.u8(message.indexEpoch);
  writer.id(message.parent);
  writer.bytes(message.ackBits, message.ackSize);
  return finish(writer, kMaxFrameBytesV1, out);
}

}  // namespace

CodecResult inspect(const uint8_t* frame, size_t size, uint32_t networkId, size_t maxFrameBytes,
                    FrameInfo& info) {
  if (frame == nullptr || size < kPrefixBytes) {
    return CodecResult::TooShort;
  }
  ByteReader reader(frame, size);
  if (reader.u32() != networkId) {
    return CodecResult::OtherNetwork;
  }
  if ((reader.u8() >> kTypeBits) != kProtocolVersion) {
    return CodecResult::OtherVersion;
  }
  MessageType type = MessageType::Status;
  Layout layout = Layout();
  const CodecResult result = checkFrame(frame, size, type, layout);
  if (result != CodecResult::Ok) {
    return result;
  }
  if (size > maxFrameBytes) {
    return CodecResult::TooLong;
  }

  info.type = type;
  info.scope = layout.scope;
  info.headerBytes = headerBytes(layout.scope);
  reader.u8();  // flags
  if (layout.scope == MessageScope::EndToEnd) {
    reader.u8();  // ttl
    info.origin = reader.id();
    reader.id();  // destination
  } else {
    info.origin = reader.id();
  }
  info.counter = reader.u32();
  return CodecResult::Ok;
}

bool decrementTtl(uint8_t* frame, size_t size) {
  MessageType type = MessageType::Status;
  Layout layout = Layout();
  if (checkFrame(frame, size, type, layout) != CodecResult::Ok ||
      layout.scope != MessageScope::EndToEnd || frame[kTtlOffset] <= 1) {
    return false;
  }
  frame[kTtlOffset] = static_cast<uint8_t>(frame[kTtlOffset] - 1U);
  return true;
}

MacAddress groupDestination(uint32_t groups) {
  MacAddress destination = MacAddress();
  ByteWriter writer(destination.bytes, sizeof(destination.bytes));
  writer.u8(kGroupMark0);
  writer.u8(kGroupMark1);
  writer.u32(groups);
  return destination;
}

bool readGroupDestination(const MacAddress& destination, uint32_t& groups) {
  ByteReader reader(destination.bytes, sizeof(destination.bytes));
  const uint8_t mark0 = reader.u8();
  const uint8_t mark1 = reader.u8();
  if (mark0 != kGroupMark0 || mark1 != kGroupMark1) {
    return false;
  }
  groups = reader.u32();
  return true;
}

CodecResult decodeHeader(const uint8_t* frame, size_t size, EndToEndHeader& header) {
  MessageType type = MessageType::Status;
  Layout layout = Layout();
  const CodecResult result = checkFrame(frame, size, type, layout);
  if (result != CodecResult::Ok) {
    return result;
  }
  if (layout.scope != MessageScope::EndToEnd) {
    return CodecResult::WrongType;
  }
  ByteReader reader(frame, size);
  header.networkId = reader.u32();
  reader.u8();  // verType, already checked
  header.flags = reader.u8();
  header.ttl = reader.u8();
  header.origin = reader.id();
  header.destination = reader.id();
  header.counter = reader.u32();
  return CodecResult::Ok;
}

CodecResult decodeHeader(const uint8_t* frame, size_t size, LocalHeader& header) {
  MessageType type = MessageType::Status;
  Layout layout = Layout();
  const CodecResult result = checkFrame(frame, size, type, layout);
  if (result != CodecResult::Ok) {
    return result;
  }
  if (layout.scope != MessageScope::Local) {
    return CodecResult::WrongType;
  }
  ByteReader reader(frame, size);
  header.networkId = reader.u32();
  reader.u8();  // verType, already checked
  header.flags = reader.u8();
  header.sender = reader.id();
  header.counter = reader.u32();
  return CodecResult::Ok;
}

CodecResult decode(const uint8_t* frame, size_t size, StatusMessage& message) {
  const uint8_t* content = nullptr;
  size_t contentSize = 0;
  const CodecResult result = findContent(frame, size, MessageType::Status, content, contentSize);
  if (result != CodecResult::Ok) {
    return result;
  }
  ByteReader reader(content, contentSize);
  message.parent = reader.id();
  message.lastGroupCommand = reader.u16();
  message.dataSize = reader.remaining();
  message.data = reader.take(message.dataSize);
  return CodecResult::Ok;
}

CodecResult decode(const uint8_t* frame, size_t size, JoinMessage& message) {
  const uint8_t* content = nullptr;
  size_t contentSize = 0;
  const CodecResult result = findContent(frame, size, MessageType::Join, content, contentSize);
  if (result != CodecResult::Ok) {
    return result;
  }
  ByteReader reader(content, contentSize);
  message.parent = reader.id();
  message.lastGroupCommand = reader.u16();
  message.groups = reader.u32();
  message.capabilities = reader.u16();
  message.startId = reader.u64();
  return CodecResult::Ok;
}

CodecResult decode(const uint8_t* frame, size_t size, CommandMessage& message) {
  const uint8_t* content = nullptr;
  size_t contentSize = 0;
  const CodecResult result = findContent(frame, size, MessageType::Command, content, contentSize);
  if (result != CodecResult::Ok) {
    return result;
  }
  ByteReader reader(content, contentSize);
  CommandMessage found = CommandMessage();
  if (!readRoute(reader, found.route)) {
    return CodecResult::InvalidField;
  }
  found.commandId = reader.u16();
  if (!reader.ok()) {
    return CodecResult::TooShort;
  }
  found.dataSize = reader.remaining();
  found.data = reader.take(found.dataSize);
  message = found;
  return CodecResult::Ok;
}

CodecResult decode(const uint8_t* frame, size_t size, AssignMessage& message) {
  const uint8_t* content = nullptr;
  size_t contentSize = 0;
  const CodecResult result = findContent(frame, size, MessageType::Assign, content, contentSize);
  if (result != CodecResult::Ok) {
    return result;
  }
  ByteReader reader(content, contentSize);
  AssignMessage found = AssignMessage();
  if (!readRoute(reader, found.route)) {
    return CodecResult::InvalidField;
  }
  found.index = reader.u16();
  found.indexEpoch = reader.u8();
  found.startId = reader.u64();
  if (!reader.ok()) {
    return CodecResult::TooShort;
  }
  if (reader.remaining() > 0) {
    return CodecResult::TooLong;
  }
  message = found;
  return CodecResult::Ok;
}

CodecResult decode(const uint8_t* frame, size_t size, CommandAckMessage& message) {
  const uint8_t* content = nullptr;
  size_t contentSize = 0;
  const CodecResult result =
      findContent(frame, size, MessageType::CommandAck, content, contentSize);
  if (result != CodecResult::Ok) {
    return result;
  }
  ByteReader reader(content, contentSize);
  message.commandId = reader.u16();
  return CodecResult::Ok;
}

CodecResult decode(const uint8_t* frame, size_t size, GroupCommandMessage& message) {
  const uint8_t* content = nullptr;
  size_t contentSize = 0;
  CodecResult result = findContent(frame, size, MessageType::GroupCommand, content, contentSize);
  if (result != CodecResult::Ok) {
    return result;
  }
  EndToEndHeader header = EndToEndHeader();
  result = decodeHeader(frame, size, header);
  uint32_t groups = 0;
  if (result != CodecResult::Ok || !readGroupDestination(header.destination, groups)) {
    return CodecResult::InvalidField;
  }
  ByteReader reader(content, contentSize);
  message.commandId = reader.u16();
  message.dataSize = reader.remaining();
  message.data = reader.take(message.dataSize);
  return CodecResult::Ok;
}

CodecResult decode(const uint8_t* frame, size_t size, BetterRootMessage& message) {
  const uint8_t* content = nullptr;
  size_t contentSize = 0;
  const CodecResult result =
      findContent(frame, size, MessageType::BetterRoot, content, contentSize);
  if (result != CodecResult::Ok) {
    return result;
  }
  ByteReader reader(content, contentSize);
  const uint8_t priority = reader.u8();
  BetterRootMessage found = BetterRootMessage();
  found.realRoot = priority == 1;
  found.rootId = reader.id();
  found.rootSeq = reader.u32();
  found.channel = reader.u8();
  if (priority > 1 || !validChannel(found.channel)) {
    return CodecResult::InvalidField;
  }
  message = found;
  return CodecResult::Ok;
}

CodecResult decode(const uint8_t* frame, size_t size, BeaconMessage& message) {
  const uint8_t* content = nullptr;
  size_t contentSize = 0;
  CodecResult result = findContent(frame, size, MessageType::Beacon, content, contentSize);
  if (result == CodecResult::WrongType) {
    result = findContent(frame, size, MessageType::ProbeReply, content, contentSize);
  }
  LocalHeader header = LocalHeader();
  if (result == CodecResult::Ok) {
    result = decodeHeader(frame, size, header);
  }
  if (result != CodecResult::Ok) {
    return result;
  }
  ByteReader reader(content, contentSize);
  const uint8_t priority = reader.u8();
  BeaconMessage found = BeaconMessage();
  found.realRoot = priority == 1;
  found.rootId = reader.id();
  found.rootSeq = reader.u32();
  found.distance = reader.u8();
  found.channel = reader.u8();
  found.childCount = reader.u8();
  found.indexEpoch = reader.u8();
  found.parent = reader.id();
  found.ackSize = reader.remaining();
  found.ackBits = reader.take(found.ackSize);
  if (priority > 1 || !validChannel(found.channel) ||
      (header.flags & kBeaconRoundMask) > static_cast<uint8_t>(RoundCode::Seconds60)) {
    return CodecResult::InvalidField;
  }
  message = found;
  return CodecResult::Ok;
}

CodecResult decode(const uint8_t* frame, size_t size, ChannelMoveMessage& message) {
  const uint8_t* content = nullptr;
  size_t contentSize = 0;
  const CodecResult result =
      findContent(frame, size, MessageType::ChannelMove, content, contentSize);
  if (result != CodecResult::Ok) {
    return result;
  }
  ByteReader reader(content, contentSize);
  ChannelMoveMessage found = ChannelMoveMessage();
  found.channel = reader.u8();
  found.moveSeq = reader.u32();
  found.remainingMs = reader.u16();
  if (!validChannel(found.channel)) {
    return CodecResult::InvalidField;
  }
  message = found;
  return CodecResult::Ok;
}

CodecResult decode(const uint8_t* frame, size_t size, LastNumberMessage& message) {
  const uint8_t* content = nullptr;
  size_t contentSize = 0;
  const CodecResult result =
      findContent(frame, size, MessageType::LastNumber, content, contentSize);
  if (result != CodecResult::Ok) {
    return result;
  }
  ByteReader reader(content, contentSize);
  LastNumberMessage found = LastNumberMessage();
  found.node = reader.id();
  found.seen = reader.u32();
  found.highest = reader.u32();
  if (found.highest <= found.seen) {
    return CodecResult::InvalidField;
  }
  message = found;
  return CodecResult::Ok;
}

CodecResult encode(const EndToEndHeader& header, const StatusMessage& message, FrameBuffer& out) {
  out.size = 0;
  const CodecResult data =
      checkData(message.data, message.dataSize,
                kEndToEndHeaderBytes + kStatusFixedBytes + kTagBytes, kMaxFrameBytesV2);
  if (data != CodecResult::Ok) {
    return data;
  }
  ByteWriter writer(out.data, out.capacity);
  writeHeader(writer, MessageType::Status, header);
  writer.id(message.parent);
  writer.u16(message.lastGroupCommand);
  writer.bytes(message.data, message.dataSize);
  return finish(writer, kMaxFrameBytesV2, out);
}

CodecResult encode(const EndToEndHeader& header, const JoinMessage& message, FrameBuffer& out) {
  out.size = 0;
  ByteWriter writer(out.data, out.capacity);
  writeHeader(writer, MessageType::Join, header);
  writer.id(message.parent);
  writer.u16(message.lastGroupCommand);
  writer.u32(message.groups);
  writer.u16(message.capabilities);
  writer.u64(message.startId);
  return finish(writer, kMaxFrameBytesV1, out);
}

CodecResult encode(const EndToEndHeader& header, const CommandMessage& message, FrameBuffer& out) {
  out.size = 0;
  if (message.route.hopCount > kMaxRouteHops) {
    return CodecResult::InvalidField;
  }
  const size_t used = kEndToEndHeaderBytes + 3 + message.route.hopCount * kMacBytes + kTagBytes;
  const CodecResult data = checkData(message.data, message.dataSize, used, kMaxFrameBytesV1);
  if (data != CodecResult::Ok) {
    return data;
  }
  ByteWriter writer(out.data, out.capacity);
  writeHeader(writer, MessageType::Command, header);
  writeRoute(writer, message.route);
  writer.u16(message.commandId);
  writer.bytes(message.data, message.dataSize);
  return finish(writer, kMaxFrameBytesV1, out);
}

CodecResult encode(const EndToEndHeader& header, const AssignMessage& message, FrameBuffer& out) {
  out.size = 0;
  if (message.route.hopCount > kMaxRouteHops) {
    return CodecResult::InvalidField;
  }
  ByteWriter writer(out.data, out.capacity);
  writeHeader(writer, MessageType::Assign, header);
  writeRoute(writer, message.route);
  writer.u16(message.index);
  writer.u8(message.indexEpoch);
  writer.u64(message.startId);
  return finish(writer, kMaxFrameBytesV1, out);
}

CodecResult encode(const EndToEndHeader& header, const CommandAckMessage& message,
                   FrameBuffer& out) {
  out.size = 0;
  ByteWriter writer(out.data, out.capacity);
  writeHeader(writer, MessageType::CommandAck, header);
  writer.u16(message.commandId);
  return finish(writer, kMaxFrameBytesV1, out);
}

CodecResult encode(const EndToEndHeader& header, const GroupCommandMessage& message,
                   FrameBuffer& out) {
  out.size = 0;
  uint32_t groups = 0;
  if (!readGroupDestination(header.destination, groups)) {
    return CodecResult::InvalidField;
  }
  const CodecResult data = checkData(message.data, message.dataSize,
                                     kEndToEndHeaderBytes + 2 + kTagBytes, kMaxFrameBytesV1);
  if (data != CodecResult::Ok) {
    return data;
  }
  ByteWriter writer(out.data, out.capacity);
  writeHeader(writer, MessageType::GroupCommand, header);
  writer.u16(message.commandId);
  writer.bytes(message.data, message.dataSize);
  return finish(writer, kMaxFrameBytesV1, out);
}

CodecResult encode(const EndToEndHeader& header, const BetterRootMessage& message,
                   FrameBuffer& out) {
  out.size = 0;
  if (!validChannel(message.channel)) {
    return CodecResult::InvalidField;
  }
  ByteWriter writer(out.data, out.capacity);
  writeHeader(writer, MessageType::BetterRoot, header);
  writer.u8(message.realRoot ? 1 : 0);
  writer.id(message.rootId);
  writer.u32(message.rootSeq);
  writer.u8(message.channel);
  return finish(writer, kMaxFrameBytesV1, out);
}

CodecResult encodeBeacon(const LocalHeader& header, const BeaconMessage& message,
                         FrameBuffer& out) {
  return writeBeacon(MessageType::Beacon, kMaxAckBytes, header, message, out);
}

CodecResult encodeProbeReply(const LocalHeader& header, const BeaconMessage& message,
                             FrameBuffer& out) {
  return writeBeacon(MessageType::ProbeReply, 0, header, message, out);
}

CodecResult encode(const LocalHeader& header, const ProbeMessage& message, FrameBuffer& out) {
  static_cast<void>(message);
  out.size = 0;
  ByteWriter writer(out.data, out.capacity);
  writeHeader(writer, MessageType::Probe, header);
  return finish(writer, kMaxFrameBytesV1, out);
}

CodecResult encode(const LocalHeader& header, const ChannelMoveMessage& message, FrameBuffer& out) {
  out.size = 0;
  if (!validChannel(message.channel)) {
    return CodecResult::InvalidField;
  }
  ByteWriter writer(out.data, out.capacity);
  writeHeader(writer, MessageType::ChannelMove, header);
  writer.u8(message.channel);
  writer.u32(message.moveSeq);
  writer.u16(message.remainingMs);
  return finish(writer, kMaxFrameBytesV1, out);
}

CodecResult encode(const LocalHeader& header, const LastNumberMessage& message, FrameBuffer& out) {
  out.size = 0;
  if (message.highest <= message.seen) {
    return CodecResult::InvalidField;
  }
  ByteWriter writer(out.data, out.capacity);
  writeHeader(writer, MessageType::LastNumber, header);
  writer.id(message.node);
  writer.u32(message.seen);
  writer.u32(message.highest);
  return finish(writer, kMaxFrameBytesV1, out);
}

}  // namespace internal
}  // namespace nowtree
