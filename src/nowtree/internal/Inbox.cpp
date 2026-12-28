/**
 * @file Inbox.cpp
 * @brief Queues for the program of the user. They do not lock and do not wait.
 */
#include "Inbox.h"

#include <cstring>
#include <new>

namespace nowtree {
namespace internal {

Error Inbox::begin(size_t places, size_t itemBytes) {
  end();
  entries_ = new (std::nothrow) Entry[places];
  bytes_ = new (std::nothrow) uint8_t[places * itemBytes];
  if (entries_ == nullptr || bytes_ == nullptr) {
    end();
    return Error::NoMemory;
  }
  for (size_t i = 0; i < places; ++i) {
    entries_[i] = Entry();
    entries_[i].place = static_cast<uint16_t>(i);
  }
  places_ = places;
  itemBytes_ = itemBytes;
  return Error::Ok;
}

void Inbox::end() {
  delete[] entries_;
  delete[] bytes_;
  entries_ = nullptr;
  bytes_ = nullptr;
  places_ = 0;
  itemBytes_ = 0;
  count_ = 0;
}

void Inbox::append(const Entry& entry, const uint8_t* data) {
  const uint16_t place = entries_[count_].place;
  entries_[count_] = entry;
  entries_[count_].place = place;
  std::memcpy(bytes_ + place * itemBytes_, data, entry.size);
  ++count_;
}

void Inbox::removeAt(size_t index) {
  const uint16_t place = entries_[index].place;
  for (size_t i = index; i + 1 < count_; ++i) {
    entries_[i] = entries_[i + 1];
  }
  --count_;
  entries_[count_].place = place;
}

bool Inbox::addStatus(const MacAddress& from, const uint8_t* data, size_t size) {
  if (size > itemBytes_ || places_ == 0) {
    return false;
  }
  bool lostNothing = true;
  if (count_ == places_) {
    size_t old = 0;
    while (old < count_ && entries_[old].from != from) {
      ++old;
    }
    lostNothing = old < count_;
    removeAt(lostNothing ? old : 0);
  }
  Entry entry = Entry();
  entry.from = from;
  entry.size = static_cast<uint16_t>(size);
  append(entry, data);
  return lostNothing;
}

bool Inbox::addCommand(GroupMask groups, const uint8_t* data, size_t size) {
  if (size > itemBytes_ || count_ == places_) {
    return false;
  }
  Entry entry = Entry();
  entry.groups = groups;
  entry.size = static_cast<uint16_t>(size);
  append(entry, data);
  return true;
}

bool Inbox::take(StatusEvent& event) {
  if (count_ == 0) {
    return false;
  }
  const Entry& entry = entries_[0];
  event.from = entry.from;
  event.size = entry.size;
  std::memcpy(event.data, bytes_ + entry.place * itemBytes_, entry.size);
  removeAt(0);
  return true;
}

bool Inbox::take(Command& command) {
  if (count_ == 0) {
    return false;
  }
  const Entry& entry = entries_[0];
  command.groups = entry.groups;
  command.size = entry.size;
  std::memcpy(command.data, bytes_ + entry.place * itemBytes_, entry.size);
  removeAt(0);
  return true;
}

Error NoticeQueue::begin(size_t places) {
  end();
  notices_ = new (std::nothrow) Notice[places];
  if (notices_ == nullptr) {
    return Error::NoMemory;
  }
  places_ = places;
  return Error::Ok;
}

void NoticeQueue::end() {
  delete[] notices_;
  notices_ = nullptr;
  places_ = 0;
  first_ = 0;
  count_ = 0;
}

bool NoticeQueue::add(const Notice& notice) {
  if (notice.kind == Notice::Kind::NodeState || notice.kind == Notice::Kind::NodePower) {
    for (size_t i = 0; i < count_; ++i) {
      Notice& old = notices_[(first_ + i) % places_];
      if (old.kind == notice.kind && old.id == notice.id) {
        old = notice;
        return true;
      }
    }
  }
  if (count_ == places_) {
    return false;
  }
  notices_[(first_ + count_) % places_] = notice;
  ++count_;
  return true;
}

bool NoticeQueue::take(Notice& notice) {
  if (count_ == 0) {
    return false;
  }
  notice = notices_[first_];
  first_ = (first_ + 1) % places_;
  --count_;
  return true;
}

}  // namespace internal
}  // namespace nowtree
