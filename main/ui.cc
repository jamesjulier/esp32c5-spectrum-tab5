// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
//
// Screen layout (1280 x 720, landscape):
//   header     band and range (or the marker reading), Full band when zoomed, the board
//   overview   every band from its most recent sweep; tap one to open it
//   plot       trace with channel overlay, over the waterfall (2 or 10 minutes) or density
//   strip      Wi-Fi channel labels and busy marks; tap one to zoom to that channel
//   panel      the channel scorecard: quietest channel, busy % of every channel
//   controls   lower pane, overlay, 5 GHz channel width, Peak, Pause, Clear
// Data colours follow the siblings: trace red at the floor to green at +36 dB, busy green /
// amber / orange / red. Everything else is the kit's dark theme with one accent.
#include "ui.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "fonts/font_body.h"
#include "fonts/font_caption.h"
#include "fonts/font_small.h"
#include "fonts/font_title.h"
#include "mooncake_ui/core/gesture.h"
#include "mooncake_ui/core/hit_test.h"
#include "mooncake_ui/core/state_store.h"
#include "mooncake_ui/kit/builder.h"
#include "mooncake_ui/kit/state_store.h"
#include "mooncake_ui/kit/style.h"
#include "mooncake_ui/render/frame_arena.h"
#include "launcher.h"
#include "spectrum.h"

namespace ui {
namespace {

using mcui::core::Binding;
using mcui::core::GestureEvent;
using mcui::core::HashId;
using mcui::core::InputEvent;
using mcui::core::InputEventType;
using mcui::kit::PageBuilder;
using mcui::kit::TextRole;
using mcui::render::Canvas;
using mcui::render::Color;
using mcui::render::Point;
using mcui::render::Rect;
using mcui::render::SurfaceView;

const char* TAG = "ui";

constexpr int16_t I16(int v) { return static_cast<int16_t>(v); }
constexpr Rect R(int x, int y, int w, int h) { return {I16(x), I16(y), I16(w), I16(h)}; }

// ── Layout ──────────────────────────────────────────────────────────────────────────────────
constexpr int kOvX = 24, kOvY = 66, kOvW = kW - 48, kOvH = 48, kOvGap = 12;
constexpr int kPlotX = 64, kPlotW = 936;
constexpr int kTraceY = 126, kTraceH = 200;
constexpr int kPaneY = kTraceY + kTraceH + 4, kPaneH = 240;  // 330..570
constexpr int kPlotBottom = kPaneY + kPaneH;
constexpr int kStripY = kPlotBottom + 4, kStripH = 44;        // labels: a finger-sized target
constexpr int kPanelX = kPlotX + kPlotW + 16, kPanelW = kW - 24 - kPanelX;
constexpr int kPanelY = kTraceY, kPanelH = kStripY + kStripH - kTraceY;
constexpr int kCtrlY = 640, kCtrlH = 60;
constexpr int kMaxPxPerBin = 3;  // zoom stops at 3 pixels per FFT bin (78 kHz): no made-up detail
constexpr int kMinSpanBins = kPlotW / kMaxPxPerBin;

// ── Colours ─────────────────────────────────────────────────────────────────────────────────
constexpr Color kAccent = Color::FromHex(0x60A8F8);
constexpr Color kPlotBg = Color::FromHex(0x000000);
constexpr Color kGrid = Color::FromHex(0x303030);
constexpr Color kTextHi = Color::FromHex(0xE8E8E8);
constexpr Color kTextLo = Color::FromHex(0x989898);
constexpr Color kGreen = Color::FromHex(0x22C55E);
constexpr Color kAmber = Color::FromHex(0xFBBF24);
constexpr Color kOrange = Color::FromHex(0xF97316);
constexpr Color kRed = Color::FromHex(0xEF4444);
constexpr Color kNoData = Color::FromHex(0x383838);

inline uint16_t Rgb565(int r, int g, int b) {
  return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

Color BusyColor(int pct) {
  if (pct < 0) return kNoData;
  if (pct < 15) return kGreen;
  if (pct < 35) return kAmber;
  if (pct < 60) return kOrange;
  return kRed;
}

// ── State ───────────────────────────────────────────────────────────────────────────────────
struct Surfaces {
  uint16_t* trace = nullptr;  // kPlotW x kTraceH
  uint16_t* pane = nullptr;   // kPlotW x kPaneH (waterfall or density)
  uint16_t* ov = nullptr;     // kOvW x kOvH
  uint32_t trace_v = 1, pane_v = 1, ov_v = 1;
} g_s;

std::array<uint16_t, kTraceH> g_fill_lut, g_edge_lut;
std::array<uint16_t, 256> g_heat_lut;
std::array<uint16_t, 1024> g_dens_lut;

enum class Pane { kWf2 = 0, kWf10 = 1, kDensity = 2 };
Pane g_pane = Pane::kWf2;
int g_pane_sel = 0;
bool g_overlay = true;
int g_width_sel = 0;           // 5 GHz overlay width: 20 / 40 / 80 / 160
int g_sel_ch = 0;              // the channel picked from the strip or panel (0 = none)
float g_v0 = 0, g_v1 = 1024;   // visible range, in bins of the current band
int g_view_band = -1;
float g_marker = -1;           // marker frequency as a bin of the current band, or -1
bool g_redraw = true;
uint32_t g_seen_data = 0, g_seen_wf = 0, g_seen_link = 0, g_seen_ov = 0;
uint32_t g_drawn_data = ~0u, g_drawn_wf = ~0u, g_drawn_ov = ~0u, g_view_key = 0, g_drawn_trace_key = ~0u,
         g_drawn_pane_key = ~0u;
uint64_t g_last_density_ms = 0, g_last_ov_ms = 0;
char g_toast[96] = "";
uint64_t g_toast_until = 0;
spec::Link g_last_link = spec::Link::kSearching;

// Touch on the plot and the strips (handled here, not by the kit)
enum class Drag { kNone, kMarker, kPan, kStrip, kOverview, kPanel, kKit };
Drag g_drag = Drag::kNone;
bool g_moved = false, g_down_near_marker = false;
Point g_down{};
float g_pan_v0 = 0;
uint64_t g_last_tap_ms = 0;
Point g_last_tap{};
bool g_pinching = false;
float g_pinch_dx0 = 1, g_pinch_span0 = 1, g_pinch_bin = 0;

// Kit plumbing, as in MooncakeUI's own examples
mcui::core::GestureRecognizer g_gesture({kW, kH});
std::array<mcui::core::HitEntry, 48> g_hit_buf{}, g_next_hit_buf{};
mcui::core::HitRegistry g_hits{g_hit_buf.data(), g_hit_buf.size()};
mcui::core::HitRegistry g_next_hits{g_next_hit_buf.data(), g_next_hit_buf.size()};
std::array<mcui::core::WidgetStateSlot, 48> g_state_buf{};
mcui::core::UiStateStore g_state{g_state_buf.data(), g_state_buf.size()};
mcui::kit::KitStateStore g_kit_state;
uint32_t g_frame = 0;
EXT_RAM_BSS_ATTR std::array<std::byte, 12288> g_arena_mem[2];
mcui::render::FrameArena g_arenas[2]{{g_arena_mem[0].data(), g_arena_mem[0].size()},
                                     {g_arena_mem[1].data(), g_arena_mem[1].size()}};
int g_arena_i = 0;
mcui::kit::Theme g_theme;

constexpr const char* kPaneOptions[] = {"Last 2 min", "Last 10 min", "Density"};
constexpr const char* kWidthOptions[] = {"20", "40", "80", "160"};
constexpr int kWidths[] = {20, 40, 80, 160};

// A snapshot of the model, taken under the lock once per update.
struct Snap {
  int band_idx;
  spec::Band band;
  spec::Link link;
  bool has_data, peak_on, paused;
  char board[64];
  char status[128];
  int8_t busy[spec::kMaxCh];
  uint32_t data_v, wf_v, link_v, ov_v;
  uint8_t at_marker;
};
Snap g_snap;

int NBins() { return spec::BandBins(g_snap.band); }
float Span() { return g_v1 - g_v0; }
bool Zoomed() { return Span() < NBins() - 0.5f; }
bool Is5G() { return g_snap.band.ch_base_mhz > 3000; }

float XToBin(float x) { return g_v0 + (x - kPlotX) * Span() / kPlotW; }
float BinToX(float bin) { return kPlotX + (bin - g_v0) * kPlotW / Span(); }
float MhzToX(float mhz) { return BinToX(spec::MhzToBin(g_snap.band, mhz)); }

// The bins under screen column x (0..kPlotW-1): at least one.
inline void ColBins(int x, int* a, int* b) {
  const float s = Span() / kPlotW;
  *a = std::clamp(static_cast<int>(floorf(g_v0 + x * s)), 0, NBins() - 1);
  *b = std::clamp(static_cast<int>(floorf(g_v0 + (x + 1) * s)), *a + 1, NBins());
}

void ClampView() {
  const float n = static_cast<float>(NBins());
  const float span = std::clamp(Span(), std::min<float>(kMinSpanBins, n), n);
  g_v0 = std::clamp(g_v0, 0.0f, n - span);
  g_v1 = g_v0 + span;
}

void SetView(float v0, float v1) {
  g_v0 = v0;
  g_v1 = v1;
  ClampView();
  g_view_key++;
  g_redraw = true;
}

void FullBand() {
  g_sel_ch = 0;
  SetView(0, static_cast<float>(NBins()));
}

void Toast(const char* msg, int ms) {
  snprintf(g_toast, sizeof g_toast, "%s", msg);
  g_toast_until = spec::NowMs() + ms;
  g_redraw = true;
}

void TakeSnap() {
  spec::Lock();
  auto& m = spec::M();
  g_snap.band_idx = m.band % spec::kBandCount;
  g_snap.band = spec::CurrentBand();
  g_snap.link = m.link;
  g_snap.has_data = m.has_data;
  g_snap.peak_on = m.peak_on;
  g_snap.paused = m.paused;
  memcpy(g_snap.board, m.board, sizeof g_snap.board);
  memcpy(g_snap.status, m.status, sizeof g_snap.status);
  memcpy(g_snap.busy, m.ch_busy, sizeof g_snap.busy);
  g_snap.data_v = m.data_version;
  g_snap.wf_v = m.wf_version;
  g_snap.link_v = m.link_version;
  uint32_t ov = 0;
  for (const auto& o : m.ov) ov += o.version;
  g_snap.ov_v = ov;
  const int mb = static_cast<int>(g_marker);
  g_snap.at_marker = (g_marker >= 0 && mb < spec::BandBins(g_snap.band)) ? m.shown[mb] : 0;
  spec::Unlock();
  if (g_view_band != g_snap.band_idx) {
    g_view_band = g_snap.band_idx;
    g_marker = -1;
    FullBand();
  }
}

// ── Plot surfaces ───────────────────────────────────────────────────────────────────────────
int CodeToY(float code, int h) {
  const float db_above = (code - spec::kFloorCode) / 2.0f + spec::kPadDb;
  int py = static_cast<int>(db_above * h / (spec::kRangeDb + spec::kPadDb));
  py = std::clamp(py, 0, h - 1);
  return h - 1 - py;
}

void BuildLuts() {
  for (int ty = 0; ty < kTraceH; ty++) {
    const float db = static_cast<float>(kTraceH - 1 - ty) * (spec::kRangeDb + spec::kPadDb) / kTraceH - spec::kPadDb;
    const float t = db <= 0.0f ? 0.0f : db >= spec::kGreenDb ? 1.0f : db / spec::kGreenDb;
    const float hue = t * 120.0f;
    int r, g;
    if (hue < 60.0f) { r = 255; g = static_cast<int>(hue / 60.0f * 255.0f); }
    else { r = static_cast<int>((120.0f - hue) / 60.0f * 255.0f); g = 255; }
    g_fill_lut[ty] = Rgb565(r, g, 0);
    const int er = hue < 60.0f ? 255 : r;
    g_edge_lut[ty] = Rgb565(er + (255 - er) / 2, 255, 130);
  }
  for (int v = 0; v < 256; v++) {
    int r, g, b;
    if (v < 16) { r = g = b = 0; }
    else if (v < 96) { r = 0; g = (v - 16) * 2; b = 80 + (v - 16); }
    else if (v < 176) { r = (v - 96) * 3; g = 200; b = 160 - (v - 96) * 2; }
    else { r = 255; g = 200 - (v - 176) * 2; b = 0; }
    g_heat_lut[v] = Rgb565(r, g, b);
  }
  for (int i = 0; i < 1024; i++) {
    const float pr = i / 1023.0f;
    int r = 0, g = 0, b = 0;
    if (i > 0) {
      const float t = std::min(log10f(1.0f + pr * 99.0f) / 2.0f, 1.0f);
      if (t < 0.25f) { const float f = t / 0.25f; g = 140 * f; b = 90 + 165 * f; }
      else if (t < 0.5f) { const float f = (t - 0.25f) / 0.25f; g = 140 + 80 * f; b = 255 - 165 * f; }
      else if (t < 0.75f) { const float f = (t - 0.5f) / 0.25f; r = 255 * f; g = 220 + 10 * f; b = 90 * (1.0f - f); }
      else { const float f = (t - 0.75f) / 0.25f; r = 255; g = 230 - 190 * f; b = 0; }
    }
    g_dens_lut[i] = Rgb565(r, g, b);
  }
}

uint8_t Heat(uint8_t code) {
  const float db = (static_cast<float>(code) - spec::kFloorCode) / 2.0f;
  if (db <= 0.0f) return 0;
  return static_cast<uint8_t>(std::min(255.0f, db * 255.0f / spec::kGreenDb));
}

// Trace: per screen column the strongest bin under it (the averaged trace and the peak hold).
void DrawTrace() {
  EXT_RAM_BSS_ATTR static int col_y[kPlotW], peak_y[kPlotW];
  static bool grid_row[kTraceH];
  spec::Lock();
  const auto& m = spec::M();
  const bool has = m.has_data, peak_on = m.peak_on;
  for (int x = 0; x < kPlotW; x++) {
    int a, b;
    ColBins(x, &a, &b);
    uint8_t sv = 0, pv = 0;
    for (int i = a; i < b; i++) {
      sv = std::max(sv, m.shown[i]);
      pv = std::max(pv, m.peak[i]);
    }
    col_y[x] = CodeToY(sv, kTraceH);
    peak_y[x] = CodeToY(pv, kTraceH);
  }
  spec::Unlock();
  for (bool& g : grid_row) g = false;
  for (int db = 0; db <= spec::kRangeDb; db += 12) grid_row[CodeToY(spec::kFloorCode + db * 2, kTraceH)] = true;
  const uint16_t grid = kGrid.ToRgb565(), bg = kPlotBg.ToRgb565(), pk = Rgb565(176, 176, 184);
  for (int ty = 0; ty < kTraceH; ty++) {
    uint16_t* row = g_s.trace + ty * kPlotW;
    const uint16_t fill = g_fill_lut[ty], edge = g_edge_lut[ty];
    const bool grid_here = grid_row[ty];
    for (int x = 0; x < kPlotW; x++) {
      uint16_t c = (grid_here && (x & 7) < 3) ? grid : bg;
      if (has) {
        const int cy = col_y[x];
        if (ty > cy) c = fill;
        if (ty == cy || (x && ty < cy && ty >= col_y[x - 1])) c = edge;
        if (peak_on && ty < cy) {
          const int a = peak_y[x], b = x ? peak_y[x - 1] : a;
          if (ty >= std::min(a, b) && ty <= std::max(a, b)) c = pk;
        }
      }
      row[x] = c;
    }
  }
  g_s.trace_v++;
}

// Waterfall: each pixel row is `rows_per_px` history rows (500 ms each), strongest kept.
void DrawWaterfall(int rows_per_px) {
  EXT_RAM_BSS_ATTR static int ca[kPlotW], cb[kPlotW];
  static uint8_t acc[kPlotW];
  for (int x = 0; x < kPlotW; x++) ColBins(x, &ca[x], &cb[x]);
  spec::Lock();
  const auto& m = spec::M();
  for (int r = 0; r < kPaneH; r++) {
    uint16_t* dst = g_s.pane + r * kPlotW;
    const int first = r * rows_per_px;
    if (first >= m.wf_rows) {
      std::fill(dst, dst + kPlotW, kPlotBg.ToRgb565());
      continue;
    }
    memset(acc, 0, sizeof acc);
    for (int k = 0; k < rows_per_px && first + k < m.wf_rows; k++) {
      const uint8_t* src = m.wf + static_cast<size_t>((m.wf_head + first + k) % spec::kWfRows) * spec::kMaxBins;
      for (int x = 0; x < kPlotW; x++) {
        uint8_t v = acc[x];
        for (int i = ca[x]; i < cb[x]; i++) v = std::max(v, src[i]);
        acc[x] = v;
      }
    }
    for (int x = 0; x < kPlotW; x++) dst[x] = g_heat_lut[acc[x]];
  }
  spec::Unlock();
  g_s.pane_v++;
}

// Density: how often each level turned up, per screen column (the mean over its bins).
void DrawDensity() {
  EXT_RAM_BSS_ATTR static int ca[kPlotW], cb[kPlotW];
  static uint16_t lut_idx[kPlotW];
  for (int x = 0; x < kPlotW; x++) ColBins(x, &ca[x], &cb[x]);
  spec::Lock();
  const auto& m = spec::M();
  const uint32_t sweeps = m.sweeps;
  int r = 0;
  for (int lev = spec::kLev - 1; lev >= 0; lev--) {
    const int r_end = (spec::kLev - lev) * kPaneH / spec::kLev;
    for (int x = 0; x < kPlotW; x++) {
      uint64_t n = 0;
      for (int i = ca[x]; i < cb[x]; i++) n += m.dens[i * spec::kLev + lev];
      const uint64_t denom = static_cast<uint64_t>(sweeps) * (cb[x] - ca[x]);
      lut_idx[x] = denom ? static_cast<uint16_t>(std::min<uint64_t>(1023, n * 1023 / denom)) : 0;
    }
    for (; r < r_end; r++) {
      uint16_t* dst = g_s.pane + r * kPlotW;
      for (int x = 0; x < kPlotW; x++) dst[x] = g_dens_lut[lut_idx[x]];
    }
  }
  spec::Unlock();
  const uint16_t grid = kGrid.ToRgb565();
  for (int db = 12; db <= 36; db += 12) {
    const int y = kPaneH - 1 - (db + spec::kPadDb) * kPaneH / spec::kLev;
    for (int x = 0; x < kPlotW; x += 8)
      for (int k = 0; k < 3; k++) g_s.pane[y * kPlotW + x + k] = grid;
  }
  g_s.pane_v++;
}

// Overview: every band side by side, each MHz a bar coloured like the waterfall.
struct OvBlock { int x, w; };
OvBlock OvBlockOf(int band) {
  int total = 0;
  for (const auto& b : spec::kBands) total += b.end - b.start;
  const float px_per_mhz = static_cast<float>(kOvW - kOvGap * (spec::kBandCount - 1)) / total;
  int x = 0;
  for (int i = 0; i < band; i++) x += static_cast<int>((spec::kBands[i].end - spec::kBands[i].start) * px_per_mhz) + kOvGap;
  return {x, static_cast<int>((spec::kBands[band].end - spec::kBands[band].start) * px_per_mhz)};
}

void DrawOverview() {
  const uint16_t bg = Color::FromHex(0x181818).ToRgb565(), unseen = Color::FromHex(0x202020).ToRgb565();
  std::fill(g_s.ov, g_s.ov + kOvW * kOvH, g_theme.bg.ToRgb565());
  spec::Lock();
  const auto& m = spec::M();
  for (int bi = 0; bi < spec::kBandCount; bi++) {
    const auto blk = OvBlockOf(bi);
    const auto& band = spec::kBands[bi];
    const unsigned span = band.end - band.start;
    for (int px = 0; px < blk.w; px++) {
      const unsigned f = std::min<unsigned>(span - 1, static_cast<unsigned>(px * span / blk.w));
      const uint8_t code = m.ov[bi].level[f];
      // Height over the floor to +36 dB, so the strip uses its few pixels for what matters.
      const float db = std::clamp(spec::DbOf(code), 0.0f, static_cast<float>(spec::kGreenDb));
      const int h = code == 0 ? 0 : 2 + static_cast<int>(db * (kOvH - 22) / spec::kGreenDb);
      const uint16_t col = g_heat_lut[std::max<int>(Heat(code), 60)];
      for (int y = 0; y < kOvH; y++) {
        uint16_t c = code == 0 ? unseen : bg;
        if (code && y >= kOvH - 1 - h) c = col;
        g_s.ov[y * kOvW + blk.x + px] = c;
      }
    }
  }
  spec::Unlock();
  g_s.ov_v++;
}

// ── Canvas helpers ──────────────────────────────────────────────────────────────────────────
int TextW(const char* s, const mcui::render::BitmapFont& f) { return f.MeasureText(s, strlen(s)).width; }

void Text(Canvas& c, uint32_t id, int x, int y, const char* s, const mcui::render::BitmapFont& f, Color col) {
  c.Text(id, {I16(x), I16(y)}, s, f, col);
}

// ── Header ──────────────────────────────────────────────────────────────────────────────────
// A launcher in the factory partition to go back to (launcher.h); read once at start. Quit asks first,
// in a small sheet, because leaving drops the waterfall history.
bool g_launcher = false;
bool g_quit_open = false;
constexpr int kHdrBtnW = 132, kHdrBtnGap = 16;

void DrawHeader(Canvas& c) {
  const auto& s = g_snap;
  Text(c, HashId("hdr.title"), 24, 12, s.band.name, kFontTitle, kTextHi);
  const int x = 24 + TextW(s.band.name, kFontTitle) + 16;
  char buf[96];
  if (g_marker >= 0 && s.has_data) {
    const float mhz = spec::BinToMhz(s.band, g_marker + 0.5f);
    const int db = std::max(0, static_cast<int>(spec::DbOf(s.at_marker) + 0.5f));
    snprintf(buf, sizeof buf, "%.1f MHz \xC2\xB7 ch %u \xC2\xB7 +%d dB", mhz, spec::NearestChannel(s.band, mhz), db);
    Text(c, HashId("hdr.sub"), x, 20, buf, kFontBody, kAccent);
  } else {
    const float lo = spec::BinToMhz(s.band, g_v0), hi = spec::BinToMhz(s.band, g_v1);
    if (Zoomed()) snprintf(buf, sizeof buf, "%.1f\xE2\x80\x93%.1f MHz", lo, hi);
    else snprintf(buf, sizeof buf, "%u\xE2\x80\x93%u MHz", s.band.start, s.band.end);
    Text(c, HashId("hdr.sub"), x, 21, buf, kFontCaption, kTextLo);
  }

  int right = kW - 24;
  if (g_launcher) right -= kHdrBtnW + kHdrBtnGap;      // room for Launcher
  if (s.link == spec::Link::kDemo) right -= kHdrBtnW + kHdrBtnGap;  // room for End demo
  const char* who = s.paused ? "Paused"
                    : s.link == spec::Link::kConnected ? s.board
                    : s.link == spec::Link::kDemo      ? "Demo"
                    : s.link == spec::Link::kConnecting ? "Connecting..."
                                                        : "No board";
  const Color dot = s.paused ? kAmber : s.link == spec::Link::kConnected ? kGreen : s.link == spec::Link::kDemo ? kAmber : kTextLo;
  const int ww = TextW(who, kFontBody);
  Text(c, HashId("hdr.board"), right - ww, 20, who, kFontBody, s.paused ? kAmber : kTextLo);
  c.RoundRect(HashId("hdr.dot"), R(right - ww - 20, 27, 10, 10), 5, dot);
}

// ── Overview (canvas part: labels and the selection) ────────────────────────────────────────
void DrawOverviewChrome(Canvas& c) {
  c.BlitSurface(HashId("ov.blit"), SurfaceView::FromRgb565(g_s.ov, kOvW, kOvH, kOvW), {I16(kOvX), I16(kOvY)}, g_s.ov_v,
                mcui::render::BlendMode::kSrc);
  for (int bi = 0; bi < spec::kBandCount; bi++) {
    const auto blk = OvBlockOf(bi);
    const bool sel = bi == g_snap.band_idx;
    Text(c, HashId("ov.lbl") + bi, kOvX + blk.x + 8, kOvY + 4, spec::kBands[bi].short_name, kFontSmall,
         sel ? kTextHi : kTextLo);
    if (sel) {
      c.RoundRect(HashId("ov.sel"), R(kOvX + blk.x - 3, kOvY - 3, blk.w + 6, kOvH + 6), 6, Color::FromHex(0, 0), 2, kAccent);
      if (Zoomed()) {
        const int n = NBins();
        const int zx = kOvX + blk.x + static_cast<int>(g_v0 * blk.w / n);
        const int zw = std::max(3, static_cast<int>((g_v1 - g_v0) * blk.w / n));
        c.FillRect(HashId("ov.zoom"), R(zx, kOvY, zw, kOvH), Color::FromHex(0xFFFFFF, 40));
      }
    }
  }
}

// ── Channel overlay on the trace ────────────────────────────────────────────────────────────
struct Group { unsigned first, last; bool strong; };

int Groups(Group* out, int cap) {
  const auto& b = g_snap.band;
  int n = 0;
  if (!Is5G()) {
    for (unsigned ch = b.ch_first; ch <= b.ch_last && n < cap; ch++)
      out[n++] = {ch, ch, ch == 1 || ch == 6 || ch == 11};
    return n;
  }
  const unsigned per = kWidths[g_width_sel] / 20;
  const unsigned base = b.ch_first >= 149 ? 149 : 36;
  for (unsigned ch = b.ch_first; ch <= b.ch_last && n < cap; ch += 4) {
    if ((ch - base) % (4 * per) != 0) continue;
    const unsigned last = ch + 4 * (per - 1);
    if (last > b.ch_last) continue;
    out[n++] = {ch, last, false};
  }
  return n;
}

bool GroupHas(const Group& g, int ch) { return ch >= static_cast<int>(g.first) && ch <= static_cast<int>(g.last); }

void DrawOverlay(Canvas& c) {
  if (!g_overlay) return;
  const auto& b = g_snap.band;
  Group gs[16];
  const int n = Groups(gs, 16);
  const auto guard = c.EnterClipScope(R(kPlotX, kTraceY, kPlotW, kTraceH));
  for (int i = 0; i < n; i++) {
    const auto& g = gs[i];
    const float lo = b.ch_base_mhz + 5.0f * g.first - 10.0f, hi = b.ch_base_mhz + 5.0f * g.last + 10.0f;
    const int x0 = static_cast<int>(MhzToX(lo)), x1 = static_cast<int>(MhzToX(hi));
    if (x1 < kPlotX || x0 > kPlotX + kPlotW) continue;
    const bool sel = g_sel_ch && GroupHas(g, g_sel_ch);
    if (!Is5G() && !g.strong && !sel) {
      // 2.4 GHz: every channel as a thin bracket near the top, staggered so overlaps read.
      const int y = kTraceY + 30 + (g.first % 5) * 7;
      const Color col = Color::FromHex(0x9090A0, 110);
      c.FillRect(HashId("ovl.h") + i, R(x0, y, x1 - x0, 1), col);
      c.FillRect(HashId("ovl.l") + i, R(x0, y, 1, 5), col);
      c.FillRect(HashId("ovl.r") + i, R(x1 - 1, y, 1, 5), col);
      continue;
    }
    const Color fill = sel ? Color::FromHex(0x60A8F8, 44) : Color::FromHex(0x8898B8, (i % 2) ? 22 : 34);
    const Color edge = sel ? kAccent : Color::FromHex(0x8898B8, 120);
    c.FillRect(HashId("ovl.blk") + i, R(x0, kTraceY, x1 - x0, kTraceH), fill);
    c.FillRect(HashId("ovl.l") + i, R(x0, kTraceY, 1, kTraceH), edge);
    c.FillRect(HashId("ovl.r") + i, R(x1 - 1, kTraceY, 1, kTraceH), edge);
    char t[16];
    if (g.first == g.last) snprintf(t, sizeof t, "%u", g.first);
    else snprintf(t, sizeof t, "%u\xE2\x80\x93%u", g.first, g.last);
    const int tw = TextW(t, kFontSmall);
    const int vx0 = std::max(x0, kPlotX), vx1 = std::min(x1, kPlotX + kPlotW);  // the visible part
    if (tw + 8 < vx1 - vx0) Text(c, HashId("ovl.t") + i, (vx0 + vx1 - tw) / 2, kTraceY + 4, t, kFontSmall, sel ? kAccent : kTextLo);
  }
  c.ExitClipScope(guard);
}

// ── Plot chrome ─────────────────────────────────────────────────────────────────────────────
void DrawDbLabels(Canvas& c, int top, int h, bool density) {
  for (int db = 12; db <= 36; db += 12) {
    const int y = density ? top + h - 1 - (db + spec::kPadDb) * h / spec::kLev
                          : top + CodeToY(spec::kFloorCode + db * 2, h);
    char b[12];
    snprintf(b, sizeof b, "+%d", db);
    Text(c, HashId("db.lbl") + db + (density ? 100 : 0), kPlotX - 10 - TextW(b, kFontSmall), y - 9, b, kFontSmall, kTextLo);
  }
  Text(c, HashId("db.unit") + (density ? 1 : 0), kPlotX - 10 - TextW("dB", kFontSmall), top, "dB", kFontSmall, kTextLo);
}

void DrawTimeLabels(Canvas& c) {
  const int rows_per_px = g_pane == Pane::kWf10 ? 5 : 1;
  const int secs = kPaneH * rows_per_px * spec::kWfRowMs / 1000;  // 120 or 600
  Text(c, HashId("wf.now"), kPlotX - 10 - TextW("now", kFontSmall), kPaneY, "now", kFontSmall, kTextLo);
  for (int k = 1; k <= 4; k++) {
    const int y = kPaneY + kPaneH * k / 4;
    char t[16];
    const int s = secs * k / 4;
    if (s % 60 == 0) snprintf(t, sizeof t, "%d min", s / 60);
    else if (s > 60 && s % 30 == 0) snprintf(t, sizeof t, "%d.5 min", s / 60);
    else snprintf(t, sizeof t, "%d s", s);
    c.FillRect(HashId("wf.tick") + k, R(kPlotX - 6, y - 1, 6, 1), kTextLo);
    Text(c, HashId("wf.t") + k, kPlotX - 10 - TextW(t, kFontSmall), y - (k == 4 ? 18 : 9), t, kFontSmall, kTextLo);
  }
}

void DrawStrip(Canvas& c) {
  const auto& b = g_snap.band;
  const auto guard = c.EnterClipScope(R(kPlotX - 30, kStripY, kPlotW + 60, kStripH));
  int i = 0;
  const float pitch = MhzToX(b.ch_base_mhz + 5.0f * b.ch_step) - MhzToX(b.ch_base_mhz);
  const int bw = std::clamp(static_cast<int>(pitch) - 6, 6, 40);
  const int every = pitch >= 28 ? 1 : pitch >= 14 ? 2 : 4;
  for (unsigned ch = b.ch_first; ch <= b.ch_last && i < spec::kMaxCh; ch += b.ch_step, i++) {
    const int x = static_cast<int>(MhzToX(b.ch_base_mhz + 5.0f * ch));
    if (x < kPlotX - 20 || x > kPlotX + kPlotW + 20) continue;
    const bool sel = static_cast<int>(ch) == g_sel_ch;
    c.FillRect(HashId("strip.tick") + i, R(x, kStripY, 1, 6), Color::FromHex(0x707070));
    if (i % every == 0 || sel) {
      char lbl[8];
      snprintf(lbl, sizeof lbl, "%u", ch);
      const int lw = TextW(lbl, kFontCaption);
      Text(c, HashId("strip.lbl") + i, x - lw / 2, kStripY + 8, lbl, kFontCaption, sel ? kAccent : kTextLo);
    }
    c.RoundRect(HashId("strip.busy") + i, R(x - bw / 2, kStripY + 32, bw, 6), 3, BusyColor(g_snap.has_data ? g_snap.busy[i] : -1));
  }
  c.ExitClipScope(guard);
}

void DrawMarker(Canvas& c) {
  if (g_marker < 0) return;
  const int x = static_cast<int>(BinToX(g_marker + 0.5f));
  if (x < kPlotX || x >= kPlotX + kPlotW) return;
  c.FillRect(HashId("marker.line"), R(x, kTraceY, 1, kPlotBottom - kTraceY), Color::FromHex(0xFFFFFF, 170));
  c.RoundRect(HashId("marker.knob"), R(x - 6, kTraceY - 6, 13, 13), 6, kAccent);
}

void DrawPlot(Canvas& c) {
  c.BlitSurface(HashId("plot.trace"), SurfaceView::FromRgb565(g_s.trace, kPlotW, kTraceH, kPlotW),
                {I16(kPlotX), I16(kTraceY)}, g_s.trace_v, mcui::render::BlendMode::kSrc);
  c.BlitSurface(HashId("plot.pane"), SurfaceView::FromRgb565(g_s.pane, kPlotW, kPaneH, kPlotW),
                {I16(kPlotX), I16(kPaneY)}, g_s.pane_v, mcui::render::BlendMode::kSrc);
  DrawOverlay(c);
  DrawDbLabels(c, kTraceY, kTraceH, false);
  if (g_pane == Pane::kDensity) DrawDbLabels(c, kPaneY, kPaneH, true);
  else DrawTimeLabels(c);
  DrawMarker(c);
  DrawStrip(c);
}

// ── Channel scorecard panel ─────────────────────────────────────────────────────────────────
constexpr int kPanelListY = kPanelY + 112;

int ChannelCount() {
  int count = 0;
  for (unsigned ch = g_snap.band.ch_first; ch <= g_snap.band.ch_last; ch += g_snap.band.ch_step) count++;
  return count;
}

int PanelRowH(int count) { return std::min(32, (kPanelY + kPanelH - 8 - kPanelListY) / std::max(1, count)); }

void DrawPanel(Canvas& c) {
  const auto& b = g_snap.band;
  c.RoundRect(HashId("panel.bg"), R(kPanelX, kPanelY, kPanelW, kPanelH), 14, Color::FromHex(0x181818));
  Text(c, HashId("panel.h"), kPanelX + 16, kPanelY + 12, "Quietest channel", kFontCaption, kTextLo);
  int pct = 0;
  const int best = g_snap.has_data ? spec::BestQuietChannel(b, g_snap.busy, &pct) : -1;
  char t[48];
  if (best > 0) {
    snprintf(t, sizeof t, "ch %d", best);
    Text(c, HashId("panel.best"), kPanelX + 16, kPanelY + 36, t, kFontTitle, kTextHi);
    snprintf(t, sizeof t, "busy %d%% of the time", pct);
    Text(c, HashId("panel.bestpct"), kPanelX + 16, kPanelY + 78, t, kFontCaption, BusyColor(pct));
  } else {
    Text(c, HashId("panel.best"), kPanelX + 16, kPanelY + 36, "\xE2\x80\x94", kFontTitle, kTextLo);
    Text(c, HashId("panel.bestpct"), kPanelX + 16, kPanelY + 78, "measuring...", kFontCaption, kTextLo);
  }
  const int count = ChannelCount();
  const int rh = PanelRowH(count);
  const int bar_x = kPanelX + 56, bar_w = kPanelW - 56 - 60;
  int i = 0;
  for (unsigned ch = b.ch_first; ch <= b.ch_last && i < spec::kMaxCh; ch += b.ch_step, i++) {
    const int y = kPanelListY + i * rh;
    const bool sel = static_cast<int>(ch) == g_sel_ch;
    if (sel) c.RoundRect(HashId("panel.sel"), R(kPanelX + 6, y, kPanelW - 12, rh - 2), 8, Color::FromHex(0x60A8F8, 40));
    snprintf(t, sizeof t, "%u", ch);
    Text(c, HashId("panel.ch") + i, bar_x - 12 - TextW(t, kFontCaption), y + (rh - 20) / 2, t, kFontCaption,
         sel ? kAccent : kTextLo);
    const int p = g_snap.has_data ? g_snap.busy[i] : -1;
    c.RoundRect(HashId("panel.track") + i, R(bar_x, y + rh / 2 - 4, bar_w, 8), 4, Color::FromHex(0x262626));
    if (p > 0) c.RoundRect(HashId("panel.bar") + i, R(bar_x, y + rh / 2 - 4, std::max(8, bar_w * p / 100), 8), 4, BusyColor(p));
    if (p < 0) snprintf(t, sizeof t, "\xE2\x80\x94");
    else snprintf(t, sizeof t, "%d%%", p);
    Text(c, HashId("panel.pct") + i, kPanelX + kPanelW - 14 - TextW(t, kFontCaption), y + (rh - 20) / 2, t, kFontCaption, kTextHi);
  }
}

// ── Kit chrome: controls, header buttons, the waiting card ─────────────────────────────────
enum class Action { kNone, kPane, kOverlay, kWidth, kPeak, kPause, kClear, kDemoOn, kDemoOff, kFullBand, kQuit, kQuitCancel, kQuitConfirm };

mcui::kit::PageContext Context(Canvas* canvas, const InputEvent* input, const GestureEvent* gesture, Rect viewport) {
  mcui::kit::PageContext ctx{};
  ctx.canvas = canvas;
  ctx.viewport = viewport;
  ctx.state_store = &g_state;
  ctx.prev_hits = &g_hits;
  ctx.next_hits = &g_next_hits;
  ctx.input = input;
  ctx.gesture = gesture;
  ctx.theme = &g_theme;
  ctx.kit_state = &g_kit_state;
  ctx.frame_arena = canvas ? &g_arenas[g_arena_i] : nullptr;
  return ctx;
}

bool Waiting() {
  return !g_snap.has_data && g_snap.link != spec::Link::kConnected && g_snap.link != spec::Link::kDemo;
}

mcui::kit::ButtonVariant Variant(bool on) {
  return on ? mcui::kit::ButtonVariant::kPrimary : mcui::kit::ButtonVariant::kSecondary;
}

Action BuildKitControls(Canvas* canvas, const InputEvent* input, const GestureEvent* gesture);

Action BuildQuitSheet(Canvas* canvas, const InputEvent* input, const GestureEvent* gesture) {
  Action action = Action::kNone;
  constexpr Rect card = R(kW / 2 - 300, kH / 2 - 150, 600, 300);
  if (canvas) canvas->FillRect(HashId("quit.scrim"), R(0, 0, kW, kH), Color::FromHex(0x000000, 170));
  // A tap outside the sheet is Cancel.
  if (gesture && gesture->type == mcui::core::GestureType::kTap && !card.Contains({gesture->pos.x, gesture->pos.y, 1, 1}))
    action = Action::kQuitCancel;
  PageBuilder pb(Context(canvas, input, gesture, card));
  pb.Card({.id = HashId("quit.card"), .gap = 12, .padding = 32, .height = card.height}, [&] {
    pb.Label({.text = "Quit Spectrum?", .role = TextRole::kTitle, .height = 44});
    pb.Label({.text = "Back to the launcher. The waterfall history is cleared.", .role = TextRole::kBody, .height = 64,
              .max_lines = 2, .wrap = true});
    pb.Spacer(20);
    pb.HStack({.gap = 16, .height = 72}, [&] {
      if (pb.Button({.id = HashId("quit.cancel"), .label = "Cancel", .width = 260, .height = 72}).clicked)
        action = Action::kQuitCancel;
      if (pb.Button({.id = HashId("quit.go"), .label = "Quit", .width = 260, .height = 72,
                     .variant = mcui::kit::ButtonVariant::kPrimary}).clicked)
        action = Action::kQuitConfirm;
    });
  });
  return action;
}

Action BuildKit(Canvas* canvas, const InputEvent* input, const GestureEvent* gesture) {
  Action action = Action::kNone;
  g_next_hits.Clear();
  if (g_quit_open) {
    // Behind the sheet the controls are drawn but take no input.
    if (canvas) BuildKitControls(canvas, nullptr, nullptr);
    action = BuildQuitSheet(canvas, input, gesture);
    std::swap(g_hits, g_next_hits);
    return action;
  }
  action = BuildKitControls(canvas, input, gesture);
  std::swap(g_hits, g_next_hits);
  return action;
}

Action BuildKitControls(Canvas* canvas, const InputEvent* input, const GestureEvent* gesture) {
  Action action = Action::kNone;
  {
    PageBuilder pb(Context(canvas, input, gesture, R(24, kCtrlY, kW - 48, kCtrlH)));
    pb.HStack({.gap = 16, .height = kCtrlH}, [&] {
      if (pb.SegmentedControl({.id = HashId("ctl.pane"), .options = kPaneOptions, .option_count = 3,
                               .selected = Binding<int>::FromPointer(&g_pane_sel), .width = 420, .height = kCtrlH}).changed)
        action = Action::kPane;
      if (pb.Button({.id = HashId("ctl.overlay"), .label = "Channels", .width = 124, .height = kCtrlH,
                     .variant = Variant(g_overlay)}).clicked)
        action = Action::kOverlay;
      if (Is5G()) {
        if (pb.SegmentedControl({.id = HashId("ctl.width"), .options = kWidthOptions, .option_count = 4,
                                 .selected = Binding<int>::FromPointer(&g_width_sel), .enabled = g_overlay,
                                 .width = 248, .height = kCtrlH}).changed)
          action = Action::kWidth;
      } else {
        pb.Spacer(248);
      }
      if (pb.Button({.id = HashId("ctl.peak"), .label = "Peak", .width = 92, .height = kCtrlH,
                     .variant = Variant(g_snap.peak_on)}).clicked)
        action = Action::kPeak;
      if (pb.Button({.id = HashId("ctl.pause"), .label = g_snap.paused ? "Resume" : "Pause", .width = 108,
                     .height = kCtrlH, .variant = Variant(g_snap.paused)}).clicked)
        action = Action::kPause;
      if (pb.Button({.id = HashId("ctl.clear"), .label = "Clear", .width = 92, .height = kCtrlH}).clicked)
        action = Action::kClear;
    });
  }
  if (Zoomed()) {
    PageBuilder pb(Context(canvas, input, gesture, R(640, 8, 140, 48)));
    if (pb.Button({.id = HashId("hdr.full"), .label = "Full band", .width = 140, .height = 48}).clicked)
      action = Action::kFullBand;
  }
  if (Waiting()) {
    constexpr Rect card = R(kPlotX + kPlotW / 2 - 300, 180, 600, 320);
    PageBuilder pb(Context(canvas, input, gesture, card));
    pb.Card({.id = HashId("wait.card"), .gap = 10, .padding = 32, .height = card.height}, [&] {
      pb.Label({.text = "Plug in an ESP32-C5", .role = TextRole::kTitle, .height = 40});
      pb.Label({.text = "Use the USB-A port on the side of the Tab5. The board needs the esp32c5-spectrum firmware (jamesjulier.github.io/esp32c5-spectrum).",
                .role = TextRole::kBody, .height = 84, .max_lines = 3, .wrap = true, .ellipsis = true});
      pb.Label({.text = g_snap.status, .role = TextRole::kCaption, .height = 48, .max_lines = 2, .wrap = true, .ellipsis = true});
      pb.HStack({.gap = 0, .height = 56}, [&] {
        if (pb.Button({.id = HashId("wait.demo"), .label = "Try the demo", .width = 200, .height = 56,
                       .variant = mcui::kit::ButtonVariant::kPrimary}).clicked)
          action = Action::kDemoOn;
      });
    });
  } else if (g_snap.link == spec::Link::kDemo) {
    const int x = kW - 24 - kHdrBtnW - (g_launcher ? kHdrBtnW + kHdrBtnGap : 0);
    PageBuilder pb(Context(canvas, input, gesture, R(x, 8, kHdrBtnW, 48)));
    if (pb.Button({.id = HashId("hdr.demo.end"), .label = "End demo", .width = kHdrBtnW, .height = 48}).clicked)
      action = Action::kDemoOff;
  }
  if (g_launcher) {
    PageBuilder pb(Context(canvas, input, gesture, R(kW - 24 - kHdrBtnW, 8, kHdrBtnW, 48)));
    if (pb.Button({.id = HashId("hdr.quit"), .label = "Quit", .width = kHdrBtnW, .height = 48}).clicked)
      action = Action::kQuit;
  }
  return action;
}

void Handle(Action a) {
  if (a == Action::kNone) return;
  if (a == Action::kPane) {
    g_pane = static_cast<Pane>(g_pane_sel);
    g_view_key++;
  } else if (a == Action::kOverlay) {
    g_overlay = !g_overlay;
  } else if (a == Action::kFullBand) {
    FullBand();
  } else if (a == Action::kQuit) {
    g_quit_open = true;
  } else if (a == Action::kQuitCancel) {
    g_quit_open = false;
  } else if (a == Action::kQuitConfirm) {
    launcher::Return();   // restarts; returns only if it could not
    g_quit_open = false;
  } else if (a == Action::kWidth) {
    // the overlay reads g_width_sel
  } else {
    spec::Lock();
    auto& m = spec::M();
    switch (a) {
      case Action::kPeak:
        m.peak_on = !m.peak_on;
        if (m.peak_on) memset(m.peak, 0, spec::kMaxBins);
        m.data_version++;
        break;
      case Action::kPause:
        m.paused = !m.paused;
        m.link_version++;
        break;
      case Action::kClear:
        spec::ResetLocked();
        break;
      case Action::kDemoOn:
        m.demo = true;
        spec::ResetLocked();
        break;
      case Action::kDemoOff:
        m.demo = false;
        m.link = spec::Link::kSearching;
        spec::ResetLocked();
        break;
      default:
        break;
    }
    spec::Unlock();
    if (a == Action::kClear) Toast("Cleared history and peak hold", 1800);
  }
  g_redraw = true;
}

void SelectBand(int band) {
  spec::Lock();
  auto& m = spec::M();
  if (m.band != band) {
    m.band = band;
    spec::ResetLocked();
  }
  spec::Unlock();
  g_sel_ch = 0;
  g_redraw = true;
}

// Zoom to one channel: its 20 MHz plus 2 MHz either side, no closer than 3 px per FFT bin.
void ZoomTo(int ch) {
  const auto& b = g_snap.band;
  if (ch <= 0 || ch == g_sel_ch) {
    FullBand();
    return;
  }
  const float centre = spec::MhzToBin(b, b.ch_base_mhz + 5.0f * ch);
  const float half = std::max(12.0f / spec::kBinMhz, kMinSpanBins / 2.0f);
  SetView(centre - half, centre + half);
  g_sel_ch = ch;
}

int ChannelNearX(int x) {
  const float mhz = spec::BinToMhz(g_snap.band, XToBin(static_cast<float>(x)));
  return static_cast<int>(spec::NearestChannel(g_snap.band, mhz));
}

bool In(const Point& p, int x, int y, int w, int h) { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }

void SetMarkerFrom(Point p) {
  g_marker = std::clamp(XToBin(std::clamp<float>(p.x, kPlotX, kPlotX + kPlotW - 1)), 0.0f, NBins() - 1.0f);
  g_redraw = true;
}

}  // namespace

bool Init() {
  g_launcher = launcher::Available();
  const size_t px = static_cast<size_t>(kPlotW) * (kTraceH + kPaneH) + static_cast<size_t>(kOvW) * kOvH;
  auto* mem = static_cast<uint16_t*>(heap_caps_aligned_alloc(64, px * 2, MALLOC_CAP_SPIRAM));
  if (!mem) {
    ESP_LOGE(TAG, "no PSRAM for the plot surfaces");
    return false;
  }
  memset(mem, 0, px * 2);
  g_s.trace = mem;
  g_s.pane = g_s.trace + kPlotW * kTraceH;
  g_s.ov = g_s.pane + kPlotW * kPaneH;
  BuildLuts();
  g_theme = mcui::kit::DefaultDarkTheme();
  g_theme.title_font = &kFontTitle;
  g_theme.body_font = &kFontBody;
  g_theme.caption_font = &kFontCaption;
  g_theme.title_scale = g_theme.body_scale = g_theme.caption_scale = 1;
  g_theme.accent = kAccent;
  g_theme.on_accent = Color::FromHex(0x101010);
  g_theme.surface = Color::FromHex(0x202020);
  g_theme.surface_pressed = Color::FromHex(0x303030);
  g_theme.accent_muted = Color::FromHex(0x383838);
  g_theme.border = Color::FromHex(0x383838);
  g_theme.text_secondary = Color::FromHex(0xA0A0A0);
  g_theme.radius = 14;
  g_theme.padding = 16;
  g_theme.button_height = 56;
  g_theme.animate_widgets = true;
  TakeSnap();
  return true;
}

void OnInput(const InputEvent& ev) {
  if (ev.type > InputEventType::kPointerUp || g_pinching) return;
  const Point p = ev.pos;
  if (ev.type == InputEventType::kPointerDown) {
    g_down = p;
    g_moved = false;
    if (g_quit_open) {
      g_drag = Drag::kKit;   // the Quit sheet takes every touch while it is open
    } else {
      const bool plot_live = g_snap.has_data && !Waiting();
      if (plot_live && In(p, kPlotX, kTraceY, kPlotW, kTraceH)) {
        g_drag = Drag::kMarker;
        g_down_near_marker = g_marker >= 0 && fabsf(p.x - BinToX(g_marker + 0.5f)) < 24;
        if (!g_down_near_marker) SetMarkerFrom(p);
        return;
      }
      if (plot_live && In(p, kPlotX, kPaneY, kPlotW, kPaneH)) {
        g_drag = Drag::kPan;
        g_pan_v0 = g_v0;
        return;
      }
      if (In(p, kPlotX - 20, kStripY, kPlotW + 40, kStripH)) { g_drag = Drag::kStrip; return; }
      if (In(p, kOvX, kOvY - 6, kOvW, kOvH + 12)) { g_drag = Drag::kOverview; return; }
      if (In(p, kPanelX, kPanelListY, kPanelW, kPanelY + kPanelH - kPanelListY)) { g_drag = Drag::kPanel; return; }
      g_drag = Drag::kKit;
    }
  }
  if (g_drag == Drag::kNone) return;
  if (ev.type == InputEventType::kPointerMove && (std::abs(p.x - g_down.x) > 10 || std::abs(p.y - g_down.y) > 10)) g_moved = true;

  switch (g_drag) {
    case Drag::kMarker:
      if (ev.type == InputEventType::kPointerMove && g_moved) SetMarkerFrom(p);
      if (ev.type == InputEventType::kPointerUp && g_down_near_marker && !g_moved) {
        g_marker = -1;
        g_redraw = true;
      }
      break;
    case Drag::kPan:
      if (ev.type == InputEventType::kPointerMove && g_moved && Zoomed()) {
        const float span = Span();
        const float v0 = g_pan_v0 - (p.x - g_down.x) * span / kPlotW;
        SetView(v0, v0 + span);
      }
      break;
    case Drag::kStrip:
      if (ev.type == InputEventType::kPointerUp && !g_moved) ZoomTo(ChannelNearX(p.x));
      break;
    case Drag::kOverview:
      if (ev.type == InputEventType::kPointerUp && !g_moved) {
        for (int bi = 0; bi < spec::kBandCount; bi++) {
          const auto blk = OvBlockOf(bi);
          if (p.x >= kOvX + blk.x - kOvGap / 2 && p.x < kOvX + blk.x + blk.w + kOvGap / 2) SelectBand(bi);
        }
      }
      break;
    case Drag::kPanel:
      if (ev.type == InputEventType::kPointerUp && !g_moved) {
        const int count = ChannelCount();
        const int row = (p.y - kPanelListY) / PanelRowH(count);
        if (row >= 0 && row < count) ZoomTo(static_cast<int>(g_snap.band.ch_first + row * g_snap.band.ch_step));
      }
      break;
    case Drag::kKit: {
      GestureEvent gestures[2];
      const size_t n = g_gesture.ProcessPointer(ev, gestures, 2);
      g_state.BeginFrame(++g_frame);
      g_kit_state.BeginFrame(g_frame);
      Handle(BuildKit(nullptr, &ev, n ? &gestures[0] : nullptr));
      g_redraw = true;
      break;
    }
    default:
      break;
  }
  if (ev.type == InputEventType::kPointerUp) {
    // Double tap on the plot: back to the full band.
    const bool plot_tap = !g_moved && (g_drag == Drag::kMarker || g_drag == Drag::kPan);
    const uint64_t now = spec::NowMs();
    if (plot_tap && now - g_last_tap_ms < 350 && std::abs(p.x - g_last_tap.x) < 50 && std::abs(p.y - g_last_tap.y) < 50) {
      FullBand();
      g_marker = -1;
      g_last_tap_ms = 0;
    } else if (plot_tap) {
      g_last_tap_ms = now;
      g_last_tap = p;
    }
    g_drag = Drag::kNone;
  }
}

void OnTwoFinger(Point a, Point b) {
  const float dx = std::max(40.0f, fabsf(static_cast<float>(a.x - b.x)));
  const float mid = (a.x + b.x) / 2.0f;
  if (!g_pinching) {
    if (!In(a, kPlotX, kTraceY, kPlotW, kPlotBottom - kTraceY) && !In(b, kPlotX, kTraceY, kPlotW, kPlotBottom - kTraceY)) return;
    g_pinching = true;
    g_drag = Drag::kNone;
    g_pinch_dx0 = dx;
    g_pinch_span0 = Span();
    g_pinch_bin = XToBin(mid);
    return;
  }
  const float span = std::clamp(g_pinch_span0 * g_pinch_dx0 / dx, std::min<float>(kMinSpanBins, NBins()), static_cast<float>(NBins()));
  const float v0 = g_pinch_bin - (mid - kPlotX) * span / kPlotW;  // keep the frequency under the fingers
  g_sel_ch = 0;
  SetView(v0, v0 + span);
}

void OnTwoFingerEnd() { g_pinching = false; }

void Update(uint32_t dt_ms, uint32_t) {
  g_redraw |= g_state.StepAll(dt_ms, g_theme.motion_spring);
  TakeSnap();
  if (g_snap.data_v != g_seen_data || g_snap.wf_v != g_seen_wf || g_snap.link_v != g_seen_link) g_redraw = true;
  if (g_snap.ov_v != g_seen_ov && spec::NowMs() - g_last_ov_ms > 500) g_redraw = true;
  if (g_snap.link != g_last_link) {
    if (g_snap.link == spec::Link::kConnected) {
      char msg[96];
      snprintf(msg, sizeof msg, "Connected: %s", g_snap.board);
      Toast(msg, 3000);
    } else if (g_last_link == spec::Link::kConnected) {
      Toast("Board unplugged", 3000);
      g_marker = -1;
    }
    g_last_link = g_snap.link;
  }
  if (g_toast[0] && spec::NowMs() >= g_toast_until) {
    g_toast[0] = 0;
    g_redraw = true;
  }
}

bool NeedsRedraw() { return g_redraw || g_state.HasActiveAnimations() || g_kit_state.HasActiveAnimations(); }

void Render(Canvas& c) {
  g_redraw = false;
  g_seen_data = g_snap.data_v;
  g_seen_wf = g_snap.wf_v;
  g_seen_link = g_snap.link_v;
  auto& arena = g_arenas[g_arena_i];
  arena.Reset();
  c.SetFrameArena(&arena);
  c.FillRect(HashId("bg"), R(0, 0, kW, kH), g_theme.bg);

  // Refresh the surfaces that went stale.
  const uint64_t now = spec::NowMs();
  if (g_drawn_data != g_snap.data_v || g_drawn_trace_key != g_view_key) {
    DrawTrace();
    g_drawn_trace_key = g_view_key;
  }
  if (g_pane == Pane::kDensity) {
    if (g_drawn_pane_key != g_view_key || (g_drawn_data != g_snap.data_v && now - g_last_density_ms >= 250)) {
      DrawDensity();
      g_last_density_ms = now;
      g_drawn_pane_key = g_view_key;
    } else if (g_drawn_data != g_snap.data_v) {
      g_redraw = true;  // come back for it
    }
  } else if (g_drawn_wf != g_snap.wf_v || g_drawn_pane_key != g_view_key) {
    DrawWaterfall(g_pane == Pane::kWf10 ? 5 : 1);
    g_drawn_wf = g_snap.wf_v;
    g_drawn_pane_key = g_view_key;
  }
  g_drawn_data = g_snap.data_v;
  if (g_drawn_ov != g_snap.ov_v && now - g_last_ov_ms > 500) {
    DrawOverview();
    g_drawn_ov = g_snap.ov_v;
    g_seen_ov = g_snap.ov_v;
    g_last_ov_ms = now;
  }

  DrawHeader(c);
  DrawOverviewChrome(c);
  DrawPlot(c);
  DrawPanel(c);

  if (g_toast[0]) {
    const int w = TextW(g_toast, kFontBody) + 40;
    const Rect r = R(kPlotX + (kPlotW - w) / 2, kTraceY + 16, w, 44);
    c.RoundRect(HashId("toast.bg"), r, 22, Color::FromHex(0x202020, 235), 1, Color::FromHex(0x484848));
    Text(c, HashId("toast"), r.x + 20, r.y + 10, g_toast, kFontBody, kTextHi);
  }

  g_state.BeginFrame(++g_frame);
  g_kit_state.BeginFrame(g_frame);
  BuildKit(&c, nullptr, nullptr);
}

void AfterFrame() { g_arena_i ^= 1; }

void SetBand(int band) { SelectBand(std::clamp(band, 0, spec::kBandCount - 1)); }

void SetPane(int pane) {
  g_pane_sel = std::clamp(pane, 0, 2);
  Handle(Action::kPane);
}

void SetDemo(bool on) { Handle(on ? Action::kDemoOn : Action::kDemoOff); }

void SetWidth(int mhz) {
  for (int i = 0; i < 4; i++)
    if (kWidths[i] == mhz) g_width_sel = i;
  g_redraw = true;
}

void ZoomChannel(int ch) {
  TakeSnap();
  ZoomTo(ch);
}

void Pinch(int16_t x0a, int16_t x1a, int16_t x0b, int16_t x1b) {
  const int16_t y = kTraceY + kTraceH / 2;
  OnTwoFinger({x0a, y}, {x1a, y});
  for (int k = 1; k <= 8; k++)
    OnTwoFinger({I16(x0a + (x0b - x0a) * k / 8), y}, {I16(x1a + (x1b - x1a) * k / 8), y});
  OnTwoFingerEnd();
}

void Tap(int16_t x, int16_t y) {
  const uint32_t t = static_cast<uint32_t>(spec::NowMs());
  OnInput({.type = InputEventType::kPointerDown, .timestamp_ms = t, .pos = {x, y}});
  OnInput({.type = InputEventType::kPointerUp, .timestamp_ms = t + 60, .pos = {x, y}});
}

}  // namespace ui
