#include <filesystem>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "wav_writer.h"
#include "wav_header.h"
#include "wav_test_util.h"

namespace fs = std::filesystem;

TEST_CASE("wav_writer opens files correctly with placeholder header",
          "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w;
  std::string error_msg;
  auto path = dir.path / "open.wav";
  REQUIRE(w.open(path, 48000, 2, error_msg));

  REQUIRE(error_msg.empty());
  REQUIRE(!w.file_name().empty());
  REQUIRE(w.bytes_written() == 44);
}

TEST_CASE("wav_writer creates temporary files for streaming", "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w;
  std::string error_msg;
  auto path = dir.path / "create.wav";
  REQUIRE(w.open(path, 48000, 2, error_msg));

  REQUIRE(error_msg.empty());
  REQUIRE(fs::equivalent(fs::path(w.file_name()).parent_path(),
                         fs::temp_directory_path()));
}

TEST_CASE("wav_writer fails when size limit is hit", "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{44 + sizeof(float) * 2};
  std::string error_msg;
  auto path = dir.path / "limit.wav";
  REQUIRE(w.open(path, 48000, 2, error_msg));

  const std::vector<float> samples = {0.1f, 0.2f, 0.3f};
  REQUIRE(w.append(samples.data(), 2, error_msg));
  REQUIRE(!w.append(samples.data(), 3, error_msg));
  REQUIRE(!error_msg.empty());
}

TEST_CASE("wav_writer does not wrap at size limit", "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{44 + sizeof(float) * 2};
  std::string error_msg;
  auto path = dir.path / "nowrap.wav";
  REQUIRE(w.open(path, 48000, 2, error_msg));

  const std::vector<float> samples = {0.1f, 0.2f};
  REQUIRE(w.append(samples.data(), 2, error_msg));
  REQUIRE(error_msg.empty());

  const std::vector<float> more_samples = {0.3f, 0.4f};
  REQUIRE(!w.append(more_samples.data(), 2, error_msg));
  REQUIRE(!error_msg.empty());

  auto tmp_path = fs::path(w.file_name());
  REQUIRE(w.finalize(error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(!fs::exists(tmp_path));
  REQUIRE(fs::exists(path));

  const auto contents = read_wav(path);
  REQUIRE(contents.ok);
  REQUIRE(contents.samples == samples);
  REQUIRE(contents.header.sub_chunk2_size == samples.size() * sizeof(float));
  REQUIRE(fs::file_size(path) ==
          sizeof(scribe::wav_header) + samples.size() * sizeof(float));
}

TEST_CASE("wav_writer replaces header and renames files correctly on finalize",
          "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{44 + sizeof(float) * 2};
  std::string error_msg;
  auto path = dir.path / "finalize.wav";
  REQUIRE(w.open(path, 48000, 2, error_msg));
  REQUIRE(error_msg.empty());

  const std::vector<float> samples = {0.1f, 0.2f};
  REQUIRE(w.append(samples.data(), 2, error_msg));
  REQUIRE(error_msg.empty());

  auto tmp_path = fs::path(w.file_name());
  const auto initial_contents = read_wav(tmp_path);
  REQUIRE(w.finalize(error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(!fs::exists(tmp_path));
  REQUIRE(fs::exists(path));

  const auto final_contents = read_wav(path);
  REQUIRE(initial_contents.ok);
  REQUIRE(final_contents.ok);
  REQUIRE(initial_contents.samples != samples);
  REQUIRE(final_contents.samples == samples);
  REQUIRE(final_contents.header.sample_rate == 48000);
  REQUIRE(final_contents.header.num_channels == 2);
  REQUIRE(final_contents.header.sub_chunk2_size == 2 * sizeof(float));
}
