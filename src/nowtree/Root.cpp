/**
 * @file Root.cpp
 * @brief Gives every call of Root to the Runtime. It has no logic of its own.
 */
#include "Root.h"

#include <new>

#include "internal/Runtime.h"

namespace nowtree {

/**
 * @brief The implementation. Without memory for it, begin() returns Error::NoMemory.
 */
class Root::Impl : public internal::Runtime {};

Root::Root() : impl_(new(std::nothrow) Impl) {}

Root::~Root() {
  // The tasks must be gone before the destructors of the implementation run.
  end();
}

Error Root::begin(const RootConfig& config) {
  return impl_ ? impl_->begin(config) : Error::NoMemory;
}

void Root::end() {
  if (impl_) {
    impl_->end();
  }
}

Error Root::send(const MacAddress& id, const void* data, size_t size, DeliveryHandler onDone) {
  return impl_ ? impl_->send(id, data, size, onDone) : Error::NotRunning;
}

Error Root::sendToGroups(GroupMask groups, const void* data, size_t size,
                         GroupDeliveryHandler onDone) {
  return impl_ ? impl_->sendToGroups(groups, data, size, onDone) : Error::NotRunning;
}

bool Root::receive(StatusEvent& event, uint32_t timeoutMs) {
  return impl_ && impl_->receive(event, timeoutMs);
}

Error Root::onStatus(StatusHandler handler) {
  return impl_ ? impl_->setHandler(&internal::Handlers::status, handler) : Error::NoMemory;
}

Error Root::onNodeState(NodeStateHandler handler) {
  return impl_ ? impl_->setHandler(&internal::Handlers::nodeState, handler) : Error::NoMemory;
}

Error Root::onNodePower(NodePowerHandler handler) {
  return impl_ ? impl_->setHandler(&internal::Handlers::nodePower, handler) : Error::NoMemory;
}

Error Root::setRoundInterval(Round interval) {
  return impl_ ? impl_->setRound(interval) : Error::NotRunning;
}

Error Root::forgetNode(const MacAddress& id) {
  return impl_ ? impl_->forgetNode(id) : Error::NotRunning;
}

size_t Root::topology(TopologyEntry* nodes, size_t capacity) const {
  return impl_ ? impl_->topology(nodes, capacity) : 0;
}

Error Root::onDiagnostic(DiagnosticHandler handler) {
  return impl_ ? impl_->setHandler(&internal::Handlers::diagnostic, handler) : Error::NoMemory;
}

Error Root::setLogger(ILogger* logger) {
  return impl_ ? impl_->setLogger(logger) : Error::NotRunning;
}

Error Root::setPowerSource(PowerSource source) {
  return impl_ ? impl_->setPowerSource(source) : Error::NotRunning;
}

RootState Root::state() const {
  return impl_ ? impl_->snapshot().rootState : RootState::Stopped;
}

MacAddress Root::address() const {
  return impl_ ? impl_->snapshot().address : MacAddress();
}

MacAddress Root::parent() const {
  return impl_ ? impl_->snapshot().parent : MacAddress();
}

uint8_t Root::distance() const {
  return impl_ ? impl_->snapshot().distance : static_cast<uint8_t>(0);
}

uint8_t Root::channel() const {
  return impl_ ? impl_->snapshot().channel : static_cast<uint8_t>(0);
}

Stats Root::stats() const {
  return impl_ ? impl_->snapshot().stats : Stats();
}

size_t Root::history(DiagnosticEvent* events, size_t capacity) const {
  return impl_ ? impl_->history(events, capacity) : 0;
}

DisconnectReason Root::lastDisconnect() const {
  return impl_ ? impl_->snapshot().lastDisconnect : DisconnectReason::None;
}

}  // namespace nowtree
