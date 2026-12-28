/**
 * @file
 * @brief Implements the ordered list of future events.
 */
#include "EventQueue.h"

#include <utility>

namespace nowtree {
namespace sim {

EventQueue::EventQueue() : now_(0), nextId_(1), executed_(0) {}

EventId EventQueue::at(SimTime time, Callback callback) {
  const EventId id = nextId_++;
  order_.push(Entry{time < now_ ? now_ : time, id});
  callbacks_.emplace(id, std::move(callback));
  return id;
}

EventId EventQueue::after(SimTime delay, Callback callback) {
  return at(now_ + delay, std::move(callback));
}

bool EventQueue::cancel(EventId id) {
  return callbacks_.erase(id) != 0;
}

void EventQueue::dropCancelled() {
  while (!order_.empty() && callbacks_.count(order_.top().id) == 0) {
    order_.pop();
  }
}

bool EventQueue::step() {
  dropCancelled();
  if (order_.empty()) {
    return false;
  }
  const Entry next = order_.top();
  order_.pop();
  // Move the callback out first. It may schedule or cancel other events, and
  // that can change the map while the callback runs.
  const auto found = callbacks_.find(next.id);
  const Callback callback = std::move(found->second);
  callbacks_.erase(found);
  now_ = next.time;
  ++executed_;
  callback();
  return true;
}

void EventQueue::runUntil(SimTime time) {
  for (dropCancelled(); !order_.empty() && order_.top().time <= time; dropCancelled()) {
    step();
  }
  if (now_ < time) {
    now_ = time;
  }
}

}  // namespace sim
}  // namespace nowtree
