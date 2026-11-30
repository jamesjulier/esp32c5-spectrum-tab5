# Media decoder source licenses

| Distributed file | Upstream revision | License |
| --- | --- | --- |
| `stb/stb_truetype.h` | stb_truetype 1.28, `6b5799bae8a1fe3792691ef4b72ae26434c3e799` | MIT (dual-licensed upstream with Public Domain as an alternative) |
| `stb/LICENSE` | stb `6b5799bae8a1fe3792691ef4b72ae26434c3e799` | MIT / Public Domain |
| `pngdec/png.inl` | PNGdec 1.1.7, `7ef2a0924d01e521352ea000fe20926d0cc99c85` | Apache-2.0 |
| `pngdec/LICENSE` | PNGdec 1.1.7, `7ef2a0924d01e521352ea000fe20926d0cc99c85` | Apache-2.0 |
| `pngdec/adler32.c` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `pngdec/crc32.c` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `pngdec/crc32.h` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `pngdec/inffast.c` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `pngdec/inffast.h` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `pngdec/inffixed.h` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `pngdec/inflate.c` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `pngdec/inflate.h` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `pngdec/inftrees.c` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `pngdec/inftrees.h` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `pngdec/zconf.h` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `pngdec/zlib.h` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `pngdec/zutil.c` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `pngdec/zutil.h` | PNGdec `7ef2a0924d01e521352ea000fe20926d0cc99c85`, bundled zlib 1.2.11 | Zlib |
| `jpegdec/jpeg.inl` | JPEGDEC 1.8.5, `ff585f2fd2bdc2c5776a368aaae818071e1b60a5` | Apache-2.0 |
| `jpegdec/LICENSE` | JPEGDEC 1.8.5, `ff585f2fd2bdc2c5776a368aaae818071e1b60a5` | Apache-2.0 |
| `animatedgif/gif_lzw.inl` | AnimatedGIF `17a6a2eda4385c14f39ee51adfc89ab721150527` | Apache-2.0 |
| `animatedgif/LICENSE` | AnimatedGIF `17a6a2eda4385c14f39ee51adfc89ab721150527` | Apache-2.0 |

- [nothings/stb](https://github.com/nothings/stb/tree/6b5799bae8a1fe3792691ef4b72ae26434c3e799). The header introduces a configurable raster edge chunk size and defines the floating-point conversion of composite glyph coordinates before narrowing.
- [bitbank2/PNGdec](https://github.com/bitbank2/PNGdec/tree/7ef2a0924d01e521352ea000fe20926d0cc99c85). `png.inl` retains the scanline filter implementation and its filter enumeration from `src/PNGdec.h`. The bundled inflate sources use the notice in `zlib.h`. Local adaptations are marked in those files.
- [bitbank2/JPEGDEC](https://github.com/bitbank2/JPEGDEC/tree/ff585f2fd2bdc2c5776a368aaae818071e1b60a5). `jpeg.inl` retains the inverse DCT, quantizer constants, and YCbCr to RGB conversion used by the bounded memory adapter.
- [bitbank2/AnimatedGIF](https://github.com/bitbank2/AnimatedGIF/tree/17a6a2eda4385c14f39ee51adfc89ab721150527). The scalar dictionary and reverse expansion from `src/gif.inl` use bounded code input and checked RAW index output. GIF parsing, palette conversion, interlacing, and frame compositing are implemented in L1.
