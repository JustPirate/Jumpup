#!/usr/bin/env node
/**
 * Automated Headless Brave (CDP), Static Asset, Link, SHA-256, and Responsive Geometry
 * Verification Suite for the JumpUp Public Project & Download Website (`website/`).
 *
 * Uses ONLY Node.js v26+ stdlib (node:http, node:fs, node:path, node:child_process,
 * fetch, WebSocket) — zero external npm dependencies.
 *
 * Usage:
 *   node tests/website/verify_website.mjs [options]
 *
 * Options:
 *   --screenshot-dir <dir>   Write PNG screenshots (desktop-1440.png, desktop-download-1440.png,
 *                            mobile-390.png, and desktop-light-1440.png if theme toggle exists)
 *   --brave <path>           Path to Brave browser binary (default: /opt/brave-bin/brave)
 *   --site-dir <dir>         Path to static website root (default: website)
 *   --verbose                Print detailed step logs
 *   -h, --help               Show usage
 */

import { spawn } from "node:child_process";
import fs from "node:fs";
import http from "node:http";
import os from "node:os";
import path from "node:path";
import process from "node:process";

const EXPECTED_ARTIFACTS = [
  {
    platform: "linux",
    distro: "arch",
    filename: "jumpup-0.1.0-1-x86_64.pkg.tar.zst",
    sha256: "feb62f24609a8c505126ea520f0b1a13d51bba0d3353ae634f24f0f76847f89a",
  },
  {
    platform: "linux",
    distro: "debian",
    filename: "jumpup_0.1.0-1_amd64.deb",
    sha256: "8f4e61d5ce3c99db1aab80b4fd0c000aeb16bd114b52c1b8e08f15737e778b14",
  },
  {
    platform: "linux",
    distro: "fedora",
    filename: "jumpup-0.1.0-1.fc45.x86_64.rpm",
    sha256: "4c763d7498765fd820ebb5ded714eec17a366b2e76f59785ce38c4ab8f3251d4",
  },
  {
    platform: "linux",
    distro: "appimage",
    filename: "JumpUp-0.1.0-x86_64.AppImage",
    sha256: "1224eb5bf9caf9c6c97bed42f6b3b1ecec53d843de0413358c07a9f80bb6d060",
  },
  {
    platform: "linux",
    distro: "portable",
    filename: "jumpup-0.1.0-linux-x86_64.tar.xz",
    sha256: "88c22d453db0bc3e11a5c08803109d91c67207db654d077187be7b00fcbc6090",
  },
  {
    platform: "windows",
    filename: "jumpup-0.1.0-windows-AMD64.exe",
    sha256: "4337fd3682d28258e15918548fd0d5ff6212f2aa0c5776f200870914f1de54fe",
  },
  {
    platform: "windows",
    filename: "jumpup-0.1.0-windows-AMD64.zip",
    sha256: "fc3ce3c0ee0e8abce97f31049d90a9e19e2302594a425ead6e10a9112ab5f5aa",
  },
  {
    platform: "macos",
    filename: "jumpup-0.1.0-macos-arm64.dmg",
    sha256: "994ec342414b17fa9aec05a76f2ed880060bfe3a7f10759ae60e5a1bb1f2c272",
  },
  {
    platform: "macos",
    filename: "jumpup-0.1.0-macos-arm64.tar.gz",
    sha256: "0b4b2fd09ecfebe920db57e1b0493ab72087ef863bfe2233ebe86f55de5ed1e7",
  },
];

const STALE_FORBIDDEN_STRINGS = [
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
];

function findStaleForbiddenMatches(text, tokens = STALE_FORBIDDEN_STRINGS) {
  const matches = [];
  for (const token of tokens) {
    if (text.includes(token)) {
      matches.push(token);
    }
  }
  return matches;
}

function checkRawWebsiteStaleMetrics(siteDirAbs) {
  const targetFiles = ["index.html", "app.js"];
  const found = [];
  for (const rel of targetFiles) {
    const abs = path.join(siteDirAbs, rel);
    assert(fs.existsSync(abs), `Required website source file missing: ${abs}`);
    const content = fs.readFileSync(abs, "utf8");
    for (const token of findStaleForbiddenMatches(content)) {
      found.push(`${rel}:${token}`);
    }
  }
  assert(
    found.length === 0,
    `Stale 2026-12-10/11 metrics found in raw website source: ${found.join(", ")}`
  );
}

const MIME_TYPES = new Map([
  [".html", "text/html; charset=utf-8"],
  [".htm", "text/html; charset=utf-8"],
  [".css", "text/css; charset=utf-8"],
  [".js", "application/javascript; charset=utf-8"],
  [".mjs", "application/javascript; charset=utf-8"],
  [".svg", "image/svg+xml"],
  [".png", "image/png"],
  [".jpg", "image/jpeg"],
  [".jpeg", "image/jpeg"],
  [".webp", "image/webp"],
  [".ico", "image/x-icon"],
  [".woff2", "font/woff2"],
  [".woff", "font/woff"],
  [".ttf", "font/ttf"],
  [".json", "application/json; charset=utf-8"],
  [".webmanifest", "application/manifest+json; charset=utf-8"],
  [".txt", "text/plain; charset=utf-8"],
]);

function usage() {
  process.stdout.write(
    [
      "Usage: node tests/website/verify_website.mjs [options]",
      "",
      "Options:",
      "  --screenshot-dir <dir>   Output directory for PNG screenshots",
      "  --brave <path>           Path to Brave binary (default: /opt/brave-bin/brave)",
      "  --site-dir <dir>         Website root directory (default: website)",
      "  --verbose                Enable verbose step logging",
      "  -h, --help               Show usage",
      "",
    ].join("\n")
  );
}

function parseArgs(argv) {
  const opts = {
    screenshotDir: "",
    brave: "/opt/brave-bin/brave",
    siteDir: "website",
    verbose: false,
  };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === "--screenshot-dir" && i + 1 < argv.length) {
      opts.screenshotDir = argv[++i];
    } else if (a === "--brave" && i + 1 < argv.length) {
      opts.brave = argv[++i];
    } else if (a === "--site-dir" && i + 1 < argv.length) {
      opts.siteDir = argv[++i];
    } else if (a === "--verbose") {
      opts.verbose = true;
    } else if (a === "-h" || a === "--help") {
      usage();
      process.exit(0);
    } else {
      throw new Error(`Unknown or incomplete argument: ${a}`);
    }
  }
  return opts;
}

function assert(cond, msg) {
  if (!cond) {
    throw new Error(`Assertion failed: ${msg}`);
  }
}

async function sleep(ms) {
  await new Promise((r) => setTimeout(r, ms));
}

async function waitFor(fn, timeoutMs = 8000, intervalMs = 80, label = "condition") {
  const deadline = Date.now() + timeoutMs;
  let lastErr = null;
  while (Date.now() < deadline) {
    try {
      const val = await fn();
      if (val) return val;
    } catch (e) {
      lastErr = e;
    }
    await sleep(intervalMs);
  }
  if (lastErr) {
    throw new Error(`Timed out waiting for ${label}: ${lastErr.message}`);
  }
  throw new Error(`Timed out waiting for ${label}`);
}

class CdpClient {
  constructor(wsUrl) {
    this.wsUrl = wsUrl;
    this.ws = null;
    this.nextId = 1;
    this.pending = new Map();
    this.listeners = new Map();
  }

  async connect() {
    this.ws = new WebSocket(this.wsUrl);
    await new Promise((resolve, reject) => {
      const onOpen = () => {
        cleanup();
        resolve();
      };
      const onError = (ev) => {
        cleanup();
        reject(new Error(`CDP WebSocket error: ${ev.message || "connect failed"}`));
      };
      const cleanup = () => {
        this.ws.removeEventListener("open", onOpen);
        this.ws.removeEventListener("error", onError);
      };
      this.ws.addEventListener("open", onOpen);
      this.ws.addEventListener("error", onError);
    });

    this.ws.addEventListener("message", (ev) => {
      const msg = JSON.parse(String(ev.data));
      if (msg.id !== undefined) {
        const entry = this.pending.get(msg.id);
        if (entry) {
          this.pending.delete(msg.id);
          if (msg.error) {
            entry.reject(new Error(`CDP ${entry.method} error: ${msg.error.message}`));
          } else {
            entry.resolve(msg.result || {});
          }
        }
      } else if (msg.method) {
        const list = this.listeners.get(msg.method);
        if (list) {
          for (const fn of list) fn(msg.params || {});
        }
      }
    });
  }

  on(method, fn) {
    if (!this.listeners.has(method)) this.listeners.set(method, []);
    this.listeners.get(method).push(fn);
  }

  send(method, params = {}) {
    const id = this.nextId++;
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject, method });
      this.ws.send(JSON.stringify({ id, method, params }));
    });
  }

  async eval(expression) {
    const res = await this.send("Runtime.evaluate", {
      expression,
      awaitPromise: true,
      returnByValue: true,
    });
    if (res.exceptionDetails) {
      const desc =
        res.exceptionDetails.exception?.description ||
        res.exceptionDetails.text ||
        "evaluation exception";
      throw new Error(`JS evaluation error: ${desc}`);
    }
    return res.result ? res.result.value : undefined;
  }

  async close() {
    if (this.ws && this.ws.readyState <= 1) {
      this.ws.close();
    }
  }
}

function startStaticServer(siteDir, log) {
  const siteRoot = fs.realpathSync(siteDir);
  const server = http.createServer((req, res) => {
    const method = (req.method || "GET").toUpperCase();
    if (method !== "GET" && method !== "HEAD") {
      res.writeHead(405, { "Content-Type": "text/plain; charset=utf-8" });
      res.end("Method Not Allowed");
      return;
    }

    const rawPath = (req.url || "/").split("?")[0].split("#")[0];
    if (
      rawPath.includes("..") ||
      rawPath.includes("\\") ||
      rawPath.includes("\0")
    ) {
      res.writeHead(404, { "Content-Type": "text/plain; charset=utf-8" });
      res.end("Not Found");
      return;
    }

    let decodedPath;
    try {
      decodedPath = decodeURIComponent(rawPath);
    } catch {
      res.writeHead(404, { "Content-Type": "text/plain; charset=utf-8" });
      res.end("Not Found");
      return;
    }

    if (
      decodedPath.includes("..") ||
      decodedPath.includes("\\") ||
      decodedPath.includes("\0")
    ) {
      res.writeHead(404, { "Content-Type": "text/plain; charset=utf-8" });
      res.end("Not Found");
      return;
    }

    const rel = decodedPath.replace(/^\/+/, "") || "index.html";
    let candidate = path.resolve(siteRoot, rel);
    const relCheck = path.relative(siteRoot, candidate);
    if (relCheck.startsWith("..") || path.isAbsolute(relCheck)) {
      res.writeHead(404, { "Content-Type": "text/plain; charset=utf-8" });
      res.end("Not Found");
      return;
    }

    let stat;
    try {
      stat = fs.statSync(candidate);
      if (stat.isDirectory()) {
        candidate = path.join(candidate, "index.html");
        stat = fs.statSync(candidate);
      }
      if (!stat.isFile()) {
        res.writeHead(404, { "Content-Type": "text/plain; charset=utf-8" });
        res.end("Not Found");
        return;
      }
      const realCandidate = fs.realpathSync(candidate);
      const realRel = path.relative(siteRoot, realCandidate);
      if (realRel.startsWith("..") || path.isAbsolute(realRel)) {
        res.writeHead(404, { "Content-Type": "text/plain; charset=utf-8" });
        res.end("Not Found");
        return;
      }
    } catch {
      res.writeHead(404, { "Content-Type": "text/plain; charset=utf-8" });
      res.end("Not Found");
      return;
    }

    const ext = path.extname(candidate).toLowerCase();
    const contentType = MIME_TYPES.get(ext) || "application/octet-stream";
    res.writeHead(200, {
      "Content-Type": contentType,
      "Content-Length": stat.size,
      "Cache-Control": "no-store",
    });
    if (method === "HEAD") {
      res.end();
      return;
    }
    fs.createReadStream(candidate).pipe(res);
  });

  return new Promise((resolve, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", () => {
      const addr = server.address();
      assert(addr && typeof addr === "object", "Static server failed to bind");
      const baseUrl = `http://127.0.0.1:${addr.port}`;
      log(`Static server serving ${siteRoot} at ${baseUrl}`);
      resolve({ server, port: addr.port, baseUrl, siteRoot });
    });
  });
}

async function startBrave(bravePath, userDataDir, log) {
  if (!fs.existsSync(bravePath)) {
    throw new Error(`Brave binary not found at ${bravePath}`);
  }
  const child = spawn(
    bravePath,
    [
      "--headless",
      "--remote-debugging-port=0",
      "--no-sandbox",
      "--disable-gpu",
      "--disable-dev-shm-usage",
      "--no-first-run",
      "--no-default-browser-check",
      `--user-data-dir=${userDataDir}`,
      "--window-size=1440,900",
      "about:blank",
    ],
    { stdio: ["ignore", "pipe", "pipe"] }
  );

  let stderrBuf = "";
  let cdpPort = 0;
  const ready = new Promise((resolve, reject) => {
    const timer = setTimeout(() => {
      reject(new Error(`Brave CDP did not listen within 10s. stderr: ${stderrBuf}`));
    }, 10000);
    child.on("exit", (code) => {
      if (!cdpPort) {
        clearTimeout(timer);
        reject(new Error(`Brave exited early (${code}). stderr: ${stderrBuf}`));
      }
    });
    child.stderr.on("data", (d) => {
      stderrBuf += d.toString();
      const m = stderrBuf.match(/DevTools listening on ws:\/\/127\.0\.0\.1:(\d+)\//);
      if (m && !cdpPort) {
        cdpPort = Number.parseInt(m[1], 10);
        clearTimeout(timer);
        resolve(cdpPort);
      }
    });
  });

  const port = await ready;
  const targetsRes = await fetch(`http://127.0.0.1:${port}/json/list`);
  const targets = await targetsRes.json();
  const pageTarget = targets.find((t) => t.type === "page") || targets[0];
  assert(pageTarget && pageTarget.webSocketDebuggerUrl, "No CDP page target found");
  log(`Brave CDP listening on port ${port}`);
  return { child, port, pageWsUrl: pageTarget.webSocketDebuggerUrl };
}

async function stopChild(child) {
  if (!child || child.exitCode !== null) return;
  try {
    child.kill("SIGTERM");
  } catch {
    // ignore
  }
  await Promise.race([
    new Promise((resolve) => child.once("exit", resolve)),
    sleep(1500),
  ]);
  if (child.exitCode === null) {
    try {
      child.kill("SIGKILL");
    } catch {
      // ignore
    }
  }
}

async function setViewport(cdp, width, height) {
  await cdp.send("Emulation.setDeviceMetricsOverride", {
    width,
    height,
    deviceScaleFactor: 1,
    mobile: width <= 480,
  });
  await sleep(180);
}

async function capturePng(cdp, outPath) {
  await sleep(120);
  const { data } = await cdp.send("Page.captureScreenshot", {
    format: "png",
    fromSurface: true,
  });
  fs.writeFileSync(outPath, Buffer.from(data, "base64"));
}

async function checkResponsiveGeometry(cdp, label) {
  const geom = await cdp.eval(`(() => {
    const isVisible = (el) => {
      if (!el || el.closest("[aria-hidden='true'], [inert]")) return false;
      const st = getComputedStyle(el);
      if (st.display === "none" || st.visibility === "hidden" || Number(st.opacity) === 0) return false;
      const r = el.getBoundingClientRect();
      return r.width > 0.5 && r.height > 0.5;
    };
    const rectsOverlap = (a, b) => {
      const x = Math.min(a.right, b.right) - Math.max(a.left, b.left);
      const y = Math.min(a.bottom, b.bottom) - Math.max(a.top, b.top);
      return x > 2 && y > 2;
    };
    const vw = window.innerWidth;
    const sw = document.documentElement.scrollWidth;
    const docOverflow = sw > vw;
    const bodyFontSize = Number.parseFloat(getComputedStyle(document.body).fontSize || "0");

    // Collect interactive controls in header, nav, hero CTAs, and tablists
    const selectors = [
      "header a",
      "header button",
      "nav a",
      "nav button",
      "[role='tablist'] [role='tab']",
      "main > section:first-of-type a",
      "main > section:first-of-type button",
      ".hero a",
      ".hero button"
    ];
    const seen = new Set();
    const controls = [];
    for (const sel of selectors) {
      for (const el of document.querySelectorAll(sel)) {
        if (seen.has(el)) continue;
        seen.add(el);
        if (!isVisible(el)) continue;
        const r = el.getBoundingClientRect();
        // Skip off-canvas closed drawer items clipped via transform outside viewport unless visible in layout
        if (r.width === 0 || r.height === 0) continue;
        controls.push({
          el,
          tag: el.tagName.toLowerCase(),
          text: (el.textContent || el.getAttribute("aria-label") || el.id || sel).replace(/\\s+/g, " ").trim().slice(0, 40),
          rect: r.toJSON(),
        });
      }
    }

    const overlaps = [];
    const clipped = [];
    for (let i = 0; i < controls.length; i++) {
      const a = controls[i];
      if (a.rect.right > vw + 1 || a.rect.left < -1) {
        clipped.push(a.text + " [" + Math.round(a.rect.left) + ".." + Math.round(a.rect.right) + " vs " + vw + "]");
      }
      for (let j = i + 1; j < controls.length; j++) {
        const b = controls[j];
        if (a.el.contains(b.el) || b.el.contains(a.el)) continue;
        if (rectsOverlap(a.rect, b.rect)) {
          overlaps.push(a.text + " <-> " + b.text);
        }
      }
    }

    return {
      vw,
      sw,
      docOverflow,
      bodyFontSize,
      controlCount: controls.length,
      overlaps,
      clipped,
    };
  })()`);

  assert(
    !geom.docOverflow,
    `[${label}] Horizontal overflow detected: scrollWidth=${geom.sw} > innerWidth=${geom.vw}`
  );
  assert(
    geom.bodyFontSize >= 14,
    `[${label}] Body font-size too small: ${geom.bodyFontSize}px (< 14px)`
  );
  assert(
    geom.clipped.length === 0,
    `[${label}] Viewport-clipped controls: ${geom.clipped.join("; ")}`
  );
  assert(
    geom.overlaps.length === 0,
    `[${label}] Overlapping controls: ${geom.overlaps.join("; ")}`
  );
  return geom;
}

async function checkAnchorOcclusion(cdp, anchors, label) {
  for (const anchor of anchors) {
    const id = anchor.replace(/^#/, "");
    await cdp.eval(`(() => {
      history.replaceState(null, "", window.location.pathname);
      window.scrollTo({ top: 0, behavior: "instant" });
    })()`);
    await sleep(60);

    const triggered = await cdp.eval(`(() => {
      const target = document.getElementById(${JSON.stringify(id)});
      if (!target) return { ok: false, reason: "missing #" + ${JSON.stringify(id)} };
      const isVisible = (el) => {
        if (!el) return false;
        const st = getComputedStyle(el);
        const r = el.getBoundingClientRect();
        return st.display !== "none" && st.visibility !== "hidden" && r.width > 0 && r.height > 0;
      };
      const link = [...document.querySelectorAll("a[href='" + ${JSON.stringify(anchor)} + "']")].find(isVisible);
      if (link) {
        link.click();
      } else {
        window.location.hash = ${JSON.stringify(anchor)};
      }
      return { ok: true };
    })()`);
    assert(triggered.ok, `[${label}] Anchor ${anchor} error: ${triggered.reason}`);

    let prevY = -1;
    let settled = 0;
    const deadline = Date.now() + 1800;
    while (Date.now() < deadline) {
      await sleep(80);
      const y = await cdp.eval(`window.scrollY`);
      if (Math.abs(y - prevY) < 0.5 && y > 0) {
        settled++;
        if (settled >= 2) break;
      } else {
        settled = 0;
      }
      prevY = y;
    }

    const res = await cdp.eval(`(() => {
      const header = document.querySelector(".site-header") || document.querySelector("header");
      const headerRect = header ? header.getBoundingClientRect() : null;
      const target = document.getElementById(${JSON.stringify(id)});
      const heading = target ? (target.querySelector("h2, h1, h3") || target) : null;
      const headingRect = heading ? heading.getBoundingClientRect() : null;
      if (!headerRect || !headingRect) return { ok: false, reason: "missing header or heading" };
      return {
        ok: true,
        headerBottom: headerRect.bottom,
        headingTop: headingRect.top,
        innerHeight: window.innerHeight,
        headingText: (heading.textContent || "").trim().slice(0, 60),
      };
    })()`);

    assert(res.ok, `[${label}] Anchor ${anchor} geometry check failed: ${res.reason}`);
    assert(
      res.headingTop >= res.headerBottom - 1 && res.headingTop < res.innerHeight,
      `[${label}] Sticky header occluded anchor ${anchor} ('${res.headingText}'): headingTop=${res.headingTop.toFixed(2)} < headerBottom=${res.headerBottom.toFixed(2)}`
    );
  }
}

async function checkLightThemeContrast(cdp) {
  // Ensure Source & Verify panel is visible so #panel-os-source .table-scroll a renders
  const prevTabId = await cdp.eval(`(() => {
    const dl = document.getElementById("download");
    const active = dl ? dl.querySelector("[role='tab'][aria-selected='true']") : null;
    const srcTab = dl ? [...dl.querySelectorAll("[role='tab']")].find(t => /source/i.test(t.textContent || "")) : null;
    if (srcTab) srcTab.click();
    return active ? active.id : "";
  })()`);
  await sleep(250);

  try {
    const report = await cdp.eval(`(() => {
      const parseColor = (str) => {
        if (!str || str === "transparent") return [0, 0, 0, 0];
        const srgb = str.match(/color\\(\\s*srgb\\s+([\\d.]+)\\s+([\\d.]+)\\s+([\\d.]+)(?:\\s*\\/\\s*([\\d.]+))?\\s*\\)/i);
        if (srgb) {
          return [
            Number(srgb[1]) * 255,
            Number(srgb[2]) * 255,
            Number(srgb[3]) * 255,
            srgb[4] === undefined ? 1 : Number(srgb[4]),
          ];
        }
        const m = str.match(/rgba?\\(\\s*([\\d.]+)[,\\s]+([\\d.]+)[,\\s]+([\\d.]+)(?:[,\\s/]+([\\d.]+))?\\s*\\)/i);
        if (!m) return null;
        return [Number(m[1]), Number(m[2]), Number(m[3]), m[4] === undefined ? 1 : Number(m[4])];
      };
      const composite = (fg, bg) => {
        const a = fg[3];
        return [
          fg[0] * a + bg[0] * (1 - a),
          fg[1] * a + bg[1] * (1 - a),
          fg[2] * a + bg[2] * (1 - a),
          1,
        ];
      };
      const relLum = (rgb) => {
        const ch = (v) => {
          const c = v / 255;
          return c <= 0.04045 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * ch(rgb[0]) + 0.7152 * ch(rgb[1]) + 0.0722 * ch(rgb[2]);
      };
      const contrastRatio = (c1, c2) => {
        const l1 = relLum(c1);
        const l2 = relLum(c2);
        return (Math.max(l1, l2) + 0.05) / (Math.min(l1, l2) + 0.05);
      };
      const effectiveBg = (el) => {
        const chain = [];
        for (let cur = el; cur; cur = cur.parentElement) {
          chain.push(cur);
        }
        chain.reverse();
        let acc = [255, 255, 255, 1];
        for (const node of chain) {
          const c = parseColor(getComputedStyle(node).backgroundColor);
          if (c && c[3] > 0) acc = composite(c, acc);
        }
        return acc;
      };

      const selectors = [
        ".footer-links a",
        "#panel-os-source .table-scroll a",
        ".badge-healthy",
        ".badge-caution",
        ".pill-btn[aria-pressed='true']",
        ".wan-pill",
        ".inline-inspect-btn",
      ];
      const failures = [];
      const counts = {};
      for (const sel of selectors) {
        const els = [...document.querySelectorAll(sel)].filter(el => {
          if (el.closest("[hidden], [aria-hidden='true']")) return false;
          const st = getComputedStyle(el);
          const r = el.getBoundingClientRect();
          return st.display !== "none" && st.visibility !== "hidden" && r.width > 0 && r.height > 0;
        });
        counts[sel] = els.length;
        if (els.length === 0) {
          failures.push({ sel, reason: "no visible elements matched" });
          continue;
        }
        for (const el of els) {
          const bg = effectiveBg(el);
          const rawFg = parseColor(getComputedStyle(el).color);
          if (!rawFg) {
            failures.push({ sel, reason: "unparseable color: " + getComputedStyle(el).color });
            continue;
          }
          const fg = composite(rawFg, bg);
          const ratio = contrastRatio(fg, bg);
          if (ratio < 4.5) {
            failures.push({
              sel,
              text: (el.textContent || "").trim().slice(0, 40),
              ratio: Number(ratio.toFixed(2)),
              fg: fg.slice(0, 3).map(Math.round),
              bg: bg.slice(0, 3).map(Math.round),
            });
          }
        }
      }
      return { counts, failures };
    })()`);

    assert(
      report.failures.length === 0,
      `Light-theme WCAG AA contrast (< 4.5:1) failures: ${JSON.stringify(report.failures)}`
    );
    return report.counts;
  } finally {
    if (prevTabId) {
      await cdp.eval(`document.getElementById(${JSON.stringify(prevTabId)})?.click()`);
      await sleep(60);
    }
  }
}

async function verifyHeroFailoverDemo(cdp, log) {
  await cdp.eval(`(document.getElementById("how-it-works") || document.getElementById("hero"))?.scrollIntoView({ behavior: "instant", block: "start" })`);
  await sleep(120);

  const init = await cdp.eval(`(() => {
    const hero = document.getElementById("how-it-works") || document.getElementById("hero");
    const btn = document.getElementById("schematic-play-btn");
    if (!hero) return { ok: false, reason: "missing routing lab section" };
    if (!btn) return { ok: false, reason: "missing #schematic-play-btn" };
    const st = getComputedStyle(btn);
    const r = btn.getBoundingClientRect();
    if (st.display === "none" || st.visibility === "hidden" || r.width <= 0 || r.height <= 0) {
      return { ok: false, reason: "#schematic-play-btn is not visible" };
    }
    const shell = hero.querySelector(".schematic-shell") || hero;
    const wanStates = [...hero.querySelectorAll(".wan-pill")].map(
      (el) => el.getAttribute("data-wan-state") || (el.textContent || "").trim()
    );
    const snap = ((shell.innerText || shell.textContent || "").replace(/\\s+/g, " ").trim()) + "|" + wanStates.join(",");
    return {
      ok: true,
      pressed: btn.getAttribute("aria-pressed"),
      btnText: (btn.textContent || "").trim(),
      snap,
      heroText: hero.innerText || hero.textContent || "",
    };
  })()`);
  assert(init.ok, `Hero failover demo setup failed: ${init.reason}`);
  assert(
    findStaleForbiddenMatches(init.heroText, ["1.22s", "+5.42s"]).length === 0,
    "Stale 1.22s / +5.42s string present in #hero before playback"
  );

  // Start playback
  await cdp.eval(`document.getElementById("schematic-play-btn")?.click()`);

  const playbackStates = new Set();
  let sawActive = false;
  let stoppedEarly = false;
  const deadline = Date.now() + 5000;
  while (Date.now() < deadline) {
    await sleep(200);
    const sample = await cdp.eval(`(() => {
      const hero = document.getElementById("how-it-works") || document.getElementById("hero");
      const btn = document.getElementById("schematic-play-btn");
      const shell = hero ? (hero.querySelector(".schematic-shell") || hero) : document.body;
      const wanStates = hero
        ? [...hero.querySelectorAll(".wan-pill")].map(
            (el) => el.getAttribute("data-wan-state") || (el.textContent || "").trim()
          )
        : [];
      const shellText = (shell.innerText || shell.textContent || "").replace(/\\s+/g, " ").trim();
      return {
        pressed: btn ? btn.getAttribute("aria-pressed") : null,
        btnText: btn ? (btn.textContent || "").trim() : "",
        snap: shellText + "|" + wanStates.join(","),
        heroText: hero ? (hero.innerText || hero.textContent || "") : "",
        bodyText: document.body.innerText || "",
      };
    })()`);

    const badPlayback = findStaleForbiddenMatches(
      sample.heroText + "\n" + sample.bodyText,
      ["1.22s", "+5.42s", ...STALE_FORBIDDEN_STRINGS]
    );
    assert(
      badPlayback.length === 0,
      `Stale failover/benchmark string appeared during Hero Failover playback: ${badPlayback.join(", ")}`
    );

    if (sample.pressed === "true" || sample.btnText !== init.btnText || sample.snap !== init.snap) {
      sawActive = true;
    }
    playbackStates.add(sample.snap);
    if (sawActive && playbackStates.size >= 2 && [...playbackStates].some((s) => s !== init.snap)) {
      break;
    }
    if (sawActive && sample.pressed === "false" && playbackStates.size >= 1) {
      stoppedEarly = true;
      break;
    }
  }

  assert(
    sawActive && (playbackStates.size >= 2 || (stoppedEarly && [...playbackStates].some((s) => s !== init.snap))),
    `Hero failover demo did not show step/state progression (sawActive=${sawActive}, uniqueStates=${playbackStates.size})`
  );

  // Stop & reset cleanly
  const resetRes = await cdp.eval(`(async () => {
    const btn = document.getElementById("schematic-play-btn");
    if (btn && (btn.getAttribute("aria-pressed") === "true" || /stop|pause/i.test(btn.textContent || ""))) {
      btn.click();
      await new Promise((r) => setTimeout(r, 80));
    }
    document.getElementById("wan-reset-btn")?.click();
    await new Promise((r) => setTimeout(r, 80));
    const hero = document.getElementById("hero");
    const wanStates = hero
      ? [...hero.querySelectorAll(".wan-pill[data-wan-state]")].map((el) => el.getAttribute("data-wan-state"))
      : [];
    return {
      pressedAfter: btn ? btn.getAttribute("aria-pressed") : null,
      wanStates,
      heroText: hero ? (hero.innerText || hero.textContent || "") : "",
    };
  })()`);

  if (resetRes.pressedAfter !== null) {
    assert(
      resetRes.pressedAfter === "false",
      `#schematic-play-btn did not stop cleanly (aria-pressed=${resetRes.pressedAfter})`
    );
  }
  assert(
    resetRes.wanStates.every((s) => s === "UP_HEALTHY"),
    `#wan-reset-btn did not restore all WAN pills to UP_HEALTHY: ${JSON.stringify(resetRes.wanStates)}`
  );
  assert(
    findStaleForbiddenMatches(resetRes.heroText, ["1.22s", "+5.42s"]).length === 0,
    "Stale 1.22s / +5.42s string present in #hero after stop/reset"
  );
  log(`Hero failover demo verified (${playbackStates.size} observed states, zero stale timing strings)`);
}

async function verifySchedExplorer(cdp, options, log) {
  const { labelPrefix = "desktop-1440x900", fullInteractive = true } = options || {};

  const intro = await cdp.eval(`(() => {
    const root = document.getElementById("sched-explorer");
    if (!root) return { ok: false, reason: "missing #sched-explorer" };
    const st = getComputedStyle(root);
    if (root.hidden || st.display === "none" || st.visibility === "hidden") {
      return { ok: false, reason: "#sched-explorer is hidden" };
    }
    root.scrollIntoView({ behavior: "instant", block: "start" });
    const txt = root.innerText || root.textContent || "";
    const hasSimulatorWord = /(?:policy|formula).*?(?:simulator|explorer)|illustrative\\s+algorithm\\s+inputs/i.test(txt);
    const hasNotMeasuredDisclaimer = /(?:not|rather\\s+than)\\s+(?:measured\\s+)?(?:hardware\\s+)?(?:throughput|metrics|benchmarks)|not\\s+real\\s+hardware/i.test(txt);
    const badTokens = txt.match(/\\b(?:NaN|Infinity|undefined)\\b/gi) || [];
    return { ok: true, hasSimulatorWord, hasNotMeasuredDisclaimer, badTokens, txtLen: txt.length };
  })()`);
  await sleep(160);

  assert(intro.ok, `#sched-explorer check failed: ${intro.reason}`);
  assert(
    intro.hasSimulatorWord && intro.hasNotMeasuredDisclaimer,
    "#sched-explorer missing honest policy-simulator disclaimer (must clarify illustrative inputs, not measured hardware throughput)"
  );
  assert(
    intro.badTokens.length === 0,
    `#sched-explorer initial render has invalid values: ${intro.badTokens.join(", ")}`
  );

  // Exercise preset buttons
  const presetInfo = await cdp.eval(`(async () => {
    const root = document.getElementById("sched-explorer");
    const isVisible = (el) => {
      const st = getComputedStyle(el);
      const r = el.getBoundingClientRect();
      return st.display !== "none" && st.visibility !== "hidden" && r.width > 0 && r.height > 0;
    };
    let presets = [...root.querySelectorAll("[data-sched-preset], [data-preset]")].filter(isVisible);
    if (presets.length === 0) {
      presets = [...root.querySelectorAll("button")].filter((b) => {
        if (!isVisible(b)) return false;
        const txt = (b.textContent || "").trim();
        if (/^(?:up_healthy|warmup|down|reset)$/i.test(txt)) return false;
        return /(balanced|cellular|lossy|metered|warmup|saturation|upload|ack)/i.test(txt);
      });
    }
    if (presets.length < 2) {
      return { ok: false, reason: "Expected >= 2 scenario preset buttons in #sched-explorer, found " + presets.length };
    }

    const snapshots = [];
    const badAcrossPresets = [];
    for (const btn of presets) {
      btn.click();
      await new Promise((r) => setTimeout(r, 50));
      const txt = root.innerText || root.textContent || "";
      const bad = txt.match(/\\b(?:NaN|Infinity|undefined)\\b/gi) || [];
      if (bad.length > 0) badAcrossPresets.push({ preset: btn.textContent.trim(), bad });
      snapshots.push(txt.replace(/\\s+/g, " ").trim());
    }
    // Restore first preset (default active multi-WAN baseline)
    presets[0].click();
    await new Promise((r) => setTimeout(r, 50));
    return {
      ok: true,
      presetCount: presets.length,
      uniqueSnapshots: new Set(snapshots).size,
      badAcrossPresets,
    };
  })()`);

  assert(presetInfo.ok, `#sched-explorer presets failed: ${presetInfo.reason}`);
  assert(
    presetInfo.badAcrossPresets.length === 0,
    `#sched-explorer presets produced invalid values: ${JSON.stringify(presetInfo.badAcrossPresets)}`
  );
  assert(
    presetInfo.uniqueSnapshots >= 2,
    "#sched-explorer scenario preset buttons did not update displayed scores/shares"
  );

  if (fullInteractive) {
    // Exercise interactive slider, DOWN state, and metered_cap_reached toggle
    const linkTest = await cdp.eval(`(async () => {
      const root = document.getElementById("sched-explorer");
      const ifaces = ["enp3s0", "wlan0", "usb0", "wwan0"];
      const findCards = () => {
        const cards = [];
        for (const iface of ifaces) {
          let el = root.querySelector(
            \`[data-sched-link="\${iface}"], [data-link="\${iface}"], [data-iface="\${iface}"], [data-wan="\${iface}"]\`
          );
          if (!el) {
            const cands = [...root.querySelectorAll("*")].filter((node) => {
              const t = node.textContent || "";
              if (!new RegExp("\\\\b" + iface + "\\\\b").test(t)) return false;
              if (!node.querySelector("input[type='range'], select")) return false;
              return /%/.test(t);
            });
            cands.sort((a, b) => (a.textContent || "").length - (b.textContent || "").length);
            el = cands[0] || null;
          }
          if (el) cards.push({ iface, el });
        }
        return cards;
      };

      const readMetrics = (card) => {
        const cleanNum = (s) => {
          const m = String(s || "").match(/([0-9]+(?:\\.[0-9]+)?)/);
          return m ? Number.parseFloat(m[1]) : null;
        };
        let score = null;
        let share = null;

        const scoreEl = card.querySelector("[data-sched-score], [data-score]");
        if (scoreEl) score = cleanNum(scoreEl.textContent);

        const shareEl = card.querySelector("[data-sched-share], [data-share]");
        if (shareEl) share = cleanNum(shareEl.textContent);

        const rawTxt = (card.innerText || card.textContent || "").replace(/stability[\\s_]*score\\s*[:=]?\\s*[0-9.]+/gi, "");
        if (score === null) {
          const mScore =
            rawTxt.match(/(?:^|[\\s\\n])raw[\\s_]*score\\s*[:=\\n\\s]*([0-9]+(?:\\.[0-9]+)?)/i) ||
            rawTxt.match(/(?:^|[\\s\\n])score\\s*[:=\\n\\s]*([0-9]+(?:\\.[0-9]+)?)/i);
          if (mScore) score = Number.parseFloat(mScore[1]);
        }
        if (share === null) {
          const mShare =
            rawTxt.match(/(?:peer\\s*(?:selection\\s*)?share|selection\\s*share|share)\\s*[:=\\n\\s]*([0-9]+(?:\\.[0-9]+)?)\\s*%/i) ||
            rawTxt.match(/([0-9]+(?:\\.[0-9]+)?)\\s*%\\s*(?:share|selection)/i);
          if (mShare) share = Number.parseFloat(mShare[1]);
        }
        if (share === null) {
          const pb = card.querySelector("[role='progressbar'][aria-valuenow]");
          if (pb) share = Number.parseFloat(pb.getAttribute("aria-valuenow"));
        }
        if (score === null) {
          const scoreCls = [...card.querySelectorAll("[class*='score']")].find(
            (e) => !/stability/i.test(e.textContent || "") && /[0-9]/.test(e.textContent || "") && !e.querySelector("input")
          );
          if (scoreCls) score = cleanNum(scoreCls.textContent);
        }
        if (share === null) {
          const shareCls = [...card.querySelectorAll("[class*='share']")].find(
            (e) => /%/.test(e.textContent || "") && !e.querySelector("input")
          );
          if (shareCls) share = cleanNum(shareCls.textContent);
        }
        return { score, share };
      };

      const checkNoNaN = (phase) => {
        const txt = root.innerText || root.textContent || "";
        const bad = txt.match(/\\b(?:NaN|Infinity|undefined)\\b/gi) || [];
        if (bad.length > 0) return \`\${phase} produced invalid tokens: \${bad.join(", ")}\`;
        return null;
      };

      const cards = findCards();
      if (cards.length < 2) {
        return { ok: false, reason: "Expected >= 2 link panels in #sched-explorer, found " + cards.length };
      }

      const activeEntry = cards.find((c) => {
        const m = readMetrics(c.el);
        return m.score !== null && m.share !== null && m.score > 0 && m.share > 0;
      });
      if (!activeEntry) {
        const diag = cards.map((c) => ({ iface: c.iface, m: readMetrics(c.el) }));
        return { ok: false, reason: "Could not locate an active link with score>0 & share>0: " + JSON.stringify(diag) };
      }

      // 1) Slider update test
      const slider = activeEntry.el.querySelector("input[type='range']");
      if (!slider) return { ok: false, reason: "No range slider found in " + activeEntry.iface };
      const origSliderVal = slider.value;
      const beforeSliderSnap = (root.innerText || root.textContent || "").replace(/\\s+/g, " ").trim();
      const sMin = Number.parseFloat(slider.min || "0");
      const sMax = Number.parseFloat(slider.max || "100");
      const sCur = Number.parseFloat(slider.value);
      const nextVal = Math.abs(sMax - sCur) >= Math.abs(sCur - sMin)
        ? sMax
        : (sMin > 0 ? sMin : Math.max(1, Math.round((sMin + sMax) / 2)));
      slider.value = String(nextVal);
      slider.dispatchEvent(new Event("input", { bubbles: true }));
      slider.dispatchEvent(new Event("change", { bubbles: true }));
      await new Promise((r) => setTimeout(r, 40));
      const nanErr1 = checkNoNaN("slider change");
      if (nanErr1) return { ok: false, reason: nanErr1 };
      const afterSliderSnap = (root.innerText || root.textContent || "").replace(/\\s+/g, " ").trim();
      if (afterSliderSnap === beforeSliderSnap) {
        return { ok: false, reason: "Slider change on " + activeEntry.iface + " did not update #sched-explorer output" };
      }
      slider.value = origSliderVal;
      slider.dispatchEvent(new Event("input", { bubbles: true }));
      slider.dispatchEvent(new Event("change", { bubbles: true }));
      await new Promise((r) => setTimeout(r, 40));

      // 2) Setting link state to DOWN forces 0 score & 0% share
      const setState = async (card, targetState) => {
        const sel = [...card.querySelectorAll("select")].find((s) =>
          [...s.options].some((o) => new RegExp("^" + targetState + "$", "i").test((o.value || o.textContent || "").trim()))
        );
        if (sel) {
          const opt = [...sel.options].find((o) =>
            new RegExp("^" + targetState + "$", "i").test((o.value || o.textContent || "").trim())
          );
          sel.value = opt.value;
          sel.dispatchEvent(new Event("input", { bubbles: true }));
          sel.dispatchEvent(new Event("change", { bubbles: true }));
          await new Promise((r) => setTimeout(r, 40));
          return true;
        }
        const directBtn = [...card.querySelectorAll("button, input[type='radio']")].find((b) => {
          const sig = ((b.getAttribute("data-state") || "") + " " + (b.value || "") + " " + (b.textContent || "")).trim();
          return new RegExp("^" + targetState + "$", "i").test(sig) || new RegExp("\\\\b" + targetState + "\\\\b", "i").test(sig);
        });
        if (directBtn) {
          directBtn.click();
          await new Promise((r) => setTimeout(r, 40));
          return true;
        }
        const cycleBtn = [...card.querySelectorAll("button")].find((b) =>
          /UP_HEALTHY|WARMUP|DOWN/i.test((b.getAttribute("data-state") || "") + " " + (b.textContent || ""))
        );
        if (cycleBtn) {
          for (let k = 0; k < 4; k++) {
            const cur = ((cycleBtn.getAttribute("data-state") || "") + " " + (cycleBtn.textContent || "")).trim();
            if (new RegExp("\\\\b" + targetState + "\\\\b", "i").test(cur)) return true;
            cycleBtn.click();
            await new Promise((r) => setTimeout(r, 30));
          }
          const finalCur = ((cycleBtn.getAttribute("data-state") || "") + " " + (cycleBtn.textContent || "")).trim();
          return new RegExp("\\\\b" + targetState + "\\\\b", "i").test(finalCur);
        }
        return false;
      };

      const downSet = await setState(activeEntry.el, "DOWN");
      if (!downSet) return { ok: false, reason: "Could not find state control to set DOWN on " + activeEntry.iface };
      const nanErr2 = checkNoNaN("DOWN state");
      if (nanErr2) return { ok: false, reason: nanErr2 };
      const downMetrics = readMetrics(activeEntry.el);
      if (downMetrics.score !== 0 || downMetrics.share !== 0) {
        return {
          ok: false,
          reason: \`Setting \${activeEntry.iface} to DOWN did not force 0 score/share: \${JSON.stringify(downMetrics)}\`,
        };
      }
      await setState(activeEntry.el, "UP_HEALTHY");
      const restoredMetrics = readMetrics(activeEntry.el);
      if (!(restoredMetrics.score > 0 && restoredMetrics.share > 0)) {
        return {
          ok: false,
          reason: \`Restoring \${activeEntry.iface} to UP_HEALTHY did not restore positive score/share: \${JSON.stringify(restoredMetrics)}\`,
        };
      }

      // 3) Setting metered_cap_reached forces 0 score & 0% share
      let capEntry = null;
      let capToggle = null;
      for (const entry of cards) {
        const m = readMetrics(entry.el);
        if (!(m.score > 0 && m.share > 0)) continue;
        const toggle = [...entry.el.querySelectorAll("input[type='checkbox'], button[role='switch'], button[aria-pressed]")].find((el) => {
          const lbl = el.closest("label")?.textContent || "";
          const sig = [
            el.id,
            el.getAttribute("name") || "",
            el.getAttribute("aria-label") || "",
            el.getAttribute("data-field") || "",
            el.getAttribute("data-sched-field") || "",
            el.textContent || "",
            lbl,
          ].join(" ");
          return /metered|cap/i.test(sig);
        });
        if (toggle) {
          capEntry = entry;
          capToggle = toggle;
          break;
        }
      }
      if (!capEntry || !capToggle) {
        return { ok: false, reason: "Could not find metered_cap_reached toggle on an active link" };
      }
      const wasActive =
        capToggle.tagName === "INPUT"
          ? capToggle.checked
          : capToggle.getAttribute("aria-pressed") === "true" || capToggle.getAttribute("aria-checked") === "true";
      if (!wasActive) {
        capToggle.click();
        await new Promise((r) => setTimeout(r, 40));
      }
      const nanErr3 = checkNoNaN("metered_cap_reached");
      if (nanErr3) return { ok: false, reason: nanErr3 };
      const capMetrics = readMetrics(capEntry.el);
      if (capMetrics.score !== 0 || capMetrics.share !== 0) {
        return {
          ok: false,
          reason: \`Enabling metered_cap_reached on \${capEntry.iface} did not force 0 score/share: \${JSON.stringify(capMetrics)}\`,
        };
      }
      // Restore toggle cleanly
      if (!wasActive) {
        capToggle.click();
        await new Promise((r) => setTimeout(r, 40));
      }

      return {
        ok: true,
        testedIface: activeEntry.iface,
        capIface: capEntry.iface,
        restoredMetrics,
      };
    })()`);

    assert(linkTest.ok, `#sched-explorer interactive link test failed: ${linkTest.reason}`);
  }

  await checkResponsiveGeometry(cdp, `${labelPrefix}-sched-explorer`);
  log(`#sched-explorer verified (${labelPrefix}, ${presetInfo.presetCount} presets, zero NaN, DOWN/metered_cap_reached -> 0)`);
}

async function main() {
  const opts = parseArgs(process.argv.slice(2));
  const log = (...args) => {
    if (opts.verbose) process.stderr.write(`[verify_website] ${args.join(" ")}\n`);
  };

  const siteDirAbs = path.resolve(opts.siteDir);
  assert(
    fs.existsSync(siteDirAbs) && fs.existsSync(path.join(siteDirAbs, "index.html")),
    `Website directory missing index.html at ${siteDirAbs}`
  );
  checkRawWebsiteStaleMetrics(siteDirAbs);
  log("Raw website/index.html & website/app.js stale-metric guard passed");

  if (opts.screenshotDir) {
    fs.mkdirSync(opts.screenshotDir, { recursive: true });
  }

  const braveProfileDir = fs.mkdtempSync(path.join(os.tmpdir(), "jumpup-web-brave-"));
  let serverObj = null;
  let braveProc = null;
  let cdp = null;

  try {
    serverObj = await startStaticServer(siteDirAbs, log);
    const { server, port, baseUrl } = serverObj;

    // 1. Verify strict static server path-traversal protection returns 404
    for (const badPath of ["/../README.md", "/%2e%2e/README.md", "/nonexistent-asset-404.png"]) {
      const res = await fetch(`${baseUrl}${badPath}`);
      assert(
        res.status === 404,
        `Static server must return 404 for ${badPath}, got ${res.status}`
      );
    }
    log("Static HTTP server and path-traversal 404 protection verified");

    // 2. Start headless Brave via CDP
    const brave = await startBrave(opts.brave, braveProfileDir, log);
    braveProc = brave.child;
    cdp = new CdpClient(brave.pageWsUrl);
    await cdp.connect();

    const consoleErrors = [];
    const pageErrors = [];
    const httpFailures = [];
    const failedRequests = [];
    const externalNetworkRequests = [];
    const reqUrls = new Map();

    await cdp.send("Page.enable");
    await cdp.send("Runtime.enable");
    await cdp.send("Log.enable");
    await cdp.send("DOM.enable");
    await cdp.send("Network.enable");

    cdp.on("Runtime.consoleAPICalled", (params) => {
      if (params.type === "error") {
        const msg = (params.args || [])
          .map((a) => a.value ?? a.description ?? "")
          .join(" ");
        consoleErrors.push(msg);
      }
    });
    cdp.on("Runtime.exceptionThrown", (params) => {
      const txt =
        params.exceptionDetails?.exception?.description ||
        params.exceptionDetails?.text ||
        JSON.stringify(params);
      pageErrors.push(txt);
    });
    cdp.on("Log.entryAdded", (params) => {
      const e = params.entry || {};
      if (e.level === "error" && e.source !== "network") {
        consoleErrors.push(`${e.source}: ${e.text}`);
      }
    });
    cdp.on("Network.requestWillBeSent", (params) => {
      const url = params.request?.url || "";
      if (params.requestId) reqUrls.set(params.requestId, url);
      if (/^https?:\/\//i.test(url)) {
        try {
          const u = new URL(url);
          if (u.hostname !== "127.0.0.1" || Number(u.port) !== port) {
            externalNetworkRequests.push(url);
          }
        } catch {
          externalNetworkRequests.push(url);
        }
      }
    });
    cdp.on("Network.responseReceived", (params) => {
      const status = params.response?.status;
      const url = params.response?.url || reqUrls.get(params.requestId) || "";
      if (typeof status === "number" && status >= 400) {
        httpFailures.push(`${status} ${url}`);
      }
    });
    cdp.on("Network.loadingFailed", (params) => {
      const url = reqUrls.get(params.requestId) || "";
      failedRequests.push(`${params.errorText || "failed"} ${url}`);
    });

    // 3. Navigate at desktop 1440x900 and await fonts
    await setViewport(cdp, 1440, 900);
    await cdp.send("Page.navigate", { url: `${baseUrl}/` });
    await waitFor(
      async () =>
        await cdp.eval(`document.readyState === "complete" && Boolean(document.body)`),
      8000,
      80,
      "document.readyState === complete"
    );

    const fontStatus = await cdp.eval(`(async () => {
      await document.fonts.ready;
      const statuses = [...document.fonts].map(f => ({ family: f.family, weight: f.weight, status: f.status }));
      return {
        readyStatus: document.fonts.status,
        count: statuses.length,
        errors: statuses.filter(s => s.status === "error"),
      };
    })()`);
    assert(
      fontStatus.readyStatus === "loaded" && fontStatus.errors.length === 0,
      `Font loading check failed: ${JSON.stringify(fontStatus)}`
    );
    log(`Fonts loaded cleanly (${fontStatus.count} @font-face entries)`);

    // Scroll through page briefly so any lazy assets load, then return to top
    await cdp.eval(`(async () => {
      const h = document.documentElement.scrollHeight;
      for (let y = 0; y <= h; y += 600) {
        window.scrollTo(0, y);
        await new Promise(r => setTimeout(r, 30));
      }
      window.scrollTo(0, 0);
    })()`);
    await sleep(150);

    // 4. Asset, Image, Anchor & External Link Integrity
    const assetReport = await cdp.eval(`(() => {
      const imgs = [...document.querySelectorAll("img")].map(img => ({
        src: img.getAttribute("src") || "",
        alt: img.getAttribute("alt") || "",
        complete: img.complete,
        naturalWidth: img.naturalWidth,
      }));
      const badImgs = imgs.filter(i => !i.complete || i.naturalWidth <= 0 || i.alt.trim().length === 0);

      const anchors = [...document.querySelectorAll("a[href]")].map(a => a.getAttribute("href") || "");
      const badAnchors = [];
      for (const href of anchors) {
        const trimmed = href.trim();
        if (!trimmed || trimmed === "#") {
          badAnchors.push("placeholder-href:" + JSON.stringify(href));
          continue;
        }
        if (trimmed.includes("..") || /example\\.com/i.test(trimmed) || trimmed.includes("Jumpup-0.1.0-source.tar.gz")) {
          badAnchors.push("forbidden-href:" + trimmed);
          continue;
        }
        if (/^https?:\\/\\/github\\.com\\/JustPirate\\/Jumpup\\/blob\\/main\\/(?:THIRD_PARTY_NOTICES\\.md|docs\\/BUG_REPORT\\.md|docs\\/WEBSITE_DESIGN_RESEARCH\\.md)(?:$|[#?])/i.test(trimmed)) {
          badAnchors.push("unpushed-blob-href:" + trimmed);
          continue;
        }
        if (trimmed.startsWith("#")) {
          let targetId = trimmed.slice(1);
          try { targetId = decodeURIComponent(targetId); } catch {}
          if (!targetId || !document.getElementById(targetId)) {
            badAnchors.push("broken-anchor:" + trimmed);
          }
        } else if (/^https?:\\/\\//i.test(trimmed)) {
          if (!trimmed.startsWith("https://github.com/JustPirate/Jumpup")) {
            badAnchors.push("non-allowlisted-external:" + trimmed);
          }
        } else {
          badAnchors.push("unexpected-relative-href:" + trimmed);
        }
      }

      const resourceAttrs = [
        ...document.querySelectorAll(
          "[src], link[rel='stylesheet'][href], link[rel='icon'][href], link[rel='shortcut icon'][href], link[rel='preload'][href], link[rel='manifest'][href], link[rel='apple-touch-icon'][href]"
        ),
      ].map(el => ({
        tag: el.tagName.toLowerCase(),
        val: el.getAttribute("src") || el.getAttribute("href") || "",
      }));
      const badResourceAttrs = resourceAttrs.filter(
        r => r.val.includes("..") || /^https?:\\/\\//i.test(r.val)
      );

      const html = document.documentElement.innerHTML;
      const bodyText = document.body.innerText || "";
      const forbiddenStrings = [];
      if (html.includes("Jumpup-0.1.0-source.tar.gz")) forbiddenStrings.push("Jumpup-0.1.0-source.tar.gz");
      if (/example\\.com/i.test(html)) forbiddenStrings.push("example.com");

      const staleTokens = ${JSON.stringify(STALE_FORBIDDEN_STRINGS)};
      const staleInDom = [];
      for (const tok of staleTokens) {
        if (html.includes(tok) || bodyText.includes(tok)) {
          staleInDom.push(tok);
        }
      }

      const verEl = document.getElementById("verification");
      const verVisible = Boolean(
        verEl &&
          !verEl.hidden &&
          getComputedStyle(verEl).display !== "none" &&
          getComputedStyle(verEl).visibility !== "hidden"
      );
      const verText = verEl ? (verEl.innerText || verEl.textContent || "") : "";
      const notTestedMatches = verText.match(/\\bNOT TESTED\\b/g) || [];
      const visibleNotTestedEls = verEl
        ? [...verEl.querySelectorAll("*")].filter((el) => {
            if (el.closest("[hidden], [aria-hidden='true']")) return false;
            const st = getComputedStyle(el);
            const r = el.getBoundingClientRect();
            if (st.display === "none" || st.visibility === "hidden" || r.width === 0 || r.height === 0) {
              return false;
            }
            const ownTxt = [...el.childNodes]
              .filter((n) => n.nodeType === Node.TEXT_NODE)
              .map((n) => n.textContent || "")
              .join(" ");
            return /\\bNOT TESTED\\b/.test(ownTxt);
          }).length
        : 0;

      return {
        imgCount: imgs.length,
        badImgs,
        anchorCount: anchors.length,
        badAnchors,
        badResourceAttrs,
        forbiddenStrings,
        staleInDom,
        hasDownloadSection: Boolean(document.getElementById("download")),
        hasVerificationSection: Boolean(verEl),
        verVisible,
        notTestedCount: notTestedMatches.length,
        visibleNotTestedEls,
      };
    })()`);

    assert(assetReport.imgCount > 0, "Expected at least one rendered <img> (JumpUp logo)");
    assert(
      assetReport.badImgs.length === 0,
      `Image integrity failed: ${JSON.stringify(assetReport.badImgs)}`
    );
    assert(
      assetReport.badAnchors.length === 0,
      `Link integrity failed: ${JSON.stringify(assetReport.badAnchors)}`
    );
    assert(
      assetReport.badResourceAttrs.length === 0,
      `Resource path/CDN check failed: ${JSON.stringify(assetReport.badResourceAttrs)}`
    );
    assert(
      assetReport.forbiddenStrings.length === 0,
      `Forbidden reference strings found in DOM: ${assetReport.forbiddenStrings.join(", ")}`
    );
    assert(
      assetReport.staleInDom.length === 0,
      `Stale 2026-12-10/11 metrics found in rendered DOM: ${assetReport.staleInDom.join(", ")}`
    );
    assert(assetReport.hasDownloadSection, "Missing #download section");
    assert(
      assetReport.hasVerificationSection && assetReport.verVisible,
      "Missing or hidden #verification section"
    );
    assert(
      assetReport.notTestedCount >= 1 && assetReport.visibleNotTestedEls >= 1,
      `#verification must visibly contain NOT TESTED entries (found text matches=${assetReport.notTestedCount}, visible elements=${assetReport.visibleNotTestedEls})`
    );
    log(
      `Assets, links, stale-metric guard & #verification NOT TESTED entries verified (${assetReport.imgCount} images, ${assetReport.anchorCount} anchors, ${assetReport.notTestedCount} NOT TESTED entries)`
    );

    // 5. Desktop 1440x900 Geometry, Anchor Occlusion & Hero Screenshot
    const desktopGeom = await checkResponsiveGeometry(cdp, "desktop-1440x900");
    log(`Desktop 1440x900 geometry ok (${desktopGeom.controlCount} controls checked)`);

    await checkAnchorOcclusion(cdp, ["#story", "#how-it-works", "#capabilities", "#download"], "desktop-1440x900");
    log("Desktop 1440x900 sticky-header anchor occlusion (#story, #how-it-works, #capabilities, #download) verified");

    if (opts.screenshotDir) {
      await cdp.eval(`history.replaceState(null, "", window.location.pathname); window.scrollTo({ top: 0, behavior: "instant" });`);
      await capturePng(cdp, path.join(opts.screenshotDir, "desktop-1440.png"));
    }

    // 6. Interactive Controls: OS Tabs, Linux Distro Sub-tabs, Copy, Architecture Modes, Theme Toggle
    const collectedHashes = new Set();
    const recordVisibleHashes = async () => {
      const found = await cdp.eval(`(() => {
        const txt = document.body.textContent || "";
        return (txt.match(/\\b[0-9a-f]{64}\\b/g) || []);
      })()`);
      for (const h of found) collectedHashes.add(h);
    };
    await recordVisibleHashes();

    // 6a. Exercise OS Tabs inside #download
    const osTabSpecs = [
      {
        name: "Linux",
        pattern: "^linux\\b",
        mustContain: ["jumpup-0.1.0-1-x86_64.pkg.tar.zst"],
      },
      {
        name: "Windows",
        pattern: "^windows\\b",
        mustContain: [
          "jumpup-0.1.0-windows-AMD64.exe",
          "jumpup-0.1.0-windows-AMD64.zip",
          "4337fd3682d28258e15918548fd0d5ff6212f2aa0c5776f200870914f1de54fe",
          "fc3ce3c0ee0e8abce97f31049d90a9e19e2302594a425ead6e10a9112ab5f5aa",
        ],
        mustMatch: [/beta|preview/i, /not tested/i],
      },
      {
        name: "macOS",
        pattern: "^macos\\b",
        mustContain: [
          "jumpup-0.1.0-macos-arm64.dmg",
          "jumpup-0.1.0-macos-arm64.tar.gz",
          "994ec342414b17fa9aec05a76f2ed880060bfe3a7f10759ae60e5a1bb1f2c272",
          "0b4b2fd09ecfebe920db57e1b0493ab72087ef863bfe2233ebe86f55de5ed1e7",
        ],
        mustMatch: [/beta|preview/i, /not tested/i],
      },
      {
        name: "Source & Verify",
        pattern: "source",
        mustContain: ["v0.1.0.tar.gz", "SHA256SUMS"],
      },
    ];

    for (const spec of osTabSpecs) {
      const res = await cdp.eval(`(() => {
        const dl = document.getElementById("download");
        if (!dl) return { ok: false, reason: "missing #download" };
        const tablists = [...dl.querySelectorAll("[role='tablist']")];
        const osTablist = tablists.find(tl => {
          const tabs = [...tl.querySelectorAll("[role='tab']")];
          const txt = tabs.map(t => t.textContent || "").join(" ").toLowerCase();
          return txt.includes("linux") && txt.includes("windows") && txt.includes("macos");
        });
        if (!osTablist) return { ok: false, reason: "OS [role=tablist] not found in #download" };

        const tabs = [...osTablist.querySelectorAll("[role='tab']")];
        const re = new RegExp(${JSON.stringify(spec.pattern)}, "i");
        const target = tabs.find(t => re.test((t.textContent || "").trim()));
        if (!target) return { ok: false, reason: "OS tab not found for " + ${JSON.stringify(spec.name)} };
        target.click();

        const selected = target.getAttribute("aria-selected") === "true";
        const othersUnselected = tabs.filter(t => t !== target).every(t => t.getAttribute("aria-selected") === "false");
        const panelId = target.getAttribute("aria-controls");
        let panel = panelId ? document.getElementById(panelId) : null;
        if (!panel) {
          panel = [...dl.querySelectorAll("[role='tabpanel']")].find(p => {
            const st = getComputedStyle(p);
            return !p.hidden && st.display !== "none";
          });
        }
        const panelSt = panel ? getComputedStyle(panel) : null;
        const panelVisible = Boolean(panel && !panel.hidden && panelSt.display !== "none" && panel.getBoundingClientRect().height > 0);
        const panelText = panel ? (panel.textContent || "") : "";
        const panelHrefs = panel
          ? [...panel.querySelectorAll("a[href]")].map(a => a.getAttribute("href") || "").join("\\n")
          : "";
        return {
          ok: true,
          selected,
          othersUnselected,
          panelVisible,
          panelText,
          panelSearchText: panelText + "\\n" + panelHrefs,
        };
      })()`);

      assert(res.ok, `OS tab '${spec.name}' error: ${res.reason}`);
      assert(res.selected && res.othersUnselected, `OS tab '${spec.name}' aria-selected state invalid`);
      assert(res.panelVisible, `OS tab '${spec.name}' tabpanel not visible`);
      for (const s of spec.mustContain || []) {
        assert(res.panelSearchText.includes(s), `OS tab '${spec.name}' missing expected '${s}'`);
      }
      for (const rx of spec.mustMatch || []) {
        assert(rx.test(res.panelText), `OS tab '${spec.name}' missing pattern ${rx}`);
      }
      await recordVisibleHashes();

      if (spec.name === "Source & Verify") {
        for (const art of EXPECTED_ARTIFACTS) {
          assert(
            res.panelText.includes(art.sha256),
            `Source & Verify panel missing SHA-256 for ${art.filename}: ${art.sha256}`
          );
        }
      }
    }
    log("OS tabs (Linux, Windows, macOS, Source & Verify) verified");

    // 6b. Switch back to Linux and exercise all 5 Linux distro sub-tabs
    const linuxClicked = await cdp.eval(`(() => {
      const dl = document.getElementById("download");
      const tabs = [...dl.querySelectorAll("[role='tab']")];
      const linux = tabs.find(t => /^linux\\b/i.test((t.textContent || "").trim()));
      if (!linux) return false;
      linux.click();
      return true;
    })()`);
    assert(linuxClicked, "Could not re-select Linux tab");

    const distroSpecs = [
      {
        name: "Arch",
        pattern: "arch",
        mustContain: [
          "jumpup-0.1.0-1-x86_64.pkg.tar.zst",
          "feb62f24609a8c505126ea520f0b1a13d51bba0d3353ae634f24f0f76847f89a",
          "pacman",
        ],
      },
      {
        name: "Debian / Ubuntu",
        pattern: "debian|ubuntu",
        mustContain: [
          "jumpup_0.1.0-1_amd64.deb",
          "8f4e61d5ce3c99db1aab80b4fd0c000aeb16bd114b52c1b8e08f15737e778b14",
          "apt",
        ],
      },
      {
        name: "Fedora",
        pattern: "fedora",
        mustContain: [
          "jumpup-0.1.0-1.fc45.x86_64.rpm",
          "4c763d7498765fd820ebb5ded714eec17a366b2e76f59785ce38c4ab8f3251d4",
          "dnf",
        ],
      },
      {
        name: "AppImage",
        pattern: "appimage",
        mustContain: [
          "JumpUp-0.1.0-x86_64.AppImage",
          "1224eb5bf9caf9c6c97bed42f6b3b1ecec53d843de0413358c07a9f80bb6d060",
          "install-helper.sh",
        ],
      },
      {
        name: "Portable",
        pattern: "portable",
        mustContain: [
          "jumpup-0.1.0-linux-x86_64.tar.xz",
          "88c22d453db0bc3e11a5c08803109d91c67207db654d077187be7b00fcbc6090",
          "install-helper.sh",
        ],
      },
    ];

    for (const d of distroSpecs) {
      const dres = await cdp.eval(`(() => {
        const dl = document.getElementById("download");
        const linuxPanel = [...dl.querySelectorAll("[role='tabpanel']")].find(p => {
          const st = getComputedStyle(p);
          return !p.hidden && st.display !== "none";
        }) || dl;
        const candidates = [...linuxPanel.querySelectorAll("[role='tab'], button")].filter(el => {
          const st = getComputedStyle(el);
          return st.display !== "none" && st.visibility !== "hidden";
        });
        const re = new RegExp(${JSON.stringify(d.pattern)}, "i");
        const btn = candidates.find(el => re.test((el.textContent || "").trim()));
        if (!btn) return { ok: false, reason: "Distro sub-tab not found for " + ${JSON.stringify(d.name)} };
        btn.click();

        const isRoleTab = btn.getAttribute("role") === "tab";
        const selectedOk = isRoleTab ? btn.getAttribute("aria-selected") === "true" : true;
        const ctrlId = btn.getAttribute("aria-controls");
        let subPanel = ctrlId ? document.getElementById(ctrlId) : null;
        if (!subPanel) {
          subPanel = [...linuxPanel.querySelectorAll("[role='tabpanel']")].find(p => !p.hidden && getComputedStyle(p).display !== "none") || linuxPanel;
        }
        const txt = subPanel ? (subPanel.textContent || "") : "";
        return { ok: true, selectedOk, txt };
      })()`);

      assert(dres.ok, `Linux sub-tab '${d.name}' error: ${dres.reason}`);
      assert(dres.selectedOk, `Linux sub-tab '${d.name}' aria-selected not true`);
      for (const s of d.mustContain) {
        assert(dres.txt.includes(s), `Linux sub-tab '${d.name}' missing expected '${s}'`);
      }
      await checkResponsiveGeometry(cdp, `desktop-linux-${d.name}`);
      await recordVisibleHashes();
    }
    log("Linux distro sub-tabs (Arch, Debian/Ubuntu, Fedora, AppImage, Portable) verified");

    // Re-select Arch before taking desktop-download-1440.png
    await cdp.eval(`(() => {
      const dl = document.getElementById("download");
      const btn = [...dl.querySelectorAll("[role='tab'], button")].find(el => /arch/i.test((el.textContent || "").trim()));
      if (btn) btn.click();
      dl.scrollIntoView({ behavior: "instant", block: "start" });
    })()`);
    await sleep(160);
    if (opts.screenshotDir) {
      await capturePng(cdp, path.join(opts.screenshotDir, "desktop-download-1440.png"));
    }

    // 6c. Verify all 9 SHA-256 digests were observed across the site
    for (const art of EXPECTED_ARTIFACTS) {
      assert(
        collectedHashes.has(art.sha256),
        `Missing verified SHA-256 digest for ${art.filename}: ${art.sha256}`
      );
    }
    log("All 9 v0.1.0 SHA-256 digests verified");

    // 6d. Exercise Copy button and verify accessible status feedback
    const copyCheck = await cdp.eval(`(async () => {
      const isVisible = (el) => {
        if (!el) return false;
        const st = getComputedStyle(el);
        const r = el.getBoundingClientRect();
        return st.display !== "none" && st.visibility !== "hidden" && r.width > 0 && r.height > 0;
      };
      const copyBtn = [...document.querySelectorAll("button")].find(
        b => isVisible(b) && /\\bcopy\\b/i.test((b.textContent || "") + " " + (b.getAttribute("aria-label") || ""))
      );
      if (!copyBtn) return { ok: false, reason: "No visible Copy button found" };
      const beforeBtn = (copyBtn.textContent || "").trim();
      const liveBefore = [...document.querySelectorAll("[aria-live]")].map(el => el.textContent || "").join("|");
      copyBtn.click();
      await new Promise(r => setTimeout(r, 120));
      const afterBtn = (copyBtn.textContent || "").trim();
      const afterAria = copyBtn.getAttribute("aria-label") || "";
      const liveAfter = [...document.querySelectorAll("[aria-live]")].map(el => el.textContent || "").join("|");
      const feedbackChanged =
        /copied/i.test(afterBtn) ||
        /copied/i.test(afterAria) ||
        /copied/i.test(liveAfter) ||
        copyBtn.dataset.copied === "true" ||
        (afterBtn !== beforeBtn) ||
        (liveAfter !== liveBefore);
      return { ok: feedbackChanged, beforeBtn, afterBtn, liveAfter };
    })()`);
    assert(copyCheck.ok, `Copy button feedback check failed: ${JSON.stringify(copyCheck)}`);
    log("Copy-to-clipboard button feedback verified");

    // 6e. Exercise Architecture schematic mode toggles
    const modeSpecs = [
      { name: "Direct Multi-WAN", pattern: "direct\\s+multi-wan" },
      { name: "Link Failover", pattern: "failover" },
      { name: "Optional MPTCP + VPS", pattern: "mptcp" },
    ];
    const modeSnapshots = [];
    for (const m of modeSpecs) {
      const mres = await cdp.eval(`(() => {
        const isVisible = (el) => {
          if (!el) return false;
          const st = getComputedStyle(el);
          const r = el.getBoundingClientRect();
          return st.display !== "none" && st.visibility !== "hidden" && r.width > 0 && r.height > 0;
        };
        const re = new RegExp(${JSON.stringify(m.pattern)}, "i");
        const btns = [...document.querySelectorAll("button, [role='tab']")].filter(isVisible);
        const btn = btns.find(b => re.test((b.textContent || "") + " " + (b.getAttribute("aria-label") || "")));
        if (!btn) return { ok: false, reason: "Mode button not found for " + ${JSON.stringify(m.name)} };
        btn.click();
        const container = btn.closest("section, figure, article, main") || document.body;
        const pressedOrSelected =
          btn.getAttribute("aria-pressed") === "true" ||
          btn.getAttribute("aria-selected") === "true" ||
          btn.classList.contains("active") ||
          btn.classList.contains("is-active") ||
          btn.dataset.active === "true";
        return {
          ok: true,
          pressedOrSelected,
          snapshot: (container.textContent || "").replace(/\\s+/g, " ").trim(),
        };
      })()`);
      assert(mres.ok, `Architecture mode '${m.name}' error: ${mres.reason}`);
      assert(mres.pressedOrSelected, `Architecture mode '${m.name}' did not activate button state`);
      modeSnapshots.push(mres.snapshot);
    }
    assert(
      new Set(modeSnapshots).size >= 2,
      "Switching Architecture schematic modes did not update schematic/DOM text"
    );
    log("Architecture schematic mode toggles verified");

    // 6e-0. Exercise Hero Failover Demo (#schematic-play-btn)
    await verifyHeroFailoverDemo(cdp, log);

    // 6e-1. Verify synthetic #sched-explorer is removed per user decision
    const schedRemoved = await cdp.eval(`!document.getElementById("sched-explorer") && document.querySelectorAll("input[type='range']").length === 0`);
    assert(schedRemoved, "Expected synthetic #sched-explorer and range sliders to be removed");
    log("Confirmed synthetic #sched-explorer and range sliders are absent");

    if (opts.screenshotDir) {
      await cdp.eval(`document.getElementById("story")?.scrollIntoView({ behavior: "instant", block: "start" })`);
      await sleep(220);
      await capturePng(cdp, path.join(opts.screenshotDir, "desktop-story-1440.png"));

      await cdp.eval(`document.getElementById("how-it-works")?.scrollIntoView({ behavior: "instant", block: "start" })`);
      await sleep(220);
      await capturePng(cdp, path.join(opts.screenshotDir, "desktop-routing-1440.png"));

      await cdp.eval(`document.getElementById("verification")?.scrollIntoView({ behavior: "instant", block: "start" })`);
      await sleep(220);
      await capturePng(cdp, path.join(opts.screenshotDir, "desktop-verification-1440.png"));
    }

    // 6e-2. Exercise full interactive modules across all sections
    const fullInteractive = await cdp.eval(`(() => {
      // 1) Hero WAN pill toggle & reset
      const wanPill = document.querySelector(".wan-pill[data-wan-toggle='0']") || document.querySelector(".wan-pill");
      if (!wanPill) return { ok: false, reason: "missing .wan-pill" };
      wanPill.click();
      const wanAfter1 = wanPill.getAttribute("data-wan-state");
      wanPill.click();
      const wanAfter2 = wanPill.getAttribute("data-wan-state");
      document.getElementById("wan-reset-btn")?.click();
      const wanReset = wanPill.getAttribute("data-wan-state");
      if (wanAfter1 !== "WARMUP" || wanAfter2 !== "DOWN" || wanReset !== "UP_HEALTHY") {
        return { ok: false, reason: "WAN pill cycling failed: " + [wanAfter1, wanAfter2, wanReset].join(",") };
      }

      // 2) Setup customizer
      const polkitBtn = document.querySelector("[data-priv-mode='polkit']");
      const cliBtn = document.querySelector("[data-launch-mode='custom-cli']");
      const customPre = document.getElementById("cmd-custom-setup");
      if (!polkitBtn || !cliBtn || !customPre) return { ok: false, reason: "missing setup customizer elements" };
      polkitBtn.click();
      cliBtn.click();
      if (!customPre.textContent.includes("--ui-port 8080")) {
        return { ok: false, reason: "Setup customizer did not update output: " + customPre.textContent };
      }

      // 3) Browser SHA-256 hex verifier (match + mismatch + clear)
      const hexInput = document.getElementById("sha-hex-input");
      const hexRes = document.getElementById("sha-verify-result");
      if (!hexInput || !hexRes) return { ok: false, reason: "missing SHA verifier elements" };
      hexInput.value = "feb62f24609a8c505126ea520f0b1a13d51bba0d3353ae634f24f0f76847f89a";
      hexInput.dispatchEvent(new Event("input", { bubbles: true }));
      if (hexRes.getAttribute("data-status") !== "match" || !hexRes.textContent.includes("pkg.tar.zst")) {
        return { ok: false, reason: "SHA verifier match failed: " + hexRes.textContent };
      }
      hexInput.value = "0".repeat(64);
      hexInput.dispatchEvent(new Event("input", { bubbles: true }));
      if (hexRes.getAttribute("data-status") !== "mismatch") {
        return { ok: false, reason: "SHA verifier mismatch failed: " + hexRes.textContent };
      }
      document.getElementById("sha-clear-btn")?.click();

      // 4) Module expand all & row drawer
      const expandAllBtn = document.getElementById("modules-expand-all");
      if (!expandAllBtn) return { ok: false, reason: "missing #modules-expand-all" };
      expandAllBtn.click();
      const anyClosed = [...document.querySelectorAll("#capabilities .inline-drawer")].some(d => d.hidden);
      if (anyClosed) return { ok: false, reason: "Expand all modules left drawer hidden" };
      expandAllBtn.click();

      // 6) Evidence filter & row expansion
      const verSec = document.getElementById("verification") || document;
      const untestedFilter =
        document.querySelector("[data-evidence-filter='untested']") ||
        [...verSec.querySelectorAll("button")].find((b) => /not\\s*tested|untested/i.test(b.textContent || ""));
      const allFilter =
        document.querySelector("[data-evidence-filter='all']") ||
        [...verSec.querySelectorAll("button")].find((b) => /^all\\b/i.test((b.textContent || "").trim()));
      const evRowBtn =
        document.querySelector(".evidence-row .row-toggle-btn") ||
        verSec.querySelector("[aria-expanded].row-toggle-btn, [aria-expanded]");
      if (!untestedFilter || !allFilter || !evRowBtn) return { ok: false, reason: "missing evidence controls" };
      const beforeUntestedRows = [...verSec.querySelectorAll(".evidence-row, tr, article, li")].filter(
        (el) => !el.hidden && getComputedStyle(el).display !== "none"
      ).length;
      untestedFilter.click();
      const hwCol = document.getElementById("evidence-hardware-col");
      const verifiedCol = document.getElementById("evidence-verified-col");
      if (hwCol) {
        if (!hwCol.hidden) return { ok: false, reason: "Evidence filter 'untested' did not hide hardware col" };
      } else if (verifiedCol) {
        if (!verifiedCol.hidden) return { ok: false, reason: "Evidence filter 'untested' did not hide verified col" };
      } else {
        const afterUntestedRows = [...verSec.querySelectorAll(".evidence-row, tr, article, li")].filter(
          (el) => !el.hidden && getComputedStyle(el).display !== "none"
        ).length;
        if (afterUntestedRows >= beforeUntestedRows) {
          return { ok: false, reason: "Evidence filter 'untested' did not filter visible items" };
        }
      }
      allFilter.click();
      evRowBtn.click();
      if (evRowBtn.getAttribute("aria-expanded") !== "true") {
        return { ok: false, reason: "Evidence row did not expand" };
      }
      evRowBtn.click();

      // 7) Privilege inspector & Diagnostic wizard
      document.querySelector("[data-priv-stage='helper']")?.click();
      if (!document.getElementById("priv-inspector-title")?.textContent.includes("jumpup-nethelper")) {
        return { ok: false, reason: "Privilege inspector did not switch to helper stage" };
      }
      document.querySelector("[data-diag-id='leak-audit']")?.click();
      if (!document.getElementById("cmd-diag-snippet")?.textContent.includes("jumpup_antileak")) {
        return { ok: false, reason: "Diagnostic wizard did not update command snippet" };
      }

      // 8) Docs filter & quick preview
      const docsSearch = document.getElementById("docs-search");
      const previewBtn = document.querySelector("#docs-grid .inline-inspect-btn");
      if (!docsSearch || !previewBtn) return { ok: false, reason: "missing docs interactive controls" };
      docsSearch.value = "RULES";
      docsSearch.dispatchEvent(new Event("input", { bubbles: true }));
      const visibleDocs = [...document.querySelectorAll("#docs-grid .doc-card")].filter(c => !c.hidden).length;
      if (visibleDocs !== 1) return { ok: false, reason: "Docs search expected 1 doc for RULES, got " + visibleDocs };
      docsSearch.value = "";
      docsSearch.dispatchEvent(new Event("input", { bubbles: true }));
      previewBtn.click();
      if (previewBtn.getAttribute("aria-expanded") !== "true") {
        return { ok: false, reason: "Docs quick preview did not expand" };
      }
      previewBtn.click();

      // 9) Command Palette open, filter, close
      const trigger = document.getElementById("cmd-palette-trigger");
      const backdrop = document.getElementById("cmd-palette-backdrop");
      const pInput = document.getElementById("cmd-palette-input");
      const pClose = document.getElementById("cmd-palette-close");
      if (!trigger || !backdrop || !pInput || !pClose) return { ok: false, reason: "missing command palette elements" };
      trigger.click();
      if (backdrop.hidden) return { ok: false, reason: "Command palette did not open" };
      pInput.value = "SHA-256";
      pInput.dispatchEvent(new Event("input", { bubbles: true }));
      const pItems = document.querySelectorAll("#cmd-palette-list .cmd-palette-item").length;
      if (pItems < 1) return { ok: false, reason: "Command palette search returned 0 items for SHA-256" };
      pClose.click();
      if (!backdrop.hidden) return { ok: false, reason: "Command palette did not close" };

      return { ok: true };
    })()`);
    assert(fullInteractive.ok, `Full interactive verification failed: ${fullInteractive.reason}`);
    log("All interactive modules (WAN toggles, setup customizer, SHA verifier, drawers, evidence, wizard, docs, palette) verified");

    // 6f. Optional Light/Dark Theme Toggle check
    const themeToggle = await cdp.eval(`(() => {
      const isVisible = (el) => {
        if (!el) return false;
        const st = getComputedStyle(el);
        const r = el.getBoundingClientRect();
        return st.display !== "none" && st.visibility !== "hidden" && r.width > 0 && r.height > 0;
      };
      const btn = [...document.querySelectorAll("button")].find(b => {
        if (!isVisible(b)) return false;
        const sig = (b.id + " " + b.className + " " + (b.getAttribute("aria-label") || "") + " " + b.textContent).toLowerCase();
        return sig.includes("theme") || sig.includes("light mode") || sig.includes("dark mode");
      });
      if (!btn) return { exists: false };
      const before = document.documentElement.getAttribute("data-theme") || document.body.getAttribute("data-theme") || "";
      btn.click();
      const after = document.documentElement.getAttribute("data-theme") || document.body.getAttribute("data-theme") || "";
      return { exists: true, before, after };
    })()`);

    if (themeToggle.exists) {
      assert(
        themeToggle.after !== "" && themeToggle.after !== themeToggle.before,
        `Theme toggle did not update data-theme: ${JSON.stringify(themeToggle)}`
      );
      await checkResponsiveGeometry(cdp, `desktop-1440x900-${themeToggle.after}`);
      if (themeToggle.after === "light") {
        const contrastCounts = await checkLightThemeContrast(cdp);
        log(`Light-theme WCAG AA contrast >= 4.5:1 verified (${JSON.stringify(contrastCounts)})`);
      }
      if (opts.screenshotDir && themeToggle.after === "light") {
        await cdp.eval(`window.scrollTo({ top: 0, behavior: "instant" })`);
        await capturePng(cdp, path.join(opts.screenshotDir, "desktop-light-1440.png"));
      }
      // Restore initial theme
      await cdp.eval(`(() => {
        const btn = [...document.querySelectorAll("button")].find(b => {
          const sig = (b.id + " " + b.className + " " + (b.getAttribute("aria-label") || "") + " " + b.textContent).toLowerCase();
          return sig.includes("theme") || sig.includes("light mode") || sig.includes("dark mode");
        });
        if (btn) btn.click();
      })()`);
      await sleep(80);
      log(`Theme toggle verified (${themeToggle.before || "default"} -> ${themeToggle.after})`);
    }

    // 7. Mobile 390x844 Geometry, Anchor Occlusion, Mobile Menu Toggle & Screenshot
    await setViewport(cdp, 390, 844);
    await cdp.eval(`window.scrollTo({ top: 0, behavior: "instant" })`);
    await sleep(160);
    const mobileGeom = await checkResponsiveGeometry(cdp, "mobile-390x844");
    log(`Mobile 390x844 geometry ok (${mobileGeom.controlCount} controls checked)`);

    await checkAnchorOcclusion(cdp, ["#story", "#download", "#how-it-works"], "mobile-390x844");
    log("Mobile 390x844 sticky-header anchor occlusion (#story, #download, #how-it-works) verified");
    await cdp.eval(`history.replaceState(null, "", window.location.pathname); window.scrollTo({ top: 0, behavior: "instant" });`);
    await sleep(80);

    const mobileToggleInfo = await cdp.eval(`(() => {
      const isVisible = (el) => {
        if (!el) return false;
        const st = getComputedStyle(el);
        const r = el.getBoundingClientRect();
        return st.display !== "none" && st.visibility !== "hidden" && r.width > 0 && r.height > 0;
      };
      const hdr = document.querySelector("header") || document.body;
      const btn = [...hdr.querySelectorAll("button")].find(b => {
        if (!isVisible(b)) return false;
        const sig = (b.id + " " + b.className + " " + (b.getAttribute("aria-label") || "") + " " + b.textContent).toLowerCase();
        if (sig.includes("theme")) return false;
        return b.hasAttribute("aria-expanded") || b.hasAttribute("aria-controls") || sig.includes("menu") || sig.includes("nav");
      });
      if (!btn) return { exists: false };
      const beforeExp = btn.getAttribute("aria-expanded");
      btn.click();
      const openExp = btn.getAttribute("aria-expanded");
      return { exists: true, beforeExp, openExp };
    })()`);

    if (mobileToggleInfo.exists) {
      await sleep(120);
      assert(
        mobileToggleInfo.openExp === "true" || mobileToggleInfo.openExp !== mobileToggleInfo.beforeExp,
        `Mobile menu toggle did not change state on open: ${JSON.stringify(mobileToggleInfo)}`
      );
      await checkResponsiveGeometry(cdp, "mobile-390x844-menu-open");

      const closedState = await cdp.eval(`(() => {
        const hdr = document.querySelector("header") || document.body;
        const btn = [...hdr.querySelectorAll("button")].find(b => {
          const st = getComputedStyle(b);
          const r = b.getBoundingClientRect();
          if (st.display === "none" || st.visibility === "hidden" || r.width === 0) return false;
          const sig = (b.id + " " + b.className + " " + (b.getAttribute("aria-label") || "") + " " + b.textContent).toLowerCase();
          if (sig.includes("theme")) return false;
          return b.hasAttribute("aria-expanded") || b.hasAttribute("aria-controls") || sig.includes("menu") || sig.includes("nav");
        });
        if (!btn) return { ok: false };
        btn.click();
        return { ok: true, afterExp: btn.getAttribute("aria-expanded") };
      })()`);
      await sleep(100);
      assert(
        closedState.ok && (closedState.afterExp === "false" || closedState.afterExp === mobileToggleInfo.beforeExp),
        `Mobile menu toggle did not close cleanly: ${JSON.stringify(closedState)}`
      );
      await checkResponsiveGeometry(cdp, "mobile-390x844-menu-closed");
      log("Mobile menu toggle open/close verified");
    }

    if (opts.screenshotDir) {
      await cdp.eval(`window.scrollTo(0, 0)`);
      await capturePng(cdp, path.join(opts.screenshotDir, "mobile-390.png"));
    }

    // 8. Final Runtime / Network / Console Error Assertions
    assert(
      externalNetworkRequests.length === 0,
      `External CDN/non-localhost network requests detected: ${externalNetworkRequests.join(" | ")}`
    );
    assert(
      httpFailures.length === 0,
      `HTTP >= 400 responses observed: ${httpFailures.join(" | ")}`
    );
    assert(
      failedRequests.length === 0,
      `Failed network requests observed: ${failedRequests.join(" | ")}`
    );
    assert(
      consoleErrors.length === 0,
      `Browser console errors observed: ${consoleErrors.join(" | ")}`
    );
    assert(
      pageErrors.length === 0,
      `Uncaught page exceptions observed: ${pageErrors.join(" | ")}`
    );

    process.stdout.write(
      JSON.stringify({
        ok: true,
        site_dir: siteDirAbs,
        url: baseUrl,
        images_verified: assetReport.imgCount,
        anchors_verified: assetReport.anchorCount,
        hashes_verified: EXPECTED_ARTIFACTS.length,
        console_errors: 0,
        page_errors: 0,
        http_failures: 0,
        external_requests: 0,
        screenshots_dir: opts.screenshotDir || null,
      }) + "\n"
    );
  } finally {
    if (cdp) {
      await cdp.close();
    }
    await stopChild(braveProc);
    if (serverObj && serverObj.server) {
      await new Promise((resolve) => serverObj.server.close(resolve));
    }
    fs.rmSync(braveProfileDir, { recursive: true, force: true });
  }
}

main().catch((err) => {
  process.stderr.write(`[verify_website:error] ${err && err.stack ? err.stack : String(err)}\n`);
  process.exit(1);
});
