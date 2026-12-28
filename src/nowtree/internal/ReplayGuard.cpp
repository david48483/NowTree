/**
 * @file ReplayGuard.cpp
 * @brief The table of known senders. It does not check signatures.
 */
#include "ReplayGuard.h"

#include <new>

namespace nowtree {
namespace internal {

Error ReplayGuard::begin(size_t maxSenders) {
  end();
  if (maxSenders > SIZE_MAX / sizeof(Entry)) {
    return Error::NoMemory;
  }
  entries_ = new (std::nothrow) Entry[maxSenders]();
  if (entries_ == nullptr) {
    return Error::NoMemory;
  }
  capacity_ = maxSenders;
  return Error::Ok;
}

void ReplayGuard::end() {
  delete[] entries_;
  entries_ = nullptr;
  capacity_ = 0;
  count_ = 0;
}

ReplayResult ReplayGuard::accept(const MacAddress& sender, MessageScope scope, uint32_t counter) {
  // MessageCounter gives 1 or more, so no real message has the number 0.
  if (counter == 0) {
    return ReplayResult::Replayed;
  }
  Entry* entry = findOrAdd(sender);
  if (entry == nullptr) {
    return ReplayResult::TableFull;
  }
  uint32_t& highest =
      scope == MessageScope::EndToEnd ? entry->highestEndToEnd : entry->highestLocal;
  if (counter <= highest) {
    return ReplayResult::Replayed;
  }
  highest = counter;
  return ReplayResult::Fresh;
}

uint32_t ReplayGuard::highest(const MacAddress& sender) const {
  const Entry* entry = find(sender);
  if (entry == nullptr) {
    return 0;
  }
  return entry->highestLocal > entry->highestEndToEnd ? entry->highestLocal
                                                      : entry->highestEndToEnd;
}

void ReplayGuard::raise(const MacAddress& sender, uint32_t counter) {
  Entry* entry = findOrAdd(sender);
  if (entry != nullptr && counter > entry->highestEndToEnd) {
    entry->highestEndToEnd = counter;
  }
}

bool ReplayGuard::forget(const MacAddress& sender) {
  Entry* entry = find(sender);
  if (entry == nullptr) {
    return false;
  }
  --count_;
  *entry = entries_[count_];
  return true;
}

ReplayGuard::Entry* ReplayGuard::findOrAdd(const MacAddress& sender) {
  Entry* entry = find(sender);
  if (entry == nullptr && count_ < capacity_) {
    entry = &entries_[count_];
    ++count_;
    *entry = Entry();
    entry->sender = sender;
  }
  return entry;
}

ReplayGuard::Entry* ReplayGuard::find(const MacAddress& sender) const {
  for (size_t i = 0; i < count_; ++i) {
    if (entries_[i].sender == sender) {
      return &entries_[i];
    }
  }
  return nullptr;
}

}  // namespace internal
}  // namespace nowtree
