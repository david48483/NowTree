/**
 * @file NodeRegistry.cpp
 * @brief The table of the root, and how it is saved. It does not send messages.
 */
#include "NodeRegistry.h"

#include <cstring>
#include <new>

#include "ByteIo.h"

namespace nowtree {
namespace internal {
namespace {

/// Version of the saved format. A change makes old data invalid.
constexpr uint8_t kFormat = 1;

/// Space for the name of a chunk: "nodes", two digits and an ending zero.
constexpr size_t kChunkKeyBytes = 8;

/**
 * @brief Makes the storage name of a chunk, for example "nodes07".
 * @param chunk     Number of the chunk, 0 to 31.
 * @param[out] key  Gets the name.
 */
void chunkKey(size_t chunk, char (&key)[kChunkKeyBytes]) {
  std::memcpy(key, kRegistryStorageKey, sizeof(kRegistryStorageKey) - 1);
  key[5] = static_cast<char>('0' + chunk / 10);
  key[6] = static_cast<char>('0' + chunk % 10);
  key[7] = '\0';
}

}  // namespace

constexpr size_t NodeRegistry::kNotFound;
constexpr size_t NodeRegistry::kChunkNodes;
constexpr size_t NodeRegistry::kSavedNodeBytes;

Error NodeRegistry::begin(IStorage& storage, IRandom& random, const MacAddress& root,
                          size_t capacity) {
  end();
  entries_ = new (std::nothrow) RegistryEntry[capacity]();
  if (entries_ == nullptr) {
    return Error::NoMemory;
  }
  storage_ = &storage;
  capacity_ = capacity;
  root_ = root;
  changedChunks_ = 0;
  if (load()) {
    updateUsed();
    return Error::Ok;
  }
  for (size_t i = 0; i < capacity_; ++i) {
    entries_[i] = RegistryEntry();
  }
  // Old chunks must not come back with the new epoch, so all are written again.
  for (size_t i = 0; i < capacity_; i += kChunkNodes) {
    markChanged(i);
  }
  const Error error = save();
  if (error != Error::Ok) {
    return error;
  }
  epoch_ = static_cast<uint8_t>(1 + randomBelow(random, 255));
  const uint8_t header[2] = {kFormat, epoch_};
  return storage_->write(kRegistryStorageKey, header, sizeof(header));
}

void NodeRegistry::end() {
  delete[] entries_;
  entries_ = nullptr;
  capacity_ = 0;
  used_ = 0;
  epoch_ = 0;
}

bool NodeRegistry::load() {
  uint8_t header[2] = {0, 0};
  size_t size = 0;
  if (storage_->read(kRegistryStorageKey, header, sizeof(header), size) != Error::Ok ||
      size != sizeof(header) || header[0] != kFormat || header[1] == 0) {
    return false;
  }
  epoch_ = header[1];
  for (size_t first = 0; first < capacity_; first += kChunkNodes) {
    char key[kChunkKeyBytes] = {0};
    chunkKey(first / kChunkNodes, key);
    uint8_t raw[kChunkNodes * kSavedNodeBytes] = {0};
    if (storage_->read(key, raw, sizeof(raw), size) != Error::Ok ||
        (size != 0 && size != sizeof(raw))) {
      return false;
    }
    // A missing chunk is fine: the root had a smaller table before.
    ByteReader reader(raw, sizeof(raw));
    for (size_t i = first; i < first + kChunkNodes && i < capacity_; ++i) {
      entries_[i].id = reader.id();
      entries_[i].groups = reader.u32();
    }
  }
  return true;
}

Error NodeRegistry::save() {
  for (size_t first = 0; first < capacity_; first += kChunkNodes) {
    const uint32_t bit = 1U << (first / kChunkNodes);
    if ((changedChunks_ & bit) == 0) {
      continue;
    }
    uint8_t raw[kChunkNodes * kSavedNodeBytes] = {0};
    ByteWriter writer(raw, sizeof(raw));
    for (size_t i = first; i < first + kChunkNodes && i < capacity_; ++i) {
      writer.id(entries_[i].id);
      writer.u32(entries_[i].groups);
    }
    char key[kChunkKeyBytes] = {0};
    chunkKey(first / kChunkNodes, key);
    if (storage_->write(key, raw, sizeof(raw)) != Error::Ok) {
      return Error::StorageFailed;
    }
    changedChunks_ &= ~bit;
  }
  return Error::Ok;
}

void NodeRegistry::markChanged(size_t index) {
  changedChunks_ |= 1U << (index / kChunkNodes);
}

void NodeRegistry::updateUsed() {
  used_ = capacity_;
  while (used_ > 0 && entries_[used_ - 1].id.isZero()) {
    --used_;
  }
}

size_t NodeRegistry::find(const MacAddress& id) const {
  for (size_t i = 0; i < used_; ++i) {
    if (entries_[i].id == id) {
      return i;
    }
  }
  return kNotFound;
}

size_t NodeRegistry::add(const MacAddress& id) {
  const size_t known = find(id);
  if (known != kNotFound) {
    return known;
  }
  for (size_t i = 0; i < capacity_; ++i) {
    if (entries_[i].id.isZero()) {
      entries_[i] = RegistryEntry();
      entries_[i].id = id;
      markChanged(i);
      updateUsed();
      return i;
    }
  }
  return kNotFound;
}

void NodeRegistry::setGroups(size_t index, GroupMask groups) {
  if (entries_[index].groups != groups) {
    entries_[index].groups = groups;
    markChanged(index);
  }
}

void NodeRegistry::remove(size_t index) {
  entries_[index] = RegistryEntry();
  markChanged(index);
  updateUsed();
}

bool NodeRegistry::findRoute(size_t index, uint8_t maxHops, Route& route) const {
  route.hopCount = 0;
  // Walk up from the node. The parents can be old news, so there can be a loop.
  size_t current = index;
  while (route.hopCount < maxHops && route.hopCount < kMaxRouteHops) {
    route.hops[route.hopCount] = entries_[current].id;
    ++route.hopCount;
    const MacAddress& parent = entries_[current].parent;
    if (parent == root_) {
      for (size_t i = 0; i < route.hopCount / 2U; ++i) {
        const MacAddress swapped = route.hops[i];
        route.hops[i] = route.hops[route.hopCount - 1 - i];
        route.hops[route.hopCount - 1 - i] = swapped;
      }
      return true;
    }
    current = parent.isZero() ? kNotFound : find(parent);
    if (current == kNotFound) {
      return false;
    }
  }
  return false;
}

size_t NodeRegistry::writeAckBits(uint8_t (&bits)[kMaxAckBytes]) const {
  std::memset(bits, 0, sizeof(bits));
  for (size_t i = 0; i < used_; ++i) {
    if (entries_[i].statusBit) {
      bits[i / 8] = static_cast<uint8_t>(bits[i / 8] | 1U << (i % 8));
    }
  }
  return (used_ + 7) / 8;
}

}  // namespace internal
}  // namespace nowtree
