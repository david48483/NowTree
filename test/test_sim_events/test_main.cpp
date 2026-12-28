/**
 * @file
 * @brief Tests the event list and the random numbers of the simulator.
 */
#include <unity.h>

#include <vector>

#include "EventQueue.h"
#include "SimRandom.h"

using namespace nowtree::sim;

void setUp() {}
void tearDown() {}

static void eventsRunInTimeOrder() {
  EventQueue events;
  std::vector<int> order;
  events.at(30, [&] { order.push_back(3); });
  events.at(10, [&] { order.push_back(1); });
  events.at(10, [&] { order.push_back(2); });
  events.runUntil(100);
  TEST_ASSERT_EQUAL(3, order.size());
  TEST_ASSERT_EQUAL(1, order[0]);
  TEST_ASSERT_EQUAL(2, order[1]);
  TEST_ASSERT_EQUAL(3, order[2]);
  TEST_ASSERT_EQUAL_UINT64(100, events.now());
}

static void runStopsAtTheEndTime() {
  EventQueue events;
  int runs = 0;
  events.at(50, [&] { ++runs; });
  events.at(51, [&] { ++runs; });
  events.runUntil(50);
  TEST_ASSERT_EQUAL(1, runs);
  TEST_ASSERT_EQUAL(1, events.pending());
}

static void cancelledEventDoesNotRun() {
  EventQueue events;
  int runs = 0;
  const EventId second = events.at(20, [&] { ++runs; });
  events.at(10, [&] { TEST_ASSERT_TRUE(events.cancel(second)); });
  events.runUntil(100);
  TEST_ASSERT_EQUAL(0, runs);
  TEST_ASSERT_FALSE(events.cancel(second));
  TEST_ASSERT_FALSE(events.cancel(kNoEvent));
}

static void eventCanScheduleEvents() {
  EventQueue events;
  int runs = 0;
  events.at(10, [&] {
    events.after(5, [&] { ++runs; });
    events.at(0, [&] {  // The past means now.
      TEST_ASSERT_EQUAL_UINT64(10, events.now());
      ++runs;
    });
  });
  events.runUntil(15);
  TEST_ASSERT_EQUAL(2, runs);
}

static void randomNumbersRepeat() {
  SimRandom a(7, 1);
  SimRandom b(7, 1);
  SimRandom otherSeed(8, 1);
  SimRandom otherStream(7, 2);
  int sameSeed = 0;
  int sameStream = 0;
  for (int i = 0; i < 1000; ++i) {
    const uint64_t value = a.next();
    TEST_ASSERT_EQUAL_UINT64(value, b.next());
    sameSeed += value == otherSeed.next() ? 1 : 0;
    sameStream += value == otherStream.next() ? 1 : 0;
  }
  TEST_ASSERT_EQUAL(0, sameSeed);
  TEST_ASSERT_EQUAL(0, sameStream);
}

static void randomNumbersAreSpreadEvenly() {
  SimRandom random(3);
  int buckets[32] = {};
  for (int i = 0; i < 32000; ++i) {
    ++buckets[random.below(32)];
  }
  for (int count : buckets) {
    TEST_ASSERT_INT_WITHIN(200, 1000, count);
  }
  int hits = 0;
  for (int i = 0; i < 10000; ++i) {
    hits += random.chance(0.2) ? 1 : 0;
    TEST_ASSERT_FALSE(random.chance(0.0));
    TEST_ASSERT_TRUE(random.chance(1.0));
  }
  TEST_ASSERT_INT_WITHIN(200, 2000, hits);
  TEST_ASSERT_EQUAL(0, random.below(0));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(eventsRunInTimeOrder);
  RUN_TEST(runStopsAtTheEndTime);
  RUN_TEST(cancelledEventDoesNotRun);
  RUN_TEST(eventCanScheduleEvents);
  RUN_TEST(randomNumbersRepeat);
  RUN_TEST(randomNumbersAreSpreadEvenly);
  return UNITY_END();
}
