#pragma once

#include <utility>

#include "mooncake_ui/kit/builder.h"

namespace mcui::kit::internal {

const StyleHooks& DefaultStyles();
int TextWidth(const char* text, TextRole role, const Theme& theme);
int TextHeight(TextRole role, const Theme& theme);
render::Size MeasureLabel(const LabelProps& props, const Theme& theme, int16_t width);
render::Rect SourceRect(const render::SurfaceView& surface, const render::Rect& requested);
void DrawCardSkin(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                  const NineSliceSurface& skin, void* data);
bool DrawClippedText(render::Canvas& canvas, uint32_t id, const render::Rect& box,
                     const render::Rect& clip, const char* text, TextRole role, render::Color color,
                     const Theme& theme, render::TextAlign align);
render::Color InterpolateColor(render::Color from, render::Color to, float position);
render::Color ScaleAlpha(render::Color color, float opacity);
bool PaintFocus(render::Canvas& canvas, uint32_t id, const render::Rect& rect, int16_t radius,
                const Theme& theme);
bool IsDarkTheme(const Theme& theme);
void CountDropped(void* data, bool accepted);

template <typename Fn, typename... Args>
void Draw(const PageContext& context, const render::Rect& rect, Fn draw, Args&&... args) {
  auto* canvas = context.canvas;
  if (canvas == nullptr || rect.Empty()) {
    return;
  }
  const render::Rect previous_clip = canvas->Clip();
  const uint8_t previous_layer = canvas->Layer();
  canvas->SetClip(previous_clip.Intersect(rect));
  canvas->SetLayer(context.z_layer);
  draw(*canvas, std::forward<Args>(args)...);
  canvas->SetClip(previous_clip);
  canvas->SetLayer(previous_layer);
}

}
