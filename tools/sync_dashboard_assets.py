#!/usr/bin/env python3
"""
Synchronize src/ui/assets/{index.html,dashboard.css,dashboard.js,manifest.webmanifest}
and packaging/icons/jumpup.svg into src/ui/dashboard_assets.hpp as MSVC-safe
(<14,000 byte) raw string literal chunks.

Usage:
  python3 tools/sync_dashboard_assets.py          # regenerate dashboard_assets.hpp
  python3 tools/sync_dashboard_assets.py --check  # verify synchronization without writing
"""

from __future__ import annotations

import argparse
import json
import pathlib
import re
import sys

MAX_CHUNK_BYTES = 13500
RAW_DELIM = "JUMPUP_HTML"
SVG_RAW_DELIM = "JUMPUP_SVG"
MANIFEST_RAW_DELIM = "JUMPUP_MANIFEST"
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


def load_raw_asset(path: pathlib.Path, raw_delim: str, validate_json: bool = False) -> str:
    if not path.exists():
        raise FileNotFoundError(f"Required asset file does not exist: {path}")
    text = path.read_text(encoding="utf-8")
    if validate_json:
        json.loads(text)
    if f"){raw_delim}" in text:
        raise ValueError(f"{path} contains forbidden raw literal terminator ){raw_delim}")
    return text


def split_utf8_chunks(
    text: str, max_bytes: int = MAX_CHUNK_BYTES, raw_delim: str = RAW_DELIM
) -> list[str]:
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

    if not chunks:
        chunks.append("")

    for i, chunk in enumerate(chunks):
        byte_len = len(chunk.encode("utf-8"))
        if byte_len >= 14000:
            raise AssertionError(f"Chunk {i} exceeds 14,000-byte MSVC limit ({byte_len} bytes)")
        if f"){raw_delim}" in chunk:
            raise AssertionError(f"Chunk {i} contains ){raw_delim}")

    return chunks


def append_chunk_array(
    lines: list[str], array_name: str, chunks: list[str], raw_delim: str
) -> None:
    lines.append(
        f"inline constexpr std::array<std::string_view, {len(chunks)}> {array_name} = {{"
    )
    for idx, chunk in enumerate(chunks):
        comma = "," if idx + 1 < len(chunks) else ""
        lines.append(f'    // Chunk {idx} ({len(chunk.encode("utf-8"))} bytes)')
        lines.append(f'    R"{raw_delim}({chunk}){raw_delim}"{comma}')
    lines.append("};")


def append_byte_array(lines: list[str], array_name: str, data: bytes) -> None:
    lines.append(
        f"inline constexpr std::array<unsigned char, {len(data)}> {array_name} = {{"
    )
    for offset in range(0, len(data), 16):
        row = ", ".join(f"0x{b:02x}" for b in data[offset : offset + 16])
        comma = "," if offset + 16 < len(data) else ""
        lines.append(f"    {row}{comma}")
    lines.append("};")


def render_hpp(
    html_chunks: list[str],
    svg_chunks: list[str],
    manifest_chunks: list[str],
    icon_192_bytes: bytes,
    icon_512_bytes: bytes,
) -> str:
    lines: list[str] = [
        "// GENERATED FILE — DO NOT EDIT DIRECTLY.",
        "// Source: src/ui/assets/{index.html,dashboard.css,dashboard.js,manifest.webmanifest,icon-192.png,icon-512.png}, packaging/icons/jumpup.svg",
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
    ]
    append_chunk_array(lines, "kDashboardHtmlChunks", html_chunks, RAW_DELIM)
    lines.append("")
    append_chunk_array(lines, "kFaviconSvgChunks", svg_chunks, SVG_RAW_DELIM)
    lines.append("")
    append_chunk_array(
        lines, "kManifestWebmanifestChunks", manifest_chunks, MANIFEST_RAW_DELIM
    )
    lines.append("")
    append_byte_array(lines, "kIcon192PngBytes", icon_192_bytes)
    lines.append("")
    append_byte_array(lines, "kIcon512PngBytes", icon_512_bytes)
    lines.extend(
        [
            "",
            "template <std::size_t N>",
            "[[nodiscard]] inline std::string join_chunks(",
            "    const std::array<std::string_view, N>& chunks) {",
            "    std::size_t total = 0;",
            "    for (const auto chunk : chunks) {",
            "        total += chunk.size();",
            "    }",
            "    std::string out;",
            "    out.reserve(total);",
            "    for (const auto chunk : chunks) {",
            "        out.append(chunk);",
            "    }",
            "    return out;",
            "}",
            "",
            "}  // namespace detail",
            "",
            "[[nodiscard]] inline std::string_view dashboard_html() {",
            "    static const std::string assembled = detail::join_chunks(detail::kDashboardHtmlChunks);",
            "    return assembled;",
            "}",
            "",
            "[[nodiscard]] inline std::string_view favicon_svg() {",
            "    static const std::string assembled = detail::join_chunks(detail::kFaviconSvgChunks);",
            "    return assembled;",
            "}",
            "",
            "[[nodiscard]] inline std::string_view manifest_webmanifest() {",
            "    static const std::string assembled = detail::join_chunks(detail::kManifestWebmanifestChunks);",
            "    return assembled;",
            "}",
            "",
            "[[nodiscard]] inline std::string_view icon_192_png() {",
            "    return std::string_view(",
            "        reinterpret_cast<const char*>(detail::kIcon192PngBytes.data()),",
            "        detail::kIcon192PngBytes.size());",
            "}",
            "",
            "[[nodiscard]] inline std::string_view icon_512_png() {",
            "    return std::string_view(",
            "        reinterpret_cast<const char*>(detail::kIcon512PngBytes.data()),",
            "        detail::kIcon512PngBytes.size());",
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
    svg_path = repo_root / "packaging" / "icons" / "jumpup.svg"
    manifest_path = assets_dir / "manifest.webmanifest"
    icon_192_path = assets_dir / "icon-192.png"
    icon_512_path = assets_dir / "icon-512.png"
    hpp_path = repo_root / "src" / "ui" / "dashboard_assets.hpp"

    assembled_html = assemble_html(assets_dir)
    svg_text = load_raw_asset(svg_path, SVG_RAW_DELIM)
    manifest_text = load_raw_asset(manifest_path, MANIFEST_RAW_DELIM, validate_json=True)
    icon_192_bytes = icon_192_path.read_bytes()
    icon_512_bytes = icon_512_path.read_bytes()

    html_chunks = split_utf8_chunks(assembled_html, raw_delim=RAW_DELIM)
    svg_chunks = split_utf8_chunks(svg_text, raw_delim=SVG_RAW_DELIM)
    manifest_chunks = split_utf8_chunks(manifest_text, raw_delim=MANIFEST_RAW_DELIM)

    expected = render_hpp(
        html_chunks, svg_chunks, manifest_chunks, icon_192_bytes, icon_512_bytes
    )

    total_chunks = len(html_chunks) + len(svg_chunks) + len(manifest_chunks)
    total_bytes = (
        len(assembled_html.encode("utf-8"))
        + len(svg_text.encode("utf-8"))
        + len(manifest_text.encode("utf-8"))
        + len(icon_192_bytes)
        + len(icon_512_bytes)
    )

    if args.check:
        if not hpp_path.exists():
            print(f"ERROR: {hpp_path} does not exist.", file=sys.stderr)
            return 1
        actual = hpp_path.read_text(encoding="utf-8")
        if actual != expected:
            print(
                f"ERROR: {hpp_path} is out of sync with {assets_dir} / {svg_path}. Run python3 tools/sync_dashboard_assets.py.",
                file=sys.stderr,
            )
            return 1
        print(
            f"OK: {hpp_path} is in sync (5 source files; {total_chunks} chunks, {total_bytes} total UTF-8 bytes)."
        )
        return 0

    hpp_path.write_text(expected, encoding="utf-8")
    print(
        f"Synced {hpp_path} (5 source files; {total_chunks} chunks, {total_bytes} total UTF-8 bytes)."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
