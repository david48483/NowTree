/**
 * @file test_main.cpp
 * @brief Gives random and damaged messages to the decoder.
 *
 * Run it in the native_asan environment. There, any read outside a message
 * stops the test. Each message is in its own memory block of the exact size,
 * so even one byte too many is found.
 */
#include <unity.h>

#include <cstring>
#include <memory>

#include "../support/SampleMessages.h"
#include "nowtree/internal/FrameSecurity.h"
#include "nowtree/platform/MbedtlsCrypto.h"

using namespace samples;

/// Enough to reach every branch many times, and still only a few seconds.
static const int kRounds = 300000;

static uint32_t randomState = 0;

void setUp() {
  randomState = 2463534242U;
}
void tearDown() {}

/// xorshift32. A fixed start value makes each run the same.
static uint32_t nextRandom() {
  randomState ^= randomState << 13;
  randomState ^= randomState >> 17;
  randomState ^= randomState << 5;
  return randomState;
}

/// Calls every reading function, also those for another type.
static void readEverything(const uint8_t* frame, size_t size) {
  EndToEndHeader header = EndToEndHeader();
  LocalHeader local = LocalHeader();
  StatusMessage status = StatusMessage();
  JoinMessage join = JoinMessage();
  CommandMessage command = CommandMessage();
  AssignMessage assign = AssignMessage();
  CommandAckMessage ack = CommandAckMessage();
  GroupCommandMessage group = GroupCommandMessage();
  BetterRootMessage betterRoot = BetterRootMessage();
  BeaconMessage beaconMessage = BeaconMessage();
  ChannelMoveMessage move = ChannelMoveMessage();
  LastNumberMessage number = LastNumberMessage();
  decodeHeader(frame, size, header);
  decodeHeader(frame, size, local);
  decode(frame, size, status);
  decode(frame, size, join);
  decode(frame, size, command);
  decode(frame, size, assign);
  decode(frame, size, ack);
  decode(frame, size, group);
  decode(frame, size, betterRoot);
  decode(frame, size, beaconMessage);
  decode(frame, size, move);
  decode(frame, size, number);
}

/// Checks one message. If it can be read, writing it again gives the same bytes.
static bool checkFrame(const uint8_t* bytes, size_t size) {
  std::unique_ptr<uint8_t[]> frame(new uint8_t[size]);
  if (size > 0) {
    memcpy(frame.get(), bytes, size);
  }
  readEverything(frame.get(), size);

  uint8_t again[kMaxFrameBytesV2];
  FrameBuffer out = {again, sizeof(again), 0};
  const bool readable = rewrite(frame.get(), size, out) == CodecResult::Ok;
  if (readable) {
    TEST_ASSERT_EQUAL(size, out.size);
    TEST_ASSERT_EQUAL_MEMORY(frame.get(), again, size - kTagBytes);
  }
  decrementTtl(frame.get(), size);
  return readable;
}

static void test_random_bytes() {
  uint8_t data[1500];
  int readable = 0;
  for (int round = 0; round < kRounds; ++round) {
    // Most sizes are small, because the size limits are there.
    const size_t size = nextRandom() % (round % 10 == 0 ? sizeof(data) : 130);
    for (size_t i = 0; i < size; ++i) {
      data[i] = static_cast<uint8_t>(nextRandom() >> 11);
    }
    if (size > 4) {
      // A valid version, so that the message is not rejected at once.
      data[4] = static_cast<uint8_t>(0x20 | (nextRandom() % 13));
    }
    readable += checkFrame(data, size) ? 1 : 0;
  }
  TEST_ASSERT_TRUE(readable > 1000);
}

static void test_damaged_messages() {
  int readable = 0;
  int rejected = 0;
  for (int round = 0; round < kRounds; ++round) {
    uint8_t data[300] = {0};
    FrameBuffer out = {data, 250, 0};
    write(kAllTypes[nextRandom() % kTypeCount], out);
    size_t size = out.size;
    const uint32_t changes = 1 + nextRandom() % 4;
    for (uint32_t i = 0; i < changes; ++i) {
      switch (nextRandom() % 4) {
        case 0:
          data[nextRandom() % size] = static_cast<uint8_t>(nextRandom() >> 11);
          break;
        case 1:
          data[nextRandom() % size] ^= static_cast<uint8_t>(1U << (nextRandom() % 8));
          break;
        case 2:
          size = 1 + nextRandom() % size;
          break;
        default:
          size += nextRandom() % 10;
          break;
      }
    }
    if (checkFrame(data, size)) {
      ++readable;
    } else {
      ++rejected;
    }
  }
  TEST_ASSERT_TRUE(readable > 1000);
  TEST_ASSERT_TRUE(rejected > 1000);
}

// Without the key nobody can make a message that is accepted.
static void test_random_messages_are_never_authentic() {
  nowtree::platform::MbedtlsCrypto crypto;
  const uint8_t key[kKeyBytes] = {7};
  crypto.setKey(key);
  FrameSecurity security(crypto);
  int checked = 0;
  for (int round = 0; round < kRounds / 10; ++round) {
    uint8_t data[250] = {0};
    FrameBuffer out = {data, sizeof(data), 0};
    write(kAllTypes[nextRandom() % kTypeCount], out);
    for (size_t i = 5; i < out.size; ++i) {
      data[i] = static_cast<uint8_t>(nextRandom() >> 11);
    }
    std::unique_ptr<uint8_t[]> frame(new uint8_t[out.size]);
    std::unique_ptr<uint8_t[]> plain(new uint8_t[out.size]);
    memcpy(frame.get(), data, out.size);
    FrameInfo info = FrameInfo();
    TEST_ASSERT_TRUE(inspect(frame.get(), out.size, kNetworkId, kMaxFrameBytesV1, info) ==
                     CodecResult::Ok);
    bool authentic = true;
    TEST_ASSERT_TRUE(security.open(frame.get(), out.size, info, plain.get(), out.size, authentic) ==
                     Error::Ok);
    TEST_ASSERT_FALSE(authentic);
    ++checked;
  }
  TEST_ASSERT_EQUAL(kRounds / 10, checked);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_random_bytes);
  RUN_TEST(test_damaged_messages);
  RUN_TEST(test_random_messages_are_never_authentic);
  return UNITY_END();
}
