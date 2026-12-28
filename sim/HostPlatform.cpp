/**
 * @file
 * @brief Implements the platform for tests on a computer.
 */
#include "HostPlatform.h"

#include <atomic>
#include <new>

#include "nowtree/internal/MeshCore.h"
#include "nowtree/internal/Os.h"
#include "nowtree/internal/Platform.h"

namespace nowtree {
namespace {

using internal::kNever;

/** Channel of the router, or 0. */
std::atomic<uint8_t> routerChannel(0);
/** Number of platforms that exist. */
std::atomic<int> platformCount(0);

/** Protects waitingHost. */
internal::Mutex& hostMutex() {
  static internal::Mutex mutex;
  return mutex;
}
/** Woken when the router changes, or null. */
internal::IPlatformHost* waitingHost = nullptr;

/** Time of a look and of a connection. The simulator uses about the same. */
const uint64_t kRouterMs = 150;

/** @brief Uses the parts of the test, and a router without a radio. */
class HostPlatform : public internal::IPlatform, public internal::IRouterLink {
 public:
  HostPlatform()
      : clock_(nullptr), work_(Work::Nothing), channel_(0), dueMs_(kNever), connected_(false) {
    ++platformCount;
  }
  ~HostPlatform() override { --platformCount; }
  HostPlatform(const HostPlatform&) = delete;
  HostPlatform& operator=(const HostPlatform&) = delete;
  HostPlatform(HostPlatform&&) = delete;
  HostPlatform& operator=(HostPlatform&&) = delete;

  Error begin(const CommonConfig& config, const WifiConfig* wifi, internal::IPlatformHost& host,
              internal::CoreParts& parts, internal::IRouterLink*& router) override {
    parts.radio = config.platform.radio;
    parts.storage = config.platform.storage;
    parts.crypto = config.platform.crypto;
    parts.clock = config.platform.clock;
    parts.random = config.platform.random;
    if (parts.radio == nullptr || parts.storage == nullptr || parts.crypto == nullptr ||
        parts.clock == nullptr || parts.random == nullptr) {
      return Error::NotSupported;  // A computer has no ESP-NOW.
    }
    clock_ = parts.clock;
    router = wifi == nullptr ? nullptr : this;
    if (wifi != nullptr) {
      const internal::Lock lock(hostMutex());
      waitingHost = &host;
    }
    return Error::Ok;
  }

  void end() override {
    const internal::Lock lock(hostMutex());
    waitingHost = nullptr;
  }

  bool heardOtherNetwork() override { return false; }

  void service(internal::MeshCore& core) override {
    if (connected_ && routerChannel != channel_) {
      connected_ = false;
      core.routerLost();
      return;
    }
    if (work_ == Work::Nothing || clock_->nowMs() < dueMs_) {
      return;
    }
    const Work work = work_;
    work_ = Work::Nothing;
    dueMs_ = kNever;
    const bool found = routerChannel == channel_;
    if (work == Work::Look) {
      core.routerLookDone(found);
    } else {
      connected_ = found;
      core.routerConnectDone(found);
    }
  }

  uint64_t nextServiceMs() const override { return dueMs_; }

  void lookOn(uint8_t channel) override { start(Work::Look, channel); }
  void connect(uint8_t channel) override { start(Work::Connect, channel); }
  void disconnect() override {
    work_ = Work::Nothing;
    dueMs_ = kNever;
    connected_ = false;
  }

 private:
  /** @brief What the router part does now. */
  enum class Work : uint8_t { Nothing, Look, Connect };

  /**
   * @brief Starts something that needs time.
   * @param work     What to do.
   * @param channel  On which channel.
   */
  void start(Work work, uint8_t channel) {
    work_ = work;
    channel_ = channel;
    dueMs_ = clock_->nowMs() + kRouterMs;
  }

  IClock* clock_;    ///< Tells the time.
  Work work_;        ///< What runs now.
  uint8_t channel_;  ///< Its channel.
  uint64_t dueMs_;   ///< When it is finished.
  bool connected_;   ///< True while the connection works.
};

}  // namespace

namespace sim {

void setHostRouter(uint8_t channel) {
  routerChannel = channel;
  const internal::Lock lock(hostMutex());
  if (waitingHost != nullptr) {
    waitingHost->wake();
  }
}

int hostPlatformCount() {
  return platformCount;
}

}  // namespace sim

namespace internal {

IPlatform* makePlatform() {
  return new (std::nothrow) HostPlatform;
}

}  // namespace internal
}  // namespace nowtree
