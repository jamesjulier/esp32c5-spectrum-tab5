#include "mooncake_ui/kit/builder.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

#include "kit_internal.h"

namespace mcui::kit {
namespace {

using core::WidgetId;
using internal::Draw;
using render::Rect;

constexpr uint32_t kBackgroundId = 0x7fffffffu;
constexpr uint32_t kFirstAutoId = 0x80000000u;
constexpr uint32_t kLayerSeedTag = 0x5a4c5952u;

int DefaultSize(int requested, int fallback) { return requested == 0 ? fallback : requested; }

int16_t DefaultSpacing(int16_t requested, int16_t fallback) {
  return requested < 0 ? fallback : requested;
}

int AxisPosition(render::Point point, bool horizontal) {
  return horizontal ? point.x : point.y;
}

void UpdateScroll(core::ScrollState& state, const ScrollViewProps& props, const Rect& viewport,
                  const core::GestureEvent& gesture) {
  const bool horizontal = props.axis == core::Axis::kHorizontal;
  const int delta = AxisPosition(gesture.delta, horizontal);
  switch (gesture.type) {
    case core::GestureType::kDragStart:
      if (std::abs(delta) >= std::abs(AxisPosition(gesture.delta, !horizontal)) &&
          viewport.Contains({gesture.start_pos.x, gesture.start_pos.y, 1, 1})) {
        state.BeginDrag();
        state.DragBy(-delta, props.scroll_config);
      }
      break;
    case core::GestureType::kDragMove:
      state.DragBy(-delta, props.scroll_config);
      break;
    case core::GestureType::kDragEnd:
      if (state.dragging) {
        const int displacement = AxisPosition(gesture.start_pos, horizontal) -
                                 AxisPosition(gesture.pos, horizontal);
        state.EndDrag(gesture.elapsed_ms == 0 ? 0.0f : displacement * 1000.0f / gesture.elapsed_ms);
      }
      break;
    default:
      break;
  }
}

int64_t PixelOffset(float offset) {
  constexpr double kLimit = static_cast<double>(int64_t{1} << 61);
  return std::isfinite(offset) ? std::llround(std::clamp<double>(offset, -kLimit, kLimit)) : 0;
}

int64_t FocusAdjustment(int64_t start, int64_t end, int64_t child_start, int64_t child_end) {
  if (child_end - child_start > end - start) {
    return child_start > start ? child_start - start : std::min<int64_t>(0, child_end - end);
  }
  return child_start < start ? child_start - start : std::max<int64_t>(0, child_end - end);
}

float NormalizeProgress(float value) {
  return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
}

void ClearPress(core::WidgetStateSlot& slot) {
  slot.pressed = false;
  slot.press_source = core::PressSource::kNone;
  slot.hold_confirmed = false;
  slot.hold_elapsed_ms = 0;
}

float AnimateValue(core::WidgetStateSlot* slot, float target, bool animate) {
  if (slot == nullptr) {
    return target;
  }
  if (!animate || !slot->spring_initialized) {
    slot->spring.SnapTo(target);
    slot->spring_initialized = true;
    return target;
  }
  slot->spring.SetTarget(target);
  return slot->spring.value;
}

int64_t SegmentStep(const core::InputEvent* input) {
  if (input != nullptr) {
    if (input->type == core::InputEventType::kEncoderDelta) {
      return input->encoder_delta;
    }
    if (input->type == core::InputEventType::kKeyDown) {
      return (input->key == core::KeyCode::kRight) - (input->key == core::KeyCode::kLeft);
    }
  }
  return 0;
}

Rect DeviceBounds(const render::Canvas* canvas, const Rect& rect, bool transform_aware) {
  if (transform_aware && canvas != nullptr) {
    const auto transform = canvas->Transform();
    if (!transform.IsIdentity()) {
      return transform.TransformBounds(rect);
    }
  }
  return rect;
}

bool HigherLayerHit(const PageContext& context, const core::GestureEvent& gesture) {
  if (gesture.type != core::GestureType::kDragStart || context.prev_hits == nullptr) {
    return false;
  }
  const WidgetId id = context.prev_hits->HitTest(gesture.start_pos, context.min_z_layer);
  const core::HitEntry* hit =
      id == core::kInvalidWidgetId ? nullptr : context.prev_hits->FindById(id);
  return hit != nullptr && hit->z_layer > context.z_layer;
}

}

bool PageBuilder::LayoutRect::Empty() const { return width <= 0 || height <= 0; }

PageBuilder::LayoutRect PageBuilder::LayoutRect::Intersect(const LayoutRect& other) const {
  const int64_t left = std::max(x, other.x);
  const int64_t top = std::max(y, other.y);
  const int64_t right = std::min(x + width, other.x + other.width);
  const int64_t bottom = std::min(y + height, other.y + other.height);
  if (left >= right || top >= bottom) {
    return {};
  }
  return {left, top, static_cast<int>(right - left), static_cast<int>(bottom - top)};
}

Rect PageBuilder::LayoutRect::ToRect() const {
  constexpr int kMin = std::numeric_limits<int16_t>::min();
  constexpr int kMax = std::numeric_limits<int16_t>::max();
  if (Empty() || x < kMin || x > kMax || y < kMin || y > kMax) {
    return {};
  }
  return {static_cast<int16_t>(x), static_cast<int16_t>(y),
          static_cast<int16_t>(std::min(width, kMax)),
          static_cast<int16_t>(std::min(height, kMax))};
}

PageBuilder::PageBuilder(const PageContext& context)
    : context_(context),
      theme_(context.theme == nullptr ? DefaultDarkTheme() : *context.theme),
      styles_(context.styles == nullptr ? StyleHooks{} : *context.styles) {
  if (context.seen_id_buffer != nullptr && context.seen_id_capacity > 0) {
    seen_ids_ = context.seen_id_buffer;
    seen_id_capacity_ = context.seen_id_capacity;
    std::fill_n(seen_ids_, seen_id_capacity_, core::kInvalidWidgetId);
  }
  if (context_.canvas != nullptr && context_.frame_arena != nullptr) {
    previous_arena_ = context_.canvas->GetFrameArena();
    context_.canvas->SetFrameArena(context_.frame_arena);
    restore_arena_ = true;
  }
  const Rect& view = context.viewport;
  PushLayout(Layout::kVertical, {view.x, view.y, view.width, view.height}, theme_.gap, 0);
}

PageBuilder::~PageBuilder() {
  if (restore_arena_) {
    context_.canvas->SetFrameArena(previous_arena_);
  }
}

const PageDiagnostics& PageBuilder::Diagnostics() const { return diagnostics_; }
const Theme& PageBuilder::CurrentTheme() const { return theme_; }
const StyleHooks& PageBuilder::CurrentStyles() const { return styles_; }

template <typename Fn, typename... Args>
void PageBuilder::DrawStyled(const Rect& rect, Fn StyleHooks::* hook, Args&&... args) {
  if (!IsVisible(rect)) {
    return;
  }
  const Fn custom = styles_.*hook;
  const Fn draw = custom == nullptr ? internal::DefaultStyles().*hook : custom;
  void* data = custom == nullptr ? &diagnostics_ : styles_.user_data;
  Draw(context_, rect, draw, std::forward<Args>(args)..., theme_, data);
}

bool PageBuilder::IsVisible(const Rect& rect) const {
  return !rect.Empty() && (scroll_ == nullptr || rect.Intersects(scroll_->visible_clip));
}

bool PageBuilder::PushId(const char* name) { return id_stack_.Push(name); }
bool PageBuilder::PushId(uint32_t index) { return id_stack_.Push(index); }
bool PageBuilder::PopId() { return id_stack_.Pop(); }

void PageBuilder::ClearBackground() {
  if (!IsVisible(context_.viewport)) {
    return;
  }
  const WidgetId id = context_.z_layer == 0
                          ? kBackgroundId
                          : core::CombineId(kBackgroundId, kLayerSeedTag ^ context_.z_layer);
  Draw(context_, context_.viewport, [&](render::Canvas& canvas) {
    diagnostics_.dropped_cmds += !canvas.FillRect(id, context_.viewport, theme_.bg);
  });
}

void PageBuilder::Spacer(int16_t size) {
  if (size <= 0) {
    return;
  }
  switch (layouts_[depth_ - 1].layout) {
    case Layout::kVertical:
      AllocateRect(0, size);
      break;
    case Layout::kHorizontal:
      AllocateRect(size, 0);
      break;
    case Layout::kOverlay:
      break;
  }
}

bool PageBuilder::BeginStack(Layout layout, const StackProps& props) {
  if (depth_ == kMaxLayoutDepth) {
    return false;
  }
  const LayoutRect rect = AllocateRect(props.width, props.height);
  PushLayout(layout, rect, DefaultSpacing(props.gap, theme_.gap), props.padding);
  return true;
}

bool PageBuilder::BeginCard(const CardProps& props) {
  if (depth_ == kMaxLayoutDepth) {
    return false;
  }
  const LayoutRect rect = AllocateRect(props.width, props.height);
  const Rect draw_rect = rect.ToRect();
  const WidgetId id = ResolveId(props.id);
  if (props.background != nullptr && props.background->surface.Valid()) {
    const Rect device_rect = DeviceBounds(context_.canvas, draw_rect, true);
    if (IsVisible(device_rect)) {
      Draw(context_, device_rect, internal::DrawCardSkin, id, draw_rect, *props.background,
           &diagnostics_);
    }
  } else {
    const bool uses_theme_skin = styles_.draw_card == nullptr &&
                                 theme_.card_background != nullptr &&
                                 theme_.card_background->surface.Valid();
    const Rect device_rect = DeviceBounds(context_.canvas, draw_rect, uses_theme_skin);
    DrawStyled(device_rect, &StyleHooks::draw_card, id, draw_rect);
  }
  PushLayout(Layout::kVertical, rect, DefaultSpacing(props.gap, theme_.gap),
             DefaultSpacing(props.padding, theme_.padding));
  return true;
}

void PageBuilder::MeasureScrollView(const ScrollViewProps& props, void* body,
                                   void (*build)(void*)) {
  if (depth_ == kMaxLayoutDepth || context_.state_store == nullptr || context_.focus == nullptr ||
      context_.focus->Focused() == core::kInvalidWidgetId ||
      context_.z_layer < context_.min_z_layer) {
    return;
  }
  const uint32_t saved_seq = auto_seq_;
  auto* slot = context_.state_store->GetOrCreate(ResolveId(props.id, false));
  auto_seq_ = saved_seq;
  if (slot == nullptr || slot->scroll.dragging) {
    return;
  }

  const core::UiStateStore* state_store = context_.state_store;
  const KitStateStore* kit_state = context_.kit_state;
  const ScopedOverride measure_core_state{measurement_state_store_, state_store};
  const ScopedOverride measure_kit_state{measurement_kit_state_, kit_state};
  PageContext measurement = context_;
  measurement.canvas = nullptr;
  measurement.input = nullptr;
  measurement.gesture = nullptr;
  measurement.next_hits = nullptr;
  measurement.state_store = nullptr;
  measurement.kit_state = nullptr;
  const ScopedOverride context_scope{context_, measurement};
  const ScopedOverride measure_flag{measuring_, true};
  const ScopedOverride sequence_scope{auto_seq_, saved_seq};
  const ScopedOverride diagnostics_scope{diagnostics_, diagnostics_};
  const ScopedOverride theme_scope{theme_, theme_};
  const ScopedOverride styles_scope{styles_, styles_};
  const ScopedOverride ids_scope{id_stack_, id_stack_};
  const ScopedOverride layout_scope{layouts_[depth_ - 1], layouts_[depth_ - 1]};
  const ScopedOverride depth_scope{depth_, depth_};
  const ScopedOverride scroll_scope{scroll_, static_cast<ScrollFrame*>(nullptr)};

  ScrollFrame scroll;
  if (BeginScrollView(props, scroll)) {
    build(body);
    if (scroll.focused_start < scroll.focused_end && !slot->scroll.dragging) {
      UpdateScrollRange(slot->scroll, scroll, GetScrollMetrics(scroll));
    }
  }
}

bool PageBuilder::BeginScrollView(const ScrollViewProps& props, ScrollFrame& scroll) {
  if (depth_ == kMaxLayoutDepth) {
    return false;
  }

  const LayoutRect placement = AllocateRect(props.width, props.height);
  scroll.parent = scroll_;
  scroll.id = ResolveId(props.id);
  scroll.horizontal = props.axis == core::Axis::kHorizontal;
  scroll.visible_clip = placement.ToRect().Intersect(
      scroll_ == nullptr ? context_.viewport : scroll_->visible_clip);
  if (auto* canvas = context_.canvas) {
    scroll.visible_clip = scroll.visible_clip.Intersect(canvas->Clip());
    scroll.clip_guard = canvas->EnterClipScope(scroll.visible_clip);
    if (!scroll.clip_guard.active) {
      scroll.visible_clip = {};
    } else if (props.content_mask != nullptr && props.content_mask->Valid()) {
      canvas->SetAlphaMask(props.content_mask);
    }
  }

  if (context_.state_store != nullptr) {
    scroll.slot = context_.state_store->GetOrCreate(scroll.id);
    diagnostics_.dropped_slots += scroll.slot == nullptr;
  }
  float offset = 0;
  if (measuring_) {
    const auto* slot = measurement_state_store_->Find(scroll.id);
    if (slot != nullptr) {
      offset = slot->scroll.offset;
    }
  } else if (scroll.slot != nullptr) {
    auto& state = scroll.slot->scroll;
    if (context_.z_layer < context_.min_z_layer) {
      if (state.dragging) {
        state.EndDrag(0.0f);
      }
    } else {
      scroll.consumes_pointer = state.dragging;
      if (context_.gesture != nullptr && !HigherLayerHit(context_, *context_.gesture)) {
        UpdateScroll(state, props, scroll.visible_clip, *context_.gesture);
        scroll.consumes_pointer |= state.dragging;
      }
    }
    offset = state.offset;
  }
  scroll.consumes_pointer |= scroll.parent != nullptr && scroll.parent->consumes_pointer;

  PushLayout(scroll.horizontal ? Layout::kHorizontal : Layout::kVertical, placement,
             std::max<int16_t>(0, DefaultSpacing(props.gap, theme_.gap)), props.padding);
  auto& layout = layouts_[depth_ - 1];
  scroll.viewport = layout.inner;
  layout.scrollable = true;
  layout.cursor -= PixelOffset(offset);
  scroll.content_origin = layout.cursor;
  scroll_ = &scroll;
  return true;
}

PageBuilder::ScrollMetrics PageBuilder::GetScrollMetrics(const ScrollFrame& scroll) const {
  const auto& layout = layouts_[depth_ - 1];
  const int64_t content_extent =
      layout.has_children ? std::max<int64_t>(0, layout.cursor - scroll.content_origin - layout.gap)
                          : 0;
  const int viewport_extent = scroll.horizontal ? scroll.viewport.width : scroll.viewport.height;
  return {content_extent, viewport_extent,
          static_cast<float>(std::max<int64_t>(0, content_extent - viewport_extent))};
}

void PageBuilder::UpdateScrollRange(core::ScrollState& state, const ScrollFrame& scroll,
                                   const ScrollMetrics& metrics) {
  state.SetRange(0.0f, metrics.max_offset);
  if (scroll.focused_start < scroll.focused_end && !state.dragging) {
    const int64_t start = scroll.horizontal ? scroll.viewport.x : scroll.viewport.y;
    const int64_t end = start + metrics.viewport_extent;
    const float adjustment =
        FocusAdjustment(start, end, scroll.focused_start, scroll.focused_end);
    const float current_offset = std::isfinite(state.offset) ? state.offset : 0.0f;
    state.offset = std::clamp(current_offset + adjustment, 0.0f, metrics.max_offset);
    state.EndDrag(0.0f);
  }
}

void PageBuilder::EndScrollView(const ScrollViewProps& props, const ScrollFrame& scroll) {
  const auto metrics = GetScrollMetrics(scroll);
  const auto& [content_extent, viewport_extent, max_offset] = metrics;
  float offset = 0;
  bool dragging = false;
  if (measuring_ && props.immediate_focus_reveal && scroll.focused_start < scroll.focused_end) {
    const auto* slot = measurement_state_store_->Find(scroll.id);
    if (slot == nullptr || !slot->scroll.dragging) {
      auto projected = slot == nullptr ? core::ScrollState{} : slot->scroll;
      const int64_t initial_offset = PixelOffset(projected.offset);
      UpdateScrollRange(projected, scroll, metrics);
      const int64_t shift = initial_offset - PixelOffset(projected.offset);
      for (auto* parent = scroll.parent; parent != nullptr; parent = parent->parent) {
        if (parent->horizontal == scroll.horizontal) {
          parent->focused_start += shift;
          parent->focused_end += shift;
        }
      }
    }
  } else if (scroll.slot != nullptr) {
    auto& state = scroll.slot->scroll;
    UpdateScrollRange(state, scroll, metrics);
    offset = state.offset;
    dragging = state.dragging;
  }
  if (auto* canvas = context_.canvas) {
    canvas->ExitClipScope(scroll.clip_guard);
    if (props.show_scrollbar && max_offset > 0.0f && !scroll.visible_clip.Empty()) {
      const CanvasScope scope{*canvas, canvas->EnterClipScope(scroll.visible_clip)};
      if (scope.guard.active) {
        constexpr int kMaxExtent = std::numeric_limits<int16_t>::max();
        const ScrollbarState state{
            props.axis, offset, max_offset,
            static_cast<int16_t>(std::min(viewport_extent, kMaxExtent)),
            static_cast<int16_t>(std::min<int64_t>(content_extent, kMaxExtent)), dragging};
        DrawStyled(scroll.visible_clip, &StyleHooks::draw_scrollbar, scroll.id, scroll.visible_clip,
                   state);
      }
    }
  }
  scroll_ = scroll.parent;
  --depth_;
}

void PageBuilder::TrackFocusedChild(const LayoutRect& rect) {
  if (rect.Empty()) {
    return;
  }
  for (auto* scroll = scroll_; scroll != nullptr; scroll = scroll->parent) {
    scroll->focused_start = scroll->horizontal ? rect.x : rect.y;
    scroll->focused_end = scroll->focused_start + (scroll->horizontal ? rect.width : rect.height);
  }
}

void PageBuilder::PushLayout(Layout layout, const LayoutRect& rect, int16_t gap, int16_t padding) {
  const int inset = std::max(0, static_cast<int>(padding));
  const LayoutRect inner{rect.x + inset, rect.y + inset, std::max(0, rect.width - 2 * inset),
                         std::max(0, rect.height - 2 * inset)};
  layouts_[depth_++] = {layout, inner, layout == Layout::kHorizontal ? inner.x : inner.y, gap};
}

PageBuilder::LayoutRect PageBuilder::AllocateRect(int req_w, int req_h, bool intrinsic_width) {
  auto& frame = layouts_[depth_ - 1];
  const auto& inner = frame.inner;
  LayoutRect rect{inner.x, inner.y, req_w > 0 ? req_w : inner.width,
                  req_h > 0 ? req_h : inner.height};
  if (frame.scrollable) {
    if (frame.layout == Layout::kHorizontal) {
      rect.x = frame.cursor;
      rect.width = std::max(0, req_w);
      rect.height = std::min(rect.height, inner.height);
    } else {
      rect.y = frame.cursor;
      rect.width = std::min(rect.width, inner.width);
      rect.height = std::max(0, req_h);
    }
    if (!rect.Empty()) {
      frame.cursor += (frame.layout == Layout::kHorizontal ? rect.width : rect.height) + frame.gap;
      frame.has_children = true;
    }
    return rect;
  }
  switch (frame.layout) {
    case Layout::kVertical:
      rect.y = frame.cursor;
      if (req_h <= 0) {
        rect.height = static_cast<int>(std::clamp<int64_t>(inner.y + inner.height - rect.y, 0,
                                                          inner.height));
      }
      frame.cursor += rect.height + frame.gap;
      break;
    case Layout::kHorizontal:
      rect.x = frame.cursor;
      if (intrinsic_width) {
        rect.width = req_w;
      } else if (req_w <= 0) {
        rect.width = static_cast<int>(std::clamp<int64_t>(inner.x + inner.width - rect.x, 0,
                                                         inner.width));
      }
      frame.cursor += rect.width + frame.gap;
      break;
    case Layout::kOverlay:
      break;
  }
  return inner.Intersect(rect);
}

WidgetId PageBuilder::ResolveId(WidgetId id, bool track) {
  WidgetId resolved = id;
  if (id == core::kInvalidWidgetId) {
    const WidgetId base = core::CombineId(id_stack_.Current(), kFirstAutoId + auto_seq_++);
    resolved =
        context_.z_layer == 0 ? base : core::CombineId(base, kLayerSeedTag ^ context_.z_layer);
  } else if (id_stack_.Depth() != 0) {
    resolved = core::CombineId(id_stack_.Current(), id);
  }
  if (!track || measuring_ || resolved == core::kInvalidWidgetId || seen_ids_ == nullptr ||
      seen_id_capacity_ == 0) {
    return resolved;
  }

  std::size_t index = (resolved ^ (resolved >> 16)) % seen_id_capacity_;
  for (std::size_t probe = 0; probe < seen_id_capacity_; ++probe) {
    auto& seen_id = seen_ids_[index];
    if (seen_id == resolved) {
      ++diagnostics_.duplicate_ids;
      diagnostics_.last_duplicate_id = resolved;
      break;
    }
    if (seen_id == core::kInvalidWidgetId && seen_id_count_ < seen_id_capacity_) {
      seen_id = resolved;
      ++seen_id_count_;
      break;
    }
    index = (index + 1 == seen_id_capacity_) ? 0 : index + 1;
  }
  return resolved;
}

bool PageBuilder::AcceptsPointer(WidgetId id, render::Point pos) const {
  if (context_.prev_hits == nullptr) {
    return true;
  }
  const WidgetId hit = context_.prev_hits->HitTest(pos, context_.min_z_layer);
  return hit == core::kInvalidWidgetId || hit == id;
}

bool PageBuilder::HasFocus(WidgetId id) const {
  return context_.z_layer >= context_.min_z_layer && context_.focus != nullptr &&
         context_.focus->Focused() == id;
}

bool PageBuilder::ResolveMotion(MotionMode motion) const {
  return motion == MotionMode::kEnabled ||
         (motion == MotionMode::kInherit && theme_.animate_widgets);
}

core::WidgetStateSlot* PageBuilder::GetStateSlot(WidgetId id, bool create) {
  auto* store = context_.state_store;
  if (store == nullptr) {
    return nullptr;
  }
  if (!create) {
    return store->Find(id);
  }
  auto* slot = store->GetOrCreate(id);
  diagnostics_.dropped_slots += slot == nullptr;
  return slot;
}

float PageBuilder::AnimateProgress(WidgetId id, float value, MotionMode motion) {
  const bool animate = ResolveMotion(motion);
  const float target = NormalizeProgress(value);
  return std::clamp(AnimateValue(GetStateSlot(id, animate), target, animate), 0.0f, 1.0f);
}

PageBuilder::Interaction PageBuilder::PrepareInteraction(WidgetId id, const LayoutRect& rect,
                                                         bool enabled, bool needs_slot,
                                                         bool focusable) {
  Rect hit_rect = rect.ToRect();
  if (scroll_ != nullptr) {
    const auto& clip = scroll_->visible_clip;
    hit_rect = rect.Intersect({clip.x, clip.y, clip.width, clip.height}).ToRect();
  }
  if (context_.next_hits != nullptr &&
      (scroll_ == nullptr || !hit_rect.Empty() || (!rect.Empty() && enabled && focusable))) {
    diagnostics_.dropped_hits +=
        (scroll_ == nullptr && hit_rect.Empty()) ||
        !context_.next_hits->Register({id, hit_rect, context_.z_layer, focusable, enabled});
  }
  Interaction route{
      .hit_rect = hit_rect,
      .slot = needs_slot ? GetStateSlot(id, true) : nullptr,
      .input = nullptr,
      .gesture = nullptr,
      .focused = false,
  };
  const bool blocked = context_.z_layer < context_.min_z_layer;
  if (blocked) {
    auto* existing = route.slot != nullptr ? route.slot : GetStateSlot(id, false);
    if (existing != nullptr) {
      route.pointer_cancelled = existing->pressed &&
                                existing->press_source == core::PressSource::kPointer;
      ClearPress(*existing);
    }
    return route;
  }
  route.input = context_.input;
  route.gesture = context_.gesture;
  route.focused = enabled && focusable && HasFocus(id);
  if (scroll_ != nullptr && route.focused) {
    TrackFocusedChild(rect);
  }
  if (scroll_ != nullptr && scroll_->consumes_pointer) {
    if (route.slot != nullptr && route.slot->press_source == core::PressSource::kPointer) {
      route.pointer_cancelled = route.slot->pressed;
      ClearPress(*route.slot);
    }
    if (route.input != nullptr &&
        (route.input->type == core::InputEventType::kPointerDown ||
         route.input->type == core::InputEventType::kPointerMove ||
         route.input->type == core::InputEventType::kPointerUp)) {
      route.input = nullptr;
    }
    route.gesture = nullptr;
  }
  if (route.input != nullptr && route.input->type == core::InputEventType::kPointerDown &&
      !AcceptsPointer(id, route.input->pos)) {
    route.input = nullptr;
  }
  if (route.gesture != nullptr) {
    const auto type = route.gesture->type;
    if ((type == core::GestureType::kTap && !AcceptsPointer(id, route.gesture->pos)) ||
        ((type == core::GestureType::kDragStart || type == core::GestureType::kDragMove) &&
         !AcceptsPointer(id, route.gesture->start_pos))) {
      route.gesture = nullptr;
    }
  }
  return route;
}

Rect PageBuilder::Label(const LabelProps& props) {
  const auto& frame = layouts_[depth_ - 1];
  const auto& inner = frame.inner;
  const int requested_w = std::max<int>(0, props.width);
  const bool horizontal = frame.layout == Layout::kHorizontal;
  const bool intrinsic_width = horizontal && requested_w == 0 && !props.wrap;
  int alloc_w = requested_w;
  int layout_width;
  if (intrinsic_width) {
    layout_width = internal::MeasureLabel(props, theme_, 0).width;
    alloc_w = layout_width;
  } else if (horizontal && frame.scrollable) {
    layout_width = requested_w > 0 ? requested_w : inner.width;
    alloc_w = layout_width;
  } else {
    const int available = horizontal ? static_cast<int>(std::clamp<int64_t>(
                                           inner.x + inner.width - frame.cursor, 0, inner.width))
                                     : inner.width;
    layout_width = requested_w > 0 ? std::min(requested_w, available) : available;
  }
  int height = props.height;
  if (height == 0) {
    const auto measure_width =
        static_cast<int16_t>(std::clamp<int>(layout_width, 0, std::numeric_limits<int16_t>::max()));
    int text_height = internal::TextHeight(props.role, theme_);
    if ((props.wrap || props.max_lines != 1) &&
        (measure_width > 0 || (!props.wrap && !props.ellipsis))) {
      const auto measured = internal::MeasureLabel(props, theme_, measure_width);
      text_height = std::max<int>(text_height, measured.height);
    }
    height = text_height + 4;
  }
  const Rect rect = AllocateRect(alloc_w, height, intrinsic_width).ToRect();
  DrawStyled(rect, &StyleHooks::draw_label, ResolveId(props.id), rect, props);
  return rect;
}

Rect PageBuilder::Divider(const DividerProps& props) {
  const int16_t thickness = props.thickness > 0 ? props.thickness : theme_.divider_thickness;
  const bool horizontal = layouts_[depth_ - 1].layout == Layout::kHorizontal;
  const Rect rect = (horizontal ? AllocateRect(thickness, 0) : AllocateRect(0, thickness)).ToRect();
  DrawStyled(rect, &StyleHooks::draw_divider, ResolveId(props.id), rect);
  return rect;
}

Rect PageBuilder::ProgressBar(const ProgressBarProps& props) {
  const Rect rect =
      AllocateRect(props.width, DefaultSize(props.height, theme_.progress_height)).ToRect();
  const WidgetId id = ResolveId(props.id);
  DrawStyled(rect, &StyleHooks::draw_progress_bar, id, rect,
             AnimateProgress(id, props.value, props.motion));
  return rect;
}

Rect PageBuilder::ProgressArc(const ProgressArcProps& props) {
  const int16_t size = props.size > 0 ? props.size : 64;
  const Rect rect = AllocateRect(size, size).ToRect();
  const WidgetId id = ResolveId(props.id);
  DrawStyled(rect, &StyleHooks::draw_progress_arc, id, rect,
             AnimateProgress(id, props.value, props.motion), props.thickness);
  return rect;
}

Rect PageBuilder::Icon(const IconProps& props) {
  const bool intrinsic_width =
      props.width == 0 && layouts_[depth_ - 1].layout == Layout::kHorizontal;
  const int width = DefaultSize(props.width, props.asset == nullptr ? 0 : props.asset->width);
  const int height = DefaultSize(props.height, props.asset == nullptr ? 0 : props.asset->height);
  const WidgetId id = ResolveId(props.id);
  if (width <= 0 || height <= 0) {
    return {};
  }
  const Rect rect = AllocateRect(width, height, intrinsic_width).ToRect();
  if (props.asset != nullptr && props.asset->data != nullptr) {
    DrawStyled(rect, &StyleHooks::draw_icon, id, rect, props);
  }
  return rect;
}

Rect PageBuilder::Image(const ImageProps& props) {
  const WidgetId id = ResolveId(props.id);
  const Rect src = internal::SourceRect(props.surface, props.src_rect);
  const int width = DefaultSize(props.width, src.width);
  const int height = DefaultSize(props.height, src.height);
  if (width <= 0 || height <= 0) {
    return {};
  }
  const bool intrinsic_width =
      props.width == 0 && layouts_[depth_ - 1].layout == Layout::kHorizontal;
  const Rect rect = AllocateRect(width, height, intrinsic_width).ToRect();
  if (!src.Empty() && props.opacity != 0) {
    const Rect device_rect = DeviceBounds(context_.canvas, rect, styles_.draw_image == nullptr);
    DrawStyled(device_rect, &StyleHooks::draw_image, id, rect, props);
  }
  return rect;
}

Rect PageBuilder::Backdrop(const BackdropProps& props) {
  const WidgetId id = ResolveId(props.id);
  const Rect rect = AllocateRect(props.width, props.height).ToRect();
  DrawStyled(rect, &StyleHooks::draw_backdrop, id, rect, props);
  return rect;
}

core::ClickableResult PageBuilder::Button(const ButtonProps& props) {
  const bool intrinsic_width =
      props.width == 0 && layouts_[depth_ - 1].layout == Layout::kHorizontal;
  const int width = intrinsic_width ? internal::TextWidth(props.label, TextRole::kBody, theme_) +
                                          2 * std::max(0, static_cast<int>(theme_.padding))
                                    : props.width;
  const LayoutRect placement =
      AllocateRect(width, DefaultSize(props.height, theme_.button_height), intrinsic_width);
  const Rect rect = placement.ToRect();
  const WidgetId id = ResolveId(props.id);
  const auto route = PrepareInteraction(id, placement, props.enabled);
  if (measuring_) {
    return {};
  }
  const auto state =
      core::UpdateClickable({id, route.hit_rect, props.enabled, props.hold_confirm_ms}, route.slot,
                            route.input, route.gesture, context_.dt_ms, route.focused);
  DrawStyled(rect, &StyleHooks::draw_button, id, rect, props, state);
  return state;
}

SegmentedControlResult PageBuilder::SegmentedControl(const SegmentedControlProps& props) {
  if (props.option_count == 0 || props.options == nullptr) {
    return {};
  }
  const LayoutRect placement =
      AllocateRect(props.width, DefaultSize(props.height, theme_.button_height));
  const Rect rect = placement.ToRect();
  const WidgetId id = ResolveId(props.id);
  const auto route = PrepareInteraction(id, placement, props.enabled, false);
  if (measuring_) {
    return {};
  }
  const auto last = static_cast<int64_t>(
      std::min<std::size_t>(props.option_count - 1, std::numeric_limits<int>::max()));
  const auto clamp_index = [last](int64_t index) {
    return static_cast<int>(std::clamp<int64_t>(index, 0, last));
  };
  SegmentedControlResult state{.selected = clamp_index(props.selected.Get()),
                               .focused = props.enabled && route.focused};
  if (props.enabled) {
    int next = state.selected;
    const auto* gesture = route.gesture;
    if (gesture != nullptr && gesture->type == core::GestureType::kTap && rect.width > 0 &&
        route.hit_rect.Contains({gesture->pos.x, gesture->pos.y, 1, 1})) {
      const auto x = static_cast<std::size_t>(gesture->pos.x - rect.x);
      const auto width = static_cast<std::size_t>(rect.width);
      const auto count = props.option_count;
      const auto index = x * (count / width) + x * (count % width) / width;
      next = static_cast<int>(std::min(index, static_cast<std::size_t>(last)));
    } else if (state.focused) {
      next = clamp_index(state.selected + SegmentStep(route.input));
    }
    if (next != state.selected) {
      props.selected.Set(next);
      state.selected = next;
      state.changed = true;
    }
  }
  const bool animate = ResolveMotion(props.motion);
  const float target = static_cast<float>(state.selected);
  state.visual_position = std::clamp(AnimateValue(GetStateSlot(id, animate), target, animate),
                                     0.0f, static_cast<float>(last));
  DrawStyled(rect, &StyleHooks::draw_segmented, id, rect, props, state);
  return state;
}

core::ClickableResult PageBuilder::ListItem(const ListItemProps& props) {
  const bool has_subtitle = props.subtitle != nullptr && props.subtitle[0] != '\0';
  const int default_height =
      has_subtitle ? std::max({48, theme_.button_height + 12,
                               internal::TextHeight(TextRole::kBody, theme_) +
                                   internal::TextHeight(TextRole::kCaption, theme_) + 14})
                   : theme_.button_height + 4;
  const LayoutRect placement = AllocateRect(props.width, DefaultSize(props.height, default_height));
  const Rect rect = placement.ToRect();
  const WidgetId id = ResolveId(props.id);
  const auto route = PrepareInteraction(id, placement, props.enabled);
  if (measuring_) {
    return {};
  }
  const auto state = core::UpdateClickable({id, route.hit_rect, props.enabled}, route.slot,
                                           route.input, route.gesture, context_.dt_ms,
                                           route.focused);
  DrawStyled(rect, &StyleHooks::draw_list_item, id, rect, props, state);
  return state;
}

core::ToggleableResult PageBuilder::Switch(const SwitchProps& props) {
  const LayoutRect placement = AllocateRect(DefaultSize(props.width, theme_.switch_width),
                                            DefaultSize(props.height, theme_.switch_height));
  const Rect rect = placement.ToRect();
  const WidgetId id = ResolveId(props.id);
  const auto route = PrepareInteraction(id, placement, props.enabled);
  if (measuring_) {
    return {};
  }
  auto state = core::UpdateToggleable({id, route.hit_rect, props.enabled}, route.slot, props.value,
                                      route.input, route.gesture, context_.dt_ms, route.focused);
  state.visual_position = std::clamp(
      AnimateValue(route.slot, state.visual_position, ResolveMotion(props.motion)), 0.0f, 1.0f);
  DrawStyled(rect, &StyleHooks::draw_switch, id, rect, props, state);
  return state;
}

core::RangeResult PageBuilder::Slider(const SliderProps& props) {
  const bool horizontal = props.axis == core::Axis::kHorizontal;
  const LayoutRect placement =
      AllocateRect(DefaultSize(props.width, horizontal ? 0 : theme_.slider_height),
                   DefaultSize(props.height, horizontal ? theme_.slider_height : 0));
  const Rect rect = placement.ToRect();
  const WidgetId id = ResolveId(props.id);
  const auto route = PrepareInteraction(id, placement, props.enabled);
  if (measuring_) {
    return {};
  }
  auto state = core::UpdateRange(
      {id, rect, props.min_value, props.max_value, props.step, props.axis, props.enabled,
       &route.hit_rect},
      route.slot, props.value, route.input, route.gesture,
      props.enabled ? route.focused : HasFocus(id));
  if (route.pointer_cancelled && !state.committed) {
    state.cancelled = true;
  }
  auto visual_state = state;
  const bool animate = !state.dragging && ResolveMotion(props.motion);
  visual_state.normalized =
      std::clamp(AnimateValue(route.slot, state.normalized, animate), 0.0f, 1.0f);
  DrawStyled(rect, &StyleHooks::draw_slider, id, rect, props, visual_state);
  return state;
}

}
