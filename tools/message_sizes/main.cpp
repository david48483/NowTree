/**
 * @file main.cpp
 * @brief Prints the size of messages that the codec writes.
 *
 * tools/test_airtime.py builds and runs this program. It compares the sizes
 * with the ones in tools/airtime.py. Each line has a name, a parameter and the
 * size in bytes. The parameter is 0 when the size is fixed.
 */
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "SampleMessages.h"

using namespace samples;

namespace {

uint8_t frame[kMaxFrameBytesV2];
const uint8_t userData[kMaxFrameBytesV2] = {};
bool failed = false;

/// Prints one line. An encode error makes the program fail.
void print(const char* name, size_t parameter, CodecResult result, const FrameBuffer& out) {
  if (result != CodecResult::Ok) {
    std::fprintf(stderr, "Cannot write %s %u.\n", name, static_cast<unsigned>(parameter));
    failed = true;
    return;
  }
  std::printf("%s %u %u\n", name, static_cast<unsigned>(parameter),
              static_cast<unsigned>(out.size));
}

/// Prints a message whose size never changes.
void printFixed(const char* name, MessageType type) {
  FrameBuffer out = {frame, sizeof(frame), 0};
  const CodecResult result = write(type, out);
  print(name, 0, result, out);
}

}  // namespace

int main() {
  FrameBuffer out = {frame, sizeof(frame), 0};

  // 211 and 1431 are the largest status data in ESP-NOW V1 and V2.
  const size_t dataSizes[] = {1, 16, 211, 1431};
  for (const size_t dataSize : dataSizes) {
    const StatusMessage message = {kParent, 0, userData, dataSize};
    const CodecResult result = encode(endToEndHeader(), message, out);
    print("STATUS", dataSize, result, out);
  }

  const size_t hopCounts[] = {1, 3, 16};
  for (const size_t hops : hopCounts) {
    const CommandMessage command = {route(hops), 0, userData, 16};
    CodecResult result = encode(endToEndHeader(), command, out);
    print("CMD", hops, result, out);
    const AssignMessage assign = {route(hops), 0, 0, 0};
    result = encode(endToEndHeader(), assign, out);
    print("ASSIGN", hops, result, out);
  }

  const size_t ackSizes[] = {0, 3, 40};
  for (const size_t ackSize : ackSizes) {
    BeaconMessage message = beacon();
    message.ackBits = userData;
    message.ackSize = ackSize;
    const CodecResult result = encodeBeacon(localHeader(), message, out);
    print("BEACON", ackSize, result, out);
  }

  printFixed("JOIN", MessageType::Join);
  printFixed("CMD_ACK", MessageType::CommandAck);
  printFixed("GROUP_CMD", MessageType::GroupCommand);
  printFixed("CHANNEL_MOVE", MessageType::ChannelMove);
  printFixed("PROBE", MessageType::Probe);
  return failed ? 1 : 0;
}
