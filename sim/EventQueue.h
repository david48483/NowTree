/**
 * @file
 * @brief Simulated time and the ordered list of future events.
 *
 * This file knows nothing about radios or nodes. It only runs callbacks
 * in time order. Simulated time jumps from event to event, so an hour of
 * network time can run in a moment.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <queue>
#include <unordered_map>
#include <vector>

namespace nowtree {
namespace sim {

/** @brief Simulated time in microseconds. Every simulation starts at 0. */
using SimTime = uint64_t;

/** @brief Number of microseconds in one millisecond. */
const SimTime kMillisecond = 1000;

/** @brief Number of microseconds in one second. */
const SimTime kSecond = 1000 * kMillisecond;

/** @brief Names one scheduled event, so that it can be cancelled. */
using EventId = uint64_t;

/** @brief The id that no event ever has. */
const EventId kNoEvent = 0;

/**
 * @brief Runs callbacks in time order.
 *
 * Two events with the same time run in the order in which they were
 * scheduled. This rule makes every run repeatable.
 *
 * @code
 * EventQueue events;
 * events.after(5 * kSecond, [] { std::puts("five seconds passed"); });
 * events.runUntil(10 * kSecond);
 * @endcode
 */
class EventQueue {
 public:
  /** @brief The work that an event does. */
  using Callback = std::function<void()>;

  EventQueue();

  /** @brief Returns the current simulated time. @return Microseconds. */
  SimTime now() const { return now_; }

  /**
   * @brief Schedules an event at a fixed time.
   * @param time      When to run. A time in the past runs as soon as possible.
   * @param callback  The work to do.
   * @return The id of the event. Never kNoEvent.
   */
  EventId at(SimTime time, Callback callback);

  /**
   * @brief Schedules an event after a delay.
   * @param delay     Microseconds from now.
   * @param callback  The work to do.
   * @return The id of the event. Never kNoEvent.
   */
  EventId after(SimTime delay, Callback callback);

  /**
   * @brief Cancels an event.
   * @param id  The event. An event that already ran, or kNoEvent, is ignored.
   * @return true if the event was waiting and will not run.
   */
  bool cancel(EventId id);

  /**
   * @brief Runs the next event.
   * @return false if no event is waiting.
   */
  bool step();

  /**
   * @brief Runs every event up to a time, and then moves the clock there.
   * @param time  The end time. Events at exactly this time also run.
   */
  void runUntil(SimTime time);

  /** @brief Returns the number of waiting events. @return The count. */
  size_t pending() const { return callbacks_.size(); }

  /** @brief Returns the number of events that ran. @return The count. */
  uint64_t executed() const { return executed_; }

 private:
  /** @brief Place of one event in the time order. */
  struct Entry {
    SimTime time; /**< When the event runs. */
    EventId id;   /**< Grows with every event, so it also breaks ties. */
  };

  /** @brief Puts the earliest entry at the top of the heap. */
  struct Later {
    /**
     * @brief Compares two entries.
     * @param a  First entry.
     * @param b  Second entry.
     * @return true if a runs after b.
     */
    bool operator()(const Entry& a, const Entry& b) const {
      return a.time != b.time ? a.time > b.time : a.id > b.id;
    }
  };

  /** @brief Removes cancelled entries from the top of the heap. */
  void dropCancelled();

  SimTime now_;       /**< Current time. */
  EventId nextId_;    /**< Id for the next event. */
  uint64_t executed_; /**< Number of events that ran. */
  /** Time order. It can still hold events that were cancelled. */
  std::priority_queue<Entry, std::vector<Entry>, Later> order_;
  /** The waiting events. An id that is missing here was cancelled. */
  std::unordered_map<EventId, Callback> callbacks_;
};

}  // namespace sim
}  // namespace nowtree
