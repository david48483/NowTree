/**
 * @file ByteIo.h
 * @brief Reads and writes numbers one byte at a time, in little-endian order.
 *
 * Radio messages must look the same on every chip and compiler. For that
 * reason the codec never copies a C++ struct into a message.
 *
 * This file does not know any message layout. See Codec.h for that.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "../MacAddress.h"

namespace nowtree {
namespace internal {

/**
 * @brief Writes values into a buffer and never writes past its end.
 *
 * After the first value that does not fit, ok() returns false and all later
 * writes do nothing. The caller checks once, at the end.
 */
class ByteWriter {
 public:
  /**
   * @brief Starts writing at the first byte of a buffer.
   * @param data      Buffer to fill. It must live longer than this object.
   * @param capacity  Size of the buffer in bytes.
   */
  ByteWriter(uint8_t* data, size_t capacity)
      : data_(data), capacity_(capacity), size_(0), ok_(data != nullptr) {}

  /**
   * @brief Writes one byte.
   * @param value  The byte.
   */
  void u8(uint8_t value) { bytes(&value, 1); }

  /**
   * @brief Writes a 16 bit number, low byte first.
   * @param value  The number.
   */
  void u16(uint16_t value) {
    const uint8_t raw[2] = {static_cast<uint8_t>(value & 0xFFU), static_cast<uint8_t>(value >> 8U)};
    bytes(raw, sizeof(raw));
  }

  /**
   * @brief Writes a 32 bit number, low byte first.
   * @param value  The number.
   */
  void u32(uint32_t value) {
    u16(static_cast<uint16_t>(value & 0xFFFFU));
    u16(static_cast<uint16_t>(value >> 16U));
  }

  /**
   * @brief Writes a 64 bit number, low byte first.
   * @param value  The number.
   */
  void u64(uint64_t value) {
    u32(static_cast<uint32_t>(value & 0xFFFFFFFFU));
    u32(static_cast<uint32_t>(value >> 32U));
  }

  /**
   * @brief Writes a device address.
   * @param id  The address.
   */
  void id(const MacAddress& id) { bytes(id.bytes, sizeof(id.bytes)); }

  /**
   * @brief Copies raw bytes.
   * @param source  Bytes to copy. It may be null only when size is 0.
   * @param size    Number of bytes.
   */
  void bytes(const void* source, size_t size) {
    if (!ok_ || size > capacity_ - size_ || (source == nullptr && size > 0)) {
      ok_ = false;
      return;
    }
    if (size > 0) {
      std::memcpy(data_ + size_, source, size);
      size_ += size;
    }
  }

  /**
   * @brief Tells if every value was written.
   * @return true if all writes fitted in the buffer.
   */
  bool ok() const { return ok_; }

  /**
   * @brief Gives the number of bytes written so far.
   * @return Size in bytes.
   */
  size_t size() const { return size_; }

 private:
  uint8_t* data_;    ///< Start of the buffer.
  size_t capacity_;  ///< Size of the buffer in bytes.
  size_t size_;      ///< Bytes written so far.
  bool ok_;          ///< False after a write that did not fit.
};

/**
 * @brief Reads values from a buffer and never reads past its end.
 *
 * After the first value that is missing, ok() returns false and all later
 * reads return zeros. The caller checks once, at the end.
 */
class ByteReader {
 public:
  /**
   * @brief Starts reading at the first byte of a buffer.
   * @param data  Buffer to read. It must live longer than this object.
   * @param size  Size of the buffer in bytes.
   */
  ByteReader(const uint8_t* data, size_t size)
      : data_(data), size_(size), position_(0), ok_(data != nullptr) {}

  /**
   * @brief Reads one byte.
   * @return The byte, or 0 if there is no more data.
   */
  uint8_t u8() {
    const uint8_t* raw = take(1);
    return raw != nullptr ? raw[0] : static_cast<uint8_t>(0);
  }

  /**
   * @brief Reads a 16 bit number, low byte first.
   * @return The number, or 0 if there is not enough data.
   */
  uint16_t u16() {
    const uint8_t* raw = take(2);
    if (raw == nullptr) {
      return 0;
    }
    return static_cast<uint16_t>(raw[0] | (static_cast<uint32_t>(raw[1]) << 8U));
  }

  /**
   * @brief Reads a 32 bit number, low byte first.
   * @return The number, or 0 if there is not enough data.
   */
  uint32_t u32() {
    const uint8_t* raw = take(4);
    if (raw == nullptr) {
      return 0;
    }
    return static_cast<uint32_t>(raw[0]) | (static_cast<uint32_t>(raw[1]) << 8U) |
           (static_cast<uint32_t>(raw[2]) << 16U) | (static_cast<uint32_t>(raw[3]) << 24U);
  }

  /**
   * @brief Reads a 64 bit number, low byte first.
   * @return The number, or 0 if it is missing.
   */
  uint64_t u64() {
    const uint64_t low = u32();
    return static_cast<uint64_t>(u32()) << 32U | low;
  }

  /**
   * @brief Reads a device address.
   * @return The address, or all zeros if there is not enough data.
   */
  MacAddress id() {
    MacAddress result = MacAddress();
    const uint8_t* raw = take(sizeof(result.bytes));
    if (raw != nullptr) {
      std::memcpy(result.bytes, raw, sizeof(result.bytes));
    }
    return result;
  }

  /**
   * @brief Moves forward and gives a pointer to the bytes that were passed.
   * @param size  Number of bytes to take.
   * @return Pointer into the buffer, or null if there is not enough data.
   */
  const uint8_t* take(size_t size) {
    if (!ok_ || size > size_ - position_) {
      ok_ = false;
      return nullptr;
    }
    const uint8_t* result = data_ + position_;
    position_ += size;
    return result;
  }

  /**
   * @brief Gives the number of bytes that were not read yet.
   * @return Size in bytes.
   */
  size_t remaining() const { return size_ - position_; }

  /**
   * @brief Tells if every value was found.
   * @return true if no read passed the end of the buffer.
   */
  bool ok() const { return ok_; }

 private:
  const uint8_t* data_;  ///< Start of the buffer.
  size_t size_;          ///< Size of the buffer in bytes.
  size_t position_;      ///< Index of the next byte to read.
  bool ok_;              ///< False after a read that did not fit.
};

}  // namespace internal
}  // namespace nowtree
