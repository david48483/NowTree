/**
 * @file
 * @brief Scenarios about the tree, statuses and commands.
 *
 * The numbers are in docs/SCENARIOS.md.
 */
#include <unity.h>

#include <map>

#include "../support/Network.h"

using namespace nowtree;
using namespace nowtree::sim;

void setUp() {}
void tearDown() {}

namespace {

constexpr double kRound = 5.0;

/// Finds the node with the most children, but not the root.
NodeIndex busiestNode(const Network& net) {
  std::map<NodeIndex, int> children;
  for (NodeIndex i = 1; i < net.logs.size(); ++i) {
    if (net.isOn(i)) {
      ++children[nodeOf(net.core(i).parent())];
    }
  }
  NodeIndex best = kNoNode;
  for (const auto& entry : children) {
    if (entry.first != 0 && entry.first < net.logs.size() &&
        (best == kNoNode || entry.second > children[best])) {
      best = entry.first;
    }
  }
  return best;
}

// 1
void test_nodes_without_root_choose_one_leader() {
  double slowest = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.addGrid(20, 5, 25.0);
    net.world.powerOnAll();
    const double seconds =
        net.runUntil([&] { return net.leaders() == 1 && net.world.metrics().isOneTree(0); }, 25);
    CHECK_SEED(seconds >= 0, seed);
    slowest = std::max(slowest, seconds);
    net.run(120);
    CHECK_SEED(net.leaders() == 1 && net.allUnder(0), seed);
  }
  std::printf("RESULT 1: one tree after at most %.1f s\n", slowest);
}

// 2
void test_real_root_joins() {
  double slowest = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.add(0, 0, Network::rootConfig());
    net.addGrid(19, 5, 25.0, 20.0, 5.0);
    for (NodeIndex i = 1; i < 20; ++i) {
      net.world.powerOn(i);
    }
    net.run(60 + static_cast<double>(seed));
    net.world.routerOn(static_cast<uint8_t>(1 + seed % 11));
    net.world.powerOn(0);
    const double seconds = net.runUntil([&] { return net.allUnder(0); }, 3 * kRound);
    CHECK_SEED(seconds >= 0, seed);
    slowest = std::max(slowest, seconds);
  }
  std::printf("RESULT 2: all under the root after at most %.1f s\n", slowest);
}

// 3
void test_root_goes_and_comes_back() {
  double slowestLeader = 0;
  double slowestReturn = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.startTwenty();
    CHECK_SEED(net.allUnder(0), seed);
    const SimTime off = net.world.now();
    net.world.powerOff(0);
    const double leader =
        net.runUntil([&] { return net.leaders() == 1 && net.world.metrics().isOneTree(0); }, 60);
    CHECK_SEED(leader >= 0, seed);
    slowestLeader = std::max(slowestLeader, leader);
    net.run(120);
    CHECK_SEED(net.leaders() == 1 && net.world.metrics().isOneTree(0), seed);
    CHECK_SEED(net.reported(5, DiagnosticType::RootLost, DiagnosticReason::Silent, off), seed);
    net.world.powerOn(0);
    const double back = net.runUntil([&] { return net.allUnder(0); }, 60);
    CHECK_SEED(back >= 0, seed);
    slowestReturn = std::max(slowestReturn, back);
    net.run(3 * kRound);
    CHECK_SEED(net.allUnder(0) && net.fresh(3 * kRound) == 1.0, seed);
    CHECK_SEED(net.reported(5, DiagnosticType::RootFound, DiagnosticReason::BetterRoot, off), seed);
  }
  std::printf("RESULT 3: one leader after at most %.1f s, all back under the root after %.1f s\n",
              slowestLeader, slowestReturn);
}

/// Lists the known nodes of the root in the order of their indexes.
std::vector<MacAddress> indexesOf(const Network& net) {
  std::vector<TopologyEntry> nodes(64);
  nodes.resize(net.core(0).topology(nodes.data(), nodes.size()));
  std::vector<MacAddress> ids;
  for (const TopologyEntry& node : nodes) {
    ids.push_back(node.id);
  }
  return ids;
}

// 4
void test_root_restarts_fast() {
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.startTwenty();
    const std::vector<MacAddress> before = indexesOf(net);
    CHECK_SEED(before.size() == 19, seed);
    const SimTime off = net.world.now();
    net.world.powerOff(0);
    net.run(1);
    net.world.powerOn(0);
    net.run(3 * kRound);
    CHECK_SEED(net.allUnder(0), seed);
    CHECK_SEED(net.fresh(kRound + 1) == 1.0, seed);
    CHECK_SEED(indexesOf(net) == before, seed);
    for (NodeIndex i = 0; i < 20; ++i) {
      CHECK_SEED(!net.reported(i, DiagnosticType::NodeRejected, DiagnosticReason::OldCounter, off),
                 seed);
    }
    // A command right after the restart is not mixed up with an old one.
    uint32_t handle = 0;
    CHECK_SEED(net.logs[0]->program->sendCommand(addressOf(7), {1}, handle) == Error::Ok, seed);
    net.run(5);
    CHECK_SEED(net.logs[7]->commands.size() == 1, seed);
  }
}

// 34
void test_root_restarts_again_and_again() {
  double slowest = 0;
  double sum = 0;
  size_t restarts = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed, 0.05);
    net.add(0, 0, Network::rootConfig());
    net.addGrid(5, 3, 12.0, 10.0, 5.0);
    net.world.routerOn(6);
    net.world.powerOnAll();
    net.run(60);
    const SimTime start = net.world.now();
    const double offSeconds[] = {0.3, 3, 20};
    for (int i = 0; i < 15; ++i) {
      net.world.powerOff(0);
      net.run(offSeconds[i % 3]);
      net.world.powerOn(0);
      if (i % 2 == 1) {
        // The nodes still come back from the first restart.
        net.run(4 + 4 * net.places.unit());
        net.world.powerOff(0);
        net.run(0.3);
        net.world.powerOn(0);
      }
      const double seconds = net.runUntil([&] { return net.allUnder(0); }, 30);
      CHECK_SEED(seconds >= 0, seed);
      slowest = std::max(slowest, seconds);
      sum += seconds;
      ++restarts;
      net.run(20 + 10 * net.places.unit());
    }
    // Old messages of a node can come back to it. That is no loop.
    for (NodeIndex i = 1; i < 6; ++i) {
      CHECK_SEED(
          !net.reported(i, DiagnosticType::ParentChanged, DiagnosticReason::LoopFound, start),
          seed);
    }
  }
  std::printf("RESULT 34: all back after at most %.1f s, on average %.1f s\n", slowest,
              sum / static_cast<double>(restarts));
}

// 5
void test_middle_node_fails() {
  double slowest = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.startTwenty();
    const NodeIndex middle = busiestNode(net);
    CHECK_SEED(middle != kNoNode, seed);
    const SimTime off = net.world.now();
    std::vector<NodeIndex> children;
    for (NodeIndex i = 1; i < 20; ++i) {
      if (net.core(i).parent() == addressOf(middle)) {
        children.push_back(i);
      }
    }
    net.world.powerOff(middle);
    const double seconds = net.runUntil([&] { return net.allUnder(0); }, 4 * kRound);
    CHECK_SEED(seconds >= 0, seed);
    slowest = std::max(slowest, seconds);
    for (const NodeIndex child : children) {
      CHECK_SEED(
          net.reported(child, DiagnosticType::ParentChanged, DiagnosticReason::SendFailed, off) ||
              net.reported(child, DiagnosticType::ParentChanged, DiagnosticReason::Silent, off) ||
              net.reported(child, DiagnosticType::ParentChanged, DiagnosticReason::BetterParent,
                           off),
          seed);
    }
  }
  std::printf("RESULT 5: children have a new parent after at most %.1f s\n", slowest);
}

// 33
void test_weak_way_to_the_root() {
  size_t most = 0;
  double least = 1;
  for (const uint64_t seed : seeds()) {
    Network net(seed);
    net.add(0, 0, Network::rootConfig());
    net.add(20, 0, Network::nodeConfig());
    const NodeIndex weak = net.add(35, 0, Network::nodeConfig());
    // The node hears the root well, but every third message to it fails after all tries.
    net.world.medium().setLinkLoss(weak, 0, 0.87);
    net.world.routerOn(6);
    net.world.powerOnAll();
    net.run(60);
    const SimTime start = net.world.now();
    int good = 0;
    const int samples = 360;
    for (int i = 0; i < samples; ++i) {
      net.run(kRound);
      good += net.core(weak).parent() == addressOf(1) ? 1 : 0;
    }
    size_t changes = 0;
    for (const DiagnosticRecord& record : net.logs[weak]->diagnostics) {
      changes += record.time >= start && record.event.type == DiagnosticType::ParentChanged;
    }
    most = std::max(most, changes);
    least = std::min(least, static_cast<double>(good) / samples);
    // It may try the short way again after some minutes, because the way can be better then.
    CHECK_SEED(changes <= 6, seed);
    CHECK_SEED(good >= 0.7 * samples, seed);
  }
  std::printf(
      "RESULT 33: at most %u changes of the parent in 30 min, good way %.0f%% of the time\n",
      static_cast<unsigned>(most), 100 * least);
}

// 6
void test_statuses_with_loss() {
  double lowest = 1;
  uint64_t lost = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed, 0.2);
    net.startTwenty();
    double sum = 0;
    const int samples = 360;
    for (int i = 0; i < samples; ++i) {
      net.run(kRound);
      sum += net.fresh(3 * kRound);
    }
    lowest = std::min(lowest, sum / samples);
    for (NodeIndex i = 1; i < 20; ++i) {
      for (const DiagnosticRecord& record : net.logs[i]->diagnostics) {
        lost += record.event.type == DiagnosticType::RootLost ? 1 : 0;
      }
    }
    CHECK_SEED(sum / samples >= 0.99, seed);
  }
  std::printf("RESULT 6: %.3f%% fresh in the worst seed, %u times a node lost the root in %u h\n",
              100 * lowest, static_cast<unsigned>(lost), static_cast<unsigned>(seeds().size() / 2));
}

// 7
void test_command_to_one_node_with_loss() {
  size_t sent = 0;
  size_t acknowledged = 0;
  for (const uint64_t seed : seeds()) {
    Network net(seed, 0.2);
    net.startTwenty();
    net.logs[3]->refuseCommands = true;  // A full queue of the program.
    net.run(1);
    net.world.powerOff(19);
    std::map<uint32_t, std::pair<NodeIndex, uint8_t>> commands;
    for (uint8_t number = 0; number < 4; ++number) {
      for (NodeIndex i = 1; i < 20; ++i) {
        uint32_t handle = 0;
        const Error error = net.logs[0]->program->sendCommand(
            addressOf(i), {static_cast<uint8_t>(i), number}, handle);
        CHECK_SEED(error == Error::Ok, seed);
        commands[handle] = std::make_pair(i, number);
        net.run(0.7);
      }
    }
    net.run(60);
    CHECK_SEED(net.logs[0]->results.size() == commands.size(), seed);
    for (const ResultRecord& record : net.logs[0]->results) {
      const std::pair<NodeIndex, uint8_t> command = commands[record.handle];
      const std::vector<uint8_t> data = {static_cast<uint8_t>(command.first), command.second};
      size_t runs = 0;
      for (const CommandRecord& run : net.logs[command.first]->commands) {
        runs += run.data == data ? 1 : 0;
        CHECK_SEED(run.groups == kNoGroups, seed);
      }
      CHECK_SEED(runs <= 1, seed);
      CHECK_SEED(record.result.result != Delivery::Acknowledged || runs == 1, seed);
      CHECK_SEED((command.first != 3 && command.first != 19) ||
                     record.result.result != Delivery::Acknowledged,
                 seed);
      if (command.first != 3 && command.first != 19) {
        ++sent;
        acknowledged += record.result.result == Delivery::Acknowledged ? 1 : 0;
      }
    }
  }
  std::printf("RESULT 7: %u of %u commands confirmed, none ran twice\n",
              static_cast<unsigned>(acknowledged), static_cast<unsigned>(sent));
  TEST_ASSERT_TRUE(static_cast<double>(acknowledged) >= 0.99 * static_cast<double>(sent));
}

// 8
void test_command_to_groups() {
  for (const uint64_t seed : seeds()) {
    Network net(seed, seed % 2 == 0 ? 0.2 : 0.0);
    net.add(0, 0, Network::rootConfig());
    std::vector<GroupMask> groups(1, kNoGroups);
    for (int i = 1; i < 20; ++i) {
      CoreProgramConfig config;
      config.settings.groups = group(static_cast<uint8_t>(i % 4)) | (i % 5 == 0 ? group(31) : 0U);
      groups.push_back(config.settings.groups);
      net.add(20.0 + 25.0 * ((i - 1) % 5), 5.0 + 25.0 * ((i - 1) / 5), config);
    }
    net.world.routerOn(6);
    net.world.powerOnAll();
    net.run(60);

    // Two commands in a row, to groups that share members.
    uint32_t first = 0;
    uint32_t second = 0;
    const GroupMask firstGroups = group(2) | group(31);
    const GroupMask secondGroups = group(31);
    CHECK_SEED(net.logs[0]->program->sendGroupCommand(firstGroups, {1}, first) == Error::Ok, seed);
    CHECK_SEED(net.logs[0]->program->sendGroupCommand(secondGroups, {2}, second) == Error::Ok,
               seed);
    net.run(60);
    size_t firstTargets = 0;
    size_t secondTargets = 0;
    for (NodeIndex i = 1; i < 20; ++i) {
      size_t ones = 0;
      size_t twos = 0;
      for (const CommandRecord& run : net.logs[i]->commands) {
        ones += run.data[0] == 1 && run.groups == firstGroups ? 1 : 0;
        twos += run.data[0] == 2 && run.groups == secondGroups ? 1 : 0;
      }
      const size_t wantsFirst = (groups[i] & firstGroups) != 0 ? 1 : 0;
      const size_t wantsSecond = (groups[i] & secondGroups) != 0 ? 1 : 0;
      firstTargets += wantsFirst;
      secondTargets += wantsSecond;
      CHECK_SEED(ones == wantsFirst && twos == wantsSecond, seed);
      CHECK_SEED(net.logs[i]->commands.size() == ones + twos, seed);
    }
    CHECK_SEED(net.logs[0]->results.size() == 2, seed);
    const GroupDelivery& one = net.logs[0]->results[0].result;
    const GroupDelivery& two = net.logs[0]->results[1].result;
    CHECK_SEED(one.result == Delivery::Acknowledged && one.targets == firstTargets, seed);
    CHECK_SEED(two.result == Delivery::Acknowledged && two.targets == secondTargets, seed);

    // A new group reaches the root, and a group without members has no target.
    net.logs[4]->program->setGroups(group(20));
    net.run(10);
    uint32_t third = 0;
    uint32_t fourth = 0;
    net.logs[0]->program->sendGroupCommand(group(20), {3}, third);
    net.logs[0]->program->sendGroupCommand(group(21), {4}, fourth);
    net.run(30);
    CHECK_SEED(net.logs[4]->commands.back().data[0] == 3, seed);
    CHECK_SEED(net.logs[0]->results.back().result.result == Delivery::Unreachable, seed);
  }
}

}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_SCENARIO(test_nodes_without_root_choose_one_leader);
  RUN_SCENARIO(test_real_root_joins);
  RUN_SCENARIO(test_root_goes_and_comes_back);
  RUN_SCENARIO(test_root_restarts_fast);
  RUN_SCENARIO(test_root_restarts_again_and_again);
  RUN_SCENARIO(test_middle_node_fails);
  RUN_SCENARIO(test_weak_way_to_the_root);
  RUN_SCENARIO(test_statuses_with_loss);
  RUN_SCENARIO(test_command_to_one_node_with_loss);
  RUN_SCENARIO(test_command_to_groups);
  return UNITY_END();
}
