/**
 * @file FrameRing.cpp
 * @brief Stores messages of different sizes in one block of memory.
 *
 * Each message is saved as its size (2 bytes), its note (2 bytes), the other
 * board (6 bytes) and its bytes.
 */
#include "FrameRing.h"

#include <cstring>
#include <new>

namespace nowtree {
namespace internal {
namespace {

/// Bytes in front of each message.
constexpr size_t kPrefixBytes = 4 + kMacBytes;

}  // namespace

Error FrameRing::begin(size_t capacity) {
  end();
  bytes_ = new (std::nothrow) uint8_t[capacity];
  if (bytes_ == nullptr) {
    return Error::NoMemory;
  }
  capacity_ = capacity;
  return Error::Ok;
}

void FrameRing::end() {
  delete[] bytes_;
  bytes_ = nullptr;
  capacity_ = 0;
  clear();
}

void FrameRing::clear() {
  start_ = 0;
  used_ = 0;
  count_ = 0;
}

void FrameRing::put(size_t position, const uint8_t* source, size_t size) {
  const size_t begin = (start_ + position) % capacity_;
  const size_t first = size < capacity_ - begin ? size : capacity_ - begin;
  std::memcpy(bytes_ + begin, source, first);
  std::memcpy(bytes_, source + first, size - first);
}

void FrameRing::get(size_t position, uint8_t* target, size_t size) const {
  const size_t begin = (start_ + position) % capacity_;
  const size_t first = size < capacity_ - begin ? size : capacity_ - begin;
  std::memcpy(target, bytes_ + begin, first);
  std::memcpy(target + first, bytes_, size - first);
}

bool FrameRing::push(const MacAddress& to, const uint8_t* data, size_t size, uint16_t note) {
  if (size == 0 || size > UINT16_MAX || size + kPrefixBytes > capacity_ - used_) {
    return false;
  }
  const uint8_t raw[4] = {static_cast<uint8_t>(size & 0xFFU), static_cast<uint8_t>(size >> 8U),
                          static_cast<uint8_t>(note & 0xFFU), static_cast<uint8_t>(note >> 8U)};
  put(used_, raw, sizeof(raw));
  put(used_ + sizeof(raw), to.bytes, kMacBytes);
  put(used_ + kPrefixBytes, data, size);
  used_ += kPrefixBytes + size;
  ++count_;
  return true;
}

size_t FrameRing::front(MacAddress& to, uint8_t* data, size_t capacity, uint16_t* note) const {
  if (count_ == 0) {
    return 0;
  }
  uint8_t raw[4] = {0, 0, 0, 0};
  get(0, raw, sizeof(raw));
  const size_t size = raw[0] | static_cast<size_t>(raw[1]) << 8U;
  if (size > capacity) {
    return 0;
  }
  get(sizeof(raw), to.bytes, kMacBytes);
  get(kPrefixBytes, data, size);
  if (note != nullptr) {
    *note = static_cast<uint16_t>(raw[2] | raw[3] << 8U);
  }
  return size;
}

void FrameRing::pop() {
  if (count_ == 0) {
    return;
  }
  uint8_t raw[2] = {0, 0};
  get(0, raw, sizeof(raw));
  const size_t total = kPrefixBytes + (raw[0] | static_cast<size_t>(raw[1]) << 8U);
  start_ = (start_ + total) % capacity_;
  used_ -= total;
  --count_;
}

}  // namespace internal
}  // namespace nowtree
