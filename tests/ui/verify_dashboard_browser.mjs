#!/usr/bin/env node
/**
 * Automated Headless Brave (CDP) + Live UiServer Browser Verification for JumpUp.
 * Uses ONLY Node.js v26+ stdlib (fetch, WebSocket, node:child_process, node:fs, etc.).
 *
 * Usage:
 *   node tests/ui/verify_dashboard_browser.mjs [options]
 *
 * Options:
 *   --screenshot-dir <dir>   Directory to write Light/Dark PNG screenshots (1440x900, 960x720, 390x844)
 *   --harness <path>         Path to jumpup_ui_browser_harness executable
 *   --brave <path>           Path to Brave browser executable (default: /opt/brave-bin/brave)
 *   --url <http://host:port> Use an already-running UiServer URL instead of spawning harness
 *   --run-spa-check          Also run tests/e2e_full/lib/spa_e2e_check.mjs against harness
 *   --verbose                Print detailed step logs
 *   -h, --help               Show usage
 */

import { spawn } from "node:child_process";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import process from "node:process";

function usage() {
  process.stdout.write(
    [
      "Usage: node tests/ui/verify_dashboard_browser.mjs [options]",
      "",
      "Options:",
      "  --screenshot-dir <dir>   Output directory for Light/Dark PNG screenshots",
      "  --harness <path>         Path to jumpup_ui_browser_harness binary",
      "  --brave <path>           Path to Brave binary (default: /opt/brave-bin/brave)",
      "  --url <http://host:port> Existing UiServer URL (skips spawning harness)",
      "  --run-spa-check          Also execute tests/e2e_full/lib/spa_e2e_check.mjs",
      "  --verbose                Enable verbose step logging",
      "  -h, --help               Show usage",
      "",
    ].join("\n")
  );
}

function parseArgs(argv) {
  const opts = {
    screenshotDir: "",
    harness: "",
    brave: "/opt/brave-bin/brave",
    url: "",
    runSpaCheck: false,
    verbose: false,
  };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === "--screenshot-dir" && i + 1 < argv.length) {
      opts.screenshotDir = argv[++i];
    } else if (a === "--harness" && i + 1 < argv.length) {
      opts.harness = argv[++i];
    } else if (a === "--brave" && i + 1 < argv.length) {
      opts.brave = argv[++i];
    } else if (a === "--url" && i + 1 < argv.length) {
      opts.url = argv[++i].replace(/\/+$/, "");
    } else if (a === "--run-spa-check") {
      opts.runSpaCheck = true;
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

function resolveHarnessPath(explicit) {
  if (explicit) {
    if (!fs.existsSync(explicit)) {
      throw new Error(`Harness binary not found at ${explicit}`);
    }
    return explicit;
  }
  const candidates = [
    path.resolve("build/tests/unit/jumpup_ui_browser_harness"),
    path.resolve("build/jumpup_ui_browser_harness"),
  ];
  for (const c of candidates) {
    if (fs.existsSync(c)) return c;
  }
  throw new Error(
    `Could not locate jumpup_ui_browser_harness (tried: ${candidates.join(", ")}). Build with: cmake --build build --target jumpup_ui_browser_harness`
  );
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

async function startHarness(harnessPath, log, extraArgs = []) {
  const child = spawn(harnessPath, extraArgs, {
    stdio: ["pipe", "pipe", "pipe"],
  });
  let stdoutBuf = "";
  let stderrBuf = "";
  let url = "";

  child.stderr.on("data", (d) => {
    stderrBuf += d.toString();
  });

  const ready = new Promise((resolve, reject) => {
    const timer = setTimeout(() => {
      reject(new Error(`Harness did not print URL within 8s. stderr: ${stderrBuf}`));
    }, 8000);
    child.on("exit", (code) => {
      if (!url) {
        clearTimeout(timer);
        reject(new Error(`Harness exited early (${code}). stderr: ${stderrBuf}`));
      }
    });
    child.stdout.on("data", (d) => {
      stdoutBuf += d.toString();
      const m = stdoutBuf.match(/URL=(http:\/\/[^\s]+)/);
      if (m && !url) {
        url = m[1];
        clearTimeout(timer);
        resolve(url);
      }
    });
  });

  const resolvedUrl = await ready;
  log(`Harness started at ${resolvedUrl}`);
  return { child, url: resolvedUrl };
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

async function stopChild(child, closeStdin = false) {
  if (!child || child.exitCode !== null) return;
  if (closeStdin && child.stdin && !child.stdin.destroyed) {
    try {
      child.stdin.end();
    } catch {
      // ignore
    }
  } else {
    try {
      child.kill("SIGTERM");
    } catch {
      // ignore
    }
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
  await sleep(160);
}

async function capturePng(cdp, outPath) {
  await cdp.eval(`(() => {
    for (const el of document.querySelectorAll(".toast-stack, .toast-box, #toast-box")) {
      el.innerHTML = "";
    }
  })()`);
  await sleep(60);
  const { data } = await cdp.send("Page.captureScreenshot", {
    format: "png",
    fromSurface: true,
  });
  fs.writeFileSync(outPath, Buffer.from(data, "base64"));
}

async function clickBySelector(cdp, selector) {
  const ok = await cdp.eval(`(() => {
    const el = document.querySelector(${JSON.stringify(selector)});
    if (!el) return false;
    el.click();
    return true;
  })()`);
  assert(ok, `Element not found to click: ${selector}`);
}

async function setTheme(cdp, theme) {
  const current = await cdp.eval(
    `document.documentElement.getAttribute("data-theme") || ""`
  );
  if (current === theme) return;
  const toggled = await cdp.eval(`(() => {
    const btns = [...document.querySelectorAll("button, [role='button']")];
    const btn = btns.find(b => {
      const sig = (b.id + " " + (b.getAttribute("aria-label") || "") + " " + b.textContent).toLowerCase();
      return sig.includes("theme") || sig.includes("dark") || sig.includes("light");
    });
    if (!btn) return false;
    btn.click();
    return true;
  })()`);
  assert(toggled, "Could not locate theme toggle button");
  await waitFor(
    async () =>
      (await cdp.eval(`document.documentElement.getAttribute("data-theme")`)) === theme,
    3000,
    50,
    `data-theme=${theme}`
  );
  const stored = await cdp.eval(`localStorage.getItem("jumpup_theme")`);
  assert(stored === theme, `localStorage jumpup_theme expected '${theme}', got '${stored}'`);
}

async function selectNavTab(cdp, labelPattern) {
  const clicked = await cdp.eval(`(() => {
    const re = new RegExp(${JSON.stringify(labelPattern)}, "i");
    const btns = [...document.querySelectorAll("header button, nav button, [role='tab'], .nav-btn, .tab-btn")];
    const target = btns.find(b => re.test((b.textContent || "") + " " + (b.getAttribute("aria-label") || "") + " " + (b.dataset.tab || "") + " " + (b.dataset.panel || "")));
    if (!target) return false;
    target.click();
    return true;
  })()`);
  assert(clicked, `Could not find nav tab matching /${labelPattern}/i`);
  await sleep(120);
}

async function checkLayoutGeometry(cdp, width, height, themeName, screenshotDir = "") {
  await setViewport(cdp, width, height);
  await setTheme(cdp, themeName);
  await selectNavTab(cdp, "downloads|torrents");
  await cdp.eval(`window.scrollTo(0, 0)`);
  await sleep(120);

  const report = await cdp.eval(`(() => {
    const isVisible = (el) => {
      if (!el) return false;
      const st = getComputedStyle(el);
      if (st.display === "none" || st.visibility === "hidden" || Number(st.opacity) === 0) return false;
      const r = el.getBoundingClientRect();
      return r.width > 0 && r.height > 0;
    };
    const rectsOverlap = (a, b) => {
      const x = Math.min(a.right, b.right) - Math.max(a.left, b.left);
      const y = Math.min(a.bottom, b.bottom) - Math.max(a.top, b.top);
      return x > 2 && y > 2;
    };

    const docOverflow = document.documentElement.scrollWidth > window.innerWidth;
    const header = document.querySelector("header");
    const headerRect = header ? header.getBoundingClientRect() : null;
    const headerMain = document.querySelector(".cmd-bar-main");
    const headerMainRect = headerMain ? headerMain.getBoundingClientRect() : null;
    const cmdNavBtns = [...document.querySelectorAll(".cmd-nav .tab-btn")].filter(isVisible);
    const cmdNavTops = cmdNavBtns.map(b => b.getBoundingClientRect().top);
    const cmdNavRowSpread = cmdNavTops.length ? (Math.max(...cmdNavTops) - Math.min(...cmdNavTops)) : 0;
    const ctaBtn = document.getElementById("btn-open-new-modal");
    const ctaRect = isVisible(ctaBtn) ? ctaBtn.getBoundingClientRect() : null;

    const navBtns = [...document.querySelectorAll("header button, nav button, [role='tab']")]
      .filter(isVisible)
      .map(el => ({ text: el.textContent.trim().slice(0, 30), rect: el.getBoundingClientRect().toJSON() }));

    const overlaps = [];
    for (let i = 0; i < navBtns.length; i++) {
      for (let j = i + 1; j < navBtns.length; j++) {
        if (rectsOverlap(navBtns[i].rect, navBtns[j].rect)) {
          overlaps.push(navBtns[i].text + " <-> " + navBtns[j].text);
        }
      }
      if (navBtns[i].rect.right > window.innerWidth + 1) {
        overlaps.push("clipped-right:" + navBtns[i].text);
      }
    }

    const panel = document.getElementById("panel-torrents");
    const svgs = panel ? [...panel.querySelectorAll("svg")].filter(isVisible) : [];
    const largeSvgs = svgs.filter(s => {
      const r = s.getBoundingClientRect();
      return r.width >= 180 && r.height >= 90;
    }).map(s => s.getBoundingClientRect().toJSON());

    const wanControls = [...document.querySelectorAll("[data-iface][data-action]")]
      .filter(isVisible)
      .map(el => ({
        iface: el.getAttribute("data-iface"),
        action: el.getAttribute("data-action"),
        rect: el.getBoundingClientRect().toJSON(),
      }));

    for (let i = 0; i < wanControls.length; i++) {
      if (wanControls[i].rect.right > window.innerWidth + 1) {
        overlaps.push("wan-clipped-right:" + wanControls[i].iface);
      }
      for (let j = i + 1; j < wanControls.length; j++) {
        if (rectsOverlap(wanControls[i].rect, wanControls[j].rect)) {
          overlaps.push("wan-overlap:" + wanControls[i].iface + "<->" + wanControls[j].iface);
        }
      }
    }

    // Torrents table / card containment and row action button visibility
    const tableWrap = document.querySelector("#panel-torrents .torrents-table-wrap, #panel-torrents .table-wrap");
    const tableEl = tableWrap ? tableWrap.querySelector("table") : null;
    const tableWrapRect = tableWrap ? tableWrap.getBoundingClientRect() : null;
    const tableHorizontalClip = Boolean(
      tableWrap && tableEl && (
        tableEl.scrollWidth > tableWrap.clientWidth + 1 ||
        tableWrap.scrollWidth > tableWrap.clientWidth + 1
      )
    );
    const rowActionIssues = [];
    const cardIssues = [];
    const torrentRows = [...document.querySelectorAll("#torrents-tbody tr.torrent-row")].filter(isVisible);
    for (let rIdx = 0; rIdx < torrentRows.length; rIdx++) {
      const tr = torrentRows[rIdx];
      const trRect = tr.getBoundingClientRect();
      if (trRect.right > window.innerWidth + 1 || trRect.left < -1) {
        cardIssues.push("torrent-row" + rIdx + ":viewport-overflow");
      }
      const actionBtns = [...tr.querySelectorAll(".row-actions button")].filter(isVisible);
      const toggleBtn = actionBtns.find(b => /^(pause|resume)$/i.test((b.textContent || "").trim()));
      const removeBtn = actionBtns.find(b => /^remove$/i.test((b.textContent || "").trim()));
      if (!toggleBtn || !removeBtn) {
        rowActionIssues.push("row" + rIdx + ":missing-toggle-or-remove");
      }
      for (const b of actionBtns) {
        const br = b.getBoundingClientRect();
        if (br.width <= 0 || br.height <= 0 || br.right > window.innerWidth + 1 || b.scrollWidth > b.clientWidth + 1) {
          rowActionIssues.push("row" + rIdx + ":clipped:" + (b.textContent || "").trim());
        }
        if (tableWrapRect && window.innerWidth > 900 && br.right > tableWrapRect.right + 1) {
          rowActionIssues.push("row" + rIdx + ":wrap-clipped:" + (b.textContent || "").trim());
        }
      }
      for (let a = 0; a < actionBtns.length; a++) {
        for (let b = a + 1; b < actionBtns.length; b++) {
          if (rectsOverlap(actionBtns[a].getBoundingClientRect(), actionBtns[b].getBoundingClientRect())) {
            rowActionIssues.push("row" + rIdx + ":btn-overlap");
          }
        }
      }
      if (window.innerWidth <= 900) {
        const tds = [...tr.children].filter(isVisible);
        for (let c1 = 0; c1 < tds.length; c1++) {
          const r1 = tds[c1].getBoundingClientRect();
          if (r1.right > window.innerWidth + 1 || r1.right > trRect.right + 1.5) {
            cardIssues.push("torrent-row" + rIdx + ":td" + c1 + "-overflow");
          }
          for (let c2 = c1 + 1; c2 < tds.length; c2++) {
            const r2 = tds[c2].getBoundingClientRect();
            if (rectsOverlap(r1, r2)) {
              cardIssues.push("torrent-row" + rIdx + ":td" + c1 + "<->td" + c2 + "-overlap");
            }
          }
        }
      }
    }

    const kpiIds = ["kpi-dl-rate", "kpi-ul-rate", "kpi-torrents", "kpi-peers", "kpi-verified", "kpi-disk-free"];
    const missingKpis = kpiIds.filter(id => !isVisible(document.getElementById(id)));
    const hasHudMptcp = Boolean(document.querySelector(".hud-strip #kpi-mptcp"));
    const hasFlowInTorrents = Boolean(document.querySelector("#panel-torrents #flow-svg"));
    const truncatedKpis = ["kpi-dl-rate", "kpi-ul-rate"].filter(id => {
      const el = document.getElementById(id);
      return el && el.scrollWidth > el.clientWidth + 1;
    });

    return {
      innerWidth: window.innerWidth,
      scrollWidth: document.documentElement.scrollWidth,
      docOverflow,
      headerVisible: isVisible(header),
      headerHeight: headerRect ? headerRect.height : 0,
      headerMainHeight: headerMainRect ? headerMainRect.height : 0,
      cmdNavRowSpread,
      ctaVisible: Boolean(ctaRect),
      ctaTopDelta: (ctaRect && cmdNavTops.length) ? Math.abs(ctaRect.top - cmdNavTops[0]) : 0,
      tableHorizontalClip,
      torrentRowCount: torrentRows.length,
      rowActionIssues,
      cardIssues,
      largeSvgCount: largeSvgs.length,
      wanControlCount: wanControls.length,
      missingKpis,
      hasHudMptcp,
      hasFlowInTorrents,
      truncatedKpis,
      overlaps,
      bodyBg: getComputedStyle(document.body).backgroundColor,
    };
  })()`);

  assert(
    !report.docOverflow,
    `[${width}x${height} ${themeName}] Horizontal overflow detected: scrollWidth=${report.scrollWidth} > innerWidth=${report.innerWidth}`
  );
  assert(report.headerVisible, `[${width}x${height} ${themeName}] Command header not visible`);
  if (width >= 1280) {
    assert(
      report.headerMainHeight > 0 && report.headerMainHeight <= 64 && report.cmdNavRowSpread <= 4 && report.ctaVisible,
      `[${width}x${height} ${themeName}] Single-row header check failed: headerMainHeight=${report.headerMainHeight}, cmdNavRowSpread=${report.cmdNavRowSpread}, ctaVisible=${report.ctaVisible}`
    );
    assert(
      !report.tableHorizontalClip,
      `[${width}x${height} ${themeName}] .torrents-table horizontal clipping detected`
    );
  }
  assert(
    report.torrentRowCount >= 6 && report.rowActionIssues.length === 0,
    `[${width}x${height} ${themeName}] Torrent row action visibility/clipping check failed: ${JSON.stringify(report.rowActionIssues)}`
  );
  assert(
    report.cardIssues.length === 0,
    `[${width}x${height} ${themeName}] Stacked torrent card containment/non-overlap failure: ${JSON.stringify(report.cardIssues)}`
  );
  assert(
    !report.hasHudMptcp,
    `[${width}x${height} ${themeName}] #kpi-mptcp must not remain in .hud-strip`
  );
  assert(
    !report.hasFlowInTorrents,
    `[${width}x${height} ${themeName}] #flow-svg must be moved out of #panel-torrents`
  );
  assert(
    report.truncatedKpis.length === 0,
    `[${width}x${height} ${themeName}] Truncated KPI readouts (scrollWidth > clientWidth + 1): ${report.truncatedKpis.join(", ")}`
  );
  assert(
    report.largeSvgCount >= 1,
    `[${width}x${height} ${themeName}] Expected >= 1 large telemetry SVG (throughput chart), found ${report.largeSvgCount}`
  );
  assert(
    report.wanControlCount >= 3,
    `[${width}x${height} ${themeName}] Expected >= 3 visible active WAN rail controls, found ${report.wanControlCount}`
  );
  assert(
    report.missingKpis.length === 0,
    `[${width}x${height} ${themeName}] Missing/invisible HUD KPIs: ${report.missingKpis.join(", ")}`
  );
  assert(
    report.overlaps.length === 0,
    `[${width}x${height} ${themeName}] Control overlaps/clipping: ${report.overlaps.join("; ")}`
  );

  if (screenshotDir && themeName === "dark" && (width === 960 || width === 390)) {
    await cdp.eval(`window.scrollTo(0, 0)`);
    await sleep(160);
    await capturePng(cdp, path.join(screenshotDir, `downloads-${width}-dark.png`));
  }

  // Verify modals fit cleanly at 1024x768 as well
  if (width === 1024) {
    await clickBySelector(cdp, "#btn-open-new-modal");
    await sleep(100);
    const modalFit = await cdp.eval(`(() => {
      const m = document.getElementById("add-torrent-modal");
      if (!m) return { ok: false, reason: "missing" };
      const box = m.querySelector(".modal-card, .modal, .modal-dialog, form") || m;
      const r = box.getBoundingClientRect();
      return {
        ok: r.width > 0 && r.height > 0 && r.right <= window.innerWidth + 1 && r.bottom <= window.innerHeight + 1,
        rect: r.toJSON(),
        vw: window.innerWidth,
        vh: window.innerHeight,
      };
    })()`);
    assert(
      modalFit.ok,
      `[${width}x${height} ${themeName}] #add-torrent-modal clipped or invisible: ${JSON.stringify(modalFit)}`
    );
    await cdp.eval(`document.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true }))`);
    await sleep(80);
  }

  // Verify #panel-wans .wan-matrix-row column/card non-overlap and badge containment
  await selectNavTab(cdp, "connections|wans");
  await cdp.eval(`window.scrollTo(0, 0)`);
  await sleep(140);
  const wanReport = await cdp.eval(`(() => {
    const isVisible = (el) => {
      if (!el) return false;
      const st = getComputedStyle(el);
      if (st.display === "none" || st.visibility === "hidden" || Number(st.opacity) === 0) return false;
      const r = el.getBoundingClientRect();
      return r.width > 0 && r.height > 0;
    };
    const rectsOverlap = (a, b) => {
      const x = Math.min(a.right, b.right) - Math.max(a.left, b.left);
      const y = Math.min(a.bottom, b.bottom) - Math.max(a.top, b.top);
      return x > 2 && y > 2;
    };
    const panel = document.getElementById("panel-wans");
    if (!isVisible(panel)) return { ok: false, reason: "panel-wans not visible", issues: ["panel-wans hidden"] };
    const docOverflow = document.documentElement.scrollWidth > window.innerWidth;
    const rows = [...panel.querySelectorAll(".wan-matrix-row")].filter(isVisible);
    const stacked = window.innerWidth <= 900;
    const issues = [];
    for (let rIdx = 0; rIdx < rows.length; rIdx++) {
      const rowRect = rows[rIdx].getBoundingClientRect();
      if (rowRect.right > window.innerWidth + 1 || rowRect.left < -1) {
        issues.push("row" + rIdx + ":viewport-overflow (" + rowRect.right.toFixed(1) + ">" + window.innerWidth + ")");
      }
      const cells = [...rows[rIdx].children].filter(isVisible);
      for (let cIdx = 0; cIdx < cells.length; cIdx++) {
        const c1 = cells[cIdx].getBoundingClientRect();
        if (stacked) {
          if (c1.right > window.innerWidth + 1 || c1.right > rowRect.right + 1.5) {
            issues.push("row" + rIdx + ":cell" + cIdx + " card overflow (" + c1.right.toFixed(1) + ">" + Math.min(window.innerWidth, rowRect.right).toFixed(1) + ")");
          }
          for (let c2Idx = cIdx + 1; c2Idx < cells.length; c2Idx++) {
            const c2 = cells[c2Idx].getBoundingClientRect();
            if (rectsOverlap(c1, c2)) {
              issues.push("row" + rIdx + ":cell" + cIdx + "<->cell" + c2Idx + " stacked overlap");
            }
          }
        } else if (cIdx + 1 < cells.length) {
          const c2 = cells[cIdx + 1].getBoundingClientRect();
          if (c1.right > c2.left + 1) {
            issues.push("row" + rIdx + ":col" + cIdx + "->" + (cIdx + 1) + " overlap (" + c1.right.toFixed(1) + ">" + c2.left.toFixed(1) + ")");
          }
        }
        const badges = [...cells[cIdx].querySelectorAll(".badge, .pill")].filter(isVisible);
        for (const b of badges) {
          const br = b.getBoundingClientRect();
          if (br.right > c1.right + 1 || br.right > window.innerWidth + 1) {
            issues.push("row" + rIdx + ":col" + cIdx + " badge overflow (" + br.right.toFixed(1) + ">" + c1.right.toFixed(1) + ")");
          }
        }
      }
    }
    const flowSvg = panel.querySelector("#flow-svg");
    const flowRect = flowSvg ? flowSvg.getBoundingClientRect() : null;
    return {
      ok: !docOverflow && rows.length >= 2 && issues.length === 0,
      docOverflow,
      rowCount: rows.length,
      hasFlowSvg: Boolean(flowSvg && flowRect && flowRect.width >= 180 && flowRect.height >= 90),
      issues,
    };
  })()`);
  assert(
    !wanReport.docOverflow,
    `[${width}x${height} ${themeName}] #panel-wans horizontal overflow`
  );
  assert(
    wanReport.ok && wanReport.hasFlowSvg,
    `[${width}x${height} ${themeName}] #panel-wans geometry/flow failure: ${JSON.stringify(wanReport)}`
  );

  if (screenshotDir && themeName === "dark" && (width === 960 || width === 390)) {
    await cdp.eval(`window.scrollTo(0, 0)`);
    await sleep(160);
    await capturePng(cdp, path.join(screenshotDir, `connections-${width}-dark.png`));
  }

  await selectNavTab(cdp, "downloads|torrents");

  return report;
}

async function runSpaE2eScript(baseUrl, log) {
  const scriptPath = path.resolve("tests/e2e_full/lib/spa_e2e_check.mjs");
  const args = [
    scriptPath,
    "--url",
    baseUrl,
    "--check-ws",
    "--test-controls",
    "--iface",
    "enp3s0",
    "--torrent-magnet",
    "magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567&dn=spa-check.iso",
  ];
  log(`Running: node ${args.join(" ")}`);
  await new Promise((resolve, reject) => {
    const child = spawn(process.execPath, args, { stdio: ["ignore", "pipe", "pipe"] });
    let out = "";
    let err = "";
    child.stdout.on("data", (d) => (out += d.toString()));
    child.stderr.on("data", (d) => (err += d.toString()));
    child.on("exit", (code) => {
      if (code === 0) {
        log(`spa_e2e_check passed: ${out.trim()}`);
        resolve();
      } else {
        reject(new Error(`spa_e2e_check exited ${code}: ${err || out}`));
      }
    });
  });
}

async function main() {
  const opts = parseArgs(process.argv.slice(2));
  const log = (...args) => {
    if (opts.verbose) process.stderr.write(`[verify_dashboard_browser] ${args.join(" ")}\n`);
  };

  let ownedTempDir = "";
  let screenshotDir = opts.screenshotDir;
  if (!screenshotDir) {
    ownedTempDir = fs.mkdtempSync(path.join(os.tmpdir(), "jumpup-ui-shots-"));
    screenshotDir = ownedTempDir;
  } else {
    fs.mkdirSync(screenshotDir, { recursive: true });
  }

  const braveProfileDir = fs.mkdtempSync(path.join(os.tmpdir(), "jumpup-brave-prof-"));
  let harnessProc = null;
  let braveProc = null;
  let cdp = null;

  try {
    let baseUrl = opts.url;
    if (!baseUrl) {
      const harnessPath = resolveHarnessPath(opts.harness);
      const started = await startHarness(harnessPath, log);
      harnessProc = started.child;
      baseUrl = started.url;
    }

    const brave = await startBrave(opts.brave, braveProfileDir, log);
    braveProc = brave.child;

    cdp = new CdpClient(brave.pageWsUrl);
    await cdp.connect();

    const pageErrors = [];
    const consoleErrors = [];

    await cdp.send("Page.enable");
    await cdp.send("Runtime.enable");
    await cdp.send("Log.enable");
    await cdp.send("DOM.enable");

    cdp.on("Runtime.exceptionThrown", (params) => {
      const txt =
        params.exceptionDetails?.exception?.description ||
        params.exceptionDetails?.text ||
        JSON.stringify(params);
      pageErrors.push(txt);
    });
    cdp.on("Runtime.consoleAPICalled", (params) => {
      if (params.type === "error") {
        const msg = (params.args || [])
          .map((a) => a.value ?? a.description ?? "")
          .join(" ");
        consoleErrors.push(msg);
      }
    });
    cdp.on("Log.entryAdded", (params) => {
      const e = params.entry || {};
      if (e.level === "error" && e.source !== "network") {
        consoleErrors.push(`${e.source}: ${e.text}`);
      }
    });

    await setViewport(cdp, 1440, 900);
    await cdp.send("Page.navigate", { url: `${baseUrl}/` });

    // 0. Verify First-Run Onboarding Wizard opens when onboarding_completed === false, completes, and persists across reload
    if (!opts.url) {
      await waitFor(
        async () =>
          await cdp.eval(`(() => {
            const m = document.getElementById("onboarding-modal");
            return Boolean(m && !m.classList.contains("hidden") && getComputedStyle(m).display !== "none");
          })()`),
        8000,
        100,
        "#onboarding-modal auto-open on first run"
      );
      await cdp.eval(`(() => {
        const upnp = document.getElementById("onb-enable-upnp");
        if (upnp && !upnp.checked) upnp.click();
      })()`);
      await clickBySelector(cdp, "#btn-onboarding-next");
      await waitFor(
        async () =>
          await cdp.eval(`(() => {
            const s2 = document.getElementById("onb-step-2");
            const list = document.getElementById("onb-wan-list");
            return Boolean(s2 && !s2.classList.contains("hidden") && list && list.textContent.includes("enp3s0"));
          })()`),
        3000,
        60,
        "onboarding step 2 WAN list"
      );
      await clickBySelector(cdp, "#btn-onboarding-next");
      await waitFor(
        async () =>
          await cdp.eval(`(() => {
            const s3 = document.getElementById("onb-step-3");
            return Boolean(s3 && !s3.classList.contains("hidden"));
          })()`),
        3000,
        60,
        "onboarding step 3 summary"
      );
      await clickBySelector(cdp, "#btn-onboarding-finish");
      await waitFor(
        async () =>
          await cdp.eval(`(() => {
            const m = document.getElementById("onboarding-modal");
            return Boolean(m && (m.classList.contains("hidden") || getComputedStyle(m).display === "none"));
          })()`),
        4000,
        80,
        "#onboarding-modal closed after finish"
      );
      await waitFor(async () => {
        const stRes = await fetch(`${baseUrl}/api/v1/status`);
        const st = await stRes.json();
        return Boolean(st.ui ? st.ui.onboarding_completed : st.general?.onboarding_completed);
      }, 4000, 80, "onboarding_completed persisted in /api/v1/status");

      // Reload page and confirm onboarding modal stays closed
      await cdp.send("Page.navigate", { url: `${baseUrl}/` });
      await waitFor(
        async () =>
          await cdp.eval(`(() => {
            const dl = document.getElementById("kpi-dl-rate");
            return dl && dl.textContent.trim() !== "" && dl.textContent.trim() !== "—";
          })()`),
        8000,
        100,
        "post-onboarding reload hydration"
      );
      await sleep(200);
      const stillClosed = await cdp.eval(`(() => {
        const m = document.getElementById("onboarding-modal");
        return Boolean(m && (m.classList.contains("hidden") || getComputedStyle(m).display === "none"));
      })()`);
      assert(stillClosed, "#onboarding-modal reopened unexpectedly after reload");
      log("First-run onboarding wizard verified and persisted across reload");
    }

    // 1. Wait for live WS telemetry & DOM hydration
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const dl = document.getElementById("kpi-dl-rate");
          const rows = document.querySelectorAll("#panel-torrents tbody tr, #panel-torrents [data-torrent-id]");
          const wanBtns = document.querySelectorAll("[data-iface][data-action]");
          return dl && dl.textContent.trim() !== "" && dl.textContent.trim() !== "—" && rows.length >= 6 && wanBtns.length >= 4;
        })()`),
      8000,
      100,
      "initial live dashboard hydration"
    );
    log("Daemon mode initial hydration verified");

    // Verify live WS updates progress rx total or sequence
    const rxBefore = await cdp.eval(
      `document.getElementById("kpi-rx-total")?.textContent?.trim() || ""`
    );
    await waitFor(
      async () => {
        const rxNow = await cdp.eval(
          `document.getElementById("kpi-rx-total")?.textContent?.trim() || ""`
        );
        return rxNow !== "" && rxNow !== rxBefore;
      },
      4000,
      150,
      "live WS telemetry tick update"
    );
    log("Live WebSocket telemetry updates verified");

    // 1b. Verify /favicon.svg, /manifest.webmanifest, DOM <head> links, live title, consumer UI labels, disk KPI retention, friendly interface labels & consistent speed units
    const svgRes = await fetch(`${baseUrl}/favicon.svg`);
    assert(svgRes.status === 200, `GET /favicon.svg expected 200, got ${svgRes.status}`);
    assert(
      (svgRes.headers.get("content-type") || "").toLowerCase().includes("image/svg+xml"),
      `GET /favicon.svg unexpected content-type: ${svgRes.headers.get("content-type")}`
    );
    const svgText = await svgRes.text();
    assert(svgText.includes("<svg") && svgText.includes("</svg>"), "GET /favicon.svg did not return valid SVG markup");

    const mfRes = await fetch(`${baseUrl}/manifest.webmanifest`);
    assert(mfRes.status === 200, `GET /manifest.webmanifest expected 200, got ${mfRes.status}`);
    assert(
      (mfRes.headers.get("content-type") || "").toLowerCase().includes("application/manifest+json"),
      `GET /manifest.webmanifest unexpected content-type: ${mfRes.headers.get("content-type")}`
    );
    const mfJson = await mfRes.json();
    assert(
      mfJson.display === "standalone" &&
        Array.isArray(mfJson.icons) &&
        mfJson.icons.some((ic) => ic && ic.src === "/favicon.svg"),
      `Invalid /manifest.webmanifest payload: ${JSON.stringify(mfJson)}`
    );

    const diskBeforeTicks = await cdp.eval(
      `(document.getElementById("kpi-disk-free")?.textContent || "").trim()`
    );
    await sleep(1250);
    const polishCheck = await cdp.eval(`(() => {
      const iconHref = document.querySelector('link[rel="icon"]')?.getAttribute("href") || "";
      const mfHref = document.querySelector('link[rel="manifest"]')?.getAttribute("href") || "";
      const headerTxt = (document.querySelector("header")?.textContent || "").trim();
      const navTexts = [...document.querySelectorAll(".cmd-nav .tab-btn")].map(b => (b.textContent || "").replace(/\\s+/g, " ").trim());
      const wsTxt = (document.getElementById("ws-status-text")?.textContent || "").trim();
      const hudTxt = (document.querySelector(".hud-strip")?.textContent || "").trim();
      const diskFree = (document.getElementById("kpi-disk-free")?.textContent || "").trim();
      const diskSub = (document.getElementById("kpi-disk-sub")?.textContent || "").trim();
      const railTxt = (document.getElementById("wan-rail")?.textContent || "").trim();
      const torrentsTxt = (document.getElementById("panel-torrents")?.textContent || "").trim();
      const combinedConsumerTxt = headerTxt + "\\n" + railTxt + "\\n" + torrentsTxt;
      const forbiddenHeaderJargon = ["LINUX", "PBR", "ANTI-LEAK", "FWMARK", "MPTCP", "LIVE #", "Mission Control", "WAN Interfaces"]
        .filter(tok => headerTxt.includes(tok));
      const rawEnumHits = ["UP_HEALTHY", "DISABLED_BY_USER", "UsbTether"]
        .filter(tok => combinedConsumerTxt.includes(tok));
      const badUnitHits = (combinedConsumerTxt.match(/\\b(?:bit|kbit|Mbit|Gbit|KB)\\/s\\b/g) || []);
      return {
        title: document.title,
        iconHref,
        mfHref,
        hasCapPills: Boolean(document.getElementById("cap-pills")),
        hasHudMptcp: Boolean(document.querySelector(".hud-strip #kpi-mptcp")),
        navTexts,
        wsTxt,
        hasFreeDiskLabel: hudTxt.includes("Free Disk Space"),
        diskFree,
        diskSub,
        forbiddenHeaderJargon,
        rawEnumHits,
        badUnitHits,
        railHasFriendly: railTxt.includes("Ethernet") && railTxt.includes("Wi-Fi") && railTxt.includes("USB Tethering"),
        railHasRawSub: railTxt.includes("enp3s0") && railTxt.includes("wlan0") && railTxt.includes("enp0s20f0u2"),
        railHasHumanStatus: railTxt.includes("Online") && railTxt.includes("Slow"),
        hasByteRates: /\\b(?:B|KiB|MiB|GiB)\\/s\\b/.test(hudTxt) && /\\b(?:B|KiB|MiB|GiB)\\/s\\b/.test(torrentsTxt),
      };
    })()`);
    assert(
      polishCheck.iconHref === "/favicon.svg" && polishCheck.mfHref === "/manifest.webmanifest",
      `DOM <head> missing /favicon.svg or /manifest.webmanifest link: ${JSON.stringify(polishCheck)}`
    );
    assert(
      /^↓\s+.+\/s\s*·\s*JumpUp$/.test(polishCheck.title) && polishCheck.title.length <= 40,
      `Expected concise live transfer document.title, got '${polishCheck.title}'`
    );
    assert(
      !polishCheck.hasCapPills && !polishCheck.hasHudMptcp,
      `#cap-pills or #kpi-mptcp must not be in consumer header/HUD: ${JSON.stringify(polishCheck)}`
    );
    assert(
      polishCheck.navTexts[0] === "Downloads" &&
        polishCheck.navTexts[1] === "Connections" &&
        polishCheck.navTexts[2] === "Settings",
      `Unexpected primary nav tab labels: ${JSON.stringify(polishCheck.navTexts)}`
    );
    assert(
      /^Protected\s*·\s*\d+\s*Connections?\s*Active$/.test(polishCheck.wsTxt),
      `Expected consumer #ws-status-text, got '${polishCheck.wsTxt}'`
    );
    assert(
      polishCheck.forbiddenHeaderJargon.length === 0,
      `Forbidden technical jargon found in primary header/HUD: ${polishCheck.forbiddenHeaderJargon.join(", ")}`
    );
    assert(
      polishCheck.hasFreeDiskLabel &&
        polishCheck.diskFree !== "" &&
        polishCheck.diskFree !== "--" &&
        polishCheck.diskFree === diskBeforeTicks &&
        polishCheck.diskSub.includes("total"),
      `Free Disk Space KPI missing or clobbered across WS ticks (before='${diskBeforeTicks}'): ${JSON.stringify(polishCheck)}`
    );
    assert(
      polishCheck.railHasFriendly &&
        polishCheck.railHasRawSub &&
        polishCheck.railHasHumanStatus &&
        polishCheck.rawEnumHits.length === 0,
      `Friendly interface labels / human statuses check failed in rail: ${JSON.stringify(polishCheck)}`
    );
    assert(
      polishCheck.hasByteRates && polishCheck.badUnitHits.length === 0,
      `Inconsistent speed units detected on Downloads/HUD/Rail: ${JSON.stringify(polishCheck)}`
    );
    log("Favicon, manifest, live title, consumer terminology, disk KPI retention, friendly labels, and speed units verified");

    // 2. Capture Desktop (1440x900) Dark & Light Downloads screenshots
    await setTheme(cdp, "dark");
    await sleep(250);
    await capturePng(cdp, path.join(screenshotDir, "mission-control-dark.png"));

    await setTheme(cdp, "light");
    await sleep(250);
    await capturePng(cdp, path.join(screenshotDir, "mission-control-light.png"));
    await setTheme(cdp, "dark");

    // 3. Add Magnet modal (+ add-modal-1440-dark.png screenshot)
    await clickBySelector(cdp, "#btn-open-new-modal");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const m = document.getElementById("add-torrent-modal");
          return m && getComputedStyle(m).display !== "none" && !m.hidden;
        })()`),
      3000,
      50,
      "add-torrent-modal open"
    );
    if (opts.screenshotDir) {
      await sleep(160);
      await capturePng(cdp, path.join(screenshotDir, "add-modal-1440-dark.png"));
    }
    const magnetUri =
      "magnet:?xt=urn:btih:fedcba9876543210fedcba9876543210fedcba98&dn=browser-test-distro.iso";
    // Regression: ArrowRight mode switch, '/' shortcut guard inside modal, and strict File-mode validation
    await cdp.eval(`(() => {
      const inp = document.getElementById("magnet-input");
      inp.value = ${JSON.stringify(magnetUri)};
      inp.dispatchEvent(new Event("input", { bubbles: true }));
      const magBtn = document.getElementById("add-mode-magnet");
      magBtn.focus();
      magBtn.dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowRight", bubbles: true }));
    })()`);
    await sleep(60);
    const addModeSwitchCheck = await cdp.eval(`(() => {
      const fileBtn = document.getElementById("add-mode-file");
      const filePane = document.getElementById("add-pane-file");
      const activeId = document.activeElement ? document.activeElement.id : "";
      document.activeElement?.dispatchEvent(new KeyboardEvent("keydown", { key: "/", bubbles: true }));
      const activeAfterSlash = document.activeElement ? document.activeElement.id : "";
      return {
        switchedToFile: Boolean(
          activeId === "add-mode-file" &&
          fileBtn && fileBtn.getAttribute("aria-selected") === "true" &&
          filePane && !filePane.classList.contains("hidden")
        ),
        slashIgnoredInModal: activeAfterSlash !== "filter-query",
      };
    })()`);
    assert(
      addModeSwitchCheck.switchedToFile && addModeSwitchCheck.slashIgnoredInModal,
      `Add modal ArrowRight switch or '/' guard failed: ${JSON.stringify(addModeSwitchCheck)}`
    );
    await clickBySelector(cdp, "#btn-add-torrent");
    await sleep(150);
    const fileModeValidationOk = await cdp.eval(`(() => {
      const m = document.getElementById("add-torrent-modal");
      const stillOpen = Boolean(m && !m.classList.contains("hidden") && getComputedStyle(m).display !== "none");
      const notSubmitted = !document.getElementById("panel-torrents").textContent.includes("browser-test-distro.iso");
      return stillOpen && notSubmitted;
    })()`);
    assert(fileModeValidationOk, "File mode submitted stale hidden magnet or closed modal without a file");
    await cdp.eval(`(() => {
      const inp = document.getElementById("magnet-input");
      inp.value = "";
      inp.dispatchEvent(new Event("input", { bubbles: true }));
      document.getElementById("add-mode-magnet")?.click();
    })()`);
    await sleep(60);

    await cdp.eval(`(() => {
      const inp = document.getElementById("magnet-input");
      inp.value = ${JSON.stringify(magnetUri)};
      inp.dispatchEvent(new Event("input", { bubbles: true }));
      inp.dispatchEvent(new Event("change", { bubbles: true }));
    })()`);
    await clickBySelector(cdp, "#btn-add-torrent");
    await waitFor(
      async () =>
        await cdp.eval(
          `document.getElementById("panel-torrents").textContent.includes("browser-test-distro.iso")`
        ),
      5000,
      80,
      "added magnet torrent visible in list"
    );
    log("Add Magnet modal verified");

    // 4. Search (#filter-query)
    await cdp.eval(`(() => {
      const q = document.getElementById("filter-query");
      q.value = "ubuntu";
      q.dispatchEvent(new Event("input", { bubbles: true }));
    })()`);
    await sleep(120);
    const searchOk = await cdp.eval(`(() => {
      const txt = document.getElementById("panel-torrents").textContent;
      return txt.includes("ubuntu-26.04-desktop-amd64.iso") && !txt.includes("archlinux-2026.12.01-x86_64.iso");
    })()`);
    assert(searchOk, "Search filter #filter-query did not filter torrent rows");
    await cdp.eval(`(() => {
      const q = document.getElementById("filter-query");
      q.value = "";
      q.dispatchEvent(new Event("input", { bubbles: true }));
    })()`);
    await sleep(100);

    // 5. Status filters (including #more-filters-popover) & WAN filter chips & Sorting & Keyboard/ARIA
    const navAriaOk = await cdp.eval(`(() => {
      const nav = document.querySelector(".cmd-nav[role='tablist']");
      const tabs = nav ? [...nav.querySelectorAll("[role='tab']")] : [];
      const active = document.getElementById("tab-btn-torrents");
      return Boolean(
        nav &&
        tabs.length >= 5 &&
        active &&
        active.getAttribute("aria-selected") === "true" &&
        tabs.filter(t => t !== active).every(t => t.getAttribute("aria-selected") === "false")
      );
    })()`);
    assert(navAriaOk, "Primary navigation missing role='tablist'/role='tab'/aria-selected semantics");

    for (const statusLabel of ["Paused", "Checking", "Hash fail", "Seeding", "Downloading", "All"]) {
      const isSecondary = statusLabel === "Checking" || statusLabel === "Hash fail";
      if (isSecondary) {
        const opened = await cdp.eval(`(() => {
          const btn = document.getElementById("btn-more-filters");
          const pop = document.getElementById("more-filters-popover");
          if (!btn || !pop) return { ok: false, reason: "missing more-filters controls" };
          if (btn.getAttribute("aria-expanded") === "false") btn.click();
          const isOpen = !pop.classList.contains("hidden") && getComputedStyle(pop).display !== "none" && !pop.hidden;
          return {
            ok: isOpen && btn.getAttribute("aria-expanded") === "true",
            ariaExpanded: btn.getAttribute("aria-expanded"),
            hiddenClass: pop.classList.contains("hidden"),
          };
        })()`);
        assert(opened.ok, `#more-filters-popover failed to open for '${statusLabel}': ${JSON.stringify(opened)}`);
        await sleep(60);
      }

      const clicked = await cdp.eval(`(() => {
        const re = new RegExp(${JSON.stringify(statusLabel)}, "i");
        const scope = ${isSecondary ? 'document.getElementById("more-filters-popover")' : 'document.querySelector(".status-pills")'};
        const btns = scope ? [...scope.querySelectorAll("button")] : [];
        const b = btns.find(el => re.test(el.textContent || "") && el.dataset.filter !== undefined);
        if (!b) return false;
        b.click();
        return true;
      })()`);
      assert(clicked, `Status filter '${statusLabel}' not found`);
      await sleep(80);

      if (isSecondary) {
        const closedCleanly = await cdp.eval(`(() => {
          const btn = document.getElementById("btn-more-filters");
          const pop = document.getElementById("more-filters-popover");
          if (!btn || !pop) return false;
          const isHidden = pop.classList.contains("hidden") || getComputedStyle(pop).display === "none" || pop.hidden;
          return isHidden && btn.getAttribute("aria-expanded") === "false";
        })()`);
        assert(closedCleanly, `#more-filters-popover did not close cleanly after selecting '${statusLabel}'`);
      }
    }

    // Regression: Escape closes #more-filters-popover and restores focus to #btn-more-filters
    const moreEscCheck = await cdp.eval(`(() => {
      const btn = document.getElementById("btn-more-filters");
      const pop = document.getElementById("more-filters-popover");
      if (!btn || !pop) return { ok: false, reason: "missing controls" };
      btn.focus();
      btn.click();
      const opened = !pop.classList.contains("hidden") && btn.getAttribute("aria-expanded") === "true";
      document.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true }));
      const closed = pop.classList.contains("hidden") && btn.getAttribute("aria-expanded") === "false";
      const focusRestored = document.activeElement === btn;
      return { ok: opened && closed && focusRestored, opened, closed, focusRestored };
    })()`);
    assert(moreEscCheck.ok, `#more-filters-popover Escape focus restoration failed: ${JSON.stringify(moreEscCheck)}`);

    const wanChipClicked = await cdp.eval(`(() => {
      const btns = [...document.querySelectorAll("#panel-torrents button")];
      const wlanChip = btns.find(b => (b.dataset.wan === "wlan0") || (/^(?:wi-fi\\s*·\\s*)?wlan0\\b/i.test(b.textContent.trim()) && !b.dataset.action));
      if (!wlanChip) return false;
      wlanChip.click();
      return true;
    })()`);
    assert(wanChipClicked, "WAN filter chip for wlan0 not found");
    await sleep(100);
    const wanFilteredOk = await cdp.eval(`(() => {
      const txt = document.getElementById("panel-torrents").textContent;
      return txt.includes("archlinux-2026.12.01-x86_64.iso") && !txt.includes("Fedora-Workstation-Live-x86_64-43.iso");
    })()`);
    assert(wanFilteredOk, "WAN filter chip wlan0 did not filter torrents by peers_by_wan");
    await cdp.eval(`(() => {
      const btns = [...document.querySelectorAll("#panel-torrents button")];
      const allChip = btns.find(b => (b.dataset.wan === "ALL") || /all (?:wans|connections)/i.test(b.textContent));
      if (allChip) allChip.click();
    })()`);
    await sleep(100);

    // Click sortable header (Name) and verify aria-sort updates
    const sortCheck = await cdp.eval(`(() => {
      const th = document.querySelector("#panel-torrents th[data-sort='name']");
      if (!th) return { ok: false, reason: "missing Name th" };
      const before = th.getAttribute("aria-sort");
      th.click();
      const afterFirst = th.getAttribute("aria-sort");
      th.click();
      const afterSecond = th.getAttribute("aria-sort");
      return {
        ok: before === "ascending" && afterFirst === "descending" && afterSecond === "ascending",
        before,
        afterFirst,
        afterSecond,
      };
    })()`);
    assert(sortCheck.ok, `Sortable Name header aria-sort check failed: ${JSON.stringify(sortCheck)}`);
    await sleep(80);

    // 6. Contextual #selection-bar visibility + Bulk / Remove added test torrent via #confirm-remove-modal
    const selectionBarCheck = await cdp.eval(`(() => {
      const bar = document.getElementById("selection-bar");
      const cnt = document.getElementById("selection-count");
      const clearBtn = document.getElementById("btn-clear-selection");
      const firstChk = document.querySelector("#torrents-tbody tr.torrent-row input[type='checkbox']");
      if (!bar || !cnt || !clearBtn || !firstChk) return { ok: false, reason: "missing selection controls" };
      const hiddenInitially = bar.classList.contains("hidden") || getComputedStyle(bar).display === "none";
      firstChk.click();
      const visibleAfterSelect = !bar.classList.contains("hidden") && getComputedStyle(bar).display !== "none" && cnt.textContent.includes("1 selected");
      clearBtn.click();
      const firstChkAfter = document.querySelector("#torrents-tbody tr.torrent-row input[type='checkbox']");
      const hiddenAfterClear = (bar.classList.contains("hidden") || getComputedStyle(bar).display === "none") && Boolean(firstChkAfter && !firstChkAfter.checked);
      return {
        ok: hiddenInitially && visibleAfterSelect && hiddenAfterClear,
        hiddenInitially,
        visibleAfterSelect,
        hiddenAfterClear,
      };
    })()`);
    assert(selectionBarCheck.ok, `Contextual #selection-bar check failed: ${JSON.stringify(selectionBarCheck)}`);

    // Regression: clicking td.col-chk padding toggles checkbox without opening #torrent-inspector
    const colChkPaddingCheck = await cdp.eval(`(() => {
      const row = document.querySelector("#torrents-tbody tr.torrent-row");
      const tdChk = row ? row.querySelector("td.col-chk") : null;
      const bar = document.getElementById("selection-bar");
      const insp = document.getElementById("torrent-inspector");
      if (!row || !tdChk || !bar || !insp) return { ok: false, reason: "missing row/col-chk" };
      tdChk.click();
      const rowAfter = document.querySelector("#torrents-tbody tr.torrent-row");
      const chkAfter = rowAfter ? rowAfter.querySelector("input[type='checkbox']") : null;
      const checked = Boolean(chkAfter && chkAfter.checked);
      const barVisible = !bar.classList.contains("hidden") && getComputedStyle(bar).display !== "none";
      const inspHidden = insp.classList.contains("hidden") || getComputedStyle(insp).display === "none";
      document.getElementById("btn-clear-selection")?.click();
      return {
        ok: checked && barVisible && inspHidden,
        checked,
        barVisible,
        inspHidden,
      };
    })()`);
    assert(colChkPaddingCheck.ok, `td.col-chk padding click check failed: ${JSON.stringify(colChkPaddingCheck)}`);

    const removedViaModal = await cdp.eval(`(() => {
      const rows = [...document.querySelectorAll("#panel-torrents tr, #panel-torrents [data-torrent-id]")];
      const targetRow = rows.find(r => r.textContent.includes("browser-test-distro.iso"));
      if (!targetRow) return false;
      const cb = targetRow.querySelector("input[type='checkbox']");
      if (cb && !cb.checked) cb.click();
      const remBtn = [...targetRow.querySelectorAll("button")].find(b => /remove/i.test(b.textContent + " " + (b.getAttribute("aria-label") || "")));
      if (remBtn) { remBtn.click(); return true; }
      const bulkRem = [...document.querySelectorAll("#panel-torrents button")].find(b => /remove selected/i.test(b.textContent));
      if (bulkRem) { bulkRem.click(); return true; }
      return false;
    })()`);
    assert(removedViaModal, "Could not trigger remove action on browser-test-distro.iso");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const m = document.getElementById("confirm-remove-modal");
          return m && getComputedStyle(m).display !== "none" && !m.hidden;
        })()`),
      3000,
      50,
      "confirm-remove-modal open"
    );
    await cdp.eval(`(() => {
      const m = document.getElementById("confirm-remove-modal");
      const btn = [...m.querySelectorAll("button")].find(b => /remove|confirm/i.test(b.textContent));
      if (btn) btn.click();
    })()`);
    await waitFor(
      async () =>
        !(await cdp.eval(
          `document.getElementById("panel-torrents").textContent.includes("browser-test-distro.iso")`
        )),
      4000,
      80,
      "removed magnet torrent disappears"
    );
    log("Search, filters, sorting, and remove modal verified");

    // 7. Slide-over Per-Torrent Inspector (#torrent-inspector) + WS focus preservation + screenshots
    await cdp.eval(`window.scrollTo(0, 0)`);
    // Regression: WS tick focus preservation on tr.torrent-row and Enter opens #torrent-inspector
    const focusedTid = await cdp.eval(`(() => {
      const rows = [...document.querySelectorAll("#torrents-tbody tr.torrent-row")];
      const arch = rows.find(r => r.textContent.includes("archlinux-2026.12.01-x86_64.iso"));
      if (!arch) return "";
      arch.focus();
      return document.activeElement === arch ? (arch.getAttribute("data-torrent-id") || "") : "";
    })()`);
    assert(focusedTid !== "", "Could not focus archlinux tr.torrent-row");
    await sleep(750);
    const focusPreservedOk = await cdp.eval(`(() => {
      const ae = document.activeElement;
      return Boolean(ae && ae.classList && ae.classList.contains("torrent-row") && ae.getAttribute("data-torrent-id") === ${JSON.stringify(focusedTid)});
    })()`);
    assert(focusPreservedOk, "Focused tr.torrent-row lost focus across live WS telemetry tick");
    await cdp.eval(`document.activeElement?.dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", bubbles: true }))`);
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const insp = document.getElementById("torrent-inspector");
          return insp && getComputedStyle(insp).display !== "none" && !insp.hidden && insp.textContent.includes("a1b2c3d4");
        })()`),
      4000,
      60,
      "Enter on focused tr.torrent-row opens torrent-inspector"
    );
    await cdp.eval(`document.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true }))`);
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const insp = document.getElementById("torrent-inspector");
          return !insp || insp.classList.contains("hidden") || getComputedStyle(insp).display === "none";
        })()`),
      3000,
      50,
      "torrent-inspector closed via Escape after Enter test"
    );

    const rowClicked = await cdp.eval(`(() => {
      const rows = [...document.querySelectorAll("#panel-torrents tbody tr, #panel-torrents [data-torrent-id]")];
      const arch = rows.find(r => r.textContent.includes("archlinux-2026.12.01-x86_64.iso"));
      if (!arch) return false;
      arch.click();
      return true;
    })()`);
    assert(rowClicked, "Could not click archlinux torrent row to open inspector");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const insp = document.getElementById("torrent-inspector");
          return insp && getComputedStyle(insp).display !== "none" && !insp.hidden && insp.textContent.includes("a1b2c3d4");
        })()`),
      4000,
      60,
      "torrent-inspector open with General details"
    );

    const inspViewportCheck = await cdp.eval(`(() => {
      const insp = document.getElementById("torrent-inspector");
      const pauseBtn = document.getElementById("btn-insp-toggle-pause");
      const removeBtn = document.getElementById("btn-insp-remove");
      const tablist = insp ? insp.querySelector(".inspector-tabs[role='tablist']") : null;
      const tabs = tablist ? [...tablist.querySelectorAll("[role='tab']")] : [];
      const r = insp ? insp.getBoundingClientRect() : null;
      const pSt = pauseBtn ? getComputedStyle(pauseBtn) : null;
      const rmSt = removeBtn ? getComputedStyle(removeBtn) : null;
      return {
        inViewport: Boolean(r && r.width > 0 && r.height > 0 && r.top >= 0 && r.right <= window.innerWidth + 1 && r.bottom <= window.innerHeight + 1),
        rect: r ? r.toJSON() : null,
        hasQuickActions: Boolean(
          pauseBtn && !pauseBtn.classList.contains("hidden") && pSt.display !== "none" &&
          removeBtn && !removeBtn.classList.contains("hidden") && rmSt.display !== "none"
        ),
        hasTabAria: Boolean(tablist && tabs.length === 6 && tabs[0].getAttribute("aria-selected") === "true"),
      };
    })()`);
    assert(
      inspViewportCheck.inViewport && inspViewportCheck.hasQuickActions && inspViewportCheck.hasTabAria,
      `Slide-over #torrent-inspector immediate viewport/quick-actions/ARIA check failed: ${JSON.stringify(inspViewportCheck)}`
    );

    await setTheme(cdp, "dark");
    await sleep(150);
    await capturePng(cdp, path.join(screenshotDir, "inspector-dark.png"));
    await setTheme(cdp, "light");
    await sleep(150);
    await capturePng(cdp, path.join(screenshotDir, "inspector-light.png"));
    await setTheme(cdp, "dark");

    for (const tabLabel of ["Connection Split", "Speed", "Trackers", "Peers", "Files"]) {
      const tabResult = await cdp.eval(`(() => {
        const insp = document.getElementById("torrent-inspector");
        const btns = [...insp.querySelectorAll("[role='tab']")];
        const b = btns.find(el => new RegExp(${JSON.stringify(tabLabel)}, "i").test(el.textContent || ""));
        if (!b) return { ok: false };
        b.click();
        return {
          ok: true,
          ariaSelected: b.getAttribute("aria-selected") === "true",
          othersDeselected: btns.filter(x => x !== b).every(x => x.getAttribute("aria-selected") === "false"),
        };
      })()`);
      assert(tabResult.ok && tabResult.ariaSelected && tabResult.othersDeselected, `Inspector tab '${tabLabel}' missing or ARIA state invalid: ${JSON.stringify(tabResult)}`);
      await sleep(120);
      if (tabLabel === "Connection Split") {
        const splitCheck = await cdp.eval(`(() => {
          const txt = document.getElementById("torrent-inspector").textContent || "";
          return {
            hasRaw: txt.includes("enp3s0"),
            hasFriendly: txt.includes("Ethernet"),
            hasHumanStatus: txt.includes("Online"),
            hasBadEnum: /\\b(?:UP_HEALTHY|DISABLED_BY_USER|UsbTether)\\b/.test(txt),
            hasBadUnits: /\\b(?:bit|kbit|Mbit|Gbit|KB)\\/s\\b/.test(txt),
          };
        })()`);
        assert(
          splitCheck.hasRaw && splitCheck.hasFriendly && splitCheck.hasHumanStatus &&
            !splitCheck.hasBadEnum && !splitCheck.hasBadUnits,
          `Inspector Connection Split check failed: ${JSON.stringify(splitCheck)}`
        );
      } else if (tabLabel === "Speed") {
        const hasSvg = await cdp.eval(`(() => {
          const s = document.getElementById("insp-speed-svg");
          if (!s) return false;
          const r = s.getBoundingClientRect();
          return r.width > 100 && r.height > 40;
        })()`);
        assert(hasSvg, "Inspector Speed tab missing rendered #insp-speed-svg chart");
      } else if (tabLabel === "Trackers") {
        const ok = await cdp.eval(`document.getElementById("torrent-inspector").textContent.includes("archlinux.org")`);
        assert(ok, "Inspector Trackers tab missing tracker URL");
      } else if (tabLabel === "Peers") {
        const ok = await cdp.eval(`document.getElementById("torrent-inspector").textContent.includes("198.51.100.24")`);
        assert(ok, "Inspector Peers tab missing peer IP");
      } else if (tabLabel === "Files") {
        const changed = await cdp.eval(`(() => {
          const sel = document.getElementById("torrent-inspector").querySelector("select");
          if (!sel) return false;
          sel.value = "7";
          sel.dispatchEvent(new Event("change", { bubbles: true }));
          return true;
        })()`);
        assert(changed, "Inspector Files tab missing priority <select>");
        await waitFor(async () => {
          const detRes = await fetch(`${baseUrl}/api/v1/torrents/arch-2026-x86_64/details`);
          const det = await detRes.json();
          return det.files && det.files[0] && det.files[0].priority === 7;
        }, 4000, 80, "file priority POST persistence");
      }
    }

    // Verify Escape closes #torrent-inspector
    await cdp.eval(`document.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true }))`);
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const insp = document.getElementById("torrent-inspector");
          return !insp || insp.classList.contains("hidden") || getComputedStyle(insp).display === "none";
        })()`),
      3000,
      50,
      "torrent-inspector closed via Escape"
    );
    log("Per-torrent inspector (slide-over, quick actions, all 6 tabs, file priority POST, Escape close) verified");

    // 8. Connections view (#panel-wans) + collapsible Live Traffic Flow + screenshots
    await selectNavTab(cdp, "connections|wans");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const p = document.getElementById("panel-wans");
          return p && getComputedStyle(p).display !== "none" && !p.hidden && p.textContent.includes("enp3s0");
        })()`),
      3000,
      60,
      "panel-wans visible"
    );

    const wansPolishCheck = await cdp.eval(`(() => {
      const p = document.getElementById("panel-wans");
      const txt = p ? (p.textContent || "") : "";
      const flowSvg = p ? p.querySelector("#flow-svg") : null;
      const flowRect = flowSvg ? flowSvg.getBoundingClientRect() : null;
      const toggleBtn = document.getElementById("btn-toggle-flow");
      const collapsible = document.getElementById("flow-collapsible");
      return {
        hasFriendly: txt.includes("Ethernet") && txt.includes("Wi-Fi") && txt.includes("USB Tethering"),
        hasHumanStatus: txt.includes("Online") && txt.includes("Slow"),
        hasBadEnum: /\\b(?:UP_HEALTHY|DISABLED_BY_USER|UsbTether)\\b/.test(txt),
        hasBadUnits: /\\b(?:bit|kbit|Mbit|Gbit|KB)\\/s\\b/.test(txt),
        hasByteRates: /\\b(?:B|KiB|MiB|GiB)\\/s\\b/.test(txt),
        flowExpandedInit: Boolean(
          toggleBtn && toggleBtn.getAttribute("aria-expanded") === "true" &&
          collapsible && !collapsible.classList.contains("hidden") &&
          flowSvg && flowRect && flowRect.width >= 180 && flowRect.height >= 90
        ),
      };
    })()`);
    assert(
      wansPolishCheck.hasFriendly &&
        wansPolishCheck.hasHumanStatus &&
        !wansPolishCheck.hasBadEnum &&
        !wansPolishCheck.hasBadUnits &&
        wansPolishCheck.hasByteRates &&
        wansPolishCheck.flowExpandedInit,
      `Connections view polish/flow check failed: ${JSON.stringify(wansPolishCheck)}`
    );

    // Verify #btn-toggle-flow collapses and re-expands Live Traffic Flow in #panel-wans
    await clickBySelector(cdp, "#btn-toggle-flow");
    await sleep(80);
    const flowCollapsed = await cdp.eval(`(() => {
      const btn = document.getElementById("btn-toggle-flow");
      const col = document.getElementById("flow-collapsible");
      return Boolean(
        btn && btn.getAttribute("aria-expanded") === "false" &&
        col && (col.classList.contains("hidden") || getComputedStyle(col).display === "none")
      );
    })()`);
    assert(flowCollapsed, "#btn-toggle-flow did not collapse #flow-collapsible");
    await clickBySelector(cdp, "#btn-toggle-flow");
    await sleep(80);
    const flowReexpanded = await cdp.eval(`(() => {
      const btn = document.getElementById("btn-toggle-flow");
      const col = document.getElementById("flow-collapsible");
      return Boolean(
        btn && btn.getAttribute("aria-expanded") === "true" &&
        col && !col.classList.contains("hidden") && getComputedStyle(col).display !== "none"
      );
    })()`);
    assert(flowReexpanded, "#btn-toggle-flow did not re-expand #flow-collapsible");

    await setTheme(cdp, "dark");
    await cdp.eval(`window.scrollTo(0, 0)`);
    await sleep(200);
    await capturePng(cdp, path.join(screenshotDir, "wans-dark.png"));
    await setTheme(cdp, "light");
    await cdp.eval(`window.scrollTo(0, 0)`);
    await sleep(200);
    await capturePng(cdp, path.join(screenshotDir, "wans-light.png"));
    await setTheme(cdp, "dark");

    // Verify inactive/unused port (wwan0) is hidden by default and revealed via Show inactive toggle
    const inactiveCheck = await cdp.eval(`(() => {
      const rail = document.getElementById("wan-rail-list");
      const grid = document.getElementById("interfaces-grid");
      const btn = document.getElementById("btn-toggle-inactive-wans");
      const hiddenInRail = !rail || !rail.querySelector("[data-iface='wwan0']");
      const hiddenInGrid = !grid || !grid.querySelector("[data-iface='wwan0']");
      if (btn) btn.click();
      const shownAfterClick = Boolean(grid && grid.querySelector("[data-iface='wwan0']"));
      if (btn) btn.click();
      const hiddenAgain = !grid || !grid.querySelector("[data-iface='wwan0']");
      return { hiddenInRail, hiddenInGrid, shownAfterClick, hiddenAgain };
    })()`);
    assert(
      inactiveCheck.hiddenInRail &&
        inactiveCheck.hiddenInGrid &&
        inactiveCheck.shownAfterClick &&
        inactiveCheck.hiddenAgain,
      `Inactive port hiding/toggle check failed: ${JSON.stringify(inactiveCheck)}`
    );

    // Toggle Disable then Enable on wlan0
    await cdp.eval(`(() => {
      const p = document.getElementById("panel-wans");
      const btn = p.querySelector("button[data-iface='wlan0'][data-action='disable']");
      if (btn) btn.click();
    })()`);
    await waitFor(async () => {
      const r = await (await fetch(`${baseUrl}/api/v1/interfaces/wlan0`)).json();
      return r.enabled === false;
    }, 4000, 80, "wlan0 disabled via panel-wans");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const p = document.getElementById("panel-wans");
          const btn = p.querySelector("button[data-iface='wlan0'][data-action='enable']");
          const row = p.querySelector(".wan-matrix-item[data-iface='wlan0'] .wan-matrix-row");
          const rowTxt = row ? row.textContent : "";
          return Boolean(btn && !btn.disabled && rowTxt.includes("Paused") && !rowTxt.includes("DISABLED_BY_USER"));
        })()`),
      4000,
      40,
      "wlan0 enable button and Paused status ready"
    );

    await cdp.eval(`(() => {
      const p = document.getElementById("panel-wans");
      const btn = p.querySelector("button[data-iface='wlan0'][data-action='enable']");
      if (btn) btn.click();
    })()`);
    await waitFor(async () => {
      const r = await (await fetch(`${baseUrl}/api/v1/interfaces/wlan0`)).json();
      return r.enabled === true;
    }, 4000, 80, "wlan0 re-enabled via panel-wans");

    // Expand Addressing/Traffic/Policy for enp0s20f0u2, verify Technical Network Details disclosure, and Save policy
    const policyExpanded = await cdp.eval(`(() => {
      const p = document.getElementById("panel-wans");
      const item = p.querySelector("[data-iface='enp0s20f0u2']");
      if (!item) return { ok: false, reason: "missing enp0s20f0u2" };
      const expandBtn = item.querySelector("button[aria-expanded]");
      if (!expandBtn) return { ok: false, reason: "missing expandBtn" };
      if (expandBtn.getAttribute("aria-expanded") !== "true") expandBtn.click();
      const det = item.querySelector(".wan-drawer details.adv-disclosure");
      if (!det) return { ok: false, reason: "missing Technical Network Details disclosure" };
      const collapsedByDefault = !det.open;
      const summary = det.querySelector("summary");
      if (summary) summary.click();
      else det.open = true;
      return {
        ok: collapsedByDefault && det.open === true,
        collapsedByDefault,
        openAfterClick: det.open,
      };
    })()`);
    assert(
      policyExpanded.ok,
      `WAN drawer / Technical Network Details disclosure check failed for enp0s20f0u2: ${JSON.stringify(policyExpanded)}`
    );
    await sleep(150);
    const hasBlockLatency = await cdp.eval(`(() => {
      const txt = document.getElementById("panel-wans").textContent || "";
      return txt.toLowerCase().includes("block latency") && txt.includes("74") && !/\\b(?:bit|kbit|Mbit|Gbit|KB)\\/s\\b/.test(txt);
    })()`);
    assert(hasBlockLatency, "WAN detail drawer missing block latency metric or uses inconsistent speed units");
    const savedBtnClicked = await cdp.eval(`(() => {
      const p = document.getElementById("panel-wans");
      const container = p.querySelector("[data-iface='enp0s20f0u2']");
      if (!container) return false;
      const costInp = [...container.querySelectorAll("input")].find(i => /cost/i.test(i.name + " " + i.id + " " + (i.dataset.field || "") + " " + (i.closest(".field, label")?.textContent || "")));
      if (!costInp) return false;
      costInp.value = "2.5";
      costInp.dispatchEvent(new Event("input", { bubbles: true }));
      costInp.dispatchEvent(new Event("change", { bubbles: true }));
      const saveBtn = [...container.querySelectorAll("button")].find(b => /save policy/i.test(b.textContent));
      if (!saveBtn) return false;
      saveBtn.click();
      return true;
    })()`);
    assert(savedBtnClicked, "Could not locate policy inputs / Save policy button in panel-wans");
    await waitFor(async () => {
      const r = await (await fetch(`${baseUrl}/api/v1/interfaces/enp0s20f0u2`)).json();
      return Math.abs(r.cost_weight - 2.5) < 0.01;
    }, 4000, 80, "WAN Save policy POST persistence");
    log("WAN Interfaces view (toggle + detail drawer + Save policy) verified");

    // 9. Settings & Optional MPTCP (#panel-settings & #settings-modal)
    await selectNavTab(cdp, "settings");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const p = document.getElementById("panel-settings");
          return p && getComputedStyle(p).display !== "none" && !p.hidden;
        })()`),
      3000,
      60,
      "panel-settings visible"
    );
    if (opts.screenshotDir) {
      await setTheme(cdp, "dark");
      await cdp.eval(`window.scrollTo(0, 0)`);
      await sleep(160);
      await capturePng(cdp, path.join(screenshotDir, "settings-1440-dark.png"));
    }
    // Verify #mptcp-disclosure is collapsed by default, then open it before interacting with MPTCP controls
    const mptcpDisclosureCheck = await cdp.eval(`(() => {
      const det = document.getElementById("mptcp-disclosure");
      if (!det) return { ok: false, reason: "missing #mptcp-disclosure" };
      const collapsedByDefault = !det.open;
      const summary = det.querySelector("summary");
      if (summary) summary.click();
      else det.open = true;
      return {
        ok: collapsedByDefault && det.open === true,
        collapsedByDefault,
        openAfterClick: det.open,
      };
    })()`);
    assert(
      mptcpDisclosureCheck.ok,
      `#mptcp-disclosure default-collapsed/open check failed: ${JSON.stringify(mptcpDisclosureCheck)}`
    );
    // Verify unsaved #mptcp-enabled checkbox state is preserved across live WS ticks (>1200ms)
    const mptcpDirtyState = await cdp.eval(`(() => {
      const cb = document.getElementById("mptcp-enabled");
      if (!cb) return null;
      const before = cb.checked;
      cb.click();
      return { before, expected: !before };
    })()`);
    assert(mptcpDirtyState !== null, "Could not find #mptcp-enabled checkbox");
    await sleep(1300);
    const mptcpAfterTick = await cdp.eval(`document.getElementById("mptcp-enabled")?.checked`);
    assert(
      mptcpAfterTick === mptcpDirtyState.expected,
      `Unsaved #mptcp-enabled checkbox was clobbered across WS ticks (expected ${mptcpDirtyState.expected}, got ${mptcpAfterTick})`
    );
    // Restore #mptcp-enabled before explicit MPTCP host save
    await cdp.eval(`(() => {
      const cb = document.getElementById("mptcp-enabled");
      if (cb && cb.checked !== ${JSON.stringify(mptcpDirtyState.before)}) cb.click();
    })()`);

    // Verify Optional Advanced Feature MPTCP framing, new settings toggles, and Run Setup Wizard button
    const mptcpFramingOk = await cdp.eval(`(() => {
      const p = document.getElementById("panel-settings");
      const badge = document.getElementById("mptcp-optional-badge");
      const note = document.getElementById("mptcp-optional-note");
      return Boolean(
        p &&
        badge && badge.textContent.includes("Optional Advanced Feature") &&
        note && note.textContent.toLowerCase().includes("without mptcp")
      );
    })()`);
    assert(mptcpFramingOk, "Missing Optional Advanced Feature badge or explanatory note on MPTCP panel");

    const settingsSaved = await cdp.eval(`(() => {
      const p = document.getElementById("panel-settings");
      const maxConn = p.querySelector("#tab-max-conn") || [...p.querySelectorAll("input")].find(i => /max[-_]conn(?!.*item)/i.test(i.name + " " + i.id + " " + (i.closest(".field, label")?.textContent || "")));
      if (!maxConn) return false;
      maxConn.value = "310";
      maxConn.dispatchEvent(new Event("input", { bubbles: true }));
      maxConn.dispatchEvent(new Event("change", { bubbles: true }));
      const natpmp = document.getElementById("tab-enable-natpmp");
      if (natpmp && !natpmp.checked) natpmp.click();
      const tray = document.getElementById("tab-enable-tray");
      if (tray && tray.checked) tray.click();
      const saveBt = p.querySelector("#btn-save-tab-settings") || [...p.querySelectorAll("button")].find(b => /save settings/i.test(b.textContent));
      if (!saveBt) return false;
      saveBt.click();
      return true;
    })()`);
    assert(settingsSaved, "Could not find Save button in #panel-settings");
    await waitFor(async () => {
      const r = await (await fetch(`${baseUrl}/api/v1/settings`)).json();
      const trayOk = r.ui ? (r.ui.enable_tray === false) : true;
      return r.max_connections === 310 && r.enable_natpmp === true && trayOk;
    }, 4000, 80, "POST /api/v1/settings persistence");

    // Verify Run Setup Wizard button re-opens onboarding modal and Skip closes it
    await clickBySelector(cdp, "#btn-run-setup-wizard");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const m = document.getElementById("onboarding-modal");
          return Boolean(m && !m.classList.contains("hidden") && getComputedStyle(m).display !== "none");
        })()`),
      3000,
      60,
      "Run Setup Wizard re-opens #onboarding-modal"
    );
    await clickBySelector(cdp, "#btn-onboarding-skip");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const m = document.getElementById("onboarding-modal");
          return Boolean(m && (m.classList.contains("hidden") || getComputedStyle(m).display === "none"));
        })()`),
      3000,
      60,
      "#onboarding-modal closed after skip"
    );

    const mptcpSaved = await cdp.eval(`(() => {
      const p = document.getElementById("panel-settings");
      const det = document.getElementById("mptcp-disclosure");
      if (det && !det.open) {
        const sum = det.querySelector("summary");
        if (sum) sum.click();
        else det.open = true;
      }
      const hostInp = p.querySelector("#mptcp-vps-host") || [...p.querySelectorAll("input")].find(i => /vps[-_ ]?host/i.test(i.name + " " + i.id + " " + (i.closest(".field, label")?.textContent || "")));
      if (!hostInp) return false;
      hostInp.value = "198.51.100.55";
      hostInp.dispatchEvent(new Event("input", { bubbles: true }));
      hostInp.dispatchEvent(new Event("change", { bubbles: true }));
      const mptcpSave = p.querySelector("#btn-save-mptcp") || [...p.querySelectorAll("button")].find(b => /save mptcp/i.test(b.textContent));
      if (!mptcpSave) return false;
      mptcpSave.click();
      return true;
    })()`);
    assert(mptcpSaved, "Could not find MPTCP save button in #panel-settings");
    await waitFor(async () => {
      const r = await (await fetch(`${baseUrl}/api/v1/mptcp`)).json();
      return r.vps_host === "198.51.100.55";
    }, 4000, 80, "POST /api/v1/mptcp persistence");

    // Regression: Nested modal Escape focus stack (#btn-open-settings-modal -> #settings-modal -> #btn-browse-mod-save-dir -> #dir-picker-modal) + '/' shortcut guard
    await cdp.eval(`document.getElementById("btn-open-settings-modal")?.focus()`);
    await clickBySelector(cdp, "#btn-open-settings-modal");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const m = document.getElementById("settings-modal");
          return m && getComputedStyle(m).display !== "none" && !m.hidden;
        })()`),
      3000,
      50,
      "settings-modal open"
    );
    const slashBlockedInSettings = await cdp.eval(`(() => {
      const closeBtn = document.getElementById("btn-close-settings-modal");
      if (closeBtn) closeBtn.focus();
      document.activeElement?.dispatchEvent(new KeyboardEvent("keydown", { key: "/", bubbles: true }));
      return document.activeElement?.id !== "filter-query";
    })()`);
    assert(slashBlockedInSettings, "'/' shortcut stole focus to #filter-query while #settings-modal was open");

    await cdp.eval(`document.getElementById("btn-browse-mod-save-dir")?.focus()`);
    await clickBySelector(cdp, "#btn-browse-mod-save-dir");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const m = document.getElementById("dir-picker-modal");
          return m && getComputedStyle(m).display !== "none" && !m.classList.contains("hidden");
        })()`),
      4000,
      80,
      "nested dir-picker-modal open from settings-modal"
    );
    await cdp.eval(`document.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true }))`);
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const m = document.getElementById("dir-picker-modal");
          return !m || getComputedStyle(m).display === "none" || m.classList.contains("hidden");
        })()`),
      3000,
      50,
      "nested dir-picker-modal closed via Escape"
    );
    const focusAfterDirEsc = await cdp.eval(`document.activeElement?.id || ""`);
    assert(
      focusAfterDirEsc === "btn-browse-mod-save-dir",
      `Expected focus restored to #btn-browse-mod-save-dir after dir-picker Escape, got '${focusAfterDirEsc}'`
    );

    await cdp.eval(`document.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true }))`);
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const m = document.getElementById("settings-modal");
          return !m || getComputedStyle(m).display === "none" || m.hidden;
        })()`),
      3000,
      50,
      "settings-modal closed via Escape"
    );
    const focusAfterSettingsEsc = await cdp.eval(`document.activeElement?.id || ""`);
    assert(
      focusAfterSettingsEsc === "btn-open-settings-modal",
      `Expected focus restored to #btn-open-settings-modal after settings-modal Escape, got '${focusAfterSettingsEsc}'`
    );
    log("Settings & MPTCP verified");

    // 10. Log view (#panel-alerts)
    await selectNavTab(cdp, "log|alerts");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const p = document.getElementById("panel-alerts");
          return p && getComputedStyle(p).display !== "none" && !p.hidden && p.textContent.includes("ANTILEAK_DROP");
        })()`),
      3000,
      60,
      "panel-alerts visible with alerts"
    );
    await cdp.eval(`(() => {
      const p = document.getElementById("panel-alerts");
      const selects = [...p.querySelectorAll("select")];
      if (selects[0]) {
        selects[0].value = "CRITICAL";
        selects[0].dispatchEvent(new Event("change", { bubbles: true }));
      }
    })()`);
    await sleep(100);
    await cdp.eval(`(() => {
      const p = document.getElementById("panel-alerts");
      const selects = [...p.querySelectorAll("select")];
      if (selects[0]) {
        selects[0].value = "ALL";
        selects[0].dispatchEvent(new Event("change", { bubbles: true }));
      }
    })()`);
    log("Log view verified");

    // 11. Diagnostics view (#panel-diagnostics)
    await selectNavTab(cdp, "diagnostics");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const p = document.getElementById("panel-diagnostics");
          return p && getComputedStyle(p).display !== "none" && !p.hidden;
        })()`),
      3000,
      60,
      "panel-diagnostics visible"
    );
    await cdp.eval(`(() => {
      const p = document.getElementById("panel-diagnostics");
      const btn = [...p.querySelectorAll("button")].find(b => /collect|snapshot|refresh/i.test(b.textContent));
      if (btn) btn.click();
    })()`);
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const txt = document.getElementById("panel-diagnostics").textContent;
          return txt.includes("2.1.3.0") && txt.includes("nftables-mock") && txt.includes("198.51.100.250") &&
            txt.includes("PBR") && txt.includes("MPTCP") && txt.includes("SHA-1") && txt.includes("SHA-256");
        })()`),
      4000,
      80,
      "diagnostics snapshot rendered with kernel/PBR/MPTCP/SHA details"
    );
    log("Diagnostics view verified");

    // 12. Responsive Layout Geometry & Zero-Clipping checks across 6 viewports in Dark & Light
    const responsiveViewports = [
      [1440, 900],
      [1280, 800],
      [1024, 768],
      [960, 720],
      [768, 1024],
      [390, 844],
    ];
    for (const [w, h] of responsiveViewports) {
      for (const theme of ["dark", "light"]) {
        const rep = await checkLayoutGeometry(cdp, w, h, theme, opts.screenshotDir ? screenshotDir : "");
        log(`Layout check OK at ${w}x${h} (${theme}): svgs=${rep.largeSvgCount}, wans=${rep.wanControlCount}, hdrH=${rep.headerMainHeight}`);
      }
    }
    await setViewport(cdp, 1440, 900);
    await setTheme(cdp, "dark");

    // 13. Demo Mode removal, ?demo=1 inertness, and offline-banner verification
    const demoElements = await cdp.eval(`(() => {
      const headerDemoBtns = [...document.querySelectorAll("header button")].filter(b =>
        /demo/i.test((b.textContent || "") + " " + (b.id || ""))
      );
      return {
        btnDemoToggle: Boolean(document.getElementById("btn-demo-toggle")),
        demoBanner: Boolean(document.getElementById("demo-banner")),
        btnExitDemo: Boolean(document.getElementById("btn-exit-demo")),
        btnOfflineDemo: Boolean(document.getElementById("btn-offline-demo")),
        headerDemoBtnCount: headerDemoBtns.length,
      };
    })()`);
    assert(
      !demoElements.btnDemoToggle &&
        !demoElements.demoBanner &&
        !demoElements.btnExitDemo &&
        !demoElements.btnOfflineDemo &&
        demoElements.headerDemoBtnCount === 0,
      `Demo UI controls/banners must be removed from DOM: ${JSON.stringify(demoElements)}`
    );

    // Navigating to /?demo=1 must load live daemon telemetry without fake demo data
    await cdp.send("Page.navigate", { url: `${baseUrl}/?demo=1` });
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const wsTxt = (document.getElementById("ws-status-text")?.textContent || "").trim();
          const dl = (document.getElementById("kpi-dl-rate")?.textContent || "").trim();
          const rows = document.querySelectorAll("#panel-torrents tbody tr, #panel-torrents [data-torrent-id]");
          return /^Protected\\s*·\\s*\\d+\\s*Connections?\\s*Active/.test(wsTxt) && dl !== "" && dl !== "—" && rows.length > 0;
        })()`),
      8000,
      100,
      "/?demo=1 live telemetry hydration"
    );
    await sleep(600);
    const urlDemoCheck = await cdp.eval(`(() => {
      const wsTxt = (document.getElementById("ws-status-text")?.textContent || "").trim();
      const off = document.getElementById("offline-banner");
      const torrentsTxt = document.getElementById("panel-torrents")?.textContent || "";
      const wansTxt = document.getElementById("panel-wans")?.textContent || "";
      const bodyTxt = document.body?.textContent || "";
      const rows = document.querySelectorAll("#panel-torrents tbody tr, #panel-torrents [data-torrent-id]");
      const fakeMarkers = [
        "enwiki-20261101",
        "sintel-4k-open-movie.mkv",
        "kali-linux-2026.4",
        "freebsd-14.2-RELEASE",
        "enx00e04c681a2b",
      ];
      return {
        wsTxt,
        btnDemoToggle: Boolean(document.getElementById("btn-demo-toggle")),
        demoBanner: Boolean(document.getElementById("demo-banner")),
        btnOfflineDemo: Boolean(document.getElementById("btn-offline-demo")),
        offlineHidden: Boolean(!off || off.classList.contains("hidden") || getComputedStyle(off).display === "none"),
        rowCount: rows.length,
        hasLiveArch: torrentsTxt.includes("archlinux-2026.12.01-x86_64.iso"),
        hasDemoDataBannerText: bodyTxt.includes("DEMO DATA"),
        hasFakeMarkers: fakeMarkers.some(m => torrentsTxt.includes(m) || wansTxt.includes(m)),
      };
    })()`);
    assert(
      /^Protected\s*·\s*\d+\s*Connections?\s*Active/.test(urlDemoCheck.wsTxt) &&
        !/^LIVE/.test(urlDemoCheck.wsTxt) &&
        !urlDemoCheck.btnDemoToggle &&
        !urlDemoCheck.demoBanner &&
        !urlDemoCheck.btnOfflineDemo &&
        urlDemoCheck.offlineHidden &&
        !urlDemoCheck.hasDemoDataBannerText &&
        !urlDemoCheck.hasFakeMarkers,
      `/?demo=1 must stay in live mode with zero fake demo state: ${JSON.stringify(urlDemoCheck)}`
    );
    if (!opts.url) {
      assert(
        urlDemoCheck.rowCount === 6 && urlDemoCheck.hasLiveArch,
        `/?demo=1 expected 6 live harness torrents, got: ${JSON.stringify(urlDemoCheck)}`
      );
    }

    // Offline-state verification: fail /api/v1/* requests on a fresh load and verify #offline-banner shows without #btn-offline-demo
    let interceptOffline = true;
    cdp.on("Fetch.requestPaused", async (params) => {
      if (!interceptOffline) {
        try {
          await cdp.send("Fetch.continueRequest", { requestId: params.requestId });
        } catch {
          // ignore
        }
        return;
      }
      try {
        await cdp.send("Fetch.failRequest", {
          requestId: params.requestId,
          errorReason: "ConnectionRefused",
        });
      } catch {
        // ignore if page navigated/closed
      }
    });
    try {
      await cdp.send("Fetch.enable", {
        patterns: [{ urlPattern: "*/api/v1/*" }],
      });
      await cdp.send("Page.navigate", { url: `${baseUrl}/` });
      await waitFor(
        async () =>
          await cdp.eval(`(() => {
            const off = document.getElementById("offline-banner");
            return Boolean(off && !off.classList.contains("hidden") && getComputedStyle(off).display !== "none");
          })()`),
        6000,
        80,
        "#offline-banner visible when API unreachable"
      );
      const offlineState = await cdp.eval(`(() => {
        const off = document.getElementById("offline-banner");
        const demoBtn = document.getElementById("btn-offline-demo");
        return {
          offlineVisible: Boolean(off && !off.classList.contains("hidden") && getComputedStyle(off).display !== "none"),
          offlineText: (off?.textContent || "").trim(),
          hasBtnOfflineDemo: Boolean(demoBtn),
          hasDemoBanner: Boolean(document.getElementById("demo-banner")),
        };
      })()`);
      assert(
        offlineState.offlineVisible &&
          !offlineState.hasBtnOfflineDemo &&
          !offlineState.hasDemoBanner &&
          offlineState.offlineText.includes("OFFLINE"),
        `Offline state check failed: ${JSON.stringify(offlineState)}`
      );
    } finally {
      interceptOffline = false;
      try {
        await cdp.send("Fetch.disable");
      } catch {
        // ignore
      }
    }

    // Restore live connection and verify #offline-banner clears
    await cdp.send("Page.navigate", { url: `${baseUrl}/` });
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const wsTxt = (document.getElementById("ws-status-text")?.textContent || "").trim();
          const off = document.getElementById("offline-banner");
          const offHidden = !off || off.classList.contains("hidden") || getComputedStyle(off).display === "none";
          return /^Protected\\s*·\\s*\\d+\\s*Connections?\\s*Active/.test(wsTxt) && offHidden;
        })()`),
      6000,
      100,
      "live recovery clears #offline-banner"
    );
    log("Demo removal, ?demo=1 inertness, and offline-banner state verified");

    // Folder browser modal verification from Settings -> Browse...
    await selectNavTab(cdp, "settings");
    await clickBySelector(cdp, "#btn-browse-tab-save-dir");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const m = document.getElementById("dir-picker-modal");
          const p = (document.getElementById("dir-current-path")?.textContent || "").trim();
          const sc = document.querySelectorAll("#dir-shortcuts .dir-item-btn").length;
          return Boolean(m && !m.classList.contains("hidden") && p.startsWith("/") && sc >= 1);
        })()`),
      4000,
      80,
      "#dir-picker-modal opens with current path and shortcuts"
    );
    await clickBySelector(cdp, "#btn-dir-select");
    await waitFor(
      async () =>
        await cdp.eval(`(() => {
          const m = document.getElementById("dir-picker-modal");
          const inp = document.getElementById("tab-save-dir");
          return Boolean(m && m.classList.contains("hidden") && inp && inp.value.startsWith("/"));
        })()`),
      3000,
      60,
      "#dir-picker-modal populates #tab-save-dir and closes"
    );
    await selectNavTab(cdp, "downloads|torrents");
    log("Folder browser modal verified");

    assert(
      consoleErrors.length === 0,
      `Browser console errors observed: ${consoleErrors.join(" | ")}`
    );
    assert(
      pageErrors.length === 0,
      `Uncaught page exceptions observed: ${pageErrors.join(" | ")}`
    );

    if (opts.runSpaCheck) {
      await runSpaE2eScript(baseUrl, log);
    }

    // 14. Additional M5 UX checks against dedicated harness modes (zero-WAN, disk-full, auth+CSRF, graceful quit)
    if (!opts.url) {
      const harnessPath = resolveHarnessPath(opts.harness);

      // 14a. Zero-WAN + Disk-Full banners
      const zeroHarness = await startHarness(harnessPath, log, [
        "--onboarding-completed",
        "--zero-wans",
        "--disk-status",
        "full",
      ]);
      try {
        await cdp.send("Page.navigate", { url: `${zeroHarness.url}/` });
        await waitFor(
          async () =>
            await cdp.eval(`(() => {
              const allDown = document.getElementById("all-down-banner");
              const disk = document.getElementById("disk-banner");
              const diskKpi = (document.getElementById("kpi-disk-free")?.textContent || "").trim();
              const diskSub = (document.getElementById("kpi-disk-sub")?.textContent || "").trim();
              return Boolean(
                allDown && !allDown.classList.contains("hidden") &&
                allDown.textContent.includes("No WAN interfaces detected") &&
                disk && !disk.classList.contains("hidden") &&
                disk.classList.contains("banner-danger") &&
                diskKpi !== "" && diskKpi !== "--" &&
                diskSub.toLowerCase().includes("disk full")
              );
            })()`),
          6000,
          100,
          "zero-WAN and disk-full banners and Free Disk Space KPI visible"
        );
        log("Zero-WAN and disk-full banners verified");
      } finally {
        await stopChild(zeroHarness.child, true);
      }

      // 14b. Auth login modal, CSRF token enforcement, Sign Out, and Graceful Quit
      const authTok = "browser-auth-token-0123456789abcdef";
      const authHarness = await startHarness(harnessPath, log, [
        "--onboarding-completed",
        "--auth-token",
        authTok,
      ]);
      try {
        await cdp.send("Page.navigate", { url: `${authHarness.url}/` });
        await waitFor(
          async () =>
            await cdp.eval(`(() => {
              const m = document.getElementById("auth-login-modal");
              return Boolean(m && !m.classList.contains("hidden") && getComputedStyle(m).display !== "none");
            })()`),
          6000,
          80,
          "#auth-login-modal visible when auth required"
        );
        const authLockedTitle = await cdp.eval(`document.title`);
        assert(
          authLockedTitle === "JumpUp",
          `Expected document.title === 'JumpUp' when unauthenticated, got '${authLockedTitle}'`
        );

        // Wrong token displays humanized error
        await cdp.eval(`(() => {
          const inp = document.getElementById("auth-token-input");
          inp.value = "wrong-token";
          document.getElementById("btn-auth-login").click();
        })()`);
        await waitFor(
          async () =>
            await cdp.eval(`(() => {
              const e = document.getElementById("auth-login-error");
              return Boolean(e && !e.classList.contains("hidden") && e.textContent.trim().length > 0);
            })()`),
          4000,
          60,
          "auth login error displayed for invalid token"
        );

        // Valid token signs in, establishes WS + CSRF, and enables mutating settings save
        await cdp.eval(`(() => {
          const inp = document.getElementById("auth-token-input");
          inp.value = ${JSON.stringify(authTok)};
          document.getElementById("btn-auth-login").click();
        })()`);
        await waitFor(
          async () =>
            await cdp.eval(`(() => {
              const m = document.getElementById("auth-login-modal");
              const wsTxt = (document.getElementById("ws-status-text")?.textContent || "").trim();
              const logoutBtn = document.getElementById("btn-auth-logout");
              return Boolean(
                m && (m.classList.contains("hidden") || getComputedStyle(m).display === "none") &&
                /^Protected\\s*·\\s*\\d+\\s*Connections?\\s*Active/.test(wsTxt) &&
                logoutBtn && !logoutBtn.classList.contains("hidden")
              );
            })()`),
          6000,
          80,
          "authenticated dashboard + Protected WS + logout button"
        );

        // Sign Out returns to #auth-login-modal, then sign back in
        await clickBySelector(cdp, "#btn-auth-logout");
        await waitFor(
          async () =>
            await cdp.eval(`(() => {
              const m = document.getElementById("auth-login-modal");
              return Boolean(m && !m.classList.contains("hidden") && getComputedStyle(m).display !== "none");
            })()`),
          4000,
          60,
          "#auth-login-modal re-opened after Sign Out"
        );
        await cdp.eval(`(() => {
          const inp = document.getElementById("auth-token-input");
          inp.value = ${JSON.stringify(authTok)};
          document.getElementById("btn-auth-login").click();
        })()`);
        await waitFor(
          async () =>
            await cdp.eval(`(() => {
              const m = document.getElementById("auth-login-modal");
              return Boolean(m && (m.classList.contains("hidden") || getComputedStyle(m).display === "none"));
            })()`),
          4000,
          60,
          "re-authenticated after Sign Out"
        );

        // Verify idle document.title === "JumpUp" when all transfers are paused
        await clickBySelector(cdp, "#btn-pause-all");
        await waitFor(
          async () =>
            await cdp.eval(`(() => {
              const dl = (document.getElementById("kpi-dl-rate")?.textContent || "").trim();
              const ul = (document.getElementById("kpi-ul-rate")?.textContent || "").trim();
              return dl === "0 B/s" && ul === "0 B/s" && document.title === "JumpUp";
            })()`),
          4000,
          80,
          "idle document.title === 'JumpUp' after pausing all transfers"
        );

        // Graceful quit from Settings -> #btn-quit-daemon -> #btn-confirm-quit
        await selectNavTab(cdp, "settings");
        await clickBySelector(cdp, "#btn-quit-daemon");
        await waitFor(
          async () =>
            await cdp.eval(`(() => {
              const m = document.getElementById("confirm-quit-modal");
              return Boolean(m && !m.classList.contains("hidden") && getComputedStyle(m).display !== "none");
            })()`),
          3000,
          50,
          "#confirm-quit-modal open"
        );
        await clickBySelector(cdp, "#btn-confirm-quit");
        await waitFor(
          async () =>
            await cdp.eval(`(() => {
              const off = document.getElementById("offline-banner");
              return Boolean(off && !off.classList.contains("hidden") && off.textContent.includes("JumpUp daemon stopped safely."));
            })()`),
          4000,
          80,
          "graceful daemon shutdown banner"
        );
        await Promise.race([
          new Promise((resolve) => authHarness.child.once("exit", resolve)),
          sleep(3000),
        ]);
        assert(authHarness.child.exitCode === 0, `Expected authHarness exitCode=0 after shutdown, got ${authHarness.child.exitCode}`);
        log("Auth modal, CSRF, Sign Out, and graceful quit verified");
      } finally {
        await stopChild(authHarness.child, true);
      }
    }

    assert(
      consoleErrors.length === 0,
      `Browser console errors observed after M5 checks: ${consoleErrors.join(" | ")}`
    );
    assert(
      pageErrors.length === 0,
      `Uncaught page exceptions observed after M5 checks: ${pageErrors.join(" | ")}`
    );

    process.stdout.write(
      JSON.stringify({
        ok: true,
        url: baseUrl,
        screenshot_dir: screenshotDir,
        screenshots: [
          "mission-control-dark.png",
          "mission-control-light.png",
          "inspector-dark.png",
          "inspector-light.png",
          "wans-dark.png",
          "wans-light.png",
          "settings-1440-dark.png",
          "add-modal-1440-dark.png",
          "downloads-960-dark.png",
          "connections-960-dark.png",
          "downloads-390-dark.png",
          "connections-390-dark.png",
        ],
        console_errors: 0,
        page_errors: 0,
        spa_e2e_check: opts.runSpaCheck ? "passed" : "not-run (pass --run-spa-check)",
      }) + "\n"
    );
  } finally {
    if (cdp) {
      await cdp.close();
    }
    await stopChild(braveProc, false);
    await stopChild(harnessProc, true);
    fs.rmSync(braveProfileDir, { recursive: true, force: true });
    if (ownedTempDir) {
      // Preserve temp dir only if caller didn't pass --screenshot-dir? Clean up auto-temp dir.
      fs.rmSync(ownedTempDir, { recursive: true, force: true });
    }
  }
}

main().catch((err) => {
  process.stderr.write(`[verify_dashboard_browser:error] ${err && err.stack ? err.stack : String(err)}\n`);
  process.exit(1);
});
