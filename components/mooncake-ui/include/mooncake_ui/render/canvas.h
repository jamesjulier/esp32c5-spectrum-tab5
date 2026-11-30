#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/display_list.h"
#include "mooncake_ui/render/font.h"
#include "mooncake_ui/render/matrix.h"
#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

class FrameArena;

struct AlphaMaskAsset {
  const uint8_t* data = nullptr;
  int16_t width = 0;
  int16_t height = 0;
  int16_t stride_bytes = 0;
  uint8_t bpp = 4;
};

struct ClipGuard {
  std::size_t saved_depth = 0;
  std::size_t saved_min_depth = 0;
  Rect saved_clip{};
  uint8_t saved_layer = 0;
  bool active = false;
  std::size_t saved_transform_depth = 0;
  std::size_t saved_min_transform_depth = 0;
  Matrix2D saved_transform{};
  QualityHint saved_quality = QualityHint::kSmooth;
  const AlphaMaskDesc* saved_alpha_mask = nullptr;
};

class Canvas {
 public:
  static constexpr std::size_t kMaxClipStackDepth = 8;
  static constexpr std::size_t kMaxTransformStackDepth = 8;

  Canvas(DisplayList& list, const Rect& viewport, FrameArena* arena = nullptr);

  void SetFrameArena(FrameArena* arena);
  FrameArena* GetFrameArena() const;
  uint32_t TruncatedTextCount() const;
  uint32_t IgnoredTransformCount() const;

  void SetLayer(uint8_t z_layer);
  uint8_t Layer() const;
  void SetClip(const Rect& clip);
  void ResetClip();
  Rect Clip() const;
  bool PushClip(const Rect& clip);
  bool PopClip();
  ClipGuard EnterClipScope(const Rect& clip);
  void ExitClipScope(const ClipGuard& guard);
  bool PushTransform(const Matrix2D& matrix);
  bool PopTransform();
  Matrix2D Transform() const;
  void SetQuality(QualityHint quality);
  QualityHint Quality() const;
  bool SetAlphaMask(const AlphaMaskDesc* desc);
  void ClearAlphaMask();
  const AlphaMaskDesc* AlphaMask() const;

  bool Clear(uint32_t id, Color color);
  bool FillRect(uint32_t id, const Rect& rect, Color color, const Rect& dirty_hint = {});
  bool RoundRect(uint32_t id, const Rect& rect, int16_t radius, Color fill_color,
                 int16_t border_width = 0, Color border_color = {}, const Rect& dirty_hint = {});
  bool Line(uint32_t id, Point p0, Point p1, int16_t thickness, Color color,
            const Rect& dirty_hint = {});
  bool Arc(uint32_t id, Point center, int16_t radius, int16_t thickness, int16_t start_deg_10,
           int16_t end_deg_10, Color color, const Rect& dirty_hint = {});
  bool Text(uint32_t id, Point origin, const char* str, uint8_t scale, Color color,
            const Rect& dirty_hint = {});
  bool Text(uint32_t id, Point origin, const char* str, const BitmapFont& font, Color color,
            const Rect& dirty_hint = {});
#if MCUI_RENDER_TTF
  bool TextTtf(uint32_t id, Point origin, const char* utf8, const TtfFont& font, float size_px,
               Color color, uint32_t content_version = 0, BlendMode blend = BlendMode::kSrcOver,
               bool dither = false, const Rect& dirty_hint = {});
  bool TextTtfN(uint32_t id, Point origin, const char* utf8, std::size_t length,
                const TtfFont& font, float size_px, Color color, uint32_t content_version = 0,
                BlendMode blend = BlendMode::kSrcOver, bool dither = false,
                const Rect& dirty_hint = {}, uint8_t trailing_ellipsis_dots = 0);
#endif
  bool Blit(uint32_t id, Point dst, const uint16_t* pixels, int16_t src_w, int16_t src_h,
            int16_t src_stride, bool opaque = true, const Rect& dirty_hint = {});
  bool AlphaMask(uint32_t id, Point dst, const uint8_t* mask_data, int16_t src_w, int16_t src_h,
                 int16_t src_stride_bytes, uint8_t bpp, Color color, const Rect& dirty_hint = {});
  bool AlphaMask(uint32_t id, Point dst, const AlphaMaskAsset& asset, Color color,
                 const Rect& dirty_hint = {});
  bool BlitSurface(uint32_t id, const SurfaceView& src, Point dst, uint32_t content_version = 0,
                   BlendMode blend = BlendMode::kSrcOver, bool dither = false,
                   const Rect& dirty_hint = {});
  bool BlitSubSurface(uint32_t id, const SurfaceView& src, const Rect& src_rect, Point dst,
                      uint32_t content_version = 0, BlendMode blend = BlendMode::kSrcOver,
                      bool dither = false, const Rect& dirty_hint = {});
  bool BlitNineSlice(uint32_t id_base, const SurfaceView& src, const Rect& src_rect,
                    const NineSliceInsets& insets, const Rect& dst_rect,
                    SampleMode sample = SampleMode::kBilinear, uint32_t content_version = 0,
                    BlendMode blend = BlendMode::kSrcOver, uint8_t opacity = 255,
                    bool dither = false);
  bool BlitTransform(uint32_t id, const SurfaceView& src, const Matrix2D& local_transform,
                     SampleMode sample = SampleMode::kBilinear, uint32_t content_version = 0,
                     BlendMode blend = BlendMode::kSrcOver, uint8_t opacity = 255,
                     bool dither = false, const Rect& dirty_hint = {},
                     EdgeMode edge_mode = EdgeMode::kTransparent);
  bool AlphaMaskTransform(uint32_t id, const SurfaceView& alpha8_src,
                          const Matrix2D& local_transform, Color color,
                          SampleMode sample = SampleMode::kBilinear, uint32_t content_version = 0,
                          BlendMode blend = BlendMode::kSrcOver, bool dither = false,
                          const Rect& dirty_hint = {});

#if MCUI_RENDER_EFFECTS
  bool CustomPixelPass(uint32_t id, const Rect& rect, PixelPassFn fn,
                       const void* user_data = nullptr, uint16_t read_radius = 0,
                       uint32_t content_version = 0, const Rect& dirty_hint = {});
#endif

#if MCUI_RENDER_VECTOR
  bool FillPath(uint32_t id, const PathView& path, const Paint& paint,
                FillRule fill_rule = FillRule::kNonZero,
                const Matrix2D& local_transform = Matrix2D::Identity(),
                uint32_t content_version = 0, BlendMode blend = BlendMode::kSrcOver,
                uint8_t opacity = 255, bool dither = false, const Rect& dirty_hint = {});
  bool StrokePath(uint32_t id, const PathView& path, const Paint& paint, const StrokeStyle& stroke,
                  const Matrix2D& local_transform = Matrix2D::Identity(),
                  uint32_t content_version = 0, BlendMode blend = BlendMode::kSrcOver,
                  uint8_t opacity = 255, bool dither = false, const Rect& dirty_hint = {});
#endif

 private:
  struct ClipScope {
    Rect bounds;
    Rect previous;
  };

  const Rect& ClipBounds() const;
  DrawCmd MakeCommand(uint32_t id, CmdType type, const Rect& bounds, Color color,
                      const Rect& dirty_hint) const;
  void BindAlphaMask(DrawCmd& cmd) const;
  bool PushCommand(DrawCmd cmd);
  Rect GeometryBounds(int64_t left, int64_t top, int64_t right, int64_t bottom) const;
  bool GetPrimitiveTranslation(int64_t& dx, int64_t& dy);
  bool TranslatePrimitive(Point& origin, Rect& dirty_hint, Point* second = nullptr);
#if MCUI_RENDER_TTF
  bool PushTtfText(uint32_t id, Point origin, const char* utf8, std::size_t length,
                   const TtfFont& font, float size_px, Color color, uint32_t content_version,
                   BlendMode blend, bool dither, const Rect& dirty_hint,
                   uint8_t trailing_ellipsis_dots);
#endif
  bool PushSurfaceCommand(DrawCmd cmd, const SurfaceView& src, const Matrix2D& local_transform,
                          SampleMode sample, uint8_t opacity, EdgeMode edge_mode);
  void SetSurfaceGeometry(DrawCmd& cmd, const SurfaceView& src, const Matrix2D& combined,
                          SampleMode sample, uint8_t opacity, EdgeMode edge_mode) const;
#if MCUI_RENDER_VECTOR
  static bool HashVectorPaint(const Paint& paint, uint64_t& hash);
  bool PushPathCommand(DrawCmd cmd, const PathView& path, const Paint& paint,
                       const StrokeStyle& stroke, FillRule fill_rule,
                       const Matrix2D& local_transform, uint8_t opacity);
#endif

  DisplayList& list_;
  Rect viewport_;
  Rect clip_;
  ClipScope clip_stack_[kMaxClipStackDepth]{};
  std::size_t clip_depth_ = 0;
  std::size_t min_clip_depth_ = 0;
  uint8_t z_layer_ = 0;
  Matrix2D transform_{};
  Matrix2D transform_stack_[kMaxTransformStackDepth]{};
  std::size_t transform_depth_ = 0;
  std::size_t min_transform_depth_ = 0;
  QualityHint quality_ = QualityHint::kSmooth;
  const AlphaMaskDesc* alpha_mask_ = nullptr;
  FrameArena* arena_ = nullptr;
  uint32_t truncated_text_count_ = 0;
  uint32_t ignored_transform_cmds_ = 0;
};

}
