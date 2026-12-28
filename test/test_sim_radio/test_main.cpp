/**
 * @file
 * @brief Tests the air: timing, loss, collisions, retries and channels.
 */
#include <unity.h>

#include <functional>
#include <vector>

#include "Medium.h"

using namespace nowtree::sim;

namespace {

/** Remembers the radio events of one node. */
class Client : public IMediumClient {
 public:
  void onReceive(const ReceivedFrame& frame) override {
    ++received;
    last.assign(frame.data, frame.data + frame.sizeBytes);
    lastRssi = frame.rssi;
    if (afterReceive) {
      afterReceive();
    }
  }
  void onSendDone(bool delivered) override {
    ++(delivered ? done : failed);
    if (afterSend) {
      afterSend();
    }
  }

  int received = 0;
  int done = 0;
  int failed = 0;
  int lastRssi = 0;
  std::vector<uint8_t> last;
  std::function<void()> afterReceive;
  std::function<void()> afterSend;
};

/** Air with some nodes that have power and use channel 1. */
struct Air {
  explicit Air(const std::vector<Position>& positions, const RadioConfig& config = RadioConfig(),
               uint64_t seed = 1)
      : medium(events, config, seed), clients(positions.size()) {
    for (size_t i = 0; i < positions.size(); ++i) {
      medium.addNode(positions[i], 1, 250, clients[i]);
      medium.setPower(static_cast<NodeIndex>(i), true);
    }
  }
  bool send(NodeIndex from, NodeIndex to, size_t size = 55) {
    const std::vector<uint8_t> data(size, 0xAB);
    return medium.send(from, to, data.data(), data.size());
  }

  EventQueue events;
  Medium medium;
  std::vector<Client> clients;
};

/** Three nodes in a row. The outer two cannot hear each other. */
const std::vector<Position> kHiddenRow = {{0, 0}, {55, 0}, {110, 0}};

/** Sends one frame after the other, and returns the average time in us. */
double averageSendTime(size_t size, NodeIndex to) {
  const int count = 20000;
  Air air({{0, 0}, {10, 0}});
  int left = count;
  air.clients[0].afterSend = [&] {
    if (--left > 0) {
      air.send(0, to, size);
    }
  };
  air.send(0, to, size);
  SimTime end = 0;
  while (air.events.step()) {
    if (left == 0 && end == 0) {
      end = air.events.now();
    }
  }
  TEST_ASSERT_EQUAL(count, air.clients[0].done);
  TEST_ASSERT_EQUAL(count, air.clients[1].received);
  return static_cast<double>(end) / count;
}

}  // namespace

void setUp() {}
void tearDown() {}

/** The expected numbers are 50 + 310 + 192 + 8 * (43 + P), and 314 more. */
static void timingMatchesTheFormula() {
  const size_t sizes[] = {24, 48, 55, 250};
  for (size_t size : sizes) {
    const double broadcast = 50.0 + 310.0 + 192.0 + 8.0 * (43.0 + static_cast<double>(size));
    TEST_ASSERT_EQUAL_UINT64(static_cast<uint64_t>(broadcast), broadcastCost(size));
    TEST_ASSERT_EQUAL_UINT64(static_cast<uint64_t>(broadcast) + 314, unicastCost(size));
    TEST_ASSERT_FLOAT_WITHIN(broadcast * 0.01, broadcast, averageSendTime(size, kEveryone));
    TEST_ASSERT_FLOAT_WITHIN(broadcast * 0.01, broadcast + 314.0, averageSendTime(size, 1));
  }
}

/** Two nodes without loss: the counters give the same cost as the formula. */
static void countersMatchTheFormula() {
  Air air({{0, 0}, {10, 0}});
  air.send(0, 1, 55);
  air.events.runUntil(kSecond);
  for (NodeIndex node = 0; node < 2; ++node) {
    const RadioCounters counters = air.medium.counters(node);
    TEST_ASSERT_EQUAL_UINT64(unicastCost(55), counters.costUs);
    TEST_ASSERT_EQUAL_UINT64(frameAirTime(55) + kAckAirUs, counters.busyUs);
  }
}

static void messageArrivesUnchanged() {
  Air air({{0, 0}, {50, 0}, {99, 0}, {101, 0}}, RadioConfig());
  const uint8_t data[] = {1, 2, 3, 0, 5};
  TEST_ASSERT_TRUE(air.medium.send(0, 1, data, sizeof(data)));
  TEST_ASSERT_TRUE(air.medium.isSending(0));
  TEST_ASSERT_FALSE(air.medium.send(0, 1, data, sizeof(data)));
  air.events.runUntil(kSecond);
  TEST_ASSERT_FALSE(air.medium.isSending(0));
  TEST_ASSERT_EQUAL(1, air.clients[1].received);
  TEST_ASSERT_EQUAL(sizeof(data), air.clients[1].last.size());
  TEST_ASSERT_EQUAL_MEMORY(data, air.clients[1].last.data(), sizeof(data));
  TEST_ASSERT_INT_WITHIN(1, -86, air.clients[1].lastRssi);
  TEST_ASSERT_EQUAL(0, air.clients[2].received);
  TEST_ASSERT_FALSE(air.medium.canHear(0, 3));
}

static void wrongSendIsRefused() {
  Air air({{0, 0}, {10, 0}});
  const uint8_t data[251] = {};
  TEST_ASSERT_FALSE(air.medium.send(0, 0, data, 10));
  TEST_ASSERT_FALSE(air.medium.send(0, 1, data, 0));
  TEST_ASSERT_FALSE(air.medium.send(0, 1, data, 251));
  air.medium.setPower(0, false);
  TEST_ASSERT_FALSE(air.medium.send(0, 1, data, 10));
}

static void lossGrowsWithDistance() {
  const RadioConfig config;
  TEST_ASSERT_EQUAL_FLOAT(0.0, distanceLoss(config, 60.0));
  TEST_ASSERT_FLOAT_WITHIN(0.001, 0.5, distanceLoss(config, 80.0));
  TEST_ASSERT_EQUAL_FLOAT(1.0, distanceLoss(config, 100.0));

  Air air({{0, 0}, {80, 0}});
  int left = 4000;
  air.clients[0].afterSend = [&] {
    if (--left > 0) {
      air.send(0, kEveryone);
    }
  };
  air.send(0, kEveryone);
  air.events.runUntil(60 * kSecond);
  TEST_ASSERT_INT_WITHIN(150, 2000, air.clients[1].received);
}

static void unicastRetriesUntilItArrives() {
  RadioConfig config;
  config.extraLoss = 0.2;
  Air air({{0, 0}, {10, 0}}, config);
  int left = 2000;
  air.clients[0].afterSend = [&] {
    if (--left > 0) {
      air.send(0, 1);
    }
  };
  air.send(0, 1);
  air.events.runUntil(60 * kSecond);
  const RadioCounters sender = air.medium.counters(0);
  TEST_ASSERT_EQUAL(2000, air.clients[0].done + air.clients[0].failed);
  TEST_ASSERT_GREATER_THAN(1990, air.clients[0].done);
  // Frame and acknowledgement must both arrive: 0.8 * 0.8 = 0.64 of the tries.
  TEST_ASSERT_FLOAT_WITHIN(0.03, 1.0 / 0.64, static_cast<double>(sender.framesSent) / 2000.0);
  // A lost acknowledgement makes a copy. The program does not see it.
  TEST_ASSERT_LESS_OR_EQUAL(2000, air.clients[1].received);
  TEST_ASSERT_GREATER_THAN(100, air.medium.counters(1).copiesDropped);
}

static void copiesCanBeShown() {
  RadioConfig config;
  config.dropRetryCopies = false;
  Air air({{0, 0}, {10, 0}}, config);
  air.medium.setLinkLoss(1, 0, 1.0);  // No acknowledgement comes back.
  air.send(0, 1);
  air.events.runUntil(kSecond);
  TEST_ASSERT_EQUAL(8, air.clients[1].received);
  TEST_ASSERT_EQUAL(1, air.clients[0].failed);
}

static void unicastToMissingNodeFails() {
  Air air({{0, 0}, {10, 0}});
  air.medium.setPower(1, false);
  air.send(0, 1);
  air.events.runUntil(kSecond);
  TEST_ASSERT_EQUAL(1, air.clients[0].failed);
  TEST_ASSERT_EQUAL_UINT64(8, air.medium.counters(0).framesSent);
  air.send(0, kNoNode);
  air.events.runUntil(2 * kSecond);
  TEST_ASSERT_EQUAL(2, air.clients[0].failed);
}

/** Nodes that hear each other wait, so only equal random slots collide. */
static void neighborsShareTheAir() {
  int received = 0;
  for (uint64_t seed = 1; seed <= 1000; ++seed) {
    Air air({{0, 0}, {10, 0}, {5, 5}}, RadioConfig(), seed);
    air.send(0, kEveryone);
    air.send(1, kEveryone);
    air.events.runUntil(kSecond);
    received += air.clients[2].received;
  }
  // The same slot has a chance of 1 in 32. Then both frames are lost.
  TEST_ASSERT_INT_WITHIN(40, 2000 - 2 * 1000 / 32, received);
}

static void hiddenNodesCollide() {
  int received = 0;
  uint64_t collisions = 0;
  for (uint64_t seed = 1; seed <= 200; ++seed) {
    Air air(kHiddenRow, RadioConfig(), seed);
    TEST_ASSERT_FALSE(air.medium.canHear(0, 2));
    air.send(0, kEveryone, 200);
    air.send(2, kEveryone, 200);
    air.events.runUntil(kSecond);
    received += air.clients[1].received;
    collisions += air.medium.counters(1).lostToCollision;
  }
  // The random wait is much shorter than the frame, so they always overlap.
  TEST_ASSERT_EQUAL(0, received);
  TEST_ASSERT_EQUAL_UINT64(400, collisions);
}

/** After a collision the random wait grows, so both unicasts arrive. */
static void hiddenUnicastsRecover() {
  int done = 0;
  for (uint64_t seed = 1; seed <= 200; ++seed) {
    Air air(kHiddenRow, RadioConfig(), seed);
    air.send(0, 1, 55);
    air.send(2, 1, 55);
    air.events.runUntil(kSecond);
    done += air.clients[0].done + air.clients[2].done;
  }
  TEST_ASSERT_GREATER_THAN(380, done);
}

static void strongSignalSurvivesCollision() {
  // Node 1 is very close to node 0, and node 2 is far away.
  Air air({{0, 0}, {5, 0}, {59, 0}});
  air.medium.setLinkLoss(0, 2, 1.0);
  air.medium.setLinkLoss(2, 0, 1.0);
  air.send(0, kEveryone, 200);
  air.send(2, kEveryone, 200);
  air.events.runUntil(kSecond);
  TEST_ASSERT_EQUAL(1, air.clients[1].received);
  TEST_ASSERT_EQUAL_UINT64(1, air.medium.counters(1).lostToCollision);
}

static void otherChannelsAreSeparate() {
  Air air({{0, 0}, {10, 0}, {20, 0}});
  TEST_ASSERT_TRUE(air.medium.setChannel(2, 6));
  TEST_ASSERT_FALSE(air.medium.setChannel(2, 0));
  TEST_ASSERT_FALSE(air.medium.setChannel(2, 14));
  air.send(0, kEveryone);
  TEST_ASSERT_FALSE(air.medium.setChannel(0, 6));  // Still sending.
  air.events.runUntil(kSecond);
  TEST_ASSERT_EQUAL(1, air.clients[1].received);
  TEST_ASSERT_EQUAL(0, air.clients[2].received);
}

static void nodeThatTunesInMissesTheFrame() {
  Air air({{0, 0}, {10, 0}});
  air.medium.setChannel(1, 6);
  air.send(0, kEveryone, 200);
  // The wait before sending is at most 50 + 31 * 20 = 670 us, and the frame
  // needs 2136 us. So at 1000 us the frame is in the air.
  air.events.at(1000, [&] { air.medium.setChannel(1, 1); });
  air.events.runUntil(kSecond);
  TEST_ASSERT_EQUAL(0, air.clients[1].received);
  TEST_ASSERT_EQUAL_UINT64(1, air.medium.counters(1).lostWhileTuning);
}

static void powerLossCutsTheFrame() {
  Air air({{0, 0}, {10, 0}});
  air.send(0, kEveryone, 200);
  air.events.at(1000, [&] { air.medium.setPower(0, false); });
  air.events.runUntil(kSecond);
  TEST_ASSERT_EQUAL(0, air.clients[1].received);
  TEST_ASSERT_EQUAL(0, air.clients[0].done + air.clients[0].failed);
  air.medium.setPower(0, true);
  air.send(0, kEveryone);
  air.events.runUntil(2 * kSecond);
  TEST_ASSERT_EQUAL(1, air.clients[1].received);
}

static void largeFrameNeedsLargeReceiver() {
  Air air({{0, 0}, {10, 0}, {20, 0}});
  air.medium.setMaxMessageBytes(0, 1470);
  air.medium.setMaxMessageBytes(1, 1470);
  TEST_ASSERT_TRUE(air.send(0, kEveryone, 1000));
  air.events.runUntil(kSecond);
  TEST_ASSERT_EQUAL(1, air.clients[1].received);
  TEST_ASSERT_EQUAL(0, air.clients[2].received);
  TEST_ASSERT_EQUAL_UINT64(1, air.medium.counters(2).lostTooLarge);
}

/** A program may do anything in a callback, also turn off the sender. */
static void callbacksCanChangeTheAir() {
  Air air({{0, 0}, {10, 0}, {20, 0}});
  air.clients[1].afterReceive = [&] {
    air.medium.setPower(0, false);
    air.medium.setPower(2, false);
    air.send(1, kEveryone);
  };
  air.send(0, kEveryone);
  air.events.runUntil(kSecond);
  TEST_ASSERT_EQUAL(1, air.clients[1].received);
  TEST_ASSERT_EQUAL(1, air.clients[1].done);
  TEST_ASSERT_EQUAL(0, air.clients[0].done);
  TEST_ASSERT_EQUAL(0, air.clients[2].received);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(timingMatchesTheFormula);
  RUN_TEST(countersMatchTheFormula);
  RUN_TEST(messageArrivesUnchanged);
  RUN_TEST(wrongSendIsRefused);
  RUN_TEST(lossGrowsWithDistance);
  RUN_TEST(unicastRetriesUntilItArrives);
  RUN_TEST(copiesCanBeShown);
  RUN_TEST(unicastToMissingNodeFails);
  RUN_TEST(neighborsShareTheAir);
  RUN_TEST(hiddenNodesCollide);
  RUN_TEST(hiddenUnicastsRecover);
  RUN_TEST(strongSignalSurvivesCollision);
  RUN_TEST(otherChannelsAreSeparate);
  RUN_TEST(nodeThatTunesInMissesTheFrame);
  RUN_TEST(powerLossCutsTheFrame);
  RUN_TEST(largeFrameNeedsLargeReceiver);
  RUN_TEST(callbacksCanChangeTheAir);
  return UNITY_END();
}
