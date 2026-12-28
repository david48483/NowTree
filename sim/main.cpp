/**
 * @file
 * @brief A small program that runs the simulator and prints the results.
 *
 * It uses FixedTreeProgram, so it shows the radio model and not the NowTree
 * protocol.
 */
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

#include "FixedTreeProgram.h"
#include "Report.h"
#include "World.h"

using namespace nowtree::sim;  // NOLINT(google-build-using-namespace)

/**
 * @brief Runs one simulation.
 * @param argc  Number of arguments, with the program name.
 * @param argv  Number of nodes, seed, loss from 0 to 1, folder for CSV files.
 *              Each one can be missing.
 * @return 0 if everything worked.
 */
int main(int argc, char** argv) {
  const int nodes = argc > 1 ? std::atoi(argv[1]) : 20;
  const uint64_t seed = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1;
  RadioConfig radio;
  radio.extraLoss = argc > 3 ? std::atof(argv[3]) : 0.0;
  if (nodes < 1 || nodes > 1000 || radio.extraLoss < 0.0 || radio.extraLoss > 1.0) {
    std::cerr << "Use: simulator [nodes 1-1000] [seed] [loss 0-1] [folder for CSV files]\n";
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
