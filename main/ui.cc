// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
//
// Screen layout (1280 x 720, landscape):
//   header     band, range or cursor readout, board, best channel
//   plot       Live: trace (peak hold) over waterfall · Density · Channels
//   strip      Wi-Fi channel ticks and labels, coloured by how busy each channel is
//   controls   band switch, view switch, Peak, Pause, Clear
// Colours of the data follow the siblings: trace red at the floor to green at +36 dB, busy
// green / amber / orange / red. Everything else is the kit's dark theme with one accent.
#include "ui.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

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

// ── Layout ──────────────────────────────────────────────────────────────────────────────────
constexpr int16_t kPlotX = 64;
constexpr int16_t kPlotW = spec::kCols;              // 1200: one column per pixel
constexpr int16_t kTraceY = 84;
constexpr int16_t kTraceH = 280;
constexpr int16_t kWfY = kTraceY + kTraceH + 4;      // 368
constexpr int16_t kWfH = spec::kWfRows;              // 200
constexpr int16_t kPlotBottom = kWfY + kWfH;         // 568
constexpr int16_t kBigH = kPlotBottom - kTraceY;     // density / channels use the whole plot
constexpr int16_t kStripY = kPlotBottom + 6;         // channel ticks, labels, busy marks
constexpr int16_t kCtrlY = 636;
constexpr int16_t kCtrlH = 64;
constexpr Rect kPlotRect{kPlotX, kTraceY, kPlotW, kBigH};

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
constexpr Color kNoData = Color::FromHex(0x404040);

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
  uint16_t* wf = nullptr;     // kPlotW x kWfH
  uint16_t* big = nullptr;    // kPlotW x kBigH (density)
  uint32_t trace_v = 1, wf_v = 1, big_v = 1;
} g_s;

std::array<uint16_t, kTraceH> g_fill_lut, g_edge_lut;
std::array<uint16_t, 256> g_heat_lut;
std::array<uint16_t, 1024> g_dens_lut;

spec::View g_view = spec::View::kLive;
int g_band_sel = 0, g_view_sel = 0;
int g_cursor = -1;  // plot column, or -1
bool g_redraw = true;
uint32_t g_seen_data = 0, g_seen_wf = 0, g_seen_link = 0;
uint32_t g_drawn_data = ~0u, g_drawn_wf = ~0u, g_drawn_view = ~0u;
uint64_t g_last_density_ms = 0;
char g_toast[96] = "";
uint64_t g_toast_until = 0;
spec::Link g_last_link = spec::Link::kSearching;

// Touch on the plot
bool g_plot_down = false;
bool g_plot_moved = false;
bool g_down_near_cursor = false;
Point g_down_pos{};

// Kit plumbing, as in MooncakeUI's own examples
mcui::core::GestureRecognizer g_gesture({kW, kH});
std::array<mcui::core::HitEntry, 48> g_hit_buf{}, g_next_hit_buf{};
mcui::core::HitRegistry g_hits{g_hit_buf.data(), g_hit_buf.size()};
mcui::core::HitRegistry g_next_hits{g_next_hit_buf.data(), g_next_hit_buf.size()};
std::array<mcui::core::WidgetStateSlot, 48> g_state_buf{};
mcui::core::UiStateStore g_state{g_state_buf.data(), g_state_buf.size()};
mcui::kit::KitStateStore g_kit_state;
uint32_t g_frame = 0;
std::array<std::byte, 8192> g_arena_mem[2]{};
mcui::render::FrameArena g_arenas[2]{{g_arena_mem[0].data(), g_arena_mem[0].size()},
                                     {g_arena_mem[1].data(), g_arena_mem[1].size()}};
int g_arena_i = 0;
mcui::kit::Theme g_theme;

constexpr const char* kBandOptions[] = {"2.4 GHz", "5G 36-64", "5G 100-144", "5G 149-165"};
constexpr const char* kViewOptions[] = {"Live", "Density", "Channels"};

// A snapshot of the model, taken under the lock once per frame.
struct Snap {
  spec::Band band;
  spec::Link link;
  bool has_data, peak_on, paused, demo;
  char board[64];
  char status[128];
  int8_t busy[spec::kMaxCh];
  uint32_t data_v, wf_v, link_v;
  uint8_t shown_at_cursor;
};
Snap g_snap;

void Toast(const char* msg, int ms) {
  snprintf(g_toast, sizeof g_toast, "%s", msg);
  g_toast_until = spec::NowMs() + ms;
  g_redraw = true;
}

void TakeSnap() {
  spec::Lock();
  auto& m = spec::M();
  g_snap.band = spec::CurrentBand();
  g_snap.link = m.link;
  g_snap.has_data = m.has_data;
  g_snap.peak_on = m.peak_on;
  g_snap.paused = m.paused;
  g_snap.demo = m.demo;
  memcpy(g_snap.board, m.board, sizeof g_snap.board);
  memcpy(g_snap.status, m.status, sizeof g_snap.status);
  memcpy(g_snap.busy, m.ch_busy, sizeof g_snap.busy);
  g_snap.data_v = m.data_version;
  g_snap.wf_v = m.wf_version;
  g_snap.link_v = m.link_version;
  g_snap.shown_at_cursor = g_cursor >= 0 ? m.shown[g_cursor] : 0;
  spec::Unlock();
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
      float t = log10f(1.0f + pr * 99.0f) / 2.0f;
      t = std::min(t, 1.0f);
      if (t < 0.25f) { const float f = t / 0.25f; g = 140 * f; b = 90 + 165 * f; }
      else if (t < 0.5f) { const float f = (t - 0.25f) / 0.25f; g = 140 + 80 * f; b = 255 - 165 * f; }
      else if (t < 0.75f) { const float f = (t - 0.5f) / 0.25f; r = 255 * f; g = 220 + 10 * f; b = 90 * (1.0f - f); }
      else { const float f = (t - 0.75f) / 0.25f; r = 255; g = 230 - 190 * f; b = 0; }
    }
    g_dens_lut[i] = Rgb565(r, g, b);
  }
}

void DrawTrace() {
  static int col_y[kPlotW], peak_y[kPlotW];
  static bool grid_row[kTraceH];
  spec::Lock();
  const auto& m = spec::M();
  const bool has = m.has_data, peak_on = m.peak_on;
  for (int x = 0; x < kPlotW; x++) {
    col_y[x] = CodeToY(m.shown[x], kTraceH);
    peak_y[x] = CodeToY(m.peak[x], kTraceH);
  }
  spec::Unlock();
  for (int ty = 0; ty < kTraceH; ty++) grid_row[ty] = false;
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

void DrawWaterfall() {
  spec::Lock();
  const auto& m = spec::M();
  for (int r = 0; r < kWfH; r++) {
    uint16_t* dst = g_s.wf + r * kPlotW;
    if (r >= m.wf_rows) {
      std::fill(dst, dst + kPlotW, kPlotBg.ToRgb565());
      continue;
    }
    const uint8_t* src = m.wf + ((m.wf_head + r) % spec::kWfRows) * spec::kCols;
    for (int x = 0; x < kPlotW; x++) dst[x] = g_heat_lut[src[x]];
  }
  spec::Unlock();
  g_s.wf_v++;
}

void DrawDensity() {
  static uint16_t row_col[kPlotW];
  spec::Lock();
  const auto& m = spec::M();
  const uint32_t sweeps = m.sweeps;
  int r = 0;
  for (int bin = spec::kLev - 1; bin >= 0; bin--) {
    const int r_end = (spec::kLev - bin) * kBigH / spec::kLev;
    for (int x = 0; x < kPlotW; x++) {
      const uint32_t n = m.dens[x * spec::kLev + bin];
      const int i = sweeps ? static_cast<int>(static_cast<uint64_t>(n) * 1023 / sweeps) : 0;
      row_col[x] = g_dens_lut[std::min(i, 1023)];
    }
    for (; r < r_end; r++) memcpy(g_s.big + r * kPlotW, row_col, sizeof row_col);
  }
  spec::Unlock();
  // dB grid every 12 dB
  const uint16_t grid = kGrid.ToRgb565();
  for (int db = 12; db <= 36; db += 12) {
    const int y = kBigH - 1 - (db + spec::kPadDb) * kBigH / spec::kLev;
    for (int x = 0; x < kPlotW; x += 8)
      for (int k = 0; k < 3; k++) g_s.big[y * kPlotW + x + k] = grid;
  }
  g_s.big_v++;
}

// ── Canvas helpers ──────────────────────────────────────────────────────────────────────────
int TextW(const char* s, const mcui::render::BitmapFont& f) { return f.MeasureText(s, strlen(s)).width; }

void Text(Canvas& c, uint32_t id, int x, int y, const char* s, const mcui::render::BitmapFont& f, Color col) {
  c.Text(id, {static_cast<int16_t>(x), static_cast<int16_t>(y)}, s, f, col);
}

int ColX(const spec::Band& b, float mhz) { return kPlotX + spec::MhzToCol(b, mhz); }

// ── Header ──────────────────────────────────────────────────────────────────────────────────
void DrawHeader(Canvas& c) {
  const auto& s = g_snap;
  Text(c, HashId("hdr.title"), 24, 18, s.band.name, kFontTitle, kTextHi);
  int x = 24 + TextW(s.band.name, kFontTitle) + 16;

  char buf[96];
  if (g_cursor >= 0 && s.has_data) {
    const float mhz = spec::ColToMhz(s.band, g_cursor);
    const int db = std::max(0, static_cast<int>(spec::DbOf(s.shown_at_cursor) + 0.5f));
    snprintf(buf, sizeof buf, "%.0f MHz \xC2\xB7 ch %u \xC2\xB7 +%d dB", mhz, spec::NearestChannel(s.band, mhz), db);
    Text(c, HashId("hdr.sub"), x, 26, buf, kFontBody, kAccent);
  } else {
    snprintf(buf, sizeof buf, "%u\xE2\x80\x93%u MHz", s.band.start, s.band.end);
    Text(c, HashId("hdr.sub"), x, 27, buf, kFontCaption, kTextLo);
  }

  // Right: best channel pill, then the board.
  int right = kW - 24;
  if (s.link == spec::Link::kDemo) right -= 132 + 24;  // room for the End demo button
  int pct = 0;
  const int best = s.has_data ? spec::BestQuietChannel(s.band, &pct) : -1;
  if (best > 0) {
    snprintf(buf, sizeof buf, "Best ch %d \xC2\xB7 %d%%", best, pct);
    const int w = TextW(buf, kFontBody) + 32;
    const Rect pill{static_cast<int16_t>(right - w), 18, static_cast<int16_t>(w), 40};
    c.RoundRect(HashId("hdr.best.bg"), pill, 20, Color::FromHex(0x181818), 2, BusyColor(pct));
    Text(c, HashId("hdr.best"), pill.x + 16, pill.y + 8, buf, kFontBody, kTextHi);
    right = pill.x - 24;
  }
  const char* who = s.link == spec::Link::kConnected ? s.board
                    : s.link == spec::Link::kDemo   ? "Demo"
                    : s.link == spec::Link::kConnecting ? "Connecting..."
                                                        : "No board";
  const Color dot = s.link == spec::Link::kConnected ? kGreen : s.link == spec::Link::kDemo ? kAmber : kTextLo;
  if (s.paused) who = "Paused";
  const int ww = TextW(who, kFontBody);
  Text(c, HashId("hdr.board"), right - ww, 26, who, kFontBody, s.paused ? kAmber : kTextLo);
  c.RoundRect(HashId("hdr.dot"), {static_cast<int16_t>(right - ww - 20), 33, 10, 10}, 5, s.paused ? kAmber : dot);
}

// ── Plot ────────────────────────────────────────────────────────────────────────────────────
void DrawDbLabels(Canvas& c, int top, int h, bool density) {
  for (int db = 12; db <= 36; db += 12) {
    int y;
    if (density) y = top + h - 1 - (db + spec::kPadDb) * h / spec::kLev;
    else y = top + CodeToY(spec::kFloorCode + db * 2, h);
    char b[12];
    snprintf(b, sizeof b, "+%d", db);
    Text(c, HashId("db.lbl") + db + (density ? 100 : 0), kPlotX - 10 - TextW(b, kFontSmall), y - 9, b, kFontSmall, kTextLo);
  }
  Text(c, HashId("db.unit") + (density ? 1 : 0), kPlotX - 10 - TextW("dB", kFontSmall), top, "dB", kFontSmall, kTextLo);
}

void DrawStrip(Canvas& c) {
  const auto& b = g_snap.band;
  int i = 0;
  const int pitch = ColX(b, b.ch_base_mhz + 5 * b.ch_step) - ColX(b, b.ch_base_mhz);
  const int bw = std::clamp(pitch - 6, 6, 40);
  for (unsigned ch = b.ch_first; ch <= b.ch_last && i < spec::kMaxCh; ch += b.ch_step, i++) {
    const int x = ColX(b, b.ch_base_mhz + 5 * ch);
    if (x < kPlotX || x >= kPlotX + kPlotW) continue;
    c.FillRect(HashId("strip.tick") + i, {static_cast<int16_t>(x), kStripY, 1, 6}, Color::FromHex(0x707070));
    char lbl[8];
    snprintf(lbl, sizeof lbl, "%u", ch);
    const int lw = TextW(lbl, kFontCaption);
    if (x - lw / 2 >= kPlotX - 4 && x + lw / 2 <= kPlotX + kPlotW + 4)
      Text(c, HashId("strip.lbl") + i, x - lw / 2, kStripY + 8, lbl, kFontCaption, kTextLo);
    c.RoundRect(HashId("strip.busy") + i, {static_cast<int16_t>(x - bw / 2), kStripY + 34, static_cast<int16_t>(bw), 6}, 3,
                BusyColor(g_snap.has_data ? g_snap.busy[i] : -1));
  }
}

void DrawCursor(Canvas& c, int top, int bottom) {
  if (g_cursor < 0) return;
  const int16_t x = kPlotX + g_cursor;
  c.FillRect(HashId("cursor.line"), {x, static_cast<int16_t>(top), 1, static_cast<int16_t>(bottom - top)}, Color::FromHex(0xFFFFFF, 170));
  c.RoundRect(HashId("cursor.knob"), {static_cast<int16_t>(x - 6), static_cast<int16_t>(top - 6), 13, 13}, 6, kAccent);
}

void DrawLive(Canvas& c) {
  c.BlitSurface(HashId("plot.trace"), SurfaceView::FromRgb565(g_s.trace, kPlotW, kTraceH, kPlotW),
                {kPlotX, kTraceY}, g_s.trace_v, mcui::render::BlendMode::kSrc);
  c.BlitSurface(HashId("plot.wf"), SurfaceView::FromRgb565(g_s.wf, kPlotW, kWfH, kPlotW),
                {kPlotX, kWfY}, g_s.wf_v, mcui::render::BlendMode::kSrc);
  DrawDbLabels(c, kTraceY, kTraceH, false);
  Text(c, HashId("wf.now"), kPlotX - 10 - TextW("now", kFontSmall), kWfY, "now", kFontSmall, kTextLo);
  Text(c, HashId("wf.ago"), kPlotX - 10 - TextW("100 s", kFontSmall), kPlotBottom - 18, "100 s", kFontSmall, kTextLo);
  DrawCursor(c, kTraceY, kPlotBottom);
  DrawStrip(c);
}

void DrawDensityView(Canvas& c) {
  c.BlitSurface(HashId("plot.big"), SurfaceView::FromRgb565(g_s.big, kPlotW, kBigH, kPlotW),
                {kPlotX, kTraceY}, g_s.big_v, mcui::render::BlendMode::kSrc);
  DrawDbLabels(c, kTraceY, kBigH, true);
  DrawCursor(c, kTraceY, kPlotBottom);
  DrawStrip(c);
}

void DrawChannelsView(Canvas& c) {
  const auto& b = g_snap.band;
  c.FillRect(HashId("chan.bg"), {kPlotX, kTraceY, kPlotW, static_cast<int16_t>(kBigH + 52)}, kPlotBg);
  const int top = kTraceY + 48, base = kPlotBottom - 8;
  for (int pct = 25; pct <= 100; pct += 25) {
    const int y = base - (base - top) * pct / 100;
    c.FillRect(HashId("chan.grid") + pct, {kPlotX, static_cast<int16_t>(y), kPlotW, 1}, kGrid);
    char t[8];
    snprintf(t, sizeof t, "%d%%", pct);
    Text(c, HashId("chan.glbl") + pct, kPlotX - 10 - TextW(t, kFontSmall), y - 9, t, kFontSmall, kTextLo);
  }
  int count = 0;
  for (unsigned ch = b.ch_first; ch <= b.ch_last && count < spec::kMaxCh; ch += b.ch_step) count++;
  const float slot = static_cast<float>(kPlotW) / count;
  const int w = std::clamp(static_cast<int>(slot * 0.62f), 8, 72);
  int i = 0;
  for (unsigned ch = b.ch_first; ch <= b.ch_last && i < count; ch += b.ch_step, i++) {
    const int cx = kPlotX + static_cast<int>((i + 0.5f) * slot);
    const int pct = g_snap.has_data ? g_snap.busy[i] : -1;
    const int bh = pct < 0 ? 0 : std::max(4, (base - top) * pct / 100);
    if (bh > 0)
      c.RoundRect(HashId("chan.bar") + i, {static_cast<int16_t>(cx - w / 2), static_cast<int16_t>(base - bh), static_cast<int16_t>(w), static_cast<int16_t>(bh)}, 6, BusyColor(pct));
    char t[8];
    if (pct < 0) snprintf(t, sizeof t, "\xE2\x80\x94");
    else snprintf(t, sizeof t, "%d%%", pct);
    Text(c, HashId("chan.pct") + i, cx - TextW(t, kFontCaption) / 2, base - bh - 24, t, kFontCaption, kTextHi);
    snprintf(t, sizeof t, "%u", ch);
    Text(c, HashId("chan.ch") + i, cx - TextW(t, kFontBody) / 2, base + 12, t, kFontBody, kTextLo);
  }
  int qpct = 0;
  const int best = g_snap.has_data ? spec::BestQuietChannel(b, &qpct) : -1;
  char foot[96];
  if (best > 0) snprintf(foot, sizeof foot, "Quietest: ch %d, busy %d%% of the time (above +6 dB)", best, qpct);
  else snprintf(foot, sizeof foot, "Measuring how busy each channel is (above +6 dB)...");
  Text(c, HashId("chan.foot"), kPlotX, kTraceY + 8, foot, kFontBody, kTextHi);
}

// ── Kit chrome: controls, the waiting card ──────────────────────────────────────────────────
enum class Action { kNone, kBand, kView, kPeak, kPause, kClear, kDemoOn, kDemoOff };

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

Action BuildControls(Canvas* canvas, const InputEvent* input, const GestureEvent* gesture) {
  Action action = Action::kNone;
  g_next_hits.Clear();
  {
    PageBuilder pb(Context(canvas, input, gesture, {24, kCtrlY, kW - 48, kCtrlH}));
    pb.HStack({.gap = 16, .height = kCtrlH}, [&] {
      const auto band = pb.SegmentedControl({.id = HashId("ctl.band"), .options = kBandOptions, .option_count = 4,
                                             .selected = Binding<int>::FromPointer(&g_band_sel), .width = 540,
                                             .height = kCtrlH});
      if (band.changed) action = Action::kBand;
      const auto view = pb.SegmentedControl({.id = HashId("ctl.view"), .options = kViewOptions, .option_count = 3,
                                             .selected = Binding<int>::FromPointer(&g_view_sel), .width = 320,
                                             .height = kCtrlH});
      if (view.changed) action = Action::kView;
      if (pb.Button({.id = HashId("ctl.peak"), .label = "Peak", .width = 92, .height = kCtrlH,
                     .variant = g_snap.peak_on ? mcui::kit::ButtonVariant::kPrimary : mcui::kit::ButtonVariant::kSecondary}).clicked)
        action = Action::kPeak;
      if (pb.Button({.id = HashId("ctl.pause"), .label = g_snap.paused ? "Resume" : "Pause", .width = 100, .height = kCtrlH,
                     .variant = g_snap.paused ? mcui::kit::ButtonVariant::kPrimary : mcui::kit::ButtonVariant::kSecondary}).clicked)
        action = Action::kPause;
      if (pb.Button({.id = HashId("ctl.clear"), .label = "Clear", .width = 88, .height = kCtrlH}).clicked)
        action = Action::kClear;
    });
  }
  if (Waiting()) {
    constexpr Rect card{340, 170, 600, 320};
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
    PageBuilder pb(Context(canvas, input, gesture, {kW - 24 - 132, 12, 132, 52}));
    if (pb.Button({.id = HashId("hdr.demo.end"), .label = "End demo", .width = 132, .height = 52}).clicked)
      action = Action::kDemoOff;
  }
  std::swap(g_hits, g_next_hits);
  return action;
}

void Handle(Action a) {
  spec::Lock();
  auto& m = spec::M();
  switch (a) {
    case Action::kNone: break;
    case Action::kBand:
      if (m.band != g_band_sel) {
        m.band = g_band_sel;
        g_cursor = -1;
        spec::ResetLocked();
      }
      break;
    case Action::kView:
      g_view = static_cast<spec::View>(g_view_sel);
      break;
    case Action::kPeak:
      m.peak_on = !m.peak_on;
      if (m.peak_on) memset(m.peak, 0, sizeof m.peak);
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
  }
  spec::Unlock();
  if (a == Action::kClear) Toast("Cleared history and peak hold", 1800);
  if (a != Action::kNone) g_redraw = true;
}

bool InPlot(Point p) {
  return p.x >= kPlotX && p.x < kPlotX + kPlotW && p.y >= kTraceY && p.y < kPlotBottom;
}

void SetCursorFrom(Point p) {
  g_cursor = std::clamp(p.x - kPlotX, 0, kPlotW - 1);
  g_redraw = true;
}

}  // namespace

bool Init() {
  const size_t px = static_cast<size_t>(kPlotW) * (kTraceH + kWfH + kBigH);
  auto* mem = static_cast<uint16_t*>(heap_caps_aligned_alloc(64, px * 2, MALLOC_CAP_SPIRAM));
  if (!mem) {
    ESP_LOGE(TAG, "no PSRAM for the plot surfaces");
    return false;
  }
  g_s.trace = mem;
  g_s.wf = mem + kPlotW * kTraceH;
  g_s.big = g_s.wf + kPlotW * kWfH;
  memset(mem, 0, px * 2);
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
  if (ev.type > InputEventType::kPointerUp) return;
  // The plot: touch sets a frequency cursor, drag moves it, a tap on it clears it.
  if (ev.type == InputEventType::kPointerDown && InPlot(ev.pos) && g_snap.has_data &&
      g_view != spec::View::kChannels) {
    g_plot_down = true;
    g_plot_moved = false;
    g_down_pos = ev.pos;
    g_down_near_cursor = g_cursor >= 0 && std::abs(ev.pos.x - kPlotX - g_cursor) < 24;
    if (!g_down_near_cursor) SetCursorFrom(ev.pos);
    return;
  }
  if (g_plot_down) {
    if (ev.type == InputEventType::kPointerMove) {
      if (std::abs(ev.pos.x - g_down_pos.x) > 10) g_plot_moved = true;
      if (g_plot_moved) SetCursorFrom(ev.pos);
    } else if (ev.type == InputEventType::kPointerUp) {
      g_plot_down = false;
      if (g_down_near_cursor && !g_plot_moved) {
        g_cursor = -1;
        g_redraw = true;
      }
    }
    return;
  }
  // Everything else goes to the kit widgets.
  GestureEvent gestures[2];
  const size_t n = g_gesture.ProcessPointer(ev, gestures, 2);
  g_state.BeginFrame(++g_frame);
  g_kit_state.BeginFrame(g_frame);
  Handle(BuildControls(nullptr, &ev, n ? &gestures[0] : nullptr));
  g_redraw = true;
}

void Update(uint32_t dt_ms, uint32_t) {
  g_redraw |= g_state.StepAll(dt_ms, g_theme.motion_spring);
  TakeSnap();
  if (g_snap.data_v != g_seen_data || g_snap.wf_v != g_seen_wf || g_snap.link_v != g_seen_link) g_redraw = true;
  if (g_snap.link != g_last_link) {
    if (g_snap.link == spec::Link::kConnected) {
      char msg[96];
      snprintf(msg, sizeof msg, "Connected: %s", g_snap.board);
      Toast(msg, 3000);
    } else if (g_last_link == spec::Link::kConnected) {
      Toast("Board unplugged", 3000);
      g_cursor = -1;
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
  c.FillRect(HashId("bg"), {0, 0, kW, kH}, g_theme.bg);

  // Refresh the plot surfaces that went stale.
  const uint32_t view_key = static_cast<uint32_t>(g_view);
  if (g_view == spec::View::kLive) {
    if (g_drawn_data != g_snap.data_v || g_drawn_view != view_key) DrawTrace();
    if (g_drawn_wf != g_snap.wf_v || g_drawn_view != view_key) DrawWaterfall();
    g_drawn_data = g_snap.data_v;
    g_drawn_wf = g_snap.wf_v;
  } else if (g_view == spec::View::kDensity) {
    const uint64_t now = spec::NowMs();
    if (g_drawn_view != view_key || (g_drawn_data != g_snap.data_v && now - g_last_density_ms >= 250)) {
      DrawDensity();
      g_drawn_data = g_snap.data_v;
      g_last_density_ms = now;
    } else if (g_drawn_data != g_snap.data_v) {
      g_redraw = true;  // come back for it
    }
  }
  g_drawn_view = view_key;

  DrawHeader(c);
  if (g_view == spec::View::kLive) DrawLive(c);
  else if (g_view == spec::View::kDensity) DrawDensityView(c);
  else DrawChannelsView(c);

  if (g_toast[0]) {
    const int w = TextW(g_toast, kFontBody) + 40;
    const Rect r{static_cast<int16_t>((kW - w) / 2), kTraceY + 16, static_cast<int16_t>(w), 44};
    c.RoundRect(HashId("toast.bg"), r, 22, Color::FromHex(0x202020, 235), 1, Color::FromHex(0x484848));
    Text(c, HashId("toast"), r.x + 20, r.y + 10, g_toast, kFontBody, kTextHi);
  }

  g_state.BeginFrame(++g_frame);
  g_kit_state.BeginFrame(g_frame);
  BuildControls(&c, nullptr, nullptr);
}

void AfterFrame() { g_arena_i ^= 1; }

void SetBand(int band) {
  g_band_sel = std::clamp(band, 0, spec::kBandCount - 1);
  Handle(Action::kBand);
}

void SetView(int view) {
  g_view_sel = std::clamp(view, 0, 2);
  Handle(Action::kView);
}

void SetDemo(bool on) { Handle(on ? Action::kDemoOn : Action::kDemoOff); }

void Tap(int16_t x, int16_t y) {
  const uint32_t t = static_cast<uint32_t>(spec::NowMs());
  OnInput({.type = InputEventType::kPointerDown, .timestamp_ms = t, .pos = {x, y}});
  OnInput({.type = InputEventType::kPointerUp, .timestamp_ms = t + 60, .pos = {x, y}});
}

}  // namespace ui
