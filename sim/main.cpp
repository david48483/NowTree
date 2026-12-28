/**
 * @file
 * @brief A small program that runs the simulator and prints the results.
 *
 * With "measure" as its only argument, it runs the real core in networks of
 * different sizes, and prints how much of the channel they use. Otherwise it uses
 * FixedTreeProgram, so it shows the radio model and not the NowTree protocol.
 */
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "CoreProgram.h"
#include "FixedTreeProgram.h"
#include "Report.h"
#include "World.h"

using namespace nowtree::sim;  // NOLINT(google-build-using-namespace)

namespace {

/**
 * @brief Runs a network with the real core and prints one line about it.
 * @param nodes    Number of nodes, without the root.
 * @param spacing  Distance between two nodes in meters.
 * @param round    Length of a round.
 * @param seed     Seed of the simulation.
 */
void measure(int nodes, double spacing, nowtree::Round round, uint64_t seed) {
  int width = 1;
  while (width * width < nodes) {
    ++width;
  }
  World world(seed);
  std::vector<std::shared_ptr<CoreLog>> logs;
  CoreProgramConfig config;
  config.settings.isRoot = true;
  config.settings.maxNodes = static_cast<uint16_t>(nodes);
  config.settings.round = round;
  // The root is in the middle, and it moves a little to be between the nodes.
  const double middle = spacing * (width - 1) * 0.5 + 1;
  logs.push_back(std::make_shared<CoreLog>());
  const NodeIndex root = world.addNode({middle, middle}, CoreProgram::factory(config, logs[0]));
  config.settings.isRoot = false;
  for (int i = 0; i < nodes; ++i) {
    const int column = i % width;
    const int row = i / width;
    const Position position = {spacing * column, spacing * row};
    logs.push_back(std::make_shared<CoreLog>());
    world.addNode(position, CoreProgram::factory(config, logs.back()));
  }
  world.powerOnAll();
  world.run(180 * kSecond);
  world.restartMeasurement();
  world.run(600 * kSecond);

  double hops = 0;
  for (int i = 1; i <= nodes; ++i) {
    hops += logs[static_cast<size_t>(i)]->program->core().distance();
  }
  std::cout << nodes << ',' << static_cast<int>(round) << ',' << hops / nodes << ','
            << 100 * world.channelUse(root) << ',' << 100 * world.metrics().delivery().ratio()
            << '\n';
}

/**
 * @brief Measures the networks of docs/COST.md.
 */
void measureAll() {
  std::cout << "nodes,round [s],average hops,channel use [%],statuses that arrived [%]\n";
  const int sizes[] = {10, 20, 50, 100, 200, 320};
  for (const int nodes : sizes) {
    // The larger the network, the closer the nodes, so all fit in one building.
    const double spacing = nodes <= 20 ? 30.0 : nodes <= 100 ? 15.0 : 9.0;
    measure(nodes, spacing, nodes <= 100 ? nowtree::Round::Seconds5 : nowtree::Round::Seconds10, 1);
  }
}

}  // namespace

/**
 * @brief Runs one simulation.
 * @param argc  Number of arguments, with the program name.
 * @param argv  "measure", or: number of nodes, seed, loss from 0 to 1, folder for CSV files.
 *              Each one can be missing.
 * @return 0 if everything worked.
 */
int main(int argc, char** argv) {
  if (argc == 2 && std::string(argv[1]) == "measure") {
    measureAll();
    return 0;
  }
  const int nodes = argc > 1 ? std::atoi(argv[1]) : 20;
  const uint64_t seed = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1;
  RadioConfig radio;
  radio.extraLoss = argc > 3 ? std::atof(argv[3]) : 0.0;
  if (nodes < 1 || nodes > 1000 || radio.extraLoss < 0.0 || radio.extraLoss > 1.0) {
    std::cerr << "Use: simulator measure, or: simulator [nodes 1-1000] [seed] [loss 0-1] [folder "
                 "for CSV files]\n";
    return 1;
  }

  // A square of nodes, 25 meters apart. The parent is the next node in the
  // direction of the corner, where the root is.
  int width = 1;
  while (width * width < nodes) {
    ++width;
  }
  World world(seed, radio);
  for (int i = 0; i < nodes; ++i) {
    const int column = i % width;
    const int row = i / width;
    const int parent = std::max(row - 1, 0) * width + std::max(column - 1, 0);
    FixedTreeConfig config;
    config.parent = i == 0 ? kNoNode : static_cast<NodeIndex>(parent);
    const Position position = {25.0 * column, 25.0 * row};
    world.addNode(position, FixedTreeProgram::factory(config));
  }
  world.powerOnAll();
  world.run(10 * kSecond);
  world.restartMeasurement();
  world.run(300 * kSecond);

  writeTree(world, 0, std::cout);
  writeSummary(world, 0, std::cout);
  if (argc > 4) {
    const std::string folder = argv[4];
    std::ofstream nodesCsv(folder + "/nodes.csv");
    std::ofstream timelineCsv(folder + "/timeline.csv");
    writeNodesCsv(world, nodesCsv);
    writeTimelineCsv(world, timelineCsv);
    nodesCsv.close();
    timelineCsv.close();
    if (!nodesCsv || !timelineCsv) {
      std::cerr << "The CSV files were not saved. Check that the folder exists.\n";
      return 1;
    }
  }
  return 0;
}
