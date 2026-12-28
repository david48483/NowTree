/**
 * @file SampleMessages.h
 * @brief One valid message of each type, for the tests.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "nowtree/internal/Codec.h"

namespace samples {

using namespace nowtree;
using namespace nowtree::internal;

constexpr uint32_t kNetworkId = 0x44332211;
constexpr MacAddress kOrigin = {{0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5}};
constexpr MacAddress kParent = {{0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5}};
constexpr MacAddress kRootId = {{0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5}};
constexpr uint32_t kCounter = 0x04030201;
constexpr uint8_t kUserData[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

/// Every type that this version reads and writes.
constexpr MessageType kAllTypes[] = {
    MessageType::Status,     MessageType::Join,         MessageType::Command,
    MessageType::CommandAck, MessageType::GroupCommand, MessageType::BetterRoot,
    MessageType::Assign,     MessageType::Beacon,       MessageType::Probe,
    MessageType::ProbeReply, MessageType::ChannelMove,  MessageType::LastNumber,
};
constexpr size_t kTypeCount = sizeof(kAllTypes) / sizeof(kAllTypes[0]);

inline EndToEndHeader endToEndHeader() {
  EndToEndHeader header = EndToEndHeader();
  header.networkId = kNetworkId;
  header.flags = kFlagStatusBit | kFlagOnBattery;
  header.ttl = 8;
  header.origin = kOrigin;
  header.counter = kCounter;
  return header;
}

inline LocalHeader localHeader() {
  LocalHeader header = LocalHeader();
  header.networkId = kNetworkId;
  header.sender = kOrigin;
  header.counter = kCounter;
  return header;
}

inline Route route(size_t hops) {
  Route result = Route();
  result.hopCount = static_cast<uint8_t>(hops);
  for (size_t i = 0; i < hops && i < kMaxRouteHops; ++i) {
    result.hops[i] = kParent;
    result.hops[i].bytes[5] = static_cast<uint8_t>(i);
  }
  return result;
}

inline BeaconMessage beacon() {
  BeaconMessage message = BeaconMessage();
  message.realRoot = true;
  message.rootId = kRootId;
  message.rootSeq = 0x14131211;
  message.distance = 2;
  message.channel = 6;
  message.childCount = 3;
  message.indexEpoch = 9;
  message.parent = kParent;
  return message;
}

/// Writes one valid message with 16 bytes of user data, 3 hops and 20 nodes.
inline CodecResult write(MessageType type, FrameBuffer& out) {
  EndToEndHeader header = endToEndHeader();
  LocalHeader local = localHeader();
  switch (type) {
    case MessageType::Status: {
      const StatusMessage message = {kParent, 0x2221, kUserData, sizeof(kUserData)};
      return encode(header, message, out);
    }
    case MessageType::Join: {
      const JoinMessage message = {kParent, 0x2221, 0x34333231, 0x4241, 0x9897969594939291};
      return encode(header, message, out);
    }
    case MessageType::Command: {
      const CommandMessage message = {route(3), 0x5251, kUserData, sizeof(kUserData)};
      return encode(header, message, out);
    }
    case MessageType::CommandAck: {
      const CommandAckMessage message = {0x5251};
      return encode(header, message, out);
    }
    case MessageType::GroupCommand: {
      header.destination = groupDestination(0x64636261);
      const GroupCommandMessage message = {0x5251, kUserData, sizeof(kUserData)};
      return encode(header, message, out);
    }
    case MessageType::BetterRoot: {
      const BetterRootMessage message = {true, kRootId, 0x14131211, 11};
      return encode(header, message, out);
    }
    case MessageType::Assign: {
      const AssignMessage message = {route(3), 0x7271, 9, 0x9897969594939291};
      return encode(header, message, out);
    }
    case MessageType::Beacon: {
      BeaconMessage message = beacon();
      message.ackBits = kUserData;
      message.ackSize = 3;
      local.flags = static_cast<uint8_t>(RoundCode::Seconds30) | kBeaconFlagLargeMessages;
      return encodeBeacon(local, message, out);
    }
    case MessageType::Probe:
      return encode(local, ProbeMessage(), out);
    case MessageType::ProbeReply:
      return encodeProbeReply(local, beacon(), out);
    case MessageType::ChannelMove: {
      const ChannelMoveMessage message = {13, 0x84838281, 3000};
      return encode(local, message, out);
    }
    case MessageType::LastNumber: {
      const LastNumberMessage message = {kParent, 0x34333231, 0x84838281};
      return encode(local, message, out);
    }
    default:
      return CodecResult::UnknownType;
  }
}

/// Reads any message and writes it again. The signature is left empty.
inline CodecResult rewrite(const uint8_t* frame, size_t size, FrameBuffer& out) {
  FrameInfo info = FrameInfo();
  EndToEndHeader header = EndToEndHeader();
  LocalHeader local = LocalHeader();
  uint32_t networkId = 0;
  for (size_t i = 0; i < 4 && size >= 4; ++i) {
    networkId |= static_cast<uint32_t>(frame[i]) << (8 * i);
  }
  CodecResult result = inspect(frame, size, networkId, kMaxFrameBytesV2, info);
  if (result != CodecResult::Ok) {
    return result;
  }
  result = info.scope == MessageScope::EndToEnd ? decodeHeader(frame, size, header)
                                                : decodeHeader(frame, size, local);
  if (result != CodecResult::Ok) {
    return result;
  }
  switch (info.type) {
    case MessageType::Status: {
      StatusMessage message = StatusMessage();
      result = decode(frame, size, message);
      return result == CodecResult::Ok ? encode(header, message, out) : result;
    }
    case MessageType::Join: {
      JoinMessage message = JoinMessage();
      result = decode(frame, size, message);
      return result == CodecResult::Ok ? encode(header, message, out) : result;
    }
    case MessageType::Command: {
      CommandMessage message = CommandMessage();
      result = decode(frame, size, message);
      return result == CodecResult::Ok ? encode(header, message, out) : result;
    }
    case MessageType::CommandAck: {
      CommandAckMessage message = CommandAckMessage();
      result = decode(frame, size, message);
      return result == CodecResult::Ok ? encode(header, message, out) : result;
    }
    case MessageType::GroupCommand: {
      GroupCommandMessage message = GroupCommandMessage();
      result = decode(frame, size, message);
      return result == CodecResult::Ok ? encode(header, message, out) : result;
    }
    case MessageType::BetterRoot: {
      BetterRootMessage message = BetterRootMessage();
      result = decode(frame, size, message);
      return result == CodecResult::Ok ? encode(header, message, out) : result;
    }
    case MessageType::Assign: {
      AssignMessage message = AssignMessage();
      result = decode(frame, size, message);
      return result == CodecResult::Ok ? encode(header, message, out) : result;
    }
    case MessageType::Beacon:
    case MessageType::ProbeReply: {
      BeaconMessage message = BeaconMessage();
      result = decode(frame, size, message);
      if (result != CodecResult::Ok) {
        return result;
      }
      return info.type == MessageType::Beacon ? encodeBeacon(local, message, out)
                                              : encodeProbeReply(local, message, out);
    }
    case MessageType::Probe:
      return encode(local, ProbeMessage(), out);
    case MessageType::ChannelMove: {
      ChannelMoveMessage message = ChannelMoveMessage();
      result = decode(frame, size, message);
      return result == CodecResult::Ok ? encode(local, message, out) : result;
    }
    case MessageType::LastNumber: {
      LastNumberMessage message = LastNumberMessage();
      result = decode(frame, size, message);
      return result == CodecResult::Ok ? encode(local, message, out) : result;
    }
    default:
      return CodecResult::UnknownType;
  }
}

}  // namespace samples
