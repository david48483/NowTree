/**
 * @file
 * @brief Tests the parts of the core one by one, without a radio.
 */
#include <unity.h>

#include <vector>

#include "../support/MemoryStorage.h"
#include "nowtree/internal/Branches.h"
#include "nowtree/internal/ChannelScan.h"
#include "nowtree/internal/CommandBook.h"
#include "nowtree/internal/Diagnostics.h"
#include "nowtree/internal/FrameRing.h"
#include "nowtree/internal/NodeRegistry.h"
#include "nowtree/internal/Tree.h"

using namespace nowtree;
using namespace nowtree::internal;

namespace {

constexpr uint64_t kRoundMs = 5000;

MacAddress mac(uint8_t number) {
  return MacAddress{{2, 0, 0, 0, 0, number}};
}

/// Always gives the same number.
class FixedRandom : public IRandom {
 public:
  uint32_t next() override { return value; }
  uint32_t value = 7;
};

/// A clock that the test moves.
class TestClock : public IClock {
 public:
  uint64_t nowMs() const override { return now; }
  uint64_t now = 0;
};

/// Remembers what the core reports.
class TestEvents : public ICoreEvents {
 public:
  void onStatus(const MacAddress&, const uint8_t*, size_t) override {}
  bool onCommand(GroupMask, const uint8_t*, size_t) override { return true; }
  void onNodeState(const NodeEvent&) override {}
  void onNodePower(const NodePowerEvent&) override {}
  void onDiagnostic(const DiagnosticEvent& event) override { diagnostics.push_back(event); }
  void onCommandDone(uint32_t, Delivery result) override { results.push_back(result); }
  void onGroupCommandDone(uint32_t, const GroupDelivery& result) override {
    groupResults.push_back(result);
  }
  std::vector<DiagnosticEvent> diagnostics;
  std::vector<Delivery> results;
  std::vector<GroupDelivery> groupResults;
};

/// A tree with its helpers. This board has the number 50.
struct TestTree {
  explicit TestTree(bool isRoot = false)
      : diagnostics(clock, events), tree(neighbors, diagnostics, random) {
    neighbors.begin(mac(50), 8);
    tree.begin(mac(50), isRoot, TreeConfig(), 0);
    tree.setRound(kRoundMs);
  }

  /// A neighbor sends a BEACON.
  TreeChange beacon(uint8_t id, uint8_t root, uint32_t seq, uint8_t distance, uint8_t parent = 0,
                    int8_t rssi = -50, bool real = true, uint8_t children = 0) {
    Neighbor news = Neighbor();
    news.id = mac(id);
    news.root = RootInfo{real, mac(root), seq};
    news.distance = distance;
    news.parent = parent == 0 ? MacAddress() : mac(parent);
    news.rssi = rssi;
    news.childCount = children;
    news.heardMs = clock.now;
    TEST_ASSERT_NOT_NULL(neighbors.hear(news));
    return tree.heard(mac(id), clock.now);
  }

  TestClock clock;
  TestEvents events;
  FixedRandom random;
  Diagnostics diagnostics;
  NeighborTable neighbors;
  Tree tree;
};

// ---- FrameRing ----

void test_ring_keeps_the_order_and_wraps() {
  FrameRing ring;
  TEST_ASSERT_EQUAL(Error::Ok, ring.begin(100));
  uint8_t out[40] = {0};
  MacAddress to;
  for (uint8_t i = 0; i < 50; ++i) {
    // Two messages at a time, so the place moves through the whole memory.
    const std::vector<uint8_t> first(20, i);
    const std::vector<uint8_t> second(25, static_cast<uint8_t>(i + 100));
    TEST_ASSERT_TRUE(ring.push(mac(1), first.data(), first.size()));
    TEST_ASSERT_TRUE(ring.push(mac(2), second.data(), second.size()));
    TEST_ASSERT_EQUAL(20, ring.front(to, out, sizeof(out)));
    TEST_ASSERT_TRUE(to == mac(1));
    TEST_ASSERT_EQUAL_MEMORY(first.data(), out, 20);
    ring.pop();
    TEST_ASSERT_EQUAL(25, ring.front(to, out, sizeof(out)));
    TEST_ASSERT_TRUE(to == mac(2));
    TEST_ASSERT_EQUAL_MEMORY(second.data(), out, 25);
    ring.pop();
    TEST_ASSERT_EQUAL(0, ring.count());
  }
}

void test_ring_refuses_what_does_not_fit() {
  FrameRing ring;
  TEST_ASSERT_EQUAL(Error::Ok, ring.begin(64));
  const std::vector<uint8_t> data(30, 1);
  TEST_ASSERT_TRUE(ring.push(mac(1), data.data(), data.size()));
  TEST_ASSERT_FALSE(ring.push(mac(1), data.data(), data.size()));
  TEST_ASSERT_EQUAL(1, ring.count());
  uint8_t small[10] = {0};
  MacAddress to;
  TEST_ASSERT_EQUAL(0, ring.front(to, small, sizeof(small)));
  ring.pop();
  ring.pop();  // An empty ring stays empty.
  TEST_ASSERT_EQUAL(0, ring.count());
}

// ---- Branches ----

void test_branches_know_who_needs_a_group_command() {
  Branches branches;
  TEST_ASSERT_FALSE(branches.needs(group(1), 0));
  branches.sawJoin(mac(1), group(1), 0, 1000);
  TEST_ASSERT_TRUE(branches.needs(group(1) | group(2), 500));
  TEST_ASSERT_FALSE(branches.needs(group(2), 500));
  TEST_ASSERT_FALSE(branches.needs(group(1), 1001));  // The node left.
  // The groups of this node are not known, so a relay is the safe choice.
  branches.sawStatus(mac(2), 2000, 1000);
  TEST_ASSERT_TRUE(branches.needs(group(9), 2500));
}

void test_branches_relay_when_the_table_is_full() {
  Branches branches;
  for (uint8_t i = 1; i <= 70; ++i) {
    branches.sawJoin(mac(i), group(1), 0, 1000);
  }
  TEST_ASSERT_TRUE(branches.needs(group(2), 500));
}

// ---- NodeRegistry ----

void test_registry_survives_a_restart() {
  MemoryStorage storage;
  FixedRandom random;
  uint8_t epoch = 0;
  {
    NodeRegistry registry;
    TEST_ASSERT_EQUAL(Error::Ok, registry.begin(storage, random, mac(99), 40));
    for (uint8_t i = 0; i < 40; ++i) {
      TEST_ASSERT_EQUAL(i, registry.add(mac(static_cast<uint8_t>(i + 1))));
      registry.setGroups(i, group(i % 32));
    }
    TEST_ASSERT_EQUAL(NodeRegistry::kNotFound, registry.add(mac(77)));
    TEST_ASSERT_EQUAL(Error::Ok, registry.save());
    epoch = registry.epoch();
    TEST_ASSERT_TRUE(epoch != 0);
  }
  NodeRegistry registry;
  TEST_ASSERT_EQUAL(Error::Ok, registry.begin(storage, random, mac(99), 40));
  TEST_ASSERT_EQUAL(epoch, registry.epoch());
  TEST_ASSERT_EQUAL(40, registry.size());
  TEST_ASSERT_EQUAL(33, registry.find(mac(34)));
  TEST_ASSERT_EQUAL_UINT32(group(1), registry.at(33).groups);
  // Nothing changed, so nothing is written.
  const int writes = storage.writeCount;
  TEST_ASSERT_EQUAL(Error::Ok, registry.save());
  TEST_ASSERT_EQUAL(writes, storage.writeCount);
}

void test_registry_reuses_a_free_place() {
  MemoryStorage storage;
  FixedRandom random;
  NodeRegistry registry;
  registry.begin(storage, random, mac(99), 8);
  registry.add(mac(1));
  registry.add(mac(2));
  registry.add(mac(3));
  registry.remove(1);
  TEST_ASSERT_EQUAL(NodeRegistry::kNotFound, registry.find(mac(2)));
  TEST_ASSERT_EQUAL(2, registry.find(mac(3)));  // The other indexes stay.
  TEST_ASSERT_EQUAL(1, registry.add(mac(4)));
}

void test_registry_reports_a_failed_write() {
  MemoryStorage storage;
  FixedRandom random;
  NodeRegistry registry;
  registry.begin(storage, random, mac(99), 8);
  registry.add(mac(1));
  storage.nextWrite = MemoryStorage::NextWrite::LostBefore;
  TEST_ASSERT_EQUAL(Error::StorageFailed, registry.save());
  TEST_ASSERT_EQUAL(Error::Ok, registry.save());  // It tries again.
}

void test_registry_finds_the_path() {
  MemoryStorage storage;
  FixedRandom random;
  NodeRegistry registry;
  registry.begin(storage, random, mac(99), 8);
  for (uint8_t i = 1; i <= 3; ++i) {
    registry.at(registry.add(mac(i))).parent = i == 1 ? mac(99) : mac(i - 1);
  }
  Route route = Route();
  TEST_ASSERT_TRUE(registry.findRoute(2, 5, route));
  TEST_ASSERT_EQUAL(3, route.hopCount);
  TEST_ASSERT_TRUE(route.hops[0] == mac(1));
  TEST_ASSERT_TRUE(route.hops[2] == mac(3));
  TEST_ASSERT_FALSE(registry.findRoute(2, 2, route));  // Too long.
  registry.at(0).parent = mac(3);                      // Old news can form a loop.
  TEST_ASSERT_FALSE(registry.findRoute(2, 5, route));
}

// ---- CommandBook ----

/// A root with nodes 1 to 6, all its children. Odd ones are in group 1.
struct TestBook {
  TestBook() : book(registry, events) {
    registry.begin(storage, random, mac(99), 8);
    for (uint8_t i = 1; i <= 6; ++i) {
      const size_t index = registry.add(mac(i));
      registry.at(index).parent = mac(99);
      registry.at(index).online = true;
      registry.at(index).groups = i % 2 == 1 ? group(1) : kNoGroups;
    }
    book.begin(3, 5);
  }

  Error add(uint8_t target, GroupMask groups, uint16_t id, uint64_t now = 0) {
    const uint8_t data[2] = {1, 2};
    return book.add(target == 0 ? MacAddress() : mac(target), groups, data, 2, id, now, handle);
  }

  MemoryStorage storage;
  FixedRandom random;
  NodeRegistry registry;
  TestEvents events;
  CommandBook book;
  CommandToSend out = CommandToSend();
  uint32_t handle = 0;
};

void test_command_is_repeated_and_then_fails() {
  TestBook test;
  TEST_ASSERT_EQUAL(Error::Ok, test.add(2, kNoGroups, 11));
  int sent = 0;
  while (test.book.nextMs() != kNever) {
    sent += test.book.next(test.book.nextMs(), test.out) ? 1 : 0;
  }
  TEST_ASSERT_EQUAL(4, sent);  // One send and three more tries, all with the same id.
  TEST_ASSERT_EQUAL(11, test.out.commandId);
  TEST_ASSERT_EQUAL(1, test.events.results.size());
  TEST_ASSERT_EQUAL(Delivery::TimedOut, test.events.results[0]);
}

void test_commands_to_one_node_keep_their_order() {
  TestBook test;
  test.add(2, kNoGroups, 11);
  test.add(2, kNoGroups, 12);
  test.add(4, kNoGroups, 13);
  TEST_ASSERT_TRUE(test.book.next(0, test.out));
  TEST_ASSERT_EQUAL(11, test.out.commandId);
  TEST_ASSERT_TRUE(test.book.next(0, test.out));
  TEST_ASSERT_EQUAL(13, test.out.commandId);  // Another node does not wait.
  TEST_ASSERT_FALSE(test.book.next(0, test.out));
  test.book.confirmed(mac(4), 11);  // An answer from the wrong node.
  TEST_ASSERT_EQUAL(0, test.events.results.size());
  test.book.confirmed(mac(2), 11);
  TEST_ASSERT_EQUAL(Delivery::Acknowledged, test.events.results[0]);
  TEST_ASSERT_TRUE(test.book.next(0, test.out));
  TEST_ASSERT_EQUAL(12, test.out.commandId);
}

void test_command_without_a_path_is_unreachable() {
  TestBook test;
  test.registry.at(1).online = false;
  test.add(2, kNoGroups, 11);
  while (test.book.nextMs() != kNever) {
    TEST_ASSERT_FALSE(test.book.next(test.book.nextMs(), test.out));
  }
  TEST_ASSERT_EQUAL(Delivery::Unreachable, test.events.results[0]);
}

void test_group_command_repairs_only_missing_nodes() {
  TestBook test;
  test.add(0, group(1), 21);
  TEST_ASSERT_TRUE(test.book.next(0, test.out));
  TEST_ASSERT_TRUE(test.out.toEveryone);
  test.book.reported(0, 21);
  test.book.reported(2, 21);
  // Node 5 is missing. It gets its own copy after a round.
  const uint64_t due = test.book.nextMs();
  TEST_ASSERT_TRUE(due > kRoundMs);
  TEST_ASSERT_TRUE(test.book.next(due, test.out));
  TEST_ASSERT_FALSE(test.out.toEveryone);
  TEST_ASSERT_TRUE(test.out.route.hops[0] == mac(5));
  TEST_ASSERT_FALSE(test.book.next(due, test.out));
  test.book.confirmed(mac(5), 21);
  TEST_ASSERT_EQUAL(1, test.events.groupResults.size());
  TEST_ASSERT_EQUAL(Delivery::Acknowledged, test.events.groupResults[0].result);
  TEST_ASSERT_EQUAL(3, test.events.groupResults[0].targets);
  TEST_ASSERT_EQUAL(3, test.events.groupResults[0].acknowledged);
}

void test_command_book_is_full_and_can_cancel() {
  TestBook test;
  for (uint16_t i = 0; i < CommandBook::kMaxCommands; ++i) {
    TEST_ASSERT_EQUAL(Error::Ok, test.add(2, kNoGroups, static_cast<uint16_t>(i + 1)));
  }
  TEST_ASSERT_EQUAL(Error::QueueFull, test.add(2, kNoGroups, 99));
  test.book.cancelAll();
  TEST_ASSERT_EQUAL(CommandBook::kMaxCommands, test.events.results.size());
  TEST_ASSERT_EQUAL(Delivery::Cancelled, test.events.results[5]);
  TEST_ASSERT_TRUE(test.book.nextMs() == kNever);
}

// ---- Tree ----

void test_tree_prefers_a_real_root_and_a_low_address() {
  TestTree test;
  TEST_ASSERT_TRUE(test.tree.leads());
  test.beacon(60, 60, 1, 0, 0, -50, false);
  TEST_ASSERT_TRUE(test.tree.leads());  // The other leader has a higher address.
  test.beacon(20, 20, 1, 0, 0, -50, false);
  TEST_ASSERT_TRUE(test.tree.parent() == mac(20));
  TEST_ASSERT_FALSE(test.tree.isConnected());
  test.beacon(70, 90, 1, 1, 90);
  TEST_ASSERT_TRUE(test.tree.parent() == mac(70));
  TEST_ASSERT_EQUAL(2, test.tree.distance());
  TEST_ASSERT_TRUE(test.tree.isConnected());
}

void test_tree_ignores_weak_and_full_and_far_boards() {
  TestTree test;
  test.beacon(20, 20, 1, 0, 0, -90);
  test.beacon(21, 21, 1, TreeConfig().maxHops, 3);
  test.beacon(22, 22, 1, 0, 0, -50, true, TreeConfig().maxChildren);
  test.beacon(23, 24, 1, 1, 50);  // A child of this board.
  TEST_ASSERT_TRUE(test.tree.leads());
}

void test_tree_changes_the_parent_only_for_a_clear_gain() {
  TestTree test;
  test.beacon(20, 9, 1, 1, 9);
  test.beacon(21, 9, 1, 1, 9, -40);
  TEST_ASSERT_TRUE(test.tree.parent() == mac(20));  // Equal hops are no reason.
  test.beacon(20, 9, 2, 1, 9);
  const TreeChange change = test.beacon(9, 9, 2, 0);
  TEST_ASSERT_TRUE(change.parent && change.distance);
  TEST_ASSERT_TRUE(test.tree.parent() == mac(9));
  TEST_ASSERT_EQUAL(DiagnosticReason::BetterParent, test.events.diagnostics.back().reason);
}

void test_tree_never_takes_a_parent_that_could_be_below() {
  TestTree test;
  test.beacon(20, 9, 5, 1, 9);
  // This neighbor has the same life sign and a larger distance. Its path could
  // go through this board.
  test.beacon(30, 9, 5, 3, 40);
  test.tree.leaveParent(DiagnosticReason::SendFailed, 0);
  TEST_ASSERT_TRUE(test.tree.parent().isZero());
  TEST_ASSERT_FALSE(test.tree.hasPath());
  // A newer life sign cannot come from here, so now it is safe.
  test.beacon(30, 9, 6, 3, 40);
  TEST_ASSERT_TRUE(test.tree.parent() == mac(30));
}

void test_tree_notices_a_silent_root_also_with_scans() {
  TestTree test;
  test.beacon(9, 9, 5, 0);
  // The board looks around again and again. It must not wait forever.
  while (!test.tree.leads() && test.clock.now < 100000) {
    test.clock.now += kRoundMs;
    test.tree.skipTime(600);
    test.clock.now += 600;
    test.tree.check(test.clock.now);
  }
  TEST_ASSERT_TRUE(test.tree.leads());
  TEST_ASSERT_TRUE(test.clock.now < 6 * kRoundMs);
  TEST_ASSERT_EQUAL(DiagnosticType::RootLost, test.events.diagnostics[2].type);
  // Old news about this root still go around, and must not bring it back.
  test.beacon(20, 9, 5, 1, 9);
  TEST_ASSERT_TRUE(test.tree.leads());
  test.beacon(20, 9, 6, 1, 9);
  TEST_ASSERT_TRUE(test.tree.root().id == mac(9));
}

void test_tree_knows_an_old_channel_move() {
  TestTree test;
  test.beacon(9, 9, 100, 0);
  TEST_ASSERT_FALSE(test.tree.isNewMove(99));
  TEST_ASSERT_TRUE(test.tree.isNewMove(101));
  test.beacon(9, 9, 120, 0);
  // Number 101 can still be on its way, and 99 cannot.
  TEST_ASSERT_TRUE(test.tree.isNewMove(101));
  test.beacon(9, 9, 140, 0);
  TEST_ASSERT_FALSE(test.tree.isNewMove(101));
}

void test_second_root_steps_back() {
  TestTree low(true);
  low.beacon(60, 60, 1, 0);
  TEST_ASSERT_TRUE(low.tree.leads());
  TEST_ASSERT_EQUAL(DiagnosticType::SecondRootFound, low.events.diagnostics[0].type);
  TestTree high(true);
  high.beacon(20, 20, 1, 0);
  TEST_ASSERT_FALSE(high.tree.leads());
  TEST_ASSERT_EQUAL(DiagnosticType::SecondRootFound, high.events.diagnostics[0].type);
}

// ---- ChannelScan and Diagnostics ----

void test_scan_keeps_the_best_answer() {
  ChannelScan scan;
  scan.start(1U << 1 | 1U << 6);
  TEST_ASSERT_EQUAL(1, scan.nextChannel());
  TEST_ASSERT_EQUAL(6, scan.nextChannel());
  TEST_ASSERT_EQUAL(0, scan.nextChannel());
  Neighbor news = Neighbor();
  news.id = mac(1);
  news.root = RootInfo{false, mac(5), 1};
  scan.heard(6, news);
  news.id = mac(2);
  news.root = RootInfo{true, mac(9), 1};
  scan.heard(6, news);
  news.id = mac(3);
  news.root = RootInfo{false, mac(1), 1};
  scan.heard(6, news);
  TEST_ASSERT_TRUE(scan.at(6)->id == mac(2));
  TEST_ASSERT_NULL(scan.at(1));
}

void test_history_keeps_the_newest_events() {
  TestClock clock;
  TestEvents events;
  Diagnostics diagnostics(clock, events);
  for (size_t i = 0; i < kHistorySize + 3; ++i) {
    clock.now = i;
    diagnostics.report(DiagnosticType::RouterLost, DiagnosticReason::None);
  }
  DiagnosticEvent history[kHistorySize];
  TEST_ASSERT_EQUAL(kHistorySize, diagnostics.history(history, kHistorySize));
  uint64_t lowest = UINT64_MAX;
  for (const DiagnosticEvent& event : history) {
    lowest = event.timeMs < lowest ? event.timeMs : lowest;
  }
  TEST_ASSERT_TRUE(lowest == 3);
}

void test_rejected_boards_do_not_fill_the_history() {
  TestClock clock;
  TestEvents events;
  Diagnostics diagnostics(clock, events);
  for (int i = 0; i < 1000; ++i) {
    clock.now += 10;
    diagnostics.reportRejected(mac(1), DiagnosticReason::WrongTag);
  }
  TEST_ASSERT_EQUAL(1, events.diagnostics.size());
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_failed_messages_make_a_short_way_expensive() {
  TestTree t;
  t.beacon(1, 1, 1, 0);
  t.beacon(2, 1, 1, 1, 1);
  TEST_ASSERT_TRUE(t.tree.parent() == mac(1));

  // One failure is not enough to leave. Then the way through board 2 is cheaper.
  t.neighbors.sent(mac(1), false);
  t.beacon(1, 1, 2, 0);
  t.beacon(2, 1, 2, 1, 1);
  TEST_ASSERT_TRUE(t.tree.parent() == mac(1));
  for (int i = 0; i < 4; ++i) {
    t.neighbors.sent(mac(1), false);
  }
  t.beacon(2, 1, 3, 1, 1);
  TEST_ASSERT_TRUE(t.tree.parent() == mac(2));

  // It does not go back at once, but after some minutes without failures.
  uint32_t seq = 3;
  const uint64_t left = t.clock.now;
  while (t.tree.parent() == mac(2) && seq < 1000) {
    t.clock.now += kRoundMs;
    ++seq;
    t.beacon(1, 1, seq, 0);
    t.beacon(2, 1, seq, 1, 1);
  }
  TEST_ASSERT_TRUE(t.tree.parent() == mac(1));
  TEST_ASSERT_UINT64_WITHIN(5 * 60000, 18 * 60000, t.clock.now - left);
}

void test_messages_that_arrive_pay_for_failed_ones() {
  TestTree t;
  t.beacon(1, 1, 1, 0);
  t.neighbors.sent(mac(9), false);  // An unknown board is ignored.
  for (int i = 0; i < 50; ++i) {
    t.neighbors.sent(mac(1), false);
  }
  TEST_ASSERT_EQUAL(24000, t.neighbors.find(mac(1))->failCost);
  for (int i = 0; i < 80; ++i) {
    t.neighbors.sent(mac(1), true);
  }
  TEST_ASSERT_EQUAL(0, t.neighbors.find(mac(1))->failCost);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_failed_messages_make_a_short_way_expensive);
  RUN_TEST(test_messages_that_arrive_pay_for_failed_ones);
  RUN_TEST(test_ring_keeps_the_order_and_wraps);
  RUN_TEST(test_ring_refuses_what_does_not_fit);
  RUN_TEST(test_branches_know_who_needs_a_group_command);
  RUN_TEST(test_branches_relay_when_the_table_is_full);
  RUN_TEST(test_registry_survives_a_restart);
  RUN_TEST(test_registry_reuses_a_free_place);
  RUN_TEST(test_registry_reports_a_failed_write);
  RUN_TEST(test_registry_finds_the_path);
  RUN_TEST(test_command_is_repeated_and_then_fails);
  RUN_TEST(test_commands_to_one_node_keep_their_order);
  RUN_TEST(test_command_without_a_path_is_unreachable);
  RUN_TEST(test_group_command_repairs_only_missing_nodes);
  RUN_TEST(test_command_book_is_full_and_can_cancel);
  RUN_TEST(test_tree_prefers_a_real_root_and_a_low_address);
  RUN_TEST(test_tree_ignores_weak_and_full_and_far_boards);
  RUN_TEST(test_tree_changes_the_parent_only_for_a_clear_gain);
  RUN_TEST(test_tree_never_takes_a_parent_that_could_be_below);
  RUN_TEST(test_tree_notices_a_silent_root_also_with_scans);
  RUN_TEST(test_tree_knows_an_old_channel_move);
  RUN_TEST(test_second_root_steps_back);
  RUN_TEST(test_scan_keeps_the_best_answer);
  RUN_TEST(test_history_keeps_the_newest_events);
  RUN_TEST(test_rejected_boards_do_not_fill_the_history);
  return UNITY_END();
}
