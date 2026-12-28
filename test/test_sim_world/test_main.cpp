/**
 * @file
 * @brief Tests boards, events, measurements and output of the simulator.
 */
#include <unity.h>

#include <algorithm>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "FixedTreeProgram.h"
#include "Report.h"
#include "World.h"

using namespace nowtree;
using namespace nowtree::sim;

namespace {

/** What the Probe programs saw. It stays when a board loses power. */
struct Seen {
  int starts = 0;
  int stops = 0;
  int frames = 0;
  int sent = 0;
  std::vector<uint64_t> timers;
  std::vector<uint8_t> savedAtStart;
  std::vector<Router> routers;
  std::vector<bool> battery;
};

/** Starts the radio and writes down everything that happens. */
class Probe : public INodeProgram, public IRadioListener {
 public:
  Probe(NodeHost& host, Seen& seen) : host_(host), seen_(seen) {}
  ~Probe() override { ++seen_.stops; }
  Probe(const Probe&) = delete;
  Probe& operator=(const Probe&) = delete;

  void start() override {
    ++seen_.starts;
    TEST_ASSERT_EQUAL_UINT64(0, host_.clock().nowMs());
    uint8_t saved = 0;
    size_t size = 0;
    TEST_ASSERT_TRUE(host_.storage().read("n", &saved, 1, size) == Error::Ok);
    seen_.savedAtStart.push_back(size == 0 ? 0 : saved);
    ++saved;
    host_.storage().write("n", &saved, 1);
    RadioSettings settings;
    settings.networkId = 0x04030201 + host_.network();
    settings.maxFrameBytes = 250;
    TEST_ASSERT_TRUE(host_.radio().begin(settings, *this) == Error::Ok);
    host_.wakeAt(100);
  }
  void onTimer() override { seen_.timers.push_back(host_.clock().nowMs()); }
  void onFrame(const RadioFrame& frame) override {
    ++seen_.frames;
    TEST_ASSERT_EQUAL(1, frame.channel);
  }
  void onSendDone(bool delivered) override { seen_.sent += delivered ? 1 : 0; }
  void onRouterChanged(const Router& router) override { seen_.routers.push_back(router); }
  void onPowerSource(bool onBattery) override { seen_.battery.push_back(onBattery); }

 private:
  NodeHost& host_;
  Seen& seen_;
};

ProgramFactory probe(Seen& seen) {
  return [&seen](NodeHost& host) { return std::unique_ptr<INodeProgram>(new Probe(host, seen)); };
}

/** Adds nodes in a line, 40 meters apart. Each one is the child of the last. */
void addLine(World& world, int count, uint32_t network = 0, double y = 0.0) {
  const NodeIndex first = static_cast<NodeIndex>(world.size());
  for (int i = 0; i < count; ++i) {
    FixedTreeConfig config;
    config.parent = i == 0 ? kNoNode : first + static_cast<NodeIndex>(i) - 1;
    config.networkId = network + 1;
    const Position position = {40.0 * i, y};
    world.addNode(position, FixedTreeProgram::factory(config), network);
  }
}

/** Runs a small network with loss and returns all its output. */
std::string outputOf(uint64_t seed) {
  RadioConfig radio;
  radio.extraLoss = 0.2;
  World world(seed, radio);
  addLine(world, 6);
  world.powerOnAll();
  world.events().at(20 * kSecond, [&] { world.powerOff(5); });
  world.run(60 * kSecond);
  std::ostringstream out;
  writeTree(world, 0, out);
  writeSummary(world, 0, out);
  writeNodesCsv(world, out);
  writeTimelineCsv(world, out);
  return out.str();
}

}  // namespace

void setUp() {}
void tearDown() {}

static void sameSeedGivesSameResult() {
  const std::string first = outputOf(1);
  TEST_ASSERT_EQUAL_STRING(first.c_str(), outputOf(1).c_str());
  TEST_ASSERT_TRUE(first != outputOf(2));
}

static void restartLosesMemoryButNotStorage() {
  Seen seen;
  World world(1);
  const NodeIndex node = world.addNode({0, 0}, probe(seen));
  world.powerOn(node);
  world.powerOn(node);  // Already on.
  world.run(50 * kMillisecond);
  world.powerOff(node);  // The timer at 100 ms must not run.
  world.powerOff(node);
  world.run(kSecond);
  TEST_ASSERT_EQUAL(0, seen.timers.size());
  world.powerOn(node);
  world.run(kSecond);
  TEST_ASSERT_EQUAL(2, seen.starts);
  TEST_ASSERT_EQUAL(1, seen.stops);
  TEST_ASSERT_EQUAL(1, seen.timers.size());
  TEST_ASSERT_EQUAL_UINT64(100, seen.timers[0]);
  TEST_ASSERT_EQUAL(0, seen.savedAtStart[0]);
  TEST_ASSERT_EQUAL(1, seen.savedAtStart[1]);
  TEST_ASSERT_EQUAL_UINT64(1, world.host(node).wakeUps());
  TEST_ASSERT_EQUAL_UINT64(2, world.host(node).storage().writes());
}

static void radioFollowsTheInterface() {
  Seen seen;
  World world(1);
  world.addNode({0, 0}, probe(seen));
  world.addNode({10, 0}, probe(seen));
  SimRadio& radio = world.host(0).radio();
  const uint8_t frame[251] = {1, 2, 3, 4};
  TEST_ASSERT_TRUE(radio.broadcast(frame, 10) == Error::NotRunning);
  TEST_ASSERT_TRUE(radio.setChannel(1) == Error::NotRunning);
  TEST_ASSERT_EQUAL(0, radio.channel());
  world.powerOnAll();
  TEST_ASSERT_EQUAL(1, radio.channel());
  TEST_ASSERT_EQUAL_HEX16(0x0FFE, radio.allowedChannels());
  TEST_ASSERT_TRUE(radio.setChannel(12) == Error::InvalidArgument);
  TEST_ASSERT_TRUE(radio.broadcast(frame, 251) == Error::PayloadTooLarge);
  TEST_ASSERT_TRUE(radio.send(addressOf(1), frame, 10) == Error::Ok);
  TEST_ASSERT_TRUE(radio.broadcast(frame, 10) == Error::QueueFull);
  TEST_ASSERT_EQUAL(0, seen.sent);  // Never before send() returns.
  world.run(kSecond);
  TEST_ASSERT_EQUAL(1, seen.sent);
  TEST_ASSERT_EQUAL(1, seen.frames);
  TEST_ASSERT_TRUE(nodeOf(addressOf(319)) == 319);
  TEST_ASSERT_TRUE(addressOf(255) < addressOf(256));
  const MacAddress other = {{0x24, 0x6F, 0x28, 0x01, 0x02, 0x03}};
  TEST_ASSERT_TRUE(nodeOf(other) == kNoNode);
}

static void otherNetworksDoNotWakeTheProgram() {
  Seen first;
  Seen second;
  World world(1);
  world.addNode({0, 0}, probe(first), 0);
  world.addNode({10, 0}, probe(second), 1);
  world.powerOnAll();
  const uint8_t frame[] = {1, 2, 3, 4};  // The id of network 0.
  world.host(0).radio().broadcast(frame, sizeof(frame));
  world.run(50 * kMillisecond);
  TEST_ASSERT_EQUAL(0, second.frames);
  TEST_ASSERT_EQUAL_UINT64(0, world.host(1).wakeUps());
}

static void routerAndPowerSourceReachThePrograms() {
  Seen first;
  Seen second;
  World world(1);
  world.addNode({0, 0}, probe(first), 0);
  world.addNode({10, 0}, probe(second), 1);
  world.powerOnAll();
  world.routerOn(6);
  world.setRouterChannel(11);
  world.setRouterChannel(11);  // No change.
  world.routerOff();
  world.setOnBattery(0, true);
  world.setOnBattery(0, true);  // No change.
  TEST_ASSERT_EQUAL(3, first.routers.size());
  TEST_ASSERT_TRUE(first.routers[0].on);
  TEST_ASSERT_EQUAL(6, first.routers[0].channel);
  TEST_ASSERT_EQUAL(11, first.routers[1].channel);
  TEST_ASSERT_FALSE(first.routers[2].on);
  TEST_ASSERT_EQUAL(1, first.battery.size());
  TEST_ASSERT_TRUE(world.host(0).onBattery());
  TEST_ASSERT_EQUAL(0, second.routers.size());
}

static void messagesReachTheRoot() {
  World world(1);
  addLine(world, 5);
  world.powerOnAll();
  world.run(10 * kSecond);
  world.restartMeasurement();
  world.run(100 * kSecond);
  const DeliveryStats stats = world.metrics().delivery();
  TEST_ASSERT_EQUAL_UINT64(4 * 20, stats.created);
  TEST_ASSERT_TRUE(stats.ratio() > 0.97);
  TEST_ASSERT_EQUAL_UINT64(0, stats.duplicates);
  TEST_ASSERT_GREATER_THAN_UINT64(stats.medianUs, stats.maxUs);
  TEST_ASSERT_EQUAL_FLOAT(1.0, world.metrics().freshShare(0, 15 * kSecond));
  // Node 1 sends 4 messages every 5 seconds, and hears 3 from node 2 and 2 from
  // node 3. Each one costs 1650 us. Node 4 is too far away, but node 1 hears
  // how node 3 acknowledges its message, and that is 314 us.
  TEST_ASSERT_FLOAT_WITHIN(0.0002, (9 * 0.001650 + 0.000314) / 5.0, world.channelUse(1));
  TEST_ASSERT_TRUE(world.busyShare(1) < world.channelUse(1));
}

static void movedNodeLosesItsParent() {
  World world(1);
  addLine(world, 2);
  world.powerOnAll();
  world.run(20 * kSecond);
  world.move(1, {500, 0});
  world.restartMeasurement();
  world.run(20 * kSecond);
  TEST_ASSERT_EQUAL_UINT64(0, world.metrics().delivery().arrived);
  TEST_ASSERT_EQUAL_FLOAT(0.0, world.metrics().freshShare(0, 15 * kSecond));
}

static void channelsAreCompared() {
  World world(1);
  addLine(world, 2);
  world.powerOnAll();
  TEST_ASSERT_TRUE(world.isOnOneChannel());
  world.host(1).radio().setChannel(6);
  TEST_ASSERT_FALSE(world.isOnOneChannel());
  world.powerOff(1);
  TEST_ASSERT_TRUE(world.isOnOneChannel());
}

static void treeIsChecked() {
  EventQueue events;
  Metrics metrics(events);
  for (int i = 0; i < 4; ++i) {
    metrics.addNode(0);
  }
  SimTime settled = 0;
  TEST_ASSERT_FALSE(metrics.isOneTree(0));
  for (NodeIndex node = 0; node < 4; ++node) {
    metrics.nodePower(node, true);
  }
  TEST_ASSERT_FALSE(metrics.isOneTree(0));  // Four roots.
  metrics.parentChanged(1, 0);
  metrics.parentChanged(2, 3);
  metrics.parentChanged(3, 2);
  TEST_ASSERT_FALSE(metrics.isOneTree(0));  // 2 and 3 are a loop.
  events.runUntil(3 * kSecond);
  metrics.parentChanged(3, 1);
  metrics.parentChanged(3, 1);  // No change.
  TEST_ASSERT_TRUE(metrics.isOneTree(0));
  TEST_ASSERT_EQUAL_UINT64(2, metrics.parentChanges(3));
  events.runUntil(9 * kSecond);
  TEST_ASSERT_TRUE(metrics.settleTime(0, settled));
  TEST_ASSERT_EQUAL_UINT64(3 * kSecond, settled);
  metrics.nodePower(1, false);
  TEST_ASSERT_FALSE(metrics.settleTime(0, settled));  // The parent of 3 is gone.
}

static void deliveryIsCounted() {
  EventQueue events;
  Metrics metrics(events);
  metrics.addNode(0);
  metrics.addNode(0);
  metrics.nodePower(0, true);
  metrics.nodePower(1, true);
  metrics.parentChanged(1, 0);
  metrics.messageCreated(1, 100);
  metrics.restart();  // At the same moment. Message 100 must not count.
  metrics.messageArrived(1, 100);
  for (uint64_t id = 1; id <= 10; ++id) {
    metrics.messageCreated(1, id);
  }
  for (uint64_t id = 1; id <= 9; ++id) {
    events.runUntil(id * kMillisecond);
    metrics.messageArrived(1, id);
  }
  metrics.messageArrived(1, 9);
  metrics.messageArrived(1, 555);  // Unknown.
  const DeliveryStats stats = metrics.delivery();
  TEST_ASSERT_EQUAL_UINT64(10, stats.created);
  TEST_ASSERT_EQUAL_UINT64(9, stats.arrived);
  TEST_ASSERT_EQUAL_UINT64(1, stats.duplicates);
  TEST_ASSERT_EQUAL_UINT64(5 * kMillisecond, stats.medianUs);
  TEST_ASSERT_EQUAL_UINT64(9 * kMillisecond, stats.p95Us);
  TEST_ASSERT_EQUAL_UINT64(9 * kMillisecond, stats.maxUs);
  TEST_ASSERT_EQUAL_FLOAT(1.0, metrics.freshShare(0, 9 * kMillisecond));
  TEST_ASSERT_EQUAL_FLOAT(0.0, metrics.freshShare(0, 8 * kMillisecond));
}

static void outputHasTreeAndCsv() {
  World world(1);
  addLine(world, 3);
  addLine(world, 1, 1, 50.0);
  world.powerOn(0);
  world.powerOn(1);
  world.powerOn(3);
  std::ostringstream tree;
  writeTree(world, 0, tree);
  TEST_ASSERT_EQUAL_STRING("0 (channel 1)\n  1 (channel 1)\n2 (no power)\n", tree.str().c_str());
  std::ostringstream orphan;
  world.powerOff(0);
  writeTree(world, 0, orphan);
  TEST_ASSERT_EQUAL_STRING("0 (no power)\n1 (no way to a root)\n2 (no power)\n",
                           orphan.str().c_str());

  std::ostringstream timeline;
  writeTimelineCsv(world, timeline);
  TEST_ASSERT_EQUAL_STRING(
      "time_ms,event,network,node,detail\n"
      "0.000,power_on,0,0,\n"
      "0.000,power_on,0,1,\n"
      "0.000,parent,0,1,0\n"
      "0.000,power_on,1,3,\n"
      "0.000,power_off,0,0,\n",
      timeline.str().c_str());

  // Every line must have as many commas as the header.
  std::ostringstream nodes;
  writeNodesCsv(world, nodes);
  std::istringstream lines(nodes.str());
  std::string line;
  int count = 0;
  std::ptrdiff_t commas = 0;
  while (std::getline(lines, line)) {
    const std::ptrdiff_t found = std::count(line.begin(), line.end(), ',');
    commas = count == 0 ? found : commas;
    TEST_ASSERT_TRUE(found == commas);
    ++count;
  }
  TEST_ASSERT_EQUAL(5, count);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(sameSeedGivesSameResult);
  RUN_TEST(restartLosesMemoryButNotStorage);
  RUN_TEST(radioFollowsTheInterface);
  RUN_TEST(otherNetworksDoNotWakeTheProgram);
  RUN_TEST(routerAndPowerSourceReachThePrograms);
  RUN_TEST(messagesReachTheRoot);
  RUN_TEST(movedNodeLosesItsParent);
  RUN_TEST(channelsAreCompared);
  RUN_TEST(treeIsChecked);
  RUN_TEST(deliveryIsCounted);
  RUN_TEST(outputHasTreeAndCsv);
  return UNITY_END();
}
