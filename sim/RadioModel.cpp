/**
 * @file
 * @brief Implements the radio formulas.
 */
#include "RadioModel.h"

#include <algorithm>
#include <cmath>

namespace nowtree {
namespace sim {

RadioConfig::RadioConfig()
    : rangeMeters(100.0),
      reliableRangeMeters(60.0),
      pathLossExponent(3.0),
      rssiAtRangeDbm(-95.0),
      extraLoss(0.0),
      captureDb(10.0),
      unicastRetries(7),
      dropRetryCopies(true) {}

SimTime frameAirTime(size_t sizeBytes) {
  // At 1 Mbps, one bit takes one microsecond.
  return kPreambleUs + 8 * static_cast<SimTime>(kFrameOverheadBytes + sizeBytes);
}

SimTime broadcastCost(size_t sizeBytes) {
  return kWaitBeforeSendUs + kSlotUs * kFirstWindowSlots / 2 + frameAirTime(sizeBytes);
}

SimTime unicastCost(size_t sizeBytes) {
  return broadcastCost(sizeBytes) + kGapBeforeAckUs + kAckAirUs;
}

double distanceMeters(const Position& a, const Position& b) {
  const double dx = a.x - b.x;
  const double dy = a.y - b.y;
  return std::sqrt(dx * dx + dy * dy);
}

double rssiAt(const RadioConfig& config, double meters) {
  const double strongestDbm = -20.0;
  // Below 10 cm the formula grows without limit.
  const double safeMeters = std::max(meters, 0.1);
  const double rssi = config.rssiAtRangeDbm +
                      10.0 * config.pathLossExponent * std::log10(config.rangeMeters / safeMeters);
  return std::min(rssi, strongestDbm);
}

double distanceLoss(const RadioConfig& config, double meters) {
  if (meters >= config.rangeMeters) {
    return 1.0;
  }
  if (meters <= config.reliableRangeMeters) {
    return 0.0;
  }
  const double part =
      (meters - config.reliableRangeMeters) / (config.rangeMeters - config.reliableRangeMeters);
  return part * part * (3.0 - 2.0 * part);
}

}  // namespace sim
}  // namespace nowtree
