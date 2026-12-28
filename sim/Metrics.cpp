/**
 * @file
 * @brief Implements the measurements.
 */
#include "Metrics.h"

#include <algorithm>
#include <cmath>

namespace nowtree {
namespace sim {

namespace {

/**
 * @brief Finds the value that a part of the list does not pass.
 * @param sorted  Values from small to large. Not empty.
 * @param part    The part, from 0 to 1.
 * @return One of the values.
 */
SimTime percentile(const std::vector<SimTime>& sorted, double part) {
  const double rank = std::ceil(part * static_cast<double>(sorted.size()));
  return sorted[rank < 1.0 ? 0 : static_cast<size_t>(rank) - 1];
}

}  // namespace

const char* toString(TimelineType type) {
  switch (type) {
    case TimelineType::PowerOn:
      return "power_on";
    case TimelineType::PowerOff:
      return "power_off";
    case TimelineType::Moved:
      return "moved";
    case TimelineType::Parent:
      return "parent";
    case TimelineType::Channel:
      return "channel";
    case TimelineType::PowerSource:
      return "power_source";
    case TimelineType::RouterOn:
      return "router_on";
    case TimelineType::RouterOff:
      return "router_off";
    case TimelineType::RouterChannel:
      return "router_channel";
  }
  return "unknown";
}

Metrics::Metrics(const EventQueue& events)
    : events_(events), startedAt_(0), measurement_(0), created_(0), duplicates_(0) {}

void Metrics::addNode(uint32_t network) {
  Node node;
  node.network = network;
  nodes_.push_back(node);
}

void Metrics::restart() {
  startedAt_ = events_.now();
  ++measurement_;
  created_ = 0;
  duplicates_ = 0;
  latencies_.clear();
  for (Node& node : nodes_) {
    node.parentChanges = 0;
  }
}

void Metrics::nodePower(NodeIndex index, bool on) {
  Node& node = nodes_[index];
  node.on = on;
  node.parent = kNoNode;
  // A node that lost power also lost its place in the tree. Its old messages
  // must not make it look fresh when it comes back.
  node.hasArrival = false;
  lastChange_[node.network] = events_.now();
  addToTimeline(on ? TimelineType::PowerOn : TimelineType::PowerOff, node.network, index, "");
}

void Metrics::parentChanged(NodeIndex index, NodeIndex parent) {
  Node& node = nodes_[index];
  if (node.parent == parent) {
    return;
  }
  node.parent = parent;
  ++node.parentChanges;
  lastChange_[node.network] = events_.now();
  addToTimeline(TimelineType::Parent, node.network, index,
                parent == kNoNode ? "none" : std::to_string(parent));
}

void Metrics::messageCreated(NodeIndex origin, uint64_t id) {
  const Message message = {events_.now(), measurement_, false};
  messages_[std::make_pair(origin, id)] = message;
  ++created_;
}

void Metrics::messageArrived(NodeIndex origin, uint64_t id) {
  const auto found = messages_.find(std::make_pair(origin, id));
  if (found == messages_.end()) {
    return;
  }
  Message& message = found->second;
  const bool counts = message.measurement == measurement_;
  if (message.arrived) {
    duplicates_ += counts ? 1 : 0;
    return;
  }
  message.arrived = true;
  if (counts) {
    latencies_.push_back(events_.now() - message.createdAt);
  }
  Node& node = nodes_[origin];
  if (node.on) {
    // Messages can arrive in another order than they were created.
    node.newestArrival =
        node.hasArrival ? std::max(node.newestArrival, message.createdAt) : message.createdAt;
    node.hasArrival = true;
  }
}

void Metrics::addToTimeline(TimelineType type, uint32_t network, NodeIndex node,
                            const std::string& detail) {
  const TimelineEntry entry = {events_.now(), type, network, node, detail};
  timeline_.push_back(entry);
}

DeliveryStats Metrics::delivery() const {
  DeliveryStats stats;
  stats.created = created_;
  stats.arrived = latencies_.size();
  stats.duplicates = duplicates_;
  if (!latencies_.empty()) {
    std::vector<SimTime> sorted = latencies_;
    std::sort(sorted.begin(), sorted.end());
    stats.medianUs = percentile(sorted, 0.5);
    stats.p95Us = percentile(sorted, 0.95);
    stats.maxUs = sorted.back();
  }
  return stats;
}

double Metrics::freshShare(uint32_t network, SimTime maxAge) const {
  size_t total = 0;
  size_t fresh = 0;
  bool hasRoot = false;
  for (const Node& node : nodes_) {
    if (!node.on || node.network != network) {
      continue;
    }
    ++total;
    const bool isFresh = node.hasArrival && events_.now() - node.newestArrival <= maxAge;
    if (node.parent == kNoNode && !isFresh && !hasRoot) {
      hasRoot = true;
      --total;
      continue;
    }
    fresh += isFresh ? 1 : 0;
  }
  return total == 0 ? 0.0 : static_cast<double>(fresh) / static_cast<double>(total);
}

bool Metrics::isOneTree(uint32_t network) const {
  size_t roots = 0;
  for (const Node& node : nodes_) {
    if (!node.on || node.network != network) {
      continue;
    }
    if (node.parent == kNoNode) {
      ++roots;
      continue;
    }
    // Follow the parents up. More steps than nodes means a loop.
    const Node* current = &node;
    size_t steps = 0;
    while (current->parent != kNoNode) {
      if (current->parent >= nodes_.size() || ++steps > nodes_.size()) {
        return false;
      }
      current = &nodes_[current->parent];
      if (!current->on || current->network != network) {
        return false;
      }
    }
  }
  return roots == 1;
}

bool Metrics::settleTime(uint32_t network, SimTime& timeUs) const {
  if (!isOneTree(network)) {
    return false;
  }
  const SimTime last = lastChange_.find(network)->second;
  timeUs = last > startedAt_ ? last - startedAt_ : 0;
  return true;
}

}  // namespace sim
}  // namespace nowtree
