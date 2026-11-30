import re
import sys
from pathlib import Path

MODULES = {
    "MCUI_RENDER_VECTOR": ("vector_path.cc vector_rasterizer.cc", ""),
    "MCUI_RENDER_EFFECTS": ("effects.cc", ""),
    "MCUI_RENDER_TTF": ("ttf_font.cc", "stb"),
    "MCUI_RENDER_CODEC_QOI": ("codec_qoi.cc", ""),
    "MCUI_RENDER_CODEC_PNG": ("codec_png.cc", "pngdec"),
    "MCUI_RENDER_CODEC_JPEG": ("codec_jpeg.cc", "jpegdec"),
    "MCUI_RENDER_CODEC_GIF": ("codec_gif.cc", "animatedgif"),
}

INTEGER_LITERAL = re.compile(
    r"([+-]?)(0[xX][0-9a-fA-F]+|0[bB][01]+|0[0-7]*|[1-9][0-9]*)"
    r"([uU](?:ll|LL|[lL])?|(?:ll|LL|[lL])[uU]?)?"
)
SIGNED_LIMIT = 1 << 63


def define_enabled(value):
    if value is None:
        return True
    if isinstance(value, int) and not isinstance(value, bool):
        if -SIGNED_LIMIT < value < SIGNED_LIMIT:
            return value != 0
        raise ValueError(value)
    if not isinstance(value, str):
        raise ValueError(value)
    match = INTEGER_LITERAL.fullmatch(value.strip())
    if match is None:
        raise ValueError(value)
    sign, digits, suffix = match.groups()
    unsigned = suffix is not None and "u" in suffix.lower()
    if sign == "-" and unsigned:
        raise ValueError(value)
    if digits.startswith(("0x", "0X")):
        base = 16
    elif digits.startswith(("0b", "0B")):
        base = 2
    elif digits.startswith("0"):
        base = 8
    else:
        base = 10
    magnitude = int(digits, base)
    if unsigned or (base != 10 and sign != "-"):
        limit = 2 * SIGNED_LIMIT - 1
    elif base != 10:
        limit = SIGNED_LIMIT
    else:
        limit = SIGNED_LIMIT - 1
    if magnitude > limit:
        raise ValueError(value)
    return magnitude != 0


def _format_invalid_value(value):
    try:
        return repr(value)
    except ValueError:
        return hex(value)


def configure_modules(env, pio_lib_builder):
    defines = env.get("CPPDEFINES", [])
    if isinstance(defines, dict):
        defines = defines.items()

    active = set()
    normalized = []
    for define in defines:
        if isinstance(define, (tuple, list)):
            name, value = define
        else:
            name, equals, value = define.partition("=")
            if not equals:
                value = None
        if name not in MODULES:
            normalized.append(define)
            continue
        try:
            if define_enabled(value):
                active.add(name)
            else:
                active.discard(name)
        except ValueError:
            print(f"Invalid value for {name}: {_format_invalid_value(value)}", file=sys.stderr)
            env.Exit(1)
            return

    env.Replace(CPPDEFINES=normalized)
    source_filter = pio_lib_builder._manifest["build"]["srcFilter"]
    third_party = Path(pio_lib_builder.path) / "third_party"
    for name, (sources, vendor) in MODULES.items():
        if name not in active:
            continue
        env.AppendUnique(CPPDEFINES=[(name, 1)])
        source_filter.extend(f"+<src/render/{source}>" for source in sources.split())
        if vendor:
            include_path = str(third_party / vendor)
            env.AppendUnique(CPPPATH=[include_path], CCFLAGS=[f"-isystem{include_path}"])

    if "MCUI_RENDER_CODEC_PNG" in active:
        sources = "adler32 crc32 inffast inflate inftrees zutil"
        source_filter.extend(f"+<third_party/pngdec/{stem}.c>" for stem in sources.split())
        env.AppendUnique(CPPDEFINES=["Z_SOLO", "Z_PREFIX"])

        def build_inflate_object(build_env, source):
            flags = list(build_env.get("CCFLAGS", [])) + ["-w"]
            return build_env.Object(source, CCFLAGS=flags)[0]

        env.AddBuildMiddleware(build_inflate_object, str(Path("**/third_party/pngdec/*.c")))


if "Import" in globals():
    Import("env", "pio_lib_builder")
    configure_modules(env, pio_lib_builder)
