/**
 * @file FrameRing.h
 * @brief A queue of finished messages that wait for the radio.
 *
 * It does not send and does not look into the messages.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "../Error.h"
#include "../MacAddress.h"

namespace nowtree {
namespace internal {

/**
 * @brief First in, first out. The memory is taken once and has a fixed size.
 *
 * Messages have different sizes, so they share one block of bytes. The order
 * must stay, because receivers drop a message that is older than the last one.
 */
class FrameRing {
 public:
  /// Creates an empty queue without memory. Call begin() first.
  FrameRing() : bytes_(nullptr), capacity_(0), start_(0), used_(0), count_(0) {}
  ~FrameRing() { end(); }
  FrameRing(const FrameRing&) = delete;             ///< Not allowed: it owns memory.
  FrameRing& operator=(const FrameRing&) = delete;  ///< Not allowed: it owns memory.
  FrameRing(FrameRing&&) = delete;                  ///< Not allowed: it owns memory.
  FrameRing& operator=(FrameRing&&) = delete;       ///< Not allowed: it owns memory.

  /**
   * @brief Takes the memory.
   * @param capacity  Number of bytes. Each message needs 8 bytes more than its size.
   * @return Error::Ok        The queue is ready.
   * @return Error::NoMemory  There is not enough free memory.
   */
  Error begin(size_t capacity);

  /// Frees the memory. It is safe to call this more than once.
  void end();

  /**
   * @brief Adds a message at the end.
   * @param to    The next board, or zero for a broadcast.
   * @param data  The message. It is copied.
   * @param size  Its size in bytes, up to 65535.
   * @param note  Any number. front() gives it back.
   * @return false if there is no room. Then nothing changes.
   */
  bool push(const MacAddress& to, const uint8_t* data, size_t size, uint16_t note = 0);

  /**
   * @brief Copies the first message. It stays in the queue.
   * @param[out] to      Gets the next board, or zero for a broadcast.
   * @param[out] data    Gets the message.
   * @param capacity     Number of bytes that fit in data.
   * @param[out] note    Gets the number that was given to push(). Can be null.
   * @return Size of the message, or 0 if the queue is empty or it does not fit.
   */
  size_t front(MacAddress& to, uint8_t* data, size_t capacity, uint16_t* note = nullptr) const;

  /// Removes the first message. Nothing happens if the queue is empty.
  void pop();

  /// Removes all messages.
  void clear();

  /**
   * @brief Tells how many messages wait.
   * @return The count.
   */
  size_t count() const { return count_; }

 private:
  /**
   * @brief Copies bytes into the ring.
   * @param position  Where to start, counted from the first used byte.
   * @param source    The bytes.
   * @param size      Number of bytes.
   */
  void put(size_t position, const uint8_t* source, size_t size);

  /**
   * @brief Copies bytes out of the ring.
   * @param position  Where to start, counted from the first used byte.
   * @param[out] target  Gets the bytes.
   * @param size      Number of bytes.
   */
  void get(size_t position, uint8_t* target, size_t size) const;

  uint8_t* bytes_;   ///< The memory.
  size_t capacity_;  ///< Its size.
  size_t start_;     ///< Place of the first message.
  size_t used_;      ///< Number of used bytes.
  size_t count_;     ///< Number of messages.
};

}  // namespace internal
}  // namespace nowtree
