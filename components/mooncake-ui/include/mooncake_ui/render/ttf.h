#pragma once

#if MCUI_RENDER_TTF

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/types.h"
#if MCUI_RENDER_VECTOR
#include "mooncake_ui/render/vector.h"
#endif

namespace mcui::render {

namespace detail {
class TtfGlyphRun;
struct TtfAccess;
}

struct TtfScratch {
  void* data = nullptr;
  std::size_t size_bytes = 0;

  constexpr bool Valid() const { return data != nullptr && size_bytes > 0; }
};

enum class TtfOverflowPolicy : uint8_t {
  kSkipGlyph = 0,
  kStrictFail = 1,
};

enum class TtfFailureReason : uint8_t {
  kNone = 0,
  kMissingCacheOrScratch = 1,
  kInvalidCommand = 2,
  kGlyphExceedsCell = 3,
  kCacheSlotsExhausted = 4,
  kScratchExhausted = 5,
};

struct TtfPrepareDiag {
  TtfFailureReason last_failure = TtfFailureReason::kNone;
  uint32_t glyph_index = 0;
  uint16_t glyph_width = 0;
  uint16_t glyph_height = 0;
  uint16_t cell_width = 0;
  uint16_t cell_height = 0;
  uint16_t size_px_x4 = 0;
};

struct TtfMetrics {
  int16_t ascent = 0;
  int16_t descent = 0;
  int16_t line_gap = 0;
  int16_t line_height = 0;
};

struct TtfGlyphSlot {
  uint32_t font_id = 0;
  uint32_t font_version = 0;
  uint32_t glyph_index = 0;
  uint16_t size_px_x4 = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  int16_t x_off = 0;
  int16_t y_off = 0;
  int16_t advance_px = 0;
  uint32_t last_used_frame = 0;
  bool occupied = false;
  bool pinned = false;
};

class TtfFont {
 public:
  TtfFont() = default;

  bool Init(const uint8_t* ttf_data, std::size_t ttf_size, uint32_t font_id,
            uint32_t font_version = 0);
  bool Valid() const;
  uint32_t FontId() const;
  uint32_t FontVersion() const;
  const uint8_t* Data() const;
  std::size_t DataSize() const;

  TtfMetrics Metrics(float size_px) const;
  float PixelHeightForEm(float em_px) const;
  int16_t MeasureTextWidth(const char* utf8, float size_px) const;

#if MCUI_RENDER_VECTOR
  bool BuildGlyphPath(uint32_t codepoint, float size_px, PathBuilder& out,
                      PointF origin = {}) const;
#endif

 private:
  friend class TtfGlyphCache;
  friend class detail::TtfGlyphRun;
  friend struct detail::TtfAccess;
  friend class SoftwareRasterizer;

  const uint8_t* data_ = nullptr;
  std::size_t size_ = 0;
  uint32_t font_id_ = 0;
  uint32_t font_version_ = 0;
  int32_t font_offset_ = 0;
  int32_t loca_ = 0;
  int32_t head_ = 0;
  int32_t glyf_ = 0;
  int32_t hhea_ = 0;
  int32_t hmtx_ = 0;
  int32_t kern_ = 0;
  int32_t gpos_ = 0;
  int32_t index_map_ = 0;
  int32_t index_to_loc_format_ = 0;
  int32_t num_glyphs_ = 0;
  bool valid_ = false;
};

class TtfGlyphCache {
 public:
  TtfGlyphCache() = default;
  TtfGlyphCache(TtfGlyphSlot* slots, std::size_t slot_capacity, uint8_t* atlas_bytes,
                std::size_t atlas_bytes_capacity, uint16_t cell_width, uint16_t cell_height);

  bool Valid() const;
  void Clear();
  void BeginFrame();

  std::size_t SlotCapacity() const;
  std::size_t UsedSlots() const;
  std::size_t PinnedSlots() const;
  uint32_t EvictionCount() const;
  uint16_t CellWidth() const;
  uint16_t CellHeight() const;

  const TtfGlyphSlot* Find(uint32_t font_id, uint32_t font_version, uint32_t glyph_index,
                           uint16_t size_px_x4) const;
  const uint8_t* SlotPixels(std::size_t slot_index) const;

 private:
  friend class SoftwareRasterizer;

  TtfGlyphSlot* slots_ = nullptr;
  std::size_t slot_capacity_ = 0;
  uint8_t* atlas_bytes_ = nullptr;
  std::size_t atlas_bytes_capacity_ = 0;
  uint16_t cell_width_ = 0;
  uint16_t cell_height_ = 0;
  uint32_t frame_counter_ = 0;
  uint32_t eviction_count_ = 0;
};

}

#endif
