/**
 * @file MeshCoreRoot.cpp
 * @brief What only a root does: nodes, commands and the router.
 */
#include "MeshCore.h"

namespace nowtree {
namespace internal {
namespace {

/// Time at home between two looks for the router, so that nodes can report.
constexpr uint64_t kLookGapMs = 250;

/// Time between the two looks that must agree before the network moves. A
/// router that starts can use one channel for a moment, and then another one.
constexpr uint64_t kConfirmMs = 1000;

/// A look never takes longer than this.
constexpr uint64_t kLookTimeoutMs = 1000;

/// First wait after a search without success. It doubles each time.
constexpr uint32_t kFirstRouterWaitMs = 5000;

/// Longest wait between two searches.
constexpr uint32_t kLongestRouterWaitMs = 60000;

/// Paths to calculate in one step. After a power failure all nodes ask for an
/// index together, and the paths of most of them are not complete yet.
constexpr size_t kRoutesAtOnce = 8;

}  // namespace

// ---- Nodes ----

void MeshCore::receiveAsRoot(const EndToEndHeader& header, MessageType type, const uint8_t* plain,
                             size_t size, uint64_t now) {
  if (type == MessageType::CommandAck) {
    CommandAckMessage ack = CommandAckMessage();
    if (decode(plain, size, ack) == CodecResult::Ok) {
      commands_.confirmed(header.origin, ack.commandId);
    }
    return;
  }
  StatusMessage status = StatusMessage();
  JoinMessage join = JoinMessage();
  const bool isStatus = type == MessageType::Status;
  const CodecResult result = isStatus ? decode(plain, size, status) : decode(plain, size, join);
  if (result != CodecResult::Ok) {
    ++stats_.rejectedFrames;
    return;
  }
  const size_t index = registry_.add(header.origin);
  if (index == NodeRegistry::kNotFound) {
    reject(header.origin, DiagnosticReason::TableFull);
    return;
  }
  RegistryEntry& node = registry_.at(index);
  noteNode(index, header, isStatus ? status.parent : join.parent, now);
  node.lastGroupCommand = isStatus ? status.lastGroupCommand : join.lastGroupCommand;
  commands_.reported(index, node.lastGroupCommand);
  if (!isStatus) {
    registry_.setGroups(index, join.groups);
    node.needsAssign = true;
    node.startId = join.startId;
    // The node starts with 0 after the ASSIGN. So 1 means "nothing arrived yet".
    node.statusBit = true;
    return;
  }
  node.statusBit = (header.flags & kFlagStatusBit) != 0;
  if (status.dataSize > settings_.maxStatusBytes) {
    ++stats_.droppedEvents;
  } else if (status.dataSize > 0) {
    events_.onStatus(header.origin, status.data, status.dataSize);
  }
}

void MeshCore::noteNode(size_t index, const EndToEndHeader& header, const MacAddress& parent,
                        uint64_t now) {
  RegistryEntry& node = registry_.at(index);
  node.parent = parent;
  node.heardMs = now;
  node.heard = true;
  if (!node.online) {
    node.online = true;
    NodeEvent event;
    event.id = node.id;
    event.online = true;
    events_.onNodeState(event);
  }
  const bool onBattery = (header.flags & kFlagOnBattery) != 0;
  if (node.onBattery != onBattery) {
    node.onBattery = onBattery;
    NodePowerEvent event;
    event.id = node.id;
    event.source = onBattery ? PowerSource::Battery : PowerSource::Mains;
    events_.onNodePower(event);
  }
}

void MeshCore::checkNodes(uint64_t now) {
  for (size_t i = 0; i < registry_.size(); ++i) {
    RegistryEntry& node = registry_.at(i);
    if (node.online && now >= node.heardMs + silentAfterMs()) {
      node.online = false;
      NodeEvent event;
      event.id = node.id;
      event.online = false;
      events_.onNodeState(event);
    }
  }
}

Error MeshCore::forgetNode(const MacAddress& id) {
  if (mode_ == Mode::Stopped || !settings_.isRoot) {
    return Error::NotRunning;
  }
  const size_t index = registry_.find(id);
  if (id.isZero() || index == NodeRegistry::kNotFound) {
    return Error::UnknownNode;
  }
  registry_.remove(index);
  static_cast<void>(guard_.forget(id));
  return registry_.save();
}

size_t MeshCore::topology(TopologyEntry* nodes, size_t capacity) const {
  if (mode_ == Mode::Stopped || !settings_.isRoot) {
    return 0;
  }
  const uint64_t now = parts_.clock->nowMs();
  size_t count = 0;
  for (size_t i = 0; i < registry_.size(); ++i) {
    const RegistryEntry& node = registry_.at(i);
    if (node.id.isZero()) {
      continue;
    }
    if (count < capacity) {
      TopologyEntry entry;
      Route route = Route();
      entry.id = node.id;
      entry.parent = node.parent;
      entry.groups = node.groups;
      entry.online = node.online;
      entry.powerSource = node.onBattery ? PowerSource::Battery : PowerSource::Mains;
      const uint64_t ageMs = node.heard ? now - node.heardMs : UINT32_MAX;
      entry.statusAgeMs = ageMs > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(ageMs);
      if (registry_.findRoute(i, settings_.tree.maxHops, route)) {
        entry.distance = route.hopCount;
      }
      nodes[count] = entry;
    }
    ++count;
  }
  return count;
}

// ---- Commands ----

Error MeshCore::checkCommand(const void* data, size_t size) const {
  if (mode_ == Mode::Stopped || !settings_.isRoot || !tree_.leads()) {
    return Error::NotRunning;
  }
  if (data == nullptr || size == 0) {
    return Error::InvalidArgument;
  }
  return size > kMaxCommandBytes ? Error::PayloadTooLarge : Error::Ok;
}

bool MeshCore::makeCommandId(uint16_t& commandId) {
  // Our message number never goes back, also not after a restart. So a node
  // never mixes up a new command with one from before the restart.
  uint32_t number = 0;
  do {
    if (counter_.next(number) != Error::Ok) {
      return false;
    }
    commandId = static_cast<uint16_t>(number & 0xFFFFU);
  } while (commandId == 0);
  return true;
}

Error MeshCore::sendCommand(const MacAddress& id, const void* data, size_t size, uint32_t& handle) {
  Error error = checkCommand(data, size);
  if (error != Error::Ok) {
    return error;
  }
  if (id.isZero() || registry_.find(id) == NodeRegistry::kNotFound) {
    return Error::UnknownNode;
  }
  uint16_t commandId = 0;
  if (!makeCommandId(commandId)) {
    return Error::QueueFull;
  }
  const uint64_t now = parts_.clock->nowMs();
  error =
      commands_.add(id, kNoGroups, static_cast<const uint8_t*>(data), size, commandId, now, handle);
  work(now);
  return error;
}

Error MeshCore::sendGroupCommand(GroupMask groups, const void* data, size_t size,
                                 uint32_t& handle) {
  Error error = checkCommand(data, size);
  if (error != Error::Ok) {
    return error;
  }
  if (groups == kNoGroups) {
    return Error::InvalidArgument;
  }
  uint16_t commandId = 0;
  if (!makeCommandId(commandId)) {
    return Error::QueueFull;
  }
  const uint64_t now = parts_.clock->nowMs();
  error = commands_.add(MacAddress(), groups, static_cast<const uint8_t*>(data), size, commandId,
                        now, handle);
  work(now);
  return error;
}

bool MeshCore::sendAsRoot(uint64_t now) {
  if (sendAssign()) {
    return true;
  }
  CommandToSend command = CommandToSend();
  if (now < commands_.nextMs() || !commands_.next(now, command)) {
    return false;
  }
  EndToEndHeader header = EndToEndHeader();
  FrameBuffer frame = sendBuffer();
  if (command.toEveryone) {
    GroupCommandMessage message = GroupCommandMessage();
    message.commandId = command.commandId;
    message.data = command.data;
    message.dataSize = command.size;
    return makeHeader(groupDestination(command.groups), header) &&
           encode(header, message, frame) == CodecResult::Ok &&
           sealAndSend(frame, MacAddress(), InFlight::Other);
  }
  CommandMessage message = CommandMessage();
  message.route = command.route;
  message.commandId = command.commandId;
  message.data = command.data;
  message.dataSize = command.size;
  const MacAddress& target = command.route.hops[command.route.hopCount - 1];
  return makeHeader(command.groups == kNoGroups ? target : groupDestination(command.groups),
                    header) &&
         encode(header, message, frame) == CodecResult::Ok &&
         sealAndSend(frame, command.route.hops[0], InFlight::Other);
}

bool MeshCore::sendAssign() {
  size_t routes = 0;
  for (size_t i = 0; i < registry_.size() && routes < kRoutesAtOnce; ++i) {
    nextAssign_ = nextAssign_ + 1 < registry_.size() ? nextAssign_ + 1 : 0;
    RegistryEntry& node = registry_.at(nextAssign_);
    if (!node.needsAssign) {
      continue;
    }
    ++routes;
    AssignMessage message = AssignMessage();
    if (!registry_.findRoute(nextAssign_, settings_.tree.maxHops, message.route)) {
      continue;  // A node on the path did not report yet. Its message brings us back here.
    }
    // The node asks again if this message gets lost, so it needs no answer.
    node.needsAssign = false;
    if (registry_.save() != Error::Ok) {
      return false;
    }
    message.index = static_cast<uint16_t>(nextAssign_);
    message.indexEpoch = registry_.epoch();
    message.startId = node.startId;
    EndToEndHeader header = EndToEndHeader();
    FrameBuffer frame = sendBuffer();
    return makeHeader(node.id, header) && encode(header, message, frame) == CodecResult::Ok &&
           sealAndSend(frame, message.route.hops[0], InFlight::Other);
  }
  return false;
}

// ---- Router ----

void MeshCore::searchRouter(uint64_t firstMs) {
  routerState_ = RouterState::Searching;
  routerChannels_ = channels_;
  routerMs_ = firstMs;
  stepMs_ = mode_ == Mode::RouterBoot ? firstMs : stepMs_;
}

void MeshCore::lookForRouter(uint64_t now) {
  if (routerState_ == RouterState::Searching) {
    if (routerChannels_ == 0) {
      routerWaitMs_ = routerWaitMs_ == 0 ? kFirstRouterWaitMs : 2 * routerWaitMs_;
      if (routerWaitMs_ > kLongestRouterWaitMs) {
        routerWaitMs_ = kLongestRouterWaitMs;
      }
      searchRouter(now + routerWaitMs_);
      sendNext(now);
      return;
    }
    // Most of the time the router comes back where it was.
    routerChannel_ = home_;
    if ((routerChannels_ >> home_ & 1U) == 0) {
      routerChannel_ = 1;
      while ((routerChannels_ >> routerChannel_ & 1U) == 0) {
        ++routerChannel_;
      }
    }
    routerChannels_ = static_cast<uint16_t>(routerChannels_ & ~(1U << routerChannel_));
  }
  looking_ = true;
  routerMs_ = now + kLookTimeoutMs;
  router_->lookOn(routerChannel_);
}

void MeshCore::stepRouterBoot(uint64_t now) {
  if (routerChannels_ == 0) {
    // No router. The root still collects the network, and looks again later.
    routerMs_ = now + kFirstRouterWaitMs;
    routerChannels_ = channels_;
    startScan(channels_, now);
    stepScan(now);
    return;
  }
  lookForRouter(now);
}

void MeshCore::routerLookDone(bool found) {
  if (!looking_ || mode_ == Mode::Stopped) {
    return;
  }
  looking_ = false;
  const uint64_t now = parts_.clock->nowMs();
  if (mode_ == Mode::RouterBoot) {
    stepMs_ = now;
    if (found) {
      routerState_ = RouterState::Connecting;
      startAnnouncing(routerChannel_, DiagnosticReason::RouterMoved, now);
    }
    work(now);
    return;
  }
  tune(home_);
  if (routerState_ == RouterState::Confirming) {
    if (found) {
      routerState_ = RouterState::Moving;
      startMove(routerChannel_, DiagnosticReason::RouterMoved, MacAddress(), now);
    } else {
      searchRouter(now + kConfirmMs);
    }
  } else if (!found) {
    routerMs_ = now + kLookGapMs;
  } else if (routerChannel_ == home_) {
    connectRouter();
  } else {
    routerState_ = RouterState::Confirming;
    routerMs_ = now + kConfirmMs;
  }
  work(now);
}

void MeshCore::connectRouter() {
  routerState_ = RouterState::Connecting;
  router_->connect(home_);
}

void MeshCore::routerConnectDone(bool connected) {
  if (routerState_ != RouterState::Connecting || mode_ != Mode::Active) {
    return;
  }
  const uint64_t now = parts_.clock->nowMs();
  if (connected) {
    routerState_ = RouterState::Connected;
    routerWaitMs_ = 0;
    diagnostics_.report(DiagnosticType::RouterFound, DiagnosticReason::None);
  } else {
    routerWaitMs_ = routerWaitMs_ == 0 ? kFirstRouterWaitMs / 4 : 2 * routerWaitMs_;
    if (routerWaitMs_ > kLongestRouterWaitMs) {
      routerWaitMs_ = kLongestRouterWaitMs;
    }
    searchRouter(now + routerWaitMs_);
  }
  work(now);
}

void MeshCore::routerLost() {
  if (routerState_ != RouterState::Connected || mode_ != Mode::Active) {
    return;
  }
  diagnostics_.report(DiagnosticType::RouterLost, DiagnosticReason::None);
  routerWaitMs_ = 0;
  const uint64_t now = parts_.clock->nowMs();
  searchRouter(now);
  work(now);
}

void MeshCore::leaveRouter() {
  if (routerState_ != RouterState::None) {
    router_->disconnect();
    routerState_ = RouterState::None;
    routerMs_ = kNever;
  }
}

}  // namespace internal
}  // namespace nowtree
