/**
 * @file MeshCore.cpp
 * @brief Start, settings, timers and the reaction to changes in the tree.
 *
 * Receiving, sending, channels and the work of a root are in other files.
 */
#include "MeshCore.h"

#include <cstring>
#include <new>

#include "NetworkKeys.h"

namespace nowtree {
namespace internal {
namespace {

/// Name of the saved channel in IStorage.
constexpr char kChannelStorageKey[] = "channel";

/// Neighbors to remember besides the children.
constexpr size_t kExtraNeighbors = 32;

/// Message numbers to remember in a node: 512 nodes and some old leaders. A
/// node does not know how large the network is.
constexpr size_t kNodeSenders = 528;

/// Message numbers to remember in a root, besides its nodes.
constexpr size_t kExtraSenders = 32;

/// Memory for messages to the parent. A node near the root passes on many.
constexpr size_t kUpBytesV1 = 4096;
/// The same with ESP-NOW V2. It holds at least five of the largest messages.
constexpr size_t kUpBytesV2 = 8192;
/// Memory for messages to children. These are only commands.
constexpr size_t kDownBytes = 2048;

/// Time between two reports about the same board that blocks large messages.
constexpr uint64_t kSmallBoardMs = 600000;

/// How many life signs after a longer round still come at the old pace. A node
/// that missed the first one would think that the root is gone.
constexpr uint8_t kQuickRounds = 5;

}  // namespace

MeshCore::MeshCore(const CoreParts& parts, ICoreEvents& events, IRouterLink* router)
    : parts_(parts),
      events_(events),
      router_(router),
      diagnostics_(*parts.clock, events),
      security_(*parts.crypto),
      counter_(*parts.storage, *parts.random),
      tree_(neighbors_, diagnostics_, *parts.random),
      commands_(registry_, events),
      settings_(),
      self_(),
      networkId_(0),
      maxFrameBytes_(0),
      buffers_(nullptr),
      received_(nullptr),
      sending_(nullptr),
      status_(nullptr),
      statusSize_(0),
      groups_(kNoGroups),
      onBattery_(false),
      stats_(),
      lastDisconnect_(DisconnectReason::None),
      heardOtherNetwork_(false),
      heardOtherVersion_(false),
      heardWeakSignal_(false),
      statusCount_(0),
      mode_(Mode::Stopped),
      inFlight_(InFlight::Nothing),
      inFlightTo_(),
      radioRetryMs_(0),
      channels_(0),
      home_(1),
      homeWasSaved_(false),
      roundMs_(5000),
      beaconMs_(kNever),
      lifeSignMs_(kNever),
      statusMs_(kNever),
      joinMs_(kNever),
      probeParentMs_(kNever),
      wantsParentProbe_(false),
      scanMs_(kNever),
      scanWaitMs_(0),
      upMs_(0),
      upFailures_(0),
      parentNumber_(0),
      downMs_(0),
      downFailures_(0),
      replies_(),
      numbers_(),
      hasIndex_(false),
      index_(0),
      indexEpoch_(0),
      indexMs_(0),
      joinTries_(0),
      statusBit_(false),
      waitsForAck_(false),
      missingAcks_(0),
      parentEpoch_(0),
      parentAcks_(),
      parentAckSize_(0),
      startId_(0),
      provenRoot_(),
      lastGroupCommand_(0),
      recentCommands_(),
      nextRecent_(0),
      commandRoot_(),
      oldSenders_(),
      nextOldSender_(0),
      smallBoard_(),
      smallBoardMs_(0),
      stepMs_(kNever),
      awayMs_(0),
      step_(0),
      visited_(0),
      isBoot_(true),
      tellChannels_(0),
      tellRoot_(),
      tellChannel_(0),
      targetChannel_(0),
      targetReason_(DiagnosticReason::None),
      moveIsland_(false),
      moving_(false),
      moveChannel_(0),
      moveSeq_(0),
      moveMs_(0),
      moveRepeats_(0),
      moveRepeatMs_(0),
      moveReason_(DiagnosticReason::None),
      moveRoot_(),
      visitor_(),
      visitorChannel_(0),
      toldLeaderMs_(0),
      routerState_(RouterState::None),
      looking_(false),
      routerMs_(kNever),
      routerChannels_(0),
      routerChannel_(0),
      routerWaitMs_(0),
      nextAssign_(0),
      quickRounds_(0),
      oldRoundMs_(5000) {}

Error MeshCore::begin(const CoreSettings& settings, IRadioListener& listener) {
  if (mode_ != Mode::Stopped) {
    return Error::AlreadyRunning;
  }
  settings_ = settings;
  self_ = parts_.radio->address();
  maxFrameBytes_ = settings.largeMessages ? kMaxFrameBytesV2 : kMaxFrameBytesV1;
  Error error = allocate();
  if (error == Error::Ok) {
    error = loadKey();
  }
  if (error == Error::Ok) {
    error = counter_.begin();
  }
  if (error == Error::Ok) {
    RadioSettings radio;
    radio.networkId = networkId_;
    radio.channel = settings.channel == kAutoChannel ? static_cast<uint8_t>(1) : settings.channel;
    std::memcpy(radio.countryCode, settings.countryCode, sizeof(radio.countryCode));
    radio.txPowerDbm = settings.txPowerDbm;
    radio.maxFrameBytes = maxFrameBytes_;
    error = parts_.radio->begin(radio, listener);
  }
  // The strings of the user can be gone after this function.
  settings_.networkName = "";
  settings_.networkPassword = "";
  if (error != Error::Ok) {
    mode_ = Mode::Scanning;  // So that end() frees everything.
    end();
    return error;
  }

  const uint64_t now = parts_.clock->nowMs();
  channels_ = settings.channel == kAutoChannel ? parts_.radio->allowedChannels()
                                               : static_cast<uint16_t>(1U << settings.channel);
  home_ = parts_.radio->channel();
  // The random numbers of a board are good only while its radio runs.
  startId_ = static_cast<uint64_t>(parts_.random->next()) << 32U;
  startId_ |= parts_.random->next();
  provenRoot_ = MacAddress();
  loadChannel();
  groups_ = settings.groups;
  roundMs_ = static_cast<uint32_t>(settings.round) * 1000U;
  oldRoundMs_ = roundMs_;
  tree_.begin(self_, settings.isRoot, settings.tree, now);
  tree_.setRound(roundMs_);
  commands_.begin(settings.commandRetries, settings.tree.maxHops);
  commands_.setRound(roundMs_);
  isBoot_ = true;
  if (settings.isRoot && settings.hasRouter && router_ != nullptr) {
    mode_ = Mode::RouterBoot;
    searchRouter(now);
  } else {
    startScan(channels_, now);
  }
  work(now);
  return Error::Ok;
}

Error MeshCore::allocate() {
  buffers_ = new (std::nothrow) uint8_t[3 * maxFrameBytes_];
  if (buffers_ == nullptr) {
    return Error::NoMemory;
  }
  received_ = buffers_;
  sending_ = buffers_ + maxFrameBytes_;
  status_ = sending_ + maxFrameBytes_;
  const size_t senders =
      settings_.isRoot ? settings_.maxNodes + kExtraSenders : static_cast<size_t>(kNodeSenders);
  Error error = guard_.begin(senders);
  if (error == Error::Ok) {
    error = neighbors_.begin(self_, settings_.tree.maxChildren + kExtraNeighbors);
  }
  if (error == Error::Ok) {
    error = up_.begin(settings_.largeMessages ? kUpBytesV2 : kUpBytesV1);
  }
  if (error == Error::Ok) {
    error = down_.begin(kDownBytes);
  }
  if (error == Error::Ok && settings_.isRoot) {
    error = registry_.begin(*parts_.storage, *parts_.random, self_, settings_.maxNodes);
  }
  return error;
}

Error MeshCore::loadKey() {
  NetworkKeys keys = NetworkKeys();
  Error error = loadNetworkKeys(*parts_.crypto, *parts_.storage, settings_.networkName,
                                settings_.networkPassword, keys);
  if (error == Error::Ok) {
    networkId_ = keys.networkId;
    error = parts_.crypto->setKey(keys.key);
  }
  keys.wipe();
  return error;
}

void MeshCore::loadChannel() {
  uint8_t saved = 0;
  size_t size = 0;
  const Error error = parts_.storage->read(kChannelStorageKey, &saved, sizeof(saved), size);
  homeWasSaved_ = error == Error::Ok && size == sizeof(saved) && isAllowed(saved);
  if (homeWasSaved_) {
    home_ = saved;
    tune(home_);
  }
}

void MeshCore::changeHome(uint8_t channel, DiagnosticReason reason, const MacAddress& root) {
  if (channel == home_ && homeWasSaved_) {
    return;
  }
  // The first channel of a new board is only a guess, and not a change.
  if (channel != home_ && (homeWasSaved_ || !isBoot_)) {
    diagnostics_.reportChannel(home_, channel, reason, root);
  }
  home_ = channel;
  homeWasSaved_ = true;
  // Without the saved channel the next start only takes longer, so an error
  // does not matter.
  static_cast<void>(parts_.storage->write(kChannelStorageKey, &channel, sizeof(channel)));
}

void MeshCore::end() {
  if (mode_ == Mode::Stopped) {
    return;
  }
  if (router_ != nullptr && routerState_ != RouterState::None) {
    router_->disconnect();
  }
  parts_.radio->end();
  commands_.cancelAll();
  parts_.crypto->clearKey();
  mode_ = Mode::Stopped;
  inFlight_ = InFlight::Nothing;
  looking_ = false;
  moving_ = false;
  routerState_ = RouterState::None;
  routerMs_ = kNever;
  statusSize_ = 0;
  statusCount_ = 0;
  onBattery_ = false;
  hasIndex_ = false;
  stats_ = Stats();
  lastDisconnect_ = DisconnectReason::None;
  lastGroupCommand_ = 0;
  commandRoot_ = MacAddress();
  visitor_ = Neighbor();
  for (PendingReply& reply : replies_) {
    reply = PendingReply();
  }
  for (PendingNumber& number : numbers_) {
    number = PendingNumber();
  }
  delete[] buffers_;
  buffers_ = nullptr;
  guard_.end();
  neighbors_.end();
  registry_.end();
  up_.end();
  down_.end();
  branches_.clear();
}

void MeshCore::setEarlier(uint64_t& timerMs, uint64_t newMs) {
  if (newMs < timerMs) {
    timerMs = newMs;
  }
}

uint64_t MeshCore::soon(uint64_t now, uint32_t spanMs) {
  return now + randomBelow(*parts_.random, spanMs + 1);
}

void MeshCore::handleTimer() {
  if (mode_ != Mode::Stopped) {
    work(parts_.clock->nowMs());
  }
}

void MeshCore::work(uint64_t now) {
  if (looking_) {
    if (now >= routerMs_) {
      // The Wi-Fi part did not answer. Without this, the network would stand still.
      routerLookDone(false);
    }
    return;
  }
  if (mode_ != Mode::Active) {
    stepMode(now);
    return;
  }
  runTimers(now);
  if (inFlight_ != InFlight::Nothing || now < radioRetryMs_) {
    return;
  }
  if (moving_ && now >= moveMs_) {
    finishMove(now);
  }
  if (!moving_ && now >= scanMs_) {
    startScan(static_cast<uint16_t>(channels_ & ~(1U << home_)), now);
    stepMode(now);
    return;
  }
  if (!moving_ && now >= routerMs_ &&
      (routerState_ == RouterState::Searching || routerState_ == RouterState::Confirming)) {
    lookForRouter(now);
    return;
  }
  sendNext(now);
}

uint64_t MeshCore::nextWakeMs() const {
  if (mode_ == Mode::Stopped) {
    return kNever;
  }
  if (looking_) {
    return routerMs_;
  }
  if (mode_ != Mode::Active) {
    return inFlight_ == InFlight::Nothing ? stepMs_ : kNever;
  }

  // These need no radio.
  uint64_t next = tree_.nextCheckMs();
  setEarlier(next, lifeSignMs_);
  setEarlier(next, statusMs_);
  setEarlier(next, joinMs_);
  setEarlier(next, probeParentMs_);
  if (inFlight_ != InFlight::Nothing) {
    return next;  // The end of the send starts all the others.
  }

  setEarlier(next, beaconMs_);
  if (moving_) {
    setEarlier(next, moveMs_);
    if (moveRepeats_ > 0) {
      setEarlier(next, moveRepeatMs_);
    }
  } else {
    setEarlier(next, scanMs_);
    if (routerState_ == RouterState::Searching || routerState_ == RouterState::Confirming) {
      setEarlier(next, routerMs_);
    }
  }
  for (const PendingReply& reply : replies_) {
    if (!reply.to.isZero() && reply.doneMs == 0) {
      setEarlier(next, reply.dueMs);
    }
  }
  for (const PendingNumber& number : numbers_) {
    if (!number.to.isZero() && number.doneMs == 0) {
      setEarlier(next, number.dueMs);
    }
  }
  if (down_.count() > 0) {
    setEarlier(next, downMs_);
  }
  if (up_.count() > 0 && !tree_.leads() && tree_.hasPath()) {
    setEarlier(next, upMs_);
  }
  if (settings_.isRoot && tree_.leads()) {
    setEarlier(next, commands_.nextMs());
  }
  return next < radioRetryMs_ ? radioRetryMs_ : next;
}

void MeshCore::runTimers(uint64_t now) {
  if (now >= tree_.nextCheckMs()) {
    applyChange(tree_.check(now), now);
  }
  if (now >= lifeSignMs_) {
    uint32_t seq = 0;
    if (counter_.next(seq) == Error::Ok) {
      tree_.setOwnLifeSign(seq);
      beaconMs_ = now;
    }
    uint32_t waitMs = roundMs_;
    if (quickRounds_ > 0) {
      --quickRounds_;
      waitMs = oldRoundMs_ < roundMs_ ? oldRoundMs_ : roundMs_;
    }
    // Two leaders that start together must not send together forever.
    lifeSignMs_ = now + waitMs - waitMs / 32 + randomBelow(*parts_.random, waitMs / 16);
    neighbors_.removeOlderThan(now > 4ULL * silentAfterMs() ? now - 4ULL * silentAfterMs() : 0);
    if (settings_.isRoot) {
      checkNodes(now);
    }
  }
  if (now >= probeParentMs_) {
    wantsParentProbe_ = !tree_.parent().isZero();
    probeParentMs_ = wantsParentProbe_ ? now + roundMs_ / 2 : kNever;
  }
  if (now >= statusMs_) {
    statusMs_ += roundMs_ - roundMs_ / 32 + randomBelow(*parts_.random, roundMs_ / 16);
    if (statusMs_ <= now) {
      statusMs_ = now + roundMs_;
    }
    if (tree_.isConnected() && !tree_.leads()) {
      queueStatus(now);
    } else {
      statusMs_ = kNever;  // applyChange() starts it again when there is a root.
    }
  }
  if (now >= joinMs_) {
    if (tree_.isConnected() && !tree_.leads()) {
      queueJoin();
      // The path back can need some rounds, because the nodes on it must join too.
      const uint32_t rounds = joinTries_ < 3 ? 2U << joinTries_ : 16U;
      joinTries_ = static_cast<uint8_t>(joinTries_ < 3 ? joinTries_ + 1 : joinTries_);
      joinMs_ = soon(now + static_cast<uint64_t>(rounds) * roundMs_, roundMs_);
    } else {
      joinMs_ = kNever;
    }
  }
}

void MeshCore::startLeading(uint64_t now) {
  probeParentMs_ = kNever;
  wantsParentProbe_ = false;
  joinMs_ = kNever;
  hasIndex_ = false;
  uint32_t seq = 0;
  if (counter_.next(seq) == Error::Ok) {
    tree_.setOwnLifeSign(seq);
  }
  setEarlier(beaconMs_, soon(now, spreadMs()));
  lifeSignMs_ = now + roundMs_;
  scanMs_ = kNever;
  if (!settings_.isRoot) {
    scanWaitMs_ = 0;
    planLeaderScan(now);
  } else if (settings_.hasRouter && router_ != nullptr && routerState_ == RouterState::None) {
    searchRouter(now);
  }
}

void MeshCore::applyChange(const TreeChange& change, uint64_t now) {
  if (change.root) {
    // Statuses in the queue were meant for the old root.
    if (inFlight_ == InFlight::ToParent) {
      inFlight_ = InFlight::Other;
    }
    up_.clear();
    if (tree_.leads()) {
      startLeading(now);
    } else {
      lifeSignMs_ = kNever;
      scanMs_ = kNever;
      hasIndex_ = false;
      parentEpoch_ = 0;
      parentAckSize_ = 0;
      missingAcks_ = 0;
      joinTries_ = 0;
      joinMs_ = kNever;
      if (settings_.isRoot) {
        leaveRouter();
        commands_.cancelAll();
      }
      if (tree_.root().real && commandRoot_ != tree_.root().id) {
        // Another root counts its commands in another way.
        commandRoot_ = tree_.root().id;
        lastGroupCommand_ = 0;
        for (uint16_t& id : recentCommands_) {
          id = 0;
        }
      }
    }
  }
  if (change.parent) {
    upFailures_ = 0;
    upMs_ = now;
    static_cast<void>(counter_.next(parentNumber_));
    const Neighbor* parent = neighbors_.find(tree_.parent());
    if (parent != nullptr) {
      scanMs_ = kNever;
    } else if (!tree_.leads()) {
      // No way to the root. Neighbors can have a new one after the next life
      // sign. If not, the network may have moved to another channel.
      probeParentMs_ = kNever;
      wantsParentProbe_ = false;
      setEarlier(scanMs_, soon(now + roundMs_, roundMs_ / 2));
    }
  }
  if ((change.root || change.parent) && tree_.isConnected() && !tree_.leads()) {
    // The root builds the path to this node from its STATUS, and gives it an
    // index after its JOIN. The JOIN also tells the new parents about our groups.
    setEarlier(statusMs_, soon(now, spreadMs()));
    if (joinMs_ == kNever) {
      joinMs_ = soon(now, spreadMs());
    }
  }
  if (change.lifeSign && !tree_.leads()) {
    wantsParentProbe_ = false;
    probeParentMs_ = now + roundMs_ + roundMs_ / 2;
  }
  if (change.root || change.distance || change.lifeSign) {
    setEarlier(beaconMs_, soon(now, spreadMs()));
  }
}

void MeshCore::useRound(uint32_t roundMs, uint64_t now) {
  if (roundMs == roundMs_) {
    return;
  }
  roundMs_ = roundMs;
  tree_.setRound(roundMs);
  commands_.setRound(roundMs);
  statusMs_ = soon(now, roundMs);
  if (probeParentMs_ != kNever) {
    probeParentMs_ = now + roundMs + roundMs / 2;
  }
}

bool MeshCore::pathIsLarge() const {
  if (!settings_.largeMessages) {
    return false;
  }
  if (tree_.leads()) {
    return true;
  }
  const Neighbor* parent = neighbors_.find(tree_.parent());
  return parent != nullptr && parent->largeMessages;
}

void MeshCore::reportSmallPath() {
  // The flag of a neighbor is off if it is a V1 board, or if one above it is.
  // So follow the parents up, as long as this board hears them.
  MacAddress small = settings_.largeMessages ? tree_.parent() : self_;
  const Neighbor* board = settings_.largeMessages ? neighbors_.find(small) : nullptr;
  for (size_t hops = 0; board != nullptr && hops < kMaxRouteHops; ++hops) {
    const Neighbor* above = neighbors_.find(board->parent);
    if (above == nullptr || above->largeMessages) {
      break;
    }
    small = above->id;
    board = above;
  }
  const uint64_t now = parts_.clock->nowMs();
  if (small == smallBoard_ && now < smallBoardMs_) {
    return;
  }
  smallBoard_ = small;
  smallBoardMs_ = now + kSmallBoardMs;
  diagnostics_.report(DiagnosticType::LargeStatusBlocked, DiagnosticReason::None, small);
}

Error MeshCore::setStatus(const void* data, size_t size) {
  if (mode_ == Mode::Stopped) {
    return Error::NotRunning;
  }
  if (data == nullptr || size == 0) {
    return Error::InvalidArgument;
  }
  if (size > (settings_.largeMessages ? kMaxStatusBytesV2 : kMaxStatusBytesV1)) {
    return Error::PayloadTooLarge;
  }
  if (size > kMaxStatusBytesV1 && tree_.isConnected() && !pathIsLarge()) {
    reportSmallPath();
    return Error::PayloadTooLarge;
  }
  std::memcpy(status_, data, size);
  statusSize_ = size;
  return Error::Ok;
}

Error MeshCore::setGroups(GroupMask groups) {
  if (mode_ == Mode::Stopped) {
    return Error::NotRunning;
  }
  groups_ = groups;
  if (tree_.isConnected() && !tree_.leads()) {
    joinTries_ = 0;
    joinMs_ = soon(parts_.clock->nowMs(), spreadMs() / 4);
  }
  return Error::Ok;
}

Error MeshCore::setPowerSource(PowerSource source) {
  if (mode_ == Mode::Stopped) {
    return Error::NotRunning;
  }
  if (source != PowerSource::Mains && source != PowerSource::Battery) {
    return Error::InvalidArgument;
  }
  const bool onBattery = source == PowerSource::Battery;
  if (onBattery == onBattery_) {
    return Error::Ok;
  }
  onBattery_ = onBattery;
  diagnostics_.reportPower(source);
  if (mode_ == Mode::Active) {
    // After a power failure all boards do this at the same moment.
    const uint64_t now = parts_.clock->nowMs();
    setEarlier(beaconMs_, soon(now, spreadMs()));
    setEarlier(statusMs_, soon(now, spreadMs()));
  }
  return Error::Ok;
}

Error MeshCore::setRound(Round round) {
  if (mode_ == Mode::Stopped) {
    return Error::NotRunning;
  }
  switch (round) {
    case Round::Seconds5:
    case Round::Seconds10:
    case Round::Seconds15:
    case Round::Seconds30:
    case Round::Seconds60:
      break;
    default:
      return Error::InvalidArgument;
  }
  settings_.round = round;
  if (tree_.leads()) {
    const uint64_t now = parts_.clock->nowMs();
    oldRoundMs_ = roundMs_;
    quickRounds_ = kQuickRounds;
    useRound(static_cast<uint32_t>(round) * 1000U, now);
    if (mode_ == Mode::Active) {
      lifeSignMs_ = now;
    }
  }
  return Error::Ok;
}

NodeState MeshCore::nodeState() const {
  if (mode_ == Mode::Stopped) {
    return NodeState::Stopped;
  }
  if (isBoot_) {
    return NodeState::Searching;
  }
  if (moving_) {
    return NodeState::ChangingChannel;
  }
  return tree_.isConnected() ? NodeState::Connected : NodeState::WithoutRoot;
}

RootState MeshCore::rootState() const {
  if (mode_ == Mode::Stopped) {
    return RootState::Stopped;
  }
  if (isBoot_) {
    return RootState::Starting;
  }
  if (moving_) {
    return RootState::ChangingChannel;
  }
  if (!tree_.leads()) {
    return RootState::Replaced;
  }
  return !settings_.hasRouter || routerState_ == RouterState::Connected ? RootState::Running
                                                                        : RootState::WithoutRouter;
}

}  // namespace internal
}  // namespace nowtree
