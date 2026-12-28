/**
 * @file
 * @brief Tests functions of the core that the scenarios do not use.
 */
#include <unity.h>

#include "../support/Network.h"

using namespace nowtree;
using namespace nowtree::sim;

void setUp() {}
void tearDown() {}

namespace {

constexpr double kRound = 5.0;

/// A root and three nodes in one row, 40 m apart.
struct Row : Network {
  Row() : Network(1) {
    add(0, 0, rootConfig(4));
    for (int i = 1; i <= 3; ++i) {
      add(40.0 * i, 0, nodeConfig());
    }
    world.routerOn(6);
    world.powerOnAll();
    run(60);
    TEST_ASSERT_TRUE(isHealthy(0, 6, 3 * kRound));
  }

  CoreProgram& program(NodeIndex node) { return *logs[node]->program; }
};

void test_commands_check_their_arguments() {
  Row net;
  uint32_t handle = 0;
  CoreProgram& root = net.program(0);
  TEST_ASSERT_EQUAL(Error::UnknownNode, root.sendCommand(addressOf(9), {1}, handle));
  TEST_ASSERT_EQUAL(Error::InvalidArgument, root.sendCommand(addressOf(1), {}, handle));
  TEST_ASSERT_EQUAL(Error::InvalidArgument, root.sendGroupCommand(kNoGroups, {1}, handle));
  TEST_ASSERT_EQUAL(Error::PayloadTooLarge,
                    root.sendCommand(addressOf(1), std::vector<uint8_t>(121), handle));
  TEST_ASSERT_EQUAL(Error::NotRunning, net.program(1).sendCommand(addressOf(2), {1}, handle));
  TEST_ASSERT_EQUAL(Error::Ok,
                    root.sendCommand(addressOf(3), std::vector<uint8_t>(120, 9), handle));
  net.run(5);
  TEST_ASSERT_EQUAL(1, net.logs[3]->commands.size());
  TEST_ASSERT_EQUAL(120, net.logs[3]->commands[0].data.size());
}

void test_topology_shows_the_path() {
  Row net;
  TopologyEntry nodes[4];
  TEST_ASSERT_EQUAL(3, net.core(0).topology(nodes, 4));
  for (int i = 0; i < 3; ++i) {
    TEST_ASSERT_TRUE(nodes[i].online);
    TEST_ASSERT_TRUE(nodes[i].statusAgeMs < 10000);
    TEST_ASSERT_EQUAL(net.core(nodeOf(nodes[i].id)).distance(), nodes[i].distance);
  }
  TEST_ASSERT_EQUAL(3, net.core(0).topology(nodes, 1));  // It still counts all.
}

void test_new_round_reaches_all_nodes() {
  Row net;
  TEST_ASSERT_EQUAL(Error::Ok, net.program(0).setRound(Round::Seconds60));
  net.run(240);
  const size_t before = net.logs[0]->statusSizes.size();
  net.run(1200);
  TEST_ASSERT_TRUE(net.allUnder(0));
  const size_t statuses = net.logs[0]->statusSizes.size() - before;
  TEST_ASSERT_TRUE(statuses >= 57 && statuses <= 63);
  TEST_ASSERT_EQUAL(Error::Ok, net.program(0).setRound(Round::Seconds5));
  net.run(75);
  TEST_ASSERT_TRUE(net.isHealthy(0, 6, 2 * kRound));
  for (NodeIndex i = 1; i < 4; ++i) {
    TEST_ASSERT_FALSE(net.reported(i, DiagnosticType::RootLost, DiagnosticReason::Silent));
  }
}

void test_forgotten_node_joins_again() {
  Row net;
  TEST_ASSERT_EQUAL(Error::UnknownNode, net.program(0).forgetNode(addressOf(9)));
  net.world.powerOff(3);
  net.run(30);
  TEST_ASSERT_EQUAL(Error::Ok, net.program(0).forgetNode(addressOf(3)));
  TopologyEntry nodes[4];
  TEST_ASSERT_EQUAL(2, net.core(0).topology(nodes, 4));
  net.world.powerOn(3);
  net.run(30);
  TEST_ASSERT_EQUAL(3, net.core(0).topology(nodes, 4));
}

void test_table_of_the_root_can_be_full() {
  Row net;
  net.add(20, 20, Network::nodeConfig());
  const NodeIndex extra = net.add(20, 25, Network::nodeConfig());
  net.world.powerOn(extra - 1);
  net.run(30);
  net.world.powerOn(extra);
  net.run(30);
  TopologyEntry nodes[8];
  TEST_ASSERT_EQUAL(4, net.core(0).topology(nodes, 8));
  TEST_ASSERT_TRUE(net.reported(0, DiagnosticType::NodeRejected, DiagnosticReason::TableFull));
}

void test_start_and_stop_again() {
  World world(1);
  std::shared_ptr<CoreLog> log = std::make_shared<CoreLog>();
  CoreProgramConfig config;
  world.addNode({0, 0}, CoreProgram::factory(config, log));
  world.powerOn(0);
  TEST_ASSERT_EQUAL(Error::Ok, log->program->startError());
  world.run(60 * kSecond);
  TEST_ASSERT_TRUE(log->program->core().nodeState() == NodeState::WithoutRoot);
  world.powerOff(0);
  world.powerOn(0);
  TEST_ASSERT_EQUAL(Error::Ok, log->program->startError());
  world.run(60 * kSecond);
  TEST_ASSERT_TRUE(log->program->core().rootId() == addressOf(0));
}

void test_two_roots_make_one_tree() {
  Network net(3);
  net.add(0, 0, Network::rootConfig());
  net.addGrid(6, 3, 25.0, 20.0, 5.0);
  const NodeIndex second = net.add(100, 20, Network::rootConfig());
  net.world.routerOn(6);
  net.world.powerOnAll();
  net.run(60);
  TEST_ASSERT_TRUE(net.allUnder(0));
  TEST_ASSERT_TRUE(net.core(second).rootState() == RootState::Replaced);
  TEST_ASSERT_TRUE(
      net.reported(second, DiagnosticType::SecondRootFound, DiagnosticReason::BetterRoot) ||
      net.reported(0, DiagnosticType::SecondRootFound, DiagnosticReason::None));
  // The second root takes over when the first one is gone.
  net.world.powerOff(0);
  net.run(60);
  TEST_ASSERT_TRUE(net.allUnder(second));
  TEST_ASSERT_TRUE(net.core(second).rootState() == RootState::Running);
}

void test_fixed_channel_is_never_left() {
  Network net(4);
  CoreProgramConfig config;
  config.settings.channel = 3;
  for (int i = 0; i < 5; ++i) {
    net.add(20.0 * i, 0, config);
  }
  net.world.powerOnAll();
  net.run(300);
  TEST_ASSERT_TRUE(net.allUnder(0) && net.allOnChannel(3));
}

}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_commands_check_their_arguments);
  RUN_TEST(test_topology_shows_the_path);
  RUN_TEST(test_new_round_reaches_all_nodes);
  RUN_TEST(test_forgotten_node_joins_again);
  RUN_TEST(test_table_of_the_root_can_be_full);
  RUN_TEST(test_start_and_stop_again);
  RUN_TEST(test_two_roots_make_one_tree);
  RUN_TEST(test_fixed_channel_is_never_left);
  return UNITY_END();
}
