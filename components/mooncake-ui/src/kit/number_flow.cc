#include "mooncake_ui/kit/number_flow.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <new>

#include "kit_internal.h"
#include "mooncake_ui/kit/state_store.h"

namespace mcui::kit {
namespace {

using render::Canvas;
using render::Color;
using render::Rect;
using render::TextAlign;

constexpr KitStateOps kNumberFlowOps{
    .type_tag = core::HashId("mcui::kit::NumberFlowState"),
    .size = sizeof(NumberFlowState),
    .alignment = alignof(NumberFlowState),
    .construct = [](void* mem) { new (mem) NumberFlowState{}; },
    .destroy = [](void* mem) { static_cast<NumberFlowState*>(mem)->~NumberFlowState(); },
    .is_active = [](const void* mem) {
      return static_cast<const NumberFlowState*>(mem)->IsActive();
    },
};

constexpr const char* kDigits[]{"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
constexpr uint64_t kScales[]{1, 10, 100, 1000, 10000, 100000, 1000000};

struct Digits {
  std::array<uint8_t, NumberFlowState::kMaxIntDigits> integer{};
  std::array<uint8_t, NumberFlowState::kMaxFracDigits> fraction{};
  uint8_t integer_count = 0;
  uint8_t precision = 0;
  bool zero = false;
  bool negative = false;
  bool valid = false;
};

Digits Normalize(double value, uint8_t precision, uint8_t min_integer_digits) {
  if (!std::isfinite(value)) {
    return {};
  }
  Digits digits;
  digits.valid = true;
  digits.precision = std::min<uint8_t>(precision, NumberFlowState::kMaxFracDigits);
  const auto scale = kScales[digits.precision];
  const double clamped = std::min(std::abs(value) * scale, 9000000000000000.0);
  const auto scaled = static_cast<uint64_t>(std::round(clamped));
  digits.zero = scaled == 0;
  digits.negative = value < 0.0 && !digits.zero;

  auto fraction = scaled % scale;
  for (int i = digits.precision - 1; i >= 0; --i) {
    digits.fraction[i] = fraction % 10;
    fraction /= 10;
  }

  auto integer = scaled / scale;
  const auto minimum = std::clamp<uint8_t>(min_integer_digits, 1, digits.integer.size());
  do {
    digits.integer[digits.integer_count++] = integer % 10;
    integer /= 10;
  } while (integer != 0 || digits.integer_count < minimum);
  return digits;
}

void Remember(NumberFlowState& state, const Digits& digits, double value) {
  state.initialized = true;
  state.last_valid = digits.valid;
  state.last_negative = digits.negative;
  state.last_value = value;
  state.active_int_digits = digits.integer_count;
  state.active_frac_digits = digits.precision;
}

void ResetSlot(NumberFlowDigitSlot& slot, bool present, int digit) {
  slot = {};
  if (present) {
    slot.present = true;
    slot.roll.SnapTo(static_cast<float>(digit));
    slot.opacity.SnapTo(1.0f);
  }
}

int Mod10(int64_t value) { return static_cast<int>((value % 10 + 10) % 10); }

int Direction(NumberFlowDirection direction, double value, double previous) {
  if (direction == NumberFlowDirection::kAuto) {
    return value >= previous ? 1 : -1;
  }
  return direction == NumberFlowDirection::kDown ? -1 : 1;
}

float RollTarget(float current, int digit, int direction) {
  if (direction > 0) {
    const auto base = static_cast<int64_t>(std::ceil(current));
    return static_cast<float>(base + Mod10(digit - Mod10(base)));
  }
  const auto base = static_cast<int64_t>(std::floor(current));
  return static_cast<float>(base - Mod10(Mod10(base) - digit));
}

void FadeTo(NumberFlowDigitSlot& slot, float target) {
  auto& opacity = slot.opacity;
  if ((target - opacity.value) * opacity.velocity < 0.0f) {
    opacity.velocity = 0.0f;
  }
  opacity.SetTarget(target);
}

bool Retarget(NumberFlowDigitSlot& slot, int digit, int direction, uint32_t delay) {
  const bool entering = !slot.present;
  const bool returning = slot.exiting;
  const float old_target = slot.has_pending ? slot.pending_target : slot.roll.target;
  if (!entering && !returning && Mod10(std::llround(old_target)) == digit) {
    return false;
  }
  if (entering) {
    slot.present = true;
    slot.roll.SnapTo(static_cast<float>(digit - direction));
    slot.opacity.SnapTo(0.0f);
  }
  if (entering || returning) {
    slot.exiting = false;
    FadeTo(slot, 1.0f);
  }
  const float target = RollTarget(slot.roll.value, digit, direction);
  if (slot.roll.velocity * direction < 0.0f) {
    slot.roll.velocity = 0.0f;
  }
  slot.roll_dir = static_cast<int8_t>(direction);
  if (!entering && target == old_target) {
    slot.roll.SetTarget(target);
    return false;
  }
  slot.pending_target = target;
  slot.has_pending = true;
  slot.delay_remaining_ms = delay;
  return true;
}

void RetargetDigits(NumberFlowState& state, const Digits& digits, const NumberFlowProps& props) {
  const int direction = Direction(props.direction, props.value, state.last_value);
  uint32_t rank = 0;
  const auto retarget = [&](NumberFlowDigitSlot& slot, int digit) {
    const auto delay = std::min<uint32_t>(300u, rank * props.stagger_ms);
    rank += Retarget(slot, digit, direction, delay);
  };
  for (int i = digits.precision - 1; i >= 0; --i) {
    retarget(state.frac_slots[i], digits.fraction[i]);
  }
  for (int i = 0; i < digits.integer_count; ++i) {
    retarget(state.int_slots[i], digits.integer[i]);
  }
  for (auto i = digits.integer_count; i < digits.integer.size(); ++i) {
    auto& slot = state.int_slots[i];
    if (slot.present && !slot.exiting) {
      slot.exiting = true;
      slot.has_pending = false;
      slot.delay_remaining_ms = 0;
      FadeTo(slot, 0.0f);
    }
  }
  Remember(state, digits, props.value);
}

void StopIfStalled(core::SpringState& spring, float previous, float velocity, uint32_t dt_ms) {
  if (dt_ms > 0 && spring.active && spring.value == previous && spring.velocity == velocity) {
    spring.SnapTo(spring.target);
  }
}

void StepSpring(core::SpringState& spring, uint32_t dt_ms, const core::SpringConfig& config) {
  const float previous = spring.value;
  const float velocity = spring.velocity;
  spring.Step(dt_ms, config);
  StopIfStalled(spring, previous, velocity, dt_ms);
}

void StepDirectedSpring(core::SpringState& spring, int direction, uint32_t dt_ms,
                        const core::SpringConfig& config) {
  if (!spring.active || dt_ms == 0) {
    return;
  }
  const float previous = spring.value;
  const float velocity = spring.velocity;
  spring.Step(dt_ms, config);
  StopIfStalled(spring, previous, velocity, dt_ms);
  if (direction > 0) {
    if (spring.value >= spring.target) {
      spring.SnapTo(spring.target);
    } else if (spring.value < previous) {
      spring.value = previous;
      spring.velocity = std::max(0.0f, spring.velocity);
    }
  } else if (direction < 0) {
    if (spring.value <= spring.target) {
      spring.SnapTo(spring.target);
    } else if (spring.value > previous) {
      spring.value = previous;
      spring.velocity = std::min(0.0f, spring.velocity);
    }
  }
}

void StepSlot(NumberFlowDigitSlot& slot, uint32_t dt_ms, const core::SpringConfig& config) {
  if (!slot.present || !slot.IsActive()) {
    return;
  }
  auto remaining = dt_ms;
  if (slot.has_pending) {
    const auto consumed = std::min(remaining, slot.delay_remaining_ms);
    slot.delay_remaining_ms -= consumed;
    remaining -= consumed;
    if (slot.delay_remaining_ms == 0) {
      slot.has_pending = false;
      slot.roll.SetTarget(slot.pending_target);
    }
  }
  const auto fade_dt = slot.opacity.value == 0.0f && !slot.exiting ? remaining : dt_ms;
  StepDirectedSpring(slot.opacity, slot.exiting ? -1 : 1, fade_dt, config);
  if (slot.exiting && !slot.opacity.active && slot.opacity.value <= 0.01f) {
    slot = {};
    return;
  }
  if (slot.has_pending) {
    return;
  }
  StepDirectedSpring(slot.roll, slot.roll_dir, remaining, config);
  if (!slot.exiting && !slot.roll.active) {
    slot.roll.SnapTo(static_cast<float>(Mod10(std::llround(slot.roll.value))));
    slot.roll_dir = 0;
  }
}

struct TextMetrics {
  int height = 0;
  int digit_width = 0;
  int prefix_width = 0;
  int suffix_width = 0;
  int sign_width = 0;
  int decimal_width = 0;
  int comma_width = 0;
  int placeholder_width = 0;
  int integer_columns = 0;
  int width = 0;
  const char* sign = nullptr;
};

int DisplayIntegerColumns(const NumberFlowState& state) {
  for (int i = static_cast<int>(NumberFlowState::kMaxIntDigits) - 1; i >= state.active_int_digits;
       --i) {
    if (state.int_slots[i].present && state.int_slots[i].exiting) {
      return i + 1;
    }
  }
  return state.active_int_digits;
}

TextMetrics Measure(const NumberFlowState& state, const Digits& digits,
                    const NumberFlowProps& props, const Theme& theme) {
  const auto width = [&](const char* text) { return internal::TextWidth(text, props.role, theme); };
  TextMetrics metrics{.height = internal::TextHeight(props.role, theme),
                      .prefix_width = width(props.prefix),
                      .suffix_width = width(props.suffix)};
  metrics.width = metrics.prefix_width + metrics.suffix_width;
  if (!digits.valid) {
    metrics.placeholder_width = width("--");
    metrics.width += metrics.placeholder_width;
    return metrics;
  }
  for (const auto* digit : kDigits) {
    metrics.digit_width = std::max(metrics.digit_width, width(digit));
  }
  if (digits.negative) {
    metrics.sign = "-";
  } else if (props.show_plus_sign && !digits.zero) {
    metrics.sign = "+";
  }
  metrics.sign_width = width(metrics.sign);
  metrics.integer_columns = DisplayIntegerColumns(state);
  metrics.comma_width = props.thousands_separator ? width(",") : 0;
  metrics.decimal_width = digits.precision > 0 ? width(".") : 0;
  metrics.width += metrics.sign_width + metrics.decimal_width +
                   (metrics.integer_columns + digits.precision) * metrics.digit_width +
                   (metrics.integer_columns - 1) / 3 * metrics.comma_width;
  return metrics;
}

class NumberLine {
 public:
  NumberLine(Canvas& canvas, core::WidgetId id, const Rect& rect, const NumberFlowProps& props,
             const Theme& theme, Color color, const TextMetrics& metrics, float width, void* data)
      : canvas_(canvas),
        id_(id),
        rect_(rect),
        props_(props),
        theme_(theme),
        color_(color),
        metrics_(metrics),
        data_(data),
        x_(rect.x),
        y_(rect.y + std::max(0, (rect.height - metrics.height) / 2)) {
    const float spare = std::max(0.0f, rect.width - width);
    if (props.align == TextAlign::kCenter) {
      const int room = std::max(0, rect.width - metrics.width);
      x_ += std::min(static_cast<int>(std::lround(spare * 0.5f)), room);
    } else if (props.align == TextAlign::kRight) {
      const auto edge = std::lround(std::min(static_cast<float>(rect.width), spare + width));
      const int packed_start = std::max(0L, edge - metrics.width);
      const int animated_start = std::max(0L, edge - std::lround(width));
      x_ += packed_start;
      leading_gap_ = packed_start - std::min(packed_start, animated_start);
    }
  }

  void LeadingText(uint32_t id, const char* text, int width) {
    Draw(id, text, width, x_ - leading_gap_, y_, color_, TextAlign::kLeft);
    x_ += width;
  }

  void Text(uint32_t id, const char* text, int width) {
    Draw(id, text, width, x_, y_, color_, TextAlign::kLeft);
    x_ += width;
  }

  void Digit(uint32_t id, const NumberFlowDigitSlot& slot) {
    const float base = std::floor(slot.roll.value);
    const float fraction = slot.roll.value - base;
    const int digit = Mod10(static_cast<int64_t>(base));
    const float opacity = std::clamp(slot.opacity.value, 0.0f, 1.0f);
    const int y = y_ - std::lround(fraction * metrics_.height);
    const float outgoing = props_.roll_crossfade ? 1.0f - fraction * 0.65f : 1.0f;
    Draw(id, kDigits[digit], metrics_.digit_width, x_, y,
         internal::ScaleAlpha(color_, opacity * outgoing), TextAlign::kCenter);
    if (fraction > 0.001f) {
      const float incoming = props_.roll_crossfade ? 0.35f + fraction * 0.65f : 1.0f;
      Draw(id + 1, kDigits[(digit + 1) % 10], metrics_.digit_width, x_, y + metrics_.height,
           internal::ScaleAlpha(color_, opacity * incoming), TextAlign::kCenter);
    }
    x_ += metrics_.digit_width;
  }

 private:
  void Draw(uint32_t id, const char* text, int width, int x, int y, Color color, TextAlign align) {
    if (width <= 0 || x > 32767 || y < -32768 || y > 32767 || y_ > 32767) {
      return;
    }
    const Rect box{static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(width),
                   static_cast<int16_t>(metrics_.height)};
    const Rect slot{box.x, static_cast<int16_t>(y_), box.width, box.height};
    internal::CountDropped(
        data_, internal::DrawClippedText(canvas_, SubDrawId(id_, id), box, slot.Intersect(rect_),
                                         text, props_.role, color, theme_, align));
  }

  Canvas& canvas_;
  core::WidgetId id_;
  const Rect& rect_;
  const NumberFlowProps& props_;
  const Theme& theme_;
  Color color_;
  const TextMetrics& metrics_;
  void* data_;
  int x_;
  int y_;
  int leading_gap_ = 0;
};

struct NumberFlowPaint {
  const TextMetrics& metrics;
  PageDiagnostics& diagnostics;
};

void DrawNumberFlow(Canvas& canvas, core::WidgetId id, const Rect& rect,
                    const NumberFlowProps& props, const NumberFlowState* state, const Theme& theme,
                    void* data) {
  const auto& paint = *static_cast<NumberFlowPaint*>(data);
  const auto& metrics = paint.metrics;
  const auto base_color =
      props.role == TextRole::kCaption ? theme.text_secondary : theme.text_primary;
  const auto color = props.use_color_override ? props.color_override : base_color;
  NumberLine line(canvas, id, rect, props, theme, color, metrics, state->content_width.value,
                  &paint.diagnostics);
  line.LeadingText(0, props.prefix, metrics.prefix_width);
  if (state->last_valid) {
    line.LeadingText(1, metrics.sign, metrics.sign_width);
    for (int i = metrics.integer_columns - 1; i >= 0; --i) {
      line.Digit(100 + 2 * i, state->int_slots[i]);
      if (i > 0 && i % 3 == 0 && props.thousands_separator) {
        line.Text(9 + i / 3, ",", metrics.comma_width);
      }
    }
    line.Text(2, ".", metrics.decimal_width);
    for (int i = 0; i < state->active_frac_digits; ++i) {
      line.Digit(200 + 2 * i, state->frac_slots[i]);
    }
  } else {
    line.Text(4, "--", metrics.placeholder_width);
  }
  line.Text(3, props.suffix, metrics.suffix_width);
}

}

NumberFlowState* KitStateStore::GetOrCreateNumberFlow(core::WidgetId id) {
  return GetOrCreate<NumberFlowState>(id, kNumberFlowOps);
}

NumberFlowState* KitStateStore::FindNumberFlow(core::WidgetId id) {
  return Find<NumberFlowState>(id, kNumberFlowOps.type_tag);
}

const NumberFlowState* KitStateStore::FindNumberFlow(core::WidgetId id) const {
  return Find<NumberFlowState>(id, kNumberFlowOps.type_tag);
}

void NumberFlowState::SnapTo(double value, uint8_t precision, uint8_t min_integer_digits) {
  const auto digits = Normalize(value, precision, min_integer_digits);
  for (std::size_t i = 0; i < digits.integer.size(); ++i) {
    ResetSlot(int_slots[i], i < digits.integer_count, digits.integer[i]);
  }
  for (std::size_t i = 0; i < digits.fraction.size(); ++i) {
    ResetSlot(frac_slots[i], i < digits.precision, digits.fraction[i]);
  }
  Remember(*this, digits, value);
  active = false;
  width_initialized = false;
  if (!digits.valid) {
    content_width.SnapTo(content_width.value);
  }
}

NumberFlowResult PageBuilder::NumberFlow(const NumberFlowProps& props) {
  const auto id = ResolveId(props.id);
  NumberFlowState fallback;
  auto* retained = props.state;
  if (measuring_) {
    const auto* previous = retained;
    if (previous == nullptr && measurement_kit_state_ != nullptr) {
      previous = measurement_kit_state_->FindNumberFlow(id);
    }
    if (previous != nullptr) {
      fallback = *previous;
      retained = &fallback;
    }
  } else if (retained == nullptr && context_.kit_state != nullptr && id != core::kInvalidWidgetId) {
    retained = context_.kit_state->GetOrCreateNumberFlow(id);
    diagnostics_.dropped_slots += retained == nullptr;
  }

  auto& state = retained == nullptr ? fallback : *retained;
  const auto digits = Normalize(props.value, props.precision, props.min_integer_digits);
  const bool animate = retained != nullptr && ResolveMotion(props.motion);
  const bool reset = !animate || !state.initialized || !state.last_valid || !digits.valid ||
                     state.active_frac_digits != digits.precision;
  if (reset) {
    state.SnapTo(props.value, props.precision, props.min_integer_digits);
  } else {
    if (state.last_value != props.value || state.last_negative != digits.negative ||
        state.active_int_digits != digits.integer_count) {
      RetargetDigits(state, digits, props);
    }
    for (auto& slot : state.int_slots) {
      StepSlot(slot, context_.dt_ms, props.spring);
    }
    for (auto& slot : state.frac_slots) {
      StepSlot(slot, context_.dt_ms, props.spring);
    }
  }
  const auto metrics = Measure(state, digits, props, theme_);
  if (reset || !state.width_initialized) {
    state.content_width.SnapTo(static_cast<float>(metrics.width));
    state.width_initialized = true;
  } else {
    state.content_width.SetTarget(static_cast<float>(metrics.width));
    StepSpring(state.content_width, context_.dt_ms, props.spring);
  }
  state.active = state.IsActive();

  const bool intrinsic = layouts_[depth_ - 1].layout == Layout::kHorizontal && props.width == 0;
  const int width =
      intrinsic ? static_cast<int>(std::clamp<double>(
                      std::ceil(state.content_width.value), 0.0,
                      std::numeric_limits<int>::max() - std::numeric_limits<int16_t>::max()))
                : props.width;
  const int height = props.height > 0 ? props.height : metrics.height + 4;
  const auto rect = AllocateRect(width, height, intrinsic).ToRect();
  if (IsVisible(rect)) {
    const auto custom = styles_.draw_number_flow;
    NumberFlowPaint paint{metrics, diagnostics_};
    internal::Draw(context_, rect, custom ? custom : DrawNumberFlow, id, rect, props,
                   custom ? retained : &state, theme_, custom ? styles_.user_data : &paint);
  }
  return {.rect = rect, .animating = state.active};
}

}
