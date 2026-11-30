#include "headless_backend.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <locale>
#include <memory>
#include <span>
#include <sstream>

namespace mcui::backend {
namespace {

using render::DisplayCaps;
using render::PixelFormat;
using render::Rect;
using render::Span;
using render::Surface;

constexpr uint16_t SwapBytes(uint16_t value) {
  return static_cast<uint16_t>((value << 8) | (value >> 8));
}

std::array<uint8_t, 4> BigEndian(uint32_t value) {
  return {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
          static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
}

constexpr auto MakeCrcTable() {
  constexpr uint32_t kPolynomial = 0xedb88320;
  std::array<uint32_t, 256> table{};
  for (std::size_t i = 0; i < table.size(); ++i) {
    uint32_t value = static_cast<uint32_t>(i);
    for (int bit = 0; bit < 8; ++bit) {
      value = (value >> 1) ^ ((value & 1) != 0 ? kPolynomial : 0);
    }
    table[i] = value;
  }
  return table;
}

uint32_t UpdateCrc(uint32_t crc, std::span<const uint8_t> bytes) {
  constexpr auto kCrcTable = MakeCrcTable();
  for (uint8_t byte : bytes) {
    crc = (crc >> 8) ^ kCrcTable[(crc ^ byte) & 0xff];
  }
  return crc;
}

bool WriteBytes(std::FILE* file, std::span<const uint8_t> bytes) {
  return bytes.empty() || std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
}

bool WriteChunk(std::FILE* file, const std::array<uint8_t, 4>& type,
                std::span<const uint8_t> data) {
  const auto length = BigEndian(static_cast<uint32_t>(data.size()));
  const auto checksum = BigEndian(~UpdateCrc(UpdateCrc(0xffffffffu, type), data));
  return WriteBytes(file, length) && WriteBytes(file, type) && WriteBytes(file, data) &&
         WriteBytes(file, checksum);
}

class PngImageData {
 public:
  explicit PngImageData(std::FILE* file) : file_(file) {}

  bool Begin() { return WriteChunk(file_, kIdat, std::array<uint8_t, 2>{0x78, 0x01}); }

  bool Append(uint8_t byte) {
    if (used_ == kBlockSize && !Flush(false)) {
      return false;
    }
    block_[kHeaderSize + used_++] = byte;
    adler_a_ = (adler_a_ + byte) % 65521u;
    adler_b_ = (adler_b_ + adler_a_) % 65521u;
    return true;
  }

  bool Finish() {
    return Flush(true) && WriteChunk(file_, kIdat, BigEndian((adler_b_ << 16) | adler_a_));
  }

 private:
  bool Flush(bool final) {
    const auto len = static_cast<uint16_t>(used_);
    const auto inverse = static_cast<uint16_t>(~len);
    block_[0] = final ? 1 : 0;
    block_[1] = static_cast<uint8_t>(len);
    block_[2] = static_cast<uint8_t>(len >> 8);
    block_[3] = static_cast<uint8_t>(inverse);
    block_[4] = static_cast<uint8_t>(inverse >> 8);
    const bool written =
        WriteChunk(file_, kIdat, std::span<const uint8_t>(block_.data(), kHeaderSize + used_));
    used_ = 0;
    return written;
  }

  static constexpr std::size_t kHeaderSize = 5;
  static constexpr std::size_t kBlockSize = 65535;
  static constexpr std::array<uint8_t, 4> kIdat{'I', 'D', 'A', 'T'};
  std::FILE* file_;
  std::array<uint8_t, kHeaderSize + kBlockSize> block_{};
  std::size_t used_ = 0;
  uint32_t adler_a_ = 1;
  uint32_t adler_b_ = 0;
};

bool WriteRaster(std::FILE* file, DisplayCaps caps, const uint16_t* pixels) {
  PngImageData image(file);
  if (!image.Begin()) {
    return false;
  }
  const bool swapped = caps.format == PixelFormat::kRgb565Swapped;
  for (int y = 0; y < caps.height; ++y) {
    if (!image.Append(0)) {
      return false;
    }
    for (int x = 0; x < caps.width; ++x) {
      const uint16_t pixel = *pixels++;
      const uint16_t value = swapped ? SwapBytes(pixel) : pixel;
      const int r = (value >> 11) & 31;
      const int g = (value >> 5) & 63;
      const int b = value & 31;
      if (!image.Append(static_cast<uint8_t>((r << 3) | (r >> 2))) ||
          !image.Append(static_cast<uint8_t>((g << 2) | (g >> 4))) ||
          !image.Append(static_cast<uint8_t>((b << 3) | (b >> 2)))) {
        return false;
      }
    }
  }
  return image.Finish();
}

bool WritePng(const char* path, DisplayCaps caps, const uint16_t* pixels) {
  if (path == nullptr || caps.width <= 0 || caps.height <= 0 || pixels == nullptr) {
    return false;
  }
  struct FileCloser {
    void operator()(std::FILE* file) const { std::fclose(file); }
  };
  std::unique_ptr<std::FILE, FileCloser> file(std::fopen(path, "wb"));
  if (!file) {
    return false;
  }
  constexpr std::array<uint8_t, 8> kSignature{137, 80, 78, 71, 13, 10, 26, 10};
  const auto width = BigEndian(caps.width);
  const auto height = BigEndian(caps.height);
  const std::array<uint8_t, 13> header{width[0],  width[1],  width[2],  width[3], height[0],
                                       height[1], height[2], height[3], 8,        2,
                                       0,         0,         0};
  const bool written =
      WriteBytes(file.get(), kSignature) && WriteChunk(file.get(), {'I', 'H', 'D', 'R'}, header) &&
      WriteRaster(file.get(), caps, pixels) && WriteChunk(file.get(), {'I', 'E', 'N', 'D'}, {});
  return std::fclose(file.release()) == 0 && written;
}

void DrawBorder(std::vector<uint16_t>& pixels, int stride, const Rect& rect, uint16_t color) {
  const std::size_t top = static_cast<std::size_t>(rect.y) * stride;
  const std::size_t bottom = static_cast<std::size_t>(rect.Bottom() - 1) * stride;
  std::fill_n(pixels.data() + top + rect.x, rect.width, color);
  std::fill_n(pixels.data() + bottom + rect.x, rect.width, color);
  for (int y = rect.y + 1; y < rect.Bottom() - 1; ++y) {
    const std::size_t row = static_cast<std::size_t>(y) * stride;
    pixels[row + rect.x] = color;
    pixels[row + rect.Right() - 1] = color;
  }
}

}

HeadlessBackend::HeadlessBackend(DisplayCaps caps)
    : caps_(caps), framebuffer_(Rect{0, 0, caps.width, caps.height}.Area()) {}

DisplayCaps HeadlessBackend::Caps() const { return caps_; }

void HeadlessBackend::BeginFrame(const Rect&) {
  ++begin_frame_count_;
  dirty_rects_.clear();
}

void HeadlessBackend::Present(const Rect& area, const Surface& src) {
  ++present_call_count_;
  if (!src.Valid() || area.Empty()) {
    return;
  }
  const Rect screen{0, 0, caps_.width, caps_.height};
  const Rect available{area.x, area.y, std::min(area.width, src.width),
                       std::min(area.height, src.height)};
  const Rect visible = screen.Intersect(available);
  if (visible.Empty()) {
    return;
  }

  dirty_rects_.push_back(visible);
  const bool swap = src.format != caps_.format;
  for (int16_t y = visible.y; y < visible.Bottom(); ++y) {
    const Span span = caps_.mask == nullptr ? Span{0, caps_.width} : caps_.mask->RowSpan(y);
    const int first = std::max(visible.x, span.x_min);
    const int last = std::min(visible.Right(), span.x_max);
    if (first >= last) {
      continue;
    }
    const uint16_t* from = src.RowPtr(static_cast<int16_t>(y - area.y)) + (first - area.x);
    uint16_t* to = framebuffer_.data() + static_cast<std::size_t>(y) * caps_.width + first;
    if (swap) {
      std::transform(from, from + (last - first), to, SwapBytes);
    } else {
      std::copy_n(from, last - first, to);
    }
  }
}

void HeadlessBackend::EndFrame() { ++end_frame_count_; }

const uint16_t* HeadlessBackend::Framebuffer() const { return framebuffer_.data(); }
std::size_t HeadlessBackend::FramebufferPixelCount() const { return framebuffer_.size(); }
uint32_t HeadlessBackend::BeginFrameCount() const { return begin_frame_count_; }
uint32_t HeadlessBackend::PresentCallCount() const { return present_call_count_; }
uint32_t HeadlessBackend::EndFrameCount() const { return end_frame_count_; }
std::size_t HeadlessBackend::LastFrameDirtyRectCount() const { return dirty_rects_.size(); }
const Rect* HeadlessBackend::LastFrameDirtyRects() const { return dirty_rects_.data(); }

bool HeadlessBackend::SavePng(const char* path) const {
  return WritePng(path, caps_, framebuffer_.data());
}

bool HeadlessBackend::SaveDirtyOverlayPng(const char* path) const {
  std::vector<uint16_t> overlay = framebuffer_;
  constexpr uint16_t kRed = render::Color::FromHex(0xff0000).ToRgb565();
  const uint16_t red = caps_.format == PixelFormat::kRgb565Swapped ? SwapBytes(kRed) : kRed;
  for (const Rect& rect : dirty_rects_) {
    DrawBorder(overlay, caps_.width, rect, red);
  }
  return WritePng(path, caps_, overlay.data());
}

std::string HeadlessBackend::ExportStatsJson(const render::FrameStats& stats,
                                            uint32_t ignored_transform_cmds) const {
  std::ostringstream json;
  json.imbue(std::locale::classic());
  const double ratio =
      framebuffer_.empty() ? 0.0 : static_cast<double>(stats.dirty_pixels) / framebuffer_.size();
  json << "{\"width\":" << caps_.width << ",\"height\":" << caps_.height
       << ",\"cmd_count\":" << stats.cmd_count << ",\"dirty_rect_count\":" << stats.dirty_rect_count
       << ",\"dirty_pixels\":" << stats.dirty_pixels << ",\"dirty_pixel_ratio\":" << ratio
       << ",\"culled_cmds\":" << stats.culled_cmds << ",\"full_frame\":" << std::boolalpha
       << stats.full_frame << ",\"ignored_transform_cmds\":" << ignored_transform_cmds
       << ",\"dirty_rects\":[";
  for (std::size_t i = 0; i < dirty_rects_.size(); ++i) {
    const Rect& rect = dirty_rects_[i];
    if (i != 0) {
      json << ',';
    }
    json << "{\"x\":" << rect.x << ",\"y\":" << rect.y << ",\"width\":" << rect.width
         << ",\"height\":" << rect.height << '}';
  }
  json << "]}";
  return json.str();
}

}
