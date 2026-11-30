#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/display_backend.h"
#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::backend {

class HeadlessBackend : public render::IDisplayBackend {
 public:
  explicit HeadlessBackend(render::DisplayCaps caps);

  render::DisplayCaps Caps() const override;
  void BeginFrame(const render::Rect& union_dirty) override;
  void Present(const render::Rect& area, const render::Surface& src) override;
  void EndFrame() override;

  const uint16_t* Framebuffer() const;
  std::size_t FramebufferPixelCount() const;
  uint32_t BeginFrameCount() const;
  uint32_t PresentCallCount() const;
  uint32_t EndFrameCount() const;
  std::size_t LastFrameDirtyRectCount() const;
  const render::Rect* LastFrameDirtyRects() const;

  bool SavePng(const char* path) const;
  bool SaveDirtyOverlayPng(const char* path) const;
  std::string ExportStatsJson(const render::FrameStats& stats,
                              uint32_t ignored_transform_cmds = 0) const;

 private:
  render::DisplayCaps caps_;
  std::vector<uint16_t> framebuffer_;
  std::vector<render::Rect> dirty_rects_;
  uint32_t begin_frame_count_ = 0;
  uint32_t present_call_count_ = 0;
  uint32_t end_frame_count_ = 0;
};

}
