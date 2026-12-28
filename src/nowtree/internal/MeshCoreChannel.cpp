/**
 * @file MeshCoreChannel.cpp
 * @brief Scans, moves to another channel, and brings separate islands together.
 *
 * The rules are in docs/PROTOCOL.md, section "Channels". The search for the
 * router is in MeshCoreRoot.cpp.
 */
#include "MeshCore.h"

namespace nowtree {
namespace internal {
namespace {

/// A scan sends its second PROBE after this time.
constexpr uint64_t kSecondProbeMs = 25;

/// Then it listens for this time, and goes to the next channel.
constexpr uint64_t kListenMs = 35;

/// Copies of a BETTER_ROOT for one island.
constexpr uint8_t kTellTries = 3;

/// Messages of a new root on each channel: BEACON and CHANNEL_MOVE, three times.
constexpr uint8_t kAnnounceSteps = 6;

/// Time between them, so that one disturbance does not hit all.
constexpr uint64_t kAnnounceGapMs = 12;

/// Length of the countdown. It must be enough for all hops, with lost messages.
constexpr uint64_t kCountdownMs = 3000;

/// Boards do not move at exactly the same moment. So nobody sends to its parent
/// right after a move.
constexpr uint64_t kAfterMoveMs = 200;

}  // namespace

void MeshCore::tune(uint8_t channel) {
  if (parts_.radio->channel() != channel) {
    static_cast<void>(parts_.radio->setChannel(channel));
  }
}

void MeshCore::stepMode(uint64_t now) {
  if (inFlight_ != InFlight::Nothing || now < stepMs_) {
    return;
  }
  switch (mode_) {
    case Mode::RouterBoot:
      stepRouterBoot(now);
      break;
    case Mode::Scanning:
      stepScan(now);
      break;
    case Mode::Telling:
      stepTelling(now);
      break;
    case Mode::Announcing:
      stepAnnouncing(now);
      break;
    case Mode::Stopped:
    case Mode::Active:
      break;
  }
}

void MeshCore::startScan(uint16_t channels, uint64_t now) {
  scan_.start(channels);
  scanMs_ = kNever;
  heardWeakSignal_ = false;
  mode_ = Mode::Scanning;
  awayMs_ = now;
  step_ = 0;
  stepMs_ = now;
}

void MeshCore::stepScan(uint64_t now) {
  if (step_ == 0) {
    const uint8_t channel = scan_.nextChannel();
    if (channel == 0) {
      finishScan(now);
      return;
    }
    tune(channel);
    step_ = 1;
    stepMs_ = now + kSecondProbeMs;
  } else {
    step_ = 0;
    stepMs_ = now + kListenMs;
  }
  static_cast<void>(sendProbe(MacAddress(), InFlight::Other));
}

void MeshCore::noteDisconnect() {
  if (heardWeakSignal_) {
    lastDisconnect_ = DisconnectReason::WeakSignal;
  } else if (heardOtherVersion_) {
    lastDisconnect_ = DisconnectReason::WrongProtocolVersion;
  } else if (heardOtherNetwork_) {
    lastDisconnect_ = DisconnectReason::OtherNetworkOnly;
  } else {
    lastDisconnect_ = DisconnectReason::NoAnswer;
  }
}

void MeshCore::finishScan(uint64_t now) {
  uint8_t bestChannel = 0;
  for (uint8_t channel = 1; channel <= kMaxChannel; ++channel) {
    const Neighbor* found = scan_.at(channel);
    const bool isUseful = found != nullptr &&
                          (tree_.isNews(found->root, now) || (found->root.id == tree_.root().id &&
                                                              found->root.seq > tree_.root().seq));
    if (isUseful &&
        (bestChannel == 0 || ChannelScan::isBetter(found->root, scan_.at(bestChannel)->root))) {
      bestChannel = channel;
    }
  }
  if (settings_.isRoot && isBoot_) {
    // A new root does not join an island. It calls all of them to one channel.
    startAnnouncing(bestChannel == 0 ? home_ : bestChannel, DiagnosticReason::FoundByScan, now);
    return;
  }

  targetChannel_ = home_;
  targetReason_ = DiagnosticReason::FoundByScan;
  moveIsland_ = false;
  tellRoot_ = tree_.root();
  tellChannel_ = home_;
  tellChannels_ = 0;
  if (bestChannel != 0 &&
      (isBoot_ || ChannelScan::isBetter(scan_.at(bestChannel)->root, tree_.root()))) {
    targetChannel_ = bestChannel;
    tellRoot_ = scan_.at(bestChannel)->root;
    tellChannel_ = bestChannel;
    moveIsland_ = tree_.leads() && neighbors_.childCount() > 0;
  } else if (bestChannel == 0) {
    noteDisconnect();
  }
  // A board that lost its parent knows only old news, so it does not tell them.
  if (targetChannel_ != home_ || tree_.leads()) {
    for (uint8_t channel = 1; channel <= kMaxChannel; ++channel) {
      const Neighbor* found = scan_.at(channel);
      if (found != nullptr && channel != tellChannel_ && isBetterRoot(tellRoot_, found->root)) {
        tellChannels_ = static_cast<uint16_t>(tellChannels_ | 1U << channel);
      }
    }
  }
  mode_ = Mode::Telling;
  visited_ = 0;
  stepMs_ = now;
  stepTelling(now);
}

void MeshCore::stepTelling(uint64_t now) {
  while (tellChannels_ != 0) {
    uint8_t channel = 1;
    while ((tellChannels_ >> channel & 1U) == 0) {
      ++channel;
    }
    if (channel != visited_) {
      visited_ = channel;
      step_ = 0;
      tune(channel);
    }
    if (step_ < kTellTries) {
      ++step_;
      if (!sendTell(scan_.at(channel)->id)) {
        stepMs_ = radioRetryMs_;
      }
      return;
    }
    tellChannels_ = static_cast<uint16_t>(tellChannels_ & ~(1U << channel));
  }
  finishTelling(now);
}

void MeshCore::finishTelling(uint64_t now) {
  if (moveIsland_) {
    // The children must hear the countdown on the old channel.
    tune(home_);
    becomeActive(now);
    startMove(targetChannel_, targetReason_, tellRoot_.id, now);
    work(now);
    return;
  }
  // This board goes first, and does not wait for the islands that it told. It
  // can be their only way to the root.
  if (targetChannel_ != home_) {
    neighbors_.clear();
  }
  tune(targetChannel_);
  changeHome(targetChannel_, targetReason_, tellRoot_.id);
  becomeActive(now);
  const Neighbor* found = scan_.at(targetChannel_);
  if (found != nullptr) {
    Neighbor parent = *found;
    parent.heardMs = now;
    if (neighbors_.hear(parent) != nullptr) {
      applyChange(tree_.heard(parent.id, now), now);
    }
  }
  work(now);
}

void MeshCore::startAnnouncing(uint8_t channel, DiagnosticReason reason, uint64_t now) {
  changeHome(channel, reason, MacAddress());
  uint32_t number = 0;
  if (counter_.next(number) == Error::Ok) {
    tree_.setOwnLifeSign(number);
    moveSeq_ = number;
  }
  moveChannel_ = channel;
  moveMs_ = now + kCountdownMs;
  tellChannels_ = static_cast<uint16_t>(channels_ & ~(1U << channel));
  visited_ = 0;
  mode_ = Mode::Announcing;
  stepMs_ = now;
  stepAnnouncing(now);
}

void MeshCore::stepAnnouncing(uint64_t now) {
  if (visited_ != 0 && step_ == kAnnounceSteps) {
    tellChannels_ = static_cast<uint16_t>(tellChannels_ & ~(1U << visited_));
    visited_ = 0;
  }
  if (visited_ == 0) {
    if (tellChannels_ == 0) {
      tune(home_);
      becomeActive(now);
      work(now);
      return;
    }
    visited_ = 1;
    while ((tellChannels_ >> visited_ & 1U) == 0) {
      ++visited_;
    }
    step_ = 0;
    tune(visited_);
  }
  // The BEACON goes first. It shows who the root is, and then the nodes accept
  // its CHANNEL_MOVE.
  const bool isBeacon = step_ % 2 == 0;
  ++step_;
  stepMs_ = now + kAnnounceGapMs;
  static_cast<void>(isBeacon ? sendBeacon() : sendChannelMove(now));
}

void MeshCore::becomeActive(uint64_t now) {
  mode_ = Mode::Active;
  stepMs_ = kNever;
  radioRetryMs_ = 0;
  upMs_ = now;
  tree_.skipTime(now - awayMs_);
  if (isBoot_) {
    isBoot_ = false;
    startLeading(now);
    if (routerState_ == RouterState::Connecting) {
      connectRouter();
    }
    return;
  }
  if (tree_.leads()) {
    lifeSignMs_ = now;
    planLeaderScan(now);
  } else {
    // Still no way to the root. Soon this board gives up and leads itself.
    scanMs_ = soon(now + 2ULL * roundMs_, roundMs_);
  }
}

void MeshCore::planLeaderScan(uint64_t now) {
  if ((channels_ & ~(1U << home_)) == 0) {
    scanMs_ = kNever;
    return;
  }
  if (scanWaitMs_ == 0) {
    // Often a better leader is on the same channel, and it needs a moment to be
    // heard. If not, look around soon.
    scanMs_ = soon(now + roundMs_, roundMs_);
    scanWaitMs_ = 2 * roundMs_;
  } else {
    scanMs_ = soon(now + scanWaitMs_ - scanWaitMs_ / 4, scanWaitMs_ / 2);
    scanWaitMs_ *= 2;
  }
  if (scanWaitMs_ > settings_.scanIntervalMs) {
    scanWaitMs_ = settings_.scanIntervalMs;
  }
}

void MeshCore::startMove(uint8_t channel, DiagnosticReason reason, const MacAddress& root,
                         uint64_t now) {
  uint32_t number = 0;
  if (counter_.next(number) != Error::Ok) {
    return;
  }
  moving_ = true;
  moveChannel_ = channel;
  moveSeq_ = number;
  moveMs_ = now + kCountdownMs;
  moveReason_ = reason;
  moveRoot_ = root;
  moveRepeats_ = kMoveCopies;
  moveRepeatMs_ = now;
}

void MeshCore::finishMove(uint64_t now) {
  moving_ = false;
  moveRepeats_ = 0;
  moveMs_ = now;
  tune(moveChannel_);
  changeHome(moveChannel_, moveReason_, moveRoot_);
  tree_.restartTimers(now);
  upMs_ = now + kAfterMoveMs;
  if (probeParentMs_ != kNever) {
    probeParentMs_ = now + roundMs_ + roundMs_ / 2;
  }
  if (!tree_.leads()) {
    return;
  }
  lifeSignMs_ = now + kAfterMoveMs;
  if (!settings_.isRoot) {
    scanWaitMs_ = 0;
    planLeaderScan(now);
  } else if (routerState_ == RouterState::Moving) {
    connectRouter();
  }
}

}  // namespace internal
}  // namespace nowtree
