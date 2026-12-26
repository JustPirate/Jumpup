#!/usr/bin/env python3
"""Generate authentic UI captures and self-hosted multimedia assets for JumpUp's website.

Outputs written to website/assets/media/:
  - ui-dashboard-dark-desktop.{png,webp}    (1440x900)
  - ui-dashboard-light-desktop.{png,webp}   (1440x900)
  - ui-inspector-peers-dark.{png,webp}      (1440x900)
  - ui-wan-drawer-dark.{png,webp}           (1440x900)
  - ui-dashboard-dark-mobile.{png,webp}     (390x844)
  - ui-dashboard-light-mobile.{png,webp}    (390x844)
  - jumpup-tour-poster.{png,webp}           (1280x720)
  - jumpup-tour.webm                        (1280x720, 30fps, VP9 + Opus, <= 2.0 MiB)
  - jumpup-tour.mp4                         (1280x720, 30fps, H.264 + AAC, <= 2.5 MiB)
  - jumpup-tour-captions.vtt                (WebVTT 4-chapter captions)
"""

from __future__ import annotations

import base64
import hashlib
import json
import math
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
import wave
from pathlib import Path
from typing import Any

from PIL import Image, ImageDraw, ImageFilter, ImageFont

REPO_ROOT = Path(__file__).resolve().parent.parent
MEDIA_DIR = REPO_ROOT / "website" / "assets" / "media"
FONTS_DIR = REPO_ROOT / "website" / "assets" / "fonts"
LOGO_PATH = REPO_ROOT / "website" / "assets" / "jumpup-logo-transparent.png"
HARNESS_BIN = REPO_ROOT / "build" / "tests" / "unit" / "jumpup_ui_browser_harness"
BRAVE_BIN = Path("/usr/bin/brave")
FFMPEG_BIN = Path("/usr/bin/ffmpeg")
FFPROBE_BIN = Path("/usr/bin/ffprobe")

WIDTH = 1280
HEIGHT = 720
FPS = 30
DURATION_SEC = 23.0
TOTAL_FRAMES = int(round(DURATION_SEC * FPS))  # 690 frames

STALE_FORBIDDEN_STRINGS = [
    "2026-12-10",
    "2026-12-11",
    "2026-12-10/11",
    "1.22s",
    "+5.42s",
    "37.394",
    "39.065",
    "56.498",
    "90.712",
    "140.825",
    "220.990",
    "69.429",
    "179.21",
    "300.46",
    "26.80",
    "30.20",
    "20.39s",
    "50 MB USB",
    "39 Wi-Fi",
    "11 USB",
    "66 Wi-Fi",
    "67 USB",
]


# ---------------------------------------------------------------------------
# Minimal RFC 6455 WebSocket Client for Headless Brave CDP (stdlib only)
# ---------------------------------------------------------------------------
class CdpClient:
    def __init__(self, ws_url: str, timeout: float = 15.0) -> None:
        m = re.match(r"^ws://([^:/]+):(\d+)(/.*)$", ws_url)
        if not m:
            raise ValueError(f"Unsupported CDP WebSocket URL: {ws_url}")
        host, port_s, path = m.group(1), m.group(2), m.group(3)
        self.sock = socket.create_connection((host, int(port_s)), timeout=timeout)
        self.sock.settimeout(timeout)
        self._buf = bytearray()
        self._next_id = 1
        self._handshake(host, int(port_s), path)

    def _handshake(self, host: str, port: int, path: str) -> None:
        key = base64.b64encode(os.urandom(16)).decode("ascii")
        req = (
            f"GET {path} HTTP/1.1\r\n"
            f"Host: {host}:{port}\r\n"
            f"Upgrade: websocket\r\n"
            f"Connection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}\r\n"
            f"Sec-WebSocket-Version: 13\r\n\r\n"
        )
        self.sock.sendall(req.encode("ascii"))
        while b"\r\n\r\n" not in self._buf:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError("EOF during CDP WebSocket handshake")
            self._buf.extend(chunk)
        hdr_end = self._buf.index(b"\r\n\r\n") + 4
        hdr = self._buf[:hdr_end].decode("latin-1")
        del self._buf[:hdr_end]
        if " 101 " not in hdr.split("\r\n", 1)[0]:
            raise ConnectionError(f"Unexpected CDP handshake response: {hdr!r}")
        expected_accept = base64.b64encode(
            hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode("ascii")).digest()
        ).decode("ascii")
        if expected_accept not in hdr:
            raise ConnectionError("Invalid Sec-WebSocket-Accept from CDP")

    def _read_exact(self, n: int) -> bytes:
        while len(self._buf) < n:
            chunk = self.sock.recv(max(4096, n - len(self._buf)))
            if not chunk:
                raise ConnectionError("CDP WebSocket closed unexpectedly")
            self._buf.extend(chunk)
        out = bytes(self._buf[:n])
        del self._buf[:n]
        return out

    def _send_frame(self, opcode: int, payload: bytes) -> None:
        mask = os.urandom(4)
        length = len(payload)
        header = bytearray([0x80 | (opcode & 0x0F)])
        if length < 126:
            header.append(0x80 | length)
        elif length < 65536:
            header.append(0x80 | 126)
            header.extend(struct.pack("!H", length))
        else:
            header.append(0x80 | 127)
            header.extend(struct.pack("!Q", length))
        header.extend(mask)
        masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        self.sock.sendall(bytes(header) + masked)

    def _recv_message(self) -> dict[str, Any]:
        chunks = bytearray()
        msg_opcode = None
        while True:
            b1, b2 = self._read_exact(2)
            fin = (b1 & 0x80) != 0
            opcode = b1 & 0x0F
            masked = (b2 & 0x80) != 0
            length = b2 & 0x7F
            if length == 126:
                length = struct.unpack("!H", self._read_exact(2))[0]
            elif length == 127:
                length = struct.unpack("!Q", self._read_exact(8))[0]
            mask_key = self._read_exact(4) if masked else b""
            data = self._read_exact(length)
            if masked:
                data = bytes(b ^ mask_key[i % 4] for i, b in enumerate(data))
            if opcode == 0x8:  # close
                raise ConnectionError("CDP WebSocket closed by browser")
            if opcode == 0x9:  # ping
                self._send_frame(0xA, data)
                continue
            if opcode == 0xA:  # pong
                continue
            if opcode != 0x0:
                msg_opcode = opcode
            chunks.extend(data)
            if fin:
                if msg_opcode == 0x1:
                    return json.loads(chunks.decode("utf-8"))
                chunks.clear()

    def send(self, method: str, params: dict[str, Any] | None = None) -> dict[str, Any]:
        msg_id = self._next_id
        self._next_id += 1
        body = json.dumps({"id": msg_id, "method": method, "params": params or {}}).encode("utf-8")
        self._send_frame(0x1, body)
        while True:
            msg = self._recv_message()
            if msg.get("id") == msg_id:
                if "error" in msg:
                    raise RuntimeError(f"CDP {method} failed: {msg['error']}")
                return msg.get("result", {})

    def eval_js(self, expr: str) -> Any:
        res = self.send(
            "Runtime.evaluate",
            {"expression": expr, "awaitPromise": True, "returnByValue": True},
        )
        if "exceptionDetails" in res:
            raise RuntimeError(f"JS error: {res['exceptionDetails']}")
        return res.get("result", {}).get("value")

    def close(self) -> None:
        try:
            self._send_frame(0x8, b"")
        except Exception:
            pass
        try:
            self.sock.close()
        except Exception:
            pass


# ---------------------------------------------------------------------------
# Authentic UI Capture via jumpup_ui_browser_harness + Brave CDP
# ---------------------------------------------------------------------------
def wait_until(fn, timeout_s: float = 10.0, interval_s: float = 0.08, label: str = "condition"):
    deadline = time.monotonic() + timeout_s
    last_err = None
    while time.monotonic() < deadline:
        try:
            val = fn()
            if val:
                return val
        except Exception as exc:
            last_err = exc
        time.sleep(interval_s)
    if last_err is not None:
        raise TimeoutError(f"Timed out waiting for {label}: {last_err}")
    raise TimeoutError(f"Timed out waiting for {label}")


def set_viewport(cdp: CdpClient, width: int, height: int) -> None:
    cdp.send(
        "Emulation.setDeviceMetricsOverride",
        {
            "width": width,
            "height": height,
            "deviceScaleFactor": 1,
            "mobile": width <= 480,
        },
    )
    time.sleep(0.18)


def set_theme(cdp: CdpClient, theme: str) -> None:
    cur = cdp.eval_js('document.documentElement.getAttribute("data-theme") || ""')
    if cur == theme:
        return
    ok = cdp.eval_js(
        """(() => {
            const btn = document.getElementById("btn-theme-toggle");
            if (!btn) return false;
            btn.click();
            return true;
        })()"""
    )
    if not ok:
        raise RuntimeError("Could not click #btn-theme-toggle")
    wait_until(
        lambda: cdp.eval_js('document.documentElement.getAttribute("data-theme")') == theme,
        timeout_s=4.0,
        label=f"data-theme={theme}",
    )
    time.sleep(0.2)


def capture_ui_pair(cdp: CdpClient, stem: str, expected_w: int, expected_h: int) -> None:
    cdp.eval_js(
        """(() => {
            for (const el of document.querySelectorAll(".toast-stack, .toast-box, #toast-box")) {
                el.innerHTML = "";
            }
        })()"""
    )
    time.sleep(0.08)
    res = cdp.send("Page.captureScreenshot", {"format": "png", "fromSurface": True})
    raw_png = base64.b64decode(res["data"])
    png_path = MEDIA_DIR / f"{stem}.png"
    webp_path = MEDIA_DIR / f"{stem}.webp"
    png_path.write_bytes(raw_png)

    with Image.open(png_path) as im:
        if im.size != (expected_w, expected_h):
            raise RuntimeError(
                f"Unexpected screenshot size for {stem}: got {im.size}, expected {(expected_w, expected_h)}"
            )
        rgb = im.convert("RGB")
        # Optimize PNG cleanly and save crisp WebP
        rgb.save(png_path, format="PNG", optimize=True)
        rgb.save(webp_path, format="WEBP", quality=88, method=6)
    print(f"  [UI] Captured {stem}.{{png,webp}} ({expected_w}x{expected_h})")


def capture_authentic_ui_screenshots() -> None:
    if not HARNESS_BIN.exists():
        raise FileNotFoundError(f"Harness binary not found: {HARNESS_BIN}")
    if not BRAVE_BIN.exists():
        raise FileNotFoundError(f"Brave binary not found: {BRAVE_BIN}")

    MEDIA_DIR.mkdir(parents=True, exist_ok=True)
    brave_profile = tempfile.mkdtemp(prefix="jumpup-media-brave-")
    harness_proc: subprocess.Popen[str] | None = None
    brave_proc: subprocess.Popen[str] | None = None
    cdp: CdpClient | None = None

    try:
        # Spawn harness with stdin=PIPE kept open until all captures complete
        harness_proc = subprocess.Popen(
            [str(HARNESS_BIN), "--onboarding-completed"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
        )
        assert harness_proc.stdout is not None
        harness_url = ""
        deadline = time.monotonic() + 10.0
        while time.monotonic() < deadline:
            line = harness_proc.stdout.readline()
            if not line and harness_proc.poll() is not None:
                err = harness_proc.stderr.read() if harness_proc.stderr else ""
                raise RuntimeError(f"Harness exited early ({harness_proc.returncode}): {err}")
            m = re.search(r"URL=(http://\S+)", line)
            if m:
                harness_url = m.group(1)
                break
        if not harness_url:
            raise TimeoutError("Timed out waiting for jumpup_ui_browser_harness URL=")
        print(f"[Harness] Listening at {harness_url}")

        # Drain harness stdout/stderr in background so pipe never blocks
        def _drain(stream):
            try:
                for _ in stream:
                    pass
            except Exception:
                pass

        threading.Thread(target=_drain, args=(harness_proc.stdout,), daemon=True).start()
        if harness_proc.stderr:
            threading.Thread(target=_drain, args=(harness_proc.stderr,), daemon=True).start()

        # Spawn headless Brave
        brave_proc = subprocess.Popen(
            [
                str(BRAVE_BIN),
                "--headless",
                "--remote-debugging-port=0",
                "--no-sandbox",
                "--disable-gpu",
                "--disable-dev-shm-usage",
                "--no-first-run",
                "--no-default-browser-check",
                f"--user-data-dir={brave_profile}",
                "--window-size=1440,900",
                "about:blank",
            ],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
        )
        assert brave_proc.stderr is not None
        cdp_port = 0
        deadline = time.monotonic() + 12.0
        while time.monotonic() < deadline:
            line = brave_proc.stderr.readline()
            if not line and brave_proc.poll() is not None:
                raise RuntimeError(f"Brave exited early ({brave_proc.returncode})")
            m = re.search(r"DevTools listening on ws://127\.0\.0\.1:(\d+)/", line)
            if m:
                cdp_port = int(m.group(1))
                break
        if not cdp_port:
            raise TimeoutError("Timed out waiting for Brave DevTools port")
        threading.Thread(target=_drain, args=(brave_proc.stderr,), daemon=True).start()

        with urllib.request.urlopen(f"http://127.0.0.1:{cdp_port}/json/list", timeout=5) as resp:
            targets = json.loads(resp.read().decode("utf-8"))
        page_target = next((t for t in targets if t.get("type") == "page"), targets[0])
        cdp = CdpClient(page_target["webSocketDebuggerUrl"])
        cdp.send("Page.enable")
        cdp.send("Runtime.enable")
        cdp.send("DOM.enable")

        set_viewport(cdp, 1440, 900)
        cdp.send("Page.navigate", {"url": f"{harness_url}/"})

        # Wait until live WebSocket telemetry & rows hydrate (not Connecting..., not onboarding)
        wait_until(
            lambda: cdp.eval_js(
                """(() => {
                    const ws = document.getElementById("ws-status-text")?.textContent?.trim() || "";
                    const dl = document.getElementById("kpi-dl-rate")?.textContent?.trim() || "";
                    const rows = document.querySelectorAll("#torrents-tbody tr.torrent-row").length;
                    const onb = document.getElementById("onboarding-modal");
                    const onbHidden = !onb || onb.classList.contains("hidden") || getComputedStyle(onb).display === "none";
                    return ws.includes("Protected") && dl !== "" && dl !== "0 B/s" && dl !== "--" && rows >= 6 && onbHidden;
                })()"""
            ),
            timeout_s=12.0,
            label="live UI WS hydration",
        )
        # Let ~3.5s of live WS ticks populate the 60s stacked throughput chart cleanly
        time.sleep(3.5)

        # 1. Desktop Dark (1440x900)
        set_theme(cdp, "dark")
        cdp.eval_js("window.scrollTo(0, 0)")
        time.sleep(0.25)
        capture_ui_pair(cdp, "ui-dashboard-dark-desktop", 1440, 900)

        # 2. Desktop Light (1440x900)
        set_theme(cdp, "light")
        cdp.eval_js("window.scrollTo(0, 0)")
        time.sleep(0.25)
        capture_ui_pair(cdp, "ui-dashboard-light-desktop", 1440, 900)

        # 3. Torrent Inspector -> Peers tab (Dark 1440x900)
        set_theme(cdp, "dark")
        cdp.eval_js("window.scrollTo(0, 0)")
        clicked_row = cdp.eval_js(
            """(() => {
                const rows = [...document.querySelectorAll("#torrents-tbody tr.torrent-row")];
                const arch = rows.find(r => r.textContent.includes("archlinux-2026.12.01-x86_64.iso"));
                if (!arch) return false;
                arch.click();
                return true;
            })()"""
        )
        if not clicked_row:
            raise RuntimeError("Could not click archlinux row for inspector capture")
        wait_until(
            lambda: cdp.eval_js(
                """(() => {
                    const insp = document.getElementById("torrent-inspector");
                    return Boolean(insp && !insp.classList.contains("hidden") && getComputedStyle(insp).display !== "none");
                })()"""
            ),
            timeout_s=5.0,
            label="torrent-inspector open",
        )
        clicked_peers = cdp.eval_js(
            """(() => {
                const insp = document.getElementById("torrent-inspector");
                const tabs = [...insp.querySelectorAll("[role='tab']")];
                const peers = tabs.find(t => /peers/i.test(t.textContent || ""));
                if (!peers) return false;
                peers.click();
                return true;
            })()"""
        )
        if not clicked_peers:
            raise RuntimeError("Could not select Peers tab in torrent inspector")
        wait_until(
            lambda: cdp.eval_js(
                """(() => {
                    const insp = document.getElementById("torrent-inspector");
                    return Boolean(insp && insp.textContent.includes("198.51.100.24"));
                })()"""
            ),
            timeout_s=5.0,
            label="torrent-inspector Peers data",
        )
        time.sleep(0.25)
        capture_ui_pair(cdp, "ui-inspector-peers-dark", 1440, 900)

        # Close inspector before switching tabs
        cdp.eval_js('document.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true }))')
        time.sleep(0.2)

        # 4. Connections tab & WAN interface detail drawer (Dark 1440x900)
        clicked_wans = cdp.eval_js(
            """(() => {
                const btn = document.getElementById("tab-btn-wans");
                if (!btn) return false;
                btn.click();
                return true;
            })()"""
        )
        if not clicked_wans:
            raise RuntimeError("Could not click #tab-btn-wans")
        wait_until(
            lambda: cdp.eval_js(
                """(() => {
                    const p = document.getElementById("panel-wans");
                    return Boolean(p && !p.classList.contains("hidden") && getComputedStyle(p).display !== "none" && p.textContent.includes("enp0s20f0u2"));
                })()"""
            ),
            timeout_s=5.0,
            label="panel-wans visible",
        )
        expanded_drawer = cdp.eval_js(
            """(() => {
                const p = document.getElementById("panel-wans");
                const item = p.querySelector("[data-iface='enp0s20f0u2']");
                if (!item) return false;
                const btn = item.querySelector("button[aria-expanded]");
                if (!btn) return false;
                if (btn.getAttribute("aria-expanded") !== "true") btn.click();
                item.scrollIntoView({ block: "center" });
                return true;
            })()"""
        )
        if not expanded_drawer:
            raise RuntimeError("Could not expand enp0s20f0u2 WAN drawer")
        time.sleep(0.35)
        capture_ui_pair(cdp, "ui-wan-drawer-dark", 1440, 900)

        # Return to Downloads tab for Mobile captures
        cdp.eval_js('document.getElementById("tab-btn-torrents")?.click()')
        time.sleep(0.2)

        # 5. Mobile Dark (390x844)
        set_viewport(cdp, 390, 844)
        set_theme(cdp, "dark")
        cdp.eval_js("window.scrollTo(0, 0)")
        time.sleep(0.3)
        capture_ui_pair(cdp, "ui-dashboard-dark-mobile", 390, 844)

        # 6. Mobile Light (390x844)
        set_theme(cdp, "light")
        cdp.eval_js("window.scrollTo(0, 0)")
        time.sleep(0.3)
        capture_ui_pair(cdp, "ui-dashboard-light-mobile", 390, 844)

    finally:
        if cdp is not None:
            cdp.close()
        if brave_proc is not None and brave_proc.poll() is None:
            brave_proc.terminate()
            try:
                brave_proc.wait(timeout=4)
            except subprocess.TimeoutExpired:
                brave_proc.kill()
        if harness_proc is not None:
            if harness_proc.stdin and not harness_proc.stdin.closed:
                try:
                    harness_proc.stdin.close()
                except Exception:
                    pass
            try:
                harness_proc.wait(timeout=4)
            except subprocess.TimeoutExpired:
                harness_proc.terminate()
                try:
                    harness_proc.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    harness_proc.kill()
        shutil.rmtree(brave_profile, ignore_errors=True)


# ---------------------------------------------------------------------------
# Typography, Color Palette, & Drawing Helpers (2x Supersampled for Crispness)
# ---------------------------------------------------------------------------
PAL = {
    "void": (7, 8, 11),
    "carbon": (12, 14, 20),
    "slate": (18, 21, 31),
    "ivory": (246, 242, 234),
    "cobalt": (0, 82, 255),
    "cobalt_hi": (72, 134, 255),
    "mint": (22, 199, 132),
    "coral": (255, 107, 74),
    "violet": (167, 139, 250),
    "amber": (245, 158, 11),
    "fg": (244, 246, 250),
    "muted": (159, 169, 189),
    "line": (42, 48, 64),
    "line_hi": (74, 84, 110),
}


class FontBook:
    def __init__(self) -> None:
        self._cache: dict[tuple[str, int, int], ImageFont.FreeTypeFont] = {}
        self._paths = {
            "display": str(FONTS_DIR / "bricolage-grotesque-latin.woff2"),
            "body": str(FONTS_DIR / "dm-sans-latin.woff2"),
            "mono": str(FONTS_DIR / "jetbrains-mono-latin.woff2"),
        }

    def get(self, family: str, size: int, weight: int = 400) -> ImageFont.FreeTypeFont:
        key = (family, size, weight)
        if key not in self._cache:
            f = ImageFont.truetype(self._paths[family], size)
            try:
                f.set_variation_by_axes([weight])
            except Exception:
                pass
            self._cache[key] = f
        return self._cache[key]


def clamp01(x: float) -> float:
    return 0.0 if x < 0.0 else (1.0 if x > 1.0 else x)


def ease_out_cubic(t: float) -> float:
    t = clamp01(t)
    return 1.0 - (1.0 - t) ** 3


def ease_in_out(t: float) -> float:
    t = clamp01(t)
    return 3 * t * t - 2 * t * t * t


def lerp(a: float, b: float, t: float) -> float:
    return a + (b - a) * t


def lerp_rgb(c1: tuple[int, int, int], c2: tuple[int, int, int], t: float) -> tuple[int, int, int]:
    t = clamp01(t)
    return (
        int(round(c1[0] + (c2[0] - c1[0]) * t)),
        int(round(c1[1] + (c2[1] - c1[1]) * t)),
        int(round(c1[2] + (c2[2] - c1[2]) * t)),
    )


def make_base_backdrop(w: int, h: int, accent_rgb: tuple[int, int, int]) -> Image.Image:
    """Create a rich dark architectural backdrop with subtle grid and top-right glow."""
    img = Image.new("RGB", (w, h), PAL["void"])
    draw = ImageDraw.Draw(img, "RGBA")

    # Subtle radial glow layer
    glow = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    gdraw = ImageDraw.Draw(glow)
    gdraw.ellipse((-w * 0.15, -h * 0.35, w * 0.55, h * 0.55), fill=(*accent_rgb, 34))
    gdraw.ellipse((w * 0.55, h * 0.35, w * 1.15, h * 1.25), fill=(*PAL["cobalt"], 26))
    glow = glow.filter(ImageFilter.GaussianBlur(radius=w * 0.09))
    img = Image.alpha_composite(img.convert("RGBA"), glow).convert("RGB")

    # Subtle crisp architectural grid
    draw = ImageDraw.Draw(img, "RGBA")
    step = int(round(80 * (w / 1280)))
    for x in range(0, w, step):
        draw.line([(x, 0), (x, h)], fill=(255, 255, 255, 9), width=1)
    for y in range(0, h, step):
        draw.line([(0, y), (w, y)], fill=(255, 255, 255, 9), width=1)
    return img


def draw_pill(
    draw: ImageDraw.ImageDraw,
    xy: tuple[int, int],
    text: str,
    font: ImageFont.FreeTypeFont,
    fg: tuple[int, int, int],
    bg: tuple[int, int, int, int],
    border: tuple[int, int, int, int],
    pad_x: int = 16,
    pad_y: int = 8,
    dot_color: tuple[int, int, int] | None = None,
) -> int:
    bbox = draw.textbbox((0, 0), text, font=font)
    tw = bbox[2] - bbox[0]
    th = bbox[3] - bbox[1]
    dot_space = (th + 10) if dot_color else 0
    x, y = xy
    bw = tw + pad_x * 2 + dot_space
    bh = th + pad_y * 2
    draw.rounded_rectangle([x, y, x + bw, y + bh], radius=bh // 2, fill=bg, outline=border, width=2)
    tx = x + pad_x
    if dot_color:
        r = max(4, th // 3)
        cy = y + bh // 2
        draw.ellipse([tx, cy - r, tx + 2 * r, cy + r], fill=dot_color)
        tx += 2 * r + 10
    draw.text((tx, y + pad_y - bbox[1]), text, font=font, fill=fg)
    return bw


def draw_bezier_stream(
    draw: ImageDraw.ImageDraw,
    p0: tuple[float, float],
    p1: tuple[float, float],
    p2: tuple[float, float],
    p3: tuple[float, float],
    color: tuple[int, int, int],
    phase: float,
    width: int = 5,
) -> None:
    pts = []
    steps = 48
    for i in range(steps + 1):
        t = i / steps
        mt = 1.0 - t
        x = (mt**3) * p0[0] + 3 * (mt**2) * t * p1[0] + 3 * mt * (t**2) * p2[0] + (t**3) * p3[0]
        y = (mt**3) * p0[1] + 3 * (mt**2) * t * p1[1] + 3 * mt * (t**2) * p2[1] + (t**3) * p3[1]
        pts.append((x, y))
    draw.line(pts, fill=(*color, 75), width=width)
    # Moving luminous pulses along curve
    for k in range(3):
        u = (phase + k / 3.0) % 1.0
        idx = min(steps - 1, int(u * steps))
        px, py = pts[idx]
        r = width + 4
        draw.ellipse([px - r * 1.8, py - r * 1.8, px + r * 1.8, py + r * 1.8], fill=(*color, 65))
        draw.ellipse([px - r, py - r, px + r, py + r], fill=(*color, 245))


def draw_header_bar(
    draw: ImageDraw.ImageDraw,
    fonts: FontBook,
    logo: Image.Image,
    canvas: Image.Image,
    chapter_title: str,
    chapter_idx: int,
    total_chapters: int,
    global_t: float,
    S: int,
) -> None:
    # Top compact branding + chapter indicator bar
    pad = 44 * S
    logo_sz = 38 * S
    canvas.paste(logo, (pad, 26 * S), logo)
    draw.text(
        (pad + logo_sz + 14 * S, 31 * S),
        "JumpUp",
        font=fonts.get("display", 26 * S, 700),
        fill=PAL["fg"],
    )
    draw.text(
        (pad + logo_sz + 126 * S, 36 * S),
        f"·  {chapter_title}",
        font=fonts.get("body", 19 * S, 500),
        fill=PAL["muted"],
    )

    # Right side chapter badge
    badge_txt = f"CHAPTER {chapter_idx} / {total_chapters}"
    f_badge = fonts.get("mono", 15 * S, 600)
    bw = draw.textbbox((0, 0), badge_txt, font=f_badge)[2] + 32 * S
    draw_pill(
        draw,
        (canvas.width - pad - bw, 28 * S),
        badge_txt,
        f_badge,
        PAL["fg"],
        (18, 21, 31, 220),
        (74, 84, 110, 200),
        pad_x=16 * S,
        pad_y=7 * S,
        dot_color=PAL["mint"],
    )

    # Subtle bottom timeline progress strip
    bar_y = canvas.height - 10 * S
    draw.rectangle([0, bar_y, canvas.width, canvas.height], fill=(18, 21, 31, 230))
    prog_w = int(round(canvas.width * clamp01(global_t)))
    draw.rectangle([0, bar_y, prog_w, canvas.height], fill=(*PAL["cobalt"], 255))


def fit_screenshot_card(
    canvas: Image.Image,
    shot: Image.Image,
    box: tuple[int, int, int, int],
    S: int,
    label: str = "",
    fonts: FontBook | None = None,
    border_col: tuple[int, int, int] = (74, 84, 110),
) -> None:
    x0, y0, x1, y1 = box
    w, h = x1 - x0, y1 - y0
    rad = 18 * S

    # Soft drop shadow
    sh = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    sdraw = ImageDraw.Draw(sh)
    sdraw.rounded_rectangle([x0 + 4 * S, y0 + 10 * S, x1 + 4 * S, y1 + 14 * S], radius=rad, fill=(0, 0, 0, 150))
    sh = sh.filter(ImageFilter.GaussianBlur(radius=14 * S))
    canvas_rgba = Image.alpha_composite(canvas.convert("RGBA"), sh)

    # Resize screenshot smoothly to fit box
    scaled = shot.resize((w, h), Image.Resampling.LANCZOS).convert("RGBA")
    mask = Image.new("L", (w, h), 0)
    mdraw = ImageDraw.Draw(mask)
    mdraw.rounded_rectangle([0, 0, w, h], radius=rad, fill=255)
    canvas_rgba.paste(scaled, (x0, y0), mask)

    draw = ImageDraw.Draw(canvas_rgba, "RGBA")
    draw.rounded_rectangle([x0, y0, x1, y1], radius=rad, outline=(*border_col, 220), width=2 * S)
    if label and fonts is not None:
        f_lbl = fonts.get("mono", 14 * S, 500)
        draw_pill(
            draw,
            (x0 + 16 * S, y1 - 44 * S),
            label,
            f_lbl,
            PAL["fg"],
            (7, 8, 11, 225),
            (74, 84, 110, 210),
            pad_x=14 * S,
            pad_y=6 * S,
        )
    canvas.paste(canvas_rgba.convert("RGB"))


# ---------------------------------------------------------------------------
# Poster Generation (jumpup-tour-poster.{png,webp})
# ---------------------------------------------------------------------------
def load_clean_logo_mark() -> Image.Image:
    """Extract the dual-chevron mark from jumpup-logo-transparent.png on a dark rounded tile."""
    raw = Image.open(LOGO_PATH).convert("RGBA")
    mark_only = raw.crop((0, 0, raw.width, 430))
    bbox = mark_only.getbbox()
    if bbox:
        mark_only = mark_only.crop(bbox)
    side = 256
    tile = Image.new("RGBA", (side, side), (0, 0, 0, 0))
    tdraw = ImageDraw.Draw(tile)
    tdraw.rounded_rectangle([8, 8, side - 8, side - 8], radius=52, fill=(13, 13, 17, 255), outline=(46, 52, 68, 255), width=4)
    mw, mh = mark_only.size
    inner = int(side * 0.68)
    scale = min(inner / mw, inner / mh)
    nw, nh = int(round(mw * scale)), int(round(mh * scale))
    resized = mark_only.resize((nw, nh), Image.Resampling.LANCZOS)
    tile.paste(resized, ((side - nw) // 2, (side - nh) // 2), resized)
    return tile


def build_poster(fonts: FontBook, logo_base: Image.Image) -> None:
    S = 2
    W, H = WIDTH * S, HEIGHT * S
    canvas = make_base_backdrop(W, H, PAL["cobalt"])
    logo = logo_base.resize((44 * S, 44 * S), Image.Resampling.LANCZOS)
    draw = ImageDraw.Draw(canvas, "RGBA")

    pad = 64 * S
    canvas.paste(logo, (pad, 52 * S), logo)
    draw.text((pad + 58 * S, 58 * S), "JumpUp", font=fonts.get("display", 32 * S, 700), fill=PAL["fg"])
    badge_txt = "PRODUCT TOUR · 0:23"
    f_badge = fonts.get("mono", 16 * S, 600)
    bw = draw.textbbox((0, 0), badge_txt, font=f_badge)[2] + 62 * S
    draw_pill(
        draw,
        (W - pad - bw, 56 * S),
        badge_txt,
        f_badge,
        PAL["fg"],
        (18, 21, 31, 230),
        (*PAL["cobalt"], 220),
        pad_x=18 * S,
        pad_y=9 * S,
        dot_color=PAL["mint"],
    )

    # Left editorial title column
    draw.text((pad, 146 * S), "Multi-WAN", font=fonts.get("display", 66 * S, 800), fill=PAL["fg"])
    draw.text((pad, 218 * S), "BitTorrent,", font=fonts.get("display", 66 * S, 800), fill=PAL["fg"])
    draw.text((pad, 290 * S), "Unpacked.", font=fonts.get("display", 66 * S, 800), fill=PAL["cobalt_hi"])

    sub = (
        "Direct SO_MARK policy routing,\n"
        "live per-WAN telemetry, and\n"
        "nftables anti-leak isolation."
    )
    draw.multiline_text(
        (pad, 386 * S),
        sub,
        font=fonts.get("body", 21 * S, 400),
        fill=PAL["muted"],
        spacing=8 * S,
    )

    # Verified E3 badge
    draw_pill(
        draw,
        (pad, 514 * S),
        "E3 Dual-WAN: 42.483 Mbps avg · 59.436 Mbps peak",
        fonts.get("mono", 15 * S, 600),
        PAL["mint"],
        (22, 199, 132, 28),
        (22, 199, 132, 150),
        pad_x=16 * S,
        pad_y=10 * S,
    )

    # Right framed authentic UI capture
    ui_dark = Image.open(MEDIA_DIR / "ui-dashboard-dark-desktop.png").convert("RGB")
    fit_screenshot_card(
        canvas,
        ui_dark,
        (578 * S, 146 * S, 1218 * S, 558 * S),
        S,
        label="Illustrative UI preview (jumpup_ui_browser_harness)",
        fonts=fonts,
        border_col=PAL["cobalt"],
    )

    # Bottom chapter strip
    draw = ImageDraw.Draw(canvas, "RGBA")
    ch_labels = [
        ("01", "SO_MARK Routing"),
        ("02", "Embedded Web UI"),
        ("03", "Peers & WAN Drawer"),
        ("04", "Anti-Leak & E1/E3"),
    ]
    cw = (W - 2 * pad - 36 * S) // 4
    cy = 602 * S
    for idx, (num, title) in enumerate(ch_labels):
        cx = pad + idx * (cw + 12 * S)
        draw.rounded_rectangle(
            [cx, cy, cx + cw, cy + 64 * S],
            radius=12 * S,
            fill=(18, 21, 31, 220),
            outline=(74, 84, 110, 170),
            width=2,
        )
        draw.text((cx + 16 * S, cy + 12 * S), num, font=fonts.get("mono", 14 * S, 600), fill=PAL["cobalt_hi"])
        draw.text((cx + 16 * S, cy + 33 * S), title, font=fonts.get("body", 17 * S, 600), fill=PAL["fg"])

    out = canvas.resize((WIDTH, HEIGHT), Image.Resampling.LANCZOS)
    png_path = MEDIA_DIR / "jumpup-tour-poster.png"
    webp_path = MEDIA_DIR / "jumpup-tour-poster.webp"
    out.save(png_path, format="PNG", optimize=True)
    out.save(webp_path, format="WEBP", quality=88, method=6)
    print("  [Poster] Generated jumpup-tour-poster.{png,webp} (1280x720)")


# ---------------------------------------------------------------------------
# WebVTT Captions (jumpup-tour-captions.vtt)
# ---------------------------------------------------------------------------
def build_captions() -> None:
    vtt = """WEBVTT

00:00.000 --> 00:05.500
Multi-WAN discovery and direct SO_MARK policy routing across Ethernet, Wi-Fi, USB tether, and 5G/LTE routing tables 202 to 205.

00:05.500 --> 00:11.500
Embedded local Web UI with live per-WAN throughput telemetry, Dark and Light themes, and instant queue controls (illustrative UI preview from jumpup_ui_browser_harness).

00:11.500 --> 00:17.500
Per-torrent Inspector and Connections drawer: inspect TCP and uTP peer pinning, tracker health, and metered WAN caps.

00:17.500 --> 00:23.000
Unprivileged jumpup daemon paired with jumpup-nethelper nftables anti-leak drops and verified E1, E1b, and E3 dual-WAN recovery: 42.483 Mbps average, 59.436 Mbps peak.
"""
    for tok in STALE_FORBIDDEN_STRINGS:
        if tok in vtt:
            raise AssertionError(f"Forbidden stale token {tok!r} found in WebVTT!")
    out = MEDIA_DIR / "jumpup-tour-captions.vtt"
    out.write_text(vtt, encoding="utf-8")
    print("  [Captions] Generated jumpup-tour-captions.vtt")


# ---------------------------------------------------------------------------
# Deterministic Ambient + Chapter Cue Audio Synthesis (WAV)
# ---------------------------------------------------------------------------
def synthesize_audio_wav(wav_path: Path) -> None:
    sr = 48000
    n_samples = int(round(DURATION_SEC * sr))
    chapter_times = [0.0, 5.5, 11.5, 17.5]
    # Gentle D-minor9 / F-maj7 harmonic pad frequencies (Hz)
    chords = [
        (146.83, 220.00, 261.63, 329.63),  # Ch1: D3, A3, C4, E4
        (174.61, 220.00, 261.63, 349.23),  # Ch2: F3, A3, C4, F4
        (130.81, 196.00, 246.94, 293.66),  # Ch3: C3, G3, B3, D4
        (146.83, 220.00, 293.66, 392.00),  # Ch4: D3, A3, D4, G4
    ]
    chime_freqs = [587.33, 659.25, 783.99, 880.00]

    frames = bytearray()
    for i in range(n_samples):
        t = i / sr
        # Chapter index & local chapter time
        ch = 0
        for idx, ct in enumerate(chapter_times):
            if t >= ct:
                ch = idx
        t_ch = t - chapter_times[ch]

        # Global envelope: smooth fade in (0.6s) and fade out (1.2s)
        env_global = clamp01(t / 0.6) * clamp01((DURATION_SEC - t) / 1.2)

        # Warm ambient pad with subtle stereo detune
        pad_l = 0.0
        pad_r = 0.0
        for k, freq in enumerate(chords[ch]):
            amp = 0.016 / (1.0 + 0.35 * k)
            pad_l += amp * math.sin(2.0 * math.pi * freq * t + 0.2 * k)
            pad_r += amp * math.sin(2.0 * math.pi * (freq * 1.0018) * t + 0.4 * k)

        # Soft chapter transition bell pulse (decays cleanly in 0.85s)
        cue = 0.0
        if t_ch < 0.9:
            c_env = math.sin(math.pi * clamp01(t_ch / 0.04)) * math.exp(-t_ch * 4.8)
            cf = chime_freqs[ch]
            cue = 0.022 * c_env * (
                0.75 * math.sin(2.0 * math.pi * cf * t_ch)
                + 0.25 * math.sin(2.0 * math.pi * (cf * 1.5) * t_ch)
            )

        left = max(-0.85, min(0.85, env_global * (pad_l + cue)))
        right = max(-0.85, min(0.85, env_global * (pad_r + cue)))
        frames.extend(struct.pack("<hh", int(round(left * 32767)), int(round(right * 32767))))

    with wave.open(str(wav_path), "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        wf.writeframes(bytes(frames))
    print("  [Audio] Synthesized 23.0s ambient/cue stereo WAV (-24 dBFS target)")


# ---------------------------------------------------------------------------
# 4-Chapter Video Frame Renderer (1280x720, 30fps)
# ---------------------------------------------------------------------------
def render_chapter_1(
    frame_idx: int,
    t_ch: float,
    ch_dur: float,
    fonts: FontBook,
    logo_sm: Image.Image,
    backdrop: Image.Image,
) -> Image.Image:
    """0.0s - 5.5s: Multi-WAN Discovery & Direct SO_MARK Policy Routing."""
    S = 2
    canvas = backdrop.copy()
    draw = ImageDraw.Draw(canvas, "RGBA")
    pad = 52 * S
    p = clamp01(t_ch / ch_dur)
    in_ease = ease_out_cubic(clamp01(t_ch / 0.7))

    # Left title & technical story
    y_off = int((1.0 - in_ease) * 20 * S)
    draw.text(
        (pad, 108 * S + y_off),
        "Direct SO_MARK",
        font=fonts.get("display", 52 * S, 800),
        fill=PAL["fg"],
    )
    draw.text(
        (pad, 168 * S + y_off),
        "Policy Routing",
        font=fonts.get("display", 52 * S, 800),
        fill=PAL["cobalt_hi"],
    )
    draw.multiline_text(
        (pad, 246 * S),
        "One libtorrent session steers each peer socket\n"
        "via SO_MARK into dedicated kernel ip rule\n"
        "tables — zero VPS detour, zero extra overhead.",
        font=fonts.get("body", 20 * S, 400),
        fill=PAL["muted"],
        spacing=8 * S,
    )

    # Engine source card (left)
    eng_box = [pad, 368 * S, 444 * S, 628 * S]
    draw.rounded_rectangle(eng_box, radius=18 * S, fill=(18, 21, 31, 240), outline=(*PAL["cobalt"], 210), width=2 * S)
    draw.text((pad + 24 * S, 392 * S), "libtorrent 2.1.3 Session", font=fonts.get("display", 22 * S, 700), fill=PAL["fg"])
    draw.text((pad + 24 * S, 424 * S), "Single piece picker · BEP 3 / BEP 52", font=fonts.get("body", 16 * S, 400), fill=PAL["muted"])

    marks = [
        ("Peer Socket A  ->  0x1002", PAL["cobalt_hi"]),
        ("Peer Socket B  ->  0x1003", PAL["violet"]),
        ("Peer Socket C  ->  0x1004", PAL["mint"]),
        ("Peer Socket D  ->  0x1005", PAL["coral"]),
    ]
    for idx, (m_txt, col) in enumerate(marks):
        my = 468 * S + idx * 36 * S
        draw.rounded_rectangle([pad + 20 * S, my, 424 * S, my + 28 * S], radius=8 * S, fill=(12, 14, 20, 235), outline=(*col, 130), width=2)
        draw.text((pad + 34 * S, my + 5 * S), m_txt, font=fonts.get("mono", 14 * S, 500), fill=col)

    # Right WAN cards & animated Bezier streams
    wans = [
        ("enp3s0", "Ethernet", "table 202 · 0x1002", "UP_HEALTHY", PAL["cobalt_hi"], 148 * S),
        ("wlan0", "Wi-Fi", "table 203 · 0x1003", "DEGRADED", PAL["violet"], 276 * S),
        ("enp0s20f0u2", "USB Tether", "table 204 · 0x1004", "UP_HEALTHY", PAL["mint"], 404 * S),
        ("wwan0", "5G / LTE", "table 205 · 0x1005", "STANDBY", PAL["coral"], 532 * S),
    ]
    for idx, (ifname, label, route_txt, state, col, wy) in enumerate(wans):
        card_reveal = ease_out_cubic(clamp01((t_ch - 0.15 * idx) / 0.55))
        if card_reveal <= 0.02:
            continue
        # Bezier stream from engine socket row to WAN card
        sy = 482 * S + idx * 36 * S
        ey = wy + 48 * S
        card_x0 = 706 * S
        card_x1 = 1228 * S
        draw_bezier_stream(
            draw,
            (444 * S, sy),
            (555 * S, sy),
            (595 * S, ey),
            (card_x0, ey),
            col,
            phase=p * 2.4 + idx * 0.21,
            width=4 * S,
        )

        # WAN destination card
        draw.rounded_rectangle(
            [card_x0, wy, card_x1, wy + 98 * S],
            radius=16 * S,
            fill=(18, 21, 31, 240),
            outline=(*col, 185),
            width=2 * S,
        )
        draw.ellipse([card_x0 + 22 * S, wy + 24 * S, card_x0 + 36 * S, wy + 38 * S], fill=col)
        draw.text((card_x0 + 48 * S, wy + 17 * S), f"{label} ({ifname})", font=fonts.get("display", 20 * S, 700), fill=PAL["fg"])
        draw.text((card_x0 + 48 * S, wy + 50 * S), f"ip rule fwmark -> {route_txt}", font=fonts.get("mono", 15 * S, 400), fill=PAL["muted"])
        f_st = fonts.get("mono", 13 * S, 600)
        st_w = draw.textbbox((0, 0), state, font=f_st)[2] + 24 * S
        draw_pill(
            draw,
            (card_x1 - 20 * S - st_w, wy + 22 * S),
            state,
            f_st,
            col,
            (*col, 24),
            (*col, 130),
            pad_x=12 * S,
            pad_y=6 * S,
        )

    draw_header_bar(draw, fonts, logo_sm, canvas, "Multi-WAN Discovery & SO_MARK Routing", 1, 4, t_ch / DURATION_SEC, S)
    return canvas.resize((WIDTH, HEIGHT), Image.Resampling.LANCZOS)


def render_chapter_2(
    t_ch: float,
    ch_dur: float,
    fonts: FontBook,
    logo_sm: Image.Image,
    backdrop: Image.Image,
    ui_dark: Image.Image,
    ui_light: Image.Image,
) -> Image.Image:
    """5.5s - 11.5s: Embedded Local Web UI (Dark & Light live harness captures)."""
    S = 2
    canvas = backdrop.copy()
    draw = ImageDraw.Draw(canvas, "RGBA")
    pad = 52 * S
    in_ease = ease_out_cubic(clamp01(t_ch / 0.65))

    # Left-top editorial copy
    draw.text(
        (pad, 98 * S),
        "Embedded Local Web UI",
        font=fonts.get("display", 42 * S, 800),
        fill=PAL["fg"],
    )
    draw.text(
        (pad, 150 * S),
        "Real-time per-WAN stacked speed telemetry, queue controls, and Light / Dark themes.",
        font=fonts.get("body", 20 * S, 400),
        fill=PAL["muted"],
    )

    # Theme transition indicator
    is_light_phase = t_ch >= 3.0
    theme_wipe = ease_in_out(clamp01((t_ch - 2.8) / 0.65))
    draw_pill(
        draw,
        (986 * S, 102 * S),
        "THEME: LIGHT" if is_light_phase else "THEME: DARK",
        fonts.get("mono", 15 * S, 600),
        PAL["ivory"] if is_light_phase else PAL["fg"],
        (246, 242, 234, 30) if is_light_phase else (0, 82, 255, 36),
        (246, 242, 234, 150) if is_light_phase else (*PAL["cobalt_hi"], 160),
        pad_x=16 * S,
        pad_y=8 * S,
        dot_color=PAL["amber"] if is_light_phase else PAL["cobalt_hi"],
    )

    # Smooth zoom/pan crop of UI capture inside framed stage
    frame_box = (52 * S, 196 * S, 1228 * S, 672 * S)
    bw = frame_box[2] - frame_box[0]
    bh = frame_box[3] - frame_box[1]

    # Gentle Ken Burns zoom from 1.0 to 1.06
    zoom = 1.0 + 0.05 * clamp01(t_ch / ch_dur)
    src_w = int(ui_dark.width / zoom)
    src_h = int(src_w * (bh / bw))
    crop_x = int((ui_dark.width - src_w) * 0.15 * in_ease)
    crop_y = 0

    dark_crop = ui_dark.crop((crop_x, crop_y, crop_x + src_w, min(ui_dark.height, crop_y + src_h)))
    light_crop = ui_light.crop((crop_x, crop_y, crop_x + src_w, min(ui_light.height, crop_y + src_h)))

    if theme_wipe <= 0.001:
        blended = dark_crop
    elif theme_wipe >= 0.999:
        blended = light_crop
    else:
        # Crisp left-to-right wipe transition from Dark to Light UI
        blended = dark_crop.copy()
        split_x = int(blended.width * theme_wipe)
        blended.paste(light_crop.crop((0, 0, split_x, blended.height)), (0, 0))

    fit_screenshot_card(
        canvas,
        blended,
        frame_box,
        S,
        label="Illustrative UI preview (jumpup_ui_browser_harness)",
        fonts=fonts,
        border_col=PAL["cobalt_hi"] if not is_light_phase else PAL["mint"],
    )

    draw = ImageDraw.Draw(canvas, "RGBA")
    draw_header_bar(draw, fonts, logo_sm, canvas, "Embedded Local Web UI", 2, 4, (5.5 + t_ch) / DURATION_SEC, S)
    return canvas.resize((WIDTH, HEIGHT), Image.Resampling.LANCZOS)


def render_chapter_3(
    t_ch: float,
    ch_dur: float,
    fonts: FontBook,
    logo_sm: Image.Image,
    backdrop: Image.Image,
    ui_peers: Image.Image,
    ui_wan: Image.Image,
) -> Image.Image:
    """11.5s - 17.5s: Torrent Inspector, Trackers & Per-Socket TCP/uTP Pinning."""
    S = 2
    canvas = backdrop.copy()
    draw = ImageDraw.Draw(canvas, "RGBA")
    pad = 52 * S

    show_wan = t_ch >= 3.0
    draw.text(
        (pad, 98 * S),
        "Connections & WAN Policy Drawer" if show_wan else "Torrent Inspector & Per-Socket Pinning",
        font=fonts.get("display", 40 * S, 800),
        fill=PAL["fg"],
    )
    draw.text(
        (pad, 148 * S),
        (
            "Inspect per-WAN RTT, loss, metered caps, and outbound-only rules on live interfaces."
            if show_wan
            else "Inspect active TCP & uTP peer sockets, bound WAN interfaces, and tracker status."
        ),
        font=fonts.get("body", 20 * S, 400),
        fill=PAL["muted"],
    )

    # Active screenshot on left/center (920px wide) + callout stack on right
    active_shot = ui_wan if show_wan else ui_peers
    sub_t = t_ch - (3.0 if show_wan else 0.0)
    zoom = 1.0 + 0.04 * clamp01(sub_t / 3.0)
    frame_box = (52 * S, 198 * S, 916 * S, 672 * S)
    bw = frame_box[2] - frame_box[0]
    bh = frame_box[3] - frame_box[1]
    src_w = int(active_shot.width / zoom)
    src_h = min(active_shot.height, int(src_w * (bh / bw)))
    crop_x = int(active_shot.width - src_w) if not show_wan else 0
    crop_y = int(active_shot.height * 0.14) if show_wan else 0
    cropped = active_shot.crop((crop_x, crop_y, crop_x + src_w, min(active_shot.height, crop_y + src_h)))

    fit_screenshot_card(
        canvas,
        cropped,
        frame_box,
        S,
        label="Illustrative UI preview (jumpup_ui_browser_harness)",
        fonts=fonts,
        border_col=PAL["mint"] if show_wan else PAL["violet"],
    )

    # Right callout cards
    draw = ImageDraw.Draw(canvas, "RGBA")
    cx0, cx1 = 942 * S, 1228 * S
    callouts = (
        [
            ("enp0s20f0u2", "USB Tether · Metered", "Cap: 10 GiB · Outbound-only", PAL["mint"]),
            ("enp3s0", "Wired Ethernet", "11.4 ms RTT · 0.1% loss", PAL["cobalt_hi"]),
            ("wlan0", "Wi-Fi Link", "Degraded backoff active", PAL["amber"]),
        ]
        if show_wan
        else [
            ("198.51.100.24", "enp3s0 · TCP", "9.6 MB/s DL · Peer pinned", PAL["cobalt_hi"]),
            ("203.0.113.45", "enp0s20f0u2 · uTP", "6.4 MB/s DL · Bound socket", PAL["mint"]),
            ("192.0.2.99", "wlan0 · TCP", "2.4 MB/s DL · Weighted share", PAL["violet"]),
        ]
    )
    for idx, (title, sub1, sub2, col) in enumerate(callouts):
        cy = 204 * S + idx * 144 * S
        draw.rounded_rectangle(
            [cx0, cy, cx1, cy + 124 * S],
            radius=14 * S,
            fill=(18, 21, 31, 240),
            outline=(*col, 190),
            width=2 * S,
        )
        draw.text((cx0 + 18 * S, cy + 16 * S), title, font=fonts.get("mono", 17 * S, 600), fill=col)
        draw.text((cx0 + 18 * S, cy + 48 * S), sub1, font=fonts.get("display", 19 * S, 700), fill=PAL["fg"])
        draw.text((cx0 + 18 * S, cy + 82 * S), sub2, font=fonts.get("body", 15 * S, 400), fill=PAL["muted"])

    draw_header_bar(draw, fonts, logo_sm, canvas, "Inspector, Trackers & WAN Controls", 3, 4, (11.5 + t_ch) / DURATION_SEC, S)
    return canvas.resize((WIDTH, HEIGHT), Image.Resampling.LANCZOS)


def render_chapter_4(
    t_ch: float,
    ch_dur: float,
    fonts: FontBook,
    logo_sm: Image.Image,
    backdrop: Image.Image,
) -> Image.Image:
    """17.5s - 23.0s: Privilege Separation, nftables Anti-Leak & Verified E1/E1b/E3 Results."""
    S = 2
    canvas = backdrop.copy()
    draw = ImageDraw.Draw(canvas, "RGBA")
    pad = 52 * S
    bar_grow = ease_out_cubic(clamp01(t_ch / 1.1))

    draw.text(
        (pad, 98 * S),
        "Anti-Leak Security & Verified Benchmarks",
        font=fonts.get("display", 42 * S, 800),
        fill=PAL["fg"],
    )
    draw.text(
        (pad, 150 * S),
        "Unprivileged daemon + CAP_NET_ADMIN helper + physical Arch Linux kernel 7.3.9 runs (2026-12-25).",
        font=fonts.get("body", 19 * S, 400),
        fill=PAL["muted"],
    )

    # Left column: Privilege & nftables Anti-Leak Stack
    lx0, lx1 = pad, 560 * S
    draw.rounded_rectangle([lx0, 206 * S, lx1, 646 * S], radius=18 * S, fill=(18, 21, 31, 240), outline=(*PAL["coral"], 180), width=2 * S)
    draw.text((lx0 + 26 * S, 232 * S), "Privilege Separation & Anti-Leak", font=fonts.get("display", 24 * S, 700), fill=PAL["fg"])

    layers = [
        ("jumpup (unprivileged)", "libtorrent + Web UI + SO_MARK", PAL["cobalt_hi"]),
        ("jumpup-nethelper (CAP_NET_ADMIN)", "AF_UNIX + Polkit · ip rule tables 200+", PAL["violet"]),
        ("nftables inet jumpup_antileak", "Drops unmarked or disabled-WAN egress", PAL["coral"]),
        ("Recovery Manager", "Drains dead sockets · WARMUP 0.25x", PAL["mint"]),
    ]
    for idx, (head, desc, col) in enumerate(layers):
        ly = 286 * S + idx * 84 * S
        draw.rounded_rectangle([lx0 + 24 * S, ly, lx1 - 24 * S, ly + 68 * S], radius=12 * S, fill=(12, 14, 20, 240), outline=(*col, 150), width=2)
        draw.ellipse([lx0 + 40 * S, ly + 25 * S, lx0 + 54 * S, ly + 39 * S], fill=col)
        draw.text((lx0 + 66 * S, ly + 13 * S), head, font=fonts.get("mono", 16 * S, 600), fill=col)
        draw.text((lx0 + 66 * S, ly + 38 * S), desc, font=fonts.get("body", 15 * S, 400), fill=PAL["muted"])

    # Right column: Verified Real-World Benchmarks (docs/TEST_RESULTS.md §4)
    rx0, rx1 = 590 * S, 1228 * S
    draw.rounded_rectangle([rx0, 206 * S, rx1, 646 * S], radius=18 * S, fill=(18, 21, 31, 240), outline=(*PAL["mint"], 180), width=2 * S)
    draw.text((rx0 + 28 * S, 232 * S), "Measured Dual-WAN (debian-13.8.0 ISO)", font=fonts.get("display", 24 * S, 700), fill=PAL["fg"])
    draw.text((rx0 + 28 * S, 264 * S), "794,820,608 B · SHA-256 verified · E2, E4–E10 remain NOT TESTED", font=fonts.get("mono", 13 * S, 400), fill=PAL["muted"])

    runs = [
        ("E1 · wlan0 Wi-Fi only", 37.853, 44.496, "206.27s", PAL["violet"]),
        ("E1b · enp0s20f0u2 USB Tether", 40.526, 56.705, "201.64s", PAL["cobalt_hi"]),
        ("E3 · Dual-WAN (Wi-Fi + USB)", 42.483, 59.436, "183.23s", PAL["mint"]),
    ]
    max_mbps = 62.0
    bar_x0 = rx0 + 28 * S
    bar_max_w = (rx1 - rx0) - 56 * S
    for idx, (label, avg_v, peak_v, dur_s, col) in enumerate(runs):
        ry = 310 * S + idx * 102 * S
        draw.text((bar_x0, ry), label, font=fonts.get("body", 19 * S, 700), fill=PAL["fg"])
        metric_txt = f"{avg_v:.3f} avg · {peak_v:.3f} peak · {dur_s}"
        f_met = fonts.get("mono", 13 * S, 600)
        mw = draw.textbbox((0, 0), metric_txt, font=f_met)[2]
        draw.text((rx1 - 28 * S - mw, ry + 4 * S), metric_txt, font=f_met, fill=col)

        # Peak faint track + Avg solid bar
        track_y = ry + 34 * S
        draw.rounded_rectangle([bar_x0, track_y, bar_x0 + bar_max_w, track_y + 34 * S], radius=8 * S, fill=(12, 14, 20, 240))
        peak_w = max(12 * S, int(bar_max_w * (peak_v / max_mbps) * bar_grow))
        avg_w = max(12 * S, int(bar_max_w * (avg_v / max_mbps) * bar_grow))
        draw.rounded_rectangle([bar_x0, track_y, bar_x0 + peak_w, track_y + 34 * S], radius=8 * S, fill=(*col, 70))
        draw.rounded_rectangle([bar_x0, track_y, bar_x0 + avg_w, track_y + 34 * S], radius=8 * S, fill=(*col, 235))

    draw.text(
        (rx0 + 28 * S, 614 * S),
        "0 peers leaked on disabled WANs · Arch Linux 7.3.9-arch1-1",
        font=fonts.get("mono", 14 * S, 500),
        fill=PAL["mint"],
    )

    draw_header_bar(draw, fonts, logo_sm, canvas, "Anti-Leak Security & Verified Benchmarks", 4, 4, (17.5 + t_ch) / DURATION_SEC, S)
    return canvas.resize((WIDTH, HEIGHT), Image.Resampling.LANCZOS)


def generate_tour_videos_and_assets() -> None:
    fonts = FontBook()
    logo_base = load_clean_logo_mark()
    logo_sm = logo_base.resize((38 * 2, 38 * 2), Image.Resampling.LANCZOS)

    ui_dark = Image.open(MEDIA_DIR / "ui-dashboard-dark-desktop.png").convert("RGB")
    ui_light = Image.open(MEDIA_DIR / "ui-dashboard-light-desktop.png").convert("RGB")
    ui_peers = Image.open(MEDIA_DIR / "ui-inspector-peers-dark.png").convert("RGB")
    ui_wan = Image.open(MEDIA_DIR / "ui-wan-drawer-dark.png").convert("RGB")

    # Build poster + captions first
    build_poster(fonts, logo_base)
    build_captions()

    # Pre-render backdrops per chapter accent at 2x resolution
    bg_ch1 = make_base_backdrop(WIDTH * 2, HEIGHT * 2, PAL["cobalt"])
    bg_ch2 = make_base_backdrop(WIDTH * 2, HEIGHT * 2, PAL["violet"])
    bg_ch3 = make_base_backdrop(WIDTH * 2, HEIGHT * 2, PAL["mint"])
    bg_ch4 = make_base_backdrop(WIDTH * 2, HEIGHT * 2, PAL["coral"])

    tmp_dir = Path(tempfile.mkdtemp(prefix="jumpup-tour-encode-"))
    try:
        wav_path = tmp_dir / "tour_audio.wav"
        synthesize_audio_wav(wav_path)

        raw_video_path = tmp_dir / "tour_raw_lossless.mp4"
        # Pipe all 690 RGB24 frames into a fast lossless intermediate H.264 file, then encode VP9+Opus & H.264+AAC
        raw_cmd = [
            str(FFMPEG_BIN),
            "-y",
            "-f", "rawvideo",
            "-vcodec", "rawvideo",
            "-pix_fmt", "rgb24",
            "-s", f"{WIDTH}x{HEIGHT}",
            "-r", str(FPS),
            "-i", "pipe:0",
            "-c:v", "libx264",
            "-preset", "ultrafast",
            "-crf", "0",
            "-pix_fmt", "yuv444p",
            str(raw_video_path),
        ]
        proc = subprocess.Popen(raw_cmd, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        assert proc.stdin is not None
        print(f"[Video] Rendering {TOTAL_FRAMES} frames (1280x720 @ {FPS}fps)...")
        for f in range(TOTAL_FRAMES):
            t = f / FPS
            if t < 5.5:
                img = render_chapter_1(f, t, 5.5, fonts, logo_sm, bg_ch1)
            elif t < 11.5:
                img = render_chapter_2(t - 5.5, 6.0, fonts, logo_sm, bg_ch2, ui_dark, ui_light)
            elif t < 17.5:
                img = render_chapter_3(t - 11.5, 6.0, fonts, logo_sm, bg_ch3, ui_peers, ui_wan)
            else:
                img = render_chapter_4(t - 17.5, 5.5, fonts, logo_sm, bg_ch4)
            proc.stdin.write(img.tobytes())
            if (f + 1) % 150 == 0:
                print(f"  rendered {f + 1}/{TOTAL_FRAMES} frames")
        proc.stdin.close()
        stderr_out = proc.stderr.read().decode("utf-8", errors="replace") if proc.stderr else ""
        if proc.wait() != 0:
            raise RuntimeError(f"ffmpeg raw capture failed:\n{stderr_out}")

        webm_path = MEDIA_DIR / "jumpup-tour.webm"
        mp4_path = MEDIA_DIR / "jumpup-tour.mp4"

        print("[Video] Encoding jumpup-tour.webm (VP9 + Opus)...")
        subprocess.run(
            [
                str(FFMPEG_BIN),
                "-y",
                "-i", str(raw_video_path),
                "-i", str(wav_path),
                "-c:v", "libvpx-vp9",
                "-b:v", "0",
                "-crf", "33",
                "-row-mt", "1",
                "-deadline", "good",
                "-cpu-used", "2",
                "-pix_fmt", "yuv420p",
                "-c:a", "libopus",
                "-b:a", "64k",
                "-shortest",
                str(webm_path),
            ],
            check=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
        )

        print("[Video] Encoding jumpup-tour.mp4 (H.264 + AAC +faststart)...")
        subprocess.run(
            [
                str(FFMPEG_BIN),
                "-y",
                "-i", str(raw_video_path),
                "-i", str(wav_path),
                "-c:v", "libx264",
                "-preset", "slow",
                "-crf", "24",
                "-pix_fmt", "yuv420p",
                "-movflags", "+faststart",
                "-c:a", "aac",
                "-b:a", "96k",
                "-shortest",
                str(mp4_path),
            ],
            check=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
        )
    finally:
        shutil.rmtree(tmp_dir, ignore_errors=True)


# ---------------------------------------------------------------------------
# Verification Summary
# ---------------------------------------------------------------------------
def verify_generated_outputs() -> None:
    expected_images = [
        ("ui-dashboard-dark-desktop", (1440, 900)),
        ("ui-dashboard-light-desktop", (1440, 900)),
        ("ui-inspector-peers-dark", (1440, 900)),
        ("ui-wan-drawer-dark", (1440, 900)),
        ("ui-dashboard-dark-mobile", (390, 844)),
        ("ui-dashboard-light-mobile", (390, 844)),
        ("jumpup-tour-poster", (1280, 720)),
    ]
    print("\n[Verify] Image dimensions & non-blank pixel variance:")
    for stem, exp_size in expected_images:
        for ext in ("png", "webp"):
            p = MEDIA_DIR / f"{stem}.{ext}"
            if not p.exists():
                raise FileNotFoundError(f"Missing output image: {p}")
            with Image.open(p) as im:
                if im.size != exp_size:
                    raise AssertionError(f"{p.name}: expected {exp_size}, got {im.size}")
                extrema = im.convert("RGB").getextrema()
                if all(lo == hi for lo, hi in extrema):
                    raise AssertionError(f"{p.name}: blank solid image!")
            print(f"  OK {p.name:36s} {exp_size[0]}x{exp_size[1]}  {p.stat().st_size:8d} bytes")

    vtt_path = MEDIA_DIR / "jumpup-tour-captions.vtt"
    vtt_text = vtt_path.read_text(encoding="utf-8")
    if not vtt_text.startswith("WEBVTT"):
        raise AssertionError("jumpup-tour-captions.vtt missing WEBVTT header")
    cue_count = len(re.findall(r"\d{2}:\d{2}\.\d{3}\s+-->\s+\d{2}:\d{2}\.\d{3}", vtt_text))
    if cue_count != 4:
        raise AssertionError(f"Expected 4 WebVTT cues, found {cue_count}")
    print(f"  OK {vtt_path.name:36s} {cue_count} cues      {vtt_path.stat().st_size:8d} bytes")

    video_limits = [
        ("jumpup-tour.webm", 2.0 * 1024 * 1024, "vp9", "opus"),
        ("jumpup-tour.mp4", 2.5 * 1024 * 1024, "h264", "aac"),
    ]
    print("\n[Verify] Video ffprobe & size checks:")
    for name, max_bytes, exp_v, exp_a in video_limits:
        p = MEDIA_DIR / name
        sz = p.stat().st_size
        if sz > max_bytes:
            raise AssertionError(f"{name} exceeds size budget: {sz} > {int(max_bytes)}")
        probe = subprocess.run(
            [
                str(FFPROBE_BIN),
                "-v", "error",
                "-show_entries", "stream=codec_type,codec_name,width,height,pix_fmt,r_frame_rate:format=duration,size",
                "-of", "json",
                str(p),
            ],
            check=True,
            capture_output=True,
            text=True,
        )
        info = json.loads(probe.stdout)
        streams = info.get("streams", [])
        v_streams = [s for s in streams if s.get("codec_type") == "video"]
        a_streams = [s for s in streams if s.get("codec_type") == "audio"]
        if len(v_streams) != 1 or len(a_streams) != 1:
            raise AssertionError(f"{name}: expected 1 video + 1 audio stream, got {streams}")
        vs, aus = v_streams[0], a_streams[0]
        if vs.get("codec_name") != exp_v or aus.get("codec_name") != exp_a:
            raise AssertionError(f"{name}: codec mismatch {vs.get('codec_name')}/{aus.get('codec_name')}")
        if (vs.get("width"), vs.get("height")) != (WIDTH, HEIGHT) or vs.get("pix_fmt") != "yuv420p":
            raise AssertionError(f"{name}: unexpected geometry/pix_fmt {vs}")
        dur = float(info["format"]["duration"])
        if not (22.0 <= dur <= 24.0):
            raise AssertionError(f"{name}: unexpected duration {dur}s")
        print(
            f"  OK {name:20s} {sz / (1024 * 1024):.3f} MiB  "
            f"video={vs['codec_name']} {vs['width']}x{vs['height']} {vs['pix_fmt']}@{vs['r_frame_rate']}  "
            f"audio={aus['codec_name']}  dur={dur:.2f}s"
        )


def main() -> int:
    capture_authentic_ui_screenshots()
    generate_tour_videos_and_assets()
    verify_generated_outputs()
    return 0


if __name__ == "__main__":
    sys.exit(main())
