/**
 * @file
 * @brief Implements the text and CSV output.
 */
#include "Report.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace nowtree {
namespace sim {

namespace {

/**
 * @brief Formats a number in the same way on every computer.
 * @param value   The number.
 * @param digits  Digits after the point.
 * @return The text.
 */
std::string fixed(double value, int digits) {
  char text[64];
  std::snprintf(text, sizeof(text), "%.*f", digits, value);
  return text;
}

/**
 * @brief Formats a time in milliseconds.
 * @param time  The time in microseconds.
 * @return The text, with 3 digits after the point.
 */
std::string milliseconds(SimTime time) {
  return fixed(static_cast<double>(time) / static_cast<double>(kMillisecond), 3);
}

/**
 * @brief Lists the nodes of a network that have power and a given parent.
 * @param world    The simulation.
 * @param network  Number of the network.
 * @param parent   The parent, or kNoNode for roots.
 * @return The nodes, lowest number first.
 */
std::vector<NodeIndex> childrenOf(const World& world, uint32_t network, NodeIndex parent) {
  std::vector<NodeIndex> children;
  for (NodeIndex node = 0; node < world.size(); ++node) {
    const NodeHost& host = world.host(node);
    if (host.network() == network && host.isOn() && world.metrics().parent(node) == parent) {
      children.push_back(node);
    }
  }
  return children;
}

/** @brief A node that still must be written, and its depth in the tree. */
struct TreeLine {
  NodeIndex node; /**< The node. */
  size_t depth;   /**< Number of hops from the root. */
};

}  // namespace

void writeTree(const World& world, uint32_t network, std::ostream& out) {
  std::vector<bool> written(world.size(), false);
  std::vector<TreeLine> waiting;
  const auto addLines = [&waiting](std::vector<NodeIndex> nodes, size_t depth) {
    // The last line in the list is written first, so turn the order around.
    std::reverse(nodes.begin(), nodes.end());
    for (NodeIndex node : nodes) {
      const TreeLine line = {node, depth};
      waiting.push_back(line);
    }
  };

  addLines(childrenOf(world, network, kNoNode), 0);
  while (!waiting.empty()) {
    const TreeLine line = waiting.back();
    waiting.pop_back();
    written[line.node] = true;
    out << std::string(2 * line.depth, ' ') << line.node << " (channel "
        << static_cast<int>(world.medium().channel(line.node)) << ")\n";
    addLines(childrenOf(world, network, line.node), line.depth + 1);
  }

  for (NodeIndex node = 0; node < world.size(); ++node) {
    const NodeHost& host = world.host(node);
    if (host.network() == network && !written[node]) {
      out << node << (host.isOn() ? " (no way to a root)\n" : " (no power)\n");
    }
  }
}

void writeSummary(const World& world, uint32_t network, std::ostream& out) {
  const Metrics& metrics = world.metrics();
  const DeliveryStats delivery = metrics.delivery();
  uint64_t parentChanges = 0;
  double largestUse = 0.0;
  NodeIndex busiest = kNoNode;
  for (NodeIndex node = 0; node < world.size(); ++node) {
    if (world.host(node).network() != network) {
      continue;
    }
    parentChanges += metrics.parentChanges(node);
    if (busiest == kNoNode || world.channelUse(node) > largestUse) {
      busiest = node;
      largestUse = world.channelUse(node);
    }
  }
  SimTime settled = 0;
  const bool isSettled = metrics.settleTime(network, settled);

  out << "measured: " << milliseconds(world.now() - metrics.startedAt()) << " ms\n"
      << "messages: " << delivery.arrived << " of " << delivery.created << " arrived ("
      << fixed(100.0 * delivery.ratio(), 1) << "%), " << delivery.duplicates << " copies\n"
      << "latency: median " << milliseconds(delivery.medianUs) << " ms, 95% "
      << milliseconds(delivery.p95Us) << " ms, max " << milliseconds(delivery.maxUs) << " ms\n"
      << "one tree: " << (isSettled ? "yes, after " + milliseconds(settled) + " ms" : "no") << "\n"
      << "parent changes: " << parentChanges << "\n";
  if (busiest != kNoNode) {
    out << "highest channel use: " << fixed(100.0 * largestUse, 1) << "% at node " << busiest
        << "\n";
  }
}

void writeNodesCsv(const World& world, std::ostream& out) {
  out << "node,network,on,x_m,y_m,channel,parent,parent_changes,wake_ups,frames_sent,retries,"
         "unicasts_done,unicasts_failed,frames_received,copies_dropped,lost_signal,"
         "lost_collision,lost_sending,lost_tuning,lost_too_large,busy_percent,"
         "channel_use_percent\n";
  for (NodeIndex node = 0; node < world.size(); ++node) {
    const NodeHost& host = world.host(node);
    const Position& position = world.medium().position(node);
    const RadioCounters counters = world.medium().counters(node);
    const NodeIndex parent = world.metrics().parent(node);
    out << node << ',' << host.network() << ',' << (host.isOn() ? 1 : 0) << ','
        << fixed(position.x, 1) << ',' << fixed(position.y, 1) << ','
        << static_cast<int>(world.medium().channel(node)) << ','
        << (parent == kNoNode ? std::string() : std::to_string(parent)) << ','
        << world.metrics().parentChanges(node) << ',' << host.wakeUps() << ','
        << counters.framesSent << ',' << counters.retries << ',' << counters.unicastsDone << ','
        << counters.unicastsFailed << ',' << counters.framesReceived << ','
        << counters.copiesDropped << ',' << counters.lostToSignal << ',' << counters.lostToCollision
        << ',' << counters.lostWhileSending << ',' << counters.lostWhileTuning << ','
        << counters.lostTooLarge << ',' << fixed(100.0 * world.busyShare(node), 3) << ','
        << fixed(100.0 * world.channelUse(node), 3) << '\n';
  }
}

void writeTimelineCsv(const World& world, std::ostream& out) {
  out << "time_ms,event,network,node,detail\n";
  for (const TimelineEntry& entry : world.metrics().timeline()) {
    out << milliseconds(entry.time) << ',' << toString(entry.type) << ',' << entry.network << ','
        << (entry.node == kNoNode ? std::string() : std::to_string(entry.node)) << ','
        << entry.detail << '\n';
  }
}

}  // namespace sim
}  // namespace nowtree
