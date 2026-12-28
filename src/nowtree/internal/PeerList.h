/**
 * @file PeerList.h
 * @brief Remembers which boards are registered in the radio.
 *
 * ESP-NOW only sends to a registered board, and it has few places. This list
 * decides who leaves when a new board needs a place. It does not call ESP-NOW.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "../MacAddress.h"

namespace nowtree {
namespace internal {

/**
 * @brief The last boards that got a message, in the order of use.
 */
class PeerList {
 public:
  /// Places in the list. ESP-NOW has 20. One is for broadcasts, and the others
  /// stay free for the program of the user.
  static constexpr size_t kPlaces = 16;

  /// Creates an empty list.
  PeerList() : peers_(), count_(0) {}

  /**
   * @brief What the caller must do before it sends.
   */
  struct Change {
    bool add;            ///< Register the new board.
    bool remove;         ///< First remove the board below.
    MacAddress removed;  ///< The board that leaves the list.
  };

  /**
   * @brief Moves a board to the front of the list, and adds it if needed.
   * @param peer  The board that gets a message now.
   * @return What to change in the radio.
   */
  Change use(const MacAddress& peer);

  /**
   * @brief Deletes a board from the list, for example when the radio refused it.
   * @param peer  The board. Nothing happens if it is not in the list.
   */
  void forget(const MacAddress& peer);

  /// Deletes all boards.
  void clear() { count_ = 0; }

 private:
  MacAddress peers_[kPlaces];  ///< The boards. The last used one is first.
  size_t count_;               ///< Number of used places.
};

}  // namespace internal
}  // namespace nowtree
