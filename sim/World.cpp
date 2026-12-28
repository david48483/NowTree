/**
 * @file
 * @brief Implements the simulation.
 */
#include "World.h"

#include <string>
#include <utility>

namespace nowtree {
namespace sim {

World::World(uint64_t seed, const RadioConfig& config)
    : seed_(seed), medium_(events_, config, seed), metrics_(events_) {}

NodeIndex World::addNode(const Position& position, ProgramFactory factory, uint32_t network,
                         size_t maxFrameBytes) {
  hosts_.push_back(std::unique_ptr<NodeHost>(new NodeHost(
      events_, medium_, metrics_, routers_[network], network, position, maxFrameBytes, seed_)));
  factories_.push_back(std::move(factory));
  metrics_.addNode(network);
  return hosts_.back()->node();
}

void World::powerOn(NodeIndex node) {
  NodeHost& host = *hosts_[node];
  if (!host.isOn()) {
    host.powerOn(factories_[node](host));
  }
}

void World::powerOnAll() {
  for (NodeIndex node = 0; node < hosts_.size(); ++node) {
    powerOn(node);
  }
}

void World::powerOff(NodeIndex node) {
  if (hosts_[node]->isOn()) {
    hosts_[node]->powerOff();
  }
}

void World::move(NodeIndex node, const Position& position) {
  medium_.setPosition(node, position);
  metrics_.addToTimeline(TimelineType::Moved, hosts_[node]->network(), node,
                         std::to_string(position.x) + " " + std::to_string(position.y));
}

void World::setOnBattery(NodeIndex node, bool onBattery) {
  hosts_[node]->setOnBattery(onBattery);
}

void World::routerOn(uint8_t channel, uint32_t network) {
  Router router;
  router.on = true;
  router.channel = channel;
  changeRouter(network, router, TimelineType::RouterOn);
}

void World::routerOff(uint32_t network) {
  Router router = routers_[network];
  router.on = false;
  changeRouter(network, router, TimelineType::RouterOff);
}

void World::setRouterChannel(uint8_t channel, uint32_t network) {
  Router router = routers_[network];
  router.channel = channel;
  changeRouter(network, router, TimelineType::RouterChannel);
}

void World::changeRouter(uint32_t network, const Router& router, TimelineType type) {
  Router& current = routers_[network];
  if (current.on == router.on && current.channel == router.channel) {
    return;
  }
  current = router;
  metrics_.addToTimeline(type, network, kNoNode, std::to_string(router.channel));
  for (const auto& host : hosts_) {
    if (host->network() == network) {
      host->routerChanged();
    }
  }
}

bool World::isOnOneChannel(uint32_t network) const {
  uint8_t channel = 0;
  for (const auto& host : hosts_) {
    const NodeIndex node = host->node();
    if (host->network() != network || !medium_.isOn(node)) {
      continue;
    }
    if (channel != 0 && channel != medium_.channel(node)) {
      return false;
    }
    channel = medium_.channel(node);
  }
  return true;
}

void World::restartMeasurement() {
  metrics_.restart();
  medium_.resetCounters();
}

double World::busyShare(NodeIndex node) const {
  const SimTime duration = now() - metrics_.startedAt();
  return duration == 0
             ? 0.0
             : static_cast<double>(medium_.counters(node).busyUs) / static_cast<double>(duration);
}

double World::channelUse(NodeIndex node) const {
  const SimTime duration = now() - metrics_.startedAt();
  return duration == 0
             ? 0.0
             : static_cast<double>(medium_.counters(node).costUs) / static_cast<double>(duration);
}

}  // namespace sim
}  // namespace nowtree
