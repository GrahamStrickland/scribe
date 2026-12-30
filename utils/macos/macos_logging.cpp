#ifdef __APPLE__

#include <mutex>
#include <string>
#include <unordered_map>

#include "logging.h"
#include "macos_logging.h"

namespace scribe {
// Returns a process-lifetime os_log object for the given component, creating it
// on first use. Console groups messages by category, so each component gets its
// own log object. The objects are intentionally never released: there is a
// small, fixed set of components and they live for the life of the process.
os_log_t log_for_component(const std::string &component) {
  static std::mutex mutex;
  static std::unordered_map<std::string, os_log_t> logs;

  std::lock_guard<std::mutex> guard(mutex);
  auto it = logs.find(component);
  if (it == logs.end()) {
    it = logs.emplace(component, os_log_create("com.scribe", component.c_str()))
             .first;
  }
  return it->second;
}

os_log_type_t macos_log_type(log_level level) {
  switch (level) {
  case log_level::debug:
    return OS_LOG_TYPE_DEBUG;
  case log_level::info:
    return OS_LOG_TYPE_INFO;
  case log_level::error:
    return OS_LOG_TYPE_ERROR;
  case log_level::fault:
    return OS_LOG_TYPE_FAULT;
  case log_level::notice:
  default:
    return OS_LOG_TYPE_DEFAULT;
  }
}
} // end namespace scribe

#endif // __APPLE__
