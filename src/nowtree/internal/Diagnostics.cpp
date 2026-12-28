/**
 * @file Diagnostics.cpp
 * @brief The ring of the last events. It does not send anything.
 */
#include "Diagnostics.h"

namespace nowtree {
namespace internal {
namespace {

/// A rejected board is reported again after this time.
constexpr uint64_t kSameRejectedMs = 600000;

/// Shortest time between two reports about any rejected board.
constexpr uint64_t kAnyRejectedMs = 10000;

}  // namespace

constexpr size_t Diagnostics::kRejectedMemory;

Diagnostics::Diagnostics(const IClock& clock, ICoreEvents& events)
    : clock_(clock),
      events_(events),
      history_(),
      next_(0),
      count_(0),
      rejected_(),
      nextRejected_(0),
      nextRejectedMs_(0) {}

void Diagnostics::add(DiagnosticEvent event) {
  event.timeMs = clock_.nowMs();
  history_[next_] = event;
  next_ = (next_ + 1) % kHistorySize;
  if (count_ < kHistorySize) {
    ++count_;
  }
  events_.onDiagnostic(event);
}

void Diagnostics::report(DiagnosticType type, DiagnosticReason reason, const MacAddress& node) {
  DiagnosticEvent event;
  event.type = type;
  event.reason = reason;
  event.node = node;
  add(event);
}

void Diagnostics::reportChannel(uint8_t oldChannel, uint8_t newChannel, DiagnosticReason reason,
                                const MacAddress& node) {
  DiagnosticEvent event;
  event.type = DiagnosticType::ChannelChanged;
  event.reason = reason;
  event.node = node;
  event.oldChannel = oldChannel;
  event.newChannel = newChannel;
  add(event);
}

void Diagnostics::reportPower(PowerSource source) {
  DiagnosticEvent event;
  event.type = DiagnosticType::PowerSourceChanged;
  event.powerSource = source;
  add(event);
}

void Diagnostics::reportRejected(const MacAddress& node, DiagnosticReason reason) {
  const uint64_t now = clock_.nowMs();
  if (now < nextRejectedMs_) {
    return;
  }
  for (const Rejected& old : rejected_) {
    if (old.used && old.node == node && old.reason == reason &&
        now < old.reportedAtMs + kSameRejectedMs) {
      return;
    }
  }
  rejected_[nextRejected_] = Rejected{node, reason, now, true};
  nextRejected_ = (nextRejected_ + 1) % kRejectedMemory;
  nextRejectedMs_ = now + kAnyRejectedMs;
  report(DiagnosticType::NodeRejected, reason, node);
}

size_t Diagnostics::history(DiagnosticEvent* events, size_t capacity) const {
  const size_t copied = count_ < capacity ? count_ : capacity;
  for (size_t i = 0; i < copied; ++i) {
    events[i] = history_[(next_ + kHistorySize - copied + i) % kHistorySize];
  }
  return copied;
}

}  // namespace internal
}  // namespace nowtree
