(() => {
  "use strict";

  const prefersReducedMotion = () =>
    window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches;

  const announcer = document.getElementById("a11y-announcer");
  function announce(msg) {
    if (!announcer) return;
    announcer.textContent = "";
    window.setTimeout(() => {
      announcer.textContent = msg;
    }, 20);
  }

  /* -------------------------------------------------------------------------
   * Official v0.1.0 SHA256SUMS Manifest (matches GitHub Releases v0.1.0)
   * ---------------------------------------------------------------------- */
  const RELEASE_ARTIFACTS = [
    { filename: "jumpup-0.1.0-1-x86_64.pkg.tar.zst", platform: "Linux (Arch x86_64 · GA)", sha256: "feb62f24609a8c505126ea520f0b1a13d51bba0d3353ae634f24f0f76847f89a" },
    { filename: "jumpup_0.1.0-1_amd64.deb", platform: "Linux (Debian/Ubuntu amd64 · GA)", sha256: "8f4e61d5ce3c99db1aab80b4fd0c000aeb16bd114b52c1b8e08f15737e778b14" },
    { filename: "jumpup-0.1.0-1.fc45.x86_64.rpm", platform: "Linux (Fedora x86_64 · GA)", sha256: "4c763d7498765fd820ebb5ded714eec17a366b2e76f59785ce38c4ab8f3251d4" },
    { filename: "JumpUp-0.1.0-x86_64.AppImage", platform: "Linux (AppImage x86_64 · GA)", sha256: "1224eb5bf9caf9c6c97bed42f6b3b1ecec53d843de0413358c07a9f80bb6d060" },
    { filename: "jumpup-0.1.0-linux-x86_64.tar.xz", platform: "Linux (Portable tar.xz · GA)", sha256: "88c22d453db0bc3e11a5c08803109d91c67207db654d077187be7b00fcbc6090" },
    { filename: "jumpup-0.1.0-windows-AMD64.exe", platform: "Windows (AMD64 NSIS · Beta)", sha256: "4337fd3682d28258e15918548fd0d5ff6212f2aa0c5776f200870914f1de54fe" },
    { filename: "jumpup-0.1.0-windows-AMD64.zip", platform: "Windows (AMD64 Portable · Beta)", sha256: "fc3ce3c0ee0e8abce97f31049d90a9e19e2302594a425ead6e10a9112ab5f5aa" },
    { filename: "jumpup-0.1.0-macos-arm64.dmg", platform: "macOS (arm64 DMG · Beta)", sha256: "994ec342414b17fa9aec05a76f2ed880060bfe3a7f10759ae60e5a1bb1f2c272" },
    { filename: "jumpup-0.1.0-macos-arm64.tar.gz", platform: "macOS (arm64 Tarball · Beta)", sha256: "0b4b2fd09ecfebe920db57e1b0493ab72087ef863bfe2233ebe86f55de5ed1e7" },
  ];

  /* -------------------------------------------------------------------------
   * 1. Full-Bleed Kinetic Multi-WAN Hero Canvas (Lusion-Inspired Ribbons)
   * ---------------------------------------------------------------------- */
  const heroCanvas = document.getElementById("hero-flow-canvas");
  let heroPointerX = 0;
  let heroPointerY = 0;
  let heroScrollRatio = 0;

  if (heroCanvas && heroCanvas.getContext) {
    const ctx = heroCanvas.getContext("2d");
    const LANES = [
      { yStart: 0.16, yEnd: 0.84, color: "#0052ff", glow: "rgba(0, 82, 255, 0.35)", speed: 0.22, offset: 0.0 },
      { yStart: 0.36, yEnd: 0.64, color: "#ff6b4a", glow: "rgba(255, 107, 74, 0.32)", speed: 0.18, offset: 0.28 },
      { yStart: 0.64, yEnd: 0.36, color: "#16c784", glow: "rgba(22, 199, 132, 0.32)", speed: 0.24, offset: 0.56 },
      { yStart: 0.84, yEnd: 0.16, color: "#a78bfa", glow: "rgba(167, 139, 250, 0.32)", speed: 0.16, offset: 0.81 },
    ];

    let width = 0;
    let height = 0;
    let rafId = null;

    function resizeCanvas() {
      const rect = heroCanvas.parentElement ? heroCanvas.parentElement.getBoundingClientRect() : { width: window.innerWidth, height: window.innerHeight };
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      width = Math.max(320, Math.round(rect.width));
      height = Math.max(320, Math.round(rect.height));
      heroCanvas.width = Math.round(width * dpr);
      heroCanvas.height = Math.round(height * dpr);
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    }

    function cubicPt(t, p0, p1, p2, p3) {
      const u = 1 - t;
      return u * u * u * p0 + 3 * u * u * t * p1 + 3 * u * t * t * p2 + t * t * t * p3;
    }

    function drawFrame(nowMs) {
      const tSec = nowMs * 0.001;
      ctx.clearRect(0, 0, width, height);

      const cx = width * 0.5 + heroPointerX * 26;
      const cy = height * 0.5 + heroPointerY * 18 - heroScrollRatio * 48;
      const swayAmp = prefersReducedMotion() ? 0 : 28;

      LANES.forEach((lane, idx) => {
        const wave = Math.sin(tSec * 0.55 + idx * 1.45) * swayAmp;
        const p0x = -40;
        const p0y = height * lane.yStart + wave * 0.6;
        const p1x = width * 0.28;
        const p1y = height * lane.yStart + wave + (idx % 2 === 0 ? 40 : -40);
        const p2x = width * 0.72;
        const p2y = height * lane.yEnd - wave + (idx % 2 === 0 ? -40 : 40);
        const p3x = width + 40;
        const p3y = height * lane.yEnd - wave * 0.6;

        // Soft glowing ribbon pass
        ctx.save();
        ctx.beginPath();
        ctx.moveTo(p0x, p0y);
        ctx.bezierCurveTo(p1x, p1y, p2x, p2y, p3x, p3y);
        ctx.strokeStyle = lane.glow;
        ctx.lineWidth = 10;
        ctx.lineCap = "round";
        ctx.stroke();

        // Crisp core fiber
        ctx.beginPath();
        ctx.moveTo(p0x, p0y);
        ctx.bezierCurveTo(p1x, p1y, p2x, p2y, p3x, p3y);
        ctx.strokeStyle = lane.color;
        ctx.lineWidth = 2;
        ctx.globalAlpha = 0.85;
        ctx.stroke();

        // Secondary convergence pass toward center engine node
        ctx.beginPath();
        ctx.moveTo(p0x, p0y);
        ctx.quadraticCurveTo(width * 0.25, cy + (idx - 1.5) * 42, cx, cy);
        ctx.strokeStyle = lane.color;
        ctx.lineWidth = 1.2;
        ctx.globalAlpha = 0.28;
        ctx.stroke();

        // Animated light pulses along each ribbon
        if (!prefersReducedMotion()) {
          for (let k = 0; k < 2; k++) {
            const u = (tSec * lane.speed + lane.offset + k * 0.5) % 1;
            const px = cubicPt(u, p0x, p1x, p2x, p3x);
            const py = cubicPt(u, p0y, p1y, p2y, p3y);
            ctx.beginPath();
            ctx.arc(px, py, 4.2, 0, Math.PI * 2);
            ctx.fillStyle = "#ffffff";
            ctx.globalAlpha = 0.9;
            ctx.fill();

            ctx.beginPath();
            ctx.arc(px, py, 10, 0, Math.PI * 2);
            ctx.fillStyle = lane.glow;
            ctx.globalAlpha = 0.7;
            ctx.fill();
          }
        }
        ctx.restore();
      });

      // Subtle central focal ring where lanes intersect
      ctx.save();
      ctx.beginPath();
      ctx.arc(cx, cy, 46 + (prefersReducedMotion() ? 0 : Math.sin(tSec * 1.4) * 5), 0, Math.PI * 2);
      ctx.strokeStyle = "rgba(91, 155, 255, 0.35)";
      ctx.lineWidth = 1.5;
      ctx.stroke();
      ctx.restore();

      if (!prefersReducedMotion()) {
        rafId = window.requestAnimationFrame(drawFrame);
      }
    }

    resizeCanvas();
    drawFrame(0);

    window.addEventListener("resize", () => {
      resizeCanvas();
      if (prefersReducedMotion()) drawFrame(0);
    }, { passive: true });

    const heroSection = document.getElementById("hero");
    if (heroSection && !prefersReducedMotion()) {
      heroSection.addEventListener("pointermove", (e) => {
        const rect = heroSection.getBoundingClientRect();
        heroPointerX = ((e.clientX - rect.left) / Math.max(1, rect.width) - 0.5) * 2;
        heroPointerY = ((e.clientY - rect.top) / Math.max(1, rect.height) - 0.5) * 2;
      }, { passive: true });
    }

    document.addEventListener("visibilitychange", () => {
      if (document.hidden && rafId !== null) {
        window.cancelAnimationFrame(rafId);
        rafId = null;
      } else if (!document.hidden && !prefersReducedMotion() && rafId === null) {
        rafId = window.requestAnimationFrame(drawFrame);
      }
    });
  }

  /* -------------------------------------------------------------------------
   * 2. Theme Toggle (Dark Showcase Default / Light Paper Alternative)
   * ---------------------------------------------------------------------- */
  const themeToggle = document.getElementById("theme-toggle");
  const themeLabel = document.getElementById("theme-label");
  const footerLogoImg = document.getElementById("footer-logo-img");
  const rootEl = document.documentElement;

  function applyTheme(theme) {
    const next = theme === "light" ? "light" : "dark";
    rootEl.setAttribute("data-theme", next);
    if (footerLogoImg) {
      footerLogoImg.src = next === "light" ? "./assets/jumpup-logo-transparent.png" : "./assets/jumpup-logo.png";
    }
    if (themeToggle) {
      themeToggle.setAttribute("aria-pressed", String(next === "light"));
      themeToggle.setAttribute("aria-label", next === "light" ? "Switch to dark theme" : "Switch to light theme");
    }
    if (themeLabel) {
      themeLabel.textContent = next === "light" ? "Dark" : "Light";
    }
    try {
      window.localStorage.setItem("jumpup-website-theme", next);
    } catch (_) {
      // Ignore storage errors
    }
  }

  try {
    const saved = window.localStorage.getItem("jumpup-website-theme");
    applyTheme(saved === "light" || saved === "dark" ? saved : "dark");
  } catch (_) {
    applyTheme("dark");
  }

  function toggleTheme() {
    const next = rootEl.getAttribute("data-theme") === "light" ? "dark" : "light";
    applyTheme(next);
    announce(`Switched to ${next} theme`);
  }

  if (themeToggle) themeToggle.addEventListener("click", toggleTheme);

  /* -------------------------------------------------------------------------
   * 3. Scroll Progress, Hero Parallax & Non-Trapping Scroll Reveals
   * ---------------------------------------------------------------------- */
  const scrollProgress = document.getElementById("scroll-progress");
  const navLinks = Array.from(document.querySelectorAll(".primary-nav .nav-link"));

  function updateScroll() {
    const maxScroll = Math.max(1, document.documentElement.scrollHeight - window.innerHeight);
    const pct = Math.min(100, Math.max(0, (window.scrollY / maxScroll) * 100));
    if (scrollProgress) scrollProgress.style.width = `${pct.toFixed(1)}%`;
    heroScrollRatio = Math.min(1, Math.max(0, window.scrollY / Math.max(1, window.innerHeight)));
    if (window.scrollY < window.innerHeight * 0.45) {
      navLinks.forEach((link) => link.classList.remove("is-active"));
    }
  }

  window.addEventListener("scroll", updateScroll, { passive: true });
  updateScroll();

  if ("IntersectionObserver" in window && navLinks.length) {
    const sections = navLinks
      .map((a) => {
        const href = a.getAttribute("href") || "";
        return href.startsWith("#") ? document.getElementById(href.slice(1)) : null;
      })
      .filter(Boolean);

    const spy = new IntersectionObserver(
      (entries) => {
        const visible = entries.filter((e) => e.isIntersecting).sort((a, b) => a.boundingClientRect.top - b.boundingClientRect.top);
        if (!visible.length) return;
        const activeId = visible[0].target.id;
        navLinks.forEach((link) => {
          link.classList.toggle("is-active", link.getAttribute("href") === `#${activeId}`);
        });
      },
      { rootMargin: "-100px 0px -55% 0px", threshold: 0.01 }
    );
    sections.forEach((s) => spy.observe(s));
  }

  if ("IntersectionObserver" in window && !prefersReducedMotion()) {
    document.body.classList.add("js-motion");
    const reveals = Array.from(document.querySelectorAll(".reveal"));
    const revealObs = new IntersectionObserver(
      (entries, obs) => {
        entries.forEach((entry) => {
          if (entry.isIntersecting) {
            entry.target.classList.remove("is-waiting");
            entry.target.classList.add("is-visible");
            obs.unobserve(entry.target);
          }
        });
      },
      { threshold: 0.08, rootMargin: "0px 0px -40px 0px" }
    );
    reveals.forEach((el) => {
      const rect = el.getBoundingClientRect();
      if (rect.top < window.innerHeight * 0.96) {
        el.classList.add("is-visible");
      } else {
        el.classList.add("is-waiting");
        revealObs.observe(el);
      }
    });
  }

  /* -------------------------------------------------------------------------
   * 4. Mobile Navigation Drawer
   * ---------------------------------------------------------------------- */
  const mobileMenuBtn = document.getElementById("mobile-menu-btn");
  const mobileDrawer = document.getElementById("mobile-nav-drawer");

  function setMobileMenu(open) {
    if (!mobileMenuBtn || !mobileDrawer) return;
    mobileDrawer.hidden = !open;
    mobileMenuBtn.setAttribute("aria-expanded", String(open));
  }

  if (mobileMenuBtn && mobileDrawer) {
    mobileMenuBtn.addEventListener("click", () => {
      setMobileMenu(mobileMenuBtn.getAttribute("aria-expanded") !== "true");
    });
    mobileDrawer.querySelectorAll("a").forEach((link) => {
      link.addEventListener("click", () => setMobileMenu(false));
    });
    document.addEventListener("keydown", (event) => {
      if (event.key === "Escape" && mobileMenuBtn.getAttribute("aria-expanded") === "true") {
        setMobileMenu(false);
        mobileMenuBtn.focus();
      }
    });
  }

  /* -------------------------------------------------------------------------
   * 5. Accessible Tablists & OS Auto-Detection
   * ---------------------------------------------------------------------- */
  let currentDistro = "arch";
  let onDistroChangeCallback = null;

  function setupTablist(tabSelector, panelAttr, dataAttr, onSelect) {
    const tabs = Array.from(document.querySelectorAll(tabSelector));
    if (!tabs.length) return () => {};

    function activateTab(targetTab, focusTab) {
      tabs.forEach((tab) => {
        const selected = tab === targetTab;
        tab.setAttribute("aria-selected", String(selected));
        tab.setAttribute("tabindex", selected ? "0" : "-1");
        const panelId = tab.getAttribute(panelAttr);
        if (panelId) {
          const panel = document.getElementById(panelId);
          if (panel) panel.hidden = !selected;
        }
      });
      if (onSelect) onSelect(targetTab.dataset[dataAttr] || "");
      if (focusTab) targetTab.focus();
    }

    tabs.forEach((tab, index) => {
      tab.addEventListener("click", () => activateTab(tab, false));
      tab.addEventListener("keydown", (event) => {
        let nextIndex = null;
        if (event.key === "ArrowRight") nextIndex = (index + 1) % tabs.length;
        else if (event.key === "ArrowLeft") nextIndex = (index - 1 + tabs.length) % tabs.length;
        else if (event.key === "Home") nextIndex = 0;
        else if (event.key === "End") nextIndex = tabs.length - 1;
        if (nextIndex !== null) {
          event.preventDefault();
          activateTab(tabs[nextIndex], true);
        }
      });
    });

    return (key) => {
      const match = tabs.find((tab) => tab.dataset[dataAttr] === key);
      if (match) activateTab(match, false);
    };
  }

  const selectOsTab = setupTablist("[data-os-tab]", "aria-controls", "osTab");
  const selectDistroTab = setupTablist("[data-distro-tab]", "aria-controls", "distroTab", (distro) => {
    currentDistro = distro || "arch";
    if (onDistroChangeCallback) onDistroChangeCallback();
  });

  function detectClientOs() {
    let raw = "";
    try {
      raw = (navigator.userAgentData && navigator.userAgentData.platform) || navigator.platform || navigator.userAgent || "";
    } catch (_) {
      raw = "";
    }
    const lower = String(raw).toLowerCase();
    if (lower.includes("win")) return "windows";
    if (lower.includes("mac") || lower.includes("darwin")) return "macos";
    return "linux";
  }

  const detectedOs = detectClientOs();
  const heroDownloadBtn = document.getElementById("hero-download-btn");
  const heroDownloadLabel = document.getElementById("hero-download-label");
  const heroPlatformBadge = document.getElementById("hero-platform-badge");
  const heroPlatformHint = document.getElementById("hero-platform-hint");

  if (heroDownloadLabel && heroPlatformBadge && heroPlatformHint) {
    if (detectedOs === "windows") {
      heroDownloadLabel.textContent = "Download v0.1.0 for Windows (Beta)";
      heroPlatformBadge.className = "badge badge-caution";
      heroPlatformBadge.textContent = "Windows AMD64 · Beta (NOT TESTED live)";
      heroPlatformHint.textContent = "Unsigned preview build; Linux x86_64 is the GA release.";
    } else if (detectedOs === "macos") {
      heroDownloadLabel.textContent = "Download v0.1.0 for macOS (Beta)";
      heroPlatformBadge.className = "badge badge-caution";
      heroPlatformBadge.textContent = "macOS arm64 · Beta (NOT TESTED live)";
      heroPlatformHint.textContent = "Ad-hoc signed preview build; Linux x86_64 is the GA release.";
    }
  }
  selectOsTab(detectedOs);
  if (heroDownloadBtn) heroDownloadBtn.addEventListener("click", () => selectOsTab(detectedOs));

  /* -------------------------------------------------------------------------
   * 6. Copy-to-Clipboard with Non-Throwing Fallback
   * ---------------------------------------------------------------------- */
  function fallbackCopy(text) {
    const ta = document.createElement("textarea");
    ta.value = text;
    ta.setAttribute("readonly", "");
    ta.style.position = "fixed";
    ta.style.top = "-9999px";
    document.body.appendChild(ta);
    ta.select();
    let ok = false;
    try { ok = document.execCommand("copy"); } catch (_) { ok = false; }
    document.body.removeChild(ta);
    return ok;
  }

  async function copySafe(text) {
    if (navigator.clipboard && typeof navigator.clipboard.writeText === "function") {
      try {
        await navigator.clipboard.writeText(text);
        return true;
      } catch (_) {
        return fallbackCopy(text);
      }
    }
    return fallbackCopy(text);
  }

  document.querySelectorAll("[data-copy-target]").forEach((btn) => {
    let timer = null;
    btn.addEventListener("click", async () => {
      const target = document.getElementById(btn.getAttribute("data-copy-target") || "");
      if (!target) return;
      const ok = await copySafe((target.textContent || "").trim());
      if (timer !== null) window.clearTimeout(timer);
      if (ok) {
        btn.textContent = "Copied";
        btn.setAttribute("data-copied", "true");
        announce("Copied to clipboard");
      } else {
        btn.textContent = "Select text";
        announce("Clipboard unavailable");
      }
      timer = window.setTimeout(() => {
        btn.textContent = "Copy";
        btn.removeAttribute("data-copied");
        timer = null;
      }, 1800);
    });
  });

  /* -------------------------------------------------------------------------
   * 7. Interactive Cobalt Routing Lab (Zero Synthetic Speeds or Timings)
   * ---------------------------------------------------------------------- */
  const WAN_META = [
    { name: "enp3s0", mark: "0x1001", table: "200", color: "#ffffff" },
    { name: "wlan0", mark: "0x1002", table: "201", color: "#ffd2a6" },
    { name: "usb0", mark: "0x1003", table: "202", color: "#7df2be" },
    { name: "wwan0", mark: "0x1004", table: "203", color: "#d8c4ff" },
  ];

  const wanStates = ["UP_HEALTHY", "UP_HEALTHY", "UP_HEALTHY", "UP_HEALTHY"];
  let schematicMode = "direct";
  let failoverTimer = null;

  const modeButtons = Array.from(document.querySelectorAll("[data-schematic-mode]"));
  const schematicSummary = document.getElementById("schematic-summary");
  const schematicLiveState = document.getElementById("schematic-live-state");
  const engineSub = document.getElementById("schematic-engine-sub");
  const engineModeTag = document.getElementById("schematic-engine-mode-tag");
  const engineExtra = document.getElementById("schematic-engine-extra");
  const mptcpOverlay = document.getElementById("mptcp-vps-overlay");
  const antileakBar = document.getElementById("antileak-bar");
  const antileakBarText = document.getElementById("antileak-bar-text");
  const playFailoverBtn = document.getElementById("schematic-play-btn");
  const wanResetBtn = document.getElementById("wan-reset-btn");
  const wanPills = Array.from(document.querySelectorAll(".wan-pill[data-wan-toggle]"));
  const svgWanNodes = Array.from(document.querySelectorAll(".svg-wan-node[data-wan-toggle]"));

  function setPathActive(el, active, stroke) {
    if (!el) return;
    el.setAttribute("stroke", stroke);
    if (active) {
      el.classList.add("flow-path-active");
      el.removeAttribute("stroke-dasharray");
      el.setAttribute("opacity", "1");
    } else {
      el.classList.remove("flow-path-active");
      el.setAttribute("stroke-dasharray", "3 6");
      el.setAttribute("opacity", "0.42");
    }
  }

  function renderSchematic(customHtml) {
    modeButtons.forEach((btn) => btn.setAttribute("aria-pressed", String(btn.dataset.schematicMode === schematicMode)));
    const activeTables = [];
    const activeWans = [];
    const drainedWans = [];
    const warmupWans = [];

    WAN_META.forEach((wan, i) => {
      const idx = i + 1;
      const st = wanStates[i];
      const isDown = st === "DOWN";
      const isWarmup = st === "WARMUP";

      if (!isDown) { activeTables.push(wan.table); activeWans.push(wan.name); }
      if (isWarmup) warmupWans.push(wan.name);
      if (isDown) drainedWans.push(wan.name);

      const stroke = isDown ? "#ff9e9e" : isWarmup ? "#ffe08a" : (schematicMode === "mptcp" ? "#ffd2a6" : wan.color);
      const pbrMark = document.getElementById(`pbr-mark-${idx}`);
      const pbrSub = document.getElementById(`pbr-sub-${idx}`);
      const wanCard = document.getElementById(`wan-card-${idx}`);
      const wanStateEl = document.getElementById(`wan-state-${idx}`);

      if (pbrMark) {
        pbrMark.textContent = isDown ? `DRAINED ${wan.mark}` : `SO_MARK ${wan.mark}`;
        pbrMark.setAttribute("fill", stroke);
      }
      if (pbrSub) {
        pbrSub.textContent = isDown ? "nftables DROP egress" : isWarmup ? `table ${wan.table} (WARMUP)` : `ip rule -> table ${wan.table}`;
      }
      if (wanCard) wanCard.setAttribute("stroke", stroke);
      if (wanStateEl) {
        wanStateEl.textContent = isDown ? `t${wan.table} · OFF` : isWarmup ? `t${wan.table} · RAMP` : `t${wan.table} · ON`;
        wanStateEl.setAttribute("fill", isDown ? "#ff9e9e" : isWarmup ? "#ffe08a" : "#7df2be");
      }

      setPathActive(document.getElementById(`path-eng-${idx}`), !isDown, stroke);
      setPathActive(document.getElementById(`path-wan-${idx}`), !isDown, stroke);

      const pill = wanPills.find((p) => Number(p.dataset.wanToggle) === i);
      if (pill) {
        pill.setAttribute("data-wan-state", st);
        const label = pill.querySelector(".wan-pill-state");
        if (label) label.textContent = isDown ? "DOWN" : isWarmup ? "WARMUP" : "UP";
      }
    });

    const healthy = WAN_META.map((_, i) => i).filter((i) => wanStates[i] !== "DOWN");
    ["path-peer-a", "path-peer-b", "path-peer-c", "path-peer-d", "path-peer-e"].forEach((pid, pIdx) => {
      const el = document.getElementById(pid);
      if (!healthy.length) setPathActive(el, false, "#ff9e9e");
      else {
        const mapped = healthy[pIdx % healthy.length];
        setPathActive(el, true, schematicMode === "mptcp" ? "#ffd2a6" : WAN_META[mapped].color);
      }
    });

    if (!healthy.length) {
      if (engineSub) engineSub.textContent = "0 healthy WANs";
      if (engineModeTag) { engineModeTag.textContent = "PAUSED / HELD"; engineModeTag.setAttribute("fill", "#ff9e9e"); }
      if (engineExtra) engineExtra.textContent = "Antileak HOLD";
    } else if (schematicMode === "mptcp") {
      if (engineSub) engineSub.textContent = "IPPROTO_MPTCP";
      if (engineModeTag) { engineModeTag.textContent = "ARCH B: MPTCP"; engineModeTag.setAttribute("fill", "#ffd2a6"); }
      if (engineExtra) engineExtra.textContent = "fwmark 0x2000";
    } else if (schematicMode === "failover" || drainedWans.length || warmupWans.length) {
      if (engineSub) engineSub.textContent = "recovery_mgr active";
      if (engineModeTag) { engineModeTag.textContent = drainedWans.length ? "FAILOVER: DRAIN" : "WARMUP RAMP"; engineModeTag.setAttribute("fill", "#ffe08a"); }
      if (engineExtra) engineExtra.textContent = `${activeWans.length}/4 active`;
    } else {
      if (engineSub) engineSub.textContent = "SO_MARK + bind()";
      if (engineModeTag) { engineModeTag.textContent = "ARCH A: DIRECT"; engineModeTag.setAttribute("fill", "#7df2be"); }
      if (engineExtra) engineExtra.textContent = "No VPS / Tunnel";
    }

    if (schematicMode === "mptcp") {
      if (mptcpOverlay) mptcpOverlay.removeAttribute("hidden");
      if (antileakBar) antileakBar.setAttribute("hidden", "");
    } else {
      if (mptcpOverlay) mptcpOverlay.setAttribute("hidden", "");
      if (antileakBar) antileakBar.removeAttribute("hidden");
      if (antileakBarText) {
        antileakBarText.textContent = drainedWans.length
          ? `nftables jumpup_antileak: DROP egress on drained ${drainedWans.join(", ")} + unmarked JumpUp sockets`
          : "nftables table inet jumpup_antileak: drops unmarked or disabled-WAN egress";
      }
    }

    if (schematicSummary) {
      if (customHtml) schematicSummary.innerHTML = customHtml;
      else if (!healthy.length) schematicSummary.innerHTML = "<strong>All WANs Down:</strong> <code>recovery_mgr</code> pauses outgoing peer assignments and <code>nftables</code> prevents any default-route leak until a link recovers.";
      else if (schematicMode === "mptcp") schematicSummary.innerHTML = "<strong>Optional MPTCP + VPS:</strong> Bonds active WAN subflows (<code>ip mptcp</code> endpoints, <code>fwmark 0x2000</code>) into one TCP stream via a user-configured VPS relay. Remote VPS experiment <code>E8</code> remains <code>NOT TESTED</code>.";
      else if (drainedWans.length || warmupWans.length) schematicSummary.innerHTML = `<strong>Dynamic Failover:</strong> ${drainedWans.length ? `Drained <code>${drainedWans.join(", ")}</code>; ` : ""}${warmupWans.length ? `<code>${warmupWans.join(", ")}</code> ramping in <code>WARMUP</code>; ` : ""}peers continue across <code>${activeWans.join(", ")}</code>.`;
      else schematicSummary.innerHTML = "<strong>Direct Multi-WAN (Default):</strong> Each outgoing peer socket receives an interface-specific <code>SO_MARK</code> (<code>0x1001</code>–<code>0x1004</code>) and routes through Linux PBR tables <code>200+</code> across all healthy WANs. No VPS or encapsulation required.";
    }

    if (schematicLiveState) {
      schematicLiveState.innerHTML =
        `<span>Active WANs: <strong>${healthy.length}/4</strong></span>` +
        `<span>Active PBR Tables: <code>${activeTables.length ? activeTables.join(", ") : "none (held)"}</code></span>` +
        `<span>Peer Spread: <code>${activeWans.length ? activeWans.join(" · ") : "paused"}</code></span>`;
    }
  }

  function stopFailoverDemo() {
    if (failoverTimer !== null) { window.clearTimeout(failoverTimer); failoverTimer = null; }
    if (playFailoverBtn) { playFailoverBtn.setAttribute("aria-pressed", "false"); playFailoverBtn.textContent = "Play Failover"; }
  }

  function applyMode(mode) {
    stopFailoverDemo();
    schematicMode = mode;
    if (mode === "failover") {
      wanStates[0] = "UP_HEALTHY"; wanStates[1] = "DOWN"; wanStates[2] = "UP_HEALTHY"; wanStates[3] = "UP_HEALTHY";
      renderSchematic("<strong>Link Failover:</strong> When <code>wlan0</code> drops, <code>health_mon</code> marks it <code>DOWN</code> and <code>recovery_mgr</code> aborts <code>0x1002</code> sockets while <code>nftables</code> blocks leaks. Physical failover timing (<code>E5</code>/<code>E6</code>) is pending fresh hardware capture (<code>NOT TESTED</code>).");
    } else {
      wanStates.fill("UP_HEALTHY");
      renderSchematic();
    }
  }

  function cycleWan(idx) {
    stopFailoverDemo();
    const order = ["UP_HEALTHY", "WARMUP", "DOWN"];
    wanStates[idx] = order[(order.indexOf(wanStates[idx]) + 1) % order.length];
    if (wanStates[idx] !== "UP_HEALTHY" && schematicMode === "direct") schematicMode = "failover";
    else if (wanStates.every((s) => s === "UP_HEALTHY") && schematicMode === "failover") schematicMode = "direct";
    renderSchematic();
    announce(`${WAN_META[idx].name} set to ${wanStates[idx]}`);
  }

  modeButtons.forEach((btn) => btn.addEventListener("click", () => applyMode(btn.dataset.schematicMode || "direct")));
  [...wanPills, ...svgWanNodes].forEach((el) => {
    const idx = Number(el.dataset.wanToggle);
    el.addEventListener("click", () => cycleWan(idx));
    if (el.classList.contains("svg-wan-node")) {
      el.addEventListener("keydown", (e) => {
        if (e.key === "Enter" || e.key === " ") { e.preventDefault(); cycleWan(idx); }
      });
    }
  });
  if (wanResetBtn) wanResetBtn.addEventListener("click", () => applyMode("direct"));
  if (playFailoverBtn) {
    playFailoverBtn.addEventListener("click", () => {
      if (failoverTimer !== null) { stopFailoverDemo(); return; }
      playFailoverBtn.setAttribute("aria-pressed", "true");
      playFailoverBtn.textContent = "Stop Demo";
      const steps = [
        () => { schematicMode = "direct"; wanStates.fill("UP_HEALTHY"); renderSchematic("<strong>Step 1/4 · Steady State:</strong> All 4 WANs are healthy; outgoing peer sockets spread across PBR tables <code>200–203</code>."); },
        () => { schematicMode = "failover"; wanStates[1] = "DOWN"; renderSchematic("<strong>Step 2/4 · Link Drop (E5):</strong> <code>wlan0</code> drops -> <code>health_mon</code> flags <code>DOWN</code> and <code>recovery_mgr</code> drains <code>0x1002</code> without disturbing other links."); },
        () => { schematicMode = "failover"; wanStates[1] = "WARMUP"; renderSchematic("<strong>Step 3/4 · Link Recovery (E6):</strong> <code>wlan0</code> reconnects and enters <code>WARMUP</code> to ramp up gradually without connection storms."); },
        () => { schematicMode = "direct"; wanStates[1] = "UP_HEALTHY"; renderSchematic("<strong>Step 4/4 · Restored:</strong> <code>wlan0</code> returns to healthy operation alongside the other active interfaces."); stopFailoverDemo(); },
      ];
      let i = 0;
      const delay = prefersReducedMotion() ? 350 : 1650;
      const tick = () => { steps[i++](); if (i < steps.length) failoverTimer = window.setTimeout(tick, delay); };
      tick();
    });
  }
  applyMode("direct");

  /* -------------------------------------------------------------------------
   * 8. Interactive Launch & Privilege Customizer
   * ---------------------------------------------------------------------- */
  const setupFormatBadge = document.getElementById("setup-format-badge");
  const customSetupLabel = document.getElementById("custom-setup-label");
  const customSetupPre = document.getElementById("cmd-custom-setup");
  const customSetupNote = document.getElementById("custom-setup-note");
  const privModeBtns = Array.from(document.querySelectorAll("[data-priv-mode]"));
  const launchModeBtns = Array.from(document.querySelectorAll("[data-launch-mode]"));
  let selectedPrivMode = "socket";
  let selectedLaunchMode = "app";

  function updateSetup() {
    if (!customSetupPre) return;
    const isExtracted = currentDistro === "appimage" || currentDistro === "portable";
    const binPrefix = currentDistro === "portable" ? "./jumpup-0.1.0-linux-x86_64/bin/" : "";
    const lines = [];
    if (selectedPrivMode === "socket") {
      if (isExtracted) lines.push(currentDistro === "appimage" ? "./JumpUp-0.1.0-x86_64.AppImage --appimage-extract\nsudo ./squashfs-root/install-helper.sh" : "tar -xf jumpup-0.1.0-linux-x86_64.tar.xz\nsudo ./jumpup-0.1.0-linux-x86_64/install-helper.sh");
      lines.push("sudo systemctl enable --now jumpup-nethelper.socket");
    } else if (selectedPrivMode === "polkit") {
      if (isExtracted) lines.push(currentDistro === "appimage" ? "sudo ./squashfs-root/install-helper.sh" : "sudo ./jumpup-0.1.0-linux-x86_64/install-helper.sh");
      lines.push("# Polkit policy prompts once per launch (no root socket required)");
    } else {
      const h = currentDistro === "appimage" ? "sudo ./squashfs-root/usr/libexec/jumpup/jumpup-nethelper" : currentDistro === "portable" ? "sudo ./jumpup-0.1.0-linux-x86_64/libexec/jumpup-nethelper" : "sudo /usr/lib/jumpup/jumpup-nethelper";
      lines.push(`# Terminal 1:\n${h} --socket /tmp/jumpup-nethelper.sock`);
    }
    const sockArg = selectedPrivMode === "manual" ? " --nethelper-sock /tmp/jumpup-nethelper.sock" : "";
    if (selectedLaunchMode === "app") {
      lines.push(currentDistro === "appimage" ? `./JumpUp-0.1.0-x86_64.AppImage${sockArg}` : sockArg ? `${binPrefix}jumpup --non-interactive${sockArg}` : `${binPrefix}jumpup-launch`);
    } else if (selectedLaunchMode === "systemd-user") {
      lines.push("systemctl --user enable --now jumpup.service");
      lines.push("xdg-open http://jumpup.localhost:8080");
    } else {
      const d = currentDistro === "appimage" ? "./JumpUp-0.1.0-x86_64.AppImage --daemon" : `${binPrefix}jumpup`;
      lines.push(`${d} --ui-bind 127.0.0.1 --ui-port 8080${sockArg}`);
    }
    if (setupFormatBadge) setupFormatBadge.textContent = currentDistro;
    if (customSetupLabel) customSetupLabel.textContent = `Generated command sequence (${currentDistro} · ${selectedPrivMode} · ${selectedLaunchMode})`;
    customSetupPre.textContent = lines.join("\n");
    if (customSetupNote) {
      customSetupNote.innerHTML = selectedPrivMode === "manual"
        ? "Manual helper mode avoids system-wide Polkit installation and tears down all rules on exit."
        : isExtracted
          ? "AppImage and Portable builds require running <code>install-helper.sh</code> once so Polkit/systemd can reach <code>jumpup-nethelper</code>."
          : selectedPrivMode === "polkit"
            ? "Native packages use Polkit (<code>auth_admin_keep</code>) without enabling a background root socket."
            : "Enables socket activation on <code>/run/jumpup/nethelper.sock</code> so <code>jumpup</code> starts unprivileged with zero prompts.";
    }
  }
  onDistroChangeCallback = updateSetup;
  privModeBtns.forEach((b) => b.addEventListener("click", () => { selectedPrivMode = b.dataset.privMode || "socket"; privModeBtns.forEach((x) => x.setAttribute("aria-pressed", String(x === b))); updateSetup(); }));
  launchModeBtns.forEach((b) => b.addEventListener("click", () => { selectedLaunchMode = b.dataset.launchMode || "app"; launchModeBtns.forEach((x) => x.setAttribute("aria-pressed", String(x === b))); updateSetup(); }));
  updateSetup();

  /* -------------------------------------------------------------------------
   * 9. Browser SHA-256 Verifier (Web Crypto API)
   * ---------------------------------------------------------------------- */
  const shaDropzone = document.getElementById("sha-dropzone");
  const shaFileInput = document.getElementById("sha-file-input");
  const shaHexInput = document.getElementById("sha-hex-input");
  const shaVerifyResult = document.getElementById("sha-verify-result");
  const shaClearBtn = document.getElementById("sha-clear-btn");

  function renderShaResult(hex, label) {
    if (!shaVerifyResult) return;
    const clean = hex.trim().toLowerCase().replace(/[^0-9a-f]/g, "");
    if (!clean) {
      shaVerifyResult.removeAttribute("data-status");
      shaVerifyResult.innerHTML = "Waiting for a file or 64-character SHA-256 digest to check against <code>v0.1.0/SHA256SUMS</code>.";
      return;
    }
    if (clean.length < 64) {
      shaVerifyResult.removeAttribute("data-status");
      shaVerifyResult.textContent = `Entered ${clean.length}/64 hex characters...`;
      return;
    }
    const match = RELEASE_ARTIFACTS.find((a) => a.sha256 === clean.slice(0, 64));
    if (match) {
      shaVerifyResult.setAttribute("data-status", "match");
      shaVerifyResult.innerHTML = `<strong>VERIFIED MATCH (${label}):</strong> Matches <code>${match.filename}</code> (${match.platform}).`;
      announce(`SHA-256 match for ${match.filename}`);
    } else {
      shaVerifyResult.setAttribute("data-status", "mismatch");
      shaVerifyResult.innerHTML = `<strong>NO MATCH (${label}):</strong> <code>${clean.slice(0, 64)}</code> does not match any published <code>v0.1.0</code> artifact.`;
      announce("SHA-256 digest did not match");
    }
  }

  async function hashFile(file) {
    if (!file || !shaVerifyResult) return;
    if (!window.crypto || !window.crypto.subtle) {
      shaVerifyResult.setAttribute("data-status", "mismatch");
      shaVerifyResult.textContent = "Web Crypto SHA-256 is unavailable here; run sha256sum in your terminal.";
      return;
    }
    shaVerifyResult.removeAttribute("data-status");
    shaVerifyResult.textContent = `Computing SHA-256 for ${file.name}...`;
    try {
      const buf = await file.arrayBuffer();
      const dig = await window.crypto.subtle.digest("SHA-256", buf);
      const hex = Array.from(new Uint8Array(dig)).map((b) => b.toString(16).padStart(2, "0")).join("");
      if (shaHexInput) shaHexInput.value = hex;
      renderShaResult(hex, file.name);
    } catch (_) {
      shaVerifyResult.setAttribute("data-status", "mismatch");
      shaVerifyResult.textContent = `Could not read ${file.name}.`;
    }
  }

  if (shaFileInput) shaFileInput.addEventListener("change", () => shaFileInput.files?.[0] && hashFile(shaFileInput.files[0]));
  if (shaDropzone) {
    ["dragenter", "dragover"].forEach((ev) => shaDropzone.addEventListener(ev, (e) => { e.preventDefault(); shaDropzone.classList.add("is-dragover"); }));
    ["dragleave", "drop"].forEach((ev) => shaDropzone.addEventListener(ev, (e) => { e.preventDefault(); shaDropzone.classList.remove("is-dragover"); }));
    shaDropzone.addEventListener("drop", (e) => e.dataTransfer?.files?.[0] && hashFile(e.dataTransfer.files[0]));
  }
  if (shaHexInput) shaHexInput.addEventListener("input", () => renderShaResult(shaHexInput.value, "Digest input"));
  if (shaClearBtn) shaClearBtn.addEventListener("click", () => { if (shaHexInput) shaHexInput.value = ""; if (shaFileInput) shaFileInput.value = ""; renderShaResult("", ""); });

  /* -------------------------------------------------------------------------
   * 10. Expandable Drawers, Evidence Filter, Privilege Inspector, Wizard, Docs
   * ---------------------------------------------------------------------- */
  function toggleDrawer(btn, force) {
    const panel = document.getElementById(btn.getAttribute("aria-controls") || "");
    if (!panel) return;
    const next = typeof force === "boolean" ? force : btn.getAttribute("aria-expanded") !== "true";
    btn.setAttribute("aria-expanded", String(next));
    panel.hidden = !next;
  }

  document.querySelectorAll(".inline-inspect-btn[aria-controls], .row-toggle-btn[aria-controls]").forEach((btn) => {
    btn.addEventListener("click", () => toggleDrawer(btn));
  });

  const modulesExpandAll = document.getElementById("modules-expand-all");
  const modBtns = Array.from(document.querySelectorAll("#capabilities .inline-inspect-btn[aria-controls]"));
  if (modulesExpandAll && modBtns.length) {
    modulesExpandAll.addEventListener("click", () => {
      const expand = modulesExpandAll.getAttribute("aria-pressed") !== "true";
      modBtns.forEach((b) => toggleDrawer(b, expand));
      modulesExpandAll.setAttribute("aria-pressed", String(expand));
      modulesExpandAll.textContent = expand ? "Collapse all modules" : "Expand all modules";
    });
  }

  // Evidence Filter
  const evBtns = Array.from(document.querySelectorAll("[data-evidence-filter]"));
  const evSearch = document.getElementById("evidence-search");
  const evRows = Array.from(document.querySelectorAll(".evidence-row"));
  const untestedItems = Array.from(document.querySelectorAll(".untested-item"));
  const evHwCol = document.getElementById("evidence-hardware-col");
  const evUntCol = document.getElementById("evidence-untested-col");
  const evCount = document.getElementById("evidence-count");
  let activeEv = "all";

  function applyEvFilter() {
    const q = (evSearch ? evSearch.value : "").trim().toLowerCase();
    let shownHw = 0; let shownUnt = 0;
    evRows.forEach((r) => {
      const ok = (activeEv === "all" || activeEv === "verified") && (!q || ((r.dataset.evText || "") + " " + (r.textContent || "").toLowerCase()).includes(q));
      r.hidden = !ok; if (ok) shownHw++;
    });
    untestedItems.forEach((it) => {
      const ok = (activeEv === "all" || activeEv === "untested") && (!q || ((it.dataset.evText || "") + " " + (it.textContent || "").toLowerCase()).includes(q));
      it.hidden = !ok; if (ok) shownUnt++;
    });
    if (evHwCol) evHwCol.hidden = activeEv === "untested" || (q !== "" && shownHw === 0);
    if (evUntCol) evUntCol.hidden = activeEv === "verified" || (q !== "" && shownUnt === 0);
    if (evCount) {
      const total = shownHw + shownUnt;
      evCount.textContent = `${total} ${total === 1 ? "item" : "items"}`;
    }
  }
  evBtns.forEach((b) => b.addEventListener("click", () => { activeEv = b.dataset.evidenceFilter || "all"; evBtns.forEach((x) => x.setAttribute("aria-pressed", String(x === b))); applyEvFilter(); }));
  if (evSearch) evSearch.addEventListener("input", applyEvFilter);

  // Privilege Inspector
  const PRIV = {
    core: { title: "Stage: Unprivileged Engine (jumpup)", body: "Executes libtorrent::session, libjumpup_steer.so (via INSTALL_RPATH), peer_sched, health_mon, and the local Web UI (127.0.0.1:8080) under your regular user UID. Never links libnftables or holds CAP_NET_ADMIN." },
    ipc: { title: "Stage: Privilege Boundary (AF_UNIX NDJSON / pkexec --stdio)", body: "Validates strict JSON-line commands over /run/jumpup/nethelper.sock or Polkit pkexec stdin/stdout without exposing shell commands." },
    helper: { title: "Stage: Privileged Network Helper (jumpup-nethelper · CAP_NET_ADMIN)", body: "Runs isolated in /usr/lib/jumpup/jumpup-nethelper with CAP_NET_ADMIN, programming ip rule tables 200+, nftables table inet jumpup_antileak, and ip mptcp endpoints — tearing down all rules on client exit." },
  };
  const privBtns = Array.from(document.querySelectorAll("[data-priv-stage]"));
  const privTitle = document.getElementById("priv-inspector-title");
  const privBody = document.getElementById("priv-inspector-body");
  privBtns.forEach((b) => b.addEventListener("click", () => {
    const info = PRIV[b.dataset.privStage || "core"];
    privBtns.forEach((x) => x.setAttribute("aria-pressed", String(x === b)));
    if (info && privTitle && privBody) { privTitle.textContent = info.title; privBody.textContent = info.body; }
  }));

  // Troubleshooting Wizard
  const DIAG = {
    eperm: { title: "Exit code 77 (EX_NOPERM) on AppImage or Portable Tarball", desc: "User-space FUSE mounts (/tmp/.mount_JumpUp*) block root/pkexec access, and SquashFS cannot hold CAP_NET_ADMIN. Extract and run install-helper.sh once, or launch jumpup-nethelper --socket manually.", cmd: "./JumpUp-0.1.0-x86_64.AppImage --appimage-extract\nsudo ./squashfs-root/install-helper.sh\n./JumpUp-0.1.0-x86_64.AppImage" },
    "second-wan": { title: "Second WAN or USB tether shows 0 assigned peers", desc: "Confirm the interface holds a routable IP (link-local fe80:: only is filtered out), check health_mon port-443 probes, and inspect rp_filter (JumpUp uses loose rp_filter=2).", cmd: "ip -br addr show\nsysctl net.ipv4.conf.all.rp_filter net.ipv4.conf.default.rp_filter\nip rule show" },
    polkit: { title: "Polkit password prompt appears on every launch", desc: "Native packages intentionally leave jumpup-nethelper.socket disabled by default. Opt in once for zero-prompt activation.", cmd: "sudo systemctl enable --now jumpup-nethelper.socket\nsystemctl status jumpup-nethelper.socket" },
    "single-seed": { title: "Single-seeder torrent is capped at one WAN's speed", desc: "In Direct Mode (Architecture A), one peer socket traverses one WAN link. Bonding a single peer stream requires Optional MPTCP + VPS Mode (Architecture B; E8 NOT TESTED).", cmd: "sysctl net.mptcp.enabled net.mptcp.path_manager\nip mptcp endpoint show\nip mptcp limits show" },
    "leak-audit": { title: "Verify zero leaks and inspect active ip rule + nftables state", desc: "While JumpUp is running, inspect routing tables 200+, nftables table inet jumpup_antileak, and per-socket routing with ss.", cmd: "ip rule show\nsudo nft list table inet jumpup_antileak\nss -tinmp | grep -E 'ESTAB|SYN'" },
  };
  const diagBtns = Array.from(document.querySelectorAll("[data-diag-id]"));
  const diagTitle = document.getElementById("diag-title");
  const diagDesc = document.getElementById("diag-desc");
  const diagSnippet = document.getElementById("cmd-diag-snippet");
  diagBtns.forEach((b) => b.addEventListener("click", () => {
    const item = DIAG[b.dataset.diagId || "eperm"];
    diagBtns.forEach((x) => x.setAttribute("aria-pressed", String(x === b)));
    if (item && diagTitle && diagDesc && diagSnippet) { diagTitle.textContent = item.title; diagDesc.textContent = item.desc; diagSnippet.textContent = item.cmd; }
  }));

  // Docs Filter
  const docBtns = Array.from(document.querySelectorAll("[data-doc-filter]"));
  const docSearch = document.getElementById("docs-search");
  const docCards = Array.from(document.querySelectorAll("#docs-grid .doc-card"));
  const docsCount = document.getElementById("docs-count");
  let activeDoc = "all";

  function applyDocFilter() {
    const q = (docSearch ? docSearch.value : "").trim().toLowerCase();
    let vis = 0;
    docCards.forEach((c) => {
      const ok = (activeDoc === "all" || c.dataset.docCat === activeDoc) && (!q || ((c.dataset.docText || "") + " " + (c.textContent || "").toLowerCase()).includes(q));
      c.hidden = !ok; if (ok) vis++;
    });
    if (docsCount) docsCount.textContent = `${vis} ${vis === 1 ? "doc" : "docs"}`;
  }
  docBtns.forEach((b) => b.addEventListener("click", () => { activeDoc = b.dataset.docFilter || "all"; docBtns.forEach((x) => x.setAttribute("aria-pressed", String(x === b))); applyDocFilter(); }));
  if (docSearch) docSearch.addEventListener("input", applyDocFilter);

  /* -------------------------------------------------------------------------
   * 11. Quick-Jump Command Palette (Ctrl+K / Cmd+K / /)
   * ---------------------------------------------------------------------- */
  const paletteTrigger = document.getElementById("cmd-palette-trigger");
  const paletteBackdrop = document.getElementById("cmd-palette-backdrop");
  const paletteInput = document.getElementById("cmd-palette-input");
  const paletteList = document.getElementById("cmd-palette-list");
  const paletteClose = document.getElementById("cmd-palette-close");

  const ACTIONS = [
    { label: "Hero — Every connection. One engine.", group: "Chapter", run: () => document.getElementById("hero")?.scrollIntoView() },
    { label: "Project Story — Why JumpUp exists", group: "Chapter", run: () => document.getElementById("story")?.scrollIntoView() },
    { label: "Interactive Routing Lab (Cobalt)", group: "Chapter", run: () => document.getElementById("how-it-works")?.scrollIntoView() },
    { label: "Play Failover Demo", group: "Lab", run: () => { document.getElementById("how-it-works")?.scrollIntoView(); playFailoverBtn?.click(); } },
    { label: "Scheduling & Six Core Subsystems", group: "Chapter", run: () => document.getElementById("capabilities")?.scrollIntoView() },
    { label: "Privilege Separation & Troubleshooting", group: "Chapter", run: () => document.getElementById("architecture")?.scrollIntoView() },
    { label: "Download & Verify v0.1.0", group: "Chapter", run: () => document.getElementById("download")?.scrollIntoView() },
    { label: "Browser SHA-256 Checksum Verifier", group: "Tool", run: () => { document.getElementById("sha256-verifier")?.scrollIntoView(); window.setTimeout(() => shaHexInput?.focus(), 120); } },
    { label: "Select Windows (Beta)", group: "Download", run: () => { selectOsTab("windows"); document.getElementById("download")?.scrollIntoView(); } },
    { label: "Select macOS (Beta)", group: "Download", run: () => { selectOsTab("macos"); document.getElementById("download")?.scrollIntoView(); } },
    { label: "View Source & Full SHA256SUMS", group: "Download", run: () => { selectOsTab("source"); document.getElementById("download")?.scrollIntoView(); } },
    { label: "Honest Evidence & NOT TESTED Ledger", group: "Chapter", run: () => document.getElementById("verification")?.scrollIntoView() },
    { label: "Documentation Directory", group: "Chapter", run: () => document.getElementById("docs")?.scrollIntoView() },
    { label: "Toggle Light / Dark Theme", group: "Preference", run: toggleTheme },
  ];

  let activeIdx = 0;
  let lastFocus = null;

  function renderPalette() {
    if (!paletteList || !paletteInput) return;
    const q = paletteInput.value.trim().toLowerCase();
    const list = ACTIONS.filter((a) => !q || a.label.toLowerCase().includes(q) || a.group.toLowerCase().includes(q));
    if (activeIdx >= list.length) activeIdx = 0;
    paletteList.innerHTML = "";
    if (!list.length) {
      const empty = document.createElement("div");
      empty.className = "panel-note";
      empty.textContent = "No matching commands.";
      paletteList.appendChild(empty);
      return;
    }
    list.forEach((item, idx) => {
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "cmd-palette-item";
      btn.setAttribute("role", "option");
      btn.setAttribute("aria-selected", String(idx === activeIdx));
      btn.innerHTML = `<span>${item.label}</span><span class="cmd-palette-group">${item.group}</span>`;
      btn.addEventListener("click", () => { closePalette(); item.run(); });
      paletteList.appendChild(btn);
    });
  }

  function openPalette() {
    if (!paletteBackdrop || !paletteInput) return;
    lastFocus = document.activeElement;
    paletteBackdrop.hidden = false;
    paletteInput.value = "";
    activeIdx = 0;
    renderPalette();
    paletteInput.focus();
  }

  function closePalette() {
    if (!paletteBackdrop) return;
    paletteBackdrop.hidden = true;
    if (lastFocus && typeof lastFocus.focus === "function") lastFocus.focus();
  }

  if (paletteTrigger) paletteTrigger.addEventListener("click", openPalette);
  if (paletteClose) paletteClose.addEventListener("click", closePalette);
  if (paletteBackdrop) paletteBackdrop.addEventListener("click", (e) => { if (e.target === paletteBackdrop) closePalette(); });
  if (paletteInput) {
    paletteInput.addEventListener("input", () => { activeIdx = 0; renderPalette(); });
    paletteInput.addEventListener("keydown", (e) => {
      const items = Array.from(paletteList ? paletteList.querySelectorAll(".cmd-palette-item") : []);
      if (e.key === "ArrowDown") { e.preventDefault(); if (items.length) { activeIdx = (activeIdx + 1) % items.length; renderPalette(); } }
      else if (e.key === "ArrowUp") { e.preventDefault(); if (items.length) { activeIdx = (activeIdx - 1 + items.length) % items.length; renderPalette(); } }
      else if (e.key === "Enter") { e.preventDefault(); items[activeIdx]?.click(); }
      else if (e.key === "Escape") { e.preventDefault(); closePalette(); }
    });
  }
  document.addEventListener("keydown", (e) => {
    const open = paletteBackdrop && !paletteBackdrop.hidden;
    if (open && e.key === "Escape") { e.preventDefault(); closePalette(); return; }
    if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "k") { e.preventDefault(); if (open) closePalette(); else openPalette(); return; }
    const tag = (document.activeElement?.tagName || "").toLowerCase();
    if (tag !== "input" && tag !== "textarea" && tag !== "select" && !open && e.key === "/") { e.preventDefault(); openPalette(); }
  });
})();
