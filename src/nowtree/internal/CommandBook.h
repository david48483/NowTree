/**
 * @file CommandBook.h
 * @brief The commands of the root that have no result yet. Only a root uses it.
 *
 * It decides what to send and when to give up. It does not write messages.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "../Error.h"
#include "CoreTypes.h"
#include "Messages.h"
#include "NodeRegistry.h"

namespace nowtree {
namespace internal {

/**
 * @brief One message that the root has to send now.
 */
struct CommandToSend {
  bool toEveryone;      ///< True for a broadcast to groups, false for a route to one node.
  Route route;          ///< The path. Used only if toEveryone is false.
  GroupMask groups;     ///< Groups of the command, or kNoGroups.
  uint16_t commandId;   ///< Id of the command. A retry keeps the same id.
  const uint8_t* data;  ///< The bytes. Valid until the next call.
  size_t size;          ///< Number of bytes.
};

/**
 * @brief Waiting commands, their tries and their results.
 *
 * Commands to the same node go out one after the other, in the order in which
 * the program gave them. Group commands also go one after the other, because a
 * node reports only the last group command that it ran.
 */
class CommandBook {
 public:
  /// Most commands that can wait at the same time.
  static constexpr size_t kMaxCommands = 16;

  /**
   * @brief Creates an empty book. Call begin() first.
   * @param registry  Knows the nodes and the paths to them.
   * @param events    Gets the results.
   */
  CommandBook(NodeRegistry& registry, ICoreEvents& events);

  /**
   * @brief Deletes all commands and sets the limits.
   * @param retries  Extra tries for each command.
   * @param maxHops  Longest path.
   */
  void begin(uint8_t retries, uint8_t maxHops);

  /**
   * @brief Sets the length of a round. Nodes confirm a group command once per round.
   * @param roundMs  The length in milliseconds.
   */
  void setRound(uint32_t roundMs) { roundMs_ = roundMs; }

  /**
   * @brief Adds a command.
   * @param target     The node, or zero for a group command.
   * @param groups     The groups, or kNoGroups for a command to one node.
   * @param data       The bytes. They are copied.
   * @param size       1 to kMaxCommandBytes.
   * @param commandId  A new id. Never 0.
   * @param now        The time.
   * @param[out] handle  Gets the number that comes back with the result.
   * @return Error::Ok         The command waits.
   * @return Error::QueueFull  There is no free place.
   */
  Error add(const MacAddress& target, GroupMask groups, const uint8_t* data, size_t size,
            uint16_t commandId, uint64_t now, uint32_t& handle);

  /**
   * @brief Gives the next message that has to be sent, and counts it as a try.
   * @param now       The time.
   * @param[out] out  Gets the message.
   * @return false if nothing has to be sent now.
   */
  bool next(uint64_t now, CommandToSend& out);

  /**
   * @brief Notes a CMD_ACK.
   * @param node       The node that sent it.
   * @param commandId  The id in the message.
   */
  void confirmed(const MacAddress& node, uint16_t commandId);

  /**
   * @brief Notes the last group command that a node reported.
   * @param index      Index of the node in the registry.
   * @param commandId  The id in its STATUS or JOIN.
   */
  void reported(size_t index, uint16_t commandId);

  /**
   * @brief Tells when next() has something to do.
   * @return The time, or kNever.
   */
  uint64_t nextMs() const;

  /// Ends every command with Delivery::Cancelled.
  void cancelAll();

 private:
  /**
   * @brief One command.
   */
  struct Command {
    bool used;          ///< False for a free place.
    bool sent;          ///< One node: a try had a path. Groups: direct copies have started.
    uint8_t tries;      ///< Number of tries.
    uint16_t id;        ///< Id in the messages.
    uint32_t handle;    ///< Number for the program. It grows, so it is also the order.
    MacAddress target;  ///< The node, or zero for a group command.
    GroupMask groups;   ///< The groups, or kNoGroups.
    uint64_t dueMs;     ///< When to do the next step.
    uint16_t targets;   ///< Group command: number of nodes that should run it.
    size_t size;        ///< Number of bytes.
    uint8_t data[kMaxCommandBytes];  ///< The bytes.
  };

  /**
   * @brief Tells if an older command must end before this one starts.
   * @param command  The command.
   * @return true if it must wait.
   */
  bool isBlocked(const Command& command) const;

  /**
   * @brief Does the next step of a command to one node.
   * @param command   The command. It can end here.
   * @param now       The time.
   * @param[out] out  Gets a message.
   * @return true if there is a message to send.
   */
  bool stepOne(Command& command, uint64_t now, CommandToSend& out);

  /**
   * @brief Does the next step of a group command.
   * @param command   The command. It can end here.
   * @param now       The time.
   * @param[out] out  Gets a message.
   * @return true if there is a message to send.
   */
  bool stepGroup(Command& command, uint64_t now, CommandToSend& out);

  /**
   * @brief Marks the nodes that should run a group command.
   * @param command  The command.
   */
  void chooseTargets(Command& command);

  /**
   * @brief Ends a group command if every target ran it.
   * @param command  The command.
   */
  void finishIfComplete(Command& command);

  /**
   * @brief Ends a command, frees its place and tells the program.
   * @param command  The command.
   * @param result   How it ended.
   */
  void finish(Command& command, Delivery result);

  /**
   * @brief Counts the targets that ran the present group command.
   * @return The count.
   */
  uint16_t countDone() const;

  /**
   * @brief Finds the group command that is being sent now.
   * @param commandId  Its id.
   * @return The command, or null.
   */
  Command* findGroupCommand(uint16_t commandId);

  /**
   * @brief Gives the time to wait for a CMD_ACK.
   * @param hops  Length of the path.
   * @return Milliseconds.
   */
  static uint64_t answerMs(uint8_t hops);

  NodeRegistry& registry_;          ///< Knows the nodes.
  ICoreEvents& events_;             ///< Gets the results.
  Command commands_[kMaxCommands];  ///< The commands.
  uint32_t nextHandle_;             ///< Number for the next command.
  uint8_t retries_;                 ///< Extra tries.
  uint8_t maxHops_;                 ///< Longest path.
  uint32_t roundMs_;                ///< Length of a round.
};

}  // namespace internal
}  // namespace nowtree
