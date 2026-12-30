#include <catch2/catch_test_macros.hpp>

#include "logging.h"

// scribe::log only emits to the platform's log or stderr, so there is no return
// value to assert on. These smoke tests verify it accepts every log level and
// the default argument without crashing.
TEST_CASE("scribe::log emits without crashing for every level", "[logging]") {
  REQUIRE_NOTHROW(scribe::log("logging_test", "default level message"));
  REQUIRE_NOTHROW(
      scribe::log("logging_test", "info message", scribe::log_level::info));
  REQUIRE_NOTHROW(
      scribe::log("logging_test", "notice message", scribe::log_level::notice));
  REQUIRE_NOTHROW(
      scribe::log("logging_test", "debug message", scribe::log_level::debug));
  REQUIRE_NOTHROW(
      scribe::log("logging_test", "error message", scribe::log_level::error));
  REQUIRE_NOTHROW(
      scribe::log("logging_test", "fault message", scribe::log_level::fault));
}

TEST_CASE("scribe::log accepts a repeated component", "[logging]") {
  REQUIRE_NOTHROW(scribe::log("repeated_component", "first message"));
  REQUIRE_NOTHROW(scribe::log("repeated_component", "second message"));
}
