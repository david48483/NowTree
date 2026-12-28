/**
 * @file
 * @brief Implements a simulated board with the real network core.
 */
#include "CoreProgram.h"

#include <algorithm>
#include <utility>

#include "SimCrypto.h"

namespace nowtree {
namespace sim {

using internal::kNever;

namespace {

/** Time to look for the router on one channel. It is a guess. */
const uint64_t kLookMs = 120;
/** Time to connect to the router. It is a guess. */
const uint64_t kConnectMs = 300;
/** Time until a missing router is noticed. It is a guess. */
const uint64_t kNoticeLossMs = 2000;
/** Bytes of the number at the start of each status. */
const size_t kIdBytes = 8;

/**
 * @brief Creates the encryption of a board.
 * @param config  How to start the core.
 * @return The encryption.
 */
std::unique_ptr<ICrypto> makeCrypto(const CoreProgramConfig& config) {
  return config.makeCrypto ? config.makeCrypto() : std::unique_ptr<ICrypto>(new SimCrypto());
}

/**
 * @brief Collects the parts of a board for the core.
 * @param host    The board.
 * @param crypto  The encryption.
 * @return The parts.
 */
internal::CoreParts partsOf(NodeHost& host, ICrypto& crypto) {
  internal::CoreParts parts = internal::CoreParts();
  parts.radio = &host.radio();
  parts.storage = &host.storage();
  parts.crypto = &crypto;
  parts.clock = &host.clock();
  parts.random = &host.random();
  return parts;
}

}  // namespace

CoreProgram::CoreProgram(NodeHost& host, const CoreProgramConfig& config,
                         std::shared_ptr<CoreLog> log)
    : host_(host),
      config_(config),
      log_(std::move(log)),
      crypto_(makeCrypto(config)),
      core_(partsOf(host, *crypto_), *this, this),
      startError_(Error::NotRunning),
      statusId_(0),
      statusesSeen_(0),
      statusBytes_(config.statusBytes),
      running_(false),
      lookChannel_(0),
      lookFound_(false),
      connected_(false),
      connectChannel_(0),
      connectedAtMs_(0),
      lookMs_(kNever),
      connectMs_(kNever),
      lostMs_(kNever) {
  log_->program = this;
}

CoreProgram::~CoreProgram() {
  if (connected_) {
    log_->onlineToRouterMs += nowMs() - connectedAtMs_;
  }
  log_->program = nullptr;
}

ProgramFactory CoreProgram::factory(const CoreProgramConfig& config,
                                    const std::shared_ptr<CoreLog>& log) {
  return [config, log](NodeHost& host) {
    return std::unique_ptr<INodeProgram>(new CoreProgram(host, config, log));
  };
}

void CoreProgram::start() {
  // Numbers of statuses must not repeat after a restart.
  uint32_t starts = 0;
  size_t size = 0;
  host_.storage().read("simstarts", &starts, sizeof(starts), size);
  ++starts;
  host_.storage().write("simstarts", &starts, sizeof(starts));
  statusId_ = static_cast<uint64_t>(starts) << 32;

  internal::CoreSettings settings = config_.settings;
  settings.networkName = config_.name.c_str();
  settings.networkPassword = config_.password.c_str();
  running_ = true;
  startError_ = core_.begin(settings, *this);
  running_ = startError_ == Error::Ok;
  if (!running_) {
    return;
  }
  if (host_.onBattery()) {
    core_.setPowerSource(PowerSource::Battery);
  }
  nextStatus();
  afterEvent();
}

void CoreProgram::nextStatus() {
  ++statusId_;
  if (statusBytes_ < kIdBytes) {
    return;
  }
  std::vector<uint8_t> status(statusBytes_, 0);
  for (size_t i = 0; i < kIdBytes; ++i) {
    status[i] = static_cast<uint8_t>(statusId_ >> (8 * i));
  }
  core_.setStatus(status.data(), status.size());
}

void CoreProgram::afterEvent() {
  if (!running_) {
    return;
  }
  host_.reportParent(core_.parent());
  while (statusesSeen_ != core_.statusCount()) {
    ++statusesSeen_;
    host_.reportCreated(statusId_);
    nextStatus();
  }
  const uint64_t next =
      std::min(std::min(core_.nextWakeMs(), lookMs_), std::min(connectMs_, lostMs_));
  if (next == kNever) {
    host_.cancelWake();
  } else {
    host_.wakeAt(next);
  }
}

void CoreProgram::onTimer() {
  ++log_->timerCalls;
  runRouter();
  if (nowMs() >= core_.nextWakeMs()) {
    core_.handleTimer();
  }
  afterEvent();
}

void CoreProgram::onFrame(const RadioFrame& frame) {
  if (log_->tap) {
    log_->tap(frame);
  }
  core_.handleFrame(frame);
  afterEvent();
}

void CoreProgram::onSendDone(bool delivered) {
  core_.handleSendDone(delivered);
  afterEvent();
}

Error CoreProgram::sendCommand(const MacAddress& target, const std::vector<uint8_t>& data,
                               uint32_t& handle) {
  const Error error = core_.sendCommand(target, data.data(), data.size(), handle);
  afterEvent();
  return error;
}

Error CoreProgram::sendGroupCommand(GroupMask groups, const std::vector<uint8_t>& data,
                                    uint32_t& handle) {
  const Error error = core_.sendGroupCommand(groups, data.data(), data.size(), handle);
  afterEvent();
  return error;
}

Error CoreProgram::setGroups(GroupMask groups) {
  const Error error = core_.setGroups(groups);
  afterEvent();
  return error;
}

Error CoreProgram::setStatusSize(size_t size) {
  statusBytes_ = size;
  const std::vector<uint8_t> status(size, 0);
  const Error error = core_.setStatus(status.data(), status.size());
  if (error == Error::Ok) {
    nextStatus();
  }
  afterEvent();
  return error;
}

Error CoreProgram::setRound(Round round) {
  const Error error = core_.setRound(round);
  afterEvent();
  return error;
}

Error CoreProgram::forgetNode(const MacAddress& id) {
  const Error error = core_.forgetNode(id);
  afterEvent();
  return error;
}

void CoreProgram::onPowerSource(bool onBattery) {
  core_.setPowerSource(onBattery ? PowerSource::Battery : PowerSource::Mains);
  afterEvent();
}

void CoreProgram::onStatus(const MacAddress& from, const uint8_t* data, size_t size) {
  log_->statusSizes.push_back(size);
  if (size < kIdBytes) {
    return;
  }
  uint64_t id = 0;
  for (size_t i = 0; i < kIdBytes; ++i) {
    id |= static_cast<uint64_t>(data[i]) << (8 * i);
  }
  host_.reportArrived(from, id);
}

bool CoreProgram::onCommand(GroupMask groups, const uint8_t* data, size_t size) {
  if (log_->refuseCommands) {
    return false;
  }
  CommandRecord record;
  record.time = host_.clock().startedAt() + nowMs() * kMillisecond;
  record.groups = groups;
  record.data.assign(data, data + size);
  log_->commands.push_back(record);
  return true;
}

void CoreProgram::onNodeState(const NodeEvent& event) {
  log_->nodeEvents.push_back(event);
}

void CoreProgram::onNodePower(const NodePowerEvent& event) {
  log_->powerEvents.push_back(event);
}

void CoreProgram::onDiagnostic(const DiagnosticEvent& event) {
  DiagnosticRecord record;
  record.time = host_.clock().startedAt() + event.timeMs * kMillisecond;
  record.event = event;
  log_->diagnostics.push_back(record);
}

void CoreProgram::onCommandDone(uint32_t handle, Delivery result) {
  ResultRecord record;
  record.handle = handle;
  record.result.result = result;
  log_->results.push_back(record);
}

void CoreProgram::onGroupCommandDone(uint32_t handle, const GroupDelivery& result) {
  ResultRecord record;
  record.handle = handle;
  record.result = result;
  log_->results.push_back(record);
}

void CoreProgram::lookOn(uint8_t channel) {
  lookChannel_ = channel;
  lookFound_ = host_.router().on && host_.router().channel == channel;
  lookMs_ = nowMs() + kLookMs;
  // The Wi-Fi scan moves the only radio, so nodes cannot reach the root now.
  host_.radio().setChannel(channel);
}

void CoreProgram::connect(uint8_t channel) {
  connectChannel_ = channel;
  connectMs_ = nowMs() + kConnectMs;
}

void CoreProgram::disconnect() {
  connectMs_ = kNever;
  lostMs_ = kNever;
  if (connected_) {
    connected_ = false;
    log_->onlineToRouterMs += nowMs() - connectedAtMs_;
  }
}

void CoreProgram::onRouterChanged(const Router& router) {
  const bool here = router.on && router.channel == connectChannel_;
  if (connected_) {
    lostMs_ = here ? kNever : std::min(lostMs_, nowMs() + kNoticeLossMs);
  }
  if (!router.on || router.channel != lookChannel_) {
    lookFound_ = false;
  }
  afterEvent();
}

void CoreProgram::runRouter() {
  const uint64_t now = nowMs();
  const Router& router = host_.router();
  if (now >= lookMs_) {
    lookMs_ = kNever;
    core_.routerLookDone(lookFound_);
  }
  if (now >= connectMs_) {
    connectMs_ = kNever;
    connected_ = router.on && router.channel == connectChannel_;
    connectedAtMs_ = now;
    core_.routerConnectDone(connected_);
  }
  if (now >= lostMs_) {
    disconnect();
    core_.routerLost();
  }
}

}  // namespace sim
}  // namespace nowtree
