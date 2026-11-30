import argparse
import io
import itertools
import re
import struct
import tempfile
import zlib
from pathlib import Path

from bake_icon import CPP_KEYWORDS, PNG_CHANNELS, png_chunks, unfilter_row


MAX_DIMENSION = 32767
RESERVED_NAMES = frozenset("""
mcui std size_t ptrdiff_t nullptr_t max_align_t int8_t int16_t int32_t int64_t uint8_t
uint16_t uint32_t uint64_t intptr_t uintptr_t intmax_t uintmax_t NULL INT8_MIN INT8_MAX
INT16_MIN INT16_MAX INT32_MIN INT32_MAX INT64_MIN INT64_MAX UINT8_MAX UINT16_MAX UINT32_MAX
UINT64_MAX SIZE_MAX PTRDIFF_MIN PTRDIFF_MAX INTPTR_MIN INTPTR_MAX UINTPTR_MAX INTMAX_MIN
INTMAX_MAX UINTMAX_MAX
""".split())
PAM_TUPLES = {1: b"GRAYSCALE", 2: b"GRAYSCALE_ALPHA", 3: b"RGB", 4: b"RGB_ALPHA"}
PNM_WHITESPACE = b" \t\n\r\v\f"
PIXEL_FORMATS = {
    "rgb565": (2, "kRgb565"),
    "rgb565_swapped": (2, "kRgb565Swapped"),
    "argb8888": (4, "kArgb8888"),
}


def validate_name(name):
    if (not name.isascii() or not name.isidentifier() or name.startswith("_") or "__" in name
            or name in CPP_KEYWORDS or name in RESERVED_NAMES):
        raise argparse.ArgumentTypeError(f"invalid C++ identifier {name!r}")
    return name


def parse_background(value):
    if not re.fullmatch(r"[0-9a-fA-F]{6}", value):
        raise argparse.ArgumentTypeError("background must be 6 hexadecimal digits (RRGGBB)")
    return bytes.fromhex(value)


def validate_dimensions(width, height):
    if not (0 < width <= MAX_DIMENSION and 0 < height <= MAX_DIMENSION):
        raise ValueError("image width and height must be in 1..32767")


def to_rgba(samples, channels):
    if channels == 4:
        return samples
    count = len(samples) // channels
    rgba = bytearray(b"\xff") * (count * 4)
    red = samples[::channels]
    rgba[0::4] = red
    if channels == 3:
        rgba[1::4] = samples[1::3]
        rgba[2::4] = samples[2::3]
    else:
        rgba[1::4] = red
        rgba[2::4] = red
        if channels == 2:
            rgba[3::4] = samples[1::2]
    return rgba


def png_idat(chunks):
    payloads = []
    idat_ended = False
    for kind, payload in chunks:
        if kind == b"IHDR":
            raise ValueError("duplicate PNG IHDR")
        if kind == b"IDAT":
            if idat_ended:
                raise ValueError("PNG IDAT chunks must be consecutive")
            payloads.append(payload)
        elif payloads:
            idat_ended = True
    if not payloads:
        raise ValueError("missing PNG IDAT")
    return b"".join(payloads)


def read_png(source):
    chunks = png_chunks(source.read())
    kind, header = next(chunks)
    if kind != b"IHDR" or len(header) != 13:
        raise ValueError("PNG must start with a valid IHDR")
    width, height, depth, color, compression, filters, interlace = struct.unpack(">IIBBBBB", header)
    validate_dimensions(width, height)
    if depth != 8 or interlace != 0:
        raise ValueError("PNG must have 8-bit channels and no interlacing")
    if color not in PNG_CHANNELS or compression != 0 or filters != 0:
        raise ValueError("unsupported PNG color type, compression or filter method")
    channels = PNG_CHANNELS[color]
    stride = width * channels
    expected = height * (stride + 1)
    decoder = zlib.decompressobj()
    samples = decoder.decompress(png_idat(chunks), expected + 1)
    if len(samples) != expected or not decoder.eof or decoder.unused_data:
        raise ValueError("PNG IDAT does not contain the expected image data")

    rgba = bytearray()
    previous = bytearray(stride)
    for start in range(0, expected, stride + 1):
        row = bytearray(samples[start + 1:start + 1 + stride])
        unfilter_row(row, previous, channels, samples[start])
        rgba.extend(to_rgba(row, channels))
        previous = row
    return width, height, rgba


def pnm_integer(token, format_name):
    if not token.isdigit():
        raise ValueError(f"invalid {format_name} header integer {token!r}")
    return int(token)


def read_pam_header(source):
    if source.readline() not in (b"P7\n", b"P7\r\n"):
        raise ValueError("invalid PAM signature")
    fields = {}
    required = {b"WIDTH", b"HEIGHT", b"DEPTH", b"MAXVAL"}
    allowed = required | {b"TUPLTYPE"}
    for line in source:
        if not line.endswith(b"\n"):
            break
        words = line.partition(b"#")[0].split()
        if not words:
            continue
        if words == [b"ENDHDR"]:
            if required <= fields.keys():
                return fields
            raise ValueError("missing required PAM header fields")
        if len(words) != 2 or words[0] not in allowed or words[0] in fields:
            raise ValueError("invalid or duplicate PAM header field")
        fields[words[0]] = words[1]
    raise ValueError("missing PAM ENDHDR")


def read_pam(source):
    fields = read_pam_header(source)
    width, height, depth, maxval = (
        pnm_integer(fields[key], "PAM") for key in (b"WIDTH", b"HEIGHT", b"DEPTH", b"MAXVAL")
    )
    validate_dimensions(width, height)
    if maxval != 255 or depth not in PAM_TUPLES:
        raise ValueError("PAM requires MAXVAL 255 and DEPTH 1, 2, 3 or 4")
    if b"TUPLTYPE" in fields and fields[b"TUPLTYPE"] != PAM_TUPLES[depth]:
        raise ValueError("PAM TUPLTYPE does not match DEPTH")
    samples = source.read()
    if len(samples) != width * height * depth:
        raise ValueError("PAM raster length does not match WIDTH, HEIGHT and DEPTH")
    return width, height, to_rgba(samples, depth)


def ppm_token(data, position):
    while position < len(data):
        if data[position] in PNM_WHITESPACE:
            position += 1
        elif data[position] == ord("#"):
            end = data.find(b"\n", position)
            position = len(data) if end == -1 else end + 1
        else:
            break
    start = position
    while position < len(data) and data[position] not in PNM_WHITESPACE + b"#":
        position += 1
    return data[start:position], position


def read_ppm(source):
    data = source.read()
    if (not data.startswith(b"P6") or len(data) < 3
            or data[2] not in PNM_WHITESPACE + b"#"):
        raise ValueError("invalid PPM signature")
    width, position = ppm_token(data, 2)
    height, position = ppm_token(data, position)
    maxval, position = ppm_token(data, position)
    width = pnm_integer(width, "PPM")
    height = pnm_integer(height, "PPM")
    validate_dimensions(width, height)
    if pnm_integer(maxval, "PPM") != 255:
        raise ValueError("PPM requires MAXVAL 255")
    if position == len(data) or data[position] not in PNM_WHITESPACE:
        raise ValueError("PPM requires one whitespace byte after MAXVAL")
    samples = data[position + 1:]
    if len(samples) != width * height * 3:
        raise ValueError("PPM raster length does not match width and height")
    return width, height, to_rgba(samples, 3)


def encode_pixels(pixels, pixel_format, background):
    for red, green, blue, alpha in struct.iter_unpack("4B", pixels):
        if pixel_format == "argb8888":
            red = (red * alpha + 127) // 255
            green = (green * alpha + 127) // 255
            blue = (blue * alpha + 127) // 255
            yield (alpha << 24) | (red << 16) | (green << 8) | blue
            continue
        if alpha < 255:
            if background is None:
                raise ValueError("transparent pixels require --bg RRGGBB or "
                                 "--pixel-format argb8888")
            red, green, blue = (
                (channel * alpha + bg * (255 - alpha) + 127) // 255
                for channel, bg in zip((red, green, blue), background)
            )
        value = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
        if pixel_format == "rgb565_swapped":
            value = ((value << 8) | (value >> 8)) & 0xffff
        yield value


def make_header(name, width, height, pixels, pixel_format, background):
    bytes_per_pixel, cpp_format = PIXEL_FORMATS[pixel_format]
    digits = 2 * bytes_per_pixel
    values_per_line = (100 - 4) // (digits + 4)
    values = encode_pixels(pixels, pixel_format, background)
    header = io.StringIO()
    header.write('#pragma once\n\n#include <cstdint>\n\n'
                 '#include "mooncake_ui/render/surface.h"\n\n')
    header.write(f"inline constexpr uint{8 * bytes_per_pixel}_t {name}Data[] = {{\n")
    while line := ", ".join(f"0x{value:0{digits}x}"
                            for value in itertools.islice(values, values_per_line)):
        header.write(f"    {line},\n")
    header.write("};\n")
    header.write(f"inline constexpr mcui::render::SurfaceView {name}{{\n"
                 f"    {name}Data, {width}, {height}, {width * bytes_per_pixel}, "
                 f"mcui::render::PixelFormat::{cpp_format}}};\n")
    return header.getvalue()


def write_header(output, header):
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", newline="\n",
                                         dir=output.parent, delete=False) as stream:
            temporary = Path(stream.name)
            stream.write(header)
        temporary.replace(output)
        temporary = None
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def main():
    readers = {"png": read_png, "pam": read_pam, "ppm": read_ppm}
    parser = argparse.ArgumentParser(description="Bake an image into a C++ SurfaceView.")
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--input-format", choices=readers)
    parser.add_argument("--pixel-format", choices=PIXEL_FORMATS, default="rgb565")
    parser.add_argument("--name", type=validate_name, default="kBakedImage")
    parser.add_argument("--bg", type=parse_background)
    args = parser.parse_args()

    image_format = args.input_format or args.input.suffix[1:].lower()
    if image_format not in readers:
        parser.error("cannot infer input format, use --input-format png, pam or ppm")
    try:
        with args.input.open("rb") as source:
            width, height, pixels = readers[image_format](source)
        header = make_header(args.name, width, height, pixels, args.pixel_format, args.bg)
        write_header(args.output, header)
    except (OSError, ValueError, zlib.error) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
