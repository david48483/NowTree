/**
 * @file test_main.cpp
 * @brief Runs real Node and Root objects with threads, over a radio in memory.
 *
 * The network logic itself is tested in the simulator. Here the question is
 * whether the tasks, the queues, begin() and end() work together. The time runs
 * faster than real time.
 */
#include <NowTree.h>
#include <unity.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../support/MemoryStorage.h"
#include "HostPlatform.h"
#include "SimCrypto.h"
#include "nowtree/internal/Inbox.h"
#include "nowtree/internal/PeerList.h"

using namespace nowtree;

namespace {

constexpr uint32_t kSpeed = 10;

class FastClock : public IClock {
 public:
  uint64_t nowMs() const override { return sim::hostNowMs(); }
};

class TestRandom : public IRandom {
 public:
  explicit TestRandom(uint32_t seed) : state_(seed) {}
  uint32_t next() override {
    state_ ^= state_ << 13;
    state_ ^= state_ >> 17;
    state_ ^= state_ << 5;
    return state_;
  }

 private:
  uint32_t state_;
};

class AirRadio;

/// Carries frames between the radios, in a thread like the Wi-Fi task of a board.
class Air {
 public:
  Air() : stop_(false), thread_([this] { run(); }) {}
  ~Air() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stop_ = true;
    }
    wakeUp_.notify_one();
    thread_.join();
  }

  struct Frame {
    AirRadio* sender;
    MacAddress to;
    std::vector<uint8_t> data;
  };

  void send(Frame frame) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      frames_.push_back(std::move(frame));
    }
    wakeUp_.notify_one();
  }

  std::mutex radiosMutex;         ///< Protects radios and their listeners.
  std::vector<AirRadio*> radios;  ///< All radios that run.

 private:
  void run();

  std::mutex mutex_;
  std::condition_variable wakeUp_;
  std::deque<Frame> frames_;
  bool stop_;
  std::thread thread_;
};

class AirRadio : public IRadio {
 public:
  AirRadio(Air& air, uint8_t number) : air_(air), address_() { address_.bytes[5] = number; }

  Error begin(const RadioSettings& settings, IRadioListener& listener) override {
    if (failBegin) {
      return Error::RadioFailed;
    }
    std::lock_guard<std::mutex> lock(air_.radiosMutex);
    listener_ = &listener;
    channel_ = settings.channel;
    air_.radios.push_back(this);
    return Error::Ok;
  }
  void end() override {
    std::lock_guard<std::mutex> lock(air_.radiosMutex);
    listener_ = nullptr;
    for (size_t i = 0; i < air_.radios.size(); ++i) {
      if (air_.radios[i] == this) {
        air_.radios.erase(air_.radios.begin() + static_cast<long>(i));
        break;
      }
    }
  }
  MacAddress address() const override { return address_; }
  uint16_t allowedChannels() const override { return 0x0042; }  // 1 and 6, to save time.
  Error setChannel(uint8_t channel) override {
    channel_ = channel;
    return Error::Ok;
  }
  uint8_t channel() const override { return channel_; }
  Error send(const MacAddress& to, const uint8_t* data, size_t size) override {
    air_.send(Air::Frame{this, to, std::vector<uint8_t>(data, data + size)});
    return Error::Ok;
  }
  Error broadcast(const uint8_t* data, size_t size) override {
    return send(MacAddress(), data, size);
  }

  bool failBegin = false;
  IRadioListener* listener_ = nullptr;

 private:
  Air& air_;
  MacAddress address_;
  std::atomic<uint8_t> channel_{0};
};

void Air::run() {
  std::unique_lock<std::mutex> lock(mutex_);
  while (true) {
    wakeUp_.wait(lock, [this] { return stop_ || !frames_.empty(); });
    if (stop_) {
      return;
    }
    const Frame frame = std::move(frames_.front());
    frames_.pop_front();
    lock.unlock();
    {
      std::lock_guard<std::mutex> radiosLock(radiosMutex);
      bool senderRuns = false;
      for (AirRadio* radio : radios) {
        senderRuns = senderRuns || radio == frame.sender;
      }
      bool delivered = frame.to.isZero();
      for (AirRadio* radio : radios) {
        if (!senderRuns || radio == frame.sender || radio->channel() != frame.sender->channel() ||
            (!frame.to.isZero() && radio->address() != frame.to)) {
          continue;
        }
        delivered = true;
        RadioFrame received = RadioFrame();
        received.from = frame.sender->address();
        received.broadcast = frame.to.isZero();
        received.data = frame.data.data();
        received.size = frame.data.size();
        received.rssi = -50;
        received.channel = radio->channel();
        radio->listener_->onFrame(received);
      }
      if (senderRuns) {
        frame.sender->listener_->onSendDone(delivered);
      }
    }
    lock.lock();
  }
}

/// The parts of one board. The storage stays when the node stops.
struct Board {
  Board(Air& air, uint8_t number) : radio(air, number), random(1000U + number) {}

  void fill(CommonConfig& config) {
    config.network.name = "home";
    config.network.password = "example-password";
    config.platform.radio = &radio;
    config.platform.storage = &storage;
    config.platform.crypto = &crypto;
    config.platform.clock = &clock;
    config.platform.random = &random;
  }

  AirRadio radio;
  MemoryStorage storage;
  sim::SimCrypto crypto;
  FastClock clock;
  TestRandom random;
};

/// Waits up to 6 seconds of real time. That is one minute for the boards.
bool waitFor(const std::function<bool()>& condition) {
  for (int i = 0; i < 1200; ++i) {
    if (condition()) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return false;
}

class CountingLogger : public ILogger {
 public:
  void log(LogLevel level, const char* message) override {
    std::lock_guard<std::mutex> lock(mutex_);
    static_cast<void>(level);
    last_ = message;
    ++count_;
  }
  int count() {
    std::lock_guard<std::mutex> lock(mutex_);
    return count_;
  }
  std::string last() {
    std::lock_guard<std::mutex> lock(mutex_);
    return last_;
  }

 private:
  std::mutex mutex_;
  std::string last_;
  int count_ = 0;
};

}  // namespace

void setUp() {
  sim::setHostRouter(0);
}
void tearDown() {
  TEST_ASSERT_EQUAL(0, sim::hostPlatformCount());
}

void test_nothing_works_before_begin() {
  Node node;
  Root root;
  Command command;
  StatusEvent event;
  const uint8_t data = 1;
  TEST_ASSERT_EQUAL(Error::NotRunning, node.setStatus(&data, 1));
  TEST_ASSERT_EQUAL(Error::NotRunning, node.setGroups(1));
  TEST_ASSERT_EQUAL(Error::NotRunning, node.setLogger(nullptr));
  TEST_ASSERT_EQUAL(Error::NotRunning, node.setPowerSource(PowerSource::Battery));
  TEST_ASSERT_FALSE(node.receive(command, kWaitForever));
  TEST_ASSERT_EQUAL(NodeState::Stopped, node.state());
  TEST_ASSERT_EQUAL(0, node.channel());
  TEST_ASSERT_TRUE(node.address().isZero());
  TEST_ASSERT_TRUE(root.address().isZero());
  TEST_ASSERT_EQUAL(Error::NotRunning, root.send(MacAddress(), &data, 1));
  TEST_ASSERT_EQUAL(Error::NotRunning, root.sendToGroups(1, &data, 1));
  TEST_ASSERT_EQUAL(Error::NotRunning, root.setRoundInterval(Round::Seconds10));
  TEST_ASSERT_EQUAL(Error::NotRunning, root.forgetNode(MacAddress()));
  TEST_ASSERT_EQUAL(0, root.topology(nullptr, 0));
  TEST_ASSERT_FALSE(root.receive(event, kWaitForever));
  TEST_ASSERT_EQUAL(RootState::Stopped, root.state());
  node.end();
  root.end();
}

void test_a_failed_begin_can_be_repeated() {
  Air air;
  Board board(air, 1);
  CountingLogger logger;
  NodeConfig config;
  board.fill(config);
  config.logger = &logger;
  Node node;

  config.network.password = "short";
  TEST_ASSERT_EQUAL(Error::InvalidConfig, node.begin(config));
  TEST_ASSERT_EQUAL(1, logger.count());
  TEST_ASSERT_EQUAL_STRING("network.password: The password is too short. Use 12 to 64 bytes.",
                           logger.last().c_str());

  board.fill(config);
  config.task.core = 1;
  TEST_ASSERT_EQUAL(Error::NotSupported, node.begin(config));
  config.task.core = kAnyCore;

  board.radio.failBegin = true;
  TEST_ASSERT_EQUAL(Error::RadioFailed, node.begin(config));
  TEST_ASSERT_EQUAL(NodeState::Stopped, node.state());
  board.radio.failBegin = false;

  board.storage.failReads = true;
  TEST_ASSERT_EQUAL(Error::StorageFailed, node.begin(config));
  board.storage.failReads = false;

  TEST_ASSERT_EQUAL(Error::Ok, node.begin(config));
  TEST_ASSERT_EQUAL(NodeState::Searching, node.state());
  TEST_ASSERT_EQUAL(Error::AlreadyRunning, node.begin(config));
  TEST_ASSERT_EQUAL(Error::AlreadyRunning, node.onCommand(nullptr));
}

void test_status_and_commands_with_queues() {
  Air air;
  Board rootBoard(air, 1);
  Board nodeBoard(air, 2);
  RootConfig rootConfig;
  NodeConfig nodeConfig;
  rootBoard.fill(rootConfig);
  nodeBoard.fill(nodeConfig);
  nodeConfig.groups = group(3);

  Root root;
  Node node;
  TEST_ASSERT_EQUAL(Error::Ok, root.begin(rootConfig));
  TEST_ASSERT_EQUAL(Error::Ok, node.begin(nodeConfig));
  // The address is known at once, also before there is a network.
  TEST_ASSERT_TRUE(root.address() == rootBoard.radio.address());
  TEST_ASSERT_TRUE(node.address() == nodeBoard.radio.address());
  const uint8_t status[] = {7, 8, 9};
  TEST_ASSERT_EQUAL(Error::Ok, node.setStatus(status, sizeof(status)));
  TEST_ASSERT_EQUAL(Error::InvalidArgument, node.setStatus(nullptr, 1));

  static StatusEvent event;
  TEST_ASSERT_TRUE(root.receive(event, 60000));
  TEST_ASSERT_TRUE(event.from == nodeBoard.radio.address());
  TEST_ASSERT_EQUAL(sizeof(status), event.size);
  TEST_ASSERT_EQUAL_MEMORY(status, event.data, sizeof(status));
  TEST_ASSERT_TRUE(waitFor([&] { return node.state() == NodeState::Connected; }));
  TEST_ASSERT_EQUAL(RootState::Running, root.state());
  TEST_ASSERT_TRUE(node.parent() == rootBoard.radio.address());
  TEST_ASSERT_EQUAL(1, node.distance());
  TEST_ASSERT_EQUAL(root.channel(), node.channel());

  // The path of a command comes from the first status.
  std::atomic<int> result(-1);
  const uint8_t command[] = {1, 2};
  TEST_ASSERT_EQUAL(Error::Ok, root.send(nodeBoard.radio.address(), command, sizeof(command),
                                         [&](Delivery d) { result = static_cast<int>(d); }));
  Command received;
  TEST_ASSERT_TRUE(node.receive(received, 60000));
  TEST_ASSERT_EQUAL(kNoGroups, received.groups);
  TEST_ASSERT_EQUAL_MEMORY(command, received.data, sizeof(command));
  TEST_ASSERT_TRUE(waitFor([&] { return result >= 0; }));
  TEST_ASSERT_EQUAL(Delivery::Acknowledged, result.load());

  static TopologyEntry nodes[4];
  TEST_ASSERT_TRUE(
      waitFor([&] { return root.topology(nodes, 4) == 1 && nodes[0].groups == group(3); }));
  TEST_ASSERT_EQUAL(1, root.topology(nullptr, 4));
  TEST_ASSERT_TRUE(nodes[0].online);

  std::atomic<int> confirmed(-1);
  TEST_ASSERT_EQUAL(Error::Ok, root.sendToGroups(group(3), command, 1, [&](const GroupDelivery& d) {
    confirmed = d.acknowledged;
  }));
  TEST_ASSERT_TRUE(node.receive(received, 60000));
  TEST_ASSERT_EQUAL(group(3), received.groups);
  TEST_ASSERT_TRUE(waitFor([&] { return confirmed >= 0; }));
  TEST_ASSERT_EQUAL(1, confirmed.load());

  TEST_ASSERT_EQUAL(Error::UnknownNode, root.send(MacAddress{{9, 9, 9, 9, 9, 9}}, command, 1));
  TEST_ASSERT_FALSE(node.receive(received, 0));
  TEST_ASSERT_FALSE(node.receive(received, 100));
  TEST_ASSERT_EQUAL(0, node.stats().droppedEvents);

  node.end();
  TEST_ASSERT_GREATER_THAN(0, node.stats().sentFrames);
  TEST_ASSERT_EQUAL(NodeState::Stopped, node.state());
  TEST_ASSERT_TRUE(node.address().isZero());
  DiagnosticEvent events[kHistorySize];
  TEST_ASSERT_GREATER_THAN(0, node.history(events, kHistorySize));
}

void test_functions_of_the_user() {
  Air air;
  Board rootBoard(air, 1);
  Board nodeBoard(air, 2);
  RootConfig rootConfig;
  NodeConfig nodeConfig;
  rootBoard.fill(rootConfig);
  nodeBoard.fill(nodeConfig);
  CountingLogger logger;
  rootConfig.logger = &logger;

  std::atomic<int> statuses(0);
  std::atomic<int> online(0);
  std::atomic<int> onBattery(0);
  std::atomic<int> commands(0);
  std::atomic<int> diagnostics(0);
  Root root;
  Node node;
  root.onStatus([&](const StatusEvent& e) {
    statuses += e.size == 1 ? 1 : 0;
    // The library may be used inside a function of the user.
    static_cast<void>(root.topology(nullptr, 0));
    static_cast<void>(root.stats());
  });
  root.onNodeState([&](const NodeEvent& e) { online += e.online ? 1 : 0; });
  root.onNodePower(
      [&](const NodePowerEvent& e) { onBattery += e.source == PowerSource::Battery ? 1 : 0; });
  node.onCommand([&](const Command& c) { commands += static_cast<int>(c.size); });
  node.onDiagnostic([&](const DiagnosticEvent&) { ++diagnostics; });
  TEST_ASSERT_EQUAL(Error::Ok, root.begin(rootConfig));
  TEST_ASSERT_EQUAL(Error::Ok, node.begin(nodeConfig));
  const uint8_t data[] = {1, 2, 3};
  TEST_ASSERT_EQUAL(Error::Ok, node.setStatus(data, 1));
  TEST_ASSERT_TRUE(waitFor([&] { return statuses > 0; }));
  TEST_ASSERT_EQUAL(1, online.load());
  static StatusEvent event;
  TEST_ASSERT_FALSE(root.receive(event, kWaitForever));

  TEST_ASSERT_EQUAL(Error::Ok, node.setPowerSource(PowerSource::Battery));
  TEST_ASSERT_TRUE(waitFor([&] { return onBattery == 1; }));
  TEST_ASSERT_EQUAL(Error::Ok, root.send(nodeBoard.radio.address(), data, sizeof(data)));
  TEST_ASSERT_TRUE(waitFor([&] { return commands == 3; }));
  TEST_ASSERT_GREATER_THAN(0, diagnostics.load());

  TEST_ASSERT_EQUAL(Error::Ok, root.setPowerSource(PowerSource::Battery));
  TEST_ASSERT_TRUE(waitFor([&] { return logger.count() > 0; }));
  TEST_ASSERT_EQUAL(Error::Ok, root.setLogger(nullptr));
  const int before = logger.count();
  TEST_ASSERT_EQUAL(Error::Ok, root.setPowerSource(PowerSource::Mains));
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  TEST_ASSERT_EQUAL(before, logger.count());
}

void test_end_wakes_everyone_who_waits() {
  Air air;
  Board board(air, 1);
  Board nodeBoard(air, 2);
  RootConfig config;
  NodeConfig nodeConfig;
  board.fill(config);
  nodeBoard.fill(nodeConfig);
  Root root;
  Node node;
  TEST_ASSERT_EQUAL(Error::Ok, root.begin(config));
  TEST_ASSERT_EQUAL(Error::Ok, node.begin(nodeConfig));
  TEST_ASSERT_EQUAL(Error::Ok, node.setStatus("x", 1));
  static StatusEvent event;
  TEST_ASSERT_TRUE(root.receive(event, 60000));
  node.end();

  std::atomic<int> cancelled(0);
  for (int i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL(Error::Ok, root.send(nodeBoard.radio.address(), "y", 1, [&](Delivery d) {
      cancelled += d == Delivery::Cancelled ? 1 : 0;
      // A call during end() gets an error, and does not block.
      static_cast<void>(root.setRoundInterval(Round::Seconds10));
      static_cast<void>(root.onStatus(nullptr));
    }));
  }
  std::atomic<int> returned(0);
  std::vector<std::thread> threads;
  for (int i = 0; i < 3; ++i) {
    threads.emplace_back([&] {
      std::unique_ptr<StatusEvent> mine(new StatusEvent);
      while (root.receive(*mine, kWaitForever)) {
      }
      ++returned;
    });
  }
  for (int i = 0; i < 2; ++i) {
    threads.emplace_back([&] {
      while (root.setPowerSource(PowerSource::Mains) == Error::Ok) {
      }
      ++returned;
    });
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  root.end();
  TEST_ASSERT_EQUAL(3, cancelled.load());
  for (std::thread& thread : threads) {
    thread.join();
  }
  TEST_ASSERT_EQUAL(5, returned.load());
}

void test_root_follows_its_router() {
  Air air;
  Board rootBoard(air, 1);
  Board nodeBoard(air, 2);
  RootConfig rootConfig;
  NodeConfig nodeConfig;
  rootBoard.fill(rootConfig);
  nodeBoard.fill(nodeConfig);
  rootConfig.wifi.ssid = "router";
  sim::setHostRouter(6);
  Root root;
  Node node;
  TEST_ASSERT_EQUAL(Error::Ok, root.begin(rootConfig));
  TEST_ASSERT_EQUAL(Error::Ok, node.begin(nodeConfig));
  TEST_ASSERT_TRUE(waitFor(
      [&] { return root.state() == RootState::Running && node.state() == NodeState::Connected; }));
  TEST_ASSERT_EQUAL(6, root.channel());
  TEST_ASSERT_EQUAL(6, node.channel());

  sim::setHostRouter(1);
  TEST_ASSERT_TRUE(waitFor([&] {
    return root.state() == RootState::Running && root.channel() == 1 && node.channel() == 1 &&
           node.state() == NodeState::Connected;
  }));
  sim::setHostRouter(0);
  TEST_ASSERT_TRUE(waitFor([&] { return root.state() == RootState::WithoutRouter; }));
}

void test_start_and_stop_many_times() {
  Air air;
  Board board(air, 1);
  NodeConfig config;
  board.fill(config);
  RootConfig rootConfig;
  board.fill(rootConfig);
  Node node;
  Root root;
  node.onCommand([](const Command&) {});
  root.onStatus([](const StatusEvent&) {});
  for (int i = 0; i < 100; ++i) {
    TEST_ASSERT_EQUAL(Error::Ok, node.begin(config));
    TEST_ASSERT_EQUAL(Error::Ok, node.setStatus("x", 1));
    node.end();
    TEST_ASSERT_EQUAL(0, sim::hostPlatformCount());
    TEST_ASSERT_EQUAL(Error::Ok, root.begin(rootConfig));
    root.end();
    TEST_ASSERT_EQUAL(0, sim::hostPlatformCount());
  }
}

void test_inbox_replaces_old_statuses_of_the_same_node() {
  internal::Inbox inbox;
  TEST_ASSERT_EQUAL(Error::Ok, inbox.begin(3, 4));
  const MacAddress a = {{1, 0, 0, 0, 0, 1}};
  const MacAddress b = {{1, 0, 0, 0, 0, 2}};
  const MacAddress c = {{1, 0, 0, 0, 0, 3}};
  const uint8_t bytes[] = {0, 1, 2, 3, 4};
  TEST_ASSERT_TRUE(inbox.addStatus(a, bytes, 1));
  TEST_ASSERT_TRUE(inbox.addStatus(b, bytes + 1, 1));
  TEST_ASSERT_TRUE(inbox.addStatus(a, bytes + 2, 1));
  TEST_ASSERT_TRUE(inbox.addStatus(b, bytes + 3, 1));   // Replaces the first one of b.
  TEST_ASSERT_FALSE(inbox.addStatus(c, bytes + 4, 1));  // The oldest one is lost.
  TEST_ASSERT_FALSE(inbox.addStatus(c, bytes, 5));      // Too large.
  static StatusEvent event;
  const uint8_t expected[] = {2, 3, 4};
  for (uint8_t value : expected) {
    TEST_ASSERT_TRUE(inbox.take(event));
    TEST_ASSERT_EQUAL(value, event.data[0]);
  }
  TEST_ASSERT_FALSE(inbox.take(event));
}

void test_inbox_refuses_commands_when_it_is_full() {
  internal::Inbox inbox;
  TEST_ASSERT_EQUAL(Error::Ok, inbox.begin(1, kMaxCommandBytes));
  const uint8_t bytes[] = {5, 6};
  TEST_ASSERT_TRUE(inbox.addCommand(group(1), bytes, 1));
  TEST_ASSERT_FALSE(inbox.addCommand(kNoGroups, bytes + 1, 1));
  Command command;
  TEST_ASSERT_TRUE(inbox.take(command));
  TEST_ASSERT_EQUAL(5, command.data[0]);
  TEST_ASSERT_EQUAL(group(1), command.groups);
}

void test_notices_keep_the_last_state_of_a_node() {
  internal::NoticeQueue queue;
  TEST_ASSERT_EQUAL(Error::Ok, queue.begin(2));
  internal::Notice notice;
  notice.kind = internal::Notice::Kind::NodeState;
  notice.id = MacAddress{{1, 0, 0, 0, 0, 1}};
  notice.online = true;
  TEST_ASSERT_TRUE(queue.add(notice));
  notice.kind = internal::Notice::Kind::NodePower;
  TEST_ASSERT_TRUE(queue.add(notice));
  notice.kind = internal::Notice::Kind::NodeState;
  notice.online = false;
  TEST_ASSERT_TRUE(queue.add(notice));
  notice.kind = internal::Notice::Kind::Log;
  TEST_ASSERT_FALSE(queue.add(notice));
  TEST_ASSERT_TRUE(queue.take(notice));
  TEST_ASSERT_FALSE(notice.online);
  TEST_ASSERT_TRUE(queue.take(notice));
  TEST_ASSERT_FALSE(queue.take(notice));
}

void test_peer_list_removes_the_one_that_waited_longest() {
  internal::PeerList list;
  const auto peer = [](uint8_t n) { return MacAddress{{2, 0, 0, 0, 0, n}}; };
  for (uint8_t i = 0; i < internal::PeerList::kPlaces; ++i) {
    const internal::PeerList::Change change = list.use(peer(i));
    TEST_ASSERT_TRUE(change.add);
    TEST_ASSERT_FALSE(change.remove);
  }
  TEST_ASSERT_FALSE(list.use(peer(0)).add);
  internal::PeerList::Change change = list.use(peer(100));
  TEST_ASSERT_TRUE(change.add);
  TEST_ASSERT_TRUE(change.remove);
  TEST_ASSERT_TRUE(change.removed == peer(1));
  list.forget(peer(0));
  change = list.use(peer(0));
  TEST_ASSERT_TRUE(change.add);
  TEST_ASSERT_FALSE(change.remove);
}

int main() {
  sim::setHostSpeed(kSpeed);
  UNITY_BEGIN();
  RUN_TEST(test_nothing_works_before_begin);
  RUN_TEST(test_a_failed_begin_can_be_repeated);
  RUN_TEST(test_status_and_commands_with_queues);
  RUN_TEST(test_functions_of_the_user);
  RUN_TEST(test_end_wakes_everyone_who_waits);
  RUN_TEST(test_root_follows_its_router);
  RUN_TEST(test_start_and_stop_many_times);
  RUN_TEST(test_inbox_replaces_old_statuses_of_the_same_node);
  RUN_TEST(test_inbox_refuses_commands_when_it_is_full);
  RUN_TEST(test_notices_keep_the_last_state_of_a_node);
  RUN_TEST(test_peer_list_removes_the_one_that_waited_longest);
  return UNITY_END();
}
