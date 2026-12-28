/**
 * @file
 * @brief Scenarios about boards that lost their message counter, or were off for long.
 *
 * The numbers are in docs/SCENARIOS.md.
 */
#include <unity.h>

#include "../support/Network.h"
#include "nowtree/internal/Messages.h"

using namespace nowtree;
using namespace nowtree::sim;

void setUp() {}
void tearDown() {}

namespace {

constexpr double kRound = 5.0;

/// Higher than every first number of a new board. So a board that starts again
/// is always below its old numbers, which is the hard case.
constexpr uint32_t kOldLimit = 2500000000U;

uint32_t savedLimit(Network& net, NodeIndex node) {
  uint8_t raw[4] = {0};
  size_t size = 0;
  net.world.host(node).storage().read("counter", raw, sizeof(raw), size);
  return static_cast<uint32_t>(raw[0]) | static_cast<uint32_t>(raw[1]) << 8 |
         static_cast<uint32_t>(raw[2]) << 16 | static_cast<uint32_t>(raw[3]) << 24;
}

void useHighNumbers(Network& net) {
  const uint8_t raw[4] = {static_cast<uint8_t>(kOldLimit), static_cast<uint8_t>(kOldLimit >> 8),
                          static_cast<uint8_t>(kOldLimit >> 16),
                          static_cast<uint8_t>(kOldLimit >> 24)};
  for (NodeIndex i = 0; i < net.logs.size(); ++i) {
    net.world.host(i).storage().write("counter", raw, sizeof(raw));
  }
}

/// The board loses power and everything that it saved.
void erase(Network& net, NodeIndex node) {
  net.world.powerOff(node);
  for (const char* key : {"counter", "channel", "netkeys", "nodes"}) {
    net.world.host(node).storage().remove(key);
  }
}

bool isLastNumber(const RadioFrame& frame) {
  return frame.size > 4 &&
         (frame.data[4] & 0x1F) == static_cast<uint8_t>(internal::MessageType::LastNumber);
}

/// Counts the LAST_NUMBER messages that arrive at any board.
void countLastNumbers(Network& net, size_t& count) {
  for (const std::shared_ptr<CoreLog>& log : net.logs) {
    log->tap = [&count](const RadioFrame& frame) { count += isLastNumber(frame) ? 1 : 0; };
  }
}

/// Runs until the root knows a status of every node that was written after now.
double untilAllReport(Network& net, double limitSeconds) {
  const SimTime start = net.world.now();
  return net.runUntil(
      [&] {
        const double passed = static_cast<double>(net.world.now() - start) / kSecond;
        return passed > 0 && net.allUnder(0) && net.fresh(passed) == 1.0;
      },
      limitSeconds);
}

// 28
void test_erased_boards_come_back() {
  double slowestNode = 0;
  double slowestRoot = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed, seed % 2 == 0 ? 0.2 : 0.0);
    net.add(0, 0, Network::rootConfig());
    net.addGrid(19, 5, 25.0, 20.0, 5.0);
    useHighNumbers(net);
    net.world.routerOn(6);
    net.world.powerOnAll();
    net.run(60);

    const NodeIndex node = static_cast<NodeIndex>(1 + seed % 19);
    erase(net, node);
    net.run(1);
    net.world.powerOn(node);
    CHECK_SEED(savedLimit(net, node) < kOldLimit, seed);
    const double back = untilAllReport(net, 60);
    CHECK_SEED(back >= 0, seed);
    CHECK_SEED(savedLimit(net, node) > kOldLimit, seed);
    slowestNode = std::max(slowestNode, back);
    uint32_t handle = 0;
    net.logs[0]->program->sendCommand(addressOf(node), {1}, handle);
    net.run(20);
    CHECK_SEED(net.logs[node]->commands.size() == 1, seed);

    // The same with the root.
    erase(net, 0);
    net.run(1);
    net.world.powerOn(0);
    const double rootBack = untilAllReport(net, 120);
    CHECK_SEED(rootBack >= 0, seed);
    CHECK_SEED(savedLimit(net, 0) > kOldLimit, seed);
    slowestRoot = std::max(slowestRoot, rootBack);
  }
  std::printf("RESULT 28: a node is back after %.1f s, a root after %.1f s\n", slowestNode,
              slowestRoot);
}

// 29
void test_only_a_far_board_remembers() {
  double slowest = 0;
  for (const uint64_t seed : seeds()) {
    // A row, so each board hears only the next ones. The last one is erased.
    Network net(seed);
    net.add(0, 0, Network::rootConfig());
    for (int i = 1; i <= 5; ++i) {
      net.add(40.0 * i, 4 * net.places.unit(), Network::nodeConfig());
    }
    useHighNumbers(net);
    net.world.routerOn(6);
    net.world.powerOnAll();
    net.run(90);
    CHECK_SEED(net.allUnder(0) && net.core(5).distance() >= 3, seed);
    erase(net, 5);
    // All boards between it and the root forget its numbers.
    for (NodeIndex i = 1; i <= 4; ++i) {
      net.world.powerOff(i);
      net.world.powerOn(i);
    }
    net.run(30);
    net.world.powerOn(5);
    const double back = untilAllReport(net, 120);
    CHECK_SEED(back >= 0, seed);
    CHECK_SEED(savedLimit(net, 5) > kOldLimit, seed);
    slowest = std::max(slowest, back);
  }
  std::printf("RESULT 29: back after %.1f s\n", slowest);
}

// 30
void test_board_returns_after_a_long_time() {
  double slowest = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.startTwenty();
    const NodeIndex node = static_cast<NodeIndex>(1 + seed % 19);
    net.world.powerOff(node);
    net.run(24 * 3600);
    size_t lastNumbers = 0;
    countLastNumbers(net, lastNumbers);
    const SimTime on = net.world.now();
    net.world.powerOn(node);
    const double back = untilAllReport(net, 60);
    CHECK_SEED(back >= 0, seed);
    slowest = std::max(slowest, back);
    net.run(60);
    // It kept its counter, so nobody has to help it.
    CHECK_SEED(lastNumbers == 0, seed);
    for (NodeIndex i = 0; i < 20; ++i) {
      CHECK_SEED(!net.reported(i, DiagnosticType::NodeRejected, DiagnosticReason::OldCounter, on),
                 seed);
    }
  }
  std::printf("RESULT 30: back after %.1f s\n", slowest);
}

/// A message that somebody recorded.
struct Recorded {
  RadioFrame frame;           ///< The message. Its data pointer is not valid.
  std::vector<uint8_t> data;  ///< The bytes.
};

void inject(const Network& net, NodeIndex to, const Recorded& old) {
  RadioFrame frame = old.frame;
  frame.data = old.data.data();
  frame.channel = net.core(to).channel();
  net.logs[to]->program->onFrame(frame);
}

// 31
void test_recorded_last_numbers_do_nothing() {
  size_t injected = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.add(0, 0, Network::rootConfig());
    net.addGrid(5, 3, 25.0, 20.0, 5.0);
    useHighNumbers(net);
    net.world.routerOn(6);
    net.world.powerOnAll();
    net.run(60);

    // Record how node 3 gets its number, and also its messages.
    std::vector<Recorded> answers;
    std::vector<Recorded> messages;
    net.logs[3]->tap = [&answers](const RadioFrame& frame) {
      if (isLastNumber(frame)) {
        answers.push_back(
            Recorded{frame, std::vector<uint8_t>(frame.data, frame.data + frame.size)});
      }
    };
    net.logs[0]->tap = [&messages](const RadioFrame& frame) {
      if (frame.from == addressOf(3)) {
        messages.push_back(
            Recorded{frame, std::vector<uint8_t>(frame.data, frame.data + frame.size)});
      }
    };
    erase(net, 3);
    net.world.powerOn(3);
    CHECK_SEED(untilAllReport(net, 60) >= 0, seed);
    net.run(60);
    net.logs[3]->tap = nullptr;
    net.logs[0]->tap = nullptr;
    CHECK_SEED(!answers.empty() && !messages.empty(), seed);

    // A working node does not change its numbers, whatever arrives.
    const uint32_t before = savedLimit(net, 3);
    for (const Recorded& old : answers) {
      inject(net, 3, old);
    }
    for (const Recorded& old : messages) {
      inject(net, 0, old);
      net.run(0.2);
    }
    CHECK_SEED(savedLimit(net, 3) == before, seed);
    CHECK_SEED(net.isHealthy(0, 6, 3 * kRound), seed);

    // The node is erased again, alone with the attacker. The old answers must
    // not lead it to numbers that it used after they were recorded.
    for (NodeIndex i = 0; i < 6; ++i) {
      net.world.powerOff(i);
    }
    erase(net, 3);
    net.world.powerOn(3);
    const uint32_t alone = savedLimit(net, 3);
    CHECK_SEED(alone < kOldLimit, seed);
    for (int repeat = 0; repeat < 20; ++repeat) {
      for (const Recorded& old : answers) {
        inject(net, 3, old);
        ++injected;
      }
      net.run(0.1);
    }
    CHECK_SEED(savedLimit(net, 3) == alone, seed);
  }
  std::printf("RESULT 31: %u recorded answers, none had an effect\n",
              static_cast<unsigned>(injected));
}

}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_SCENARIO(test_erased_boards_come_back);
  RUN_SCENARIO(test_only_a_far_board_remembers);
  RUN_SCENARIO(test_board_returns_after_a_long_time);
  RUN_SCENARIO(test_recorded_last_numbers_do_nothing);
  return UNITY_END();
}
