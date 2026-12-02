#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace jumpup::ui {

namespace detail {

inline constexpr std::array<std::string_view, 11> kDashboardHtmlChunks = {
    // Chunk 0: Document head & CSS theme variables + layout
    R"JUMPUP_HTML(<!DOCTYPE html>
<html lang="en" data-theme="dark">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>JumpUp Multi-WAN BitTorrent Dashboard</title>
<style>
:root {
  --bg: #0b111e;
  --bg-elev: #121a2b;
  --bg-card: #162033;
  --bg-input: #0e1626;
  --border: #25334d;
  --text: #e6edf7;
  --text-muted: #8fa3bf;
  --accent: #38bdf8;
  --accent-soft: rgba(56, 189, 248, 0.14);
  --green: #34d399;
  --green-soft: rgba(52, 211, 153, 0.15);
  --amber: #f59e0b;
  --amber-soft: rgba(245, 158, 11, 0.16);
  --red: #f43f5e;
  --red-soft: rgba(244, 63, 94, 0.16);
  --violet: #a78bfa;
  --violet-soft: rgba(167, 139, 250, 0.16);
  --shadow: 0 8px 24px rgba(0, 0, 0, 0.28);
  --radius: 12px;
  --font-sans: system-ui, -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Ubuntu, Cantarell, sans-serif;
  --font-mono: ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, "Liberation Mono", monospace;
}
html[data-theme="light"] {
  --bg: #f1f5f9;
  --bg-elev: #ffffff;
  --bg-card: #ffffff;
  --bg-input: #f8fafc;
  --border: #cbd5e1;
  --text: #0f172a;
  --text-muted: #475569;
  --accent: #0284c7;
  --accent-soft: rgba(2, 132, 199, 0.12);
  --green: #059669;
  --green-soft: rgba(5, 150, 105, 0.12);
  --amber: #d97706;
  --amber-soft: rgba(217, 119, 6, 0.14);
  --red: #e11d48;
  --red-soft: rgba(225, 29, 72, 0.12);
  --violet: #7c3aed;
  --violet-soft: rgba(124, 58, 237, 0.12);
  --shadow: 0 4px 16px rgba(15, 23, 42, 0.08);
}
* { box-sizing: border-box; }
body {
  margin: 0;
  font-family: var(--font-sans);
  background: var(--bg);
  color: var(--text);
  line-height: 1.45;
  -webkit-font-smoothing: antialiased;
}
.mono { font-family: var(--font-mono); font-variant-numeric: tabular-nums; }
.hidden { display: none !important; }
.container { max-width: 1440px; margin: 0 auto; padding: 16px 20px 48px; }
.topbar {
  background: var(--bg-elev);
  border-bottom: 1px solid var(--border);
  position: sticky;
  top: 0;
  z-index: 40;
}
.topbar-inner {
  max-width: 1440px;
  margin: 0 auto;
  padding: 12px 20px;
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
}
.brand { display: flex; align-items: center; gap: 12px; }
.brand-logo {
  width: 36px; height: 36px; border-radius: 10px;
  background: linear-gradient(135deg, var(--accent), var(--green));
  display: flex; align-items: center; justify-content: center;
  color: #06121e; font-weight: 800; flex-shrink: 0;
}
.brand h1 { margin: 0; font-size: 1.15rem; font-weight: 700; letter-spacing: -0.01em; }
.brand-sub { font-size: 0.78rem; color: var(--text-muted); }
.topbar-right { display: flex; align-items: center; gap: 8px; flex-wrap: wrap; }
.cap-pills { display: flex; gap: 6px; flex-wrap: wrap; }
.pill {
  display: inline-flex; align-items: center; gap: 6px;
  padding: 4px 10px; border-radius: 999px;
  font-size: 0.74rem; font-weight: 600;
  border: 1px solid var(--border); background: var(--bg-card); color: var(--text-muted);
}
.pill-live { background: var(--green-soft); color: var(--green); border-color: rgba(52,211,153,0.35); }
.pill-warn { background: var(--amber-soft); color: var(--amber); border-color: rgba(245,158,11,0.35); }
.pill-err { background: var(--red-soft); color: var(--red); border-color: rgba(244,63,94,0.35); }
.pill-info { background: var(--accent-soft); color: var(--accent); border-color: rgba(56,189,248,0.35); }
.pill-violet { background: var(--violet-soft); color: var(--violet); border-color: rgba(167,139,250,0.35); }
.dot { width: 8px; height: 8px; border-radius: 50%; background: currentColor; display: inline-block; }
.banner {
  margin-top: 14px; padding: 12px 16px; border-radius: var(--radius);
  border: 1px solid; display: flex; align-items: center; justify-content: space-between;
  gap: 12px; font-size: 0.9rem; font-weight: 500;
}
.banner-preview { background: var(--amber-soft); border-color: var(--amber); color: var(--amber); }
.banner-danger { background: var(--red-soft); border-color: var(--red); color: var(--red); }
)JUMPUP_HTML",

    // Chunk 1: Remaining CSS styles (tabs, cards, tables, forms, charts, toasts)
    R"JUMPUP_HTML(.tabs {
  display: flex; gap: 6px; margin: 16px 0; border-bottom: 1px solid var(--border); padding-bottom: 10px; flex-wrap: wrap;
}
.tab-btn {
  background: transparent; color: var(--text-muted); border: 1px solid transparent;
  padding: 7px 14px; border-radius: 8px; font-size: 0.9rem; font-weight: 600; cursor: pointer;
}
.tab-btn:hover { background: var(--bg-card); color: var(--text); }
.tab-btn.active { background: var(--accent-soft); color: var(--accent); border-color: rgba(56,189,248,0.35); }
.btn {
  display: inline-flex; align-items: center; justify-content: center; gap: 6px;
  padding: 7px 13px; border-radius: 8px; font-size: 0.84rem; font-weight: 600;
  border: 1px solid var(--border); background: var(--bg-card); color: var(--text);
  cursor: pointer; transition: opacity 0.15s, border-color 0.15s, background 0.15s;
}
.btn:hover:not(:disabled) { border-color: var(--accent); }
.btn:disabled { opacity: 0.55; cursor: not-allowed; }
.btn-primary { background: var(--accent); color: #06121e; border-color: var(--accent); }
.btn-danger { background: var(--red-soft); color: var(--red); border-color: rgba(244,63,94,0.4); }
.btn-success { background: var(--green-soft); color: var(--green); border-color: rgba(52,211,153,0.4); }
.btn-sm { padding: 4px 10px; font-size: 0.78rem; }
.kpi-grid {
  display: grid; grid-template-columns: repeat(auto-fit, minmax(175px, 1fr));
  gap: 12px; margin-bottom: 16px;
}
.card {
  background: var(--bg-card); border: 1px solid var(--border);
  border-radius: var(--radius); padding: 16px; box-shadow: var(--shadow);
}
.kpi-card { padding: 14px 16px; }
.kpi-label { font-size: 0.76rem; text-transform: uppercase; letter-spacing: 0.05em; color: var(--text-muted); margin-bottom: 4px; }
.kpi-val { font-size: 1.4rem; font-weight: 700; font-family: var(--font-mono); font-variant-numeric: tabular-nums; }
.kpi-sub { font-size: 0.76rem; color: var(--text-muted); margin-top: 2px; }
.section-hdr { display: flex; align-items: center; justify-content: space-between; gap: 12px; margin: 22px 0 12px; flex-wrap: wrap; }
.section-hdr h2 { margin: 0; font-size: 1.08rem; font-weight: 700; }
.chart-wrap { width: 100%; overflow: hidden; }
.chart-svg { width: 100%; height: 180px; display: block; }
.spark-svg { width: 100%; height: 42px; display: block; margin: 6px 0; }
.ifaces-grid {
  display: grid; grid-template-columns: repeat(auto-fit, minmax(360px, 1fr)); gap: 14px;
}
.iface-head { display: flex; align-items: flex-start; justify-content: space-between; gap: 10px; margin-bottom: 10px; }
.iface-title { display: flex; align-items: center; gap: 8px; flex-wrap: wrap; }
.iface-name { font-size: 1.06rem; font-weight: 700; font-family: var(--font-mono); }
.iface-meta { font-size: 0.78rem; color: var(--text-muted); display: flex; flex-wrap: wrap; gap: 8px 14px; margin-bottom: 10px; }
.metrics-row {
  display: grid; grid-template-columns: repeat(4, 1fr); gap: 8px;
  padding: 8px 0; border-top: 1px solid var(--border); border-bottom: 1px solid var(--border);
  margin: 8px 0; font-size: 0.78rem;
}
.metric-box span { display: block; color: var(--text-muted); font-size: 0.71rem; }
.metric-box strong { font-family: var(--font-mono); font-size: 0.85rem; }
.bar-wrap { margin: 8px 0; }
.bar-label { display: flex; justify-content: space-between; font-size: 0.75rem; color: var(--text-muted); margin-bottom: 4px; }
.bar-track { height: 7px; border-radius: 999px; background: var(--bg-input); overflow: hidden; border: 1px solid var(--border); }
.bar-fill { height: 100%; border-radius: 999px; background: var(--accent); transition: width 0.25s; }
.bar-fill-ul { background: var(--green); }
.bar-fill-warn { background: var(--amber); }
.bar-fill-err { background: var(--red); }
details.policy-box { margin-top: 10px; border-top: 1px solid var(--border); padding-top: 8px; }
details.policy-box summary { cursor: pointer; font-size: 0.82rem; font-weight: 600; color: var(--accent); user-select: none; }
.form-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(140px, 1fr)); gap: 10px; margin-top: 10px; }
.field { display: flex; flex-direction: column; gap: 4px; font-size: 0.78rem; color: var(--text-muted); }
.field-row { display: flex; align-items: center; gap: 8px; font-size: 0.82rem; color: var(--text); }
input[type="text"], input[type="number"], select {
  background: var(--bg-input); color: var(--text); border: 1px solid var(--border);
  border-radius: 8px; padding: 7px 10px; font-size: 0.85rem; width: 100%;
}
input[type="text"]:focus, input[type="number"]:focus, select:focus { outline: 2px solid var(--accent); border-color: var(--accent); }
.add-form { display: grid; grid-template-columns: 2fr 1fr auto; gap: 10px; align-items: end; }
.file-row { display: flex; align-items: center; gap: 10px; flex-wrap: wrap; margin-top: 10px; font-size: 0.82rem; color: var(--text-muted); }
.table-wrap { overflow-x: auto; }
table { width: 100%; border-collapse: collapse; font-size: 0.84rem; }
th, td { text-align: left; padding: 10px 8px; border-bottom: 1px solid var(--border); vertical-align: middle; }
th { color: var(--text-muted); font-size: 0.75rem; text-transform: uppercase; letter-spacing: 0.04em; }
.wan-stack { display: flex; height: 8px; border-radius: 999px; overflow: hidden; background: var(--bg-input); min-width: 110px; margin-bottom: 4px; }
.wan-badges { display: flex; flex-wrap: wrap; gap: 4px; }
.wan-chip { font-size: 0.7rem; padding: 2px 6px; border-radius: 6px; font-family: var(--font-mono); border: 1px solid var(--border); }
.mptcp-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(170px, 1fr)); gap: 12px; align-items: end; }
.toast-box { position: fixed; right: 16px; bottom: 16px; z-index: 90; display: flex; flex-direction: column; gap: 8px; max-width: 380px; }
.toast {
  padding: 10px 14px; border-radius: 10px; border: 1px solid var(--border);
  background: var(--bg-elev); color: var(--text); box-shadow: var(--shadow); font-size: 0.84rem;
}
.toast-success { border-color: var(--green); }
.toast-error { border-color: var(--red); }
.toast-warn { border-color: var(--amber); }
@media (max-width: 820px) {
  .add-form { grid-template-columns: 1fr; }
  .ifaces-grid { grid-template-columns: 1fr; }
  .metrics-row { grid-template-columns: repeat(2, 1fr); }
}
</style>
</head>
)JUMPUP_HTML",

    // Chunk 2: Body HTML structure (Header, Banners, Tabs, Overview, Alerts, Diagnostics, Toasts)
    R"JUMPUP_HTML(<body>
<header class="topbar">
  <div class="topbar-inner">
    <div class="brand">
      <div class="brand-logo" aria-hidden="true">JU</div>
      <div>
        <h1>JumpUp</h1>
        <div class="brand-sub">Multi-WAN BitTorrent Control Center</div>
      </div>
    </div>
    <div class="topbar-right">
      <div id="cap-pills" class="cap-pills"></div>
      <span id="ws-badge" class="pill pill-warn"><span class="dot"></span><span id="ws-status-text">CONNECTING</span></span>
      <button id="btn-refresh-now" type="button" class="btn btn-sm">Refresh</button>
      <button id="btn-theme-toggle" type="button" class="btn btn-sm">Light Theme</button>
    </div>
  </div>
</header>

<main class="container">
  <div id="preview-banner" class="banner banner-preview hidden">
    <span><strong>UI PREVIEW MODE</strong> — Simulated telemetry for layout &amp; control testing; not real multi-WAN networking.</span>
    <span class="pill pill-warn">SIMULATED</span>
  </div>
  <div id="all-down-banner" class="banner banner-danger hidden">
    <span><strong>ANTI-LEAK PAUSE ACTIVE</strong> — All WAN interfaces are unavailable or disabled; torrent traffic is paused to prevent default-route leaks.</span>
    <span class="pill pill-err">PAUSED</span>
  </div>

  <nav class="tabs" aria-label="Dashboard sections">
    <button id="tab-btn-overview" type="button" class="tab-btn active" data-tab="overview">Overview</button>
    <button id="tab-btn-alerts" type="button" class="tab-btn" data-tab="alerts">Alerts (<span id="alerts-count">0</span>)</button>
    <button id="tab-btn-diag" type="button" class="tab-btn" data-tab="diagnostics">Diagnostics</button>
  </nav>

  <section id="panel-overview">
    <div class="kpi-grid">
      <div class="card kpi-card">
        <div class="kpi-label">Download Rate</div>
        <div id="kpi-dl-rate" class="kpi-val">0 B/s</div>
        <div id="kpi-rx-total" class="kpi-sub">Total Rx: 0 B</div>
      </div>
      <div class="card kpi-card">
        <div class="kpi-label">Upload Rate</div>
        <div id="kpi-ul-rate" class="kpi-val">0 B/s</div>
        <div id="kpi-tx-total" class="kpi-sub">Total Tx: 0 B</div>
      </div>
      <div class="card kpi-card">
        <div class="kpi-label">Active Torrents</div>
        <div id="kpi-torrents" class="kpi-val">0 / 0</div>
        <div class="kpi-sub">Running / Total</div>
      </div>
      <div class="card kpi-card">
        <div class="kpi-label">Active Peers</div>
        <div id="kpi-peers" class="kpi-val">0</div>
        <div class="kpi-sub">Across healthy WANs</div>
      </div>
      <div class="card kpi-card">
        <div class="kpi-label">Verified Data</div>
        <div id="kpi-verified" class="kpi-val">0 B</div>
        <div class="kpi-sub">SHA-1 / SHA-256 verified</div>
      </div>
      <div class="card kpi-card">
        <div class="kpi-label">MPTCP Tunnel</div>
        <div id="kpi-mptcp" class="kpi-val">Standby</div>
        <div id="kpi-mptcp-sub" class="kpi-sub">Direct PBR mode</div>
      </div>
    </div>

    <div class="card">
      <div class="section-hdr" style="margin-top:0;margin-bottom:8px;">
        <h2>Aggregate Throughput (Last 60s)</h2>
        <div style="display:flex;gap:12px;font-size:0.78rem;">
          <span style="color:var(--accent);">Download: <strong id="chart-dl-cur" class="mono">0 B/s</strong></span>
          <span style="color:var(--green);">Upload: <strong id="chart-ul-cur" class="mono">0 B/s</strong></span>
          <span style="color:var(--text-muted);">Peak: <strong id="chart-peak" class="mono">0 B/s</strong></span>
        </div>
      </div>
      <div class="chart-wrap">
        <svg id="global-chart-svg" class="chart-svg" viewBox="0 0 720 180" preserveAspectRatio="none">
          <line x1="60" y1="16" x2="708" y2="16" stroke="var(--border)" stroke-dasharray="3 3" />
          <line x1="60" y1="84" x2="708" y2="84" stroke="var(--border)" stroke-dasharray="3 3" />
          <line x1="60" y1="152" x2="708" y2="152" stroke="var(--border)" />
          <text id="chart-y-max" x="4" y="20" fill="var(--text-muted)" font-size="11">1 KB/s</text>
          <text id="chart-y-mid" x="4" y="88" fill="var(--text-muted)" font-size="11">512 B/s</text>
          <text x="4" y="155" fill="var(--text-muted)" font-size="11">0 B/s</text>
          <text x="60" y="172" fill="var(--text-muted)" font-size="11">-60s</text>
          <text x="372" y="172" fill="var(--text-muted)" font-size="11">-30s</text>
          <text x="684" y="172" fill="var(--text-muted)" font-size="11">Now</text>
          <polygon id="chart-dl-area" fill="rgba(56,189,248,0.16)" points="" />
          <polyline id="chart-dl-line" fill="none" stroke="var(--accent)" stroke-width="2.2" points="" />
          <polyline id="chart-ul-line" fill="none" stroke="var(--green)" stroke-width="2" points="" />
        </svg>
      </div>
    </div>

    <div class="section-hdr">
      <h2>WAN Interfaces</h2>
      <span id="iface-summary" class="brand-sub">0 interfaces discovered</span>
    </div>
    <div id="interfaces-grid" class="ifaces-grid">
      <div class="card">Loading network interfaces...</div>
    </div>

    <div class="section-hdr">
      <h2>Torrents</h2>
      <label class="field-row" style="font-size:0.8rem;color:var(--text-muted);">
        <input id="chk-delete-files" type="checkbox"> Delete downloaded files on remove
      </label>
    </div>
    <div class="card" style="margin-bottom:14px;">
      <form id="add-torrent-form">
        <div class="add-form">
          <div class="field">
            <label for="magnet-input">Magnet URI</label>
            <input id="magnet-input" name="magnet" type="text" placeholder="magnet:?xt=urn:btih:... (paste magnet URI)" autocomplete="off">
          </div>
          <div class="field">
            <label for="save-dir-input">Save Directory (optional)</label>
            <input id="save-dir-input" name="save_dir" type="text" placeholder="/path/to/downloads">
          </div>
          <button id="btn-add-torrent" type="button" class="btn btn-primary">Add Torrent</button>
        </div>
        <div class="file-row">
          <label for="file-picker">Or upload metadata file:</label>
          <input id="file-picker" name="package_file" type="file" accept=".torrent" aria-label="Choose local metadata file">
          <span id="file-chosen-name" class="mono"></span>
          <button id="btn-clear-file" type="button" class="btn btn-sm hidden">Clear File</button>
        </div>
      </form>
    </div>
    <div class="card table-wrap">
      <table>
        <thead>
          <tr>
            <th>Torrent</th>
            <th>State</th>
            <th>Progress</th>
            <th>DL / UL</th>
            <th>ETA</th>
            <th>Peers by WAN</th>
            <th>Actions</th>
          </tr>
        </thead>
        <tbody id="torrents-tbody">
          <tr><td colspan="7" style="color:var(--text-muted);">No active torrents.</td></tr>
        </tbody>
      </table>
    </div>
)JUMPUP_HTML",

    // Chunk 3: MPTCP Card, Alerts Panel, Diagnostics Panel, Toast container, JS start
    R"JUMPUP_HTML(    <div class="section-hdr">
      <h2>MPTCP &amp; Optional VPS Tunnel</h2>
      <span id="mptcp-status-pill" class="pill">Checking...</span>
    </div>
    <div class="card">
      <form id="mptcp-form" class="mptcp-grid">
        <label class="field-row">
          <input id="mptcp-enabled" type="checkbox"> Enable MPTCP Tunnel
        </label>
        <div class="field">
          <label for="mptcp-vps-host">VPS Host</label>
          <input id="mptcp-vps-host" type="text" placeholder="vps.example.com or IP">
        </div>
        <div class="field">
          <label for="mptcp-vps-port">VPS Port</label>
          <input id="mptcp-vps-port" type="number" min="0" max="65535" placeholder="443">
        </div>
        <div class="field">
          <label for="mptcp-path-mgr">Path Manager</label>
          <select id="mptcp-path-mgr">
            <option value="kernel">kernel</option>
            <option value="userspace">userspace</option>
          </select>
        </div>
        <button id="btn-save-mptcp" type="button" class="btn btn-primary">Save MPTCP</button>
      </form>
    </div>
  </section>

  <section id="panel-alerts" class="hidden">
    <div class="section-hdr" style="margin-top:0;">
      <h2>System Alerts</h2>
      <div style="display:flex;gap:8px;flex-wrap:wrap;">
        <select id="alert-sev-filter" style="width:auto;">
          <option value="ALL">All Severities</option>
          <option value="INFO">INFO</option>
          <option value="WARNING">WARNING</option>
          <option value="ERROR">ERROR</option>
          <option value="CRITICAL">CRITICAL</option>
        </select>
        <select id="alert-iface-filter" style="width:auto;">
          <option value="ALL">All Interfaces</option>
        </select>
        <button id="btn-refresh-alerts" type="button" class="btn btn-sm">Refresh Alerts</button>
      </div>
    </div>
    <div class="card table-wrap">
      <table>
        <thead>
          <tr><th>Time</th><th>Severity</th><th>Component</th><th>Interface</th><th>Code</th><th>Message</th></tr>
        </thead>
        <tbody id="alerts-tbody">
          <tr><td colspan="6" style="color:var(--text-muted);">No alerts recorded.</td></tr>
        </tbody>
      </table>
    </div>
  </section>

  <section id="panel-diagnostics" class="hidden">
    <div class="section-hdr" style="margin-top:0;">
      <h2>System &amp; Anti-Leak Diagnostics</h2>
      <button id="btn-refresh-diag" type="button" class="btn btn-sm">Collect Snapshot</button>
    </div>
    <div id="diag-summary-grid" class="kpi-grid"></div>
    <div class="card table-wrap" style="margin-bottom:14px;">
      <h3 style="margin:0 0 10px;font-size:0.95rem;">Active Peer Sockets</h3>
      <table>
        <thead><tr><th>Proto</th><th>State</th><th>Local</th><th>Remote</th><th>fwmark</th><th>Process</th></tr></thead>
        <tbody id="diag-sockets-tbody"></tbody>
      </table>
    </div>
    <div class="card table-wrap" style="margin-bottom:14px;">
      <h3 style="margin:0 0 10px;font-size:0.95rem;">PBR Rules &amp; Route Status</h3>
      <table>
        <thead><tr><th>Interface</th><th>Active</th><th>Link</th><th>fwmark</th><th>Table</th><th>Rules / Routes</th><th>Warnings</th></tr></thead>
        <tbody id="diag-routes-tbody"></tbody>
      </table>
    </div>
    <div class="card table-wrap">
      <h3 style="margin:0 0 10px;font-size:0.95rem;">Quarantined IPs, Strikes &amp; Block Latency</h3>
      <div id="diag-extra-box" class="brand-sub">Click "Collect Snapshot" to query /api/v1/diagnostics.</div>
    </div>
  </section>
</main>
<div id="toast-box" class="toast-box"></div>
<script>
(function() {
  "use strict";
  var API_BASE = "/api/v1/";
  var WAN_COLORS = ["#38bdf8", "#34d399", "#a78bfa", "#f59e0b", "#fb7185", "#2dd4bf"];
  var state = {
    status: null,
    interfaces: [],
    torrents: [],
    alerts: [],
    mptcp: null,
    diagnostics: null,
    globalHistory: [],
    ifaceHistory: Object.create(null),
    ifaceRefs: Object.create(null),
    selectedBase64: "",
    selectedFileName: "",
    addingTorrent: false,
    ws: null,
    wsBackoff: 1000,
    wsTimer: null,
    pollTimer: null,
    activeTab: "overview"
  };

  function $(id) { return document.getElementById(id); }
  function escHtml(s) {
    return String(s == null ? "" : s)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;")
      .replace(/'/g, "&#39;");
  }
  function fmtBytes(b) {
    var v = Number(b) || 0;
    if (v < 1024) return v.toFixed(0) + " B";
    var u = ["KB", "MB", "GB", "TB"];
    var idx = -1;
    while (v >= 1024 && idx + 1 < u.length) { v /= 1024; idx++; }
    return v.toFixed(v >= 100 ? 1 : 2) + " " + u[idx];
  }
  function fmtRate(bps) { return fmtBytes(bps) + "/s"; }
  function fmtEta(sec) {
    var s = Number(sec);
    if (!isFinite(s) || s < 0) return "--";
    if (s < 60) return Math.round(s) + "s";
    var m = Math.floor(s / 60);
    var rem = Math.round(s % 60);
    if (m < 60) return m + "m " + rem + "s";
    var h = Math.floor(m / 60);
    return h + "h " + (m % 60) + "m";
  }
  function fmtHexMark(m) {
    var n = Number(m) || 0;
    return n > 0 ? "0x" + n.toString(16) : "0x0";
  }
  function wanColor(name, idx) {
    var h = 0;
    var str = String(name || "");
    for (var i = 0; i < str.length; i++) h = (h * 31 + str.charCodeAt(i)) >>> 0;
    return WAN_COLORS[(typeof idx === "number" ? idx : h) % WAN_COLORS.length];
  }
  function statePillClass(st) {
    var s = String(st || "").toUpperCase();
    if (s === "UP_HEALTHY") return "pill pill-live";
    if (s === "WARMUP" || s === "DEGRADED") return "pill pill-warn";
    if (s === "DOWN") return "pill pill-err";
    return "pill";
  }
  function toast(msg, kind) {
    var box = $("toast-box");
    if (!box) return;
    var el = document.createElement("div");
    el.className = "toast" + (kind ? " toast-" + kind : "");
    el.textContent = String(msg);
    box.appendChild(el);
    setTimeout(function() { el.remove(); }, 4200);
  }
  async function apiJson(relPath, method, body) {
    var url = relPath.indexOf("/api/v1/") === 0 ? relPath : (API_BASE + relPath.replace(/^\/+/, ""));
    var init = { method: method || "GET", headers: {} };
    if (body !== undefined) {
      init.headers["Content-Type"] = "application/json";
      init.body = JSON.stringify(body);
    }
    var resp = await fetch(url, init);
    var txt = await resp.text();
    var data = null;
    try { data = txt ? JSON.parse(txt) : null; } catch (_e) { data = null; }
    if (!resp.ok) {
      var errMsg = (data && data.error) ? data.error : ("HTTP " + resp.status);
      throw new Error(errMsg);
    }
    return data;
  }
)JUMPUP_HTML",

    // Chunk 4: Theme, Tabs, Global Status & SVG Charts
    R"JUMPUP_HTML(  function applyTheme(theme) {
    var t = theme === "light" ? "light" : "dark";
    document.documentElement.setAttribute("data-theme", t);
    var btn = $("btn-theme-toggle");
    if (btn) btn.textContent = t === "dark" ? "Light Theme" : "Dark Theme";
    try { localStorage.setItem("jumpup_theme", t); } catch (_e) {}
  }
  function initTheme() {
    var saved = "";
    try { saved = localStorage.getItem("jumpup_theme") || ""; } catch (_e) {}
    if (!saved && typeof window.matchMedia === "function") {
      try {
        if (window.matchMedia("(prefers-color-scheme: light)").matches) saved = "light";
      } catch (_e) {}
    }
    applyTheme(saved || "dark");
  }
  function switchTab(tab) {
    state.activeTab = tab;
    var tabs = ["overview", "alerts", "diagnostics"];
    for (var i = 0; i < tabs.length; i++) {
      var name = tabs[i];
      var panel = $("panel-" + name);
      var btn = $("tab-btn-" + (name === "diagnostics" ? "diag" : name));
      if (panel) panel.classList.toggle("hidden", name !== tab);
      if (btn) btn.classList.toggle("active", name === tab);
    }
    if (tab === "diagnostics") refreshDiagnostics();
    if (tab === "alerts") refreshAlerts();
  }
  function updateGlobalChart() {
    var hist = state.globalHistory;
    if (!hist.length) return;
    var maxRate = 1024;
    for (var i = 0; i < hist.length; i++) {
      if (hist[i].dl > maxRate) maxRate = hist[i].dl;
      if (hist[i].ul > maxRate) maxRate = hist[i].ul;
    }
    maxRate *= 1.15;
    var x0 = 60, w = 648, yTop = 16, h = 136, yBot = yTop + h;
    var n = hist.length;
    var dlPts = [];
    var ulPts = [];
    for (var j = 0; j < n; j++) {
      var x = n === 1 ? (x0 + w) : (x0 + (j / (n - 1)) * w);
      var yDl = yBot - (hist[j].dl / maxRate) * h;
      var yUl = yBot - (hist[j].ul / maxRate) * h;
      dlPts.push(x.toFixed(1) + "," + yDl.toFixed(1));
      ulPts.push(x.toFixed(1) + "," + yUl.toFixed(1));
    }
    var last = hist[n - 1];
    $("chart-dl-cur").textContent = fmtRate(last.dl);
    $("chart-ul-cur").textContent = fmtRate(last.ul);
    $("chart-peak").textContent = fmtRate(maxRate / 1.15);
    $("chart-y-max").textContent = fmtRate(maxRate);
    $("chart-y-mid").textContent = fmtRate(maxRate / 2);
    $("chart-dl-line").setAttribute("points", dlPts.join(" "));
    $("chart-ul-line").setAttribute("points", ulPts.join(" "));
    var firstX = n === 1 ? (x0 + w) : x0;
    $("chart-dl-area").setAttribute("points", firstX.toFixed(1) + "," + yBot + " " + dlPts.join(" ") + " " + (x0 + w) + "," + yBot);
  }
  function renderStatus(st) {
    if (!st) return;
    state.status = st;
    $("preview-banner").classList.toggle("hidden", !st.preview_mode);
    $("all-down-banner").classList.toggle("hidden", !st.all_wans_down_paused);
    $("kpi-dl-rate").textContent = fmtRate(st.dl_rate || 0);
    $("kpi-ul-rate").textContent = fmtRate(st.ul_rate || 0);
    $("kpi-rx-total").textContent = "Total Rx: " + fmtBytes(st.total_rx_bytes || 0);
    $("kpi-tx-total").textContent = "Total Tx: " + fmtBytes(st.total_tx_bytes || 0);
    $("kpi-torrents").textContent = (st.active_torrents || 0) + " / " + (st.total_torrents || 0);
    $("kpi-peers").textContent = String(st.active_peers || 0);
    $("kpi-verified").textContent = fmtBytes(st.verified_bytes || 0);
    var m = st.mptcp || state.mptcp;
    if (m) {
      $("kpi-mptcp").textContent = m.tunnel_active ? "Tunnel Active" : (m.enabled ? "Enabled" : "Standby");
      $("kpi-mptcp-sub").textContent = m.supported ? ("Path: " + (m.path_manager || "kernel")) : "Kernel MPTCP unavailable";
    }
    var pills = $("cap-pills");
    if (pills) {
      pills.innerHTML = "";
      var addPill = function(label, cls) {
        var sp = document.createElement("span");
        sp.className = "pill " + (cls || "");
        sp.textContent = label;
        pills.appendChild(sp);
      };
      addPill(String(st.platform || "unknown").toUpperCase(), "pill-info");
      var caps = st.capabilities || {};
      if (caps.pbr_supported) addPill("PBR", "");
      if (caps.antileak_supported) addPill("ANTI-LEAK", "");
      if (caps.fwmark_supported) addPill("FWMARK", "");
      if (caps.mptcp_supported) addPill("MPTCP", "pill-violet");
      if (caps.has_elevation) addPill("ELEVATED", "pill-live");
    }
    state.globalHistory.push({ dl: Number(st.dl_rate) || 0, ul: Number(st.ul_rate) || 0 });
    if (state.globalHistory.length > 60) state.globalHistory.shift();
    updateGlobalChart();
  }
)JUMPUP_HTML",

    // Chunk 5: Per-WAN Interface Cards (in-place DOM creation & updates + Policy Editor)
    R"JUMPUP_HTML(  function makeEl(tag, cls, text) {
    var el = document.createElement(tag);
    if (cls) el.className = cls;
    if (text !== undefined) el.textContent = String(text);
    return el;
  }
  function updateSparkline(svgEl, hist) {
    if (!svgEl || !hist || !hist.length) return;
    var maxB = 1024;
    for (var i = 0; i < hist.length; i++) {
      if (hist[i].rx > maxB) maxB = hist[i].rx;
      if (hist[i].tx > maxB) maxB = hist[i].tx;
    }
    var n = hist.length;
    var rxPts = [], txPts = [];
    for (var j = 0; j < n; j++) {
      var x = n === 1 ? 220 : (j / (n - 1)) * 220;
      var yRx = 40 - (hist[j].rx / maxB) * 36;
      var yTx = 40 - (hist[j].tx / maxB) * 36;
      rxPts.push(x.toFixed(1) + "," + yRx.toFixed(1));
      txPts.push(x.toFixed(1) + "," + yTx.toFixed(1));
    }
    var lines = svgEl.querySelectorAll("polyline");
    if (lines[0]) lines[0].setAttribute("points", rxPts.join(" "));
    if (lines[1]) lines[1].setAttribute("points", txPts.join(" "));
  }
  function createIfaceCard(iface) {
    var name = iface.ifname || iface.name || "unknown";
    var card = makeEl("article", "card iface-card");
    card.setAttribute("data-iface", name);

    var head = makeEl("div", "iface-head");
    var titleWrap = makeEl("div", "iface-title");
    var nameEl = makeEl("span", "iface-name", name);
    var typeBadge = makeEl("span", "pill", iface.type || "Unknown");
    var stateBadge = makeEl("span", statePillClass(iface.state), iface.state || "DOWN");
    titleWrap.appendChild(nameEl);
    titleWrap.appendChild(typeBadge);
    titleWrap.appendChild(stateBadge);

    var btnToggle = makeEl("button", "btn btn-sm", "Disable");
    btnToggle.type = "button";
    btnToggle.setAttribute("data-iface", name);
    btnToggle.setAttribute("data-action", "disable");
    btnToggle.addEventListener("click", function() { handleToggleIface(name, btnToggle); });
    head.appendChild(titleWrap);
    head.appendChild(btnToggle);
    card.appendChild(head);

    var metaEl = makeEl("div", "iface-meta");
    card.appendChild(metaEl);

    var bwHeader = makeEl("div", "bar-label");
    var rxText = makeEl("strong", "mono", "Rx: 0 B/s");
    var txText = makeEl("strong", "mono", "Tx: 0 B/s");
    bwHeader.appendChild(rxText);
    bwHeader.appendChild(txText);
    card.appendChild(bwHeader);

    var breakdownEl = makeEl("div", "brand-sub");
    card.appendChild(breakdownEl);

    var svgNs = "http:" + "//www.w3.org/2000/svg";
    var spark = document.createElementNS(svgNs, "svg");
    spark.setAttribute("class", "spark-svg");
    spark.setAttribute("viewBox", "0 0 220 42");
    spark.setAttribute("preserveAspectRatio", "none");
    var pRx = document.createElementNS(svgNs, "polyline");
    pRx.setAttribute("fill", "none");
    pRx.setAttribute("stroke", "var(--accent)");
    pRx.setAttribute("stroke-width", "1.8");
    var pTx = document.createElementNS(svgNs, "polyline");
    pTx.setAttribute("fill", "none");
    pTx.setAttribute("stroke", "var(--green)");
    pTx.setAttribute("stroke-width", "1.4");
    spark.appendChild(pRx);
    spark.appendChild(pTx);
    card.appendChild(spark);

    var metrics = makeEl("div", "metrics-row");
    var mkMetric = function(lbl) {
      var b = makeEl("div", "metric-box");
      b.appendChild(makeEl("span", "", lbl));
      var v = makeEl("strong", "", "--");
      b.appendChild(v);
      metrics.appendChild(b);
      return v;
    };
    var rttEl = mkMetric("RTT / Jitter");
    var lossEl = mkMetric("Loss");
    var scoreEl = mkMetric("Score");
    var peersEl = mkMetric("Peers");
    card.appendChild(metrics);

    var dlWrap = makeEl("div", "bar-wrap");
    var dlLbl = makeEl("div", "bar-label");
    dlLbl.appendChild(makeEl("span", "", "DL Utilization"));
    var dlPct = makeEl("span", "mono", "0%");
    dlLbl.appendChild(dlPct);
    var dlTrack = makeEl("div", "bar-track");
    var dlFill = makeEl("div", "bar-fill");
    dlTrack.appendChild(dlFill);
    dlWrap.appendChild(dlLbl);
    dlWrap.appendChild(dlTrack);
    card.appendChild(dlWrap);

    var meteredWrap = makeEl("div", "bar-wrap");
    var mLbl = makeEl("div", "bar-label");
    var mTitle = makeEl("span", "", "Metered Quota");
    var mText = makeEl("span", "mono", "Unlimited");
    mLbl.appendChild(mTitle);
    mLbl.appendChild(mText);
    var mTrack = makeEl("div", "bar-track");
    var mFill = makeEl("div", "bar-fill bar-fill-warn");
    mTrack.appendChild(mFill);
    meteredWrap.appendChild(mLbl);
    meteredWrap.appendChild(mTrack);
    card.appendChild(meteredWrap);

    var details = makeEl("details", "policy-box");
    var summary = makeEl("summary", "", "Policy Settings");
    details.appendChild(summary);
    var pForm = makeEl("form", "form-grid");
    var mkInput = function(lbl, type, val, step) {
      var wrap = makeEl("div", "field");
      wrap.appendChild(makeEl("span", "", lbl));
      var inp = document.createElement("input");
      inp.type = type;
      if (type === "checkbox") inp.checked = Boolean(val);
      else inp.value = String(val);
      if (step) inp.setAttribute("step", step);
      wrap.appendChild(inp);
      pForm.appendChild(wrap);
      return inp;
    };
    var inpMetered = mkInput("Metered", "checkbox", iface.metered);
    var inpCap = mkInput("Cap (MB, 0=none)", "number", iface.metered_cap_mb || 0);
    var inpCost = mkInput("Cost Weight (>=1)", "number", iface.cost_weight || 1.0, "0.1");
    var inpMaxP = mkInput("Max Peers", "number", iface.max_peers != null ? iface.max_peers : 64);
    var inpTgtP = mkInput("Target Peers", "number", iface.target_peers != null ? iface.target_peers : 16);
    var inpOut = mkInput("Outbound Only", "checkbox", iface.outbound_only);
    var btnSave = makeEl("button", "btn btn-primary btn-sm", "Save Policy");
    btnSave.type = "button";
    btnSave.addEventListener("click", function() { handleSavePolicy(name, ref); });
    pForm.appendChild(btnSave);
    details.appendChild(pForm);
    card.appendChild(details);

    var ref = {
      root: card, name: name, typeBadge: typeBadge, stateBadge: stateBadge, btnToggle: btnToggle,
      metaEl: metaEl, rxText: rxText, txText: txText, breakdownEl: breakdownEl, spark: spark,
      rttEl: rttEl, lossEl: lossEl, scoreEl: scoreEl, peersEl: peersEl,
      dlPct: dlPct, dlFill: dlFill, meteredWrap: meteredWrap, mText: mText, mFill: mFill,
      details: details, inpMetered: inpMetered, inpCap: inpCap, inpCost: inpCost,
      inpMaxP: inpMaxP, inpTgtP: inpTgtP, inpOut: inpOut, btnSave: btnSave, policySeeded: true
    };
    return ref;
  }
)JUMPUP_HTML",

    // Chunk 6: Interface Card Update, Toggle & Policy Handlers, Torrent Renderer
    R"JUMPUP_HTML(  function updateIfaceCard(ref, iface) {
    var name = iface.ifname || iface.name || ref.name;
    var st = String(iface.state || "DOWN").toUpperCase();
    var isDisabled = (iface.enabled === false) || st === "DISABLED_BY_USER";
    ref.typeBadge.textContent = iface.type || "Unknown";
    ref.stateBadge.className = statePillClass(st);
    ref.stateBadge.textContent = st;

    var nextAction = isDisabled ? "enable" : "disable";
    ref.btnToggle.setAttribute("data-action", nextAction);
    ref.btnToggle.setAttribute("aria-label", (isDisabled ? "Enable " : "Disable ") + name);
    ref.btnToggle.textContent = isDisabled ? "Enable" : "Disable";
    ref.btnToggle.className = isDisabled ? "btn btn-sm btn-success" : "btn btn-sm btn-danger";

    var ips = [];
    if (Array.isArray(iface.ipv4_addrs)) ips = ips.concat(iface.ipv4_addrs);
    if (Array.isArray(iface.ipv6_addrs) && iface.ipv6_addrs.length) ips.push(iface.ipv6_addrs[0]);
    var metaParts = [
      "IP: " + (ips.length ? ips.join(", ") : "none"),
      "GW: " + (iface.gateway_v4 || iface.gateway_v6 || "--"),
      "mark: " + fmtHexMark(iface.fwmark),
      "table: " + (iface.table_id || 0)
    ];
    if (iface.outbound_only) metaParts.push("outbound-only");
    ref.metaEl.textContent = metaParts.join(" | ");

    var rx = Number(iface.rx_bps) || 0;
    var tx = Number(iface.tx_bps) || 0;
    ref.rxText.textContent = "Rx: " + fmtRate(rx);
    ref.txText.textContent = "Tx: " + fmtRate(tx);
    ref.breakdownEl.textContent =
      "Torrent: " + fmtRate(iface.torrent_rx_bps || 0) + " down / " + fmtRate(iface.torrent_tx_bps || 0) +
      " up | OS bg: " + fmtRate(iface.background_rx_bps || 0);

    if (!state.ifaceHistory[name]) state.ifaceHistory[name] = [];
    state.ifaceHistory[name].push({ rx: rx, tx: tx });
    if (state.ifaceHistory[name].length > 40) state.ifaceHistory[name].shift();
    updateSparkline(ref.spark, state.ifaceHistory[name]);

    ref.rttEl.textContent = (Number(iface.ewma_rtt_ms) || 0).toFixed(1) + " / " + (Number(iface.ewma_jitter_ms) || 0).toFixed(1) + " ms";
    ref.lossEl.textContent = ((Number(iface.ewma_loss) || 0) * 100).toFixed(2) + "%";
    ref.scoreEl.textContent = (Number(iface.score) || 0).toFixed(1);
    ref.peersEl.textContent = (iface.active_peers || 0) + " / " + (iface.max_peers || 0);

    var utilPct = Math.min(100, Math.max(0, (Number(iface.dl_utilization) || 0) * 100));
    ref.dlPct.textContent = utilPct.toFixed(0) + "%";
    ref.dlFill.style.width = utilPct.toFixed(1) + "%";

    var isMetered = Boolean(iface.metered || iface.is_metered);
    var limitBytes = Number(iface.metered_limit_bytes) || ((Number(iface.metered_cap_mb) || 0) * 1048576);
    var usedBytes = Number(iface.metered_bytes_used) || 0;
    if (!isMetered && limitBytes <= 0) {
      ref.mText.textContent = "Unmetered";
      ref.mFill.style.width = "0%";
      ref.mFill.className = "bar-fill";
    } else if (limitBytes > 0) {
      var mPct = Math.min(100, (usedBytes / limitBytes) * 100);
      ref.mText.textContent = fmtBytes(usedBytes) + " / " + fmtBytes(limitBytes) + (iface.metered_cap_reached ? " (CAP)" : "");
      ref.mFill.style.width = mPct.toFixed(1) + "%";
      ref.mFill.className = "bar-fill " + (iface.metered_cap_reached ? "bar-fill-err" : "bar-fill-warn");
    } else {
      ref.mText.textContent = "Metered: " + fmtBytes(usedBytes);
      ref.mFill.style.width = "100%";
      ref.mFill.className = "bar-fill bar-fill-warn";
    }

    if (!ref.details.hasAttribute("open")) {
      ref.inpMetered.checked = isMetered;
      ref.inpCap.value = String(iface.metered_cap_mb || 0);
      ref.inpCost.value = String(iface.cost_weight || 1.0);
      ref.inpMaxP.value = String(iface.max_peers != null ? iface.max_peers : 64);
      ref.inpTgtP.value = String(iface.target_peers != null ? iface.target_peers : 16);
      ref.inpOut.checked = Boolean(iface.outbound_only);
    }
  }
  function renderInterfaces(list) {
    state.interfaces = Array.isArray(list) ? list : [];
    var grid = $("interfaces-grid");
    if (!grid) return;
    var summary = $("iface-summary");
    var healthyCount = 0;
    var seen = Object.create(null);
    if (state.interfaces.length === 0) {
      grid.innerHTML = "";
      grid.appendChild(makeEl("div", "card", "No eligible WAN interfaces discovered."));
      state.ifaceRefs = Object.create(null);
      if (summary) summary.textContent = "0 interfaces discovered";
      return;
    }
    if (!Object.keys(state.ifaceRefs).length) grid.innerHTML = "";
    for (var i = 0; i < state.interfaces.length; i++) {
      var iface = state.interfaces[i];
      var name = iface.ifname || iface.name || ("iface" + i);
      seen[name] = true;
      if (String(iface.state || "").toUpperCase() === "UP_HEALTHY") healthyCount++;
      var ref = state.ifaceRefs[name];
      if (!ref) {
        ref = createIfaceCard(iface);
        state.ifaceRefs[name] = ref;
        grid.appendChild(ref.root);
      }
      updateIfaceCard(ref, iface);
    }
    var existing = Object.keys(state.ifaceRefs);
    for (var k = 0; k < existing.length; k++) {
      if (!seen[existing[k]]) {
        state.ifaceRefs[existing[k]].root.remove();
        delete state.ifaceRefs[existing[k]];
      }
    }
    if (summary) summary.textContent = healthyCount + " healthy / " + state.interfaces.length + " interfaces";
    updateAlertIfaceOptions();
  }
  async function handleToggleIface(name, btn) {
    var action = btn.getAttribute("data-action") === "enable" ? "enable" : "disable";
    btn.disabled = true;
    try {
      var updated = await apiJson("/api/v1/interfaces/" + encodeURIComponent(name) + "/" + action, "POST", {});
      if (updated && state.ifaceRefs[name]) updateIfaceCard(state.ifaceRefs[name], updated);
      toast("Interface " + name + " " + action + "d", "success");
    } catch (err) {
      toast("Failed to " + action + " " + name + ": " + err.message, "error");
    } finally {
      btn.disabled = false;
    }
  }
  async function handleSavePolicy(name, ref) {
    var cost = Number(ref.inpCost.value);
    var cap = Number(ref.inpCap.value);
    var maxP = Number(ref.inpMaxP.value);
    var tgtP = Number(ref.inpTgtP.value);
    if (!isFinite(cost) || cost < 1.0) { toast("cost_weight must be >= 1.0", "error"); return; }
    if (!isFinite(cap) || cap < 0) { toast("metered_cap_mb must be >= 0", "error"); return; }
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
      var updated = await apiJson("/api/v1/interfaces/" + encodeURIComponent(name) + "/config", "POST", payload);
      ref.details.removeAttribute("open");
      if (updated) updateIfaceCard(ref, updated);
      toast("Saved policy for " + name, "success");
    } catch (err) {
      toast("Policy error on " + name + ": " + err.message, "error");
    } finally {
      ref.btnSave.disabled = false;
    }
  }
)JUMPUP_HTML",

    // Chunk 7: Torrents, MPTCP, Alerts, Diagnostics renderers & handlers
    R"JUMPUP_HTML(  function renderTorrents(list) {
    state.torrents = Array.isArray(list) ? list : [];
    var tbody = $("torrents-tbody");
    if (!tbody) return;
    tbody.innerHTML = "";
    if (state.torrents.length === 0) {
      var emptyRow = document.createElement("tr");
      var emptyTd = makeEl("td", "", "No active torrents. Add a magnet URI or .torrent file above.");
      emptyTd.setAttribute("colspan", "7");
      emptyTd.style.color = "var(--text-muted)";
      emptyRow.appendChild(emptyTd);
      tbody.appendChild(emptyRow);
      return;
    }
    for (var i = 0; i < state.torrents.length; i++) {
      (function(t) {
        var tr = document.createElement("tr");
        var tid = t.id || t.infohash || "";
        var tdName = document.createElement("td");
        tdName.appendChild(makeEl("div", "", t.name || tid));
        var hashLine = makeEl("div", "brand-sub mono", (t.infohash || "").slice(0, 16) + (t.hash_fail_count ? (" | hash fails: " + t.hash_fail_count) : ""));
        tdName.appendChild(hashLine);
        tr.appendChild(tdName);

        var tdState = document.createElement("td");
        var stPill = makeEl("span", t.paused ? "pill pill-warn" : "pill pill-live", t.state || (t.paused ? "paused" : "active"));
        tdState.appendChild(stPill);
        tr.appendChild(tdState);

        var tdProg = document.createElement("td");
        var pct = Math.min(100, Math.max(0, (Number(t.progress) || 0) * 100));
        tdProg.appendChild(makeEl("div", "mono", pct.toFixed(1) + "% (" + fmtBytes(t.verified_bytes || 0) + " / " + fmtBytes(t.total_bytes || 0) + ")"));
        var pTrack = makeEl("div", "bar-track");
        pTrack.style.marginTop = "4px";
        var pFill = makeEl("div", "bar-fill");
        pFill.style.width = pct.toFixed(1) + "%";
        pTrack.appendChild(pFill);
        tdProg.appendChild(pTrack);
        tr.appendChild(tdProg);

        var tdRates = document.createElement("td");
        tdRates.className = "mono";
        tdRates.textContent = fmtRate(t.dl_rate || 0) + " / " + fmtRate(t.ul_rate || 0);
        tr.appendChild(tdRates);

        var tdEta = makeEl("td", "mono", fmtEta(t.eta_sec));
        tr.appendChild(tdEta);

        var tdWan = document.createElement("td");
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
            var chip = makeEl("span", "wan-chip", wk + ": " + cnt);
            chip.style.borderColor = col;
            badges.appendChild(chip);
          }
          tdWan.appendChild(stack);
          tdWan.appendChild(badges);
        } else {
          tdWan.textContent = String(t.active_peers || 0) + " peers";
        }
        tr.appendChild(tdWan);

        var tdAct = document.createElement("td");
        tdAct.style.whiteSpace = "nowrap";
        var btnPR = makeEl("button", "btn btn-sm", t.paused ? "Resume" : "Pause");
        btnPR.type = "button";
        btnPR.style.marginRight = "6px";
        btnPR.addEventListener("click", function() { torrentAction(tid, t.paused ? "resume" : "pause"); });
        var btnRm = makeEl("button", "btn btn-sm btn-danger", "Remove");
        btnRm.type = "button";
        btnRm.addEventListener("click", function() { torrentRemove(tid); });
        tdAct.appendChild(btnPR);
        tdAct.appendChild(btnRm);
        tr.appendChild(tdAct);
        tbody.appendChild(tr);
      })(state.torrents[i]);
    }
  }
  async function torrentAction(id, action) {
    try {
      await apiJson("/api/v1/torrents/" + encodeURIComponent(id) + "/" + action, "POST", {});
      toast("Torrent " + action + "d", "success");
      refreshTorrents();
    } catch (err) {
      toast("Torrent " + action + " failed: " + err.message, "error");
    }
  }
  async function torrentRemove(id) {
    var delChk = $("chk-delete-files");
    var delFiles = Boolean(delChk && delChk.checked);
    try {
      await apiJson("/api/v1/torrents/" + encodeURIComponent(id) + "/remove", "POST", { delete_files: delFiles });
      toast("Torrent removed" + (delFiles ? " (files deleted)" : ""), "success");
      refreshTorrents();
    } catch (err) {
      toast("Remove failed: " + err.message, "error");
    }
  }
  async function submitAddTorrent() {
    if (state.addingTorrent) return;
    var magEl = $("magnet-input");
    var dirEl = $("save-dir-input");
    var magnet = magEl ? magEl.value.trim() : "";
    var saveDir = dirEl ? dirEl.value.trim() : "";
    if (!magnet && !state.selectedBase64) {
      toast("Enter a magnet URI or choose a .torrent file", "warn");
      return;
    }
    if (magnet && state.selectedBase64) {
      toast("Provide either a Magnet URI or a .torrent file, not both", "warn");
      return;
    }
    var payload = magnet ? { magnet: magnet } : { torrent_base64: state.selectedBase64 };
    if (saveDir) payload.save_dir = saveDir;
    state.addingTorrent = true;
    var btn = $("btn-add-torrent");
    if (btn) btn.disabled = true;
    try {
      var res = await apiJson("/api/v1/torrents", "POST", payload);
      if (magEl) magEl.value = "";
      clearSelectedFile();
      toast("Added torrent: " + ((res && (res.name || res.infohash)) || "OK"), "success");
      refreshTorrents();
    } catch (err) {
      toast("Add torrent failed: " + err.message, "error");
    } finally {
      state.addingTorrent = false;
      if (btn) btn.disabled = false;
    }
  }
  function clearSelectedFile() {
    state.selectedBase64 = "";
    state.selectedFileName = "";
    var fp = $("file-picker");
    if (fp) fp.value = "";
    var lbl = $("file-chosen-name");
    if (lbl) lbl.textContent = "";
    var clr = $("btn-clear-file");
    if (clr) clr.classList.add("hidden");
  }
)JUMPUP_HTML",

    // Chunk 8: MPTCP, Alerts, Diagnostics, WebSocket & Initialization
    R"JUMPUP_HTML(  function renderMptcp(m) {
    if (!m) return;
    state.mptcp = m;
    var pill = $("mptcp-status-pill");
    if (pill) {
      pill.className = m.tunnel_active ? "pill pill-live" : (m.supported ? "pill pill-violet" : "pill");
      pill.textContent = (m.supported ? "Supported" : "Unsupported") + " | " + (m.tunnel_active ? "Tunnel Active" : "Standby") + " | " + fmtHexMark(m.fwmark);
    }
    var activeEl = document.activeElement;
    if (activeEl !== $("mptcp-vps-host") && activeEl !== $("mptcp-vps-port") && activeEl !== $("mptcp-path-mgr")) {
      $("mptcp-enabled").checked = Boolean(m.enabled);
      $("mptcp-vps-host").value = m.vps_host || "";
      $("mptcp-vps-port").value = String(m.vps_port || 0);
      $("mptcp-path-mgr").value = m.path_manager || "kernel";
    }
  }
  function updateAlertIfaceOptions() {
    var sel = $("alert-iface-filter");
    if (!sel) return;
    var prev = sel.value || "ALL";
    var seen = { ALL: true };
    for (var i = 0; i < state.interfaces.length; i++) seen[state.interfaces[i].ifname || state.interfaces[i].name] = true;
    for (var j = 0; j < state.alerts.length; j++) if (state.alerts[j].ifname) seen[state.alerts[j].ifname] = true;
    sel.innerHTML = "";
    var keys = Object.keys(seen);
    for (var k = 0; k < keys.length; k++) {
      var opt = document.createElement("option");
      opt.value = keys[k];
      opt.textContent = keys[k] === "ALL" ? "All Interfaces" : keys[k];
      sel.appendChild(opt);
    }
    sel.value = seen[prev] ? prev : "ALL";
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
      var d = makeEl("td", "", "No alerts match current filter.");
      d.setAttribute("colspan", "6");
      d.style.color = "var(--text-muted)";
      r.appendChild(d);
      tbody.appendChild(r);
      return;
    }
    for (var j = 0; j < filtered.length; j++) {
      var al = filtered[j];
      var tr = document.createElement("tr");
      tr.appendChild(makeEl("td", "mono", al.timestamp || String(al.timestamp_ms || "")));
      var sevTd = document.createElement("td");
      var sUpper = String(al.severity || "INFO").toUpperCase();
      var sCls = (sUpper === "ERROR" || sUpper === "CRITICAL") ? "pill pill-err" : (sUpper === "WARNING" ? "pill pill-warn" : "pill pill-info");
      sevTd.appendChild(makeEl("span", sCls, sUpper));
      tr.appendChild(sevTd);
      tr.appendChild(makeEl("td", "mono", al.component || "--"));
      tr.appendChild(makeEl("td", "mono", al.ifname || "--"));
      tr.appendChild(makeEl("td", "mono", al.code || "--"));
      tr.appendChild(makeEl("td", "", al.message || ""));
      tbody.appendChild(tr);
    }
  }
)JUMPUP_HTML",

    // Chunk 9: Diagnostics renderer & API refreshers
    R"JUMPUP_HTML(  function renderDiagnostics(d) {
    if (!d) return;
    state.diagnostics = d;
    var sum = $("diag-summary-grid");
    if (sum) {
      sum.innerHTML = "";
      var fw = d.firewall || {};
      var addCard = function(lbl, val, sub) {
        var c = makeEl("div", "card kpi-card");
        c.appendChild(makeEl("div", "kpi-label", lbl));
        c.appendChild(makeEl("div", "kpi-val", val));
        c.appendChild(makeEl("div", "kpi-sub", sub));
        sum.appendChild(c);
      };
      addCard("Engine / libtorrent", d.libtorrent_version || "disabled", "Timestamp: " + (d.timestamp || "--"));
      addCard("Anti-Leak Firewall", fw.enforced ? "ENFORCED" : (fw.active ? "ACTIVE" : "INACTIVE"), (fw.backend_name || "none") + (fw.detail ? (" - " + fw.detail) : ""));
      addCard("Active Sockets", String((d.sockets || []).length), "Tracked peer/session sockets");
      addCard("Quarantined IPs", String((d.quarantined_ips || []).length), "Peer strikes: " + String((d.peer_strikes || []).length));
    }
    var sockTb = $("diag-sockets-tbody");
    if (sockTb) {
      sockTb.innerHTML = "";
      var socks = d.sockets || [];
      if (!socks.length) {
        var sr = document.createElement("tr");
        var sd = makeEl("td", "", "No active peer sockets reported.");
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
        var rd = makeEl("td", "", "No PBR route status entries (" + ((d.rules || []).length) + " rules, " + ((d.routes || []).length) + " routes).");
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
      extra.textContent = parts.length ? parts.join(" | ") : "No quarantined IPs or diagnostic warnings.";
    }
  }
  async function refreshTorrents() {
    try {
      var d = await apiJson("/api/v1/torrents", "GET");
      renderTorrents(Array.isArray(d) ? d : (d && d.torrents) || []);
    } catch (_e) {}
  }
  async function refreshAlerts() {
    try {
      var d = await apiJson("/api/v1/alerts?limit=200", "GET");
      renderAlerts((d && d.alerts) || []);
    } catch (_e) {}
  }
  async function refreshDiagnostics() {
    try {
      var d = await apiJson("/api/v1/diagnostics", "GET");
      renderDiagnostics(d);
    } catch (err) {
      toast("Diagnostics fetch failed: " + err.message, "error");
    }
  }
  async function fetchAllCore() {
    var tasks = await Promise.allSettled([
      apiJson("/api/v1/status", "GET"),
      apiJson("/api/v1/interfaces", "GET"),
      apiJson("/api/v1/torrents", "GET"),
      apiJson("/api/v1/alerts?limit=100", "GET"),
      apiJson("/api/v1/mptcp", "GET")
    ]);
    if (tasks[0].status === "fulfilled" && tasks[0].value) renderStatus(tasks[0].value);
    if (tasks[1].status === "fulfilled" && tasks[1].value) renderInterfaces(tasks[1].value.interfaces || tasks[1].value);
    if (tasks[2].status === "fulfilled" && tasks[2].value) renderTorrents(tasks[2].value.torrents || tasks[2].value);
    if (tasks[3].status === "fulfilled" && tasks[3].value) renderAlerts(tasks[3].value.alerts || []);
    if (tasks[4].status === "fulfilled" && tasks[4].value) renderMptcp(tasks[4].value);
  }
)JUMPUP_HTML",

    // Chunk 10: WebSocket, event binding & boot
    R"JUMPUP_HTML(  function applySnapshot(snap) {
    if (!snap || typeof snap !== "object") return;
    if (snap.status) renderStatus(snap.status);
    if (snap.interfaces) renderInterfaces(snap.interfaces);
    if (snap.torrents) renderTorrents(snap.torrents);
    if (snap.alerts) renderAlerts(snap.alerts);
    if (snap.mptcp) renderMptcp(snap.mptcp);
    var txt = $("ws-status-text");
    if (txt && snap.sequence !== undefined) txt.textContent = "LIVE #" + snap.sequence;
  }
  function connectWs() {
    if (state.ws) return;
    var proto = location.protocol === "https:" ? "wss:" : "ws:";
    var wsUrl = proto + "//" + location.host + "/api/v1/ws";
    var badge = $("ws-badge");
    var txt = $("ws-status-text");
    var ws = new WebSocket(wsUrl);
    state.ws = ws;
    ws.onopen = function() {
      state.wsBackoff = 1000;
      if (badge) badge.className = "pill pill-live";
      if (txt) txt.textContent = "LIVE";
      if (state.pollTimer) { clearInterval(state.pollTimer); state.pollTimer = null; }
    };
    ws.onmessage = function(ev) {
      try {
        var snap = JSON.parse(ev.data);
        applySnapshot(snap);
      } catch (_e) {}
    };
    ws.onclose = function() {
      state.ws = null;
      if (badge) badge.className = "pill pill-warn";
      if (txt) txt.textContent = "RECONNECTING";
      if (!state.pollTimer) state.pollTimer = setInterval(fetchAllCore, 2500);
      var delay = state.wsBackoff;
      state.wsBackoff = Math.min(15000, state.wsBackoff * 2);
      if (state.wsTimer) clearTimeout(state.wsTimer);
      state.wsTimer = setTimeout(connectWs, delay);
    };
    ws.onerror = function() {
      try { ws.close(); } catch (_e) {}
    };
  }
  function bindEvents() {
    $("btn-theme-toggle").addEventListener("click", function() {
      var cur = document.documentElement.getAttribute("data-theme") || "dark";
      applyTheme(cur === "dark" ? "light" : "dark");
    });
    $("btn-refresh-now").addEventListener("click", function() { fetchAllCore(); });
    $("tab-btn-overview").addEventListener("click", function() { switchTab("overview"); });
    $("tab-btn-alerts").addEventListener("click", function() { switchTab("alerts"); });
    $("tab-btn-diag").addEventListener("click", function() { switchTab("diagnostics"); });
    $("btn-add-torrent").addEventListener("click", function() { submitAddTorrent(); });
    $("add-torrent-form").addEventListener("submit", function(ev) { ev.preventDefault(); submitAddTorrent(); });
    $("btn-clear-file").addEventListener("click", function() { clearSelectedFile(); });
    $("file-picker").addEventListener("change", function(ev) {
      var files = ev.target && ev.target.files;
      if (!files || !files.length || typeof FileReader === "undefined") { clearSelectedFile(); return; }
      var file = files[0];
      var reader = new FileReader();
      reader.onload = function() {
        var res = String(reader.result || "");
        var comma = res.indexOf(",");
        state.selectedBase64 = comma >= 0 ? res.slice(comma + 1) : res;
        state.selectedFileName = file.name || "selected.torrent";
        $("file-chosen-name").textContent = state.selectedFileName;
        $("btn-clear-file").classList.remove("hidden");
      };
      reader.readAsDataURL(file);
    });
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
        renderMptcp(res);
        toast("MPTCP settings saved", "success");
      } catch (err) {
        toast("MPTCP save failed: " + err.message, "error");
      } finally {
        btn.disabled = false;
      }
    });
    $("alert-sev-filter").addEventListener("change", function() { renderAlerts(state.alerts); });
    $("alert-iface-filter").addEventListener("change", function() { renderAlerts(state.alerts); });
    $("btn-refresh-alerts").addEventListener("click", function() { refreshAlerts(); });
    $("btn-refresh-diag").addEventListener("click", function() { refreshDiagnostics(); });
  }
  function boot() {
    initTheme();
    bindEvents();
    fetchAllCore();
    connectWs();
  }
  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", boot);
  } else {
    boot();
  }
})();
</script>
</body>
</html>
)JUMPUP_HTML"
};

}  // namespace detail

[[nodiscard]] inline std::string_view dashboard_html() {
    static const std::string assembled = [] {
        std::size_t total = 0;
        for (const auto chunk : detail::kDashboardHtmlChunks) {
            total += chunk.size();
        }
        std::string out;
        out.reserve(total);
        for (const auto chunk : detail::kDashboardHtmlChunks) {
            out.append(chunk);
        }
        return out;
    }();
    return assembled;
}

}  // namespace jumpup::ui
