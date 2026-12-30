/// logging.h
/// Logging utility for Scribe.
///
/// Provides a simple logging interface that can be used throughout the scribe
/// application to log messages with different severity levels
#ifndef LOG_UTIL_H
#define LOG_UTIL_H

#include <string_view>

namespace scribe {
/// Specified severity level for log messages used with scribe::log.
enum class log_level { debug, info, notice, error, fault };

/// Log a message with a specified severity level.
///
/// This function provides a consistent way to log messages across the
/// application. It can be used for debugging, error reporting, and general
/// status updates. Messages are grouped by component under the "com.scribe"
/// subsystem.
///
/// The type is a `log_level`, which both controls how the terminal renders
/// the message and lets the compiler reject invalid levels:
///   - `fault`    serious fault (red highlight)
///   - `error`    error (yellow highlight)
///   - `notice`   general message; persisted and shown by default
///   - `info`     informational, only captured while streaming
///   - `debug`    debug, only captured when debug logging is
///   enabled
///
/// In debug builds (or when the CMake option SCRIBE_LOG_STDERR is set) messages
/// are additionally mirrored to stderr on macOS, since os_log does not write to
/// the terminal on its own. On other platforms messages always go to stderr.
///
/// @param component The application component generating the log
///
/// @param message The message to log
///
/// @param level The severity level of the message (default:
/// log_level::notice)
///
/// Example usage:
///   scribe::log("AudioCapture", "Starting audio capture");
///   scribe::log("AudioCapture", "Failed to initialize device",
///              log_level::error);
void log(const std::string_view component, const std::string_view message,
         log_level level = log_level::notice) noexcept;
} // end namespace scribe
#endif // LOG_UTIL_H
