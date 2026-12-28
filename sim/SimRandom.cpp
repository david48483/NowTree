/**
 * @file
 * @brief Implements the repeatable random numbers.
 */
#include "SimRandom.h"

namespace nowtree {
namespace sim {

namespace {

/**
 * @brief Mixes the bits of a value (the SplitMix64 output step).
 * @param value  Any value.
 * @return The mixed value.
 */
uint64_t mix(uint64_t value) {
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
  return value ^ (value >> 31);
}

/** Step between two states. This is the constant that SplitMix64 defines. */
const uint64_t kStep = 0x9E3779B97F4A7C15ULL;

}  // namespace

// The stream number is mixed too. Without it, close stream numbers would give
// the same sequence with a small shift.
SimRandom::SimRandom(uint64_t seed, uint64_t stream)
    : state_(mix(seed + kStep) ^ mix(mix(stream + 1) + kStep)) {}

uint64_t SimRandom::next() {
  state_ += kStep;
  return mix(state_);
}

uint32_t SimRandom::below(uint32_t limit) {
  return static_cast<uint32_t>(((next() >> 32) * limit) >> 32);
}

double SimRandom::unit() {
  // 53 bits is the precision of a double.
  return static_cast<double>(next() >> 11) / 9007199254740992.0;
}

bool SimRandom::chance(double probability) {
  return unit() < probability;
}

}  // namespace sim
}  // namespace nowtree
