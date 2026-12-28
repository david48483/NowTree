/**
 * @file
 * @brief Measures how well the network works.
 *
 * The programs report what they do, and this file counts. It does not look
 * into messages, and it does not decide if a result is good enough.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "EventQueue.h"
#include "Medium.h"

namespace nowtree {
namespace sim {

/** @brief Kind of a line in the timeline. */
enum class TimelineType {
  PowerOn,       /**< A node got power. */
  PowerOff,      /**< A node lost power. */
  Moved,         /**< A node moved to another place. */
  Parent,        /**< A node chose another parent, or lost it. */
  Channel,       /**< A node moved to another channel. */
  PowerSource,   /**< A node changed between mains power and battery. */
  RouterOn,      /**< The router turned on. */
  RouterOff,     /**< The router turned off. */
  RouterChannel, /**< The router moved to another channel. */
};

/**
 * @brief Gives the name of a timeline type, as it appears in the CSV file.
 * @param type  The type.
 * @return A short text. It stays valid forever.
 */
const char* toString(TimelineType type);

/** @brief One line of the timeline. */
struct TimelineEntry {
  SimTime time;       /**< When it happened. */
  TimelineType type;  /**< What happened. */
  uint32_t network;   /**< Number of the network. */
  NodeIndex node;     /**< The node, or kNoNode for the router. */
  std::string detail; /**< The new value. Never contains a comma. */
};

/** @brief How many messages arrived, and how fast. */
struct DeliveryStats {
  uint64_t created = 0;    /**< Messages that were created. */
  uint64_t arrived = 0;    /**< Messages that arrived, without copies. */
  uint64_t duplicates = 0; /**< Extra arrivals of the same message. */
  SimTime medianUs = 0;    /**< Half of the messages were at least this fast. */
  SimTime p95Us = 0;       /**< 95% of the messages were at least this fast. */
  SimTime maxUs = 0;       /**< The slowest message. */

  /** @brief Gives the part that arrived. @return 0 to 1. 1 if none was created. */
  double ratio() const {
    return created == 0 ? 1.0 : static_cast<double>(arrived) / static_cast<double>(created);
  }
};

/** @brief Collects the measurements of one simulation. */
class Metrics {
 public:
  /**
   * @brief Creates empty measurements.
   * @param events  Gives the time. It must live longer than this object.
   */
  explicit Metrics(const EventQueue& events);

  /**
   * @brief Adds a node that has no power yet.
   * @param network  Number of its network.
   */
  void addNode(uint32_t network);

  /**
   * @brief Starts a new measurement from now.
   *
   * The tree and the timeline stay. Messages that were created earlier do not
   * count in delivery() any more.
   */
  void restart();

  /** @brief Gives the start of this measurement. @return The time. */
  SimTime startedAt() const { return startedAt_; }

  /**
   * @brief Saves that a node got or lost power.
   * @param node  The node.
   * @param on    true if it got power. It then has no parent.
   */
  void nodePower(NodeIndex node, bool on);

  /**
   * @brief Saves the parent of a node.
   * @param node    The node.
   * @param parent  The parent, or kNoNode if it has none.
   */
  void parentChanged(NodeIndex node, NodeIndex parent);

  /**
   * @brief Saves that a node created a message.
   * @param origin  The node.
   * @param id      Any number that this node does not use again.
   */
  void messageCreated(NodeIndex origin, uint64_t id);

  /**
   * @brief Saves that a message reached its goal.
   * @param origin  The node that created it.
   * @param id      The number from messageCreated(). An unknown one is ignored.
   */
  void messageArrived(NodeIndex origin, uint64_t id);

  /**
   * @brief Adds a line to the timeline.
   * @param type     What happened.
   * @param network  Number of the network.
   * @param node     The node, or kNoNode.
   * @param detail   The new value, without a comma.
   */
  void addToTimeline(TimelineType type, uint32_t network, NodeIndex node,
                     const std::string& detail);

  /** @brief Gives the timeline from time 0. @return All lines, oldest first. */
  const std::vector<TimelineEntry>& timeline() const { return timeline_; }

  /** @brief Gives the results for messages. @return Totals since restart(). */
  DeliveryStats delivery() const;

  /**
   * @brief Gives the part of the nodes with a fresh message.
   *
   * A node is fresh if a message that it created in the last maxAge reached
   * its goal. One node without a parent does not count, because it is the
   * root. Every other node with power counts, also if it is cut off.
   *
   * @param network  Number of the network.
   * @param maxAge   Largest age in microseconds.
   * @return A value from 0 to 1. 0 if there is no node to count.
   */
  double freshShare(uint32_t network, SimTime maxAge) const;

  /**
   * @brief Gives the parent of a node.
   * @param node  The node.
   * @return The parent, or kNoNode.
   */
  NodeIndex parent(NodeIndex node) const { return nodes_[node].parent; }

  /**
   * @brief Counts the parent changes of a node.
   *
   * The first parent after power on counts too.
   *
   * @param node  The node.
   * @return The count since restart().
   */
  uint64_t parentChanges(NodeIndex node) const { return nodes_[node].parentChanges; }

  /**
   * @brief Tells if all nodes with power are in one tree.
   * @param network  Number of the network.
   * @return true if one node has no parent, and every other node leads to it.
   *         false if no node has power.
   */
  bool isOneTree(uint32_t network) const;

  /**
   * @brief Gives the time until the tree was complete and stopped changing.
   *
   * Ask at the end of a run. A later change makes the answer larger.
   *
   * @param network      Number of the network.
   * @param[out] timeUs  Gets the time since restart(), in microseconds. It is
   *                     0 if nothing changed since then.
   * @return false if the nodes are not one tree now.
   */
  bool settleTime(uint32_t network, SimTime& timeUs) const;

 private:
  /** @brief What is known about one node. */
  struct Node {
    uint32_t network = 0;       /**< Number of its network. */
    bool on = false;            /**< true if it has power. */
    NodeIndex parent = kNoNode; /**< Its parent, or kNoNode. */
    uint64_t parentChanges = 0; /**< Changes since restart(). */
    bool hasArrival = false;    /**< true after the first arrival. */
    SimTime newestArrival = 0;  /**< When the newest arrived message was created. */
  };

  /** @brief What is known about one message. */
  struct Message {
    SimTime createdAt;    /**< When it was created. */
    uint32_t measurement; /**< Number of the measurement that created it. */
    bool arrived;         /**< true after the first arrival. */
  };

  const EventQueue& events_;               /**< Gives the time. */
  SimTime startedAt_;                      /**< Start of the measurement. */
  uint32_t measurement_;                   /**< Number of the measurement. */
  std::vector<Node> nodes_;                /**< All nodes. */
  std::map<uint32_t, SimTime> lastChange_; /**< Last tree change by network. */
  std::vector<TimelineEntry> timeline_;    /**< All lines. */
  uint64_t created_;                       /**< Messages since restart(). */
  uint64_t duplicates_;                    /**< Extra arrivals since restart(). */
  std::vector<SimTime> latencies_;         /**< One value for each arrival. */
  /** Every message, by origin and id. */
  std::map<std::pair<NodeIndex, uint64_t>, Message> messages_;
};

}  // namespace sim
}  // namespace nowtree
