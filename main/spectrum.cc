// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
//
// Spectrum maths, ported from esp32c5-spectrum-cardputer (main.c) with the plot widened from
// 320 to 1200 columns. Same noise-floor handling, averaging, waterfall, density and scorecard.
#include "spectrum.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "esp_heap_caps.h"
#include "esp_timer.h"

namespace spec {

const Band kBands[kBandCount] = {
    {"2.4 GHz", "2.4 GHz", 2402, 2482, 1, 13, 1, 1, 2407},
    {"5 GHz ch 36-64", "5G 36-64", 5170, 5330, 36, 64, 4, 4, 5000},
    {"5 GHz ch 100-144", "5G 100-144", 5490, 5730, 100, 144, 4, 4, 5000},
    {"5 GHz ch 149-165", "5G 149-165", 5735, 5855, 149, 165, 4, 4, 5000},
};

namespace {
Model g_model;
SemaphoreHandle_t g_lock;

inline float ToLin(uint8_t code) { return powf(10.0f, code / 20.0f); }
inline uint8_t ToCode(float lin) {
  const float c = lin > 0.0f ? 20.0f * log10f(lin) : 0.0f;
  return static_cast<uint8_t>(c < 0.0f ? 0 : c > 255.0f ? 255 : c + 0.5f);
}
inline uint8_t CodeToHeat(uint8_t code) {
  const float db = (static_cast<float>(code) - kFloorCode) / 2.0f;
  if (db <= 0.0f) return 0;
  const float v = db * 255.0f / kGreenDb;
  return v > 255.0f ? 255 : static_cast<uint8_t>(v);
}
}  // namespace

uint64_t NowMs() { return static_cast<uint64_t>(esp_timer_get_time() / 1000); }

Model& M() { return g_model; }

void Init() {
  g_lock = xSemaphoreCreateMutex();
  g_model.wf = static_cast<uint8_t*>(heap_caps_calloc(kWfRows * kCols, 1, MALLOC_CAP_SPIRAM));
  g_model.dens = static_cast<uint32_t*>(
      heap_caps_calloc(kCols * kLev, sizeof(uint32_t), MALLOC_CAP_SPIRAM));
  Lock();
  ResetLocked();
  Unlock();
}

void Lock() { xSemaphoreTake(g_lock, portMAX_DELAY); }
void Unlock() { xSemaphoreGive(g_lock); }

const Band& CurrentBand() { return kBands[g_model.band % kBandCount]; }

void ResetLocked() {
  Model& m = g_model;
  m.generation++;
  m.has_data = false;
  std::memset(m.col, 0, sizeof m.col);
  std::memset(m.shown, 0, sizeof m.shown);
  std::memset(m.peak, 0, sizeof m.peak);
  for (int x = 0; x < kCols; x++) {
    m.avg_lin[x] = -1.0f;
    m.row_sum[x] = 0.0f;
  }
  for (float& f : m.seg_floor) f = -1.0f;
  if (m.wf) std::memset(m.wf, 0, kWfRows * kCols);
  m.wf_head = 0;
  m.wf_rows = 0;
  m.wf_version++;
  m.row_n = 0;
  m.row_t0_ms = NowMs();
  if (m.dens) std::memset(m.dens, 0, kCols * kLev * sizeof(uint32_t));
  m.sweeps = 0;
  for (int i = 0; i < kMaxCh; i++) {
    m.ch_busy[i] = -1;
    m.ch_hot[i] = 0;
    m.ch_total[i] = 0;
  }
  m.data_version++;
}

float ColToMhz(const Band& b, int x) {
  return b.start + (x + 0.5f) * static_cast<float>(b.end - b.start) / kCols;
}

int MhzToCol(const Band& b, float mhz) {
  return static_cast<int>((mhz - b.start) * kCols / static_cast<float>(b.end - b.start));
}

unsigned NearestChannel(const Band& b, float mhz) {
  unsigned best = b.ch_first;
  float bd = 1e9f;
  for (unsigned ch = b.ch_first; ch <= b.ch_last; ch += b.ch_step) {
    const float d = fabsf(mhz - static_cast<float>(b.ch_base_mhz + 5 * ch));
    if (d < bd) {
      bd = d;
      best = ch;
    }
  }
  return best;
}

// The quietest channel, as the siblings choose it: on 2.4 GHz only 1, 6 and 11 count.
int BestQuietChannel(const Band& b, int* out_pct) {
  int best = -1, bp = 101, i = 0;
  for (unsigned ch = b.ch_first; ch <= b.ch_last && i < kMaxCh; ch += b.ch_step, i++) {
    if (g_model.ch_busy[i] < 0) continue;
    if (b.ch_base_mhz < 3000 && ch != 1 && ch != 6 && ch != 11) continue;
    if (g_model.ch_busy[i] < bp) {
      bp = g_model.ch_busy[i];
      best = static_cast<int>(ch);
    }
  }
  *out_pct = bp;
  return best;
}

// One capture at `centre` MHz (N codes, natural FFT order) into the columns it covers, each
// slice levelled against its own smoothed 15th-percentile noise floor so strong access points
// never leave steps at the slice seams.
void FoldSegmentLocked(const Band& b, unsigned k, unsigned centre, const uint8_t* codes) {
  Model& m = g_model;
  static uint8_t sh[kFftN];
  for (int i = 0; i < kFftN; i++) sh[i] = codes[(i + kFftN / 2) % kFftN];
  const int c = kFftN / 2;
  const uint8_t lo = sh[c - kDcMaskBins - 1], hi = sh[c + kDcMaskBins + 1];
  for (int i = c - kDcMaskBins; i <= c + kDcMaskBins; i++) sh[i] = static_cast<uint8_t>((lo + hi) / 2);

  const float mhz_per_bin = 80.0f / kFftN;
  const float mhz_per_col = static_cast<float>(b.end - b.start) / kCols;
  int x0 = -1, x1 = -1;
  for (int x = 0; x < kCols; x++) {
    const float f = b.start + (x + 0.5f) * mhz_per_col;
    const float off = f - static_cast<float>(centre);
    if (off < -kSegMhz / 2.0f || off >= kSegMhz / 2.0f) continue;
    const int b0 = c + static_cast<int>((off - mhz_per_col / 2.0f) / mhz_per_bin);
    int b1 = c + static_cast<int>((off + mhz_per_col / 2.0f) / mhz_per_bin);
    if (b1 < b0) b1 = b0;
    uint8_t mx = 0;
    for (int bb = b0; bb <= b1; bb++)
      if (bb >= 0 && bb < kFftN && sh[bb] > mx) mx = sh[bb];
    m.col[x] = mx;
    if (x0 < 0) x0 = x;
    x1 = x;
  }
  if (x0 < 0) return;

  static uint8_t sorted[kCols];
  const int n = x1 - x0 + 1;
  std::memcpy(sorted, &m.col[x0], n);
  std::nth_element(sorted, sorted + n * 15 / 100, sorted + n);
  const float now_fl = sorted[n * 15 / 100];
  float* fl = &m.seg_floor[k < kMaxSegs ? k : kMaxSegs - 1];
  *fl = (*fl < 0.0f) ? now_fl : (*fl * 0.85f + now_fl * 0.15f);
  for (int x = x0; x <= x1; x++) {
    const int v = static_cast<int>(m.col[x]) - static_cast<int>(*fl + 0.5f) + kFloorCode;
    m.col[x] = static_cast<uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v);
  }
}

void FinishSweepLocked(const Band& b) {
  Model& m = g_model;
  m.has_data = true;
  m.sweeps++;
  m.sweep_count_total++;
  for (int x = 0; x < kCols; x++) {
    if (m.col[x] > m.peak[x]) m.peak[x] = m.col[x];
    const float p = ToLin(m.col[x]);
    m.avg_lin[x] = (m.avg_lin[x] < 0.0f) ? p : (m.avg_lin[x] * 0.75f + p * 0.25f);
    m.shown[x] = ToCode(m.avg_lin[x]);
    m.row_sum[x] += p;
    int bin = static_cast<int>(floorf(DbOf(m.col[x]) + kPadDb));
    bin = std::clamp(bin, 0, kLev - 1);
    m.dens[x * kLev + bin]++;
  }
  m.row_n++;

  int idx = 0;
  for (unsigned ch = b.ch_first; ch <= b.ch_last && idx < kMaxCh; ch += b.ch_step, idx++) {
    const float cm = static_cast<float>(b.ch_base_mhz + 5 * ch);
    const int x0 = MhzToCol(b, cm - 10.0f), x1 = MhzToCol(b, cm + 10.0f);
    if (x0 < 0 || x1 > kCols) {
      m.ch_busy[idx] = -1;
      continue;
    }
    for (int x = x0; x < x1; x++) {
      m.ch_total[idx]++;
      if (DbOf(m.col[x]) >= kBusyDb) m.ch_hot[idx]++;
    }
    if (m.ch_total[idx] > 0) m.ch_busy[idx] = static_cast<int8_t>((m.ch_hot[idx] * 100ULL) / m.ch_total[idx]);
  }

  // A waterfall row every 500 ms: the mean power of the sweeps since the last row.
  const uint64_t t = NowMs();
  if (t - m.row_t0_ms >= 500 && m.row_n > 0) {
    m.wf_head = (m.wf_head + kWfRows - 1) % kWfRows;
    uint8_t* row = m.wf + m.wf_head * kCols;
    for (int x = 0; x < kCols; x++) {
      row[x] = CodeToHeat(ToCode(m.row_sum[x] / m.row_n));
      m.row_sum[x] = 0.0f;
    }
    m.row_n = 0;
    m.row_t0_ms = t;
    if (m.wf_rows < kWfRows) m.wf_rows++;
    m.wf_version++;
  }
  m.data_version++;
}

// ── Demo scene (same as the CardputerZero app's simulator) ──────────────────────────────────
namespace {
uint32_t s_rng = 0xC5A32026u;
float RandU01() {
  s_rng ^= s_rng << 13;
  s_rng ^= s_rng >> 17;
  s_rng ^= s_rng << 5;
  return static_cast<float>(s_rng & 0xFFFFFF) / static_cast<float>(0x1000000);
}
}  // namespace

void DemoSegment(unsigned centre, uint8_t* codes) {
  if (centre < 3000) {
    const bool burst1 = RandU01() < 0.65f, burst6 = RandU01() < 0.90f, burst11 = RandU01() < 0.08f;
    const float lvl1 = 17.0f + RandU01() * 5.0f, lvl6 = 25.0f + RandU01() * 6.0f,
                lvl11 = 9.0f + RandU01() * 3.0f;
    for (int shifted = 0; shifted < kFftN; shifted++) {
      const float f = centre + (shifted - kFftN / 2) * (80.0f / kFftN);
      float db = (RandU01() + RandU01() - 1.0f) * 2.0f;
      const auto hump = [&](bool on, float fc, float lvl, float jitter) {
        const float d = fabsf(f - fc);
        if (on && d < 10.5f) {
          const float shape = d < 8.5f ? 1.0f : (10.5f - d) / 2.0f;
          db += shape * (lvl + (RandU01() - 0.5f) * jitter);
        }
      };
      hump(burst1, 2412.0f, lvl1, 3.0f);
      hump(burst6, 2437.0f, lvl6, 3.0f);
      hump(burst11, 2462.0f, lvl11, 2.5f);
      const int code = std::clamp(kFloorCode + static_cast<int>(db * 2.0f), 40, 250);
      codes[(shifted + kFftN / 2) % kFftN] = static_cast<uint8_t>(code);
    }
    return;
  }
  for (int i = 0; i < kFftN; i++) {
    const int shifted = (i + kFftN / 2) % kFftN;
    const float f = centre + (shifted - kFftN / 2) * (80.0f / kFftN);
    float db = (RandU01() + RandU01() - 1.0f) * 2.2f;
    if (centre < 5400) {
      const float d38 = fabsf(f - 5190.0f);
      if (d38 < 20.0f) {
        const float shape = d38 < 17.5f ? 1.0f : (20.0f - d38) / 2.5f;
        if (RandU01() < 0.70f) db += shape * (22.0f + RandU01() * 6.0f);
      }
      const float d48 = fabsf(f - 5240.0f);
      if (d48 < 11.0f && RandU01() < 0.30f) db += (1.0f - d48 / 11.0f) * 16.0f;
    } else if (centre < 5732) {
      const float d100 = fabsf(f - 5500.0f);
      if (d100 < 11.0f && RandU01() < 0.45f) db += (1.0f - d100 / 11.0f) * 19.0f;
    } else {
      const float d149 = fabsf(f - 5745.0f);
      if (d149 < 11.0f && RandU01() < 0.75f) {
        const float shape = d149 < 8.5f ? 1.0f : (11.0f - d149) / 2.5f;
        db += shape * (21.0f + RandU01() * 6.0f);
      }
    }
    const int code = std::clamp(kFloorCode + static_cast<int>(db * 2.0f), 40, 250);
    codes[(shifted + kFftN / 2) % kFftN] = static_cast<uint8_t>(code);
  }
}

}  // namespace spec
