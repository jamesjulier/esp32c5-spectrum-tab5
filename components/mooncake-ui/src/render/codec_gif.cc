#include "mooncake_ui/render/codecs.h"

#if MCUI_RENDER_CODEC_GIF

#include <algorithm>
#include <cstring>
#include <memory>
#include <span>
#include <utility>

#include "codec_internal.h"
#include "codec_stream.h"

namespace mcui::render {
namespace {

#include <gif_lzw.inl>

constexpr int16_t kDefaultWidth = 320;

struct GifPalette {
  uint8_t bytes[768];
  int size = 0;

  bool Read(detail::BufferedStreamReader& reader, uint8_t flags) {
    size = 2 << (flags & 7);
    return reader.Read({bytes, static_cast<std::size_t>(size) * 3});
  }

  Color Lookup(int index) const {
    const auto* rgb = bytes + index * 3;
    return {rgb[0], rgb[1], rgb[2], 255};
  }
};

struct GifHeader {
  GifInfo info{};
  GifPalette palette{};
};

int ReadLittle16(const uint8_t* bytes) { return bytes[0] | (int{bytes[1]} << 8); }

CodecStatus ReadHeader(detail::BufferedStreamReader& reader, GifHeader& header) {
  uint8_t bytes[13];
  if (!reader.Read(bytes)) {
    return reader.Error();
  }
  if (std::memcmp(bytes, "GIF87a", 6) != 0 && std::memcmp(bytes, "GIF89a", 6) != 0) {
    return CodecStatus::kInvalidData;
  }
  const int width = ReadLittle16(bytes + 6);
  const int height = ReadLittle16(bytes + 8);
  if (width == 0 || height == 0) {
    return CodecStatus::kInvalidData;
  }
  if (width > INT16_MAX || height > INT16_MAX) {
    return CodecStatus::kUnsupportedFormat;
  }
  header.info.width = static_cast<int16_t>(width);
  header.info.height = static_cast<int16_t>(height);
  if ((bytes[10] & 0x80) != 0) {
    if (!header.palette.Read(reader, bytes[10])) {
      return reader.Error();
    }
    if (bytes[11] >= header.palette.size) {
      return CodecStatus::kInvalidData;
    }
    header.info.has_global_palette = true;
    header.info.has_background_color = true;
    header.info.background_color = header.palette.Lookup(bytes[11]);
  }
  return CodecStatus::kOk;
}

struct GifState {
  GifState(ReadStream input, ByteRange range, const GifHeader& header)
      : stream(input), reader(input), scratch(range), header(header) {}

  ReadStream stream;
  detail::BufferedStreamReader reader;
  ByteRange scratch;
  GifHeader header;
  GifPalette local;
  AnimatedGifLzw lzw;
  Surface canvas;
  uint8_t* snapshot = nullptr;
  uint8_t* staging = nullptr;
  Color clear_color{};
  GifFrameInfo last_frame{};
  uint32_t count = 0;
  bool failed = false;
  bool ended = false;
  bool dither = false;
  bool clear_on_commit = false;

  Rect Bounds() const { return {0, 0, header.info.width, header.info.height}; }
};

GifState* PrepareState(ReadStream stream, CodecScratch scratch, const GifHeader& header) {
  const auto range = detail::BufferRange(scratch.data, scratch.size_bytes);
  if (range.Empty()) {
    return nullptr;
  }
  auto* aligned = std::align(alignof(GifState), sizeof(GifState), scratch.data, scratch.size_bytes);
  return aligned == nullptr
             ? nullptr
             : std::construct_at(static_cast<GifState*>(aligned), stream, range, header);
}

struct Frame {
  GifFrameInfo info;
  const GifPalette* palette = nullptr;
  int width = 0;
  int height = 0;
  int top = 0;
  int transparent = -1;
  int code_size = 0;
};

bool SkipBlocks(detail::BufferedStreamReader& reader) {
  for (;;) {
    const int size = reader.ReadByte();
    if (size <= 0) {
      return size == 0;
    }
    if (!reader.Skip(size)) {
      return false;
    }
  }
}

CodecStatus ReadControl(detail::BufferedStreamReader& reader, Frame& frame) {
  uint8_t control[6];
  if (!reader.Read(control)) {
    return reader.Error();
  }
  if (control[0] != 4 || control[5] != 0) {
    return CodecStatus::kInvalidData;
  }
  frame.info.disposal_method = (control[1] >> 2) & 7;
  frame.info.delay_ms = static_cast<uint32_t>(ReadLittle16(control + 2)) * 10u;
  frame.info.has_transparency = (control[1] & 1) != 0;
  frame.transparent = frame.info.has_transparency ? control[4] : -1;
  return CodecStatus::kOk;
}

Rect ClipImage(const GifInfo& canvas, int x, int y, int width, int height) {
  if (x >= canvas.width || y >= canvas.height) {
    return {};
  }
  return {static_cast<int16_t>(x), static_cast<int16_t>(y),
          static_cast<int16_t>(std::min(width, canvas.width - x)),
          static_cast<int16_t>(std::min(height, canvas.height - y))};
}

CodecStatus ReadImage(GifState& state, Frame& frame) {
  uint8_t image[9];
  auto& reader = state.reader;
  if (!reader.Read(image)) {
    return reader.Error();
  }
  frame.width = ReadLittle16(image + 4);
  frame.height = ReadLittle16(image + 6);
  if (frame.width == 0 || frame.height == 0) {
    return CodecStatus::kInvalidData;
  }
  if (frame.info.disposal_method > 3 ||
      (frame.info.disposal_method == 3 && state.staging == nullptr)) {
    return CodecStatus::kUnsupportedFormat;
  }
  frame.top = ReadLittle16(image + 2);
  frame.info.frame_rect =
      ClipImage(state.header.info, ReadLittle16(image), frame.top, frame.width, frame.height);
  frame.info.interlaced = (image[8] & 0x40) != 0;
  frame.palette = &state.header.palette;
  if ((image[8] & 0x80) != 0) {
    if (!state.local.Read(reader, image[8])) {
      return reader.Error();
    }
    frame.palette = &state.local;
  }
  if (frame.palette->size == 0 || frame.transparent >= frame.palette->size) {
    return CodecStatus::kInvalidData;
  }
  frame.code_size = reader.ReadByte();
  if (frame.code_size < 0) {
    return reader.Error();
  }
  return frame.code_size >= 2 && frame.code_size <= 8 ? CodecStatus::kOk
                                                      : CodecStatus::kInvalidData;
}

CodecStatus ReadFrame(GifState& state, Frame& frame) {
  auto& reader = state.reader;
  for (;;) {
    switch (reader.ReadByte()) {
      case 0x3b:
        state.ended = true;
        return CodecStatus::kOk;
      case 0x2c:
        return ReadImage(state, frame);
      case 0x21: {
        const int label = reader.ReadByte();
        if (label < 0) {
          return reader.Error();
        }
        if (label == 0xf9) {
          const auto status = ReadControl(reader, frame);
          if (status != CodecStatus::kOk) {
            return status;
          }
        } else {
          if (!SkipBlocks(reader)) {
            return reader.Error();
          }
          if (label == 0x01) {
            frame = {};
          }
        }
        break;
      }
      default:
        return reader.Error();
    }
  }
}

class GifCodes {
 public:
  explicit GifCodes(detail::BufferedStreamReader& reader) : reader_(reader) {}

  int Code(int size) {
    while (bits_ < size) {
      const int byte = ReadPayloadByte();
      if (byte < 0) {
        return -1;
      }
      buffer_ |= static_cast<unsigned>(byte) << bits_;
      bits_ += 8;
    }
    const int code = buffer_ & ((1u << size) - 1);
    buffer_ >>= size;
    bits_ -= size;
    return code;
  }

  bool Finish() {
    if (remaining_ < 0 || !reader_.Skip(remaining_)) {
      return false;
    }
    return SkipBlocks(reader_);
  }

 private:
  int ReadPayloadByte() {
    if (payload_.empty()) {
      if (remaining_ == 0) {
        remaining_ = reader_.ReadByte();
      }
      if (remaining_ <= 0) {
        remaining_ = -1;
        return -1;
      }
      payload_ = reader_.Take(remaining_);
      if (payload_.empty()) {
        return -1;
      }
      remaining_ -= static_cast<int>(payload_.size());
    }
    const int byte = payload_.front();
    payload_ = payload_.subspan(1);
    return byte;
  }

  detail::BufferedStreamReader& reader_;
  std::span<const uint8_t> payload_;
  int remaining_ = 0;
  unsigned buffer_ = 0;
  int bits_ = 0;
};

void CompositeRow(GifState& state, const Frame& frame, int y, std::span<const uint8_t> indices) {
  const int left = frame.info.frame_rect.x;
  const int bpp = BytesPerPixel(state.canvas.format);
  auto* pixels = state.canvas.RowBytes(y) + left * bpp;
  int x = left;
  for (const uint8_t index : indices) {
    if (index != frame.transparent) {
      const auto color = frame.palette->Lookup(index);
      detail::EncodePixel(pixels, state.canvas.format, color, x, y, state.dither);
    }
    pixels += bpp;
    ++x;
  }
}

class GifRows {
 public:
  GifRows(GifState& state, const Frame& frame)
      : state_(state), frame_(frame), line_(reinterpret_cast<uint8_t*>(&state + 1)) {}

  bool Write(std::span<const uint8_t> indices) {
    while (!indices.empty()) {
      if (rows_ == frame_.height) {
        return false;
      }
      const int count = std::min<int>(indices.size(), frame_.width - x_);
      const auto pixels = indices.first(count);
      if (std::any_of(pixels.begin(), pixels.end(),
                      [this](uint8_t index) { return index >= frame_.palette->size; })) {
        return false;
      }
      const int visible = std::min(count, frame_.info.frame_rect.width - x_);
      if (visible > 0) {
        std::memcpy(line_ + x_, pixels.data(), visible);
      }
      x_ += count;
      if (x_ == frame_.width) {
        EmitRow();
        x_ = 0;
        ++rows_;
      }
      indices = indices.subspan(count);
    }
    return true;
  }

  bool Finished() const { return rows_ == frame_.height; }

 private:
  void EmitRow() {
    const auto& rect = frame_.info.frame_rect;
    const int y = frame_.top + y_;
    if (!rect.Empty() && y < rect.Bottom()) {
      if (state_.staging != nullptr) {
        const auto offset = static_cast<std::size_t>(y) * state_.canvas.width + rect.x;
        std::memcpy(state_.staging + offset, line_, rect.width);
      } else {
        CompositeRow(state_, frame_, y, {line_, static_cast<std::size_t>(rect.width)});
      }
    }
    if (frame_.info.interlaced) {
      constexpr int kStarts[] = {0, 4, 2, 1};
      constexpr int kSteps[] = {8, 8, 4, 2};
      y_ += kSteps[pass_];
      while (y_ >= frame_.height && ++pass_ < 4) {
        y_ = kStarts[pass_];
      }
    } else {
      ++y_;
    }
  }

  GifState& state_;
  const Frame& frame_;
  uint8_t* line_;
  int rows_ = 0;
  int x_ = 0;
  int y_ = 0;
  int pass_ = 0;
};

void ClearRect(GifState& state, const Rect& rect) {
  const int bpp = BytesPerPixel(state.canvas.format);
  for (int y = rect.y; y < rect.Bottom(); ++y) {
    auto* pixels = state.canvas.RowBytes(y);
    for (int x = rect.x; x < rect.Right(); ++x) {
      detail::EncodePixel(pixels + x * bpp, state.canvas.format, state.clear_color, x, y,
                          state.dither);
    }
  }
}

void CopySnapshot(GifState& state, const Rect& rect, bool restore) {
  const int bpp = BytesPerPixel(state.canvas.format);
  for (int y = rect.y; y < rect.Bottom(); ++y) {
    auto* canvas = state.canvas.RowBytes(y) + rect.x * bpp;
    auto* saved =
        state.snapshot + (static_cast<std::size_t>(y) * state.canvas.width + rect.x) * bpp;
    std::memcpy(restore ? canvas : saved, restore ? saved : canvas, rect.width * bpp);
  }
}

Rect ApplyDisposal(GifState& state) {
  if (state.clear_on_commit) {
    const auto bounds = state.Bounds();
    ClearRect(state, bounds);
    state.clear_on_commit = false;
    return bounds;
  }
  const Rect rect = state.last_frame.frame_rect;
  if (state.last_frame.disposal_method == 2) {
    ClearRect(state, rect);
  } else if (state.last_frame.disposal_method == 3) {
    CopySnapshot(state, rect, true);
  } else {
    return {};
  }
  return rect;
}

void CommitStaged(GifState& state, Frame& frame) {
  auto& info = frame.info;
  info.dirty_rect = ApplyDisposal(state).Union(info.frame_rect);
  if (info.disposal_method == 3) {
    CopySnapshot(state, info.frame_rect, false);
  }
  const auto& rect = info.frame_rect;
  for (int y = rect.y; y < rect.Bottom(); ++y) {
    const auto offset = static_cast<std::size_t>(y) * state.canvas.width + rect.x;
    CompositeRow(state, frame, y, {state.staging + offset, static_cast<std::size_t>(rect.width)});
  }
}

GifStepStatus FrameError(GifState& state, CodecStatus status) {
  state.failed = true;
  switch (status) {
    case CodecStatus::kIoError:
      return GifStepStatus::kIoError;
    case CodecStatus::kUnsupportedFormat:
      return GifStepStatus::kUnsupportedFormat;
    default:
      return GifStepStatus::kInvalidData;
  }
}

}

std::size_t GifDecoderScratchBytes(int16_t max_width) {
  if (max_width < 0) {
    return 0;
  }
  return sizeof(GifState) + alignof(GifState) - 1 + (max_width == 0 ? kDefaultWidth : max_width);
}

std::size_t GifCanvasBytes(int16_t width, int16_t height, PixelFormat format,
                           int32_t row_align_bytes) {
  if (width <= 0 || height <= 0 || !detail::IsCodecFormat(format) || row_align_bytes < 0) {
    return 0;
  }
  const auto row_align = static_cast<std::size_t>(row_align_bytes);
  if (row_align != 0 && (row_align & (row_align - 1)) != 0) {
    return 0;
  }
  const std::size_t bpp = BytesPerPixel(format);
  const auto alignment = std::max(bpp, row_align);
  std::size_t row_bytes;
  std::size_t rounded;
  if (!CheckedMulSize(width, bpp, row_bytes) ||
      !CheckedAddSize(row_bytes, alignment - 1, rounded)) {
    return 0;
  }
  const auto stride = rounded & ~(alignment - 1);
  std::size_t bytes;
  return stride <= INT32_MAX && CheckedMulSize(stride, height, bytes) ? bytes : 0;
}

std::size_t GifDisposalBackupBytes(int16_t width, int16_t height, PixelFormat format,
                                   int32_t row_align_bytes) {
  const auto canvas = GifCanvasBytes(width, height, format, row_align_bytes);
  std::size_t staging;
  std::size_t total;
  if (canvas == 0 || !CheckedMulSize(width, height, staging) ||
      !CheckedAddSize(canvas, staging, total)) {
    return 0;
  }
  return total;
}

std::size_t GifPlayerTotalBytes(int16_t width, int16_t height, PixelFormat format,
                                bool enable_disposal_backup, int32_t row_align_bytes) {
  const auto canvas = GifCanvasBytes(width, height, format, row_align_bytes);
  const auto backup =
      enable_disposal_backup ? GifDisposalBackupBytes(width, height, format, row_align_bytes) : 0;
  std::size_t total;
  if (canvas == 0 || (enable_disposal_backup && backup == 0) ||
      !CheckedAddSize(GifDecoderScratchBytes(width), canvas, total) ||
      !CheckedAddSize(total, backup, total)) {
    return 0;
  }
  return total;
}

CodecStatus GifDecoder::Open(ReadStream stream, CodecScratch scratch, GifInfo& out_info) {
  Close();
  if (!stream.Valid()) {
    return CodecStatus::kInvalidConfig;
  }
  detail::BufferedStreamReader reader(stream);
  GifHeader header;
  const auto status = ReadHeader(reader, header);
  if (status != CodecStatus::kOk) {
    return status;
  }
  out_info = header.info;
  auto* state = PrepareState(stream, scratch, header);
  if (state == nullptr || scratch.size_bytes < GifDecoderScratchBytes(header.info.width)) {
    state_ = state;
    return CodecStatus::kScratchExhausted;
  }
  state_ = state;
  state_capacity_ = scratch.size_bytes;
  return CodecStatus::kOk;
}

CodecStatus GifDecoder::BindCanvas(const Surface& canvas, CodecScratch disposal_backup, bool dither,
                                   Color clear_color) {
  auto* state = static_cast<GifState*>(state_);
  const auto target = canvas.ByteSpan();
  const auto backup = detail::BufferRange(disposal_backup.data, disposal_backup.size_bytes);
  if (!IsOpen() || state->failed || target.Empty() || !detail::IsCodecFormat(canvas.format) ||
      canvas.width != state->header.info.width || canvas.height != state->header.info.height ||
      target.Overlaps(state->scratch) || backup.Overlaps(state->scratch) ||
      target.Overlaps(backup) || (disposal_backup.size_bytes > 0 && backup.Empty())) {
    return CodecStatus::kInvalidConfig;
  }
  auto* snapshot = static_cast<uint8_t*>(disposal_backup.data);
  if (snapshot != nullptr &&
      disposal_backup.size_bytes <
          GifDisposalBackupBytes(canvas.width, canvas.height, canvas.format)) {
    return CodecStatus::kScratchExhausted;
  }
  state->canvas = canvas;
  state->snapshot = snapshot;
  state->staging = snapshot == nullptr
                       ? nullptr
                       : snapshot + GifCanvasBytes(canvas.width, canvas.height, canvas.format);
  state->clear_color = clear_color;
  state->dither = dither;
  state->last_frame = {};
  state->clear_on_commit = false;
  ClearRect(*state, state->Bounds());
  return CodecStatus::kOk;
}

GifStepStatus GifDecoder::DecodeNextFrame(GifFrameInfo& out_frame) {
  auto* state = static_cast<GifState*>(state_);
  if (!IsOpen() || state->failed || !state->canvas.Valid()) {
    return GifStepStatus::kInvalidConfig;
  }
  if (state->ended) {
    return GifStepStatus::kEndOfStream;
  }
  Frame frame{};
  const auto status = ReadFrame(*state, frame);
  if (status != CodecStatus::kOk) {
    return FrameError(*state, status);
  }
  if (state->ended) {
    return GifStepStatus::kEndOfStream;
  }
  if (state->staging == nullptr) {
    frame.info.dirty_rect = ApplyDisposal(*state).Union(frame.info.frame_rect);
  }
  GifCodes codes(state->reader);
  GifRows rows(*state, frame);
  if (!state->lzw.Decode(frame.code_size, codes, rows) || !codes.Finish()) {
    return FrameError(*state, state->reader.Error());
  }
  if (state->staging != nullptr) {
    CommitStaged(*state, frame);
  }
  frame.info.frame_index = state->count++;
  state->last_frame = out_frame = frame.info;
  return GifStepStatus::kFrameReady;
}

CodecStatus GifDecoder::Rewind() {
  auto* state = static_cast<GifState*>(state_);
  if (!IsOpen() || !state->stream.Seekable()) {
    return CodecStatus::kInvalidConfig;
  }
  if (!state->stream.seek(state->stream.user_data, 0)) {
    state->failed = true;
    return CodecStatus::kIoError;
  }
  state->reader = detail::BufferedStreamReader(state->stream);
  GifHeader header;
  const auto status = ReadHeader(state->reader, header);
  if (status != CodecStatus::kOk) {
    state->failed = true;
    return status;
  }
  if (header.info.width != state->header.info.width ||
      header.info.height != state->header.info.height) {
    state->failed = true;
    return CodecStatus::kInvalidConfig;
  }
  state->header = header;
  state->last_frame = {};
  state->count = 0;
  state->failed = state->ended = false;
  state->clear_on_commit = true;
  return CodecStatus::kOk;
}

void GifDecoder::Close() {
  state_ = nullptr;
  state_capacity_ = 0;
}

bool GifDecoder::IsOpen() const { return state_capacity_ != 0; }

bool GifDecoder::IsFailed() const { return IsOpen() && static_cast<GifState*>(state_)->failed; }

const GifInfo& GifDecoder::Info() const {
  static constexpr GifInfo kEmpty;
  return IsOpen() ? static_cast<GifState*>(state_)->header.info : kEmpty;
}

uint32_t GifDecoder::DecodedFrameCount() const {
  return IsOpen() ? static_cast<GifState*>(state_)->count : 0;
}

GifPlayer::~GifPlayer() { Close(); }

GifPlayer::GifPlayer(GifPlayer&& other) noexcept { *this = std::move(other); }

GifPlayer& GifPlayer::operator=(GifPlayer&& other) noexcept {
  if (this != &other) {
    Close();
    allocator_ = std::exchange(other.allocator_, nullptr);
    canvas_ = std::move(other.canvas_);
    scratch_ptr_ = std::exchange(other.scratch_ptr_, nullptr);
    scratch_req_ = std::exchange(other.scratch_req_, {});
    backup_ptr_ = std::exchange(other.backup_ptr_, nullptr);
    backup_req_ = std::exchange(other.backup_req_, {});
    decoder_.state_ = std::exchange(other.decoder_.state_, nullptr);
    decoder_.state_capacity_ = std::exchange(other.decoder_.state_capacity_, 0);
    last_frame_ = std::exchange(other.last_frame_, {});
    valid_ = std::exchange(other.valid_, false);
  }
  return *this;
}

CodecStatus GifPlayer::Open(IAllocator& allocator, ReadStream stream,
                            const GifPlayerOptions& options) {
  if (!stream.Valid() || GifCanvasBytes(1, 1, options.format, options.row_align_bytes) == 0) {
    return CodecStatus::kInvalidConfig;
  }
  if (decoder_.IsOpen()) {
    const auto& old = static_cast<GifState*>(decoder_.state_)->stream;
    if (stream.read == old.read && stream.user_data == old.user_data) {
      return CodecStatus::kInvalidConfig;
    }
  }
  GifPlayer pending;
  pending.allocator_ = &allocator;
  pending.scratch_req_ = {GifDecoderScratchBytes(), alignof(GifState), options.scratch_domain};
  pending.scratch_ptr_ = allocator.Allocate(pending.scratch_req_);
  if (pending.scratch_ptr_ == nullptr) {
    return CodecStatus::kScratchExhausted;
  }
  GifInfo info;
  auto result =
      pending.decoder_.Open(stream, {pending.scratch_ptr_, pending.scratch_req_.bytes}, info);
  if (result == CodecStatus::kScratchExhausted && info.width > kDefaultWidth) {
    const AllocRequest larger{GifDecoderScratchBytes(info.width), alignof(GifState),
                              options.scratch_domain};
    auto* expanded = allocator.Allocate(larger);
    if (expanded == nullptr) {
      return CodecStatus::kScratchExhausted;
    }
    const auto* probe = static_cast<GifState*>(pending.decoder_.state_);
    auto* state =
        probe == nullptr ? nullptr : PrepareState(stream, {expanded, larger.bytes}, probe->header);
    if (state == nullptr) {
      allocator.Deallocate(expanded, larger);
      return CodecStatus::kScratchExhausted;
    }
    allocator.Deallocate(pending.scratch_ptr_, pending.scratch_req_);
    pending.scratch_ptr_ = expanded;
    pending.scratch_req_ = larger;
    pending.decoder_.state_ = state;
    pending.decoder_.state_capacity_ = larger.bytes;
    result = CodecStatus::kOk;
  }
  if (result != CodecStatus::kOk) {
    return result;
  }
  const auto canvas_result =
      pending.canvas_.Create(allocator, info.width, info.height, options.format,
                             options.canvas_domain, options.row_align_bytes);
  if (canvas_result != RenderStatus::kOk) {
    return canvas_result == RenderStatus::kScratchExhausted ? CodecStatus::kScratchExhausted
                                                            : CodecStatus::kInvalidConfig;
  }
  if (options.enable_disposal_backup) {
    const auto bytes =
        GifDisposalBackupBytes(info.width, info.height, options.format, options.row_align_bytes);
    if (bytes == 0) {
      return CodecStatus::kInvalidConfig;
    }
    pending.backup_req_ = {bytes, BytesPerPixel(options.format), options.canvas_domain};
    pending.backup_ptr_ = allocator.Allocate(pending.backup_req_);
    if (pending.backup_ptr_ == nullptr) {
      return CodecStatus::kScratchExhausted;
    }
  }
  result = pending.decoder_.BindCanvas(pending.canvas_.MutableSurface(),
                                       {pending.backup_ptr_, pending.backup_req_.bytes},
                                       options.dither, options.clear_color);
  if (result == CodecStatus::kOk) {
    pending.valid_ = true;
    *this = std::move(pending);
  }
  return result;
}

void GifPlayer::Close() {
  decoder_.Close();
  canvas_.Destroy();
  if (scratch_ptr_ != nullptr) {
    allocator_->Deallocate(scratch_ptr_, scratch_req_);
  }
  if (backup_ptr_ != nullptr) {
    allocator_->Deallocate(backup_ptr_, backup_req_);
  }
  scratch_ptr_ = backup_ptr_ = nullptr;
  allocator_ = nullptr;
  scratch_req_ = backup_req_ = {};
  last_frame_ = {};
  valid_ = false;
}

bool GifPlayer::Valid() const { return valid_ && !decoder_.IsFailed(); }
const GifInfo& GifPlayer::Info() const { return decoder_.Info(); }
SurfaceView GifPlayer::View() const { return Valid() ? canvas_.View() : SurfaceView{}; }
uint32_t GifPlayer::Version() const { return canvas_.Version(); }
const GifFrameInfo& GifPlayer::LastFrame() const { return last_frame_; }

GifStepStatus GifPlayer::Step(GifFrameInfo* out_frame) {
  if (!valid_) {
    return GifStepStatus::kInvalidConfig;
  }
  const auto status = decoder_.DecodeNextFrame(last_frame_);
  if (status == GifStepStatus::kFrameReady) {
    canvas_.MarkDirty();
    if (out_frame != nullptr) {
      *out_frame = last_frame_;
    }
  }
  return status;
}

CodecStatus GifPlayer::Rewind() {
  if (!valid_) {
    return CodecStatus::kInvalidConfig;
  }
  const auto status = decoder_.Rewind();
  if (status == CodecStatus::kOk) {
    last_frame_ = {};
  }
  return status;
}

}

#endif
