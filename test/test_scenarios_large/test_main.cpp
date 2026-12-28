/**
 * @file
 * @brief Scenarios with 320 nodes in 32 groups.
 *
 * The numbers are in docs/SCENARIOS.md.
 */
#include <unity.h>

#include "../support/Network.h"

using namespace nowtree;
using namespace nowtree::sim;

void setUp() {}
void tearDown() {}

namespace {

constexpr double kRound = 10.0;
constexpr size_t kNodes = 320;

/// A root in the middle of a square building, 170 m on each side.
void build(Network& net) {
  CoreProgramConfig root = Network::rootConfig(kNodes);
  root.settings.round = Round::Seconds10;
  net.add(85, 85, root);
  for (size_t i = 0; i < kNodes; ++i) {
    CoreProgramConfig config;
    config.settings.groups = group(static_cast<uint8_t>(i % 32));
    const double x = 10.0 * static_cast<double>(i % 18);
    const double y = 10.0 * static_cast<double>(i / 18);
    net.add(x + 4 * (net.places.unit() - 0.5), y + 4 * (net.places.unit() - 0.5), config);
  }
  net.world.routerOn(6);
}

/// Largest number of hops.
unsigned depth(const Network& net) {
  unsigned most = 0;
  for (NodeIndex i = 1; i < net.logs.size(); ++i) {
    most = std::max<unsigned>(most, net.core(i).distance());
  }
  return most;
}

// 17
void test_all_nodes_start_together() {
  double slowestTree = 0;
  double slowestStatus = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    build(net);
    net.world.powerOnAll();
    const double tree = net.runUntil([&] { return net.allUnder(0) && net.allOnChannel(6); }, 300);
    CHECK_SEED(tree >= 0, seed);
    const double status = net.runUntil([&] { return net.fresh(3 * kRound) == 1.0; }, 300);
    CHECK_SEED(status >= 0, seed);
    slowestTree = std::max(slowestTree, tree);
    slowestStatus = std::max(slowestStatus, tree + status);
    // It must also stay stable.
    for (int i = 0; i < 12; ++i) {
      net.run(kRound);
      CHECK_SEED(net.world.metrics().isOneTree(0) && net.fresh(3 * kRound) >= 0.95, seed);
    }
  }
  std::printf("RESULT 17: one tree after at most %.1f s, a status of each node after %.1f s\n",
              slowestTree, slowestStatus);
}

// 16
void test_large_network() {
  double lowest = 1.0;
  double busiest = 0.0;
  double highestUse = 0.0;
  unsigned deepest = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    build(net);
    net.world.powerOnAll();
    net.run(120);
    net.world.restartMeasurement();
    double sum = 0;
    const int rounds = 30;
    for (int i = 0; i < rounds; ++i) {
      net.run(kRound);
      const double fresh = i < 3 ? 1.0 : net.fresh(3 * kRound);
      sum += fresh;
      lowest = std::min(lowest, fresh);
    }
    CHECK_SEED(sum / rounds >= 0.95, seed);
    busiest = std::max(busiest, net.world.busyShare(0));
    highestUse = std::max(highestUse, net.world.channelUse(0));
    deepest = std::max(deepest, depth(net));

    // A command to one of the 32 groups reaches its 10 members.
    uint32_t handle = 0;
    CHECK_SEED(net.logs[0]->program->sendGroupCommand(group(5), {5}, handle) == Error::Ok, seed);
    net.run(3 * kRound);
    size_t runs = 0;
    for (NodeIndex i = 1; i <= kNodes; ++i) {
      const bool member = (i - 1) % 32 == 5;
      CHECK_SEED(net.logs[i]->commands.size() == (member ? 1U : 0U), seed);
      runs += net.logs[i]->commands.size();
    }
    CHECK_SEED(runs == kNodes / 32, seed);
  }
  std::printf(
      "RESULT 16: %.2f%% fresh at the worst moment, %u hops, air near the root busy %.1f%%, "
      "channel use by the formula %.1f%%\n",
      100 * lowest, deepest, 100 * busiest, 100 * highestUse);
}

}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_SCENARIO(test_all_nodes_start_together);
  RUN_SCENARIO(test_large_network);
  return UNITY_END();
}
