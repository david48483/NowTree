/**
 * @file
 * @brief Tasks, mutexes and signals of the library, made with the C++ standard
 * library. Only tests on a computer use it.
 */
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <new>
#include <thread>

#include "HostPlatform.h"
#include "nowtree/internal/Os.h"

namespace nowtree {
namespace {

/** How many times faster than real time the tasks wait. */
std::atomic<uint32_t> speed(1);

/** The parts of a signal. */
struct HostSignal {
  std::mutex mutex;                ///< Protects given.
  std::condition_variable wakeUp;  ///< Wakes the waiting tasks.
  bool given = false;              ///< True after give().
};

/**
 * @brief Gives the time since the program started.
 * @return Microseconds of real time.
 */
int64_t realUs() {
  static const std::chrono::steady_clock::time_point kStart = std::chrono::steady_clock::now();
  return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() -
                                                               kStart)
      .count();
}

}  // namespace

namespace sim {

void setHostSpeed(uint32_t factor) {
  speed = factor;
}

uint64_t hostNowMs() {
  return static_cast<uint64_t>(realUs()) * speed / 1000U;
}

}  // namespace sim

namespace internal {

Mutex::Mutex() : memory_(), handle_(nullptr) {
  static_assert(sizeof(std::mutex) <= sizeof(memory_), "Make memory_ larger.");
  handle_ = new (memory_) std::mutex;
}

Mutex::~Mutex() {
  static_cast<std::mutex*>(handle_)->~mutex();
}

void Mutex::lock() {
  static_cast<std::mutex*>(handle_)->lock();
}

void Mutex::unlock() {
  static_cast<std::mutex*>(handle_)->unlock();
}

Signal::Signal() : memory_(), handle_(nullptr) {
  static_assert(sizeof(HostSignal) <= sizeof(memory_), "Make memory_ larger.");
  handle_ = new (memory_) HostSignal;
}

Signal::~Signal() {
  static_cast<HostSignal*>(handle_)->~HostSignal();
}

void Signal::give() {
  HostSignal& signal = *static_cast<HostSignal*>(handle_);
  const std::lock_guard<std::mutex> lock(signal.mutex);
  signal.given = true;
  signal.wakeUp.notify_one();
}

bool Signal::take(uint32_t timeoutMs) {
  HostSignal& signal = *static_cast<HostSignal*>(handle_);
  std::unique_lock<std::mutex> lock(signal.mutex);
  if (timeoutMs == kNoTimeout) {
    signal.wakeUp.wait(lock, [&signal] { return signal.given; });
  } else {
    // wait_until with the system clock, because ThreadSanitizer does not know
    // the function that wait_for uses.
    const std::chrono::microseconds wait(static_cast<int64_t>(timeoutMs) * 1000 / speed);
    signal.wakeUp.wait_until(lock, std::chrono::system_clock::now() + wait,
                             [&signal] { return signal.given; });
  }
  const bool given = signal.given;
  signal.given = false;
  return given;
}

Task::Task() : function_(nullptr), argument_(nullptr), handle_(nullptr) {}

void Task::run(void* self) {
  Task* task = static_cast<Task*>(self);
  task->function_(task->argument_);
}

bool Task::start(const TaskSettings& settings, void (*function)(void*), void* argument) {
  static_cast<void>(settings);
  function_ = function;
  argument_ = argument;
  handle_ = new std::thread(&Task::run, this);
  return true;
}

void Task::join() {
  std::thread* thread = static_cast<std::thread*>(handle_);
  if (thread != nullptr) {
    thread->join();
    delete thread;
    handle_ = nullptr;
  }
}

uint8_t coreCount() {
  return 1;
}

uint32_t osNowMs() {
  return static_cast<uint32_t>(sim::hostNowMs());
}

}  // namespace internal
}  // namespace nowtree
