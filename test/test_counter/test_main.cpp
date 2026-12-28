/**
 * @file test_main.cpp
 * @brief Tests that a message number is never used twice, and that old
 *        messages are rejected.
 */
#include <unity.h>

#include "../support/MemoryStorage.h"
#include "nowtree/internal/MessageCounter.h"
#include "nowtree/internal/ReplayGuard.h"

using namespace nowtree;
using namespace nowtree::internal;

/// Gives chosen numbers instead of random ones.
class ChosenRandom : public IRandom {
 public:
  uint32_t next() override { return value; }
  uint32_t value = 0;
};

static ChosenRandom startRandom;

void setUp() {
  startRandom.value = 0;
}
void tearDown() {}

static void assertError(Error expected, Error actual) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(expected), static_cast<uint8_t>(actual));
}

static void saveLimit(MemoryStorage& storage, uint32_t limit) {
  storage.values[kCounterStorageKey] = {
      static_cast<uint8_t>(limit), static_cast<uint8_t>(limit >> 8),
      static_cast<uint8_t>(limit >> 16), static_cast<uint8_t>(limit >> 24)};
}

static void test_counts_up_with_few_writes() {
  MemoryStorage storage;
  MessageCounter counter(storage, startRandom);
  uint32_t value = 0;
  assertError(Error::NotRunning, counter.next(value));
  assertError(Error::Ok, counter.begin());
  for (uint32_t expected = 1; expected <= 3 * kCounterStep; ++expected) {
    assertError(Error::Ok, counter.next(value));
    TEST_ASSERT_EQUAL_UINT32(expected, value);
  }
  TEST_ASSERT_EQUAL(3, storage.writeCount);
}

// Each round is one power cycle. The power can go off at any message, and also
// before or after the storage saved a new limit.
static void test_no_number_repeats_over_1000_restarts() {
  MemoryStorage storage;
  uint32_t random = 12345;
  uint32_t highest = 0;
  int lostWrites = 0;
  for (int restart = 0; restart < 1000; ++restart) {
    MessageCounter counter(storage, startRandom);
    random = random * 1664525U + 1013904223U;
    const uint32_t messages = (random >> 8) % (3 * kCounterStep);
    const uint32_t mode = (random >> 24) % 3;
    const uint32_t cutAfter = mode == 0 ? messages : (random >> 4) % (messages + 1);
    if (mode != 0 && restart % 5 == 0) {
      // The power goes off inside begin().
      storage.nextWrite =
          mode == 1 ? MemoryStorage::NextWrite::LostBefore : MemoryStorage::NextWrite::LostAfter;
      assertError(Error::StorageFailed, counter.begin());
      ++lostWrites;
      continue;
    }
    assertError(Error::Ok, counter.begin());
    for (uint32_t i = 0; i < messages; ++i) {
      if (i == cutAfter) {
        storage.nextWrite =
            mode == 1 ? MemoryStorage::NextWrite::LostBefore : MemoryStorage::NextWrite::LostAfter;
      }
      uint32_t value = 0;
      if (counter.next(value) != Error::Ok) {
        ++lostWrites;
        break;
      }
      TEST_ASSERT_TRUE(value > highest);
      highest = value;
    }
    storage.nextWrite = MemoryStorage::NextWrite::Works;
  }
  // The test is only useful if the power really went off during writes.
  TEST_ASSERT_TRUE(lostWrites > 200);
}

static void test_failed_write_gives_no_number_and_can_be_repeated() {
  MemoryStorage storage;
  MessageCounter counter(storage, startRandom);
  assertError(Error::Ok, counter.begin());
  uint32_t value = 0;
  for (uint32_t i = 0; i < kCounterStep; ++i) {
    counter.next(value);
  }
  storage.nextWrite = MemoryStorage::NextWrite::LostBefore;
  assertError(Error::StorageFailed, counter.next(value));
  TEST_ASSERT_EQUAL_UINT32(kCounterStep, value);
  assertError(Error::Ok, counter.next(value));
  TEST_ASSERT_EQUAL_UINT32(kCounterStep + 1, value);
}

static void test_unreadable_storage_does_not_start() {
  MemoryStorage storage;
  uint32_t value = 0;
  {
    MessageCounter counter(storage, startRandom);
    storage.failReads = true;
    assertError(Error::StorageFailed, counter.begin());
    assertError(Error::NotRunning, counter.next(value));
    TEST_ASSERT_EQUAL(0, storage.writeCount);
  }
  storage.failReads = false;
  for (size_t size = 1; size <= 5; ++size) {
    if (size == 4) {
      continue;
    }
    storage.values[kCounterStorageKey] = std::vector<uint8_t>(size, 1);
    MessageCounter counter(storage, startRandom);
    assertError(Error::StorageFailed, counter.begin());
  }
}

static void test_erased_device_starts_at_a_random_number() {
  MemoryStorage storage;
  uint32_t value = 0;
  startRandom.value = 1000000;
  {
    MessageCounter counter(storage, startRandom);
    assertError(Error::Ok, counter.begin());
    assertError(Error::Ok, counter.next(value));
    TEST_ASSERT_EQUAL_UINT32(1000001, value);
  }
  // A normal restart does not use the random number.
  startRandom.value = 5;
  {
    MessageCounter counter(storage, startRandom);
    assertError(Error::Ok, counter.begin());
    assertError(Error::Ok, counter.next(value));
    TEST_ASSERT_EQUAL_UINT32(1000001 + kCounterStep, value);
  }
  // The highest random number still leaves half of all numbers.
  storage.values.clear();
  startRandom.value = UINT32_MAX;
  MessageCounter counter(storage, startRandom);
  assertError(Error::Ok, counter.begin());
  assertError(Error::Ok, counter.next(value));
  TEST_ASSERT_EQUAL_UINT32(0x80000000U, value);
}

static void test_counter_stops_at_the_end() {
  MemoryStorage storage;
  saveLimit(storage, UINT32_MAX - kCounterStep);
  MessageCounter counter(storage, startRandom);
  assertError(Error::Ok, counter.begin());
  uint32_t value = 0;
  for (uint32_t i = 0; i < kCounterStep; ++i) {
    assertError(Error::Ok, counter.next(value));
  }
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, value);
  assertError(Error::CryptoFailed, counter.next(value));
  assertError(Error::CryptoFailed, counter.begin());
}

static void test_skips_the_numbers_from_before_a_loss() {
  MemoryStorage storage;
  startRandom.value = 1000;
  MessageCounter counter(storage, startRandom);
  bool skipped = true;
  assertError(Error::NotRunning, counter.skipPast(5000, skipped));
  assertError(Error::Ok, counter.begin());
  uint32_t first = 0;
  assertError(Error::Ok, counter.next(first));
  TEST_ASSERT_TRUE(counter.isRecent(first));
  TEST_ASSERT_FALSE(counter.isRecent(first - 1));
  TEST_ASSERT_FALSE(counter.isRecent(first + 1));

  // It never goes back, and a number that leaves too few free ones is refused.
  assertError(Error::Ok, counter.skipPast(first, skipped));
  TEST_ASSERT_FALSE(skipped);
  assertError(Error::CryptoFailed, counter.skipPast(kMaxSkipPast + 1, skipped));
  TEST_ASSERT_FALSE(skipped);

  // After a failed write, the old numbers go on.
  storage.nextWrite = MemoryStorage::NextWrite::LostBefore;
  assertError(Error::StorageFailed, counter.skipPast(5000, skipped));
  TEST_ASSERT_FALSE(skipped);
  uint32_t value = 0;
  assertError(Error::Ok, counter.next(value));
  TEST_ASSERT_EQUAL_UINT32(first + 1, value);

  assertError(Error::Ok, counter.skipPast(5000, skipped));
  TEST_ASSERT_TRUE(skipped);
  TEST_ASSERT_FALSE(counter.isRecent(first));
  assertError(Error::Ok, counter.next(value));
  TEST_ASSERT_TRUE(value > 5000 + kNumbersAfterLoss && value <= 5000 + 2 * kNumbersAfterLoss);
  TEST_ASSERT_TRUE(counter.isRecent(value));

  // The new place survives a restart.
  MessageCounter restarted(storage, startRandom);
  assertError(Error::Ok, restarted.begin());
  uint32_t later = 0;
  assertError(Error::Ok, restarted.next(later));
  TEST_ASSERT_TRUE(later > value);

  assertError(Error::Ok, restarted.skipPast(kMaxSkipPast, skipped));
  TEST_ASSERT_TRUE(skipped);
  assertError(Error::Ok, restarted.next(later));
}

static const MacAddress kA = {{1, 0, 0, 0, 0, 1}};
static const MacAddress kB = {{1, 0, 0, 0, 0, 2}};
static const MacAddress kC = {{1, 0, 0, 0, 0, 3}};

static void assertReplay(ReplayResult expected, ReplayResult actual) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(expected), static_cast<uint8_t>(actual));
}

static void test_old_messages_are_rejected() {
  ReplayGuard guard;
  assertError(Error::Ok, guard.begin(2));
  const MessageScope scope = MessageScope::EndToEnd;
  assertReplay(ReplayResult::Replayed, guard.accept(kA, scope, 0));
  assertReplay(ReplayResult::Fresh, guard.accept(kA, scope, 5));
  assertReplay(ReplayResult::Replayed, guard.accept(kA, scope, 5));
  assertReplay(ReplayResult::Replayed, guard.accept(kA, scope, 4));
  assertReplay(ReplayResult::Fresh, guard.accept(kA, scope, 6));
  assertReplay(ReplayResult::Fresh, guard.accept(kB, scope, 1));
  assertReplay(ReplayResult::Fresh, guard.accept(kA, scope, UINT32_MAX));
  assertReplay(ReplayResult::Replayed, guard.accept(kA, scope, 7));
}

static void test_late_status_after_a_beacon_is_accepted() {
  ReplayGuard guard;
  guard.begin(1);
  assertReplay(ReplayResult::Fresh, guard.accept(kA, MessageScope::Local, 11));
  assertReplay(ReplayResult::Fresh, guard.accept(kA, MessageScope::EndToEnd, 10));
  assertReplay(ReplayResult::Replayed, guard.accept(kA, MessageScope::EndToEnd, 10));
  assertReplay(ReplayResult::Replayed, guard.accept(kA, MessageScope::Local, 11));
}

static void test_news_makes_the_guard_only_stricter() {
  ReplayGuard guard;
  guard.begin(1);
  TEST_ASSERT_EQUAL_UINT32(0, guard.highest(kA));
  guard.accept(kA, MessageScope::Local, 20);
  guard.accept(kA, MessageScope::EndToEnd, 10);
  TEST_ASSERT_EQUAL_UINT32(20, guard.highest(kA));
  guard.raise(kA, 5);
  assertReplay(ReplayResult::Replayed, guard.accept(kA, MessageScope::EndToEnd, 10));
  guard.raise(kA, 30);
  TEST_ASSERT_EQUAL_UINT32(30, guard.highest(kA));
  assertReplay(ReplayResult::Replayed, guard.accept(kA, MessageScope::EndToEnd, 30));
  assertReplay(ReplayResult::Fresh, guard.accept(kA, MessageScope::Local, 21));
  guard.raise(kB, 5);  // There is no room.
  TEST_ASSERT_EQUAL_UINT32(0, guard.highest(kB));
}

static void test_full_table_keeps_known_senders() {
  ReplayGuard guard;
  const MessageScope scope = MessageScope::Local;
  assertReplay(ReplayResult::TableFull, guard.accept(kA, scope, 1));
  guard.begin(2);
  guard.accept(kA, scope, 5);
  guard.accept(kB, scope, 5);
  assertReplay(ReplayResult::TableFull, guard.accept(kC, scope, 5));
  assertReplay(ReplayResult::Replayed, guard.accept(kA, scope, 5));
  assertReplay(ReplayResult::Fresh, guard.accept(kB, scope, 6));

  TEST_ASSERT_TRUE(guard.forget(kA));
  TEST_ASSERT_FALSE(guard.forget(kA));
  TEST_ASSERT_EQUAL(1, guard.count());
  assertReplay(ReplayResult::Replayed, guard.accept(kB, scope, 6));
  assertReplay(ReplayResult::Fresh, guard.accept(kC, scope, 5));
  guard.end();
  guard.end();
  TEST_ASSERT_EQUAL(0, guard.count());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_counts_up_with_few_writes);
  RUN_TEST(test_no_number_repeats_over_1000_restarts);
  RUN_TEST(test_failed_write_gives_no_number_and_can_be_repeated);
  RUN_TEST(test_unreadable_storage_does_not_start);
  RUN_TEST(test_erased_device_starts_at_a_random_number);
  RUN_TEST(test_counter_stops_at_the_end);
  RUN_TEST(test_old_messages_are_rejected);
  RUN_TEST(test_late_status_after_a_beacon_is_accepted);
  RUN_TEST(test_skips_the_numbers_from_before_a_loss);
  RUN_TEST(test_news_makes_the_guard_only_stricter);
  RUN_TEST(test_full_table_keeps_known_senders);
  return UNITY_END();
}
