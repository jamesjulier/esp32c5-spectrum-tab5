#include "mooncake_ui/render/compositor.h"

#include <algorithm>
#include <bitset>
#include <cstring>
#include <limits>

#include "mooncake_ui/render/font.h"
#if MCUI_RENDER_TTF
#include "mooncake_ui/render/ttf.h"
#endif

namespace mcui::render {
namespace {

constexpr std::size_t kLayerCount = std::numeric_limits<uint8_t>::max() + 1;

struct DrawPlan {
  std::bitset<kLayerCount> layers;
  std::size_t first_index = 0;
  uint8_t first_layer = 0;
  bool covered = false;

  bool Skips(const DrawCmd& cmd, std::size_t index) const {
    return cmd.z_layer < first_layer || (cmd.z_layer == first_layer && index < first_index);
  }
};

Rect CommandClip(const DrawCmd& cmd, const Rect& area) {
  return area.Intersect(cmd.clip).Intersect(cmd.bounds);
}

bool Covers(const DrawCmd& cmd, const Rect& area) {
  if (cmd.alpha_mask != nullptr || !cmd.opaque ||
      (cmd.blend_mode != BlendMode::kSrcOver && cmd.blend_mode != BlendMode::kSrc) ||
      !cmd.clip.Contains(area) || !cmd.bounds.Contains(area)) {
    return false;
  }
  switch (cmd.type) {
    case CmdType::kFillRect:
      return cmd.color.a == 255;
    case CmdType::kRoundRect: {
      const auto& shape = cmd.payload.round_rect;
      return shape.radius <= 0 && cmd.color.a == 255 &&
             (shape.border_width <= 0 || shape.border_color.a == 255);
    }
    case CmdType::kBlit: {
      const auto& blit = cmd.payload.blit;
      return blit.pixels != nullptr && blit.src_w > 0 && blit.src_h > 0 &&
             blit.src_stride >= blit.src_w && cmd.color.a == 255 &&
             Rect{blit.dst.x, blit.dst.y, blit.src_w, blit.src_h}.Contains(area);
    }
    case CmdType::kBlitSurface: {
      const auto& blit = cmd.payload.blit_surface;
      if (blit.opacity != 255 || BytesPerPixel(blit.src.format) != 2 || !blit.src.Valid() ||
          !detail::IsIntegerTranslation(blit.transform)) {
        return false;
      }
      const float x = blit.transform.tx;
      const float y = blit.transform.ty;
      return x <= area.x && y <= area.y && x + blit.src.width >= area.x + area.width &&
             y + blit.src.height >= area.y + area.height;
    }
    case CmdType::kLine:
    case CmdType::kArc:
    case CmdType::kText:
#if MCUI_RENDER_TTF
    case CmdType::kTtfText:
#endif
    case CmdType::kAlphaMask:
#if MCUI_RENDER_EFFECTS
    case CmdType::kCustomPass:
#endif
#if MCUI_RENDER_VECTOR
    case CmdType::kFillPath:
    case CmdType::kStrokePath:
#endif
      return false;
  }
  return false;
}

DrawPlan PlanDraw(const DisplayList& list, const Rect& dirty) {
  DrawPlan plan;
  for (std::size_t i = 0; i < list.Count(); ++i) {
    const DrawCmd& cmd = list.Data()[i];
    if (CommandClip(cmd, dirty).Empty()) {
      continue;
    }
    plan.layers.set(cmd.z_layer);
    if (cmd.z_layer >= plan.first_layer && Covers(cmd, dirty)) {
      plan.first_layer = cmd.z_layer;
      plan.first_index = i;
      plan.covered = true;
    }
  }
  return plan;
}

uint32_t CountCulled(const DisplayList& list, const Rect& dirty, const DrawPlan& plan) {
  uint32_t count = 0;
  for (std::size_t i = 0; i < list.Count(); ++i) {
    const DrawCmd& cmd = list.Data()[i];
    if (plan.Skips(cmd, i) && !CommandClip(cmd, dirty).Empty()) {
      ++count;
    }
  }
  return count;
}

void CountReplay(const Rect& clip, uint32_t* replayed_pixels) {
  if (replayed_pixels != nullptr) {
    const uint32_t remaining = std::numeric_limits<uint32_t>::max() - *replayed_pixels;
    *replayed_pixels += std::min(remaining, static_cast<uint32_t>(clip.Area()));
  }
}

void Replay(IRasterizer& rasterizer, const DisplayList& list, const DrawPlan& plan,
            const Surface& target, Point origin, const Rect& tile, const IMaskSpanProvider* mask,
            uint32_t* replayed_pixels) {
  for (std::size_t layer = plan.first_layer; layer < kLayerCount; ++layer) {
    if (!plan.layers.test(layer)) {
      continue;
    }
    const std::size_t first = layer == plan.first_layer ? plan.first_index : 0;
    for (std::size_t i = first; i < list.Count(); ++i) {
      const DrawCmd& cmd = list.Data()[i];
#if MCUI_RENDER_EFFECTS
      if (cmd.type == CmdType::kCustomPass) {
        continue;
      }
#endif
      if (cmd.z_layer == layer) {
        const Rect clip = CommandClip(cmd, tile);
        if (!clip.Empty()) {
          rasterizer.Draw(target, origin, clip, cmd, mask);
          CountReplay(clip, replayed_pixels);
        }
      }
    }
  }
}

void DrawTile(IRasterizer& rasterizer, const DisplayList& list, const DrawPlan& plan,
              const Surface& target, Point origin, const Rect& tile, Color clear_color,
              const IMaskSpanProvider* mask, uint32_t& replayed_pixels) {
  if (!plan.covered) {
    rasterizer.FillRectRaw(target, origin, tile, clear_color, mask);
  }
  Replay(rasterizer, list, plan, target, origin, tile, mask, &replayed_pixels);
  rasterizer.FinishSurface(target);
}

ByteRange RawBytes(const void* data, std::size_t size) {
  const auto base = reinterpret_cast<std::uintptr_t>(data);
  return data != nullptr && size <= std::numeric_limits<std::uintptr_t>::max() - base
             ? ByteRange{base, base + size}
             : ByteRange{};
}

#if MCUI_RENDER_VECTOR
bool ShaderOverlaps(const Paint& paint, ByteRange bytes) {
  switch (paint.type) {
    case PaintType::kLinearGradient:
      return bytes.Overlaps(RawBytes(paint.shader.linear, sizeof(LinearGradient)));
    case PaintType::kRadialGradient:
      return bytes.Overlaps(RawBytes(paint.shader.radial, sizeof(RadialGradient)));
    case PaintType::kConicGradient:
      return bytes.Overlaps(RawBytes(paint.shader.conic, sizeof(ConicGradient)));
    case PaintType::kPattern: {
      const SurfacePattern* pattern = paint.shader.pattern;
      return pattern != nullptr && (bytes.Overlaps(RawBytes(pattern, sizeof(SurfacePattern))) ||
                                    bytes.Overlaps(pattern->surface.ByteSpan()));
    }
    case PaintType::kSolid:
      return false;
  }
  return false;
}
#endif

ByteRange SourceBytes(const DrawCmd& cmd) {
  switch (cmd.type) {
    case CmdType::kBlit: {
      const auto& blit = cmd.payload.blit;
      return SurfaceView::FromRgb565(blit.pixels, blit.src_w, blit.src_h, blit.src_stride)
          .ByteSpan();
    }
    case CmdType::kAlphaMask: {
      const auto& mask = cmd.payload.alpha_mask;
      if (mask.src_w <= 0 || (mask.bpp != 1 && mask.bpp != 4 && mask.bpp != 8)) {
        return {};
      }
      const auto row_bytes = static_cast<int16_t>((mask.src_w * mask.bpp + 7) / 8);
      return SurfaceView::FromAlpha8(mask.mask_data, row_bytes, mask.src_h, mask.src_stride_bytes)
          .ByteSpan();
    }
    case CmdType::kBlitSurface:
      return cmd.payload.blit_surface.src.ByteSpan();
    case CmdType::kText: {
      const BitmapFont* font = cmd.payload.text.font;
      return font == nullptr ? ByteRange{} : RawBytes(font->bitmap_data, font->bitmap_size);
    }
#if MCUI_RENDER_TTF
    case CmdType::kTtfText: {
      const auto* font = cmd.payload.ttf_text.font;
      return font == nullptr ? ByteRange{} : RawBytes(font->Data(), font->DataSize());
    }
#endif
    case CmdType::kFillRect:
    case CmdType::kRoundRect:
    case CmdType::kLine:
    case CmdType::kArc:
#if MCUI_RENDER_VECTOR
    case CmdType::kFillPath:
    case CmdType::kStrokePath:
#endif
#if MCUI_RENDER_EFFECTS
    case CmdType::kCustomPass:
#endif
      return {};
  }
  return {};
}

bool SourceOverlaps(const DrawCmd& cmd, ByteRange bytes) {
  if (cmd.alpha_mask != nullptr &&
      (bytes.Overlaps(RawBytes(cmd.alpha_mask, sizeof(AlphaMaskDesc))) ||
       bytes.Overlaps(cmd.alpha_mask->mask.ByteSpan()))) {
    return true;
  }
  if (cmd.type == CmdType::kText && cmd.payload.text.is_external) {
    const auto& text = cmd.payload.text.external;
    if (bytes.Overlaps(RawBytes(text.ptr, text.len))) {
      return true;
    }
  }
#if MCUI_RENDER_VECTOR
  if (cmd.type == CmdType::kFillPath || cmd.type == CmdType::kStrokePath) {
    const auto& vector = cmd.payload.vector_path;
    const auto& path = vector.path;
    return bytes.Overlaps(RawBytes(path.verbs, path.verb_count * sizeof(PathVerb))) ||
           bytes.Overlaps(RawBytes(path.points, path.point_count * sizeof(PointF))) ||
           ShaderOverlaps(vector.paint, bytes) ||
           (cmd.type == CmdType::kStrokePath &&
            bytes.Overlaps(RawBytes(vector.stroke.pattern, sizeof(StrokePattern))));
  }
#endif
#if MCUI_RENDER_TTF
  if (cmd.type == CmdType::kTtfText) {
    const auto& text = cmd.payload.ttf_text;
    if (bytes.Overlaps(RawBytes(text.font, sizeof(TtfFont))) ||
        bytes.Overlaps(RawBytes(text.utf8, text.text_len))) {
      return true;
    }
  }
#endif
  return bytes.Overlaps(SourceBytes(cmd));
}

bool CanRender(const CompositorConfig& config, const DisplayCaps& caps, Size alignment) {
  const Surface& primary = config.primary_surface;
  const Surface& secondary = config.secondary_surface;
  if (caps.width <= 0 || caps.height <= 0 || caps.width % alignment.width != 0 ||
      caps.height % alignment.height != 0 || !primary.Valid() || primary.format != caps.format) {
    return false;
  }
  if (secondary.BytesData() != nullptr && (!secondary.Valid() || secondary.format != caps.format ||
                                           primary.ByteSpan().Overlaps(secondary.ByteSpan()))) {
    return false;
  }
  switch (config.mode) {
    case RenderMode::kDirectBuffer:
      return primary.width >= caps.width && primary.height >= caps.height;
    case RenderMode::kPartialStrip:
      return primary.width >= alignment.width && primary.height >= alignment.height;
  }
  return false;
}

void RenderTiles(IDisplayBackend& backend, IRasterizer& rasterizer, const DisplayList& list,
                 const DrawPlan& plan, const Rect& dirty, const CompositorConfig& config,
                 Size alignment, const IMaskSpanProvider* mask, bool& use_secondary,
                 uint32_t& replayed_pixels) {
  const Surface& primary = config.primary_surface;
  const Surface& secondary = config.secondary_surface;
  const int max_width = primary.width - primary.width % alignment.width;
  const int max_height = primary.height - primary.height % alignment.height;
  for (int y = dirty.y; y < dirty.Bottom();) {
    const auto height = static_cast<int16_t>(std::min(max_height, dirty.Bottom() - y));
    for (int x = dirty.x; x < dirty.Right();) {
      const auto width = static_cast<int16_t>(std::min(max_width, dirty.Right() - x));
      const Rect tile{static_cast<int16_t>(x), static_cast<int16_t>(y), width, height};
      const bool fits_secondary =
          secondary.Valid() && secondary.width >= width && secondary.height >= height;
      const bool selected_secondary = use_secondary && fits_secondary;
      const Surface& active = selected_secondary ? secondary : primary;
      const uint8_t bpp = BytesPerPixel(active.format);
      const Surface packed =
          Surface::FromBytes(active.BytesData(), width, height, width * bpp, active.format);
      const Surface surface = active.EffectiveStrideBytes() == active.width * bpp
                                  ? packed
                                  : active.SubSurface({0, 0, width, height});
      backend.WaitSurfaceReady(surface);
      DrawTile(rasterizer, list, plan, surface, {tile.x, tile.y}, tile, config.clear_color, mask,
               replayed_pixels);
      backend.Present(tile, surface);
      use_secondary = !selected_secondary;
      x += width;
    }
    y += height;
  }
}

#if MCUI_RENDER_EFFECTS
Point TopLeft(const Rect& rect) { return {rect.x, rect.y}; }

Rect ExpandWithin(const Rect& rect, int radius, const Rect& bounds) {
  const int left = std::max<int>(bounds.x, rect.x - radius);
  const int top = std::max<int>(bounds.y, rect.y - radius);
  const int right = std::min<int>(bounds.Right(), rect.Right() + radius);
  const int bottom = std::min<int>(bounds.Bottom(), rect.Bottom() + radius);
  return {static_cast<int16_t>(left), static_cast<int16_t>(top),
          static_cast<int16_t>(right - left), static_cast<int16_t>(bottom - top)};
}

Surface PackedSurface(void* data, Size size, PixelFormat format) {
  return Surface::FromBytes(data, size.width, size.height, size.width * BytesPerPixel(format),
                            format);
}

Surface LocalSurface(const Surface& surface, const Rect& extent, const Rect& part) {
  return surface.SubSurface({static_cast<int16_t>(part.x - extent.x),
                             static_cast<int16_t>(part.y - extent.y), part.width, part.height});
}

ByteRange EffectsRange(EffectsScratch scratch) {
  const auto address = reinterpret_cast<std::uintptr_t>(scratch.data);
  if (!scratch.Valid() || scratch.size_bytes > std::numeric_limits<std::uintptr_t>::max() -
                                                   address) {
    return {};
  }
  return {address, address + scratch.size_bytes};
}

bool ScratchOverlapsSources(const DisplayList& list, ByteRange scratch) {
  for (std::size_t i = 0; i < list.Count(); ++i) {
    const DrawCmd& cmd = list.Data()[i];
    if (SourceOverlaps(cmd, scratch)) {
      return true;
    }
  }
  return false;
}

void CopyPixels(const Surface& source, const Surface& destination, const Rect& region,
                const IMaskSpanProvider* mask = nullptr) {
  const int bpp = BytesPerPixel(source.format);
  for (int y = 0; y < region.height; ++y) {
    const Span span = mask == nullptr ? Span{region.x, region.Right()}
                                      : mask->RowSpan(region.y + y);
    const int left = std::max<int>(span.x_min, region.x);
    const int right = std::min<int>(span.x_max, region.Right());
    if (left < right) {
      const int offset = (left - region.x) * bpp;
      std::memcpy(destination.RowBytes(y) + offset, source.RowBytes(y) + offset,
                  (right - left) * bpp);
    }
  }
}

void ClearPixels(IRasterizer& rasterizer, const Surface& surface, const Rect& area, Color color) {
  const DrawCmd cmd{.bounds = area, .clip = area, .color = color, .blend_mode = BlendMode::kSrc};
  rasterizer.Draw(surface, TopLeft(area), area, cmd, nullptr);
}

void Grow(Size& size, const Rect& rect) {
  size.width = std::max(size.width, rect.width);
  size.height = std::max(size.height, rect.height);
}

struct TileDependencies {
  Rect needed{};
  int read_radius = 0;
  bool has_pass = false;
  bool has_blur = false;
};

struct TileEffects {
  Rect work{};
  bool spatial = false;
  bool blur = false;
};

class EffectsPlan {
 public:
  EffectsPlan(const DisplayList& list, Rect screen, PixelFormat format,
              const IMaskSpanProvider* mask, const Rect* dirty, std::size_t dirty_count)
      : list_(list), screen_(screen), format_(format), mask_(mask), dirty_(dirty),
        dirty_count_(dirty_count) {
    if (dirty_count == 0) {
      return;
    }
    for (std::size_t i = 0; i < list_.Count(); ++i) {
      const DrawCmd& cmd = list_.Data()[i];
      layers_.set(cmd.z_layer);
      has_pass_ |= cmd.type == CmdType::kCustomPass;
    }
  }

  RenderStatus Prepare(Size limit, Size alignment, EffectsScratch scratch, bool preserve,
                       ByteRange target, ByteRange secondary = {}) {
    if (!has_pass_) {
      return RenderStatus::kOk;
    }
    for (std::size_t i = 0; i < dirty_count_; ++i) {
      Grow(tile_size_, dirty_[i]);
    }
    tile_size_.width = std::min(tile_size_.width, limit.width);
    tile_size_.height = std::min(tile_size_.height, limit.height);

    const ByteRange bytes = EffectsRange(scratch);
    const std::size_t bpp = BytesPerPixel(format_);
    const std::size_t padding = (bpp - bytes.begin % bpp) % bpp;
    const std::size_t capacity = scratch.Valid() && !bytes.Empty() && scratch.size_bytes >= padding
                                     ? scratch.size_bytes - padding
                                     : 0;
    const std::size_t screen_bytes = static_cast<std::size_t>(screen_.Area()) * bpp;
    for (;;) {
      Size work_size{};
      bool has_blur = false;
      bool spatial = false;
      VisitTiles([&](const Rect& tile) {
        const TileEffects info = Analyze(tile);
        Grow(work_size, info.work);
        spatial |= info.spatial;
        has_blur |= info.blur;
        return RenderStatus::kOk;
      });
      if (work_size.width == 0) {
        return RenderStatus::kOk;
      }
      if ((scratch.Valid() && bytes.Empty()) || bytes.Overlaps(target) ||
          bytes.Overlaps(secondary) || ScratchOverlapsSources(list_, bytes)) {
        return RenderStatus::kInvalidConfig;
      }
      if (capacity == 0) {
        return RenderStatus::kScratchExhausted;
      }

      const bool tiled = tile_size_.width < screen_.width || tile_size_.height < screen_.height;
      const bool snapshot = preserve && spatial && tiled;
      plane_bytes_ = static_cast<std::size_t>(work_size.width) * work_size.height * bpp;
      const std::size_t snapshot_bytes = snapshot ? screen_bytes : 0;
      const std::size_t blur_bytes =
          StackBlurScratchBytes(work_size.width, work_size.height, has_blur, format_);
      if (snapshot_bytes <= capacity && blur_bytes <= capacity - snapshot_bytes &&
          plane_bytes_ <= (capacity - snapshot_bytes - blur_bytes) / 2) {
        auto* const storage = static_cast<uint8_t*>(scratch.data) + padding;
        snapshot_ = snapshot ? PackedSurface(storage, {screen_.width, screen_.height}, format_)
                             : Surface{};
        planes_ = storage + snapshot_bytes;
        const std::size_t fixed = snapshot_bytes + 2 * plane_bytes_;
        remaining_ = capacity - fixed;
        peak_ = padding + fixed;
        break;
      }
      if (!Shrink(alignment)) {
        return RenderStatus::kScratchExhausted;
      }
    }
    const RenderStatus status = ValidatePasses();
    if (status == RenderStatus::kOk) {
      peak_ += callback_reservation_;
    }
    return status;
  }

  bool active() const { return planes_ != nullptr; }
  std::size_t peak() const { return peak_; }

  void CaptureTarget(const Surface& target) const {
    if (snapshot_.Valid()) {
      CopyPixels(target, snapshot_, screen_);
    }
  }

  template <typename Visitor>
  RenderStatus VisitTiles(const Visitor& visit) const {
    for (std::size_t i = 0; i < dirty_count_; ++i) {
      const Rect& area = dirty_[i];
      for (int y = area.y; y < area.Bottom(); y += tile_size_.height) {
        const auto h = static_cast<int16_t>(std::min<int>(tile_size_.height, area.Bottom() - y));
        for (int x = area.x; x < area.Right(); x += tile_size_.width) {
          const auto w = static_cast<int16_t>(std::min<int>(tile_size_.width, area.Right() - x));
          const RenderStatus status = visit({static_cast<int16_t>(x), static_cast<int16_t>(y),
                                             w, h});
          if (status != RenderStatus::kOk) {
            return status;
          }
        }
      }
    }
    return RenderStatus::kOk;
  }

  RenderStatus RenderTile(IRasterizer& rasterizer, const Rect& tile, Color clear_color,
                          const Surface& old_target, Surface& center,
                          uint32_t* replayed_pixels) const {
    const Rect work = Analyze(tile).work;
    if (work.Empty()) {
      center = {};
      return RenderStatus::kOk;
    }
    Surface input = Plane(work, 0);
    Surface output = Plane(work, 1);
    if (old_target.Valid()) {
      const Surface& source = snapshot_.Valid() ? snapshot_ : old_target;
      CopyPixels(source.SubSurface(work), input, work);
    } else {
      ClearPixels(rasterizer, input, work, clear_color);
    }
    const DrawPlan plan = PlanDraw(list_, work);
    for (std::size_t layer = plan.first_layer; layer < kLayerCount; ++layer) {
      if (!plan.layers.test(layer)) {
        continue;
      }
      for (std::size_t i = layer == plan.first_layer ? plan.first_index : 0;
           i < list_.Count(); ++i) {
        const DrawCmd& cmd = list_.Data()[i];
        if (cmd.z_layer != layer) {
          continue;
        }
        if (cmd.type == CmdType::kCustomPass) {
          const Rect region = PassCenter(tile, i);
          if (region.Empty()) {
            continue;
          }
          rasterizer.FinishSurface(input);
          CopyPixels(input, output, work);
          const Surface area = LocalSurface(output, work, region);
          const RenderStatus status = cmd.payload.custom_pass.fn(
              Context(cmd, input, work, area, region, false));
          if (status != RenderStatus::kOk) {
            return status;
          }
          if (mask_ == nullptr) {
            std::swap(input, output);
          } else {
            CopyPixels(area, LocalSurface(input, work, region), region, mask_);
          }
          CountReplay(region, replayed_pixels);
        } else {
          const Rect clip = CommandClip(cmd, work);
          if (!clip.Empty()) {
            rasterizer.Draw(input, TopLeft(work), clip, cmd, mask_);
            CountReplay(clip, replayed_pixels);
          }
        }
      }
    }
    rasterizer.FinishSurface(input);
    center = LocalSurface(input, work, tile);
    return RenderStatus::kOk;
  }

 private:
  bool Shrink(Size alignment) {
    const int x_steps = tile_size_.width / alignment.width;
    const int y_steps = tile_size_.height / alignment.height;
    if (x_steps <= 1 && y_steps <= 1) {
      return false;
    }
    if (x_steps > 1 && (y_steps <= 1 || tile_size_.width >= tile_size_.height)) {
      tile_size_.width = (x_steps / 2) * alignment.width;
    } else {
      tile_size_.height = (y_steps / 2) * alignment.height;
    }
    return true;
  }

  bool ContainsVisiblePixels(const Rect& region) const {
    if (region.Empty()) {
      return false;
    }
    if (mask_ == nullptr) {
      return true;
    }
    for (int y = region.y; y < region.Bottom(); ++y) {
      const Span span = mask_->RowSpan(y);
      if (std::max(span.x_min, region.x) < std::min(span.x_max, region.Right())) {
        return true;
      }
    }
    return false;
  }

  TileDependencies FindDependencies(const Rect& tile, std::size_t stop) const {
    TileDependencies result{.needed = tile};
    for (std::size_t layer = kLayerCount; layer-- != 0;) {
      if (!layers_.test(layer)) {
        continue;
      }
      for (std::size_t i = list_.Count(); i-- != 0;) {
        const DrawCmd& cmd = list_.Data()[i];
        if (cmd.z_layer != layer) {
          continue;
        }
        if (i == stop) {
          return result;
        }
        if (Covers(cmd, result.needed)) {
          if (stop != list_.Count()) {
            result.needed = {};
          }
          return result;
        }
        if (cmd.type != CmdType::kCustomPass) {
          continue;
        }
        const Rect center = CommandClip(cmd, result.needed);
        if (!ContainsVisiblePixels(center)) {
          continue;
        }
        const auto& pass = cmd.payload.custom_pass;
        result.has_pass = true;
        result.read_radius = std::max<int>(result.read_radius, pass.read_radius);
        result.needed = result.needed.Union(ExpandWithin(center, pass.read_radius, screen_));
        if (pass.fn == EffectsPassStackBlur && pass.user_data != nullptr &&
            static_cast<const StackBlurPassParams*>(pass.user_data)->radius != 0) {
          result.has_blur = true;
        }
      }
    }
    return result;
  }

  TileEffects Analyze(const Rect& tile) const {
    const TileDependencies dependency = FindDependencies(tile, list_.Count());
    if (!dependency.has_pass) {
      return {};
    }
    const Rect needed = dependency.needed;
    const int radius = std::max({dependency.read_radius, tile.x - needed.x, tile.y - needed.y,
                                 needed.Right() - tile.Right(), needed.Bottom() - tile.Bottom()});
    return {ExpandWithin(tile, radius, screen_), dependency.read_radius != 0, dependency.has_blur};
  }

  Rect PassCenter(const Rect& tile, std::size_t index) const {
    const Rect region = CommandClip(list_.Data()[index], FindDependencies(tile, index).needed);
    return ContainsVisiblePixels(region) ? region : Rect{};
  }

  Surface Plane(const Rect& work, int slot) const {
    return PackedSurface(planes_ + slot * plane_bytes_, {work.width, work.height}, format_);
  }

  PixelPassContext Context(const DrawCmd& cmd, const Surface& input, const Rect& work,
                           const Surface& output, const Rect& center, bool validate_only) const {
    return {SurfaceView::FromSurface(input), work, output, center,
            {remaining_ == 0 ? nullptr : planes_ + 2 * plane_bytes_, remaining_},
            cmd.payload.custom_pass.user_data, validate_only};
  }

  RenderStatus ValidatePasses() {
    for (std::size_t i = 0; i < list_.Count(); ++i) {
      const DrawCmd& cmd = list_.Data()[i];
      if (cmd.type != CmdType::kCustomPass) {
        continue;
      }
      Size input_size{}, output_size{};
      VisitTiles([&](const Rect& tile) {
        const Rect center = PassCenter(tile, i);
        if (!center.Empty()) {
          Grow(input_size, Analyze(tile).work);
          Grow(output_size, center);
        }
        return RenderStatus::kOk;
      });
      if (output_size.width == 0) {
        continue;
      }
      const auto& pass = cmd.payload.custom_pass;
      if (pass.fn == nullptr) {
        return RenderStatus::kInvalidConfig;
      }
      const Rect work{0, 0, input_size.width, input_size.height};
      const Rect center{0, 0, output_size.width, output_size.height};
      const Surface input = Plane(work, 0);
      const Surface output = LocalSurface(Plane(work, 1), work, center);
      const RenderStatus status = pass.fn(Context(cmd, input, work, output, center, true));
      if (status != RenderStatus::kOk) {
        return status;
      }
      std::size_t used = remaining_;
      if (pass.fn == EffectsPassStackBlur) {
        const auto& params = *static_cast<const StackBlurPassParams*>(pass.user_data);
        if (params.radius > pass.read_radius) {
          return RenderStatus::kInvalidConfig;
        }
        used = StackBlurScratchBytes(work.width, work.height, params.radius, format_);
      }
      callback_reservation_ = std::max(callback_reservation_, used);
    }
    return RenderStatus::kOk;
  }

  const DisplayList& list_;
  Rect screen_;
  PixelFormat format_;
  const IMaskSpanProvider* mask_;
  const Rect* dirty_;
  std::size_t dirty_count_;
  std::bitset<kLayerCount> layers_{};
  bool has_pass_ = false;
  Size tile_size_{};
  Surface snapshot_{};
  uint8_t* planes_ = nullptr;
  std::size_t plane_bytes_ = 0;
  std::size_t remaining_ = 0;
  std::size_t peak_ = 0;
  std::size_t callback_reservation_ = 0;
};

Surface PackedStrip(const CompositorConfig& config, const Rect& tile, bool& use_secondary) {
  const Surface& secondary = config.secondary_surface;
  const bool selected = use_secondary && secondary.Valid() && secondary.width >= tile.width &&
                        secondary.height >= tile.height;
  use_secondary = !selected;
  const Surface& active = selected ? secondary : config.primary_surface;
  return PackedSurface(active.BytesData(), {tile.width, tile.height}, active.format);
}

RenderStatus RenderEffectsFrame(const EffectsPlan& effects, IDisplayBackend& backend,
                                IRasterizer& rasterizer, const DisplayList& list,
                                const CompositorConfig& config, const IMaskSpanProvider* mask,
                                FrameStats& stats) {
  bool use_secondary = false;
  return effects.VisitTiles([&](const Rect& tile) {
    Surface center;
    const RenderStatus status = effects.RenderTile(rasterizer, tile, config.clear_color, {},
                                                   center, &stats.replayed_pixels);
    if (status != RenderStatus::kOk) {
      return status;
    }
    const bool strip = config.mode == RenderMode::kPartialStrip;
    const Surface output = strip ? PackedStrip(config, tile, use_secondary)
                                 : config.primary_surface.SubSurface(tile);
    if (strip) {
      backend.WaitSurfaceReady(output);
    }
    if (center.Valid()) {
      CopyPixels(center, output, tile, strip ? nullptr : mask);
    } else {
      const DrawPlan plan = PlanDraw(list, tile);
      stats.culled_cmds += plan.covered ? CountCulled(list, tile, plan) : 0;
      DrawTile(rasterizer, list, plan, output, TopLeft(tile), tile, config.clear_color, mask,
               stats.replayed_pixels);
    }
    backend.Present(tile, output);
    return RenderStatus::kOk;
  });
}
#endif

bool SameCommands(const DisplayList& prev, const DisplayList& curr) {
  if (prev.Count() != curr.Count()) {
    return false;
  }
  for (std::size_t i = 0; i < curr.Count(); ++i) {
    const DrawCmd& a = prev.Data()[i];
    const DrawCmd& b = curr.Data()[i];
    if (a.id != b.id || !DrawCmdContentEquals(a, b)) {
      return false;
    }
  }
  return true;
}
}

Compositor::Compositor(IDisplayBackend& backend, IRasterizer& rasterizer,
                       const CompositorConfig& config)
    : backend_(backend),
      rasterizer_(rasterizer),
      config_(config),
      dirty_tracker_(config.dirty_config),
      prev_(config.prev_cmd_storage, config.prev_cmd_capacity, config.prev_cmd_index_slots,
            config.prev_cmd_index_capacity) {
  InvalidateAll();
}

void Compositor::Invalidate(const Rect& rect) { dirty_tracker_.Invalidate(rect); }
void Compositor::InvalidateAll() { dirty_tracker_.InvalidateAll(); }

#if MCUI_RENDER_EFFECTS
std::size_t Compositor::LastEffectsScratchPeakBytes() const {
  return last_effects_scratch_peak_bytes_;
}
#endif

FrameStats Compositor::RenderFrame(const DisplayList& curr) {
  return RenderFrameImpl(curr, nullptr);
}

FrameStats Compositor::RenderFrameSwap(DisplayList& curr) {
  return RenderFrameImpl(curr, &curr);
}

FrameStats Compositor::RenderFrameImpl(const DisplayList& curr, DisplayList* swap_list) {
  const bool aliases_history = prev_.Data() != nullptr && prev_.Data() == curr.Data();
  if (aliases_history) {
    dirty_tracker_.InvalidateAll();
  }
  const auto normalize_failure = [swap_list](RenderStatus status) {
    return swap_list != nullptr && status == RenderStatus::kIdle ? RenderStatus::kInvalidConfig
                                                               : status;
  };
#if MCUI_RENDER_EFFECTS
  last_effects_scratch_peak_bytes_ = 0;
#endif
  if (prev_.Data() != nullptr && curr.Count() > prev_.Capacity()) {
    return {.status = RenderStatus::kScratchExhausted};
  }
  const DisplayCaps caps = backend_.Caps();
  const Size alignment{std::max<int16_t>(1, caps.align_x), std::max<int16_t>(1, caps.align_y)};
  if (!CanRender(config_, caps, alignment)) {
    InvalidateAll();
    return {.status = RenderStatus::kInvalidConfig};
  }
  DirtyTracker pending_dirty = dirty_tracker_;
  const DirtyResult dirty = pending_dirty.Compute(prev_, curr, caps);
  const Rect screen{0, 0, caps.width, caps.height};
  if (dirty.count != 0) {
    const RenderStatus status = rasterizer_.PrepareFrame(curr, screen);
    if (status != RenderStatus::kOk) {
      return {.status = normalize_failure(status)};
    }
  }
#if MCUI_RENDER_EFFECTS
  EffectsPlan effects(curr, screen, caps.format, caps.mask, dirty.rects, dirty.count);
  const auto& primary = config_.primary_surface;
  const Size limit{static_cast<int16_t>(primary.width - primary.width % alignment.width),
                   static_cast<int16_t>(primary.height - primary.height % alignment.height)};
  const RenderStatus effect_status =
      effects.Prepare(limit, alignment, config_.effects_scratch, false, primary.ByteSpan(),
                      config_.secondary_surface.ByteSpan());
  if (effect_status != RenderStatus::kOk) {
    return {.status = normalize_failure(effect_status)};
  }
  last_effects_scratch_peak_bytes_ = effects.peak();
#endif
  dirty_tracker_ = pending_dirty;
  if (dirty.count == 0 && SameCommands(prev_, curr)) {
    if (swap_list != nullptr) {
      swap_list->Clear();
    }
    return {.status = RenderStatus::kIdle};
  }

  FrameStats stats{};
  stats.status = dirty.count == 0 ? RenderStatus::kIdle : RenderStatus::kOk;
  if (dirty.count != 0) {
    stats.cmd_count = static_cast<uint32_t>(curr.Count());
    stats.dirty_rect_count = static_cast<uint32_t>(dirty.count);
    stats.full_frame = dirty.full_frame;

    backend_.BeginFrame(dirty.union_rect);
#if MCUI_RENDER_EFFECTS
    if (effects.active()) {
      for (std::size_t i = 0; i < dirty.count; ++i) {
        stats.dirty_pixels += dirty.rects[i].Area();
      }
      stats.status = RenderEffectsFrame(effects, backend_, rasterizer_, curr, config_, caps.mask,
                                        stats);
      backend_.EndFrame();
      if (stats.status != RenderStatus::kOk) {
        InvalidateAll();
        stats.status = normalize_failure(stats.status);
        return stats;
      }
    } else
#endif
    {
      bool use_secondary = false;
      for (std::size_t i = 0; i < dirty.count; ++i) {
        const Rect& rect = dirty.rects[i];
        stats.dirty_pixels += rect.Area();
        const DrawPlan plan = PlanDraw(curr, rect);
        if (plan.covered) {
          stats.culled_cmds += CountCulled(curr, rect, plan);
        }
        if (config_.mode == RenderMode::kDirectBuffer) {
          DrawTile(rasterizer_, curr, plan, config_.primary_surface, {}, rect, config_.clear_color,
                   caps.mask, stats.replayed_pixels);
          backend_.Present(rect, config_.primary_surface.SubSurface(rect));
        } else {
          RenderTiles(backend_, rasterizer_, curr, plan, rect, config_, alignment, caps.mask,
                      use_secondary, stats.replayed_pixels);
        }
      }
      backend_.EndFrame();
    }
  }

  if (swap_list != nullptr && prev_.Data() != nullptr && curr.Data() != nullptr &&
      !aliases_history && curr.Capacity() == prev_.Capacity()) {
    prev_.Swap(*swap_list);
  } else if ((swap_list != nullptr && aliases_history) || !prev_.CopyFrom(curr)) {
    InvalidateAll();
  }
  if (swap_list != nullptr) {
    swap_list->Clear();
  }
  return stats;
}

RenderStatus RenderToSurface(IRasterizer& rasterizer, const Surface& target,
                             const DisplayList& list, Color clear_color, bool clear,
                             const IMaskSpanProvider* mask) {
#if MCUI_RENDER_EFFECTS
  return RenderToSurface(rasterizer, target, list, clear_color, clear, mask, {});
}

RenderStatus RenderToSurface(IRasterizer& rasterizer, const Surface& target,
                             const DisplayList& list, Color clear_color, bool clear,
                             const IMaskSpanProvider* mask, EffectsScratch effects_scratch) {
#endif
  const ByteRange target_bytes = target.ByteSpan();
  if (target_bytes.Empty()) {
    return RenderStatus::kInvalidConfig;
  }
  for (std::size_t i = 0; i < list.Count(); ++i) {
    const DrawCmd& cmd = list.Data()[i];
    if (SourceOverlaps(cmd, target_bytes)) {
      return RenderStatus::kInvalidConfig;
    }
  }
  const Rect bounds{0, 0, target.width, target.height};
#if MCUI_RENDER_EFFECTS
  if (effects_scratch.Valid()) {
    const ByteRange scratch = EffectsRange(effects_scratch);
    if (scratch.Empty() || target_bytes.Overlaps(scratch)) {
      return RenderStatus::kInvalidConfig;
    }
  }
#endif
  const RenderStatus status = rasterizer.PrepareFrame(list, bounds);
  if (status != RenderStatus::kOk) {
    return status;
  }
#if MCUI_RENDER_EFFECTS
  EffectsPlan effects(list, bounds, target.format, mask, &bounds, 1);
  const RenderStatus effect_status =
      effects.Prepare({bounds.width, bounds.height}, {1, 1}, effects_scratch, !clear, target_bytes);
  if (effect_status != RenderStatus::kOk) {
    return effect_status;
  }
  if (effects.active()) {
    effects.CaptureTarget(target);
    return effects.VisitTiles([&](const Rect& tile) {
      Surface center;
      const RenderStatus rendered =
          effects.RenderTile(rasterizer, tile, clear_color, clear ? Surface{} : target,
                             center, nullptr);
      if (rendered != RenderStatus::kOk) {
        return rendered;
      }
      const Surface output = target.SubSurface(tile);
      if (center.Valid()) {
        CopyPixels(center, output, tile);
      } else {
        if (clear) {
          ClearPixels(rasterizer, output, tile, clear_color);
        }
        Replay(rasterizer, list, PlanDraw(list, tile), output, TopLeft(tile), tile, mask, nullptr);
        rasterizer.FinishSurface(output);
      }
      return RenderStatus::kOk;
    });
  }
#endif
  if (clear) {
    const DrawCmd cmd{
        .bounds = bounds, .clip = bounds, .color = clear_color, .blend_mode = BlendMode::kSrc};
    rasterizer.Draw(target, {}, bounds, cmd, nullptr);
  }
  Replay(rasterizer, list, PlanDraw(list, bounds), target, {}, bounds, mask, nullptr);
  rasterizer.FinishSurface(target);
  return RenderStatus::kOk;
}
}
