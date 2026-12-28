/**
 * @file test_main.cpp
 * @brief Tests the byte layout of every message and the early checks.
 */
#include <unity.h>

#include <cstring>

#include "../support/SampleMessages.h"

using namespace samples;

void setUp() {}
void tearDown() {}

static void assertResult(CodecResult expected, CodecResult actual) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(expected), static_cast<uint8_t>(actual));
}

static size_t sampleSize(MessageType type) {
  uint8_t data[kMaxFrameBytesV2];
  FrameBuffer out = {data, sizeof(data), 0};
  assertResult(CodecResult::Ok, write(type, out));
  return out.size;
}

static void test_sizes_match_the_protocol() {
  TEST_ASSERT_EQUAL(55, sampleSize(MessageType::Status));
  TEST_ASSERT_EQUAL(53, sampleSize(MessageType::Join));
  TEST_ASSERT_EQUAL(68, sampleSize(MessageType::Command));
  TEST_ASSERT_EQUAL(33, sampleSize(MessageType::CommandAck));
  TEST_ASSERT_EQUAL(49, sampleSize(MessageType::GroupCommand));
  TEST_ASSERT_EQUAL(43, sampleSize(MessageType::BetterRoot));
  TEST_ASSERT_EQUAL(43 + 3 * 6, sampleSize(MessageType::Assign));
  TEST_ASSERT_EQUAL(45 + 3, sampleSize(MessageType::Beacon));
  TEST_ASSERT_EQUAL(24, sampleSize(MessageType::Probe));
  TEST_ASSERT_EQUAL(45, sampleSize(MessageType::ProbeReply));
  TEST_ASSERT_EQUAL(31, sampleSize(MessageType::ChannelMove));
  TEST_ASSERT_EQUAL(38, sampleSize(MessageType::LastNumber));
}

// These bytes are written by hand. If this test fails, the radio format changed.
static void test_exact_bytes() {
  uint8_t data[250];
  FrameBuffer out = {data, sizeof(data), 0};

  const uint8_t join[53] = {0x11, 0x22, 0x33, 0x44, 0x22, 0x05, 8,                       //
                            0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0,    0,    0, 0, 0, 0,  //
                            0x01, 0x02, 0x03, 0x04,                                      //
                            0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0x21, 0x22,              //
                            0x31, 0x32, 0x33, 0x34, 0x41, 0x42,                          //
                            0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98};
  assertResult(CodecResult::Ok, write(MessageType::Join, out));
  TEST_ASSERT_EQUAL(sizeof(join), out.size);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(join, data, sizeof(join));

  const uint8_t beaconBytes[48] = {0x11, 0x22, 0x33, 0x44, 0x28, 0x13,           //
                                   0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5,           //
                                   0x01, 0x02, 0x03, 0x04,                       //
                                   1,    0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5,     //
                                   0x11, 0x12, 0x13, 0x14, 2,    6,    3,    9,  //
                                   0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 1,    2, 3};
  assertResult(CodecResult::Ok, write(MessageType::Beacon, out));
  TEST_ASSERT_EQUAL(sizeof(beaconBytes), out.size);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(beaconBytes, data, sizeof(beaconBytes));

  const uint8_t move[31] = {0x11, 0x22, 0x33, 0x44, 0x2B, 0,                             //
                            0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0x01, 0x02, 0x03, 0x04,  //
                            13,   0x81, 0x82, 0x83, 0x84, 0xB8, 0x0B};
  assertResult(CodecResult::Ok, write(MessageType::ChannelMove, out));
  TEST_ASSERT_EQUAL(sizeof(move), out.size);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(move, data, sizeof(move));

  assertResult(CodecResult::Ok, write(MessageType::GroupCommand, out));
  const uint8_t groups[6] = {0xFF, 0x47, 0x61, 0x62, 0x63, 0x64};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(groups, data + 13, sizeof(groups));

  assertResult(CodecResult::Ok, write(MessageType::Command, out));
  TEST_ASSERT_EQUAL_HEX8(3, data[23]);
  TEST_ASSERT_EQUAL_HEX8(0xB0, data[24]);
  TEST_ASSERT_EQUAL_HEX8(0x51, data[42]);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(kUserData, data + 44, sizeof(kUserData));
}

static void test_every_type_survives_reading_and_writing() {
  for (MessageType type : kAllTypes) {
    uint8_t first[250];
    uint8_t second[250];
    FrameBuffer out = {first, sizeof(first), 0};
    FrameBuffer again = {second, sizeof(second), 0};
    assertResult(CodecResult::Ok, write(type, out));
    FrameInfo info = FrameInfo();
    assertResult(CodecResult::Ok, inspect(first, out.size, kNetworkId, kMaxFrameBytesV1, info));
    TEST_ASSERT_TRUE(info.type == type);
    TEST_ASSERT_TRUE(info.origin == kOrigin);
    TEST_ASSERT_EQUAL_UINT32(kCounter, info.counter);
    assertResult(CodecResult::Ok, rewrite(first, out.size, again));
    TEST_ASSERT_EQUAL(out.size, again.size);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(first, second, out.size);
  }
}

static void test_fields_are_read_correctly() {
  uint8_t data[250];
  FrameBuffer out = {data, sizeof(data), 0};

  assertResult(CodecResult::Ok, write(MessageType::Status, out));
  EndToEndHeader header = EndToEndHeader();
  assertResult(CodecResult::Ok, decodeHeader(data, out.size, header));
  TEST_ASSERT_EQUAL_HEX32(kNetworkId, header.networkId);
  TEST_ASSERT_EQUAL_HEX8(kFlagStatusBit | kFlagOnBattery, header.flags);
  TEST_ASSERT_EQUAL(8, header.ttl);
  TEST_ASSERT_TRUE(header.destination.isZero());
  StatusMessage status = StatusMessage();
  assertResult(CodecResult::Ok, decode(data, out.size, status));
  TEST_ASSERT_TRUE(status.parent == kParent);
  TEST_ASSERT_EQUAL_HEX16(0x2221, status.lastGroupCommand);
  TEST_ASSERT_EQUAL(sizeof(kUserData), status.dataSize);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(kUserData, status.data, sizeof(kUserData));

  assertResult(CodecResult::Ok, write(MessageType::Assign, out));
  AssignMessage assign = AssignMessage();
  assertResult(CodecResult::Ok, decode(data, out.size, assign));
  TEST_ASSERT_EQUAL(3, assign.route.hopCount);
  TEST_ASSERT_EQUAL(2, assign.route.hops[2].bytes[5]);
  TEST_ASSERT_EQUAL_HEX16(0x7271, assign.index);
  TEST_ASSERT_EQUAL(9, assign.indexEpoch);
  TEST_ASSERT_TRUE(assign.startId == 0x9897969594939291);

  assertResult(CodecResult::Ok, write(MessageType::ChannelMove, out));
  ChannelMoveMessage move = ChannelMoveMessage();
  assertResult(CodecResult::Ok, decode(data, out.size, move));
  TEST_ASSERT_EQUAL(13, move.channel);
  TEST_ASSERT_EQUAL_HEX32(0x84838281, move.moveSeq);
  TEST_ASSERT_EQUAL(3000, move.remainingMs);
}

static void test_status_size_limits() {
  uint8_t data[kMaxFrameBytesV2 + 1];
  uint8_t user[1432] = {0};
  StatusMessage message = {kParent, 0, user, 211};
  FrameBuffer v1 = {data, kMaxFrameBytesV1, 0};
  assertResult(CodecResult::Ok, encode(endToEndHeader(), message, v1));
  TEST_ASSERT_EQUAL(250, v1.size);
  message.dataSize = 212;
  assertResult(CodecResult::BufferTooSmall, encode(endToEndHeader(), message, v1));
  TEST_ASSERT_EQUAL(0, v1.size);

  FrameBuffer v2 = {data, sizeof(data), 0};
  message.dataSize = 1431;
  assertResult(CodecResult::Ok, encode(endToEndHeader(), message, v2));
  TEST_ASSERT_EQUAL(1470, v2.size);
  FrameInfo info = FrameInfo();
  assertResult(CodecResult::Ok, inspect(data, 1470, kNetworkId, kMaxFrameBytesV2, info));
  assertResult(CodecResult::TooLong, inspect(data, 1470, kNetworkId, kMaxFrameBytesV1, info));
  assertResult(CodecResult::TooLong, inspect(data, 1471, kNetworkId, 5000, info));
  message.dataSize = 1432;
  assertResult(CodecResult::TooLong, encode(endToEndHeader(), message, v2));
}

static void test_other_messages_stay_small_in_v2() {
  uint8_t data[kMaxFrameBytesV2];
  uint8_t user[250] = {0};
  FrameBuffer out = {data, sizeof(data), 0};
  CommandMessage command = {route(16), 1, user, 250 - 34 - 96};
  assertResult(CodecResult::Ok, encode(endToEndHeader(), command, out));
  TEST_ASSERT_EQUAL(250, out.size);
  ++command.dataSize;
  assertResult(CodecResult::TooLong, encode(endToEndHeader(), command, out));
  command.dataSize = SIZE_MAX;
  assertResult(CodecResult::TooLong, encode(endToEndHeader(), command, out));

  EndToEndHeader header = endToEndHeader();
  header.destination = groupDestination(1);
  GroupCommandMessage group = {1, user, 250 - 33};
  assertResult(CodecResult::Ok, encode(header, group, out));
  ++group.dataSize;
  assertResult(CodecResult::TooLong, encode(header, group, out));
}

static void test_wrong_values_are_not_written() {
  uint8_t data[250];
  FrameBuffer out = {data, sizeof(data), 0};
  CommandMessage command = {route(17), 1, nullptr, 0};
  assertResult(CodecResult::InvalidField, encode(endToEndHeader(), command, out));
  command.route = route(1);
  command.dataSize = 1;
  assertResult(CodecResult::InvalidField, encode(endToEndHeader(), command, out));

  const GroupCommandMessage group = {1, nullptr, 0};
  assertResult(CodecResult::InvalidField, encode(endToEndHeader(), group, out));

  ChannelMoveMessage move = {0, 1, 1};
  assertResult(CodecResult::InvalidField, encode(localHeader(), move, out));
  move.channel = 14;
  assertResult(CodecResult::InvalidField, encode(localHeader(), move, out));
  const LastNumberMessage number = {kParent, 5, 5};
  assertResult(CodecResult::InvalidField, encode(localHeader(), number, out));

  BeaconMessage message = beacon();
  LocalHeader local = localHeader();
  local.flags = 5;  // There is no round code 5.
  assertResult(CodecResult::InvalidField, encodeBeacon(local, message, out));
  uint8_t bits[65] = {0};
  message.ackBits = bits;
  message.ackSize = 65;
  assertResult(CodecResult::TooLong, encodeBeacon(localHeader(), message, out));
  message.ackSize = 1;
  assertResult(CodecResult::TooLong, encodeProbeReply(localHeader(), message, out));
  TEST_ASSERT_EQUAL(0, out.size);
}

static void test_wrong_values_are_not_read() {
  uint8_t data[250];
  FrameBuffer out = {data, sizeof(data), 0};
  assertResult(CodecResult::Ok, write(MessageType::Command, out));
  CommandMessage command = CommandMessage();
  data[23] = 17;
  assertResult(CodecResult::InvalidField, decode(data, out.size, command));
  data[23] = 16;  // More hops than the message has bytes for.
  assertResult(CodecResult::TooShort, decode(data, out.size, command));

  assertResult(CodecResult::Ok, write(MessageType::Assign, out));
  AssignMessage assign = AssignMessage();
  data[23] = 2;  // One hop is left over.
  assertResult(CodecResult::TooLong, decode(data, out.size, assign));

  assertResult(CodecResult::Ok, write(MessageType::Beacon, out));
  BeaconMessage message = BeaconMessage();
  data[16] = 2;  // The root is real (1) or a leader (0).
  assertResult(CodecResult::InvalidField, decode(data, out.size, message));

  assertResult(CodecResult::Ok, write(MessageType::LastNumber, out));
  LastNumberMessage number = LastNumberMessage();
  data[29] = 0;  // The highest number is now below the one that was seen.
  assertResult(CodecResult::InvalidField, decode(data, out.size, number));

  assertResult(CodecResult::Ok, write(MessageType::GroupCommand, out));
  GroupCommandMessage group = GroupCommandMessage();
  data[13] = 0;
  assertResult(CodecResult::InvalidField, decode(data, out.size, group));
}

static void test_early_rejection() {
  uint8_t data[250];
  FrameBuffer out = {data, sizeof(data), 0};
  FrameInfo info = FrameInfo();
  for (MessageType type : kAllTypes) {
    assertResult(CodecResult::Ok, write(type, out));
    assertResult(CodecResult::OtherNetwork, inspect(data, out.size, 1, 250, info));
    const uint8_t verType = data[4];
    data[4] = static_cast<uint8_t>(verType ^ 0x40);
    assertResult(CodecResult::OtherVersion, inspect(data, out.size, kNetworkId, 250, info));
    data[4] = verType;
  }
  assertResult(CodecResult::TooShort, inspect(nullptr, 0, kNetworkId, 250, info));
  for (size_t size = 0; size < 24; ++size) {
    write(MessageType::Probe, out);
    assertResult(CodecResult::TooShort, inspect(data, size, kNetworkId, 250, info));
  }
  assertResult(CodecResult::TooLong, inspect(data, 25, kNetworkId, 250, info));
}

static void test_unknown_and_reserved_types_are_ignored() {
  uint8_t data[250];
  FrameBuffer out = {data, sizeof(data), 0};
  FrameInfo info = FrameInfo();
  write(MessageType::Status, out);
  for (unsigned number = 0; number < 32; ++number) {
    if (number >= 1 && number <= 12) {
      continue;
    }
    data[4] = static_cast<uint8_t>(0x20 | number);
    assertResult(CodecResult::UnknownType, inspect(data, out.size, kNetworkId, 250, info));
    EndToEndHeader header = EndToEndHeader();
    assertResult(CodecResult::UnknownType, decodeHeader(data, out.size, header));
  }
}

static void test_reading_as_another_type_fails() {
  uint8_t data[250];
  FrameBuffer out = {data, sizeof(data), 0};
  write(MessageType::Join, out);
  StatusMessage status = StatusMessage();
  LocalHeader local = LocalHeader();
  assertResult(CodecResult::WrongType, decode(data, out.size, status));
  assertResult(CodecResult::WrongType, decodeHeader(data, out.size, local));
  write(MessageType::Beacon, out);
  EndToEndHeader header = EndToEndHeader();
  assertResult(CodecResult::WrongType, decodeHeader(data, out.size, header));
}

static void test_ttl() {
  uint8_t data[250];
  FrameBuffer out = {data, sizeof(data), 0};
  write(MessageType::Status, out);
  for (int expected = 7; expected >= 1; --expected) {
    TEST_ASSERT_TRUE(decrementTtl(data, out.size));
    TEST_ASSERT_EQUAL(expected, data[6]);
  }
  TEST_ASSERT_FALSE(decrementTtl(data, out.size));
  data[6] = 0;
  TEST_ASSERT_FALSE(decrementTtl(data, out.size));
  write(MessageType::Beacon, out);
  TEST_ASSERT_FALSE(decrementTtl(data, out.size));
}

static void test_small_buffers_are_not_overrun() {
  for (MessageType type : kAllTypes) {
    const size_t needed = sampleSize(type);
    for (size_t capacity = 0; capacity < needed; ++capacity) {
      uint8_t data[250];
      memset(data, 0xEE, sizeof(data));
      FrameBuffer out = {data, capacity, 0};
      assertResult(CodecResult::BufferTooSmall, write(type, out));
      TEST_ASSERT_EQUAL_HEX8(0xEE, data[capacity]);
    }
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_sizes_match_the_protocol);
  RUN_TEST(test_exact_bytes);
  RUN_TEST(test_every_type_survives_reading_and_writing);
  RUN_TEST(test_fields_are_read_correctly);
  RUN_TEST(test_status_size_limits);
  RUN_TEST(test_other_messages_stay_small_in_v2);
  RUN_TEST(test_wrong_values_are_not_written);
  RUN_TEST(test_wrong_values_are_not_read);
  RUN_TEST(test_early_rejection);
  RUN_TEST(test_unknown_and_reserved_types_are_ignored);
  RUN_TEST(test_reading_as_another_type_fails);
  RUN_TEST(test_ttl);
  RUN_TEST(test_small_buffers_are_not_overrun);
  return UNITY_END();
}
