/**
 * @file Diagnostics.h
 * @brief Remembers what happened in the network, and why.
 *
 * It does not decide what is worth a report. The other parts do that.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "CoreTypes.h"

namespace nowtree {
namespace internal {

/**
 * @brief Saves the last events and passes each one to the program.
 *
 * The memory has a fixed size. The newest event replaces the oldest one.
 */
class Diagnostics {
 public:
  /**
   * @brief Creates an empty history.
   * @param clock   Gives the time of each event.
   * @param events  Gets each event.
   */
  Diagnostics(const IClock& clock, ICoreEvents& events);

  /**
   * @brief Saves an event that is about another board, or about no board.
   * @param type    What happened.
   * @param reason  Why it happened.
   * @param node    The other board, or zero.
   */
  void report(DiagnosticType type, DiagnosticReason reason, const MacAddress& node = MacAddress());

  /**
   * @brief Saves a channel change.
   * @param oldChannel  Channel before.
   * @param newChannel  Channel now.
   * @param reason      Why it changed.
   * @param node        The root that this board follows, or zero.
   */
  void reportChannel(uint8_t oldChannel, uint8_t newChannel, DiagnosticReason reason,
                     const MacAddress& node);

  /**
   * @brief Saves a new power source of this board.
   * @param source  The new power source.
   */
  void reportPower(PowerSource source);

  /**
   * @brief Saves that a message of another board was not accepted.
   *
   * Somebody could send thousands of wrong messages to push useful events out
   * of the history. So the same board and reason count once in ten minutes, and
   * all boards together at most once in ten seconds.
   *
   * @param node    The board that sent the message.
   * @param reason  What was wrong.
   */
  void reportRejected(const MacAddress& node, DiagnosticReason reason);

  /**
   * @brief Copies the last events, the oldest first.
   * @param[out] events  Gets the events. Can be null if capacity is 0.
   * @param capacity     Number of events that fit.
   * @return Number of events that were copied.
   */
  size_t history(DiagnosticEvent* events, size_t capacity) const;

 private:
  /// Number of rejected boards to remember.
  static constexpr size_t kRejectedMemory = 8;

  /**
   * @brief One report about a rejected board.
   */
  struct Rejected {
    MacAddress node;          ///< The board.
    DiagnosticReason reason;  ///< What was wrong.
    uint64_t reportedAtMs;    ///< When it was reported.
    bool used;                ///< False for an empty place.
  };

  /**
   * @brief Saves an event and passes it on.
   * @param event  The event. Its time is set here.
   */
  void add(DiagnosticEvent event);

  const IClock& clock_;                    ///< Gives the time.
  ICoreEvents& events_;                    ///< Gets each event.
  DiagnosticEvent history_[kHistorySize];  ///< The events, as a ring.
  size_t next_;                            ///< Place of the next event.
  size_t count_;                           ///< Number of saved events.
  Rejected rejected_[kRejectedMemory];     ///< The last reports about rejected boards.
  size_t nextRejected_;                    ///< Place of the next one.
  uint64_t nextRejectedMs_;                ///< No report before this time.
};

}  // namespace internal
}  // namespace nowtree
