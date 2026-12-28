/**
 * @file
 * @brief Implements the simple program with a fixed tree.
 */
#include "FixedTreeProgram.h"

#include <algorithm>
#include <memory>

namespace nowtree {
namespace sim {

namespace {

/** Place of the origin node in a frame, after the network id. */
const size_t kOriginAt = 4;
/** Place of the message id in a frame. */
const size_t kIdAt = 8;
/** Smallest frame that holds all fields. */
const size_t kSmallestFrame = 16;

/**
 * @brief Writes a number, lowest byte first.
 * @param value  The number.
 * @param count  How many bytes to write.
 * @param out    Gets the bytes.
 */
void writeNumber(uint64_t value, size_t count, uint8_t* out) {
  for (size_t i = 0; i < count; ++i) {
    out[i] = static_cast<uint8_t>(value >> (8 * i));
  }
}

/**
 * @brief Reads a number, lowest byte first.
 * @param data   The bytes.
 * @param count  How many bytes to read.
 * @return The number.
 */
uint64_t readNumber(const uint8_t* data, size_t count) {
  uint64_t value = 0;
  for (size_t i = 0; i < count; ++i) {
    value |= static_cast<uint64_t>(data[i]) << (8 * i);
  }
  return value;
}

}  // namespace

FixedTreeProgram::FixedTreeProgram(NodeHost& host, const FixedTreeConfig& config)
    : host_(host), config_(config), nextWakeMs_(0), sending_(false) {}

ProgramFactory FixedTreeProgram::factory(const FixedTreeConfig& config) {
  return [config](NodeHost& host) {
    return std::unique_ptr<INodeProgram>(new FixedTreeProgram(host, config));
  };
}

void FixedTreeProgram::start() {
  RadioSettings settings;
  settings.networkId = config_.networkId;
  settings.channel = config_.channel;
  settings.maxFrameBytes = std::max(config_.messageBytes, kSmallestFrame);
  if (host_.radio().begin(settings, *this) != Error::Ok || config_.parent == kNoNode) {
    return;
  }
  host_.reportParent(addressOf(config_.parent));
  // A random first wait spreads the messages of all nodes over the interval.
  nextWakeMs_ = host_.random().next() % config_.intervalMs;
  host_.wakeAt(nextWakeMs_);
}

void FixedTreeProgram::onTimer() {
  // The clock restarts with the board. The random number keeps ids unique.
  const uint64_t id = host_.clock().nowMs() << 32 | host_.random().next();
  std::vector<uint8_t> frame(std::max(config_.messageBytes, kSmallestFrame), 0);
  writeNumber(config_.networkId, 4, frame.data());
  writeNumber(host_.node(), 4, &frame[kOriginAt]);
  writeNumber(id, 8, &frame[kIdAt]);
  host_.reportCreated(id);
  waiting_.push_back(frame);
  sendNext();
  nextWakeMs_ += config_.intervalMs;
  host_.wakeAt(nextWakeMs_);
}

void FixedTreeProgram::onFrame(const RadioFrame& frame) {
  if (frame.size < kSmallestFrame) {
    return;
  }
  if (config_.parent == kNoNode) {
    const NodeIndex origin = static_cast<NodeIndex>(readNumber(frame.data + kOriginAt, 4));
    host_.reportArrived(addressOf(origin), readNumber(frame.data + kIdAt, 8));
    return;
  }
  waiting_.push_back(std::vector<uint8_t>(frame.data, frame.data + frame.size));
  sendNext();
}

void FixedTreeProgram::onSendDone(bool delivered) {
  static_cast<void>(delivered);
  sending_ = false;
  sendNext();
}

void FixedTreeProgram::sendNext() {
  if (sending_ || waiting_.empty()) {
    return;
  }
  const std::vector<uint8_t> frame = waiting_.front();
  waiting_.pop_front();
  sending_ = host_.radio().send(addressOf(config_.parent), frame.data(), frame.size()) == Error::Ok;
}

}  // namespace sim
}  // namespace nowtree
