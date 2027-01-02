#ifndef WAV_WRITER_H
#define WAV_WRITER_H

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace scribe {
class wav_writer {
public:
  explicit wav_writer(uint64_t size_limit = UINT32_MAX - 36);

  ~wav_writer();

  wav_writer(const wav_writer &) = delete;
  wav_writer &operator=(const wav_writer &) = delete;

  // Creates the files and writes a placeholder header.
  [[nodiscard]] bool open(const std::filesystem::path &path,
                          uint32_t sample_rate, uint16_t channels,
                          std::string &error_msg);

  // Appends interleaved float samples. Fails once the size limit is hit.
  [[nodiscard]] bool append(const float *samples, std::size_t count,
                            std::string &error_msg);

  // Seeks back, writes the final sizes into the header, closes the file.
  [[nodiscard]] bool finalize(std::string &error_msg);

  [[nodiscard]] uint64_t bytes_written() const;

  /// Used for testing, since the temporary file path used for streaming
  /// would otherwise be unknown.
  [[nodiscard]] std::string file_name() const;

private:
  uint64_t m_size_limit;
  uint64_t m_bytes_written;
  std::filesystem::path m_tmp_path;
  std::filesystem::path m_destination_path;
  std::ofstream m_ostream;
  bool m_tmp_path_open;
};
} // end namespace scribe
#endif // WAV_WRITER_H
