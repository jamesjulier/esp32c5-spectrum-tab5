#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace mcui::render {

struct ReadStream {
  using ReadFn = int32_t (*)(void* user_data, uint8_t* dst, std::size_t max_bytes);
  using SeekFn = bool (*)(void* user_data, std::size_t offset);

  ReadFn read = nullptr;
  SeekFn seek = nullptr;
  void* user_data = nullptr;

  constexpr bool Valid() const { return read != nullptr; }
  constexpr bool Seekable() const { return seek != nullptr; }
};

struct MemoryReadStream {
  const uint8_t* data = nullptr;
  std::size_t size = 0;
  std::size_t pos = 0;

  ReadStream AsStream(bool allow_seek = true) {
    return {
        .read = &ReadCallback,
        .seek = allow_seek ? &SeekCallback : nullptr,
        .user_data = this,
    };
  }

 private:
  static int32_t ReadCallback(void* user_data, uint8_t* dst, std::size_t max_bytes) {
    auto* self = static_cast<MemoryReadStream*>(user_data);
    if (self == nullptr || (self->data == nullptr && self->size > 0) ||
        (dst == nullptr && max_bytes > 0)) {
      return -1;
    }
    if (self->pos >= self->size || max_bytes == 0) {
      return 0;
    }
    const std::size_t available = self->size - self->pos;
    const std::size_t count =
        std::min<std::size_t>({available, max_bytes, static_cast<std::size_t>(INT32_MAX)});
    std::memcpy(dst, self->data + self->pos, count);
    self->pos += count;
    return static_cast<int32_t>(count);
  }

  static bool SeekCallback(void* user_data, std::size_t offset) {
    auto* self = static_cast<MemoryReadStream*>(user_data);
    if (self == nullptr || offset > self->size) {
      return false;
    }
    self->pos = offset;
    return true;
  }
};

}
