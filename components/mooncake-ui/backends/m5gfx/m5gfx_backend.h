#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "mooncake_ui/render/display_backend.h"

namespace mcui::backend {

struct M5GfxBackendConfig {
  uint8_t align_x = 1;
  uint8_t align_y = 1;
  bool use_dma = true;
  bool byte_swap_565 = true;
  const render::IMaskSpanProvider* mask = nullptr;
  uint16_t* dma_staging_pixels = nullptr;
  std::size_t dma_staging_capacity_px = 0;
  uint16_t* dma_staging_pixels_alt = nullptr;
};

template <typename Device>
concept LgfxDisplayLike =
    requires(Device& d, int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
      { d.width() } -> std::convertible_to<int32_t>;
      { d.height() } -> std::convertible_to<int32_t>;
      d.startWrite();
      d.endWrite();
      d.pushImage(x, y, w, h, data);
    };

template <typename Device>
concept LgfxDmaCapable =
    requires(Device& d, int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
      d.pushImageDMA(x, y, w, h, data);
      d.waitDMA();
    };

template <typename Device>
concept LgfxSwapBytesCapable = requires(Device& d, bool swap) {
  d.setSwapBytes(swap);
};

template <LgfxDisplayLike Device>
class M5GfxBackend : public render::IDisplayBackend {
 public:
  M5GfxBackend(Device& device, M5GfxBackendConfig config = {}) : device_(device), config_(config) {}

  render::DisplayCaps Caps() const override {
    return {
        static_cast<int16_t>(device_.width()),
        static_cast<int16_t>(device_.height()),
        config_.align_x,
        config_.align_y,
        config_.byte_swap_565 ? render::PixelFormat::kRgb565Swapped : render::PixelFormat::kRgb565,
        config_.mask};
  }

  void BeginFrame(const render::Rect&) override {
    if constexpr (LgfxSwapBytesCapable<Device>) {
      device_.setSwapBytes(!config_.byte_swap_565);
    }
    device_.startWrite();
    dma_in_flight_ = false;
    dma_pixels_ = nullptr;
    staging_slot_ = false;
  }

  void WaitSurfaceReady(const render::Surface& surface) override {
    if (dma_in_flight_ && surface.pixels != nullptr && surface.pixels == dma_pixels_) {
      WaitForDma();
    }
  }

  void Present(const render::Rect& area, const render::Surface& src) override {
    if (!src.Valid() || area.Empty()) {
      return;
    }
    const int32_t width = std::min(area.width, src.width);
    const int32_t height = std::min(area.height, src.height);
    if (src.stride_px == width) {
      WaitForDma();
      if constexpr (LgfxDmaCapable<Device>) {
        if (config_.use_dma) {
          PushDma(area.x, area.y, width, height, src.pixels);
          return;
        }
      }
      device_.pushImage(area.x, area.y, width, height, src.pixels);
      return;
    }
    if constexpr (LgfxDmaCapable<Device>) {
      if (config_.use_dma && config_.dma_staging_pixels != nullptr &&
          config_.dma_staging_capacity_px >= static_cast<std::size_t>(width)) {
        PresentStaged(area, src, width, height);
        return;
      }
    }
    WaitForDma();
    for (int16_t row = 0; row < height; ++row) {
      device_.pushImage(area.x, area.y + row, width, 1, src.RowPtr(row));
    }
  }

  void EndFrame() override {
    WaitForDma();
    device_.endWrite();
  }

 private:
  void PresentStaged(const render::Rect& area, const render::Surface& src, int32_t width,
                     int32_t height) {
    const auto row_pixels = static_cast<std::size_t>(width);
    const int32_t max_rows = static_cast<int32_t>(std::min<std::size_t>(
        static_cast<std::size_t>(height),
        config_.dma_staging_capacity_px / static_cast<std::size_t>(width)));
    const bool double_buffered = config_.dma_staging_pixels_alt != nullptr &&
                                 config_.dma_staging_pixels_alt != config_.dma_staging_pixels;
    for (int32_t row = 0; row < height;) {
      const int32_t chunk_rows = std::min<int32_t>(max_rows, height - row);
      uint16_t* staging = staging_slot_ ? config_.dma_staging_pixels_alt
                                       : config_.dma_staging_pixels;
      if (dma_in_flight_ && dma_pixels_ == staging) {
        WaitForDma();
      }
      for (int32_t r = 0; r < chunk_rows; ++r) {
        std::memcpy(staging + r * row_pixels, src.RowPtr(row + r), row_pixels * sizeof(*staging));
      }
      WaitForDma();
      PushDma(area.x, area.y + row, width, chunk_rows, staging);
      staging_slot_ = double_buffered && !staging_slot_;
      row += chunk_rows;
    }
  }

  void PushDma(int32_t x, int32_t y, int32_t width, int32_t height, const uint16_t* pixels) {
    device_.pushImageDMA(x, y, width, height, pixels);
    dma_in_flight_ = true;
    dma_pixels_ = pixels;
  }

  void WaitForDma() {
    if constexpr (LgfxDmaCapable<Device>) {
      if (dma_in_flight_) {
        device_.waitDMA();
        dma_in_flight_ = false;
        dma_pixels_ = nullptr;
      }
    }
  }

  Device& device_;
  M5GfxBackendConfig config_;
  bool dma_in_flight_ = false;
  const uint16_t* dma_pixels_ = nullptr;
  bool staging_slot_ = false;
};

}
