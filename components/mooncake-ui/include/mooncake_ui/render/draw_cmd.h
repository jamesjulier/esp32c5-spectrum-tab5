#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/matrix.h"
#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

#if MCUI_RENDER_EFFECTS
#include "mooncake_ui/render/effects.h"
#endif

#if MCUI_RENDER_VECTOR
#include "mooncake_ui/render/vector.h"
#endif

namespace mcui::render {

struct BitmapFont;
#if MCUI_RENDER_TTF
class TtfFont;
#endif

enum class CmdType : uint8_t {
  kFillRect = 0,
  kRoundRect = 1,
  kLine = 2,
  kArc = 3,
  kText = 4,
  kBlit = 5,
  kAlphaMask = 6,
  kBlitSurface = 7,
#if MCUI_RENDER_VECTOR
  kFillPath = 8,
  kStrokePath = 9,
#endif
#if MCUI_RENDER_EFFECTS
  kCustomPass = 10,
#endif
#if MCUI_RENDER_TTF
  kTtfText = 11,
#endif
};

struct DrawCmd {
  uint32_t id = 0;
  uint8_t z_layer = 0;
  CmdType type = CmdType::kFillRect;
  bool opaque = false;
  Rect bounds{};
  Rect clip{};
  Rect dirty_hint{};
  Color color{};
  union {
    struct {
      int16_t radius;
      int16_t border_width;
      Color border_color;
    } round_rect;
    struct {
      Point p0;
      Point p1;
      int16_t thickness;
    } line;
    struct {
      Point center;
      int16_t radius;
      int16_t thickness;
      int16_t start_deg_10;
      int16_t end_deg_10;
    } arc;
    struct {
      Point origin;
      uint8_t scale;
      uint8_t text_len;
      bool is_external;
      const BitmapFont* font = nullptr;
      union {
        char text[24];
        struct {
          const char* ptr;
          uint32_t len;
          uint32_t hash_lo;
          uint32_t hash_hi;
        } external;
      };
    } text;
#if MCUI_RENDER_TTF
    struct {
      const TtfFont* font;
      const char* utf8;
      std::size_t text_len;
      uint64_t text_hash;
      uint32_t font_id;
      uint32_t font_version;
      Point origin;
      uint16_t size_px_x4;
      uint8_t ellipsis_dots = 0;
    } ttf_text;
#endif
    struct {
      const uint16_t* pixels;
      int16_t src_w;
      int16_t src_h;
      int16_t src_stride;
      Point dst;
    } blit;
    struct {
      const uint8_t* mask_data;
      int16_t src_w;
      int16_t src_h;
      int16_t src_stride_bytes;
      Point dst;
      uint8_t bpp;
    } alpha_mask;
    struct {
      SurfaceView src;
      Matrix2D transform;
      SampleMode sample_mode;
      uint8_t opacity;
      EdgeMode edge_mode = EdgeMode::kTransparent;
    } blit_surface;
#if MCUI_RENDER_VECTOR
    struct {
      PathView path;
      Paint paint;
      StrokeStyle stroke;
      Matrix2D transform;
      uint64_t paint_hash;
      FillRule fill_rule;
      uint8_t opacity;
    } vector_path;
#endif
#if MCUI_RENDER_EFFECTS
    struct {
      PixelPassFn fn;
      const void* user_data;
      uint16_t read_radius;
    } custom_pass;
#endif
  } payload{};
  uint32_t content_version = 0;
  BlendMode blend_mode = BlendMode::kSrcOver;
  bool dither = false;
  const AlphaMaskDesc* alpha_mask = nullptr;
  uint64_t alpha_mask_hash = 0;
};

bool DrawCmdContentEquals(const DrawCmd& a, const DrawCmd& b);

}
