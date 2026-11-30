#pragma once

#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

class IDisplayBackend {
 public:
  virtual ~IDisplayBackend() = default;
  virtual DisplayCaps Caps() const = 0;
  virtual void BeginFrame(const Rect&) {}
  virtual void WaitSurfaceReady(const Surface&) {}
  virtual void Present(const Rect& area, const Surface& src) = 0;
  virtual void EndFrame() {}
};

}
