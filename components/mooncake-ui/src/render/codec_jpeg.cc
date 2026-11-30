#include "mooncake_ui/render/codecs.h"

#if MCUI_RENDER_CODEC_JPEG

#include <algorithm>
#include <memory>
#include <span>

#include "codec_internal.h"
#include "codec_stream.h"

namespace mcui::render {
namespace {

constexpr int kDctSize = 64;

struct JpegKernelState {
  int16_t* blocks;
  int16_t* quant;
  uint16_t flags;
  bool quarter;
};

#include <jpeg.inl>

constexpr int16_t kDefaultWidth = 320;
constexpr int kMaxMcuRows = 16;
constexpr int kMaxBlocks = 6;
constexpr int kFramePayloadBytes = 6 + 255 * 3;

using Bytes = std::span<const uint8_t>;

constexpr unsigned ReadBig16(const uint8_t* bytes) { return (unsigned{bytes[0]} << 8) | bytes[1]; }

struct HuffmanTable {
  Bytes counts;
  Bytes symbols;

  bool Read(Bytes& raw, bool is_ac) {
    if (raw.size() < 16) {
      return false;
    }
    int available_codes = 1;
    std::size_t count = 0;
    for (const auto n : raw.first(16)) {
      available_codes = available_codes * 2 - n;
      if (available_codes <= 0) {
        return false;
      }
      count += n;
    }
    if (count == 0 || count > 256 || count > raw.size() - 16) {
      return false;
    }
    for (const uint8_t symbol : raw.subspan(16, count)) {
      const int bits = symbol & 15;
      if (is_ac ? (bits > 10 || (bits == 0 && symbol != 0 && symbol != 0xf0)) : symbol > 11) {
        return false;
      }
    }
    counts = raw.first(16);
    symbols = raw.subspan(16, count);
    raw = raw.subspan(16 + count);
    return true;
  }
};

template <class Reader>
int EntropySymbol(Reader& reader, const HuffmanTable& table) {
  int code = 0;
  unsigned offset = 0;
  for (const uint8_t count : table.counts) {
    const int bit = reader.Bit();
    if (bit < 0) {
      return -1;
    }
    code = code * 2 + bit;
    if (code < count) {
      return table.symbols[offset + code];
    }
    code -= count;
    offset += count;
  }
  return -1;
}

template <class Reader>
bool EntropyValue(Reader& reader, int n, int& out) {
  int value = 0;
  for (int i = 0; i < n; ++i) {
    const int bit = reader.Bit();
    if (bit < 0) {
      return false;
    }
    value = value * 2 + bit;
  }
  out = n > 0 && value < (1 << (n - 1)) ? value - ((1 << n) - 1) : value;
  return true;
}

struct EntropyReader {
  Bytes bytes;
  unsigned bits = 0;
  unsigned buffer = 0;

  int Bit() {
    if (bits == 0) {
      if (bytes.empty()) {
        return -1;
      }
      buffer = bytes.front();
      const bool stuffed = buffer == 0xff;
      if (stuffed && (bytes.size() < 2 || bytes[1] != 0)) {
        return -1;
      }
      bytes = bytes.subspan(stuffed ? 2 : 1);
      bits = 8;
    }
    return (buffer >> --bits) & 1;
  }

  int NextMarker() {
    const unsigned mask = (1u << bits) - 1;
    if ((buffer & mask) != mask || bytes.size() < 2 || bytes.front() != 0xff) {
      return -1;
    }
    do {
      bytes = bytes.subspan(1);
    } while (!bytes.empty() && bytes.front() == 0xff);
    if (bytes.empty()) {
      return -1;
    }
    const int marker = bytes.front();
    bytes = bytes.subspan(1);
    bits = 0;
    return marker;
  }
};

struct JpegComponent {
  uint8_t id;
  uint8_t h;
  uint8_t v;
  uint8_t quant;
  uint8_t dc;
  uint8_t ac;
};

struct JpegState {
  EntropyReader entropy;
  HuffmanTable dc[2];
  HuffmanTable ac[2];
  JpegComponent components[3]{};
  uint8_t scan_order[3]{};
  uint8_t quant_mask = 0;
  int16_t quant[kDctSize * 4]{};
  int16_t blocks[kDctSize * kMaxBlocks]{};
  int predictors[3]{};
  int width = 0;
  int height = 0;
  int component_count = 0;
  int h_factor = 0;
  int v_factor = 0;
  unsigned restart_interval = 0;
  bool progressive = false;
  int dc_shift = 0;
};

CodecStatus ReadFrame(Bytes raw, int& width, int& height, int& component_count,
                     JpegComponent (&components)[3]) {
  if (raw.size() < 6 || component_count != 0 || raw.size() != 6u + raw[5] * 3u) {
    return CodecStatus::kInvalidData;
  }
  height = ReadBig16(raw.data() + 1);
  width = ReadBig16(raw.data() + 3);
  component_count = raw[5];
  if (width == 0 || height == 0 || component_count == 0) {
    return CodecStatus::kInvalidData;
  }
  if (raw[0] != 8 || (component_count != 1 && component_count != 3)) {
    return CodecStatus::kUnsupportedFormat;
  }
  for (int i = 0; i < component_count; ++i) {
    const auto* item = raw.data() + 6 + i * 3;
    const auto h = static_cast<uint8_t>(item[1] >> 4);
    const auto v = static_cast<uint8_t>(item[1] & 15);
    if (h == 0 || v == 0 || item[2] > 3) {
      return CodecStatus::kInvalidData;
    }
    for (int j = 0; j < i; ++j) {
      if (components[j].id == item[0]) {
        return CodecStatus::kInvalidData;
      }
    }
    if (component_count != 1 && (h > 2 || v > 2 || (i != 0 && (h != 1 || v != 1)))) {
      return CodecStatus::kUnsupportedFormat;
    }
    components[i] = {item[0], component_count == 1 ? uint8_t{1} : h,
                     component_count == 1 ? uint8_t{1} : v, item[2], 0, 0};
  }
  return CodecStatus::kOk;
}

CodecStatus ReadFrame(Bytes raw, JpegState& state) {
  const auto status =
      ReadFrame(raw, state.width, state.height, state.component_count, state.components);
  if (status == CodecStatus::kOk) {
    state.h_factor = state.components[0].h;
    state.v_factor = state.components[0].v;
  }
  return status;
}

CodecStatus ReadQuant(Bytes raw, JpegState& state) {
  if (raw.empty()) {
    return CodecStatus::kInvalidData;
  }
  while (!raw.empty()) {
    const uint8_t id = raw[0];
    if (id >= 0x10) {
      return CodecStatus::kUnsupportedFormat;
    }
    if (id > 3 || raw.size() < kDctSize + 1) {
      return CodecStatus::kInvalidData;
    }
    state.quant_mask |= 1u << id;
    for (int i = 0; i < kDctSize; ++i) {
      const unsigned value = raw[i + 1];
      if (value == 0) {
        return CodecStatus::kInvalidData;
      }
      const int idx = cZigZag2[i];
      state.quant[id * kDctSize + idx] = static_cast<int16_t>((value * iScaleBits[idx]) >> 12);
    }
    raw = raw.subspan(kDctSize + 1);
  }
  return CodecStatus::kOk;
}

CodecStatus ReadHuffman(Bytes raw, JpegState& state) {
  if (raw.empty()) {
    return CodecStatus::kInvalidData;
  }
  while (!raw.empty()) {
    const uint8_t id = raw.front();
    raw = raw.subspan(1);
    if ((id & ~0x11) != 0) {
      return CodecStatus::kUnsupportedFormat;
    }
    const bool is_ac = id >= 0x10;
    auto& table = is_ac ? state.ac[id & 1] : state.dc[id & 1];
    if (!table.Read(raw, is_ac)) {
      return CodecStatus::kInvalidData;
    }
  }
  return CodecStatus::kOk;
}

CodecStatus ReadScan(Bytes scan, JpegState& state) {
  if (scan.empty() || state.component_count == 0 || scan[0] == 0 ||
      scan.size() != 4u + scan[0] * 2u) {
    return CodecStatus::kInvalidData;
  }
  const int first = scan[scan.size() - 3];
  const int last = scan[scan.size() - 2];
  const int approximation = scan.back();
  if (scan[0] != state.component_count || first != 0 ||
      (state.progressive ? (last != 0 || approximation > 13)
                         : (last != 63 || approximation != 0))) {
    return CodecStatus::kUnsupportedFormat;
  }
  state.dc_shift = approximation;
  unsigned used = 0;
  for (int i = 0; i < state.component_count; ++i) {
    const uint8_t id = scan[1 + i * 2];
    const uint8_t selector = scan[2 + i * 2];
    int index = 0;
    while (index < state.component_count && state.components[index].id != id) {
      ++index;
    }
    if (index == state.component_count || ((used >> index) & 1u) != 0) {
      return CodecStatus::kInvalidData;
    }
    used |= 1u << index;
    auto& component = state.components[index];
    state.scan_order[i] = static_cast<uint8_t>(index);
    component.dc = selector >> 4;
    component.ac = selector & 15;
    if (component.dc > 1 || component.ac > 1 || state.dc[component.dc].symbols.empty() ||
        (!state.progressive && state.ac[component.ac].symbols.empty()) ||
        ((state.quant_mask >> component.quant) & 1) == 0) {
      return CodecStatus::kInvalidData;
    }
  }
  return CodecStatus::kOk;
}

CodecStatus ReadJpeg(Bytes raw, JpegState& state, JpegScale scale) {
  if (raw.size() < 4 || ReadBig16(raw.data()) != 0xffd8) {
    return CodecStatus::kInvalidData;
  }
  raw = raw.subspan(2);
  while (raw.size() >= 4 && raw.front() == 0xff) {
    while (raw.size() >= 2 && raw[1] == 0xff) {
      raw = raw.subspan(1);
    }
    if (raw.size() < 4) {
      break;
    }
    const uint8_t marker = raw[1];
    const auto length = ReadBig16(raw.data() + 2);
    if (marker < 0xc0 || length < 2 || length > raw.size() - 2) {
      return CodecStatus::kInvalidData;
    }
    const Bytes payload = raw.subspan(4, length - 2);
    raw = raw.subspan(length + 2);
    CodecStatus result = CodecStatus::kOk;
    switch (marker) {
      case 0xc0:
        result = ReadFrame(payload, state);
        break;
      case 0xc2:
        if (scale != JpegScale::kEighth) {
          return CodecStatus::kUnsupportedFormat;
        }
        state.progressive = true;
        result = ReadFrame(payload, state);
        break;
      case 0xc4:
        result = ReadHuffman(payload, state);
        break;
      case 0xdb:
        result = ReadQuant(payload, state);
        break;
      case 0xdd:
        if (payload.size() != 2) {
          return CodecStatus::kInvalidData;
        }
        state.restart_interval = ReadBig16(payload.data());
        break;
      case 0xda:
        state.entropy.bytes = raw;
        return ReadScan(payload, state);
      default:
        if ((marker < 0xd0) || marker == 0xcc) {
          return CodecStatus::kUnsupportedFormat;
        }
        if (marker < 0xe0 && marker != 0xfe) {
          return CodecStatus::kInvalidData;
        }
        break;
    }
    if (result != CodecStatus::kOk) {
      return result;
    }
  }
  return CodecStatus::kInvalidData;
}

template <class Reader>
bool DecodeBlock(JpegState& state, Reader& reader, int component, int block, JpegScale scale,
                 bool draw) {
  const auto& spec = state.components[component];
  auto* coeffs = state.blocks + block * kDctSize;
  int& predictor = state.predictors[component];
  const int magnitude = EntropySymbol(reader, state.dc[spec.dc]);
  int delta;
  if (magnitude < 0 || !EntropyValue(reader, magnitude, delta)) {
    return false;
  }
  predictor += delta;
  const int dc = predictor * (1 << state.dc_shift);
  if (dc < -2048 || dc > 2047) {
    return false;
  }
  uint16_t flags = 0;
  std::fill_n(coeffs, kDctSize, int16_t{0});
  coeffs[0] = static_cast<int16_t>(dc);
  for (int i = 1; !state.progressive && i < kDctSize;) {
    const int symbol = EntropySymbol(reader, state.ac[spec.ac]);
    if (symbol == 0) {
      break;
    }
    if (symbol < 0 || i + (symbol >> 4) >= kDctSize) {
      return false;
    }
    i += symbol >> 4;
    int value;
    if (!EntropyValue(reader, symbol & 15, value)) {
      return false;
    }
    const int idx = cZigZag2[i++];
    const int dequantized = value * state.quant[spec.quant * kDctSize + idx];
    if (dequantized < -32768 || dequantized > 32767) {
      return false;
    }
    coeffs[idx] = static_cast<int16_t>(value);
    if (value != 0) {
      flags |= static_cast<uint16_t>((1u << (idx & 7)) | (idx << 8));
    }
  }
  if (draw) {
    if (flags == 0 || scale == JpegScale::kEighth) {
      const int gray = std::clamp(128 + ((dc * state.quant[spec.quant * kDctSize]) >> 5), 0, 255);
      std::memset(coeffs, gray, kDctSize);
    } else {
      JpegKernelState image{state.blocks, state.quant, flags, scale == JpegScale::kQuarter};
      JPEGIDCT(&image, block * kDctSize, spec.quant);
    }
  }
  return true;
}

template <class Reader>
bool DecodeMcu(JpegState& state, Reader& reader, JpegScale scale, bool draw) {
  const int first[] = {0, state.h_factor * state.v_factor, state.h_factor * state.v_factor + 1};
  for (int i = 0; i < state.component_count; ++i) {
    const int component = state.scan_order[i];
    const int count = state.components[component].h * state.components[component].v;
    for (int j = 0; j < count; ++j) {
      if (!DecodeBlock(state, reader, component, first[component] + j, scale, draw)) {
        return false;
      }
    }
  }
  return true;
}

uint8_t Sample(const int16_t* blocks, int x, int y, int block_stride, JpegScale scale) {
  const int block_size = 8 >> static_cast<int>(scale);
  const auto* bytes = reinterpret_cast<const uint8_t*>(
      blocks + kDctSize * ((y / block_size) * block_stride + x / block_size));
  x %= block_size;
  y %= block_size;
  if (scale == JpegScale::kHalf) {
    const auto* row = bytes + y * 16 + x * 2;
    return static_cast<uint8_t>((row[0] + row[1] + row[8] + row[9] + 2) / 4);
  }
  return bytes[y * block_size + x];
}

Color SampleMcu(const JpegState& state, int x, int y, JpegScale scale) {
  const uint8_t luma = Sample(state.blocks, x, y, state.h_factor, scale);
  if (state.component_count == 1) {
    return {luma, luma, luma, 255};
  }
  const auto* chroma = state.blocks + kDctSize * state.h_factor * state.v_factor;
  const int tx = x / state.h_factor;
  const int ty = y / state.v_factor;
  const auto cb = Sample(chroma, tx, ty, 1, scale);
  const auto cr = Sample(chroma + kDctSize, tx, ty, 1, scale);
  uint32_t pixel;
  JPEGPixelRGB(&pixel, luma << 12, cb, cr);
  return {static_cast<uint8_t>(pixel), static_cast<uint8_t>(pixel >> 8),
          static_cast<uint8_t>(pixel >> 16), 255};
}

struct JpegOutput {
  const Surface* target = nullptr;
  PixelFormat format = PixelFormat::kRgb565;
  DecodeRowCallback callback = nullptr;
  void* user_data = nullptr;
};

void WriteMcu(const JpegState& state, const ImageInfo& info, JpegScale scale, JpegOutput output,
              uint8_t* rows, int left, int top, int width, int height) {
  const int bpp = BytesPerPixel(output.format);
  const int stride = info.width * bpp;
  for (int y = 0; y < height; ++y) {
    auto* dest = output.target == nullptr ? rows + y * stride : output.target->RowBytes(top + y);
    for (int x = 0; x < width; ++x) {
      detail::EncodePixel(dest + (left + x) * bpp, output.format, SampleMcu(state, x, y, scale), 0,
                          0, false);
    }
  }
}

bool FinishJpeg(EntropyReader& reader, bool progressive) {
  int marker = reader.NextMarker();
  if (!progressive) {
    return marker == 0xd9;
  }
  while (marker != 0xd9) {
    if (marker < 0xc0 || (marker >= 0xd0 && marker <= 0xd8) || reader.bytes.size() < 2) {
      return false;
    }
    const unsigned length = ReadBig16(reader.bytes.data());
    if (length < 2 || length > reader.bytes.size()) {
      return false;
    }
    reader.bytes = reader.bytes.subspan(length);
    if (marker != 0xda) {
      marker = reader.NextMarker();
      continue;
    }
    do {
      const auto* start = reader.bytes.data();
      const auto* next = std::find(start, start + reader.bytes.size(), uint8_t{0xff});
      reader.bytes = reader.bytes.subspan(static_cast<std::size_t>(next - start));
      marker = reader.NextMarker();
    } while (marker == 0 || (marker >= 0xd0 && marker <= 0xd7));
  }
  return true;
}

struct StreamEntropy {
  detail::BufferedStreamReader& reader;
  unsigned bits = 0;
  unsigned buffer = 0;

  int Bit() {
    if (bits == 0) {
      const int byte = reader.ReadByte(256);
      if (byte < 0 || (byte == 0xff && reader.ReadByte(256) != 0)) {
        return -1;
      }
      buffer = static_cast<unsigned>(byte);
      bits = 8;
    }
    return (buffer >> --bits) & 1;
  }

  int NextMarker() {
    const unsigned mask = (1u << bits) - 1;
    if ((buffer & mask) != mask || reader.ReadByte(256) != 0xff) {
      return -1;
    }
    return ReadMarkerCode();
  }

  int ReadMarkerCode() {
    bits = 0;
    int byte;
    do {
      byte = reader.ReadByte(256);
    } while (byte == 0xff);
    return byte;
  }
};

int SegmentLength(detail::BufferedStreamReader& reader) {
  uint8_t bytes[2];
  return reader.Read(bytes) ? static_cast<int>(ReadBig16(bytes)) - 2 : -1;
}

bool FinishJpeg(StreamEntropy& entropy, bool progressive) {
  auto& reader = entropy.reader;
  int marker = entropy.NextMarker();
  if (!progressive) {
    return marker == 0xd9;
  }
  while (marker != 0xd9) {
    if (marker < 0xc0 || (marker >= 0xd0 && marker <= 0xd8)) {
      return false;
    }
    const int length = SegmentLength(reader);
    if (length < 0 || !reader.Skip(length)) {
      return false;
    }
    if (marker != 0xda) {
      marker = entropy.NextMarker();
      continue;
    }
    do {
      int byte;
      do {
        byte = reader.ReadByte(256);
      } while (byte >= 0 && byte != 0xff);
      marker = byte < 0 ? -1 : entropy.ReadMarkerCode();
    } while (marker == 0 || (marker >= 0xd0 && marker <= 0xd7));
  }
  return true;
}

struct JpegStreamState {
  explicit JpegStreamState(ReadStream stream) : reader(stream) {}

  JpegState jpeg{};
  detail::BufferedStreamReader reader;
  uint8_t huffman[4][16 + 256];
  uint8_t frame[kFramePayloadBytes];
};

CodecStatus ReadStreamHuffman(JpegStreamState& state, int length) {
  auto& reader = state.reader;
  if (length == 0) {
    return CodecStatus::kInvalidData;
  }
  while (length != 0) {
    const int id = reader.ReadByte();
    if (id < 0) {
      return reader.Error();
    }
    if ((id & ~0x11) != 0) {
      return CodecStatus::kUnsupportedFormat;
    }
    const bool is_ac = id >= 0x10;
    auto& table = is_ac ? state.jpeg.ac[id & 1] : state.jpeg.dc[id & 1];
    auto* bytes = state.huffman[(is_ac ? 2 : 0) + (id & 1)];
    if (length < 17 || !reader.Read({bytes, 16})) {
      return reader.Error();
    }
    int count = 0;
    for (int i = 0; i < 16; ++i) {
      count += bytes[i];
    }
    if (count > 256 || count > length - 17 || !reader.Read({bytes + 16, std::size_t(count)})) {
      return reader.Error();
    }
    Bytes payload(bytes, 16 + count);
    if (!table.Read(payload, is_ac)) {
      return CodecStatus::kInvalidData;
    }
    length -= 17 + count;
  }
  return CodecStatus::kOk;
}

CodecStatus ReadStreamQuant(JpegStreamState& state, int length) {
  auto& reader = state.reader;
  if (length == 0) {
    return CodecStatus::kInvalidData;
  }
  while (length > 0) {
    uint8_t table[kDctSize + 1];
    const auto size = std::min<int>(length, sizeof(table));
    if (!reader.Read({table, static_cast<std::size_t>(size)})) {
      return reader.Error();
    }
    const auto status = ReadQuant({table, static_cast<std::size_t>(size)}, state.jpeg);
    if (status != CodecStatus::kOk) {
      return status;
    }
    length -= size;
  }
  return CodecStatus::kOk;
}

CodecStatus ReadStreamJpeg(JpegStreamState& state, StreamEntropy& entropy, JpegScale scale) {
  auto& reader = state.reader;
  auto& jpeg = state.jpeg;
  uint8_t signature[2];
  if (!reader.Read(signature) || ReadBig16(signature) != 0xffd8) {
    return reader.Error();
  }
  for (;;) {
    const int marker = entropy.NextMarker();
    const int length = marker >= 0xc0 ? SegmentLength(reader) : -1;
    if (length < 0) {
      return reader.Error();
    }

    CodecStatus status = CodecStatus::kOk;
    switch (marker) {
      case 0xc0:
      case 0xc2:
      case 0xda:
      case 0xdd: {
        if (length > static_cast<int>(sizeof(state.frame))) {
          return reader.Skip(length) ? CodecStatus::kInvalidData : reader.Error();
        }
        const auto payload = std::span<uint8_t>(state.frame).first(length);
        if (!reader.Read(payload)) {
          return reader.Error();
        }
        if (marker == 0xda) {
          return ReadScan(payload, jpeg);
        }
        if (marker == 0xdd) {
          if (length != 2) {
            return CodecStatus::kInvalidData;
          }
          jpeg.restart_interval = ReadBig16(payload.data());
          break;
        }
        if (marker == 0xc2) {
          if (scale != JpegScale::kEighth) {
            return CodecStatus::kUnsupportedFormat;
          }
          jpeg.progressive = true;
        }
        status = ReadFrame(payload, jpeg);
        break;
      }
      case 0xc4:
        status = ReadStreamHuffman(state, length);
        break;
      case 0xdb:
        status = ReadStreamQuant(state, length);
        break;
      default:
        if (!reader.Skip(length)) {
          return reader.Error();
        }
        if (marker < 0xd0 || marker == 0xcc) {
          return CodecStatus::kUnsupportedFormat;
        }
        if (marker < 0xe0 && marker != 0xfe) {
          return CodecStatus::kInvalidData;
        }
        break;
    }
    if (status != CodecStatus::kOk) {
      return status;
    }
  }
}

template <class Reader>
CodecStatus Decode(JpegState& state, Reader& reader, uint8_t* rows, const ImageInfo& info,
                   JpegScale scale, JpegOutput output) {
  const int mcu_width = (8 * state.h_factor) >> static_cast<int>(scale);
  const int mcu_height = (8 * state.v_factor) >> static_cast<int>(scale);
  const bool draw = output.target != nullptr || output.callback != nullptr;
  unsigned mcu_count = 0;
  unsigned restart = 0;
  for (int y = 0; y < info.height; y += mcu_height) {
    const int height = std::min<int>(mcu_height, info.height - y);
    for (int x = 0; x < info.width; x += mcu_width) {
      if (state.restart_interval != 0 && mcu_count == state.restart_interval) {
        if (reader.NextMarker() != 0xd0 + static_cast<int>(restart++ & 7)) {
          return CodecStatus::kInvalidData;
        }
        std::fill_n(state.predictors, state.component_count, 0);
        mcu_count = 0;
      }
      if (!DecodeMcu(state, reader, scale, draw)) {
        return CodecStatus::kInvalidData;
      }
      ++mcu_count;
      if (draw) {
        WriteMcu(state, info, scale, output, rows, x, y, std::min(mcu_width, info.width - x),
                 height);
      }
    }
    for (int i = 0; output.callback != nullptr && i < height; ++i) {
      if (!output.callback(y + i, rows + i * info.width * BytesPerPixel(output.format), info.width,
                           output.format, output.user_data)) {
        return CodecStatus::kOk;
      }
    }
  }
  return FinishJpeg(reader, state.progressive) ? CodecStatus::kOk : CodecStatus::kInvalidData;
}

CodecStatus ScaledInfo(int width, int height, int component_count, JpegScale scale,
                       ImageInfo& info) {
  const int divisor = 1 << static_cast<int>(scale);
  width = (width + divisor - 1) / divisor;
  height = (height + divisor - 1) / divisor;
  if (width > INT16_MAX || height > INT16_MAX) {
    return CodecStatus::kUnsupportedFormat;
  }
  info = {static_cast<int16_t>(width), static_cast<int16_t>(height),
          static_cast<uint8_t>(component_count), PixelFormat::kRgb565};
  return CodecStatus::kOk;
}

CodecStatus ProbeFrame(detail::BufferedStreamReader& reader, int length, JpegScale scale,
                       ImageInfo& out_info) {
  if (length < 6 || length > kFramePayloadBytes) {
    return CodecStatus::kInvalidData;
  }
  uint8_t frame[kFramePayloadBytes];
  const auto payload = std::span<uint8_t>(frame).first(length);
  if (!reader.Read(payload)) {
    return reader.Error();
  }
  int width = 0;
  int height = 0;
  int component_count = 0;
  JpegComponent components[3];
  const auto status = ReadFrame(payload, width, height, component_count, components);
  if (status != CodecStatus::kOk) {
    return status;
  }
  return ScaledInfo(width, height, component_count, scale, out_info);
}

CodecStatus DecodeImage(const uint8_t* data, std::size_t size, CodecScratch scratch,
                        JpegScale scale, JpegOutput output, ImageInfo* out_info = nullptr) {
  const auto source = detail::BufferRange(data, size);
  if (source.Empty() || size < 4 || ReadBig16(data) != 0xffd8) {
    return CodecStatus::kInvalidData;
  }
  if (scale > JpegScale::kEighth) {
    return CodecStatus::kInvalidConfig;
  }
  if (!scratch.Valid() || scratch.size_bytes < sizeof(JpegState) + alignof(JpegState) - 1) {
    return CodecStatus::kScratchExhausted;
  }
  const auto range = detail::BufferRange(scratch.data, scratch.size_bytes);
  if (range.Empty() || range.Overlaps(source) ||
      (output.target != nullptr && range.Overlaps(output.target->ByteSpan()))) {
    return CodecStatus::kInvalidConfig;
  }
  const auto capacity = scratch.size_bytes;
  auto* aligned =
      std::align(alignof(JpegState), sizeof(JpegState), scratch.data, scratch.size_bytes);
  auto& state = *std::construct_at(static_cast<JpegState*>(aligned));
  auto status = ReadJpeg({data, size}, state, scale);
  if (status != CodecStatus::kOk) {
    return status;
  }
  ImageInfo info;
  status = ScaledInfo(state.width, state.height, state.component_count, scale, info);
  if (status != CodecStatus::kOk) {
    return status;
  }
  if (capacity < JpegDecoderScratchBytes(info.width)) {
    return CodecStatus::kScratchExhausted;
  }
  if (output.target != nullptr && !detail::MatchesTarget(*output.target, info, source)) {
    return CodecStatus::kInvalidConfig;
  }
  status =
      Decode(state, state.entropy, reinterpret_cast<uint8_t*>(&state + 1), info, scale, output);
  if (status == CodecStatus::kOk && out_info != nullptr) {
    *out_info = info;
  }
  return status;
}

CodecStatus DecodeStreamImage(ReadStream stream, CodecScratch scratch, JpegScale scale,
                              JpegOutput output, ImageInfo* out_info = nullptr) {
  if (!stream.Valid() || scale > JpegScale::kEighth) {
    return CodecStatus::kInvalidConfig;
  }
  const auto capacity = scratch.size_bytes;
  if (!scratch.Valid() || capacity < sizeof(JpegStreamState) + alignof(JpegStreamState) - 1) {
    return CodecStatus::kScratchExhausted;
  }
  const auto range = detail::BufferRange(scratch.data, capacity);
  if (range.Empty() || (output.target != nullptr && range.Overlaps(output.target->ByteSpan()))) {
    return CodecStatus::kInvalidConfig;
  }
  auto* aligned = std::align(alignof(JpegStreamState), sizeof(JpegStreamState), scratch.data,
                             scratch.size_bytes);
  auto& state = *std::construct_at(static_cast<JpegStreamState*>(aligned), stream);
  StreamEntropy entropy{state.reader};
  auto status = ReadStreamJpeg(state, entropy, scale);
  if (status != CodecStatus::kOk) {
    return status;
  }
  ImageInfo info;
  const auto& jpeg = state.jpeg;
  status = ScaledInfo(jpeg.width, jpeg.height, jpeg.component_count, scale, info);
  if (status != CodecStatus::kOk) {
    return status;
  }
  if (capacity < JpegStreamDecoderScratchBytes(info.width)) {
    return CodecStatus::kScratchExhausted;
  }
  if (output.target != nullptr && !detail::MatchesTarget(*output.target, info, {})) {
    return CodecStatus::kInvalidConfig;
  }
  status = Decode(state.jpeg, entropy, reinterpret_cast<uint8_t*>(&state + 1), info, scale, output);
  if (status == CodecStatus::kInvalidData) {
    return state.reader.Error();
  }
  if (status == CodecStatus::kOk && out_info != nullptr) {
    *out_info = info;
  }
  return status;
}
}

CodecStatus ProbeJpegHeader(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                           JpegScale scale) {
  if (scale > JpegScale::kEighth) {
    return CodecStatus::kInvalidConfig;
  }
  if (detail::BufferRange(data, size).Empty()) {
    return CodecStatus::kInvalidData;
  }
  MemoryReadStream memory{data, size};
  return ProbeJpegHeader(memory.AsStream(false), out_info, scale);
}

CodecStatus ProbeJpegHeader(ReadStream stream, ImageInfo& out_info, JpegScale scale) {
  if (!stream.Valid() || scale > JpegScale::kEighth) {
    return CodecStatus::kInvalidConfig;
  }
  detail::BufferedStreamReader reader(stream);
  StreamEntropy entropy{reader};
  uint8_t signature[2];
  if (!reader.Read(signature) || ReadBig16(signature) != 0xffd8) {
    return reader.Error();
  }
  for (;;) {
    const int marker = entropy.NextMarker();
    if (marker == 0xda || marker == 0xd9) {
      return CodecStatus::kInvalidData;
    }
    const int length = marker >= 0xc0 ? SegmentLength(reader) : -1;
    if (length < 0) {
      return reader.Error();
    }
    if (marker == 0xc0 || marker == 0xc2) {
      if (marker == 0xc2 && scale != JpegScale::kEighth) {
        return CodecStatus::kUnsupportedFormat;
      }
      return ProbeFrame(reader, length, scale, out_info);
    }
    if (marker == 0xdd && length != 2) {
      return CodecStatus::kInvalidData;
    }
    if (!reader.Skip(length)) {
      return reader.Error();
    }
    switch (marker) {
      case 0xc4:
      case 0xdb:
      case 0xdd:
        break;
      default:
        if (marker < 0xd0) {
          return CodecStatus::kUnsupportedFormat;
        }
        if (marker < 0xe0) {
          return CodecStatus::kInvalidData;
        }
        break;
    }
  }
}

std::size_t JpegDecoderScratchBytes(int16_t max_width) {
  if (max_width < 0) {
    return 0;
  }
  const auto width = static_cast<std::size_t>(max_width == 0 ? kDefaultWidth : max_width);
  return alignof(JpegState) - 1 + sizeof(JpegState) + width * kMaxMcuRows * 4;
}

CodecStatus ProbeJpeg(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                      CodecScratch scratch, JpegScale scale) {
  return DecodeImage(data, size, scratch, scale, {}, &out_info);
}

CodecStatus DecodeJpegToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                                CodecScratch scratch, JpegScale scale) {
  return DecodeImage(data, size, scratch, scale, {.target = &target, .format = target.format});
}

CodecStatus DecodeJpegStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                             CodecScratch scratch, DecodeRowCallback cb, void* user_data,
                             JpegScale scale) {
  if (cb == nullptr || !detail::IsCodecFormat(row_format)) {
    return CodecStatus::kInvalidConfig;
  }
  return DecodeImage(data, size, scratch, scale,
                     {.format = row_format, .callback = cb, .user_data = user_data});
}

std::size_t JpegStreamDecoderScratchBytes(int16_t max_width) {
  if (max_width < 0) {
    return 0;
  }
  const auto width = static_cast<std::size_t>(max_width == 0 ? kDefaultWidth : max_width);
  return alignof(JpegStreamState) - 1 + sizeof(JpegStreamState) + width * kMaxMcuRows * 4;
}

CodecStatus ProbeJpeg(ReadStream stream, ImageInfo& out_info, CodecScratch scratch,
                      JpegScale scale) {
  return DecodeStreamImage(stream, scratch, scale, {}, &out_info);
}

CodecStatus DecodeJpegToSurface(ReadStream stream, const Surface& target, CodecScratch scratch,
                                JpegScale scale) {
  return DecodeStreamImage(stream, scratch, scale, {.target = &target, .format = target.format});
}

CodecStatus DecodeJpegStream(ReadStream stream, PixelFormat row_format, CodecScratch scratch,
                             DecodeRowCallback cb, void* user_data, JpegScale scale) {
  if (cb == nullptr || !detail::IsCodecFormat(row_format)) {
    return CodecStatus::kInvalidConfig;
  }
  return DecodeStreamImage(stream, scratch, scale,
                           {.format = row_format, .callback = cb, .user_data = user_data});
}
}

#endif
