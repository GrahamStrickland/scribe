#include "logging.h"
#ifdef __APPLE__
#include "macos_logging.h"
#endif // __APPLE__

#include <cstdio>
#include <string>
#include <unistd.h>

namespace {
// Human-readable name and ANSI color used when mirroring a log type to stderr.
struct stderr_style {
  const char *name;
  const char *color; // ANSI SGR sequence, or "" for the terminal default
};

stderr_style style_for_level(scribe::log_level level) {
  switch (level) {
  case scribe::log_level::debug:
    return {"debug", "\033[90m"}; // gray
  case scribe::log_level::info:
    return {"info", "\033[36m"}; // cyan
  case scribe::log_level::error:
    return {"error", "\033[93m"}; // yellow
  case scribe::log_level::fault:
    return {"fault", "\033[91m"}; // bright red
  case scribe::log_level::notice:
    return {"notice", ""};
  default:
    return {"unknown", ""};
  }
}

void ansi_color_log(const std::string_view component,
                    const std::string_view message, int message_length,
                    scribe::log_level level) noexcept {
  // ANSI colors are only emitted when stderr is an interactive
  // terminal, so redirected logs stay free of escape codes.
  const stderr_style style = style_for_level(level);
  const bool tty = isatty(fileno(stderr)) != 0;
  fprintf(
      stderr, "%s[%s] [%.*s] %.*s%s\n", tty ? style.color : "", style.name,
      static_cast<int>(component.size()), component.data(), message_length,
      message
          .data(), // NOLINT(bugprone-suspicious-stringview-data-usage,-warnings-as-errors)
      tty ? "\033[0m" : "");
}
} // end namespace

namespace scribe {
void log(const std::string_view component, const std::string_view message,
         log_level level) noexcept {
  const int length = static_cast<int>(message.size());

  // Debug builds also mirror to stderr, since os_log does not write to the
  // terminal. Other platforms always log to stderr.
#if defined(SCRIBE_LOG_STDERR) || !defined(__APPLE__)
  bool write_stderr = true;
#else
  bool write_stderr = false;
#endif // defined(SCRIBE_LOG_STDERR) || !defined(__APPLE__)

#ifdef __APPLE__
  try {
    os_log_with_type(
        log_for_component(std::string(component)), macos_log_type(level),
        "%{public}.*s", length,
        message
            .data()); // NOLINT(bugprone-suspicious-stringview-data-usage,-warnings-as-errors)
  } catch (...) {
    write_stderr = true;
  }
#endif // __APPLE__

  if (write_stderr) {
    ansi_color_log(component, message, length, level);
  }
}
} // end namespace scribe
