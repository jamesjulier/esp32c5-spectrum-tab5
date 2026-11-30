#pragma once

#if MCUI_RENDER_CODEC_QOI || MCUI_RENDER_CODEC_PNG || MCUI_RENDER_CODEC_JPEG || \
    MCUI_RENDER_CODEC_GIF

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/stream.h"
#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

#if MCUI_RENDER_CODEC_GIF
#include "mooncake_ui/render/owned_surface.h"
#endif

namespace mcui::render {

struct ImageInfo {
  int16_t width = 0;
  int16_t height = 0;
  uint8_t channels = 0;
  PixelFormat native_format = PixelFormat::kRgb565;
};

struct CodecScratch {
  void* data = nullptr;
  std::size_t size_bytes = 0;

  constexpr bool Valid() const { return data != nullptr && size_bytes > 0; }
};

enum class CodecStatus : uint8_t {
  kOk = 0,
  kInvalidData = 1,
  kUnsupportedFormat = 2,
  kInvalidConfig = 3,
  kScratchExhausted = 4,
  kIoError = 5,
};

using DecodeRowCallback = bool (*)(int16_t y, const uint8_t* row_bytes, int16_t width,
                                   PixelFormat row_format, void* user_data);

#if MCUI_RENDER_CODEC_QOI
std::size_t QoiStreamScratchBytes(int16_t width, PixelFormat row_format);
CodecStatus ProbeQoi(const uint8_t* data, std::size_t size, ImageInfo& out_info);
CodecStatus DecodeQoiToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                               bool dither = false);
CodecStatus DecodeQoiStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                            CodecScratch scratch, DecodeRowCallback cb, void* user_data = nullptr,
                            bool dither = false);
#endif

#if MCUI_RENDER_CODEC_PNG
CodecStatus ProbePngHeader(const uint8_t* data, std::size_t size, ImageInfo& out_info);
CodecStatus ProbePngHeader(ReadStream stream, ImageInfo& out_info);

std::size_t PngDecoderScratchBytes(int16_t max_width = 0);
CodecStatus ProbePng(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                     CodecScratch scratch);
CodecStatus DecodePngToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                               CodecScratch scratch, bool dither = false);
CodecStatus DecodePngStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                            CodecScratch scratch, DecodeRowCallback cb, void* user_data = nullptr,
                            bool dither = false);

std::size_t PngStreamDecoderScratchBytes(int16_t max_width = 0);
CodecStatus ProbePng(ReadStream stream, ImageInfo& out_info, CodecScratch scratch);
CodecStatus DecodePngToSurface(ReadStream stream, const Surface& target, CodecScratch scratch,
                               bool dither = false);
CodecStatus DecodePngStream(ReadStream stream, PixelFormat row_format, CodecScratch scratch,
                            DecodeRowCallback cb, void* user_data = nullptr, bool dither = false);
#endif

#if MCUI_RENDER_CODEC_JPEG
enum class JpegScale : uint8_t {
  kFull = 0,
  kHalf = 1,
  kQuarter = 2,
  kEighth = 3,
};

CodecStatus ProbeJpegHeader(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                            JpegScale scale = JpegScale::kFull);
CodecStatus ProbeJpegHeader(ReadStream stream, ImageInfo& out_info,
                            JpegScale scale = JpegScale::kFull);

std::size_t JpegDecoderScratchBytes(int16_t max_width = 0);
CodecStatus ProbeJpeg(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                      CodecScratch scratch, JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                                CodecScratch scratch, JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                             CodecScratch scratch, DecodeRowCallback cb, void* user_data = nullptr,
                             JpegScale scale = JpegScale::kFull);

std::size_t JpegStreamDecoderScratchBytes(int16_t max_width = 0);
CodecStatus ProbeJpeg(ReadStream stream, ImageInfo& out_info, CodecScratch scratch,
                      JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegToSurface(ReadStream stream, const Surface& target, CodecScratch scratch,
                                JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegStream(ReadStream stream, PixelFormat row_format, CodecScratch scratch,
                             DecodeRowCallback cb, void* user_data = nullptr,
                             JpegScale scale = JpegScale::kFull);
#endif

#if MCUI_RENDER_CODEC_GIF

struct GifInfo {
  int16_t width = 0;
  int16_t height = 0;
  Color background_color{};
  bool has_global_palette = false;
  bool has_background_color = false;
};

struct GifFrameInfo {
  uint32_t frame_index = 0;
  uint32_t delay_ms = 0;
  Rect frame_rect{};
  Rect dirty_rect{};
  uint8_t disposal_method = 0;
  bool has_transparency = false;
  bool interlaced = false;
};

enum class GifStepStatus : uint8_t {
  kFrameReady = 0,
  kEndOfStream = 1,
  kInvalidData = 2,
  kUnsupportedFormat = 3,
  kInvalidConfig = 4,
  kScratchExhausted = 5,
  kIoError = 6,
};

std::size_t GifDecoderScratchBytes(int16_t max_width = 0);
std::size_t GifCanvasBytes(int16_t width, int16_t height, PixelFormat format,
                           int32_t row_align_bytes = 0);
std::size_t GifDisposalBackupBytes(int16_t width, int16_t height, PixelFormat format,
                                   int32_t row_align_bytes = 0);
std::size_t GifPlayerTotalBytes(int16_t width, int16_t height, PixelFormat format,
                                bool enable_disposal_backup, int32_t row_align_bytes = 0);

class GifDecoder {
 public:
  GifDecoder() = default;
  ~GifDecoder() = default;

  GifDecoder(const GifDecoder&) = delete;
  GifDecoder& operator=(const GifDecoder&) = delete;

  CodecStatus Open(ReadStream stream, CodecScratch scratch, GifInfo& out_info);
  CodecStatus BindCanvas(const Surface& canvas, CodecScratch disposal_backup = {},
                         bool dither = false, Color clear_color = Color::FromHex(0, 0));
  GifStepStatus DecodeNextFrame(GifFrameInfo& out_frame);
  CodecStatus Rewind();
  void Close();

  bool IsOpen() const;
  bool IsFailed() const;
  const GifInfo& Info() const;
  uint32_t DecodedFrameCount() const;

 private:
  friend class GifPlayer;

  void* state_ = nullptr;
  std::size_t state_capacity_ = 0;
};

struct GifPlayerOptions {
  PixelFormat format = PixelFormat::kArgb8888;
  MemoryDomain canvas_domain = MemoryDomain::kPsramPreferred;
  MemoryDomain scratch_domain = MemoryDomain::kDefault;
  bool enable_disposal_backup = false;
  bool dither = false;
  Color clear_color = Color::FromHex(0, 0);
  int32_t row_align_bytes = 0;
};

class GifPlayer {
 public:
  GifPlayer() = default;
  ~GifPlayer();

  GifPlayer(const GifPlayer&) = delete;
  GifPlayer& operator=(const GifPlayer&) = delete;
  GifPlayer(GifPlayer&& other) noexcept;
  GifPlayer& operator=(GifPlayer&& other) noexcept;

  CodecStatus Open(IAllocator& allocator, ReadStream stream, const GifPlayerOptions& options = {});
  void Close();

  bool Valid() const;
  const GifInfo& Info() const;
  SurfaceView View() const;
  uint32_t Version() const;
  const GifFrameInfo& LastFrame() const;

  GifStepStatus Step(GifFrameInfo* out_frame = nullptr);
  CodecStatus Rewind();

 private:
  IAllocator* allocator_ = nullptr;
  OwnedSurface canvas_{};
  void* scratch_ptr_ = nullptr;
  AllocRequest scratch_req_{};
  void* backup_ptr_ = nullptr;
  AllocRequest backup_req_{};
  GifDecoder decoder_{};
  GifFrameInfo last_frame_{};
  bool valid_ = false;
};
#endif

}

#endif
