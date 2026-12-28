/**
 * @file usage.cpp
 * @brief Uses the public interface like a real program.
 *
 * tools/check_headers.py compiles this file but does not link or run it. This
 * way the interface is checked even for functions that are not written yet.
 */
#include <NowTree.h>

namespace {

void useNode() {
  nowtree::NodeConfig config;
  config.network.name = "home";
  config.network.password = "example-password";
  config.groups = nowtree::group(2) | nowtree::group(7);

  nowtree::Node node;
  node.onCommand([](const nowtree::Command& c) { (void)c.data; });
  const nowtree::Error error = node.begin(config);
  if (error != nowtree::Error::Ok) {
    (void)nowtree::toString(error);
  }
  const uint8_t status = 1;
  node.setStatus(&status, sizeof(status));
  node.setPowerSource(nowtree::PowerSource::Battery);

  nowtree::Command command;
  while (node.receive(command, 0)) {
    (void)command.size;
  }
  nowtree::DiagnosticEvent events[nowtree::kHistorySize];
  (void)node.address();
  (void)node.history(events, nowtree::kHistorySize);
}

void useRoot(const nowtree::MacAddress& id) {
  nowtree::RootConfig config;
  config.network.name = "home";
  config.network.password = "example-password";
  config.wifi.ssid = "router";
  config.wifi.password = "example-wifi";
  config.roundInterval = nowtree::Round::Seconds10;

  nowtree::Root root;
  root.onStatus([](const nowtree::StatusEvent& e) { (void)e.from, (void)e.data, (void)e.size; });
  root.onNodeState([](const nowtree::NodeEvent& e) { (void)e.id, (void)e.online; });
  root.begin(config);
  const uint8_t data[] = {1, 2};
  root.send(id, data, sizeof(data), [](nowtree::Delivery result) { (void)result; });
  root.sendToGroups(nowtree::group(2), data, sizeof(data),
                    [](const nowtree::GroupDelivery& d) { (void)d.acknowledged; });

  nowtree::StatusEvent event;
  while (root.receive(event, nowtree::kWaitForever)) {
    (void)event.size;
  }
  nowtree::TopologyEntry nodes[4];
  (void)root.topology(nodes, 4);
}

}  // namespace

int main() {
  useNode();
  useRoot(nowtree::MacAddress{});
  return 0;
}
