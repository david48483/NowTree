/**
 * @file
 * @brief The names of the states, events and reasons. It does not decide on any of them.
 *
 * No switch here has a default case, so the compiler warns when a new value has no text.
 */
#include "Types.h"

namespace nowtree {

const char* toString(PowerSource source) {
  switch (source) {
    case PowerSource::Mains:
      return "mains";
    case PowerSource::Battery:
      return "battery";
  }
  return "unknown";
}

const char* toString(NodeState state) {
  switch (state) {
    case NodeState::Stopped:
      return "stopped";
    case NodeState::Searching:
      return "searching";
    case NodeState::WithoutRoot:
      return "without root";
    case NodeState::Connected:
      return "connected";
    case NodeState::ChangingChannel:
      return "changing channel";
  }
  return "unknown";
}

const char* toString(RootState state) {
  switch (state) {
    case RootState::Stopped:
      return "stopped";
    case RootState::Starting:
      return "starting";
    case RootState::Running:
      return "running";
    case RootState::WithoutRouter:
      return "without router";
    case RootState::ChangingChannel:
      return "changing channel";
    case RootState::Replaced:
      return "replaced by another root";
  }
  return "unknown";
}

const char* toString(Delivery delivery) {
  switch (delivery) {
    case Delivery::Acknowledged:
      return "acknowledged";
    case Delivery::TimedOut:
      return "timed out";
    case Delivery::Unreachable:
      return "unreachable";
    case Delivery::Cancelled:
      return "cancelled";
  }
  return "unknown";
}

const char* toString(DiagnosticType type) {
  switch (type) {
    case DiagnosticType::ChannelChanged:
      return "channel changed";
    case DiagnosticType::ParentChanged:
      return "parent changed";
    case DiagnosticType::RootLost:
      return "root lost";
    case DiagnosticType::RootFound:
      return "root found";
    case DiagnosticType::RouterLost:
      return "router lost";
    case DiagnosticType::RouterFound:
      return "router found";
    case DiagnosticType::IslandsMerged:
      return "islands merged";
    case DiagnosticType::NodeRejected:
      return "node rejected";
    case DiagnosticType::PowerSourceChanged:
      return "power source changed";
    case DiagnosticType::SecondRootFound:
      return "second root found";
    case DiagnosticType::LargeStatusBlocked:
      return "large status blocked";
  }
  return "unknown";
}

const char* toString(DiagnosticReason reason) {
  switch (reason) {
    case DiagnosticReason::None:
      return "no other reason";
    case DiagnosticReason::RouterMoved:
      return "the router moved";
    case DiagnosticReason::FollowedRoot:
      return "followed the root";
    case DiagnosticReason::FoundByScan:
      return "found by a scan";
    case DiagnosticReason::BetterParent:
      return "found a better parent";
    case DiagnosticReason::SendFailed:
      return "messages were not confirmed";
    case DiagnosticReason::Silent:
      return "not heard for too long";
    case DiagnosticReason::LoopFound:
      return "the tree had a loop";
    case DiagnosticReason::BetterRoot:
      return "found a better root";
    case DiagnosticReason::WrongProtocolVersion:
      return "other protocol version";
    case DiagnosticReason::WrongTag:
      return "fake or damaged message";
    case DiagnosticReason::OldCounter:
      return "old message counter";
    case DiagnosticReason::TableFull:
      return "no room for another node";
  }
  return "unknown";
}

const char* toString(DisconnectReason reason) {
  switch (reason) {
    case DisconnectReason::None:
      return "Not disconnected.";
    case DisconnectReason::NoAnswer:
      return "No board of this network answered. Check that the root is on and in range.";
    case DisconnectReason::OtherNetworkOnly:
      return "Only other networks were heard. Check the network name and password.";
    case DisconnectReason::WrongProtocolVersion:
      return "The network uses another protocol version. Update all boards to the same version.";
    case DisconnectReason::WeakSignal:
      return "The signal is too weak. Move the board closer, or add a node between.";
  }
  return "unknown";
}

}  // namespace nowtree
