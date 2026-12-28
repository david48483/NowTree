/**
 * @file
 * @brief Air time, signal strength and message loss.
 *
 * These are plain formulas without state. Medium.h uses them to decide who
 * hears what. The formulas are theory. They were not measured on real boards.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "EventQueue.h"

namespace nowtree {
namespace sim {

/** @brief Wait before each try, before the random slots start (DIFS). */
const SimTime kWaitBeforeSendUs = 50;

/** @brief Length of one random wait slot. */
const SimTime kSlotUs = 20;

/**
 * @brief Largest number of random slots on the first try.
 *
 * A value from 0 to 31 is 15.5 slots on average, and that is 310 us.
 */
const uint32_t kFirstWindowSlots = 31;

/** @brief Largest number of random slots after many failed tries. */
const uint32_t kLargestWindowSlots = 1023;

/** @brief Start of every frame, before the first byte. */
const SimTime kPreambleUs = 192;

/** @brief Bytes that ESP-NOW adds around each message. */
const size_t kFrameOverheadBytes = 43;

/** @brief Gap between a unicast frame and its acknowledgement (SIFS). */
const SimTime kGapBeforeAckUs = 10;

/** @brief Air time of an acknowledgement: 192 us of preamble and 14 bytes. */
const SimTime kAckAirUs = 304;

/**
 * @brief Time that a radio needs to notice another sender.
 *
 * Two nodes that start inside this time cannot avoid each other. It is less
 * than one slot, so only nodes that chose the same slot collide.
 */
const SimTime kSenseDelayUs = 15;

/** @brief Position of a node on a flat map, in meters. */
struct Position {
  double x; /**< Meters to the right. */
  double y; /**< Meters up. */
};

/** @brief Settings of the simulated radio. All nodes share them. */
struct RadioConfig {
  /** @brief Sets the default values. */
  RadioConfig();

  /** Distance where nothing arrives any more, in meters. Default 100. */
  double rangeMeters;

  /** Up to this distance, distance alone loses nothing. Default 60 meters. */
  double reliableRangeMeters;

  /** How fast the signal fades. 2 is open air, 4 is many walls. Default 3. */
  double pathLossExponent;

  /** Signal strength at rangeMeters. Default -95 dBm. */
  double rssiAtRangeDbm;

  /**
   * Chance from 0 to 1 to lose any frame, at any distance. Default 0.
   * It is added to the loss from distance. Acknowledgements are frames too.
   */
  double extraLoss;

  /**
   * A frame survives a collision if it is this much stronger. Default 10 dB.
   * A very large value means that both frames are always lost.
   */
  double captureDb;

  /**
   * Number of new tries after a unicast that was not acknowledged. Default 7.
   * This is the common Wi-Fi value. The real ESP-NOW value was not measured.
   */
  uint32_t unicastRetries;

  /**
   * Whether the receiver hides copies that come from a retry. Default true.
   * Set it to false to test code that must handle copies.
   */
  bool dropRetryCopies;
};

/**
 * @brief Returns the time that a frame occupies the air.
 * @param sizeBytes  Size of the message, without the ESP-NOW overhead.
 * @return Microseconds, without the wait before sending.
 */
SimTime frameAirTime(size_t sizeBytes);

/**
 * @brief Returns the average full cost of one broadcast.
 * @param sizeBytes  Size of the message, without the ESP-NOW overhead.
 * @return Microseconds, with the average wait before sending.
 */
SimTime broadcastCost(size_t sizeBytes);

/**
 * @brief Returns the average full cost of one unicast that succeeds at once.
 * @param sizeBytes  Size of the message, without the ESP-NOW overhead.
 * @return Microseconds, with the wait and the acknowledgement.
 */
SimTime unicastCost(size_t sizeBytes);

/**
 * @brief Returns the distance between two positions.
 * @param a  First position.
 * @param b  Second position.
 * @return Meters.
 */
double distanceMeters(const Position& a, const Position& b);

/**
 * @brief Returns the signal strength at a distance.
 * @param config  Radio settings.
 * @param meters  Distance between sender and receiver.
 * @return dBm. Never above -20, because real receivers do not report more.
 */
double rssiAt(const RadioConfig& config, double meters);

/**
 * @brief Returns the chance that distance alone loses a frame.
 *
 * The chance is 0 up to reliableRangeMeters. Then it grows smoothly, and it
 * is 1 from rangeMeters on.
 *
 * @param config  Radio settings.
 * @param meters  Distance between sender and receiver.
 * @return A value from 0 to 1.
 */
double distanceLoss(const RadioConfig& config, double meters);

}  // namespace sim
}  // namespace nowtree
