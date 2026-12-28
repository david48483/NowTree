/**
 * @file MeshCoreSend.cpp
 * @brief Writes messages and gives them to the radio, one at a time.
 *
 * It decides the order: short messages that keep the tree alive go first, and
 * statuses go last.
 */
#include <cstring>

#include "MeshCore.h"

namespace nowtree {
namespace internal {
namespace {

/// This many failed sends in a row mean that the parent is gone. Each of them
/// already has the tries of the radio itself.
constexpr uint8_t kMaxUpFailures = 3;

/// Wait before the next try to the parent. It grows with each failure. It is
/// longer than one look of the root for its router, and with the random part it
/// is shorter than the time at home after the look. So the second try arrives.
constexpr uint32_t kUpRetryMs = 150;

/// Random part of this wait, so that children do not try again together.
constexpr uint32_t kUpRetrySpreadMs = 60;

/// Tries for a message to a child. After that, the root sends it again.
constexpr uint8_t kMaxDownFailures = 3;

/// Wait before the next try to a child.
constexpr uint64_t kDownRetryMs = 100;

/// Wait after the radio did not accept a message.
constexpr uint64_t kRadioErrorMs = 50;

/// Wait after a BETTER_ROOT that nobody confirmed.
constexpr uint64_t kTellRetryMs = 30;

/// A message may take this many hops more than the longest path. The path can
/// change while it travels.
constexpr uint8_t kExtraHops = 2;

/**
 * @brief Turns a round length into its code.
 * @param roundMs  Milliseconds.
 * @return The code for the BEACON flags.
 */
uint8_t roundCode(uint32_t roundMs) {
  switch (roundMs) {
    case 10000:
      return static_cast<uint8_t>(RoundCode::Seconds10);
    case 15000:
      return static_cast<uint8_t>(RoundCode::Seconds15);
    case 30000:
      return static_cast<uint8_t>(RoundCode::Seconds30);
    case 60000:
      return static_cast<uint8_t>(RoundCode::Seconds60);
    default:
      return static_cast<uint8_t>(RoundCode::Seconds5);
  }
}

}  // namespace

FrameBuffer MeshCore::sendBuffer() const {
  return FrameBuffer{sending_, maxFrameBytes_, 0};
}

bool MeshCore::makeHeader(const MacAddress& destination, EndToEndHeader& header) {
  header = EndToEndHeader();
  header.networkId = networkId_;
  header.flags = onBattery_ ? kFlagOnBattery : static_cast<uint8_t>(0);
  header.ttl = static_cast<uint8_t>(settings_.tree.maxHops + kExtraHops);
  header.origin = self_;
  header.destination = destination;
  return counter_.next(header.counter) == Error::Ok;
}

bool MeshCore::makeHeader(uint8_t flags, LocalHeader& header) {
  header = LocalHeader();
  header.networkId = networkId_;
  header.flags = flags;
  header.sender = self_;
  return counter_.next(header.counter) == Error::Ok;
}

bool MeshCore::transmit(size_t size, const MacAddress& to, InFlight kind) {
  const Error error = to.isZero() ? parts_.radio->broadcast(sending_, size)
                                  : parts_.radio->send(to, sending_, size);
  if (error != Error::Ok) {
    ++stats_.failedFrames;
    radioRetryMs_ = parts_.clock->nowMs() + kRadioErrorMs;
    return false;
  }
  ++stats_.sentFrames;
  inFlight_ = kind;
  inFlightTo_ = to;
  return true;
}

bool MeshCore::sealAndSend(const FrameBuffer& frame, const MacAddress& to, InFlight kind) {
  if (security_.seal(frame.data, frame.size) != Error::Ok) {
    radioRetryMs_ = parts_.clock->nowMs() + kRadioErrorMs;
    return false;
  }
  return transmit(frame.size, to, kind);
}

bool MeshCore::sealAndQueue(const FrameBuffer& frame) {
  return security_.seal(frame.data, frame.size) == Error::Ok &&
         up_.push(MacAddress(), frame.data, frame.size);
}

void MeshCore::handleSendDone(bool delivered) {
  if (mode_ == Mode::Stopped || inFlight_ == InFlight::Nothing) {
    return;
  }
  const InFlight kind = inFlight_;
  const uint64_t now = parts_.clock->nowMs();
  inFlight_ = InFlight::Nothing;
  if (!delivered) {
    ++stats_.failedFrames;
  }
  neighbors_.sent(inFlightTo_, delivered);
  const bool isParent = inFlightTo_ == tree_.parent();
  switch (kind) {
    case InFlight::ToParent:
      if (delivered) {
        up_.pop();
      }
      if (!isParent) {
        break;  // The parent changed while the message was in the air.
      }
      if (delivered) {
        upFailures_ = 0;
        tree_.parentAnswered(now);
        break;
      }
      ++upFailures_;
      upMs_ = soon(now + static_cast<uint64_t>(upFailures_) * kUpRetryMs, kUpRetrySpreadMs);
      if (upFailures_ >= kMaxUpFailures) {
        upFailures_ = 0;
        applyChange(tree_.leaveParent(DiagnosticReason::SendFailed, now), now);
      }
      break;
    case InFlight::ParentProbe:
      if (delivered && isParent) {
        tree_.parentAnswered(now);
      }
      break;
    case InFlight::Down:
      ++downFailures_;
      if (delivered || downFailures_ >= kMaxDownFailures) {
        down_.pop();
        downFailures_ = 0;
      } else {
        downMs_ = now + kDownRetryMs;
      }
      break;
    case InFlight::Tell:
      if (delivered) {
        tellChannels_ = static_cast<uint16_t>(tellChannels_ & ~(1U << visited_));
      }
      stepMs_ = delivered ? now : now + kTellRetryMs;
      break;
    case InFlight::Other:
    case InFlight::Nothing:
      break;
  }
  work(now);
}

void MeshCore::sendNext(uint64_t now) {
  if (moving_ && moveRepeats_ > 0 && now >= moveRepeatMs_) {
    --moveRepeats_;
    moveRepeatMs_ = soon(now + kMoveSpreadMs / 3, kMoveSpreadMs);
    if (sendChannelMove(now)) {
      return;
    }
  }
  if (wantsParentProbe_) {
    wantsParentProbe_ = false;
    if (!tree_.parent().isZero() && sendProbe(tree_.parent(), InFlight::ParentProbe)) {
      return;
    }
  }
  for (PendingNumber& number : numbers_) {
    if (!number.to.isZero() && number.doneMs == 0 && now >= number.dueMs) {
      number.doneMs = now;
      if (sendLastNumber(number)) {
        return;
      }
    }
  }
  for (PendingReply& reply : replies_) {
    if (!reply.to.isZero() && reply.doneMs == 0 && now >= reply.dueMs) {
      reply.doneMs = now;
      if (sendProbeReply(reply.to)) {
        return;
      }
    }
  }
  if (now >= beaconMs_) {
    // Without news from the parent, neighbors still must hear that we are here.
    // A leader has its own life sign for this.
    beaconMs_ = tree_.leads() ? kNever : now + roundMs_ + 2ULL * spreadMs();
    if (sendBeacon()) {
      return;
    }
  }
  if (down_.count() > 0 && now >= downMs_ && sendDown()) {
    return;
  }
  if (settings_.isRoot && tree_.leads() && sendAsRoot(now)) {
    return;
  }
  if (up_.count() > 0 && !tree_.leads() && tree_.hasPath() && now >= upMs_) {
    static_cast<void>(sendUp());
  }
}

uint8_t MeshCore::describe(BeaconMessage& message) const {
  const size_t children = neighbors_.childCount();
  message = BeaconMessage();
  message.realRoot = tree_.root().real;
  message.rootId = tree_.root().id;
  message.rootSeq = tree_.root().seq;
  message.distance = tree_.distance();
  message.channel = home_;
  message.childCount = static_cast<uint8_t>(children);
  message.parent = tree_.parent();
  if (settings_.isRoot && tree_.leads()) {
    message.indexEpoch = registry_.epoch();
  }
  uint8_t flags = roundCode(roundMs_);
  if (onBattery_) {
    flags = static_cast<uint8_t>(flags | kBeaconFlagOnBattery);
  }
  if (pathIsLarge()) {
    flags = static_cast<uint8_t>(flags | kBeaconFlagLargeMessages);
  }
  return flags;
}

bool MeshCore::sendBeacon() {
  BeaconMessage message = BeaconMessage();
  const uint8_t flags = describe(message);
  uint8_t bits[kMaxAckBytes] = {0};
  if (settings_.isRoot && tree_.leads()) {
    message.ackBits = bits;
    message.ackSize = registry_.writeAckBits(bits);
  } else if (tree_.isConnected()) {
    message.indexEpoch = parentEpoch_;
    message.ackBits = parentAcks_;
    message.ackSize = parentAckSize_;
  }
  LocalHeader header = LocalHeader();
  FrameBuffer frame = sendBuffer();
  return makeHeader(flags, header) && encodeBeacon(header, message, frame) == CodecResult::Ok &&
         sealAndSend(frame, MacAddress(), InFlight::Other);
}

bool MeshCore::sendProbeReply(const MacAddress& to) {
  BeaconMessage message = BeaconMessage();
  const uint8_t flags = describe(message);
  if (!tree_.leads() && tree_.isConnected()) {
    message.indexEpoch = parentEpoch_;
  }
  LocalHeader header = LocalHeader();
  FrameBuffer frame = sendBuffer();
  return makeHeader(flags, header) && encodeProbeReply(header, message, frame) == CodecResult::Ok &&
         sealAndSend(frame, to, InFlight::Other);
}

bool MeshCore::sendLastNumber(const PendingNumber& number) {
  LastNumberMessage message = LastNumberMessage();
  message.node = number.node;
  message.seen = number.seen;
  message.highest = guard_.highest(number.node);
  LocalHeader header = LocalHeader();
  FrameBuffer frame = sendBuffer();
  // The root can forget the node before this. Then there is nothing to tell.
  return message.highest > message.seen && makeHeader(0, header) &&
         encode(header, message, frame) == CodecResult::Ok &&
         sealAndSend(frame, number.to, InFlight::Other);
}

bool MeshCore::sendProbe(const MacAddress& to, InFlight kind) {
  LocalHeader header = LocalHeader();
  FrameBuffer frame = sendBuffer();
  return makeHeader(0, header) && encode(header, ProbeMessage(), frame) == CodecResult::Ok &&
         sealAndSend(frame, to, kind);
}

bool MeshCore::sendChannelMove(uint64_t now) {
  ChannelMoveMessage message = ChannelMoveMessage();
  message.channel = moveChannel_;
  message.moveSeq = moveSeq_;
  message.remainingMs = static_cast<uint16_t>(moveMs_ > now ? moveMs_ - now : 0);
  LocalHeader header = LocalHeader();
  FrameBuffer frame = sendBuffer();
  return makeHeader(0, header) && encode(header, message, frame) == CodecResult::Ok &&
         sealAndSend(frame, MacAddress(), InFlight::Other);
}

bool MeshCore::sendTell(const MacAddress& to) {
  BetterRootMessage message = BetterRootMessage();
  message.realRoot = tellRoot_.real;
  message.rootId = tellRoot_.id;
  message.rootSeq = tellRoot_.seq;
  message.channel = tellChannel_;
  EndToEndHeader header = EndToEndHeader();
  FrameBuffer frame = sendBuffer();
  return makeHeader(MacAddress(), header) && encode(header, message, frame) == CodecResult::Ok &&
         sealAndSend(frame, to, InFlight::Tell);
}

bool MeshCore::sendDown() {
  MacAddress to = MacAddress();
  const size_t size = down_.front(to, sending_, maxFrameBytes_);
  if (size == 0) {
    down_.pop();
    return false;
  }
  return transmit(size, to, InFlight::Down);
}

bool MeshCore::sendUp() {
  MacAddress ignored = MacAddress();
  const size_t size = up_.front(ignored, sending_, maxFrameBytes_);
  if (size == 0 || (size > kMaxFrameBytesV1 && !pathIsLarge())) {
    // The path changed after the message was queued. A V1 board could cut it.
    up_.pop();
    if (size > 0) {
      reportSmallPath();
    }
    upMs_ = parts_.clock->nowMs() + 1;
    return false;
  }
  return transmit(size, tree_.parent(), InFlight::ToParent);
}

void MeshCore::queueStatus(uint64_t now) {
  StatusMessage message = StatusMessage();
  message.parent = tree_.parent();
  message.lastGroupCommand = lastGroupCommand_;
  message.data = status_;
  message.dataSize = statusSize_;
  if (statusSize_ > kMaxStatusBytesV1 && !pathIsLarge()) {
    // The root still hears that this node is alive.
    message.dataSize = 0;
    reportSmallPath();
  }
  EndToEndHeader header = EndToEndHeader();
  if (!makeHeader(MacAddress(), header)) {
    return;
  }
  if (statusBit_) {
    header.flags = static_cast<uint8_t>(header.flags | kFlagStatusBit);
  }
  FrameBuffer frame = sendBuffer();
  if (encode(header, message, frame) != CodecResult::Ok || !sealAndQueue(frame)) {
    return;  // The queue is full. The next round has a newer status anyway.
  }
  ++statusCount_;
  waitsForAck_ = true;
  // An answer comes down one hop at a time. Without it, the root may not know
  // our index any more.
  ++missingAcks_;
  if (hasIndex_ && missingAcks_ > settings_.tree.missedRounds + tree_.distance() + 1) {
    missingAcks_ = 0;
    joinTries_ = 0;
    setEarlier(joinMs_, soon(now, spreadMs()));
  }
}

void MeshCore::queueJoin() {
  JoinMessage message = JoinMessage();
  message.parent = tree_.parent();
  message.lastGroupCommand = lastGroupCommand_;
  message.groups = groups_;
  message.startId = startId_;
  message.capabilities =
      settings_.largeMessages ? kCapabilityLargeMessages : static_cast<uint16_t>(0);
  EndToEndHeader header = EndToEndHeader();
  FrameBuffer frame = sendBuffer();
  if (makeHeader(MacAddress(), header) && encode(header, message, frame) == CodecResult::Ok) {
    static_cast<void>(sealAndQueue(frame));
  }
}

void MeshCore::queueCommandAck(uint16_t commandId) {
  CommandAckMessage message = CommandAckMessage();
  message.commandId = commandId;
  EndToEndHeader header = EndToEndHeader();
  FrameBuffer frame = sendBuffer();
  if (makeHeader(MacAddress(), header) && encode(header, message, frame) == CodecResult::Ok) {
    static_cast<void>(sealAndQueue(frame));
  }
}

void MeshCore::queueBetterRoot(const RootInfo& root, uint8_t channel) {
  BetterRootMessage message = BetterRootMessage();
  message.realRoot = root.real;
  message.rootId = root.id;
  message.rootSeq = root.seq;
  message.channel = channel;
  EndToEndHeader header = EndToEndHeader();
  FrameBuffer frame = sendBuffer();
  if (makeHeader(MacAddress(), header) && encode(header, message, frame) == CodecResult::Ok) {
    static_cast<void>(sealAndQueue(frame));
  }
}

}  // namespace internal
}  // namespace nowtree
