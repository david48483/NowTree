/**
 * @file FreeRtosOs.cpp
 * @brief Tasks, mutexes and signals of the library, made with FreeRTOS.
 */
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "../Config.h"
#include "../internal/Os.h"

namespace nowtree {
namespace internal {
namespace {

/**
 * @brief Turns milliseconds into ticks, rounded up.
 *
 * pdMS_TO_TICKS() is wrong for more than 71 minutes, because it uses 32 bits.
 *
 * @param timeoutMs  Milliseconds, or kNoTimeout.
 * @return The ticks.
 */
TickType_t toTicks(uint32_t timeoutMs) {
  if (timeoutMs == kNoTimeout) {
    return portMAX_DELAY;
  }
  const uint64_t ticks = (static_cast<uint64_t>(timeoutMs) * configTICK_RATE_HZ + 999U) / 1000U;
  return ticks < portMAX_DELAY ? static_cast<TickType_t>(ticks) : portMAX_DELAY - 1;
}

/**
 * @brief Gives a handle its FreeRTOS type back.
 * @param handle  Handle of a mutex or signal.
 * @return The same handle.
 */
SemaphoreHandle_t semaphore(void* handle) {
  return static_cast<SemaphoreHandle_t>(handle);
}

}  // namespace

Mutex::Mutex() : memory_(), handle_(nullptr) {
  static_assert(sizeof(StaticSemaphore_t) <= sizeof(memory_), "Make memory_ larger.");
  handle_ = xSemaphoreCreateMutexStatic(reinterpret_cast<StaticSemaphore_t*>(memory_));
}

Mutex::~Mutex() {
  vSemaphoreDelete(semaphore(handle_));
}

void Mutex::lock() {
  static_cast<void>(xSemaphoreTake(semaphore(handle_), portMAX_DELAY));
}

void Mutex::unlock() {
  static_cast<void>(xSemaphoreGive(semaphore(handle_)));
}

Signal::Signal() : memory_(), handle_(nullptr) {
  static_assert(sizeof(StaticSemaphore_t) <= sizeof(memory_), "Make memory_ larger.");
  handle_ = xSemaphoreCreateBinaryStatic(reinterpret_cast<StaticSemaphore_t*>(memory_));
}

Signal::~Signal() {
  vSemaphoreDelete(semaphore(handle_));
}

void Signal::give() {
  static_cast<void>(xSemaphoreGive(semaphore(handle_)));
}

bool Signal::take(uint32_t timeoutMs) {
  return xSemaphoreTake(semaphore(handle_), toTicks(timeoutMs)) == pdTRUE;
}

Task::Task() : function_(nullptr), argument_(nullptr), handle_(nullptr) {}

void Task::run(void* self) {
  Task* task = static_cast<Task*>(self);
  task->function_(task->argument_);
  task->finished_.give();
  // join() deletes the task. A task that deletes itself leaves its stack to the
  // idle task, and that can be much later.
  while (true) {
    vTaskSuspend(nullptr);
  }
}

bool Task::start(const TaskSettings& settings, void (*function)(void*), void* argument) {
  function_ = function;
  argument_ = argument;
  TaskHandle_t task = nullptr;
  const BaseType_t core = settings.core == kAnyCore ? tskNO_AFFINITY : settings.core;
  if (xTaskCreatePinnedToCore(&Task::run, settings.name, settings.stackSizeBytes, this,
                              settings.priority, &task, core) != pdPASS) {
    return false;
  }
  handle_ = task;
  return true;
}

void Task::join() {
  if (handle_ == nullptr) {
    return;
  }
  const TaskHandle_t task = static_cast<TaskHandle_t>(handle_);
  static_cast<void>(finished_.take(kNoTimeout));
  while (eTaskGetState(task) != eSuspended) {
    vTaskDelay(1);
  }
  vTaskDelete(task);
  handle_ = nullptr;
}

uint8_t coreCount() {
  return portNUM_PROCESSORS;
}

uint32_t osNowMs() {
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

}  // namespace internal
}  // namespace nowtree
