// Copyright 2020 BitBank Software, Inc. All Rights Reserved.
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//    http://www.apache.org/licenses/LICENSE-2.0
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

// Adapted from DecodeLZW and GIFMakePels in src/gif.inl at
// 17a6a2eda4385c14f39ee51adfc89ab721150527. The scalar dictionary and reverse
// expansion now use bounded code input and checked RAW index output.

struct AnimatedGifLzw {
  static constexpr int kMaxCodeSize = 12;
  static constexpr int kCodeCount = 1 << kMaxCodeSize;
  static constexpr uint16_t kLinkEnd = 0xffff;

  uint16_t links[kCodeCount];
  uint8_t first[kCodeCount];
  uint8_t last[kCodeCount];
  uint8_t reverse[kCodeCount];

  template <class Output>
  bool MakePixels(int code, Output& output) {
    auto* end = reverse + kCodeCount;
    auto* pixels = end;
    for (auto link = static_cast<uint16_t>(code); link != kLinkEnd; link = links[link]) {
      if (pixels == reverse) {
        return false;
      }
      *--pixels = last[link];
    }
    return output.Write({pixels, static_cast<std::size_t>(end - pixels)});
  }

  template <class Input, class Output>
  bool Decode(int minimum_code_size, Input& input, Output& output) {
    const int clear = 1 << minimum_code_size;
    const int end = clear + 1;
    for (int i = 0; i < clear; ++i) {
      first[i] = last[i] = static_cast<uint8_t>(i);
      links[i] = kLinkEnd;
    }
    int code_size = minimum_code_size + 1;
    int next_code = end + 1;
    int old_code = -1;
    for (;;) {
      const int code = input.Code(code_size);
      if (code == clear) {
        code_size = minimum_code_size + 1;
        next_code = end + 1;
        old_code = -1;
        continue;
      }
      if (code == end) {
        return output.Finished();
      }
      if (code < 0 || code > next_code || (old_code < 0 && code >= clear) ||
          code >= kCodeCount) {
        return false;
      }
      if (old_code >= 0 && next_code < kCodeCount) {
        links[next_code] = static_cast<uint16_t>(old_code);
        first[next_code] = first[old_code];
        last[next_code] = code == next_code ? first[old_code] : first[code];
        ++next_code;
        if (next_code == (1 << code_size) && code_size < kMaxCodeSize) {
          ++code_size;
        }
      }
      if (!MakePixels(code, output)) {
        return false;
      }
      old_code = code;
    }
  }
};
