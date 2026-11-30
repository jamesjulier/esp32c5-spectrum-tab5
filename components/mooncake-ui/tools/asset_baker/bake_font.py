import argparse
import json
import re
from dataclasses import dataclass
from pathlib import Path


@dataclass
class Glyph:
    codepoint: int
    width: int
    height: int
    x_offset: int
    y_offset: int
    advance: int
    rows: list


def read_bdf(text):
    lines = iter(text.splitlines())
    ascent = descent = None
    box = None
    glyphs = []
    fields = {}
    for line in lines:
        parts = line.split()
        if not parts:
            continue
        key, *values = parts
        if key == "FONT_ASCENT":
            ascent = int(values[0])
        elif key == "FONT_DESCENT":
            descent = int(values[0])
        elif key == "FONTBOUNDINGBOX":
            box = [int(value) for value in values]
        elif key == "STARTCHAR":
            fields = {}
        elif key in ("ENCODING", "DWIDTH", "BBX"):
            fields[key] = [int(value) for value in values]
        elif key == "BITMAP":
            width, height, x_offset, y_from_baseline = fields["BBX"]
            if not 0 <= width <= 255 or not 0 <= height <= 255:
                raise ValueError("BDF glyph dimensions must fit in a byte")
            encoding = fields["ENCODING"]
            codepoint = encoding[-1] if encoding[0] == -1 else encoding[0]
            rows = []
            for _ in range(height):
                row = bytes.fromhex(next(lines))
                if len(row) != (width + 7) // 8:
                    raise ValueError("BDF bitmap row does not match BBX width")
                rows.append([15 if row[x // 8] & (128 >> (x % 8)) else 0 for x in range(width)])
            if next(lines).strip() != "ENDCHAR":
                raise ValueError("missing ENDCHAR after BDF bitmap")
            if codepoint != -1:
                glyphs.append(Glyph(codepoint, width, height, x_offset,
                                    -y_from_baseline - height, fields["DWIDTH"][0], rows))
    if ascent is None or descent is None:
        if box is None:
            raise ValueError("BDF requires FONT_ASCENT and FONT_DESCENT or FONTBOUNDINGBOX")
        ascent = max(0, box[1] + box[3]) if ascent is None else ascent
        descent = max(0, -box[3]) if descent is None else descent
    return ascent + descent, ascent, glyphs


def read_bitmap(text):
    font = json.loads(text)
    glyphs = []
    for item in font["glyphs"]:
        rows = [[15 if pixel == "#" else 0 if pixel == "." else int(pixel, 16)
                 for pixel in row] for row in item["rows"]]
        width = len(rows[0]) if rows else 0
        if any(len(row) != width for row in rows):
            raise ValueError("bitmap rows must have equal width")
        codepoint = item["codepoint"]
        if isinstance(codepoint, str):
            codepoint = ord(codepoint)
        glyphs.append(Glyph(codepoint, width, len(rows), item.get("x_offset", 0),
                            item.get("y_offset", 0), item["advance"], rows))
    return font["line_height"], font["baseline"], glyphs


def parse_charset(charset):
    codepoints = set()
    for item in charset.split(","):
        match = re.fullmatch(r"\s*(U\+[0-9A-Fa-f]+|[0-9]+)"
                             r"(?:\s*-\s*(U\+[0-9A-Fa-f]+|[0-9]+))?\s*", item)
        if match is None:
            raise ValueError("--charset expects comma-separated codepoints or ranges (e.g. 32-126)")
        first, last = match.groups()
        first, last = (int(value[2:], 16) if value.startswith("U+") else int(value)
                       for value in (first, last or first))
        if not 0 <= first <= last <= 0x10FFFF or (first <= 0xDFFF and last >= 0xD800):
            raise ValueError("--charset ranges must contain only Unicode scalar values")
        if last - first + 1 > 65535:
            raise ValueError("--charset may contain at most 65535 glyphs")
        codepoints.update(range(first, last + 1))
        if len(codepoints) > 65535:
            raise ValueError("--charset may contain at most 65535 glyphs")
    return sorted(codepoints)


def rasterize_font(font, codepoints):
    ascent, descent = font.getmetrics()
    glyphs = []
    for codepoint in codepoints:
        char = chr(codepoint)
        mask, (x_offset, y_offset) = font.getmask2(char, mode="L", anchor="ls")
        advance = int(font.getlength(char) + 0.5)
        bounds = mask.getbbox()
        if bounds is None:
            glyphs.append(Glyph(codepoint, 0, 0, 0, 0, advance, []))
            continue
        left, top, right, bottom = bounds
        width = mask.size[0]
        pixels = bytes(mask)
        rows = [[(pixel + 8) // 17 for pixel in pixels[y * width + left:y * width + right]]
                for y in range(top, bottom)]
        glyphs.append(Glyph(codepoint, right - left, bottom - top,
                            x_offset + left, y_offset + top, advance, rows))
    return ascent + descent, ascent, glyphs


def read_truetype(path, size, charset):
    codepoints = parse_charset(charset)
    try:
        from PIL import ImageFont
        font = ImageFont.truetype(str(path), size, layout_engine=ImageFont.Layout.BASIC)
    except ImportError as error:
        raise ValueError("TTF/OTF baking requires Pillow. Install it with: python -m pip install "
                         "pillow") from error
    return rasterize_font(font, codepoints)


def pack_glyph(glyph, bpp):
    pixels_per_byte = 8 // bpp
    for row in glyph.rows:
        for offset in range(0, len(row), pixels_per_byte):
            value = 0
            for index, coverage in enumerate(row[offset:offset + pixels_per_byte]):
                pixel = int(coverage >= 8) if bpp == 1 else coverage
                value |= pixel << (8 - bpp * (index + 1))
            yield value


def generate(name, bpp, line_height, baseline, glyphs):
    if not 1 <= line_height <= 255 or not 0 <= baseline <= 255:
        raise ValueError("line_height and baseline must fit in a byte, with positive line_height")
    if not 1 <= len(glyphs) <= 65535:
        raise ValueError("font must contain between 1 and 65535 glyphs")
    lines = ["#pragma once", "", '#include "mooncake_ui/render/font.h"', "",
             f"inline constexpr mcui::render::Glyph {name}Glyphs[] = {{"]
    bitmap = bytearray()
    previous = -1
    for glyph in sorted(glyphs, key=lambda item: item.codepoint):
        if not previous < glyph.codepoint <= 0x10FFFF or 0xD800 <= glyph.codepoint <= 0xDFFF:
            raise ValueError("glyph codepoints must be unique Unicode scalar values")
        previous = glyph.codepoint
        if not all(0 <= value <= 255 for value in (glyph.width, glyph.height, glyph.advance)):
            raise ValueError("glyph dimensions and advance must fit in a byte")
        if not all(-128 <= value <= 127 for value in (glyph.x_offset, glyph.y_offset)):
            raise ValueError("glyph offsets must fit in a signed byte")
        lines.append(f"    {{0x{glyph.codepoint:04x}, {glyph.width}, {glyph.height}, "
                     f"{glyph.x_offset}, {glyph.y_offset}, {glyph.advance}, {len(bitmap)}}},")
        bitmap.extend(pack_glyph(glyph, bpp))
    data = bitmap or bytes(1)
    lines.extend(("};", "", f"inline constexpr uint8_t {name}Bitmap[] = {{"))
    for offset in range(0, len(data), 12):
        lines.append("    " + ", ".join(f"0x{byte:02x}" for byte in data[offset:offset + 12]) + ",")
    lines.extend(("};", "", f"inline constexpr mcui::render::BitmapFont {name}{{",
                  f"    {line_height}, {baseline}, mcui::render::FontBpp::k{bpp}Bit,",
                  f"    {name}Glyphs, {len(glyphs)}, {name}Bitmap, {len(bitmap)},", "};", ""))
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(
        description="Bake a BDF, JSON, TTF or OTF font into a C++ bitmap font header.",
        epilog="JSON has line_height, baseline and glyphs. Each glyph has codepoint (integer or "
               "character), advance, optional x_offset and y_offset relative to the pen and "
               "baseline, and rows of hex coverage digits (. = 0, # = 15).")
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--format", choices=("bdf", "json", "ttf"),
                        help="defaults to the input extension (OTF uses ttf)")
    parser.add_argument("--bpp", type=int, choices=(1, 4), default=4)
    parser.add_argument("--name", default="kBakedFont", help="C++ bitmap font name")
    parser.add_argument("--size", type=int, default=14, help="TTF/OTF pixel size (default: 14)")
    parser.add_argument("--charset", default="32-126",
                        help="TTF/OTF decimal or U+hex codepoints and ranges (default: 32-126)")
    args = parser.parse_args()
    input_format = args.format or args.input.suffix.lower().lstrip(".")
    if not args.format and input_format == "otf":
        input_format = "ttf"
    if input_format not in ("bdf", "json", "ttf"):
        parser.error("select --format bdf, json or ttf")
    if input_format == "ttf" and not 1 <= args.size <= 255:
        parser.error("--size must be in 1..255")
    if re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*", args.name) is None:
        parser.error("--name must be a C++ identifier beginning with a letter")
    try:
        if input_format == "ttf":
            font = read_truetype(args.input, args.size, args.charset)
        else:
            read = read_bdf if input_format == "bdf" else read_bitmap
            font = read(args.input.read_text(encoding="utf-8"))
        args.output.write_text(generate(args.name, args.bpp, *font), encoding="utf-8")
    except (IndexError, KeyError, OSError, StopIteration, TypeError, ValueError) as error:
        parser.exit(1, f"{parser.prog}: {error or 'incomplete font data'}\n")


if __name__ == "__main__":
    main()
