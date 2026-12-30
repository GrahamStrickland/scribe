#include <catch2/catch_test_macros.hpp>

#include "logging.h"
#include "macos_logging.h"

TEST_CASE("macos_log_type maps every level to its os_log type", "[logging]") {
  CHECK(scribe::macos_log_type(scribe::log_level::debug) == OS_LOG_TYPE_DEBUG);
  CHECK(scribe::macos_log_type(scribe::log_level::info) == OS_LOG_TYPE_INFO);
  CHECK(scribe::macos_log_type(scribe::log_level::notice) ==
        OS_LOG_TYPE_DEFAULT);
  CHECK(scribe::macos_log_type(scribe::log_level::error) == OS_LOG_TYPE_ERROR);
  CHECK(scribe::macos_log_type(scribe::log_level::fault) == OS_LOG_TYPE_FAULT);
}

TEST_CASE("log_for_component reuses the log object for a repeated component",
          "[logging]") {
  const os_log_t first = scribe::log_for_component("repeated_component");
  CHECK(scribe::log_for_component("repeated_component") == first);
  CHECK(scribe::log_for_component("other_component") != first);
}
