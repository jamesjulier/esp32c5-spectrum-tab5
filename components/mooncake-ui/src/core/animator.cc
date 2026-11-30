#include "mooncake_ui/core/animator.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mcui::core {
namespace {

bool IsPositive(float value) { return std::isfinite(value) && value > 0.0f; }

float FiniteFloat(double value) {
  constexpr double kMax = std::numeric_limits<float>::max();
  return static_cast<float>(std::clamp(value, -kMax, kMax));
}

bool ValidSpring(const SpringConfig& config) {
  return IsPositive(config.stiffness) && IsPositive(config.damping) &&
         IsPositive(config.rest_epsilon);
}

bool AtRest(double error, double velocity, float epsilon) {
  return std::abs(error) <= epsilon && std::abs(velocity) <= epsilon;
}

struct SpringOffset {
  double error;
  double scaled_velocity;
};

struct SpringStep {
  double error_from_error;
  double error_from_velocity;
  double velocity_from_error;
  double velocity_from_velocity;

  void Apply(SpringOffset& state) const {
    const auto [error, velocity] = state;
    state.error += error_from_error * error + error_from_velocity * velocity;
    state.scaled_velocity += velocity_from_error * error + velocity_from_velocity * velocity;
  }

  SpringStep Doubled() const {
    const auto [ee, ev, ve, vv] = *this;
    const double cross = ev * ve;
    const double off_diagonal = 2.0 + ee + vv;
    return {ee * (2.0 + ee) + cross, ev * off_diagonal, ve * off_diagonal, vv * (2.0 + vv) + cross};
  }
};

void ApplyRemainingSteps(SpringOffset& state, SpringStep step, double count) {
  while (count >= 1.0) {
    if (std::fmod(count, 2.0) != 0.0) {
      step.Apply(state);
    }
    count = std::floor(count * 0.5);
    if (count >= 1.0) {
      step = step.Doubled();
    }
  }
}

void AdvanceSpring(SpringState& spring, double seconds, const SpringConfig& config,
                   bool stop_at_target = false) {
  if (!ValidSpring(config) || !std::isfinite(spring.value) || !std::isfinite(spring.velocity) ||
      !std::isfinite(spring.target)) {
    spring.SnapTo(spring.target);
    return;
  }
  if (!spring.active) {
    return;
  }

  const double frequency = std::sqrt(static_cast<double>(config.stiffness));
  SpringOffset state{static_cast<double>(spring.value) - spring.target,
                     spring.velocity / frequency};
  const bool positive_side = state.error == 0.0 ? spring.velocity > 0.0f : state.error > 0.0;
  const auto finished = [&] {
    const bool crossed = positive_side ? state.error <= 0.0 : state.error >= 0.0;
    return (stop_at_target && crossed) ||
           AtRest(state.error, state.scaled_velocity * frequency, config.rest_epsilon);
  };
  if (AtRest(state.error, spring.velocity, config.rest_epsilon)) {
    spring.SnapTo(spring.target);
    return;
  }
  if (seconds == 0.0) {
    return;
  }

  const double max_step = std::min({0.01, 0.5 / frequency, 1.0 / config.damping});
  const double count = std::ceil(seconds / max_step);
  const double dt = seconds / count;
  const double advance = frequency * dt;
  const double damping = config.damping * dt;
  const double retained_velocity = 1.0 - damping;

  constexpr int kMaxIndividualSteps = 1024;
  const int individual_steps = static_cast<int>(std::min<double>(count, kMaxIndividualSteps));
  for (int i = 0; i < individual_steps; ++i) {
    state.scaled_velocity = retained_velocity * state.scaled_velocity - advance * state.error;
    state.error += advance * state.scaled_velocity;
    if (finished()) {
      spring.SnapTo(spring.target);
      return;
    }
  }
  const SpringStep step{-advance * advance, advance * retained_velocity, -advance, -damping};
  ApplyRemainingSteps(state, step, count - individual_steps);

  if (finished() || !std::isfinite(state.error) || !std::isfinite(state.scaled_velocity)) {
    spring.SnapTo(spring.target);
  } else {
    spring.value = FiniteFloat(state.error + spring.target);
    spring.velocity = FiniteFloat(state.scaled_velocity * frequency);
  }
}

float Nonnegative(float value) { return std::isfinite(value) ? std::max(0.0f, value) : 0.0f; }

bool OutsideRange(const ScrollState& scroll) {
  return scroll.offset < scroll.min_offset || scroll.offset > scroll.max_offset;
}

void Bounce(ScrollState& scroll, float boundary, double seconds, const ScrollConfig& config) {
  const double limit = Nonnegative(config.max_overscroll);
  if (limit == 0.0) {
    scroll.offset = boundary;
    scroll.velocity = 0.0f;
    scroll.active = false;
    return;
  }

  SpringState spring{
      .value = scroll.offset, .velocity = scroll.velocity, .target = boundary, .active = true};
  AdvanceSpring(spring, seconds, config.bounce_spring, true);
  const double distance = static_cast<double>(spring.value) - boundary;
  if (std::abs(distance) > limit) {
    spring.value = FiniteFloat(boundary + std::copysign(limit, distance));
    if ((distance > 0.0) == (spring.velocity > 0.0f)) {
      spring.velocity = 0.0f;
    }
  }
  scroll.offset = spring.value;
  scroll.velocity = spring.velocity;
  scroll.active = spring.active && (scroll.offset != boundary || scroll.velocity != 0.0f);
}

void Coast(ScrollState& scroll, double seconds, const ScrollConfig& config) {
  const double min_speed = Nonnegative(config.min_velocity);
  const double speed = std::abs(scroll.velocity);
  if (!IsPositive(config.deceleration) || speed == 0.0 || speed < min_speed) {
    scroll.velocity = 0.0f;
    scroll.active = false;
    return;
  }
  if (seconds == 0.0) {
    return;
  }

  const double decay = config.deceleration;
  const double time_to_stop = min_speed > 0.0 ? std::log(speed / min_speed) / decay : seconds;
  const double coast_time = std::min(seconds, time_to_stop);
  const double distance = -std::expm1(-decay * coast_time) * speed / decay;
  const bool forward = scroll.velocity > 0.0f;
  const float boundary = forward ? scroll.max_offset : scroll.min_offset;
  const double gap = std::abs(static_cast<double>(boundary) - scroll.offset);
  const double remaining_speed = speed * std::exp(-decay * coast_time);

  if (distance > gap) {
    const double crossing_speed = std::max(0.0, speed - gap * decay);
    const double crossing_time =
        crossing_speed > 0.0 ? -std::log1p(-gap * decay / speed) / decay : coast_time;
    scroll.offset = boundary;
    scroll.velocity = static_cast<float>(std::copysign(crossing_speed, scroll.velocity));
    Bounce(scroll, boundary, std::max(0.0, seconds - crossing_time), config);
    return;
  }

  scroll.offset = FiniteFloat(scroll.offset + (forward ? distance : -distance));
  scroll.velocity = seconds >= time_to_stop && min_speed > 0.0
                        ? 0.0f
                        : static_cast<float>(std::copysign(remaining_speed, scroll.velocity));
  scroll.active = scroll.velocity != 0.0f;
}

}

void SpringState::SetTarget(float new_target) {
  target = new_target;
  active = value != target || velocity != 0.0f;
}

void SpringState::SnapTo(float new_value) {
  value = target = std::isfinite(new_value) ? new_value : 0.0f;
  velocity = 0.0f;
  active = false;
}

bool SpringState::Step(uint32_t dt_ms, const SpringConfig& config) {
  const SpringState previous = *this;
  AdvanceSpring(*this, dt_ms / 1000.0, config);
  return value != previous.value || velocity != previous.velocity || target != previous.target ||
         active != previous.active;
}

void ScrollState::SetRange(float min_val, float max_val) {
  min_offset = std::isfinite(min_val) ? min_val : 0.0f;
  max_offset = std::isfinite(max_val) ? std::max(min_offset, max_val) : min_offset;
  active = !dragging && (velocity != 0.0f || OutsideRange(*this));
}

void ScrollState::BeginDrag() {
  dragging = true;
  active = false;
  velocity = 0.0f;
}

void ScrollState::DragBy(float delta, const ScrollConfig& config) {
  if (!dragging || !std::isfinite(delta) || !std::isfinite(min_offset) ||
      !std::isfinite(max_offset) || min_offset > max_offset) {
    return;
  }
  const double limit = Nonnegative(config.max_overscroll);
  const double current = std::isfinite(offset) ? offset : 0.0;
  offset = FiniteFloat(
      std::clamp(current + delta, static_cast<double>(min_offset) - limit, max_offset + limit));
}

void ScrollState::EndDrag(float release_velocity_px_per_sec) {
  dragging = false;
  velocity = std::isfinite(release_velocity_px_per_sec) ? release_velocity_px_per_sec : 0.0f;
  active = velocity != 0.0f || OutsideRange(*this);
}

bool ScrollState::Step(uint32_t dt_ms, const ScrollConfig& config) {
  const ScrollState previous = *this;
  if (!std::isfinite(min_offset) || !std::isfinite(max_offset) || min_offset > max_offset) {
    SetRange(min_offset, max_offset);
  }
  if (!std::isfinite(offset)) {
    offset = min_offset;
  }
  if (!std::isfinite(velocity)) {
    velocity = 0.0f;
  }

  if (!dragging && active) {
    const double seconds = dt_ms / 1000.0;
    if (OutsideRange(*this)) {
      Bounce(*this, std::clamp(offset, min_offset, max_offset), seconds, config);
    } else {
      Coast(*this, seconds, config);
    }
  }
  return offset != previous.offset || velocity != previous.velocity ||
         min_offset != previous.min_offset || max_offset != previous.max_offset ||
         active != previous.active;
}

}
