/**
 * @file
 * @brief The shared air: who hears whom, collisions, and message delivery.
 *
 * This file works with whole frames of bytes. It does not know what is inside
 * a message, and it does not know what a tree is. docs/SIMULATOR.md explains
 * the model and its limits.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "EventQueue.h"
#include "RadioModel.h"
#include "SimRandom.h"

namespace nowtree {
namespace sim {

/** @brief Number of a node in the simulation. The first node is 0. */
using NodeIndex = uint32_t;

/** @brief As a receiver, it means every node in range. */
const NodeIndex kEveryone = 0xFFFFFFFFU;

/** @brief Means that there is no such node. A unicast to it always fails. */
const NodeIndex kNoNode = 0xFFFFFFFEU;

/** @brief A message that arrived. The data is valid only during the callback. */
struct ReceivedFrame {
  NodeIndex from = kNoNode;      /**< The node that sent it. */
  bool isBroadcast = false;      /**< true if it was sent to every node. */
  const uint8_t* data = nullptr; /**< The message. */
  size_t sizeBytes = 0;          /**< Size of the message. */
  int rssi = 0;                  /**< Signal strength in dBm. */
};

/** @brief Receives the radio events of one node. */
class IMediumClient {
 public:
  virtual ~IMediumClient() = default;

  /**
   * @brief Called when a message arrives.
   * @param frame  The message. Copy the data if you need it later.
   */
  virtual void onReceive(const ReceivedFrame& frame) = 0;

  /**
   * @brief Called once for every send() that returned true.
   *
   * It is not called if the node loses power first.
   *
   * @param delivered  For a unicast, true if it was acknowledged. For a
   *                   broadcast, always true, because nobody answers.
   */
  virtual void onSendDone(bool delivered) = 0;
};

/**
 * @brief What the radio of one node did since the last reset.
 *
 * The lost counters count only frames that were meant for this node: its
 * unicasts, broadcasts in range, and acknowledgements that it waited for.
 */
struct RadioCounters {
  /** @brief Sets every counter to 0. */
  RadioCounters();

  uint64_t framesSent;       /**< Frames sent, with retries, without acks. */
  uint64_t retries;          /**< Extra tries of unicasts. */
  uint64_t unicastsDone;     /**< Unicasts that were acknowledged. */
  uint64_t unicastsFailed;   /**< Unicasts that failed after every try. */
  uint64_t framesReceived;   /**< Messages given to the program of the node. */
  uint64_t copiesDropped;    /**< Copies from a retry that were hidden. */
  uint64_t lostToSignal;     /**< Lost by distance or by extraLoss. */
  uint64_t lostToCollision;  /**< Lost because two senders overlapped. */
  uint64_t lostWhileSending; /**< Lost because this node was sending. */
  uint64_t lostWhileTuning;  /**< Lost because the node arrived in the middle. */
  uint64_t lostTooLarge;     /**< Larger than this node can receive. */
  /** Time with any signal in the air at this node, in microseconds. */
  SimTime busyUs;
  /**
   * Sum of the full cost of every frame that this node sent or could hear, in
   * microseconds. It includes the average wait before sending, so compare
   * this value with the numbers in the cost tables.
   */
  SimTime costUs;
};

/**
 * @brief Connects the radios of all nodes.
 *
 * Every node has a position, a channel and at most one message to send. A
 * node waits until the air is free, then waits a random time, then sends.
 */
class Medium {
 public:
  /**
   * @brief Creates empty air.
   * @param events  Event list. It must live longer than this object.
   * @param config  Radio settings.
   * @param seed    Seed for random waits and random loss.
   */
  Medium(EventQueue& events, const RadioConfig& config, uint64_t seed);

  /**
   * @brief Adds a node. It starts without power.
   * @param position         Where the node is.
   * @param channel          Wi-Fi channel, 1 to 13.
   * @param maxMessageBytes  Largest message that it can send and receive.
   * @param client           Receives the events. It must live longer than this
   *                         object.
   * @return The number of the new node.
   */
  NodeIndex addNode(const Position& position, uint8_t channel, size_t maxMessageBytes,
                    IMediumClient& client);

  /** @brief Returns the number of nodes. @return The count. */
  size_t size() const { return nodes_.size(); }

  /**
   * @brief Turns the radio of a node on or off.
   *
   * Turning it off cuts a frame that is in the air and drops a waiting send.
   *
   * @param node  The node.
   * @param on    true to turn it on.
   */
  void setPower(NodeIndex node, bool on);

  /**
   * @brief Tells if the radio of a node is on.
   * @param node  The node.
   * @return true if it is on.
   */
  bool isOn(NodeIndex node) const { return nodes_[node].on; }

  /**
   * @brief Moves the radio of a node to another channel.
   *
   * Frames that are in the air at this moment are lost for this node.
   *
   * @param node     The node.
   * @param channel  Wi-Fi channel, 1 to 13.
   * @return false if the channel is not valid, or if a send is not done yet.
   */
  bool setChannel(NodeIndex node, uint8_t channel);

  /**
   * @brief Returns the channel of a node.
   * @param node  The node.
   * @return Wi-Fi channel, 1 to 13.
   */
  uint8_t channel(NodeIndex node) const { return nodes_[node].channel; }

  /**
   * @brief Changes the largest message of a node.
   * @param node             The node.
   * @param maxMessageBytes  Largest message that it can send and receive.
   */
  void setMaxMessageBytes(NodeIndex node, size_t maxMessageBytes) {
    nodes_[node].maxMessageBytes = maxMessageBytes;
  }

  /**
   * @brief Moves a node to another place.
   * @param node      The node.
   * @param position  The new place. Frames already in the air do not change.
   */
  void setPosition(NodeIndex node, const Position& position);

  /**
   * @brief Returns the place of a node.
   * @param node  The node.
   * @return The position.
   */
  const Position& position(NodeIndex node) const { return nodes_[node].position; }

  /**
   * @brief Adds loss to one direction of one link, for example for a wall.
   * @param from  The sender.
   * @param to    The receiver.
   * @param loss  Chance from 0 to 1, added to the other losses. With 1 the
   *              receiver does not notice the sender at all.
   */
  void setLinkLoss(NodeIndex from, NodeIndex to, double loss);

  /**
   * @brief Changes the loss of every link.
   * @param loss  The new RadioConfig::extraLoss, from 0 to 1.
   */
  void setExtraLoss(double loss) { config_.extraLoss = loss; }

  /**
   * @brief Tells if a receiver can notice a sender.
   *
   * It checks only distance and walls, not power or channel.
   *
   * @param from  The sender.
   * @param to    The receiver.
   * @return true if the signal reaches the receiver.
   */
  bool canHear(NodeIndex from, NodeIndex to) const { return links_[from][to].audible; }

  /**
   * @brief Starts to send one message.
   *
   * onSendDone() tells when it is over. Only one send runs at a time.
   *
   * @param from       The sender.
   * @param to         The receiver, or kEveryone.
   * @param data       The message. It is copied.
   * @param sizeBytes  Size of the message, from 1 to the limit of the sender.
   * @return false if the node is off, is still sending, is its own receiver,
   *         or if the size is not valid.
   */
  bool send(NodeIndex from, NodeIndex to, const uint8_t* data, size_t sizeBytes);

  /**
   * @brief Tells if a send is not done yet.
   * @param node  The node.
   * @return true until onSendDone().
   */
  bool isSending(NodeIndex node) const { return nodes_[node].state != State::Idle; }

  /**
   * @brief Returns what a radio did since the last reset.
   * @param node  The node.
   * @return A copy of the counters, correct up to this moment.
   */
  RadioCounters counters(NodeIndex node) const;

  /** @brief Sets the counters of every node to 0. */
  void resetCounters();

 private:
  /** @brief What the sending side of a node does now. */
  enum class State {
    Idle,       /**< Nothing to send. */
    Waiting,    /**< Waits for free air and for its random slots. */
    Sending,    /**< Its frame is in the air. */
    WaitingAck, /**< Waits for the acknowledgement. */
  };

  /** @brief Why a frame cannot be received. */
  enum class Damage {
    None,      /**< The frame is still good. */
    Collision, /**< Another frame overlapped. */
    Sending,   /**< The receiver was sending. */
    Tuning,    /**< The receiver missed the start. */
  };

  /** @brief One message, shared by all its tries. */
  struct Frame {
    uint64_t id = 0;           /**< Unique number. A retry keeps it. */
    NodeIndex from = kNoNode;  /**< The sender. */
    NodeIndex to = kNoNode;    /**< The receiver, or kEveryone. */
    std::vector<uint8_t> data; /**< The message. */
  };
  /** @brief Shared because the frame outlives the send in some callbacks. */
  using FramePtr = std::shared_ptr<const Frame>;

  /** @brief A frame or an acknowledgement that is in the air now. */
  struct Transmission {
    NodeIndex from = kNoNode;     /**< The node that transmits. */
    uint8_t channel = 0;          /**< Channel at the start. */
    bool isAck = false;           /**< true for an acknowledgement. */
    FramePtr frame;               /**< The frame, or the one that is acknowledged. */
    EventId endEvent = kNoEvent;  /**< The event that ends it. */
    std::vector<NodeIndex> heard; /**< Nodes that noticed it. */
  };

  /** @brief A transmission as one receiver sees it. */
  struct Reception {
    uint64_t transmission = 0;    /**< Key in transmissions_. */
    double rssi = 0.0;            /**< Signal strength in dBm. */
    Damage damage = Damage::None; /**< Damage so far. */
  };

  /** @brief How well one node hears another. */
  struct Link {
    double rssi = 0.0;    /**< Signal strength in dBm. */
    double loss = 0.0;    /**< Loss from distance and walls, 0 to 1. */
    bool audible = false; /**< false if the signal does not arrive at all. */
  };

  /** @brief Everything about one radio. */
  struct Node {
    Position position = {0.0, 0.0};       /**< Place on the map. */
    uint8_t channel = 0;                  /**< Current channel. */
    size_t maxMessageBytes = 0;           /**< Largest message. */
    IMediumClient* client = nullptr;      /**< Receives the events. */
    bool on = false;                      /**< Radio power. */
    State state = State::Idle;            /**< What the sending side does. */
    FramePtr frame;                       /**< The message to send. */
    uint32_t tries = 0;                   /**< Failed tries of this message. */
    uint32_t windowSlots = 0;             /**< Largest random wait now. */
    uint32_t slotsLeft = 0;               /**< Slots left to wait. */
    SimTime countFrom = 0;                /**< When the slots start to count. */
    SimTime timerAt = 0;                  /**< When the timer runs. */
    EventId timer = kNoEvent;             /**< Send timer or ack timer. */
    uint64_t ownTransmission = 0;         /**< What it transmits, or 0. */
    std::vector<Reception> receptions;    /**< Signals at this node now. */
    std::map<NodeIndex, uint64_t> latest; /**< Last frame id of each sender. */
    bool busy = false;                    /**< Any signal here now. */
    SimTime busySince = 0;                /**< When busy became true. */
    RadioCounters counters;               /**< Totals since the reset. */
  };

  /**
   * @brief Calculates one direction of a link again.
   * @param from  The sender.
   * @param to    The receiver.
   */
  void updateLink(NodeIndex from, NodeIndex to);

  /**
   * @brief Checks if the air is free, and stops or continues the random wait.
   * @param index  The node.
   */
  void updateBusy(NodeIndex index);

  /**
   * @brief Chooses a random wait and starts it when the air is free.
   * @param index  The node.
   */
  void startWaiting(NodeIndex index);

  /**
   * @brief Counts down the slots that are left.
   * @param index  The node. The air must be free.
   */
  void continueWaiting(NodeIndex index);

  /**
   * @brief Puts a frame or an acknowledgement in the air.
   * @param from   The node that transmits.
   * @param frame  The frame, or the one to acknowledge.
   * @param isAck  true for an acknowledgement.
   */
  void transmit(NodeIndex from, const FramePtr& frame, bool isAck);

  /**
   * @brief Lets one node notice a transmission.
   * @param index  The node that listens.
   * @param id     Key of the transmission.
   * @param fromStart  false if the node missed the start.
   */
  void hear(NodeIndex index, uint64_t id, bool fromStart);

  /**
   * @brief Lets a node notice everything that is already in the air.
   * @param index  A node that just turned on or changed channel.
   */
  void joinAir(NodeIndex index);

  /**
   * @brief Removes every signal and own transmission of a node.
   * @param index  A node that turns off or changes channel.
   */
  void leaveAir(NodeIndex index);

  /**
   * @brief Ends a transmission and delivers it.
   * @param id  Key of the transmission.
   */
  void finishTransmission(uint64_t id);

  /**
   * @brief Removes one signal from a node.
   * @param index  The node.
   * @param id     Key of the transmission.
   * @param out    Receives the signal, if it was found.
   * @return false if the node did not notice this transmission.
   */
  bool takeReception(NodeIndex index, uint64_t id, Reception& out);

  /**
   * @brief Decides if a frame arrived, and counts the loss if not.
   * @param index         The receiver.
   * @param transmission  The transmission that ended.
   * @param reception     How the receiver saw it.
   * @return true if it arrived.
   */
  bool arrived(NodeIndex index, const Transmission& transmission, const Reception& reception);

  /**
   * @brief Handles a missing acknowledgement.
   * @param index  The sender.
   */
  void ackTimeout(NodeIndex index);

  /**
   * @brief Ends a send and tells the node.
   * @param index      The sender.
   * @param delivered  The result.
   */
  void finishSend(NodeIndex index, bool delivered);

  EventQueue& events_;                   /**< Event list. */
  RadioConfig config_;                   /**< Radio settings. */
  SimRandom waitRandom_;                 /**< Random waits. */
  SimRandom lossRandom_;                 /**< Random loss. */
  uint64_t nextId_;                      /**< Next frame or transmission number. */
  std::vector<Node> nodes_;              /**< All nodes. */
  std::vector<std::vector<Link>> links_; /**< links_[from][to]. */
  std::map<std::pair<NodeIndex, NodeIndex>, double> walls_; /**< Added loss. */
  /** What is in the air. A sorted map keeps every run the same. */
  std::map<uint64_t, Transmission> transmissions_;
};

}  // namespace sim
}  // namespace nowtree
