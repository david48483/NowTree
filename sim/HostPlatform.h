/**
 * @file
 * @brief The platform of the library in tests on a computer.
 *
 * A Node or Root runs here with real threads. It uses the parts that the test
 * puts in PlatformConfig. The only ready part is a router that a test can switch
 * on and off.
 */
#pragma once

#include <cstdint>

namespace nowtree {
namespace sim {

/**
 * @brief Makes all waiting shorter, so that tests take less time.
 * @param factor  1 for real time. Set it before anything runs.
 */
void setHostSpeed(uint32_t factor);

/**
 * @brief Gives the time that fits to the speed.
 * @return Milliseconds since the program started.
 */
uint64_t hostNowMs();

/**
 * @brief Sets the channel of the router. A connected root notices the change.
 * @param channel  1 to 13, or 0 for a router without power.
 */
void setHostRouter(uint8_t channel);

/**
 * @brief Counts the objects that begin() made and end() did not delete.
 * @return The number.
 */
int hostPlatformCount();

}  // namespace sim
}  // namespace nowtree
