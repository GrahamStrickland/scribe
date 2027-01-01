#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <string>
#include <system_error>

#include "logging.h"
#include "wav_writer.h"
#include "wav_header.h"

namespace scribe {

namespace fs = std::filesystem;

wav_writer::wav_writer(uint64_t size_limit)
    : m_size_limit{std::min<uint64_t>(size_limit, UINT32_MAX - 36)},
      m_bytes_written{0}, m_tmp_path_open{false} {}

wav_writer::~wav_writer() {
  auto error = std::string{};

  if (!finalize(error)) {
    scribe::log("wav_writer", error, scribe::log_level::error);
  }
}

bool wav_writer::open(const fs::path &path, uint32_t sample_rate,
                      uint16_t channels, std::string &error_msg) {
  error_msg.clear();
  if (m_ostream.is_open()) {
    error_msg =
        std::string("Attempted to open a WAV writer that was already opened");
    return false;
  }

  m_destination_path = path;
  m_tmp_path = fs::temp_directory_path() / path.filename();
  m_bytes_written = 0;

  m_ostream.open(m_tmp_path, std::ios::binary | std::ios::trunc);
  if (!m_ostream.is_open()) {
    error_msg = std::string("Failed to write to file " + m_tmp_path.string() +
                            ": " + std::strerror(errno));
    return false;
  }
  m_tmp_path_open = true;

  // Calculate metadata sizes based on input parameters
  wav_header header;
  header.num_channels = channels;
  header.sample_rate = static_cast<uint32_t>(sample_rate);
  header.bits_per_sample = 32;
  header.audio_format = 3; // Critical flag for 32-bit floating point audio

  header.block_align = channels * (header.bits_per_sample / 8);
  header.byte_rate = static_cast<uint32_t>(sample_rate) * header.block_align;
  header.sub_chunk2_size = 0;
  header.chunk_size = 36; // Header overhead (36)

  m_ostream.write(reinterpret_cast<const char *>(&header), sizeof(wav_header));
  if (!m_ostream) {
    error_msg =
        std::string("Failed to write header to file " + m_tmp_path.string());
    m_ostream.close();

    return false;
  }

  m_bytes_written = sizeof(wav_header);
  m_ostream.flush();

  scribe::log("wav_writer",
              "Wrote header audio data to file " + m_tmp_path.string());

  return true;
}

bool wav_writer::append(const float *samples, std::size_t count,
                        std::string &error_msg) {
  error_msg.clear();

  if (!m_ostream.is_open()) {
    error_msg = std::string("Error encountered when appending to file " +
                            m_tmp_path.string() + ", file was never opened");
    return false;
  }

  auto bytes_to_write = static_cast<uint64_t>(count) * sizeof(float);
  if (m_bytes_written + bytes_to_write > m_size_limit) {
    error_msg =
        std::string("Error encountered when appending to file " +
                    m_tmp_path.string() + ", exceeded maximum size of " +
                    std::to_string(m_size_limit) + " bytes");
    return false;
  }

  m_ostream.write(reinterpret_cast<const char *>(samples),
                  static_cast<std::streamsize>(bytes_to_write));

  if (!m_ostream) {
    error_msg = std::string("Error encountered after appending to file " +
                            m_tmp_path.string());
    return false;
  }

  m_bytes_written += bytes_to_write;

  return true;
}

bool wav_writer::finalize(std::string &error_msg) {
  error_msg.clear();
  if (!m_ostream.is_open()) {
    return true;
  }

  // m_bytes_written includes the header
  const auto chunk_size = static_cast<uint32_t>(m_bytes_written - 8);
  const auto data_size =
      static_cast<uint32_t>(m_bytes_written - sizeof(wav_header));

  m_ostream.seekp(offsetof(wav_header, chunk_size));
  m_ostream.write(reinterpret_cast<const char *>(&chunk_size),
                  sizeof(chunk_size));

  m_ostream.seekp(offsetof(wav_header, sub_chunk2_size));
  m_ostream.write(reinterpret_cast<const char *>(&data_size),
                  sizeof(data_size));

  m_ostream.close();

  if (!m_ostream) {
    error_msg =
        std::string("Failed to finalize header in file " + m_tmp_path.string());
    return false;
  }

  std::error_code ec;
  fs::rename(m_tmp_path, m_destination_path, ec);

  if (ec == std::errc::cross_device_link) {
    // Different volume, copy instead.
    ec.clear();
    fs::copy_file(m_tmp_path, m_destination_path,
                  fs::copy_options::overwrite_existing, ec);

    if (!ec) {
      std::error_code remove_ec;
      fs::remove(m_tmp_path, remove_ec);
      if (remove_ec) {
        scribe::log("wav_writer",
                    "Failed to remove temporary file " + m_tmp_path.string() +
                        ": " + remove_ec.message(),
                    scribe::log_level::error);
      }
    }
  }

  if (ec) {
    error_msg = "Failed to move " + m_tmp_path.string() + " to " +
                m_destination_path.string() + ": " + ec.message();
    return false;
  }

  m_bytes_written = 0;
  m_tmp_path_open = false;

  return true;
}

uint64_t wav_writer::bytes_written() const { return m_bytes_written; }

std::string wav_writer::file_name() const {
  return m_tmp_path_open ? m_tmp_path.string() : m_destination_path.string();
}
} // end namespace scribe
