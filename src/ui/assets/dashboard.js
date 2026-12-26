(function() {
  "use strict";

  var API_BASE = "/api/v1/";
  var WAN_PALETTE_DARK = ["#5CC990", "#68A8E8", "#E6A852", "#E37A76", "#B392F0", "#45C7D4", "#ED8448", "#E283BE"];
  var WAN_PALETTE_LIGHT = ["#1E6B43", "#1F5E9C", "#9A5B0E", "#A6342F", "#6241A8", "#166E78", "#A44611", "#9B2F71"];

  var state = {
    theme: "dark",
    mcChartCollapsed: false,
    tabSettingsDirty: false,
    modSettingsDirty: false,
    mptcpDirty: false,
    state: null,
    status: null,
    disk: null,
    diskTimer: null,
    general: null,
    interfaces: [],
    torrents: [],
    alerts: [],
    mptcp: null,
    diagnostics: null,
    globalHistory: [],
    wanStackHistory: [],
    ifaceHistory: Object.create(null),
    torrentHistory: Object.create(null),
    wanColorSlot: Object.create(null),
    railNodes: Object.create(null),
    matrixRefs: Object.create(null),
    expandedWans: Object.create(null),
    showInactiveWans: false,
    flowCollapsed: false,
    sessionToggledWans: Object.create(null),
    lastActiveIfaceSig: "",
    mcChartMode: "dl",
    wansChartMode: "dl",
    mcHoverIdx: -1,
    wansHoverIdx: -1,
    addTorrentMode: "magnet",
    selectedBase64: "",
    selectedFileName: "",
    readingFilePromise: null,
    addingTorrent: false,
    activeTab: "torrents",
    filterStatus: "all",
    filterWan: "ALL",
    filterQuery: "",
    moreFiltersOpen: false,
    sortKey: "name",
    sortAsc: true,
    selectedIds: Object.create(null),
    inspectorId: "",
    inspectorTab: "general",
    inspectorData: null,
    pendingRemoveIds: [],
    focusStack: [],
    ws: null,
    wsConnected: false,
    wsReconnecting: false,
    wsBackoff: 1000,
    wsTimer: null,
    pollTimer: null,
    hadLiveSuccess: false,
    csrfToken: "",
    authRequired: false,
    authenticated: true,
    authUsername: "jumpup",
    hasPassword: false,
    hasToken: false,
    uiSettings: null,
    interfacesLoaded: false,
    onboardingStep: 1,
    onboardingAutoShown: false,
    daemonStopped: false,
    dirPickerTargetId: "",
    dirPickerCurrentPath: "",
    dirPickerParentPath: "",
    dirPickerWritable: true
  };

  function $(id) {
    return document.getElementById(id);
  }

  function makeEl(tag, cls, text) {
    var el = document.createElement(tag);
    if (cls) el.className = cls;
    if (text !== undefined && text !== null) el.textContent = String(text);
    return el;
  }

  function makeSvgEl(tag, attrs) {
    var ns = "http:" + "//www.w3.org/2000/svg";
    var el = typeof document.createElementNS === "function"
      ? document.createElementNS(ns, tag)
      : document.createElement(tag);
    if (attrs) {
      var keys = Object.keys(attrs);
      for (var i = 0; i < keys.length; i++) {
        el.setAttribute(keys[i], String(attrs[keys[i]]));
      }
    }
    return el;
  }

  function makeFolderSvg() {
    var svg = makeSvgEl("svg", {
      class: "ico dir-folder-ico",
      width: "15",
      height: "15",
      viewBox: "0 0 16 16",
      fill: "none",
      stroke: "currentColor",
      "stroke-width": "1.6",
      "stroke-linecap": "round",
      "stroke-linejoin": "round",
      "aria-hidden": "true"
    });
    svg.appendChild(makeSvgEl("path", {
      d: "M1.8 4.2A1.2 1.2 0 0 1 3 3h3l1.4 1.5H13A1.2 1.2 0 0 1 14.2 5.7v6.1A1.2 1.2 0 0 1 13 13H3a1.2 1.2 0 0 1-1.2-1.2V4.2Z"
    }));
    return svg;
  }

  function fmtBytes(b) {
    var v = Number(b) || 0;
    if (v < 1024) return v.toFixed(0) + " B";
    var units = ["KiB", "MiB", "GiB", "TiB"];
    var idx = -1;
    while (v >= 1024 && idx + 1 < units.length) {
      v /= 1024;
      idx++;
    }
    return v.toFixed(v >= 100 ? 0 : (v >= 10 ? 1 : 2)) + " " + units[idx];
  }

  function fmtRate(bytesPerSec) {
    return fmtBytes(bytesPerSec) + "/s";
  }

  function bitsPerSecToBytesPerSec(bps) {
    var n = Number(bps);
    return isFinite(n) && n > 0 ? (n / 8) : 0;
  }

  function fmtSpeedPreview(kib) {
    var n = Number(kib) || 0;
    if (n <= 0) return "Unlimited";
    return "= " + fmtRate(n * 1024);
  }

  function fmtLocalTime(al) {
    var raw = (al && (al.timestamp || al.timestamp_ms)) || "";
    if (!raw) return "--";
    var dt = new Date(al.timestamp_ms != null ? Number(al.timestamp_ms) : raw);
    if (isNaN(dt.getTime())) return String(raw);
    var hh = String(dt.getHours()).padStart(2, "0");
    var mm = String(dt.getMinutes()).padStart(2, "0");
    var ss = String(dt.getSeconds()).padStart(2, "0");
    return hh + ":" + mm + ":" + ss;
  }

  function copyTextSafely(text, successMsg) {
    var val = String(text || "");
    if (!val) return;
    if (typeof navigator !== "undefined" && navigator.clipboard && typeof navigator.clipboard.writeText === "function") {
      navigator.clipboard.writeText(val).then(function() {
        toast(successMsg || "Copied to clipboard", "success");
      }).catch(function() {
        toast("Unable to copy automatically — select text to copy", "warn");
      });
    } else {
      toast("Clipboard unavailable in this browser context", "warn");
    }
  }

  function isConnectedToDom(el) {
    if (!el) return false;
    if (typeof el.isConnected === "boolean") return el.isConnected;
    if (typeof document === "undefined") return false;
    var cur = el;
    while (cur) {
      if (cur === document.documentElement || cur === document.body) return true;
      cur = cur.parentNode;
    }
    return false;
  }

  function isElementHidden(el) {
    if (!el) return true;
    if (el.classList && typeof el.classList.contains === "function" && el.classList.contains("hidden")) {
      return true;
    }
    return Boolean(el.hidden);
  }

  function isAnyModalOrInspectorOpen() {
    var ids = [
      "auth-login-modal",
      "onboarding-modal",
      "add-torrent-modal",
      "confirm-remove-modal",
      "settings-modal",
      "confirm-quit-modal",
      "dir-picker-modal",
      "torrent-inspector"
    ];
    for (var i = 0; i < ids.length; i++) {
      var el = $(ids[i]);
      if (el && !isElementHidden(el)) return true;
    }
    return false;
  }

  function captureFocusDescriptor(el) {
    if (!el) return null;
    var tid = "";
    var role = "";
    var cur = el;
    while (cur) {
      if (!tid && cur.tagName && cur.tagName.toUpperCase() === "TR" && typeof cur.getAttribute === "function") {
        var attrTid = cur.getAttribute("data-torrent-id");
        if (attrTid) {
          tid = attrTid;
          break;
        }
      }
      cur = cur.parentNode;
    }
    if (tid) {
      if (el.tagName && el.tagName.toUpperCase() === "TR") role = "row";
      else if (typeof el.getAttribute === "function") role = el.getAttribute("data-focus-role") || "";
    }
    return { el: el, tid: tid, role: role, id: el.id || "" };
  }

  function pushFocus() {
    if (typeof document === "undefined" || !document.activeElement) return;
    var active = document.activeElement;
    if (active === document.body || active === document.documentElement) return;
    var desc = captureFocusDescriptor(active);
    if (desc) state.focusStack.push(desc);
  }

  function discardTopFocusIf(el) {
    if (!state.focusStack.length) return;
    var top = state.focusStack[state.focusStack.length - 1];
    if (top && top.el === el) state.focusStack.pop();
  }

  function focusElementSafely(el, opts) {
    if (el && typeof el.focus === "function") {
      try {
        if (opts && opts.preventScroll) el.focus({ preventScroll: true });
        else el.focus();
      } catch (_e) {
        try {
          el.focus();
        } catch (_e2) {}
      }
    }
  }

  function findTorrentFocusTarget(tid, role) {
    var tbody = $("torrents-tbody");
    if (!tbody || !tid) return null;
    var rows = typeof tbody.querySelectorAll === "function" ? tbody.querySelectorAll("tr.torrent-row") : [];
    for (var i = 0; i < rows.length; i++) {
      var r = rows[i];
      if (r.getAttribute && r.getAttribute("data-torrent-id") === tid) {
        if (!role || role === "row") return r;
        var btns = typeof r.querySelectorAll === "function" ? r.querySelectorAll("input, button") : [];
        for (var j = 0; j < btns.length; j++) {
          if (btns[j].getAttribute && btns[j].getAttribute("data-focus-role") === role) {
            return btns[j];
          }
        }
        return r;
      }
    }
    return null;
  }

  function popFocus(fallbackEl) {
    while (state.focusStack.length > 0) {
      var item = state.focusStack.pop();
      if (!item || !item.el) continue;
      if (typeof item.el.focus === "function" && isConnectedToDom(item.el)) {
        focusElementSafely(item.el);
        return true;
      }
      if (item.tid) {
        var rowTarget = findTorrentFocusTarget(item.tid, item.role);
        if (rowTarget && isConnectedToDom(rowTarget)) {
          focusElementSafely(rowTarget);
          return true;
        }
      }
      if (item.id === "btn-empty-add-torrent") {
        var emptyCta = $("btn-empty-add-torrent") || $("btn-open-new-modal");
        if (emptyCta && isConnectedToDom(emptyCta)) {
          focusElementSafely(emptyCta);
          return true;
        }
      }
      if (item.id === "btn-reset-filters") {
        var resetCta = $("btn-reset-filters") || $("filter-query");
        if (resetCta && isConnectedToDom(resetCta)) {
          focusElementSafely(resetCta);
          return true;
        }
      }
    }
    if (fallbackEl && isConnectedToDom(fallbackEl)) {
      focusElementSafely(fallbackEl);
      return true;
    }
    return false;
  }

  function updateDocumentTitle() {
    if (typeof document === "undefined") return;
    if (state.daemonStopped || (state.authRequired && !state.authenticated)) {
      document.title = "JumpUp";
      return;
    }
    var st = state.status;
    var dlRate = st && st.dl_rate != null ? (Number(st.dl_rate) || 0) : 0;
    var ulRate = st && st.ul_rate != null ? (Number(st.ul_rate) || 0) : 0;
    var activeTorrents = st && st.active_torrents != null ? (Number(st.active_torrents) || 0) : 0;
    if (!st && Array.isArray(state.torrents) && state.torrents.length > 0) {
      for (var i = 0; i < state.torrents.length; i++) {
        var t = state.torrents[i];
        if (!t) continue;
        var tDl = Number(t.dl_rate) || 0;
        var tUl = Number(t.ul_rate) || 0;
        dlRate += tDl;
        ulRate += tUl;
        var paused = Boolean(t.paused) || String(t.state || "").toLowerCase() === "paused";
        if (!paused && (tDl > 0 || tUl > 0)) activeTorrents++;
      }
    }
    if (dlRate > 0) {
      document.title = "\u2193 " + fmtRate(dlRate) + " \u00b7 JumpUp";
    } else if (ulRate > 0) {
      document.title = "\u2191 " + fmtRate(ulRate) + " \u00b7 JumpUp";
    } else if (activeTorrents > 0) {
      document.title = activeTorrents + " active \u00b7 JumpUp";
    } else {
      document.title = "JumpUp";
    }
  }

  function friendlyTypeLabel(rawType, ifname) {
    var t = String(rawType || "").toLowerCase();
    if (t === "usbtether" || t === "usb_tether" || t === "usb") return "USB Tethering";
    if (t === "wifi" || t === "wi-fi" || t === "wlan") return "Wi-Fi";
    if (t === "ethernet" || t === "eth") return "Ethernet";
    if (t === "wwan" || t === "cellular" || t === "lte" || t === "5g") return "Cellular";
    if (t === "virtual" || t === "vpn" || t === "tun" || t === "tap") return "Virtual Network";
    if (t === "loopback") return "Loopback";
    var n = String(ifname || "");
    if (/^wl/i.test(n)) return "Wi-Fi";
    if (/^(usb|rndis)/i.test(n) || /u\d+$/i.test(n)) return "USB Tethering";
    if (/^ww/i.test(n)) return "Cellular";
    if (/^(en|eth)/i.test(n)) return "Ethernet";
    if (/^(tun|tap|wg|docker|br-|veth)/i.test(n)) return "Virtual Network";
    if (/^lo$/i.test(n)) return "Loopback";
    return "Connection";
  }

  function shortIfaceLabel(iface, ifname) {
    var full = friendlyIfaceLabel(iface || ifname);
    if (full === "USB Tethering") return "USB";
    if (full === "Virtual Network") return "VPN";
    return full;
  }

  function friendlyIfaceLabel(iface) {
    if (!iface) return "Connection";
    var name = typeof iface === "string" ? iface : (iface.ifname || iface.name || "");
    var rawType = typeof iface === "object" ? iface.type : "";
    return friendlyTypeLabel(rawType, name);
  }

  function humanWanState(st, enabled) {
    var s = String(st || "DOWN").toUpperCase();
    if (enabled === false || s === "DISABLED_BY_USER") {
      return { label: "Paused", cls: "pill" };
    }
    if (s === "UP_HEALTHY") {
      return { label: "Online", cls: "pill pill-live" };
    }
    if (s === "WARMUP") {
      return { label: "Connecting", cls: "pill pill-warn" };
    }
    if (s === "DEGRADED") {
      return { label: "Slow", cls: "pill pill-warn" };
    }
    return { label: "Offline", cls: "pill pill-err" };
  }

  function isConnectionActive(inf) {
    if (!inf) return false;
    var st = String(inf.state || "DOWN").toUpperCase();
    return inf.enabled !== false && st !== "DISABLED_BY_USER" && st !== "DOWN";
  }

  function isPausedPhysicalConnection(inf) {
    if (!inf) return false;
    var st = String(inf.state || "DOWN").toUpperCase();
    if (inf.enabled !== false && st !== "DISABLED_BY_USER") return false;
    var typ = String(inf.type || "").toLowerCase();
    if (typ === "virtual" || typ === "loopback") return false;
    var hasAddr = (Array.isArray(inf.ipv4_addrs) && inf.ipv4_addrs.length > 0) ||
      (Array.isArray(inf.ipv6_addrs) && inf.ipv6_addrs.length > 0);
    return Boolean(inf.carrier_up) || hasAddr;
  }

  function countActiveConnections(list) {
    var arr = Array.isArray(list) ? list : [];
    var active = 0;
    for (var i = 0; i < arr.length; i++) {
      if (isConnectionActive(arr[i])) active++;
    }
    return active;
  }

  function updateHeaderStatusBadge() {
    var badge = $("ws-badge");
    var txt = $("ws-status-text");
    if (!badge || !txt) return;
    if (state.daemonStopped) {
      badge.className = "pill";
      txt.textContent = "Stopped";
      return;
    }
    if (state.wsConnected) {
      var st = state.status || {};
      var caps = st.capabilities || {};
      var activeConns = countActiveConnections(state.interfaces);
      var connWord = activeConns === 1 ? "Connection" : "Connections";
      if (st.all_wans_down_paused) {
        badge.className = "pill pill-warn";
        txt.textContent = "Protected \u00b7 Paused (No Connections)";
      } else {
        badge.className = activeConns > 0 ? "pill pill-live" : "pill pill-warn";
        var prefix = caps.antileak_supported !== false ? "Protected \u00b7 " : "";
        txt.textContent = prefix + activeConns + " " + connWord + " Active";
      }
      return;
    }
    badge.className = "pill pill-warn";
    txt.textContent = state.wsReconnecting ? "Reconnecting\u2026" : "Connecting\u2026";
  }

  function fmtEta(sec) {
    var s = Number(sec);
    if (!isFinite(s) || s < 0) return "\u2014";
    if (s < 60) return Math.round(s) + "s";
    var m = Math.floor(s / 60);
    var rem = Math.round(s % 60);
    if (m < 60) return m + "m " + rem + "s";
    var h = Math.floor(m / 60);
    if (h < 48) return h + "h " + (m % 60) + "m";
    var d = Math.floor(h / 24);
    return d + "d " + (h % 24) + "h";
  }

  function fmtHexMark(m) {
    var n = Number(m) || 0;
    return n > 0 ? "0x" + n.toString(16) : "0x0";
  }

  function getWanPalette() {
    return state.theme === "light" ? WAN_PALETTE_LIGHT : WAN_PALETTE_DARK;
  }

  function assignWanSlots(ifaces) {
    var palLen = WAN_PALETTE_DARK.length;
    var activeNames = Object.create(null);
    var ordered = [];
    for (var i = 0; i < ifaces.length; i++) {
      var inf = ifaces[i];
      var name = inf && (inf.ifname || inf.name);
      if (!name) continue;
      var active = isConnectionActive(inf) || Boolean(inf.is_eligible_wan);
      if (active) activeNames[name] = true;
      ordered.push({ name: name, priority: active ? 0 : 1 });
    }
    ordered.sort(function(a, b) {
      if (a.priority !== b.priority) return a.priority - b.priority;
      return a.name < b.name ? -1 : (a.name > b.name ? 1 : 0);
    });

    var activeUsed = Object.create(null);
    for (var a = 0; a < ordered.length; a++) {
      if (ordered[a].priority !== 0) break;
      var nm = ordered[a].name;
      if (state.wanColorSlot[nm] !== undefined) {
        var existingSlot = state.wanColorSlot[nm] % palLen;
        if (!activeUsed[existingSlot]) {
          activeUsed[existingSlot] = true;
          continue;
        }
        delete state.wanColorSlot[nm];
      }
    }

    var allCounts = [];
    for (var s = 0; s < palLen; s++) allCounts.push(0);
    var prevKeys = Object.keys(state.wanColorSlot);
    for (var k = 0; k < prevKeys.length; k++) {
      var kn = prevKeys[k];
      var sl = state.wanColorSlot[kn] % palLen;
      if (activeNames[kn]) allCounts[sl]++;
    }

    for (var j = 0; j < ordered.length; j++) {
      var item = ordered[j];
      if (state.wanColorSlot[item.name] !== undefined &&
          (item.priority !== 0 || activeUsed[state.wanColorSlot[item.name] % palLen])) {
        continue;
      }
      var h = 0;
      for (var c = 0; c < item.name.length; c++) h = (h * 31 + item.name.charCodeAt(c)) >>> 0;
      var bestSlot = h % palLen;
      if (item.priority === 0) {
        var tries = 0;
        while (activeUsed[bestSlot] && tries < palLen) {
          bestSlot = (bestSlot + 1) % palLen;
          tries++;
        }
        activeUsed[bestSlot] = true;
        allCounts[bestSlot]++;
      } else {
        var minCount = allCounts[bestSlot];
        for (var t = 1; t < palLen; t++) {
          var cand = (h + t) % palLen;
          if (allCounts[cand] < minCount) {
            minCount = allCounts[cand];
            bestSlot = cand;
          }
        }
        allCounts[bestSlot]++;
      }
      state.wanColorSlot[item.name] = bestSlot;
    }
  }

  function wanColor(name, idxHint) {
    var pal = getWanPalette();
    var str = String(name || "");
    if (state.wanColorSlot[str] !== undefined) {
      return pal[state.wanColorSlot[str] % pal.length];
    }
    var h = 0;
    for (var i = 0; i < str.length; i++) h = (h * 31 + str.charCodeAt(i)) >>> 0;
    var slot = typeof idxHint === "number" ? idxHint : h;
    return pal[slot % pal.length];
  }

  function humanizeError(payloadOrErr) {
    if (!payloadOrErr) return "An unexpected error occurred.";
    var obj = null;
    if (typeof payloadOrErr === "string") {
      var trimmed = payloadOrErr.trim();
      if (trimmed.charAt(0) === "{") {
        try {
          obj = JSON.parse(trimmed);
        } catch (_e) {
          obj = null;
        }
      }
      if (!obj) return trimmed || "An unexpected error occurred.";
    } else if (payloadOrErr && payloadOrErr.payload && typeof payloadOrErr.payload === "object") {
      obj = payloadOrErr.payload;
    } else if (payloadOrErr instanceof Error) {
      return payloadOrErr.message || "Request failed";
    } else if (typeof payloadOrErr === "object") {
      obj = payloadOrErr;
    }
    if (obj) {
      var msg = obj.error || obj.message || obj.error_code || "Request failed";
      var hint = obj.error_hint || obj.hint || "";
      if (hint && String(msg).indexOf(hint) === -1) {
        return String(msg) + " \u2014 " + String(hint);
      }
      return String(msg);
    }
    return String(payloadOrErr);
  }

  function toast(msg, kind) {
    var box = $("toast-box");
    if (!box) return;
    var el = makeEl("div", "toast" + (kind ? " toast-" + kind : ""), msg);
    box.appendChild(el);
    setTimeout(function() {
      if (el.parentNode) el.parentNode.removeChild(el);
    }, 4200);
  }

  function applyTheme(theme) {
    var t = theme === "light" ? "light" : "dark";
    state.theme = t;
    document.documentElement.setAttribute("data-theme", t);
    var lbl = $("theme-toggle-label");
    var sunIco = $("theme-icon-sun");
    var moonIco = $("theme-icon-moon");
    if (lbl) lbl.textContent = t === "dark" ? "Light Theme" : "Dark Theme";
    else if ($("btn-theme-toggle")) $("btn-theme-toggle").textContent = t === "dark" ? "Light Theme" : "Dark Theme";
    if (sunIco) sunIco.classList.toggle("hidden", t !== "dark");
    if (moonIco) moonIco.classList.toggle("hidden", t !== "light");
    if (typeof localStorage !== "undefined") {
      try {
        localStorage.setItem("jumpup_theme", t);
      } catch (_e) {}
    }
    renderInterfaces(state.interfaces);
    renderTorrents(state.torrents);
    updateStackedCharts();
    renderTrafficFlow();
    if (state.inspectorId && state.inspectorTab === "speed") {
      renderInspectorSpeedChart(state.inspectorId);
    }
  }

  function initTheme() {
    var saved = "";
    if (typeof localStorage !== "undefined") {
      try {
        saved = localStorage.getItem("jumpup_theme") || "";
      } catch (_e) {}
    }
    if (!saved && typeof window !== "undefined" && typeof window.matchMedia === "function") {
      try {
        if (window.matchMedia("(prefers-color-scheme: light)").matches) saved = "light";
      } catch (_e) {}
    }
    applyTheme(saved || "dark");
  }

  function setMcChartCollapsed(collapsed) {
    state.mcChartCollapsed = Boolean(collapsed);
    var box = $("mc-chart-collapsible");
    var btn = $("btn-toggle-mc-chart");
    if (box) box.classList.toggle("hidden", state.mcChartCollapsed);
    if (btn) {
      btn.setAttribute("aria-expanded", state.mcChartCollapsed ? "false" : "true");
      btn.textContent = state.mcChartCollapsed ? "Show chart" : "Hide chart";
    }
    if (typeof localStorage !== "undefined") {
      try {
        localStorage.setItem("jumpup_mc_chart_collapsed", state.mcChartCollapsed ? "1" : "0");
      } catch (_e) {}
    }
    if (!state.mcChartCollapsed) updateStackedCharts();
  }

  function initMcChartCollapse() {
    var saved = false;
    if (typeof localStorage !== "undefined") {
      try {
        saved = localStorage.getItem("jumpup_mc_chart_collapsed") === "1";
      } catch (_e) {}
    }
    setMcChartCollapsed(saved);
  }

  function setFlowCollapsed(collapsed) {
    state.flowCollapsed = Boolean(collapsed);
    var box = $("flow-collapsible");
    var btn = $("btn-toggle-flow");
    if (box) box.classList.toggle("hidden", state.flowCollapsed);
    if (btn) {
      btn.setAttribute("aria-expanded", state.flowCollapsed ? "false" : "true");
      btn.textContent = state.flowCollapsed ? "Show" : "Hide";
    }
    if (typeof localStorage !== "undefined") {
      try {
        localStorage.setItem("jumpup_flow_collapsed", state.flowCollapsed ? "1" : "0");
      } catch (_e) {}
    }
    if (!state.flowCollapsed) renderTrafficFlow();
  }

  function initFlowCollapse() {
    var saved = false;
    if (typeof localStorage !== "undefined") {
      try {
        saved = localStorage.getItem("jumpup_flow_collapsed") === "1";
      } catch (_e) {}
    }
    setFlowCollapsed(saved);
  }

  function switchTab(tab) {
    if (state.moreFiltersOpen) setMoreFiltersOpen(false);
    state.activeTab = tab;
    var tabs = [
      { id: "torrents", btn: "tab-btn-torrents", panel: "panel-torrents" },
      { id: "wans", btn: "tab-btn-wans", panel: "panel-wans" },
      { id: "settings", btn: "tab-btn-settings", panel: "panel-settings" },
      { id: "alerts", btn: "tab-btn-alerts", panel: "panel-alerts" },
      { id: "diagnostics", btn: "tab-btn-diag", panel: "panel-diagnostics" }
    ];
    for (var i = 0; i < tabs.length; i++) {
      var p = $(tabs[i].panel);
      var b = $(tabs[i].btn);
      var active = tabs[i].id === tab;
      if (p) p.classList.toggle("hidden", !active);
      if (b) {
        b.classList.toggle("active", active);
        b.setAttribute("aria-selected", active ? "true" : "false");
      }
    }
    if (tab === "wans") {
      updateStackedCharts();
      renderTrafficFlow();
    }
    if (tab === "diagnostics") refreshDiagnostics();
    if (tab === "alerts") refreshAlerts();
    if (tab === "settings") refreshSettings();
  }

  async function refreshCsrfToken() {
    try {
      var res = await apiJson("/api/v1/auth/status", "GET", undefined, { skipAuthRedirect: true });
      if (res && typeof res === "object" && res.csrf_token) {
        state.csrfToken = res.csrf_token;
      }
    } catch (_e) {}
  }

  async function apiJson(relPath, method, body, opts) {
    var cleanPath = relPath.indexOf("/api/v1/") === 0 ? relPath : (API_BASE + relPath.replace(/^\/+/, ""));
    var url = cleanPath;
    var upperMethod = (method || "GET").toUpperCase();
    var isMutating = upperMethod === "POST" || upperMethod === "PUT" || upperMethod === "PATCH" || upperMethod === "DELETE";
    var init = { method: upperMethod, headers: {} };
    if (isMutating) {
      init.headers["Content-Type"] = "application/json";
      if (state.csrfToken) {
        init.headers["X-CSRF-Token"] = state.csrfToken;
      }
      if (body !== undefined) {
        init.body = JSON.stringify(body);
      }
    }
    var resp = await fetch(url, init);
    var txt = await resp.text();
    var data = null;
    try {
      data = txt ? JSON.parse(txt) : null;
    } catch (_e) {
      data = null;
    }
    if (resp.status === 403 && isMutating && data && data.error_code === "csrf_invalid" && !(opts && opts._csrfRetried)) {
      await refreshCsrfToken();
      var retryOpts = Object.assign({}, opts || {}, { _csrfRetried: true });
      return apiJson(relPath, method, body, retryOpts);
    }
    if (resp.status === 401) {
      var authMsg = humanizeError(data || { error: "Authentication required" });
      if (!opts || !opts.skipAuthRedirect) {
        handleAuthRequired(authMsg);
      }
      var authErr = new Error(authMsg);
      authErr.status = 401;
      authErr.payload = data;
      throw authErr;
    }
    if (!resp.ok) {
      var errMsg = humanizeError(data || ("HTTP " + resp.status));
      var err = new Error(errMsg);
      err.status = resp.status;
      err.payload = data;
      throw err;
    }
    if (!state.daemonStopped) {
      state.hadLiveSuccess = true;
      var offBanner = $("offline-banner");
      if (offBanner) offBanner.classList.add("hidden");
    }
    return data;
  }

  // ============================================================================
  // Multi-WAN Stacked Throughput Charts
  // ============================================================================

  function pushWanHistorySample(ifaces) {
    var entry = {
      ts: Date.now(),
      dlTotal: 0,
      ulTotal: 0,
      byIface: Object.create(null)
    };
    for (var i = 0; i < ifaces.length; i++) {
      var iface = ifaces[i];
      var name = iface.ifname || iface.name || ("iface" + i);
      var rx = bitsPerSecToBytesPerSec(iface.rx_bps);
      var tx = bitsPerSecToBytesPerSec(iface.tx_bps);
      entry.byIface[name] = { rx: rx, tx: tx };
      entry.dlTotal += rx;
      entry.ulTotal += tx;
      if (!state.ifaceHistory[name]) state.ifaceHistory[name] = [];
      state.ifaceHistory[name].push({ rx: rx, tx: tx });
      if (state.ifaceHistory[name].length > 120) state.ifaceHistory[name].shift();
    }
    state.wanStackHistory.push(entry);
    if (state.wanStackHistory.length > 120) state.wanStackHistory.shift();
  }

  function getActiveInterfaces(allList) {
    var list = Array.isArray(allList) ? allList : [];
    var enabledUp = [];
    for (var i = 0; i < list.length; i++) {
      var inf = list[i];
      if (isConnectionActive(inf)) enabledUp.push(inf);
    }
    return enabledUp;
  }

  function renderStackedChartInto(cfg) {
    var svg = $(cfg.svgId);
    var layersG = $(cfg.layersId);
    var totalLine = $(cfg.totalLineId);
    var legendEl = $(cfg.legendId);
    var yMaxEl = $(cfg.yMaxId);
    var yMidEl = $(cfg.yMidId);
    var totalReadout = $(cfg.totalId);
    var peakReadout = cfg.peakId ? $(cfg.peakId) : null;
    if (!svg || !layersG) return;

    var allHist = state.wanStackHistory;
    var hist = allHist.length > cfg.windowSamples
      ? allHist.slice(allHist.length - cfg.windowSamples)
      : allHist.slice();

    var ifaces = getActiveInterfaces(state.interfaces);
    var ifaceNames = [];
    for (var i = 0; i < ifaces.length; i++) {
      ifaceNames.push(ifaces[i].ifname || ifaces[i].name || ("iface" + i));
    }

    var isDl = cfg.mode === "dl";
    var curTotal = 0;
    var peakBytes = 0;
    if (hist.length > 0) {
      var lastSample = hist[hist.length - 1];
      curTotal = isDl ? lastSample.dlTotal : lastSample.ulTotal;
      for (var h = 0; h < hist.length; h++) {
        var tot = isDl ? hist[h].dlTotal : hist[h].ulTotal;
        if (tot > peakBytes) peakBytes = tot;
      }
    }
    if (totalReadout) totalReadout.textContent = fmtRate(curTotal);
    if (peakReadout) peakReadout.textContent = fmtRate(peakBytes);

    var maxBytes = Math.max(1024, peakBytes * 1.18);
    if (yMaxEl) yMaxEl.textContent = fmtRate(maxBytes);
    if (yMidEl) yMidEl.textContent = fmtRate(maxBytes / 2);

    layersG.innerHTML = "";
    var maxSlots = Math.max(2, cfg.windowSamples);
    if (hist.length >= 1 && ifaceNames.length > 0) {
      var n = hist.length;
      var cumulative = [];
      for (var p = 0; p < n; p++) cumulative.push(0);

      for (var w = 0; w < ifaceNames.length; w++) {
        var wName = ifaceNames[w];
        var col = wanColor(wName, w);
        var topPts = [];
        var botPts = [];
        for (var j = 0; j < n; j++) {
          var sample = hist[j];
          var val = sample.byIface[wName]
            ? (isDl ? sample.byIface[wName].rx : sample.byIface[wName].tx)
            : 0;
          var prevSum = cumulative[j];
          var nextSum = prevSum + val;
          cumulative[j] = nextSum;
          var slotIdx = maxSlots - n + j;
          var x = cfg.x0 + (slotIdx / (maxSlots - 1)) * cfg.w;
          var yBot = cfg.yBot - (prevSum / maxBytes) * cfg.h;
          var yTop = cfg.yBot - (nextSum / maxBytes) * cfg.h;
          topPts.push(x.toFixed(1) + "," + yTop.toFixed(1));
          botPts.unshift(x.toFixed(1) + "," + yBot.toFixed(1));
        }
        if (n === 1) {
          var xRight = cfg.x0 + cfg.w;
          var xLeftSingle = Math.max(cfg.x0, xRight - 8);
          var prev0 = 0;
          for (var w0 = 0; w0 < w; w0++) {
            var s0 = hist[0].byIface[ifaceNames[w0]];
            prev0 += s0 ? (isDl ? s0.rx : s0.tx) : 0;
          }
          var cur0 = hist[0].byIface[wName] ? (isDl ? hist[0].byIface[wName].rx : hist[0].byIface[wName].tx) : 0;
          var yB0 = cfg.yBot - (prev0 / maxBytes) * cfg.h;
          var yT0 = cfg.yBot - ((prev0 + cur0) / maxBytes) * cfg.h;
          topPts = [xLeftSingle.toFixed(1) + "," + yT0.toFixed(1), xRight.toFixed(1) + "," + yT0.toFixed(1)];
          botPts = [xRight.toFixed(1) + "," + yB0.toFixed(1), xLeftSingle.toFixed(1) + "," + yB0.toFixed(1)];
        }
        var poly = makeSvgEl("polygon", {
          points: topPts.concat(botPts).join(" "),
          fill: col,
          "fill-opacity": state.theme === "light" ? "0.42" : "0.34",
          stroke: col,
          "stroke-width": "1.35"
        });
        layersG.appendChild(poly);
      }

      if (totalLine) {
        var totPts = [];
        for (var t = 0; t < n; t++) {
          var tSlot = maxSlots - n + t;
          var tx = cfg.x0 + (tSlot / (maxSlots - 1)) * cfg.w;
          var ty = cfg.yBot - (cumulative[t] / maxBytes) * cfg.h;
          totPts.push(tx.toFixed(1) + "," + ty.toFixed(1));
        }
        if (n === 1) {
          var xR0 = cfg.x0 + cfg.w;
          var xL0 = Math.max(cfg.x0, xR0 - 8);
          var ty0 = cfg.yBot - (cumulative[0] / maxBytes) * cfg.h;
          totPts = [xL0.toFixed(1) + "," + ty0.toFixed(1), xR0.toFixed(1) + "," + ty0.toFixed(1)];
        }
        totalLine.setAttribute("points", totPts.join(" "));
      }
    } else if (totalLine) {
      totalLine.setAttribute("points", "");
    }

    if (legendEl) {
      legendEl.innerHTML = "";
      for (var l = 0; l < ifaces.length; l++) {
        var inf = ifaces[l];
        var lName = inf.ifname || inf.name || ("iface" + l);
        var lLabel = friendlyIfaceLabel(inf);
        var rate = isDl ? bitsPerSecToBytesPerSec(inf.rx_bps) : bitsPerSecToBytesPerSec(inf.tx_bps);
        var item = makeEl("span", "legend-item");
        item.title = lLabel + " (" + lName + ")";
        var sw = makeEl("span", "swatch");
        sw.style.background = wanColor(lName, l);
        item.appendChild(sw);
        item.appendChild(document.createTextNode(lLabel + " "));
        item.appendChild(makeEl("span", "muted-text", lName + " "));
        item.appendChild(makeEl("strong", "", fmtRate(rate)));
        legendEl.appendChild(item);
      }
    }

    updateChartHoverDisplay(cfg, hist, ifaceNames, isDl);
  }

  function updateChartHoverDisplay(cfg, hist, ifaceNames, isDl) {
    var cross = $(cfg.crosshairId);
    var tip = $(cfg.tooltipId);
    if (!cross || !tip) return;
    var idx = cfg.hoverIdx;
    if (idx < 0 || idx >= hist.length || hist.length < 2) {
      cross.classList.add("hidden");
      tip.classList.add("hidden");
      return;
    }
    var maxSlots = Math.max(2, cfg.windowSamples);
    var slotIdx = maxSlots - hist.length + idx;
    var x = cfg.x0 + (slotIdx / (maxSlots - 1)) * cfg.w;
    cross.setAttribute("x1", x.toFixed(1));
    cross.setAttribute("x2", x.toFixed(1));
    cross.classList.remove("hidden");

    var sample = hist[idx];
    var secAgo = hist.length - 1 - idx;
    tip.innerHTML = "";
    tip.appendChild(makeEl("div", "tooltip-row", secAgo === 0 ? "now" : ("-" + secAgo + "s")));
    var sum = isDl ? sample.dlTotal : sample.ulTotal;
    var totRow = makeEl("div", "tooltip-row");
    totRow.appendChild(makeEl("span", "", "Total"));
    totRow.appendChild(makeEl("strong", "", fmtRate(sum)));
    tip.appendChild(totRow);

    for (var i = 0; i < ifaceNames.length; i++) {
      var nm = ifaceNames[i];
      var infObj = findInterfaceByName(nm);
      var lblText = friendlyIfaceLabel(infObj || nm) + " (" + nm + ")";
      var val = sample.byIface[nm] ? (isDl ? sample.byIface[nm].rx : sample.byIface[nm].tx) : 0;
      var row = makeEl("div", "tooltip-row");
      var lbl = makeEl("span", "tooltip-lbl");
      var sw = makeEl("span", "swatch");
      sw.style.background = wanColor(nm, i);
      lbl.appendChild(sw);
      lbl.appendChild(document.createTextNode(lblText));
      row.appendChild(lbl);
      row.appendChild(makeEl("strong", "", fmtRate(val)));
      tip.appendChild(row);
    }
    tip.classList.remove("hidden");
  }

  function updateStackedCharts() {
    if (!state.mcChartCollapsed) {
      renderStackedChartInto({
        svgId: "mc-chart-svg",
        layersId: "mc-stacked-layers",
        totalLineId: "mc-total-line",
        legendId: "mc-chart-legend",
        yMaxId: "mc-y-max",
        yMidId: "mc-y-mid",
        totalId: "mc-chart-total",
        peakId: "mc-chart-peak",
        crosshairId: "mc-crosshair",
        tooltipId: "mc-chart-tooltip",
        hoverIdx: state.mcHoverIdx,
        mode: state.mcChartMode,
        windowSamples: 60,
        x0: 64,
        w: 604,
        yBot: 146,
        h: 132
      });
    }

    if (state.activeTab === "wans") {
      renderStackedChartInto({
        svgId: "wans-chart-svg",
        layersId: "wans-stacked-layers",
        totalLineId: "wans-total-line",
        legendId: "wans-chart-legend",
        yMaxId: "wans-y-max",
        yMidId: "wans-y-mid",
        totalId: "wans-chart-total",
        peakId: null,
        crosshairId: "wans-crosshair",
        tooltipId: "wans-chart-tooltip",
        hoverIdx: state.wansHoverIdx,
        mode: state.wansChartMode,
        windowSamples: 120,
        x0: 68,
        w: 878,
        yBot: 188,
        h: 172
      });
    }
  }

  function bindChartHover(overlayId, svgId, x0, w, maxSamples, setIdx) {
    var ov = $(overlayId);
    var svg = $(svgId);
    if (!ov || !svg) return;
    ov.addEventListener("mousemove", function(ev) {
      if (typeof svg.getBoundingClientRect !== "function") return;
      var rect = svg.getBoundingClientRect();
      if (!rect || rect.width <= 0) return;
      var viewW = svgId === "wans-chart-svg" ? 960 : 680;
      var svgX = ((ev.clientX - rect.left) / rect.width) * viewW;
      var ratio = Math.min(1, Math.max(0, (svgX - x0) / w));
      var len = Math.min(state.wanStackHistory.length, maxSamples);
      if (len < 2) {
        setIdx(-1);
      } else {
        var slot = Math.round(ratio * (maxSamples - 1));
        var sampleIdx = slot - (maxSamples - len);
        setIdx(sampleIdx >= 0 && sampleIdx < len ? sampleIdx : -1);
      }
      updateStackedCharts();
    });
    ov.addEventListener("mouseleave", function() {
      setIdx(-1);
      updateStackedCharts();
    });
  }

  // ============================================================================
  // Live Multi-WAN Traffic Flow Topology SVG
  // ============================================================================

  function renderTrafficFlow() {
    var svg = $("flow-svg");
    if (!svg) return;
    svg.innerHTML = "";

    var ifaces = getActiveInterfaces(state.interfaces).slice(0, 6);
    var st = state.status || {};
    var mptcp = st.mptcp || state.mptcp || {};
    var mptcpOn = Boolean(mptcp.enabled || mptcp.tunnel_active);
    var allDown = Boolean(st.all_wans_down_paused);

    var sumEl = $("flow-summary");
    if (sumEl) {
      if (allDown) sumEl.textContent = "Downloads Paused (All Connections Offline)";
      else if (mptcpOn) sumEl.textContent = "Swarm \u2192 Encrypted Tunnel \u2192 JumpUp";
      else sumEl.textContent = "Swarm \u2192 Active Connections \u2192 JumpUp";
    }

    var hSwarm = makeSvgEl("text", { x: 10, y: 16, fill: "var(--text-secondary)", "font-size": "10.5", "font-weight": "700" });
    hSwarm.textContent = "SWARM PEERS";
    svg.appendChild(hSwarm);
    var hGates = makeSvgEl("text", { x: 144, y: 16, fill: "var(--text-secondary)", "font-size": "10.5", "font-weight": "700" });
    hGates.textContent = "ACTIVE LINKS";
    svg.appendChild(hGates);
    var hEng = makeSvgEl("text", { x: 368, y: 16, fill: "var(--text-secondary)", "font-size": "10.5", "font-weight": "700" });
    hEng.textContent = "JUMPUP ENGINE";
    svg.appendChild(hEng);

    var swarmY = 66;
    var swarmH = 114;
    svg.appendChild(makeSvgEl("rect", {
      x: 8, y: swarmY, width: 100, height: swarmH, rx: 7,
      fill: "var(--bg-well)", stroke: "var(--border-strong)", "stroke-width": "1.25"
    }));
    var swTitle = makeSvgEl("text", { x: 58, y: swarmY + 25, "text-anchor": "middle", fill: "var(--text-primary)", "font-size": "11.5", "font-weight": "700" });
    swTitle.textContent = "BitTorrent";
    svg.appendChild(swTitle);
    var swSub = makeSvgEl("text", { x: 58, y: swarmY + 41, "text-anchor": "middle", fill: "var(--text-secondary)", "font-size": "10.5" });
    swSub.textContent = "Swarm";
    svg.appendChild(swSub);
    var swPeers = makeSvgEl("text", { x: 58, y: swarmY + 70, "text-anchor": "middle", fill: "var(--text-primary)", "font-size": "14.5", "font-weight": "700", "font-family": "var(--font-mono)" });
    swPeers.textContent = String(st.active_peers || 0) + " peers";
    svg.appendChild(swPeers);
    var swRate = makeSvgEl("text", { x: 58, y: swarmY + 92, "text-anchor": "middle", fill: "var(--text-secondary)", "font-size": "10.8", "font-weight": "600", "font-family": "var(--font-mono)" });
    swRate.textContent = "\u2193 " + fmtRate(st.dl_rate || 0);
    svg.appendChild(swRate);

    var engX = 368;
    var engY = 58;
    var engW = 124;
    var engH = 128;
    svg.appendChild(makeSvgEl("rect", {
      x: engX, y: engY, width: engW, height: engH, rx: 7,
      fill: "var(--bg-well)",
      stroke: allDown ? "var(--err)" : "var(--border-strong)",
      "stroke-width": allDown ? "1.6" : "1.25"
    }));
    var eTitle = makeSvgEl("text", { x: engX + engW / 2, y: engY + 24, "text-anchor": "middle", fill: "var(--text-primary)", "font-size": "11.5", "font-weight": "700" });
    eTitle.textContent = "JumpUp Engine";
    svg.appendChild(eTitle);
    var eTor = makeSvgEl("text", { x: engX + engW / 2, y: engY + 44, "text-anchor": "middle", fill: "var(--text-secondary)", "font-size": "10.5", "font-family": "var(--font-mono)" });
    eTor.textContent = (st.active_torrents || 0) + " / " + (st.total_torrents || 0) + " active";
    svg.appendChild(eTor);
    var eDl = makeSvgEl("text", { x: engX + engW / 2, y: engY + 68, "text-anchor": "middle", fill: "var(--text-primary)", "font-size": "11.5", "font-weight": "700", "font-family": "var(--font-mono)" });
    eDl.textContent = "\u2193 " + fmtRate(st.dl_rate || 0);
    svg.appendChild(eDl);
    var eUl = makeSvgEl("text", { x: engX + engW / 2, y: engY + 86, "text-anchor": "middle", fill: "var(--text-secondary)", "font-size": "11.5", "font-weight": "600", "font-family": "var(--font-mono)" });
    eUl.textContent = "\u2191 " + fmtRate(st.ul_rate || 0);
    svg.appendChild(eUl);
    var eVer = makeSvgEl("text", { x: engX + engW / 2, y: engY + 110, "text-anchor": "middle", fill: "var(--text-primary)", "fill-opacity": "0.85", "font-size": "10.2", "font-family": "var(--font-mono)" });
    eVer.textContent = "Verified " + fmtBytes(st.verified_bytes || 0);
    svg.appendChild(eVer);

    if (mptcpOn) {
      svg.appendChild(makeSvgEl("rect", {
        x: 332, y: 198, width: 160, height: 32, rx: 5,
        fill: "var(--violet-soft)", stroke: "var(--violet)", "stroke-width": "1.1"
      }));
      var mpTxt = makeSvgEl("text", { x: 412, y: 218, "text-anchor": "middle", fill: "var(--violet)", "font-size": "10.5", "font-weight": "700", "font-family": "var(--font-mono)" });
      mpTxt.textContent = mptcp.tunnel_active ? "Tunnel Active" : "Tunnel Ready";
      svg.appendChild(mpTxt);
    }

    if (ifaces.length === 0) {
      var emp = makeSvgEl("text", { x: 236, y: 125, "text-anchor": "middle", fill: "var(--text-secondary)", "font-size": "11.5" });
      emp.textContent = "No active connections";
      svg.appendChild(emp);
      return;
    }

    var maxLinkRx = 1;
    for (var m = 0; m < ifaces.length; m++) {
      var rxm = bitsPerSecToBytesPerSec(ifaces[m].rx_bps);
      if (rxm > maxLinkRx) maxLinkRx = rxm;
    }

    var count = ifaces.length;
    var areaTop = 26;
    var areaH = mptcpOn ? 166 : 210;
    var slotH = areaH / count;
    var boxH = Math.min(37, Math.max(26, slotH - 5));

    for (var i = 0; i < count; i++) {
      var inf = ifaces[i];
      var name = inf.ifname || inf.name || ("wan" + i);
      var wanSt = String(inf.state || "DOWN").toUpperCase();
      var disabled = inf.enabled === false || wanSt === "DISABLED_BY_USER";
      var down = wanSt === "DOWN" || disabled;
      var degraded = wanSt === "DEGRADED" || wanSt === "WARMUP";
      var col = down ? "var(--border-strong)" : wanColor(name, i);
      var cy = areaTop + i * slotH + slotH / 2;
      var by = cy - boxH / 2;
      var rx = bitsPerSecToBytesPerSec(inf.rx_bps);
      var tx = bitsPerSecToBytesPerSec(inf.tx_bps);
      var activeFlow = !down && (rx + tx) > 64;
      var strokeW = down ? 1.1 : (1.6 + (rx / maxLinkRx) * 3.0);

      var leftFrac = count === 1 ? 0.5 : (i / (count - 1));
      var leftPathD = "M 108 " + (swarmY + 18 + leftFrac * (swarmH - 36)).toFixed(1) +
        " C 126 " + (swarmY + swarmH / 2).toFixed(1) + ", 128 " + cy.toFixed(1) + ", 144 " + cy.toFixed(1);
      var rightTargetY = engY + 24 + leftFrac * (engH - 48);
      var rightPathD = "M 328 " + cy.toFixed(1) +
        " C 344 " + cy.toFixed(1) + ", 350 " + rightTargetY.toFixed(1) + ", " + engX + " " + rightTargetY.toFixed(1);

      var pLeft = makeSvgEl("path", {
        d: leftPathD,
        fill: "none",
        stroke: col,
        "stroke-width": strokeW.toFixed(2),
        "stroke-opacity": down ? "0.4" : "0.85"
      });
      var pRight = makeSvgEl("path", {
        d: rightPathD,
        fill: "none",
        stroke: col,
        "stroke-width": strokeW.toFixed(2),
        "stroke-opacity": down ? "0.4" : "0.85"
      });
      if (activeFlow) {
        pLeft.setAttribute("class", "flow-stream-anim");
        pRight.setAttribute("class", "flow-stream-anim");
      } else if (down) {
        pLeft.setAttribute("stroke-dasharray", "3 4");
        pRight.setAttribute("stroke-dasharray", "3 4");
      }
      svg.appendChild(pLeft);
      svg.appendChild(pRight);

      var gateStroke = down ? (wanSt === "DOWN" ? "var(--err)" : "var(--border)") : (degraded ? "var(--warn)" : col);
      svg.appendChild(makeSvgEl("rect", {
        x: 144, y: by.toFixed(1), width: 184, height: boxH.toFixed(1), rx: 6,
        fill: "var(--bg-well)", stroke: gateStroke, "stroke-width": "1.25"
      }));
      svg.appendChild(makeSvgEl("circle", {
        cx: 155, cy: cy.toFixed(1), r: 4, fill: down ? "var(--text-secondary)" : col
      }));

      var friendlyGate = friendlyIfaceLabel(inf);
      var gName = makeSvgEl("text", {
        x: 165, y: (cy - 2).toFixed(1),
        fill: down ? "var(--text-secondary)" : "var(--text-primary)",
        "font-size": "11.0", "font-weight": "700", "font-family": "var(--font-sans)"
      });
      gName.textContent = friendlyGate.length > 14 ? (friendlyGate.slice(0, 13) + "\u2026") : friendlyGate;
      svg.appendChild(gName);

      var gRate = makeSvgEl("text", {
        x: 320, y: (cy - 2).toFixed(1), "text-anchor": "end",
        fill: down ? "var(--text-secondary)" : "var(--text-primary)",
        "font-size": "10.4", "font-weight": "600", "font-family": "var(--font-mono)"
      });
      gRate.textContent = down ? humanWanState(wanSt, inf.enabled).label : fmtRate(rx);
      svg.appendChild(gRate);

      var gMeta = makeSvgEl("text", {
        x: 165, y: (cy + 11).toFixed(1),
        fill: down ? "var(--text-secondary)" : "var(--text-primary)",
        "fill-opacity": down ? "0.85" : "0.82",
        "font-size": "9.6", "font-family": "var(--font-mono)"
      });
      gMeta.textContent = down
        ? name
        : (name + " \u00b7 " + (inf.active_peers || 0) + "p \u00b7 " + (Number(inf.ewma_rtt_ms) || 0).toFixed(0) + "ms");
      svg.appendChild(gMeta);
    }

    if (allDown) {
      svg.appendChild(makeSvgEl("line", {
        x1: 348, y1: 26, x2: 348, y2: 228,
        stroke: "var(--err)", "stroke-width": "2.4", "stroke-dasharray": "5 4"
      }));
    }
  }

  // ============================================================================
  // Global Status & Settings Rendering
  // ============================================================================

  function updateSpeedPreviews() {
    if ($("tab-dl-preview") && $("tab-max-dl-kib")) {
      $("tab-dl-preview").textContent = fmtSpeedPreview($("tab-max-dl-kib").value);
    }
    if ($("tab-ul-preview") && $("tab-max-ul-kib")) {
      $("tab-ul-preview").textContent = fmtSpeedPreview($("tab-max-ul-kib").value);
    }
    var presetGroups = document.querySelectorAll(".preset-chips");
    for (var i = 0; i < presetGroups.length; i++) {
      var targetId = presetGroups[i].getAttribute("data-target");
      var inp = targetId ? $(targetId) : null;
      var curVal = inp ? String(Math.floor(Number(inp.value) || 0)) : "";
      var chips = presetGroups[i].querySelectorAll(".preset-chip");
      for (var c = 0; c < chips.length; c++) {
        chips[c].classList.toggle("active", chips[c].getAttribute("data-kib") === curVal);
      }
    }
  }

  function updateSettingsDirtyBadge() {
    var pill = $("tab-settings-dirty-pill");
    if (pill) pill.classList.toggle("hidden", !state.tabSettingsDirty);
  }

  function updateSaveDirHints() {
    var g = state.general || {};
    var d = state.disk || {};
    var hasFree = d && d.status && String(d.status).toLowerCase() !== "unknown";
    var freeStr = hasFree ? fmtBytes(d.available_bytes || 0) + " free" : "";
    if ($("tab-save-dir-free")) {
      $("tab-save-dir-free").textContent = freeStr
        ? ("Available space: " + freeStr + (d.total_bytes ? (" of " + fmtBytes(d.total_bytes) + " total") : ""))
        : "Available disk space will appear when connected.";
    }
    if ($("add-save-dir-hint")) {
      var defDir = g.save_dir || "";
      if (defDir) {
        $("add-save-dir-hint").textContent = "Defaults to " + defDir + (freeStr ? (" (" + freeStr + ")") : "");
      } else {
        $("add-save-dir-hint").textContent = "Uses your default download folder.";
      }
    }
    if ($("onb-save-dir-free")) {
      $("onb-save-dir-free").textContent = freeStr ? ("Available disk space: " + freeStr) : "";
    }
  }

  function renderGeneralSettings(g) {
    if (!g) return;
    state.general = g;
    if (g.ui && typeof g.ui === "object") {
      state.uiSettings = g.ui;
    }
    var dlBps = Number(g.max_download_rate_bps) || 0;
    var ulBps = Number(g.max_upload_rate_bps) || 0;
    var dlPill = $("btn-dl-cap-pill");
    var ulPill = $("btn-ul-cap-pill");
    if (dlPill) {
      dlPill.textContent = dlBps > 0 ? ("Limit: " + fmtRate(dlBps)) : "Limit: None";
      dlPill.className = dlBps > 0 ? "pill pill-btn pill-warn" : "pill pill-btn";
    }
    if (ulPill) {
      ulPill.textContent = ulBps > 0 ? ("Limit: " + fmtRate(ulBps)) : "Limit: None";
      ulPill.className = ulBps > 0 ? "pill pill-btn pill-warn" : "pill pill-btn";
    }
    var fillForm = function(prefix) {
      var activeEl = typeof document !== "undefined" ? document.activeElement : null;
      var elDl = $(prefix + "-max-dl-kib");
      var elUl = $(prefix + "-max-ul-kib");
      var elMc = $(prefix + "-max-conn");
      var elMct = $(prefix + "-max-conn-item");
      var elLp = $(prefix + "-listen-port");
      var elSd = $(prefix + "-save-dir");
      var elDw = $(prefix + "-disk-warn-mib");
      if (elDl && activeEl !== elDl) elDl.value = String(Math.round(dlBps / 1024));
      if (elUl && activeEl !== elUl) elUl.value = String(Math.round(ulBps / 1024));
      if (elMc && activeEl !== elMc) elMc.value = String(g.max_connections != null ? g.max_connections : 200);
      if (elMct && activeEl !== elMct) elMct.value = String(g.max_connections_per_torrent != null ? g.max_connections_per_torrent : 50);
      if (elLp && activeEl !== elLp) elLp.value = String(g.listen_port != null ? g.listen_port : 6881);
      if (elSd && activeEl !== elSd) elSd.value = g.save_dir || "";
      if (elDw && activeEl !== elDw) {
        var dwBytes = g.disk_warn_free_bytes != null ? Number(g.disk_warn_free_bytes) : 1073741824;
        elDw.value = String(Math.round(dwBytes / 1048576));
      }
      if ($(prefix + "-enable-tcp")) $(prefix + "-enable-tcp").checked = g.enable_tcp !== false;
      if ($(prefix + "-enable-utp")) $(prefix + "-enable-utp").checked = g.enable_utp !== false;
      if ($(prefix + "-enable-dht")) $(prefix + "-enable-dht").checked = g.enable_dht !== false;
      if ($(prefix + "-enable-pex")) $(prefix + "-enable-pex").checked = g.enable_pex !== false;
      if ($(prefix + "-enable-lsd")) $(prefix + "-enable-lsd").checked = Boolean(g.enable_lsd);
      if ($(prefix + "-enable-upnp")) $(prefix + "-enable-upnp").checked = Boolean(g.enable_upnp);
      if ($(prefix + "-enable-natpmp")) $(prefix + "-enable-natpmp").checked = Boolean(g.enable_natpmp);
      if ($(prefix + "-enable-notifications")) $(prefix + "-enable-notifications").checked = g.enable_notifications !== false;
      if ($(prefix + "-pause-on-disk-full")) $(prefix + "-pause-on-disk-full").checked = g.pause_on_disk_full !== false;
      if ($(prefix + "-enable-tray")) {
        var trayOn = state.uiSettings ? (state.uiSettings.enable_tray !== false) : (g.enable_tray !== false);
        $(prefix + "-enable-tray").checked = trayOn;
      }
    };
    if (!state.tabSettingsDirty) fillForm("tab");
    if (!state.modSettingsDirty) fillForm("mod");
    updateSettingsDirtyBadge();
    updateSpeedPreviews();
    updateSaveDirHints();
  }

  function updateAllDownBanner() {
    var banner = $("all-down-banner");
    var msgEl = $("all-down-msg");
    if (!banner) return;
    var st = state.status || {};
    var ifaces = state.interfaces || [];
    var usableWans = countActiveConnections(ifaces);
    if (state.interfacesLoaded && ifaces.length === 0) {
      if (msgEl) msgEl.textContent = "No WAN interfaces detected \u2014 downloads paused to prevent leaks";
      banner.classList.remove("hidden");
    } else if ((state.interfacesLoaded && usableWans === 0) || Boolean(st.all_wans_down_paused)) {
      if (msgEl) msgEl.textContent = "All internet connections are paused or offline \u2014 downloads paused";
      banner.classList.remove("hidden");
    } else {
      banner.classList.add("hidden");
    }
  }

  function updateDiskBanner(disk) {
    var banner = $("disk-banner");
    var pill = $("disk-banner-pill");
    var msg = $("disk-banner-msg");
    if (!banner) return;
    var dStatus = disk && disk.status ? String(disk.status).toLowerCase() : "ok";
    if (dStatus === "low") {
      banner.className = "banner banner-warn";
      if (pill) {
        pill.className = "pill pill-warn";
        pill.textContent = "LOW DISK";
      }
      if (msg) {
        msg.textContent = "Low disk space: " + fmtBytes(disk.available_bytes || 0) + " free" + (disk.path ? (" on " + disk.path) : "") + ".";
      }
    } else if (dStatus === "full") {
      banner.className = "banner banner-danger";
      if (pill) {
        pill.className = "pill pill-err";
        pill.textContent = "DISK FULL";
      }
      if (msg) {
        msg.textContent = "Disk full (" + fmtBytes(disk.available_bytes || 0) + " free" + (disk.path ? (" on " + disk.path) : "") + ") \u2014 active downloads paused.";
      }
    } else {
      banner.className = "banner banner-warn hidden";
    }
  }

  function renderDiskKpi(disk) {
    var valEl = $("kpi-disk-free");
    var subEl = $("kpi-disk-sub");
    if (!valEl && !subEl) return;
    var d = disk && typeof disk === "object" ? disk : null;
    var dStatus = d && d.status ? String(d.status).toLowerCase() : "unknown";
    if (d && dStatus !== "unknown") {
      if (valEl) valEl.textContent = fmtBytes(d.available_bytes || 0);
      if (subEl) {
        if (dStatus === "full") {
          subEl.textContent = "Disk full \u2014 downloads paused";
        } else if (dStatus === "low") {
          subEl.textContent = "Low disk space";
        } else if ((Number(d.total_bytes) || 0) > 0) {
          subEl.textContent = "of " + fmtBytes(d.total_bytes) + " total";
        } else {
          subEl.textContent = "Download folder";
        }
      }
    } else {
      if (valEl) valEl.textContent = "--";
      if (subEl) subEl.textContent = "Download folder";
    }
    updateSaveDirHints();
  }

  function renderStatus(st) {
    if (!st) return;
    state.status = st;
    if (st.disk && typeof st.disk === "object") {
      state.disk = st.disk;
    }
    updateAllDownBanner();
    updateDiskBanner(state.disk);
    renderDiskKpi(state.disk);
    if ($("kpi-dl-rate")) $("kpi-dl-rate").textContent = fmtRate(st.dl_rate || 0);
    if ($("kpi-ul-rate")) $("kpi-ul-rate").textContent = fmtRate(st.ul_rate || 0);
    if ($("kpi-rx-total")) $("kpi-rx-total").textContent = "Downloaded: " + fmtBytes(st.total_rx_bytes || 0);
    if ($("kpi-tx-total")) $("kpi-tx-total").textContent = "Uploaded: " + fmtBytes(st.total_tx_bytes || 0);
    if ($("kpi-torrents")) $("kpi-torrents").textContent = (st.active_torrents || 0) + " / " + (st.total_torrents || 0);
    if ($("kpi-peers")) {
      var pCount = Number(st.active_peers) || 0;
      $("kpi-peers").textContent = pCount + (pCount === 1 ? " peer" : " peers");
    }
    if ($("kpi-verified")) $("kpi-verified").textContent = fmtBytes(st.verified_bytes || 0);
    if (st.general) renderGeneralSettings(st.general);

    var uiInfo = st.ui || {};
    var onbDone = uiInfo.onboarding_completed !== undefined
      ? uiInfo.onboarding_completed
      : (st.general ? st.general.onboarding_completed : true);
    if (onbDone === false && !state.onboardingAutoShown && (!state.authRequired || state.authenticated)) {
      state.onboardingAutoShown = true;
      openOnboardingModal();
    }

    state.globalHistory.push({ dl: Number(st.dl_rate) || 0, ul: Number(st.ul_rate) || 0 });
    if (state.globalHistory.length > 120) state.globalHistory.shift();
    updateHeaderStatusBadge();
    updateDocumentTitle();
    renderTrafficFlow();
    if (state.activeTab === "diagnostics" && state.diagnostics) {
      renderDiagnostics(state.diagnostics);
    }
  }

  // ============================================================================
  // Connections Rail & Responsive 7-Column Connections View (#panel-wans)
  // ============================================================================

  function updateSparkline(svgEl, hist) {
    if (!svgEl || !hist || !hist.length) return;
    var maxB = 1024;
    for (var i = 0; i < hist.length; i++) {
      if (hist[i].rx > maxB) maxB = hist[i].rx;
      if (hist[i].tx > maxB) maxB = hist[i].tx;
    }
    var maxSlots = 120;
    var n = hist.length;
    var rxPts = [];
    var txPts = [];
    for (var j = 0; j < n; j++) {
      var slotIdx = maxSlots - n + j;
      var x = (slotIdx / (maxSlots - 1)) * 132;
      var yRx = 26 - (hist[j].rx / maxB) * 23;
      var yTx = 26 - (hist[j].tx / maxB) * 23;
      rxPts.push(x.toFixed(1) + "," + yRx.toFixed(1));
      txPts.push(x.toFixed(1) + "," + yTx.toFixed(1));
    }
    if (n === 1) {
      var yRx0 = 26 - (hist[0].rx / maxB) * 23;
      var yTx0 = 26 - (hist[0].tx / maxB) * 23;
      rxPts = ["126.0," + yRx0.toFixed(1), "132.0," + yRx0.toFixed(1)];
      txPts = ["126.0," + yTx0.toFixed(1), "132.0," + yTx0.toFixed(1)];
    }
    var lines = svgEl.querySelectorAll("polyline");
    if (lines[0]) lines[0].setAttribute("points", rxPts.join(" "));
    if (lines[1]) lines[1].setAttribute("points", txPts.join(" "));
  }

  function createWanRailNode(iface, idx) {
    var name = iface.ifname || iface.name || "unknown";
    var node = makeEl("div", "wan-node");
    node.setAttribute("data-iface", name);

    var selectBtn = document.createElement("button");
    selectBtn.type = "button";
    selectBtn.className = "wan-node-select";
    selectBtn.setAttribute("aria-label", "Filter downloads by " + name);
    selectBtn.setAttribute("aria-pressed", "false");

    var top = makeEl("div", "wan-node-top");
    var idWrap = makeEl("div", "wan-node-id");
    var swatch = makeEl("span", "swatch");
    swatch.style.background = wanColor(name, idx);
    var stack = makeEl("div", "iface-stack");
    var friendlyEl = makeEl("span", "iface-friendly", friendlyIfaceLabel(iface));
    var subNameEl = makeEl("span", "iface-sub", name);
    stack.appendChild(friendlyEl);
    stack.appendChild(subNameEl);
    idWrap.appendChild(swatch);
    idWrap.appendChild(stack);
    var hs0 = humanWanState(iface.state, iface.enabled);
    var stBadge = makeEl("span", hs0.cls, hs0.label);
    top.appendChild(idWrap);
    top.appendChild(stBadge);
    selectBtn.appendChild(top);

    var rates = makeEl("div", "wan-node-rates");
    var rxEl = makeEl("span", "", "\u2193 0 B/s");
    var txEl = makeEl("span", "muted-text", "\u2191 0 B/s");
    rates.appendChild(rxEl);
    rates.appendChild(txEl);
    selectBtn.appendChild(rates);

    var healthEl = makeEl("div", "wan-node-health", "--");
    selectBtn.appendChild(healthEl);

    var mBar = makeEl("div", "bar-track hidden");
    var mFill = makeEl("div", "bar-fill bar-fill-warn");
    mBar.appendChild(mFill);
    selectBtn.appendChild(mBar);

    selectBtn.addEventListener("click", function() {
      toggleWanFilter(name);
    });
    node.appendChild(selectBtn);

    var actions = makeEl("div", "wan-node-actions");
    var btnDetails = makeEl("button", "btn btn-sm", "Details");
    btnDetails.type = "button";
    btnDetails.setAttribute("aria-label", "Open details for " + name);
    btnDetails.addEventListener("click", function() {
      state.expandedWans[name] = true;
      switchTab("wans");
      renderInterfaces(state.interfaces);
    });

    var btnToggle = makeEl("button", "btn btn-sm", "Pause");
    btnToggle.type = "button";
    btnToggle.setAttribute("data-iface", name);
    btnToggle.setAttribute("data-action", "disable");
    btnToggle.setAttribute("aria-label", "Disable " + name);

    var ref = {
      root: node,
      name: name,
      iface: iface,
      selectBtn: selectBtn,
      swatch: swatch,
      friendlyEl: friendlyEl,
      subNameEl: subNameEl,
      stBadge: stBadge,
      rxEl: rxEl,
      txEl: txEl,
      healthEl: healthEl,
      mBar: mBar,
      mFill: mFill,
      btnDetails: btnDetails,
      btnToggle: btnToggle
    };

    btnToggle.addEventListener("click", function() {
      handleToggleIface(ref.iface, btnToggle);
    });

    actions.appendChild(btnDetails);
    actions.appendChild(btnToggle);
    node.appendChild(actions);

    return ref;
  }

  function updateWanRailNode(ref, iface, idx) {
    var name = iface.ifname || iface.name || ref.name;
    ref.iface = iface;
    var st = String(iface.state || "DOWN").toUpperCase();
    var isDisabled = iface.enabled === false || st === "DISABLED_BY_USER";
    var hs = humanWanState(st, iface.enabled);

    ref.swatch.style.background = wanColor(name, idx);
    if (ref.friendlyEl) ref.friendlyEl.textContent = friendlyIfaceLabel(iface);
    if (ref.subNameEl) ref.subNameEl.textContent = name;
    ref.stBadge.className = hs.cls;
    ref.stBadge.textContent = hs.label;
    var isFiltered = state.filterWan === name;
    ref.root.classList.toggle("wan-node-filtered", isFiltered);
    ref.selectBtn.setAttribute("aria-pressed", isFiltered ? "true" : "false");

    var rx = bitsPerSecToBytesPerSec(iface.rx_bps);
    var tx = bitsPerSecToBytesPerSec(iface.tx_bps);
    ref.rxEl.textContent = "\u2193 " + fmtRate(rx);
    ref.txEl.textContent = "\u2191 " + fmtRate(tx);

    var rtt = Number(iface.ewma_rtt_ms) || 0;
    var activePeers = Number(iface.active_peers) || 0;
    var peerTxt = activePeers + (activePeers === 1 ? " peer" : " peers");
    ref.healthEl.textContent = isDisabled || st === "DOWN"
      ? hs.label
      : (rtt.toFixed(0) + " ms ping \u00b7 " + peerTxt);

    var isMetered = Boolean(iface.metered || iface.is_metered);
    var limitBytes = Number(iface.metered_limit_bytes) || ((Number(iface.metered_cap_mb) || 0) * 1048576);
    var usedBytes = Number(iface.metered_bytes_used) || 0;
    if (isMetered && limitBytes > 0) {
      var mPct = Math.min(100, (usedBytes / limitBytes) * 100);
      ref.mBar.classList.remove("hidden");
      ref.mFill.style.width = mPct.toFixed(1) + "%";
      ref.mFill.className = "bar-fill " + (iface.metered_cap_reached ? "bar-fill-err" : "bar-fill-warn");
    } else {
      ref.mBar.classList.add("hidden");
    }

    var nextAction = isDisabled ? "enable" : "disable";
    ref.btnToggle.setAttribute("data-action", nextAction);
    ref.btnToggle.setAttribute("aria-label", (isDisabled ? "Enable " : "Disable ") + name);
    ref.btnToggle.textContent = isDisabled ? "Enable" : "Pause";
    ref.btnToggle.className = isDisabled ? "btn btn-sm btn-success" : "btn btn-sm btn-danger";
  }

  function createIfaceMatrixItem(iface, idx) {
    var name = iface.ifname || iface.name || "unknown";
    var wrap = makeEl("div", "wan-matrix-item");
    wrap.setAttribute("data-iface", name);

    var row = makeEl("div", "wan-matrix-row");

    // Col 1: Expand
    var btnExpand = makeEl("button", "wan-expand-btn", "\u25b8");
    btnExpand.type = "button";
    btnExpand.setAttribute("aria-expanded", "false");
    btnExpand.setAttribute("aria-label", "Expand details for " + name);
    row.appendChild(btnExpand);

    // Col 2: Connection
    var nameCell = makeEl("div", "wan-node-id");
    var swatch = makeEl("span", "swatch");
    swatch.style.background = wanColor(name, idx);
    var nameStack = makeEl("div", "iface-stack");
    var friendlyEl = makeEl("span", "iface-friendly", friendlyIfaceLabel(iface));
    var subNameEl = makeEl("span", "iface-sub", name);
    nameStack.appendChild(friendlyEl);
    nameStack.appendChild(subNameEl);
    nameCell.appendChild(swatch);
    nameCell.appendChild(nameStack);
    row.appendChild(nameCell);

    // Col 3: Status
    var stWrap = makeEl("div", "");
    var hs0 = humanWanState(iface.state, iface.enabled);
    var stBadge = makeEl("span", hs0.cls, hs0.label);
    stWrap.appendChild(stBadge);
    row.appendChild(stWrap);

    // Col 4: Speed (↓ / ↑)
    var speedCell = makeEl("div", "wan-cell-stack mono");
    var dlEl = makeEl("span", "", "\u2193 0 B/s");
    var ulEl = makeEl("span", "muted-text", "\u2191 0 B/s");
    speedCell.appendChild(dlEl);
    speedCell.appendChild(ulEl);
    row.appendChild(speedCell);

    // Col 5: Ping & Peers
    var healthCell = makeEl("div", "wan-cell-stack");
    var rttEl = makeEl("span", "mono", "--");
    var peersEl = makeEl("span", "muted-text", "0 peers");
    healthCell.appendChild(rttEl);
    healthCell.appendChild(peersEl);
    row.appendChild(healthCell);

    // Col 6: Last 2 min sparkline
    var spark = makeSvgEl("svg", { class: "spark-svg", viewBox: "0 0 132 28", preserveAspectRatio: "none" });
    spark.appendChild(makeSvgEl("polyline", { fill: "none", stroke: "var(--text-primary)", "stroke-opacity": "0.78", "stroke-width": "1.5" }));
    spark.appendChild(makeSvgEl("polyline", { fill: "none", stroke: "var(--ok)", "stroke-width": "1.2" }));
    row.appendChild(spark);

    // Col 7: Control
    var btnToggle = makeEl("button", "btn btn-sm", "Pause");
    btnToggle.type = "button";
    btnToggle.setAttribute("data-iface", name);
    btnToggle.setAttribute("data-action", "disable");
    btnToggle.setAttribute("aria-label", "Disable " + name);
    btnToggle.addEventListener("click", function(ev) {
      ev.stopPropagation();
      handleToggleIface(ref.iface, btnToggle);
    });
    row.appendChild(btnToggle);
    wrap.appendChild(row);

    // Expandable Drawer: Everyday Traffic & Preferences on top, Technical Details tucked below
    var drawer = makeEl("div", "wan-drawer hidden");
    var cols = makeEl("div", "wan-drawer-cols");

    var mkKv = function(parent, label) {
      var line = makeEl("div", "kv-line");
      line.appendChild(makeEl("span", "", label));
      var val = makeEl("strong", "", "--");
      line.appendChild(val);
      parent.appendChild(line);
      return val;
    };

    // Col 1: Traffic & Metered Quota
    var colTraf = makeEl("div", "drawer-col");
    colTraf.appendChild(makeEl("h4", "", "Traffic"));
    var trafTable = makeEl("div", "kv-table");
    var kvTorrentTraffic = mkKv(trafTable, "Torrent traffic");
    var kvBgTraffic = mkKv(trafTable, "Other apps");
    var kvTotals = mkKv(trafTable, "Total since start");
    colTraf.appendChild(trafTable);

    var quotaBox = makeEl("div", "quota-box");
    var quotaHdr = makeEl("div", "quota-hdr");
    quotaHdr.appendChild(makeEl("span", "", "Metered data used"));
    var quotaTxt = makeEl("span", "mono", "Unmetered");
    quotaHdr.appendChild(quotaTxt);
    var quotaTrack = makeEl("div", "bar-track");
    var quotaFill = makeEl("div", "bar-fill bar-fill-warn");
    quotaTrack.appendChild(quotaFill);
    quotaBox.appendChild(quotaHdr);
    quotaBox.appendChild(quotaTrack);
    colTraf.appendChild(quotaBox);
    cols.appendChild(colTraf);

    // Col 2: Connection Preferences
    var colPol = makeEl("div", "drawer-col");
    colPol.appendChild(makeEl("h4", "", "Connection Preferences"));
    var pForm = makeEl("form", "policy-form");
    var mkInput = function(lbl, type, val, step, hint) {
      var wrapF = makeEl("div", "field");
      if (type === "checkbox") {
        var rowLbl = makeEl("label", "field-row");
        var chk = document.createElement("input");
        chk.type = "checkbox";
        chk.checked = Boolean(val);
        rowLbl.appendChild(chk);
        rowLbl.appendChild(document.createTextNode(lbl));
        wrapF.appendChild(rowLbl);
        if (hint) wrapF.appendChild(makeEl("span", "field-hint", hint));
        pForm.appendChild(wrapF);
        return chk;
      }
      wrapF.appendChild(makeEl("span", "", lbl));
      var inp = document.createElement("input");
      inp.type = type;
      inp.value = String(val);
      if (step) inp.setAttribute("step", step);
      wrapF.appendChild(inp);
      if (hint) wrapF.appendChild(makeEl("span", "field-hint", hint));
      pForm.appendChild(wrapF);
      return inp;
    };
    var inpMetered = mkInput("Limit data usage (Metered)", "checkbox", iface.metered);
    var inpCap = mkInput("Data cap (MB, 0 = none)", "number", iface.metered_cap_mb || 0);
    var inpCost = mkInput("Priority weight (>= 1)", "number", iface.cost_weight || 1.0, "0.1", "Higher weight uses this connection less");
    inpCost.setAttribute("data-field", "cost_weight");
    var inpMaxP = mkInput("Max peers", "number", iface.max_peers != null ? iface.max_peers : 64);
    var inpTgtP = mkInput("Target peers", "number", iface.target_peers != null ? iface.target_peers : 16);
    var inpOut = mkInput("Outbound only (behind carrier NAT)", "checkbox", iface.outbound_only);
    var btnSave = makeEl("button", "btn btn-primary btn-sm", "Save policy");
    btnSave.type = "button";
    pForm.appendChild(btnSave);
    colPol.appendChild(pForm);
    cols.appendChild(colPol);

    drawer.appendChild(cols);

    // Technical Network Details disclosure (collapsed by default)
    var techDetails = document.createElement("details");
    techDetails.className = "adv-disclosure";
    var techSummary = document.createElement("summary");
    techSummary.textContent = "Technical Network Details";
    techDetails.appendChild(techSummary);

    var techBody = makeEl("div", "adv-disclosure-body");
    var techCols = makeEl("div", "wan-drawer-cols");
    var addrTable = makeEl("div", "kv-table");
    var kvIpv4 = mkKv(addrTable, "IPv4");
    var kvIpv6 = mkKv(addrTable, "IPv6");
    var kvGw = mkKv(addrTable, "Gateway");
    var kvMark = mkKv(addrTable, "fwmark / table");
    var kvMacMtu = mkKv(addrTable, "MAC / MTU");
    var kvLink = mkKv(addrTable, "Link state");
    techCols.appendChild(addrTable);

    var techStatsTable = makeEl("div", "kv-table");
    var kvPeerBreakdown = mkKv(techStatsTable, "Peer breakdown");
    var kvBlockLat = mkKv(techStatsTable, "Block latency");
    var kvCapEst = mkKv(techStatsTable, "Capacity estimate");
    var kvScore = mkKv(techStatsTable, "Scheduler score");
    techCols.appendChild(techStatsTable);

    techBody.appendChild(techCols);
    techDetails.appendChild(techBody);
    drawer.appendChild(techDetails);

    wrap.appendChild(drawer);

    var ref = {
      root: wrap,
      name: name,
      iface: iface,
      swatch: swatch,
      friendlyEl: friendlyEl,
      subNameEl: subNameEl,
      btnExpand: btnExpand,
      stBadge: stBadge,
      dlEl: dlEl,
      ulEl: ulEl,
      rttEl: rttEl,
      peersEl: peersEl,
      spark: spark,
      btnToggle: btnToggle,
      drawer: drawer,
      kvIpv4: kvIpv4,
      kvIpv6: kvIpv6,
      kvGw: kvGw,
      kvMark: kvMark,
      kvMacMtu: kvMacMtu,
      kvLink: kvLink,
      kvTorrentTraffic: kvTorrentTraffic,
      kvBgTraffic: kvBgTraffic,
      kvTotals: kvTotals,
      kvPeerBreakdown: kvPeerBreakdown,
      kvBlockLat: kvBlockLat,
      kvCapEst: kvCapEst,
      kvScore: kvScore,
      quotaTxt: quotaTxt,
      quotaFill: quotaFill,
      inpMetered: inpMetered,
      inpCap: inpCap,
      inpCost: inpCost,
      inpMaxP: inpMaxP,
      inpTgtP: inpTgtP,
      inpOut: inpOut,
      btnSave: btnSave
    };

    var toggleExpand = function() {
      var nextOpen = !state.expandedWans[name];
      state.expandedWans[name] = nextOpen;
      ref.drawer.classList.toggle("hidden", !nextOpen);
      ref.btnExpand.textContent = nextOpen ? "\u25be" : "\u25b8";
      ref.btnExpand.setAttribute("aria-expanded", nextOpen ? "true" : "false");
    };
    btnExpand.addEventListener("click", toggleExpand);
    row.addEventListener("click", function(ev) {
      if (ev.target === btnToggle || ev.target === btnExpand) return;
      toggleExpand();
    });
    btnSave.addEventListener("click", function() {
      handleSavePolicy(ref.iface, ref);
    });

    return ref;
  }

  function updateIfaceMatrixItem(ref, iface, idx) {
    var name = iface.ifname || iface.name || ref.name;
    ref.iface = iface;
    var st = String(iface.state || "DOWN").toUpperCase();
    var isDisabled = iface.enabled === false || st === "DISABLED_BY_USER";
    var isDown = st === "DOWN" || isDisabled;
    var hs = humanWanState(st, iface.enabled);

    ref.swatch.style.background = wanColor(name, idx);
    if (ref.friendlyEl) ref.friendlyEl.textContent = friendlyIfaceLabel(iface);
    if (ref.subNameEl) ref.subNameEl.textContent = name;
    ref.stBadge.className = hs.cls;
    ref.stBadge.textContent = hs.label;

    var rx = bitsPerSecToBytesPerSec(iface.rx_bps);
    var tx = bitsPerSecToBytesPerSec(iface.tx_bps);
    ref.dlEl.textContent = "\u2193 " + fmtRate(rx);
    ref.ulEl.textContent = "\u2191 " + fmtRate(tx);

    var rtt = Number(iface.ewma_rtt_ms) || 0;
    var lossPct = (Number(iface.ewma_loss) || 0) * 100;
    ref.rttEl.textContent = isDown ? "--" : (rtt.toFixed(0) + " ms \u00b7 " + lossPct.toFixed(1) + "% loss");
    ref.peersEl.textContent = (iface.active_peers || 0) + " / " + (iface.max_peers != null ? iface.max_peers : 64) + " peers";

    updateSparkline(ref.spark, state.ifaceHistory[name] || []);

    var nextAction = isDisabled ? "enable" : "disable";
    ref.btnToggle.setAttribute("data-action", nextAction);
    ref.btnToggle.setAttribute("aria-label", (isDisabled ? "Enable " : "Disable ") + name);
    ref.btnToggle.textContent = isDisabled ? "Enable" : "Pause";
    ref.btnToggle.className = isDisabled ? "btn btn-sm btn-success" : "btn btn-sm btn-danger";

    var open = Boolean(state.expandedWans[name]);
    ref.drawer.classList.toggle("hidden", !open);
    ref.btnExpand.textContent = open ? "\u25be" : "\u25b8";
    ref.btnExpand.setAttribute("aria-expanded", open ? "true" : "false");

    var v4 = Array.isArray(iface.ipv4_addrs) && iface.ipv4_addrs.length ? iface.ipv4_addrs.join(", ") : "--";
    var v6 = Array.isArray(iface.ipv6_addrs) && iface.ipv6_addrs.length ? iface.ipv6_addrs.join(", ") : "--";
    ref.kvIpv4.textContent = v4;
    ref.kvIpv6.textContent = v6;
    ref.kvGw.textContent = iface.gateway_v4 || iface.gateway_v6 || "--";
    ref.kvMark.textContent = fmtHexMark(iface.fwmark) + " / " + (iface.table_id || 0);
    ref.kvMacMtu.textContent = (iface.mac_addr || "--") + " / " + (iface.mtu || 0);
    ref.kvLink.textContent = "admin " + (iface.admin_up ? "up" : "down") + ", carrier " + (iface.carrier_up ? "up" : "down");

    ref.kvTorrentTraffic.textContent = "\u2193 " + fmtRate(bitsPerSecToBytesPerSec(iface.torrent_rx_bps)) + " \u2191 " + fmtRate(bitsPerSecToBytesPerSec(iface.torrent_tx_bps));
    ref.kvBgTraffic.textContent = "\u2193 " + fmtRate(bitsPerSecToBytesPerSec(iface.background_rx_bps)) + " \u2191 " + fmtRate(bitsPerSecToBytesPerSec(iface.background_tx_bps));
    ref.kvTotals.textContent = "\u2193 " + fmtBytes(iface.total_rx_bytes || 0) + " \u2191 " + fmtBytes(iface.total_tx_bytes || 0);
    ref.kvPeerBreakdown.textContent = (iface.established_peers || 0) + " established, " + (iface.connecting_peers || 0) + " connecting";
    ref.kvBlockLat.textContent = (Number(iface.ewma_block_latency_ms) || 0).toFixed(0) + " ms";
    ref.kvCapEst.textContent = "\u2193 " + fmtRate((Number(iface.ewma_dl_capacity_mbps) || 0) * 125000) + " \u2191 " + fmtRate((Number(iface.ewma_ul_capacity_mbps) || 0) * 125000);
    ref.kvScore.textContent = isDown ? "--" : (Number(iface.score) || 0).toFixed(1);

    var isMetered = Boolean(iface.metered || iface.is_metered);
    var limitBytes = Number(iface.metered_limit_bytes) || ((Number(iface.metered_cap_mb) || 0) * 1048576);
    var usedBytes = Number(iface.metered_bytes_used) || 0;
    if (!isMetered && limitBytes <= 0) {
      ref.quotaTxt.textContent = "Unmetered";
      ref.quotaFill.style.width = "0%";
      ref.quotaFill.className = "bar-fill";
    } else if (limitBytes > 0) {
      var mPct = Math.min(100, (usedBytes / limitBytes) * 100);
      ref.quotaTxt.textContent = fmtBytes(usedBytes) + " / " + fmtBytes(limitBytes) + (iface.metered_cap_reached ? " (CAP)" : "");
      ref.quotaFill.style.width = mPct.toFixed(1) + "%";
      ref.quotaFill.className = "bar-fill " + (iface.metered_cap_reached ? "bar-fill-err" : "bar-fill-warn");
    } else {
      ref.quotaTxt.textContent = "Metered: " + fmtBytes(usedBytes);
      ref.quotaFill.style.width = "100%";
      ref.quotaFill.className = "bar-fill bar-fill-warn";
    }

    if (!open) {
      ref.inpMetered.checked = isMetered;
      ref.inpCap.value = String(iface.metered_cap_mb || 0);
      ref.inpCost.value = String(iface.cost_weight || 1.0);
      ref.inpMaxP.value = String(iface.max_peers != null ? iface.max_peers : 64);
      ref.inpTgtP.value = String(iface.target_peers != null ? iface.target_peers : 16);
      ref.inpOut.checked = Boolean(iface.outbound_only);
    }
  }

  function renderWanFilterChips() {
    var box = $("wan-filter-chips");
    if (!box) return;
    box.innerHTML = "";
    var activeIfaces = getActiveInterfaces(state.interfaces);
    if (activeIfaces.length < 2) {
      box.classList.add("hidden");
      return;
    }
    box.classList.remove("hidden");

    var allBtn = makeEl("button", "wan-filter-btn" + (state.filterWan === "ALL" ? " active" : ""), "All Connections");
    allBtn.type = "button";
    allBtn.setAttribute("data-wan", "ALL");
    allBtn.addEventListener("click", function() {
      state.filterWan = "ALL";
      renderWanFilterChips();
      renderInterfaces(state.interfaces);
      renderTorrents(state.torrents);
    });
    box.appendChild(allBtn);

    for (var i = 0; i < activeIfaces.length; i++) {
      (function(inf, idx) {
        var name = inf.ifname || inf.name || ("iface" + idx);
        var label = friendlyIfaceLabel(inf);
        var btn = makeEl("button", "wan-filter-btn" + (state.filterWan === name ? " active" : ""));
        btn.type = "button";
        btn.setAttribute("data-wan", name);
        btn.title = label + " (" + name + ")";
        var sw = makeEl("span", "swatch");
        sw.style.background = wanColor(name, idx);
        btn.appendChild(sw);
        btn.appendChild(document.createTextNode(label + " \u00b7 "));
        btn.appendChild(makeEl("span", "mono", fmtRate(bitsPerSecToBytesPerSec(inf.rx_bps))));
        btn.addEventListener("click", function() {
          toggleWanFilter(name);
        });
        box.appendChild(btn);
      })(activeIfaces[i], i);
    }
  }

  function toggleWanFilter(ifname) {
    state.filterWan = state.filterWan === ifname ? "ALL" : ifname;
    renderWanFilterChips();
    syncActiveInterfaceViews();
    renderTorrents(state.torrents);
  }

  function syncActiveInterfaceViews() {
    var railList = $("wan-rail-list");
    var grid = $("interfaces-grid");
    var summary = $("iface-summary");
    var railSummary = $("rail-summary");
    var wanKpiSub = $("kpi-wans-summary");
    var toggleInactiveBtn = $("btn-toggle-inactive-wans");

    var activeList = getActiveInterfaces(state.interfaces);
    var activeConnsCount = countActiveConnections(state.interfaces);
    var activeMap = Object.create(null);
    var activeSigParts = [];
    for (var a = 0; a < activeList.length; a++) {
      var aName = activeList[a].ifname || activeList[a].name || ("iface" + a);
      activeMap[aName] = true;
      activeSigParts.push(aName);
    }
    state.lastActiveIfaceSig = activeSigParts.join("|");

    if (state.filterWan !== "ALL" && !activeMap[state.filterWan]) {
      state.filterWan = "ALL";
    }

    var inactiveCount = 0;
    var pausedHiddenCount = 0;
    var railSeen = Object.create(null);
    var matSeen = Object.create(null);

    if (state.interfaces.length === 0) {
      if (railList) {
        railList.innerHTML = "";
        railList.appendChild(makeEl("div", "wan-rail-empty", "No active connections detected."));
      }
      if (grid) {
        grid.innerHTML = "";
        grid.appendChild(makeEl("div", "empty-cell", "No connections discovered."));
      }
      state.railNodes = Object.create(null);
      state.matrixRefs = Object.create(null);
      if (summary) summary.textContent = "0 active";
      if (railSummary) railSummary.textContent = "0 active";
      if (wanKpiSub) wanKpiSub.textContent = "0 / 0 connections active";
      if (toggleInactiveBtn) toggleInactiveBtn.classList.add("hidden");
      renderWanFilterChips();
      updateStackedCharts();
      updateHeaderStatusBadge();
      renderTrafficFlow();
      return;
    }

    if (railList && !Object.keys(state.railNodes).length) railList.innerHTML = "";
    if (grid && !Object.keys(state.matrixRefs).length) {
      grid.innerHTML = "";
      var hdr = makeEl("div", "wan-matrix-row wan-matrix-hdr");
      var hdrCols = ["", "Connection", "Status", "Speed", "Ping & Peers", "Last 2 min", "Control"];
      for (var hc = 0; hc < hdrCols.length; hc++) {
        hdr.appendChild(makeEl("span", "", hdrCols[hc]));
      }
      grid.appendChild(hdr);
    }

    for (var i = 0; i < state.interfaces.length; i++) {
      var iface = state.interfaces[i];
      var name = iface.ifname || iface.name || ("iface" + i);
      var isConnUp = isConnectionActive(iface);
      var isToggled = Boolean(state.sessionToggledWans[name]);
      if (!isConnUp) {
        inactiveCount++;
        if (!state.showInactiveWans && !isToggled && isPausedPhysicalConnection(iface)) {
          pausedHiddenCount++;
        }
      }

      if (railList && (isConnUp || isToggled)) {
        railSeen[name] = true;
        var railRef = state.railNodes[name];
        if (!railRef) {
          railRef = createWanRailNode(iface, i);
          state.railNodes[name] = railRef;
          railList.appendChild(railRef.root);
        }
        updateWanRailNode(railRef, iface, i);
      }

      if (grid && (isConnUp || state.showInactiveWans || isToggled)) {
        matSeen[name] = true;
        var matRef = state.matrixRefs[name];
        if (!matRef) {
          matRef = createIfaceMatrixItem(iface, i);
          state.matrixRefs[name] = matRef;
          grid.appendChild(matRef.root);
        }
        updateIfaceMatrixItem(matRef, iface, i);
      }
    }

    var rKeys = Object.keys(state.railNodes);
    for (var rk = 0; rk < rKeys.length; rk++) {
      if (!railSeen[rKeys[rk]]) {
        state.railNodes[rKeys[rk]].root.remove();
        delete state.railNodes[rKeys[rk]];
      }
    }
    if (railList && !Object.keys(state.railNodes).length) {
      railList.innerHTML = "";
      railList.appendChild(makeEl("div", "wan-rail-empty", "No active connections used by downloads."));
    }

    var mKeys = Object.keys(state.matrixRefs);
    for (var mk = 0; mk < mKeys.length; mk++) {
      if (!matSeen[mKeys[mk]]) {
        state.matrixRefs[mKeys[mk]].root.remove();
        delete state.matrixRefs[mKeys[mk]];
      }
    }

    if (summary) {
      var hiddenNote = "";
      if (inactiveCount > 0) {
        if (state.showInactiveWans) {
          hiddenNote = " \u00b7 " + inactiveCount + " inactive shown";
        } else if (pausedHiddenCount > 0) {
          var otherInactive = inactiveCount - pausedHiddenCount;
          hiddenNote = " \u00b7 " + pausedHiddenCount + " paused" +
            (otherInactive > 0 ? (", " + otherInactive + " inactive") : "") + " hidden";
        } else {
          hiddenNote = " \u00b7 " + inactiveCount + " inactive hidden";
        }
      }
      summary.textContent = activeConnsCount + " active" + hiddenNote;
    }
    if (railSummary) {
      railSummary.textContent = activeConnsCount + " active";
    }
    if (wanKpiSub) {
      wanKpiSub.textContent = activeConnsCount + " / " + state.interfaces.length + " connections active";
    }
    if (toggleInactiveBtn) {
      if (inactiveCount > 0) {
        toggleInactiveBtn.classList.remove("hidden");
        toggleInactiveBtn.textContent = state.showInactiveWans
          ? ("Hide inactive (" + inactiveCount + ")")
          : ("Show inactive (" + inactiveCount + ")");
        toggleInactiveBtn.classList.toggle("btn-active-toggle", state.showInactiveWans);
      } else {
        toggleInactiveBtn.classList.add("hidden");
      }
    }

    renderWanFilterChips();
    updateAlertIfaceOptions();
    updateStackedCharts();
    updateHeaderStatusBadge();
    renderTrafficFlow();
  }

  function renderInterfaces(list, recordSample) {
    state.interfaces = Array.isArray(list) ? list : [];
    state.interfacesLoaded = true;
    assignWanSlots(state.interfaces);
    if (recordSample) {
      pushWanHistorySample(state.interfaces);
    }
    syncActiveInterfaceViews();
    updateAllDownBanner();
    if ($("onboarding-modal") && !$("onboarding-modal").classList.contains("hidden") && state.onboardingStep === 2) {
      renderOnboardingWans();
    }
  }

  function ifaceRouteId(iface) {
    if (!iface) return "";
    if (typeof iface === "string") return iface;
    return iface.native_id || iface.ifname || iface.name || "";
  }

  async function handleToggleIface(ifaceOrName, btn) {
    var action = btn.getAttribute("data-action") === "enable" ? "enable" : "disable";
    var iface = (ifaceOrName && typeof ifaceOrName === "object") ? ifaceOrName : null;
    var routeId = ifaceRouteId(ifaceOrName);
    var name = iface ? (iface.ifname || iface.name || routeId) : routeId;
    btn.disabled = true;
    try {
      var updated = await apiJson("/api/v1/interfaces/" + encodeURIComponent(routeId) + "/" + action, "POST", {});
      state.sessionToggledWans[name] = true;
      if (updated) {
        for (var i = 0; i < state.interfaces.length; i++) {
          var cur = state.interfaces[i];
          if ((cur.ifname || cur.name) === name || (cur.native_id && cur.native_id === routeId)) {
            state.interfaces[i] = updated;
            break;
          }
        }
        renderInterfaces(state.interfaces);
      }
      toast(friendlyIfaceLabel(iface || name) + " (" + name + ") " + (action === "enable" ? "enabled" : "paused"), "success");
    } catch (err) {
      toast("Failed to " + action + " " + name + ": " + humanizeError(err), "error");
    } finally {
      btn.disabled = false;
    }
  }

  async function handleSavePolicy(ifaceOrName, ref) {
    var iface = (ifaceOrName && typeof ifaceOrName === "object") ? ifaceOrName : null;
    var routeId = ifaceRouteId(ifaceOrName);
    var name = iface ? (iface.ifname || iface.name || routeId) : routeId;
    var cost = Number(ref.inpCost.value);
    var cap = Number(ref.inpCap.value);
    var maxP = Number(ref.inpMaxP.value);
    var tgtP = Number(ref.inpTgtP.value);
    if (!isFinite(cost) || cost < 1.0) {
      toast("Priority weight must be at least 1.0", "error");
      return;
    }
    if (!isFinite(cap) || cap < 0) {
      toast("Data cap must be 0 or greater", "error");
      return;
    }
    ref.btnSave.disabled = true;
    try {
      var payload = {
        metered: Boolean(ref.inpMetered.checked),
        metered_cap_mb: Math.floor(cap),
        cost_weight: cost,
        max_peers: Math.max(0, Math.floor(maxP)),
        target_peers: Math.max(0, Math.floor(tgtP)),
        outbound_only: Boolean(ref.inpOut.checked)
      };
      var updated = await apiJson("/api/v1/interfaces/" + encodeURIComponent(routeId) + "/config", "POST", payload);
      state.expandedWans[name] = false;
      if (updated) {
        for (var i = 0; i < state.interfaces.length; i++) {
          var cur = state.interfaces[i];
          if ((cur.ifname || cur.name) === name || (cur.native_id && cur.native_id === routeId)) {
            state.interfaces[i] = updated;
            break;
          }
        }
        renderInterfaces(state.interfaces);
      }
      toast("Saved preferences for " + friendlyIfaceLabel(iface || name), "success");
    } catch (err) {
      toast("Policy error on " + name + ": " + humanizeError(err), "error");
    } finally {
      ref.btnSave.disabled = false;
    }
  }

  // ============================================================================
  // Torrents: Classification, Filtering, Sorting, 8-Col Table & Slide-Over Drawer
  // ============================================================================

  function classifyTorrent(t) {
    var st = String(t.state || "").toLowerCase();
    var prog = Number(t.progress) || 0;
    var dl = Number(t.dl_rate) || 0;
    var ul = Number(t.ul_rate) || 0;
    var peers = Number(t.active_peers) || 0;
    var isPaused = Boolean(t.paused) || st === "paused";
    var isChecking = !isPaused && (st === "checking" || st === "checking_files" || st === "checking_resume_data");
    var isErrored = st.indexOf("error") >= 0 || st.indexOf("fail") >= 0;
    var isCompleted = prog >= 0.9999 || st === "seeding" || st === "finished" || st === "completed";
    var isSeeding = !isPaused && !isChecking && !isErrored && st === "seeding";
    var isDownloading = !isPaused && !isChecking && !isSeeding && !isErrored && (st === "downloading" || st === "downloading_metadata" || st === "stalled" || !isCompleted);
    var isActive = dl > 0 || ul > 0;
    var isInactive = !isActive;
    var hasHashFails = (Number(t.hash_fail_count) || 0) > 0;

    var label = "Downloading";
    var pillCls = "pill pill-info";
    if (isErrored) {
      label = "Errored";
      pillCls = "pill pill-err";
    } else if (isPaused) {
      label = "Paused";
      pillCls = "pill";
    } else if (isChecking) {
      label = "Checking";
      pillCls = "pill pill-warn";
    } else if (st === "downloading_metadata") {
      label = "Fetching metadata";
      pillCls = "pill pill-violet";
    } else if (isSeeding) {
      label = "Seeding";
      pillCls = "pill pill-live";
    } else if (st === "finished" || st === "completed" || isCompleted) {
      label = "Completed";
      pillCls = "pill pill-live";
    } else if (st === "stalled" || (st === "downloading" && dl === 0 && peers === 0)) {
      label = "Stalled";
      pillCls = "pill pill-warn";
    }

    return {
      paused: isPaused,
      checking: isChecking,
      errored: isErrored,
      completed: isCompleted,
      seeding: isSeeding,
      downloading: isDownloading,
      active: isActive,
      inactive: isInactive,
      hash_failures: hasHashFails,
      label: label,
      pillCls: pillCls
    };
  }

  function updateSortIndicators() {
    var keys = ["name", "progress", "state", "dl", "eta", "peers"];
    for (var i = 0; i < keys.length; i++) {
      var el = $("sort-" + keys[i]);
      if (el) el.textContent = keys[i] === state.sortKey ? (state.sortAsc ? "\u25b2" : "\u25bc") : "";
      var th = el ? el.parentNode : null;
      if (th && typeof th.setAttribute === "function") {
        th.setAttribute("aria-sort", keys[i] === state.sortKey ? (state.sortAsc ? "ascending" : "descending") : "none");
      }
    }
    var sel = $("torrent-sort-select");
    if (sel) {
      var val = state.sortKey + ":" + (state.sortAsc ? "asc" : "desc");
      var opts = sel.options || (typeof sel.querySelectorAll === "function" ? sel.querySelectorAll("option") : []);
      for (var o = 0; o < opts.length; o++) {
        if (opts[o].value === val) {
          sel.value = val;
          break;
        }
      }
    }
  }

  function getFilteredSortedTorrents() {
    var q = state.filterQuery.trim().toLowerCase();
    var f = state.filterStatus;
    var w = state.filterWan;
    var out = [];
    for (var i = 0; i < state.torrents.length; i++) {
      var t = state.torrents[i];
      var cls = classifyTorrent(t);
      if (f !== "all" && !cls[f]) continue;
      if (w !== "ALL") {
        var pbw = t.peers_by_wan || {};
        if (!(Number(pbw[w]) > 0)) continue;
      }
      if (q) {
        var hay = (String(t.name || "") + " " + String(t.infohash || "") + " " + String(t.id || "")).toLowerCase();
        if (hay.indexOf(q) === -1) continue;
      }
      out.push(t);
    }
    var dir = state.sortAsc ? 1 : -1;
    var key = state.sortKey;
    out.sort(function(a, b) {
      var va, vb;
      if (key === "name") {
        va = String(a.name || a.id || "").toLowerCase();
        vb = String(b.name || b.id || "").toLowerCase();
        return va < vb ? -dir : (va > vb ? dir : 0);
      }
      if (key === "state") {
        va = classifyTorrent(a).label.toLowerCase();
        vb = classifyTorrent(b).label.toLowerCase();
        return va < vb ? -dir : (va > vb ? dir : 0);
      }
      if (key === "progress") { va = Number(a.progress) || 0; vb = Number(b.progress) || 0; }
      else if (key === "dl") { va = Number(a.dl_rate) || 0; vb = Number(b.dl_rate) || 0; }
      else if (key === "eta") {
        va = Number(a.eta_sec); if (!isFinite(va) || va < 0) va = 1e15;
        vb = Number(b.eta_sec); if (!isFinite(vb) || vb < 0) vb = 1e15;
      } else {
        va = Number(a.active_peers) || 0;
        vb = Number(b.active_peers) || 0;
      }
      return (va - vb) * dir;
    });
    return out;
  }

  function updateSelectionSummary() {
    var cnt = Object.keys(state.selectedIds).length;
    var bar = $("selection-bar");
    var el = $("selection-count");
    if (el) el.textContent = cnt + " selected";
    if (bar) bar.classList.toggle("hidden", cnt === 0);
  }

  function updateMoreFiltersIndicator(counts) {
    var secondary = ["checking", "active", "inactive", "hash_failures", "errored"];
    var isSecActive = secondary.indexOf(state.filterStatus) >= 0;
    var issues = (counts ? ((counts.hash_failures || 0) + (counts.errored || 0)) : 0);
    var btn = $("btn-more-filters");
    var badge = $("more-filters-badge");
    if (btn) btn.classList.toggle("active", isSecActive);
    if (badge) {
      if (isSecActive && counts) {
        badge.textContent = String(counts[state.filterStatus] || 0);
        badge.classList.remove("hidden");
      } else if (issues > 0) {
        badge.textContent = String(issues);
        badge.classList.remove("hidden");
      } else {
        badge.classList.add("hidden");
      }
    }
  }

  function setMoreFiltersOpen(open, restoreFocus) {
    var nextOpen = Boolean(open);
    var wasOpen = Boolean(state.moreFiltersOpen);
    state.moreFiltersOpen = nextOpen;
    var pop = $("more-filters-popover");
    var btn = $("btn-more-filters");
    if (nextOpen && !wasOpen) {
      pushFocus();
    }
    if (pop) {
      pop.classList.remove("align-right");
      pop.style.left = "";
      pop.classList.toggle("hidden", !state.moreFiltersOpen);
      if (state.moreFiltersOpen && typeof pop.getBoundingClientRect === "function" && typeof window !== "undefined") {
        var r = pop.getBoundingClientRect();
        var vw = window.innerWidth || (document.documentElement && document.documentElement.clientWidth) || 0;
        if (vw > 0 && r && r.right > vw - 10) {
          pop.classList.add("align-right");
          var r2 = pop.getBoundingClientRect();
          if (r2 && r2.left < 10) {
            pop.classList.remove("align-right");
            pop.style.left = Math.round(vw - 10 - r.right) + "px";
          }
        }
      }
    }
    if (btn) btn.setAttribute("aria-expanded", state.moreFiltersOpen ? "true" : "false");
    if (!nextOpen && wasOpen) {
      if (restoreFocus) {
        popFocus(btn);
      } else {
        discardTopFocusIf(btn);
      }
    }
  }

  function resetAllFilters() {
    state.filterStatus = "all";
    state.filterWan = "ALL";
    state.filterQuery = "";
    if ($("filter-query")) $("filter-query").value = "";
    if ($("btn-clear-filter")) $("btn-clear-filter").classList.add("hidden");
    var fltBtns = document.querySelectorAll(".filter-btn");
    for (var i = 0; i < fltBtns.length; i++) {
      var df = fltBtns[i].getAttribute("data-filter");
      if (df) fltBtns[i].classList.toggle("active", df === "all");
    }
    setMoreFiltersOpen(false);
    renderWanFilterChips();
    renderInterfaces(state.interfaces);
    renderTorrents(state.torrents);
  }

  function recordTorrentHistories(list) {
    for (var i = 0; i < list.length; i++) {
      var t = list[i];
      var tid = t.id || t.infohash || "";
      if (!tid) continue;
      if (!state.torrentHistory[tid]) state.torrentHistory[tid] = [];
      state.torrentHistory[tid].push({
        dl: Number(t.dl_rate) || 0,
        ul: Number(t.ul_rate) || 0
      });
      if (state.torrentHistory[tid].length > 60) state.torrentHistory[tid].shift();
    }
  }

  function updateInspectorHeaderActions(t) {
    var btnToggle = $("btn-insp-toggle-pause");
    var btnRm = $("btn-insp-remove");
    if (!t) {
      if (btnToggle) btnToggle.classList.add("hidden");
      if (btnRm) btnRm.classList.add("hidden");
      return;
    }
    var cls = classifyTorrent(t);
    if (btnToggle) {
      btnToggle.classList.remove("hidden");
      btnToggle.textContent = cls.paused ? "Resume" : "Pause";
    }
    if (btnRm) btnRm.classList.remove("hidden");
  }

  function renderTorrents(list, recordSample) {
    state.torrents = Array.isArray(list) ? list : [];
    if (recordSample) {
      recordTorrentHistories(state.torrents);
    }

    var counts = {
      all: state.torrents.length,
      downloading: 0,
      seeding: 0,
      completed: 0,
      paused: 0,
      checking: 0,
      active: 0,
      inactive: 0,
      hash_failures: 0,
      errored: 0
    };
    var presentIds = Object.create(null);
    var currentInspSummary = null;
    for (var c = 0; c < state.torrents.length; c++) {
      var ct = state.torrents[c];
      var cid = ct.id || ct.infohash || "";
      if (cid) {
        presentIds[cid] = true;
        if (cid === state.inspectorId) currentInspSummary = ct;
      }
      var cl = classifyTorrent(ct);
      if (cl.downloading) counts.downloading++;
      if (cl.seeding) counts.seeding++;
      if (cl.completed) counts.completed++;
      if (cl.paused) counts.paused++;
      if (cl.checking) counts.checking++;
      if (cl.active) counts.active++;
      if (cl.inactive) counts.inactive++;
      if (cl.hash_failures) counts.hash_failures++;
      if (cl.errored) counts.errored++;
    }

    if ($("btn-resume-all")) $("btn-resume-all").disabled = state.torrents.length === 0;
    if ($("btn-pause-all")) $("btn-pause-all").disabled = state.torrents.length === 0;

    var selKeys = Object.keys(state.selectedIds);
    for (var s = 0; s < selKeys.length; s++) {
      if (!presentIds[selKeys[s]]) delete state.selectedIds[selKeys[s]];
    }
    updateSelectionSummary();

    var cntKeys = Object.keys(counts);
    for (var k = 0; k < cntKeys.length; k++) {
      var cntEl = $("cnt-" + cntKeys[k]);
      if (cntEl) cntEl.textContent = String(counts[cntKeys[k]]);
    }
    updateMoreFiltersIndicator(counts);
    updateSortIndicators();

    if ($("btn-clear-filter")) {
      $("btn-clear-filter").classList.toggle("hidden", !state.filterQuery.trim());
    }

    var view = getFilteredSortedTorrents();
    var tbody = $("torrents-tbody");
    if (!tbody) return;
    var focusedInfo = null;
    var activeEl = typeof document !== "undefined" ? document.activeElement : null;
    if (activeEl && activeEl !== tbody) {
      var insideTbody = false;
      var curNode = activeEl;
      while (curNode) {
        if (curNode === tbody) {
          insideTbody = true;
          break;
        }
        curNode = curNode.parentNode;
      }
      if (insideTbody) {
        if (activeEl.id === "btn-empty-add-torrent" || activeEl.id === "btn-reset-filters") {
          focusedInfo = { kind: "id", id: activeEl.id };
        } else {
          var desc = captureFocusDescriptor(activeEl);
          if (desc && desc.tid) {
            focusedInfo = { kind: "torrent", tid: desc.tid, role: desc.role || "row" };
          }
        }
      }
    }

    tbody.innerHTML = "";
    var restoreTarget = null;
    if (view.length === 0) {
      if ($("chk-select-all")) $("chk-select-all").checked = false;
      var emptyRow = document.createElement("tr");
      emptyRow.className = "empty-row";
      var emptyTd = makeEl("td", "empty-cell");
      emptyTd.setAttribute("colspan", "8");
      var box = makeEl("div", "empty-state-box");
      if (state.torrents.length === 0) {
        box.appendChild(makeEl("h3", "", "No downloads yet"));
        box.appendChild(makeEl("p", "", "Paste a magnet link or drop a .torrent file to download faster across all your internet connections."));
        var addCta = makeEl("button", "btn btn-primary btn-sm", "+ Add Torrent");
        addCta.type = "button";
        addCta.id = "btn-empty-add-torrent";
        addCta.addEventListener("click", openAddModal);
        box.appendChild(addCta);
        if (focusedInfo && focusedInfo.kind === "id" && focusedInfo.id === "btn-empty-add-torrent") {
          restoreTarget = addCta;
        }
      } else {
        box.appendChild(makeEl("h3", "", "No downloads match your filters"));
        box.appendChild(makeEl("p", "", "Try clearing your search or switching back to all downloads."));
        var resetCta = makeEl("button", "btn btn-sm", "Reset filters");
        resetCta.type = "button";
        resetCta.id = "btn-reset-filters";
        resetCta.addEventListener("click", resetAllFilters);
        box.appendChild(resetCta);
        if (focusedInfo && focusedInfo.kind === "id" && focusedInfo.id === "btn-reset-filters") {
          restoreTarget = resetCta;
        }
      }
      emptyTd.appendChild(box);
      emptyRow.appendChild(emptyTd);
      tbody.appendChild(emptyRow);
      if (restoreTarget) focusElementSafely(restoreTarget, { preventScroll: true });
      return;
    }

    var allChecked = view.length > 0;
    for (var i = 0; i < view.length; i++) {
      (function(t) {
        var tid = t.id || t.infohash || "";
        var cls = classifyTorrent(t);
        var tr = document.createElement("tr");
        tr.className = "torrent-row" + (state.inspectorId === tid ? " selected-row" : "");
        tr.setAttribute("tabindex", "0");
        tr.setAttribute("data-torrent-id", tid);
        tr.addEventListener("click", function(ev) {
          if (ev && ev.target && typeof ev.target.closest === "function" && ev.target.closest(".col-chk")) {
            return;
          }
          openInspector(tid);
        });
        tr.addEventListener("keydown", function(ev) {
          if (ev.key === "Enter" || ev.key === " ") {
            var tg = ev.target && ev.target.tagName ? ev.target.tagName.toUpperCase() : "";
            if (tg === "INPUT" || tg === "BUTTON" || tg === "SELECT" || tg === "A") return;
            ev.preventDefault();
            openInspector(tid);
          }
        });

        // 1. Checkbox
        var tdChk = makeEl("td", "col-chk");
        var chk = document.createElement("input");
        chk.type = "checkbox";
        chk.setAttribute("aria-label", "Select " + (t.name || tid));
        chk.setAttribute("data-focus-role", "chk");
        chk.checked = Boolean(state.selectedIds[tid]);
        if (!chk.checked) allChecked = false;
        chk.addEventListener("click", function(ev) { ev.stopPropagation(); });
        chk.addEventListener("change", function() {
          if (chk.checked) state.selectedIds[tid] = true;
          else delete state.selectedIds[tid];
          updateSelectionSummary();
        });
        tdChk.addEventListener("click", function(ev) {
          ev.stopPropagation();
          if (ev.target === tdChk) {
            chk.click();
          }
        });
        tdChk.appendChild(chk);
        tr.appendChild(tdChk);

        // 2. Name (2-line clamp, NO raw hex infohash underneath)
        var tdName = document.createElement("td");
        var nameDiv = makeEl("div", "torrent-name", t.name || tid);
        nameDiv.title = t.name || tid;
        tdName.appendChild(nameDiv);
        if (Number(t.hash_fail_count) > 0) {
          var subRow = makeEl("div", "torrent-sub");
          subRow.appendChild(makeEl("span", "pill pill-err", "Hash issues: " + t.hash_fail_count));
          tdName.appendChild(subRow);
        }
        tr.appendChild(tdName);

        // 3. Progress + Size readout
        var tdProg = document.createElement("td");
        var pct = Math.min(100, Math.max(0, (Number(t.progress) || 0) * 100));
        var progHead = makeEl("div", "progress-head");
        progHead.appendChild(makeEl("strong", "mono", pct.toFixed(1) + "%"));
        tdProg.appendChild(progHead);
        var pTrack = makeEl("div", "bar-track");
        pTrack.style.marginTop = "3px";
        var pFill = makeEl("div", "bar-fill" + (cls.seeding || cls.completed ? " bar-fill-ok" : (cls.checking ? " bar-fill-warn" : "")));
        pFill.style.width = pct.toFixed(1) + "%";
        pTrack.appendChild(pFill);
        tdProg.appendChild(pTrack);
        var totB = Number(t.total_bytes) || 0;
        if (totB > 0) {
          var doneB = (t.verified_bytes != null && Number(t.verified_bytes) > 0)
            ? Number(t.verified_bytes)
            : Math.round((Number(t.progress) || 0) * totB);
          var szTxt = cls.completed || cls.seeding
            ? fmtBytes(totB)
            : (fmtBytes(doneB) + " / " + fmtBytes(totB));
          tdProg.appendChild(makeEl("div", "progress-size mono", szTxt));
        }
        tr.appendChild(tdProg);

        // 4. Status
        var tdState = document.createElement("td");
        tdState.appendChild(makeEl("span", cls.pillCls, cls.label));
        tr.appendChild(tdState);

        // 5. Speed (↓ / ↑ stacked)
        var tdSpeed = document.createElement("td");
        var dl = Number(t.dl_rate) || 0;
        var ul = Number(t.ul_rate) || 0;
        var spStack = makeEl("div", "speed-stack mono num-cell");
        if (dl > 0 || ul > 0) {
          if (dl > 0) spStack.appendChild(makeEl("span", "", "\u2193 " + fmtRate(dl)));
          if (ul > 0) spStack.appendChild(makeEl("span", dl > 0 ? "speed-ul-sub" : "", "\u2191 " + fmtRate(ul)));
        } else {
          spStack.appendChild(makeEl("span", "muted-text", "\u2014"));
        }
        tdSpeed.appendChild(spStack);
        tr.appendChild(tdSpeed);

        // 6. ETA
        var etaTxt = (cls.seeding || cls.completed || cls.paused) ? "\u2014" : fmtEta(t.eta_sec);
        tr.appendChild(makeEl("td", "mono num-cell", etaTxt));

        // 7. Connections (peers + stacked bar + concise friendly chips)
        var tdWan = document.createElement("td");
        var pCount = Number(t.active_peers) || 0;
        tdWan.appendChild(makeEl("div", "mono num-cell", pCount + (pCount === 1 ? " peer" : " peers")));
        var pMap = t.peers_by_wan || {};
        var keys = Object.keys(pMap);
        var totalWanPeers = 0;
        for (var k = 0; k < keys.length; k++) totalWanPeers += (Number(pMap[keys[k]]) || 0);
        if (keys.length && totalWanPeers > 0) {
          var stack = makeEl("div", "wan-stack");
          var badges = makeEl("div", "wan-badges");
          for (var j = 0; j < keys.length; j++) {
            var wk = keys[j];
            var cnt = Number(pMap[wk]) || 0;
            if (cnt <= 0) continue;
            var col = wanColor(wk, j);
            var seg = document.createElement("div");
            seg.style.width = ((cnt / totalWanPeers) * 100).toFixed(1) + "%";
            seg.style.background = col;
            stack.appendChild(seg);
            var chip = makeEl("span", "wan-chip");
            var wIface = findInterfaceByName(wk);
            chip.title = friendlyIfaceLabel(wIface || wk) + " (" + wk + "): " + cnt + " peers";
            var dot = makeEl("span", "swatch");
            dot.style.width = "6px";
            dot.style.height = "6px";
            dot.style.background = col;
            chip.appendChild(dot);
            chip.appendChild(document.createTextNode(shortIfaceLabel(wIface, wk) + " " + cnt));
            badges.appendChild(chip);
          }
          tdWan.appendChild(stack);
          tdWan.appendChild(badges);
        }
        tr.appendChild(tdWan);

        // 8. Actions (Pause/Resume + Remove, never clipped)
        var tdAct = document.createElement("td");
        var actWrap = makeEl("div", "row-actions");
        var btnPR = makeEl("button", "btn btn-sm", cls.paused ? "Resume" : "Pause");
        btnPR.type = "button";
        btnPR.setAttribute("data-focus-role", "pause");
        btnPR.addEventListener("click", function(ev) {
          ev.stopPropagation();
          torrentAction(tid, cls.paused ? "resume" : "pause");
        });
        var btnRm = makeEl("button", "btn btn-sm btn-danger", "Remove");
        btnRm.type = "button";
        btnRm.setAttribute("data-focus-role", "remove");
        btnRm.addEventListener("click", function(ev) {
          ev.stopPropagation();
          openConfirmRemove([tid], t.name || tid);
        });
        var btnDet = makeEl("button", "btn btn-sm mobile-only-btn", "Details");
        btnDet.type = "button";
        btnDet.setAttribute("data-focus-role", "details");
        btnDet.addEventListener("click", function(ev) {
          ev.stopPropagation();
          openInspector(tid);
        });
        actWrap.appendChild(btnPR);
        actWrap.appendChild(btnRm);
        actWrap.appendChild(btnDet);
        tdAct.appendChild(actWrap);
        tr.appendChild(tdAct);
        tbody.appendChild(tr);
        if (focusedInfo && focusedInfo.kind === "torrent" && focusedInfo.tid === tid) {
          if (focusedInfo.role === "chk") restoreTarget = chk;
          else if (focusedInfo.role === "pause") restoreTarget = btnPR;
          else if (focusedInfo.role === "remove") restoreTarget = btnRm;
          else if (focusedInfo.role === "details") restoreTarget = btnDet;
          else restoreTarget = tr;
        }
      })(view[i]);
    }
    if (restoreTarget) {
      focusElementSafely(restoreTarget, { preventScroll: true });
    }
    var selAll = $("chk-select-all");
    if (selAll) selAll.checked = allChecked;

    if (currentInspSummary) {
      updateInspectorHeaderActions(currentInspSummary);
    }
    if (state.inspectorId && state.inspectorTab === "speed") {
      renderInspectorSpeedChart(state.inspectorId);
    }
    if (state.inspectorId && state.inspectorTab === "wan_peers" && state.inspectorData) {
      renderInspectorWanPeers(state.inspectorData);
    }
    updateDocumentTitle();
  }

  async function torrentAction(id, action) {
    try {
      await apiJson("/api/v1/torrents/" + encodeURIComponent(id) + "/" + action, "POST", {});
      toast("Download " + action + "d", "success");
      refreshTorrents();
      refreshStatusOnly();
      if (state.inspectorId === id) refreshInspector();
    } catch (err) {
      toast("Action " + action + " failed: " + humanizeError(err), "error");
    }
  }

  async function runBulkAction(action, useAll, deleteFiles) {
    var ids = Object.keys(state.selectedIds);
    if (!useAll && ids.length === 0) {
      toast("Select one or more downloads first", "warn");
      return;
    }
    try {
      var payload = { action: action, all: Boolean(useAll), delete_files: Boolean(deleteFiles) };
      if (!useAll) payload.ids = ids;
      var res = await apiJson("/api/v1/torrents/bulk", "POST", payload);
      if (action === "remove") {
        for (var i = 0; i < ids.length; i++) delete state.selectedIds[ids[i]];
        if (state.inspectorId && (useAll || ids.indexOf(state.inspectorId) >= 0)) closeInspector();
      }
      toast((action === "pause" ? "Paused " : (action === "resume" ? "Resumed " : "Updated ")) + ((res && res.affected) || 0) + " download(s)", "success");
      refreshTorrents();
      refreshStatusOnly();
    } catch (err) {
      toast("Bulk " + action + " failed: " + humanizeError(err), "error");
    }
  }

  function openConfirmRemove(ids, label) {
    if (!ids || !ids.length) {
      toast("Select one or more downloads to remove", "warn");
      return;
    }
    var modal = $("confirm-remove-modal");
    if (modal && isElementHidden(modal)) pushFocus();
    state.pendingRemoveIds = ids.slice();
    if ($("confirm-delete-files")) $("confirm-delete-files").checked = false;
    if ($("confirm-remove-msg")) {
      $("confirm-remove-msg").textContent = ids.length === 1
        ? ("Remove \"" + (label || ids[0]) + "\" from JumpUp?")
        : ("Remove " + ids.length + " selected items from JumpUp?");
    }
    if (modal) modal.classList.remove("hidden");
    focusElementSafely($("btn-cancel-remove"));
  }

  function closeConfirmRemove() {
    state.pendingRemoveIds = [];
    var modal = $("confirm-remove-modal");
    var wasOpen = modal && !isElementHidden(modal);
    if (modal) modal.classList.add("hidden");
    if (wasOpen) popFocus();
  }

  async function confirmPendingRemove() {
    var ids = state.pendingRemoveIds.slice();
    var delFiles = Boolean($("confirm-delete-files") && $("confirm-delete-files").checked);
    closeConfirmRemove();
    if (!ids.length) return;
    try {
      if (ids.length === 1) {
        await apiJson("/api/v1/torrents/" + encodeURIComponent(ids[0]) + "/remove", "POST", { delete_files: delFiles });
      } else {
        await apiJson("/api/v1/torrents/bulk", "POST", { action: "remove", ids: ids, delete_files: delFiles });
      }
      for (var i = 0; i < ids.length; i++) delete state.selectedIds[ids[i]];
      if (ids.indexOf(state.inspectorId) >= 0) closeInspector();
      toast("Removed " + ids.length + " item(s)" + (delFiles ? " (files deleted)" : ""), "success");
      refreshTorrents();
      refreshStatusOnly();
    } catch (err) {
      toast("Remove failed: " + humanizeError(err), "error");
    }
  }

  // ============================================================================
  // Slide-Over Per-Torrent Inspector Drawer
  // ============================================================================

  function switchInspectorTab(tab) {
    state.inspectorTab = tab;
    var panes = ["general", "wan_peers", "speed", "trackers", "peers", "content"];
    for (var i = 0; i < panes.length; i++) {
      var p = panes[i];
      var active = p === tab;
      if ($("insp-pane-" + p)) $("insp-pane-" + p).classList.toggle("hidden", !active);
      if ($("insp-btn-" + p)) {
        $("insp-btn-" + p).classList.toggle("active", active);
        $("insp-btn-" + p).setAttribute("aria-selected", active ? "true" : "false");
      }
    }
    if (tab === "speed" && state.inspectorId) {
      renderInspectorSpeedChart(state.inspectorId);
    }
    if (tab === "wan_peers" && state.inspectorData) {
      renderInspectorWanPeers(state.inspectorData);
    }
  }

  function closeInspector() {
    var insp = $("torrent-inspector");
    var wasOpen = Boolean(state.inspectorId) || (insp && !isElementHidden(insp));
    state.inspectorId = "";
    state.inspectorData = null;
    if (insp) insp.classList.add("hidden");
    if ($("inspector-backdrop")) $("inspector-backdrop").classList.add("hidden");
    renderTorrents(state.torrents);
    if (wasOpen) popFocus();
  }

  async function openInspector(id) {
    if (!id) return;
    if (state.moreFiltersOpen) setMoreFiltersOpen(false);
    var insp = $("torrent-inspector");
    if (insp && isElementHidden(insp)) pushFocus();
    state.inspectorId = id;
    if ($("inspector-backdrop")) $("inspector-backdrop").classList.remove("hidden");
    if (insp) insp.classList.remove("hidden");
    renderTorrents(state.torrents);
    focusElementSafely($("btn-insp-close"));
    await refreshInspector();
  }

  function findInterfaceByName(ifname) {
    for (var i = 0; i < state.interfaces.length; i++) {
      var cur = state.interfaces[i];
      if ((cur.ifname || cur.name) === ifname || (cur.native_id && cur.native_id === ifname)) {
        return cur;
      }
    }
    return null;
  }

  function renderInspectorWanPeers(d) {
    var tbody = $("insp-wan-peers-tbody");
    if (!tbody) return;
    tbody.innerHTML = "";
    var sum = (d && d.summary) || {};
    var pMap = sum.peers_by_wan || {};
    var keys = Object.keys(pMap);
    var totalPeers = 0;
    for (var i = 0; i < keys.length; i++) totalPeers += Number(pMap[keys[i]]) || 0;

    if (!keys.length || totalPeers === 0) {
      var r0 = document.createElement("tr");
      var d0 = makeEl("td", "empty-cell", "No active connection peer distribution reported.");
      d0.setAttribute("colspan", "7");
      r0.appendChild(d0);
      tbody.appendChild(r0);
      return;
    }

    keys.sort(function(a, b) {
      return (Number(pMap[b]) || 0) - (Number(pMap[a]) || 0);
    });

    for (var j = 0; j < keys.length; j++) {
      var wk = keys[j];
      var cnt = Number(pMap[wk]) || 0;
      if (cnt <= 0) continue;
      var iface = findInterfaceByName(wk);
      var typeLbl = friendlyTypeLabel(iface && iface.type, wk);
      var tr = document.createElement("tr");

      var wanTd = document.createElement("td");
      var wanWrap = makeEl("div", "wan-node-id");
      var sw = makeEl("span", "swatch");
      sw.style.background = wanColor(wk, j);
      var wanStack = makeEl("div", "iface-stack");
      wanStack.appendChild(makeEl("span", "iface-friendly", typeLbl));
      wanStack.appendChild(makeEl("span", "iface-sub", wk));
      wanWrap.appendChild(sw);
      wanWrap.appendChild(wanStack);
      wanTd.appendChild(wanWrap);
      tr.appendChild(wanTd);

      tr.appendChild(makeEl("td", "", typeLbl));
      var stTd = document.createElement("td");
      var hs = humanWanState(iface && iface.state, iface ? iface.enabled : true);
      stTd.appendChild(makeEl("span", hs.cls, hs.label));
      tr.appendChild(stTd);

      tr.appendChild(makeEl("td", "mono", String(cnt)));

      var shareTd = document.createElement("td");
      var pct = totalPeers > 0 ? (cnt / totalPeers) * 100 : 0;
      var track = makeEl("div", "bar-track");
      track.style.width = "100px";
      track.style.display = "inline-block";
      track.style.verticalAlign = "middle";
      track.style.marginRight = "8px";
      var fill = makeEl("div", "bar-fill");
      fill.style.width = pct.toFixed(1) + "%";
      fill.style.background = wanColor(wk, j);
      track.appendChild(fill);
      shareTd.appendChild(track);
      shareTd.appendChild(makeEl("span", "mono", pct.toFixed(0) + "%"));
      tr.appendChild(shareTd);

      tr.appendChild(makeEl("td", "mono", iface ? fmtRate(bitsPerSecToBytesPerSec(iface.rx_bps)) : "--"));
      tr.appendChild(makeEl("td", "mono", iface ? fmtRate(bitsPerSecToBytesPerSec(iface.tx_bps)) : "--"));
      tbody.appendChild(tr);
    }
  }

  function renderInspectorSpeedChart(tid) {
    var hist = state.torrentHistory[tid] || [];
    var dlCurEl = $("insp-speed-dl-cur");
    var dlPeakEl = $("insp-speed-dl-peak");
    var ulCurEl = $("insp-speed-ul-cur");
    var ulPeakEl = $("insp-speed-ul-peak");
    var dlAvgEl = $("insp-speed-dl-avg");
    var ymaxEl = $("insp-speed-ymax");
    var ymidEl = $("insp-speed-ymid");
    var dlLine = $("insp-speed-dl-line");
    var ulLine = $("insp-speed-ul-line");
    var dlArea = $("insp-speed-dl-area");
    if (!dlLine || !ulLine || !dlArea) return;

    if (!hist.length) {
      dlLine.setAttribute("points", "");
      ulLine.setAttribute("points", "");
      dlArea.setAttribute("points", "");
      return;
    }

    var peakDl = 0;
    var peakUl = 0;
    var sumDl = 0;
    for (var i = 0; i < hist.length; i++) {
      if (hist[i].dl > peakDl) peakDl = hist[i].dl;
      if (hist[i].ul > peakUl) peakUl = hist[i].ul;
      sumDl += hist[i].dl;
    }
    var last = hist[hist.length - 1];
    if (dlCurEl) dlCurEl.textContent = fmtRate(last.dl);
    if (dlPeakEl) dlPeakEl.textContent = fmtRate(peakDl);
    if (ulCurEl) ulCurEl.textContent = fmtRate(last.ul);
    if (ulPeakEl) ulPeakEl.textContent = fmtRate(peakUl);
    if (dlAvgEl) dlAvgEl.textContent = fmtRate(sumDl / hist.length);

    var maxRate = Math.max(1024, peakDl * 1.15, peakUl * 1.15);
    if (ymaxEl) ymaxEl.textContent = fmtRate(maxRate);
    if (ymidEl) ymidEl.textContent = fmtRate(maxRate / 2);

    var x0 = 60;
    var w = 608;
    var yBot = 142;
    var h = 128;
    var maxSlots = 60;
    var n = hist.length;
    var dlPts = [];
    var ulPts = [];
    for (var j = 0; j < n; j++) {
      var slotIdx = maxSlots - n + j;
      var x = x0 + (slotIdx / (maxSlots - 1)) * w;
      var yDl = yBot - (hist[j].dl / maxRate) * h;
      var yUl = yBot - (hist[j].ul / maxRate) * h;
      dlPts.push(x.toFixed(1) + "," + yDl.toFixed(1));
      ulPts.push(x.toFixed(1) + "," + yUl.toFixed(1));
    }
    var firstX = x0 + ((maxSlots - n) / (maxSlots - 1)) * w;
    if (n === 1) {
      var xRight = x0 + w;
      var xLeft = Math.max(x0, xRight - 8);
      firstX = xLeft;
      var yDl0 = yBot - (hist[0].dl / maxRate) * h;
      var yUl0 = yBot - (hist[0].ul / maxRate) * h;
      dlPts = [xLeft.toFixed(1) + "," + yDl0.toFixed(1), xRight.toFixed(1) + "," + yDl0.toFixed(1)];
      ulPts = [xLeft.toFixed(1) + "," + yUl0.toFixed(1), xRight.toFixed(1) + "," + yUl0.toFixed(1)];
    }
    dlLine.setAttribute("points", dlPts.join(" "));
    ulLine.setAttribute("points", ulPts.join(" "));
    dlArea.setAttribute("points", firstX.toFixed(1) + "," + yBot + " " + dlPts.join(" ") + " " + (x0 + w).toFixed(1) + "," + yBot);
  }

  function renderInspector(d) {
    state.inspectorData = d;
    var sum = (d && d.summary) || {};
    var tid = sum.id || sum.infohash || state.inspectorId;
    var fullHash = sum.infohash || "";
    if ($("insp-title")) $("insp-title").textContent = sum.name || state.inspectorId;
    if ($("insp-subtitle")) {
      $("insp-subtitle").textContent = fullHash.length > 12 ? (fullHash.slice(0, 12) + "\u2026") : fullHash;
      $("insp-subtitle").title = fullHash;
    }
    if ($("btn-insp-copy-hash")) {
      $("btn-insp-copy-hash").classList.toggle("hidden", !fullHash);
    }
    updateInspectorHeaderActions(sum);

    var cls = classifyTorrent(sum);
    var gen = $("insp-pane-general");
    if (gen) {
      gen.innerHTML = "";
      var grid = makeEl("div", "insp-grid");
      var addKv = function(k, v, copyValue, copyMsg) {
        var box = makeEl("div", "insp-kv");
        box.appendChild(makeEl("span", "", k));
        if (copyValue) {
          var row = makeEl("div", "insp-kv-row");
          row.appendChild(makeEl("strong", "", v));
          var cpBtn = makeEl("button", "btn btn-sm", "Copy");
          cpBtn.type = "button";
          cpBtn.addEventListener("click", function() {
            copyTextSafely(copyValue, copyMsg || "Copied to clipboard");
          });
          row.appendChild(cpBtn);
          box.appendChild(row);
        } else {
          box.appendChild(makeEl("strong", "", v));
        }
        grid.appendChild(box);
      };
      addKv("Status", cls.label);
      addKv("Downloaded", fmtBytes(sum.verified_bytes || 0) + " / " + fmtBytes(sum.total_bytes || 0));
      addKv("Speed", "\u2193 " + fmtRate(sum.dl_rate || 0) + " \u00b7 \u2191 " + fmtRate(sum.ul_rate || 0));
      addKv("Time Remaining", (cls.completed || cls.seeding || cls.paused) ? "\u2014" : fmtEta(sum.eta_sec));
      addKv("Save Folder", sum.save_dir || "--", sum.save_dir || "", "Save folder copied");
      if ((Number(sum.hash_fail_count) || 0) > 0) {
        addKv("Hash Issues", String(sum.hash_fail_count));
      }
      addKv("Infohash", fullHash || "--");
      gen.appendChild(grid);
    }

    renderInspectorWanPeers(d);
    if (tid) renderInspectorSpeedChart(tid);

    var trTb = $("insp-trackers-tbody");
    if (trTb) {
      trTb.innerHTML = "";
      var trs = (d && d.trackers) || [];
      if (!trs.length) {
        var r0 = document.createElement("tr");
        var d0 = makeEl("td", "empty-cell", "No trackers reported.");
        d0.setAttribute("colspan", "6");
        r0.appendChild(d0);
        trTb.appendChild(r0);
      }
      for (var i = 0; i < trs.length; i++) {
        var t = trs[i];
        var tr = document.createElement("tr");
        tr.appendChild(makeEl("td", "mono", t.url || ""));
        tr.appendChild(makeEl("td", "mono", String(t.tier || 0)));
        tr.appendChild(makeEl("td", "", t.status || ""));
        tr.appendChild(makeEl("td", "mono", String(t.peers || 0)));
        tr.appendChild(makeEl("td", "mono", fmtEta(t.next_announce_sec)));
        tr.appendChild(makeEl("td", "", t.message || ""));
        trTb.appendChild(tr);
      }
    }

    var prTb = $("insp-peers-tbody");
    if (prTb) {
      prTb.innerHTML = "";
      var prs = (d && d.peers) || [];
      if (!prs.length) {
        var pr0 = document.createElement("tr");
        var pd0 = makeEl("td", "empty-cell", "No connected peers.");
        pd0.setAttribute("colspan", "9");
        pr0.appendChild(pd0);
        prTb.appendChild(pr0);
      }
      for (var j = 0; j < prs.length; j++) {
        var p = prs[j];
        var ptr = document.createElement("tr");
        ptr.appendChild(makeEl("td", "mono", p.remote_endpoint || ""));
        ptr.appendChild(makeEl("td", "mono", p.local_endpoint || ""));
        var wanTd = document.createElement("td");
        var pWanName = p.wan_ifname || "unknown";
        var pIface = findInterfaceByName(pWanName);
        var wBadge = makeEl("span", "wan-chip", friendlyTypeLabel(pIface && pIface.type, pWanName) + " \u00b7 " + pWanName);
        wBadge.style.borderColor = wanColor(pWanName);
        wanTd.appendChild(wBadge);
        ptr.appendChild(wanTd);
        ptr.appendChild(makeEl("td", "mono", String(p.proto || "tcp").toUpperCase()));
        ptr.appendChild(makeEl("td", "", p.client || "--"));
        ptr.appendChild(makeEl("td", "mono", p.flags || "--"));
        ptr.appendChild(makeEl("td", "mono", fmtRate(p.dl_rate || 0)));
        ptr.appendChild(makeEl("td", "mono", fmtRate(p.ul_rate || 0)));
        ptr.appendChild(makeEl("td", "mono", ((Number(p.progress) || 0) * 100).toFixed(1) + "%"));
        prTb.appendChild(ptr);
      }
    }

    var flTb = $("insp-content-tbody");
    if (flTb) {
      flTb.innerHTML = "";
      var fls = (d && d.files) || [];
      if (!fls.length) {
        var fl0 = document.createElement("tr");
        var fd0 = makeEl("td", "empty-cell", "File metadata not yet available.");
        fd0.setAttribute("colspan", "5");
        fl0.appendChild(fd0);
        flTb.appendChild(fl0);
      }
      for (var k = 0; k < fls.length; k++) {
        (function(f) {
          var ftr = document.createElement("tr");
          ftr.appendChild(makeEl("td", "mono", String(f.index)));
          ftr.appendChild(makeEl("td", "mono", f.path || ""));
          ftr.appendChild(makeEl("td", "mono", fmtBytes(f.size_bytes || 0)));
          var fpTd = document.createElement("td");
          var fpct = Math.min(100, Math.max(0, (Number(f.progress) || 0) * 100));
          fpTd.appendChild(makeEl("span", "mono", fpct.toFixed(1) + "%"));
          ftr.appendChild(fpTd);
          var prioTd = document.createElement("td");
          var sel = document.createElement("select");
          sel.style.width = "auto";
          var opts = [
            { v: 0, l: "Skip" },
            { v: 1, l: "Normal" },
            { v: 4, l: "High" },
            { v: 7, l: "Max" }
          ];
          var curP = Number(f.priority);
          var matched = false;
          for (var o = 0; o < opts.length; o++) {
            var opt = document.createElement("option");
            opt.value = String(opts[o].v);
            opt.textContent = opts[o].l;
            if (curP === opts[o].v) {
              opt.selected = true;
              matched = true;
            }
            sel.appendChild(opt);
          }
          if (!matched) {
            var cOpt = document.createElement("option");
            cOpt.value = String(curP);
            cOpt.textContent = "Priority " + curP;
            cOpt.selected = true;
            sel.appendChild(cOpt);
          }
          sel.value = String(curP);
          sel.addEventListener("change", function() {
            updateFilePriority(state.inspectorId, f.index, Number(sel.value));
          });
          prioTd.appendChild(sel);
          ftr.appendChild(prioTd);
          flTb.appendChild(ftr);
        })(fls[k]);
      }
    }
  }

  async function refreshInspector() {
    if (!state.inspectorId) return;
    try {
      var d = await apiJson("/api/v1/torrents/" + encodeURIComponent(state.inspectorId) + "/details", "GET");
      renderInspector(d);
    } catch (_e) {
      var fallback = null;
      for (var i = 0; i < state.torrents.length; i++) {
        var tid = state.torrents[i].id || state.torrents[i].infohash;
        if (tid === state.inspectorId) {
          fallback = state.torrents[i];
          break;
        }
      }
      if (fallback) renderInspector({ summary: fallback, trackers: [], peers: [], files: [] });
    }
  }

  async function updateFilePriority(tid, fileIndex, priority) {
    try {
      await apiJson("/api/v1/torrents/" + encodeURIComponent(tid) + "/files", "POST", { index: fileIndex, priority: priority });
      toast("Updated file #" + fileIndex + " priority", "success");
    } catch (err) {
      toast("File priority update failed: " + humanizeError(err), "error");
    }
  }

  // ============================================================================
  // Modals, Settings, MPTCP, Log & Diagnostics
  // ============================================================================

  function setAddTorrentMode(mode) {
    state.addTorrentMode = mode === "file" ? "file" : "magnet";
    var isMag = state.addTorrentMode === "magnet";
    if ($("add-mode-magnet")) {
      $("add-mode-magnet").classList.toggle("active", isMag);
      $("add-mode-magnet").setAttribute("aria-selected", isMag ? "true" : "false");
    }
    if ($("add-mode-file")) {
      $("add-mode-file").classList.toggle("active", !isMag);
      $("add-mode-file").setAttribute("aria-selected", !isMag ? "true" : "false");
    }
    if ($("add-pane-magnet")) $("add-pane-magnet").classList.toggle("hidden", !isMag);
    if ($("add-pane-file")) $("add-pane-file").classList.toggle("hidden", isMag);
  }

  function openAddModal(presetMode) {
    if (state.moreFiltersOpen) setMoreFiltersOpen(false);
    var modal = $("add-torrent-modal");
    if (modal && isElementHidden(modal)) pushFocus();
    updateSaveDirHints();
    setAddTorrentMode(presetMode === "file" ? "file" : "magnet");
    if (modal) modal.classList.remove("hidden");
    if (state.addTorrentMode === "magnet") focusElementSafely($("magnet-input"));
    else focusElementSafely($("file-picker") || $("add-mode-file") || $("btn-close-new-modal"));
  }

  function closeAddModal() {
    var modal = $("add-torrent-modal");
    var wasOpen = modal && !isElementHidden(modal);
    if (modal) modal.classList.add("hidden");
    if (wasOpen) popFocus();
  }

  function openSettingsModal() {
    if (state.moreFiltersOpen) setMoreFiltersOpen(false);
    var modal = $("settings-modal");
    if (modal && isElementHidden(modal)) pushFocus();
    state.modSettingsDirty = false;
    if (state.general) renderGeneralSettings(state.general);
    if (modal) modal.classList.remove("hidden");
    focusElementSafely($("mod-max-dl-kib"));
  }

  function closeSettingsModal() {
    state.modSettingsDirty = false;
    var modal = $("settings-modal");
    var wasOpen = modal && !isElementHidden(modal);
    if (modal) modal.classList.add("hidden");
    if (wasOpen) popFocus();
  }

  function handleSelectedFile(file) {
    if (!file || typeof FileReader === "undefined") {
      clearSelectedFile();
      return;
    }
    setAddTorrentMode("file");
    if ($("magnet-input")) $("magnet-input").value = "";
    var reader = new FileReader();
    state.selectedBase64 = "";
    state.selectedFileName = file.name || "selected.torrent";
    if ($("file-chosen-name")) $("file-chosen-name").textContent = state.selectedFileName;
    if ($("btn-clear-file")) $("btn-clear-file").classList.remove("hidden");
    state.readingFilePromise = new Promise(function(resolve) {
      reader.onload = function() {
        var res = String(reader.result || "");
        var comma = res.indexOf(",");
        state.selectedBase64 = comma >= 0 ? res.slice(comma + 1) : res;
        state.readingFilePromise = null;
        resolve();
      };
      reader.onerror = function() {
        state.selectedBase64 = "";
        state.readingFilePromise = null;
        resolve();
      };
    });
    reader.readAsDataURL(file);
  }

  function clearSelectedFile() {
    state.selectedBase64 = "";
    state.selectedFileName = "";
    state.readingFilePromise = null;
    if ($("file-picker")) $("file-picker").value = "";
    if ($("file-chosen-name")) $("file-chosen-name").textContent = "";
    if ($("btn-clear-file")) $("btn-clear-file").classList.add("hidden");
  }

  async function submitAddTorrent() {
    if (state.addingTorrent) return;
    var magEl = $("magnet-input");
    var dirEl = $("save-dir-input");
    var btn = $("btn-add-torrent");
    var origBtnLabel = btn ? btn.textContent : "Add Torrent";
    var magnet = magEl ? magEl.value.trim() : "";
    var saveDir = dirEl ? dirEl.value.trim() : "";

    var isFileMode = state.addTorrentMode === "file";
    if (isFileMode && state.readingFilePromise) {
      state.addingTorrent = true;
      if (btn) {
        btn.disabled = true;
        btn.textContent = "Adding\u2026";
      }
      await state.readingFilePromise;
      state.addingTorrent = false;
      if (btn) {
        btn.disabled = false;
        btn.textContent = origBtnLabel;
      }
    }
    if (isFileMode) {
      if (!state.selectedBase64) {
        toast("Choose a .torrent file to add.", "warn");
        focusElementSafely($("file-picker") || $("add-mode-file"));
        return;
      }
    } else {
      if (!magnet) {
        toast("Enter a magnet link or choose a .torrent file", "warn");
        focusElementSafely(magEl);
        return;
      }
    }
    var payload = isFileMode ? { torrent_base64: state.selectedBase64 } : { magnet: magnet };
    if (saveDir) payload.save_dir = saveDir;
    state.addingTorrent = true;
    if (btn) {
      btn.disabled = true;
      btn.textContent = "Adding\u2026";
    }
    try {
      var res = await apiJson("/api/v1/torrents", "POST", payload);
      if (magEl) magEl.value = "";
      clearSelectedFile();
      closeAddModal();
      var label = (res && (res.name || res.infohash)) || "OK";
      toast(res && res.already_existed ? ("Already in queue: " + label) : ("Added: " + label), "success");
      refreshTorrents();
      refreshStatusOnly();
    } catch (err) {
      toast("Add failed: " + humanizeError(err), "error");
    } finally {
      state.addingTorrent = false;
      if (btn) {
        btn.disabled = false;
        btn.textContent = origBtnLabel;
      }
    }
  }

  async function saveGeneralSettingsFrom(prefix, closeModalOnSuccess) {
    var dlKib = Number($(prefix + "-max-dl-kib").value);
    var ulKib = Number($(prefix + "-max-ul-kib").value);
    var maxConn = Number($(prefix + "-max-conn").value);
    var maxConnItem = Number($(prefix + "-max-conn-item").value);
    var listenPort = Number($(prefix + "-listen-port").value);
    var saveDir = $(prefix + "-save-dir").value.trim();
    var diskWarnEl = $(prefix + "-disk-warn-mib");
    var diskWarnMib = diskWarnEl ? Number(diskWarnEl.value) : 1024;
    if (!isFinite(dlKib) || dlKib < 0 || !isFinite(ulKib) || ulKib < 0) {
      toast("Speed limits must be 0 or greater", "error");
      return;
    }
    if (!isFinite(maxConn) || maxConn < 0 || !isFinite(maxConnItem) || maxConnItem < 0) {
      toast("Connection limits must be 0 or greater", "error");
      return;
    }
    if (!isFinite(diskWarnMib) || diskWarnMib < 0) {
      toast("Low disk warning threshold must be 0 or greater", "error");
      return;
    }
    try {
      var payload = {
        max_download_rate_bps: Math.floor(dlKib) * 1024,
        max_upload_rate_bps: Math.floor(ulKib) * 1024,
        max_connections: Math.floor(maxConn),
        max_connections_per_torrent: Math.floor(maxConnItem),
        listen_port: Math.max(0, Math.min(65535, Math.floor(listenPort || 0))),
        enable_tcp: Boolean($(prefix + "-enable-tcp").checked),
        enable_utp: Boolean($(prefix + "-enable-utp").checked),
        enable_dht: Boolean($(prefix + "-enable-dht").checked),
        enable_pex: Boolean($(prefix + "-enable-pex").checked),
        enable_lsd: Boolean($(prefix + "-enable-lsd").checked),
        disk_warn_free_bytes: Math.floor(diskWarnMib) * 1048576
      };
      if ($(prefix + "-enable-upnp")) payload.enable_upnp = Boolean($(prefix + "-enable-upnp").checked);
      if ($(prefix + "-enable-natpmp")) payload.enable_natpmp = Boolean($(prefix + "-enable-natpmp").checked);
      if ($(prefix + "-enable-notifications")) payload.enable_notifications = Boolean($(prefix + "-enable-notifications").checked);
      if ($(prefix + "-pause-on-disk-full")) payload.pause_on_disk_full = Boolean($(prefix + "-pause-on-disk-full").checked);
      if ($(prefix + "-enable-tray")) payload.enable_tray = Boolean($(prefix + "-enable-tray").checked);
      if (saveDir) payload.save_dir = saveDir;
      var updated = await apiJson("/api/v1/settings", "POST", payload);
      if (prefix === "mod") state.modSettingsDirty = false;
      else state.tabSettingsDirty = false;
      renderGeneralSettings(updated);
      refreshStatusOnly();
      if (closeModalOnSuccess) closeSettingsModal();
      toast("Settings saved", "success");
    } catch (err) {
      toast("Settings save failed: " + humanizeError(err), "error");
    }
  }

  // ============================================================================
  // Auth Modal, First-Run Onboarding Wizard & Graceful Quit
  // ============================================================================

  function updateAuthControls() {
    var logoutBtn = $("btn-auth-logout");
    if (logoutBtn) {
      logoutBtn.classList.toggle("hidden", !(state.authRequired && state.authenticated));
    }
  }

  function showAuthModal(errMsg) {
    var modal = $("auth-login-modal");
    if (!modal) return;
    var showToken = state.hasToken || !state.hasPassword;
    var showPass = state.hasPassword || !state.hasToken;
    if ($("auth-token-section")) $("auth-token-section").classList.toggle("hidden", !showToken);
    if ($("auth-password-section")) $("auth-password-section").classList.toggle("hidden", !showPass);
    if ($("auth-or-sep")) $("auth-or-sep").classList.toggle("hidden", !(showToken && showPass));

    var userInp = $("auth-username-input");
    if (userInp && !userInp.value) userInp.value = state.authUsername || "jumpup";
    var errEl = $("auth-login-error");
    if (errEl) {
      if (errMsg) {
        errEl.textContent = errMsg;
        errEl.classList.remove("hidden");
      } else {
        errEl.textContent = "";
        errEl.classList.add("hidden");
      }
    }
    modal.classList.remove("hidden");
    if (showToken) focusElementSafely($("auth-token-input"));
    else focusElementSafely($("auth-password-input"));
  }

  function hideAuthModal() {
    var modal = $("auth-login-modal");
    if (modal) modal.classList.add("hidden");
    var errEl = $("auth-login-error");
    if (errEl) {
      errEl.textContent = "";
      errEl.classList.add("hidden");
    }
    if ($("auth-token-input")) $("auth-token-input").value = "";
    if ($("auth-password-input")) $("auth-password-input").value = "";
  }

  function pauseLiveTelemetry() {
    state.wsConnected = false;
    if (state.wsTimer) {
      clearTimeout(state.wsTimer);
      state.wsTimer = null;
    }
    if (state.pollTimer) {
      clearInterval(state.pollTimer);
      state.pollTimer = null;
    }
    if (state.diskTimer) {
      clearInterval(state.diskTimer);
      state.diskTimer = null;
    }
    if (state.ws) {
      var oldWs = state.ws;
      state.ws = null;
      try {
        oldWs.close();
      } catch (_e) {}
    }
  }

  function startLiveTelemetry() {
    if (state.daemonStopped) return;
    if (state.authRequired && !state.authenticated) return;
    fetchAllCore();
    connectWs();
    if (!state.diskTimer) {
      state.diskTimer = setInterval(refreshStatusOnly, 15000);
    }
  }

  function handleAuthRequired(errMsg) {
    state.authenticated = false;
    state.authRequired = true;
    pauseLiveTelemetry();
    updateAuthControls();
    updateDocumentTitle();
    showAuthModal(errMsg || "");
  }

  async function checkAuthAndStart() {
    try {
      var res = await apiJson("/api/v1/auth/status", "GET", undefined, { skipAuthRedirect: true });
      if (res && typeof res === "object") {
        state.csrfToken = res.csrf_token || "";
        state.authRequired = Boolean(res.auth_required);
        state.authenticated = res.authenticated !== undefined ? Boolean(res.authenticated) : !state.authRequired;
        state.authUsername = res.username || "jumpup";
        state.hasPassword = Boolean(res.has_password);
        state.hasToken = Boolean(res.has_token);
        updateAuthControls();
        if (state.authRequired && !state.authenticated) {
          pauseLiveTelemetry();
          showAuthModal("");
          return;
        }
      }
      hideAuthModal();
      startLiveTelemetry();
    } catch (_err) {
      startLiveTelemetry();
    }
  }

  async function submitAuthLogin(ev) {
    if (ev && typeof ev.preventDefault === "function") ev.preventDefault();
    var tokenEl = $("auth-token-input");
    var userEl = $("auth-username-input");
    var passEl = $("auth-password-input");
    var errEl = $("auth-login-error");
    var btn = $("btn-auth-login");
    var token = tokenEl ? tokenEl.value.trim() : "";
    var username = userEl ? userEl.value.trim() : "";
    var password = passEl ? passEl.value : "";
    if (!token && (!username || !password)) {
      if (errEl) {
        errEl.textContent = "Enter an access token or your username and password.";
        errEl.classList.remove("hidden");
      }
      return;
    }
    var payload = token ? { token: token } : { username: username, password: password };
    if (btn) btn.disabled = true;
    try {
      var res = await apiJson("/api/v1/auth/login", "POST", payload, { skipAuthRedirect: true });
      if (res && res.csrf_token) state.csrfToken = res.csrf_token;
      state.authenticated = true;
      hideAuthModal();
      updateAuthControls();
      toast("Signed in", "success");
      startLiveTelemetry();
    } catch (err) {
      if (errEl) {
        errEl.textContent = humanizeError(err);
        errEl.classList.remove("hidden");
      }
    } finally {
      if (btn) btn.disabled = false;
    }
  }

  async function performLogout() {
    try {
      await apiJson("/api/v1/auth/logout", "POST", {});
    } catch (_e) {}
    state.authenticated = false;
    pauseLiveTelemetry();
    updateAuthControls();
    updateHeaderStatusBadge();
    updateDocumentTitle();
    await checkAuthAndStart();
  }

  function setOnboardingStep(step) {
    var s = Math.max(1, Math.min(3, Number(step) || 1));
    state.onboardingStep = s;
    for (var i = 1; i <= 3; i++) {
      var pane = $("onb-step-" + i);
      var ind = $("onb-step-ind-" + i);
      if (pane) pane.classList.toggle("hidden", i !== s);
      if (ind) {
        if (i === s) ind.className = "pill pill-info";
        else if (i < s) ind.className = "pill pill-live";
        else ind.className = "pill";
      }
    }
    if ($("btn-onboarding-prev")) $("btn-onboarding-prev").classList.toggle("hidden", s === 1);
    if ($("btn-onboarding-next")) $("btn-onboarding-next").classList.toggle("hidden", s === 3);
    if ($("btn-onboarding-finish")) $("btn-onboarding-finish").classList.toggle("hidden", s !== 3);
    if (s === 2) renderOnboardingWans();
    if (s === 3) renderOnboardingSummary();
  }

  function openOnboardingModal() {
    var modal = $("onboarding-modal");
    if (!modal) return;
    if (isElementHidden(modal)) pushFocus();
    var g = state.general || {};
    if ($("onb-save-dir")) $("onb-save-dir").value = g.save_dir || "";
    if ($("onb-enable-upnp")) $("onb-enable-upnp").checked = Boolean(g.enable_upnp);
    if ($("onb-enable-natpmp")) $("onb-enable-natpmp").checked = Boolean(g.enable_natpmp);
    if ($("onb-enable-notifications")) $("onb-enable-notifications").checked = g.enable_notifications !== false;
    updateSaveDirHints();
    setOnboardingStep(1);
    modal.classList.remove("hidden");
    focusElementSafely($("onb-save-dir"));
  }

  function closeOnboardingModal() {
    var modal = $("onboarding-modal");
    var wasOpen = modal && !isElementHidden(modal);
    if (modal) modal.classList.add("hidden");
    if (wasOpen) popFocus();
  }

  function renderOnboardingWans() {
    var listEl = $("onb-wan-list");
    if (!listEl) return;
    var ifaces = state.interfaces || [];
    if (!ifaces.length) {
      listEl.innerHTML = "";
      listEl.appendChild(makeEl("div", "empty-cell", "No connections detected yet. Downloads stay paused until a connection is available."));
      return;
    }

    var existingCards = listEl.querySelectorAll("[data-onb-iface]");
    var canReuse = existingCards.length === ifaces.length;
    if (canReuse) {
      for (var c = 0; c < ifaces.length; c++) {
        var expectedName = ifaces[c].ifname || ifaces[c].name || "unknown";
        if (existingCards[c].getAttribute("data-onb-iface") !== expectedName) {
          canReuse = false;
          break;
        }
      }
    }

    if (canReuse) {
      for (var idx = 0; idx < ifaces.length; idx++) {
        var updIface = ifaces[idx];
        var updCard = existingCards[idx];
        var updSt = String(updIface.state || "DOWN").toUpperCase();
        var updDisabled = updIface.enabled === false || updSt === "DISABLED_BY_USER";
        var updMetered = Boolean(updIface.metered || updIface.is_metered);
        var updLimitBytes = Number(updIface.metered_limit_bytes) || ((Number(updIface.metered_cap_mb) || 0) * 1048576);
        var updCapMb = Math.round(updLimitBytes / 1048576);
        var updHs = humanWanState(updSt, updIface.enabled);

        var badgeEl = updCard.querySelector("[data-onb-badge]");
        if (badgeEl) {
          badgeEl.className = updHs.cls;
          badgeEl.textContent = updHs.label;
        }
        var toggleEl = updCard.querySelector("[data-onb-toggle]");
        if (toggleEl && !toggleEl.disabled) {
          toggleEl.className = updDisabled ? "btn btn-sm btn-success" : "btn btn-sm btn-danger";
          toggleEl.textContent = updDisabled ? "Enable" : "Pause";
        }
        var metEl = updCard.querySelector("[data-onb-metered]");
        if (metEl && document.activeElement !== metEl && !metEl.disabled) {
          metEl.checked = updMetered;
        }
        var capEl = updCard.querySelector("[data-onb-cap]");
        if (capEl && document.activeElement !== capEl && capEl.dataset.dirty !== "1") {
          capEl.value = String(updCapMb);
        }
      }
      return;
    }

    listEl.innerHTML = "";
    for (var i = 0; i < ifaces.length; i++) {
      (function(iface) {
        var name = iface.ifname || iface.name || "unknown";
        var routeId = ifaceRouteId(iface);
        var wanSt = String(iface.state || "DOWN").toUpperCase();
        var isDisabled = iface.enabled === false || wanSt === "DISABLED_BY_USER";
        var isMetered = Boolean(iface.metered || iface.is_metered);
        var limitBytes = Number(iface.metered_limit_bytes) || ((Number(iface.metered_cap_mb) || 0) * 1048576);
        var capMb = Math.round(limitBytes / 1048576);

        var card = makeEl("div", "onb-wan-item");
        card.setAttribute("data-onb-iface", name);

        var top = makeEl("div", "onb-wan-top");
        var left = makeEl("div", "wan-node-id");
        var stack = makeEl("div", "iface-stack");
        stack.appendChild(makeEl("span", "iface-friendly", friendlyIfaceLabel(iface)));
        stack.appendChild(makeEl("span", "iface-sub", name));
        left.appendChild(stack);
        var hs = humanWanState(wanSt, iface.enabled);
        var badge = makeEl("span", hs.cls, hs.label);
        badge.setAttribute("data-onb-badge", "1");
        left.appendChild(badge);
        top.appendChild(left);

        var btnEn = makeEl("button", isDisabled ? "btn btn-sm btn-success" : "btn btn-sm btn-danger", isDisabled ? "Enable" : "Pause");
        btnEn.type = "button";
        btnEn.setAttribute("data-onb-toggle", name);
        btnEn.addEventListener("click", async function() {
          var liveIface = null;
          for (var li = 0; li < state.interfaces.length; li++) {
            var curI = state.interfaces[li];
            if ((curI.ifname || curI.name) === name || (curI.native_id && curI.native_id === routeId)) {
              liveIface = curI;
              break;
            }
          }
          var liveSt = String((liveIface && liveIface.state) || "DOWN").toUpperCase();
          var liveDisabled = (liveIface && liveIface.enabled === false) || liveSt === "DISABLED_BY_USER";
          var action = liveDisabled ? "enable" : "disable";
          btnEn.disabled = true;
          try {
            var upd = await apiJson("/api/v1/interfaces/" + encodeURIComponent(routeId) + "/" + action, "POST", {});
            if (upd) {
              for (var k = 0; k < state.interfaces.length; k++) {
                var cur = state.interfaces[k];
                if ((cur.ifname || cur.name) === name || (cur.native_id && cur.native_id === routeId)) {
                  state.interfaces[k] = upd;
                  break;
                }
              }
              renderInterfaces(state.interfaces);
            }
            renderOnboardingWans();
          } catch (err) {
            toast("Failed to " + action + " " + name + ": " + humanizeError(err), "error");
          } finally {
            btnEn.disabled = false;
          }
        });
        top.appendChild(btnEn);
        card.appendChild(top);

        var ctrls = makeEl("div", "onb-wan-controls");
        var metLbl = makeEl("label", "field-row");
        var metChk = document.createElement("input");
        metChk.type = "checkbox";
        metChk.checked = isMetered;
        metChk.setAttribute("data-onb-metered", "1");
        metLbl.appendChild(metChk);
        metLbl.appendChild(document.createTextNode("Limit data usage (Metered)"));
        ctrls.appendChild(metLbl);

        var capWrap = makeEl("div", "onb-cap-wrap");
        capWrap.appendChild(makeEl("span", "", "Cap (MiB, 0 = none):"));
        var capInp = document.createElement("input");
        capInp.type = "number";
        capInp.min = "0";
        capInp.value = String(capMb);
        capInp.setAttribute("data-onb-cap", "1");
        capInp.addEventListener("input", function() {
          capInp.dataset.dirty = "1";
        });
        capWrap.appendChild(capInp);
        var btnSaveMeter = makeEl("button", "btn btn-sm", "Apply");
        btnSaveMeter.type = "button";
        capWrap.appendChild(btnSaveMeter);
        ctrls.appendChild(capWrap);

        var applyMetered = async function() {
          btnSaveMeter.disabled = true;
          try {
            var mb = Math.max(0, Math.floor(Number(capInp.value) || 0));
            var upd = await apiJson("/api/v1/interfaces/" + encodeURIComponent(routeId) + "/config", "POST", {
              is_metered: Boolean(metChk.checked),
              metered_limit_bytes: mb * 1048576
            });
            delete capInp.dataset.dirty;
            if (upd) {
              for (var k = 0; k < state.interfaces.length; k++) {
                var cur = state.interfaces[k];
                if ((cur.ifname || cur.name) === name || (cur.native_id && cur.native_id === routeId)) {
                  state.interfaces[k] = upd;
                  break;
                }
              }
              renderInterfaces(state.interfaces);
            }
            toast("Updated " + friendlyIfaceLabel(iface) + " data limit", "success");
          } catch (err) {
            toast("Failed updating " + name + ": " + humanizeError(err), "error");
          } finally {
            btnSaveMeter.disabled = false;
          }
        };
        metChk.addEventListener("change", applyMetered);
        btnSaveMeter.addEventListener("click", applyMetered);

        card.appendChild(ctrls);
        listEl.appendChild(card);
      })(ifaces[i]);
    }
  }

  function renderOnboardingSummary() {
    var box = $("onb-summary");
    if (!box) return;
    box.innerHTML = "";
    var saveDir = $("onb-save-dir") ? $("onb-save-dir").value.trim() : "";
    var upnp = Boolean($("onb-enable-upnp") && $("onb-enable-upnp").checked);
    var natpmp = Boolean($("onb-enable-natpmp") && $("onb-enable-natpmp").checked);
    var notif = Boolean($("onb-enable-notifications") && $("onb-enable-notifications").checked);
    var enabledWans = [];
    var meteredWans = [];
    for (var i = 0; i < state.interfaces.length; i++) {
      var inf = state.interfaces[i];
      var name = inf.ifname || inf.name || "";
      if (!name) continue;
      var lbl = friendlyIfaceLabel(inf) + " (" + name + ")";
      if (inf.enabled !== false) enabledWans.push(lbl);
      if (inf.metered || inf.is_metered) meteredWans.push(lbl);
    }
    var addRow = function(lbl, val) {
      var r = makeEl("div", "onb-summary-row");
      r.appendChild(makeEl("span", "muted-text", lbl));
      r.appendChild(makeEl("strong", "mono", val));
      box.appendChild(r);
    };
    addRow("Save Folder", saveDir || "(default)");
    addRow("Port Forwarding", (upnp ? "UPnP On" : "UPnP Off") + " \u00b7 " + (natpmp ? "NAT-PMP On" : "NAT-PMP Off"));
    addRow("Desktop Notifications", notif ? "Enabled" : "Disabled");
    addRow("Active Connections", enabledWans.length ? enabledWans.join(", ") : "None");
    addRow("Metered Connections", meteredWans.length ? meteredWans.join(", ") : "None");
  }

  async function submitOnboardingComplete(skipped) {
    var saveDir = $("onb-save-dir") ? $("onb-save-dir").value.trim() : "";
    if (!skipped && !saveDir) {
      toast("Enter a download save folder", "warn");
      setOnboardingStep(1);
      return;
    }
    var payload = skipped
      ? { skipped: true }
      : {
          skipped: false,
          save_dir: saveDir,
          enable_upnp: Boolean($("onb-enable-upnp") && $("onb-enable-upnp").checked),
          enable_natpmp: Boolean($("onb-enable-natpmp") && $("onb-enable-natpmp").checked),
          enable_notifications: Boolean($("onb-enable-notifications") && $("onb-enable-notifications").checked)
        };
    var btn = skipped ? $("btn-onboarding-skip") : $("btn-onboarding-finish");
    if (btn) btn.disabled = true;
    try {
      await apiJson("/api/v1/onboarding/complete", "POST", payload);
      state.onboardingAutoShown = true;
      closeOnboardingModal();
      toast(skipped ? "Setup skipped" : "Setup completed", "success");
      fetchAllCore();
    } catch (err) {
      toast("Setup failed: " + humanizeError(err), "error");
    } finally {
      if (btn) btn.disabled = false;
    }
  }

  function openQuitModal() {
    var modal = $("confirm-quit-modal");
    if (modal && isElementHidden(modal)) pushFocus();
    if (modal) modal.classList.remove("hidden");
    focusElementSafely($("btn-cancel-quit"));
  }

  function closeQuitModal() {
    var modal = $("confirm-quit-modal");
    var wasOpen = modal && !isElementHidden(modal);
    if (modal) modal.classList.add("hidden");
    if (wasOpen) popFocus();
  }

  function applyChosenDirToTarget(chosenPath) {
    var targetEl = state.dirPickerTargetId ? $(state.dirPickerTargetId) : null;
    if (targetEl && chosenPath) {
      targetEl.value = chosenPath;
      try {
        targetEl.dispatchEvent(new Event("input", { bubbles: true }));
      } catch (_e) {}
    }
    closeDirPicker();
  }

  function renderDirBreadcrumbs(curPath) {
    var box = $("dir-breadcrumbs");
    if (!box) return;
    box.innerHTML = "";
    if (!curPath) {
      box.textContent = "--";
      return;
    }
    if (curPath === "__drives__") {
      var drivesOnlyBtn = makeEl("button", "dir-crumb-btn", "Drives");
      drivesOnlyBtn.type = "button";
      drivesOnlyBtn.addEventListener("click", function() { loadDirBrowser("__drives__"); });
      box.appendChild(drivesOnlyBtn);
      return;
    }
    var isWin = /^[A-Za-z]:[\\/]/.test(curPath);
    if (isWin) {
      var drivesRootBtn = makeEl("button", "dir-crumb-btn", "Drives");
      drivesRootBtn.type = "button";
      drivesRootBtn.addEventListener("click", function() { loadDirBrowser("__drives__"); });
      box.appendChild(drivesRootBtn);
      box.appendChild(makeEl("span", "dir-crumb-sep", "/"));

      var drive = curPath.slice(0, 3);
      var rest = curPath.slice(3).split(/[\\/]+/).filter(Boolean);
      var rootBtn = makeEl("button", "dir-crumb-btn", drive);
      rootBtn.type = "button";
      rootBtn.addEventListener("click", function() { loadDirBrowser(drive); });
      box.appendChild(rootBtn);
      var accW = drive.replace(/[\\/]+$/, "");
      for (var wi = 0; wi < rest.length; wi++) {
        box.appendChild(makeEl("span", "dir-crumb-sep", "/"));
        accW += "\\" + rest[wi];
        (function(p) {
          var b = makeEl("button", "dir-crumb-btn", rest[wi]);
          b.type = "button";
          b.addEventListener("click", function() { loadDirBrowser(p); });
          box.appendChild(b);
        })(accW);
      }
      return;
    }
    var rootBtnPosix = makeEl("button", "dir-crumb-btn", "/");
    rootBtnPosix.type = "button";
    rootBtnPosix.addEventListener("click", function() { loadDirBrowser("/"); });
    box.appendChild(rootBtnPosix);
    var parts = curPath.split("/").filter(Boolean);
    var acc = "";
    for (var i = 0; i < parts.length; i++) {
      if (i > 0) box.appendChild(makeEl("span", "dir-crumb-sep", "/"));
      acc += "/" + parts[i];
      (function(p, label) {
        var b = makeEl("button", "dir-crumb-btn", label);
        b.type = "button";
        b.addEventListener("click", function() { loadDirBrowser(p); });
        box.appendChild(b);
      })(acc, parts[i]);
    }
  }

  function renderDirBrowserData(data) {
    var cur = (data && data.current_path) ? data.current_path : "/";
    state.dirPickerCurrentPath = cur;
    state.dirPickerParentPath = (data && data.parent_path) ? data.parent_path : "";
    state.dirPickerWritable = Boolean(data && data.writable);

    if ($("dir-current-path")) $("dir-current-path").textContent = (cur === "__drives__") ? "Select a drive" : cur;
    if ($("btn-dir-up")) $("btn-dir-up").disabled = !state.dirPickerParentPath;
    if ($("btn-dir-select")) $("btn-dir-select").disabled = !state.dirPickerWritable;
    if ($("dir-free-space")) {
      $("dir-free-space").textContent = (data && data.available_bytes > 0)
        ? (fmtBytes(data.available_bytes) + " free")
        : (state.dirPickerWritable ? "" : "Read-only");
    }
    if ($("btn-dir-native")) {
      $("btn-dir-native").classList.toggle("hidden", !Boolean(data && data.native_picker_available));
    }

    renderDirBreadcrumbs(cur);

    var scBox = $("dir-shortcuts");
    if (scBox) {
      scBox.innerHTML = "";
      var shortcuts = (data && Array.isArray(data.shortcuts)) ? data.shortcuts : [];
      for (var i = 0; i < shortcuts.length; i++) {
        (function(sc) {
          var btn = makeEl("button", "dir-item-btn" + (sc.path === cur ? " active" : ""), "");
          btn.type = "button";
          btn.title = sc.path;
          var lbl = makeEl("span", "dir-item-label", "");
          lbl.appendChild(makeFolderSvg());
          lbl.appendChild(document.createTextNode(sc.label));
          btn.appendChild(lbl);
          btn.addEventListener("click", function() { loadDirBrowser(sc.path); });
          scBox.appendChild(btn);
        })(shortcuts[i]);
      }
    }

    var listBox = $("dir-list");
    if (listBox) {
      listBox.innerHTML = "";
      var dirs = (data && Array.isArray(data.directories)) ? data.directories : [];
      if (!dirs.length) {
        listBox.appendChild(makeEl("div", "empty-cell", cur === "__drives__" ? "No drives available." : "No subfolders in this directory."));
      } else {
        for (var j = 0; j < dirs.length; j++) {
          (function(d) {
            var btn = makeEl("button", "dir-item-btn", "");
            btn.type = "button";
            btn.setAttribute("data-dir-path", d.path);
            var left = makeEl("span", "dir-item-label", "");
            left.appendChild(makeFolderSvg());
            left.appendChild(document.createTextNode(d.name));
            btn.appendChild(left);
            if (!d.writable) {
              btn.appendChild(makeEl("span", "pill", "Read-only"));
            }
            btn.addEventListener("click", function() { loadDirBrowser(d.path); });
            listBox.appendChild(btn);
          })(dirs[j]);
        }
      }
    }
  }

  async function loadDirBrowser(path) {
    var showHidden = Boolean($("chk-dir-hidden") && $("chk-dir-hidden").checked);
    var qs = [];
    if (path) qs.push("path=" + encodeURIComponent(path));
    if (showHidden) qs.push("show_hidden=1");
    var url = "/api/v1/fs/browse" + (qs.length ? ("?" + qs.join("&")) : "");
    try {
      var data = await apiJson(url, "GET");
      renderDirBrowserData(data);
    } catch (err) {
      if (path) {
        try {
          var fallback = await apiJson("/api/v1/fs/browse" + (showHidden ? "?show_hidden=1" : ""), "GET");
          renderDirBrowserData(fallback);
          return;
        } catch (_e2) {}
      }
      toast("Failed to browse folder: " + humanizeError(err), "error");
    }
  }

  function openDirPicker(targetInputId) {
    var modal = $("dir-picker-modal");
    if (!modal) return;
    if (isElementHidden(modal)) pushFocus();
    state.dirPickerTargetId = targetInputId || "";
    if ($("dir-new-name")) $("dir-new-name").value = "";
    var targetEl = targetInputId ? $(targetInputId) : null;
    var initPath = targetEl ? targetEl.value.trim() : "";
    modal.classList.remove("hidden");
    focusElementSafely($("btn-dir-select"));
    loadDirBrowser(initPath);
  }

  function closeDirPicker() {
    var modal = $("dir-picker-modal");
    var wasOpen = modal && !isElementHidden(modal);
    if (modal) modal.classList.add("hidden");
    state.dirPickerTargetId = "";
    if (wasOpen) popFocus();
  }

  async function createNewSubfolder() {
    var inp = $("dir-new-name");
    var name = inp ? inp.value.trim() : "";
    if (!name) {
      toast("Enter a new folder name", "warn");
      return;
    }
    var btn = $("btn-dir-mkdir");
    if (btn) btn.disabled = true;
    try {
      var res = await apiJson("/api/v1/fs/mkdir", "POST", {
        parent_path: state.dirPickerCurrentPath,
        name: name
      });
      if (inp) inp.value = "";
      if (res && res.path) {
        await loadDirBrowser(res.path);
        toast("Created folder " + name, "success");
      }
    } catch (err) {
      toast("Failed to create folder: " + humanizeError(err), "error");
    } finally {
      if (btn) btn.disabled = false;
    }
  }

  async function openNativeDirPicker() {
    var btn = $("btn-dir-native");
    if (btn) btn.disabled = true;
    try {
      var initPath = (state.dirPickerCurrentPath && state.dirPickerCurrentPath !== "__drives__")
        ? state.dirPickerCurrentPath
        : "";
      var res = await apiJson("/api/v1/fs/pick-dir", "POST", {
        initial_path: initPath
      });
      if (res && !res.cancelled && res.path) {
        applyChosenDirToTarget(res.path);
      }
    } catch (err) {
      toast("System folder dialog unavailable: " + humanizeError(err), "warn");
    } finally {
      if (btn) btn.disabled = false;
    }
  }

  async function confirmQuitDaemon() {
    var btn = $("btn-confirm-quit");
    if (btn) btn.disabled = true;
    state.daemonStopped = true;
    pauseLiveTelemetry();
    try {
      await apiJson("/api/v1/system/shutdown", "POST", {});
    } catch (_err) {
    } finally {
      if (btn) btn.disabled = false;
      closeQuitModal();
    }
    updateHeaderStatusBadge();
    updateDocumentTitle();
    var offMsg = $("offline-msg");
    if (offMsg) offMsg.textContent = "JumpUp daemon stopped safely.";
    var retryBtn = $("btn-offline-retry");
    if (retryBtn) retryBtn.classList.add("hidden");
    var offBanner = $("offline-banner");
    if (offBanner) offBanner.classList.remove("hidden");
  }

  function renderMptcp(m) {
    if (!m) return;
    state.mptcp = m;
    var pill = $("mptcp-status-pill");
    if (pill) {
      pill.className = m.tunnel_active ? "pill pill-live" : (m.supported ? "pill pill-violet" : "pill");
      pill.textContent = (m.supported ? "Supported" : "Unsupported") + " | " + (m.tunnel_active ? "Tunnel Active" : "Standby") + " | " + fmtHexMark(m.fwmark);
    }
    if (!state.mptcpDirty) {
      if ($("mptcp-enabled")) $("mptcp-enabled").checked = Boolean(m.enabled);
      if ($("mptcp-vps-host")) $("mptcp-vps-host").value = m.vps_host || "";
      if ($("mptcp-vps-port")) $("mptcp-vps-port").value = String(m.vps_port || 0);
      if ($("mptcp-path-mgr")) $("mptcp-path-mgr").value = m.path_manager || "kernel";
      if ($("mptcp-disclosure") && m.enabled === true) {
        $("mptcp-disclosure").open = true;
      }
    }
    if (state.activeTab === "diagnostics" && state.diagnostics) {
      renderDiagnostics(state.diagnostics);
    }
  }

  function updateAlertIfaceOptions() {
    var sel = $("alert-iface-filter");
    if (!sel) return;
    var prev = sel.value || "ALL";
    var seen = Object.create(null);
    seen.ALL = true;
    for (var i = 0; i < state.interfaces.length; i++) {
      var nm = state.interfaces[i].ifname || state.interfaces[i].name;
      if (nm) seen[nm] = true;
    }
    for (var j = 0; j < state.alerts.length; j++) {
      if (state.alerts[j].ifname) seen[state.alerts[j].ifname] = true;
    }
    sel.innerHTML = "";
    var keys = Object.keys(seen);
    for (var k = 0; k < keys.length; k++) {
      var opt = document.createElement("option");
      opt.value = keys[k];
      if (keys[k] === "ALL") {
        opt.textContent = "All Connections";
      } else {
        var inf = findInterfaceByName(keys[k]);
        opt.textContent = friendlyIfaceLabel(inf || keys[k]) + " (" + keys[k] + ")";
      }
      sel.appendChild(opt);
    }
    sel.value = Object.prototype.hasOwnProperty.call(seen, prev) ? prev : "ALL";
  }

  function renderAlerts(list) {
    state.alerts = Array.isArray(list) ? list : [];
    var cnt = $("alerts-count");
    if (cnt) cnt.textContent = String(state.alerts.length);
    updateAlertIfaceOptions();
    var sevF = ($("alert-sev-filter") && $("alert-sev-filter").value) || "ALL";
    var ifF = ($("alert-iface-filter") && $("alert-iface-filter").value) || "ALL";
    var tbody = $("alerts-tbody");
    if (!tbody) return;
    tbody.innerHTML = "";
    var filtered = [];
    for (var i = state.alerts.length - 1; i >= 0; i--) {
      var a = state.alerts[i];
      if (sevF !== "ALL" && String(a.severity).toUpperCase() !== sevF) continue;
      if (ifF !== "ALL" && String(a.ifname || "") !== ifF) continue;
      filtered.push(a);
    }
    if (!filtered.length) {
      var r = document.createElement("tr");
      var d = makeEl(
        "td",
        "empty-cell",
        state.alerts.length === 0
          ? "Everything looks good \u2014 no log events recorded yet."
          : "No log entries match your current filter."
      );
      d.setAttribute("colspan", "6");
      r.appendChild(d);
      tbody.appendChild(r);
      return;
    }
    for (var j = 0; j < filtered.length; j++) {
      var al = filtered[j];
      var tr = document.createElement("tr");
      var tdTime = makeEl("td", "mono", fmtLocalTime(al));
      tdTime.title = String(al.timestamp || al.timestamp_ms || "");
      tr.appendChild(tdTime);
      var sevTd = document.createElement("td");
      var sUpper = String(al.severity || "INFO").toUpperCase();
      var sCls = (sUpper === "ERROR" || sUpper === "CRITICAL") ? "pill pill-err" : (sUpper === "WARNING" ? "pill pill-warn" : "pill pill-info");
      sevTd.appendChild(makeEl("span", sCls, sUpper));
      tr.appendChild(sevTd);
      tr.appendChild(makeEl("td", "mono", al.component || "--"));
      var connText = al.ifname ? (friendlyIfaceLabel(findInterfaceByName(al.ifname) || al.ifname) + " (" + al.ifname + ")") : "--";
      tr.appendChild(makeEl("td", "mono", connText));
      tr.appendChild(makeEl("td", "mono", al.code || "--"));
      tr.appendChild(makeEl("td", "", al.message || ""));
      tbody.appendChild(tr);
    }
  }

  function renderDiagnostics(d) {
    if (!d) return;
    state.diagnostics = d;
    var sum = $("diag-summary-grid");
    if (sum) {
      sum.innerHTML = "";
      var fw = d.firewall || {};
      var st = state.status || {};
      var caps = st.capabilities || {};
      var mptcp = st.mptcp || state.mptcp || {};
      var capList = [];
      if (caps.pbr_supported) capList.push("PBR");
      if (caps.antileak_supported) capList.push("ANTI-LEAK");
      if (caps.fwmark_supported) capList.push("FWMARK");
      if (caps.mptcp_supported) capList.push("MPTCP");
      if (caps.has_elevation) capList.push("ELEVATED");

      var addCell = function(lbl, val, sub) {
        var c = makeEl("div", "diag-cell");
        c.appendChild(makeEl("div", "hud-lbl", lbl));
        c.appendChild(makeEl("div", "hud-val", val));
        c.appendChild(makeEl("div", "hud-meta", sub));
        sum.appendChild(c);
      };
      addCell("Engine / libtorrent", d.libtorrent_version || "disabled", "Timestamp: " + (d.timestamp || "--"));
      addCell("Anti-Leak Firewall", fw.enforced ? "ENFORCED" : (fw.active ? "ACTIVE" : "INACTIVE"), (fw.backend_name || "none") + (fw.detail ? (" - " + fw.detail) : ""));
      addCell("Active Sockets", String((d.sockets || []).length), "Tracked peer/session sockets");
      addCell("Quarantined IPs", String((d.quarantined_ips || []).length), "Peer strikes: " + String((d.peer_strikes || []).length));
      addCell("Platform & Capabilities", String(st.platform || "linux").toUpperCase(), capList.length ? capList.join(" \u00b7 ") : "Standard routing");
      addCell("Integrity Verification", "SHA-1 / SHA-256", "BEP 3 / BEP 52 \u00b7 Verified " + fmtBytes(st.verified_bytes || 0));
      addCell(
        "MPTCP Tunnel",
        mptcp.tunnel_active ? "Tunnel Active" : (mptcp.enabled ? "Enabled" : "Standby"),
        (mptcp.supported ? "Supported" : "Unsupported") + " \u00b7 Path: " + (mptcp.path_manager || "kernel") + " \u00b7 " + fmtHexMark(mptcp.fwmark)
      );
    }

    var sockTb = $("diag-sockets-tbody");
    if (sockTb) {
      sockTb.innerHTML = "";
      var socks = d.sockets || [];
      if (!socks.length) {
        var sr = document.createElement("tr");
        var sd = makeEl("td", "empty-cell", "No active peer sockets reported.");
        sd.setAttribute("colspan", "6");
        sr.appendChild(sd);
        sockTb.appendChild(sr);
      }
      for (var i = 0; i < socks.length; i++) {
        var s = socks[i];
        var tr = document.createElement("tr");
        tr.appendChild(makeEl("td", "mono", s.proto || ""));
        tr.appendChild(makeEl("td", "mono", s.state || ""));
        tr.appendChild(makeEl("td", "mono", s.local_addr || ""));
        tr.appendChild(makeEl("td", "mono", s.remote_addr || ""));
        tr.appendChild(makeEl("td", "mono", fmtHexMark(s.fwmark)));
        tr.appendChild(makeEl("td", "mono", s.process || ""));
        sockTb.appendChild(tr);
      }
    }

    var rtTb = $("diag-routes-tbody");
    if (rtTb) {
      rtTb.innerHTML = "";
      var rts = d.route_statuses || [];
      if (!rts.length) {
        var rr = document.createElement("tr");
        var rd = makeEl("td", "empty-cell", "No PBR route status entries (" + ((d.rules || []).length) + " rules, " + ((d.routes || []).length) + " routes).");
        rd.setAttribute("colspan", "7");
        rr.appendChild(rd);
        rtTb.appendChild(rr);
      }
      for (var j = 0; j < rts.length; j++) {
        var rt = rts[j];
        var rtr = document.createElement("tr");
        rtr.appendChild(makeEl("td", "mono", rt.native_id || ""));
        rtr.appendChild(makeEl("td", "", rt.active ? "yes" : "no"));
        rtr.appendChild(makeEl("td", "", rt.link_up ? "up" : "down"));
        rtr.appendChild(makeEl("td", "mono", fmtHexMark(rt.fwmark)));
        rtr.appendChild(makeEl("td", "mono", String(rt.table_id || 0)));
        rtr.appendChild(makeEl("td", "mono", (rt.ipv4_rules || 0) + "v4/" + (rt.ipv6_rules || 0) + "v6 rules, " + (rt.ipv4_routes || 0) + "v4/" + (rt.ipv6_routes || 0) + "v6 routes"));
        rtr.appendChild(makeEl("td", "", (rt.warnings || []).join("; ") || "--"));
        rtTb.appendChild(rtr);
      }
    }

    var extra = $("diag-extra-box");
    if (extra) {
      var parts = [];
      if ((d.quarantined_ips || []).length) parts.push("Quarantined IPs: " + d.quarantined_ips.join(", "));
      if ((d.warnings || []).length) parts.push("Warnings: " + d.warnings.join("; "));
      var blk = d.wan_block_latency || [];
      if (blk.length) {
        parts.push("Block Latency: " + blk.map(function(b) {
          return (b.ifname || "?") + " " + (Number(b.ewma_block_latency_ms) || 0).toFixed(1) + "ms";
        }).join(", "));
      }
      var rec = d.wan_recovery || [];
      if (rec.length) {
        parts.push("Recovery: " + rec.map(function(w) {
          return (w.ifname || "?") + "=" + (w.health_state || "?") + (w.in_warmup ? (" (warmup " + ((Number(w.current_warmup_factor) || 0) * 100).toFixed(0) + "%)") : "");
        }).join(", "));
      }
      extra.textContent = parts.length ? parts.join(" | ") : "No quarantined IPs or diagnostic warnings.";
    }
  }

  // ============================================================================
  // Data Fetching & WebSocket
  // ============================================================================

  async function refreshStatusOnly() {
    if (state.daemonStopped || (state.authRequired && !state.authenticated)) return;
    try {
      var st = await apiJson("/api/v1/status", "GET");
      if (st) renderStatus(st);
    } catch (_e) {}
  }

  async function refreshTorrents() {
    try {
      var d = await apiJson("/api/v1/torrents", "GET");
      renderTorrents(Array.isArray(d) ? d : (d && d.torrents) || [], true);
    } catch (_e) {}
  }

  async function refreshAlerts() {
    try {
      var d = await apiJson("/api/v1/alerts?limit=200", "GET");
      renderAlerts((d && d.alerts) || []);
    } catch (_e) {}
  }

  async function refreshSettings() {
    try {
      var g = await apiJson("/api/v1/settings", "GET");
      renderGeneralSettings(g);
    } catch (_e) {}
  }

  async function refreshDiagnostics() {
    try {
      var d = await apiJson("/api/v1/diagnostics", "GET");
      renderDiagnostics(d);
    } catch (err) {
      toast("Diagnostics fetch failed: " + humanizeError(err), "error");
    }
  }

  async function fetchAllCore() {
    if (state.daemonStopped || (state.authRequired && !state.authenticated)) return;
    var tasks = await Promise.allSettled([
      apiJson("/api/v1/status", "GET"),
      apiJson("/api/v1/interfaces", "GET"),
      apiJson("/api/v1/torrents", "GET"),
      apiJson("/api/v1/alerts?limit=100", "GET"),
      apiJson("/api/v1/mptcp", "GET"),
      apiJson("/api/v1/settings", "GET")
    ]);
    if (state.daemonStopped || (state.authRequired && !state.authenticated)) return;
    var anyOk = false;
    if (tasks[0].status === "fulfilled" && tasks[0].value) { anyOk = true; renderStatus(tasks[0].value); }
    if (tasks[1].status === "fulfilled" && tasks[1].value) { anyOk = true; renderInterfaces(tasks[1].value.interfaces || tasks[1].value, true); }
    if (tasks[2].status === "fulfilled" && tasks[2].value) { anyOk = true; renderTorrents(tasks[2].value.torrents || tasks[2].value, true); }
    if (tasks[3].status === "fulfilled" && tasks[3].value) { anyOk = true; renderAlerts(tasks[3].value.alerts || []); }
    if (tasks[4].status === "fulfilled" && tasks[4].value) { anyOk = true; renderMptcp(tasks[4].value); }
    if (tasks[5].status === "fulfilled" && tasks[5].value) { anyOk = true; renderGeneralSettings(tasks[5].value); }

    if (!anyOk && !state.hadLiveSuccess) {
      var offMsg = $("offline-msg");
      if (offMsg) offMsg.textContent = "Unable to reach JumpUp daemon telemetry API.";
      var retryBtn = $("btn-offline-retry");
      if (retryBtn) retryBtn.classList.remove("hidden");
      var offBanner = $("offline-banner");
      if (offBanner) offBanner.classList.remove("hidden");
    }
  }

  function applySnapshot(snap) {
    if (!snap || typeof snap !== "object") return;
    if (snap.status) renderStatus(snap.status);
    if (snap.interfaces) renderInterfaces(snap.interfaces, true);
    if (snap.torrents) renderTorrents(snap.torrents, true);
    if (snap.alerts) renderAlerts(snap.alerts);
    if (snap.mptcp) renderMptcp(snap.mptcp);
    updateHeaderStatusBadge();
  }

  function connectWs() {
    if (state.daemonStopped || (state.authRequired && !state.authenticated)) return;
    if (state.ws || typeof WebSocket === "undefined") return;
    if (typeof location !== "undefined" && (location.protocol === "file:" || !location.host)) return;
    var proto = location.protocol === "https:" ? "wss:" : "ws:";
    var wsUrl = proto + "//" + location.host + "/api/v1/ws";
    var ws = new WebSocket(wsUrl);
    state.ws = ws;
    ws.onopen = function() {
      if (state.ws !== ws) return;
      state.wsBackoff = 1000;
      state.wsConnected = true;
      state.wsReconnecting = false;
      updateHeaderStatusBadge();
      refreshCsrfToken();
      if (state.pollTimer) {
        clearInterval(state.pollTimer);
        state.pollTimer = null;
      }
    };
    ws.onmessage = function(ev) {
      if (state.ws !== ws) return;
      try {
        applySnapshot(JSON.parse(ev.data));
      } catch (_e) {}
    };
    ws.onclose = function() {
      if (state.ws === ws) state.ws = null;
      state.wsConnected = false;
      if (state.daemonStopped || (state.authRequired && !state.authenticated)) return;
      state.wsReconnecting = true;
      updateHeaderStatusBadge();
      updateDocumentTitle();
      if (!state.pollTimer) state.pollTimer = setInterval(fetchAllCore, 2500);
      var delay = state.wsBackoff;
      state.wsBackoff = Math.min(15000, state.wsBackoff * 2);
      if (state.wsTimer) clearTimeout(state.wsTimer);
      state.wsTimer = setTimeout(connectWs, delay);
    };
    ws.onerror = function() {
      if (state.ws !== ws) return;
      try {
        ws.close();
      } catch (_e) {}
    };
  }

  // ============================================================================
  // Event Binding & Boot
  // ============================================================================

  function bindTablistKeyboard(tablistSel, btnSel, onActivate) {
    var list = document.querySelector(tablistSel);
    if (!list) return;
    list.addEventListener("keydown", function(ev) {
      if (ev.key !== "ArrowLeft" && ev.key !== "ArrowRight" && ev.key !== "Home" && ev.key !== "End") return;
      var btns = list.querySelectorAll(btnSel);
      if (!btns || !btns.length) return;
      var activeEl = typeof document !== "undefined" ? document.activeElement : null;
      var curIdx = -1;
      for (var i = 0; i < btns.length; i++) {
        if (btns[i] === activeEl) { curIdx = i; break; }
      }
      if (curIdx === -1) return;
      ev.preventDefault();
      var nextIdx = curIdx;
      if (ev.key === "ArrowRight") nextIdx = (curIdx + 1) % btns.length;
      else if (ev.key === "ArrowLeft") nextIdx = (curIdx - 1 + btns.length) % btns.length;
      else if (ev.key === "Home") nextIdx = 0;
      else if (ev.key === "End") nextIdx = btns.length - 1;
      focusElementSafely(btns[nextIdx]);
      onActivate(btns[nextIdx]);
    });
  }

  function bindEvents() {
    $("btn-theme-toggle").addEventListener("click", function() {
      var cur = document.documentElement.getAttribute("data-theme") || "dark";
      applyTheme(cur === "dark" ? "light" : "dark");
    });

    var retryBtn = $("btn-offline-retry");
    if (retryBtn) {
      retryBtn.addEventListener("click", function() {
        fetchAllCore();
        connectWs();
      });
    }

    $("tab-btn-torrents").addEventListener("click", function() { switchTab("torrents"); });
    $("tab-btn-wans").addEventListener("click", function() { switchTab("wans"); });
    $("tab-btn-settings").addEventListener("click", function() { switchTab("settings"); });
    $("tab-btn-alerts").addEventListener("click", function() { switchTab("alerts"); });
    $("tab-btn-diag").addEventListener("click", function() { switchTab("diagnostics"); });

    bindTablistKeyboard(".cmd-nav", ".tab-btn", function(btn) {
      switchTab(btn.getAttribute("data-tab") || "torrents");
    });
    bindTablistKeyboard(".inspector-tabs", ".insp-tab-btn", function(btn) {
      switchInspectorTab(btn.getAttribute("data-insp") || "general");
    });
    bindTablistKeyboard(".add-mode-seg", ".seg-btn", function(btn) {
      setAddTorrentMode(btn.id === "add-mode-file" ? "file" : "magnet");
    });

    var toggleMcBtn = $("btn-toggle-mc-chart");
    if (toggleMcBtn) {
      toggleMcBtn.addEventListener("click", function() {
        setMcChartCollapsed(!state.mcChartCollapsed);
      });
    }

    var toggleInactiveBtn = $("btn-toggle-inactive-wans");
    if (toggleInactiveBtn) {
      toggleInactiveBtn.addEventListener("click", function() {
        state.showInactiveWans = !state.showInactiveWans;
        syncActiveInterfaceViews();
      });
    }

    var toggleFlowBtn = $("btn-toggle-flow");
    if (toggleFlowBtn) {
      toggleFlowBtn.addEventListener("click", function() {
        setFlowCollapsed(!state.flowCollapsed);
      });
    }

    $("mc-mode-dl").addEventListener("click", function() {
      state.mcChartMode = "dl";
      $("mc-mode-dl").classList.add("active");
      $("mc-mode-ul").classList.remove("active");
      updateStackedCharts();
    });
    $("mc-mode-ul").addEventListener("click", function() {
      state.mcChartMode = "ul";
      $("mc-mode-ul").classList.add("active");
      $("mc-mode-dl").classList.remove("active");
      updateStackedCharts();
    });
    $("wans-mode-dl").addEventListener("click", function() {
      state.wansChartMode = "dl";
      $("wans-mode-dl").classList.add("active");
      $("wans-mode-ul").classList.remove("active");
      updateStackedCharts();
    });
    $("wans-mode-ul").addEventListener("click", function() {
      state.wansChartMode = "ul";
      $("wans-mode-ul").classList.add("active");
      $("wans-mode-dl").classList.remove("active");
      updateStackedCharts();
    });

    bindChartHover("mc-hover-overlay", "mc-chart-svg", 64, 604, 60, function(i) { state.mcHoverIdx = i; });
    bindChartHover("wans-hover-overlay", "wans-chart-svg", 68, 878, 120, function(i) { state.wansHoverIdx = i; });

    $("btn-open-new-modal").addEventListener("click", function() { openAddModal("magnet"); });
    $("btn-close-new-modal").addEventListener("click", closeAddModal);
    $("btn-cancel-new-modal").addEventListener("click", closeAddModal);
    if ($("add-mode-magnet")) {
      $("add-mode-magnet").addEventListener("click", function() {
        setAddTorrentMode("magnet");
        focusElementSafely($("magnet-input"));
      });
    }
    if ($("add-mode-file")) {
      $("add-mode-file").addEventListener("click", function() {
        setAddTorrentMode("file");
      });
    }
    if ($("magnet-input")) {
      $("magnet-input").addEventListener("input", function() {
        if ($("magnet-input").value.trim()) {
          setAddTorrentMode("magnet");
          if (state.selectedBase64) clearSelectedFile();
        }
      });
    }
    $("btn-add-torrent").addEventListener("click", submitAddTorrent);
    $("add-torrent-form").addEventListener("submit", function(ev) {
      ev.preventDefault();
      submitAddTorrent();
    });
    $("btn-clear-file").addEventListener("click", clearSelectedFile);
    $("file-picker").addEventListener("change", function(ev) {
      var files = ev.target && ev.target.files;
      handleSelectedFile(files && files[0]);
    });
    var dz = $("drop-zone");
    if (dz) {
      dz.addEventListener("dragover", function(ev) { ev.preventDefault(); dz.classList.add("drag-over"); });
      dz.addEventListener("dragleave", function() { dz.classList.remove("drag-over"); });
      dz.addEventListener("drop", function(ev) {
        ev.preventDefault();
        dz.classList.remove("drag-over");
        var files = ev && ev.dataTransfer && ev.dataTransfer.files;
        handleSelectedFile(files && files[0]);
      });
    }

    var panelTorrents = $("panel-torrents");
    if (panelTorrents) {
      panelTorrents.addEventListener("dragover", function(ev) {
        if (ev.dataTransfer && ev.dataTransfer.types) {
          ev.preventDefault();
          panelTorrents.classList.add("panel-drop-over");
        }
      });
      panelTorrents.addEventListener("dragleave", function(ev) {
        if (ev.target === panelTorrents) panelTorrents.classList.remove("panel-drop-over");
      });
      panelTorrents.addEventListener("drop", function(ev) {
        panelTorrents.classList.remove("panel-drop-over");
        var files = ev && ev.dataTransfer && ev.dataTransfer.files;
        if (files && files[0]) {
          ev.preventDefault();
          openAddModal("file");
          handleSelectedFile(files[0]);
        }
      });
    }

    $("btn-bulk-resume").addEventListener("click", function() { runBulkAction("resume", false, false); });
    $("btn-bulk-pause").addEventListener("click", function() { runBulkAction("pause", false, false); });
    $("btn-bulk-remove").addEventListener("click", function() { openConfirmRemove(Object.keys(state.selectedIds)); });
    if ($("btn-clear-selection")) {
      $("btn-clear-selection").addEventListener("click", function() {
        state.selectedIds = Object.create(null);
        updateSelectionSummary();
        renderTorrents(state.torrents);
      });
    }
    $("btn-resume-all").addEventListener("click", function() { runBulkAction("resume", true, false); });
    $("btn-pause-all").addEventListener("click", function() { runBulkAction("pause", true, false); });

    $("btn-close-confirm-modal").addEventListener("click", closeConfirmRemove);
    $("btn-cancel-remove").addEventListener("click", closeConfirmRemove);
    $("btn-confirm-remove").addEventListener("click", confirmPendingRemove);

    $("btn-open-settings-modal").addEventListener("click", openSettingsModal);
    $("btn-dl-cap-pill").addEventListener("click", openSettingsModal);
    $("btn-ul-cap-pill").addEventListener("click", openSettingsModal);
    $("btn-close-settings-modal").addEventListener("click", closeSettingsModal);
    $("btn-cancel-settings-modal").addEventListener("click", closeSettingsModal);
    $("btn-save-modal-settings").addEventListener("click", function() { saveGeneralSettingsFrom("mod", true); });
    $("btn-save-tab-settings").addEventListener("click", function() { saveGeneralSettingsFrom("tab", false); });

    var presetChips = document.querySelectorAll(".preset-chip");
    for (var pc = 0; pc < presetChips.length; pc++) {
      (function(chip) {
        chip.addEventListener("click", function() {
          var parent = chip.parentNode;
          var targetId = parent ? parent.getAttribute("data-target") : "";
          var inp = targetId ? $(targetId) : null;
          if (!inp) return;
          inp.value = chip.getAttribute("data-kib") || "0";
          state.modSettingsDirty = true;
          updateSpeedPreviews();
        });
      })(presetChips[pc]);
    }
    if ($("mod-max-dl-kib")) $("mod-max-dl-kib").addEventListener("input", updateSpeedPreviews);
    if ($("mod-max-ul-kib")) $("mod-max-ul-kib").addEventListener("input", updateSpeedPreviews);
    if ($("tab-max-dl-kib")) $("tab-max-dl-kib").addEventListener("input", updateSpeedPreviews);
    if ($("tab-max-ul-kib")) $("tab-max-ul-kib").addEventListener("input", updateSpeedPreviews);

    $("filter-query").addEventListener("input", function(ev) {
      state.filterQuery = ev.target.value || "";
      renderTorrents(state.torrents);
    });
    if ($("btn-clear-filter")) {
      $("btn-clear-filter").addEventListener("click", function() {
        state.filterQuery = "";
        if ($("filter-query")) $("filter-query").value = "";
        renderTorrents(state.torrents);
        focusElementSafely($("filter-query"));
      });
    }
    $("chk-select-all").addEventListener("change", function(ev) {
      var chk = Boolean(ev.target.checked);
      var view = getFilteredSortedTorrents();
      for (var i = 0; i < view.length; i++) {
        var tid = view[i].id || view[i].infohash || "";
        if (!tid) continue;
        if (chk) state.selectedIds[tid] = true;
        else delete state.selectedIds[tid];
      }
      updateSelectionSummary();
      renderTorrents(state.torrents);
    });

    if ($("btn-more-filters")) {
      $("btn-more-filters").addEventListener("click", function(ev) {
        ev.stopPropagation();
        setMoreFiltersOpen(!state.moreFiltersOpen);
      });
    }
    document.addEventListener("click", function(ev) {
      if (!state.moreFiltersOpen) return;
      var wrap = ev.target && typeof ev.target.closest === "function" ? ev.target.closest(".more-filters-wrap") : null;
      if (!wrap) setMoreFiltersOpen(false);
    });

    var fltBtns = document.querySelectorAll(".filter-btn");
    for (var f = 0; f < fltBtns.length; f++) {
      (function(btn) {
        var df = btn.getAttribute("data-filter");
        if (!df) return;
        btn.addEventListener("click", function() {
          state.filterStatus = df;
          for (var j = 0; j < fltBtns.length; j++) {
            var bdf = fltBtns[j].getAttribute("data-filter");
            if (bdf) fltBtns[j].classList.toggle("active", fltBtns[j] === btn);
          }
          setMoreFiltersOpen(false, true);
          renderTorrents(state.torrents);
        });
      })(fltBtns[f]);
    }

    var sortThs = document.querySelectorAll("th.sortable");
    for (var s = 0; s < sortThs.length; s++) {
      (function(th) {
        var activateSort = function() {
          var key = th.getAttribute("data-sort") || "name";
          if (state.sortKey === key) state.sortAsc = !state.sortAsc;
          else {
            state.sortKey = key;
            state.sortAsc = true;
          }
          renderTorrents(state.torrents);
        };
        th.addEventListener("click", activateSort);
        th.addEventListener("keydown", function(ev) {
          if (ev.key === "Enter" || ev.key === " ") {
            ev.preventDefault();
            activateSort();
          }
        });
      })(sortThs[s]);
    }

    if ($("torrent-sort-select")) {
      $("torrent-sort-select").addEventListener("change", function(ev) {
        var parts = String(ev.target.value || "name:asc").split(":");
        state.sortKey = parts[0] || "name";
        state.sortAsc = parts[1] !== "desc";
        renderTorrents(state.torrents);
      });
    }

    var inspBtns = document.querySelectorAll(".insp-tab-btn");
    for (var ib = 0; ib < inspBtns.length; ib++) {
      (function(btn) {
        btn.addEventListener("click", function() {
          switchInspectorTab(btn.getAttribute("data-insp") || "general");
        });
      })(inspBtns[ib]);
    }
    $("btn-insp-refresh").addEventListener("click", refreshInspector);
    $("btn-insp-close").addEventListener("click", closeInspector);
    if ($("inspector-backdrop")) {
      $("inspector-backdrop").addEventListener("click", closeInspector);
    }
    if ($("btn-insp-copy-hash")) {
      $("btn-insp-copy-hash").addEventListener("click", function() {
        var h = state.inspectorData && state.inspectorData.summary && state.inspectorData.summary.infohash;
        if (h) copyTextSafely(h, "Infohash copied");
      });
    }
    if ($("btn-insp-toggle-pause")) {
      $("btn-insp-toggle-pause").addEventListener("click", function() {
        if (!state.inspectorId) return;
        var sum = state.inspectorData && state.inspectorData.summary;
        var paused = sum ? classifyTorrent(sum).paused : false;
        torrentAction(state.inspectorId, paused ? "resume" : "pause");
      });
    }
    if ($("btn-insp-remove")) {
      $("btn-insp-remove").addEventListener("click", function() {
        if (!state.inspectorId) return;
        var nm = state.inspectorData && state.inspectorData.summary && state.inspectorData.summary.name;
        openConfirmRemove([state.inspectorId], nm || state.inspectorId);
      });
    }

    var markDirty = function(formEl, key, onDirty) {
      if (!formEl) return;
      var setDirty = function() {
        state[key] = true;
        if (onDirty) onDirty();
      };
      formEl.addEventListener("input", setDirty);
      formEl.addEventListener("change", setDirty);
    };
    markDirty($("panel-settings-form"), "tabSettingsDirty", updateSettingsDirtyBadge);
    markDirty($("modal-settings-form"), "modSettingsDirty");
    markDirty($("mptcp-form"), "mptcpDirty");

    $("btn-save-mptcp").addEventListener("click", async function() {
      var btn = $("btn-save-mptcp");
      btn.disabled = true;
      try {
        var payload = {
          enabled: Boolean($("mptcp-enabled").checked),
          vps_host: $("mptcp-vps-host").value.trim(),
          vps_port: Number($("mptcp-vps-port").value) || 0,
          path_manager: $("mptcp-path-mgr").value || "kernel"
        };
        var res = await apiJson("/api/v1/mptcp", "POST", payload);
        state.mptcpDirty = false;
        renderMptcp(res);
        toast("MPTCP settings saved", "success");
      } catch (err) {
        toast("MPTCP save failed: " + humanizeError(err), "error");
      } finally {
        btn.disabled = false;
      }
    });

    if ($("btn-disk-banner-settings")) {
      $("btn-disk-banner-settings").addEventListener("click", function() {
        switchTab("settings");
      });
    }
    if ($("btn-run-setup-wizard")) {
      $("btn-run-setup-wizard").addEventListener("click", openOnboardingModal);
    }
    if ($("btn-onboarding-prev")) {
      $("btn-onboarding-prev").addEventListener("click", function() {
        setOnboardingStep(state.onboardingStep - 1);
      });
    }
    if ($("btn-onboarding-next")) {
      $("btn-onboarding-next").addEventListener("click", function() {
        if (state.onboardingStep === 1) {
          var sd = $("onb-save-dir") ? $("onb-save-dir").value.trim() : "";
          if (!sd) {
            toast("Enter a download save folder", "warn");
            return;
          }
        }
        setOnboardingStep(state.onboardingStep + 1);
      });
    }
    if ($("btn-onboarding-finish")) {
      $("btn-onboarding-finish").addEventListener("click", function() { submitOnboardingComplete(false); });
    }
    if ($("btn-onboarding-skip")) {
      $("btn-onboarding-skip").addEventListener("click", function() { submitOnboardingComplete(true); });
    }

    if ($("auth-login-form")) {
      $("auth-login-form").addEventListener("submit", submitAuthLogin);
    }
    if ($("btn-auth-logout")) {
      $("btn-auth-logout").addEventListener("click", performLogout);
    }

    if ($("btn-browse-tab-save-dir")) {
      $("btn-browse-tab-save-dir").addEventListener("click", function() { openDirPicker("tab-save-dir"); });
    }
    if ($("btn-browse-mod-save-dir")) {
      $("btn-browse-mod-save-dir").addEventListener("click", function() { openDirPicker("mod-save-dir"); });
    }
    if ($("btn-browse-add-save-dir")) {
      $("btn-browse-add-save-dir").addEventListener("click", function() { openDirPicker("save-dir-input"); });
    }
    if ($("btn-browse-onb-save-dir")) {
      $("btn-browse-onb-save-dir").addEventListener("click", function() { openDirPicker("onb-save-dir"); });
    }
    if ($("btn-close-dir-picker")) $("btn-close-dir-picker").addEventListener("click", closeDirPicker);
    if ($("btn-cancel-dir-picker")) $("btn-cancel-dir-picker").addEventListener("click", closeDirPicker);
    if ($("btn-dir-up")) {
      $("btn-dir-up").addEventListener("click", function() {
        if (state.dirPickerParentPath) loadDirBrowser(state.dirPickerParentPath);
      });
    }
    if ($("chk-dir-hidden")) {
      $("chk-dir-hidden").addEventListener("change", function() {
        loadDirBrowser(state.dirPickerCurrentPath);
      });
    }
    if ($("btn-dir-mkdir")) $("btn-dir-mkdir").addEventListener("click", createNewSubfolder);
    if ($("dir-new-name")) {
      $("dir-new-name").addEventListener("keydown", function(ev) {
        if (ev.key === "Enter") {
          ev.preventDefault();
          createNewSubfolder();
        }
      });
    }
    if ($("btn-dir-select")) {
      $("btn-dir-select").addEventListener("click", function() {
        applyChosenDirToTarget(state.dirPickerCurrentPath);
      });
    }
    if ($("btn-dir-native")) $("btn-dir-native").addEventListener("click", openNativeDirPicker);

    if ($("btn-quit-daemon")) {
      $("btn-quit-daemon").addEventListener("click", openQuitModal);
    }
    if ($("btn-close-quit-modal")) {
      $("btn-close-quit-modal").addEventListener("click", closeQuitModal);
    }
    if ($("btn-cancel-quit")) {
      $("btn-cancel-quit").addEventListener("click", closeQuitModal);
    }
    if ($("btn-confirm-quit")) {
      $("btn-confirm-quit").addEventListener("click", confirmQuitDaemon);
    }

    $("alert-sev-filter").addEventListener("change", function() { renderAlerts(state.alerts); });
    $("alert-iface-filter").addEventListener("change", function() { renderAlerts(state.alerts); });
    $("btn-refresh-alerts").addEventListener("click", refreshAlerts);
    $("btn-refresh-diag").addEventListener("click", refreshDiagnostics);
    if ($("btn-copy-diag")) {
      $("btn-copy-diag").addEventListener("click", function() {
        if (!state.diagnostics) {
          toast("Collect a diagnostics snapshot first", "warn");
          return;
        }
        copyTextSafely(JSON.stringify(state.diagnostics, null, 2), "Diagnostics report copied");
      });
    }

    document.addEventListener("keydown", function(ev) {
      if (ev.key === "Escape") {
        if ($("dir-picker-modal") && !$("dir-picker-modal").classList.contains("hidden")) closeDirPicker();
        else if ($("confirm-quit-modal") && !$("confirm-quit-modal").classList.contains("hidden")) closeQuitModal();
        else if ($("add-torrent-modal") && !$("add-torrent-modal").classList.contains("hidden")) closeAddModal();
        else if ($("confirm-remove-modal") && !$("confirm-remove-modal").classList.contains("hidden")) closeConfirmRemove();
        else if ($("settings-modal") && !$("settings-modal").classList.contains("hidden")) closeSettingsModal();
        else if ($("onboarding-modal") && !$("onboarding-modal").classList.contains("hidden")) closeOnboardingModal();
        else if (state.moreFiltersOpen) setMoreFiltersOpen(false, true);
        else if (state.inspectorId) closeInspector();
      } else if (ev.key === "/") {
        if (isAnyModalOrInspectorOpen() || state.activeTab !== "torrents") return;
        var active = typeof document !== "undefined" ? document.activeElement : null;
        var tag = active && active.tagName ? active.tagName.toUpperCase() : "";
        if (tag !== "INPUT" && tag !== "TEXTAREA" && tag !== "SELECT") {
          ev.preventDefault();
          var fq = $("filter-query");
          if (fq && typeof fq.focus === "function") focusElementSafely(fq);
        }
      }
    });
  }

  function boot() {
    initTheme();
    initMcChartCollapse();
    initFlowCollapse();
    updateHeaderStatusBadge();
    updateDocumentTitle();
    bindEvents();
    checkAuthAndStart();
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", boot);
  } else {
    boot();
  }
})();
