/**
 * @file MeshCoreReceive.cpp
 * @brief What a board does with each message that arrives.
 *
 * What only a root does with a message is in MeshCoreRoot.cpp.
 */
#include <cstring>

#include "MeshCore.h"

namespace nowtree {
namespace internal {
namespace {

/// This many old messages in a row mean that the board lost its saved counter.
/// One old message is normal: a copy that took a longer path.
constexpr uint8_t kOldInARow = 3;

/// About this many boards answer a PROBE. More would fill the time in which the
/// new board listens.
constexpr uint32_t kAnswers = 6;

/// Answers to a PROBE are spread over this time.
constexpr uint32_t kAnswerSpreadMs = 20;

/// A board sends two PROBE messages. The second one needs no other answer if
/// the first answer arrived less than this time ago.
constexpr uint64_t kAnsweredMs = 100;

/// Old copies of a CHANNEL_MOVE can arrive for this long after the move.
constexpr uint64_t kOldMoveMs = 10000;

/// A new root sends its CHANNEL_MOVE right after its BEACON. One that comes
/// later is a recorded one.
constexpr uint64_t kVisitMs = 500;

/// Time between two messages to our leader about the same visitor.
constexpr uint64_t kTellLeaderMs = 5000;

/// A working node never sends a number this far below its highest one. Late
/// copies are only a few numbers old.
constexpr uint32_t kLostNumbers = kCounterStep;

/// Neighbors that hear the same group command wait up to this time, so that
/// they do not repeat it together.
constexpr uint32_t kRelaySpreadMs = 50;

/// Our own number may be this much lower than the newest one, when a message
/// comes back. A larger distance means that somebody recorded it earlier.
constexpr uint32_t kLoopNumbers = 64;

/// A node repeats its JOIN after this many rounds, even if nothing changed.
/// Nodes on the way learn its groups from it.
constexpr uint32_t kJoinRefreshRounds = 60;

/**
 * @brief Turns the round code of a BEACON into a time.
 * @param flags  Flags of the BEACON. The code was checked by the codec.
 * @return Milliseconds.
 */
uint32_t roundFromFlags(uint8_t flags) {
  switch (static_cast<RoundCode>(flags & kBeaconRoundMask)) {
    case RoundCode::Seconds5:
      return 5000;
    case RoundCode::Seconds10:
      return 10000;
    case RoundCode::Seconds15:
      return 15000;
    case RoundCode::Seconds30:
      return 30000;
    case RoundCode::Seconds60:
      return 60000;
  }
  return 5000;
}

/**
 * @brief Tells if a message type goes from a node to the root.
 * @param type  The type.
 * @return true for STATUS, JOIN, CMD_ACK and BETTER_ROOT.
 */
bool goesUp(MessageType type) {
  return type == MessageType::Status || type == MessageType::Join ||
         type == MessageType::CommandAck || type == MessageType::BetterRoot;
}

}  // namespace

void MeshCore::reject(const MacAddress& from, DiagnosticReason reason) {
  ++stats_.rejectedFrames;
  diagnostics_.reportRejected(from, reason);
}

bool MeshCore::isFresh(const FrameInfo& info, const MacAddress& from) {
  OldSender* known = nullptr;
  for (OldSender& sender : oldSenders_) {
    if (sender.count > 0 && sender.id == info.origin) {
      known = &sender;
    }
  }
  const ReplayResult result = guard_.accept(info.origin, info.scope, info.counter);
  if (result == ReplayResult::Fresh) {
    if (known != nullptr) {
      *known = OldSender();
    }
    return true;
  }
  if (result == ReplayResult::TableFull) {
    // A node can still pass the message on. The root knows all its nodes, and
    // it decides.
    if (goesUp(info.type) && !tree_.leads()) {
      return true;
    }
    reject(info.origin, DiagnosticReason::TableFull);
    return false;
  }
  if (info.type == MessageType::GroupCommand) {
    return false;  // Every neighbor repeats it, so copies are normal.
  }
  if (known == nullptr) {
    known = &oldSenders_[nextOldSender_];
    nextOldSender_ = (nextOldSender_ + 1) % (sizeof(oldSenders_) / sizeof(oldSenders_[0]));
    *known = OldSender{info.origin, 0};
  }
  ++known->count;
  if (known->count >= kOldInARow) {
    known->count = kOldInARow;
    reject(from, DiagnosticReason::OldCounter);
  } else {
    ++stats_.rejectedFrames;
  }
  return false;
}

void MeshCore::checkLostCounter(const FrameInfo& info, const RadioFrame& frame, uint64_t now) {
  const uint32_t highest = guard_.highest(info.origin);
  if (mode_ != Mode::Active || highest <= kLostNumbers || info.counter >= highest - kLostNumbers) {
    return;
  }
  // Every neighbor hears a broadcast, and a few answers are enough.
  if (frame.broadcast &&
      randomBelow(*parts_.random, static_cast<uint32_t>(neighbors_.count() + 1)) >= kAnswers) {
    return;
  }
  // The message can come over several hops. Then the board before us learns the
  // number, and it tells the next one when it hears the node again.
  planLastNumber(frame.from, info.origin, info.counter,
                 frame.broadcast ? soon(now, kAnswerSpreadMs) : now, now);
}

void MeshCore::planLastNumber(const MacAddress& to, const MacAddress& node, uint32_t seen,
                              uint64_t dueMs, uint64_t now) {
  PendingNumber* place = nullptr;
  for (PendingNumber& number : numbers_) {
    if (number.to == to && number.node == node &&
        (number.doneMs == 0 || now < number.doneMs + kAnsweredMs)) {
      return;
    }
    if (number.to.isZero() || number.doneMs != 0) {
      place = &number;
    }
  }
  if (place != nullptr) {
    *place = PendingNumber{to, node, seen, dueMs, 0};
  }
}

void MeshCore::onLastNumber(const RadioFrame& frame, const uint8_t* plain, uint64_t now) {
  LastNumberMessage message = LastNumberMessage();
  if (decode(plain, frame.size, message) != CodecResult::Ok) {
    ++stats_.rejectedFrames;
    return;
  }
  if (message.node != self_) {
    if (message.highest > kLostNumbers) {
      // Not the full number. A message of a working node can still be on its way.
      guard_.raise(message.node, message.highest - kLostNumbers);
    }
    if (mode_ == Mode::Active && neighbors_.find(message.node) != nullptr) {
      planLastNumber(message.node, message.node, message.seen, now, now);
    }
    return;
  }
  // A recorded answer names a number that we did not use since our start. It
  // could lead us to numbers that we used after it was recorded.
  bool skipped = false;
  if (!counter_.isRecent(message.seen) ||
      counter_.skipPast(message.highest, skipped) != Error::Ok || !skipped) {
    return;
  }
  if (mode_ != Mode::Active) {
    return;
  }
  // Everything that we sent before was dropped, so start again.
  if (tree_.leads()) {
    setEarlier(lifeSignMs_, now);
    return;
  }
  if (inFlight_ == InFlight::ToParent) {
    inFlight_ = InFlight::Other;
  }
  up_.clear();
  joinTries_ = 0;
  if (tree_.isConnected()) {
    setEarlier(joinMs_, now);
  }
  setEarlier(beaconMs_, soon(now, spreadMs()));
}

void MeshCore::handleFrame(const RadioFrame& frame) {
  // While the radio looks for the router or calls nodes, answers are not for us.
  if (mode_ == Mode::Stopped || looking_ || (mode_ != Mode::Active && mode_ != Mode::Scanning)) {
    return;
  }
  FrameInfo info = FrameInfo();
  switch (inspect(frame.data, frame.size, networkId_, maxFrameBytes_, info)) {
    case CodecResult::Ok:
      break;
    case CodecResult::OtherNetwork:
      heardOtherNetwork_ = true;
      return;
    case CodecResult::OtherVersion:
      heardOtherVersion_ = true;
      reject(frame.from, DiagnosticReason::WrongProtocolVersion);
      return;
    case CodecResult::UnknownType:
      return;  // A newer release can have more types.
    default:
      ++stats_.rejectedFrames;
      return;
  }
  bool authentic = false;
  if (security_.open(frame.data, frame.size, info, received_, maxFrameBytes_, authentic) !=
      Error::Ok) {
    ++stats_.rejectedFrames;
    return;
  }
  // A local message is never passed on, so its writer is also its sender.
  if (!authentic || (info.scope == MessageScope::Local && info.origin != frame.from)) {
    reject(frame.from, DiagnosticReason::WrongTag);
    return;
  }

  const uint64_t now = parts_.clock->nowMs();
  if (info.origin == self_) {
    uint32_t newest = 0;
    // A message from before the last change went to another parent. It can still be on
    // its way, and it says nothing about the present one.
    if (mode_ == Mode::Active && goesUp(info.type) && !tree_.leads() &&
        info.counter > parentNumber_ && counter_.next(newest) == Error::Ok &&
        newest - info.counter <= kLoopNumbers) {
      applyChange(tree_.leaveParent(DiagnosticReason::LoopFound, now), now);
      work(now);
    }
    return;
  }
  checkLostCounter(info, frame, now);
  if (!isFresh(info, frame.from)) {
    return;
  }
  ++stats_.receivedFrames;

  if (info.type == MessageType::Beacon || info.type == MessageType::ProbeReply) {
    onBeacon(frame, received_, now);
  } else if (info.type == MessageType::LastNumber) {
    onLastNumber(frame, received_, now);
  } else if (mode_ == Mode::Active) {
    switch (info.type) {
      case MessageType::Probe:
        onProbe(frame, now);
        break;
      case MessageType::ChannelMove:
        onChannelMove(frame, received_, now);
        break;
      case MessageType::Command:
      case MessageType::Assign:
        onRouted(frame, info, received_, now);
        break;
      case MessageType::GroupCommand:
        onGroupCommand(frame, received_, now);
        break;
      default:
        onUpward(frame, info, received_, now);
        break;
    }
  }
  work(now);
}

void MeshCore::onBeacon(const RadioFrame& frame, const uint8_t* plain, uint64_t now) {
  BeaconMessage beacon = BeaconMessage();
  LocalHeader header = LocalHeader();
  if (decode(plain, frame.size, beacon) != CodecResult::Ok ||
      decodeHeader(plain, frame.size, header) != CodecResult::Ok) {
    ++stats_.rejectedFrames;
    return;
  }
  Neighbor news = Neighbor();
  news.id = frame.from;
  news.parent = beacon.parent;
  news.root = RootInfo{beacon.realRoot, beacon.rootId, beacon.rootSeq};
  news.heardMs = now;
  news.rssi = frame.rssi;
  news.distance = beacon.distance;
  news.childCount = beacon.childCount;
  news.onBattery = (header.flags & kBeaconFlagOnBattery) != 0;
  news.largeMessages = (header.flags & kBeaconFlagLargeMessages) != 0;

  if (mode_ == Mode::Scanning) {
    if (frame.rssi < settings_.tree.minRssi) {
      heardWeakSignal_ = true;
    } else if (news.distance != kNoPath && beacon.channel == frame.channel) {
      scan_.heard(frame.channel, news);
    }
    return;
  }
  if (frame.channel != home_) {
    return;  // It arrived just before the radio moved.
  }
  if (beacon.channel != home_) {
    onVisitor(news, beacon.channel, now);
    return;
  }
  if (neighbors_.hear(news) == nullptr) {
    return;
  }
  // The round comes first, because it decides how long to wait for the root.
  const bool isParent = frame.from == tree_.parent();
  if (isParent) {
    useRound(roundFromFlags(header.flags), now);
  }
  applyChange(tree_.heard(frame.from, now), now);
  if (frame.from == tree_.parent()) {
    if (!isParent) {
      useRound(roundFromFlags(header.flags), now);
    }
    onParentBeacon(beacon, now);
  }
}

void MeshCore::onParentBeacon(const BeaconMessage& beacon, uint64_t now) {
  if (!tree_.isConnected() || beacon.indexEpoch == 0) {
    return;
  }
  parentEpoch_ = beacon.indexEpoch;
  if (beacon.ackSize > 0) {  // A PROBE_REPLY has none.
    std::memcpy(parentAcks_, beacon.ackBits, beacon.ackSize);
    parentAckSize_ = beacon.ackSize;
  }
  if (hasIndex_ && beacon.indexEpoch != indexEpoch_) {
    // The root lost its table. Right after an ASSIGN, the parent can still send
    // the old epoch.
    if (now >= indexMs_ + 2ULL * roundMs_) {
      hasIndex_ = false;
      joinTries_ = 0;
      setEarlier(joinMs_, soon(now, spreadMs()));
    }
    return;
  }
  if (!hasIndex_ || !waitsForAck_ || beacon.ackSize * 8 <= index_) {
    return;
  }
  const bool acked = (beacon.ackBits[index_ / 8] >> (index_ % 8) & 1U) != 0;
  if (acked == statusBit_) {
    // Only now the bit can change. If it changed earlier, an old BEACON would
    // look like an answer to the new STATUS.
    statusBit_ = !statusBit_;
    waitsForAck_ = false;
    missingAcks_ = 0;
  }
}

void MeshCore::onVisitor(const Neighbor& neighbor, uint8_t channel, uint64_t now) {
  const bool sameRoot = neighbor.root.id == tree_.root().id;
  if (settings_.channel != kAutoChannel || !isAllowed(channel) ||
      !tree_.isNews(neighbor.root, now) ||
      !(isBetterRoot(neighbor.root, tree_.root()) ||
        (sameRoot && neighbor.root.seq > tree_.root().seq))) {
    return;
  }
  visitor_ = neighbor;
  visitorChannel_ = channel;
  // Its CHANNEL_MOVE follows. If it gets lost, the leader still hears about it.
  if (!tree_.leads() && tree_.hasPath() && now >= toldLeaderMs_) {
    toldLeaderMs_ = now + kTellLeaderMs;
    queueBetterRoot(neighbor.root, channel);
  } else if (tree_.leads()) {
    onBetterRoot(neighbor.root, channel, now);
  }
}

void MeshCore::onBetterRoot(const RootInfo& root, uint8_t channel, uint64_t now) {
  if (moving_ || settings_.channel != kAutoChannel || !isAllowed(channel) || channel == home_ ||
      !isBetterRoot(root, tree_.root()) || !tree_.isNews(root, now)) {
    return;
  }
  startMove(channel, DiagnosticReason::FollowedRoot, root.id, now);
}

void MeshCore::onProbe(const RadioFrame& frame, uint64_t now) {
  if (!tree_.hasPath()) {
    return;
  }
  if (frame.broadcast &&
      randomBelow(*parts_.random, static_cast<uint32_t>(neighbors_.count() + 1)) >= kAnswers) {
    return;
  }
  PendingReply* place = nullptr;
  for (PendingReply& reply : replies_) {
    if (reply.to == frame.from && (reply.doneMs == 0 || now < reply.doneMs + kAnsweredMs) &&
        frame.broadcast) {
      return;
    }
    if (reply.to.isZero() || reply.doneMs != 0) {
      place = &reply;
    }
  }
  if (place != nullptr) {
    // A question to this board alone needs no random wait.
    *place = PendingReply{frame.from, frame.broadcast ? soon(now, kAnswerSpreadMs) : now, 0};
  }
}

void MeshCore::onChannelMove(const RadioFrame& frame, const uint8_t* plain, uint64_t now) {
  ChannelMoveMessage move = ChannelMoveMessage();
  if (decode(plain, frame.size, move) != CodecResult::Ok) {
    ++stats_.rejectedFrames;
    return;
  }
  if (settings_.channel != kAutoChannel || !isAllowed(move.channel) || move.channel == home_) {
    return;
  }
  // Only our own tree may move us, or a better root that visits this channel.
  const Neighbor* sender = neighbors_.find(frame.from);
  const bool visitor = visitor_.id == frame.from && visitorChannel_ == move.channel &&
                       now < visitor_.heardMs + kVisitMs && move.moveSeq >= visitor_.root.seq;
  if (!visitor &&
      (sender == nullptr || sender->root.id != tree_.root().id || !tree_.isNewMove(move.moveSeq))) {
    return;
  }
  // A real root is not moved by others.
  if (tree_.leads() && !visitor) {
    return;
  }
  if (moving_ && (move.moveSeq == moveSeq_ || move.channel == moveChannel_)) {
    return;
  }
  if (!visitor && moveSeq_ != 0 && move.moveSeq <= moveSeq_ && now < moveMs_ + kOldMoveMs) {
    return;
  }
  moving_ = true;
  moveChannel_ = move.channel;
  moveSeq_ = move.moveSeq;
  moveMs_ = now + move.remainingMs;
  moveReason_ = DiagnosticReason::FollowedRoot;
  moveRoot_ = visitor ? visitor_.root.id : tree_.root().id;
  moveRepeats_ = kMoveCopies;
  moveRepeatMs_ = soon(now, kMoveSpreadMs);
}

void MeshCore::onUpward(const RadioFrame& frame, const FrameInfo& info, const uint8_t* plain,
                        uint64_t now) {
  EndToEndHeader header = EndToEndHeader();
  if (decodeHeader(plain, frame.size, header) != CodecResult::Ok) {
    ++stats_.rejectedFrames;
    return;
  }
  if (info.origin == frame.from) {
    StatusMessage status = StatusMessage();
    JoinMessage join = JoinMessage();
    if ((decode(plain, frame.size, status) == CodecResult::Ok && status.parent == self_) ||
        (decode(plain, frame.size, join) == CodecResult::Ok && join.parent == self_)) {
      neighbors_.hearChild(frame.from, frame.rssi, now);
    }
  }
  if (tree_.leads()) {
    BetterRootMessage better = BetterRootMessage();
    if (info.type == MessageType::BetterRoot) {
      if (decode(plain, frame.size, better) == CodecResult::Ok) {
        onBetterRoot(RootInfo{better.realRoot, better.rootId, better.rootSeq}, better.channel, now);
      }
    } else if (settings_.isRoot) {
      receiveAsRoot(header, info.type, plain, frame.size, now);
    }
    return;
  }

  if (info.type == MessageType::Status) {
    branches_.sawStatus(info.origin, now, silentAfterMs());
  } else if (info.type == MessageType::Join) {
    JoinMessage join = JoinMessage();
    if (decode(plain, frame.size, join) == CodecResult::Ok) {
      branches_.sawJoin(info.origin, join.groups, now, silentAfterMs());
    }
  }
  if (frame.size > kMaxFrameBytesV1 && !pathIsLarge()) {
    // The path changed after the node wrote it. A V1 board could cut it.
    reportSmallPath();
    return;
  }
  std::memcpy(sending_, frame.data, frame.size);
  if (decrementTtl(sending_, frame.size)) {
    static_cast<void>(up_.push(MacAddress(), sending_, frame.size));
  }
}

void MeshCore::onRouted(const RadioFrame& frame, const FrameInfo& info, const uint8_t* plain,
                        uint64_t now) {
  CommandMessage command = CommandMessage();
  AssignMessage assign = AssignMessage();
  const bool isCommand = info.type == MessageType::Command;
  const CodecResult result =
      isCommand ? decode(plain, frame.size, command) : decode(plain, frame.size, assign);
  const Route& route = isCommand ? command.route : assign.route;
  EndToEndHeader header = EndToEndHeader();
  if (result != CodecResult::Ok || route.hopCount == 0 ||
      decodeHeader(plain, frame.size, header) != CodecResult::Ok) {
    ++stats_.rejectedFrames;
    return;
  }
  size_t position = 0;
  while (position < route.hopCount && route.hops[position] != self_) {
    ++position;
  }
  if (position == route.hopCount) {
    return;
  }
  if (position + 1 < route.hopCount) {
    std::memcpy(sending_, frame.data, frame.size);
    if (decrementTtl(sending_, frame.size)) {
      static_cast<void>(down_.push(route.hops[position + 1], sending_, frame.size));
    }
    return;
  }

  if (!tree_.root().real || tree_.leads() || info.origin != tree_.root().id) {
    return;  // Only the present root gives commands.
  }
  if (!isCommand) {
    onAssign(assign, now);
    return;
  }
  if (provenRoot_ != info.origin) {
    return;  // It can be a recorded one. The root sends a new one again.
  }
  // A direct copy of a group command has the groups in its destination. The
  // last hop of the route already names this node.
  GroupMask groups = kNoGroups;
  static_cast<void>(readGroupDestination(header.destination, groups));
  if (runCommand(command.commandId, groups, command.data, command.dataSize)) {
    queueCommandAck(command.commandId);
  }
}

void MeshCore::onAssign(const AssignMessage& message, uint64_t now) {
  if (message.startId != startId_) {
    ++stats_.rejectedFrames;  // The answer to a JOIN from before our start, or a recorded one.
    return;
  }
  // Its message number is new too. From now on, the replay guard knows a present
  // number of this root, and drops all commands from before.
  provenRoot_ = tree_.root().id;
  hasIndex_ = true;
  index_ = message.index;
  indexEpoch_ = message.indexEpoch;
  indexMs_ = now;
  joinTries_ = 0;
  missingAcks_ = 0;
  // The root starts with the other value after a JOIN.
  statusBit_ = false;
  waitsForAck_ = false;
  joinMs_ = soon(now + static_cast<uint64_t>(kJoinRefreshRounds) * roundMs_, 10 * roundMs_);
}

void MeshCore::onGroupCommand(const RadioFrame& frame, const uint8_t* plain, uint64_t now) {
  EndToEndHeader header = EndToEndHeader();
  GroupCommandMessage command = GroupCommandMessage();
  GroupMask groups = kNoGroups;
  if (decode(plain, frame.size, command) != CodecResult::Ok ||
      decodeHeader(plain, frame.size, header) != CodecResult::Ok ||
      !readGroupDestination(header.destination, groups)) {
    ++stats_.rejectedFrames;
    return;
  }
  if (tree_.leads() || !tree_.root().real || header.origin != tree_.root().id) {
    return;
  }
  // Without an answer of the root since our start, it can be a recorded one. The
  // root sees that we did not run it, and sends a direct copy.
  if ((groups & groups_) != 0 && provenRoot_ == header.origin) {
    static_cast<void>(runCommand(command.commandId, groups, command.data, command.dataSize));
  }
  if (!branches_.needs(groups, now)) {
    return;
  }
  std::memcpy(sending_, frame.data, frame.size);
  if (decrementTtl(sending_, frame.size)) {
    if (down_.count() == 0) {
      downMs_ = soon(now, kRelaySpreadMs);
    }
    static_cast<void>(down_.push(MacAddress(), sending_, frame.size));
  }
}

bool MeshCore::runCommand(uint16_t commandId, GroupMask groups, const uint8_t* data, size_t size) {
  bool known = false;
  for (const uint16_t id : recentCommands_) {
    known = known || (id == commandId && id != 0);
  }
  if (!known) {
    if (size == 0 || size > kMaxCommandBytes || !events_.onCommand(groups, data, size)) {
      return false;
    }
    recentCommands_[nextRecent_] = commandId;
    nextRecent_ = (nextRecent_ + 1) % (sizeof(recentCommands_) / sizeof(recentCommands_[0]));
  }
  if (groups != kNoGroups) {
    lastGroupCommand_ = commandId;
  }
  return true;
}

}  // namespace internal
}  // namespace nowtree
