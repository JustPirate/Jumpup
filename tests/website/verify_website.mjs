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
    filename: "jumpup-1.0.0-1-x86_64.pkg.tar.zst",
    sha256: "28cc2d0dcba372cd48167b06c078f8bb77c56bab7936a1eed6e738bd5cea337f",
  },
  {
    platform: "linux",
    distro: "debian",
    filename: "jumpup_1.0.0.ubuntu24.04-1_amd64.deb",
    sha256: "5b6b09c4c2a1999b80a88a8afc776a671cef1f3132172d0652327c29746c1252",
  },
  {
    platform: "linux",
    distro: "fedora",
    filename: "jumpup-1.0.0-1.fc45.x86_64.rpm",
    sha256: "fa07d3944e5ccb67a57c4c39a78f5b8c456ccb62e177ac185034e22afc6d5ddb",
  },
  {
    platform: "linux",
    distro: "appimage",
    filename: "JumpUp-1.0.0-x86_64.AppImage",
    sha256: "ab66d6be4e6304f04ca7d4c26fe24b3b2f854891c959e73bc354b241ede007d5",
  },
  {
    platform: "linux",
    distro: "portable",
    filename: "jumpup-1.0.0-linux-x86_64.tar.xz",
    sha256: "e9bcfa846f7df0c8aa7743659e3c676563268a4218ad76aaeb166b5b2cf88735",
  },
  {
    platform: "windows",
    filename: "jumpup-1.0.0-windows-AMD64.exe",
    sha256: "7677f665a88cf31868b1a9ba7d18f86f95ef5cf9a5ad19e0c5eb7fc9bb692de6",
  },
  {
    platform: "windows",
    filename: "jumpup-1.0.0-windows-AMD64.zip",
    sha256: "209ad8e62baba3b56e36cfc6eb2f319d7a0789efb8cc2d62b6007699d5a1e893",
  },
  {
    platform: "macos",
    filename: "jumpup-1.0.0-macos-arm64.dmg",
    sha256: "9bc830ff9a2e238b72c17a9f4d969fca9764adcbf51ec2a18251f5b82aeefe5e",
  },
  {
    platform: "macos",
    filename: "jumpup-1.0.0-macos-arm64.tar.gz",
    sha256: "02d60aff983e381006400c677a9a2682e6ba0fb046039443752b19bb3e4533ad",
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

function checkRawWebsiteReleaseReadiness(siteDirAbs) {
  const targetFiles = ["index.html", "app.js"];
  const unreleasedFound = [];
  for (const rel of targetFiles) {
    const abs = path.join(siteDirAbs, rel);
    assert(fs.existsSync(abs), `Required website source file missing: ${abs}`);
    const content = fs.readFileSync(abs, "utf8");
    if (/\[unreleased\]/i.test(content)) {
      unreleasedFound.push(rel);
    }
  }
  assert(
    unreleasedFound.length === 0,
    `Stale [Unreleased] occurrence found in raw website source: ${unreleasedFound.join(", ")}`
  );
}

function checkWebsiteFontsDirectory(siteDirAbs) {
  const cssPath = path.join(siteDirAbs, "styles.css");
  const fontsDir = path.join(siteDirAbs, "assets", "fonts");
  assert(fs.existsSync(cssPath), `Required stylesheet missing: ${cssPath}`);
  assert(fs.existsSync(fontsDir), `Required fonts directory missing: ${fontsDir}`);

  const css = fs.readFileSync(cssPath, "utf8");
  const declaredFonts = new Set();
  for (const m of css.matchAll(/url\((["']?)\.\/assets\/fonts\/([^)"']+\.woff2)\1\)/g)) {
    declaredFonts.add(m[2]);
  }
  assert(
    declaredFonts.size === 6,
    `Expected 6 declared @font-face .woff2 files in styles.css, found ${declaredFonts.size}: ${[...declaredFonts].join(", ")}`
  );

  const filesOnDisk = fs.readdirSync(fontsDir).filter((f) => f.endsWith(".woff2"));
  const unused = filesOnDisk.filter((f) => !declaredFonts.has(f));
  const missing = [...declaredFonts].filter((f) => !filesOnDisk.includes(f));
  assert(
    unused.length === 0,
    `Unused .woff2 font files found in website/assets/fonts/: ${unused.join(", ")}`
  );
  assert(
    missing.length === 0,
    `Declared @font-face .woff2 files missing from website/assets/fonts/: ${missing.join(", ")}`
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
  [".webm", "video/webm"],
  [".mp4", "video/mp4"],
  [".vtt", "text/vtt; charset=utf-8"],
  [".opus", "audio/opus"],
  [".ogg", "audio/ogg"],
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
    const rangeHeader = typeof req.headers.range === "string" ? req.headers.range.trim() : "";

    if (rangeHeader) {
      const m = /^bytes=(\d*)-(\d*)$/i.exec(rangeHeader);
      let start = NaN;
      let end = NaN;
      let valid = false;

      if (m && (m[1] !== "" || m[2] !== "") && stat.size > 0) {
        if (m[1] === "") {
          const suffixLen = Number.parseInt(m[2], 10);
          if (Number.isFinite(suffixLen) && suffixLen > 0) {
            start = Math.max(0, stat.size - suffixLen);
            end = stat.size - 1;
            valid = true;
          }
        } else {
          start = Number.parseInt(m[1], 10);
          end = m[2] === "" ? stat.size - 1 : Math.min(stat.size - 1, Number.parseInt(m[2], 10));
          if (
            Number.isFinite(start) &&
            Number.isFinite(end) &&
            start >= 0 &&
            start < stat.size &&
            end >= start
          ) {
            valid = true;
          }
        }
      }

      if (!valid) {
        res.writeHead(416, {
          "Content-Type": "text/plain; charset=utf-8",
          "Content-Range": `bytes */${stat.size}`,
          "Accept-Ranges": "bytes",
          "Cache-Control": "no-store",
        });
        res.end(method === "HEAD" ? undefined : "Range Not Satisfiable");
        return;
      }

      res.writeHead(206, {
        "Content-Type": contentType,
        "Accept-Ranges": "bytes",
        "Content-Range": `bytes ${start}-${end}/${stat.size}`,
        "Content-Length": end - start + 1,
        "Cache-Control": "no-store",
      });
      if (method === "HEAD") {
        res.end();
        return;
      }
      fs.createReadStream(candidate, { start, end }).pipe(res);
      return;
    }

    res.writeHead(200, {
      "Content-Type": contentType,
      "Accept-Ranges": "bytes",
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
  const pageTarget = await waitFor(
    async () => {
      const targetsRes = await fetch(`http://127.0.0.1:${port}/json/list`);
      if (!targetsRes.ok) return null;
      const targets = await targetsRes.json();
      if (!Array.isArray(targets)) return null;
      return targets.find((t) => t.type === "page" && t.webSocketDebuggerUrl) || null;
    },
    5000,
    50,
    "CDP page target with webSocketDebuggerUrl"
  );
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

    // Collect interactive controls in header, nav, hero CTAs, tablists, showcase, benchmark visualizer, and open lightbox
    const selectors = [
      "header a",
      "header button",
      "nav a",
      "nav button",
      "[role='tablist'] [role='tab']",
      "main > section:first-of-type a",
      "main > section:first-of-type button",
      ".hero a",
      ".hero button",
      "#showcase button",
      "#showcase [role='slider']",
      "#benchmark-visualizer button",
      "#media-lightbox:not([hidden]) button"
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

    // Proportional media scaling & container overflow check for visible <video> and <img>
    const mediaIssues = [];
    let mediaChecked = 0;
    const findLayoutContainer = (el) => {
      let cur = el.parentElement;
      while (cur && cur !== document.body) {
        if (getComputedStyle(cur).display !== "contents") return cur;
        cur = cur.parentElement;
      }
      return document.documentElement;
    };

    for (const vid of document.querySelectorAll("video")) {
      if (!isVisible(vid)) continue;
      mediaChecked++;
      const r = vid.getBoundingClientRect();
      const parent = findLayoutContainer(vid);
      const pr = parent.getBoundingClientRect();
      if (r.right > vw + 1 || r.left < -1 || r.width > pr.width + 1.5) {
        mediaIssues.push("video#" + (vid.id || "video") + " overflow w=" + Math.round(r.width) + " parentW=" + Math.round(pr.width) + " vw=" + vw);
      }
      if (vid.videoWidth > 0 && vid.videoHeight > 0 && r.width > 0 && r.height > 0) {
        const natRatio = vid.videoWidth / vid.videoHeight;
        const renRatio = r.width / r.height;
        const diff = Math.abs(natRatio - renRatio) / natRatio;
        if (diff > 0.05) {
          mediaIssues.push("video#" + (vid.id || "video") + " aspect distortion nat=" + natRatio.toFixed(3) + " ren=" + renRatio.toFixed(3));
        }
      }
    }

    for (const img of document.querySelectorAll("img")) {
      if (!isVisible(img)) continue;
      mediaChecked++;
      const r = img.getBoundingClientRect();
      const parent = findLayoutContainer(img);
      const pr = parent.getBoundingClientRect();
      if (r.right > vw + 1 || r.left < -1 || r.width > pr.width + 1.5) {
        mediaIssues.push("img(" + (img.id || img.getAttribute("src") || "") + ") overflow w=" + Math.round(r.width) + " parentW=" + Math.round(pr.width) + " vw=" + vw);
      }
      if (img.naturalWidth > 0 && img.naturalHeight > 0 && r.width > 0 && r.height > 0) {
        const natRatio = img.naturalWidth / img.naturalHeight;
        const cw = img.clientWidth > 0 ? img.clientWidth : r.width;
        const ch = img.clientHeight > 0 ? img.clientHeight : r.height;
        const renRatio = cw / ch;
        const diff = Math.abs(natRatio - renRatio) / natRatio;
        if (diff > 0.05) {
          mediaIssues.push("img(" + (img.id || img.getAttribute("src") || "") + ") aspect distortion nat=" + natRatio.toFixed(3) + " ren=" + renRatio.toFixed(3));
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
      mediaChecked,
      mediaIssues,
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
  assert(
    geom.mediaIssues.length === 0,
    `[${label}] Media scaling/aspect/overflow issues: ${geom.mediaIssues.join("; ")}`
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

async function checkThemeContrast(cdp, themeName = "light") {
  // Ensure Source & Verify panel and Transcript panel are visible so all links/surfaces render
  const prevState = await cdp.eval(`(() => {
    const dl = document.getElementById("download");
    const active = dl ? dl.querySelector("[role='tab'][aria-selected='true']") : null;
    const srcTab = dl ? [...dl.querySelectorAll("[role='tab']")].find(t => /source/i.test(t.textContent || "")) : null;
    if (srcTab) srcTab.click();
    const trBtn = document.getElementById("tour-transcript-btn");
    const trWasOpen = trBtn ? trBtn.getAttribute("aria-expanded") === "true" : false;
    if (trBtn && !trWasOpen) trBtn.click();
    return { prevTabId: active ? active.id : "", trWasOpen };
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
        const isDark = document.documentElement.getAttribute("data-theme") !== "light";
        let acc = isDark ? [7, 8, 11, 1] : [255, 255, 255, 1];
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
        ".media-ctrl-btn",
        ".gallery-tab[aria-selected='true']",
        ".tour-chapter-btn",
        ".tour-time",
        "#low-bandwidth-status",
        "#tour-transcript-panel",
        ".bench-mode-btn",
        ".bench-val-col",
        ".bench-sub",
        ".gallery-caption",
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
      `${themeName}-theme WCAG AA contrast (< 4.5:1) failures: ${JSON.stringify(report.failures)}`
    );
    return report.counts;
  } finally {
    await cdp.eval(`(() => {
      if (${JSON.stringify(prevState.prevTabId)}) {
        document.getElementById(${JSON.stringify(prevState.prevTabId)})?.click();
      }
      const trBtn = document.getElementById("tour-transcript-btn");
      if (trBtn && !${JSON.stringify(prevState.trWasOpen)} && trBtn.getAttribute("aria-expanded") === "true") {
        trBtn.click();
      }
    })()`);
    await sleep(60);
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
    const hero = document.getElementById("how-it-works") || document.getElementById("hero");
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
    resetRes.wanStates.length === 4 && resetRes.wanStates.every((s) => s === "UP_HEALTHY"),
    `#wan-reset-btn did not restore all 4 WAN pills to UP_HEALTHY: ${JSON.stringify(resetRes.wanStates)}`
  );
  assert(
    findStaleForbiddenMatches(resetRes.heroText, ["1.22s", "+5.42s"]).length === 0,
    "Stale 1.22s / +5.42s string present in #how-it-works after stop/reset"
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

async function verifyVerificationSection(cdp, log) {
  const ver = await cdp.eval(`(() => {
    const sec = document.getElementById("verification");
    if (!sec) return { ok: false, reason: "missing #verification" };
    const fullText = sec.textContent || "";
    const untestedCol = document.getElementById("evidence-untested-col") || sec;
    const untestedText = untestedCol.innerText || untestedCol.textContent || "";
    const visibleRows = [...sec.querySelectorAll(".evidence-row")].filter((el) => !el.hidden).length;
    const visibleUntested = [...sec.querySelectorAll(".untested-item")].filter((el) => !el.hidden).length;
    const countText = (document.getElementById("evidence-count")?.textContent || "").trim();
    return { ok: true, fullText, untestedText, visibleRows, visibleUntested, countText };
  })()`);
  assert(ver.ok, `#verification check failed: ${ver.reason}`);

  const requiredVerifiedPatterns = [
    { label: "11/11 CTest", re: /\b11\/11\b/ },
    { label: "12/12 jumpup_nethelper_tests", re: /\b12\/12\b/ },
    { label: "E1", re: /\bE1\b/ },
    { label: "E1b", re: /\bE1b\b/ },
    { label: "E3", re: /\bE3\b/ },
    { label: "42.483 Mbps", re: /\b42\.483\s*Mbps\b/i },
    { label: "59.436 Mbps", re: /\b59\.436\s*Mbps\b/i },
    { label: "NetworkManager+systemd-networkd", re: /NetworkManager\+systemd-networkd/i },
    { label: "Linux & Windows Tested", re: /\bLinux\b[\s\S]*\bWindows\b[\s\S]*\bTested\b/i },
  ];
  for (const req of requiredVerifiedPatterns) {
    assert(
      req.re.test(ver.fullText),
      `#verification missing expected verified coverage '${req.label}'`
    );
  }

  const requiredUntestedPatterns = [
    { label: "E2", re: /\bE2\b/ },
    { label: "E4", re: /\bE4\b/ },
    { label: "E5", re: /\bE5\b/ },
    { label: "E6", re: /\bE6\b/ },
    { label: "E7", re: /\bE7\b/ },
    { label: "E8", re: /\bE8\b/ },
    { label: "E9", re: /\bE9\b/ },
    { label: "E10", re: /\bE10\b/ },
    { label: "macOS", re: /\bmacOS\b/i },
  ];
  for (const req of requiredUntestedPatterns) {
    assert(
      req.re.test(ver.untestedText),
      `#verification NOT TESTED register missing '${req.label}'`
    );
  }
  assert(
    !/\bWindows\b/i.test(ver.untestedText),
    `#verification NOT TESTED register unexpectedly mentions 'Windows': ${ver.untestedText}`
  );

  const countMatch = ver.countText.match(/\b(\d+)\b/);
  assert(
    countMatch && Number.parseInt(countMatch[1], 10) === ver.visibleRows + ver.visibleUntested,
    `#evidence-count '${ver.countText}' does not match initial visible items (${ver.visibleRows} rows + ${ver.visibleUntested} untested)`
  );
  log(
    `#verification metrics & NOT TESTED register verified (${ver.visibleRows} rows, ${ver.visibleUntested} untested items)`
  );
}

async function verifySetupCustomizer(cdp, log) {
  const cases = [
    {
      distroPattern: "^arch\\b",
      priv: "manual",
      launch: "app",
      mustContain: [
        "/usr/lib/jumpup/jumpup-nethelper --socket /tmp/jumpup-nethelper.sock",
        "systemctl --user set-environment JUMPUP_NETHELPER_SOCK=/tmp/jumpup-nethelper.sock",
        "jumpup-launch",
      ],
      mustMatch: [
        /systemctl --user set-environment JUMPUP_NETHELPER_SOCK=\/tmp\/jumpup-nethelper\.sock[\s\S]*jumpup-launch/,
      ],
    },
    {
      distroPattern: "debian|ubuntu",
      priv: "manual",
      launch: "app",
      mustContain: [
        "/usr/libexec/jumpup/jumpup-nethelper --socket /tmp/jumpup-nethelper.sock",
        "systemctl --user set-environment JUMPUP_NETHELPER_SOCK=/tmp/jumpup-nethelper.sock",
        "jumpup-launch",
      ],
      mustMatch: [
        /systemctl --user set-environment JUMPUP_NETHELPER_SOCK=\/tmp\/jumpup-nethelper\.sock[\s\S]*jumpup-launch/,
      ],
    },
    {
      distroPattern: "fedora",
      priv: "manual",
      launch: "app",
      mustContain: [
        "/usr/libexec/jumpup/jumpup-nethelper --socket /tmp/jumpup-nethelper.sock",
        "systemctl --user set-environment JUMPUP_NETHELPER_SOCK=/tmp/jumpup-nethelper.sock",
        "jumpup-launch",
      ],
      mustMatch: [
        /systemctl --user set-environment JUMPUP_NETHELPER_SOCK=\/tmp\/jumpup-nethelper\.sock[\s\S]*jumpup-launch/,
      ],
    },
    {
      distroPattern: "portable",
      priv: "manual",
      launch: "app",
      mustContain: ["tar -xf", "libexec/jumpup/jumpup-nethelper --socket /tmp/jumpup-nethelper.sock"],
      mustNotContain: ["/libexec/jumpup-nethelper"],
    },
    {
      distroPattern: "appimage",
      priv: "polkit",
      launch: "app",
      mustContain: ["--appimage-extract", "install-helper.sh"],
    },
    {
      distroPattern: "portable",
      priv: "polkit",
      launch: "app",
      mustContain: ["tar -xf", "install-helper.sh"],
    },
    {
      distroPattern: "appimage",
      priv: "manual",
      launch: "app",
      mustContain: [
        "--appimage-extract",
        "JUMPUP_NETHELPER_SOCK=/tmp/jumpup-nethelper.sock",
        "./JumpUp-1.0.0-x86_64.AppImage",
      ],
      mustNotMatch: [/\.\/JumpUp-1\.0\.0-x86_64\.AppImage\s+--nethelper-sock\b/],
    },
    {
      distroPattern: "^arch\\b",
      priv: "manual",
      launch: "systemd-user",
      mustContain: [
        "systemctl --user set-environment JUMPUP_NETHELPER_SOCK=/tmp/jumpup-nethelper.sock",
        "systemctl --user enable --now jumpup.service",
      ],
    },
    {
      distroPattern: "debian|ubuntu",
      priv: "manual",
      launch: "systemd-user",
      mustContain: [
        "systemctl --user set-environment JUMPUP_NETHELPER_SOCK=/tmp/jumpup-nethelper.sock",
        "systemctl --user enable --now jumpup.service",
      ],
    },
    {
      distroPattern: "fedora",
      priv: "manual",
      launch: "systemd-user",
      mustContain: [
        "systemctl --user set-environment JUMPUP_NETHELPER_SOCK=/tmp/jumpup-nethelper.sock",
        "systemctl --user enable --now jumpup.service",
      ],
    },
    {
      distroPattern: "appimage",
      priv: "manual",
      launch: "systemd-user",
      mustContain: ["JUMPUP_NETHELPER_SOCK=/tmp/jumpup-nethelper.sock", "JumpUp-1.0.0-x86_64.AppImage"],
      mustNotContain: ["systemctl --user enable --now jumpup.service"],
    },
    {
      distroPattern: "portable",
      priv: "manual",
      launch: "systemd-user",
      mustContain: ["JUMPUP_NETHELPER_SOCK=/tmp/jumpup-nethelper.sock", "jumpup-launch"],
      mustNotContain: ["systemctl --user enable --now jumpup.service"],
    },
    {
      distroPattern: "^arch\\b",
      priv: "polkit",
      launch: "custom-cli",
      mustContain: ["--ui-port 8080"],
    },
  ];

  const runCase = async (c) => {
    const res = await cdp.eval(`(() => {
      const dl = document.getElementById("download");
      const linuxTab = [...dl.querySelectorAll("[role='tab']")].find((t) => /^linux\\b/i.test((t.textContent || "").trim()));
      if (linuxTab) linuxTab.click();
      const linuxPanel = [...dl.querySelectorAll("[role='tabpanel']")].find((p) => !p.hidden && getComputedStyle(p).display !== "none") || dl;
      const dBtn = [...linuxPanel.querySelectorAll("[role='tab'], button")].find((el) => {
        const st = getComputedStyle(el);
        return st.display !== "none" && st.visibility !== "hidden" && new RegExp(${JSON.stringify(c.distroPattern)}, "i").test((el.textContent || "").trim());
      });
      if (!dBtn) return { ok: false, reason: "distro button not found: " + ${JSON.stringify(c.distroPattern)} };
      dBtn.click();

      const pBtn = document.querySelector("[data-priv-mode='" + ${JSON.stringify(c.priv)} + "']");
      const lBtn = document.querySelector("[data-launch-mode='" + ${JSON.stringify(c.launch)} + "']");
      const pre = document.getElementById("cmd-custom-setup");
      if (!pBtn || !lBtn || !pre) return { ok: false, reason: "missing setup customizer controls" };
      pBtn.click();
      lBtn.click();
      return { ok: true, output: pre.textContent || "" };
    })()`);

    assert(res.ok, `Setup customizer case (${c.distroPattern}, ${c.priv}, ${c.launch}) error: ${res.reason}`);
    for (const s of c.mustContain || []) {
      assert(
        res.output.includes(s),
        `Setup customizer (${c.distroPattern}, ${c.priv}, ${c.launch}) missing '${s}' in:\n${res.output}`
      );
    }
    for (const rx of c.mustMatch || []) {
      assert(
        rx.test(res.output),
        `Setup customizer (${c.distroPattern}, ${c.priv}, ${c.launch}) missing pattern ${rx} in:\n${res.output}`
      );
    }
    for (const s of c.mustNotContain || []) {
      assert(
        !res.output.includes(s),
        `Setup customizer (${c.distroPattern}, ${c.priv}, ${c.launch}) unexpectedly contained '${s}' in:\n${res.output}`
      );
    }
    for (const rx of c.mustNotMatch || []) {
      assert(
        !rx.test(res.output),
        `Setup customizer (${c.distroPattern}, ${c.priv}, ${c.launch}) matched forbidden ${rx} in:\n${res.output}`
      );
    }
  };

  try {
    for (const c of cases) {
      await runCase(c);
    }
  } finally {
    await runCase({ distroPattern: "^arch\\b", priv: "socket", launch: "app" });
  }
  log(`Setup Customizer verified across ${cases.length} distro/privilege/launch combinations`);
}

async function sendTabKey(cdp, shift = false) {
  const modifiers = shift ? 8 : 0;
  await cdp.send("Input.dispatchKeyEvent", {
    type: "rawKeyDown",
    key: "Tab",
    code: "Tab",
    windowsVirtualKeyCode: 9,
    nativeVirtualKeyCode: 9,
    modifiers,
  });
  await cdp.send("Input.dispatchKeyEvent", {
    type: "keyUp",
    key: "Tab",
    code: "Tab",
    windowsVirtualKeyCode: 9,
    nativeVirtualKeyCode: 9,
    modifiers,
  });
  await sleep(25);
}

async function verifyCommandPaletteFocusTrap(cdp, log) {
  const openRes = await cdp.eval(`(() => {
    const trigger = document.getElementById("cmd-palette-trigger");
    const backdrop = document.getElementById("cmd-palette-backdrop");
    const pInput = document.getElementById("cmd-palette-input");
    const pClose = document.getElementById("cmd-palette-close");
    if (!trigger || !backdrop || !pInput || !pClose) return { ok: false, reason: "missing command palette elements" };
    trigger.click();
    if (backdrop.hidden) return { ok: false, reason: "Command palette did not open" };
    pInput.value = "SHA-256";
    pInput.dispatchEvent(new Event("input", { bubbles: true }));
    const shaItems = document.querySelectorAll("#cmd-palette-list .cmd-palette-item").length;
    if (shaItems < 1) return { ok: false, reason: "Command palette search returned 0 items for SHA-256" };
    pInput.value = "";
    pInput.dispatchEvent(new Event("input", { bubbles: true }));
    const focusables = [...document.querySelectorAll(".cmd-palette input, .cmd-palette button, .cmd-palette [tabindex]")].filter((el) => !el.disabled && el.offsetParent !== null).length;
    return {
      ok: true,
      focusables,
      initialInside: Boolean(document.querySelector(".cmd-palette")?.contains(document.activeElement)),
      initialId: document.activeElement?.id || document.activeElement?.tagName || "",
    };
  })()`);
  assert(openRes.ok, `Command palette setup failed: ${openRes.reason}`);
  assert(openRes.initialInside, "Command palette did not focus inside .cmd-palette on open");
  assert(openRes.focusables >= 3, `Expected >= 3 focusable controls in .cmd-palette, found ${openRes.focusables}`);

  try {
    const visited = new Set([openRes.initialId]);
    const steps = openRes.focusables + 2;
    for (let i = 0; i < steps; i++) {
      await sendTabKey(cdp, false);
      const state = await cdp.eval(`(() => {
        const dlg = document.querySelector(".cmd-palette");
        const active = document.activeElement;
        return {
          inside: Boolean(dlg && active && dlg.contains(active)),
          sig: active ? (active.id || (active.tagName + ":" + (active.textContent || "").trim().slice(0, 24))) : "none",
        };
      })()`);
      assert(state.inside, `Tab step ${i + 1} escaped .cmd-palette focus trap (active=${state.sig})`);
      visited.add(state.sig);
    }
    assert(visited.size >= 3, `Tab did not cycle across controls inside .cmd-palette (visited=${JSON.stringify([...visited])})`);

    // Focus first focusable (#cmd-palette-input) and verify Shift+Tab wraps inside .cmd-palette
    await cdp.eval(`document.getElementById("cmd-palette-input")?.focus()`);
    await sendTabKey(cdp, true);
    const shiftState = await cdp.eval(`(() => {
      const dlg = document.querySelector(".cmd-palette");
      const active = document.activeElement;
      return {
        inside: Boolean(dlg && active && dlg.contains(active)),
        sig: active ? (active.id || (active.tagName + ":" + (active.textContent || "").trim().slice(0, 24))) : "none",
        isInput: active === document.getElementById("cmd-palette-input"),
      };
    })()`);
    assert(shiftState.inside && !shiftState.isInput, `Shift+Tab from input escaped or failed to wrap inside .cmd-palette (${JSON.stringify(shiftState)})`);
  } finally {
    const closed = await cdp.eval(`(() => {
      document.getElementById("cmd-palette-close")?.click();
      return Boolean(document.getElementById("cmd-palette-backdrop")?.hidden);
    })()`);
    assert(closed, "Command palette did not close cleanly");
  }
  log("Command palette Tab / Shift+Tab focus containment verified");
}

async function verifyShaFileNameXss(cdp, log) {
  const triggerRes = await cdp.eval(`(() => {
    const dropzone = document.getElementById("sha-dropzone");
    const fileInput = document.getElementById("sha-file-input");
    const resultEl = document.getElementById("sha-verify-result");
    if (!dropzone || !fileInput || !resultEl) {
      return { ok: false, reason: "missing SHA dropzone/file-input/result elements" };
    }
    window.__xssTriggered = false;
    const maliciousName = "<img src=x onerror='window.__xssTriggered=true'>.bin";
    const dt = new DataTransfer();
    dt.items.add(new File([new Uint8Array([1, 2, 3, 4])], maliciousName, { type: "application/octet-stream" }));
    if (typeof DragEvent === "function") {
      dropzone.dispatchEvent(new DragEvent("drop", { bubbles: true, cancelable: true, dataTransfer: dt }));
    } else {
      fileInput.files = dt.files;
      fileInput.dispatchEvent(new Event("change", { bubbles: true }));
    }
    return { ok: true };
  })()`);
  assert(triggerRes.ok, `SHA-256 filename XSS test setup failed: ${triggerRes.reason}`);

  const outcome = await waitFor(
    async () =>
      await cdp.eval(`(() => {
        const resultEl = document.getElementById("sha-verify-result");
        const status = resultEl ? resultEl.getAttribute("data-status") : null;
        if (status !== "match" && status !== "mismatch") return null;
        return {
          status,
          xssTriggered: window.__xssTriggered === true,
          imgCount: document.querySelectorAll("#sha-verify-result img").length,
          text: resultEl.textContent || "",
        };
      })()`),
    5000,
    50,
    "#sha-verify-result update after file drop"
  );

  assert(!outcome.xssTriggered, "DOM XSS triggered via malicious filename in SHA-256 file verifier");
  assert(
    outcome.imgCount === 0,
    `Injected <img> element rendered inside #sha-verify-result (imgCount=${outcome.imgCount})`
  );
  assert(
    outcome.text.includes("<img"),
    `#sha-verify-result did not safely display literal '<img' text content: ${outcome.text}`
  );

  const cleared = await cdp.eval(`(() => {
    document.getElementById("sha-clear-btn")?.click();
    delete window.__xssTriggered;
    const hexInput = document.getElementById("sha-hex-input");
    const resultEl = document.getElementById("sha-verify-result");
    return Boolean(hexInput && hexInput.value === "" && resultEl && !resultEl.hasAttribute("data-status"));
  })()`);
  assert(cleared, "#sha-clear-btn did not reset SHA-256 verifier after filename XSS test");
  log("SHA-256 file verifier DOM XSS regression check passed");
}

async function sendKey(cdp, key, code, keyCode, modifiers = 0) {
  await cdp.send("Input.dispatchKeyEvent", {
    type: "rawKeyDown",
    key,
    code,
    windowsVirtualKeyCode: keyCode,
    nativeVirtualKeyCode: keyCode,
    modifiers,
  });
  await cdp.send("Input.dispatchKeyEvent", {
    type: "keyUp",
    key,
    code,
    windowsVirtualKeyCode: keyCode,
    nativeVirtualKeyCode: keyCode,
    modifiers,
  });
  await sleep(30);
}

async function verifyShowcase(cdp, opts, log) {
  await cdp.eval(`document.getElementById("showcase")?.scrollIntoView({ behavior: "instant", block: "start" })`);
  await sleep(160);

  // 1. Verify <video id="tour-video">, <source> order, and <track> WebVTT captions
  const vidMeta = await waitFor(
    async () =>
      await cdp.eval(`(() => {
        const vid = document.getElementById("tour-video");
        if (!vid) return null;
        if (vid.readyState < 1 || vid.videoWidth <= 0 || vid.videoHeight <= 0) return null;
        const sources = [...vid.querySelectorAll("source")].map((s) => ({
          src: s.getAttribute("src") || "",
          type: s.getAttribute("type") || "",
        }));
        const track = vid.textTracks && vid.textTracks.length > 0 ? vid.textTracks[0] : null;
        if (track && track.mode !== "showing") track.mode = "showing";
        const cueCount = track && track.cues ? track.cues.length : 0;
        if (cueCount < 4) return null;
        return {
          readyState: vid.readyState,
          videoWidth: vid.videoWidth,
          videoHeight: vid.videoHeight,
          duration: vid.duration,
          preload: vid.getAttribute("preload") || "",
          sources,
          cueCount,
        };
      })()`),
    8000,
    80,
    "#tour-video metadata and WebVTT cues"
  );

  assert(
    vidMeta.sources.length >= 2 &&
      vidMeta.sources[0].type === "video/webm" &&
      vidMeta.sources[0].src.endsWith(".webm") &&
      vidMeta.sources[1].type === "video/mp4" &&
      vidMeta.sources[1].src.endsWith(".mp4"),
    `#tour-video <source> order invalid (expected .webm before .mp4): ${JSON.stringify(vidMeta.sources)}`
  );
  assert(vidMeta.preload === "metadata", `Expected #tour-video preload="metadata", got "${vidMeta.preload}"`);
  assert(vidMeta.cueCount >= 4, `Expected >= 4 WebVTT cues, got ${vidMeta.cueCount}`);

  // 2. Exercise #tour-play-btn (verify readyState >= 2 & play/pause toggle), #tour-mute-btn, #tour-captions-btn, #tour-transcript-btn
  await cdp.eval(`document.getElementById("tour-play-btn")?.click()`);
  const playState = await waitFor(
    async () =>
      await cdp.eval(`(() => {
        const vid = document.getElementById("tour-video");
        const btn = document.getElementById("tour-play-btn");
        if (!vid || !btn) return null;
        if (vid.readyState < 2 || vid.paused) return null;
        return {
          readyState: vid.readyState,
          paused: vid.paused,
          pressed: btn.getAttribute("aria-pressed"),
        };
      })()`),
    6000,
    80,
    "#tour-video playback start (readyState >= 2)"
  );
  assert(playState.pressed === "true", `#tour-play-btn aria-pressed expected "true", got ${playState.pressed}`);

  await cdp.eval(`document.getElementById("tour-play-btn")?.click()`);
  await sleep(80);
  const pauseState = await cdp.eval(`(() => {
    const vid = document.getElementById("tour-video");
    const btn = document.getElementById("tour-play-btn");
    return { paused: vid?.paused, pressed: btn?.getAttribute("aria-pressed") };
  })()`);
  assert(pauseState.paused === true && pauseState.pressed === "false", `Pause toggle failed: ${JSON.stringify(pauseState)}`);

  const controlsCheck = await cdp.eval(`(() => {
    const vid = document.getElementById("tour-video");
    const muteBtn = document.getElementById("tour-mute-btn");
    const capBtn = document.getElementById("tour-captions-btn");
    const trBtn = document.getElementById("tour-transcript-btn");
    const trPanel = document.getElementById("tour-transcript-panel");
    if (!vid || !muteBtn || !capBtn || !trBtn || !trPanel) {
      return { ok: false, reason: "missing tour control elements" };
    }

    const muted0 = vid.muted;
    muteBtn.click();
    const muted1 = vid.muted;
    const mutePressed1 = muteBtn.getAttribute("aria-pressed");
    muteBtn.click();
    const muted2 = vid.muted;
    if (muted0 !== true || muted1 !== false || mutePressed1 !== "false" || muted2 !== true) {
      return { ok: false, reason: "Mute toggle mismatch: " + JSON.stringify({ muted0, muted1, mutePressed1, muted2 }) };
    }

    capBtn.click();
    const capMode1 = vid.textTracks[0]?.mode;
    const capPressed1 = capBtn.getAttribute("aria-pressed");
    capBtn.click();
    const capMode2 = vid.textTracks[0]?.mode;
    const capPressed2 = capBtn.getAttribute("aria-pressed");
    if (capMode1 !== "hidden" || capPressed1 !== "false" || capMode2 !== "showing" || capPressed2 !== "true") {
      return { ok: false, reason: "Captions toggle mismatch: " + JSON.stringify({ capMode1, capPressed1, capMode2, capPressed2 }) };
    }

    trBtn.click();
    const trOpen = trBtn.getAttribute("aria-expanded") === "true" && !trPanel.hidden;
    trBtn.click();
    const trClosed = trBtn.getAttribute("aria-expanded") === "false" && trPanel.hidden;
    if (!trOpen || !trClosed) {
      return { ok: false, reason: "Transcript drawer toggle failed: " + JSON.stringify({ trOpen, trClosed }) };
    }

    return { ok: true };
  })()`);
  assert(controlsCheck.ok, `Tour controls check failed: ${controlsCheck.reason}`);

  // 3. Exercise chapter jump buttons [data-tour-seek]
  const seekTargets = [5.5, 11.5, 17.5, 0];
  for (const targetSec of seekTargets) {
    await cdp.eval(`(() => {
      const btn = document.querySelector(".tour-chapter-btn[data-tour-seek='" + ${JSON.stringify(String(targetSec))} + "']");
      btn?.click();
    })()`);
    const seeked = await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const vid = document.getElementById("tour-video");
          const btn = document.querySelector(".tour-chapter-btn[data-tour-seek='" + ${JSON.stringify(String(targetSec))} + "']");
          if (!vid || !btn) return null;
          if (Math.abs(vid.currentTime - ${targetSec}) > 1.2) return null;
          if (btn.getAttribute("aria-pressed") !== "true") return null;
          return { currentTime: vid.currentTime, pressed: btn.getAttribute("aria-pressed") };
        })()`),
      3000,
      40,
      `chapter seek to ${targetSec}s`
    );
    assert(seeked, `Chapter jump to ${targetSec}s failed`);
  }

  // 4. Exercise #tour-scrubber keyboard ArrowRight / ArrowLeft
  await cdp.eval(`(() => {
    const sc = document.getElementById("tour-scrubber");
    sc?.scrollIntoView({ behavior: "instant", block: "center" });
    sc?.focus();
  })()`);
  await sleep(60);
  const valBefore = await cdp.eval(`Number(document.getElementById("tour-scrubber")?.getAttribute("aria-valuenow") || "0")`);
  await sendKey(cdp, "ArrowRight", "ArrowRight", 39);
  const rightRes = await waitFor(
    async () =>
      await cdp.eval(`(() => {
        const sc = document.getElementById("tour-scrubber");
        const vid = document.getElementById("tour-video");
        const v = Number(sc?.getAttribute("aria-valuenow") || "0");
        return (v > ${valBefore} && vid && !vid.seeking) ? { val: v } : null;
      })()`),
    3000,
    40,
    "#tour-scrubber ArrowRight seek"
  );
  const valAfterRight = rightRes.val;
  await sendKey(cdp, "ArrowLeft", "ArrowLeft", 37);
  const leftRes = await waitFor(
    async () =>
      await cdp.eval(`(() => {
        const sc = document.getElementById("tour-scrubber");
        const v = Number(sc?.getAttribute("aria-valuenow") || "0");
        return v < ${valAfterRight} ? { val: v } : null;
      })()`),
    3000,
    40,
    "#tour-scrubber ArrowLeft seek"
  );
  const valAfterLeft = leftRes.val;
  assert(valAfterRight > valBefore && valAfterLeft < valAfterRight, "Scrubber keyboard seek failed");

  if (opts.screenshotDir) {
    await cdp.eval(`document.getElementById("showcase")?.scrollIntoView({ behavior: "instant", block: "start" })`);
    await sleep(140);
    await capturePng(cdp, path.join(opts.screenshotDir, "desktop-showcase-1440.png"));
  }

  // 5. Exercise #ui-gallery tabs & Dark/Light capture preview toggle
  const galleryViews = ["desktop-overview", "peer-inspector", "wan-drawer", "mobile-views"];
  for (const view of galleryViews) {
    const gres = await cdp.eval(`(async () => {
      const gallery = document.getElementById("ui-gallery");
      const tab = gallery?.querySelector("[role='tab'][data-gallery-view='" + ${JSON.stringify(view)} + "']");
      if (!tab) return { ok: false, reason: "missing gallery tab " + ${JSON.stringify(view)} };
      tab.click();
      await new Promise((r) => setTimeout(r, 80));
      const allTabs = [...gallery.querySelectorAll("[role='tab']")];
      const selectedOk =
        tab.getAttribute("aria-selected") === "true" &&
        allTabs.filter((t) => t !== tab).every((t) => t.getAttribute("aria-selected") === "false");
      const panelId = tab.getAttribute("aria-controls");
      const panel = panelId ? document.getElementById(panelId) : null;
      if (!panel || panel.hidden) return { ok: false, reason: "panel not visible for " + ${JSON.stringify(view)} };
      const imgs = [...panel.querySelectorAll("img")];
      if (imgs.length === 0) return { ok: false, reason: "no images in panel " + ${JSON.stringify(view)} };
      const bad = imgs.filter((i) => !i.complete || i.naturalWidth <= 0);
      return { ok: selectedOk && bad.length === 0, imgCount: imgs.length, badCount: bad.length };
    })()`);
    assert(gres.ok, `#ui-gallery view '${view}' failed: ${JSON.stringify(gres)}`);
    await checkResponsiveGeometry(cdp, `desktop-gallery-${view}`);
  }

  // Switch back to desktop-overview and exercise Dark/Light capture toggle
  await cdp.eval(`document.querySelector("[data-gallery-view='desktop-overview']")?.click()`);
  await sleep(60);
  for (const capTheme of ["light", "dark"]) {
    await cdp.eval(`document.querySelector("[data-gallery-theme='" + ${JSON.stringify(capTheme)} + "']")?.click()`);
    const loaded = await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const img = document.getElementById("gallery-overview-img");
          const btn = document.querySelector("[data-gallery-theme='" + ${JSON.stringify(capTheme)} + "']");
          if (!img || !btn) return null;
          if (btn.getAttribute("aria-pressed") !== "true") return null;
          if (!img.src.includes("-" + ${JSON.stringify(capTheme)} + "-desktop")) return null;
          if (!img.complete || img.naturalWidth <= 0) return null;
          return { src: img.getAttribute("src"), naturalWidth: img.naturalWidth };
        })()`),
      4000,
      50,
      `gallery overview ${capTheme} capture load`
    );
    assert(loaded.naturalWidth > 0, `Gallery ${capTheme} capture failed to load`);
  }

  // 6. Exercise #media-lightbox open, Tab/Shift+Tab focus trap, / & Ctrl+K suppression, Escape restore focus
  const zoomOpen = await cdp.eval(`(() => {
    const btn = document.querySelector("#panel-gallery-desktop .gallery-zoom-btn");
    const lb = document.getElementById("media-lightbox");
    const lbImg = document.getElementById("lightbox-img");
    if (!btn || !lb || !lbImg) return { ok: false, reason: "missing lightbox elements" };
    btn.focus();
    btn.click();
    return {
      ok: !lb.hidden && lbImg.complete && lbImg.naturalWidth > 0,
      inside: Boolean(lb.querySelector(".lightbox-dialog")?.contains(document.activeElement)),
      activeId: document.activeElement?.id || "",
    };
  })()`);
  assert(zoomOpen.ok && zoomOpen.inside, `#media-lightbox failed to open/focus cleanly: ${JSON.stringify(zoomOpen)}`);
  await checkResponsiveGeometry(cdp, "desktop-lightbox-open");

  try {
    await sendTabKey(cdp, false);
    const tab1 = await cdp.eval(`Boolean(document.querySelector(".lightbox-dialog")?.contains(document.activeElement))`);
    await sendTabKey(cdp, true);
    const tab2 = await cdp.eval(`Boolean(document.querySelector(".lightbox-dialog")?.contains(document.activeElement))`);
    assert(tab1 && tab2, "Tab / Shift+Tab escaped #media-lightbox focus trap");

    // Verify / and Ctrl+K do NOT open #cmd-palette-backdrop while lightbox is open
    await sendKey(cdp, "/", "Slash", 191, 0);
    await sendKey(cdp, "k", "KeyK", 75, 2);
    const paletteBlocked = await cdp.eval(`Boolean(document.getElementById("cmd-palette-backdrop")?.hidden)`);
    assert(paletteBlocked, "Command palette opened via / or Ctrl+K while #media-lightbox was open");
  } finally {
    await sendKey(cdp, "Escape", "Escape", 27, 0);
  }

  const zoomClosed = await waitFor(
    async () =>
      await cdp.eval(`(() => {
        const lb = document.getElementById("media-lightbox");
        const btn = document.querySelector("#panel-gallery-desktop .gallery-zoom-btn");
        if (!lb || !lb.hidden) return null;
        return { hidden: lb.hidden, focusRestored: document.activeElement === btn };
      })()`),
    2000,
    40,
    "#media-lightbox Escape close"
  );
  assert(zoomClosed.hidden && zoomClosed.focusRestored, `Lightbox close/focus restore failed: ${JSON.stringify(zoomClosed)}`);

  log(`#showcase verified (${vidMeta.videoWidth}x${vidMeta.videoHeight}, ${vidMeta.cueCount} WebVTT cues, controls, 4 gallery tabs, lightbox focus trap)`);
}

async function verifyBenchmarkVisualizerAndAudio(cdp, log) {
  await cdp.eval(`document.getElementById("benchmark-visualizer")?.scrollIntoView({ behavior: "instant", block: "start" })`);
  await sleep(100);

  const modes = [
    { key: "avg", expected: { e1: "37.853 Mbps", e1b: "40.526 Mbps", e3: "42.483 Mbps" } },
    { key: "peak", expected: { e1: "44.496 Mbps", e1b: "56.705 Mbps", e3: "59.436 Mbps" } },
    { key: "time", expected: { e1: "206.27s", e1b: "201.64s", e3: "183.23s" } },
  ];
  const barSnapshots = new Set();

  for (const m of modes) {
    const res = await cdp.eval(`(() => {
      const root = document.getElementById("benchmark-visualizer");
      const btn = root?.querySelector("[data-bench-metric='" + ${JSON.stringify(m.key)} + "']");
      if (!root || !btn) return { ok: false, reason: "missing benchmark visualizer mode " + ${JSON.stringify(m.key)} };
      btn.click();
      const txt = root.innerText || root.textContent || "";
      const badTokens = txt.match(/\\b(?:NaN|Infinity|undefined)\\b/gi) || [];
      const w1 = document.getElementById("bench-fill-e1")?.style.width || "";
      const w1b = document.getElementById("bench-fill-e1b")?.style.width || "";
      const w3 = document.getElementById("bench-fill-e3")?.style.width || "";
      const v1 = (document.getElementById("bench-val-e1")?.textContent || "").trim();
      const v1b = (document.getElementById("bench-val-e1b")?.textContent || "").trim();
      const v3 = (document.getElementById("bench-val-e3")?.textContent || "").trim();
      return {
        ok: true,
        pressed: btn.getAttribute("aria-pressed"),
        badTokens,
        txt,
        widths: [w1, w1b, w3],
        vals: { e1: v1, e1b: v1b, e3: v3 },
      };
    })()`);

    assert(res.ok, `Benchmark visualizer mode '${m.key}' error: ${res.reason}`);
    assert(res.pressed === "true", `Benchmark mode '${m.key}' aria-pressed not true`);
    assert(res.badTokens.length === 0, `Benchmark mode '${m.key}' invalid tokens: ${res.badTokens.join(", ")}`);
    assert(
      findStaleForbiddenMatches(res.txt).length === 0,
      `Stale metrics found in #benchmark-visualizer (${m.key})`
    );
    assert(res.vals.e1 === m.expected.e1, `Benchmark E1 '${m.key}' mismatch: ${res.vals.e1} != ${m.expected.e1}`);
    assert(res.vals.e1b === m.expected.e1b, `Benchmark E1b '${m.key}' mismatch: ${res.vals.e1b} != ${m.expected.e1b}`);
    assert(res.vals.e3.includes(m.expected.e3), `Benchmark E3 '${m.key}' mismatch: ${res.vals.e3} does not include ${m.expected.e3}`);
    for (const w of res.widths) {
      const n = Number.parseFloat(w);
      assert(Number.isFinite(n) && n > 0 && n <= 100, `Invalid benchmark bar width '${w}' in mode '${m.key}'`);
    }
    barSnapshots.add(res.widths.join("|"));
  }
  assert(barSnapshots.size === 3, `Expected proportional bar widths to change across 3 modes, got ${barSnapshots.size}`);
  await cdp.eval(`document.querySelector("[data-bench-metric='avg']")?.click()`);

  // Exercise #lab-audio-toggle on/off
  const audioCheck = await cdp.eval(`(() => {
    const btn = document.getElementById("lab-audio-toggle");
    if (!btn) return { ok: false, reason: "missing #lab-audio-toggle" };
    const before = btn.getAttribute("aria-pressed");
    btn.click();
    const onState = btn.getAttribute("aria-pressed");
    const onText = (btn.textContent || "").trim();
    document.querySelector("[data-schematic-mode='failover']")?.click();
    document.querySelector("[data-schematic-mode='direct']")?.click();
    btn.click();
    const offState = btn.getAttribute("aria-pressed");
    const offText = (btn.textContent || "").trim();
    return { ok: before === "false" && onState === "true" && offState === "false", onText, offText };
  })()`);
  assert(audioCheck.ok, `#lab-audio-toggle check failed: ${JSON.stringify(audioCheck)}`);
  log("Benchmark visualizer (E1/E1b/E3 avg/peak/time) & #lab-audio-toggle verified");
}

async function verifyReducedMotion(cdp, log) {
  await cdp.send("Emulation.setEmulatedMedia", {
    features: [{ name: "prefers-reduced-motion", value: "reduce" }],
  });
  await sleep(140);

  try {
    const res = await cdp.eval(`(() => {
      const matches = window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches;
      const heroStagger = document.querySelector(".hero-stagger");
      const flowPath = document.querySelector(".flow-path-active");
      const revealEl = document.querySelector(".reveal");
      const benchBar = document.querySelector(".bench-bar-fill");
      return {
        matches,
        heroAnim: heroStagger ? getComputedStyle(heroStagger).animationName : "none",
        flowAnim: flowPath ? getComputedStyle(flowPath).animationName : "none",
        revealTrans: revealEl ? getComputedStyle(revealEl).transitionDuration : "0s",
        benchTrans: benchBar ? getComputedStyle(benchBar).transitionDuration : "0s",
      };
    })()`);

    assert(res.matches === true, `Emulated prefers-reduced-motion: reduce did not match`);
    assert(res.heroAnim === "none", `.hero-stagger animation not suppressed under reduced motion: ${res.heroAnim}`);
    assert(res.flowAnim === "none", `SVG .flow-path-active animation not suppressed under reduced motion: ${res.flowAnim}`);
    assert(res.revealTrans === "0s", `.reveal transition not suppressed under reduced motion: ${res.revealTrans}`);
    assert(res.benchTrans === "0s", `.bench-bar-fill transition not suppressed under reduced motion: ${res.benchTrans}`);
    log("prefers-reduced-motion: reduce motion suppression verified");
  } finally {
    await cdp.send("Emulation.setEmulatedMedia", { features: [] });
    await sleep(80);
  }
}

async function verifyLowBandwidthAndFallback(cdp, log) {
  await cdp.eval(`document.getElementById("showcase")?.scrollIntoView({ behavior: "instant", block: "start" })`);
  await sleep(100);

  // 1. Toggle Low-Bandwidth Mode ON
  await cdp.eval(`document.getElementById("low-bandwidth-toggle")?.click()`);
  await sleep(100);

  const lbOn = await cdp.eval(`(() => {
    const vid = document.getElementById("tour-video");
    const fb = document.getElementById("tour-fallback-poster");
    const fbImg = fb ? fb.querySelector("img") : null;
    const status = document.getElementById("low-bandwidth-status");
    const steps = fb ? fb.querySelectorAll(".storyboard-list li").length : 0;
    return {
      datasetLb: document.documentElement.dataset.lowBandwidth,
      preload: vid ? vid.preload : "",
      vidHidden: Boolean(vid && vid.hidden),
      fbVisible: Boolean(fb && !fb.hidden && fb.getBoundingClientRect().height > 0),
      fbImgOk: Boolean(fbImg && fbImg.complete && fbImg.naturalWidth > 0),
      steps,
      statusText: (status?.textContent || "").trim(),
      overflow: document.documentElement.scrollWidth > window.innerWidth,
    };
  })()`);
  assert(
    lbOn.datasetLb === "true" &&
      lbOn.preload === "none" &&
      lbOn.vidHidden &&
      lbOn.fbVisible &&
      lbOn.fbImgOk &&
      lbOn.steps >= 4 &&
      !lbOn.overflow,
    `Low-bandwidth poster mode check failed: ${JSON.stringify(lbOn)}`
  );
  await checkResponsiveGeometry(cdp, "desktop-low-bandwidth-poster");

  // Restore full media mode
  await cdp.eval(`document.getElementById("low-bandwidth-toggle")?.click()`);
  await sleep(100);

  // 2. Simulate <video> DOM error event (no 404 network request) to verify fallback poster/storyboard
  const errFallback = await cdp.eval(`(() => {
    const vid = document.getElementById("tour-video");
    const fb = document.getElementById("tour-fallback-poster");
    const fbImg = fb ? fb.querySelector("img") : null;
    const status = document.getElementById("low-bandwidth-status");
    if (!vid || !fb) return { ok: false };
    vid.dispatchEvent(new Event("error"));
    return {
      ok: !fb.hidden && Boolean(fbImg && fbImg.complete && fbImg.naturalWidth > 0),
      vidHidden: vid.hidden,
      statusText: (status?.textContent || "").trim(),
      overflow: document.documentElement.scrollWidth > window.innerWidth,
    };
  })()`);
  assert(
    errFallback.ok && errFallback.vidHidden && errFallback.statusText === "Poster Fallback" && !errFallback.overflow,
    `<video> error fallback check failed: ${JSON.stringify(errFallback)}`
  );
  await checkResponsiveGeometry(cdp, "desktop-video-error-fallback");

  // Restore normal video mode cleanly (click Load & Play Video then pause)
  await cdp.eval(`document.getElementById("tour-fallback-load-btn")?.click()`);
  await sleep(120);
  const restored = await cdp.eval(`(() => {
    const vid = document.getElementById("tour-video");
    const fb = document.getElementById("tour-fallback-poster");
    if (vid && !vid.paused) vid.pause();
    return {
      datasetLb: document.documentElement.dataset.lowBandwidth,
      vidVisible: Boolean(vid && !vid.hidden),
      fbHidden: Boolean(fb && fb.hidden),
      preload: vid ? vid.getAttribute("preload") || vid.preload : "",
    };
  })()`);
  assert(
    restored.datasetLb === "false" && restored.vidVisible && restored.fbHidden && restored.preload === "metadata",
    `Failed to restore normal video mode after fallback check: ${JSON.stringify(restored)}`
  );

  // 3. Simulate <source:last-of-type> DOM error event (no 404 network request) to verify fallback poster/storyboard
  const srcErrFallback = await cdp.eval(`(() => {
    const vid = document.getElementById("tour-video");
    const lastSrc = document.querySelector("#tour-video source:last-of-type");
    const fb = document.getElementById("tour-fallback-poster");
    const fbImg = fb ? fb.querySelector("img") : null;
    const status = document.getElementById("low-bandwidth-status");
    if (!vid || !lastSrc || !fb) return { ok: false, reason: "missing video, source:last-of-type, or fallback" };
    lastSrc.dispatchEvent(new Event("error"));
    return {
      ok: !fb.hidden && Boolean(fbImg && fbImg.complete && fbImg.naturalWidth > 0),
      vidHidden: vid.hidden,
      statusText: (status?.textContent || "").trim(),
      overflow: document.documentElement.scrollWidth > window.innerWidth,
    };
  })()`);
  assert(
    srcErrFallback.ok &&
      srcErrFallback.vidHidden &&
      srcErrFallback.statusText === "Poster Fallback" &&
      !srcErrFallback.overflow,
    `<video> source:last-of-type error fallback check failed: ${JSON.stringify(srcErrFallback)}`
  );
  await checkResponsiveGeometry(cdp, "desktop-source-error-fallback");

  // Restore normal video mode cleanly after source error test
  await cdp.eval(`document.getElementById("tour-fallback-load-btn")?.click()`);
  await sleep(120);
  const srcRestored = await cdp.eval(`(() => {
    const vid = document.getElementById("tour-video");
    const fb = document.getElementById("tour-fallback-poster");
    if (vid && !vid.paused) vid.pause();
    return {
      datasetLb: document.documentElement.dataset.lowBandwidth,
      vidVisible: Boolean(vid && !vid.hidden),
      fbHidden: Boolean(fb && fb.hidden),
      preload: vid ? vid.getAttribute("preload") || vid.preload : "",
    };
  })()`);
  assert(
    srcRestored.datasetLb === "false" &&
      srcRestored.vidVisible &&
      srcRestored.fbHidden &&
      srcRestored.preload === "metadata",
    `Failed to restore normal video mode after source fallback check: ${JSON.stringify(srcRestored)}`
  );
  log("Low-bandwidth mode and <video>/<source> error fallback poster/storyboard verified");
}

async function verifyMobileTouchTargets(cdp, label) {
  const report = await cdp.eval(`(() => {
    const isVisible = (el) => {
      if (!el || el.closest("[hidden], [aria-hidden='true'], [inert]")) return false;
      const st = getComputedStyle(el);
      if (st.display === "none" || st.visibility === "hidden" || Number(st.opacity) === 0) return false;
      const r = el.getBoundingClientRect();
      return r.width > 0.5 && r.height > 0.5;
    };
    const selectors = [
      "header button",
      "header a.nav-cta",
      ".mobile-nav-drawer:not([hidden]) .nav-link",
      ".mobile-nav-drawer:not([hidden]) button",
      ".mobile-nav-drawer:not([hidden]) a.btn",
      ".hero-actions a",
      ".hero-actions button",
      ".btn",
      ".pill-btn",
      ".wan-pill",
      ".mode-btn",
      ".os-tab",
      ".distro-tab",
      ".gallery-tab",
      ".tour-scrubber-hitbox",
      ".footer-links a",
      ".footer-jump-btn",
    ];
    const seen = new Set();
    const violations = [];
    let checked = 0;
    for (const sel of selectors) {
      for (const el of document.querySelectorAll(sel)) {
        if (seen.has(el)) continue;
        seen.add(el);
        if (!isVisible(el)) continue;
        checked++;
        const r = el.getBoundingClientRect();
        const text = (el.textContent || "").replace(/\\s+/g, " ").trim();
        const isIconOnly = el.classList.contains("mobile-menu-toggle") || text.length === 0;
        if (r.height < 43.5 || (isIconOnly && r.width < 43.5)) {
          violations.push({
            sel,
            id: el.id || "",
            text: text.slice(0, 32) || el.getAttribute("aria-label") || sel,
            width: Number(r.width.toFixed(1)),
            height: Number(r.height.toFixed(1)),
          });
        }
      }
    }
    return { checked, violations };
  })()`);

  assert(
    report.checked >= 15,
    `[${label}] Expected >= 15 visible touch targets checked, got ${report.checked}`
  );
  assert(
    report.violations.length === 0,
    `[${label}] Touch targets smaller than 44px: ${JSON.stringify(report.violations)}`
  );
  return report.checked;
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
  checkRawWebsiteReleaseReadiness(siteDirAbs);
  log("Raw website/index.html & website/app.js zero-[Unreleased] guard passed");
  checkWebsiteFontsDirectory(siteDirAbs);
  log("website/assets/fonts/ contains only the 6 declared @font-face .woff2 files");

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

    // 1b. Verify HTTP Range support (Accept-Ranges, 206 Partial Content, 416 Range Not Satisfiable, HEAD)
    const mediaRel = "/assets/media/jumpup-tour.webm";
    const headRes = await fetch(`${baseUrl}${mediaRel}`, { method: "HEAD" });
    assert(
      headRes.status === 200 && headRes.headers.get("accept-ranges") === "bytes",
      `HEAD ${mediaRel} must return 200 with Accept-Ranges: bytes`
    );
    const fullSize = Number.parseInt(headRes.headers.get("content-length") || "0", 10);
    assert(fullSize > 1024, `Expected ${mediaRel} size > 1024, got ${fullSize}`);

    const rangeRes = await fetch(`${baseUrl}${mediaRel}`, {
      headers: { Range: "bytes=0-15" },
    });
    const rangeBuf = new Uint8Array(await rangeRes.arrayBuffer());
    assert(
      rangeRes.status === 206 &&
        rangeRes.headers.get("content-range") === `bytes 0-15/${fullSize}` &&
        rangeBuf.byteLength === 16,
      `Range 0-15 failed: status=${rangeRes.status}, content-range=${rangeRes.headers.get("content-range")}, len=${rangeBuf.byteLength}`
    );

    const oobRes = await fetch(`${baseUrl}${mediaRel}`, {
      headers: { Range: `bytes=${fullSize + 100}-${fullSize + 200}` },
    });
    assert(
      oobRes.status === 416 && oobRes.headers.get("content-range") === `bytes */${fullSize}`,
      `Out-of-bounds Range must return 416 with bytes */${fullSize}, got ${oobRes.status} (${oobRes.headers.get("content-range")})`
    );
    log("Static HTTP server, path-traversal 404 protection, and HTTP Range (200/206/416/HEAD) verified");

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
      const isExpectedMediaRangeAbort =
        params.canceled === true &&
        params.errorText === "net::ERR_ABORTED" &&
        url.startsWith(`http://127.0.0.1:${port}/assets/media/`);
      if (isExpectedMediaRangeAbort) {
        return;
      }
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

      const seenIds = new Set();
      const duplicateIds = [];
      for (const el of document.querySelectorAll("[id]")) {
        const id = el.id;
        if (!id) continue;
        if (seenIds.has(id)) {
          if (!duplicateIds.includes(id)) duplicateIds.push(id);
        } else {
          seenIds.add(id);
        }
      }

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
      const hasUnreleasedInDom = /\\[unreleased\\]/i.test(html) || /\\[unreleased\\]/i.test(bodyText);

      const dlEl = document.getElementById("download");
      const dlHeadEl = dlEl ? (dlEl.querySelector(".section-head") || dlEl) : null;
      const dlHeadText = dlHeadEl ? (dlHeadEl.innerText || dlHeadEl.textContent || "") : "";
      const dlFullText = dlEl ? (dlEl.innerText || dlEl.textContent || "") : "";
      const dlV1ReadinessOk =
        /\\bv1\\.0\\.0\\b/.test(dlHeadText) &&
        /\\bLinux\\b/i.test(dlHeadText) &&
        /\\bx86_64\\b/i.test(dlHeadText) &&
        /\\bGA\\b/i.test(dlHeadText) &&
        /\\bWindows\\b[\\s\\S]*\\btested\\b/i.test(dlHeadText) &&
        /\\bmacOS\\b[\\s\\S]*\\bBeta\\b/i.test(dlHeadText) &&
        /\\bNOT TESTED\\b/.test(dlHeadText) &&
        /\\bSHA256SUMS\\b/.test(dlHeadText) &&
        /\\bv1\\.0\\.0\\b/.test(dlFullText);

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
        duplicateIds,
        anchorCount: anchors.length,
        badAnchors,
        badResourceAttrs,
        forbiddenStrings,
        staleInDom,
        hasUnreleasedInDom,
        dlHeadText,
        dlV1ReadinessOk,
        hasDownloadSection: Boolean(dlEl),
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
      assetReport.duplicateIds.length === 0,
      `Duplicate HTML id attributes found: ${assetReport.duplicateIds.join(", ")}`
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
    assert(
      !assetReport.hasUnreleasedInDom,
      "Stale [Unreleased] occurrence found in rendered DOM"
    );
    assert(assetReport.hasDownloadSection, "Missing #download section");
    assert(
      assetReport.dlV1ReadinessOk,
      `#download must explicitly reflect live v1.0.0 Linux x86_64 GA & Windows tested status, macOS Beta / NOT TESTED disclosure, and SHA256SUMS (got: ${JSON.stringify(assetReport.dlHeadText)})`
    );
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
    log(`Desktop 1440x900 geometry ok (${desktopGeom.controlCount} controls, ${desktopGeom.mediaChecked} media checked)`);

    await checkAnchorOcclusion(cdp, ["#story", "#showcase", "#how-it-works", "#capabilities", "#download"], "desktop-1440x900");
    log("Desktop 1440x900 sticky-header anchor occlusion (#story, #showcase, #how-it-works, #capabilities, #download) verified");

    const darkContrastCounts = await checkThemeContrast(cdp, "dark");
    log(`Dark-theme WCAG AA contrast >= 4.5:1 verified (${JSON.stringify(darkContrastCounts)})`);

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
        mustContain: ["jumpup-1.0.0-1-x86_64.pkg.tar.zst"],
      },
      {
        name: "Windows",
        pattern: "^windows\\b",
        mustContain: [
          "jumpup-1.0.0-windows-AMD64.exe",
          "jumpup-1.0.0-windows-AMD64.zip",
          "7677f665a88cf31868b1a9ba7d18f86f95ef5cf9a5ad19e0c5eb7fc9bb692de6",
          "209ad8e62baba3b56e36cfc6eb2f319d7a0789efb8cc2d62b6007699d5a1e893",
        ],
        mustMatch: [/\btested\b/i],
        mustNotMatch: [/\bbeta\b/i, /\bpreview\b/i, /\bnot tested\b/i],
        tabMustMatch: [/\btested\b/i],
        tabMustNotMatch: [/\bbeta\b/i],
      },
      {
        name: "macOS",
        pattern: "^macos\\b",
        mustContain: [
          "jumpup-1.0.0-macos-arm64.dmg",
          "jumpup-1.0.0-macos-arm64.tar.gz",
          "9bc830ff9a2e238b72c17a9f4d969fca9764adcbf51ec2a18251f5b82aeefe5e",
          "02d60aff983e381006400c677a9a2682e6ba0fb046039443752b19bb3e4533ad",
        ],
        mustMatch: [/beta|preview/i, /not tested/i],
        tabMustMatch: [/\bbeta\b/i],
      },
      {
        name: "Source & Verify",
        pattern: "source",
        mustContain: ["Jumpup-1.0.0-source.tar.gz", "v1.0.0.tar.gz", "SHA256SUMS"],
      },
    ];

    const osTabButtonCheck = await cdp.eval(`(() => {
      const winBtn = document.getElementById("tab-os-windows");
      const macBtn = document.getElementById("tab-os-macos");
      return {
        winExists: Boolean(winBtn),
        winText: winBtn ? (winBtn.textContent || "").replace(/\\s+/g, " ").trim() : "",
        macExists: Boolean(macBtn),
        macText: macBtn ? (macBtn.textContent || "").replace(/\\s+/g, " ").trim() : "",
      };
    })()`);
    assert(osTabButtonCheck.winExists, "Missing #tab-os-windows tab button");
    assert(
      !/\bbeta\b/i.test(osTabButtonCheck.winText) && /\btested\b/i.test(osTabButtonCheck.winText),
      `#tab-os-windows must show Tested and must NOT contain Beta (got: ${JSON.stringify(osTabButtonCheck.winText)})`
    );
    assert(osTabButtonCheck.macExists, "Missing #tab-os-macos tab button");
    assert(
      /\bbeta\b/i.test(osTabButtonCheck.macText),
      `#tab-os-macos must contain Beta (got: ${JSON.stringify(osTabButtonCheck.macText)})`
    );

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
          tabText: (target.textContent || "").replace(/\\s+/g, " ").trim(),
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
      for (const rx of spec.mustNotMatch || []) {
        assert(!rx.test(res.panelText), `OS tab '${spec.name}' matched forbidden pattern ${rx}`);
      }
      for (const rx of spec.tabMustMatch || []) {
        assert(rx.test(res.tabText), `OS tab button '${spec.name}' missing pattern ${rx}`);
      }
      for (const rx of spec.tabMustNotMatch || []) {
        assert(!rx.test(res.tabText), `OS tab button '${spec.name}' matched forbidden pattern ${rx}`);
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
          "jumpup-1.0.0-1-x86_64.pkg.tar.zst",
          "28cc2d0dcba372cd48167b06c078f8bb77c56bab7936a1eed6e738bd5cea337f",
          "pacman",
        ],
      },
      {
        name: "Debian / Ubuntu",
        pattern: "debian|ubuntu",
        mustContain: [
          "jumpup_1.0.0.ubuntu24.04-1_amd64.deb",
          "5b6b09c4c2a1999b80a88a8afc776a671cef1f3132172d0652327c29746c1252",
          "apt",
        ],
        mustMatch: [/ubuntu:24\.04/i],
      },
      {
        name: "Fedora",
        pattern: "fedora",
        mustContain: [
          "jumpup-1.0.0-1.fc45.x86_64.rpm",
          "fa07d3944e5ccb67a57c4c39a78f5b8c456ccb62e177ac185034e22afc6d5ddb",
          "dnf",
        ],
      },
      {
        name: "AppImage",
        pattern: "appimage",
        mustContain: [
          "JumpUp-1.0.0-x86_64.AppImage",
          "ab66d6be4e6304f04ca7d4c26fe24b3b2f854891c959e73bc354b241ede007d5",
          "install-helper.sh",
        ],
        mustMatch: [
          /debian:bookworm/i,
          /glibc\s*2\.36\+/i,
        ],
        mustNotMatch: [
          /ubuntu:24\.04/i,
          /glibc\s*2\.39\+/i,
        ],
      },
      {
        name: "Portable",
        pattern: "portable",
        mustContain: [
          "jumpup-1.0.0-linux-x86_64.tar.xz",
          "e9bcfa846f7df0c8aa7743659e3c676563268a4218ad76aaeb166b5b2cf88735",
          "install-helper.sh",
        ],
        mustMatch: [
          /debian:bookworm/i,
          /glibc\s*2\.36\+/i,
        ],
        mustNotMatch: [
          /ubuntu:24\.04/i,
          /glibc\s*2\.39\+/i,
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
      for (const rx of d.mustMatch || []) {
        assert(rx.test(dres.txt), `Linux sub-tab '${d.name}' missing expected pattern ${rx}`);
      }
      for (const rx of d.mustNotMatch || []) {
        assert(!rx.test(dres.txt), `Linux sub-tab '${d.name}' matched forbidden pattern ${rx}`);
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
    log("All 9 v1.0.0 SHA-256 digests verified");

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

    // 6e-2. Verify #verification metrics & NOT TESTED register, Setup Customizer, and interactive modules
    await verifyVerificationSection(cdp, log);
    await verifySetupCustomizer(cdp, log);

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

      // 2) Browser SHA-256 hex verifier (match + mismatch + clear)
      const hexInput = document.getElementById("sha-hex-input");
      const hexRes = document.getElementById("sha-verify-result");
      if (!hexInput || !hexRes) return { ok: false, reason: "missing SHA verifier elements" };
      hexInput.value = "28cc2d0dcba372cd48167b06c078f8bb77c56bab7936a1eed6e738bd5cea337f";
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

      return { ok: true };
    })()`);
    assert(fullInteractive.ok, `Full interactive verification failed: ${fullInteractive.reason}`);
    await verifyShaFileNameXss(cdp, log);
    await verifyCommandPaletteFocusTrap(cdp, log);
    log("All interactive modules (WAN toggles, setup customizer, SHA verifier, drawers, evidence, wizard, docs, palette) verified");

    // 6f. Multimedia Showcase, Benchmark Visualizer, Audio Cue Toggle, Reduced Motion & Low-Bandwidth Fallbacks
    await verifyShowcase(cdp, opts, log);
    await verifyBenchmarkVisualizerAndAudio(cdp, log);
    await verifyReducedMotion(cdp, log);
    await verifyLowBandwidthAndFallback(cdp, log);

    // 6g. Light/Dark Theme Toggle & meta[name="theme-color"] sync check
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
      const metaEl = document.querySelector('meta[name="theme-color"]');
      const beforeMeta = metaEl ? (metaEl.getAttribute("content") || "") : "";
      if (!btn) return { exists: false, beforeMeta };
      const before = document.documentElement.getAttribute("data-theme") || document.body.getAttribute("data-theme") || "";
      btn.click();
      const after = document.documentElement.getAttribute("data-theme") || document.body.getAttribute("data-theme") || "";
      const afterMeta = metaEl ? (metaEl.getAttribute("content") || "") : "";
      return { exists: true, before, after, beforeMeta, afterMeta };
    })()`);

    assert(themeToggle.exists, "Theme toggle button must exist");
    assert(
      themeToggle.after !== "" && themeToggle.after !== themeToggle.before,
      `Theme toggle did not update data-theme: ${JSON.stringify(themeToggle)}`
    );
    assert(
      themeToggle.beforeMeta !== "" && themeToggle.afterMeta !== "" && themeToggle.afterMeta !== themeToggle.beforeMeta,
      `meta[name="theme-color"] did not sync on theme toggle: ${JSON.stringify(themeToggle)}`
    );
    await checkResponsiveGeometry(cdp, `desktop-1440x900-${themeToggle.after}`);
    if (themeToggle.after === "light") {
      const contrastCounts = await checkThemeContrast(cdp, "light");
      log(`Light-theme WCAG AA contrast >= 4.5:1 verified (${JSON.stringify(contrastCounts)})`);
    }
    if (opts.screenshotDir && themeToggle.after === "light") {
      await cdp.eval(`window.scrollTo({ top: 0, behavior: "instant" })`);
      await capturePng(cdp, path.join(opts.screenshotDir, "desktop-light-1440.png"));
    }
    // Restore initial theme and verify meta[name="theme-color"] reverts
    const restoredTheme = await cdp.eval(`(() => {
      const btn = [...document.querySelectorAll("button")].find(b => {
        const sig = (b.id + " " + b.className + " " + (b.getAttribute("aria-label") || "") + " " + b.textContent).toLowerCase();
        return sig.includes("theme") || sig.includes("light mode") || sig.includes("dark mode");
      });
      if (btn) btn.click();
      return {
        theme: document.documentElement.getAttribute("data-theme") || document.body.getAttribute("data-theme") || "",
        meta: document.querySelector('meta[name="theme-color"]')?.getAttribute("content") || "",
      };
    })()`);
    assert(
      restoredTheme.theme === themeToggle.before && restoredTheme.meta === themeToggle.beforeMeta,
      `Restoring theme did not restore data-theme / meta[name="theme-color"]: ${JSON.stringify(restoredTheme)}`
    );
    await sleep(80);
    log(`Theme toggle & meta[name="theme-color"] sync verified (${themeToggle.before}:${themeToggle.beforeMeta} -> ${themeToggle.after}:${themeToggle.afterMeta})`);

    // 7. Multi-Viewport Coverage: Laptop (1280x800), Large/4K/TV (2560x1440, 3840x2160), Tablet (768x1024), Mobile (390x844, 375x812)
    await setViewport(cdp, 1280, 800);
    await cdp.eval(`window.scrollTo({ top: 0, behavior: "instant" })`);
    const laptopGeom = await checkResponsiveGeometry(cdp, "laptop-1280x800");
    log(`Laptop 1280x800 geometry ok (${laptopGeom.controlCount} controls, ${laptopGeom.mediaChecked} media checked)`);

    await setViewport(cdp, 2560, 1440);
    await cdp.eval(`document.getElementById("showcase")?.scrollIntoView({ behavior: "instant", block: "start" })`);
    const qhdGeom = await checkResponsiveGeometry(cdp, "qhd-2560x1440");
    log(`QHD 2560x1440 geometry ok (${qhdGeom.controlCount} controls, ${qhdGeom.mediaChecked} media checked)`);

    await setViewport(cdp, 3840, 2160);
    await cdp.eval(`document.getElementById("showcase")?.scrollIntoView({ behavior: "instant", block: "start" })`);
    const uhdGeom = await checkResponsiveGeometry(cdp, "uhd-3840x2160");
    log(`4K/UHD 3840x2160 geometry ok (${uhdGeom.controlCount} controls, ${uhdGeom.mediaChecked} media checked)`);
    if (opts.screenshotDir) {
      await capturePng(cdp, path.join(opts.screenshotDir, "uhd-3840-showcase.png"));
    }

    await setViewport(cdp, 768, 1024);
    await cdp.eval(`window.scrollTo({ top: 0, behavior: "instant" })`);
    const tabletGeom = await checkResponsiveGeometry(cdp, "tablet-768x1024");
    log(`Tablet 768x1024 geometry ok (${tabletGeom.controlCount} controls, ${tabletGeom.mediaChecked} media checked)`);
    if (opts.screenshotDir) {
      await capturePng(cdp, path.join(opts.screenshotDir, "tablet-768.png"));
    }

    // 7b. Mobile 390x844 Geometry, Anchor Occlusion, Mobile Menu Toggle & Screenshot
    await setViewport(cdp, 390, 844);
    await cdp.eval(`window.scrollTo({ top: 0, behavior: "instant" })`);
    await sleep(160);
    const mobileGeom = await checkResponsiveGeometry(cdp, "mobile-390x844");
    log(`Mobile 390x844 geometry ok (${mobileGeom.controlCount} controls, ${mobileGeom.mediaChecked} media checked)`);

    await checkAnchorOcclusion(cdp, ["#story", "#showcase", "#download", "#how-it-works"], "mobile-390x844");
    log("Mobile 390x844 sticky-header anchor occlusion (#story, #showcase, #download, #how-it-works) verified");
    await cdp.eval(`history.replaceState(null, "", window.location.pathname); window.scrollTo({ top: 0, behavior: "instant" });`);
    await sleep(80);

    const runMobileMenuToggleCheck = async (vpLabel) => {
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
        await checkResponsiveGeometry(cdp, `${vpLabel}-menu-open`);
        if (vpLabel === "mobile-375x812") {
          const openTouchCount = await verifyMobileTouchTargets(cdp, `${vpLabel}-menu-open`);
          log(`Mobile ${vpLabel} touch targets verified with drawer open (${openTouchCount} controls >= 44px)`);
        }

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
        await checkResponsiveGeometry(cdp, `${vpLabel}-menu-closed`);
      }
    };

    await runMobileMenuToggleCheck("mobile-390x844");
    log("Mobile 390x844 menu toggle open/close verified");

    if (opts.screenshotDir) {
      await cdp.eval(`window.scrollTo(0, 0)`);
      await capturePng(cdp, path.join(opts.screenshotDir, "mobile-390.png"));
    }

    // 7c. Mobile 375x812 Geometry, Menu Toggle, Touch Targets (>= 44px) & Screenshot
    await setViewport(cdp, 375, 812);
    await cdp.eval(`window.scrollTo({ top: 0, behavior: "instant" })`);
    await sleep(140);
    const mobile375Geom = await checkResponsiveGeometry(cdp, "mobile-375x812");
    await runMobileMenuToggleCheck("mobile-375x812");
    const touchCount = await verifyMobileTouchTargets(cdp, "mobile-375x812");
    log(`Mobile 375x812 geometry & touch targets ok (${mobile375Geom.controlCount} controls, ${touchCount} touch targets >= 44px)`);

    if (opts.screenshotDir) {
      await cdp.eval(`window.scrollTo(0, 0)`);
      await capturePng(cdp, path.join(opts.screenshotDir, "mobile-375.png"));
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
      await cdp.send("Browser.close").catch(() => {});
      await cdp.close();
    }
    await stopChild(braveProc);
    if (serverObj && serverObj.server) {
      await new Promise((resolve) => serverObj.server.close(resolve));
    }
    try {
      fs.rmSync(braveProfileDir, {
        recursive: true,
        force: true,
        maxRetries: 10,
        retryDelay: 100,
      });
    } catch (cleanupErr) {
      await sleep(150);
      try {
        fs.rmSync(braveProfileDir, {
          recursive: true,
          force: true,
          maxRetries: 5,
          retryDelay: 100,
        });
      } catch (retryErr) {
        process.stderr.write(
          `[verify_website:warn] Best-effort cleanup of ${braveProfileDir} incomplete: ${retryErr && retryErr.message ? retryErr.message : String(retryErr)}\n`
        );
      }
    }
  }
}

main().catch((err) => {
  process.stderr.write(`[verify_website:error] ${err && err.stack ? err.stack : String(err)}\n`);
  process.exit(1);
});
