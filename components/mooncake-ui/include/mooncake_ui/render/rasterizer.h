#pragma once

#include <cstdint>

#include "mooncake_ui/render/draw_cmd.h"
#include "mooncake_ui/render/matrix.h"
#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

class DisplayList;

struct BlitSurfaceRequest {
  SurfaceView src{};
  Matrix2D transform = Matrix2D::Identity();
  uint8_t opacity = 255;
  BlendMode blend_mode = BlendMode::kSrcOver;
  SampleMode sample_mode = SampleMode::kNearest;
  EdgeMode edge_mode = EdgeMode::kClamp;
  Color tint_color{};
};

class IBlitFillAccelerator {
 public:
  virtual ~IBlitFillAccelerator() = default;
  virtual bool TryFillRect(const Surface& target, const Point& target_origin,
                           const Rect& clip_screen, Color color, BlendMode blend_mode) {
    (void)target;
    (void)target_origin;
    (void)clip_screen;
    (void)color;
    (void)blend_mode;
    return false;
  }
  virtual bool TryBlitSurface(const Surface& target, const Point& target_origin,
                              const Rect& clip_screen, const BlitSurfaceRequest& request) {
    (void)target;
    (void)target_origin;
    (void)clip_screen;
    (void)request;
    return false;
  }
  virtual void FinishSurface(const Surface& target) { (void)target; }
};

class IRasterizer {
 public:
  virtual ~IRasterizer() = default;
  virtual RenderStatus PrepareFrame(const DisplayList&, const Rect&) { return RenderStatus::kOk; }
  virtual void FillRectRaw(const Surface& target, const Point& target_origin,
                           const Rect& clip_screen, Color color, const IMaskSpanProvider* mask) = 0;
  virtual void Draw(const Surface& target, const Point& target_origin, const Rect& clip_screen,
                    const DrawCmd& cmd, const IMaskSpanProvider* mask) = 0;
  virtual void FinishSurface(const Surface&) {}
};

}
