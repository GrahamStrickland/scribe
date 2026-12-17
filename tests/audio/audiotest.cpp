#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "audioengine.h"
#include "wavheader.h"

namespace fs = std::filesystem;

class mock_audio_data {
public:
  mock_audio_data() {
    float fake_data[4] = {0.1, 0.2, 0.3, 0.4};
    _audio_data = new float[4];

    for (std::size_t i = 0; i < 4; i++) {
      _audio_data[i] = fake_data[i];
    }
  }

  ~mock_audio_data() { delete[] _audio_data; }

  float *get_audio_data() { return _audio_data; }

private:
  float *_audio_data;
};

struct temp_file_guard {
  fs::path path;

  temp_file_guard(const std::string &filename) {
    path = fs::temp_directory_path() / filename;
  }

  ~temp_file_guard() {
    if (fs::exists(path)) {
      fs::remove(path);
    }
  }
};

// Reads back a WAV file written by audio_engine as its header and float
// payload.
struct wav_contents {
  scribe::wav_header header;
  std::vector<float> samples;
};

wav_contents read_wav(const fs::path &path) {
  std::ifstream file(path, std::ios::binary);
  wav_contents contents;
  file.read(reinterpret_cast<char *>(&contents.header),
            sizeof(scribe::wav_header));
  REQUIRE(file.gcount() == sizeof(scribe::wav_header));

  std::vector<char> payload((std::istreambuf_iterator<char>(file)),
                            std::istreambuf_iterator<char>());
  REQUIRE(payload.size() % sizeof(float) == 0);
  contents.samples.resize(payload.size() / sizeof(float));
  if (!payload.empty()) {
    std::memcpy(contents.samples.data(), payload.data(), payload.size());
  }
  return contents;
}

TEST_CASE("AudioEngine captures audio data correctly", "[audio]") {
  auto audio_engine = scribe::audio_engine(1.0);

  mock_audio_data data_mock{};
  auto audio_data = data_mock.get_audio_data();

  audio_engine.capture_audio_data(audio_data, 4 * sizeof(float));
  REQUIRE(audio_engine.size_captured() == 4);
};

TEST_CASE("AudioEngine writes audio data to file correctly", "[audio]") {
  temp_file_guard temp("testfile1.wav");
  auto audio_engine = scribe::audio_engine(1.0);
  std::string error_msg;

  mock_audio_data data_mock{};
  auto audio_data = data_mock.get_audio_data();
  audio_engine.capture_audio_data(audio_data, 4 * sizeof(float));
  auto success =
      audio_engine.export_audio_data_to_wav(temp.path.string(), error_msg);

  REQUIRE(success);
  REQUIRE(fs::exists(temp.path));

  std::ifstream in(temp.path);
  std::string content;
  std::getline(in, content);
  REQUIRE(content.length() > 0);
}

TEST_CASE("AudioEngine fails to write audio data to read-only file",
          "[audio]") {
  temp_file_guard temp("testfile2.wav");
  auto audio_engine = scribe::audio_engine(1.0);
  std::string error_msg;

  std::ofstream out(temp.path.string());
  out << "Test Data";

  REQUIRE(fs::exists(temp.path));

  fs::permissions(temp.path, fs::perms::owner_read | fs::perms::group_read |
                                 fs::perms::others_read);

  mock_audio_data data_mock{};
  auto audio_data = data_mock.get_audio_data();
  audio_engine.capture_audio_data(audio_data, 4 * sizeof(float));
  auto success =
      audio_engine.export_audio_data_to_wav(temp.path.string(), error_msg);

  REQUIRE(!success);
}

TEST_CASE("AudioEngine writes configured format to WAV header", "[audio]") {
  temp_file_guard temp("test_format.wav");
  auto audio_engine = scribe::audio_engine(1.0);
  std::string error_msg;

  audio_engine.configure_format(44100.0, 2);

  mock_audio_data data_mock{};
  audio_engine.capture_audio_data(data_mock.get_audio_data(),
                                  4 * sizeof(float));
  REQUIRE(audio_engine.export_audio_data_to_wav(temp.path.string(), error_msg));

  std::ifstream file(temp.path, std::ios::binary);
  scribe::wav_header header;
  file.read(reinterpret_cast<char *>(&header), sizeof(scribe::wav_header));
  REQUIRE(file.gcount() == sizeof(scribe::wav_header));

  REQUIRE(header.sample_rate == 44100);
  REQUIRE(header.num_channels == 2);
  REQUIRE(header.block_align == 8);
  REQUIRE(header.byte_rate == 352800);
  REQUIRE(header.sub_chunk2_size == 4 * sizeof(float));
}

TEST_CASE("AudioEngine writes the captured samples after the WAV header",
          "[audio]") {
  temp_file_guard temp("test_payload.wav");
  auto audio_engine = scribe::audio_engine(1.0);
  std::string error_msg;

  audio_engine.configure_format(48000.0, 2);

  const std::vector<float> samples = {0.1f, -0.2f, 0.3f, -0.4f, 0.5f, -0.6f};
  audio_engine.capture_audio_data(samples.data(),
                                  samples.size() * sizeof(float));
  REQUIRE(audio_engine.export_audio_data_to_wav(temp.path.string(), error_msg));

  const auto contents = read_wav(temp.path);
  REQUIRE(contents.samples == samples);
  REQUIRE(contents.header.sub_chunk2_size == samples.size() * sizeof(float));
  REQUIRE(fs::file_size(temp.path) ==
          sizeof(scribe::wav_header) + samples.size() * sizeof(float));
}

TEST_CASE("AudioEngine appends successive captures in order", "[audio]") {
  temp_file_guard temp("test_appends.wav");
  auto audio_engine = scribe::audio_engine(1.0);
  std::string error_msg;

  audio_engine.configure_format(48000.0, 2);

  const std::vector<float> first = {0.1f, 0.2f};
  const std::vector<float> second = {0.3f, 0.4f, 0.5f, 0.6f};
  const std::vector<float> third = {0.7f, 0.8f};
  for (const auto *chunk : {&first, &second, &third}) {
    audio_engine.capture_audio_data(chunk->data(),
                                    chunk->size() * sizeof(float));
  }
  REQUIRE(audio_engine.size_captured() == 8);
  REQUIRE(audio_engine.export_audio_data_to_wav(temp.path.string(), error_msg));

  const auto contents = read_wav(temp.path);
  const std::vector<float> expected = {0.1f, 0.2f, 0.3f, 0.4f,
                                       0.5f, 0.6f, 0.7f, 0.8f};
  REQUIRE(contents.samples == expected);

  const uint32_t data_bytes = 8 * sizeof(float);
  REQUIRE(contents.header.sub_chunk2_size == data_bytes);
  // RIFF chunk size is the file size minus the 8-byte RIFF preamble.
  REQUIRE(contents.header.chunk_size == 36 + data_bytes);
}

TEST_CASE("AudioEngine clear discards the previous recording", "[audio]") {
  temp_file_guard temp("test_clear.wav");
  auto audio_engine = scribe::audio_engine(1.0);
  std::string error_msg;

  audio_engine.configure_format(44100.0, 2);

  const std::vector<float> first_recording = {0.1f, 0.2f, 0.3f, 0.4f};
  audio_engine.capture_audio_data(first_recording.data(),
                                  first_recording.size() * sizeof(float));
  REQUIRE(audio_engine.size_captured() == 4);

  audio_engine.clear();
  REQUIRE(audio_engine.size_captured() == 0);

  const std::vector<float> second_recording = {0.5f, 0.6f};
  audio_engine.capture_audio_data(second_recording.data(),
                                  second_recording.size() * sizeof(float));
  REQUIRE(audio_engine.export_audio_data_to_wav(temp.path.string(), error_msg));

  const auto contents = read_wav(temp.path);
  REQUIRE(contents.samples == second_recording);
  // The configured format survives the clear.
  REQUIRE(contents.header.sample_rate == 44100);
  REQUIRE(contents.header.num_channels == 2);
}
