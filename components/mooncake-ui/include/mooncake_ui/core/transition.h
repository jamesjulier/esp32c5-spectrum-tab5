#pragma once

#include <cstdint>

#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::core {

enum class TransitionKind : uint8_t {
  kNone = 0,
  kFade = 1,
  kSlideLeft = 2,
  kSlideRight = 3,
  kSlideUp = 4,
  kSlideDown = 5,
  kScaleFade = 6,
};

struct TransitionConfig {
  TransitionKind kind = TransitionKind::kSlideLeft;
  SpringConfig spring{};
  float scale_from = 0.92f;
  render::SampleMode sample = render::SampleMode::kBilinear;
  bool dither = false;
};

class SnapshotTransition {
 public:
  void Start(const TransitionConfig& config = {});
  bool Step(uint32_t dt_ms);
  void Cancel();
  void Finish();

  bool Active() const;
  float Progress() const;
  TransitionKind Kind() const;
  const TransitionConfig& Config() const;

  bool Compose(render::Canvas& canvas, uint32_t id_base, const render::Rect& viewport,
               const render::SurfaceView& from_snapshot, const render::SurfaceView& to_snapshot,
               uint32_t from_version = 0, uint32_t to_version = 0) const;

 private:
  TransitionConfig config_{};
  SpringState spring_{.value = 1.0f, .velocity = 0.0f, .target = 1.0f, .active = false};
};

}
