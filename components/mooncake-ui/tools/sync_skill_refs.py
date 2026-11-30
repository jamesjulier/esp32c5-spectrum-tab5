#!/usr/bin/env python3
"""Sync docs/api/*.md into skills/mooncake-ui/references/api/ or verify zero drift."""

import argparse
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC_DIR = ROOT / "docs" / "api"
DST_DIR = ROOT / "skills" / "mooncake-ui" / "references" / "api"

# Rewrite repo-only parent links so the packaged skill directory is 100% self-contained.
LINK_REWRITES = (
    ("(../ARCHITECTURE.md)", "(../architecture-and-layering.md)"),
    ("(../L1_ARCHITECTURE.md)", "(../hardware-and-acceleration.md)"),
    ("(../L3_DEFAULT_THEME.md)", "(../craft-and-anti-slop.md)"),
    ("(../DEVELOPMENT.md)", "(../simulator-and-hil-testing.md)"),
)


def transform(text: str) -> str:
    for old, new in LINK_REWRITES:
        text = text.replace(old, new)
    return text


def expected_files() -> dict[str, bytes]:
    result: dict[str, bytes] = {}
    for path in sorted(SRC_DIR.glob("*.md")):
        result[path.name] = transform(path.read_text(encoding="utf-8")).encode("utf-8")
    return result


def check_sync() -> int:
    expected = expected_files()
    if not DST_DIR.is_dir():
        print(f"MISSING_DIR: {DST_DIR}", file=sys.stderr)
        return 1
    actual = {p.name: p.read_bytes() for p in sorted(DST_DIR.glob("*.md"))}
    mismatches = []
    for name, content in expected.items():
        if name not in actual:
            mismatches.append(f"missing: {name}")
        elif actual[name] != content:
            mismatches.append(f"differs: {name}")
    for name in actual:
        if name not in expected:
            mismatches.append(f"extra: {name}")
    if mismatches:
        print("DRIFT_DETECTED:", ", ".join(mismatches), file=sys.stderr)
        return 1
    print(f"OK: {len(expected)} API reference files in sync.")
    return 0


def do_sync() -> int:
    expected = expected_files()
    DST_DIR.mkdir(parents=True, exist_ok=True)
    for existing in DST_DIR.glob("*.md"):
        if existing.name not in expected:
            existing.unlink()
    for name, content in expected.items():
        (DST_DIR / name).write_bytes(content)
    print(f"SYNCED: {len(expected)} API reference files -> {DST_DIR.relative_to(ROOT)}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Sync docs/api/*.md into skills/mooncake-ui/references/api/"
    )
    parser.add_argument(
        "--check", action="store_true", help="Fail if skill API refs drift from docs/api/"
    )
    args = parser.parse_args()
    return check_sync() if args.check else do_sync()


if __name__ == "__main__":
    raise SystemExit(main())
