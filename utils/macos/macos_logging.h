#ifndef MACOS_LOGGING_H
#define MACOS_LOGGING_H

#ifdef __APPLE__

#include <string>

#include <os/log.h>

namespace scribe {
enum class log_level;

os_log_t log_for_component(const std::string &component);
os_log_type_t macos_log_type(log_level level);
} // end namespace scribe

#endif // __APPLE__

#endif // MACOS_LOGGING_H
