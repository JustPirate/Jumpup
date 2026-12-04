#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace jumpup::ui {

namespace detail {

inline constexpr std::array<std::string_view, 16> kDashboardHtmlChunks = {
    // Chunk 0: Document head & CSS theme variables + core layout
    R"JUMPUP_HTML(<!DOCTYPE html>
<html lang="en" data-theme="dark">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>JumpUp Multi-WAN BitTorrent Control Center</title>
<style>
:root {
  --bg: #0b111e;
  --bg-elev: #121a2b;
  --bg-card: #162033;
  --bg-input: #0e1626;
  --bg-hover: #1c2942;
  --bg-selected: rgba(56, 189, 248, 0.14);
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
  --radius: 10px;
  --font-sans: system-ui, -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Ubuntu, Cantarell, sans-serif;
  --font-mono: ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, "Liberation Mono", monospace;
}
html[data-theme="light"] {
  --bg: #f1f5f9;
  --bg-elev: #ffffff;
  --bg-card: #ffffff;
  --bg-input: #f8fafc;
  --bg-hover: #f1f5f9;
  --bg-selected: rgba(2, 132, 199, 0.10);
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
  line-height: 1.4;
  -webkit-font-smoothing: antialiased;
}
.mono { font-family: var(--font-mono); font-variant-numeric: tabular-nums; }
.hidden { display: none !important; }
.container { max-width: 1520px; margin: 0 auto; padding: 14px 18px 40px; }
.topbar {
  background: var(--bg-elev);
  border-bottom: 1px solid var(--border);
  position: sticky;
  top: 0;
  z-index: 40;
}
.topbar-inner {
  max-width: 1520px;
  margin: 0 auto;
  padding: 10px 18px;
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
}
.brand { display: flex; align-items: center; gap: 10px; }
.brand-logo {
  width: 34px; height: 34px; border-radius: 9px;
  background: linear-gradient(135deg, var(--accent), var(--green));
  display: flex; align-items: center; justify-content: center;
  color: #06121e; font-weight: 800; flex-shrink: 0;
}
.brand h1 { margin: 0; font-size: 1.1rem; font-weight: 700; letter-spacing: -0.01em; }
.brand-sub { font-size: 0.76rem; color: var(--text-muted); }
.topbar-right { display: flex; align-items: center; gap: 7px; flex-wrap: wrap; }
.cap-pills { display: flex; gap: 5px; flex-wrap: wrap; }
.pill {
  display: inline-flex; align-items: center; gap: 5px;
  padding: 3px 9px; border-radius: 999px;
  font-size: 0.72rem; font-weight: 600;
  border: 1px solid var(--border); background: var(--bg-card); color: var(--text-muted);
}
.pill-btn { cursor: pointer; }
.pill-btn:hover { border-color: var(--accent); color: var(--text); }
.pill-live { background: var(--green-soft); color: var(--green); border-color: rgba(52,211,153,0.35); }
.pill-warn { background: var(--amber-soft); color: var(--amber); border-color: rgba(245,158,11,0.35); }
.pill-err { background: var(--red-soft); color: var(--red); border-color: rgba(244,63,94,0.35); }
.pill-info { background: var(--accent-soft); color: var(--accent); border-color: rgba(56,189,248,0.35); }
.pill-violet { background: var(--violet-soft); color: var(--violet); border-color: rgba(167,139,250,0.35); }
.dot { width: 7px; height: 7px; border-radius: 50%; background: currentColor; display: inline-block; }
.banner {
  margin-top: 12px; padding: 10px 14px; border-radius: var(--radius);
  border: 1px solid; display: flex; align-items: center; justify-content: space-between;
  gap: 12px; font-size: 0.88rem; font-weight: 500;
}
.banner-danger { background: var(--red-soft); border-color: var(--red); color: var(--red); }
)JUMPUP_HTML",

    // Chunk 1: Remaining CSS styles (tabs, qBittorrent split workspace, inspector, modals, charts, toasts)
    R"JUMPUP_HTML(.tabs {
  display: flex; gap: 6px; margin: 12px 0; border-bottom: 1px solid var(--border); padding-bottom: 8px; flex-wrap: wrap;
}
.tab-btn {
  background: transparent; color: var(--text-muted); border: 1px solid transparent;
  padding: 6px 13px; border-radius: 8px; font-size: 0.86rem; font-weight: 600; cursor: pointer;
}
.tab-btn:hover { background: var(--bg-card); color: var(--text); }
.tab-btn.active { background: var(--accent-soft); color: var(--accent); border-color: rgba(56,189,248,0.35); }
.btn {
  display: inline-flex; align-items: center; justify-content: center; gap: 5px;
  padding: 6px 12px; border-radius: 8px; font-size: 0.82rem; font-weight: 600;
  border: 1px solid var(--border); background: var(--bg-card); color: var(--text);
  cursor: pointer; transition: opacity 0.15s, border-color 0.15s, background 0.15s;
}
.btn:hover:not(:disabled) { border-color: var(--accent); }
.btn:disabled { opacity: 0.5; cursor: not-allowed; }
.btn-primary { background: var(--accent); color: #06121e; border-color: var(--accent); }
.btn-danger { background: var(--red-soft); color: var(--red); border-color: rgba(244,63,94,0.4); }
.btn-success { background: var(--green-soft); color: var(--green); border-color: rgba(52,211,153,0.4); }
.btn-sm { padding: 4px 9px; font-size: 0.76rem; }
.kpi-bar {
  display: grid; grid-template-columns: repeat(auto-fit, minmax(165px, 1fr));
  gap: 10px; margin-bottom: 12px;
}
.card {
  background: var(--bg-card); border: 1px solid var(--border);
  border-radius: var(--radius); padding: 14px; box-shadow: var(--shadow);
}
.kpi-card { padding: 10px 13px; }
.kpi-label { font-size: 0.72rem; text-transform: uppercase; letter-spacing: 0.05em; color: var(--text-muted); margin-bottom: 2px; }
.kpi-val { font-size: 1.2rem; font-weight: 700; font-family: var(--font-mono); font-variant-numeric: tabular-nums; }
.kpi-sub { font-size: 0.73rem; color: var(--text-muted); margin-top: 2px; display: flex; align-items: center; justify-content: space-between; gap: 6px; }
.toolbar {
  display: flex; align-items: center; justify-content: space-between; flex-wrap: wrap;
  gap: 8px; padding: 10px 12px; margin-bottom: 12px;
}
.toolbar-group { display: flex; align-items: center; gap: 6px; flex-wrap: wrap; }
.search-input { min-width: 220px; max-width: 300px; }
.qb-shell {
  display: grid; grid-template-columns: 205px minmax(0, 1fr); gap: 12px; align-items: start;
}
.sidebar { padding: 10px; }
.sidebar-title { font-size: 0.72rem; text-transform: uppercase; letter-spacing: 0.06em; color: var(--text-muted); margin: 4px 8px 8px; font-weight: 700; }
.filter-btn {
  width: 100%; display: flex; align-items: center; justify-content: space-between;
  padding: 7px 10px; border-radius: 8px; border: 1px solid transparent;
  background: transparent; color: var(--text-muted); font-size: 0.83rem; font-weight: 600; cursor: pointer;
  margin-bottom: 3px;
}
.filter-btn:hover { background: var(--bg-hover); color: var(--text); }
.filter-btn.active { background: var(--accent-soft); color: var(--accent); border-color: rgba(56,189,248,0.35); }
.filter-count { font-family: var(--font-mono); font-size: 0.75rem; padding: 1px 7px; border-radius: 999px; background: var(--bg-input); border: 1px solid var(--border); }
.main-col { display: flex; flex-direction: column; gap: 12px; min-width: 0; }
.section-hdr { display: flex; align-items: center; justify-content: space-between; gap: 12px; margin: 16px 0 10px; flex-wrap: wrap; }
.section-hdr h2 { margin: 0; font-size: 1.04rem; font-weight: 700; }
.chart-wrap { width: 100%; overflow: hidden; }
.chart-svg { width: 100%; height: 180px; display: block; }
.spark-svg { width: 100%; height: 40px; display: block; margin: 6px 0; }
.ifaces-grid {
  display: grid; grid-template-columns: repeat(auto-fit, minmax(350px, 1fr)); gap: 12px;
}
.iface-head { display: flex; align-items: flex-start; justify-content: space-between; gap: 10px; margin-bottom: 8px; }
.iface-title { display: flex; align-items: center; gap: 7px; flex-wrap: wrap; }
.iface-name { font-size: 1.02rem; font-weight: 700; font-family: var(--font-mono); }
.iface-meta { font-size: 0.76rem; color: var(--text-muted); display: flex; flex-wrap: wrap; gap: 6px 12px; margin-bottom: 8px; }
.metrics-row {
  display: grid; grid-template-columns: repeat(4, 1fr); gap: 8px;
  padding: 7px 0; border-top: 1px solid var(--border); border-bottom: 1px solid var(--border);
  margin: 7px 0; font-size: 0.76rem;
}
.metric-box span { display: block; color: var(--text-muted); font-size: 0.7rem; }
.metric-box strong { font-family: var(--font-mono); font-size: 0.83rem; }
.bar-wrap { margin: 7px 0; }
.bar-label { display: flex; justify-content: space-between; font-size: 0.74rem; color: var(--text-muted); margin-bottom: 3px; }
.bar-track { height: 7px; border-radius: 999px; background: var(--bg-input); overflow: hidden; border: 1px solid var(--border); }
.bar-fill { height: 100%; border-radius: 999px; background: var(--accent); transition: width 0.25s; }
.bar-fill-ul { background: var(--green); }
.bar-fill-warn { background: var(--amber); }
.bar-fill-err { background: var(--red); }
)JUMPUP_HTML",

    // Chunk 2: Additional CSS (forms, tables, inspector, modals, responsive)
    R"JUMPUP_HTML(details.policy-box { margin-top: 8px; border-top: 1px solid var(--border); padding-top: 8px; }
details.policy-box summary { cursor: pointer; font-size: 0.8rem; font-weight: 600; color: var(--accent); user-select: none; }
.form-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(150px, 1fr)); gap: 10px; margin-top: 10px; }
.field { display: flex; flex-direction: column; gap: 4px; font-size: 0.76rem; color: var(--text-muted); }
.field-row { display: flex; align-items: center; gap: 7px; font-size: 0.82rem; color: var(--text); cursor: pointer; }
input[type="text"], input[type="number"], select {
  background: var(--bg-input); color: var(--text); border: 1px solid var(--border);
  border-radius: 7px; padding: 6px 9px; font-size: 0.83rem; width: 100%;
}
input[type="text"]:focus, input[type="number"]:focus, select:focus { outline: 2px solid var(--accent); border-color: var(--accent); }
.table-wrap { overflow-x: auto; }
table { width: 100%; border-collapse: collapse; font-size: 0.82rem; }
th, td { text-align: left; padding: 8px 7px; border-bottom: 1px solid var(--border); vertical-align: middle; }
th { color: var(--text-muted); font-size: 0.72rem; text-transform: uppercase; letter-spacing: 0.04em; white-space: nowrap; }
th.sortable { cursor: pointer; user-select: none; }
th.sortable:hover { color: var(--accent); }
tbody tr.torrent-row { cursor: pointer; }
tbody tr.torrent-row:hover { background: var(--bg-hover); }
tbody tr.torrent-row.selected-row { background: var(--bg-selected); }
.wan-stack { display: flex; height: 7px; border-radius: 999px; overflow: hidden; background: var(--bg-input); min-width: 90px; margin-bottom: 3px; }
.wan-badges { display: flex; flex-wrap: wrap; gap: 3px; }
.wan-chip { font-size: 0.68rem; padding: 1px 6px; border-radius: 5px; font-family: var(--font-mono); border: 1px solid var(--border); }
.inspector { padding: 12px 14px; }
.inspector-hdr { display: flex; align-items: center; justify-content: space-between; gap: 10px; border-bottom: 1px solid var(--border); padding-bottom: 8px; margin-bottom: 10px; flex-wrap: wrap; }
.inspector-tabs { display: flex; gap: 6px; flex-wrap: wrap; }
.insp-tab-btn { background: transparent; color: var(--text-muted); border: 1px solid var(--border); padding: 4px 10px; border-radius: 7px; font-size: 0.78rem; font-weight: 600; cursor: pointer; }
.insp-tab-btn.active { background: var(--accent-soft); color: var(--accent); border-color: rgba(56,189,248,0.4); }
.insp-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(210px, 1fr)); gap: 10px; font-size: 0.81rem; }
.insp-kv { background: var(--bg-input); border: 1px solid var(--border); border-radius: 8px; padding: 8px 10px; }
.insp-kv span { display: block; font-size: 0.71rem; color: var(--text-muted); }
.insp-kv strong { font-family: var(--font-mono); word-break: break-all; }
.mptcp-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(170px, 1fr)); gap: 10px; align-items: end; }
.modal-backdrop {
  position: fixed; inset: 0; z-index: 80; background: rgba(4, 8, 16, 0.72);
  display: flex; align-items: center; justify-content: center; padding: 16px;
}
.modal-card {
  width: 100%; max-width: 560px; background: var(--bg-elev); border: 1px solid var(--border);
  border-radius: 12px; padding: 18px; box-shadow: var(--shadow); max-height: 90vh; overflow-y: auto;
}
.modal-hdr { display: flex; align-items: center; justify-content: space-between; margin-bottom: 12px; }
.modal-hdr h3 { margin: 0; font-size: 1.02rem; }
.modal-actions { display: flex; justify-content: flex-end; gap: 8px; margin-top: 14px; flex-wrap: wrap; }
.drop-zone {
  margin-top: 10px; padding: 14px; border: 2px dashed var(--border); border-radius: 10px;
  text-align: center; background: var(--bg-input); color: var(--text-muted); font-size: 0.82rem;
}
.drop-zone.drag-over { border-color: var(--accent); background: var(--accent-soft); color: var(--text); }
.toast-box { position: fixed; right: 16px; bottom: 16px; z-index: 95; display: flex; flex-direction: column; gap: 8px; max-width: 380px; }
.toast {
  padding: 10px 14px; border-radius: 10px; border: 1px solid var(--border);
  background: var(--bg-elev); color: var(--text); box-shadow: var(--shadow); font-size: 0.83rem;
}
.toast-success { border-color: var(--green); }
.toast-error { border-color: var(--red); }
.toast-warn { border-color: var(--amber); }
@media (max-width: 920px) {
  .qb-shell { grid-template-columns: 1fr; }
  .ifaces-grid { grid-template-columns: 1fr; }
  .metrics-row { grid-template-columns: repeat(2, 1fr); }
}
</style>
</head>
)JUMPUP_HTML",

    // Chunk 3: Topbar, Banner, Navigation Tabs, and Torrents Tab (KPI bar, Toolbar, Sidebar, Table)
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
      <button id="btn-open-settings-modal" type="button" class="btn btn-sm">BT Settings</button>
      <button id="btn-refresh-now" type="button" class="btn btn-sm">Refresh</button>
      <button id="btn-theme-toggle" type="button" class="btn btn-sm">Light Theme</button>
    </div>
  </div>
</header>

<main class="container">
  <div id="all-down-banner" class="banner banner-danger hidden">
    <span><strong>ANTI-LEAK PAUSE ACTIVE</strong> — All WAN interfaces are unavailable or disabled; traffic is paused to prevent default-route leaks.</span>
    <span class="pill pill-err">PAUSED</span>
  </div>

  <nav class="tabs" aria-label="Dashboard sections">
    <button id="tab-btn-torrents" type="button" class="tab-btn active" data-tab="torrents">Torrents</button>
    <button id="tab-btn-wans" type="button" class="tab-btn" data-tab="wans">WAN Interfaces</button>
    <button id="tab-btn-settings" type="button" class="tab-btn" data-tab="settings">MPTCP &amp; Settings</button>
    <button id="tab-btn-alerts" type="button" class="tab-btn" data-tab="alerts">Alerts (<span id="alerts-count">0</span>)</button>
    <button id="tab-btn-diag" type="button" class="tab-btn" data-tab="diagnostics">Diagnostics</button>
  </nav>

  <section id="panel-torrents">
    <div class="kpi-bar">
      <div class="card kpi-card">
        <div class="kpi-label">Download Rate</div>
        <div id="kpi-dl-rate" class="kpi-val">0 B/s</div>
        <div class="kpi-sub">
          <span id="kpi-rx-total">Rx: 0 B</span>
          <button id="btn-dl-cap-pill" type="button" class="pill pill-btn">DL Cap: Unlimited</button>
        </div>
      </div>
      <div class="card kpi-card">
        <div class="kpi-label">Upload Rate</div>
        <div id="kpi-ul-rate" class="kpi-val">0 B/s</div>
        <div class="kpi-sub">
          <span id="kpi-tx-total">Tx: 0 B</span>
          <button id="btn-ul-cap-pill" type="button" class="pill pill-btn">UL Cap: Unlimited</button>
        </div>
      </div>
      <div class="card kpi-card">
        <div class="kpi-label">Active Items</div>
        <div id="kpi-torrents" class="kpi-val">0 / 0</div>
        <div class="kpi-sub">Running / Total</div>
      </div>
      <div class="card kpi-card">
        <div class="kpi-label">Active Peers</div>
        <div id="kpi-peers" class="kpi-val">0</div>
        <div id="kpi-wans-summary" class="kpi-sub">Across healthy WANs</div>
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

    <div class="card toolbar">
      <div class="toolbar-group">
        <button id="btn-open-new-modal" type="button" class="btn btn-primary btn-sm">+ New Torrent</button>
        <button id="btn-bulk-resume" type="button" class="btn btn-sm">Resume Selected</button>
        <button id="btn-bulk-pause" type="button" class="btn btn-sm">Pause Selected</button>
        <button id="btn-bulk-remove" type="button" class="btn btn-sm btn-danger">Remove Selected</button>
        <button id="btn-resume-all" type="button" class="btn btn-sm btn-success">Resume All</button>
        <button id="btn-pause-all" type="button" class="btn btn-sm">Pause All</button>
      </div>
      <div class="toolbar-group">
        <input id="filter-query" name="filter_query" class="search-input" type="text" placeholder="Search by name or hash..." aria-label="Filter items" autocomplete="off">
      </div>
    </div>

    <div class="qb-shell">
      <aside class="card sidebar" aria-label="Status filters">
        <div class="sidebar-title">Status</div>
        <button id="flt-all" type="button" class="filter-btn active" data-filter="all"><span>All</span><span id="cnt-all" class="filter-count">0</span></button>
        <button id="flt-downloading" type="button" class="filter-btn" data-filter="downloading"><span>Downloading</span><span id="cnt-downloading" class="filter-count">0</span></button>
        <button id="flt-seeding" type="button" class="filter-btn" data-filter="seeding"><span>Seeding</span><span id="cnt-seeding" class="filter-count">0</span></button>
        <button id="flt-paused" type="button" class="filter-btn" data-filter="paused"><span>Paused</span><span id="cnt-paused" class="filter-count">0</span></button>
        <button id="flt-completed" type="button" class="filter-btn" data-filter="completed"><span>Completed</span><span id="cnt-completed" class="filter-count">0</span></button>
        <button id="flt-errored" type="button" class="filter-btn" data-filter="errored"><span>Errored</span><span id="cnt-errored" class="filter-count">0</span></button>
      </aside>
)JUMPUP_HTML",

    // Chunk 4: Torrent Table, Detail Inspector, WAN Interfaces Tab, MPTCP & Settings Tab
    R"JUMPUP_HTML(      <div class="main-col">
        <div class="card table-wrap" style="padding:10px;">
          <table>
            <thead>
              <tr>
                <th style="width:28px;"><input id="chk-select-all" type="checkbox" aria-label="Select all rows"></th>
                <th class="sortable" data-sort="name">Name <span id="sort-name"></span></th>
                <th class="sortable" data-sort="size">Size <span id="sort-size"></span></th>
                <th class="sortable" data-sort="progress">Progress <span id="sort-progress"></span></th>
                <th class="sortable" data-sort="state">State <span id="sort-state"></span></th>
                <th class="sortable" data-sort="dl">DL <span id="sort-dl"></span></th>
                <th class="sortable" data-sort="ul">UL <span id="sort-ul"></span></th>
                <th class="sortable" data-sort="eta">ETA <span id="sort-eta"></span></th>
                <th class="sortable" data-sort="peers">Peers <span id="sort-peers"></span></th>
                <th>Actions</th>
              </tr>
            </thead>
            <tbody id="torrents-tbody">
              <tr><td colspan="10" style="color:var(--text-muted);">No active torrents.</td></tr>
            </tbody>
          </table>
        </div>

        <section id="torrent-inspector" class="card inspector hidden" aria-label="Torrent details">
          <div class="inspector-hdr">
            <div>
              <strong id="insp-title">Select a torrent</strong>
              <span id="insp-subtitle" class="brand-sub mono" style="margin-left:8px;"></span>
            </div>
            <div class="toolbar-group">
              <div class="inspector-tabs">
                <button id="insp-btn-general" type="button" class="insp-tab-btn active" data-insp="general">General</button>
                <button id="insp-btn-trackers" type="button" class="insp-tab-btn" data-insp="trackers">Trackers</button>
                <button id="insp-btn-peers" type="button" class="insp-tab-btn" data-insp="peers">Peers</button>
                <button id="insp-btn-content" type="button" class="insp-tab-btn" data-insp="content">Content</button>
              </div>
              <button id="btn-insp-refresh" type="button" class="btn btn-sm">Refresh</button>
              <button id="btn-insp-close" type="button" class="btn btn-sm">Close</button>
            </div>
          </div>
          <div id="insp-pane-general"></div>
          <div id="insp-pane-trackers" class="hidden table-wrap">
            <table>
              <thead><tr><th>URL</th><th>Tier</th><th>Status</th><th>Peers</th><th>Next Announce</th><th>Message</th></tr></thead>
              <tbody id="insp-trackers-tbody"></tbody>
            </table>
          </div>
          <div id="insp-pane-peers" class="hidden table-wrap">
            <table>
              <thead><tr><th>Remote</th><th>Local</th><th>WAN Interface</th><th>Proto</th><th>Client</th><th>Flags</th><th>DL</th><th>UL</th><th>Progress</th></tr></thead>
              <tbody id="insp-peers-tbody"></tbody>
            </table>
          </div>
          <div id="insp-pane-content" class="hidden table-wrap">
            <table>
              <thead><tr><th>#</th><th>File Path</th><th>Size</th><th>Progress</th><th>Priority</th></tr></thead>
              <tbody id="insp-content-tbody"></tbody>
            </table>
          </div>
        </section>
      </div>
    </div>
  </section>

  <section id="panel-wans" class="hidden">
    <div class="card" style="margin-bottom:14px;">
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
    <div class="section-hdr" style="margin-top:0;">
      <h2>WAN Interfaces</h2>
      <span id="iface-summary" class="brand-sub">0 interfaces discovered</span>
    </div>
    <div id="interfaces-grid" class="ifaces-grid">
      <div class="card">Loading network interfaces...</div>
    </div>
  </section>
)JUMPUP_HTML",

    // Chunk 5: MPTCP & Settings Tab, Alerts Tab, Diagnostics Tab, Modals (Add, Settings, Confirm Remove)
    R"JUMPUP_HTML(  <section id="panel-settings" class="hidden">
    <div class="section-hdr" style="margin-top:0;">
      <h2>MPTCP &amp; Optional VPS Tunnel</h2>
      <span id="mptcp-status-pill" class="pill">Checking...</span>
    </div>
    <div class="card" style="margin-bottom:14px;">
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

    <div class="section-hdr">
      <h2>Global BitTorrent &amp; Speed Limit Settings</h2>
    </div>
    <div class="card">
      <form id="panel-settings-form" class="form-grid">
        <div class="field">
          <label for="tab-max-dl-kib">Max Download Rate (KiB/s, 0=unlimited)</label>
          <input id="tab-max-dl-kib" type="number" min="0" value="0">
        </div>
        <div class="field">
          <label for="tab-max-ul-kib">Max Upload Rate (KiB/s, 0=unlimited)</label>
          <input id="tab-max-ul-kib" type="number" min="0" value="0">
        </div>
        <div class="field">
          <label for="tab-max-conn">Global Max Connections (0=unlimited)</label>
          <input id="tab-max-conn" type="number" min="0" value="200">
        </div>
        <div class="field">
          <label for="tab-max-conn-item">Max Connections per Swarm (0=unlimited)</label>
          <input id="tab-max-conn-item" type="number" min="0" value="50">
        </div>
        <div class="field">
          <label for="tab-listen-port">Listen Port</label>
          <input id="tab-listen-port" type="number" min="0" max="65535" value="6881">
        </div>
        <div class="field">
          <label for="tab-save-dir">Default Save Directory</label>
          <input id="tab-save-dir" type="text" value="./downloads">
        </div>
        <label class="field-row"><input id="tab-enable-tcp" type="checkbox" checked> Enable TCP</label>
        <label class="field-row"><input id="tab-enable-utp" type="checkbox" checked> Enable uTP</label>
        <label class="field-row"><input id="tab-enable-dht" type="checkbox" checked> Enable DHT</label>
        <label class="field-row"><input id="tab-enable-pex" type="checkbox" checked> Enable PEX</label>
        <label class="field-row"><input id="tab-enable-lsd" type="checkbox"> Enable LSD</label>
        <div style="display:flex;align-items:end;">
          <button id="btn-save-tab-settings" type="button" class="btn btn-primary">Save Settings</button>
        </div>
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
    <div id="diag-summary-grid" class="kpi-grid" style="display:grid;grid-template-columns:repeat(auto-fit,minmax(175px,1fr));gap:12px;margin-bottom:14px;"></div>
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
)JUMPUP_HTML",

    // Chunk 6: Modals (Add Torrent, Confirm Remove, Global BT Settings) + Toast Container + Script start
    R"JUMPUP_HTML(<div id="add-torrent-modal" class="modal-backdrop hidden" role="dialog" aria-modal="true" aria-labelledby="add-modal-title">
  <div class="modal-card">
    <div class="modal-hdr">
      <h3 id="add-modal-title">New Torrent</h3>
      <button id="btn-close-new-modal" type="button" class="btn btn-sm">Close</button>
    </div>
    <form id="add-torrent-form">
      <div class="field" style="margin-bottom:10px;">
        <label for="magnet-input">Magnet URI</label>
        <input id="magnet-input" name="magnet" type="text" placeholder="magnet:?xt=urn:btih:... (paste magnet URI)" autocomplete="off">
      </div>
      <div class="field" style="margin-bottom:10px;">
        <label for="save-dir-input">Save Directory (optional)</label>
        <input id="save-dir-input" name="save_dir" type="text" placeholder="/path/to/downloads">
      </div>
      <div id="drop-zone" class="drop-zone">
        <div>Drop a <span class="mono">.torrent</span> file here or choose one below</div>
        <div style="margin-top:8px;display:flex;align-items:center;justify-content:center;gap:8px;flex-wrap:wrap;">
          <input id="file-picker" name="package_file" type="file" accept=".torrent" aria-label="Choose local metadata file">
          <span id="file-chosen-name" class="mono"></span>
          <button id="btn-clear-file" type="button" class="btn btn-sm hidden">Clear File</button>
        </div>
      </div>
      <div class="modal-actions">
        <button id="btn-cancel-new-modal" type="button" class="btn">Cancel</button>
        <button id="btn-add-torrent" type="button" class="btn btn-primary">Add Torrent</button>
      </div>
    </form>
  </div>
</div>

<div id="confirm-remove-modal" class="modal-backdrop hidden" role="dialog" aria-modal="true" aria-labelledby="confirm-modal-title">
  <div class="modal-card" style="max-width:440px;">
    <div class="modal-hdr">
      <h3 id="confirm-modal-title">Confirm Removal</h3>
      <button id="btn-close-confirm-modal" type="button" class="btn btn-sm">Close</button>
    </div>
    <p id="confirm-remove-msg" style="margin:0 0 12px;font-size:0.88rem;">Remove selected item(s)?</p>
    <label class="field-row">
      <input id="confirm-delete-files" type="checkbox"> Delete downloaded files from disk
    </label>
    <div class="modal-actions">
      <button id="btn-cancel-remove" type="button" class="btn">Cancel</button>
      <button id="btn-confirm-remove" type="button" class="btn btn-danger">Confirm Remove</button>
    </div>
  </div>
</div>

<div id="settings-modal" class="modal-backdrop hidden" role="dialog" aria-modal="true" aria-labelledby="settings-modal-title">
  <div class="modal-card">
    <div class="modal-hdr">
      <h3 id="settings-modal-title">Global BitTorrent &amp; Speed Settings</h3>
      <button id="btn-close-settings-modal" type="button" class="btn btn-sm">Close</button>
    </div>
    <form id="modal-settings-form" class="form-grid">
      <div class="field">
        <label for="mod-max-dl-kib">Max DL Rate (KiB/s, 0=unlimited)</label>
        <input id="mod-max-dl-kib" type="number" min="0" value="0">
      </div>
      <div class="field">
        <label for="mod-max-ul-kib">Max UL Rate (KiB/s, 0=unlimited)</label>
        <input id="mod-max-ul-kib" type="number" min="0" value="0">
      </div>
      <div class="field">
        <label for="mod-max-conn">Global Max Connections</label>
        <input id="mod-max-conn" type="number" min="0" value="200">
      </div>
      <div class="field">
        <label for="mod-max-conn-item">Max Connections / Swarm</label>
        <input id="mod-max-conn-item" type="number" min="0" value="50">
      </div>
      <div class="field">
        <label for="mod-listen-port">Listen Port</label>
        <input id="mod-listen-port" type="number" min="0" max="65535" value="6881">
      </div>
      <div class="field">
        <label for="mod-save-dir">Save Directory</label>
        <input id="mod-save-dir" type="text" value="./downloads">
      </div>
      <label class="field-row"><input id="mod-enable-tcp" type="checkbox" checked> Enable TCP</label>
      <label class="field-row"><input id="mod-enable-utp" type="checkbox" checked> Enable uTP</label>
      <label class="field-row"><input id="mod-enable-dht" type="checkbox" checked> Enable DHT</label>
      <label class="field-row"><input id="mod-enable-pex" type="checkbox" checked> Enable PEX</label>
      <label class="field-row"><input id="mod-enable-lsd" type="checkbox"> Enable LSD</label>
    </form>
    <div class="modal-actions">
      <button id="btn-cancel-settings-modal" type="button" class="btn">Cancel</button>
      <button id="btn-save-modal-settings" type="button" class="btn btn-primary">Save Settings</button>
    </div>
  </div>
</div>

<div id="toast-box" class="toast-box"></div>
<script>
(function() {
  "use strict";
  var API_BASE = "/api/v1/";
  var WAN_COLORS = ["#38bdf8", "#34d399", "#a78bfa", "#f59e0b", "#fb7185", "#2dd4bf"];
  var state = {
    status: null,
    general: null,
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
    activeTab: "torrents",
    filterStatus: "all",
    filterQuery: "",
    sortKey: "name",
    sortAsc: true,
    selectedIds: Object.create(null),
    inspectorId: "",
    inspectorTab: "general",
    inspectorData: null,
    pendingRemoveIds: [],
    ws: null,
    wsBackoff: 1000,
    wsTimer: null,
    pollTimer: null
  };
)JUMPUP_HTML",

    // Chunk 7: Core utilities, theme, tabs, chart & status rendering
    R"JUMPUP_HTML(  function $(id) { return document.getElementById(id); }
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
  function makeEl(tag, cls, text) {
    var el = document.createElement(tag);
    if (cls) el.className = cls;
    if (text !== undefined) el.textContent = String(text);
    return el;
  }
  function toast(msg, kind) {
    var box = $("toast-box");
    if (!box) return;
    var el = makeEl("div", "toast" + (kind ? " toast-" + kind : ""), msg);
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
  function applyTheme(theme) {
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
      if (p) p.classList.toggle("hidden", tabs[i].id !== tab);
      if (b) b.classList.toggle("active", tabs[i].id === tab);
    }
    if (tab === "diagnostics") refreshDiagnostics();
    if (tab === "alerts") refreshAlerts();
    if (tab === "settings") refreshSettings();
  }
)JUMPUP_HTML",

    // Chunk 8: Charts, Status, and Settings rendering
    R"JUMPUP_HTML(  function updateGlobalChart() {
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
    var dlPts = [], ulPts = [];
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
  function renderGeneralSettings(g) {
    if (!g) return;
    state.general = g;
    var dlBps = Number(g.max_download_rate_bps) || 0;
    var ulBps = Number(g.max_upload_rate_bps) || 0;
    var dlPill = $("btn-dl-cap-pill");
    var ulPill = $("btn-ul-cap-pill");
    if (dlPill) {
      dlPill.textContent = dlBps > 0 ? ("DL Cap: " + fmtRate(dlBps)) : "DL Cap: Unlimited";
      dlPill.className = dlBps > 0 ? "pill pill-btn pill-warn" : "pill pill-btn";
    }
    if (ulPill) {
      ulPill.textContent = ulBps > 0 ? ("UL Cap: " + fmtRate(ulBps)) : "UL Cap: Unlimited";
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
      if (elDl && activeEl !== elDl) elDl.value = String(Math.round(dlBps / 1024));
      if (elUl && activeEl !== elUl) elUl.value = String(Math.round(ulBps / 1024));
      if (elMc && activeEl !== elMc) elMc.value = String(g.max_connections != null ? g.max_connections : 200);
      if (elMct && activeEl !== elMct) elMct.value = String(g.max_connections_per_torrent != null ? g.max_connections_per_torrent : 50);
      if (elLp && activeEl !== elLp) elLp.value = String(g.listen_port != null ? g.listen_port : 6881);
      if (elSd && activeEl !== elSd) elSd.value = g.save_dir || "./downloads";
      if ($(prefix + "-enable-tcp")) $(prefix + "-enable-tcp").checked = g.enable_tcp !== false;
      if ($(prefix + "-enable-utp")) $(prefix + "-enable-utp").checked = g.enable_utp !== false;
      if ($(prefix + "-enable-dht")) $(prefix + "-enable-dht").checked = g.enable_dht !== false;
      if ($(prefix + "-enable-pex")) $(prefix + "-enable-pex").checked = g.enable_pex !== false;
      if ($(prefix + "-enable-lsd")) $(prefix + "-enable-lsd").checked = Boolean(g.enable_lsd);
    };
    fillForm("tab");
    fillForm("mod");
  }
  function renderStatus(st) {
    if (!st) return;
    state.status = st;
    $("all-down-banner").classList.toggle("hidden", !st.all_wans_down_paused);
    $("kpi-dl-rate").textContent = fmtRate(st.dl_rate || 0);
    $("kpi-ul-rate").textContent = fmtRate(st.ul_rate || 0);
    $("kpi-rx-total").textContent = "Rx: " + fmtBytes(st.total_rx_bytes || 0);
    $("kpi-tx-total").textContent = "Tx: " + fmtBytes(st.total_tx_bytes || 0);
    $("kpi-torrents").textContent = (st.active_torrents || 0) + " / " + (st.total_torrents || 0);
    $("kpi-peers").textContent = String(st.active_peers || 0);
    $("kpi-verified").textContent = fmtBytes(st.verified_bytes || 0);
    if (st.general) renderGeneralSettings(st.general);
    var m = st.mptcp || state.mptcp;
    if (m) {
      $("kpi-mptcp").textContent = m.tunnel_active ? "Tunnel Active" : (m.enabled ? "Enabled" : "Standby");
      $("kpi-mptcp-sub").textContent = m.supported ? ("Path: " + (m.path_manager || "kernel")) : "Kernel MPTCP unavailable";
    }
    var pills = $("cap-pills");
    if (pills) {
      pills.innerHTML = "";
      var addPill = function(label, cls) {
        pills.appendChild(makeEl("span", "pill " + (cls || ""), label));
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

    // Chunk 9: Per-WAN interface cards + toggle & policy handlers
    R"JUMPUP_HTML(  function updateSparkline(svgEl, hist) {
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
    mLbl.appendChild(makeEl("span", "", "Metered Quota"));
    var mText = makeEl("span", "mono", "Unlimited");
    mLbl.appendChild(mText);
    var mTrack = makeEl("div", "bar-track");
    var mFill = makeEl("div", "bar-fill bar-fill-warn");
    mTrack.appendChild(mFill);
    meteredWrap.appendChild(mLbl);
    meteredWrap.appendChild(mTrack);
    card.appendChild(meteredWrap);

    var details = makeEl("details", "policy-box");
    details.appendChild(makeEl("summary", "", "Policy Settings"));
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
      inpMaxP: inpMaxP, inpTgtP: inpTgtP, inpOut: inpOut, btnSave: btnSave
    };
    return ref;
  }
)JUMPUP_HTML",

    // Chunk 10: Update Iface Card, Render Interfaces, Toggle & Policy Handlers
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
      "Transfer: " + fmtRate(iface.torrent_rx_bps || 0) + " down / " + fmtRate(iface.torrent_tx_bps || 0) +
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
    var wanKpiSub = $("kpi-wans-summary");
    var healthyCount = 0;
    var seen = Object.create(null);
    if (state.interfaces.length === 0) {
      grid.innerHTML = "";
      grid.appendChild(makeEl("div", "card", "No eligible WAN interfaces discovered."));
      state.ifaceRefs = Object.create(null);
      if (summary) summary.textContent = "0 interfaces discovered";
      if (wanKpiSub) wanKpiSub.textContent = "0 healthy WANs";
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
    var sumTxt = healthyCount + " healthy / " + state.interfaces.length + " interfaces";
    if (summary) summary.textContent = sumTxt;
    if (wanKpiSub) wanKpiSub.textContent = healthyCount + " / " + state.interfaces.length + " WANs healthy";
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

    // Chunk 11: Torrents filtering, sorting, rendering, bulk actions & confirm modal
    R"JUMPUP_HTML(  function classifyTorrent(t) {
    var st = String(t.state || "").toLowerCase();
    var prog = Number(t.progress) || 0;
    var isErr = st.indexOf("error") >= 0 || st.indexOf("fail") >= 0;
    var isPaused = Boolean(t.paused) || st === "paused";
    var isCompleted = prog >= 0.9999 || st === "seeding" || st === "finished" || st === "completed";
    var isSeeding = !isPaused && (st === "seeding" || (isCompleted && st !== "checking"));
    var isDownloading = !isPaused && !isSeeding && !isErr;
    return {
      errored: isErr,
      paused: isPaused,
      completed: isCompleted,
      seeding: isSeeding,
      downloading: isDownloading
    };
  }
  function updateSortIndicators() {
    var keys = ["name", "size", "progress", "state", "dl", "ul", "eta", "peers"];
    for (var i = 0; i < keys.length; i++) {
      var el = $("sort-" + keys[i]);
      if (!el) continue;
      el.textContent = keys[i] === state.sortKey ? (state.sortAsc ? "▲" : "▼") : "";
    }
  }
  function getFilteredSortedTorrents() {
    var q = state.filterQuery.trim().toLowerCase();
    var f = state.filterStatus;
    var out = [];
    for (var i = 0; i < state.torrents.length; i++) {
      var t = state.torrents[i];
      var cls = classifyTorrent(t);
      if (f !== "all" && !cls[f]) continue;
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
        va = String(a.state || (a.paused ? "paused" : "")).toLowerCase();
        vb = String(b.state || (b.paused ? "paused" : "")).toLowerCase();
        return va < vb ? -dir : (va > vb ? dir : 0);
      }
      if (key === "size") { va = Number(a.total_bytes) || 0; vb = Number(b.total_bytes) || 0; }
      else if (key === "progress") { va = Number(a.progress) || 0; vb = Number(b.progress) || 0; }
      else if (key === "dl") { va = Number(a.dl_rate) || 0; vb = Number(b.dl_rate) || 0; }
      else if (key === "ul") { va = Number(a.ul_rate) || 0; vb = Number(b.ul_rate) || 0; }
      else if (key === "eta") {
        va = Number(a.eta_sec); if (!isFinite(va) || va < 0) va = 1e15;
        vb = Number(b.eta_sec); if (!isFinite(vb) || vb < 0) vb = 1e15;
      } else { va = Number(a.active_peers) || 0; vb = Number(b.active_peers) || 0; }
      return (va - vb) * dir;
    });
    return out;
  }
  function renderTorrents(list) {
    state.torrents = Array.isArray(list) ? list : [];
    var counts = { all: state.torrents.length, downloading: 0, seeding: 0, paused: 0, completed: 0, errored: 0 };
    var presentIds = Object.create(null);
    for (var c = 0; c < state.torrents.length; c++) {
      var ct = state.torrents[c];
      var cid = ct.id || ct.infohash || "";
      if (cid) presentIds[cid] = true;
      var cl = classifyTorrent(ct);
      if (cl.downloading) counts.downloading++;
      if (cl.seeding) counts.seeding++;
      if (cl.paused) counts.paused++;
      if (cl.completed) counts.completed++;
      if (cl.errored) counts.errored++;
    }
    var selKeys = Object.keys(state.selectedIds);
    for (var s = 0; s < selKeys.length; s++) {
      if (!presentIds[selKeys[s]]) delete state.selectedIds[selKeys[s]];
    }
    $("cnt-all").textContent = String(counts.all);
    $("cnt-downloading").textContent = String(counts.downloading);
    $("cnt-seeding").textContent = String(counts.seeding);
    $("cnt-paused").textContent = String(counts.paused);
    $("cnt-completed").textContent = String(counts.completed);
    $("cnt-errored").textContent = String(counts.errored);
    updateSortIndicators();

    var view = getFilteredSortedTorrents();
    var tbody = $("torrents-tbody");
    if (!tbody) return;
    tbody.innerHTML = "";
    if (view.length === 0) {
      if ($("chk-select-all")) $("chk-select-all").checked = false;
      var emptyRow = document.createElement("tr");
      var emptyTd = makeEl("td", "", state.torrents.length === 0 ? "No active items. Click \"+ New Torrent\" to start." : "No items match current filter.");
      emptyTd.setAttribute("colspan", "10");
      emptyTd.style.color = "var(--text-muted)";
      emptyRow.appendChild(emptyTd);
      tbody.appendChild(emptyRow);
      return;
    }
    var allChecked = view.length > 0;
    for (var i = 0; i < view.length; i++) {
      (function(t) {
        var tid = t.id || t.infohash || "";
        var tr = document.createElement("tr");
        tr.className = "torrent-row" + (state.inspectorId === tid ? " selected-row" : "");
        tr.addEventListener("click", function() { openInspector(tid); });

        var tdChk = document.createElement("td");
        var chk = document.createElement("input");
        chk.type = "checkbox";
        chk.checked = Boolean(state.selectedIds[tid]);
        if (!chk.checked) allChecked = false;
        chk.addEventListener("click", function(ev) { ev.stopPropagation(); });
        chk.addEventListener("change", function() {
          if (chk.checked) state.selectedIds[tid] = true;
          else delete state.selectedIds[tid];
        });
        tdChk.appendChild(chk);
        tr.appendChild(tdChk);

        var tdName = document.createElement("td");
        tdName.appendChild(makeEl("div", "", t.name || tid));
        tdName.appendChild(makeEl("div", "brand-sub mono", (t.infohash || "").slice(0, 16) + (t.hash_fail_count ? (" | hash fails: " + t.hash_fail_count) : "")));
        tr.appendChild(tdName);

        tr.appendChild(makeEl("td", "mono", fmtBytes(t.total_bytes || 0)));

        var tdProg = document.createElement("td");
        var pct = Math.min(100, Math.max(0, (Number(t.progress) || 0) * 100));
        tdProg.appendChild(makeEl("div", "mono", pct.toFixed(1) + "%"));
        var pTrack = makeEl("div", "bar-track");
        pTrack.style.marginTop = "3px";
        var pFill = makeEl("div", "bar-fill");
        pFill.style.width = pct.toFixed(1) + "%";
        pTrack.appendChild(pFill);
        tdProg.appendChild(pTrack);
        tr.appendChild(tdProg);

        var tdState = document.createElement("td");
        tdState.appendChild(makeEl("span", t.paused ? "pill pill-warn" : "pill pill-live", t.state || (t.paused ? "paused" : "active")));
        tr.appendChild(tdState);

        tr.appendChild(makeEl("td", "mono", fmtRate(t.dl_rate || 0)));
        tr.appendChild(makeEl("td", "mono", fmtRate(t.ul_rate || 0)));
        tr.appendChild(makeEl("td", "mono", fmtEta(t.eta_sec)));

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
          tdWan.textContent = String(t.active_peers || 0);
        }
        tr.appendChild(tdWan);

        var tdAct = document.createElement("td");
        tdAct.style.whiteSpace = "nowrap";
        var btnPR = makeEl("button", "btn btn-sm", t.paused ? "Resume" : "Pause");
        btnPR.type = "button";
        btnPR.style.marginRight = "5px";
        btnPR.addEventListener("click", function(ev) { ev.stopPropagation(); torrentAction(tid, t.paused ? "resume" : "pause"); });
        var btnRm = makeEl("button", "btn btn-sm btn-danger", "Remove");
        btnRm.type = "button";
        btnRm.addEventListener("click", function(ev) { ev.stopPropagation(); openConfirmRemove([tid], t.name || tid); });
        tdAct.appendChild(btnPR);
        tdAct.appendChild(btnRm);
        tr.appendChild(tdAct);
        tbody.appendChild(tr);
      })(view[i]);
    }
    var selAll = $("chk-select-all");
    if (selAll) selAll.checked = allChecked;
  }
)JUMPUP_HTML",

    // Chunk 12: Torrent actions, Inspector (General/Trackers/Peers/Content), Modals & Settings handlers
    R"JUMPUP_HTML(  async function torrentAction(id, action) {
    try {
      await apiJson("/api/v1/torrents/" + encodeURIComponent(id) + "/" + action, "POST", {});
      toast("Item " + action + "d", "success");
      refreshTorrents();
      if (state.inspectorId === id) refreshInspector();
    } catch (err) {
      toast("Action " + action + " failed: " + err.message, "error");
    }
  }
  async function runBulkAction(action, useAll, deleteFiles) {
    var ids = Object.keys(state.selectedIds);
    if (!useAll && ids.length === 0) {
      toast("Select one or more rows first", "warn");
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
      toast("Bulk " + action + ": " + ((res && res.affected) || 0) + " updated", "success");
      refreshTorrents();
    } catch (err) {
      toast("Bulk " + action + " failed: " + err.message, "error");
    }
  }
  function openConfirmRemove(ids, label) {
    if (!ids || !ids.length) {
      toast("Select one or more rows to remove", "warn");
      return;
    }
    state.pendingRemoveIds = ids.slice();
    $("confirm-delete-files").checked = false;
    $("confirm-remove-msg").textContent = ids.length === 1
      ? ("Remove \"" + (label || ids[0]) + "\" from JumpUp?")
      : ("Remove " + ids.length + " selected items from JumpUp?");
    $("confirm-remove-modal").classList.remove("hidden");
  }
  function closeConfirmRemove() {
    state.pendingRemoveIds = [];
    $("confirm-remove-modal").classList.add("hidden");
  }
  async function confirmPendingRemove() {
    var ids = state.pendingRemoveIds.slice();
    var delFiles = Boolean($("confirm-delete-files").checked);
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
    } catch (err) {
      toast("Remove failed: " + err.message, "error");
    }
  }
  function switchInspectorTab(tab) {
    state.inspectorTab = tab;
    var panes = ["general", "trackers", "peers", "content"];
    for (var i = 0; i < panes.length; i++) {
      var p = panes[i];
      if ($("insp-pane-" + p)) $("insp-pane-" + p).classList.toggle("hidden", p !== tab);
      if ($("insp-btn-" + p)) $("insp-btn-" + p).classList.toggle("active", p === tab);
    }
  }
  function closeInspector() {
    state.inspectorId = "";
    state.inspectorData = null;
    $("torrent-inspector").classList.add("hidden");
    renderTorrents(state.torrents);
  }
  async function openInspector(id) {
    if (!id) return;
    state.inspectorId = id;
    $("torrent-inspector").classList.remove("hidden");
    renderTorrents(state.torrents);
    await refreshInspector();
  }
  function renderInspector(d) {
    state.inspectorData = d;
    var sum = (d && d.summary) || {};
    $("insp-title").textContent = sum.name || state.inspectorId;
    $("insp-subtitle").textContent = sum.infohash || "";

    var gen = $("insp-pane-general");
    if (gen) {
      gen.innerHTML = "";
      var grid = makeEl("div", "insp-grid");
      var addKv = function(k, v) {
        var box = makeEl("div", "insp-kv");
        box.appendChild(makeEl("span", "", k));
        box.appendChild(makeEl("strong", "", v));
        grid.appendChild(box);
      };
      addKv("Infohash", sum.infohash || "--");
      addKv("Save Directory", sum.save_dir || "--");
      addKv("State", sum.state || "--");
      addKv("Verified / Total", fmtBytes(sum.verified_bytes || 0) + " / " + fmtBytes(sum.total_bytes || 0));
      addKv("Speeds (DL / UL)", fmtRate(sum.dl_rate || 0) + " / " + fmtRate(sum.ul_rate || 0));
      addKv("Hash Fails / ETA", String(sum.hash_fail_count || 0) + " / " + fmtEta(sum.eta_sec));
      gen.appendChild(grid);
    }

    var trTb = $("insp-trackers-tbody");
    if (trTb) {
      trTb.innerHTML = "";
      var trs = (d && d.trackers) || [];
      if (!trs.length) {
        var r0 = document.createElement("tr");
        var d0 = makeEl("td", "", "No trackers reported.");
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
        var pd0 = makeEl("td", "", "No connected peers.");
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
        var wBadge = makeEl("span", "wan-chip", p.wan_ifname || "unknown");
        wBadge.style.borderColor = wanColor(p.wan_ifname || "unknown");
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
        var fd0 = makeEl("td", "", "File metadata not yet available.");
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
            if (curP === opts[o].v) { opt.selected = true; matched = true; }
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
)JUMPUP_HTML",

    // Chunk 13: Inspector API, Add Modal, Settings API, Alerts, Diagnostics, WebSocket & Boot
    R"JUMPUP_HTML(  async function refreshInspector() {
    if (!state.inspectorId) return;
    try {
      var d = await apiJson("/api/v1/torrents/" + encodeURIComponent(state.inspectorId) + "/details", "GET");
      renderInspector(d);
    } catch (_e) {
      var fallback = null;
      for (var i = 0; i < state.torrents.length; i++) {
        var tid = state.torrents[i].id || state.torrents[i].infohash;
        if (tid === state.inspectorId) { fallback = state.torrents[i]; break; }
      }
      if (fallback) renderInspector({ summary: fallback, trackers: [], peers: [], files: [] });
    }
  }
  async function updateFilePriority(tid, fileIndex, priority) {
    try {
      await apiJson("/api/v1/torrents/" + encodeURIComponent(tid) + "/files", "POST", { index: fileIndex, priority: priority });
      toast("Updated file #" + fileIndex + " priority", "success");
    } catch (err) {
      toast("File priority update failed: " + err.message, "error");
    }
  }
  function openAddModal() { $("add-torrent-modal").classList.remove("hidden"); }
  function closeAddModal() { $("add-torrent-modal").classList.add("hidden"); }
  function openSettingsModal() {
    if (state.general) renderGeneralSettings(state.general);
    $("settings-modal").classList.remove("hidden");
  }
  function closeSettingsModal() { $("settings-modal").classList.add("hidden"); }
  function handleSelectedFile(file) {
    if (!file || typeof FileReader === "undefined") { clearSelectedFile(); return; }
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
  }
  function clearSelectedFile() {
    state.selectedBase64 = "";
    state.selectedFileName = "";
    if ($("file-picker")) $("file-picker").value = "";
    if ($("file-chosen-name")) $("file-chosen-name").textContent = "";
    if ($("btn-clear-file")) $("btn-clear-file").classList.add("hidden");
  }
  async function submitAddTorrent() {
    if (state.addingTorrent) return;
    var magEl = $("magnet-input");
    var dirEl = $("save-dir-input");
    var magnet = magEl ? magEl.value.trim() : "";
    var saveDir = dirEl ? dirEl.value.trim() : "";
    if (!magnet && !state.selectedBase64) { toast("Enter a magnet URI or choose a .torrent file", "warn"); return; }
    if (magnet && state.selectedBase64) { toast("Provide either a Magnet URI or a .torrent file, not both", "warn"); return; }
    var payload = magnet ? { magnet: magnet } : { torrent_base64: state.selectedBase64 };
    if (saveDir) payload.save_dir = saveDir;
    state.addingTorrent = true;
    var btn = $("btn-add-torrent");
    if (btn) btn.disabled = true;
    try {
      var res = await apiJson("/api/v1/torrents", "POST", payload);
      if (magEl) magEl.value = "";
      clearSelectedFile();
      closeAddModal();
      toast("Added: " + ((res && (res.name || res.infohash)) || "OK"), "success");
      refreshTorrents();
    } catch (err) {
      toast("Add failed: " + err.message, "error");
    } finally {
      state.addingTorrent = false;
      if (btn) btn.disabled = false;
    }
  }
  async function saveGeneralSettingsFrom(prefix, closeModalOnSuccess) {
    var dlKib = Number($(prefix + "-max-dl-kib").value);
    var ulKib = Number($(prefix + "-max-ul-kib").value);
    var maxConn = Number($(prefix + "-max-conn").value);
    var maxConnItem = Number($(prefix + "-max-conn-item").value);
    var listenPort = Number($(prefix + "-listen-port").value);
    var saveDir = $(prefix + "-save-dir").value.trim();
    if (!isFinite(dlKib) || dlKib < 0 || !isFinite(ulKib) || ulKib < 0) {
      toast("Rate limits must be >= 0", "error");
      return;
    }
    if (!isFinite(maxConn) || maxConn < 0 || !isFinite(maxConnItem) || maxConnItem < 0) {
      toast("Connection limits must be >= 0", "error");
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
        enable_lsd: Boolean($(prefix + "-enable-lsd").checked)
      };
      if (saveDir) payload.save_dir = saveDir;
      var updated = await apiJson("/api/v1/settings", "POST", payload);
      renderGeneralSettings(updated);
      if (closeModalOnSuccess) closeSettingsModal();
      toast("Settings saved", "success");
    } catch (err) {
      toast("Settings save failed: " + err.message, "error");
    }
  }
  function renderMptcp(m) {
    if (!m) return;
    state.mptcp = m;
    var pill = $("mptcp-status-pill");
    if (pill) {
      pill.className = m.tunnel_active ? "pill pill-live" : (m.supported ? "pill pill-violet" : "pill");
      pill.textContent = (m.supported ? "Supported" : "Unsupported") + " | " + (m.tunnel_active ? "Tunnel Active" : "Standby") + " | " + fmtHexMark(m.fwmark);
    }
    var activeEl = typeof document !== "undefined" ? document.activeElement : null;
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
  function renderDiagnostics(d) {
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
)JUMPUP_HTML",

    // Chunk 14: Refreshers, WebSocket & snapshot application
    R"JUMPUP_HTML(  async function refreshTorrents() {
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
      toast("Diagnostics fetch failed: " + err.message, "error");
    }
  }
  async function fetchAllCore() {
    var tasks = await Promise.allSettled([
      apiJson("/api/v1/status", "GET"),
      apiJson("/api/v1/interfaces", "GET"),
      apiJson("/api/v1/torrents", "GET"),
      apiJson("/api/v1/alerts?limit=100", "GET"),
      apiJson("/api/v1/mptcp", "GET"),
      apiJson("/api/v1/settings", "GET")
    ]);
    if (tasks[0].status === "fulfilled" && tasks[0].value) renderStatus(tasks[0].value);
    if (tasks[1].status === "fulfilled" && tasks[1].value) renderInterfaces(tasks[1].value.interfaces || tasks[1].value);
    if (tasks[2].status === "fulfilled" && tasks[2].value) renderTorrents(tasks[2].value.torrents || tasks[2].value);
    if (tasks[3].status === "fulfilled" && tasks[3].value) renderAlerts(tasks[3].value.alerts || []);
    if (tasks[4].status === "fulfilled" && tasks[4].value) renderMptcp(tasks[4].value);
    if (tasks[5].status === "fulfilled" && tasks[5].value) renderGeneralSettings(tasks[5].value);
  }
  function applySnapshot(snap) {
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
      try { applySnapshot(JSON.parse(ev.data)); } catch (_e) {}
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
    ws.onerror = function() { try { ws.close(); } catch (_e) {} };
  }
)JUMPUP_HTML",

    // Chunk 15: Event binding & boot
    R"JUMPUP_HTML(  function bindEvents() {
    $("btn-theme-toggle").addEventListener("click", function() {
      var cur = document.documentElement.getAttribute("data-theme") || "dark";
      applyTheme(cur === "dark" ? "light" : "dark");
    });
    $("btn-refresh-now").addEventListener("click", function() { fetchAllCore(); });
    $("tab-btn-torrents").addEventListener("click", function() { switchTab("torrents"); });
    $("tab-btn-wans").addEventListener("click", function() { switchTab("wans"); });
    $("tab-btn-settings").addEventListener("click", function() { switchTab("settings"); });
    $("tab-btn-alerts").addEventListener("click", function() { switchTab("alerts"); });
    $("tab-btn-diag").addEventListener("click", function() { switchTab("diagnostics"); });

    $("btn-open-new-modal").addEventListener("click", openAddModal);
    $("btn-close-new-modal").addEventListener("click", closeAddModal);
    $("btn-cancel-new-modal").addEventListener("click", closeAddModal);
    $("btn-add-torrent").addEventListener("click", submitAddTorrent);
    $("add-torrent-form").addEventListener("submit", function(ev) { ev.preventDefault(); submitAddTorrent(); });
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

    $("btn-bulk-resume").addEventListener("click", function() { runBulkAction("resume", false, false); });
    $("btn-bulk-pause").addEventListener("click", function() { runBulkAction("pause", false, false); });
    $("btn-bulk-remove").addEventListener("click", function() { openConfirmRemove(Object.keys(state.selectedIds)); });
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

    $("filter-query").addEventListener("input", function(ev) {
      state.filterQuery = ev.target.value || "";
      renderTorrents(state.torrents);
    });
    $("chk-select-all").addEventListener("change", function(ev) {
      var chk = Boolean(ev.target.checked);
      var view = getFilteredSortedTorrents();
      for (var i = 0; i < view.length; i++) {
        var tid = view[i].id || view[i].infohash || "";
        if (!tid) continue;
        if (chk) state.selectedIds[tid] = true;
        else delete state.selectedIds[tid];
      }
      renderTorrents(state.torrents);
    });

    var fltBtns = document.querySelectorAll(".filter-btn");
    for (var f = 0; f < fltBtns.length; f++) {
      (function(btn) {
        btn.addEventListener("click", function() {
          state.filterStatus = btn.getAttribute("data-filter") || "all";
          for (var j = 0; j < fltBtns.length; j++) {
            fltBtns[j].classList.toggle("active", fltBtns[j] === btn);
          }
          renderTorrents(state.torrents);
        });
      })(fltBtns[f]);
    }

    var sortThs = document.querySelectorAll("th.sortable");
    for (var s = 0; s < sortThs.length; s++) {
      (function(th) {
        th.addEventListener("click", function() {
          var key = th.getAttribute("data-sort") || "name";
          if (state.sortKey === key) state.sortAsc = !state.sortAsc;
          else { state.sortKey = key; state.sortAsc = true; }
          renderTorrents(state.torrents);
        });
      })(sortThs[s]);
    }

    var inspBtns = document.querySelectorAll(".insp-tab-btn");
    for (var ib = 0; ib < inspBtns.length; ib++) {
      (function(btn) {
        btn.addEventListener("click", function() { switchInspectorTab(btn.getAttribute("data-insp") || "general"); });
      })(inspBtns[ib]);
    }
    $("btn-insp-refresh").addEventListener("click", refreshInspector);
    $("btn-insp-close").addEventListener("click", closeInspector);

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
    $("btn-refresh-alerts").addEventListener("click", refreshAlerts);
    $("btn-refresh-diag").addEventListener("click", refreshDiagnostics);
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
