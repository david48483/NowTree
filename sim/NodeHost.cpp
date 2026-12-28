/**
 * @file
 * @brief Implements the simulated board.
 */
#include "NodeHost.h"

#include <cstring>
#include <utility>

namespace nowtree {
namespace sim {

namespace {
/** First random stream of the boards. Lower numbers belong to the air. */
const uint64_t kFirstNodeStream = 1000;
}  // namespace

Error SimStorage::read(const char* key, void* data, size_t capacity, size_t& size) {
  size = 0;
  const auto found = values_.find(key);
  if (found == values_.end()) {
    return Error::Ok;
  }
  if (found->second.size() > capacity) {
    return Error::PayloadTooLarge;
  }
  size = found->second.size();
  std::memcpy(data, found->second.data(), size);
  return Error::Ok;
}

Error SimStorage::write(const char* key, const void* data, size_t size) {
  const uint8_t* bytes = static_cast<const uint8_t*>(data);
  values_[key].assign(bytes, bytes + size);
  ++writes_;
  return Error::Ok;
}

Error SimStorage::remove(const char* key) {
  values_.erase(key);
  return Error::Ok;
}

NodeHost::NodeHost(EventQueue& events, Medium& medium, Metrics& metrics, const Router& router,
                   uint32_t network, const Position& position, size_t maxFrameBytes, uint64_t seed)
    : events_(events),
      metrics_(metrics),
      router_(router),
      network_(network),
      radio_(medium, position, maxFrameBytes,
             [this](uint8_t oldChannel, uint8_t newChannel) {
               static_cast<void>(oldChannel);
               metrics_.addToTimeline(TimelineType::Channel, network_, node(),
                                      std::to_string(newChannel));
             }),
      clock_(events),
      random_(seed, kFirstNodeStream + radio_.node()),
      onBattery_(false),
      timer_(kNoEvent),
      timerCalls_(0) {}

NodeHost::~NodeHost() {
  // The program may still use the radio while it is destroyed, so it goes
  // first.
  program_.reset();
  radio_.end();
  cancelWake();
}

void NodeHost::wakeAt(uint64_t timeMs) {
  cancelWake();
  timer_ = events_.at(clock_.startedAt() + timeMs * kMillisecond, [this] {
    timer_ = kNoEvent;
    ++timerCalls_;
    program_->onTimer();
  });
}

void NodeHost::cancelWake() {
  events_.cancel(timer_);
  timer_ = kNoEvent;
}

void NodeHost::reportParent(const MacAddress& parent) {
  metrics_.parentChanged(node(), parent.isZero() ? kNoNode : nodeOf(parent));
}

void NodeHost::reportCreated(uint64_t id) {
  metrics_.messageCreated(node(), id);
}

void NodeHost::reportArrived(const MacAddress& origin, uint64_t id) {
  metrics_.messageArrived(nodeOf(origin), id);
}

void NodeHost::powerOn(std::unique_ptr<INodeProgram> program) {
  clock_.restart();
  metrics_.nodePower(node(), true);
  program_ = std::move(program);
  program_->start();
}

void NodeHost::powerOff() {
  // The radio stops first. A program that loses power cannot say goodbye.
  radio_.end();
  cancelWake();
  program_.reset();
  // The program could have set the timer again while it was destroyed.
  cancelWake();
  metrics_.nodePower(node(), false);
}

void NodeHost::routerChanged() {
  if (isOn()) {
    program_->onRouterChanged(router_);
  }
}

void NodeHost::setOnBattery(bool onBattery) {
  if (onBattery_ == onBattery) {
    return;
  }
  onBattery_ = onBattery;
  metrics_.addToTimeline(TimelineType::PowerSource, network_, node(),
                         onBattery ? "battery" : "mains");
  if (isOn()) {
    program_->onPowerSource(onBattery);
  }
}

}  // namespace sim
}  // namespace nowtree
