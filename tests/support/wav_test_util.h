/// wav_test_util.h
/// Helpers for tests that write a WAV file and inspect the result.

#ifndef WAV_TEST_UTIL_H
#define WAV_TEST_UTIL_H

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <system_error>
#include <vector>

#include "wav_header.h"

/// A temp directory that is removed when the guard goes out of scope.
struct temp_dir_guard {
  std::filesystem::path path;

  explicit temp_dir_guard()
      : path(std::filesystem::temp_directory_path() /
             ("scribe_test_" + std::to_string(std::random_device{}()))) {
    std::filesystem::create_directories(path);
  }

  ~temp_dir_guard() {
    std::error_code ignored;
    std::filesystem::remove_all(path, ignored);
  }

  temp_dir_guard(const temp_dir_guard &) = delete;
  temp_dir_guard &operator=(const temp_dir_guard &) = delete;
};

/// A path in the temp directory that is removed when the guard goes out of
/// scope. Give each test its own filename so tests stay independent.
struct temp_file_guard {
  std::filesystem::path path;

  explicit temp_file_guard(const std::string &filename)
      : path(std::filesystem::temp_directory_path() / filename) {
    std::filesystem::remove(path);
  }

  ~temp_file_guard() {
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
  }
};

struct wav_contents {
  bool ok = false;
  scribe::wav_header header;
  std::vector<float> samples;
};

/// Read a float WAV file written by the audio engine.
inline wav_contents read_wav(const std::filesystem::path &path) {
  wav_contents contents;
  std::ifstream in(path, std::ios::binary);
  if (!in.read(reinterpret_cast<char *>(&contents.header),
               sizeof(scribe::wav_header))) {
    return contents;
  }
  contents.samples.resize(contents.header.sub_chunk2_size / sizeof(float));
  in.read(
      reinterpret_cast<char *>(contents.samples.data()),
      static_cast<std::streamsize>(contents.samples.size() * sizeof(float)));
  contents.ok = static_cast<bool>(in);
  return contents;
}

#endif // WAV_TEST_UTIL_H
