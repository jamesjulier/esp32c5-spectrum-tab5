import argparse
import json
import struct
import zlib


PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
PNG_CHANNELS = {0: 1, 2: 3, 4: 2, 6: 4}
MAX_DIMENSION = 32767
CPP_KEYWORDS = frozenset("""
alignas alignof and and_eq asm auto bitand bitor bool break case catch char char8_t
char16_t char32_t class compl concept const consteval constexpr constinit const_cast continue
co_await co_return co_yield decltype default delete do double dynamic_cast else enum explicit
export extern false float for friend goto if inline int long mutable namespace new noexcept
not not_eq nullptr operator or or_eq private protected public register reinterpret_cast
requires return short signed sizeof static static_assert static_cast struct switch template
this thread_local throw true try typedef typeid typename union unsigned using virtual void
volatile wchar_t while xor xor_eq
""".split())


def validate_dimensions(width, height):
    if not (0 < width <= MAX_DIMENSION and 0 < height <= MAX_DIMENSION):
        raise ValueError("icon width and height must be in 1..32767")


def json_coverage(rows):
    if not isinstance(rows, list) or not rows or not isinstance(rows[0], (str, list)):
        raise ValueError("JSON rows must be a nonempty array of strings or integer arrays")
    width = len(rows[0])
    validate_dimensions(width, len(rows))
    levels = {digit: level * 17 for level, digit in enumerate("0123456789abcdef")}
    levels.update({".": 0, "#": 255})
    for row in rows:
        if not isinstance(row, (str, list)) or len(row) != width:
            raise ValueError("JSON rows must have the same width")
        if isinstance(row, str):
            try:
                yield bytes(levels[pixel] for pixel in row.lower())
            except KeyError as error:
                raise ValueError(f"invalid JSON coverage character {error.args[0]!r}") from None
        elif all(type(pixel) is int and 0 <= pixel <= 255 for pixel in row):
            yield bytes(row)
        else:
            raise ValueError("JSON coverage values must be integers in 0..255")


def read_json(source):
    document = json.load(source)
    if not isinstance(document, dict) or "rows" not in document:
        raise ValueError("JSON coverage must contain a rows array")
    return list(json_coverage(document["rows"]))


def png_chunks(data):
    if not data.startswith(PNG_SIGNATURE):
        raise ValueError("invalid PNG signature")
    position = len(PNG_SIGNATURE)
    while position + 12 <= len(data):
        length, kind = struct.unpack_from(">I4s", data, position)
        start = position + 8
        end = start + length
        if end + 4 > len(data):
            break
        payload = data[start:end]
        crc, = struct.unpack_from(">I", data, end)
        if zlib.crc32(payload, zlib.crc32(kind)) != crc:
            raise ValueError(f"invalid PNG CRC for {kind!r}")
        yield kind, payload
        position = end + 4
        if kind == b"IEND":
            if length or position != len(data):
                raise ValueError("invalid PNG IEND")
            return
    raise ValueError("truncated PNG or missing IEND")


def paeth(left, above, upper_left):
    prediction = left + above - upper_left
    left_error = abs(prediction - left)
    above_error = abs(prediction - above)
    corner_error = abs(prediction - upper_left)
    if left_error <= min(above_error, corner_error):
        return left
    return above if above_error <= corner_error else upper_left


def unfilter_row(row, previous, channels, kind):
    if kind > 4:
        raise ValueError(f"invalid PNG row filter {kind}")
    if kind == 0:
        return row
    for index, above in enumerate(previous):
        left = row[index - channels] if index >= channels else 0
        if kind == 1:
            prediction = left
        elif kind == 2:
            prediction = above
        elif kind == 3:
            prediction = (left + above) // 2
        else:
            upper_left = previous[index - channels] if index >= channels else 0
            prediction = paeth(left, above, upper_left)
        row[index] = (row[index] + prediction) & 255
    return row


def png_coverage(data, width, height, channels):
    stride = width * channels
    previous = bytearray(stride)
    for index in range(height):
        start = index * (stride + 1)
        row = unfilter_row(bytearray(data[start + 1:start + 1 + stride]), previous,
                           channels, data[start])
        if channels == 3:
            yield bytes((77 * row[x] + 150 * row[x + 1] + 29 * row[x + 2]) >> 8
                        for x in range(0, stride, 3))
        else:
            yield bytes(row[channels - 1::channels])
        previous = row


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
    expected = height * (width * channels + 1)
    compressed = b"".join(payload for kind, payload in chunks if kind == b"IDAT")
    decoder = zlib.decompressobj()
    pixels = decoder.decompress(compressed, expected + 1)
    if len(pixels) != expected or not decoder.eof or decoder.unused_data:
        raise ValueError("PNG IDAT does not contain the expected image data")
    return list(png_coverage(pixels, width, height, channels))


def pack(rows, bpp, invert):
    stride = (len(rows[0]) * bpp + 7) // 8
    packed = bytearray(stride * len(rows))
    pixels_per_byte = 8 // bpp
    for y, row in enumerate(rows):
        for x, value in enumerate(row):
            alpha = 255 - value if invert else value
            if bpp == 1:
                alpha = int(alpha >= 128)
            elif bpp == 4:
                alpha = (alpha + 8) // 17
            byte, lane = divmod(x, pixels_per_byte)
            packed[y * stride + byte] |= alpha << (8 - bpp * (lane + 1))
    return packed, stride


def validate_name(name):
    if (not name.isascii() or not name.isidentifier() or name.startswith("_") or "__" in name
            or name in CPP_KEYWORDS or name in {"mcui", "uint8_t"}):
        raise argparse.ArgumentTypeError(f"invalid C++ identifier {name!r}")
    return name


def write_header(output, name, rows, bpp, invert):
    packed, stride = pack(rows, bpp, invert)
    output.write('#pragma once\n\n#include "mooncake_ui/render/canvas.h"\n\n')
    output.write(f"inline constexpr uint8_t {name}Data[] = {{\n")
    for start in range(0, len(packed), 12):
        literals = ", ".join(f"0x{byte:02x}" for byte in packed[start:start + 12])
        output.write(f"    {literals},\n")
    output.write("};\n")
    output.write(f"inline constexpr mcui::render::AlphaMaskAsset {name}{{\n"
                 f"    {name}Data, {len(rows[0])}, {len(rows)}, {stride}, {bpp}}};\n")


def main():
    parser = argparse.ArgumentParser(description="Bake a coverage grid or PNG into a C++ icon.")
    parser.add_argument("input")
    parser.add_argument("output")
    parser.add_argument("--format", choices=("json", "png"))
    parser.add_argument("--bpp", type=int, choices=(1, 4, 8), default=4)
    parser.add_argument("--name", type=validate_name, default="kBakedIcon")
    parser.add_argument("--invert", action="store_true")
    args = parser.parse_args()

    image_format = args.format or args.input.rsplit(".", 1)[-1].lower()
    if image_format not in ("json", "png"):
        parser.error("cannot infer input format, use --format json or --format png")
    try:
        if image_format == "json":
            with open(args.input, encoding="utf-8") as source:
                rows = read_json(source)
        else:
            with open(args.input, "rb") as source:
                rows = read_png(source)
        with open(args.output, "w", encoding="utf-8", newline="\n") as output:
            write_header(output, args.name, rows, args.bpp, args.invert)
    except (OSError, ValueError, zlib.error) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
