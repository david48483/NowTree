/**
 * @file Node.cpp
 * @brief Gives every call of Node to the Runtime. It has no logic of its own.
 */
#include "Node.h"

#include <new>

#include "internal/Runtime.h"

namespace nowtree {

/**
 * @brief The implementation. Without memory for it, begin() returns Error::NoMemory.
 */
class Node::Impl : public internal::Runtime {};

Node::Node() : impl_(new(std::nothrow) Impl) {}

Node::~Node() {
  // The tasks must be gone before the destructors of the implementation run.
  end();
}

Error Node::begin(const NodeConfig& config) {
  return impl_ ? impl_->begin(config) : Error::NoMemory;
}

void Node::end() {
  if (impl_) {
    impl_->end();
  }
}

Error Node::setStatus(const void* data, size_t size) {
  return impl_ ? impl_->setStatus(data, size) : Error::NotRunning;
}

Error Node::setGroups(GroupMask groups) {
  return impl_ ? impl_->setGroups(groups) : Error::NotRunning;
}

bool Node::receive(Command& command, uint32_t timeoutMs) {
  return impl_ && impl_->receive(command, timeoutMs);
}

Error Node::onCommand(CommandHandler handler) {
  return impl_ ? impl_->setHandler(&internal::Handlers::command, handler) : Error::NoMemory;
}

Error Node::onDiagnostic(DiagnosticHandler handler) {
  return impl_ ? impl_->setHandler(&internal::Handlers::diagnostic, handler) : Error::NoMemory;
}

Error Node::setLogger(ILogger* logger) {
  return impl_ ? impl_->setLogger(logger) : Error::NotRunning;
}

Error Node::setPowerSource(PowerSource source) {
  return impl_ ? impl_->setPowerSource(source) : Error::NotRunning;
}

NodeState Node::state() const {
  return impl_ ? impl_->snapshot().nodeState : NodeState::Stopped;
}

MacAddress Node::address() const {
  return impl_ ? impl_->snapshot().address : MacAddress();
}

MacAddress Node::parent() const {
  return impl_ ? impl_->snapshot().parent : MacAddress();
}

uint8_t Node::distance() const {
  return impl_ ? impl_->snapshot().distance : static_cast<uint8_t>(0);
}

uint8_t Node::channel() const {
  return impl_ ? impl_->snapshot().channel : static_cast<uint8_t>(0);
}

Stats Node::stats() const {
  return impl_ ? impl_->snapshot().stats : Stats();
}

size_t Node::history(DiagnosticEvent* events, size_t capacity) const {
  return impl_ ? impl_->history(events, capacity) : 0;
}

DisconnectReason Node::lastDisconnect() const {
  return impl_ ? impl_->snapshot().lastDisconnect : DisconnectReason::None;
}

}  // namespace nowtree
