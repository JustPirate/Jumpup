(() => {
  "use strict";

  const prefersReducedMotion = () =>
    window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches;

  let lowBandwidthMode = false;
  let syncHeroCanvasMotion = null;

  const announcer = document.getElementById("a11y-announcer");
  function announce(msg) {
    if (!announcer) return;
    announcer.textContent = "";
    window.setTimeout(() => {
      announcer.textContent = msg;
    }, 20);
  }

  /* -------------------------------------------------------------------------
   * Official v1.0.0 SHA256SUMS Manifest (matches GitHub Releases v1.0.0)
   * ---------------------------------------------------------------------- */
  const RELEASE_ARTIFACTS = [
    { filename: "jumpup-1.0.0-1-x86_64.pkg.tar.zst", platform: "Linux (Arch x86_64 · GA)", sha256: "28cc2d0dcba372cd48167b06c078f8bb77c56bab7936a1eed6e738bd5cea337f" },
    { filename: "jumpup_1.0.0.ubuntu24.04-1_amd64.deb", platform: "Linux (Debian/Ubuntu amd64 · GA)", sha256: "5b6b09c4c2a1999b80a88a8afc776a671cef1f3132172d0652327c29746c1252" },
    { filename: "jumpup-1.0.0-1.fc45.x86_64.rpm", platform: "Linux (Fedora x86_64 · GA)", sha256: "fa07d3944e5ccb67a57c4c39a78f5b8c456ccb62e177ac185034e22afc6d5ddb" },
    { filename: "JumpUp-1.0.0-x86_64.AppImage", platform: "Linux (AppImage x86_64 · GA)", sha256: "ab66d6be4e6304f04ca7d4c26fe24b3b2f854891c959e73bc354b241ede007d5" },
    { filename: "jumpup-1.0.0-linux-x86_64.tar.xz", platform: "Linux (Portable tar.xz · GA)", sha256: "e9bcfa846f7df0c8aa7743659e3c676563268a4218ad76aaeb166b5b2cf88735" },
    { filename: "jumpup-1.0.0-windows-AMD64.exe", platform: "Windows (AMD64 NSIS · Beta)", sha256: "7677f665a88cf31868b1a9ba7d18f86f95ef5cf9a5ad19e0c5eb7fc9bb692de6" },
    { filename: "jumpup-1.0.0-windows-AMD64.zip", platform: "Windows (AMD64 Portable · Beta)", sha256: "209ad8e62baba3b56e36cfc6eb2f319d7a0789efb8cc2d62b6007699d5a1e893" },
    { filename: "jumpup-1.0.0-macos-arm64.dmg", platform: "macOS (arm64 DMG · Beta)", sha256: "9bc830ff9a2e238b72c17a9f4d969fca9764adcbf51ec2a18251f5b82aeefe5e" },
    { filename: "jumpup-1.0.0-macos-arm64.tar.gz", platform: "macOS (arm64 Tarball · Beta)", sha256: "02d60aff983e381006400c677a9a2682e6ba0fb046039443752b19bb3e4533ad" },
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
        if (!prefersReducedMotion() && !lowBandwidthMode) {
          const isLightTheme = document.documentElement.getAttribute("data-theme") === "light";
          for (let k = 0; k < 2; k++) {
            const u = (tSec * lane.speed + lane.offset + k * 0.5) % 1;
            const px = cubicPt(u, p0x, p1x, p2x, p3x);
            const py = cubicPt(u, p0y, p1y, p2y, p3y);
            ctx.beginPath();
            ctx.arc(px, py, 4.2, 0, Math.PI * 2);
            ctx.fillStyle = isLightTheme ? "#101218" : "#ffffff";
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
      ctx.arc(cx, cy, 46 + ((prefersReducedMotion() || lowBandwidthMode) ? 0 : Math.sin(tSec * 1.4) * 5), 0, Math.PI * 2);
      ctx.strokeStyle = "rgba(91, 155, 255, 0.35)";
      ctx.lineWidth = 1.5;
      ctx.stroke();
      ctx.restore();

      if (!prefersReducedMotion() && !lowBandwidthMode) {
        rafId = window.requestAnimationFrame(drawFrame);
      } else {
        rafId = null;
      }
    }

    syncHeroCanvasMotion = () => {
      if (prefersReducedMotion() || lowBandwidthMode) {
        if (rafId !== null) {
          window.cancelAnimationFrame(rafId);
          rafId = null;
        }
        drawFrame(0);
      } else if (!document.hidden && rafId === null) {
        rafId = window.requestAnimationFrame(drawFrame);
      }
    };

    resizeCanvas();
    drawFrame(0);

    window.addEventListener("resize", () => {
      resizeCanvas();
      if (prefersReducedMotion() || lowBandwidthMode) drawFrame(0);
    }, { passive: true });

    const heroSection = document.getElementById("hero");
    if (heroSection) {
      heroSection.addEventListener("pointermove", (e) => {
        if (prefersReducedMotion() || lowBandwidthMode) return;
        const rect = heroSection.getBoundingClientRect();
        heroPointerX = ((e.clientX - rect.left) / Math.max(1, rect.width) - 0.5) * 2;
        heroPointerY = ((e.clientY - rect.top) / Math.max(1, rect.height) - 0.5) * 2;
      }, { passive: true });
    }

    if (window.matchMedia) {
      const rmMq = window.matchMedia("(prefers-reduced-motion: reduce)");
      if (typeof rmMq.addEventListener === "function") {
        rmMq.addEventListener("change", () => syncHeroCanvasMotion && syncHeroCanvasMotion());
      }
    }

    document.addEventListener("visibilitychange", () => {
      if (document.hidden && rafId !== null) {
        window.cancelAnimationFrame(rafId);
        rafId = null;
      } else if (!document.hidden && !prefersReducedMotion() && !lowBandwidthMode && rafId === null) {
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
  const themeColorMeta = document.querySelector('meta[name="theme-color"]');
  const rootEl = document.documentElement;
  let syncGalleryThemeWithPage = null;

  function applyTheme(theme) {
    const next = theme === "light" ? "light" : "dark";
    rootEl.setAttribute("data-theme", next);
    if (themeColorMeta) {
      themeColorMeta.setAttribute("content", next === "light" ? "#f6f2ea" : "#07080b");
    }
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
    if (syncGalleryThemeWithPage) {
      syncGalleryThemeWithPage(next);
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
      heroDownloadLabel.textContent = "Download v1.0.0 for Windows (Beta)";
      heroPlatformBadge.className = "badge badge-caution";
      heroPlatformBadge.textContent = "Windows AMD64 · Beta (NOT TESTED live)";
      heroPlatformHint.textContent = "Unsigned preview build; Linux x86_64 is the GA release.";
    } else if (detectedOs === "macos") {
      heroDownloadLabel.textContent = "Download v1.0.0 for macOS (Beta)";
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

  let labAudioEnabled = false;
  let audioCtx = null;

  function playLabCue(freq) {
    if (!labAudioEnabled) return;
    try {
      const Ctx = window.AudioContext || window.webkitAudioContext;
      if (!Ctx) return;
      if (!audioCtx) audioCtx = new Ctx();
      if (audioCtx.state === "suspended") {
        audioCtx.resume().catch(() => {});
      }
      const osc = audioCtx.createOscillator();
      const gain = audioCtx.createGain();
      osc.type = "triangle";
      osc.frequency.value = freq;
      gain.gain.setValueAtTime(0.035, audioCtx.currentTime);
      gain.gain.exponentialRampToValueAtTime(0.0001, audioCtx.currentTime + 0.11);
      osc.connect(gain);
      gain.connect(audioCtx.destination);
      osc.start();
      osc.stop(audioCtx.currentTime + 0.12);
    } catch (_) {
      // Graceful no-op when AudioContext is unavailable or blocked
    }
  }

  const labAudioToggle = document.getElementById("lab-audio-toggle");
  if (labAudioToggle) {
    labAudioToggle.addEventListener("click", () => {
      labAudioEnabled = !labAudioEnabled;
      labAudioToggle.setAttribute("aria-pressed", String(labAudioEnabled));
      labAudioToggle.textContent = labAudioEnabled ? "Audio Cues: On" : "Audio Cues: Off";
      if (labAudioEnabled) playLabCue(520);
      announce(labAudioEnabled ? "Routing lab audio cues enabled" : "Routing lab audio cues muted");
    });
  }

  modeButtons.forEach((btn) => btn.addEventListener("click", () => {
    applyMode(btn.dataset.schematicMode || "direct");
    playLabCue(440);
  }));
  [...wanPills, ...svgWanNodes].forEach((el) => {
    const idx = Number(el.dataset.wanToggle);
    el.addEventListener("click", () => {
      cycleWan(idx);
      const st = wanStates[idx];
      playLabCue(st === "UP_HEALTHY" ? 520 : st === "WARMUP" ? 390 : 240);
    });
    if (el.classList.contains("svg-wan-node")) {
      el.addEventListener("keydown", (e) => {
        if (e.key === "Enter" || e.key === " ") {
          e.preventDefault();
          cycleWan(idx);
          const st = wanStates[idx];
          playLabCue(st === "UP_HEALTHY" ? 520 : st === "WARMUP" ? 390 : 240);
        }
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
    const binPrefix = currentDistro === "portable" ? "./jumpup-1.0.0-linux-x86_64/bin/" : "";
    const extractCmd = currentDistro === "appimage"
      ? "./JumpUp-1.0.0-x86_64.AppImage --appimage-extract"
      : "tar -xf jumpup-1.0.0-linux-x86_64.tar.xz";
    const helperInstallCmd = currentDistro === "appimage"
      ? "sudo ./squashfs-root/install-helper.sh"
      : "sudo ./jumpup-1.0.0-linux-x86_64/install-helper.sh";
    const manualHelperBin = currentDistro === "appimage"
      ? "sudo ./squashfs-root/usr/libexec/jumpup/jumpup-nethelper"
      : currentDistro === "portable"
        ? "sudo ./jumpup-1.0.0-linux-x86_64/libexec/jumpup/jumpup-nethelper"
        : currentDistro === "arch"
          ? "sudo /usr/lib/jumpup/jumpup-nethelper"
          : "sudo /usr/libexec/jumpup/jumpup-nethelper";
    const isManual = selectedPrivMode === "manual";
    const sockEnv = isManual ? "JUMPUP_NETHELPER_SOCK=/tmp/jumpup-nethelper.sock " : "";
    const sockArg = isManual ? " --nethelper-sock /tmp/jumpup-nethelper.sock" : "";
    const lines = [];

    if (selectedPrivMode === "socket") {
      if (isExtracted) lines.push(extractCmd, helperInstallCmd);
      lines.push("sudo systemctl enable --now jumpup-nethelper.socket");
    } else if (selectedPrivMode === "polkit") {
      if (isExtracted) lines.push(extractCmd, helperInstallCmd);
      lines.push("# Polkit policy prompts once per launch (no root socket required)");
    } else {
      if (isExtracted) lines.push(extractCmd);
      lines.push(`# Terminal 1:\n${manualHelperBin} --socket /tmp/jumpup-nethelper.sock`);
    }

    if (selectedLaunchMode === "app") {
      if (currentDistro === "appimage") {
        lines.push(`${sockEnv}./JumpUp-1.0.0-x86_64.AppImage`);
      } else if (currentDistro === "portable") {
        lines.push(`${sockEnv}${binPrefix}jumpup-launch`);
      } else {
        if (isManual) lines.push("systemctl --user set-environment JUMPUP_NETHELPER_SOCK=/tmp/jumpup-nethelper.sock");
        lines.push("jumpup-launch");
      }
    } else if (selectedLaunchMode === "systemd-user") {
      if (isExtracted) {
        lines.push("# Note: jumpup.service applies to native distro packages; launch extracted bundle directly:");
        lines.push(currentDistro === "appimage"
          ? `${sockEnv}./JumpUp-1.0.0-x86_64.AppImage`
          : `${sockEnv}${binPrefix}jumpup-launch`);
      } else {
        if (isManual) lines.push("systemctl --user set-environment JUMPUP_NETHELPER_SOCK=/tmp/jumpup-nethelper.sock");
        lines.push("systemctl --user enable --now jumpup.service");
        lines.push("xdg-open http://jumpup.localhost:8080");
      }
    } else {
      const d = currentDistro === "appimage" ? "./JumpUp-1.0.0-x86_64.AppImage --daemon" : `${binPrefix}jumpup`;
      lines.push(`${d} --ui-bind 127.0.0.1 --ui-port 8080${sockArg}`);
    }

    if (setupFormatBadge) setupFormatBadge.textContent = currentDistro;
    if (customSetupLabel) customSetupLabel.textContent = `Generated command sequence (${currentDistro} · ${selectedPrivMode} · ${selectedLaunchMode})`;
    customSetupPre.textContent = lines.join("\n");
    if (customSetupNote) {
      if (selectedLaunchMode === "systemd-user" && isExtracted) {
        customSetupNote.innerHTML = "User <code>jumpup.service</code> applies to native packages (<code>arch</code>, <code>deb</code>, <code>rpm</code>); AppImage and Portable bundles launch directly via <code>AppRun</code> or <code>./bin/jumpup-launch</code>.";
      } else {
        customSetupNote.innerHTML = isManual
          ? "Manual helper mode avoids system-wide Polkit installation and tears down all rules on exit."
          : isExtracted
            ? "AppImage and Portable builds require running <code>install-helper.sh</code> once so Polkit/systemd can reach <code>jumpup-nethelper</code>."
            : selectedPrivMode === "polkit"
              ? "Native packages use Polkit (<code>auth_admin_keep</code>) without enabling a background root socket."
              : "Enables socket activation on <code>/run/jumpup/nethelper.sock</code> so <code>jumpup</code> starts unprivileged with zero prompts.";
      }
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
      const verCode = document.createElement("code");
      verCode.textContent = "v1.0.0/SHA256SUMS";
      shaVerifyResult.replaceChildren(
        document.createTextNode("Waiting for a file or 64-character SHA-256 digest to check against "),
        verCode,
        document.createTextNode(".")
      );
      return;
    }
    if (clean.length < 64) {
      shaVerifyResult.removeAttribute("data-status");
      shaVerifyResult.textContent = `Entered ${clean.length}/64 hex characters...`;
      return;
    }
    const digest = clean.slice(0, 64);
    const match = RELEASE_ARTIFACTS.find((a) => a.sha256 === digest);
    if (match) {
      shaVerifyResult.setAttribute("data-status", "match");
      const strong = document.createElement("strong");
      strong.textContent = `VERIFIED MATCH (${label}):`;
      const fileCode = document.createElement("code");
      fileCode.textContent = match.filename;
      shaVerifyResult.replaceChildren(
        strong,
        document.createTextNode(" Matches "),
        fileCode,
        document.createTextNode(` (${match.platform}).`)
      );
      announce(`SHA-256 match for ${match.filename}`);
    } else {
      shaVerifyResult.setAttribute("data-status", "mismatch");
      const strong = document.createElement("strong");
      strong.textContent = `NO MATCH (${label}):`;
      const digestCode = document.createElement("code");
      digestCode.textContent = digest;
      const verCode = document.createElement("code");
      verCode.textContent = "v1.0.0";
      shaVerifyResult.replaceChildren(
        strong,
        document.createTextNode(" "),
        digestCode,
        document.createTextNode(" does not match any published "),
        verCode,
        document.createTextNode(" artifact.")
      );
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
  applyEvFilter();

  // Privilege Inspector
  const PRIV = {
    core: { title: "Stage: Unprivileged Engine (jumpup)", body: "Executes libtorrent::session, libjumpup_steer.so (via INSTALL_RPATH), peer_sched, health_mon, and the local Web UI (http://jumpup.localhost:8080 / 127.0.0.1:8080) under your regular user UID. Never links libnftables or holds CAP_NET_ADMIN; covered in v1.0.0 by the GPL-2.0-only OpenSSL linking exception while OpenWebUI desktop actions invoke jumpup-launch." },
    ipc: { title: "Stage: Privilege Boundary (AF_UNIX NDJSON / pkexec --stdio)", body: "Validates strict JSON-line commands over /run/jumpup/nethelper.sock or Polkit pkexec stdin/stdout without exposing shell commands." },
    helper: { title: "Stage: Privileged Network Helper (jumpup-nethelper · CAP_NET_ADMIN)", body: "Runs isolated in /usr/lib/jumpup/jumpup-nethelper (Arch) or /usr/libexec/jumpup/jumpup-nethelper (Debian/Ubuntu/Fedora/Portable) with CAP_NET_ADMIN, programming ip rule tables 200+, nftables table inet jumpup_antileak, and ip mptcp endpoints — tearing down all rules on client exit." },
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
    eperm: { title: "Exit code 77 (EX_NOPERM) on AppImage or Portable Tarball", desc: "User-space FUSE mounts (/tmp/.mount_JumpUp*) block root/pkexec access, and SquashFS cannot hold CAP_NET_ADMIN. Extract and run install-helper.sh once, or launch jumpup-nethelper --socket manually.", cmd: "./JumpUp-1.0.0-x86_64.AppImage --appimage-extract\nsudo ./squashfs-root/install-helper.sh\n./JumpUp-1.0.0-x86_64.AppImage" },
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
    { label: "Product Tour & Web UI Gallery", group: "Chapter", run: () => document.getElementById("showcase")?.scrollIntoView() },
    { label: "Interactive Routing Lab (Cobalt)", group: "Chapter", run: () => document.getElementById("how-it-works")?.scrollIntoView() },
    { label: "Play Failover Demo", group: "Lab", run: () => { document.getElementById("how-it-works")?.scrollIntoView(); playFailoverBtn?.click(); } },
    { label: "Scheduling & Six Core Subsystems", group: "Chapter", run: () => document.getElementById("capabilities")?.scrollIntoView() },
    { label: "Privilege Separation & Troubleshooting", group: "Chapter", run: () => document.getElementById("architecture")?.scrollIntoView() },
    { label: "Download & Verify v1.0.0", group: "Chapter", run: () => document.getElementById("download")?.scrollIntoView() },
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
      const labelSpan = document.createElement("span");
      labelSpan.textContent = item.label;
      const groupSpan = document.createElement("span");
      groupSpan.className = "cmd-palette-group";
      groupSpan.textContent = item.group;
      btn.append(labelSpan, groupSpan);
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
  /* -------------------------------------------------------------------------
   * 12. Multimedia Showcase (#product-tour, #ui-gallery, #media-lightbox)
   *     & Real-Data Benchmark Visualizer (#benchmark-visualizer)
   * ---------------------------------------------------------------------- */
  const tourVideo = document.getElementById("tour-video");
  const tourFallback = document.getElementById("tour-fallback-poster");
  const tourFallbackReason = document.getElementById("tour-fallback-reason");
  const tourFallbackLoadBtn = document.getElementById("tour-fallback-load-btn");
  const tourPlayBtn = document.getElementById("tour-play-btn");
  const tourPlayLabel = document.getElementById("tour-play-label");
  const tourMuteBtn = document.getElementById("tour-mute-btn");
  const tourMuteLabel = document.getElementById("tour-mute-label");
  const tourCaptionsBtn = document.getElementById("tour-captions-btn");
  const tourTranscriptBtn = document.getElementById("tour-transcript-btn");
  const tourTranscriptPanel = document.getElementById("tour-transcript-panel");
  const tourScrubberHitbox = document.getElementById("tour-scrubber-hitbox");
  const tourScrubber = document.getElementById("tour-scrubber");
  const tourScrubberFill = document.getElementById("tour-scrubber-fill");
  const tourScrubberThumb = document.getElementById("tour-scrubber-thumb");
  const tourTime = document.getElementById("tour-time");
  const tourChapterBtns = Array.from(document.querySelectorAll(".tour-chapter-btn[data-tour-seek]"));
  const tourSeekBtns = Array.from(document.querySelectorAll("[data-tour-seek]"));
  const lowBandwidthToggle = document.getElementById("low-bandwidth-toggle");
  const mobileLowBandwidthToggle = document.getElementById("mobile-low-bandwidth-toggle");
  const lowBandwidthStatus = document.getElementById("low-bandwidth-status");

  const TOUR_CUE_TIMES = [0, 5.5, 11.5, 17.5];
  let tourVideoError = false;
  let captionsEnabled = true;

  function formatSec(sec) {
    const s = Math.max(0, Math.floor(sec));
    const m = Math.floor(s / 60);
    const rem = s % 60;
    return `${m}:${String(rem).padStart(2, "0")}`;
  }

  function getTourDuration() {
    if (tourVideo && Number.isFinite(tourVideo.duration) && tourVideo.duration > 0) {
      return tourVideo.duration;
    }
    return 23;
  }

  function syncCaptionsTrack() {
    if (!tourVideo || !tourVideo.textTracks || tourVideo.textTracks.length === 0) return;
    for (let i = 0; i < tourVideo.textTracks.length; i++) {
      tourVideo.textTracks[i].mode = captionsEnabled ? "showing" : "hidden";
    }
  }

  function syncTourProgressUi() {
    const dur = getTourDuration();
    const cur = tourVideo ? Math.min(dur, Math.max(0, tourVideo.currentTime || 0)) : 0;
    const pct = dur > 0 ? Math.min(100, Math.max(0, (cur / dur) * 100)) : 0;
    if (tourScrubberFill) tourScrubberFill.style.width = `${pct.toFixed(2)}%`;
    if (tourScrubberThumb) tourScrubberThumb.style.left = `${pct.toFixed(2)}%`;
    if (tourScrubber) {
      tourScrubber.setAttribute("aria-valuenow", String(Math.round(pct)));
      tourScrubber.setAttribute("aria-valuetext", `${formatSec(cur)} of ${formatSec(dur)}`);
    }
    if (tourTime) {
      tourTime.textContent = `${formatSec(cur)} / ${formatSec(dur)}`;
    }
    let activeCueIdx = 0;
    for (let i = 0; i < TOUR_CUE_TIMES.length; i++) {
      if (cur >= TOUR_CUE_TIMES[i] - 0.1) activeCueIdx = i;
    }
    tourChapterBtns.forEach((btn, idx) => {
      btn.setAttribute("aria-pressed", String(idx === activeCueIdx));
    });
  }

  function syncTourPlayUi() {
    const playing = Boolean(tourVideo && !tourVideo.paused && !tourVideo.ended);
    if (tourPlayBtn) tourPlayBtn.setAttribute("aria-pressed", String(playing));
    if (tourPlayLabel) tourPlayLabel.textContent = playing ? "Pause Tour" : "Play Tour";
  }

  function syncTourMuteUi() {
    const muted = tourVideo ? tourVideo.muted : true;
    if (tourMuteBtn) tourMuteBtn.setAttribute("aria-pressed", String(muted));
    if (tourMuteLabel) tourMuteLabel.textContent = muted ? "Muted" : "Audio On";
  }

  function playTourVideo() {
    if (!tourVideo) return;
    if (lowBandwidthMode || tourVideoError) {
      tourVideoError = false;
      setLowBandwidth(false, true);
      try {
        tourVideo.load();
      } catch (_) {
        // Ignore load errors
      }
    }
    try {
      const p = tourVideo.play();
      if (p && typeof p.catch === "function") {
        p.catch(() => syncTourPlayUi());
      }
    } catch (_) {
      syncTourPlayUi();
    }
  }

  function seekTourTo(sec) {
    if (!tourVideo) return;
    const dur = getTourDuration();
    const clamped = Math.min(dur, Math.max(0, sec));
    if (lowBandwidthMode || tourVideoError) {
      tourVideoError = false;
      setLowBandwidth(false, true);
    }
    try {
      tourVideo.currentTime = clamped;
    } catch (_) {
      // Ignore if media not seekable yet
    }
    syncTourProgressUi();
  }

  function setLowBandwidth(enabled, persist, customReason) {
    lowBandwidthMode = Boolean(enabled);
    rootEl.dataset.lowBandwidth = String(lowBandwidthMode);
    if (persist) {
      try {
        window.localStorage.setItem("jumpup-low-bandwidth", String(lowBandwidthMode));
      } catch (_) {
        // Ignore storage errors
      }
    }

    const showFallback = lowBandwidthMode || tourVideoError;
    if (tourVideo) {
      if (showFallback) {
        try { tourVideo.pause(); } catch (_) {}
        tourVideo.preload = "none";
        tourVideo.hidden = true;
      } else {
        tourVideo.preload = "metadata";
        tourVideo.hidden = false;
      }
    }
    if (tourFallback) tourFallback.hidden = !showFallback;
    if (tourFallbackReason && showFallback) {
      tourFallbackReason.textContent = customReason || (tourVideoError
        ? "Video stream unavailable; displaying high-resolution poster and 4-chapter storyboard."
        : "Video streaming paused to conserve bandwidth. Review the 4 tour chapters below or load the video on demand.");
    }
    if (lowBandwidthToggle) lowBandwidthToggle.setAttribute("aria-pressed", String(lowBandwidthMode));
    if (mobileLowBandwidthToggle) {
      mobileLowBandwidthToggle.setAttribute("aria-pressed", String(lowBandwidthMode));
      mobileLowBandwidthToggle.textContent = lowBandwidthMode ? "Low-Bandwidth Media: On" : "Low-Bandwidth Media: Off";
    }
    if (lowBandwidthStatus) {
      lowBandwidthStatus.textContent = tourVideoError
        ? "Poster Fallback"
        : lowBandwidthMode
          ? "Poster Mode (Low-Bandwidth)"
          : "Full Media";
    }
    syncTourPlayUi();
    if (syncHeroCanvasMotion) syncHeroCanvasMotion();
  }

  // Initialize Low-Bandwidth mode from localStorage or navigator.connection
  (() => {
    let savedLb = null;
    try {
      savedLb = window.localStorage.getItem("jumpup-low-bandwidth");
    } catch (_) {
      savedLb = null;
    }
    if (savedLb === "true" || savedLb === "false") {
      setLowBandwidth(savedLb === "true", false);
    } else {
      const conn = navigator.connection || navigator.mozConnection || navigator.webkitConnection;
      const constrained = Boolean(
        conn && (conn.saveData === true || conn.effectiveType === "slow-2g" || conn.effectiveType === "2g")
      );
      setLowBandwidth(constrained, false);
    }
  })();

  if (lowBandwidthToggle) {
    lowBandwidthToggle.addEventListener("click", () => {
      tourVideoError = false;
      setLowBandwidth(!lowBandwidthMode, true);
      announce(lowBandwidthMode ? "Low-bandwidth poster mode enabled" : "Full media mode enabled");
    });
  }
  if (mobileLowBandwidthToggle) {
    mobileLowBandwidthToggle.addEventListener("click", () => {
      tourVideoError = false;
      setLowBandwidth(!lowBandwidthMode, true);
      announce(lowBandwidthMode ? "Low-bandwidth poster mode enabled" : "Full media mode enabled");
    });
  }
  if (tourFallbackLoadBtn) {
    tourFallbackLoadBtn.addEventListener("click", () => {
      tourVideoError = false;
      setLowBandwidth(false, true);
      if (tourVideo) {
        try { tourVideo.load(); } catch (_) {}
      }
      playTourVideo();
    });
  }

  if (tourVideo) {
    tourVideo.addEventListener("loadedmetadata", () => {
      syncCaptionsTrack();
      syncTourProgressUi();
    });
    tourVideo.addEventListener("timeupdate", syncTourProgressUi);
    tourVideo.addEventListener("play", syncTourPlayUi);
    tourVideo.addEventListener("pause", syncTourPlayUi);
    tourVideo.addEventListener("ended", syncTourPlayUi);
    tourVideo.addEventListener("volumechange", syncTourMuteUi);
    const handleTourVideoError = () => {
      tourVideoError = true;
      setLowBandwidth(lowBandwidthMode, false, "Video stream could not be loaded; displaying poster and storyboard.");
    };
    tourVideo.addEventListener("error", handleTourVideoError);
    const lastSource = tourVideo.querySelector("source:last-of-type");
    if (lastSource) {
      lastSource.addEventListener("error", handleTourVideoError);
    }
    if (tourVideo.textTracks && typeof tourVideo.textTracks.addEventListener === "function") {
      tourVideo.textTracks.addEventListener("addtrack", syncCaptionsTrack);
    }
    syncCaptionsTrack();
    syncTourPlayUi();
    syncTourMuteUi();
    syncTourProgressUi();
  }

  if (tourPlayBtn) {
    tourPlayBtn.addEventListener("click", () => {
      if (!tourVideo) return;
      if (tourVideo.paused || tourVideo.ended || lowBandwidthMode || tourVideoError) {
        playTourVideo();
      } else {
        tourVideo.pause();
      }
    });
  }

  if (tourMuteBtn) {
    tourMuteBtn.addEventListener("click", () => {
      if (!tourVideo) return;
      tourVideo.muted = !tourVideo.muted;
      syncTourMuteUi();
    });
  }

  if (tourCaptionsBtn) {
    tourCaptionsBtn.addEventListener("click", () => {
      captionsEnabled = !captionsEnabled;
      syncCaptionsTrack();
      tourCaptionsBtn.setAttribute("aria-pressed", String(captionsEnabled));
      tourCaptionsBtn.textContent = captionsEnabled ? "Captions: On" : "Captions: Off";
      announce(captionsEnabled ? "Captions enabled" : "Captions hidden");
    });
  }

  if (tourTranscriptBtn && tourTranscriptPanel) {
    tourTranscriptBtn.addEventListener("click", () => {
      const open = tourTranscriptBtn.getAttribute("aria-expanded") !== "true";
      tourTranscriptBtn.setAttribute("aria-expanded", String(open));
      tourTranscriptPanel.hidden = !open;
    });
  }

  tourSeekBtns.forEach((btn) => {
    btn.addEventListener("click", () => {
      const t = Number.parseFloat(btn.dataset.tourSeek || "0");
      if (Number.isFinite(t)) seekTourTo(t);
    });
  });

  if (tourScrubberHitbox && tourScrubber) {
    let scrubbing = false;
    const seekFromPointer = (clientX) => {
      const rect = tourScrubber.getBoundingClientRect();
      if (rect.width <= 0) return;
      const ratio = Math.min(1, Math.max(0, (clientX - rect.left) / rect.width));
      seekTourTo(ratio * getTourDuration());
    };
    tourScrubberHitbox.addEventListener("pointerdown", (e) => {
      scrubbing = true;
      seekFromPointer(e.clientX);
      if (tourScrubberHitbox.setPointerCapture) {
        try { tourScrubberHitbox.setPointerCapture(e.pointerId); } catch (_) {}
      }
    });
    tourScrubberHitbox.addEventListener("pointermove", (e) => {
      if (scrubbing) seekFromPointer(e.clientX);
    });
    const endScrub = () => { scrubbing = false; };
    tourScrubberHitbox.addEventListener("pointerup", endScrub);
    tourScrubberHitbox.addEventListener("pointercancel", endScrub);
    tourScrubber.addEventListener("keydown", (e) => {
      const dur = getTourDuration();
      const cur = tourVideo ? (tourVideo.currentTime || 0) : 0;
      let next = null;
      if (e.key === "ArrowLeft") next = cur - 2;
      else if (e.key === "ArrowRight") next = cur + 2;
      else if (e.key === "PageDown") next = cur - 5;
      else if (e.key === "PageUp") next = cur + 5;
      else if (e.key === "Home") next = 0;
      else if (e.key === "End") next = dur;
      if (next !== null) {
        e.preventDefault();
        seekTourTo(next);
      }
    });
  }

  // Authentic Embedded Web UI Visual Gallery & Lightbox
  setupTablist("[data-gallery-view]", "aria-controls", "galleryView");

  const galleryThemeBtns = Array.from(document.querySelectorAll("[data-gallery-theme]"));
  const galleryOverviewWebp = document.getElementById("gallery-overview-webp");
  const galleryOverviewImg = document.getElementById("gallery-overview-img");
  const galleryOverviewCaption = document.getElementById("gallery-overview-caption");
  let galleryOverviewTheme = rootEl.getAttribute("data-theme") === "light" ? "light" : "dark";
  let galleryThemePinned = false;

  const OVERVIEW_CAPTURES = {
    dark: {
      webp: "./assets/media/ui-dashboard-dark-desktop.webp",
      png: "./assets/media/ui-dashboard-dark-desktop.png",
      alt: "JumpUp embedded Web UI desktop overview in Dark theme (illustrative capture from jumpup_ui_browser_harness)",
      captionHtml: "Desktop overview (<code>1440×900</code>, Dark capture) from <code>jumpup_ui_browser_harness</code> showing multi-WAN throughput header, interface status pills, and torrent queue table.",
      captionText: "Desktop overview (1440×900, Dark capture) from jumpup_ui_browser_harness showing multi-WAN throughput header, interface status pills, and torrent queue table.",
    },
    light: {
      webp: "./assets/media/ui-dashboard-light-desktop.webp",
      png: "./assets/media/ui-dashboard-light-desktop.png",
      alt: "JumpUp embedded Web UI desktop overview in Light theme (illustrative capture from jumpup_ui_browser_harness)",
      captionHtml: "Desktop overview (<code>1440×900</code>, Light capture) from <code>jumpup_ui_browser_harness</code> showing high-contrast Light theme dashboard and interface pills.",
      captionText: "Desktop overview (1440×900, Light capture) from jumpup_ui_browser_harness showing high-contrast Light theme dashboard and interface pills.",
    },
  };

  function setGalleryTheme(theme, isManual) {
    const t = theme === "light" ? "light" : "dark";
    if (isManual) galleryThemePinned = true;
    galleryOverviewTheme = t;
    const cap = OVERVIEW_CAPTURES[t];
    if (galleryOverviewWebp) galleryOverviewWebp.setAttribute("srcset", cap.webp);
    if (galleryOverviewImg) {
      galleryOverviewImg.src = cap.png;
      galleryOverviewImg.alt = cap.alt;
    }
    if (galleryOverviewCaption) galleryOverviewCaption.innerHTML = cap.captionHtml;
    galleryThemeBtns.forEach((b) => b.setAttribute("aria-pressed", String(b.dataset.galleryTheme === t)));
  }

  syncGalleryThemeWithPage = (pageTheme) => {
    if (!galleryThemePinned) setGalleryTheme(pageTheme, false);
  };
  setGalleryTheme(galleryOverviewTheme, false);
  galleryThemeBtns.forEach((b) => {
    b.addEventListener("click", () => setGalleryTheme(b.dataset.galleryTheme || "dark", true));
  });

  // Lightbox Dialog
  const mediaLightbox = document.getElementById("media-lightbox");
  const lightboxImg = document.getElementById("lightbox-img");
  const lightboxCaption = document.getElementById("lightbox-caption");
  const lightboxClose = document.getElementById("lightbox-close");
  let lightboxLastFocus = null;

  function openLightbox({ src, alt, caption, width, height }) {
    if (!mediaLightbox || !lightboxImg) return;
    lightboxLastFocus = document.activeElement;
    lightboxImg.src = src;
    lightboxImg.alt = alt || "Full-frame JumpUp Web UI capture";
    if (width && height) {
      lightboxImg.width = width;
      lightboxImg.height = height;
    }
    if (lightboxCaption) lightboxCaption.textContent = caption || "";
    mediaLightbox.hidden = false;
    if (lightboxClose) lightboxClose.focus();
  }

  function closeLightbox() {
    if (!mediaLightbox) return;
    mediaLightbox.hidden = true;
    if (lightboxLastFocus && typeof lightboxLastFocus.focus === "function") {
      lightboxLastFocus.focus();
    }
  }

  document.querySelectorAll(".gallery-zoom-btn").forEach((btn) => {
    btn.addEventListener("click", () => {
      if (btn.dataset.zoomTarget === "overview") {
        const cap = OVERVIEW_CAPTURES[galleryOverviewTheme];
        openLightbox({ src: cap.png, alt: cap.alt, caption: cap.captionText, width: 1440, height: 900 });
      } else {
        const src = btn.dataset.zoomSrc || "./assets/media/ui-dashboard-dark-desktop.png";
        const isMobile = src.includes("-mobile.");
        openLightbox({
          src,
          alt: btn.dataset.zoomAlt || "Full-frame JumpUp Web UI capture",
          caption: btn.dataset.zoomCaption || "",
          width: isMobile ? 390 : 1440,
          height: isMobile ? 844 : 900,
        });
      }
    });
  });

  if (lightboxClose) lightboxClose.addEventListener("click", closeLightbox);
  if (mediaLightbox) {
    mediaLightbox.addEventListener("click", (e) => {
      if (e.target === mediaLightbox) closeLightbox();
    });
  }

  // Real-Data Benchmark Visualizer (#benchmark-visualizer)
  const BENCH_METRICS = {
    avg: {
      scale: 60,
      e1: { pct: 63.09, text: "37.853 Mbps" },
      e1b: { pct: 67.54, text: "40.526 Mbps" },
      e3: { pct: 70.81, text: "42.483 Mbps" },
      noteHtml: "Showing average throughput (Mbps) from <code>docs/TEST_RESULTS.md</code> §4. Dual-WAN <code>E3</code> reached <code>42.483 Mbps</code> average and <code>59.436 Mbps</code> peak, finishing in <code>183.23s</code>.",
    },
    peak: {
      scale: 65,
      e1: { pct: 68.46, text: "44.496 Mbps" },
      e1b: { pct: 87.24, text: "56.705 Mbps" },
      e3: { pct: 91.44, text: "59.436 Mbps" },
      noteHtml: "Showing peak 1s throughput (Mbps) from <code>docs/TEST_RESULTS.md</code> §4. Dual-WAN <code>E3</code> peaked at <code>59.436 Mbps</code> (<code>wlan0</code> peak <code>28.863</code> + <code>enp0s20f0u2</code> peak <code>46.289</code>).",
    },
    time: {
      scale: 220,
      e1: { pct: 93.76, text: "206.27s" },
      e1b: { pct: 91.65, text: "201.64s" },
      e3: { pct: 83.29, text: "183.23s (fastest)" },
      noteHtml: "Showing total completion time (seconds, lower is faster) for the <code>794,820,608 B</code> <code>debian-13.8.0-amd64-netinst.iso</code> transfer: <code>E3</code> finished in <code>183.23s</code> vs. <code>206.27s</code> (<code>E1</code>) and <code>201.64s</code> (<code>E1b</code>).",
    },
  };

  const benchBtns = Array.from(document.querySelectorAll("[data-bench-metric]"));
  const benchFillE1 = document.getElementById("bench-fill-e1");
  const benchFillE1b = document.getElementById("bench-fill-e1b");
  const benchFillE3 = document.getElementById("bench-fill-e3");
  const benchValE1 = document.getElementById("bench-val-e1");
  const benchValE1b = document.getElementById("bench-val-e1b");
  const benchValE3 = document.getElementById("bench-val-e3");
  const benchNote = document.getElementById("bench-summary-note");

  function setBenchMetric(metricKey) {
    const m = BENCH_METRICS[metricKey] || BENCH_METRICS.avg;
    benchBtns.forEach((b) => b.setAttribute("aria-pressed", String(b.dataset.benchMetric === metricKey)));
    if (benchFillE1) benchFillE1.style.width = `${m.e1.pct}%`;
    if (benchFillE1b) benchFillE1b.style.width = `${m.e1b.pct}%`;
    if (benchFillE3) benchFillE3.style.width = `${m.e3.pct}%`;
    if (benchValE1) benchValE1.textContent = m.e1.text;
    if (benchValE1b) benchValE1b.textContent = m.e1b.text;
    if (benchValE3) benchValE3.textContent = m.e3.text;
    if (benchNote) benchNote.innerHTML = m.noteHtml;
  }

  benchBtns.forEach((b) => b.addEventListener("click", () => setBenchMetric(b.dataset.benchMetric || "avg")));
  setBenchMetric("avg");

  document.addEventListener("keydown", (e) => {
    const lightboxOpen = mediaLightbox && !mediaLightbox.hidden;
    if (lightboxOpen) {
      if (e.key === "Escape") {
        e.preventDefault();
        closeLightbox();
        return;
      }
      if (e.key === "Tab") {
        const dlg = mediaLightbox.querySelector(".lightbox-dialog");
        if (!dlg) return;
        const focusables = Array.from(
          dlg.querySelectorAll('button, [href], input, [tabindex]:not([tabindex="-1"])')
        ).filter((el) => !el.disabled && !el.hidden && el.offsetParent !== null);
        if (!focusables.length) return;
        const first = focusables[0];
        const last = focusables[focusables.length - 1];
        if (e.shiftKey) {
          if (document.activeElement === first || !dlg.contains(document.activeElement)) {
            e.preventDefault();
            last.focus();
          }
        } else if (document.activeElement === last || !dlg.contains(document.activeElement)) {
          e.preventDefault();
          first.focus();
        }
        return;
      }
      return;
    }

    const open = paletteBackdrop && !paletteBackdrop.hidden;
    if (open && e.key === "Escape") { e.preventDefault(); closePalette(); return; }
    if (open && e.key === "Tab") {
      const dialog = paletteBackdrop.querySelector(".cmd-palette");
      if (!dialog) return;
      const focusables = Array.from(
        dialog.querySelectorAll('input, button, [href], [tabindex]:not([tabindex="-1"])')
      ).filter((el) => !el.disabled && !el.hidden && el.offsetParent !== null);
      if (!focusables.length) return;
      const first = focusables[0];
      const last = focusables[focusables.length - 1];
      if (e.shiftKey) {
        if (document.activeElement === first || !dialog.contains(document.activeElement)) {
          e.preventDefault();
          last.focus();
        }
      } else if (document.activeElement === last || !dialog.contains(document.activeElement)) {
        e.preventDefault();
        first.focus();
      }
      return;
    }
    if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "k") { e.preventDefault(); if (open) closePalette(); else openPalette(); return; }
    const tag = (document.activeElement?.tagName || "").toLowerCase();
    if (tag !== "input" && tag !== "textarea" && tag !== "select" && !open && e.key === "/") { e.preventDefault(); openPalette(); }
  });
})();
