#pragma once

#include <algorithm>
#include <array>
#include <cstring>
#include <span>

#include "mooncake_ui/render/codecs.h"

namespace mcui::render::detail {

class BufferedStreamReader {
 public:
  explicit BufferedStreamReader(ReadStream stream) : stream_(stream) {}

  CodecStatus Error() const {
    return status_ == CodecStatus::kOk ? CodecStatus::kInvalidData : status_;
  }

  std::span<const uint8_t> Take(std::size_t count) {
    if (begin_ == end_ && !eof_ && status_ == CodecStatus::kOk && count != 0) {
      const auto request = std::min(count, buffer_.size());
      const auto read = stream_.read(stream_.user_data, buffer_.data(), request);
      if (read < 0 || static_cast<std::size_t>(read) > request) {
        status_ = CodecStatus::kIoError;
        return {};
      }
      begin_ = 0;
      end_ = static_cast<std::size_t>(read);
      eof_ = end_ == 0;
    }
    const auto size = std::min(count, end_ - begin_);
    const auto bytes = std::span<const uint8_t>(buffer_).subspan(begin_, size);
    begin_ += size;
    return bytes;
  }

  int ReadByte(std::size_t prefetch = 1) {
    if (begin_ == end_ && prefetch > 1) {
      const auto bytes = Take(prefetch);
      if (bytes.empty()) {
        return -1;
      }
      begin_ = 1;
      return bytes.front();
    }
    const auto bytes = Take(1);
    return bytes.empty() ? -1 : bytes.front();
  }

  bool Read(std::span<uint8_t> bytes) {
    while (!bytes.empty()) {
      const auto input = Take(bytes.size());
      if (input.empty()) {
        return false;
      }
      std::memcpy(bytes.data(), input.data(), input.size());
      bytes = bytes.subspan(input.size());
    }
    return true;
  }

  bool Skip(std::size_t count) {
    while (count != 0) {
      const auto input = Take(count);
      if (input.empty()) {
        return false;
      }
      count -= input.size();
    }
    return true;
  }

  bool AtEof() const { return eof_; }

 private:
  ReadStream stream_;
  std::array<uint8_t, 256> buffer_;
  std::size_t begin_ = 0;
  std::size_t end_ = 0;
  CodecStatus status_ = CodecStatus::kOk;
  bool eof_ = false;
};

}
