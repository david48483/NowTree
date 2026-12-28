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
  Entry* entry = find(sender);
  if (entry == nullptr) {
    if (count_ == capacity_) {
      return ReplayResult::TableFull;
    }
    entry = &entries_[count_];
    ++count_;
    *entry = Entry();
    entry->sender = sender;
  }
  uint32_t& highest =
      scope == MessageScope::EndToEnd ? entry->highestEndToEnd : entry->highestLocal;
  if (counter <= highest) {
    return ReplayResult::Replayed;
  }
  highest = counter;
  return ReplayResult::Fresh;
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

ReplayGuard::Entry* ReplayGuard::find(const MacAddress& sender) {
  for (size_t i = 0; i < count_; ++i) {
    if (entries_[i].sender == sender) {
      return &entries_[i];
    }
  }
  return nullptr;
}

}  // namespace internal
}  // namespace nowtree
