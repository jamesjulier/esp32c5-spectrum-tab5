#include "wasm_backend.h"

#include <algorithm>
#include <cstring>
#include <locale>
#include <new>
#include <sstream>
#include <utility>

#include "mooncake_ui/render/allocator.h"

namespace mcui::backend {
namespace {

using render::DisplayCaps;
using render::FrameStats;
using render::PixelFormat;
using render::Rect;
using render::Span;
using render::Surface;

template <std::size_t Size>
void CopyString(char (&to)[Size], const char* from) {
  std::size_t i = 0;
  while (i < Size - 1 && from[i] != '\0') {
    to[i] = from[i];
    ++i;
  }
  to[i] = '\0';
}

void WriteRgba(uint8_t* dest, uint16_t value, bool swapped) {
  if (swapped) {
    value = static_cast<uint16_t>((value << 8) | (value >> 8));
  }
  const int red = (value >> 11) & 31;
  const int green = (value >> 5) & 63;
  const int blue = value & 31;
  dest[0] = static_cast<uint8_t>((red << 3) | (red >> 2));
  dest[1] = static_cast<uint8_t>((green << 2) | (green >> 4));
  dest[2] = static_cast<uint8_t>((blue << 3) | (blue >> 2));
  dest[3] = 255;
}

}

const ChannelBus::Handler* ChannelBus::FindHandler(const char* name) const {
  char key[ChannelMessage::kMaxNameLen];
  CopyString(key, name);
  for (std::size_t i = 0; i < handler_count_; ++i) {
    if (std::strcmp(handlers_[i].name, key) == 0) {
      return &handlers_[i];
    }
  }
  return nullptr;
}

bool ChannelBus::RegisterHandler(const char* name, ChannelHandler handler, void* user_data) {
  if (name == nullptr || *name == '\0' || handler == nullptr || handler_count_ == kMaxHandlers ||
      FindHandler(name) != nullptr) {
    return false;
  }
  Handler& slot = handlers_[handler_count_++];
  CopyString(slot.name, name);
  slot.callback = handler;
  slot.user_data = user_data;
  return true;
}

bool ChannelBus::DispatchInbound(const char* name, const char* payload) const {
  if (name == nullptr || payload == nullptr) {
    return false;
  }
  const Handler* slot = FindHandler(name);
  if (slot == nullptr) {
    return false;
  }
  char value[ChannelMessage::kMaxPayloadLen];
  CopyString(value, payload);
  slot->callback(value, slot->user_data);
  return true;
}

bool ChannelBus::EmitOutbound(const char* name, const char* payload) {
  if (name == nullptr || payload == nullptr || outbound_count_ == kMaxOutboundQueue) {
    return false;
  }
  const std::size_t tail = (outbound_head_ + outbound_count_) % kMaxOutboundQueue;
  CopyString(outbound_[tail].name, name);
  CopyString(outbound_[tail].payload, payload);
  ++outbound_count_;
  return true;
}

bool ChannelBus::PopOutbound(ChannelMessage& out) {
  if (outbound_count_ == 0) {
    return false;
  }
  out = outbound_[outbound_head_];
  outbound_head_ = (outbound_head_ + 1) % kMaxOutboundQueue;
  --outbound_count_;
  return true;
}

std::size_t ChannelBus::OutboundCount() const { return outbound_count_; }

WasmBackend::WasmBackend(DisplayCaps caps) : caps_(caps) { Resize(caps); }

bool WasmBackend::Resize(DisplayCaps caps) {
  std::size_t pixels = 0;
  std::size_t bytes = 0;
  if (caps.width <= 0 || caps.height <= 0 ||
      !render::CheckedMulSize(static_cast<std::size_t>(caps.width), caps.height, pixels) ||
      !render::CheckedMulSize(pixels, 4, bytes)) {
    return false;
  }
  std::unique_ptr<uint8_t[]> next(new (std::nothrow) uint8_t[bytes]());
  if (next == nullptr) {
    return false;
  }
  caps_ = caps;
  rgba_ = std::move(next);
  rgba_bytes_ = bytes;
  dirty_rect_count_ = 0;
  return true;
}

DisplayCaps WasmBackend::Caps() const { return caps_; }

void WasmBackend::BeginFrame(const Rect&) { dirty_rect_count_ = 0; }

void WasmBackend::Present(const Rect& area, const Surface& src) {
  if (!src.Valid() || area.Empty() || rgba_ == nullptr) {
    return;
  }
  const Rect screen{0, 0, caps_.width, caps_.height};
  const Rect available{area.x, area.y, std::min(area.width, src.width),
                       std::min(area.height, src.height)};
  const Rect visible = screen.Intersect(available);
  if (visible.Empty()) {
    return;
  }

  if (dirty_rect_count_ < dirty_rects_.size()) {
    dirty_rects_[dirty_rect_count_++] = visible;
  } else {
    dirty_rects_.back() = dirty_rects_.back().Union(visible);
  }

  const bool swapped = src.format == PixelFormat::kRgb565Swapped;
  for (int16_t y = visible.y; y < visible.Bottom(); ++y) {
    const Span span = caps_.mask == nullptr ? Span{0, caps_.width} : caps_.mask->RowSpan(y);
    const int first = std::max(visible.x, span.x_min);
    const int last = std::min(visible.Right(), span.x_max);
    if (first >= last) {
      continue;
    }
    const uint16_t* from = src.RowPtr(static_cast<int16_t>(y - area.y)) + (first - area.x);
    uint8_t* to = rgba_.get() + (static_cast<std::size_t>(y) * caps_.width + first) * 4;
    for (int x = first; x < last; ++x, ++from, to += 4) {
      WriteRgba(to, *from, swapped);
    }
  }
}

void WasmBackend::EndFrame() {}

const uint8_t* WasmBackend::RgbaFramebuffer() const { return rgba_.get(); }

std::size_t WasmBackend::RgbaByteCount() const { return rgba_bytes_; }

std::size_t WasmBackend::LastFrameDirtyRectCount() const { return dirty_rect_count_; }

const Rect* WasmBackend::LastFrameDirtyRects() const { return dirty_rects_.data(); }

std::string WasmBackend::ExportStatsJson(const FrameStats& stats,
                                        uint32_t ignored_transform_cmds) const {
  std::ostringstream json;
  json.imbue(std::locale::classic());
  const std::size_t pixel_count = rgba_bytes_ / 4;
  const double ratio =
      pixel_count == 0 ? 0.0 : static_cast<double>(stats.dirty_pixels) / pixel_count;
  json << "{\"width\":" << caps_.width << ",\"height\":" << caps_.height
       << ",\"cmd_count\":" << stats.cmd_count << ",\"dirty_rect_count\":" << stats.dirty_rect_count
       << ",\"dirty_pixels\":" << stats.dirty_pixels << ",\"dirty_pixel_ratio\":" << ratio
       << ",\"culled_cmds\":" << stats.culled_cmds << ",\"full_frame\":" << std::boolalpha
       << stats.full_frame << ",\"ignored_transform_cmds\":" << ignored_transform_cmds
       << ",\"dirty_rects\":[";
  for (std::size_t i = 0; i < dirty_rect_count_; ++i) {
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

ChannelBus& WasmBackend::Channels() { return channels_; }
const ChannelBus& WasmBackend::Channels() const { return channels_; }

}
