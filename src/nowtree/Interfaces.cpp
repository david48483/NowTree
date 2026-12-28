/**
 * @file
 * @brief The names of the log levels. It does not write any log.
 */
#include "Interfaces.h"

namespace nowtree {

const char* toString(LogLevel level) {
  switch (level) {
    case LogLevel::Error:
      return "error";
    case LogLevel::Warning:
      return "warning";
    case LogLevel::Info:
      return "info";
    case LogLevel::Debug:
      return "debug";
  }
  return "unknown";
}

}  // namespace nowtree
