#include "mooncake_ui/render/effects.h"

#if MCUI_RENDER_EFFECTS

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

#include "mooncake_ui/render/allocator.h"

#include "pixel_encoding.h"

namespace mcui::render {
namespace {

using detail::ScaleChannel;

constexpr uint16_t SwapBytes(uint16_t value) {
  return static_cast<uint16_t>((value << 8) | (value >> 8));
}

template <typename T>
T Load(const uint8_t* data) {
  T value;
  std::memcpy(&value, data, sizeof(value));
  return value;
}

template <typename T>
void Store(uint8_t* data, T value) {
  std::memcpy(data, &value, sizeof(value));
}

Color ReadColor(const uint8_t* data, PixelFormat format) {
  switch (format) {
    case PixelFormat::kRgb565:
    case PixelFormat::kRgb565Swapped: {
      const uint16_t raw = Load<uint16_t>(data);
      return detail::DecodeRgb565(format == PixelFormat::kRgb565Swapped ? SwapBytes(raw) : raw);
    }
    case PixelFormat::kArgb8888: {
      const uint32_t value = Load<uint32_t>(data);
      return {static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8),
              static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 24)};
    }
    case PixelFormat::kAlpha8:
      return {0, 0, 0, *data};
  }
  return {};
}

void WriteColor(uint8_t* data, PixelFormat format, Color color) {
  switch (format) {
    case PixelFormat::kRgb565:
      Store(data, color.ToRgb565());
      break;
    case PixelFormat::kRgb565Swapped:
      Store(data, color.ToRgb565Swapped());
      break;
    case PixelFormat::kArgb8888:
      Store(data, (uint32_t{color.a} << 24) | (uint32_t{color.r} << 16) |
                      (uint32_t{color.g} << 8) | color.b);
      break;
    case PixelFormat::kAlpha8:
      *data = color.a;
      break;
  }
}

int BlurChannels(PixelFormat format) {
  return BytesPerPixel(format) == 2 ? 3 : BytesPerPixel(format);
}

ByteRange ScratchRange(EffectsScratch scratch, std::size_t used_bytes) {
  const auto base = reinterpret_cast<std::uintptr_t>(scratch.data);
  if (!scratch.Valid() || used_bytes > std::numeric_limits<std::uintptr_t>::max() - base) {
    return {};
  }
  return {base, base + used_bytes};
}

template <typename Sum>
class BlurKernel {
 public:
  explicit BlurKernel(int radius) : radius_(radius), reach_(radius + 1), divisor_(reach_ * reach_) {
    if constexpr (sizeof(Sum) == 4) {
      reciprocal_ = static_cast<uint32_t>(((uint64_t{1} << 32) + divisor_ - 1) / divisor_);
    }
  }

  template <std::size_t Channels, typename Read, typename Write>
  void BlurLine(int length, int first, int count, const Read& read, const Write& write) const {
    std::array<Sum, Channels> weighted{};
    std::array<Sum, Channels> trailing{};
    std::array<Sum, Channels> leading{};
    const int last = length - 1;
    const auto add = [&](const auto& pixel, Sum weight, Sum copies, auto& sum) {
      for (std::size_t c = 0; c < Channels; ++c) {
        weighted[c] += pixel[c] * weight;
        sum[c] += pixel[c] * copies;
      }
    };
    add(read(first), reach_, 1, trailing);
    const int left = std::min(radius_, first);
    const int right = std::min(radius_, last - first);
    for (int i = 1; i <= left; ++i) {
      add(read(first - i), reach_ - i, 1, trailing);
    }
    for (int i = 1; i <= right; ++i) {
      add(read(first + i), reach_ - i, 1, leading);
    }
    const Sum left_tail = radius_ - left;
    const Sum right_tail = radius_ - right;
    if (left_tail != 0) {
      add(read(0), left_tail * (left_tail + 1) / 2, left_tail, trailing);
    }
    add(read(std::min(first + radius_ + 1, last)), right_tail * (right_tail + 1) / 2,
        right_tail + 1, leading);

    const int end = first + count;
    for (int i = first; i < end; ++i) {
      std::array<uint8_t, Channels> pixel;
      for (std::size_t c = 0; c < Channels; ++c) {
        pixel[c] = Normalize(weighted[c]);
      }
      write(i - first, pixel);
      if (i + 1 == end) {
        break;
      }
      const auto center = read(i + 1);
      const auto leaving = read(std::max(0, i - radius_));
      const auto entering = read(std::min(i + radius_ + 2, last));
      for (std::size_t c = 0; c < Channels; ++c) {
        weighted[c] += leading[c] - trailing[c];
        trailing[c] += center[c] - leaving[c];
        leading[c] += entering[c] - center[c];
      }
    }
  }

 private:
  uint8_t Normalize(Sum weighted) const {
    const Sum rounded = weighted + divisor_ / 2;
    if constexpr (sizeof(Sum) == 4) {
      // The rounded-up Q32 reciprocal can overestimate by one for rounded < 2^24.
      const int32_t quotient = (static_cast<uint64_t>(rounded) * reciprocal_) >> 32;
      return static_cast<uint8_t>(quotient - (quotient * divisor_ > rounded));
    } else {
      return static_cast<uint8_t>(rounded / divisor_);
    }
  }

  int radius_;
  Sum reach_;
  Sum divisor_;
  uint32_t reciprocal_ = 0;
};

template <std::size_t Channels, typename Sum>
void BlurPlanes(const SurfaceView& input, const Surface& output, Point offset,
                const BlurKernel<Sum>& kernel, uint8_t* workspace) {
  constexpr int kBpp = Channels == 3 ? 2 : Channels;
  const bool swapped = input.format == PixelFormat::kRgb565Swapped;
  const std::size_t stride = static_cast<std::size_t>(output.width) * Channels;
  for (int y = 0; y < input.height; ++y) {
    const uint8_t* row = input.RowBytes(y);
    uint8_t* horizontal = workspace + y * stride;
    kernel.template BlurLine<Channels>(
        input.width, offset.x, output.width,
        [&](int x) -> std::array<uint8_t, Channels> {
          if constexpr (Channels == 1) {
            return {row[x]};
          } else if constexpr (Channels == 3) {
            const uint16_t raw = Load<uint16_t>(row + x * kBpp);
            const Color pixel = detail::DecodeRgb565(swapped ? SwapBytes(raw) : raw);
            return {pixel.r, pixel.g, pixel.b};
          } else {
            const uint32_t raw = Load<uint32_t>(row + x * kBpp);
            return {static_cast<uint8_t>(raw >> 16), static_cast<uint8_t>(raw >> 8),
                    static_cast<uint8_t>(raw), static_cast<uint8_t>(raw >> 24)};
          }
        },
        [&](int x, const auto& pixel) {
          std::memcpy(horizontal + x * Channels, pixel.data(), Channels);
        });
  }
  const std::size_t output_stride = output.EffectiveStrideBytes();
  for (int x = 0; x < output.width; ++x) {
    const uint8_t* column = workspace + x * Channels;
    uint8_t* destination = output.BytesData() + x * kBpp;
    kernel.template BlurLine<Channels>(
        input.height, offset.y, output.height,
        [&](int y) {
          std::array<uint8_t, Channels> pixel;
          std::memcpy(pixel.data(), column + y * stride, Channels);
          return pixel;
        },
        [&](int y, const auto& pixel) {
          uint8_t* address = destination + y * output_stride;
          if constexpr (Channels == 1) {
            *address = pixel[0];
          } else if constexpr (Channels == 3) {
            const uint16_t packed = Color::FromRgb(pixel[0], pixel[1], pixel[2]).ToRgb565();
            Store(address, swapped ? SwapBytes(packed) : packed);
          } else {
            Store(address, (uint32_t{pixel[3]} << 24) | (uint32_t{pixel[0]} << 16) |
                               (uint32_t{pixel[1]} << 8) | pixel[2]);
          }
        });
  }
}

template <typename Sum>
void Blur(const SurfaceView& input, const Surface& output, Point offset,
          const BlurKernel<Sum>& kernel, uint8_t* workspace) {
  switch (input.format) {
    case PixelFormat::kAlpha8:
      BlurPlanes<1>(input, output, offset, kernel, workspace);
      break;
    case PixelFormat::kRgb565:
    case PixelFormat::kRgb565Swapped:
      BlurPlanes<3>(input, output, offset, kernel, workspace);
      break;
    case PixelFormat::kArgb8888:
      BlurPlanes<4>(input, output, offset, kernel, workspace);
      break;
  }
}

void Blur(const SurfaceView& input, const Surface& output, Point offset, int radius,
          uint8_t* workspace) {
  if (radius <= 255) {
    Blur(input, output, offset, BlurKernel<int32_t>(radius), workspace);
  } else {
    Blur(input, output, offset, BlurKernel<int64_t>(radius), workspace);
  }
}

uint32_t NoiseHash(int x, int y, uint32_t seed) {
  uint32_t value = seed ^ (static_cast<uint32_t>(x) * 0x9e3779b9u) ^
                   (static_cast<uint32_t>(y) * 0x85ebca6bu);
  value = (value ^ (value >> 16)) * 0x85ebca6bu;
  value = (value ^ (value >> 13)) * 0xc2b2ae35u;
  return value ^ (value >> 16);
}

template <typename Transform>
void TransformPixels(const Surface& surface, const Transform& transform) {
  const int bpp = BytesPerPixel(surface.format);
  for (int y = 0; y < surface.height; ++y) {
    uint8_t* row = surface.RowBytes(y);
    for (int x = 0; x < surface.width; ++x) {
      uint8_t* pixel = row + x * bpp;
      WriteColor(pixel, surface.format, transform(ReadColor(pixel, surface.format), x, y));
    }
  }
}

}

ColorMatrix ColorMatrix::BrightnessContrast(float brightness, float contrast) {
  ColorMatrix matrix;
  for (int i = 0; i < 3; ++i) {
    matrix.m[i * 6] = contrast;
    matrix.m[i * 5 + 4] = 128.0f - 128.0f * contrast + brightness * 255.0f;
  }
  return matrix;
}

ColorMatrix ColorMatrix::Saturation(float saturation) {
  ColorMatrix matrix;
  constexpr float kLuma[] = {0.2126f, 0.7152f, 0.0722f};
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 3; ++col) {
      matrix.m[row * 5 + col] = (1.0f - saturation) * kLuma[col];
    }
    matrix.m[row * 6] += saturation;
  }
  return matrix;
}

std::size_t StackBlurScratchBytes(int16_t width, int16_t height, uint16_t radius,
                                  PixelFormat format) {
  if (width <= 0 || height <= 0 || radius == 0) {
    return 0;
  }
  return static_cast<std::size_t>(width) * height * BlurChannels(format);
}

RenderStatus FilterStackBlur(const Surface& surface, uint16_t radius, EffectsScratch scratch) {
  if (!surface.Valid()) {
    return RenderStatus::kInvalidConfig;
  }
  if (radius == 0) {
    return RenderStatus::kOk;
  }
  const std::size_t needed = StackBlurScratchBytes(surface.width, surface.height, radius,
                                                   surface.format);
  if (!scratch.Valid() || scratch.size_bytes < needed) {
    return RenderStatus::kScratchExhausted;
  }
  const ByteRange memory = ScratchRange(scratch, needed);
  if (memory.Empty() || memory.Overlaps(surface.ByteSpan())) {
    return RenderStatus::kInvalidConfig;
  }
  Blur(SurfaceView::FromSurface(surface), surface, {}, radius, static_cast<uint8_t*>(scratch.data));
  return RenderStatus::kOk;
}

std::size_t DropShadowScratchBytes(int16_t width, int16_t height, uint16_t blur_radius) {
  if (width <= 0 || height <= 0) {
    return 0;
  }
  std::size_t plane_bytes;
  std::size_t total;
  const auto blur_bytes = StackBlurScratchBytes(width, height, blur_radius, PixelFormat::kAlpha8);
  return CheckedMulSize(width, height, plane_bytes) &&
                 CheckedAddSize(plane_bytes, blur_bytes, total)
             ? total
             : 0;
}

RenderStatus FilterDropShadow(const SurfaceView& src, const Surface& dst,
                              const DropShadowParams& params, EffectsScratch scratch) {
  const ByteRange input = src.ByteSpan();
  const ByteRange output = dst.ByteSpan();
  const ByteRange workspace = ScratchRange(scratch, scratch.size_bytes);
  if (input.Empty() || output.Empty() ||
      (src.format != PixelFormat::kAlpha8 && src.format != PixelFormat::kArgb8888) ||
      dst.format != PixelFormat::kArgb8888 || src.width != dst.width || src.height != dst.height ||
      input.Overlaps(output) || workspace.Overlaps(input) || workspace.Overlaps(output) ||
      (scratch.size_bytes != 0 && workspace.Empty())) {
    return RenderStatus::kInvalidConfig;
  }
  const auto needed = DropShadowScratchBytes(src.width, src.height, params.blur_radius);
  if (needed == 0) {
    return RenderStatus::kInvalidConfig;
  }
  if (scratch.size_bytes < needed) {
    return RenderStatus::kScratchExhausted;
  }

  const bool alpha_only = src.format == PixelFormat::kAlpha8;
  const int bpp = BytesPerPixel(src.format);
  auto* memory = static_cast<uint8_t*>(scratch.data);
  const Surface shadow = Surface::FromAlpha8(memory, src.width, src.height, src.width);
  for (int y = 0; y < src.height; ++y) {
    const int sy = y - params.offset_y;
    const uint8_t* row = sy >= 0 && sy < src.height ? src.RowBytes(sy) : nullptr;
    uint8_t* plane = shadow.RowAlpha8(y);
    for (int x = 0; x < src.width; ++x) {
      const int sx = x - params.offset_x;
      plane[x] = row == nullptr || sx < 0 || sx >= src.width
                     ? 0
                     : ReadColor(row + sx * bpp, src.format).a;
    }
  }
  if (params.blur_radius != 0) {
    const std::size_t plane_bytes = static_cast<std::size_t>(src.width) * src.height;
    const auto status = FilterStackBlur(
        shadow, params.blur_radius, {memory + plane_bytes, needed - plane_bytes});
    if (status != RenderStatus::kOk) {
      return status;
    }
  }
  for (int y = 0; y < src.height; ++y) {
    auto* dst_row = dst.RowBytes(y);
    const auto* src_row = src.RowBytes(y);
    const auto* plane = shadow.RowAlpha8(y);
    for (int x = 0; x < src.width; ++x) {
      Color tint = params.shadow_color;
      tint.a = ScaleChannel(tint.a, plane[x]);
      uint32_t pixel = tint.ToPremulArgb8888();
      if (params.include_source) {
        Color foreground = ReadColor(src_row + x * bpp, src.format);
        if (alpha_only) {
          foreground.r = foreground.g = foreground.b = foreground.a;
        }
        const auto over = [inverse = 255 - foreground.a](int source, int underlying) {
          return static_cast<uint8_t>(source + ScaleChannel(underlying & 255, inverse));
        };
        pixel = (uint32_t{over(foreground.a, pixel >> 24)} << 24) |
                (uint32_t{over(foreground.r, pixel >> 16)} << 16) |
                (uint32_t{over(foreground.g, pixel >> 8)} << 8) | over(foreground.b, pixel);
      }
      Store(dst_row + x * 4, pixel);
    }
  }
  return RenderStatus::kOk;
}

RenderStatus FilterColorMatrix(const Surface& surface, const ColorMatrix& matrix) {
  if (!surface.Valid() || surface.format == PixelFormat::kAlpha8) {
    return RenderStatus::kInvalidConfig;
  }
  for (float coefficient : matrix.m) {
    if (!std::isfinite(coefficient)) {
      return RenderStatus::kInvalidConfig;
    }
  }
  const bool argb = surface.format == PixelFormat::kArgb8888;
  TransformPixels(surface, [&](Color pixel, int, int) {
    if (argb) {
      const auto straight = [a = pixel.a](int value) -> uint8_t {
        return a == 0 ? 0 : static_cast<uint8_t>(std::min(255, (value * 255 + a / 2) / a));
      };
      pixel = {straight(pixel.r), straight(pixel.g), straight(pixel.b), pixel.a};
    }
    const int channels[] = {pixel.r, pixel.g, pixel.b, pixel.a, 1};
    const auto apply = [&](int row) {
      float result = matrix.m[row * 5 + 4];
      for (int col = 0; col < 4; ++col) {
        result += matrix.m[row * 5 + col] * channels[col];
      }
      if (!std::isfinite(result)) {
        double precise = matrix.m[row * 5 + 4];
        for (int col = 0; col < 4; ++col) {
          precise += static_cast<double>(matrix.m[row * 5 + col]) * channels[col];
        }
        result = static_cast<float>(std::clamp(precise, 0.0, 255.0));
      }
      return static_cast<uint8_t>(std::clamp(result, 0.0f, 255.0f) + 0.5f);
    };
    const uint8_t a = apply(3);
    const uint8_t r = apply(0);
    const uint8_t g = apply(1);
    const uint8_t b = apply(2);
    return argb ? Color{ScaleChannel(r, a), ScaleChannel(g, a), ScaleChannel(b, a), a}
                : Color{r, g, b, a};
  });
  return RenderStatus::kOk;
}

RenderStatus FilterNoiseOverlay(const Surface& surface, Point screen_origin, uint8_t amplitude,
                                uint32_t seed) {
  if (!surface.Valid() || surface.format == PixelFormat::kAlpha8) {
    return RenderStatus::kInvalidConfig;
  }
  if (amplitude == 0) {
    return RenderStatus::kOk;
  }
  const int range = 2 * amplitude + 1;
  TransformPixels(surface, [&](Color pixel, int x, int y) {
    const uint32_t noise = NoiseHash(screen_origin.x + x, screen_origin.y + y, seed);
    const int delta = (static_cast<int>(noise % range) - amplitude) * pixel.a / 255;
    const auto add = [&](int channel) {
      return static_cast<uint8_t>(std::clamp(channel + delta, 0, static_cast<int>(pixel.a)));
    };
    return Color{add(pixel.r), add(pixel.g), add(pixel.b), pixel.a};
  });
  return RenderStatus::kOk;
}

RenderStatus EffectsPassStackBlur(const PixelPassContext& ctx) {
  const auto* params = static_cast<const StackBlurPassParams*>(ctx.user_data);
  const int bpp = BytesPerPixel(ctx.input.format);
  if (params == nullptr || bpp == 0 || ctx.input.format != ctx.output.format ||
      !ctx.input_rect.Contains(ctx.output_rect) ||
      (ctx.input.format == PixelFormat::kAlpha8 && params->noise_amplitude != 0)) {
    return RenderStatus::kInvalidConfig;
  }
  const std::size_t needed = StackBlurScratchBytes(ctx.input_rect.width, ctx.input_rect.height,
                                                   params->radius, ctx.input.format);
  if (needed != 0 && (!ctx.scratch.Valid() || ctx.scratch.size_bytes < needed)) {
    return RenderStatus::kScratchExhausted;
  }
  if (ctx.validate_only) {
    return RenderStatus::kOk;
  }
  const ByteRange input = ctx.input.ByteSpan();
  const ByteRange output = ctx.output.ByteSpan();
  const ByteRange memory = ScratchRange(ctx.scratch, needed);
  if (input.Empty() || output.Empty() || input.Overlaps(output) ||
      ctx.input.width != ctx.input_rect.width || ctx.input.height != ctx.input_rect.height ||
      ctx.output.width != ctx.output_rect.width || ctx.output.height != ctx.output_rect.height ||
      (needed != 0 && (memory.Empty() || memory.Overlaps(input) || memory.Overlaps(output)))) {
    return RenderStatus::kInvalidConfig;
  }
  const Point offset{static_cast<int16_t>(ctx.output_rect.x - ctx.input_rect.x),
                     static_cast<int16_t>(ctx.output_rect.y - ctx.input_rect.y)};
  if (params->radius == 0) {
    for (int y = 0; y < ctx.output.height; ++y) {
      std::memcpy(ctx.output.RowBytes(y), ctx.input.RowBytes(y + offset.y) + offset.x * bpp,
                  static_cast<std::size_t>(ctx.output.width) * bpp);
    }
  } else {
    Blur(ctx.input, ctx.output, offset, params->radius, static_cast<uint8_t*>(ctx.scratch.data));
  }
  if (params->tint.a != 0) {
    const Color tint = params->tint;
    const int inverse = 255 - tint.a;
    TransformPixels(ctx.output, [&](Color pixel, int, int) {
      const auto over = [&](int source, int destination) {
        return static_cast<uint8_t>(ScaleChannel(source, tint.a) +
                                    ScaleChannel(destination, inverse));
      };
      return Color{over(tint.r, pixel.r), over(tint.g, pixel.g), over(tint.b, pixel.b),
                   static_cast<uint8_t>(tint.a + ScaleChannel(pixel.a, inverse))};
    });
  }
  if (params->noise_amplitude != 0) {
    return FilterNoiseOverlay(ctx.output, {ctx.output_rect.x, ctx.output_rect.y},
                              params->noise_amplitude, params->noise_seed);
  }
  return RenderStatus::kOk;
}

}

#endif
