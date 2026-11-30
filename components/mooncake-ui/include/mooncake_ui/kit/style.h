#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/core/behaviors.h"
#include "mooncake_ui/core/id.h"
#include "mooncake_ui/core/observable.h"
#include "mooncake_ui/kit/number_flow.h"
#include "mooncake_ui/kit/roller.h"
#include "mooncake_ui/kit/theme.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/text_layout.h"
#include "mooncake_ui/render/types.h"
#if MCUI_RENDER_EFFECTS
#include "mooncake_ui/render/effects.h"
#endif

namespace mcui::kit {

struct LabelProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* text = "";
  TextRole role = TextRole::kBody;
  render::Color color_override{};
  bool use_color_override = false;
  int16_t width = 0;
  int16_t height = 0;
  render::TextAlign align = render::TextAlign::kLeft;
  int16_t max_lines = 1;
  int16_t line_spacing = 0;
  bool wrap = false;
  bool ellipsis = false;
};

enum class ImageFit : uint8_t {
  kContain = 0,
  kCover = 1,
  kFill = 2,
  kCenter = 3,
};

struct ImageProps {
  core::WidgetId id = core::kInvalidWidgetId;
  render::SurfaceView surface{};
  render::Rect src_rect{};
  ImageFit fit = ImageFit::kContain;
  render::SampleMode sample = render::SampleMode::kBilinear;
  render::BlendMode blend = render::BlendMode::kSrcOver;
  uint8_t opacity = 255;
  uint32_t content_version = 0;
  bool dither = false;
  int16_t width = 0;
  int16_t height = 0;
};

struct BackdropProps {
  core::WidgetId id = core::kInvalidWidgetId;
  render::Color fallback_tint = render::Color::FromHex(0x000000, 140);
  int16_t width = 0;
  int16_t height = 0;
  uint32_t content_version = 0;
#if MCUI_RENDER_EFFECTS
  const render::StackBlurPassParams* blur = nullptr;
#endif
};

struct DividerProps {
  core::WidgetId id = core::kInvalidWidgetId;
  int16_t thickness = 0;
};

struct ProgressBarProps {
  core::WidgetId id = core::kInvalidWidgetId;
  float value = 0.0f;
  int16_t width = 0;
  int16_t height = 0;
  MotionMode motion = MotionMode::kInherit;
};

struct ProgressArcProps {
  core::WidgetId id = core::kInvalidWidgetId;
  float value = 0.0f;
  int16_t size = 64;
  int16_t thickness = 6;
  MotionMode motion = MotionMode::kInherit;
};

enum class ButtonVariant : uint8_t {
  kSecondary = 0,
  kPrimary = 1,
};

struct ButtonProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* label = "";
  bool enabled = true;
  uint32_t hold_confirm_ms = 0;
  int16_t width = 0;
  int16_t height = 0;
  ButtonVariant variant = ButtonVariant::kSecondary;
};

struct SegmentedControlProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* const* options = nullptr;
  std::size_t option_count = 0;
  core::Binding<int> selected{};
  bool enabled = true;
  int16_t width = 0;
  int16_t height = 0;
  MotionMode motion = MotionMode::kInherit;
};

struct SegmentedControlResult {
  int selected = 0;
  bool changed = false;
  bool focused = false;
  float visual_position = 0.0f;
};

struct SwitchProps {
  core::WidgetId id = core::kInvalidWidgetId;
  core::Binding<bool> value{};
  bool enabled = true;
  int16_t width = 0;
  int16_t height = 0;
  MotionMode motion = MotionMode::kInherit;
};

struct SliderProps {
  core::WidgetId id = core::kInvalidWidgetId;
  core::Binding<float> value{};
  float min_value = 0.0f;
  float max_value = 100.0f;
  float step = 0.0f;
  core::Axis axis = core::Axis::kHorizontal;
  bool enabled = true;
  int16_t width = 0;
  int16_t height = 0;
  MotionMode motion = MotionMode::kInherit;
};

struct CustomCanvasProps {
  core::WidgetId id = core::kInvalidWidgetId;
  int16_t width = 0;
  int16_t height = 0;
};

struct IconProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const render::AlphaMaskAsset* asset = nullptr;
  render::Color color_override{};
  bool use_color_override = false;
  int16_t width = 0;
  int16_t height = 0;
};

struct ListItemProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* title = "";
  const char* subtitle = nullptr;
  const char* trailing_text = nullptr;
  const render::AlphaMaskAsset* icon = nullptr;
  bool enabled = true;
  bool show_chevron = false;
  int16_t width = 0;
  int16_t height = 0;
};

struct ScrollbarState {
  core::Axis axis = core::Axis::kVertical;
  float offset = 0.0f;
  float max_offset = 0.0f;
  int16_t viewport_extent = 0;
  int16_t content_extent = 0;
  bool dragging = false;
};

struct StyleHooks {
  void (*draw_card)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                    const Theme& theme, void* user_data) = nullptr;
  void (*draw_label)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                     const LabelProps& props, const Theme& theme, void* user_data) = nullptr;
  void (*draw_divider)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                       const Theme& theme, void* user_data) = nullptr;
  void (*draw_progress_bar)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                            float normalized, const Theme& theme, void* user_data) = nullptr;
  void (*draw_progress_arc)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                            float normalized, int16_t thickness, const Theme& theme,
                            void* user_data) = nullptr;
  void (*draw_button)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                      const ButtonProps& props, const core::ClickableResult& state,
                      const Theme& theme, void* user_data) = nullptr;
  void (*draw_switch)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                      const SwitchProps& props, const core::ToggleableResult& state,
                      const Theme& theme, void* user_data) = nullptr;
  void (*draw_slider)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                      const SliderProps& props, const core::RangeResult& state, const Theme& theme,
                      void* user_data) = nullptr;
  void* user_data = nullptr;
  void (*draw_icon)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                    const IconProps& props, const Theme& theme, void* user_data) = nullptr;
  void (*draw_list_item)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                         const ListItemProps& props, const core::ClickableResult& state,
                         const Theme& theme, void* user_data) = nullptr;
  void (*draw_scrollbar)(render::Canvas& canvas, core::WidgetId id, const render::Rect& viewport,
                         const ScrollbarState& state, const Theme& theme,
                         void* user_data) = nullptr;
  void (*draw_segmented)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                         const SegmentedControlProps& props, const SegmentedControlResult& state,
                         const Theme& theme, void* user_data) = nullptr;
  void (*draw_image)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                     const ImageProps& props, const Theme& theme, void* user_data) = nullptr;
  void (*draw_backdrop)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                        const BackdropProps& props, const Theme& theme, void* user_data) = nullptr;
  void (*draw_roller)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                      const RollerProps& props, const RollerResult& state, const Theme& theme,
                      void* user_data) = nullptr;
  void (*draw_number_flow)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                           const NumberFlowProps& props, const NumberFlowState* state,
                           const Theme& theme, void* user_data) = nullptr;
};

constexpr uint32_t SubDrawId(core::WidgetId widget_id, uint32_t slot) {
  return core::CombineId(widget_id, 0x9e3779b9u + slot);
}

}
