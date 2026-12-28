/**
 * @file
 * @brief Implements the radio of one simulated node.
 */
#include "SimRadio.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace nowtree {
namespace sim {

namespace {

/** Bits 1 to 11. Every country allows these channels. */
const uint16_t kChannels1To11 = 0x0FFE;
/** Bits 1 to 13. */
const uint16_t kChannels1To13 = 0x3FFE;
/** Size of the network id at the start of each frame. */
const size_t kNetworkIdBytes = 4;

/**
 * @brief Reads the network id at the start of a frame.
 * @param data  At least 4 bytes, lowest byte first.
 * @return The network id.
 */
uint32_t readNetworkId(const uint8_t* data) {
  return static_cast<uint32_t>(data[0]) | static_cast<uint32_t>(data[1]) << 8 |
         static_cast<uint32_t>(data[2]) << 16 | static_cast<uint32_t>(data[3]) << 24;
}

}  // namespace

MacAddress addressOf(NodeIndex node) {
  // 0x02 means "set by software, for one device".
  const MacAddress address = {{0x02, 0x00, static_cast<uint8_t>(node >> 24),
                               static_cast<uint8_t>(node >> 16), static_cast<uint8_t>(node >> 8),
                               static_cast<uint8_t>(node)}};
  return address;
}

NodeIndex nodeOf(const MacAddress& address) {
  if (address.bytes[0] != 0x02 || address.bytes[1] != 0x00) {
    return kNoNode;
  }
  return static_cast<NodeIndex>(address.bytes[2]) << 24 |
         static_cast<NodeIndex>(address.bytes[3]) << 16 |
         static_cast<NodeIndex>(address.bytes[4]) << 8 | static_cast<NodeIndex>(address.bytes[5]);
}

SimRadio::SimRadio(Medium& medium, const Position& position, size_t maxFrameBytes,
                   ChannelCallback onChannel)
    : medium_(medium),
      boardMaxBytes_(maxFrameBytes),
      onChannel_(std::move(onChannel)),
      node_(medium.addNode(position, 1, maxFrameBytes, *this)),
      listener_(nullptr),
      networkId_(0),
      maxFrameBytes_(0),
      allowedChannels_(0),
      wakeUps_(0) {}

Error SimRadio::begin(const RadioSettings& settings, IRadioListener& listener) {
  if (isRunning()) {
    return Error::RadioFailed;
  }
  if (settings.maxFrameBytes == 0 || settings.maxFrameBytes > boardMaxBytes_) {
    return Error::NotSupported;
  }
  const bool onlyTo11 =
      std::strcmp(settings.countryCode, "01") == 0 || std::strcmp(settings.countryCode, "US") == 0;
  allowedChannels_ = onlyTo11 ? kChannels1To11 : kChannels1To13;
  if (settings.channel > 13 || (allowedChannels_ >> settings.channel & 1) == 0) {
    return Error::NotSupported;
  }
  networkId_ = settings.networkId;
  maxFrameBytes_ = settings.maxFrameBytes;
  listener_ = &listener;
  const uint8_t oldChannel = medium_.channel(node_);
  medium_.setMaxMessageBytes(node_, maxFrameBytes_);
  medium_.setChannel(node_, settings.channel);
  medium_.setPower(node_, true);
  if (oldChannel != settings.channel) {
    onChannel_(oldChannel, settings.channel);
  }
  return Error::Ok;
}

void SimRadio::end() {
  medium_.setPower(node_, false);
  listener_ = nullptr;
}

Error SimRadio::setChannel(uint8_t channel) {
  if (!isRunning()) {
    return Error::NotRunning;
  }
  if (channel > 13 || (allowedChannels_ >> channel & 1) == 0) {
    return Error::InvalidArgument;
  }
  const uint8_t oldChannel = medium_.channel(node_);
  if (!medium_.setChannel(node_, channel)) {
    return Error::RadioFailed;
  }
  if (oldChannel != channel) {
    onChannel_(oldChannel, channel);
  }
  return Error::Ok;
}

uint8_t SimRadio::channel() const {
  return isRunning() ? medium_.channel(node_) : static_cast<uint8_t>(0);
}

Error SimRadio::sendTo(NodeIndex to, const uint8_t* data, size_t size) {
  if (!isRunning()) {
    return Error::NotRunning;
  }
  if (size > maxFrameBytes_) {
    return Error::PayloadTooLarge;
  }
  if (medium_.isSending(node_)) {
    return Error::QueueFull;
  }
  return medium_.send(node_, to, data, size) ? Error::Ok : Error::RadioFailed;
}

Error SimRadio::send(const MacAddress& to, const uint8_t* data, size_t size) {
  return sendTo(nodeOf(to), data, size);
}

Error SimRadio::broadcast(const uint8_t* data, size_t size) {
  return sendTo(kEveryone, data, size);
}

void SimRadio::onReceive(const ReceivedFrame& frame) {
  if (frame.sizeBytes < kNetworkIdBytes || readNetworkId(frame.data) != networkId_) {
    return;
  }
  RadioFrame result = RadioFrame();
  result.from = addressOf(frame.from);
  result.broadcast = frame.isBroadcast;
  result.data = frame.data;
  result.size = frame.sizeBytes;
  result.rssi = static_cast<int8_t>(std::max(-128, std::min(127, frame.rssi)));
  result.channel = medium_.channel(node_);
  ++wakeUps_;
  listener_->onFrame(result);
}

void SimRadio::onSendDone(bool delivered) {
  ++wakeUps_;
  listener_->onSendDone(delivered);
}

}  // namespace sim
}  // namespace nowtree
