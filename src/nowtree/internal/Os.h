/**
 * @file Os.h
 * @brief The small part of an operating system that the library needs.
 *
 * On a board it is FreeRTOS, see platform/FreeRtosOs.cpp. In the tests on a
 * computer it is the standard library, see sim/HostOs.cpp. This file only
 * describes it.
 *
 * Mutex and Signal keep their data inside the object. So making one never fails
 * and never takes memory from the heap.
 */
#pragma once

#include <cstddef>
#include <cstdint>

namespace nowtree {
namespace internal {

/// Timeout for Signal::take(): wait without a limit.
constexpr uint32_t kNoTimeout = UINT32_MAX;

/**
 * @brief Lets only one task at a time use some data.
 *
 * The same task must not lock it two times.
 */
class Mutex {
 public:
  /// Makes an unlocked mutex.
  Mutex();
  ~Mutex();
  Mutex(const Mutex&) = delete;             ///< Not allowed: tasks wait for this object.
  Mutex& operator=(const Mutex&) = delete;  ///< Not allowed: tasks wait for this object.
  Mutex(Mutex&&) = delete;                  ///< Not allowed: tasks wait for this object.
  Mutex& operator=(Mutex&&) = delete;       ///< Not allowed: tasks wait for this object.

  /// Waits until the mutex is free, and takes it.
  void lock();

  /// Gives the mutex back. Only the task that took it may do this.
  void unlock();

 private:
  alignas(8) uint8_t memory_[128];  ///< Data of the operating system.
  void* handle_;                    ///< Points to that data.
};

/**
 * @brief Holds a mutex until the end of a block.
 */
class Lock {
 public:
  /**
   * @brief Takes the mutex.
   * @param mutex  The mutex. It must live longer.
   */
  explicit Lock(Mutex& mutex) : mutex_(mutex) { mutex_.lock(); }
  ~Lock() { mutex_.unlock(); }
  Lock(const Lock&) = delete;             ///< Not allowed: it would unlock two times.
  Lock& operator=(const Lock&) = delete;  ///< Not allowed: it would unlock two times.
  Lock(Lock&&) = delete;                  ///< Not allowed: it would unlock two times.
  Lock& operator=(Lock&&) = delete;       ///< Not allowed: it would unlock two times.

 private:
  Mutex& mutex_;  ///< The mutex.
};

/**
 * @brief Wakes up a sleeping task.
 *
 * It remembers one give(). So a task that comes late does not miss it.
 */
class Signal {
 public:
  /// Makes a signal that was not given.
  Signal();
  ~Signal();
  Signal(const Signal&) = delete;             ///< Not allowed: tasks wait for this object.
  Signal& operator=(const Signal&) = delete;  ///< Not allowed: tasks wait for this object.
  Signal(Signal&&) = delete;                  ///< Not allowed: tasks wait for this object.
  Signal& operator=(Signal&&) = delete;       ///< Not allowed: tasks wait for this object.

  /// Wakes one task. If nobody waits, the next take() returns at once.
  void give();

  /**
   * @brief Sleeps until give() is called.
   * @param timeoutMs  Longest wait in milliseconds, or kNoTimeout.
   * @return true if give() was called, false if the time is over.
   */
  bool take(uint32_t timeoutMs);

 private:
  alignas(8) uint8_t memory_[128];  ///< Data of the operating system.
  void* handle_;                    ///< Points to that data.
};

/**
 * @brief How to start a task.
 */
struct TaskSettings {
  const char* name;         ///< Short name for debug tools. It must stay valid.
  uint32_t stackSizeBytes;  ///< Size of the stack.
  uint32_t priority;        ///< A higher number runs first.
  int8_t core;              ///< Processor core, or kAnyCore.
};

/**
 * @brief One function that runs next to the others.
 */
class Task {
 public:
  /// Makes an object without a running task.
  Task();
  ~Task() { join(); }
  Task(const Task&) = delete;             ///< Not allowed: the task points to this object.
  Task& operator=(const Task&) = delete;  ///< Not allowed: the task points to this object.
  Task(Task&&) = delete;                  ///< Not allowed: the task points to this object.
  Task& operator=(Task&&) = delete;       ///< Not allowed: the task points to this object.

  /**
   * @brief Starts the task. Call join() before the next start().
   * @param settings  Stack, priority and so on.
   * @param function  What the task does. The task ends when it returns.
   * @param argument  Given to the function.
   * @return false if there is not enough memory.
   */
  bool start(const TaskSettings& settings, void (*function)(void*), void* argument);

  /// Waits until the function returns, and frees the memory of the task.
  void join();

 private:
  /**
   * @brief The first function of the new task. It calls function_.
   * @param self  The Task object.
   */
  static void run(void* self);

  void (*function_)(void*);  ///< What the task does.
  void* argument_;           ///< Given to the function.
  void* handle_;             ///< The task, or null.
  Signal finished_;          ///< Given when the function returned.
};

/**
 * @brief Tells how many processor cores the board has.
 * @return 1 or more.
 */
uint8_t coreCount();

/**
 * @brief Gives the time of the operating system. It is only for waiting.
 * @return Milliseconds. The number starts again from 0 after 49 days.
 */
uint32_t osNowMs();

}  // namespace internal
}  // namespace nowtree
