// SPDX-License-Identifier: MIT
// Copied from MooncakeUI (https://github.com/Forairaaaaa/mooncake-ui) examples/platforms/
// m5stack_tab5_esp32p4/main/tab5_display.h at the commit in components/mooncake-ui/VENDORED.md.
// Copyright (c) 2026 Forairaaaaa, MIT licence (components/mooncake-ui/LICENSE).
// Modified by James Julier, 2026: namespace, log tag, and ReadTouches() for two-finger zoom.

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

#include <M5GFX.h>
#include <driver/ppa.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_private/esp_cache_private.h>
#include <esp_timer.h>
#include <lgfx/v1/platforms/esp32p4/Panel_DSI.hpp>

#include "mooncake_ui/render/display_backend.h"

namespace tab5 {
using namespace mcui;

inline constexpr char kTag[] = "tab5.display";

class Tab5Display final : public M5GFX {
 public:
  bool InitNoClear() { return init_impl(true, false); }
};

class DisplayDamage {
 public:
  void Clear() { count_ = 0; }

  void Add(render::Rect area) {
    if (area.Empty()) {
      return;
    }

    for (std::size_t i = 0; i < count_;) {
      if (!rects_[i].TouchesOrIntersects(area)) {
        ++i;
        continue;
      }
      area = area.Union(rects_[i]);
      rects_[i] = rects_[--count_];
      i = 0;
    }
    if (count_ == rects_.size()) {
      for (const auto& rect : rects_) {
        area = area.Union(rect);
      }
      count_ = 0;
    }
    rects_[count_++] = area;
  }

  std::span<const render::Rect> rects() const { return {rects_.data(), count_}; }

 private:
  std::array<render::Rect, 16> rects_{};
  std::size_t count_ = 0;
};

class Tab5DisplayBackend final : public render::IDisplayBackend {
 public:
  Tab5DisplayBackend() = default;
  Tab5DisplayBackend(const Tab5DisplayBackend&) = delete;
  Tab5DisplayBackend& operator=(const Tab5DisplayBackend&) = delete;

  ~Tab5DisplayBackend() override {
    if (DisablePpa()) {
      heap_caps_free(frame_buffer_);
    }
  }

  bool Init(uint8_t rotation = 0) {
    if (rotation > 3 || !display_.InitNoClear()) {
      ESP_LOGE(kTag, "M5GFX initialization failed (rotation=%u)", static_cast<unsigned>(rotation));
      return false;
    }
    const auto board = display_.getBoard();
    if (board != lgfx::board_t::board_M5Tab5 && board != lgfx::board_t::board_M5Tab5X) {
      ESP_LOGE(kTag, "Unsupported M5GFX board: %d", static_cast<int>(board));
      return false;
    }

    rotation_ = rotation;
    display_.setBrightness(0);
    display_.setRotation(rotation_);
    display_.setColorDepth(lgfx::color_depth_t::rgb565_nonswapped);
    display_.setAutoDisplay(false);

    auto* panel = static_cast<lgfx::Panel_DSI*>(display_.panel());
    const auto config = panel->config();
    native_width_ = config.panel_width;
    native_height_ = config.panel_height;
    width_ = display_.width();
    height_ = display_.height();
    scanout_buffer_ = static_cast<uint16_t*>(panel->config_detail().buffer);
    const bool transposed = rotation_ % 2 != 0;
    if (scanout_buffer_ == nullptr || width_ <= 0 || height_ <= 0 ||
        width_ != (transposed ? native_height_ : native_width_) ||
        height_ != (transposed ? native_width_ : native_height_)) {
      ESP_LOGE(kTag, "Invalid DPI scanout buffer or dimensions (%dx%d, logical %dx%d)",
               native_width_, native_height_, width_, height_);
      return false;
    }

    frame_bytes_ = static_cast<std::size_t>(width_) * height_ * sizeof(uint16_t);
    frame_buffer_ = static_cast<uint16_t*>(heap_caps_aligned_alloc(
        128, frame_bytes_, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (frame_buffer_ == nullptr) {
      ESP_LOGE(kTag, "PSRAM allocation failed for %zu-byte logical framebuffer", frame_bytes_);
      return false;
    }
    std::memset(frame_buffer_, 0, frame_bytes_);
    std::memset(scanout_buffer_, 0, frame_bytes_);
    if (!SyncScanoutRows(0, native_height_)) {
      return false;
    }

    if (rotation_ != 0) {
      InitPpa(*panel, config.offset_rotation);
    }
    display_.setBrightness(128);
    const char* scanout = rotation_ == 0    ? "native row copy"
                          : ppa_client_   ? "PPA SRM burst=32"
                                          : "CPU rotation";
    ESP_LOGI(kTag, "DPI initialized (%dx%d, logical PSRAM buffer=%zu bytes, %s)",
             width_, height_, frame_bytes_, scanout);
    return true;
  }

  render::DisplayCaps Caps() const override {
    return {width_, height_, 1, 1, render::PixelFormat::kRgb565, nullptr};
  }

  render::Surface FrameSurface() const {
    return render::Surface::FromBytes(frame_buffer_, width_, height_, width_ * sizeof(uint16_t),
                                      render::PixelFormat::kRgb565);
  }

  bool has_touch() const { return display_.touch() != nullptr; }

  bool ReadTouch(render::Point& point) {
    lgfx::touch_point_t sample{};
    if (display_.getTouch(&sample) == 0) {
      return false;
    }
    point = {static_cast<int16_t>(std::clamp<int>(sample.x, 0, width_ - 1)),
             static_cast<int16_t>(std::clamp<int>(sample.y, 0, height_ - 1))};
    return true;
  }

  // Up to `max` touch points (the Tab5's touch controller reports several fingers).
  int ReadTouches(render::Point* points, int max) {
    lgfx::touch_point_t samples[4]{};
    const int n = display_.getTouch(samples, static_cast<uint_fast8_t>(std::min(max, 4)));
    for (int i = 0; i < n; i++) {
      points[i] = {static_cast<int16_t>(std::clamp<int>(samples[i].x, 0, width_ - 1)),
                   static_cast<int16_t>(std::clamp<int>(samples[i].y, 0, height_ - 1))};
    }
    return n;
  }

  bool present_ok() const { return present_ok_; }
  int64_t present_us() const { return present_us_; }

  void BeginFrame(const render::Rect&) override {
    damage_.Clear();
    present_us_ = 0;
  }

  void Present(const render::Rect& area, const render::Surface&) override {
    damage_.Add(area.Intersect(Bounds()));
  }

  void EndFrame() override {
    const int64_t start_us = esp_timer_get_time();
    for (const auto& area : damage_.rects()) {
      if (!Submit(area)) {
        present_ok_ = false;
        break;
      }
    }
    present_us_ = esp_timer_get_time() - start_us;
  }

 private:
  static constexpr uint8_t kPpaAlignment = 16;

  render::Rect Bounds() const { return {0, 0, width_, height_}; }

  void InitPpa(const lgfx::Panel_DSI& panel, uint8_t offset_rotation) {
    std::size_t alignment = 0;
    if (panel.getBusDSI() == nullptr || offset_rotation != 0 ||
        native_width_ % kPpaAlignment != 0 || native_height_ % kPpaAlignment != 0 ||
        esp_cache_get_alignment(MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA, &alignment) != ESP_OK ||
        alignment == 0 || reinterpret_cast<std::uintptr_t>(scanout_buffer_) % alignment != 0 ||
        frame_bytes_ % alignment != 0) {
      ESP_LOGW(kTag, "DPI scanout does not meet PPA requirements; using CPU rotation");
      return;
    }

    ppa_client_config_t config{};
    config.oper_type = PPA_OPERATION_SRM;
    config.max_pending_trans_num = 1;
    config.data_burst_length = PPA_DATA_BURST_LENGTH_32;
    const auto result = ppa_register_client(&config, &ppa_client_);
    if (result != ESP_OK) {
      ESP_LOGW(kTag, "PPA registration failed: %s; using CPU rotation", esp_err_to_name(result));
    }
  }

  bool DisablePpa() {
    if (ppa_client_ == nullptr) {
      return true;
    }
    const auto result = ppa_unregister_client(ppa_client_);
    if (result != ESP_OK) {
      ESP_LOGE(kTag, "PPA unregister failed: %s", esp_err_to_name(result));
      return false;
    }
    ppa_client_ = nullptr;
    return true;
  }

  bool SyncScanoutRows(int top, int bottom) const {
    const auto row_bytes = static_cast<std::size_t>(native_width_) * sizeof(uint16_t);
    auto* scanout = reinterpret_cast<uint8_t*>(scanout_buffer_);
    constexpr auto kSyncFlags = ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED;
    const auto result = esp_cache_msync(scanout + top * row_bytes, (bottom - top) * row_bytes,
                                       kSyncFlags);
    if (result != ESP_OK) {
      ESP_LOGE(kTag, "DPI cache synchronization failed: %s", esp_err_to_name(result));
    }
    return result == ESP_OK;
  }

  render::Rect ToPhysical(const render::Rect& area) const {
    switch (rotation_) {
      case 1:
        return {static_cast<int16_t>(native_width_ - area.Bottom()), area.x,
                area.height, area.width};
      case 2:
        return {static_cast<int16_t>(native_width_ - area.Right()),
                static_cast<int16_t>(native_height_ - area.Bottom()), area.width, area.height};
      case 3:
        return {area.y, static_cast<int16_t>(native_height_ - area.Right()),
                area.height, area.width};
      default:
        return area;
    }
  }

  bool Submit(const render::Rect& area) {
    if (rotation_ == 0) {
      const auto row_bytes = area.width * sizeof(uint16_t);
      for (int y = area.y; y < area.Bottom(); ++y) {
        const int offset = y * width_ + area.x;
        std::memcpy(scanout_buffer_ + offset, frame_buffer_ + offset, row_bytes);
      }
      return SyncScanoutRows(area.y, area.Bottom());
    }

    if (ppa_client_ != nullptr) {
      const auto aligned = area.AlignTo(kPpaAlignment, kPpaAlignment, Bounds());
      const auto result = SubmitPpa(aligned);
      if (result == ESP_OK) {
        return true;
      }
      ESP_LOGW(kTag, "PPA submit failed: %s; using CPU rotation", esp_err_to_name(result));
      if (!DisablePpa()) {
        return false;
      }
    }
    return SubmitCpu(area);
  }

  esp_err_t SubmitPpa(const render::Rect& area) const {
    constexpr ppa_srm_rotation_angle_t kAngles[] = {
        PPA_SRM_ROTATION_ANGLE_0, PPA_SRM_ROTATION_ANGLE_270,
        PPA_SRM_ROTATION_ANGLE_180, PPA_SRM_ROTATION_ANGLE_90};
    const auto target = ToPhysical(area);
    ppa_srm_oper_config_t config{};
    config.in.buffer = frame_buffer_;
    config.in.pic_w = width_;
    config.in.pic_h = height_;
    config.in.block_w = area.width;
    config.in.block_h = area.height;
    config.in.block_offset_x = area.x;
    config.in.block_offset_y = area.y;
    config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.out.buffer = scanout_buffer_;
    config.out.buffer_size = frame_bytes_;
    config.out.pic_w = native_width_;
    config.out.pic_h = native_height_;
    config.out.block_offset_x = target.x;
    config.out.block_offset_y = target.y;
    config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.rotation_angle = kAngles[rotation_];
    config.scale_x = 1.0f;
    config.scale_y = 1.0f;
    config.alpha_update_mode = PPA_ALPHA_NO_CHANGE;
    config.mode = PPA_TRANS_MODE_BLOCKING;
    return ppa_do_scale_rotate_mirror(ppa_client_, &config);
  }

  bool SubmitCpu(const render::Rect& area) const {
    const auto target = ToPhysical(area);
    const auto origin = ToPhysical({area.x, area.y, 1, 1});
    const int step_x[] = {1, native_width_, -1, -native_width_};
    const int step_y[] = {native_width_, -1, -native_width_, 1};
    const int start_offset = origin.y * native_width_ + origin.x;
    for (int y = 0; y < area.height; ++y) {
      const auto* src = frame_buffer_ + (area.y + y) * width_ + area.x;
      const int row_offset = start_offset + y * step_y[rotation_];
      for (int x = 0; x < area.width; ++x) {
        scanout_buffer_[row_offset + x * step_x[rotation_]] = src[x];
      }
    }
    return SyncScanoutRows(target.y, target.Bottom());
  }

  Tab5Display display_;
  DisplayDamage damage_;
  ppa_client_handle_t ppa_client_ = nullptr;
  uint16_t* frame_buffer_ = nullptr;
  uint16_t* scanout_buffer_ = nullptr;
  std::size_t frame_bytes_ = 0;
  int64_t present_us_ = 0;
  int16_t width_ = 0;
  int16_t height_ = 0;
  int16_t native_width_ = 0;
  int16_t native_height_ = 0;
  uint8_t rotation_ = 0;
  bool present_ok_ = true;
};

}
