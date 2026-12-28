/**
 * @file Runtime.cpp
 * @brief The two tasks of the library, and the way between them and the program.
 */
#include "Runtime.h"

#include <cstdio>
#include <cstring>
#include <new>
#include <utility>

#include "Messages.h"

namespace nowtree {
namespace internal {
namespace {

/// Default stack of the network task. The encryption and the flash memory need
/// most of it. The value is a first guess and must be measured on boards.
constexpr uint32_t kNetworkStackBytes = 6144;

/// Default priority of the network task. It is above normal tasks, so that a
/// busy program does not stop the network. It is below the Wi-Fi of the system.
constexpr uint32_t kNetworkPriority = 10;

/// Stack of the user task. It is as large as the one of loop() in Arduino.
constexpr uint32_t kUserStackBytes = 8192;

/// Stack of the user task when only a logger can run in it.
constexpr uint32_t kLogStackBytes = 4096;

/// Priority of the user task. It is a little above loop(), which often never
/// sleeps.
constexpr uint32_t kUserPriority = 2;

/// Memory for frames that arrived, while the network task is busy.
constexpr size_t kFrameBytesV1 = 6144;
/// The same with ESP-NOW V2.
constexpr size_t kFrameBytesV2 = 12288;

/// Places for small events that do not belong to one node.
constexpr size_t kNoticePlaces = 24;

/// Longest sleep of the network task. The clock of the system is too small for
/// much longer times.
constexpr uint64_t kLongestSleepMs = 24ULL * 3600 * 1000;

/// Longest line for the logger.
constexpr size_t kLogTextBytes = 128;

/**
 * @brief Puts the facts about a frame in one number for the FrameRing.
 * @param frame  The frame.
 * @return The number.
 */
uint16_t packFacts(const RadioFrame& frame) {
  const unsigned rssi = static_cast<uint8_t>(frame.rssi);
  const unsigned channel = frame.channel & 0x0FU;
  return static_cast<uint16_t>(rssi | channel << 8U | (frame.broadcast ? 0x1000U : 0U));
}

/**
 * @brief Reads the number of packFacts().
 * @param facts       The number.
 * @param[out] frame  Gets rssi, channel and broadcast.
 */
void unpackFacts(uint16_t facts, RadioFrame& frame) {
  frame.rssi = static_cast<int8_t>(facts & 0xFFU);
  frame.channel = static_cast<uint8_t>(facts >> 8U & 0x0FU);
  frame.broadcast = (facts & 0x1000U) != 0;
}

/**
 * @brief Tells how important a change is for the log.
 * @param type  The change.
 * @return Warning if something is wrong, else Info.
 */
LogLevel levelOf(DiagnosticType type) {
  switch (type) {
    case DiagnosticType::RootLost:
    case DiagnosticType::RouterLost:
    case DiagnosticType::NodeRejected:
    case DiagnosticType::SecondRootFound:
    case DiagnosticType::LargeStatusBlocked:
      return LogLevel::Warning;
    default:
      return LogLevel::Info;
  }
}

}  // namespace

Runtime::Runtime()
    : life_(Life::Stopped),
      stopNetwork_(false),
      stopUser_(false),
      sendDone_(false),
      delivered_(false),
      request_(nullptr),
      nextOrder_(0),
      receivers_(0),
      dropped_(0),
      history_(),
      nextHistory_(0),
      historyCount_(0),
      logger_(nullptr),
      startError_(Error::Ok),
      maxFrameBytes_(0),
      frame_(nullptr),
      statusEvent_(nullptr),
      parts_(),
      platform_(nullptr),
      core_(nullptr) {}

// ---- Start and stop ----

Error Runtime::begin(const NodeConfig& config) {
  CoreSettings settings;
  settings.groups = config.groups;
  settings.scanIntervalMs = config.channel.scanIntervalSeconds * 1000U;
  return begin(config.validate(), config, nullptr, settings, config.receive.queueLength);
}

Error Runtime::begin(const RootConfig& config) {
  CoreSettings settings;
  settings.isRoot = true;
  settings.hasRouter = !config.wifi.ssid.empty();
  settings.round = config.roundInterval;
  settings.maxNodes = config.maxNodes;
  settings.commandRetries = config.delivery.commandRetries;
  settings.maxStatusBytes = config.receive.maxStatusBytes;
  return begin(config.validate(), config, settings.hasRouter ? &config.wifi : nullptr, settings,
               config.receive.queueLength);
}

Error Runtime::begin(const ConfigCheck& check, const CommonConfig& config, const WifiConfig* wifi,
                     CoreSettings& settings, size_t places) {
  {
    const Lock lock(mutex_);
    if (life_ != Life::Stopped) {
      return Error::AlreadyRunning;
    }
    life_ = Life::Starting;
  }
  const Lock life(lifeMutex_);
  {
    const Lock lock(logMutex_);
    logger_ = config.logger;
  }
  Error error = check.error;
  if (!check.ok()) {
    char text[kLogTextBytes] = {0};
    static_cast<void>(std::snprintf(text, sizeof(text), "%s: %s", check.field, check.message));
    log(LogLevel::Error, text);
  } else {
    settings.networkName = config.network.name.c_str();
    settings.networkPassword = config.network.password.c_str();
    settings.channel = config.radio.channel;
    std::memcpy(settings.countryCode, config.radio.countryCode.c_str(),
                sizeof(settings.countryCode));
    settings.txPowerDbm = config.radio.txPowerDbm;
    settings.largeMessages = config.radio.espNowVersion == EspNowVersion::V2;
    settings.tree = config.tree;
    settings_ = settings;
    error = start(config, wifi, places);
    // These strings belong to the caller.
    settings_.networkName = "";
    settings_.networkPassword = "";
    if (error != Error::Ok) {
      release();
      char text[kLogTextBytes] = {0};
      static_cast<void>(std::snprintf(text, sizeof(text), "The start failed: %s", toString(error)));
      log(LogLevel::Error, text);
    }
  }
  if (error != Error::Ok) {
    const Lock lock(logMutex_);
    logger_ = nullptr;
  }
  const Lock lock(mutex_);
  life_ = error == Error::Ok ? Life::Running : Life::Stopped;
  return error;
}

Error Runtime::start(const CommonConfig& config, const WifiConfig* wifi, size_t places) {
  if (config.task.core != kAnyCore && config.task.core >= coreCount()) {
    return Error::NotSupported;
  }
  maxFrameBytes_ = settings_.largeMessages ? kMaxFrameBytesV2 : kMaxFrameBytesV1;
  const size_t itemBytes =
      settings_.isRoot ? settings_.maxStatusBytes : static_cast<size_t>(kMaxCommandBytes);
  size_t noticePlaces = kNoticePlaces;
  noticePlaces += handlers_.nodeState ? settings_.maxNodes : 0U;
  noticePlaces += handlers_.nodePower ? settings_.maxNodes : 0U;

  frame_ = new (std::nothrow) uint8_t[maxFrameBytes_];
  if (settings_.isRoot && handlers_.status) {
    statusEvent_ = new (std::nothrow) StatusEvent;
    if (statusEvent_ == nullptr) {
      return Error::NoMemory;
    }
  }
  platform_ = makePlatform();
  if (frame_ == nullptr || platform_ == nullptr ||
      frames_.begin(settings_.largeMessages ? kFrameBytesV2 : kFrameBytesV1) != Error::Ok ||
      inbox_.begin(places, itemBytes) != Error::Ok || notices_.begin(noticePlaces) != Error::Ok) {
    return Error::NoMemory;
  }
  stopNetwork_ = false;
  stopUser_ = false;
  sendDone_ = false;
  dropped_ = 0;

  IRouterLink* router = nullptr;
  const Error error = platform_->begin(config, wifi, *this, parts_, router);
  if (error != Error::Ok) {
    return error;
  }
  core_ = new (std::nothrow) MeshCore(parts_, *this, router);
  if (core_ == nullptr) {
    return Error::NoMemory;
  }

  const bool hasHandler = handlers_.command || handlers_.diagnostic;
  TaskSettings task = TaskSettings();
  task.core = config.task.core;
  task.name = "nowtree-user";
  // A root can always get a function in send().
  task.stackSizeBytes = settings_.isRoot || hasHandler ? kUserStackBytes : kLogStackBytes;
  task.priority = kUserPriority;
  if (!user_.start(task, &Runtime::userTask, this)) {
    return Error::NoMemory;
  }
  task.name = "nowtree";
  task.stackSizeBytes =
      config.task.stackSizeBytes == kAutoTask ? kNetworkStackBytes : config.task.stackSizeBytes;
  task.priority = config.task.priority == kAutoTask ? kNetworkPriority : config.task.priority;
  if (!network_.start(task, &Runtime::networkTask, this)) {
    return Error::NoMemory;
  }
  static_cast<void>(started_.take(kNoTimeout));
  return startError_;
}

void Runtime::stopTask(bool& flag, Signal& signal) {
  {
    const Lock lock(mutex_);
    flag = true;
  }
  signal.give();
}

void Runtime::release() {
  // The network goes first. It cancels the commands, and the user task still
  // tells these results.
  stopTask(stopNetwork_, wakeNetwork_);
  network_.join();
  stopTask(stopUser_, wakeUser_);
  user_.join();
  if (platform_ != nullptr) {
    platform_->end();
  }
  delete core_;
  core_ = nullptr;
  delete platform_;
  platform_ = nullptr;
  delete[] frame_;
  frame_ = nullptr;
  delete statusEvent_;
  statusEvent_ = nullptr;
  frames_.end();
  inbox_.end();
  notices_.end();
}

void Runtime::end() {
  const Lock life(lifeMutex_);
  {
    const Lock lock(mutex_);
    if (life_ != Life::Running) {
      return;
    }
    life_ = Life::Stopping;
  }
  while (true) {
    {
      const Lock lock(mutex_);
      if (receivers_ == 0) {
        break;
      }
    }
    itemReady_.give();
    static_cast<void>(receiversGone_.take(kNoTimeout));
  }
  release();
  {
    const Lock lock(logMutex_);
    logger_ = nullptr;
  }
  const Lock lock(mutex_);
  life_ = Life::Stopped;
}

// ---- Network task ----

void Runtime::networkTask(void* self) {
  static_cast<Runtime*>(self)->runNetwork();
}

void Runtime::runNetwork() {
  startError_ = core_->begin(settings_, *this);
  const bool running = startError_ == Error::Ok;
  if (running) {
    renewSnapshot();
  }
  started_.give();
  if (!running) {
    return;
  }

  uint32_t sleepMs = 0;
  while (true) {
    if (sleepMs > 0) {
      static_cast<void>(wakeNetwork_.take(sleepMs));
    }
    {
      const Lock lock(mutex_);
      if (stopNetwork_) {
        break;
      }
    }
    sleepMs = handleEvents();
  }

  core_->end();
  const Lock lock(mutex_);
  // The counters and the last reason stay for the program.
  Snapshot last;
  last.lastDisconnect = snapshot_.lastDisconnect;
  last.stats = snapshot_.stats;
  snapshot_ = last;
  if (request_ != nullptr) {
    // No new one can come, because life_ is not Running any more.
    request_->error = Error::NotRunning;
    request_->count = 0;
    request_ = nullptr;
    answered_.give();
  }
}

uint32_t Runtime::handleEvents() {
  bool sendDone = false;
  bool delivered = false;
  bool moreFrames = false;
  Request* request = nullptr;
  RadioFrame frame = RadioFrame();
  uint16_t facts = 0;
  {
    const Lock lock(mutex_);
    sendDone = sendDone_;
    delivered = delivered_;
    sendDone_ = false;
    request = request_;
    request_ = nullptr;
    frame.size = frames_.front(frame.from, frame_, maxFrameBytes_, &facts);
    frames_.pop();
    moreFrames = frames_.count() > 0;
  }

  if (platform_->heardOtherNetwork()) {
    core_->noteOtherNetwork();
  }
  // The end of a send comes first, because the next send waits for it.
  if (sendDone) {
    core_->handleSendDone(delivered);
  }
  if (frame.size > 0) {
    unpackFacts(facts, frame);
    frame.data = frame_;
    core_->handleFrame(frame);
  }
  platform_->service(*core_);
  if (request != nullptr) {
    handle(*request);
  }
  const bool isDue = parts_.clock->nowMs() >= core_->nextWakeMs();
  if (isDue) {
    core_->handleTimer();
  }
  renewSnapshot();
  if (request != nullptr) {
    // After this the request does not exist any more.
    answered_.give();
  }
  if (moreFrames) {
    return 0;
  }

  const uint64_t coreMs = core_->nextWakeMs();
  const uint64_t platformMs = platform_->nextServiceMs();
  const uint64_t nextMs = coreMs < platformMs ? coreMs : platformMs;
  if (nextMs == kNever) {
    return kNoTimeout;
  }
  const uint64_t nowMs = parts_.clock->nowMs();
  if (nextMs <= nowMs) {
    // Always sleep a moment between two deadlines. So a mistake in a deadline
    // can never block the other tasks of the board.
    return 1;
  }
  const uint64_t waitMs = nextMs - nowMs;
  return static_cast<uint32_t>(waitMs < kLongestSleepMs ? waitMs : kLongestSleepMs);
}

void Runtime::renewSnapshot() {
  Snapshot fresh;
  if (settings_.isRoot) {
    fresh.rootState = core_->rootState();
  } else {
    fresh.nodeState = core_->nodeState();
  }
  fresh.address = core_->address();
  fresh.parent = core_->parent();
  fresh.distance = core_->distance();
  fresh.channel = core_->channel();
  fresh.lastDisconnect = core_->lastDisconnect();
  fresh.stats = core_->stats();
  const Lock lock(mutex_);
  snapshot_ = fresh;
}

void Runtime::handle(Request& request) {
  switch (request.kind) {
    case Request::Kind::SetStatus:
      request.error = core_->setStatus(request.data, request.size);
      break;
    case Request::Kind::SetGroups:
      request.error = core_->setGroups(request.groups);
      break;
    case Request::Kind::SetPowerSource:
      request.error = core_->setPowerSource(request.source);
      break;
    case Request::Kind::SetRound:
      request.error = core_->setRound(request.round);
      break;
    case Request::Kind::ForgetNode:
      request.error = core_->forgetNode(request.id);
      break;
    case Request::Kind::Send:
    case Request::Kind::SendToGroups:
      handleSend(request);
      break;
    case Request::Kind::Topology:
      request.count = core_->topology(request.nodes, request.count);
      request.error = Error::Ok;
      break;
  }
}

void Runtime::handleSend(Request& request) {
  const bool toGroups = request.kind == Request::Kind::SendToGroups;
  Ticket* ticket = nullptr;
  {
    const Lock lock(mutex_);
    for (Ticket& candidate : tickets_) {
      if (candidate.step == Ticket::Step::Free) {
        ticket = &candidate;
        break;
      }
    }
    if (ticket == nullptr) {
      request.error = Error::QueueFull;
      return;
    }
    // The function must be there before the core starts, because the result can
    // come during the call.
    ticket->step = Ticket::Step::Starting;
    if (toGroups) {
      ticket->onGroupDone.swap(*request.onGroupDone);
    } else {
      ticket->onDone.swap(*request.onDone);
    }
  }
  uint32_t handle = 0;
  request.error = toGroups
                      ? core_->sendGroupCommand(request.groups, request.data, request.size, handle)
                      : core_->sendCommand(request.id, request.data, request.size, handle);
  const Lock lock(mutex_);
  if (request.error == Error::Ok) {
    if (ticket->step == Ticket::Step::Starting) {
      ticket->handle = handle;
      ticket->step = Ticket::Step::Waiting;
    }
    return;
  }
  // The caller deletes its function itself.
  if (toGroups) {
    ticket->onGroupDone.swap(*request.onGroupDone);
  } else {
    ticket->onDone.swap(*request.onDone);
  }
  ticket->step = Ticket::Step::Free;
}

void Runtime::finishTicket(uint32_t handle, const GroupDelivery& result) {
  {
    const Lock lock(mutex_);
    Ticket* ticket = nullptr;
    for (Ticket& candidate : tickets_) {
      if (candidate.step == Ticket::Step::Waiting && candidate.handle == handle) {
        ticket = &candidate;
        break;
      }
      if (candidate.step == Ticket::Step::Starting) {
        ticket = &candidate;  // Only if no other one has this handle.
      }
    }
    if (ticket == nullptr) {
      return;
    }
    ticket->step = Ticket::Step::Done;
    ticket->result = result;
    ticket->order = nextOrder_;
    ++nextOrder_;
  }
  wakeUser_.give();
}

// ---- User task ----

void Runtime::userTask(void* self) {
  static_cast<Runtime*>(self)->runUser();
}

void Runtime::runUser() {
  while (true) {
    bool stop = false;
    {
      const Lock lock(mutex_);
      stop = stopUser_;
    }
    // Results of commands are always told. The rest has no value after end().
    bool worked = tellResult();
    if (!stop) {
      worked = tellNotice() || worked;
      worked = tellItem() || worked;
    }
    if (worked) {
      continue;
    }
    if (stop) {
      return;
    }
    static_cast<void>(wakeUser_.take(kNoTimeout));
  }
}

bool Runtime::tellResult() {
  DeliveryHandler onDone;
  GroupDeliveryHandler onGroupDone;
  GroupDelivery result;
  {
    const Lock lock(mutex_);
    Ticket* first = nullptr;
    for (Ticket& ticket : tickets_) {
      // The difference also works after the number started again from 0.
      if (ticket.step == Ticket::Step::Done &&
          (first == nullptr || static_cast<int32_t>(ticket.order - first->order) < 0)) {
        first = &ticket;
      }
    }
    if (first == nullptr) {
      return false;
    }
    onDone.swap(first->onDone);
    onGroupDone.swap(first->onGroupDone);
    result = first->result;
    first->step = Ticket::Step::Free;
  }
  if (onDone) {
    onDone(result.result);
  }
  if (onGroupDone) {
    onGroupDone(result);
  }
  return true;
}

bool Runtime::tellNotice() {
  Notice notice;
  {
    const Lock lock(mutex_);
    if (!notices_.take(notice)) {
      return false;
    }
  }
  switch (notice.kind) {
    case Notice::Kind::NodeState: {
      NodeEvent event;
      event.id = notice.id;
      event.online = notice.online;
      handlers_.nodeState(event);
      break;
    }
    case Notice::Kind::NodePower: {
      NodePowerEvent event;
      event.id = notice.id;
      event.source = notice.source;
      handlers_.nodePower(event);
      break;
    }
    case Notice::Kind::Diagnostic:
      logDiagnostic(notice.diagnostic);
      if (handlers_.diagnostic) {
        handlers_.diagnostic(notice.diagnostic);
      }
      break;
    case Notice::Kind::Log:
      log(notice.level, notice.text);
      break;
  }
  return true;
}

bool Runtime::tellItem() {
  if (settings_.isRoot) {
    if (!handlers_.status) {
      return false;
    }
    {
      const Lock lock(mutex_);
      if (!inbox_.take(*statusEvent_)) {
        return false;
      }
    }
    handlers_.status(*statusEvent_);
    return true;
  }
  if (!handlers_.command) {
    return false;
  }
  Command command;
  {
    const Lock lock(mutex_);
    if (!inbox_.take(command)) {
      return false;
    }
  }
  handlers_.command(command);
  return true;
}

void Runtime::logDiagnostic(const DiagnosticEvent& event) {
  char node[kMacTextBytes] = {0};
  event.node.toText(node);
  char text[kLogTextBytes] = {0};
  if (event.type == DiagnosticType::ChannelChanged) {
    static_cast<void>(std::snprintf(text, sizeof(text), "%s from %u to %u: %s",
                                    toString(event.type), static_cast<unsigned>(event.oldChannel),
                                    static_cast<unsigned>(event.newChannel),
                                    toString(event.reason)));
  } else if (event.type == DiagnosticType::PowerSourceChanged) {
    static_cast<void>(std::snprintf(text, sizeof(text), "%s: %s", toString(event.type),
                                    toString(event.powerSource)));
  } else {
    static_cast<void>(std::snprintf(text, sizeof(text), "%s: %s, board %s", toString(event.type),
                                    toString(event.reason), node));
  }
  log(levelOf(event.type), text);
}

// ---- Calls of the program ----

void Runtime::call(Request& request) {
  const Lock oneCaller(callMutex_);
  {
    const Lock lock(mutex_);
    if (life_ != Life::Running) {
      request.error = Error::NotRunning;
      request.count = 0;
      return;
    }
    request_ = &request;
  }
  wakeNetwork_.give();
  static_cast<void>(answered_.take(kNoTimeout));
}

Error Runtime::setStatus(const void* data, size_t size) {
  Request request = Request();
  request.kind = Request::Kind::SetStatus;
  request.data = data;
  request.size = size;
  call(request);
  return request.error;
}

Error Runtime::setGroups(GroupMask groups) {
  Request request = Request();
  request.kind = Request::Kind::SetGroups;
  request.groups = groups;
  call(request);
  return request.error;
}

Error Runtime::setPowerSource(PowerSource source) {
  Request request = Request();
  request.kind = Request::Kind::SetPowerSource;
  request.source = source;
  call(request);
  return request.error;
}

Error Runtime::setRound(Round round) {
  Request request = Request();
  request.kind = Request::Kind::SetRound;
  request.round = round;
  call(request);
  return request.error;
}

Error Runtime::forgetNode(const MacAddress& id) {
  Request request = Request();
  request.kind = Request::Kind::ForgetNode;
  request.id = id;
  call(request);
  return request.error;
}

Error Runtime::send(const MacAddress& id, const void* data, size_t size, DeliveryHandler& onDone) {
  Request request = Request();
  request.kind = Request::Kind::Send;
  request.id = id;
  request.data = data;
  request.size = size;
  request.onDone = &onDone;
  call(request);
  return request.error;
}

Error Runtime::sendToGroups(GroupMask groups, const void* data, size_t size,
                            GroupDeliveryHandler& onDone) {
  Request request = Request();
  request.kind = Request::Kind::SendToGroups;
  request.groups = groups;
  request.data = data;
  request.size = size;
  request.onGroupDone = &onDone;
  call(request);
  return request.error;
}

size_t Runtime::topology(TopologyEntry* nodes, size_t capacity) {
  Request request = Request();
  request.kind = Request::Kind::Topology;
  request.nodes = nodes;
  request.count = nodes == nullptr ? 0 : capacity;
  call(request);
  return request.count;
}

template <typename Item>
bool Runtime::receiveItem(Item& item, uint32_t timeoutMs) {
  const uint32_t startMs = osNowMs();
  mutex_.lock();
  // begin() can change the settings and the handlers as long as nothing runs.
  if (life_ != Life::Running || (settings_.isRoot ? static_cast<bool>(handlers_.status)
                                                  : static_cast<bool>(handlers_.command))) {
    mutex_.unlock();
    return false;
  }
  ++receivers_;
  bool received = false;
  while (life_ == Life::Running) {
    received = inbox_.take(item);
    const uint32_t waitedMs = osNowMs() - startMs;
    if (received || (timeoutMs != kWaitForever && waitedMs >= timeoutMs)) {
      break;
    }
    mutex_.unlock();
    static_cast<void>(
        itemReady_.take(timeoutMs == kWaitForever ? kNoTimeout : timeoutMs - waitedMs));
    mutex_.lock();
  }
  --receivers_;
  const bool stopping = life_ != Life::Running;
  // One give() wakes one task only. So the first one wakes the next one.
  const bool wakeNext = receivers_ > 0 && (stopping || inbox_.count() > 0);
  if (wakeNext) {
    itemReady_.give();
  } else if (stopping) {
    receiversGone_.give();
  }
  mutex_.unlock();
  return received;
}

bool Runtime::receive(StatusEvent& event, uint32_t timeoutMs) {
  return receiveItem(event, timeoutMs);
}

bool Runtime::receive(Command& command, uint32_t timeoutMs) {
  return receiveItem(command, timeoutMs);
}

Snapshot Runtime::snapshot() {
  const Lock lock(mutex_);
  Snapshot copy = snapshot_;
  copy.stats.droppedEvents += dropped_;
  return copy;
}

size_t Runtime::history(DiagnosticEvent* events, size_t capacity) {
  if (events == nullptr) {
    return 0;
  }
  const Lock lock(mutex_);
  const size_t copied = historyCount_ < capacity ? historyCount_ : capacity;
  for (size_t i = 0; i < copied; ++i) {
    events[i] = history_[(nextHistory_ + kHistorySize - copied + i) % kHistorySize];
  }
  return copied;
}

// ---- Log ----

Error Runtime::setLogger(ILogger* logger) {
  // The user task may write to the log right now. The lock waits for it.
  const Lock logLock(logMutex_);
  const Lock lock(mutex_);
  if (life_ != Life::Running) {
    return Error::NotRunning;
  }
  logger_ = logger;
  return Error::Ok;
}

void Runtime::log(LogLevel level, const char* text) {
  const Lock lock(logMutex_);
  if (logger_ != nullptr) {
    logger_->log(level, text);
  }
}

void Runtime::note(LogLevel level, const char* text) {
  Notice notice;
  notice.kind = Notice::Kind::Log;
  notice.level = level;
  notice.text = text;
  addNotice(notice);
}

void Runtime::addNotice(const Notice& notice) {
  {
    const Lock lock(mutex_);
    if (!notices_.add(notice)) {
      ++dropped_;
    }
  }
  wakeUser_.give();
}

// ---- Events of the radio and the core ----

void Runtime::onFrame(const RadioFrame& frame) {
  {
    const Lock lock(mutex_);
    // Without room the frame is lost, like a frame that the radio did not hear.
    static_cast<void>(frames_.push(frame.from, frame.data, frame.size, packFacts(frame)));
  }
  wakeNetwork_.give();
}

void Runtime::onSendDone(bool delivered) {
  {
    const Lock lock(mutex_);
    sendDone_ = true;
    delivered_ = delivered;
  }
  wakeNetwork_.give();
}

void Runtime::onStatus(const MacAddress& from, const uint8_t* data, size_t size) {
  {
    const Lock lock(mutex_);
    if (!inbox_.addStatus(from, data, size)) {
      ++dropped_;
    }
  }
  if (handlers_.status) {
    wakeUser_.give();
  } else {
    itemReady_.give();
  }
}

bool Runtime::onCommand(GroupMask groups, const uint8_t* data, size_t size) {
  {
    const Lock lock(mutex_);
    if (!inbox_.addCommand(groups, data, size)) {
      return false;
    }
  }
  if (handlers_.command) {
    wakeUser_.give();
  } else {
    itemReady_.give();
  }
  return true;
}

void Runtime::onNodeState(const NodeEvent& event) {
  if (handlers_.nodeState) {
    Notice notice;
    notice.kind = Notice::Kind::NodeState;
    notice.id = event.id;
    notice.online = event.online;
    addNotice(notice);
  }
}

void Runtime::onNodePower(const NodePowerEvent& event) {
  if (handlers_.nodePower) {
    Notice notice;
    notice.kind = Notice::Kind::NodePower;
    notice.id = event.id;
    notice.source = event.source;
    addNotice(notice);
  }
}

void Runtime::onDiagnostic(const DiagnosticEvent& event) {
  {
    const Lock lock(mutex_);
    history_[nextHistory_] = event;
    nextHistory_ = (nextHistory_ + 1) % kHistorySize;
    if (historyCount_ < kHistorySize) {
      ++historyCount_;
    }
  }
  Notice notice;
  notice.kind = Notice::Kind::Diagnostic;
  notice.diagnostic = event;
  addNotice(notice);
}

void Runtime::onCommandDone(uint32_t handle, Delivery result) {
  GroupDelivery delivery;
  delivery.result = result;
  finishTicket(handle, delivery);
}

void Runtime::onGroupCommandDone(uint32_t handle, const GroupDelivery& result) {
  finishTicket(handle, result);
}

}  // namespace internal
}  // namespace nowtree
