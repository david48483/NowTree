/**
 * @file Network.h
 * @brief A simulated network with the real core, for the scenario tests.
 */
#pragma once

#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "CoreProgram.h"
#include "World.h"

/// Each scenario runs with this many different seeds.
constexpr uint64_t kSeeds = 20;

/// Gives the seeds: 1 to kSeeds, or a part of them if NOWTREE_SEEDS is set, for
/// example to 6-10. So the slow scenarios can run on several processor cores.
inline std::vector<uint64_t> seeds() {
  unsigned first = 1;
  unsigned last = static_cast<unsigned>(kSeeds);
  const char* range = std::getenv("NOWTREE_SEEDS");
  if (range != nullptr && std::sscanf(range, "%u-%u", &first, &last) != 2) {
    std::fprintf(stderr, "NOWTREE_SEEDS must look like 6-10\n");
    std::exit(2);
  }
  std::vector<uint64_t> all;
  for (unsigned seed = first; seed <= last; ++seed) {
    all.push_back(seed);
  }
  return all;
}

/// Boards and their logs. The first board of most scenarios is the root.
class Network {
 public:
  explicit Network(uint64_t seed, double loss = 0.0) : world(seed), places(seed, 7) {
    world.medium().setExtraLoss(loss);
  }

  /// Settings of a normal node.
  static nowtree::sim::CoreProgramConfig nodeConfig() { return nowtree::sim::CoreProgramConfig(); }

  /// Settings of a root that connects to the router.
  static nowtree::sim::CoreProgramConfig rootConfig(uint16_t maxNodes = 32) {
    nowtree::sim::CoreProgramConfig config;
    config.settings.isRoot = true;
    config.settings.hasRouter = true;
    config.settings.maxNodes = maxNodes;
    return config;
  }

  /// Adds one board.
  nowtree::sim::NodeIndex add(double x, double y, const nowtree::sim::CoreProgramConfig& config,
                              uint32_t network = 0) {
    logs.push_back(std::make_shared<nowtree::sim::CoreLog>());
    return world.addNode(
        {x, y}, nowtree::sim::CoreProgram::factory(config, logs.back()), network,
        config.settings.largeMessages ? nowtree::sim::kFrameBytesV2 : nowtree::sim::kFrameBytesV1);
  }

  /// Adds boards in rows. Each one is moved a little, so every seed has another map.
  void addGrid(size_t count, size_t columns, double spacing, double x0 = 0.0, double y0 = 0.0,
               const nowtree::sim::CoreProgramConfig& config = nodeConfig()) {
    for (size_t i = 0; i < count; ++i) {
      const double x = x0 + spacing * static_cast<double>(i % columns);
      const double y = y0 + spacing * static_cast<double>(i / columns);
      add(x + spacing * 0.2 * (places.unit() - 0.5), y + spacing * 0.2 * (places.unit() - 0.5),
          config);
    }
  }

  /// A root in the corner, 19 nodes, and a router. Runs until all are ready.
  void startTwenty(uint8_t routerChannel = 6) {
    add(0, 0, rootConfig());
    addGrid(19, 5, 25.0, 20.0, 5.0);
    world.routerOn(routerChannel);
    world.powerOnAll();
    run(60);
  }

  /// Checks that all boards are under this root, on this channel, and that it
  /// knows a status of each node from the last seconds.
  bool isHealthy(nowtree::sim::NodeIndex root, uint8_t channel, double seconds) const {
    return allUnder(root) && allOnChannel(channel) && fresh(seconds) == 1.0;
  }

  /// Saves a channel, as if the board had used it before.
  void saveChannel(nowtree::sim::NodeIndex node, uint8_t channel) {
    world.host(node).storage().write("channel", &channel, 1);
  }

  /// Runs the simulation.
  void run(double seconds) {
    world.run(static_cast<nowtree::sim::SimTime>(seconds * nowtree::sim::kSecond));
  }

  /// Runs until a condition is true. Gives the seconds, or -1 if it never was.
  double runUntil(const std::function<bool()>& condition, double limitSeconds, double step = 0.1) {
    for (double passed = 0.0; passed <= limitSeconds + step / 2; passed += step) {
      if (condition()) {
        return passed;
      }
      run(step);
    }
    return condition() ? limitSeconds : -1.0;
  }

  /// The core of a board. The board must be on.
  const nowtree::internal::MeshCore& core(nowtree::sim::NodeIndex node) const {
    return logs[node]->program->core();
  }

  bool isOn(nowtree::sim::NodeIndex node) const { return logs[node]->program != nullptr; }

  /// Checks that every board with power has this root and a way to it.
  bool allUnder(nowtree::sim::NodeIndex root) const {
    for (nowtree::sim::NodeIndex i = 0; i < logs.size(); ++i) {
      if (isOn(i) && i != root &&
          (core(i).rootId() != nowtree::sim::addressOf(root) || core(i).parent().isZero())) {
        return false;
      }
    }
    return isOn(root) && world.metrics().isOneTree(0);
  }

  /// Counts the boards that lead a tree.
  size_t leaders() const {
    size_t count = 0;
    for (nowtree::sim::NodeIndex i = 0; i < logs.size(); ++i) {
      count += isOn(i) && core(i).rootId() == nowtree::sim::addressOf(i) ? 1 : 0;
    }
    return count;
  }

  /// Part of the nodes with a status that is younger than this many seconds.
  double fresh(double seconds) const {
    return world.metrics().freshShare(
        0, static_cast<nowtree::sim::SimTime>(seconds * nowtree::sim::kSecond));
  }

  /// Checks that every radio of network 0 is on this channel.
  bool allOnChannel(uint8_t channel) const {
    for (nowtree::sim::NodeIndex i = 0; i < logs.size(); ++i) {
      if (isOn(i) && world.host(i).network() == 0 && core(i).channel() != channel) {
        return false;
      }
    }
    return true;
  }

  /// Checks that a board reported an event with this type and reason since a time.
  bool reported(nowtree::sim::NodeIndex node, nowtree::DiagnosticType type,
                nowtree::DiagnosticReason reason, nowtree::sim::SimTime since = 0) const {
    for (const nowtree::sim::DiagnosticRecord& record : logs[node]->diagnostics) {
      if (record.time >= since && record.event.type == type && record.event.reason == reason) {
        return true;
      }
    }
    return false;
  }

  /// Checks that the history of the core itself, and not only the log, has an event.
  bool inHistory(nowtree::sim::NodeIndex node, nowtree::DiagnosticType type,
                 nowtree::DiagnosticReason reason) const {
    nowtree::DiagnosticEvent events[nowtree::kHistorySize];
    const size_t count = core(node).history(events, nowtree::kHistorySize);
    for (size_t i = 0; i < count; ++i) {
      if (events[i].type == type && events[i].reason == reason) {
        return true;
      }
    }
    return false;
  }

  nowtree::sim::World world;                                 ///< The simulation.
  nowtree::sim::SimRandom places;                            ///< Moves the boards a little.
  std::vector<std::shared_ptr<nowtree::sim::CoreLog>> logs;  ///< One for each board.
};

/// Runs a check for each seed. The message of a failure names the seed.
#define CHECK_SEED(condition, seed)                                                            \
  do {                                                                                         \
    char text[400];                                                                            \
    std::snprintf(text, sizeof(text), "seed %u: %s", static_cast<unsigned>(seed), #condition); \
    TEST_ASSERT_TRUE_MESSAGE(condition, text);                                                 \
  } while (false)

/// Checks if a test was chosen. NOWTREE_ONLY holds its name. Without it, all run.
inline bool isChosen(const char* name) {
  const char* only = std::getenv("NOWTREE_ONLY");
  return only == nullptr || std::strcmp(name, only) == 0;
}

/// Runs a scenario if it was chosen. This way, scenarios can run side by side.
#define RUN_SCENARIO(test) \
  do {                     \
    if (isChosen(#test)) { \
      RUN_TEST(test);      \
    }                      \
  } while (false)
