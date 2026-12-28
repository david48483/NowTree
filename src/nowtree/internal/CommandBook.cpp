/**
 * @file CommandBook.cpp
 * @brief The steps of each command. It does not write messages.
 *
 * The steps are in docs/PROTOCOL.md, section "Commands".
 */
#include "CommandBook.h"

#include <cstring>

namespace nowtree {
namespace internal {
namespace {

/// Shortest wait for an answer. A root that looks for its router is away for
/// about a tenth of a second, and a busy node can have other messages first.
constexpr uint64_t kAnswerBaseMs = 1000;

/// Extra wait for each hop, there and back.
constexpr uint64_t kAnswerHopMs = 200;

/// Most direct copies of a group command that wait for an answer. More would
/// fill the queues of the nodes near the root.
constexpr size_t kMaxCopiesAtOnce = 4;

}  // namespace

constexpr size_t CommandBook::kMaxCommands;

CommandBook::CommandBook(NodeRegistry& registry, ICoreEvents& events)
    : registry_(registry),
      events_(events),
      commands_(),
      nextHandle_(1),
      retries_(0),
      maxHops_(0),
      roundMs_(5000) {}

void CommandBook::begin(uint8_t retries, uint8_t maxHops) {
  for (Command& command : commands_) {
    command = Command();
  }
  retries_ = retries;
  maxHops_ = maxHops;
}

uint64_t CommandBook::answerMs(uint8_t hops) {
  return kAnswerBaseMs + kAnswerHopMs * hops;
}

Error CommandBook::add(const MacAddress& target, GroupMask groups, const uint8_t* data, size_t size,
                       uint16_t commandId, uint64_t now, uint32_t& handle) {
  for (Command& command : commands_) {
    if (command.used) {
      continue;
    }
    command = Command();
    command.used = true;
    command.id = commandId;
    command.handle = nextHandle_;
    command.target = target;
    command.groups = groups;
    command.dueMs = now;
    command.size = size;
    std::memcpy(command.data, data, size);
    handle = nextHandle_;
    ++nextHandle_;
    return Error::Ok;
  }
  return Error::QueueFull;
}

bool CommandBook::isBlocked(const Command& command) const {
  for (const Command& other : commands_) {
    if (other.used && other.handle < command.handle && other.target == command.target) {
      return true;
    }
  }
  return false;
}

bool CommandBook::next(uint64_t now, CommandToSend& out) {
  for (Command& command : commands_) {
    if (!command.used || now < command.dueMs || isBlocked(command)) {
      continue;
    }
    const bool send =
        command.groups == kNoGroups ? stepOne(command, now, out) : stepGroup(command, now, out);
    if (send) {
      out.commandId = command.id;
      out.groups = command.groups;
      out.data = command.data;
      out.size = command.size;
      return true;
    }
  }
  return false;
}

bool CommandBook::stepOne(Command& command, uint64_t now, CommandToSend& out) {
  if (command.tries > retries_) {
    finish(command, command.sent ? Delivery::TimedOut : Delivery::Unreachable);
    return false;
  }
  ++command.tries;
  const size_t index = registry_.find(command.target);
  if (index == NodeRegistry::kNotFound || !registry_.at(index).online ||
      !registry_.findRoute(index, maxHops_, out.route)) {
    // The path can come back soon, for example when the node changes its parent.
    command.dueMs = now + answerMs(0);
    return false;
  }
  command.sent = true;
  command.dueMs = now + answerMs(out.route.hopCount);
  out.toEveryone = false;
  return true;
}

bool CommandBook::stepGroup(Command& command, uint64_t now, CommandToSend& out) {
  if (command.tries == 0) {
    command.tries = 1;
    chooseTargets(command);
    if (command.targets == 0) {
      finish(command, Delivery::Unreachable);
      return false;
    }
    // Every node reports once in a round. Then the ones that are missing get
    // their own copy.
    command.dueMs = now + roundMs_ + roundMs_ / 4 + answerMs(0);
    out.toEveryone = true;
    return true;
  }

  command.sent = true;
  size_t waiting = 0;
  uint64_t nextDueMs = kNever;
  for (size_t i = 0; i < registry_.size(); ++i) {
    const RegistryEntry& node = registry_.at(i);
    if (node.groupTarget && !node.groupDone && now < node.groupDueMs) {
      ++waiting;
      nextDueMs = node.groupDueMs < nextDueMs ? node.groupDueMs : nextDueMs;
    }
  }
  for (size_t i = 0; i < registry_.size() && waiting < kMaxCopiesAtOnce; ++i) {
    RegistryEntry& node = registry_.at(i);
    if (!node.groupTarget || node.groupDone || now < node.groupDueMs ||
        node.groupTries >= retries_) {
      continue;
    }
    ++node.groupTries;
    const bool found = registry_.findRoute(i, maxHops_, out.route);
    node.groupDueMs = now + answerMs(found ? out.route.hopCount : static_cast<uint8_t>(0));
    if (found) {
      out.toEveryone = false;
      return true;
    }
    ++waiting;
    nextDueMs = node.groupDueMs < nextDueMs ? node.groupDueMs : nextDueMs;
  }
  if (waiting == 0) {
    finish(command, Delivery::TimedOut);
    return false;
  }
  command.dueMs = nextDueMs;
  return false;
}

void CommandBook::chooseTargets(Command& command) {
  command.targets = 0;
  for (size_t i = 0; i < registry_.size(); ++i) {
    RegistryEntry& node = registry_.at(i);
    node.groupTarget = !node.id.isZero() && node.online && (node.groups & command.groups) != 0;
    node.groupDone = false;
    node.groupTries = 0;
    node.groupDueMs = 0;
    command.targets = static_cast<uint16_t>(command.targets + (node.groupTarget ? 1 : 0));
  }
}

uint16_t CommandBook::countDone() const {
  uint16_t done = 0;
  for (size_t i = 0; i < registry_.size(); ++i) {
    const RegistryEntry& node = registry_.at(i);
    done = static_cast<uint16_t>(done + (node.groupTarget && node.groupDone ? 1 : 0));
  }
  return done;
}

CommandBook::Command* CommandBook::findGroupCommand(uint16_t commandId) {
  for (Command& command : commands_) {
    if (command.used && command.groups != kNoGroups && command.id == commandId &&
        command.tries > 0) {
      return &command;
    }
  }
  return nullptr;
}

void CommandBook::finishIfComplete(Command& command) {
  if (countDone() >= command.targets) {
    finish(command, Delivery::Acknowledged);
    return;
  }
  if (command.sent) {
    // A free place among the direct copies can be used at once.
    command.dueMs = 0;
  }
}

void CommandBook::confirmed(const MacAddress& node, uint16_t commandId) {
  for (Command& command : commands_) {
    if (command.used && command.groups == kNoGroups && command.id == commandId &&
        command.target == node) {
      finish(command, Delivery::Acknowledged);
      return;
    }
  }
  const size_t index = registry_.find(node);
  if (index != NodeRegistry::kNotFound) {
    reported(index, commandId);
  }
}

void CommandBook::reported(size_t index, uint16_t commandId) {
  Command* command = findGroupCommand(commandId);
  RegistryEntry& node = registry_.at(index);
  if (command == nullptr || !node.groupTarget || node.groupDone) {
    return;
  }
  node.groupDone = true;
  finishIfComplete(*command);
}

uint64_t CommandBook::nextMs() const {
  uint64_t result = kNever;
  for (const Command& command : commands_) {
    if (command.used && command.dueMs < result && !isBlocked(command)) {
      result = command.dueMs;
    }
  }
  return result;
}

void CommandBook::finish(Command& command, Delivery result) {
  const uint32_t handle = command.handle;
  command.used = false;
  if (command.groups == kNoGroups) {
    events_.onCommandDone(handle, result);
    return;
  }
  GroupDelivery delivery;
  delivery.result = result;
  delivery.targets = command.targets;
  // Without a try, the marks in the registry belong to another command.
  if (command.tries > 0) {
    delivery.acknowledged = countDone();
    for (size_t i = 0; i < registry_.size(); ++i) {
      registry_.at(i).groupTarget = false;
    }
  }
  events_.onGroupCommandDone(handle, delivery);
}

void CommandBook::cancelAll() {
  for (Command& command : commands_) {
    if (command.used) {
      finish(command, Delivery::Cancelled);
    }
  }
}

}  // namespace internal
}  // namespace nowtree
