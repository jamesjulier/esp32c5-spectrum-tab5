#include "mooncake_ui/core/transition.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "mooncake_ui/render/matrix.h"

namespace mcui::core {
namespace {

struct SnapshotPlacement {
  float x;
  float y;
  float scale = 1.0f;
  uint8_t opacity = 255;
};

bool FitsIntegerPoint(float value) {
  return value >= std::numeric_limits<int16_t>::min() &&
         value <= std::numeric_limits<int16_t>::max() && value == std::trunc(value);
}

bool BlitSnapshot(render::Canvas& canvas, uint32_t id, const render::SurfaceView& view,
                  uint32_t version, const SnapshotPlacement& placement,
                  bool parent_int_translate, const TransitionConfig& config) {
  const auto [x, y, scale, opacity] = placement;
  if (parent_int_translate && scale == 1.0f && opacity == 255 && FitsIntegerPoint(x) &&
      FitsIntegerPoint(y)) {
    return canvas.BlitSurface(id, view, {static_cast<int16_t>(x), static_cast<int16_t>(y)},
                              version, render::BlendMode::kSrcOver, config.dither);
  }
  const auto matrix = render::Matrix2D::Multiply(render::Matrix2D::Translate(x, y),
                                                  render::Matrix2D::Scale(scale, scale));
  return canvas.BlitTransform(id, view, matrix, config.sample, version, render::BlendMode::kSrcOver,
                              opacity, config.dither, {}, render::EdgeMode::kClamp);
}

}

void SnapshotTransition::Start(const TransitionConfig& config) {
  config_ = config;
  if (config_.kind == TransitionKind::kNone) {
    spring_.SnapTo(1.0f);
  } else {
    spring_ = {.value = 0.0f, .velocity = 0.0f, .target = 1.0f, .active = true};
  }
}

bool SnapshotTransition::Step(uint32_t dt_ms) {
  return spring_.active && spring_.Step(dt_ms, config_.spring);
}

void SnapshotTransition::Cancel() { spring_.SnapTo(1.0f); }

void SnapshotTransition::Finish() { spring_.SnapTo(1.0f); }

bool SnapshotTransition::Active() const { return spring_.active; }

float SnapshotTransition::Progress() const { return spring_.value; }

TransitionKind SnapshotTransition::Kind() const { return config_.kind; }

const TransitionConfig& SnapshotTransition::Config() const { return config_; }

bool SnapshotTransition::Compose(render::Canvas& canvas, uint32_t id_base,
                                 const render::Rect& viewport,
                                 const render::SurfaceView& from_snapshot,
                                 const render::SurfaceView& to_snapshot,
                                 uint32_t from_version, uint32_t to_version) const {
  const render::Matrix2D parent = canvas.Transform();
  if (viewport.Empty() || !parent.IsFinite()) {
    return true;
  }
  const render::Rect device_clip = parent.TransformBounds(viewport);
  if (device_clip.Empty()) {
    return true;
  }

  const bool from_valid = from_snapshot.Valid();
  const bool to_valid = to_snapshot.Valid();
  const float raw = std::isfinite(spring_.value) ? spring_.value : 1.0f;
  const float alpha_t = std::clamp(raw, 0.0f, 1.0f);
  const auto to_alpha = static_cast<uint8_t>(std::lround(alpha_t * 255.0f));
  const auto from_solo_alpha = static_cast<uint8_t>(255u - to_alpha);
  const float motion_t = std::clamp(raw, -0.25f, 1.25f);

  SnapshotPlacement from{static_cast<float>(viewport.x), static_cast<float>(viewport.y)};
  SnapshotPlacement to = from;
  float travel_x = 0.0f;
  float travel_y = 0.0f;
  switch (config_.kind) {
    case TransitionKind::kNone:
      from.opacity = 0;
      break;
    case TransitionKind::kSlideLeft:
      travel_x = -viewport.width;
      break;
    case TransitionKind::kSlideRight:
      travel_x = viewport.width;
      break;
    case TransitionKind::kSlideUp:
      travel_y = -viewport.height;
      break;
    case TransitionKind::kSlideDown:
      travel_y = viewport.height;
      break;
    case TransitionKind::kScaleFade: {
      const float scale_from = config_.scale_from;
      const float start = std::isfinite(scale_from) && scale_from > 0.0f
                              ? std::clamp(scale_from, 0.1f, 2.0f)
                              : 0.92f;
      to.scale = std::clamp(start + (1.0f - start) * motion_t, 0.1f, 2.0f);
      to.x += (viewport.width - to_snapshot.width * to.scale) * 0.5f;
      to.y += (viewport.height - to_snapshot.height * to.scale) * 0.5f;
      [[fallthrough]];
    }
    case TransitionKind::kFade:
      from.opacity = to_valid ? 255 : from_solo_alpha;
      to.opacity = to_alpha;
      break;
  }
  from.x += travel_x * motion_t;
  from.y += travel_y * motion_t;
  to.x -= travel_x * (1.0f - motion_t);
  to.y -= travel_y * (1.0f - motion_t);

  const bool draw_from = from_valid && from.opacity > 0;
  const bool draw_to = to_valid && to.opacity > 0;
  if (!draw_from && !draw_to) {
    return true;
  }

  const render::ClipGuard guard = canvas.EnterClipScope(device_clip);
  if (!guard.active) {
    return false;
  }
  const bool parent_int_translate = parent.a == 1.0f && parent.b == 0.0f && parent.c == 0.0f &&
                                    parent.d == 1.0f && parent.tx == std::trunc(parent.tx) &&
                                    parent.ty == std::trunc(parent.ty);
  const uint32_t base = std::min(id_base, std::numeric_limits<uint32_t>::max() - 1u);
  const bool ok =
      (!draw_from ||
       BlitSnapshot(canvas, base, from_snapshot, from_version, from, parent_int_translate,
                    config_)) &&
      (!draw_to ||
       BlitSnapshot(canvas, base + 1, to_snapshot, to_version, to, parent_int_translate, config_));
  canvas.ExitClipScope(guard);
  return ok;
}

}
