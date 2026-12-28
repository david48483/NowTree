/**
 * @file Inbox.h
 * @brief Two queues for what waits for the program of the user.
 *
 * Inbox holds statuses or commands. NoticeQueue holds small events. Neither of
 * them locks anything, so the caller must do it.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "../Error.h"
#include "../Interfaces.h"
#include "../Types.h"

namespace nowtree {
namespace internal {

/**
 * @brief A queue of statuses or commands with a fixed size.
 */
class Inbox {
 public:
  /// Creates an empty queue without memory. Call begin() first.
  Inbox() : entries_(nullptr), bytes_(nullptr), places_(0), itemBytes_(0), count_(0) {}
  ~Inbox() { end(); }
  Inbox(const Inbox&) = delete;             ///< Not allowed: it owns memory.
  Inbox& operator=(const Inbox&) = delete;  ///< Not allowed: it owns memory.
  Inbox(Inbox&&) = delete;                  ///< Not allowed: it owns memory.
  Inbox& operator=(Inbox&&) = delete;       ///< Not allowed: it owns memory.

  /**
   * @brief Takes the memory.
   * @param places     Number of items that fit, 1 or more.
   * @param itemBytes  Size of the largest item.
   * @return Error::Ok        The queue is ready and empty.
   * @return Error::NoMemory  There is not enough free memory.
   */
  Error begin(size_t places, size_t itemBytes);

  /// Frees the memory. It is safe to call this more than once.
  void end();

  /**
   * @brief Adds a status.
   *
   * In a full queue it takes the place of the oldest status of the same node,
   * because that one has no value any more. If there is none, the oldest status
   * of all is deleted.
   *
   * @param from  The node.
   * @param data  The bytes. They are copied.
   * @param size  Number of bytes, up to itemBytes.
   * @return false if a status of another node was lost.
   */
  bool addStatus(const MacAddress& from, const uint8_t* data, size_t size);

  /**
   * @brief Adds a command. It never replaces an older one.
   * @param groups  Groups of the command, or kNoGroups.
   * @param data    The bytes. They are copied.
   * @param size    Number of bytes.
   * @return false if there is no room.
   */
  bool addCommand(GroupMask groups, const uint8_t* data, size_t size);

  /**
   * @brief Takes the oldest status.
   * @param[out] event  Gets the status. Changed only if the result is true.
   * @return false if the queue is empty.
   */
  bool take(StatusEvent& event);

  /**
   * @brief Takes the oldest command.
   * @param[out] command  Gets the command. Changed only if the result is true.
   * @return false if the queue is empty.
   */
  bool take(Command& command);

  /**
   * @brief Gives the number of items.
   * @return The number.
   */
  size_t count() const { return count_; }

 private:
  /**
   * @brief Everything about an item except its bytes.
   */
  struct Entry {
    MacAddress from;   ///< The node of a status.
    GroupMask groups;  ///< The groups of a command.
    uint16_t size;     ///< Number of bytes.
    uint16_t place;    ///< Where the bytes are.
  };

  /**
   * @brief Writes an item behind the last one. There must be room.
   * @param entry  The item. Its place is not used.
   * @param data   Its bytes.
   */
  void append(const Entry& entry, const uint8_t* data);

  /**
   * @brief Deletes an item. The place of its bytes becomes free.
   * @param index  Its number in the order of the queue.
   */
  void removeAt(size_t index);

  Entry* entries_;    ///< The items, the oldest first. Then the free places.
  uint8_t* bytes_;    ///< The bytes of all places.
  size_t places_;     ///< Number of places.
  size_t itemBytes_;  ///< Size of one place.
  size_t count_;      ///< Number of items.
};

/**
 * @brief One small event for the user.
 */
struct Notice {
  /**
   * @brief Which event it is.
   */
  enum class Kind : uint8_t {
    NodeState,   ///< A node came or went. Uses id and online.
    NodePower,   ///< A node has another power source. Uses id and source.
    Diagnostic,  ///< Uses diagnostic.
    Log,         ///< Uses level and text.
  };
  Kind kind = Kind::Log;                    ///< Which event it is.
  bool online = false;                      ///< See NodeEvent::online.
  PowerSource source = PowerSource::Mains;  ///< See NodePowerEvent::source.
  LogLevel level = LogLevel::Info;          ///< How important the text is.
  MacAddress id = {};                       ///< The node.
  const char* text = nullptr;               ///< A text that stays valid forever.
  DiagnosticEvent diagnostic;               ///< The change in the network.
};

/**
 * @brief A queue of small events with a fixed size.
 */
class NoticeQueue {
 public:
  /// Creates an empty queue without memory. Call begin() first.
  NoticeQueue() : notices_(nullptr), places_(0), first_(0), count_(0) {}
  ~NoticeQueue() { end(); }
  NoticeQueue(const NoticeQueue&) = delete;             ///< Not allowed: it owns memory.
  NoticeQueue& operator=(const NoticeQueue&) = delete;  ///< Not allowed: it owns memory.
  NoticeQueue(NoticeQueue&&) = delete;                  ///< Not allowed: it owns memory.
  NoticeQueue& operator=(NoticeQueue&&) = delete;       ///< Not allowed: it owns memory.

  /**
   * @brief Takes the memory.
   * @param places  Number of events that fit, 1 or more.
   * @return Error::Ok or Error::NoMemory.
   */
  Error begin(size_t places);

  /// Frees the memory. It is safe to call this more than once.
  void end();

  /**
   * @brief Adds an event.
   *
   * News about the state or the power of a node replaces older news of the same
   * kind about this node. So a slow program still learns the last state of each
   * node.
   *
   * @param notice  The event.
   * @return false if there is no room.
   */
  bool add(const Notice& notice);

  /**
   * @brief Takes the oldest event.
   * @param[out] notice  Gets the event. Changed only if the result is true.
   * @return false if the queue is empty.
   */
  bool take(Notice& notice);

 private:
  Notice* notices_;  ///< The memory, used as a ring.
  size_t places_;    ///< Number of places.
  size_t first_;     ///< Place of the oldest event.
  size_t count_;     ///< Number of events.
};

}  // namespace internal
}  // namespace nowtree
