#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "wav_header.h"
#include "wav_test_util.h"
#include "wav_writer.h"

namespace fs = std::filesystem;

TEST_CASE("wav_writer opens files correctly with placeholder header",
          "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{dir.path};
  std::string error_msg;
  REQUIRE(w.open(48000, 2, error_msg));

  REQUIRE(error_msg.empty());
  REQUIRE_FALSE(w.temp_path().empty());
  REQUIRE(w.bytes_written() == 44);

  const auto path = fs::path(w.temp_path());
  auto contents = read_wav(path);
  REQUIRE(contents.ok);
  REQUIRE(contents.samples.empty());
  REQUIRE(contents.header.chunk_size == 36);
  REQUIRE(contents.header.num_channels == 2);
  REQUIRE(contents.header.sample_rate == 48000);
  REQUIRE(contents.header.byte_rate == 48000 * 2 * (32 / 8));
  REQUIRE(contents.header.block_align == 2 * (32 / 8));
  REQUIRE(contents.header.sub_chunk2_size == 0);
}

TEST_CASE("wav_writer refuses to open twice", "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{dir.path};
  std::string error_msg;
  REQUIRE(w.open(48000, 2, error_msg));

  REQUIRE(error_msg.empty());
  REQUIRE_FALSE(w.temp_path().empty());
  REQUIRE(w.bytes_written() == 44);

  REQUIRE_FALSE(w.open(48000, 2, error_msg));
  REQUIRE_FALSE(error_msg.empty());
}

TEST_CASE("wav_writer creates temporary files for streaming", "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{dir.path};
  std::string error_msg;
  REQUIRE(w.open(48000, 2, error_msg));

  REQUIRE(error_msg.empty());
  REQUIRE(fs::equivalent(fs::path(w.temp_path()).parent_path(), dir.path));
}

TEST_CASE(
    "wav_writer fails with a message when temporary file can't be created",
    "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{fs::path("non-existent-path")};
  std::string error_msg;

  REQUIRE_FALSE(w.open(48000, 2, error_msg));
  REQUIRE_FALSE(error_msg.empty());
}

TEST_CASE("wav_writer does not append before opening or after finalizing",
          "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{dir.path};
  std::string error_msg;

  const std::vector<float> samples = {0.1f, 0.2f, 0.3f};
  REQUIRE_FALSE(w.append(samples.data(), 3, error_msg));
  REQUIRE_FALSE(error_msg.empty());

  REQUIRE(w.open(48000, 2, error_msg));

  REQUIRE(error_msg.empty());
  REQUIRE_FALSE(w.temp_path().empty());
  REQUIRE(w.bytes_written() == 44);

  REQUIRE(w.append(samples.data(), 3, error_msg));
  REQUIRE(error_msg.empty());

  REQUIRE(w.finalize(error_msg));
  REQUIRE(error_msg.empty());

  REQUIRE_FALSE(w.append(samples.data(), 3, error_msg));
  REQUIRE_FALSE(error_msg.empty());
}

TEST_CASE("wav_writer refuses an append of 2^32 bytes", "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{dir.path};
  std::string error_msg;
  REQUIRE(w.open(48000, 2, error_msg));

  const auto sample = 0.1f;
  const auto count = std::size_t{1} << 30;

  REQUIRE_FALSE(w.append(&sample, count, error_msg));
  REQUIRE_FALSE(error_msg.empty());
  REQUIRE(w.bytes_written() == sizeof(scribe::wav_header));
}

TEST_CASE("wav_writer clamps the size limit to 2^32 bytes", "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{fs::temp_directory_path(), (std::size_t{1} << 32) + 1};
  std::string error_msg;
  REQUIRE(w.open(48000, 2, error_msg));

  const auto sample = 0.1f;
  const auto count = std::size_t{1} << 30;

  REQUIRE_FALSE(w.append(&sample, count, error_msg));
  REQUIRE_FALSE(error_msg.empty());
  REQUIRE(w.bytes_written() == sizeof(scribe::wav_header));
}

TEST_CASE("wav_writer keeps the payload across many appends", "[wav_writer]") {
  temp_dir_guard dir;
  const auto path = dir.path / "many.wav";
  scribe::wav_writer w{dir.path};
  std::string error_msg;
  REQUIRE(w.open(48000, 2, error_msg));

  std::vector<float> expected;
  for (int block = 0; block < 200; ++block) {
    const std::vector<float> samples(512, static_cast<float>(block));
    REQUIRE(w.append(samples.data(), samples.size(), error_msg));
    expected.insert(expected.end(), samples.begin(), samples.end());
  }
  REQUIRE(w.finalize(error_msg));
  REQUIRE(w.save_to(path, error_msg));

  const auto contents = read_wav(path);
  REQUIRE(contents.ok);
  REQUIRE(contents.samples == expected);
}

TEST_CASE("wav_writer fails when size limit is hit", "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{fs::temp_directory_path(), 44 + sizeof(float) * 2};
  std::string error_msg;
  REQUIRE(w.open(48000, 2, error_msg));

  const std::vector<float> samples = {0.1f, 0.2f, 0.3f};
  REQUIRE(w.append(samples.data(), 2, error_msg));
  REQUIRE_FALSE(w.append(samples.data(), 3, error_msg));
  REQUIRE_FALSE(error_msg.empty());
}

TEST_CASE("wav_writer does not wrap at size limit", "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{fs::temp_directory_path(), 44 + sizeof(float) * 2};
  std::string error_msg;
  const auto path = dir.path / "nowrap.wav";
  REQUIRE(w.open(48000, 2, error_msg));

  const std::vector<float> samples = {0.1f, 0.2f};
  REQUIRE(w.append(samples.data(), 2, error_msg));
  REQUIRE(error_msg.empty());

  const std::vector<float> more_samples = {0.3f, 0.4f};
  REQUIRE_FALSE(w.append(more_samples.data(), 2, error_msg));
  REQUIRE_FALSE(error_msg.empty());

  const auto tmp_path = fs::path(w.temp_path());
  REQUIRE(w.finalize(error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(w.save_to(path, error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE_FALSE(fs::exists(tmp_path));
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
  scribe::wav_writer w{fs::temp_directory_path(), 44 + sizeof(float) * 2};
  std::string error_msg;
  const auto path = dir.path / "replace.wav";
  REQUIRE(w.open(48000, 2, error_msg));
  REQUIRE(error_msg.empty());

  const std::vector<float> samples = {0.1f, 0.2f};
  REQUIRE(w.append(samples.data(), 2, error_msg));
  REQUIRE(error_msg.empty());

  const auto tmp_path = fs::path(w.temp_path());
  REQUIRE(w.finalize(error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(w.save_to(path, error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE_FALSE(fs::exists(tmp_path));
  REQUIRE(fs::exists(path));
}

TEST_CASE(
    "wav_writer saves multiple sample-rate/channel combinations correctly",
    "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{fs::temp_directory_path(), 44 + sizeof(float) * 2};
  std::string error_msg;
  auto path = dir.path / "finalize.wav";

  // First format
  REQUIRE(w.open(48000, 2, error_msg));
  REQUIRE(error_msg.empty());

  const std::vector<float> samples = {0.1f, 0.2f};
  REQUIRE(w.append(samples.data(), 2, error_msg));
  REQUIRE(error_msg.empty());

  auto tmp_path = fs::path(w.temp_path());
  auto initial_contents = read_wav(tmp_path);
  REQUIRE(w.finalize(error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(w.save_to(path, error_msg));
  REQUIRE(error_msg.empty());

  auto final_contents = read_wav(path);
  REQUIRE(initial_contents.ok);
  REQUIRE(final_contents.ok);
  REQUIRE(initial_contents.samples != samples);
  REQUIRE(final_contents.samples == samples);
  REQUIRE(final_contents.header.chunk_size == 36 + 2 * sizeof(float));
  REQUIRE(final_contents.header.num_channels == 2);
  REQUIRE(final_contents.header.sample_rate == 48000);
  REQUIRE(final_contents.header.byte_rate == 48000 * 2 * (32 / 8));
  REQUIRE(final_contents.header.block_align == 2 * (32 / 8));
  REQUIRE(final_contents.header.sub_chunk2_size == 2 * sizeof(float));

  // Second format
  path = dir.path / "finalize2.wav";
  REQUIRE(w.open(41000, 4, error_msg));
  REQUIRE(error_msg.empty());

  REQUIRE(w.append(samples.data(), 2, error_msg));
  REQUIRE(error_msg.empty());

  tmp_path = fs::path(w.temp_path());
  initial_contents = read_wav(tmp_path);
  REQUIRE(w.finalize(error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(w.save_to(path, error_msg));
  REQUIRE(error_msg.empty());

  final_contents = read_wav(path);
  REQUIRE(initial_contents.ok);
  REQUIRE(final_contents.ok);
  REQUIRE(initial_contents.samples != samples);
  REQUIRE(final_contents.samples == samples);
  REQUIRE(final_contents.header.chunk_size == 36 + 2 * sizeof(float));
  REQUIRE(final_contents.header.num_channels == 4);
  REQUIRE(final_contents.header.sample_rate == 41000);
  REQUIRE(final_contents.header.byte_rate == 41000 * 4 * (32 / 8));
  REQUIRE(final_contents.header.block_align == 4 * (32 / 8));
  REQUIRE(final_contents.header.sub_chunk2_size == 2 * sizeof(float));
}

TEST_CASE("wav_writer finalizes an empty WAV file correctly", "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{dir.path};
  std::string error_msg;
  const auto path = dir.path / "empty.wav";

  REQUIRE(w.open(48000, 2, error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(w.finalize(error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(w.save_to(path, error_msg));
  REQUIRE(error_msg.empty());

  const auto contents = read_wav(path);
  REQUIRE(contents.ok);
  REQUIRE(contents.header.chunk_size == 36);
  REQUIRE(contents.header.num_channels == 2);
  REQUIRE(contents.header.sample_rate == 48000);
  REQUIRE(contents.header.byte_rate == 48000 * 2 * (32 / 8));
  REQUIRE(contents.header.block_align == 2 * (32 / 8));
  REQUIRE(contents.header.sub_chunk2_size == 0);
}

TEST_CASE("wav_writer replaces an existing destination file", "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{dir.path};
  std::string error_msg;
  const auto path = dir.path / "replace.wav";

  std::ofstream os;
  os.open(path, std::ios::binary | std::ios::trunc);
  os << "some text\n";
  os.close();

  REQUIRE(w.open(48000, 2, error_msg));
  REQUIRE(error_msg.empty());

  const std::vector<float> samples = {0.1f, 0.2f};
  REQUIRE(w.append(samples.data(), 2, error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(w.finalize(error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(w.save_to(path, error_msg));
  REQUIRE(error_msg.empty());

  const auto contents = read_wav(path);
  REQUIRE(contents.ok);
}

TEST_CASE("wav_writer saves the same filename in different directories",
          "[wav_writer]") {
  temp_dir_guard dir;
  fs::create_directories(dir.path / "writer1");
  fs::create_directories(dir.path / "writer2");

  // First writer
  scribe::wav_writer w1;
  std::string error_msg;
  const auto p1 = dir.path / "writer1" / "same.wav";

  REQUIRE(w1.open(48000, 2, error_msg));
  REQUIRE(error_msg.empty());
  const std::vector<float> samples = {0.1f, 0.2f};
  REQUIRE(w1.append(samples.data(), 2, error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(w1.finalize(error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(w1.save_to(p1, error_msg));
  REQUIRE(error_msg.empty());

  const auto c1 = read_wav(p1);
  REQUIRE(c1.ok);

  // Second writer
  scribe::wav_writer w2;
  const auto p2 = dir.path / "writer2" / "same.wav";
  REQUIRE(w2.open(48000, 2, error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(w2.append(samples.data(), 2, error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(w2.finalize(error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(w2.save_to(p2, error_msg));
  REQUIRE(error_msg.empty());

  const auto c2 = read_wav(p2);
  REQUIRE(c2.ok);
}

TEST_CASE("wav_writer fails to save to a missing directory", "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{dir.path};
  std::string error_msg;
  const auto path = dir.path / "non-existent" / "file.wav";

  REQUIRE(w.open(48000, 2, error_msg));
  REQUIRE(error_msg.empty());

  const std::vector<float> samples = {0.1f, 0.2f};
  REQUIRE(w.append(samples.data(), 2, error_msg));
  REQUIRE(error_msg.empty());

  const auto tmp_path = fs::path(w.temp_path());
  REQUIRE(w.finalize(error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE_FALSE(w.save_to(path, error_msg));
  REQUIRE_FALSE(error_msg.empty());
  REQUIRE(fs::exists(tmp_path));
  REQUIRE_FALSE(fs::exists(path));
}

TEST_CASE("wav_writer closes temporary file when destroyed", "[wav_writer]") {
  temp_dir_guard dir;
  std::unique_ptr<scribe::wav_writer> w =
      std::make_unique<scribe::wav_writer>(dir.path);
  std::string error_msg;

  REQUIRE(w->open(48000, 2, error_msg));
  REQUIRE(error_msg.empty());

  const std::vector<float> samples = {0.1f, 0.2f};
  REQUIRE(w->append(samples.data(), 2, error_msg));
  REQUIRE(error_msg.empty());

  const auto tmp_path = fs::path(w->temp_path());
  w.reset();

  const auto contents = read_wav(tmp_path);
  REQUIRE(contents.ok);
  REQUIRE(contents.samples.empty());
  REQUIRE(contents.header.chunk_size == 36);
  REQUIRE(contents.header.num_channels == 2);
  REQUIRE(contents.header.sample_rate == 48000);
  REQUIRE(contents.header.byte_rate == 48000 * 2 * (32 / 8));
  REQUIRE(contents.header.block_align == 2 * (32 / 8));
  REQUIRE(contents.header.sub_chunk2_size == 0);
}

TEST_CASE("wav_writer discards temporary files correctly", "[wav_writer]") {
  temp_dir_guard dir;
  scribe::wav_writer w{dir.path};
  std::string error_msg;

  REQUIRE(w.open(48000, 2, error_msg));
  REQUIRE(error_msg.empty());

  const std::vector<float> samples = {0.1f, 0.2f};
  REQUIRE(w.append(samples.data(), 2, error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE_FALSE(fs::is_empty(dir.path));

  REQUIRE(w.discard(error_msg));
  REQUIRE(error_msg.empty());
  REQUIRE(fs::is_empty(dir.path));
}
