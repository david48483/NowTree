/**
 * @file MemoryStorage.h
 * @brief Storage in memory that can fail, or lose power, at a chosen write.
 */
#pragma once

#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "nowtree/Interfaces.h"

/// Keeps values in a map. It stands for the flash memory of a board.
class MemoryStorage : public nowtree::IStorage {
 public:
  /// What happens at the next write.
  enum class NextWrite {
    Works,       ///< The value is saved.
    LostBefore,  ///< The old value stays, and the caller gets an error.
    LostAfter,   ///< The new value is saved, but the caller still gets an error.
  };

  nowtree::Error read(const char* key, void* data, size_t capacity, size_t& size) override {
    size = 0;
    if (failReads) {
      return nowtree::Error::StorageFailed;
    }
    const auto found = values.find(key);
    if (found == values.end()) {
      return nowtree::Error::Ok;
    }
    if (found->second.size() > capacity) {
      return nowtree::Error::PayloadTooLarge;
    }
    size = found->second.size();
    std::memcpy(data, found->second.data(), size);
    return nowtree::Error::Ok;
  }

  nowtree::Error write(const char* key, const void* data, size_t size) override {
    ++writeCount;
    const NextWrite mode = nextWrite;
    nextWrite = NextWrite::Works;
    if (mode != NextWrite::LostBefore) {
      const uint8_t* bytes = static_cast<const uint8_t*>(data);
      values[key] = std::vector<uint8_t>(bytes, bytes + size);
    }
    return mode == NextWrite::Works ? nowtree::Error::Ok : nowtree::Error::StorageFailed;
  }

  nowtree::Error remove(const char* key) override {
    values.erase(key);
    return nowtree::Error::Ok;
  }

  std::map<std::string, std::vector<uint8_t>> values;  ///< The saved values.
  NextWrite nextWrite = NextWrite::Works;              ///< Used for one write only.
  bool failReads = false;                              ///< Every read fails while true.
  int writeCount = 0;                                  ///< Number of write() calls.
};
