#include "mooncake_ui/render/codecs.h"

#if MCUI_RENDER_CODEC_PNG

#include <algorithm>
#include <memory>
#include <span>
#include <utility>

#include "codec_internal.h"
#include "codec_stream.h"

extern "C" {
#include <inflate.h>
}

namespace mcui::render {
namespace {

#include <png.inl>

constexpr uint8_t kSignature[] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
constexpr uint32_t kIhdr = 0x49484452;
constexpr uint32_t kPlte = 0x504c5445;
constexpr uint32_t kTrns = 0x74524e53;
constexpr uint32_t kIdat = 0x49444154;
constexpr uint32_t kIend = 0x49454e44;
constexpr int16_t kDefaultWidth = 320;
constexpr std::size_t kWindowBytes = 32768;

struct PngInfo {
  ImageInfo image{};
  int bit_depth = 0;
  int type = 0;
  int pitch = 0;
  const uint8_t* palette = nullptr;
  unsigned palette_count = 0;
  const uint8_t* alpha = nullptr;
  unsigned alpha_count = 0;
};

struct PngChunk {
  uint32_t type;
  const uint8_t* data;
  unsigned size;

  static bool Read(const uint8_t* bytes, std::size_t remaining, PngChunk& out) {
    if (remaining < 12) {
      return false;
    }
    const uint32_t count = detail::ReadBig32(bytes);
    if (count > 0x7fffffff || count > remaining - 12 ||
        crc32(0, bytes + 4, count + 4) != detail::ReadBig32(bytes + 8 + count)) {
      return false;
    }
    out = {detail::ReadBig32(bytes + 4), bytes + 8, count};
    return true;
  }
};

CodecStatus ParseIhdr(const PngChunk& chunk, PngInfo& info) {
  if (chunk.type != kIhdr || chunk.size != 13) {
    return CodecStatus::kInvalidData;
  }
  const auto* bytes = chunk.data;
  const uint32_t width = detail::ReadBig32(bytes);
  const uint32_t height = detail::ReadBig32(bytes + 4);
  const int depth = bytes[8];
  const int type = bytes[9];
  if (width == 0 || height == 0 || bytes[10] != 0 || bytes[11] != 0 || bytes[12] > 1) {
    return CodecStatus::kInvalidData;
  }
  if (width > INT16_MAX || height > INT16_MAX || bytes[12] != 0 || depth == 16) {
    return CodecStatus::kUnsupportedFormat;
  }
  unsigned samples = 0;
  switch (type) {
    case 0:
    case 3:
      if (depth == 1 || depth == 2 || depth == 4 || depth == 8) {
        samples = 1;
      }
      break;
    case 2:
      samples = depth == 8 ? 3 : 0;
      break;
    case 4:
      samples = depth == 8 ? 2 : 0;
      break;
    case 6:
      samples = depth == 8 ? 4 : 0;
      break;
  }
  if (samples == 0) {
    return CodecStatus::kInvalidData;
  }
  info = {{static_cast<int16_t>(width), static_cast<int16_t>(height),
           static_cast<uint8_t>(type == 3 ? 3 : samples),
           type == 4 || type == 6 ? PixelFormat::kArgb8888 : PixelFormat::kRgb565},
          depth,
          type,
          static_cast<int>((width * samples * depth + 7) / 8)};
  return CodecStatus::kOk;
}

bool ValidPaletteSize(unsigned size, const PngInfo& info) {
  return size != 0 && size <= 768 && size % 3 == 0 && info.type != 0 && info.type != 4 &&
         (info.type != 3 || size / 3 <= (1u << info.bit_depth));
}

bool ValidTransparencySize(unsigned size, const PngInfo& info) {
  return (info.type == 3 && size != 0 && size <= info.palette_count) ||
         (info.type == 0 && size == 2) || (info.type == 2 && size == 6);
}

void SetTransparency(PngInfo& info) {
  ++info.image.channels;
  info.image.native_format = PixelFormat::kArgb8888;
}

CodecStatus ReadPalette(const PngChunk& chunk, PngInfo& info, bool has_idat) {
  if (chunk.type == kPlte) {
    if (has_idat || info.palette != nullptr || info.alpha != nullptr ||
        !ValidPaletteSize(chunk.size, info)) {
      return CodecStatus::kInvalidData;
    }
    info.palette = chunk.data;
    info.palette_count = chunk.size / 3;
    return CodecStatus::kOk;
  }
  if (has_idat || info.alpha != nullptr || !ValidTransparencySize(chunk.size, info)) {
    return CodecStatus::kInvalidData;
  }
  info.alpha = chunk.data;
  info.alpha_count = chunk.size;
  SetTransparency(info);
  return CodecStatus::kOk;
}

CodecStatus ReadPng(const uint8_t* data, std::size_t size, PngInfo& info) {
  PngChunk chunk{};
  if (detail::BufferRange(data, size).Empty() || size < sizeof(kSignature) ||
      std::memcmp(data, kSignature, sizeof(kSignature)) != 0 ||
      !PngChunk::Read(data + 8, size - 8, chunk)) {
    return CodecStatus::kInvalidData;
  }
  const auto status = ParseIhdr(chunk, info);
  if (status != CodecStatus::kOk) {
    return status;
  }
  bool has_idat = false;
  bool after_idat = false;
  for (std::size_t offset = 33; PngChunk::Read(data + offset, size - offset, chunk);) {
    offset += 12 + chunk.size;
    after_idat |= has_idat && chunk.type != kIdat;
    switch (chunk.type) {
      case kPlte:
      case kTrns:
        if (const auto status = ReadPalette(chunk, info, has_idat); status != CodecStatus::kOk) {
          return status;
        }
        break;
      case kIdat:
        if (after_idat || (info.type == 3 && info.palette == nullptr)) {
          return CodecStatus::kInvalidData;
        }
        has_idat = true;
        break;
      case kIend:
        return has_idat && chunk.size == 0 && offset == size ? CodecStatus::kOk
                                                             : CodecStatus::kInvalidData;
      default:
        if (chunk.type == kIhdr) {
          return CodecStatus::kInvalidData;
        }
        if ((chunk.type & 0x20000000) == 0) {
          return CodecStatus::kUnsupportedFormat;
        }
        break;
    }
  }
  return CodecStatus::kInvalidData;
}

struct PngState {
  PngState() : stream{}, inflater{} {}

  z_stream stream;
  inflate_state inflater;
  uint8_t window[kWindowBytes];
};

CodecStatus AllocatePng(const PngInfo& info, CodecScratch scratch, ByteRange source,
                        ByteRange target, PngState*& state) {
  const auto required = PngDecoderScratchBytes(info.image.width);
  if (!scratch.Valid() || scratch.size_bytes < required) {
    return CodecStatus::kScratchExhausted;
  }
  const auto range = detail::BufferRange(scratch.data, required);
  if (range.Empty() || range.Overlaps(source) || range.Overlaps(target)) {
    return CodecStatus::kInvalidConfig;
  }
  const auto aligned =
      std::align(alignof(PngState), sizeof(PngState), scratch.data, scratch.size_bytes);
  state = std::construct_at(static_cast<PngState*>(aligned));
  return CodecStatus::kOk;
}

bool ReadColor(const uint8_t* row, const PngInfo& info, int x, Color& out) {
  const auto* alpha = info.alpha;
  if (info.type == 2 || info.type == 6) {
    const auto* pixel = row + x * (info.type == 2 ? 3 : 4);
    out = {pixel[0], pixel[1], pixel[2], 255};
    if (info.type == 6) {
      out.a = pixel[3];
    } else if (alpha != nullptr && alpha[0] == 0 && alpha[2] == 0 && alpha[4] == 0 &&
               out.r == alpha[1] && out.g == alpha[3] && out.b == alpha[5]) {
      out.a = 0;
    }
    return true;
  }
  if (info.type == 4) {
    out = {row[x * 2], row[x * 2], row[x * 2], row[x * 2 + 1]};
    return true;
  }
  const unsigned mask = (1u << info.bit_depth) - 1;
  const int bit = x * info.bit_depth;
  const unsigned sample = (row[bit / 8] >> (8 - info.bit_depth - (bit & 7))) & mask;
  if (info.type == 0) {
    const auto gray = static_cast<uint8_t>(sample * 255 / mask);
    out = {gray, gray, gray,
           static_cast<uint8_t>(alpha != nullptr && alpha[0] == 0 && alpha[1] == sample ? 0 : 255)};
    return true;
  }
  if (sample >= info.palette_count) {
    return false;
  }
  const auto* rgb = info.palette + sample * 3;
  out = {rgb[0], rgb[1], rgb[2], sample < info.alpha_count ? alpha[sample] : uint8_t{255}};
  return true;
}

struct PngOutput {
  const Surface* target = nullptr;
  PixelFormat format = PixelFormat::kRgb565;
  DecodeRowCallback callback = nullptr;
  void* user_data = nullptr;
  bool dither = false;
};

bool DecodeRow(const PngInfo& info, PngOutput output, uint8_t* dst, const uint8_t* row, int y) {
  for (int x = 0; x < info.image.width; ++x) {
    Color color;
    if (!ReadColor(row, info, x, color)) {
      return false;
    }
    if (dst != nullptr) {
      detail::EncodePixel(dst + x * BytesPerPixel(output.format), output.format, color, x, y,
                          output.dither);
    }
  }
  return true;
}

class PngRows {
 public:
  PngRows(PngState& state, uint8_t* rows, const PngInfo& info, PngOutput output)
      : stream_(state.stream),
        info_(info),
        output_(output),
        row_size_(info.pitch + 1),
        current_(rows),
        previous_(rows + row_size_),
        output_row_(previous_ + row_size_) {
    std::memset(previous_, 0, row_size_);
    stream_.state = reinterpret_cast<struct internal_state*>(&state.inflater);
    state.inflater.window = state.window;
    stream_.zalloc = [](voidpf, uInt, uInt) -> voidpf { return nullptr; };
    stream_.zfree = [](voidpf, voidpf) {};
    initialized_ = inflateInit(&stream_) == Z_OK;
    stream_.next_out = current_;
    stream_.avail_out = row_size_;
  }

  bool Finished() const { return finished_; }
  bool Cancelled() const { return cancelled_; }

  bool Feed(std::span<const uint8_t> payload) {
    if (payload.empty()) {
      return true;
    }
    if (!initialized_ || finished_) {
      return false;
    }
    stream_.next_in = const_cast<uint8_t*>(payload.data());
    stream_.avail_in = static_cast<unsigned>(payload.size());
    for (;;) {
      const unsigned before = stream_.avail_in;
      const int result = inflate(&stream_, Z_NO_FLUSH, 1);
      if (result != Z_OK && result != Z_STREAM_END && result != Z_BUF_ERROR) {
        return false;
      }
      if (stream_.avail_out == 0) {
        if (!EmitRow()) {
          return false;
        }
        if (cancelled_) {
          return true;
        }
      } else if (result != Z_STREAM_END && (result == Z_BUF_ERROR || before == stream_.avail_in)) {
        return stream_.avail_in == 0;
      }
      if (result == Z_STREAM_END) {
        finished_ = y_ == info_.image.height && stream_.avail_in == 0;
        return finished_;
      }
    }
  }

 private:
  bool EmitRow() {
    if (y_ == info_.image.height || current_[0] >= PNG_FILTER_COUNT) {
      return false;
    }
    DeFilter(current_, previous_, info_.image.width, info_.pitch);
    auto* dst = output_.target != nullptr     ? output_.target->RowBytes(y_)
                : output_.callback != nullptr ? output_row_
                                              : nullptr;
    if (!DecodeRow(info_, output_, dst, current_ + 1, y_)) {
      return false;
    }
    cancelled_ = output_.callback != nullptr &&
                 !output_.callback(y_, dst, info_.image.width, output_.format, output_.user_data);
    ++y_;
    std::swap(current_, previous_);
    stream_.next_out = current_;
    stream_.avail_out = y_ == info_.image.height ? 1 : row_size_;
    return true;
  }

  z_stream& stream_;
  const PngInfo& info_;
  PngOutput output_;
  unsigned row_size_;
  uint8_t* current_;
  uint8_t* previous_;
  uint8_t* output_row_;
  int16_t y_ = 0;
  bool initialized_ = false;
  bool cancelled_ = false;
  bool finished_ = false;
};

CodecStatus DecodePng(const uint8_t* data, const PngInfo& info, PngState& state, PngOutput output) {
  PngRows rows(state, reinterpret_cast<uint8_t*>(&state + 1), info, output);
  for (const uint8_t* chunk = data + 33;;) {
    const uint32_t count = detail::ReadBig32(chunk);
    const uint32_t type = detail::ReadBig32(chunk + 4);
    const auto* payload = chunk + 8;
    chunk += count + 12;
    if (type == kIend) {
      return rows.Finished() ? CodecStatus::kOk : CodecStatus::kInvalidData;
    }
    if (type == kIdat && !rows.Feed({payload, count})) {
      return CodecStatus::kInvalidData;
    }
    if (rows.Cancelled()) {
      return CodecStatus::kOk;
    }
  }
}

struct PngStreamState {
  explicit PngStreamState(ReadStream stream) : reader(stream) {}

  PngState png{};
  detail::BufferedStreamReader reader;
  uint8_t palette[768];
  uint8_t alpha[256];
};

bool CheckStreamCrc(detail::BufferedStreamReader& reader, unsigned long crc) {
  uint8_t expected[4];
  return reader.Read(expected) && detail::ReadBig32(expected) == crc;
}

CodecStatus ReadStreamIhdr(detail::BufferedStreamReader& reader, PngInfo& info) {
  uint8_t header[29];
  if (!reader.Read(header) || std::memcmp(header, kSignature, sizeof(kSignature)) != 0 ||
      detail::ReadBig32(header + 8) != 13 ||
      !CheckStreamCrc(reader, crc32(0, header + 12, 17))) {
    return reader.Error();
  }
  return ParseIhdr({detail::ReadBig32(header + 12), header + 16, 13}, info);
}

bool SkipChunkWithCrc(detail::BufferedStreamReader& reader, const uint8_t* type,
                      uint32_t remaining) {
  auto crc = crc32(0, type, 4);
  while (remaining != 0) {
    const auto payload = reader.Take(remaining);
    if (payload.empty()) {
      return false;
    }
    crc = crc32(crc, payload.data(), static_cast<unsigned>(payload.size()));
    remaining -= static_cast<uint32_t>(payload.size());
  }
  return CheckStreamCrc(reader, crc);
}

CodecStatus DecodePngChunks(PngStreamState& state, PngRows& rows, PngInfo& info) {
  auto& reader = state.reader;
  bool has_idat = false;
  bool after_idat = false;
  for (;;) {
    uint8_t header[8];
    if (!reader.Read(header)) {
      return reader.Error();
    }
    auto remaining = detail::ReadBig32(header);
    const auto type = detail::ReadBig32(header + 4);
    if (remaining > 0x7fffffff) {
      return CodecStatus::kInvalidData;
    }
    after_idat |= has_idat && type != kIdat;
    auto crc = crc32(0, header + 4, 4);
    if (type == kPlte || type == kTrns) {
      const auto capacity = type == kPlte ? sizeof(state.palette) : sizeof(state.alpha);
      auto* data = type == kPlte ? state.palette : state.alpha;
      if (remaining > capacity) {
        return CodecStatus::kInvalidData;
      }
      if (!reader.Read({data, remaining})) {
        return reader.Error();
      }
      crc = crc32(crc, data, remaining);
      const auto status = ReadPalette({type, data, remaining}, info, has_idat);
      if (status != CodecStatus::kOk) {
        return status;
      }
    } else {
      if (type == kIdat) {
        if (after_idat || (info.type == 3 && info.palette == nullptr)) {
          return CodecStatus::kInvalidData;
        }
        has_idat = true;
      } else if (type == kIhdr || (type == kIend && (!rows.Finished() || remaining != 0))) {
        return CodecStatus::kInvalidData;
      }
      while (remaining != 0) {
        const auto payload = reader.Take(remaining);
        if (payload.empty()) {
          return reader.Error();
        }
        crc = crc32(crc, payload.data(), static_cast<unsigned>(payload.size()));
        if (type == kIdat) {
          if (!rows.Feed(payload)) {
            return CodecStatus::kInvalidData;
          }
          if (rows.Cancelled()) {
            return CodecStatus::kOk;
          }
        }
        remaining -= static_cast<uint32_t>(payload.size());
      }
    }
    if (!CheckStreamCrc(reader, crc)) {
      return reader.Error();
    }
    if (type == kIend) {
      return reader.ReadByte() < 0 && reader.AtEof() ? CodecStatus::kOk : reader.Error();
    }
    if (type != kIdat && type != kPlte && type != kTrns && (type & 0x20000000) == 0) {
      return CodecStatus::kUnsupportedFormat;
    }
  }
}

CodecStatus DecodePngStreamImage(ReadStream stream, CodecScratch scratch, PngOutput output,
                                 ImageInfo* out_info = nullptr) {
  if (!stream.Valid()) {
    return CodecStatus::kInvalidConfig;
  }
  const auto capacity = scratch.size_bytes;
  if (!scratch.Valid() || capacity < sizeof(PngStreamState) + alignof(PngStreamState) - 1) {
    return CodecStatus::kScratchExhausted;
  }
  const auto range = detail::BufferRange(scratch.data, capacity);
  if (range.Empty() || (output.target != nullptr && range.Overlaps(output.target->ByteSpan()))) {
    return CodecStatus::kInvalidConfig;
  }
  auto* aligned =
      std::align(alignof(PngStreamState), sizeof(PngStreamState), scratch.data, scratch.size_bytes);
  auto& state = *std::construct_at(static_cast<PngStreamState*>(aligned), stream);
  PngInfo info;
  const auto status = ReadStreamIhdr(state.reader, info);
  if (status != CodecStatus::kOk) {
    return status;
  }
  if (capacity < PngStreamDecoderScratchBytes(info.image.width)) {
    return CodecStatus::kScratchExhausted;
  }
  if (output.target != nullptr && !detail::MatchesTarget(*output.target, info.image, {})) {
    return CodecStatus::kInvalidConfig;
  }
  PngRows rows(state.png, reinterpret_cast<uint8_t*>(&state + 1), info, output);
  const auto result = DecodePngChunks(state, rows, info);
  if (result == CodecStatus::kOk && out_info != nullptr) {
    *out_info = info.image;
  }
  return result;
}

CodecStatus DecodePngImage(const uint8_t* data, std::size_t size, CodecScratch scratch,
                           PngOutput output, ImageInfo* out_info = nullptr) {
  PngInfo info;
  auto status = ReadPng(data, size, info);
  if (status != CodecStatus::kOk) {
    return status;
  }
  const auto source = detail::BufferRange(data, size);
  ByteRange target;
  if (output.target != nullptr) {
    if (!detail::MatchesTarget(*output.target, info.image, source)) {
      return CodecStatus::kInvalidConfig;
    }
    target = output.target->ByteSpan();
  }
  PngState* state;
  status = AllocatePng(info, scratch, source, target, state);
  if (status != CodecStatus::kOk) {
    return status;
  }
  status = DecodePng(data, info, *state, output);
  if (status == CodecStatus::kOk && out_info != nullptr) {
    *out_info = info.image;
  }
  return status;
}

}

CodecStatus ProbePngHeader(const uint8_t* data, std::size_t size, ImageInfo& out_info) {
  if (detail::BufferRange(data, size).Empty()) {
    return CodecStatus::kInvalidData;
  }
  MemoryReadStream memory{data, size};
  return ProbePngHeader(memory.AsStream(false), out_info);
}

CodecStatus ProbePngHeader(ReadStream stream, ImageInfo& out_info) {
  if (!stream.Valid()) {
    return CodecStatus::kInvalidConfig;
  }
  detail::BufferedStreamReader reader(stream);
  PngInfo info;
  const auto status = ReadStreamIhdr(reader, info);
  if (status != CodecStatus::kOk) {
    return status;
  }
  bool has_trns = false;
  for (;;) {
    uint8_t header[8];
    if (!reader.Read(header)) {
      return reader.Error();
    }
    const auto size = detail::ReadBig32(header);
    const auto type = detail::ReadBig32(header + 4);
    if (size > 0x7fffffff || type == kIhdr || type == kIend) {
      return CodecStatus::kInvalidData;
    }
    if (type == kIdat) {
      if (info.type == 3 && info.palette_count == 0) {
        return CodecStatus::kInvalidData;
      }
      out_info = info.image;
      return CodecStatus::kOk;
    }
    if (type == kPlte && (info.palette_count != 0 || has_trns || !ValidPaletteSize(size, info))) {
      return CodecStatus::kInvalidData;
    }
    if (type == kTrns && (has_trns || !ValidTransparencySize(size, info))) {
      return CodecStatus::kInvalidData;
    }
    if (!SkipChunkWithCrc(reader, header + 4, size)) {
      return reader.Error();
    }
    if (type == kPlte) {
      info.palette_count = size / 3;
    } else if (type == kTrns) {
      has_trns = true;
      SetTransparency(info);
    } else if ((type & 0x20000000) == 0) {
      return CodecStatus::kUnsupportedFormat;
    }
  }
}

std::size_t PngDecoderScratchBytes(int16_t max_width) {
  if (max_width < 0) {
    return 0;
  }
  const auto width = static_cast<std::size_t>(max_width == 0 ? kDefaultWidth : max_width);
  return alignof(PngState) - 1 + sizeof(PngState) + width * 12 + 2;
}

CodecStatus ProbePng(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                     CodecScratch scratch) {
  return DecodePngImage(data, size, scratch, {}, &out_info);
}

CodecStatus DecodePngToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                               CodecScratch scratch, bool dither) {
  return DecodePngImage(data, size, scratch,
                        {.target = &target, .format = target.format, .dither = dither});
}

CodecStatus DecodePngStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                            CodecScratch scratch, DecodeRowCallback cb, void* user_data,
                            bool dither) {
  if (cb == nullptr || !detail::IsCodecFormat(row_format)) {
    return CodecStatus::kInvalidConfig;
  }
  return DecodePngImage(
      data, size, scratch,
      {.format = row_format, .callback = cb, .user_data = user_data, .dither = dither});
}

std::size_t PngStreamDecoderScratchBytes(int16_t max_width) {
  if (max_width < 0) {
    return 0;
  }
  const auto width = static_cast<std::size_t>(max_width == 0 ? kDefaultWidth : max_width);
  return alignof(PngStreamState) - 1 + sizeof(PngStreamState) + width * 12 + 2;
}

CodecStatus ProbePng(ReadStream stream, ImageInfo& out_info, CodecScratch scratch) {
  return DecodePngStreamImage(stream, scratch, {}, &out_info);
}

CodecStatus DecodePngToSurface(ReadStream stream, const Surface& target, CodecScratch scratch,
                               bool dither) {
  return DecodePngStreamImage(stream, scratch,
                              {.target = &target, .format = target.format, .dither = dither});
}

CodecStatus DecodePngStream(ReadStream stream, PixelFormat row_format, CodecScratch scratch,
                            DecodeRowCallback cb, void* user_data, bool dither) {
  if (cb == nullptr || !detail::IsCodecFormat(row_format)) {
    return CodecStatus::kInvalidConfig;
  }
  return DecodePngStreamImage(
      stream, scratch,
      {.format = row_format, .callback = cb, .user_data = user_data, .dither = dither});
}
}

#endif
