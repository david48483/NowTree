/**
 * @file
 * @brief Scenarios about channels, islands, the router and power failures.
 *
 * The numbers are in docs/SCENARIOS.md. Each scenario also checks that the
 * history of the boards shows the right reason (number 22).
 */
#include <unity.h>

#include "../support/Network.h"

using namespace nowtree;
using namespace nowtree::sim;

void setUp() {}
void tearDown() {}

namespace {

constexpr double kRound = 5.0;
constexpr double kHour = 3600.0;

/// Counts the nodes that reported a channel change with this reason.
size_t countReported(const Network& net, DiagnosticReason reason, SimTime since) {
  size_t count = 0;
  for (NodeIndex i = 0; i < net.logs.size(); ++i) {
    count += net.reported(i, DiagnosticType::ChannelChanged, reason, since) ? 1 : 0;
  }
  return count;
}

/// Checks that no board changed its channel since a time.
bool nobodyMoved(const Network& net, SimTime since) {
  for (const auto& log : net.logs) {
    for (const DiagnosticRecord& record : log->diagnostics) {
      if (record.time >= since && record.event.type == DiagnosticType::ChannelChanged) {
        return false;
      }
    }
  }
  return true;
}

// 9
void test_router_changes_channel() {
  double slowest = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.startTwenty(6);
    CHECK_SEED(net.isHealthy(0, 6, 3 * kRound), seed);
    const SimTime start = net.world.now();
    net.world.setRouterChannel(11);
    const double moved = net.runUntil([&] { return net.allOnChannel(11); }, 60);
    CHECK_SEED(moved >= 0, seed);
    // All statuses are back when each node sent one after the move.
    const SimTime movedAt = net.world.now();
    const double back = net.runUntil(
        [&] {
          const double age = static_cast<double>(net.world.now() - movedAt) / kSecond;
          return net.isHealthy(0, 11, age);
        },
        5 * kRound);
    CHECK_SEED(back >= 0, seed);
    slowest = std::max(slowest, moved + back);
    CHECK_SEED(moved + back <= 5 * kRound, seed);
    CHECK_SEED(net.reported(0, DiagnosticType::RouterLost, DiagnosticReason::None, start), seed);
    CHECK_SEED(
        net.reported(0, DiagnosticType::ChannelChanged, DiagnosticReason::RouterMoved, start),
        seed);
    CHECK_SEED(countReported(net, DiagnosticReason::FollowedRoot, start) == 19, seed);
    CHECK_SEED(net.inHistory(5, DiagnosticType::ChannelChanged, DiagnosticReason::FollowedRoot),
               seed);
    CHECK_SEED(net.runUntil([&] { return net.core(0).rootState() == RootState::Running; }, 10) >= 0,
               seed);
  }
  std::printf("RESULT 9: all statuses back after at most %.1f s\n", slowest);
}

// 10
void test_node_misses_the_move() {
  double slowest = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.startTwenty(6);
    const NodeIndex deaf = static_cast<NodeIndex>(1 + seed % 19);
    const SimTime start = net.world.now();
    for (NodeIndex i = 0; i < 20; ++i) {
      net.world.medium().setLinkLoss(i, deaf, 1.0);
    }
    net.world.setRouterChannel(1);
    net.run(12);
    CHECK_SEED(net.core(deaf).channel() == 6 && net.core(0).channel() == 1, seed);
    for (NodeIndex i = 0; i < 20; ++i) {
      net.world.medium().setLinkLoss(i, deaf, 0.0);
    }
    const double seconds = net.runUntil([&] { return net.isHealthy(0, 1, 3 * kRound); }, 60);
    CHECK_SEED(seconds >= 0, seed);
    slowest = std::max(slowest, seconds);
    CHECK_SEED(
        net.reported(deaf, DiagnosticType::ChannelChanged, DiagnosticReason::FoundByScan, start),
        seed);
  }
  std::printf("RESULT 10: the node is back at most %.1f s after it can hear again\n", slowest);
}

// 11
void test_router_goes_away() {
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.startTwenty(6);
    const SimTime start = net.world.now();
    net.world.routerOff();
    double lowest = 1.0;
    for (int i = 0; i < 120; ++i) {
      net.run(kRound);
      lowest = std::min(lowest, net.fresh(3 * kRound));
      CHECK_SEED(net.allUnder(0) && net.allOnChannel(6), seed);
    }
    CHECK_SEED(lowest == 1.0, seed);
    CHECK_SEED(nobodyMoved(net, start), seed);
    CHECK_SEED(net.core(0).rootState() == RootState::WithoutRouter, seed);
    CHECK_SEED(net.inHistory(0, DiagnosticType::RouterLost, DiagnosticReason::None), seed);
    uint32_t handle = 0;
    CHECK_SEED(net.logs[0]->program->sendCommand(addressOf(9), {1}, handle) == Error::Ok, seed);
    net.run(10);
    CHECK_SEED(net.logs[9]->commands.size() == 1, seed);
    net.world.routerOn(6);
    CHECK_SEED(net.runUntil([&] { return net.core(0).rootState() == RootState::Running; }, 70) >= 0,
               seed);
    CHECK_SEED(net.inHistory(0, DiagnosticType::RouterFound, DiagnosticReason::None), seed);
  }
}

/// Two groups of nodes without a root. The gap decides if they can hear each other.
void addIslands(Network& net, double gap) {
  net.addGrid(6, 3, 25.0);
  net.addGrid(6, 3, 25.0, 50.0 + gap, 0.0);
  for (NodeIndex i = 0; i < 12; ++i) {
    net.saveChannel(i, i < 6 ? 1 : 11);
  }
}

// 12
void test_node_joins_two_islands() {
  double slowest = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    // Only a board in the middle hears both.
    addIslands(net, 70.0);
    const NodeIndex middle = net.add(85, 12, Network::nodeConfig());
    for (NodeIndex i = 0; i < 6; ++i) {
      for (NodeIndex j = 6; j < 12; ++j) {
        net.world.medium().setLinkLoss(i, j, 1.0);
        net.world.medium().setLinkLoss(j, i, 1.0);
      }
    }
    for (NodeIndex i = 0; i < 12; ++i) {
      net.world.powerOn(i);
    }
    net.run(60);
    CHECK_SEED(net.leaders() == 2, seed);
    CHECK_SEED(net.core(0).channel() == 1 && net.core(6).channel() == 11, seed);
    const SimTime start = net.world.now();
    net.world.powerOn(middle);
    const double seconds = net.runUntil([&] { return net.allUnder(0) && net.allOnChannel(1); }, 60);
    CHECK_SEED(seconds >= 0, seed);
    slowest = std::max(slowest, seconds);
    CHECK_SEED(
        net.reported(8, DiagnosticType::ChannelChanged, DiagnosticReason::FollowedRoot, start) ||
            net.reported(8, DiagnosticType::ChannelChanged, DiagnosticReason::FoundByScan, start),
        seed);
    bool merged = false;
    for (NodeIndex i = 6; i < 12; ++i) {
      merged = merged ||
               net.reported(i, DiagnosticType::IslandsMerged, DiagnosticReason::BetterRoot, start);
    }
    CHECK_SEED(merged, seed);
  }
  std::printf("RESULT 12: one network after at most %.1f s\n", slowest);
}

// 13
void test_two_islands_find_each_other() {
  double slowest = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    addIslands(net, 20.0);
    // Both islands are old and calm when they come into range. This is the
    // hardest case, because their leaders scan rarely by then.
    for (NodeIndex i = 0; i < 6; ++i) {
      for (NodeIndex j = 6; j < 12; ++j) {
        net.world.medium().setLinkLoss(i, j, 1.0);
        net.world.medium().setLinkLoss(j, i, 1.0);
      }
    }
    net.world.powerOnAll();
    net.run(1200 + 17.0 * static_cast<double>(seed));
    CHECK_SEED(net.leaders() == 2 && !net.allOnChannel(1), seed);
    for (NodeIndex i = 0; i < 6; ++i) {
      for (NodeIndex j = 6; j < 12; ++j) {
        net.world.medium().setLinkLoss(i, j, 0.0);
        net.world.medium().setLinkLoss(j, i, 0.0);
      }
    }
    const double seconds =
        net.runUntil([&] { return net.allUnder(0) && net.allOnChannel(1); }, 180);
    CHECK_SEED(seconds >= 0, seed);
    slowest = std::max(slowest, seconds);
  }
  std::printf("RESULT 13: one network after at most %.1f s\n", slowest);
}

// 18
void test_router_moved_while_root_was_off() {
  double slowest = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.startTwenty(6);
    net.world.powerOff(0);
    // A short time, or long enough for a temporary leader.
    net.run(seed % 2 == 0 ? 3 : 90);
    net.world.setRouterChannel(3);
    const SimTime start = net.world.now();
    net.world.powerOn(0);
    const double seconds = net.runUntil([&] { return net.isHealthy(0, 3, 2 * kRound); }, 60);
    CHECK_SEED(seconds >= 0, seed);
    slowest = std::max(slowest, seconds);
    CHECK_SEED(
        net.reported(0, DiagnosticType::ChannelChanged, DiagnosticReason::RouterMoved, start),
        seed);
    CHECK_SEED(countReported(net, DiagnosticReason::FollowedRoot, start) +
                       countReported(net, DiagnosticReason::FoundByScan, start) >=
                   19,
               seed);
  }
  std::printf("RESULT 18: all on the new channel after at most %.1f s\n", slowest);
}

// 19
void test_router_moved_while_nodes_were_off() {
  double slowest = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.startTwenty(6);
    for (NodeIndex i = 13; i < 20; ++i) {
      net.world.powerOff(i);
    }
    net.run(20);
    net.world.setRouterChannel(9);
    net.run(60);
    CHECK_SEED(net.allUnder(0) && net.allOnChannel(9), seed);
    const SimTime start = net.world.now();
    for (NodeIndex i = 13; i < 20; ++i) {
      net.world.powerOn(i);
    }
    const double seconds = net.runUntil([&] { return net.isHealthy(0, 9, 3 * kRound); }, 60);
    CHECK_SEED(seconds >= 0, seed);
    slowest = std::max(slowest, seconds);
    CHECK_SEED(countReported(net, DiagnosticReason::FoundByScan, start) >= 1, seed);
    for (NodeIndex i = 13; i < 20; ++i) {
      CHECK_SEED(
          net.reported(i, DiagnosticType::ChannelChanged, DiagnosticReason::FoundByScan, start) ||
              net.reported(i, DiagnosticType::ChannelChanged, DiagnosticReason::FollowedRoot,
                           start),
          seed);
    }
  }
  std::printf("RESULT 19: the nodes are back after at most %.1f s\n", slowest);
}

// 20
void test_router_moves_ten_times_in_a_day() {
  double slowest = 0;
  double lowest = 1.0;
  for (const uint64_t seed : seeds()) {
    Network net(seed, 0.2);
    net.startTwenty(6);
    uint8_t channel = 6;
    for (int change = 0; change < 10; ++change) {
      // Another channel each time, and not always the same distance.
      channel = static_cast<uint8_t>(1 + (channel + 2 + (seed + change) % 7) % 11);
      net.world.setRouterChannel(channel);
      const double seconds =
          net.runUntil([&] { return net.allUnder(0) && net.allOnChannel(channel); }, 300);
      CHECK_SEED(seconds >= 0, seed);
      slowest = std::max(slowest, seconds);
      net.run(2.4 * kHour - seconds - 60);
      CHECK_SEED(net.allUnder(0) && net.allOnChannel(channel), seed);
      double sum = 0;
      for (int i = 0; i < 12; ++i) {
        net.run(kRound);
        sum += net.fresh(3 * kRound) / 12;
      }
      lowest = std::min(lowest, sum);
      CHECK_SEED(sum >= 0.99, seed);
    }
  }
  std::printf("RESULT 20: all moved after at most %.1f s, %.2f%% fresh in the worst minute\n",
              slowest, 100 * lowest);
}

// 21
void test_router_returns_during_the_move() {
  double slowest = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.startTwenty(6);
    net.world.setRouterChannel(11);
    // From the search of the root until after the move.
    net.run(2.0 + 0.4 * static_cast<double>(seed));
    net.world.setRouterChannel(6);
    const double seconds = net.runUntil(
        [&] {
          return net.isHealthy(0, 6, 3 * kRound) && net.core(0).rootState() == RootState::Running;
        },
        120);
    CHECK_SEED(seconds >= 0, seed);
    slowest = std::max(slowest, seconds);
    net.run(60);
    CHECK_SEED(net.isHealthy(0, 6, 3 * kRound), seed);
  }
  std::printf("RESULT 21: all back on the old channel after at most %.1f s\n", slowest);
}

/// Power failure: all boards go to battery, and the router turns off.
void failPower(Network& net) {
  for (NodeIndex i = 0; i < net.logs.size(); ++i) {
    if (net.isOn(i)) {
      net.world.setOnBattery(i, true);
    }
  }
  net.world.routerOff();
}

/// The power is back for all boards that are on.
void restorePower(Network& net) {
  for (NodeIndex i = 0; i < net.logs.size(); ++i) {
    if (net.isOn(i)) {
      net.world.setOnBattery(i, false);
    }
  }
}

/// Scenarios 24 and 25: two hours on battery.
void runPowerFailure(uint8_t channelAfter) {
  double slowest = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.startTwenty(6);
    const SimTime start = net.world.now();
    failPower(net);
    for (int i = 0; i < 120; ++i) {
      net.run(60);
      CHECK_SEED(net.isHealthy(0, 6, 3 * kRound), seed);
    }
    CHECK_SEED(nobodyMoved(net, start), seed);
    CHECK_SEED(net.logs[0]->powerEvents.size() == 19, seed);
    CHECK_SEED(net.logs[0]->nodeEvents.size() == 19, seed);
    for (NodeIndex i = 0; i < 20; ++i) {
      CHECK_SEED(net.inHistory(i, DiagnosticType::PowerSourceChanged, DiagnosticReason::None),
                 seed);
    }
    const SimTime back = net.world.now();
    restorePower(net);
    net.world.routerOn(channelAfter);
    const double seconds = net.runUntil(
        [&] {
          return net.core(0).rootState() == RootState::Running && net.allOnChannel(channelAfter) &&
                 net.allUnder(0);
        },
        180);
    CHECK_SEED(seconds >= 0, seed);
    slowest = std::max(slowest, seconds);
    net.run(3 * kRound);
    CHECK_SEED(net.isHealthy(0, channelAfter, 3 * kRound), seed);
    if (channelAfter == 6) {
      CHECK_SEED(nobodyMoved(net, back), seed);
    } else {
      CHECK_SEED(net.inHistory(0, DiagnosticType::ChannelChanged, DiagnosticReason::RouterMoved),
                 seed);
    }
  }
  std::printf("RESULT %s: the root is online after at most %.1f s\n",
              channelAfter == 6 ? "24" : "25", slowest);
}

// 24
void test_power_failure() {
  runPowerFailure(6);
}

// 25
void test_power_failure_and_new_channel() {
  runPowerFailure(1);
}

// 26
void test_power_failure_with_few_batteries() {
  double slowestTree = 0;
  double slowestBack = 0;
  for (const uint64_t seed : seeds()) {
    // Close together, so that half of the nodes still reach each other.
    Network net(seed);
    net.add(0, 0, Network::rootConfig());
    net.addGrid(19, 5, 15.0, 15.0, 5.0);
    net.world.routerOn(6);
    net.world.powerOnAll();
    net.run(60);
    const SimTime start = net.world.now();
    for (NodeIndex i = 1; i < 20; i += 2) {
      net.world.powerOff(i);
    }
    failPower(net);
    const double tree =
        net.runUntil([&] { return net.allUnder(0) && net.fresh(3 * kRound) == 1.0; }, 60);
    CHECK_SEED(tree >= 0, seed);
    slowestTree = std::max(slowestTree, tree);
    net.run(1800);
    CHECK_SEED(net.isHealthy(0, 6, 3 * kRound), seed);
    CHECK_SEED(nobodyMoved(net, start), seed);
    restorePower(net);
    net.world.routerOn(6);
    for (NodeIndex i = 1; i < 20; i += 2) {
      net.world.powerOn(i);
    }
    const double back = net.runUntil(
        [&] {
          return net.isHealthy(0, 6, 3 * kRound) && net.core(0).rootState() == RootState::Running;
        },
        120);
    CHECK_SEED(back >= 0, seed);
    slowestBack = std::max(slowestBack, back);
  }
  std::printf("RESULT 26: a new tree after at most %.1f s, all back after at most %.1f s\n",
              slowestTree, slowestBack);
}

}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_SCENARIO(test_router_changes_channel);
  RUN_SCENARIO(test_node_misses_the_move);
  RUN_SCENARIO(test_router_goes_away);
  RUN_SCENARIO(test_node_joins_two_islands);
  RUN_SCENARIO(test_two_islands_find_each_other);
  RUN_SCENARIO(test_router_moved_while_root_was_off);
  RUN_SCENARIO(test_router_moved_while_nodes_were_off);
  RUN_SCENARIO(test_router_moves_ten_times_in_a_day);
  RUN_SCENARIO(test_router_returns_during_the_move);
  RUN_SCENARIO(test_power_failure);
  RUN_SCENARIO(test_power_failure_and_new_channel);
  RUN_SCENARIO(test_power_failure_with_few_batteries);
  return UNITY_END();
}
