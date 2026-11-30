#pragma once

#include <cstdint>

namespace mcui::core {

struct SpringConfig {
  float stiffness = 180.0f;
  float damping = 22.0f;
  float rest_epsilon = 0.01f;
};

struct SpringState {
  float value = 0.0f;
  float velocity = 0.0f;
  float target = 0.0f;
  bool active = false;

  void SetTarget(float new_target);
  void SnapTo(float new_value);
  bool Step(uint32_t dt_ms, const SpringConfig& config = {});
};

struct ScrollConfig {
  float deceleration = 6.0f;
  float min_velocity = 5.0f;
  float max_overscroll = 40.0f;
  SpringConfig bounce_spring{};
};

struct ScrollState {
  float offset = 0.0f;
  float velocity = 0.0f;
  float min_offset = 0.0f;
  float max_offset = 0.0f;
  bool dragging = false;
  bool active = false;

  void SetRange(float min_val, float max_val);
  void BeginDrag();
  void DragBy(float delta, const ScrollConfig& config = {});
  void EndDrag(float release_velocity_px_per_sec);
  bool Step(uint32_t dt_ms, const ScrollConfig& config = {});
};

}
