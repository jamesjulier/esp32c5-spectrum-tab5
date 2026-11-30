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
    {"2.4 GHz", "2.4 GHz", 2402, 2482, 1, 13, 1, 2407},
    {"5 GHz ch 36-64", "5G 36-64", 5170, 5330, 36, 64, 4, 5000},
    {"5 GHz ch 100-144", "5G 100-144", 5490, 5730, 100, 144, 4, 5000},
    {"5 GHz ch 149-165", "5G 149-165", 5735, 5855, 149, 165, 4, 5000},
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

template <typename T>
T* Psram(size_t n) {
  return static_cast<T*>(heap_caps_calloc(n, sizeof(T), MALLOC_CAP_SPIRAM));
}

// The bins of a capture centred on `centre`, DC masked, in frequency order.
void Shift(const uint8_t* codes, uint8_t* sh) {
  for (int i = 0; i < kFftN; i++) sh[i] = codes[(i + kFftN / 2) % kFftN];
  const int c = kFftN / 2;
  const uint8_t lo = sh[c - kDcMaskBins - 1], hi = sh[c + kDcMaskBins + 1];
  for (int i = c - kDcMaskBins; i <= c + kDcMaskBins; i++) sh[i] = static_cast<uint8_t>((lo + hi) / 2);
}

// The FFT bin of a capture at `centre` that holds `mhz`, or -1 outside its central 32 MHz.
inline int BinOf(float mhz, unsigned centre) {
  const float off = mhz - static_cast<float>(centre);
  if (off < -kSegMhz / 2.0f || off >= kSegMhz / 2.0f) return -1;
  return kFftN / 2 + static_cast<int>(floorf(off / kBinMhz + 0.5f));
}

uint8_t Percentile15(uint8_t* v, int n) {
  std::nth_element(v, v + n * 15 / 100, v + n);
  return v[n * 15 / 100];
}
}  // namespace

uint64_t NowMs() { return static_cast<uint64_t>(esp_timer_get_time() / 1000); }

Model& M() { return g_model; }

void Init() {
  g_lock = xSemaphoreCreateMutex();
  Model& m = g_model;
  m.col = Psram<uint8_t>(kMaxBins);
  m.shown = Psram<uint8_t>(kMaxBins);
  m.peak = Psram<uint8_t>(kMaxBins);
  m.avg_lin = Psram<float>(kMaxBins);
  m.row_sum = Psram<float>(kMaxBins);
  m.wf = Psram<uint8_t>(static_cast<size_t>(kWfRows) * kMaxBins);
  m.dens = Psram<uint32_t>(static_cast<size_t>(kMaxBins) * kLev);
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
  memset(m.col, 0, kMaxBins);
  memset(m.shown, 0, kMaxBins);
  memset(m.peak, 0, kMaxBins);
  for (int x = 0; x < kMaxBins; x++) {
    m.avg_lin[x] = -1.0f;
    m.row_sum[x] = 0.0f;
  }
  for (float& f : m.seg_floor) f = -1.0f;
  memset(m.wf, 0, static_cast<size_t>(kWfRows) * kMaxBins);
  m.wf_head = 0;
  m.wf_rows = 0;
  m.wf_version++;
  m.row_n = 0;
  m.row_t0_ms = NowMs();
  memset(m.dens, 0, static_cast<size_t>(kMaxBins) * kLev * sizeof(uint32_t));
  m.sweeps = 0;
  for (int i = 0; i < kMaxCh; i++) {
    m.ch_busy[i] = -1;
    m.ch_hot[i] = 0;
    m.ch_total[i] = 0;
  }
  m.data_version++;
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
int BestQuietChannel(const Band& b, const int8_t* busy, int* out_pct) {
  int best = -1, bp = 101, i = 0;
  for (unsigned ch = b.ch_first; ch <= b.ch_last && i < kMaxCh; ch += b.ch_step, i++) {
    if (busy[i] < 0) continue;
    if (b.ch_base_mhz < 3000 && ch != 1 && ch != 6 && ch != 11) continue;
    if (busy[i] < bp) {
      bp = busy[i];
      best = static_cast<int>(ch);
    }
  }
  *out_pct = bp;
  return best;
}

// One capture at `centre` MHz (N codes, natural FFT order) into the bins of the band it
// covers, levelled against that slice's own smoothed 15th-percentile noise floor so strong
// access points never leave steps at the slice seams.
void FoldSegmentLocked(const Band& b, unsigned k, unsigned centre, const uint8_t* codes) {
  Model& m = g_model;
  static uint8_t sh[kFftN];
  static uint8_t tmp[kFftN];
  Shift(codes, sh);
  const int n_bins = BandBins(b);
  int x0 = -1, x1 = -1;
  for (int x = 0; x < n_bins; x++) {
    const int bin = BinOf(BinToMhz(b, x + 0.5f), centre);
    if (bin < 0) continue;
    m.col[x] = sh[bin];
    if (x0 < 0) x0 = x;
    x1 = x;
  }
  if (x0 < 0) return;
  const int n = x1 - x0 + 1;
  memcpy(tmp, &m.col[x0], n);
  const float now_fl = Percentile15(tmp, n);
  float* fl = &m.seg_floor[k < kMaxSegs ? k : kMaxSegs - 1];
  *fl = (*fl < 0.0f) ? now_fl : (*fl * 0.85f + now_fl * 0.15f);
  for (int x = x0; x <= x1; x++) {
    const int v = static_cast<int>(m.col[x]) - static_cast<int>(*fl + 0.5f) + kFloorCode;
    m.col[x] = static_cast<uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v);
  }
}

void FinishSweepLocked(const Band& b) {
  Model& m = g_model;
  const int n_bins = BandBins(b);
  m.has_data = true;
  m.sweeps++;
  m.sweep_count_total++;
  for (int x = 0; x < n_bins; x++) {
    if (m.col[x] > m.peak[x]) m.peak[x] = m.col[x];
    const float p = ToLin(m.col[x]);
    m.avg_lin[x] = (m.avg_lin[x] < 0.0f) ? p : (m.avg_lin[x] * 0.75f + p * 0.25f);
    m.shown[x] = ToCode(m.avg_lin[x]);
    m.row_sum[x] += p;
    const int bin = std::clamp(static_cast<int>(floorf(DbOf(m.col[x]) + kPadDb)), 0, kLev - 1);
    m.dens[x * kLev + bin]++;
  }
  m.row_n++;

  int idx = 0;
  for (unsigned ch = b.ch_first; ch <= b.ch_last && idx < kMaxCh; ch += b.ch_step, idx++) {
    const float cm = static_cast<float>(b.ch_base_mhz + 5 * ch);
    const int x0 = static_cast<int>(MhzToBin(b, cm - 10.0f)), x1 = static_cast<int>(MhzToBin(b, cm + 10.0f));
    if (x0 < 0 || x1 > n_bins) {
      m.ch_busy[idx] = -1;
      continue;
    }
    for (int x = x0; x < x1; x++) {
      m.ch_total[idx]++;
      if (DbOf(m.col[x]) >= kBusyDb) m.ch_hot[idx]++;
    }
    if (m.ch_total[idx] > 0) m.ch_busy[idx] = static_cast<int8_t>((m.ch_hot[idx] * 100ULL) / m.ch_total[idx]);
  }

  // The overview of this band, from this sweep: the strongest bin in each MHz.
  Overview& ov = m.ov[m.band % kBandCount];
  const int per = static_cast<int>(1.0f / kBinMhz + 0.5f);  // ~13 bins per MHz
  for (unsigned f = 0; f < b.end - b.start && f < sizeof ov.level; f++) {
    uint8_t mx = 0;
    const int x0 = static_cast<int>(f / kBinMhz);
    for (int x = x0; x < x0 + per && x < n_bins; x++) mx = std::max(mx, m.col[x]);
    ov.level[f] = std::max<uint8_t>(mx, 1);
  }
  ov.updated_ms = NowMs();
  ov.version++;

  // A waterfall row every 500 ms: the mean power of the sweeps since the last row.
  const uint64_t t = NowMs();
  if (t - m.row_t0_ms >= kWfRowMs && m.row_n > 0) {
    m.wf_head = (m.wf_head + kWfRows - 1) % kWfRows;
    uint8_t* row = m.wf + static_cast<size_t>(m.wf_head) * kMaxBins;
    for (int x = 0; x < n_bins; x++) {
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

void FoldOverviewLocked(int band, unsigned centre, const uint8_t* codes) {
  static uint8_t sh[kFftN], tmp[kFftN];
  const Band& b = kBands[band];
  Shift(codes, sh);
  const int lo = kFftN / 2 - static_cast<int>(kSegMhz / 2 / kBinMhz);
  const int hi = kFftN / 2 + static_cast<int>(kSegMhz / 2 / kBinMhz);
  memcpy(tmp, sh + lo, hi - lo);
  const int fl = Percentile15(tmp, hi - lo);
  Overview& ov = g_model.ov[band];
  for (int f = static_cast<int>(centre) - kSegMhz / 2; f < static_cast<int>(centre) + kSegMhz / 2; f++) {
    if (f < static_cast<int>(b.start) || f >= static_cast<int>(b.end)) continue;
    uint8_t mx = 0;
    for (float sub = 0; sub < 1.0f; sub += kBinMhz) {
      const int bin = BinOf(f + sub, centre);
      if (bin >= 0) mx = std::max(mx, sh[bin]);
    }
    const int v = std::clamp(static_cast<int>(mx) - fl + kFloorCode, 1, 255);
    ov.level[f - b.start] = static_cast<uint8_t>(v);
  }
  ov.updated_ms = NowMs();
  ov.version++;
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
