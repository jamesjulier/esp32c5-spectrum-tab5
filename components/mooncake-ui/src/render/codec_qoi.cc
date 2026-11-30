#include "mooncake_ui/render/codecs.h"

#if MCUI_RENDER_CODEC_QOI

#include <cstdint>
#include <cstring>
#include <limits>

#include "codec_internal.h"

namespace mcui::render {
namespace {

constexpr std::size_t kHeaderBytes = 14;
constexpr uint8_t kEndMarker[] = {0, 0, 0, 0, 0, 0, 0, 1};

CodecStatus ReadHeader(const uint8_t* data, std::size_t size, ImageInfo& info) {
  if (detail::BufferRange(data, size).Empty() || size <= kHeaderBytes + sizeof(kEndMarker) ||
      std::memcmp(data, "qoif", 4) != 0 ||
      std::memcmp(data + size - sizeof(kEndMarker), kEndMarker, sizeof(kEndMarker)) != 0) {
    return CodecStatus::kInvalidData;
  }
  const uint32_t width = detail::ReadBig32(data + 4);
  const uint32_t height = detail::ReadBig32(data + 8);
  const uint8_t channels = data[12];
  if (width == 0 || height == 0 || (channels != 3 && channels != 4) || data[13] > 1) {
    return CodecStatus::kInvalidData;
  }
  if (width > std::numeric_limits<int16_t>::max() || height > std::numeric_limits<int16_t>::max()) {
    return CodecStatus::kUnsupportedFormat;
  }
  info = {static_cast<int16_t>(width), static_cast<int16_t>(height), channels,
          channels == 4 ? PixelFormat::kArgb8888 : PixelFormat::kRgb565};
  return CodecStatus::kOk;
}

struct QoiState {
  const uint8_t* cursor;
  const uint8_t* end;
  Color index[64];
  Color pixel{};
  int run = 0;

  QoiState(const uint8_t* data, std::size_t size)
      : cursor(data + kHeaderBytes), end(data + size - sizeof(kEndMarker)) {
    for (auto& entry : index) {
      entry = {0, 0, 0, 0};
    }
  }

  bool Next() {
    if (run > 0) {
      --run;
      return true;
    }
    if (cursor == end) {
      return false;
    }
    const uint8_t op = *cursor++;
    if (op >= 0xfe) {
      const auto channels = 3 + (op & 1);
      if (end - cursor < channels) {
        return false;
      }
      pixel = {cursor[0], cursor[1], cursor[2], channels == 4 ? cursor[3] : pixel.a};
      cursor += channels;
    } else {
      switch (op >> 6) {
        case 0:
          pixel = index[op];
          break;
        case 1:
          Add((op >> 4 & 3) - 2, (op >> 2 & 3) - 2, (op & 3) - 2);
          break;
        case 2: {
          if (cursor == end) {
            return false;
          }
          const int dg = (op & 63) - 32;
          const uint8_t deltas = *cursor++;
          Add(dg + (deltas >> 4) - 8, dg, dg + (deltas & 15) - 8);
          break;
        }
        case 3:
          run = op & 63;
          break;
      }
    }
    index[(pixel.r * 3 + pixel.g * 5 + pixel.b * 7 + pixel.a * 11) & 63] = pixel;
    return true;
  }

  void Add(int dr, int dg, int db) {
    pixel.r = static_cast<uint8_t>(pixel.r + dr);
    pixel.g = static_cast<uint8_t>(pixel.g + dg);
    pixel.b = static_cast<uint8_t>(pixel.b + db);
  }

  bool Finished() const { return cursor == end && run == 0; }
};

CodecStatus Decode(const uint8_t* data, std::size_t size, const ImageInfo& info,
                   const Surface* target, uint8_t* row, PixelFormat format, DecodeRowCallback cb,
                   void* user_data, bool dither) {
  QoiState state(data, size);
  for (int16_t y = 0; y < info.height; ++y) {
    uint8_t* dst = target != nullptr ? target->RowBytes(y) : row;
    for (int16_t x = 0; x < info.width; ++x) {
      if (!state.Next()) {
        return CodecStatus::kInvalidData;
      }
      if (dst != nullptr) {
        detail::EncodePixel(dst + x * BytesPerPixel(format), format, state.pixel, x, y, dither);
      }
    }
    if (cb != nullptr && !cb(y, dst, info.width, format, user_data)) {
      return CodecStatus::kOk;
    }
  }
  return state.Finished() ? CodecStatus::kOk : CodecStatus::kInvalidData;
}

}

std::size_t QoiStreamScratchBytes(int16_t width, PixelFormat row_format) {
  return width > 0 && detail::IsCodecFormat(row_format)
             ? static_cast<std::size_t>(width) * BytesPerPixel(row_format)
             : 0;
}

CodecStatus ProbeQoi(const uint8_t* data, std::size_t size, ImageInfo& out_info) {
  ImageInfo info;
  const auto header = ReadHeader(data, size, info);
  if (header != CodecStatus::kOk) {
    return header;
  }
  const auto status =
      Decode(data, size, info, nullptr, nullptr, info.native_format, nullptr, nullptr, false);
  if (status == CodecStatus::kOk) {
    out_info = info;
  }
  return status;
}

CodecStatus DecodeQoiToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                               bool dither) {
  ImageInfo info;
  const auto status = ReadHeader(data, size, info);
  if (status != CodecStatus::kOk) {
    return status;
  }
  if (!detail::MatchesTarget(target, info, detail::BufferRange(data, size))) {
    return CodecStatus::kInvalidConfig;
  }
  return Decode(data, size, info, &target, nullptr, target.format, nullptr, nullptr, dither);
}

CodecStatus DecodeQoiStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                            CodecScratch scratch, DecodeRowCallback cb, void* user_data,
                            bool dither) {
  ImageInfo info;
  const auto status = ReadHeader(data, size, info);
  if (status != CodecStatus::kOk) {
    return status;
  }
  const auto required = QoiStreamScratchBytes(info.width, row_format);
  if (cb == nullptr || required == 0) {
    return CodecStatus::kInvalidConfig;
  }
  if (!scratch.Valid() || scratch.size_bytes < required) {
    return CodecStatus::kScratchExhausted;
  }
  const auto row_range = detail::BufferRange(scratch.data, required);
  if (row_range.Empty() || row_range.Overlaps(detail::BufferRange(data, size))) {
    return CodecStatus::kInvalidConfig;
  }
  return Decode(data, size, info, nullptr, static_cast<uint8_t*>(scratch.data), row_format, cb,
                user_data, dither);
}

}

#endif
