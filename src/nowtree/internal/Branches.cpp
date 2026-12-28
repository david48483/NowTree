/**
 * @file Branches.cpp
 * @brief The table of nodes below this one. It does not send.
 */
#include "Branches.h"

namespace nowtree {
namespace internal {

constexpr size_t Branches::kMaxNodes;

Branches::Entry* Branches::findOrAdd(const MacAddress& id, uint64_t now) {
  Entry* free = nullptr;
  for (Entry& entry : entries_) {
    if (now >= entry.untilMs) {
      free = &entry;
    } else if (entry.id == id) {
      return &entry;
    }
  }
  if (free != nullptr) {
    *free = Entry();
    free->id = id;
  }
  return free;
}

void Branches::sawStatus(const MacAddress& origin, uint64_t now, uint64_t keepMs) {
  Entry* entry = findOrAdd(origin, now);
  if (entry == nullptr) {
    overflowUntilMs_ = now + keepMs;
    return;
  }
  entry->untilMs = now + keepMs;
}

void Branches::sawJoin(const MacAddress& origin, GroupMask groups, uint64_t now, uint64_t keepMs) {
  Entry* entry = findOrAdd(origin, now);
  if (entry == nullptr) {
    overflowUntilMs_ = now + keepMs;
    return;
  }
  entry->groupsKnown = true;
  entry->groups = groups;
  entry->untilMs = now + keepMs;
}

bool Branches::needs(GroupMask groups, uint64_t now) const {
  if (now < overflowUntilMs_) {
    return true;
  }
  for (const Entry& entry : entries_) {
    if (now < entry.untilMs && (!entry.groupsKnown || (entry.groups & groups) != 0)) {
      return true;
    }
  }
  return false;
}

void Branches::clear() {
  for (Entry& entry : entries_) {
    entry = Entry();
  }
  overflowUntilMs_ = 0;
}

}  // namespace internal
}  // namespace nowtree
