/**
 * @file MessageCounter.cpp
 * @brief Reserves message numbers in the storage. It does not encrypt.
 */
#include "MessageCounter.h"

#include <cstddef>

#include "ByteIo.h"

namespace nowtree {
namespace internal {

Error MessageCounter::begin() {
  ready_ = false;
  uint8_t raw[sizeof(uint32_t)] = {0};
  size_t size = 0;
  if (storage_.read(kCounterStorageKey, raw, sizeof(raw), size) != Error::Ok) {
    return Error::StorageFailed;
  }
  // Size 0 means a new or erased device. Any other wrong size means damaged
  // data, and that must be reported.
  if (size != 0 && size != sizeof(raw)) {
    return Error::StorageFailed;
  }
  ByteReader reader(raw, sizeof(raw));
  limit_ = size == 0 ? (random_.next() & kMaxRandomStart) : reader.u32();
  // We do not know how many numbers below the limit were used, so skip them all.
  last_ = limit_;
  start_ = last_;
  const Error error = reserve();
  ready_ = error == Error::Ok;
  return error;
}

Error MessageCounter::next(uint32_t& value) {
  if (!ready_) {
    return Error::NotRunning;
  }
  if (last_ == limit_) {
    const Error error = reserve();
    if (error != Error::Ok) {
      return error;
    }
  }
  ++last_;
  value = last_;
  return Error::Ok;
}

Error MessageCounter::skipPast(uint32_t highest, bool& skipped) {
  skipped = false;
  if (!ready_) {
    return Error::NotRunning;
  }
  if (highest <= last_) {
    return Error::Ok;
  }
  if (highest > kMaxSkipPast) {
    return Error::CryptoFailed;
  }
  const uint32_t oldLimit = limit_;
  limit_ = highest + kNumbersAfterLoss + (random_.next() & (kNumbersAfterLoss - 1));
  const uint32_t target = limit_;
  const Error error = reserve();
  if (error != Error::Ok) {
    limit_ = oldLimit;
    return error;
  }
  last_ = target;
  start_ = target;
  skipped = true;
  return Error::Ok;
}

Error MessageCounter::reserve() {
  if (limit_ > UINT32_MAX - kCounterStep) {
    return Error::CryptoFailed;
  }
  const uint32_t newLimit = limit_ + kCounterStep;
  uint8_t raw[sizeof(uint32_t)] = {0};
  ByteWriter writer(raw, sizeof(raw));
  writer.u32(newLimit);
  if (storage_.write(kCounterStorageKey, raw, sizeof(raw)) != Error::Ok) {
    return Error::StorageFailed;
  }
  limit_ = newLimit;
  return Error::Ok;
}

}  // namespace internal
}  // namespace nowtree
