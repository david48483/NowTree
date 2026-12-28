/**
 * @file
 * @brief Repeatable random numbers for the simulator.
 *
 * The standard library does not promise the same results on every compiler.
 * This generator does. It is not safe for real keys.
 */
#pragma once

#include <cstdint>

namespace nowtree {
namespace sim {

/**
 * @brief A small random number generator (SplitMix64).
 *
 * Each part of the simulation uses its own stream. A change in one part then
 * does not change the random numbers of the other parts.
 */
class SimRandom {
 public:
  /**
   * @brief Creates one stream of numbers.
   * @param seed    Seed of the whole simulation.
   * @param stream  Number of the stream. Each stream gives other numbers.
   */
  explicit SimRandom(uint64_t seed, uint64_t stream = 0);

  /** @brief Returns the next 64 random bits. @return Any value. */
  uint64_t next();

  /**
   * @brief Returns a whole number below a limit.
   * @param limit  The limit. 0 gives 0.
   * @return A value from 0 to limit - 1.
   */
  uint32_t below(uint32_t limit);

  /** @brief Returns a fraction. @return A value from 0 up to, not including, 1. */
  double unit();

  /**
   * @brief Decides if something happens.
   * @param probability  0 is never, 1 is always.
   * @return true if it happens.
   */
  bool chance(double probability);

 private:
  uint64_t state_; /**< Current position in the stream. */
};

}  // namespace sim
}  // namespace nowtree
