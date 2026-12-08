#!/usr/bin/env python3
"""
Synchronize src/ui/assets/{index.html,dashboard.css,dashboard.js} into
src/ui/dashboard_assets.hpp as MSVC-safe (<14,000 byte) raw string literal chunks.

Usage:
  python3 tools/sync_dashboard_assets.py          # regenerate dashboard_assets.hpp
  python3 tools/sync_dashboard_assets.py --check  # verify synchronization without writing
"""

from __future__ import annotations

import argparse
import pathlib
import re
import sys

MAX_CHUNK_BYTES = 13500
RAW_DELIM = "JUMPUP_HTML"
LINK_TAG = '<link rel="stylesheet" href="dashboard.css">'
SCRIPT_TAG = '<script src="dashboard.js"></script>'


def assemble_html(assets_dir: pathlib.Path) -> str:
    index_path = assets_dir / "index.html"
    css_path = assets_dir / "dashboard.css"
    js_path = assets_dir / "dashboard.js"

    html = index_path.read_text(encoding="utf-8")
    css = css_path.read_text(encoding="utf-8")
    js = js_path.read_text(encoding="utf-8")

    if html.count(LINK_TAG) != 1:
        raise ValueError(f"Expected exactly 1 occurrence of {LINK_TAG!r} in {index_path}")
    if html.count(SCRIPT_TAG) != 1:
        raise ValueError(f"Expected exactly 1 occurrence of {SCRIPT_TAG!r} in {index_path}")

    # Strip trailing newlines cleanly so formatting is deterministic
    css_block = f"<style>\n{css.rstrip()}\n</style>"
    js_block = f"<script>\n{js.rstrip()}\n</script>"

    assembled = html.replace(LINK_TAG, css_block, 1).replace(SCRIPT_TAG, js_block, 1)

    # Verify zero un-inlined <link rel="stylesheet" or <script src= remain
    if re.search(r'<link\b[^>]*rel\s*=\s*["\']?stylesheet', assembled, re.IGNORECASE):
        raise ValueError("Assembled HTML still contains an external/relative <link rel=\"stylesheet\">")
    if re.search(r'<script\b[^>]*\bsrc\s*=', assembled, re.IGNORECASE):
        raise ValueError("Assembled HTML still contains an external/relative <script src=...>")

    if f"){RAW_DELIM}" in assembled:
        raise ValueError(f"Assembled HTML contains forbidden raw literal terminator ){RAW_DELIM}")

    return assembled


def split_utf8_chunks(text: str, max_bytes: int = MAX_CHUNK_BYTES) -> list[str]:
    chunks: list[str] = []
    current_parts: list[str] = []
    current_bytes = 0

    for line in text.splitlines(keepends=True):
        line_bytes = len(line.encode("utf-8"))
        if line_bytes > max_bytes:
            # Flush current buffer first, then split oversized line safely by code points
            if current_parts:
                chunks.append("".join(current_parts))
                current_parts = []
                current_bytes = 0
            buf: list[str] = []
            buf_bytes = 0
            for ch in line:
                cb = len(ch.encode("utf-8"))
                if buf_bytes + cb > max_bytes and buf:
                    chunks.append("".join(buf))
                    buf = [ch]
                    buf_bytes = cb
                else:
                    buf.append(ch)
                    buf_bytes += cb
            if buf:
                current_parts.append("".join(buf))
                current_bytes = buf_bytes
            continue

        if current_bytes + line_bytes > max_bytes and current_parts:
            chunks.append("".join(current_parts))
            current_parts = [line]
            current_bytes = line_bytes
        else:
            current_parts.append(line)
            current_bytes += line_bytes

    if current_parts:
        chunks.append("".join(current_parts))

    for i, chunk in enumerate(chunks):
        byte_len = len(chunk.encode("utf-8"))
        if byte_len >= 14000:
            raise AssertionError(f"Chunk {i} exceeds 14,000-byte MSVC limit ({byte_len} bytes)")
        if f"){RAW_DELIM}" in chunk:
            raise AssertionError(f"Chunk {i} contains ){RAW_DELIM}")

    return chunks


def render_hpp(chunks: list[str]) -> str:
    lines: list[str] = [
        "// GENERATED FILE — DO NOT EDIT DIRECTLY.",
        "// Source: src/ui/assets/{index.html,dashboard.css,dashboard.js}",
        "// Sync command: python3 tools/sync_dashboard_assets.py",
        "#pragma once",
        "",
        "#include <array>",
        "#include <cstddef>",
        "#include <string>",
        "#include <string_view>",
        "",
        "namespace jumpup::ui {",
        "",
        "namespace detail {",
        "",
        f"inline constexpr std::array<std::string_view, {len(chunks)}> kDashboardHtmlChunks = {{",
    ]
    for idx, chunk in enumerate(chunks):
        comma = "," if idx + 1 < len(chunks) else ""
        lines.append(f'    // Chunk {idx} ({len(chunk.encode("utf-8"))} bytes)')
        lines.append(f'    R"{RAW_DELIM}({chunk}){RAW_DELIM}"{comma}')
    lines.extend(
        [
            "};",
            "",
            "}  // namespace detail",
            "",
            "[[nodiscard]] inline std::string_view dashboard_html() {",
            "    static const std::string assembled = [] {",
            "        std::size_t total = 0;",
            "        for (const auto chunk : detail::kDashboardHtmlChunks) {",
            "            total += chunk.size();",
            "        }",
            "        std::string out;",
            "        out.reserve(total);",
            "        for (const auto chunk : detail::kDashboardHtmlChunks) {",
            "            out.append(chunk);",
            "        }",
            "        return out;",
            "    }();",
            "    return assembled;",
            "}",
            "",
            "}  // namespace jumpup::ui",
            "",
        ]
    )
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description="Sync JumpUp dashboard assets into C++ header.")
    parser.add_argument("--check", action="store_true", help="Check if dashboard_assets.hpp is up to date.")
    args = parser.parse_args()

    repo_root = pathlib.Path(__file__).resolve().parent.parent
    assets_dir = repo_root / "src" / "ui" / "assets"
    hpp_path = repo_root / "src" / "ui" / "dashboard_assets.hpp"

    assembled = assemble_html(assets_dir)
    chunks = split_utf8_chunks(assembled)
    expected = render_hpp(chunks)

    if args.check:
        if not hpp_path.exists():
            print(f"ERROR: {hpp_path} does not exist.", file=sys.stderr)
            return 1
        actual = hpp_path.read_text(encoding="utf-8")
        if actual != expected:
            print(
                f"ERROR: {hpp_path} is out of sync with {assets_dir}. Run python3 tools/sync_dashboard_assets.py.",
                file=sys.stderr,
            )
            return 1
        print(
            f"OK: {hpp_path} is in sync ({len(chunks)} chunks, {len(assembled.encode('utf-8'))} total UTF-8 bytes)."
        )
        return 0

    hpp_path.write_text(expected, encoding="utf-8")
    print(
        f"Synced {hpp_path} ({len(chunks)} chunks, {len(assembled.encode('utf-8'))} total UTF-8 bytes)."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
