/**
 * @file
 * @brief Scenarios about two networks, attacks, wake-ups and large messages.
 *
 * The numbers are in docs/SCENARIOS.md. Scenarios 14 and 15 use the real
 * encryption.
 */
#include <unity.h>

#include "../support/Network.h"
#include "nowtree/platform/MbedtlsCrypto.h"

using namespace nowtree;
using namespace nowtree::sim;

void setUp() {}
void tearDown() {}

namespace {

constexpr double kRound = 5.0;

std::unique_ptr<ICrypto> realCrypto() {
  return std::unique_ptr<ICrypto>(new platform::MbedtlsCrypto());
}

/// Checks the tree of one network when there are several.
bool isUnder(const Network& net, NodeIndex root, uint32_t network, uint8_t channel) {
  for (NodeIndex i = 0; i < net.logs.size(); ++i) {
    if (net.world.host(i).network() == network &&
        (net.core(i).rootId() != addressOf(root) || net.core(i).channel() != channel)) {
      return false;
    }
  }
  return net.world.metrics().isOneTree(network);
}

// 14
void test_two_networks_on_one_channel() {
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    // The boards of both networks are mixed in the same rooms.
    CoreProgramConfig root = Network::rootConfig();
    CoreProgramConfig node = Network::nodeConfig();
    root.makeCrypto = realCrypto;
    node.makeCrypto = realCrypto;
    node.settings.groups = group(1);
    for (uint32_t network = 0; network < 2; ++network) {
      if (network == 1) {
        // The same name, so only the password separates them.
        root.password = "another-password";
        node.password = "another-password";
      }
      net.add(5.0 * network, 0, root, network);
      for (int i = 0; i < 9; ++i) {
        net.add(20.0 + 25.0 * (i % 3) + 5.0 * network, 25.0 * (i / 3), node, network);
      }
      net.world.routerOn(6, network);
    }
    net.world.powerOnAll();
    net.run(60);
    CHECK_SEED(isUnder(net, 0, 0, 6) && isUnder(net, 10, 1, 6), seed);

    // A group command of one network does not run in the other one.
    uint32_t handle = 0;
    net.logs[0]->program->sendGroupCommand(group(1), {1}, handle);
    net.run(20);
    for (NodeIndex i = 0; i < 20; ++i) {
      CHECK_SEED(net.logs[i]->commands.size() == (i >= 1 && i <= 9 ? 1U : 0U), seed);
    }

    // One network moves, and the other one stays.
    net.world.setRouterChannel(11, 1);
    net.run(30);
    CHECK_SEED(isUnder(net, 0, 0, 6) && isUnder(net, 10, 1, 11), seed);
    CHECK_SEED(net.world.metrics().freshShare(0, 15 * kSecond) == 1.0, seed);
    CHECK_SEED(net.world.metrics().freshShare(1, 15 * kSecond) == 1.0, seed);

    // The other root goes. Its nodes lead themselves, and do not join us.
    net.world.powerOff(10);
    net.run(120);
    for (NodeIndex i = 11; i < 20; ++i) {
      CHECK_SEED(net.core(i).rootId() == addressOf(11), seed);
    }
    std::vector<TopologyEntry> known(32);
    CHECK_SEED(net.core(0).topology(known.data(), known.size()) == 9, seed);
  }
}

/// A message that somebody recorded.
struct Recorded {
  NodeIndex to;               ///< Who received it.
  RadioFrame frame;           ///< The message. Its data pointer is not valid.
  std::vector<uint8_t> data;  ///< The bytes.
};

/// Gives a board a message, as if it came from the radio.
void inject(const Network& net, NodeIndex to, RadioFrame frame, const std::vector<uint8_t>& data) {
  frame.data = data.data();
  frame.size = data.size();
  frame.channel = net.core(to).channel();
  net.logs[to]->program->onFrame(frame);
}

// 15
void test_forged_old_and_damaged_messages() {
  size_t injected = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    CoreProgramConfig root = Network::rootConfig();
    CoreProgramConfig node = Network::nodeConfig();
    root.makeCrypto = realCrypto;
    node.makeCrypto = realCrypto;
    node.settings.groups = group(1);
    net.add(0, 0, root);
    net.addGrid(11, 4, 25.0, 20.0, 5.0, node);

    // Record everything: the start, commands and a channel move.
    std::vector<Recorded> recorded;
    bool recording = true;
    for (NodeIndex i = 0; i < 12; ++i) {
      net.logs[i]->tap = [&recorded, &recording, i](const RadioFrame& frame) {
        if (recording) {
          recorded.push_back(
              Recorded{i, frame, std::vector<uint8_t>(frame.data, frame.data + frame.size)});
        }
      };
    }
    net.world.routerOn(6);
    net.world.powerOnAll();
    net.run(40);
    uint32_t handle = 0;
    net.logs[0]->program->sendGroupCommand(group(1), {1}, handle);
    net.logs[0]->program->sendCommand(addressOf(4), {2}, handle);
    net.run(20);
    net.world.setRouterChannel(1);
    net.run(40);
    CHECK_SEED(net.isHealthy(0, 1, 3 * kRound), seed);
    recording = false;
    CHECK_SEED(recorded.size() > 500, seed);

    const SimTime start = net.world.now();
    SimRandom random(seed, 99);
    // Four attacks with each recorded message, spread over a few minutes.
    for (size_t i = 0; i < recorded.size(); ++i) {
      const Recorded& old = recorded[i];
      const std::vector<uint8_t>& data = old.data;
      inject(net, old.to, old.frame, data);
      // Another board gets it too, and it seems to come from the root.
      RadioFrame moved = old.frame;
      moved.from = addressOf(0);
      inject(net, static_cast<NodeIndex>(1 + random.next() % 11), moved, data);

      std::vector<uint8_t> damaged = data;
      const uint64_t bit = random.next() % (damaged.size() * 8);
      damaged[bit / 8] = static_cast<uint8_t>(damaged[bit / 8] ^ 1U << (bit % 8));
      inject(net, old.to, old.frame, damaged);

      damaged = data;
      damaged.resize(random.next() % damaged.size());
      inject(net, old.to, old.frame, damaged);

      std::vector<uint8_t> noise(1 + random.next() % kFrameBytesV1);
      for (uint8_t& value : noise) {
        value = static_cast<uint8_t>(random.next());
      }
      // The start of a real message, so that the noise gets past the first checks.
      std::copy(data.begin(), data.begin() + std::min<size_t>(random.next() % 16, noise.size()),
                noise.begin());
      inject(net, old.to, old.frame, noise);
      injected += 5;
      net.run(0.05);
    }
    net.run(30);

    CHECK_SEED(net.isHealthy(0, 1, 3 * kRound), seed);
    for (NodeIndex i = 0; i < 12; ++i) {
      for (const DiagnosticRecord& record : net.logs[i]->diagnostics) {
        // Nobody moved, and nobody lost the root.
        CHECK_SEED(record.time < start || record.event.type == DiagnosticType::NodeRejected ||
                       (record.event.type == DiagnosticType::ParentChanged &&
                        record.event.reason == DiagnosticReason::BetterParent),
                   seed);
      }
      const size_t expected = i == 0 ? 0U : i == 4 ? 2U : 1U;
      CHECK_SEED(net.logs[i]->commands.size() == expected, seed);
      CHECK_SEED(i == 0 || net.core(i).stats().rejectedFrames > 0, seed);
    }
    bool wrongTag = false;
    bool oldCounter = false;
    for (NodeIndex i = 0; i < 12; ++i) {
      wrongTag = wrongTag ||
                 net.reported(i, DiagnosticType::NodeRejected, DiagnosticReason::WrongTag, start);
      oldCounter = oldCounter || net.reported(i, DiagnosticType::NodeRejected,
                                              DiagnosticReason::OldCounter, start);
    }
    CHECK_SEED(wrongTag && oldCounter, seed);
  }
  std::printf("RESULT 15: %u bad messages, none had an effect\n", static_cast<unsigned>(injected));
}

// 23
void test_no_useless_wake_ups() {
  double most = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.startTwenty(6);
    std::vector<uint64_t> timers;
    std::vector<uint32_t> sent;
    std::vector<uint64_t> wakes;
    for (NodeIndex i = 0; i < 20; ++i) {
      timers.push_back(net.logs[i]->timerCalls);
      sent.push_back(net.core(i).stats().sentFrames);
      wakes.push_back(net.world.host(i).wakeUps());
    }
    net.world.restartMeasurement();
    net.run(3600);
    for (NodeIndex i = 0; i < 20; ++i) {
      // Each timer must start a message. A wake-up without one is useless. The
      // radio wakes the board only for messages and at the end of a send.
      const uint64_t timerCalls = net.logs[i]->timerCalls - timers[i];
      const uint64_t messages = net.core(i).stats().sentFrames - sent[i];
      CHECK_SEED(timerCalls <= messages, seed);
      // A node has two deadlines in each round: its BEACON and its STATUS.
      CHECK_SEED(timerCalls <= (i == 0 ? 1.1 : 2.1) * 3600 / kRound, seed);
      const uint64_t wakeUps = net.world.host(i).wakeUps() - wakes[i];
      CHECK_SEED(wakeUps <= timerCalls + messages + net.world.medium().counters(i).framesReceived,
                 seed);
      most = std::max(most, static_cast<double>(wakeUps) / 3600);
    }
  }
  std::printf("RESULT 23: at most %.1f wake-ups per second\n", most);
}

// 27
void test_small_and_large_boards() {
  constexpr size_t kLarge = 600;
  size_t arrived = 0;
  size_t blocked = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    CoreProgramConfig root = Network::rootConfig();
    root.settings.largeMessages = true;
    root.settings.maxStatusBytes = kMaxStatusBytesV2;
    net.add(0, 0, root);
    CoreProgramConfig small = Network::nodeConfig();
    CoreProgramConfig large = Network::nodeConfig();
    large.settings.largeMessages = true;
    large.statusBytes = kLarge;
    for (int i = 0; i < 19; ++i) {
      net.add(20.0 + 25.0 * (i % 5) + 4 * net.places.unit(), 5.0 + 25.0 * (i / 5),
              net.places.unit() < 0.4 ? small : large);
    }
    net.world.routerOn(6);
    net.world.powerOnAll();
    // Every message that a V1 board gets must fit.
    size_t largest = 0;
    for (NodeIndex i = 1; i < 20; ++i) {
      if (!net.core(i).usesLargeMessages()) {
        net.logs[i]->tap = [&largest](const RadioFrame& frame) {
          largest = std::max(largest, frame.size);
        };
      }
    }
    net.run(120);
    net.logs[0]->statusSizes.clear();
    net.run(600);
    CHECK_SEED(net.allUnder(0) && largest <= kFrameBytesV1, seed);
    for (NodeIndex i = 0; i < 20; ++i) {
      CHECK_SEED(net.world.medium().counters(i).lostTooLarge == 0, seed);
    }

    for (NodeIndex i = 1; i < 20; ++i) {
      // Look for a V1 board on the way to the root.
      bool isBlocked = false;
      for (NodeIndex on = i; on != 0; on = nodeOf(net.core(on).parent())) {
        isBlocked = isBlocked || !net.core(on).usesLargeMessages();
      }
      const Error error = net.logs[i]->program->setStatusSize(kLarge);
      if (net.core(i).usesLargeMessages()) {
        CHECK_SEED(isBlocked == net.reported(i, DiagnosticType::LargeStatusBlocked,
                                             DiagnosticReason::None, 60 * kSecond),
                   seed);
      }
      CHECK_SEED(error == (isBlocked ? Error::PayloadTooLarge : Error::Ok), seed);
      blocked += isBlocked ? 1 : 0;
    }
    for (const size_t size : net.logs[0]->statusSizes) {
      arrived += size == kLarge ? 1 : 0;
    }
  }
  TEST_ASSERT_TRUE(arrived > 0 && blocked > 0);
  std::printf("RESULT 27: %u large statuses arrived, %u nodes got a clear error\n",
              static_cast<unsigned>(arrived), static_cast<unsigned>(blocked));
}

}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_SCENARIO(test_two_networks_on_one_channel);
  RUN_SCENARIO(test_forged_old_and_damaged_messages);
  RUN_SCENARIO(test_no_useless_wake_ups);
  RUN_SCENARIO(test_small_and_large_boards);
  return UNITY_END();
}
