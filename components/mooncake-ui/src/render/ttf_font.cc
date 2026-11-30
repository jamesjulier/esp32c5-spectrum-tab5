#include "mooncake_ui/render/ttf.h"

#if MCUI_RENDER_TTF

#include <algorithm>
#include <bit>
#include <climits>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <span>

#include "mooncake_ui/render/font.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "ttf_internal.h"

namespace mcui::render {
namespace {

struct ScratchArena {
  struct Block {
    Block* previous;
    std::size_t offset;
    bool freed;
  };

  TtfScratch scratch;
  Block* top = nullptr;
  std::size_t used = 0;
  std::size_t peak = 0;
  bool exhausted = false;

  void* Allocate(std::size_t bytes) {
    if (exhausted || bytes > scratch.size_bytes - used) {
      exhausted = true;
      return nullptr;
    }
    constexpr auto kAlignment = alignof(std::max_align_t);
    constexpr auto kHeader = (sizeof(Block) + kAlignment - 1) / kAlignment * kAlignment;
    void* position = static_cast<uint8_t*>(scratch.data) + used;
    std::size_t remaining = scratch.size_bytes - used;
    if (remaining < kHeader || std::align(kAlignment, kHeader, position, remaining) == nullptr ||
        bytes > remaining - kHeader) {
      exhausted = true;
      return nullptr;
    }
    top = std::construct_at(static_cast<Block*>(position), Block{top, used, false});
    used = scratch.size_bytes - remaining + kHeader + bytes;
    peak = std::max(peak, used);
    return static_cast<uint8_t*>(position) + kHeader;
  }

  void Release(void* memory) {
    if (memory == nullptr) {
      return;
    }
    constexpr auto kAlignment = alignof(std::max_align_t);
    constexpr auto kHeader = (sizeof(Block) + kAlignment - 1) / kAlignment * kAlignment;
    auto* block = reinterpret_cast<Block*>(static_cast<uint8_t*>(memory) - kHeader);
    block->freed = true;
    while (top != nullptr && top->freed) {
      used = top->offset;
      top = top->previous;
    }
  }
};

void* StbAllocate(std::size_t size, void* user) {
  return static_cast<ScratchArena*>(user)->Allocate(size);
}

void StbRelease(void* memory, void* user) { static_cast<ScratchArena*>(user)->Release(memory); }

}
}

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_EDGE_CHUNK_SIZE 16
#define STBTT_malloc(size, user) mcui::render::StbAllocate(size, user)
#define STBTT_free(memory, user) mcui::render::StbRelease(memory, user)
#define STBTT_assert(condition) ((void)0)
#include <stb_truetype.h>

namespace mcui::render {
namespace {

using Bytes = std::span<const uint8_t>;

constexpr int kMaxCompositeDepth = 32;
constexpr int kMaxOutlinePoints = 65536;

constexpr uint16_t U16(const uint8_t* data) {
  return static_cast<uint16_t>((unsigned{data[0]} << 8) | data[1]);
}

constexpr int16_t I16(const uint8_t* data) { return static_cast<int16_t>(U16(data)); }

constexpr uint32_t U32(const uint8_t* data) { return (uint32_t{U16(data)} << 16) | U16(data + 2); }

constexpr bool Has(Bytes bytes, std::size_t offset, std::size_t size) {
  return offset <= bytes.size() && size <= bytes.size() - offset;
}

constexpr Bytes Tail(Bytes bytes, std::size_t offset, std::size_t minimum = 0) {
  return Has(bytes, offset, minimum) ? bytes.subspan(offset) : Bytes{};
}

int Offset(Bytes table, const uint8_t* base) {
  return table.data() == nullptr ? 0 : static_cast<int>(table.data() - base);
}

struct Directory {
  Bytes font;
  Bytes entries;
  int offset = 0;

  bool Read(Bytes data) {
    font = data;
    if (!Has(data, 0, 12)) {
      return false;
    }
    if (std::memcmp(data.data(), "ttcf", 4) == 0) {
      const uint32_t count = U32(data.data() + 8);
      if (count == 0 || count > (data.size() - 12) / 4) {
        return false;
      }
      const uint32_t start = U32(data.data() + 12);
      if (!Has(data, start, 12)) {
        return false;
      }
      offset = static_cast<int>(start);
    }
    const auto header = data.subspan(offset, 12);
    if (U32(header.data()) != 0x00010000 && std::memcmp(header.data(), "true", 4) != 0) {
      return false;
    }
    const std::size_t bytes = std::size_t{U16(header.data() + 4)} * 16;
    if (!Has(data, offset + 12, bytes)) {
      return false;
    }
    entries = data.subspan(offset + 12, bytes);
    for (std::size_t i = 0; i < entries.size(); i += 16) {
      if (!Has(data, U32(entries.data() + i + 8), U32(entries.data() + i + 12))) {
        return false;
      }
    }
    return true;
  }

  static Directory Validated(Bytes font, int offset) {
    const auto count = U16(font.data() + offset + 4);
    return {font, font.subspan(offset + 12, std::size_t{count} * 16), offset};
  }

  Bytes Find(const char (&tag)[5]) const {
    for (std::size_t i = 0; i < entries.size(); i += 16) {
      const auto* record = entries.data() + i;
      if (std::memcmp(record, tag, 4) == 0) {
        return font.subspan(U32(record + 8), U32(record + 12));
      }
    }
    return {};
  }
};

struct Contours {
  Bytes endpoints;
  Bytes flags;
  Bytes xs;
  Bytes ys;
  int points = 0;
};

int CoordinateBytes(uint8_t flags, bool y) {
  const int short_mask = y ? 4 : 2;
  return (flags & short_mask) != 0 ? 1 : (flags & (short_mask << 3)) != 0 ? 0 : 2;
}

bool ReadContours(Bytes glyph, int count, Contours& out) {
  const auto endpoint_bytes = static_cast<std::size_t>(count) * 2;
  auto header = Tail(glyph, 10, endpoint_bytes + 2);
  if (header.empty()) {
    return false;
  }
  const auto* endpoints = header.data();
  int end = -1;
  for (int i = 0; i < count; ++i) {
    const int next = U16(endpoints + i * 2);
    if (next <= end) {
      return false;
    }
    end = next;
  }
  auto data = Tail(header, endpoint_bytes + 2 + U16(endpoints + endpoint_bytes));
  if (data.empty()) {
    return false;
  }
  const int points = end + 1;
  std::size_t flag_bytes = 0;
  std::size_t x_bytes = 0;
  std::size_t y_bytes = 0;
  for (int i = 0; i < points;) {
    if (!Has(data, flag_bytes, 1)) {
      return false;
    }
    const uint8_t flag = data[flag_bytes++];
    int repetitions = 1;
    if ((flag & 8) != 0) {
      if (!Has(data, flag_bytes, 1)) {
        return false;
      }
      repetitions += data[flag_bytes++];
    }
    if (repetitions > points - i) {
      return false;
    }
    i += repetitions;
    x_bytes += CoordinateBytes(flag, false) * repetitions;
    y_bytes += CoordinateBytes(flag, true) * repetitions;
  }
  if (!Has(data, flag_bytes, x_bytes + y_bytes)) {
    return false;
  }
  out = {header.first(endpoint_bytes), data.first(flag_bytes), data.subspan(flag_bytes, x_bytes),
         data.subspan(flag_bytes + x_bytes, y_bytes), points};
  return true;
}

struct OutlinePoint {
  int x;
  int y;
  bool on_curve;
};

struct PointCursor {
  const uint8_t* flags;
  const uint8_t* xs;
  const uint8_t* ys;
  int left = 0;
  uint8_t flag = 0;
  int x = 0;
  int y = 0;

  static int Delta(const uint8_t*& raw, uint8_t flag, bool y) {
    const int bytes = CoordinateBytes(flag, y);
    if (bytes == 0) {
      return 0;
    }
    if (bytes == 1) {
      const int magnitude = *raw++;
      return (flag & (y ? 32 : 16)) != 0 ? magnitude : -magnitude;
    }
    const int delta = I16(raw);
    raw += 2;
    return delta;
  }

  OutlinePoint Next() {
    if (left == 0) {
      flag = *flags++;
      left = 1 + ((flag & 8) != 0 ? *flags++ : 0);
    }
    --left;
    x += Delta(xs, flag, false);
    y += Delta(ys, flag, true);
    return {x, y, (flag & 1) != 0};
  }
};

struct Component {
  uint16_t flags = 0;
  int glyph = 0;
  float a = 1;
  float b = 0;
  float c = 0;
  float d = 1;
  float x = 0;
  float y = 0;

  bool Read(Bytes& bytes) {
    if (bytes.size() < 4) {
      return false;
    }
    flags = U16(bytes.data());
    glyph = U16(bytes.data() + 2);
    const bool words = (flags & 1) != 0;
    const unsigned transforms = flags & 0xc8;
    const int transform_bytes = transforms == 0x80   ? 8
                                : transforms == 0x40 ? 4
                                : transforms == 8    ? 2
                                                     : 0;
    if ((flags & 2) == 0 || (transforms != 0 && transform_bytes == 0) ||
        (flags & 0x1800) == 0x1800 || !Has(bytes, 4, (words ? 4 : 2) + transform_bytes)) {
      return false;
    }
    x = words ? I16(bytes.data() + 4) : static_cast<int8_t>(bytes[4]);
    y = words ? I16(bytes.data() + 6) : static_cast<int8_t>(bytes[5]);
    bytes = bytes.subspan(words ? 8 : 6);
    if (transform_bytes != 0) {
      a = static_cast<float>(I16(bytes.data())) / 16384.0f;
      d = transform_bytes == 2
              ? a
              : static_cast<float>(I16(bytes.data() + transform_bytes - 2)) / 16384.0f;
      if (transform_bytes == 8) {
        b = static_cast<float>(I16(bytes.data() + 2)) / 16384.0f;
        c = static_cast<float>(I16(bytes.data() + 4)) / 16384.0f;
      }
      bytes = bytes.subspan(transform_bytes);
    }
    if ((flags & 0x800) != 0) {
      x *= std::sqrt(a * a + b * b);
      y *= std::sqrt(c * c + d * d);
    }
    return true;
  }
};

struct Outlines {
  Bytes loca;
  Bytes glyf;
  int count;
  int format;

  uint32_t Location(int i) const {
    return format == 0 ? uint32_t{U16(loca.data() + i * 2)} * 2 : U32(loca.data() + i * 4);
  }

  Bytes Glyph(int i) const {
    const auto first = Location(i);
    return glyf.subspan(first, Location(i + 1) - first);
  }

  bool ValidGlyph(int index, int depth, int& budget) const {
    if (index < 0 || index >= count || depth > kMaxCompositeDepth || --budget < 0) {
      return false;
    }
    const auto data = Glyph(index);
    if (data.empty()) {
      return true;
    }
    if (data.size() < 10 || I16(data.data() + 2) > I16(data.data() + 6) ||
        I16(data.data() + 4) > I16(data.data() + 8)) {
      return false;
    }
    const int contours = I16(data.data());
    if (contours == 0) {
      return true;
    }
    if (contours > 0) {
      Contours outline;
      if (!ReadContours(data, contours, outline) || outline.points > budget) {
        return false;
      }
      budget -= outline.points;
      PointCursor cursor{outline.flags.data(), outline.xs.data(), outline.ys.data()};
      for (int i = 0; i < outline.points; ++i) {
        const auto p = cursor.Next();
        if (p.x < INT16_MIN || p.x > INT16_MAX || p.y < INT16_MIN || p.y > INT16_MAX) {
          return false;
        }
      }
      return true;
    }
    if (contours != -1) {
      return false;
    }
    auto rest = data.subspan(10);
    bool has_instructions = false;
    for (;;) {
      Component child;
      if (!child.Read(rest) || !ValidGlyph(child.glyph, depth + 1, budget)) {
        return false;
      }
      has_instructions |= (child.flags & 0x100) != 0;
      if ((child.flags & 0x20) == 0) {
        return !has_instructions || (rest.size() >= 2 && U16(rest.data()) <= rest.size() - 2);
      }
    }
  }

  bool ValidTable() const {
    if (count <= 0 || (format != 0 && format != 1) ||
        loca.size() < static_cast<std::size_t>(count + 1) * (format == 0 ? 2 : 4)) {
      return false;
    }
    uint32_t previous = 0;
    for (int i = 0; i <= count; ++i) {
      const uint32_t offset = Location(i);
      if (offset < previous || offset > glyf.size()) {
        return false;
      }
      previous = offset;
    }
    return true;
  }
};

Bytes CmapSubtable(Bytes table) {
  if (table.size() < 4) {
    return {};
  }
  const int format = U16(table.data());
  if (format == 12 || format == 13) {
    if (table.size() < 16) {
      return {};
    }
    const auto size = U32(table.data() + 4);
    if (size < 16 || size > table.size() || U32(table.data() + 12) > (size - 16) / 12) {
      return {};
    }
    return table.first(size);
  }
  const int size = U16(table.data() + 2);
  if (size < 6 || static_cast<std::size_t>(size) > table.size()) {
    return {};
  }
  if (format == 4 && size >= 16) {
    const auto seg = U16(table.data() + 6);
    return seg != 0 && seg % 2 == 0 && size >= 16 + 4 * seg ? table.first(size) : Bytes{};
  }
  if (format == 0 && size >= 262) {
    return table.first(size);
  }
  if (format == 6 && size >= 10 && size >= 10 + 2 * U16(table.data() + 8)) {
    return table.first(size);
  }
  return {};
}

Bytes SelectCmap(Bytes cmap) {
  if (cmap.size() < 4 || U16(cmap.data()) != 0) {
    return {};
  }
  const auto count = U16(cmap.data() + 2);
  if (!Has(cmap, 4, 8u * count)) {
    return {};
  }
  Bytes best;
  int best_rank = 0;
  for (int i = 0; i < count; ++i) {
    const auto* record = cmap.data() + 4 + i * 8;
    const auto platform = U16(record);
    const int encoding = U16(record + 2);
    if (platform != 0 && !(platform == 3 && (encoding == 1 || encoding == 10))) {
      continue;
    }
    const auto subtable = CmapSubtable(Tail(cmap, U32(record + 4)));
    if (subtable.empty()) {
      continue;
    }
    const int format = U16(subtable.data());
    const int rank = format == 12 || format == 13 ? 3 : format == 4 ? 2 : 1;
    if (rank > best_rank) {
      best = subtable;
      best_rank = rank;
    }
  }
  return best;
}

uint32_t LookupCmap(Bytes table, uint32_t cp) {
  const auto* data = table.data();
  const int format = U16(data);
  if (format == 12 || format == 13) {
    uint32_t left = 0;
    uint32_t right = U32(data + 12);
    while (left < right) {
      const uint32_t middle = left + (right - left) / 2;
      const auto* group = data + 16 + middle * 12;
      const uint32_t start = U32(group);
      if (cp < start) {
        right = middle;
      } else if (cp > U32(group + 4)) {
        left = middle + 1;
      } else {
        const uint32_t glyph = U32(group + 8);
        return format == 13 || cp - start <= UINT32_MAX - glyph
                   ? glyph + (format == 12 ? cp - start : 0)
                   : 0;
      }
    }
    return 0;
  }
  if (cp > UINT16_MAX) {
    return 0;
  }
  if (format == 0) {
    return cp < 256 ? data[6 + cp] : 0;
  }
  if (format == 6) {
    const auto start = U16(data + 6);
    return cp >= start && cp - start < U16(data + 8) ? U16(data + 10 + (cp - start) * 2) : 0;
  }
  const unsigned segments = U16(data + 6) / 2;
  unsigned left = 0;
  unsigned right = segments;
  while (left < right) {
    const unsigned middle = left + (right - left) / 2;
    if (U16(data + 14 + middle * 2) < cp) {
      left = middle + 1;
    } else {
      right = middle;
    }
  }
  if (left == segments) {
    return 0;
  }
  const auto start = U16(data + 16 + (segments + left) * 2);
  if (cp < start) {
    return 0;
  }
  const int delta = I16(data + 16 + (2 * segments + left) * 2);
  const std::size_t range = 16 + (3 * segments + left) * 2;
  const auto glyph_offset = U16(data + range);
  if (glyph_offset == 0) {
    return static_cast<uint16_t>(cp + delta);
  }
  const auto offset = range + glyph_offset + (cp - start) * 2;
  if (!Has(table, offset, 2)) {
    return 0;
  }
  const auto glyph = U16(data + offset);
  return glyph != 0 ? static_cast<uint16_t>(glyph + delta) : 0;
}

int GlyphIndex(Bytes cmap, int count, uint32_t codepoint) {
  const auto glyph = LookupCmap(cmap, codepoint);
  return glyph < static_cast<uint32_t>(count) ? static_cast<int>(glyph) : 0;
}

uint32_t NextCodepoint(const char* utf8, std::size_t length, std::size_t& cursor) {
  const auto first_byte = static_cast<uint8_t>(utf8[cursor]);
  const auto codepoint = DecodeUtf8Next(utf8, length, cursor);
  return first_byte >= 0x80 && codepoint == '?' ? 0xfffd : codepoint;
}

int AdvanceWidth(const uint8_t* hhea, const uint8_t* hmtx, int glyph) {
  const int last_metric = U16(hhea + 34) - 1;
  return U16(hmtx + 4 * std::min(glyph, last_metric));
}

int NarrowMetric(double value) {
  return static_cast<int>(std::round(std::clamp(value, double{INT16_MIN}, double{INT16_MAX})));
}

int BitmapPen(double value) {
  constexpr int kPenLimit = INT_MAX / 4;
  return static_cast<int>(std::round(std::clamp(value, -double{kPenLimit}, double{kPenLimit})));
}

float FontScale(const uint8_t* hhea, float pixels) {
  return pixels / (I16(hhea + 4) - I16(hhea + 6));
}

int CoverageIndex(Bytes table, int glyph) {
  if (table.size() < 4) {
    return -1;
  }
  const auto* data = table.data();
  const int format = U16(data);
  const int count = U16(data + 2);
  const int stride = format == 1 ? 2 : format == 2 ? 6 : 0;
  if (stride == 0 || !Has(table, 4, count * stride)) {
    return -1;
  }
  int first = 0;
  int last = count;
  while (first < last) {
    const int index = first + (last - first) / 2;
    const auto* record = data + 4 + index * stride;
    if (glyph < U16(record)) {
      last = index;
    } else if (glyph > U16(record + (format == 1 ? 0 : 2))) {
      first = index + 1;
    } else {
      return format == 1 ? index : U16(record + 4) + glyph - U16(record);
    }
  }
  return -1;
}

int GlyphClass(Bytes table, int glyph) {
  if (table.size() < 4) {
    return -1;
  }
  const auto* data = table.data();
  const int format = U16(data);
  if (format == 1 && table.size() >= 6) {
    const int count = U16(data + 4);
    const int index = glyph - U16(data + 2);
    if (!Has(table, 6, count * 2)) {
      return -1;
    }
    return index >= 0 && index < count ? U16(data + 6 + index * 2) : 0;
  }
  const int count = U16(data + 2);
  if (format != 2 || !Has(table, 4, count * 6)) {
    return -1;
  }
  int first = 0;
  int last = count;
  while (first < last) {
    const int index = first + (last - first) / 2;
    const auto* record = data + 4 + index * 6;
    if (glyph < U16(record)) {
      last = index;
    } else if (glyph > U16(record + 2)) {
      first = index + 1;
    } else {
      return U16(record + 4);
    }
  }
  return 0;
}

bool PairAdjustment(Bytes table, int left, int right, int& adjustment) {
  if (table.size() < 10) {
    return false;
  }
  const auto* data = table.data();
  const int coverage = CoverageIndex(Tail(table, U16(data + 2)), left);
  const unsigned values = U16(data + 4);
  const unsigned more_values = U16(data + 6);
  if (coverage < 0 || (values & ~0xffu) != 0 || (more_values & ~0xffu) != 0) {
    return false;
  }
  const int stride = 2 * (std::popcount(values) + std::popcount(more_values));
  const int x_advance = 2 * std::popcount(values & 3u);
  if (U16(data) == 1) {
    const int count = U16(data + 8);
    if (coverage >= count || !Has(table, 10, count * 2)) {
      return false;
    }
    const auto pairs = Tail(table, U16(data + 10 + coverage * 2), 2);
    if (pairs.empty()) {
      return false;
    }
    const int pair_count = U16(pairs.data());
    const int pair_size = stride + 2;
    if (!Has(pairs, 2, pair_count * pair_size)) {
      return false;
    }
    int first = 0;
    int last = pair_count;
    while (first < last) {
      const int index = first + (last - first) / 2;
      const auto* pair = pairs.data() + 2 + index * pair_size;
      const int glyph = U16(pair);
      if (right < glyph) {
        last = index;
      } else if (right > glyph) {
        first = index + 1;
      } else {
        adjustment = (values & 4) != 0 ? I16(pair + 2 + x_advance) : 0;
        return true;
      }
    }
    return false;
  }
  if (U16(data) != 2 || table.size() < 16) {
    return false;
  }
  const int class1 = GlyphClass(Tail(table, U16(data + 8)), left);
  const int class2 = GlyphClass(Tail(table, U16(data + 10)), right);
  const int cols = U16(data + 14);
  if (class1 < 0 || class1 >= U16(data + 12) || class2 < 0 || class2 >= cols) {
    return false;
  }
  if (stride == 0) {
    adjustment = 0;
    return true;
  }
  const auto index = uint32_t{static_cast<unsigned>(class1)} * cols + class2;
  if (index >= (table.size() - 16) / stride) {
    return false;
  }
  adjustment = (values & 4) != 0 ? I16(data + 16 + index * stride + x_advance) : 0;
  return true;
}

bool GposAdjustment(Bytes table, int left, int right, int& result) {
  if (table.size() < 10 || U16(table.data()) != 1) {
    return false;
  }
  const auto list = Tail(table, U16(table.data() + 8), 2);
  if (list.empty() || !Has(list, 2, 2 * U16(list.data()))) {
    return false;
  }
  const int count = U16(list.data());
  for (int i = 0; i < count; ++i) {
    const auto lookup = Tail(list, U16(list.data() + 2 + i * 2), 6);
    if (lookup.empty()) {
      continue;
    }
    const int type = U16(lookup.data());
    const int sub_count = U16(lookup.data() + 4);
    if ((type != 2 && type != 9) || !Has(lookup, 6, 2 * sub_count)) {
      continue;
    }
    for (int j = 0; j < sub_count; ++j) {
      auto subtable = Tail(lookup, U16(lookup.data() + 6 + j * 2));
      if (type == 9) {
        if (subtable.size() < 8 || U16(subtable.data()) != 1 || U16(subtable.data() + 2) != 2) {
          continue;
        }
        subtable = Tail(subtable, U32(subtable.data() + 4));
      }
      if (PairAdjustment(subtable, left, right, result)) {
        return true;
      }
    }
  }
  return false;
}

int Kerning(Bytes kern, Bytes gpos, int left, int right) {
  if (left < 0) {
    return 0;
  }
  int adjustment = 0;
  if (GposAdjustment(gpos, left, right, adjustment)) {
    return adjustment;
  }
  if (kern.size() < 4 || U16(kern.data()) != 0) {
    return 0;
  }
  const int count = U16(kern.data() + 2);
  auto subtable = kern.subspan(4);
  const uint32_t key = (uint32_t{static_cast<unsigned>(left)} << 16) | right;
  for (int i = 0; i < count && subtable.size() >= 6; ++i) {
    const auto* data = subtable.data();
    const auto size = U16(data + 2);
    const auto coverage = U16(data + 4);
    if (size < 6 || size > subtable.size()) {
      break;
    }
    subtable = subtable.subspan(size);
    if ((coverage & ~8u) != 1 || size < 14 || U16(data + 6) > (size - 14) / 6) {
      continue;
    }
    int first = 0;
    int last = U16(data + 6);
    while (first < last) {
      const int index = first + (last - first) / 2;
      const auto* pair = data + 14 + index * 6;
      const auto this_key = U32(pair);
      if (key < this_key) {
        last = index;
      } else if (key > this_key) {
        first = index + 1;
      } else {
        adjustment = ((coverage & 8) != 0 ? 0 : adjustment) + I16(pair + 4);
        break;
      }
    }
  }
  return adjustment;
}

#if MCUI_RENDER_VECTOR
OutlinePoint Midpoint(OutlinePoint a, OutlinePoint b) {
  return {(a.x + b.x) >> 1, (a.y + b.y) >> 1, true};
}

PointF TransformPoint(const Matrix2D& matrix, OutlinePoint point) {
  return matrix.TransformPoint({static_cast<float>(point.x), static_cast<float>(point.y)});
}

bool EmitContour(PointCursor& cursor, int count, const Matrix2D& matrix, PathBuilder& out) {
  const OutlinePoint first = cursor.Next();
  OutlinePoint start = first;
  OutlinePoint control = first;
  bool has_control = false;
  const bool starts_off = !first.on_curve && count > 1;
  if (starts_off) {
    auto lookahead = cursor;
    const auto next = lookahead.Next();
    if (next.on_curve) {
      start = cursor.Next();
      --count;
    } else {
      start = Midpoint(first, next);
    }
  }
  const auto origin = TransformPoint(matrix, start);
  if (!out.MoveTo(origin.x, origin.y)) {
    return false;
  }
  for (int i = 1; i < count; ++i) {
    const auto point = cursor.Next();
    if (!point.on_curve && !has_control) {
      control = point;
      has_control = true;
      continue;
    }
    const auto end = TransformPoint(matrix, point.on_curve ? point : Midpoint(control, point));
    if (has_control) {
      const auto via = TransformPoint(matrix, control);
      if (!out.QuadTo(via.x, via.y, end.x, end.y)) {
        return false;
      }
    } else if (!out.LineTo(end.x, end.y)) {
      return false;
    }
    control = point;
    has_control = !point.on_curve;
  }
  if (starts_off || has_control) {
    if (starts_off && has_control) {
      const auto end = TransformPoint(matrix, Midpoint(control, first));
      const auto via = TransformPoint(matrix, control);
      if (!out.QuadTo(via.x, via.y, end.x, end.y)) {
        return false;
      }
    }
    const auto via = TransformPoint(matrix, starts_off ? first : control);
    if (!out.QuadTo(via.x, via.y, origin.x, origin.y)) {
      return false;
    }
  }
  return out.Close();
}

bool EmitOutline(const Outlines& outlines, int index, const Matrix2D& matrix, PathBuilder& out) {
  auto glyph = outlines.Glyph(index);
  if (glyph.empty()) {
    return true;
  }
  const int count = I16(glyph.data());
  if (count < 0) {
    glyph = glyph.subspan(10);
    for (;;) {
      Component child;
      if (!child.Read(glyph) ||
          !EmitOutline(
              outlines, child.glyph,
              Matrix2D::Multiply(matrix, {child.a, child.b, child.c, child.d, child.x, child.y}),
              out)) {
        return false;
      }
      if ((child.flags & 0x20) == 0) {
        return true;
      }
    }
  }
  if (count == 0) {
    return true;
  }
  Contours contours;
  if (!ReadContours(glyph, count, contours)) {
    return false;
  }
  PointCursor cursor{contours.flags.data(), contours.xs.data(), contours.ys.data()};
  int first = 0;
  for (int i = 0; i < count; ++i) {
    const int next = 1 + U16(contours.endpoints.data() + i * 2);
    if (!EmitContour(cursor, next - first, matrix, out)) {
      return false;
    }
    first = next;
  }
  return true;
}
#endif

}

namespace detail {

struct TtfAccess {
  static Outlines GetOutlines(const TtfFont& font) {
    const auto dir = Directory::Validated({font.data_, font.size_}, font.font_offset_);
    return {dir.Find("loca"), dir.Find("glyf"), font.num_glyphs_, font.index_to_loc_format_};
  }

  static stbtt_fontinfo Info(const TtfFont& font, void* user = nullptr) {
    stbtt_fontinfo info{};
    info.userdata = user;
    info.data = const_cast<uint8_t*>(font.data_);
    info.fontstart = font.font_offset_;
    info.numGlyphs = font.num_glyphs_;
    info.loca = font.loca_;
    info.head = font.head_;
    info.glyf = font.glyf_;
    info.hhea = font.hhea_;
    info.hmtx = font.hmtx_;
    info.kern = font.kern_;
    info.gpos = font.gpos_;
    info.index_map = font.index_map_;
    info.indexToLocFormat = font.index_to_loc_format_;
    return info;
  }
};

uint16_t QuantizeTtfSize(float size_px) {
  return static_cast<uint16_t>(std::lround(std::clamp(size_px * 4.0f, 1.0f, 65535.0f)));
}

TtfGlyphRun::TtfGlyphRun(const TtfFont& font, const char* utf8, std::size_t length, float size,
                         Point origin, uint8_t ellipsis_dots)
    : font_(font),
      utf8_(utf8),
      length_(length),
      ellipsis_dots_(ellipsis_dots),
      scale_(FontScale(font.data_ + font.hhea_, size)),
      origin_(origin),
      baseline_(BitmapPen(I16(font.data_ + font.hhea_ + 4) * double{scale_})) {
  const auto dir = Directory::Validated({font.data_, font.size_}, font.font_offset_);
  cmap_ = CmapSubtable({font.data_ + font.index_map_, font.size_ - font.index_map_});
  kern_ = dir.Find("kern");
  gpos_ = dir.Find("GPOS");
}

int TtfGlyphRun::Advance(uint32_t codepoint) {
  const int glyph = GlyphIndex(cmap_, font_.num_glyphs_, codepoint);
  pen_ += Kerning(kern_, gpos_, previous_, glyph);
  previous_ = glyph;
  const int x = BitmapPen(pen_ * double{scale_});
  pen_ += AdvanceWidth(font_.data_ + font_.hhea_, font_.data_ + font_.hmtx_, glyph);
  return x;
}

int TtfGlyphRun::Width() const { return std::max(0, BitmapPen(pen_ * double{scale_})); }

bool TtfGlyphRun::Next(TtfPlacement& out) {
  int glyph, x, y;
  if (!NextGlyph(glyph, x, y)) {
    return false;
  }
  MeasureGlyph(glyph, x, y, out);
  return true;
}

bool TtfGlyphRun::NextGlyph(int& glyph, int& x, int& y) {
  uint32_t codepoint = '.';
  if (cursor_ < length_) {
    codepoint = NextCodepoint(utf8_, length_, cursor_);
  } else if (ellipsis_dots_ != 0) {
    --ellipsis_dots_;
  } else {
    return false;
  }
  x = origin_.x + Advance(codepoint);
  y = origin_.y + baseline_;
  glyph = previous_;
  return true;
}

void TtfGlyphRun::MeasureGlyph(int glyph, int x, int y, TtfPlacement& out) const {
  const int advance = AdvanceWidth(font_.data_ + font_.hhea_, font_.data_ + font_.hmtx_, glyph);
  const int advance_px = NarrowMetric(advance * double{scale_});
  const auto outlines = TtfAccess::GetOutlines(font_);
  int budget = kMaxOutlinePoints;
  if (!outlines.ValidGlyph(glyph, 0, budget)) {
    out = {glyph, x, y, 0, 0, 0, 0, advance_px};
    return;
  }
  const auto info = TtfAccess::Info(font_);
  int left, top, right, bottom;
  stbtt_GetGlyphBitmapBox(&info, glyph, scale_, scale_, &left, &top, &right, &bottom);
  if (stbtt_IsGlyphEmpty(&info, glyph)) {
    right = left;
    bottom = top;
  }
  out = {glyph, x + left, y + top, right - left, bottom - top, left, top, advance_px};
}

bool RasterizeTtf(const TtfFont& font, TtfScratch scratch, uint8_t* pixels, int stride,
                  const TtfPlacement& placement, uint16_t size_px_x4, std::size_t& peak) {
  int budget = kMaxOutlinePoints;
  if (!font.Valid() || !TtfAccess::GetOutlines(font).ValidGlyph(placement.glyph, 0, budget)) {
    return false;
  }
  ScratchArena arena{scratch};
  const auto info = TtfAccess::Info(font, &arena);
  const float scale = stbtt_ScaleForPixelHeight(&info, size_px_x4 * 0.25f);
  for (int y = 0; y < placement.height; ++y) {
    std::memset(pixels + y * static_cast<std::size_t>(stride), 0, placement.width);
  }
  stbtt_MakeGlyphBitmap(&info, pixels, placement.width, placement.height, stride, scale, scale,
                        placement.glyph);
  peak = std::max(peak, arena.peak);
  return !arena.exhausted;
}

}

bool TtfFont::Init(const uint8_t* ttf_data, std::size_t ttf_size, uint32_t font_id,
                   uint32_t font_version) {
  *this = {};
  if (ttf_data == nullptr || ttf_size > INT32_MAX) {
    return false;
  }
  Directory dir;
  if (!dir.Read({ttf_data, ttf_size})) {
    return false;
  }
  const auto head = dir.Find("head");
  const auto hhea = dir.Find("hhea");
  const auto hmtx = dir.Find("hmtx");
  const auto maxp = dir.Find("maxp");
  const auto loca = dir.Find("loca");
  const auto glyf = dir.Find("glyf");
  const auto cmap = SelectCmap(dir.Find("cmap"));
  if (head.size() < 54 || U32(head.data() + 12) != 0x5f0f3cf5 || hhea.size() < 36 ||
      maxp.size() < 6 || cmap.empty() || glyf.data() == nullptr ||
      I16(hhea.data() + 4) <= I16(hhea.data() + 6)) {
    return false;
  }
  const int metric_count = U16(hhea.data() + 34);
  const int glyph_count = U16(maxp.data() + 4);
  const int format = I16(head.data() + 50);
  if (metric_count == 0 || metric_count > glyph_count ||
      hmtx.size() < static_cast<std::size_t>(2 * (glyph_count + metric_count)) ||
      !Outlines{loca, glyf, glyph_count, format}.ValidTable()) {
    return false;
  }
  data_ = ttf_data;
  size_ = ttf_size;
  font_id_ = font_id;
  font_version_ = font_version;
  font_offset_ = dir.offset;
  loca_ = Offset(loca, ttf_data);
  head_ = Offset(head, ttf_data);
  glyf_ = Offset(glyf, ttf_data);
  hhea_ = Offset(hhea, ttf_data);
  hmtx_ = Offset(hmtx, ttf_data);
  kern_ = Offset(dir.Find("kern"), ttf_data);
  gpos_ = Offset(dir.Find("GPOS"), ttf_data);
  index_map_ = Offset(cmap, ttf_data);
  index_to_loc_format_ = format;
  num_glyphs_ = glyph_count;
  valid_ = true;
  return true;
}

bool TtfFont::Valid() const { return valid_; }
uint32_t TtfFont::FontId() const { return font_id_; }
uint32_t TtfFont::FontVersion() const { return font_version_; }
const uint8_t* TtfFont::Data() const { return data_; }
std::size_t TtfFont::DataSize() const { return size_; }

TtfMetrics TtfFont::Metrics(float size_px) const {
  if (!Valid() || !std::isfinite(size_px) || size_px <= 0) {
    return {};
  }
  const auto* hhea = data_ + hhea_;
  const double scale = size_px / static_cast<double>(I16(hhea + 4) - I16(hhea + 6));
  const auto metric = [scale](int units) {
    return static_cast<int16_t>(NarrowMetric(units * scale));
  };
  const int ascent = I16(hhea + 4);
  const int descent = I16(hhea + 6);
  const int gap = I16(hhea + 8);
  return {metric(ascent), metric(descent), metric(gap), metric(ascent - descent + gap)};
}

float TtfFont::PixelHeightForEm(float em_px) const {
  if (!Valid() || !std::isfinite(em_px) || em_px <= 0.0f) {
    return 0.0f;
  }
  const uint16_t units_per_em = U16(data_ + head_ + 18);
  if (units_per_em == 0) {
    return 0.0f;
  }
  const auto* hhea = data_ + hhea_;
  const int height = I16(hhea + 4) - I16(hhea + 6);
  return static_cast<float>(double{em_px} * height / units_per_em);
}

int16_t TtfFont::MeasureTextWidth(const char* utf8, float size_px) const {
  if (!Valid() || utf8 == nullptr || !std::isfinite(size_px) || size_px <= 0) {
    return 0;
  }
  const auto dir = Directory::Validated({data_, size_}, font_offset_);
  const auto cmap = CmapSubtable({data_ + index_map_, size_ - index_map_});
  const auto kern = dir.Find("kern");
  const auto gpos = dir.Find("GPOS");
  const auto* hhea = data_ + hhea_;
  const auto* hmtx = data_ + hmtx_;
  const auto length = std::strlen(utf8);
  int64_t width = 0;
  int previous = -1;
  for (std::size_t cursor = 0; cursor < length;) {
    const int glyph = GlyphIndex(cmap, num_glyphs_, NextCodepoint(utf8, length, cursor));
    width += Kerning(kern, gpos, previous, glyph) + AdvanceWidth(hhea, hmtx, glyph);
    previous = glyph;
  }
  const double scale = size_px / static_cast<double>(I16(hhea + 4) - I16(hhea + 6));
  return NarrowMetric(std::max(0.0, width * scale));
}

#if MCUI_RENDER_VECTOR
bool TtfFont::BuildGlyphPath(uint32_t codepoint, float size_px, PathBuilder& out,
                             PointF origin) const {
  if (!Valid() || !std::isfinite(size_px) || size_px <= 0 || !std::isfinite(origin.x) ||
      !std::isfinite(origin.y)) {
    return false;
  }
  const auto cmap = CmapSubtable({data_ + index_map_, size_ - index_map_});
  const int glyph = GlyphIndex(cmap, num_glyphs_, codepoint);
  const auto outlines = detail::TtfAccess::GetOutlines(*this);
  int budget = kMaxOutlinePoints;
  if (!outlines.ValidGlyph(glyph, 0, budget)) {
    return false;
  }
  const float scale = FontScale(data_ + hhea_, size_px);
  const Matrix2D matrix{scale, 0, 0, -scale, origin.x, origin.y};
  auto pending = out;
  if (!EmitOutline(outlines, glyph, matrix, pending) || pending.VerbCount() == out.VerbCount()) {
    return false;
  }
  out = pending;
  return true;
}
#endif

TtfGlyphCache::TtfGlyphCache(TtfGlyphSlot* slots, std::size_t slot_capacity, uint8_t* atlas_bytes,
                             std::size_t atlas_bytes_capacity, uint16_t cell_width,
                             uint16_t cell_height)
    : slots_(slots),
      slot_capacity_(slot_capacity),
      atlas_bytes_(atlas_bytes),
      atlas_bytes_capacity_(atlas_bytes_capacity),
      cell_width_(cell_width),
      cell_height_(cell_height) {
  Clear();
}

bool TtfGlyphCache::Valid() const {
  const auto cell_size = std::size_t{cell_width_} * cell_height_;
  return slots_ != nullptr && slot_capacity_ > 0 && atlas_bytes_ != nullptr && cell_size > 0 &&
         slot_capacity_ <= atlas_bytes_capacity_ / cell_size;
}

void TtfGlyphCache::Clear() {
  if (Valid()) {
    std::fill_n(slots_, slot_capacity_, TtfGlyphSlot{});
  }
  frame_counter_ = 0;
  eviction_count_ = 0;
}

void TtfGlyphCache::BeginFrame() {
  if (Valid()) {
    ++frame_counter_;
    for (std::size_t i = 0; i < slot_capacity_; ++i) {
      slots_[i].pinned = false;
    }
  }
}

std::size_t TtfGlyphCache::SlotCapacity() const { return slot_capacity_; }
uint32_t TtfGlyphCache::EvictionCount() const { return eviction_count_; }
uint16_t TtfGlyphCache::CellWidth() const { return cell_width_; }
uint16_t TtfGlyphCache::CellHeight() const { return cell_height_; }

std::size_t TtfGlyphCache::UsedSlots() const {
  if (!Valid()) {
    return 0;
  }
  return std::count_if(slots_, slots_ + slot_capacity_,
                       [](const TtfGlyphSlot& slot) { return slot.occupied; });
}

std::size_t TtfGlyphCache::PinnedSlots() const {
  if (!Valid()) {
    return 0;
  }
  return std::count_if(slots_, slots_ + slot_capacity_,
                       [](const TtfGlyphSlot& slot) { return slot.pinned; });
}

const TtfGlyphSlot* TtfGlyphCache::Find(uint32_t font_id, uint32_t font_version,
                                        uint32_t glyph_index, uint16_t size_px_x4) const {
  if (!Valid()) {
    return nullptr;
  }
  for (std::size_t i = 0; i < slot_capacity_; ++i) {
    const auto& slot = slots_[i];
    if (slot.occupied && slot.font_id == font_id && slot.font_version == font_version &&
        slot.glyph_index == glyph_index && slot.size_px_x4 == size_px_x4) {
      return &slot;
    }
  }
  return nullptr;
}

const uint8_t* TtfGlyphCache::SlotPixels(std::size_t slot_index) const {
  return Valid() && slot_index < slot_capacity_
             ? atlas_bytes_ + slot_index * cell_width_ * cell_height_
             : nullptr;
}

void SoftwareRasterizer::SetTtfCache(TtfGlyphCache* cache, TtfScratch scratch) {
  ttf_cache_ = cache;
  ttf_scratch_ = scratch;
  last_ttf_scratch_peak_bytes_ = 0;
  last_ttf_dropped_glyphs_ = 0;
  last_ttf_diag_ = {};
}

std::size_t SoftwareRasterizer::LastTtfScratchPeakBytes() const {
  return last_ttf_scratch_peak_bytes_;
}

void SoftwareRasterizer::SetTtfOverflowPolicy(TtfOverflowPolicy policy) {
  ttf_overflow_policy_ = policy;
}

TtfOverflowPolicy SoftwareRasterizer::GetTtfOverflowPolicy() const { return ttf_overflow_policy_; }

uint32_t SoftwareRasterizer::LastTtfDroppedGlyphs() const { return last_ttf_dropped_glyphs_; }

const TtfPrepareDiag& SoftwareRasterizer::LastTtfDiag() const { return last_ttf_diag_; }

void SoftwareRasterizer::RecordMissingTtfResources(const DrawCmd& cmd) {
  last_ttf_diag_ = {.last_failure = TtfFailureReason::kMissingCacheOrScratch,
                    .size_px_x4 = cmd.payload.ttf_text.size_px_x4};
  if (ttf_cache_ != nullptr && ttf_cache_->Valid()) {
    last_ttf_diag_.cell_width = ttf_cache_->CellWidth();
    last_ttf_diag_.cell_height = ttf_cache_->CellHeight();
  }
}

bool SoftwareRasterizer::PrepareTtfText(const DrawCmd& cmd) {
  const auto& text = cmd.payload.ttf_text;
  if (ttf_cache_ == nullptr || !ttf_cache_->Valid() || !ttf_scratch_.Valid()) {
    RecordMissingTtfResources(cmd);
    return false;
  }
  auto& cache = *ttf_cache_;
  if (text.font == nullptr || !text.font->Valid() || text.size_px_x4 == 0 ||
      (text.utf8 == nullptr && text.text_len != 0) || text.ellipsis_dots > 3) {
    last_ttf_diag_ = {.last_failure = TtfFailureReason::kInvalidCommand,
                      .cell_width = cache.CellWidth(),
                      .cell_height = cache.CellHeight(),
                      .size_px_x4 = text.size_px_x4};
    return false;
  }
  const auto drop_glyph = [&](TtfFailureReason reason, const detail::TtfPlacement& glyph) {
    last_ttf_diag_ = {
        .last_failure = reason,
        .glyph_index = static_cast<uint32_t>(glyph.glyph),
        .glyph_width = static_cast<uint16_t>(std::clamp<int>(glyph.width, 0, UINT16_MAX)),
        .glyph_height = static_cast<uint16_t>(std::clamp<int>(glyph.height, 0, UINT16_MAX)),
        .cell_width = cache.CellWidth(),
        .cell_height = cache.CellHeight(),
        .size_px_x4 = text.size_px_x4,
    };
    ++last_ttf_dropped_glyphs_;
    return ttf_overflow_policy_ == TtfOverflowPolicy::kStrictFail;
  };
  detail::TtfGlyphRun run(*text.font, text.utf8, text.text_len, text.size_px_x4 * 0.25f,
                          text.origin, text.ellipsis_dots);
  int glyph_index, x, y;
  while (run.NextGlyph(glyph_index, x, y)) {
    const auto* match = cache.Find(text.font_id, text.font_version, glyph_index, text.size_px_x4);
    if (match != nullptr) {
      auto& slot = cache.slots_[match - cache.slots_];
      slot.pinned = true;
      slot.last_used_frame = cache.frame_counter_;
      continue;
    }
    detail::TtfPlacement glyph;
    run.MeasureGlyph(glyph_index, x, y, glyph);
    if (glyph.width <= 0 || glyph.height <= 0) {
      continue;
    }
    if (glyph.width > cache.CellWidth() || glyph.height > cache.CellHeight() ||
        glyph.x_off < INT16_MIN || glyph.x_off > INT16_MAX || glyph.y_off < INT16_MIN ||
        glyph.y_off > INT16_MAX ||
        int64_t{glyph.height - 1} * cache.CellWidth() + glyph.width > INT_MAX) {
      if (drop_glyph(TtfFailureReason::kGlyphExceedsCell, glyph)) {
        return false;
      }
      continue;
    }
    std::size_t choice = cache.slot_capacity_;
    uint32_t oldest_age = 0;
    for (std::size_t i = 0; i < cache.slot_capacity_; ++i) {
      const auto& slot = cache.slots_[i];
      if (!slot.occupied) {
        choice = i;
        break;
      }
      const uint32_t age = cache.frame_counter_ - slot.last_used_frame;
      if (!slot.pinned && (choice == cache.slot_capacity_ || age > oldest_age)) {
        oldest_age = age;
        choice = i;
      }
    }
    if (choice == cache.slot_capacity_) {
      if (drop_glyph(TtfFailureReason::kCacheSlotsExhausted, glyph)) {
        return false;
      }
      continue;
    }
    auto& slot = cache.slots_[choice];
    if (slot.occupied) {
      ++cache.eviction_count_;
      slot = {};
    }
    uint8_t* pixels = cache.atlas_bytes_ + choice * cache.CellWidth() * cache.CellHeight();
    if (!detail::RasterizeTtf(*text.font, ttf_scratch_, pixels, cache.CellWidth(), glyph,
                              text.size_px_x4, last_ttf_scratch_peak_bytes_)) {
      if (drop_glyph(TtfFailureReason::kScratchExhausted, glyph)) {
        return false;
      }
      continue;
    }
    slot = {text.font_id,
            text.font_version,
            static_cast<uint32_t>(glyph.glyph),
            text.size_px_x4,
            static_cast<uint16_t>(glyph.width),
            static_cast<uint16_t>(glyph.height),
            static_cast<int16_t>(glyph.x_off),
            static_cast<int16_t>(glyph.y_off),
            static_cast<int16_t>(glyph.advance),
            cache.frame_counter_,
            true,
            true};
  }
  return true;
}

}

#endif
