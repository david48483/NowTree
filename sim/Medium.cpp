/**
 * @file
 * @brief Implements the shared air.
 */
#include "Medium.h"

#include <algorithm>

namespace nowtree {
namespace sim {

namespace {
/** Random stream of the waits before sending. */
const uint64_t kWaitStream = 1;
/** Random stream of the losses. */
const uint64_t kLossStream = 2;
}  // namespace

RadioCounters::RadioCounters()
    : framesSent(0),
      retries(0),
      unicastsDone(0),
      unicastsFailed(0),
      framesReceived(0),
      copiesDropped(0),
      lostToSignal(0),
      lostToCollision(0),
      lostWhileSending(0),
      lostWhileTuning(0),
      lostTooLarge(0),
      busyUs(0),
      costUs(0) {}

Medium::Medium(EventQueue& events, const RadioConfig& config, uint64_t seed)
    : events_(events),
      config_(config),
      waitRandom_(seed, kWaitStream),
      lossRandom_(seed, kLossStream),
      nextId_(1) {}

NodeIndex Medium::addNode(const Position& position, uint8_t channel, size_t maxMessageBytes,
                          IMediumClient& client) {
  const NodeIndex index = static_cast<NodeIndex>(nodes_.size());
  Node node;
  node.position = position;
  node.channel = channel;
  node.maxMessageBytes = maxMessageBytes;
  node.client = &client;
  nodes_.push_back(node);

  links_.push_back(std::vector<Link>());
  for (NodeIndex other = 0; other <= index; ++other) {
    links_[other].resize(nodes_.size());
    updateLink(other, index);
    updateLink(index, other);
  }
  return index;
}

void Medium::updateLink(NodeIndex from, NodeIndex to) {
  if (links_[from].size() <= to) {
    links_[from].resize(to + 1);
  }
  const double meters = distanceMeters(nodes_[from].position, nodes_[to].position);
  const auto wall = walls_.find(std::make_pair(from, to));
  const double wallLoss = wall == walls_.end() ? 0.0 : wall->second;
  Link& link = links_[from][to];
  link.rssi = rssiAt(config_, meters);
  link.loss = 1.0 - (1.0 - distanceLoss(config_, meters)) * (1.0 - wallLoss);
  link.audible = from != to && meters < config_.rangeMeters && wallLoss < 1.0;
}

void Medium::setPosition(NodeIndex node, const Position& position) {
  nodes_[node].position = position;
  for (NodeIndex other = 0; other < nodes_.size(); ++other) {
    updateLink(other, node);
    updateLink(node, other);
  }
}

void Medium::setLinkLoss(NodeIndex from, NodeIndex to, double loss) {
  walls_[std::make_pair(from, to)] = loss;
  updateLink(from, to);
}

void Medium::setPower(NodeIndex index, bool on) {
  Node& node = nodes_[index];
  if (node.on == on) {
    return;
  }
  if (on) {
    node.on = true;
    joinAir(index);
    return;
  }
  node.on = false;
  events_.cancel(node.timer);
  node.timer = kNoEvent;
  node.state = State::Idle;
  node.frame.reset();
  node.latest.clear();
  leaveAir(index);
}

bool Medium::setChannel(NodeIndex index, uint8_t channel) {
  Node& node = nodes_[index];
  if (channel < 1 || channel > 13 || node.state != State::Idle) {
    return false;
  }
  if (node.channel == channel) {
    return true;
  }
  // An acknowledgement can still be in the air. It is cut here, and the other
  // side then sends its frame again. A real radio behaves the same way.
  leaveAir(index);
  node.channel = channel;
  if (node.on) {
    joinAir(index);
  }
  return true;
}

void Medium::joinAir(NodeIndex index) {
  for (const auto& item : transmissions_) {
    if (item.second.channel == nodes_[index].channel && links_[item.second.from][index].audible) {
      hear(index, item.first, false);
    }
  }
}

void Medium::leaveAir(NodeIndex index) {
  Node& node = nodes_[index];
  if (node.ownTransmission != 0) {
    const auto found = transmissions_.find(node.ownTransmission);
    const Transmission cut = found->second;
    events_.cancel(cut.endEvent);
    transmissions_.erase(found);
    const uint64_t id = node.ownTransmission;
    node.ownTransmission = 0;
    for (NodeIndex other : cut.heard) {
      Reception ignored;
      if (takeReception(other, id, ignored)) {
        updateBusy(other);
      }
    }
  }
  node.receptions.clear();
  updateBusy(index);
}

bool Medium::send(NodeIndex from, NodeIndex to, const uint8_t* data, size_t sizeBytes) {
  Node& node = nodes_[from];
  if (!node.on || node.state != State::Idle || to == from || data == nullptr || sizeBytes == 0 ||
      sizeBytes > node.maxMessageBytes) {
    return false;
  }
  const std::shared_ptr<Frame> frame = std::make_shared<Frame>();
  frame->id = nextId_++;
  frame->from = from;
  frame->to = to;
  frame->data.assign(data, data + sizeBytes);
  node.frame = frame;
  node.tries = 0;
  node.windowSlots = kFirstWindowSlots;
  startWaiting(from);
  return true;
}

void Medium::startWaiting(NodeIndex index) {
  Node& node = nodes_[index];
  node.state = State::Waiting;
  node.slotsLeft = waitRandom_.below(node.windowSlots + 1);
  if (!node.busy) {
    continueWaiting(index);
  }
}

void Medium::continueWaiting(NodeIndex index) {
  Node& node = nodes_[index];
  node.countFrom = events_.now() + kWaitBeforeSendUs;
  node.timerAt = node.countFrom + node.slotsLeft * kSlotUs;
  node.timer = events_.at(node.timerAt, [this, index] {
    Node& sender = nodes_[index];
    sender.timer = kNoEvent;
    sender.state = State::Sending;
    transmit(index, sender.frame, false);
  });
}

void Medium::updateBusy(NodeIndex index) {
  Node& node = nodes_[index];
  const bool busy = node.ownTransmission != 0 || !node.receptions.empty();
  if (busy == node.busy) {
    return;
  }
  node.busy = busy;
  const SimTime now = events_.now();
  if (!busy) {
    node.counters.busyUs += now - node.busySince;
    // The timer can still be set, see below. Do not set it twice.
    if (node.state == State::Waiting && node.timer == kNoEvent) {
      continueWaiting(index);
    }
    return;
  }
  node.busySince = now;
  if (node.state != State::Waiting || node.timer == kNoEvent) {
    return;
  }
  // Too late to notice the other sender. This node sends too, and the two
  // frames collide.
  if (node.timerAt <= now + kSenseDelayUs) {
    return;
  }
  events_.cancel(node.timer);
  node.timer = kNoEvent;
  if (now > node.countFrom) {
    node.slotsLeft -= static_cast<uint32_t>((now - node.countFrom) / kSlotUs);
  }
}

void Medium::transmit(NodeIndex from, const FramePtr& frame, bool isAck) {
  Node& sender = nodes_[from];
  const uint64_t id = nextId_++;
  const SimTime airTime = isAck ? kAckAirUs : frameAirTime(frame->data.size());
  const SimTime cost = isAck ? kGapBeforeAckUs + kAckAirUs : broadcastCost(frame->data.size());

  Transmission& transmission = transmissions_[id];
  transmission.from = from;
  transmission.channel = sender.channel;
  transmission.isAck = isAck;
  transmission.frame = frame;
  transmission.endEvent = events_.after(airTime, [this, id] { finishTransmission(id); });

  sender.ownTransmission = id;
  sender.counters.costUs += cost;
  if (!isAck) {
    ++sender.counters.framesSent;
  }
  // One radio cannot listen while it sends.
  for (Reception& reception : sender.receptions) {
    if (reception.damage == Damage::None) {
      reception.damage = Damage::Sending;
    }
  }
  updateBusy(from);

  for (NodeIndex other = 0; other < nodes_.size(); ++other) {
    Node& node = nodes_[other];
    if (node.on && node.channel == sender.channel && links_[from][other].audible) {
      node.counters.costUs += cost;
      hear(other, id, true);
    }
  }
}

void Medium::hear(NodeIndex index, uint64_t id, bool fromStart) {
  Node& node = nodes_[index];
  Transmission& transmission = transmissions_[id];
  Reception reception;
  reception.transmission = id;
  reception.rssi = links_[transmission.from][index].rssi;
  if (!fromStart) {
    reception.damage = Damage::Tuning;
  } else if (node.ownTransmission != 0) {
    reception.damage = Damage::Sending;
  }
  for (Reception& other : node.receptions) {
    if (other.damage == Damage::None && other.rssi < reception.rssi + config_.captureDb) {
      other.damage = Damage::Collision;
    }
    if (reception.damage == Damage::None && reception.rssi < other.rssi + config_.captureDb) {
      reception.damage = Damage::Collision;
    }
  }
  node.receptions.push_back(reception);
  transmission.heard.push_back(index);
  updateBusy(index);
}

bool Medium::takeReception(NodeIndex index, uint64_t id, Reception& out) {
  std::vector<Reception>& receptions = nodes_[index].receptions;
  for (size_t i = 0; i < receptions.size(); ++i) {
    if (receptions[i].transmission == id) {
      out = receptions[i];
      receptions.erase(receptions.begin() + static_cast<std::ptrdiff_t>(i));
      return true;
    }
  }
  return false;
}

bool Medium::arrived(NodeIndex index, const Transmission& transmission,
                     const Reception& reception) {
  Node& node = nodes_[index];
  switch (reception.damage) {
    case Damage::Collision:
      ++node.counters.lostToCollision;
      return false;
    case Damage::Sending:
      ++node.counters.lostWhileSending;
      return false;
    case Damage::Tuning:
      ++node.counters.lostWhileTuning;
      return false;
    case Damage::None:
      break;
  }
  if (!transmission.isAck && transmission.frame->data.size() > node.maxMessageBytes) {
    ++node.counters.lostTooLarge;
    return false;
  }
  const double linkLoss = links_[transmission.from][index].loss;
  if (lossRandom_.chance(1.0 - (1.0 - linkLoss) * (1.0 - config_.extraLoss))) {
    ++node.counters.lostToSignal;
    return false;
  }
  return true;
}

void Medium::finishTransmission(uint64_t id) {
  const auto found = transmissions_.find(id);
  const Transmission ended = found->second;
  transmissions_.erase(found);
  const FramePtr frame = ended.frame;
  const NodeIndex from = ended.from;

  // First update every radio, and only then call the programs. A program can
  // send, change channel or turn a node off, and it must see a correct state.
  nodes_[from].ownTransmission = 0;
  if (!ended.isAck && frame->to != kEveryone) {
    nodes_[from].state = State::WaitingAck;
    // One slot more than the acknowledgement needs. Without it, the timer
    // would win when both happen at the same moment.
    nodes_[from].timer = events_.after(kGapBeforeAckUs + kAckAirUs + kSlotUs, [this, from] {
      nodes_[from].timer = kNoEvent;
      ackTimeout(from);
    });
  }
  updateBusy(from);

  std::vector<std::pair<NodeIndex, double>> receivers;
  for (NodeIndex index : ended.heard) {
    Reception reception;
    if (!takeReception(index, id, reception)) {
      continue;  // This node turned off or changed channel.
    }
    updateBusy(index);
    const NodeIndex target = ended.isAck ? frame->from : frame->to;
    if ((target == kEveryone || target == index) && arrived(index, ended, reception)) {
      receivers.push_back(std::make_pair(index, reception.rssi));
    }
  }

  if (ended.isAck) {
    for (const auto& receiver : receivers) {
      Node& sender = nodes_[receiver.first];
      // The node may already send something else, for example after a restart.
      if (sender.state == State::WaitingAck && sender.frame == frame) {
        events_.cancel(sender.timer);
        sender.timer = kNoEvent;
        finishSend(receiver.first, true);
      }
    }
    return;
  }

  for (const auto& receiver : receivers) {
    const NodeIndex index = receiver.first;
    Node& node = nodes_[index];
    if (!node.on || node.channel != ended.channel) {
      continue;  // An earlier callback of this same loop changed it.
    }
    if (frame->to == index) {
      // The hardware acknowledges every copy, also one that it hides.
      events_.after(kGapBeforeAckUs, [this, index, frame, ended] {
        const Node& answering = nodes_[index];
        if (answering.on && answering.channel == ended.channel && answering.ownTransmission == 0) {
          transmit(index, frame, true);
        }
      });
      uint64_t& latest = node.latest[from];
      if (latest == frame->id && config_.dropRetryCopies) {
        ++node.counters.copiesDropped;
        continue;
      }
      latest = frame->id;
    }
    ++node.counters.framesReceived;
    ReceivedFrame received;
    received.from = from;
    received.isBroadcast = frame->to == kEveryone;
    received.data = frame->data.data();
    received.sizeBytes = frame->data.size();
    received.rssi = static_cast<int>(receiver.second);
    node.client->onReceive(received);
  }

  // The sender may have lost power in one of the callbacks above.
  if (frame->to == kEveryone && nodes_[from].frame == frame) {
    finishSend(from, true);
  }
}

void Medium::ackTimeout(NodeIndex index) {
  Node& node = nodes_[index];
  if (node.tries >= config_.unicastRetries) {
    finishSend(index, false);
    return;
  }
  ++node.tries;
  ++node.counters.retries;
  // Two nodes that collided would collide again with the same small window.
  node.windowSlots = std::min(node.windowSlots * 2 + 1, kLargestWindowSlots);
  startWaiting(index);
}

void Medium::finishSend(NodeIndex index, bool delivered) {
  Node& node = nodes_[index];
  if (node.frame->to != kEveryone) {
    ++(delivered ? node.counters.unicastsDone : node.counters.unicastsFailed);
  }
  // Clear the state first, because the program may send again at once.
  node.state = State::Idle;
  node.frame.reset();
  node.client->onSendDone(delivered);
}

RadioCounters Medium::counters(NodeIndex index) const {
  const Node& node = nodes_[index];
  RadioCounters result = node.counters;
  if (node.busy) {
    result.busyUs += events_.now() - node.busySince;
  }
  return result;
}

void Medium::resetCounters() {
  for (Node& node : nodes_) {
    node.counters = RadioCounters();
    node.busySince = events_.now();
  }
}

}  // namespace sim
}  // namespace nowtree
