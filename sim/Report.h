/**
 * @file
 * @brief Writes the results of a simulation as text and as CSV.
 *
 * CSV files have one header line and use commas. Times are in milliseconds.
 */
#pragma once

#include <cstdint>
#include <ostream>

#include "World.h"

namespace nowtree {
namespace sim {

/**
 * @brief Writes the tree of one network, one line for each node.
 *
 * Nodes without power are in a list at the end. Nodes in a loop are too.
 *
 * @param world    The simulation.
 * @param network  Number of the network.
 * @param out      Gets the text.
 */
void writeTree(const World& world, uint32_t network, std::ostream& out);

/**
 * @brief Writes a short summary of one network since the last restart of the
 *        measurement.
 *
 * Message numbers are for all networks together.
 *
 * @param world    The simulation.
 * @param network  Number of the network.
 * @param out      Gets the text.
 */
void writeSummary(const World& world, uint32_t network, std::ostream& out);

/**
 * @brief Writes one CSV line for each node, with its radio counters.
 * @param world  The simulation.
 * @param out    Gets the CSV.
 */
void writeNodesCsv(const World& world, std::ostream& out);

/**
 * @brief Writes one CSV line for each change, from time 0.
 * @param world  The simulation.
 * @param out    Gets the CSV.
 */
void writeTimelineCsv(const World& world, std::ostream& out);

}  // namespace sim
}  // namespace nowtree
