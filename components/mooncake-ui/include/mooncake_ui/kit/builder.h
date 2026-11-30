#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "mooncake_ui/core/behaviors.h"
#include "mooncake_ui/core/focus.h"
#include "mooncake_ui/core/gesture.h"
#include "mooncake_ui/core/hit_test.h"
#include "mooncake_ui/core/id.h"
#include "mooncake_ui/core/input.h"
#include "mooncake_ui/core/state_store.h"
#include "mooncake_ui/kit/style.h"
#include "mooncake_ui/kit/theme.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/types.h"

namespace mcui::kit {

class KitStateStore;

struct StackProps {
  int16_t gap = -1;
  int16_t padding = 0;
  int16_t width = 0;
  int16_t height = 0;
};

struct CardProps {
  core::WidgetId id = core::kInvalidWidgetId;
  int16_t gap = -1;
  int16_t padding = -1;
  int16_t width = 0;
  int16_t height = 0;
  const NineSliceSurface* background = nullptr;
  const render::AlphaMaskDesc* content_mask = nullptr;
};

struct ScrollViewProps {
  core::WidgetId id = core::kInvalidWidgetId;
  core::Axis axis = core::Axis::kVertical;
  int16_t gap = -1;
  int16_t padding = 0;
  int16_t width = 0;
  int16_t height = 0;
  bool show_scrollbar = true;
  core::ScrollConfig scroll_config{};
  const render::AlphaMaskDesc* content_mask = nullptr;
  bool immediate_focus_reveal = false;
};

struct PageContext {
  render::Canvas* canvas = nullptr;
  render::Rect viewport{};
  core::UiStateStore* state_store = nullptr;
  const core::HitRegistry* prev_hits = nullptr;
  core::HitRegistry* next_hits = nullptr;
  const core::FocusManager* focus = nullptr;
  const core::InputEvent* input = nullptr;
  const core::GestureEvent* gesture = nullptr;
  uint32_t dt_ms = 0;
  uint8_t z_layer = 0;
  const Theme* theme = nullptr;
  const StyleHooks* styles = nullptr;
  uint8_t min_z_layer = 0;
  KitStateStore* kit_state = nullptr;
  render::FrameArena* frame_arena = nullptr;
  core::WidgetId* seen_id_buffer = nullptr;
  std::size_t seen_id_capacity = 0;
};

struct PageDiagnostics {
  uint32_t dropped_cmds = 0;
  uint32_t dropped_hits = 0;
  uint32_t dropped_slots = 0;
  uint32_t duplicate_ids = 0;
  core::WidgetId last_duplicate_id = core::kInvalidWidgetId;
};

struct CustomInteractiveProps {
  core::WidgetId id = core::kInvalidWidgetId;
  bool enabled = true;
  bool focusable = true;
  bool needs_slot = true;
  int16_t width = 0;
  int16_t height = 0;
};

struct CustomInteraction {
  core::WidgetId id = core::kInvalidWidgetId;
  render::Rect rect{};
  render::Rect hit_rect{};
  core::WidgetStateSlot* slot = nullptr;
  const core::InputEvent* input = nullptr;
  const core::GestureEvent* gesture = nullptr;
  uint32_t dt_ms = 0;
  bool focused = false;
  bool visible = false;
};

class PageBuilder {
 public:
  static constexpr std::size_t kMaxLayoutDepth = 16;

  explicit PageBuilder(const PageContext& context);
  ~PageBuilder();

  PageBuilder(const PageBuilder&) = delete;
  PageBuilder& operator=(const PageBuilder&) = delete;
  PageBuilder(PageBuilder&&) = delete;
  PageBuilder& operator=(PageBuilder&&) = delete;

  const PageDiagnostics& Diagnostics() const;
  const Theme& CurrentTheme() const;
  const StyleHooks& CurrentStyles() const;

  template <typename Fn>
  void WithTheme(const Theme& theme, Fn&& body);

  template <typename PatchFn, typename BodyFn>
    requires std::invocable<PatchFn, Theme&>
  void WithTheme(PatchFn&& patch, BodyFn&& body);

  template <typename Fn>
  void WithStyles(const StyleHooks& styles, Fn&& body);

  template <typename Fn>
  void WithAlphaMask(const render::AlphaMaskDesc* mask, Fn&& body);

  template <typename Fn>
  void WithAccent(render::Color accent, Fn&& body);

  template <typename Fn>
  void WithAccent(render::Color accent, render::Color on_accent, Fn&& body);

  template <typename Fn>
  void WithRadius(int16_t radius, Fn&& body);

  template <typename Fn>
  void WithMotion(bool enabled, Fn&& body);

  bool PushId(const char* name);
  bool PushId(uint32_t index);
  bool PopId();

  void ClearBackground();
  void Spacer(int16_t size);
  RollerResult Roller(const RollerProps& props);
  NumberFlowResult NumberFlow(const NumberFlowProps& props);

  template <typename Fn>
  void VStack(const StackProps& props, Fn&& body);

  template <typename Fn>
  void HStack(const StackProps& props, Fn&& body);

  template <typename Fn>
  void ZStack(const StackProps& props, Fn&& body);

  template <typename Fn>
  void Card(const CardProps& props, Fn&& body);

  template <typename Fn>
  void ScrollView(const ScrollViewProps& props, Fn&& body);

  render::Rect Label(const LabelProps& props);
  render::Rect Divider(const DividerProps& props = {});
  render::Rect ProgressBar(const ProgressBarProps& props);
  render::Rect ProgressArc(const ProgressArcProps& props);
  render::Rect Icon(const IconProps& props);
  render::Rect Image(const ImageProps& props);
  render::Rect Backdrop(const BackdropProps& props);

  core::ClickableResult Button(const ButtonProps& props);
  SegmentedControlResult SegmentedControl(const SegmentedControlProps& props);
  core::ClickableResult ListItem(const ListItemProps& props);
  core::ToggleableResult Switch(const SwitchProps& props);
  core::RangeResult Slider(const SliderProps& props);

  template <typename Fn>
  render::Rect CustomCanvas(const CustomCanvasProps& props, Fn&& draw_fn);

  template <typename Fn>
  render::Rect CustomInteractive(const CustomInteractiveProps& props, Fn&& fn);

 private:
  enum class Layout { kVertical, kHorizontal, kOverlay };

  struct LayoutRect {
    int64_t x = 0;
    int64_t y = 0;
    int width = 0;
    int height = 0;

    bool Empty() const;
    LayoutRect Intersect(const LayoutRect& other) const;
    render::Rect ToRect() const;
  };

  struct LayoutFrame {
    Layout layout;
    LayoutRect inner;
    int64_t cursor;
    int16_t gap;
    bool scrollable = false;
    bool has_children = false;
  };

  struct ScrollFrame {
    ScrollFrame* parent = nullptr;
    core::WidgetStateSlot* slot = nullptr;
    core::WidgetId id = core::kInvalidWidgetId;
    render::Rect visible_clip{};
    render::ClipGuard clip_guard{};
    LayoutRect viewport{};
    int64_t content_origin = 0;
    int64_t focused_start = 0;
    int64_t focused_end = 0;
    bool horizontal = false;
    bool consumes_pointer = false;
  };

  struct ScrollMetrics {
    int64_t content_extent;
    int viewport_extent;
    float max_offset;
  };

  struct Interaction {
    render::Rect hit_rect;
    core::WidgetStateSlot* slot;
    const core::InputEvent* input;
    const core::GestureEvent* gesture;
    bool focused;
    bool pointer_cancelled = false;
  };

  struct LayoutScope {
    std::size_t& depth;
    ~LayoutScope() { --depth; }
  };

  struct CanvasScope {
    render::Canvas& canvas;
    render::ClipGuard guard;

    ~CanvasScope() { canvas.ExitClipScope(guard); }
  };

  template <typename T>
  class ScopedOverride {
   public:
    ScopedOverride(T& value, const T& replacement) : value_(value), previous_(value) {
      value_ = replacement;
    }
    ScopedOverride(const ScopedOverride&) = delete;
    ScopedOverride& operator=(const ScopedOverride&) = delete;
    ~ScopedOverride() { value_ = previous_; }

   private:
    T& value_;
    T previous_;
  };

  template <typename Fn>
  void Stack(Layout layout, const StackProps& props, Fn&& body);

  template <typename Fn, typename... Args>
  void DrawStyled(const render::Rect& rect, Fn StyleHooks::* hook, Args&&... args);

  bool BeginStack(Layout layout, const StackProps& props);
  bool BeginCard(const CardProps& props);
  bool BeginScrollView(const ScrollViewProps& props, ScrollFrame& scroll);
  void EndScrollView(const ScrollViewProps& props, const ScrollFrame& scroll);
  void MeasureScrollView(const ScrollViewProps& props, void* body, void (*build)(void*));
  ScrollMetrics GetScrollMetrics(const ScrollFrame& scroll) const;
  static void UpdateScrollRange(core::ScrollState& state, const ScrollFrame& scroll,
                                const ScrollMetrics& metrics);
  void PushLayout(Layout layout, const LayoutRect& rect, int16_t gap, int16_t padding);
  LayoutRect AllocateRect(int req_w, int req_h, bool intrinsic_width = false);
  void TrackFocusedChild(const LayoutRect& rect);
  bool IsVisible(const render::Rect& rect) const;
  core::WidgetId ResolveId(core::WidgetId id, bool track = true);
  bool AcceptsPointer(core::WidgetId id, render::Point pos) const;
  bool HasFocus(core::WidgetId id) const;
  bool ResolveMotion(MotionMode motion) const;
  core::WidgetStateSlot* GetStateSlot(core::WidgetId id, bool create);
  float AnimateProgress(core::WidgetId id, float value, MotionMode motion);
  Interaction PrepareInteraction(core::WidgetId id, const LayoutRect& rect, bool enabled,
                                 bool needs_slot = true, bool focusable = true);

  PageContext context_;
  render::FrameArena* previous_arena_ = nullptr;
  bool restore_arena_ = false;
  Theme theme_;
  StyleHooks styles_;
  PageDiagnostics diagnostics_{};
  core::WidgetId* seen_ids_ = nullptr;
  std::size_t seen_id_capacity_ = 0;
  std::size_t seen_id_count_ = 0;
  LayoutFrame layouts_[kMaxLayoutDepth]{};
  std::size_t depth_ = 0;
  ScrollFrame* scroll_ = nullptr;
  core::IdStack id_stack_;
  uint32_t auto_seq_ = 0;
  bool measuring_ = false;
  const core::UiStateStore* measurement_state_store_ = nullptr;
  const KitStateStore* measurement_kit_state_ = nullptr;
};

template <typename Fn>
void PageBuilder::WithTheme(const Theme& theme, Fn&& body) {
  const ScopedOverride scope{theme_, theme};
  std::forward<Fn>(body)();
}

template <typename PatchFn, typename BodyFn>
  requires std::invocable<PatchFn, Theme&>
void PageBuilder::WithTheme(PatchFn&& patch, BodyFn&& body) {
  Theme next_theme = theme_;
  std::forward<PatchFn>(patch)(next_theme);
  WithTheme(next_theme, std::forward<BodyFn>(body));
}

template <typename Fn>
void PageBuilder::WithStyles(const StyleHooks& styles, Fn&& body) {
  const ScopedOverride scope{styles_, styles};
  std::forward<Fn>(body)();
}

template <typename Fn>
void PageBuilder::WithAlphaMask(const render::AlphaMaskDesc* mask, Fn&& body) {
  auto* canvas = context_.canvas;
  if (canvas == nullptr || (mask != nullptr && !mask->Valid())) {
    std::forward<Fn>(body)();
    return;
  }
  const render::AlphaMaskDesc* const saved_mask = canvas->AlphaMask();
  const CanvasScope scope{*canvas, canvas->EnterClipScope(canvas->Clip())};
  if (scope.guard.active) {
    if (mask == nullptr) {
      canvas->ClearAlphaMask();
    } else {
      canvas->SetAlphaMask(mask);
    }
  }
  std::forward<Fn>(body)();
  if (!scope.guard.active) {
    if (saved_mask == nullptr) {
      canvas->ClearAlphaMask();
    } else {
      canvas->SetAlphaMask(saved_mask);
    }
  }
}

template <typename Fn>
void PageBuilder::WithAccent(render::Color accent, Fn&& body) {
  WithTheme([accent](Theme& theme) { theme.accent = accent; }, std::forward<Fn>(body));
}

template <typename Fn>
void PageBuilder::WithAccent(render::Color accent, render::Color on_accent, Fn&& body) {
  WithTheme(
      [accent, on_accent](Theme& theme) {
        theme.accent = accent;
        theme.on_accent = on_accent;
      },
      std::forward<Fn>(body));
}

template <typename Fn>
void PageBuilder::WithRadius(int16_t radius, Fn&& body) {
  WithTheme([radius](Theme& theme) { theme.radius = std::max<int16_t>(0, radius); },
            std::forward<Fn>(body));
}

template <typename Fn>
void PageBuilder::WithMotion(bool enabled, Fn&& body) {
  WithTheme([enabled](Theme& theme) { theme.animate_widgets = enabled; },
            std::forward<Fn>(body));
}

template <typename Fn>
void PageBuilder::VStack(const StackProps& props, Fn&& body) {
  Stack(Layout::kVertical, props, std::forward<Fn>(body));
}

template <typename Fn>
void PageBuilder::HStack(const StackProps& props, Fn&& body) {
  Stack(Layout::kHorizontal, props, std::forward<Fn>(body));
}

template <typename Fn>
void PageBuilder::ZStack(const StackProps& props, Fn&& body) {
  Stack(Layout::kOverlay, props, std::forward<Fn>(body));
}

template <typename Fn>
void PageBuilder::Stack(Layout layout, const StackProps& props, Fn&& body) {
  if (BeginStack(layout, props)) {
    const LayoutScope scope{depth_};
    std::forward<Fn>(body)();
  }
}

template <typename Fn>
void PageBuilder::Card(const CardProps& props, Fn&& body) {
  if (BeginCard(props)) {
    const LayoutScope scope{depth_};
    if (props.content_mask != nullptr) {
      WithAlphaMask(props.content_mask, std::forward<Fn>(body));
    } else {
      std::forward<Fn>(body)();
    }
  }
}

template <typename Fn>
void PageBuilder::ScrollView(const ScrollViewProps& props, Fn&& body) {
  if (props.immediate_focus_reveal && !measuring_) {
    auto measure_body = [&] { std::forward<Fn>(body)(); };
    MeasureScrollView(props, &measure_body, [](void* data) {
      (*static_cast<decltype(measure_body)*>(data))();
    });
  }
  ScrollFrame scroll;
  if (BeginScrollView(props, scroll)) {
    std::forward<Fn>(body)();
    EndScrollView(props, scroll);
  }
}

template <typename Fn>
render::Rect PageBuilder::CustomCanvas(const CustomCanvasProps& props, Fn&& draw_fn) {
  const render::Rect rect = AllocateRect(props.width, props.height).ToRect();
  const core::WidgetId id = ResolveId(props.id);
  auto* canvas = context_.canvas;
  if (measuring_ || canvas == nullptr || (scroll_ != nullptr && !IsVisible(rect))) {
    return rect;
  }
  const CanvasScope scope{*canvas, canvas->EnterClipScope(rect)};
  if (scope.guard.active) {
    canvas->SetLayer(context_.z_layer);
    std::forward<Fn>(draw_fn)(*canvas, rect, id);
  }
  return rect;
}

template <typename Fn>
render::Rect PageBuilder::CustomInteractive(const CustomInteractiveProps& props, Fn&& fn) {
  const LayoutRect placement = AllocateRect(props.width, props.height);
  const render::Rect rect = placement.ToRect();
  const core::WidgetId id = ResolveId(props.id);
  if (measuring_) {
    if (props.enabled && props.focusable && HasFocus(id)) {
      TrackFocusedChild(placement);
    }
    return rect;
  }
  const auto route =
      PrepareInteraction(id, placement, props.enabled, props.needs_slot, props.focusable);
  const CustomInteraction info{id, rect, route.hit_rect, route.slot, route.input, route.gesture,
                               context_.dt_ms, route.focused, IsVisible(rect)};
  auto* canvas = context_.canvas;
  if (canvas != nullptr && info.visible) {
    const CanvasScope scope{*canvas, canvas->EnterClipScope(rect)};
    if (scope.guard.active) {
      canvas->SetLayer(context_.z_layer);
      std::forward<Fn>(fn)(canvas, info);
      return rect;
    }
  }
  std::forward<Fn>(fn)(static_cast<render::Canvas*>(nullptr), info);
  return rect;
}

}
