// GENERATED FILE — DO NOT EDIT DIRECTLY.
// Source: src/ui/assets/{index.html,dashboard.css,dashboard.js,manifest.webmanifest}, packaging/icons/jumpup.svg
// Sync command: python3 tools/sync_dashboard_assets.py
#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace jumpup::ui {

namespace detail {

inline constexpr std::array<std::string_view, 18> kDashboardHtmlChunks = {
    // Chunk 0 (13480 bytes)
    R"JUMPUP_HTML(<!DOCTYPE html>
<html lang="en" data-theme="dark">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>JumpUp</title>
<link rel="icon" type="image/svg+xml" href="/favicon.svg">
<link rel="manifest" href="/manifest.webmanifest">
<style>
:root,
html[data-theme="dark"] {
  color-scheme: dark;
  --bg-canvas: #17191C;
  --bg-surface: #202327;
  --bg-well: #141619;
  --bg-hover: #2A2E32;
  --bg-selected: #34332D;
  --border: #34383B;
  --border-strong: #484D50;
  --text-primary: #E8E6E1;
  --text-secondary: #A6AAA9;
  --accent: #C5A46D;
  --accent-ink: #17191C;
  --accent-soft: rgba(197, 164, 109, 0.13);
  --ok: #83B69A;
  --ok-soft: rgba(131, 182, 154, 0.12);
  --warn: #D1AD70;
  --warn-soft: rgba(209, 173, 112, 0.13);
  --err: #CF8580;
  --err-soft: rgba(207, 133, 128, 0.13);
  --violet: #A99AC8;
  --violet-soft: rgba(169, 154, 200, 0.13);
  --scrim: rgba(16, 18, 21, 0.68);
  --shadow-overlay: 0 12px 32px rgba(12, 13, 15, 0.45);
  --font-sans: system-ui, -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Ubuntu, Cantarell, sans-serif;
  --font-mono: ui-monospace, "Cascadia Mono", "SFMono-Regular", Menlo, Monaco, Consolas, "Liberation Mono", monospace;
}

html[data-theme="light"] {
  color-scheme: light;
  --bg-canvas: #F4F2ED;
  --bg-surface: #FFFFFF;
  --bg-well: #EAE7E0;
  --bg-hover: #EAE8E2;
  --bg-selected: #EEE9DC;
  --border: #DCD9D1;
  --border-strong: #C5C1B7;
  --text-primary: #252723;
  --text-secondary: #65675F;
  --accent: #876B3D;
  --accent-ink: #FFFFFF;
  --accent-soft: rgba(135, 107, 61, 0.10);
  --ok: #397653;
  --ok-soft: rgba(57, 118, 83, 0.10);
  --warn: #95651E;
  --warn-soft: rgba(149, 101, 30, 0.10);
  --err: #A3423D;
  --err-soft: rgba(163, 66, 61, 0.10);
  --violet: #705A99;
  --violet-soft: rgba(112, 90, 153, 0.10);
  --scrim: rgba(37, 39, 35, 0.42);
  --shadow-overlay: 0 10px 28px rgba(37, 39, 35, 0.12);
}

*,
*::before,
*::after {
  box-sizing: border-box;
}

::selection {
  background: var(--accent-soft);
  color: var(--text-primary);
}

html {
  font-size: 16px;
  scrollbar-color: var(--border-strong) var(--bg-well);
  scrollbar-width: thin;
}

body {
  margin: 0;
  font-family: var(--font-sans);
  font-size: 0.84rem;
  line-height: 1.42;
  background: var(--bg-canvas);
  color: var(--text-primary);
  caret-color: var(--accent);
  -webkit-font-smoothing: antialiased;
}

::-webkit-scrollbar {
  width: 9px;
  height: 9px;
}

::-webkit-scrollbar-track {
  background: var(--bg-well);
}

::-webkit-scrollbar-thumb {
  background: var(--border-strong);
  border-radius: 999px;
  border: 2px solid var(--bg-well);
}

::-webkit-scrollbar-thumb:hover {
  background: var(--text-secondary);
}

:focus-visible {
  outline: 2px solid var(--accent);
  outline-offset: 2px;
}

.mono {
  font-family: var(--font-mono);
  font-variant-numeric: tabular-nums;
}

.tabular {
  font-variant-numeric: tabular-nums;
}

.hidden {
  display: none !important;
}

.muted-text {
  color: var(--text-secondary);
  font-size: 0.78rem;
}

.ico {
  flex-shrink: 0;
  display: inline-block;
  vertical-align: middle;
}

/* Command Header & Integrated Telemetry HUD Strip */
.cmd-bar {
  background: var(--bg-canvas);
  border-bottom: 1px solid var(--border);
  position: sticky;
  top: 0;
  z-index: 40;
}

.cmd-bar-main {
  max-width: 1580px;
  margin: 0 auto;
  padding: 10px 20px;
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 14px;
  flex-wrap: wrap;
}

.cmd-brand {
  display: flex;
  align-items: center;
  gap: 9px;
  min-width: 0;
}

.brand-mark {
  color: var(--text-primary);
  flex-shrink: 0;
}

.brand-title {
  margin: 0;
  font-size: 1.05rem;
  font-weight: 700;
  letter-spacing: -0.015em;
  color: var(--text-primary);
}

.cmd-nav {
  display: flex;
  align-items: center;
  gap: 2px;
  flex-wrap: wrap;
}

.tab-btn {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  background: transparent;
  color: var(--text-secondary);
  border: none;
  border-bottom: 2px solid transparent;
  padding: 7px 11px;
  border-radius: 4px 4px 0 0;
  font-size: 0.81rem;
  font-weight: 600;
  cursor: pointer;
  transition: background-color 0.15s ease, color 0.15s ease, border-color 0.15s ease;
  white-space: nowrap;
}

.tab-btn:hover {
  color: var(--text-primary);
  background: var(--bg-hover);
}

.tab-btn.active {
  background: var(--bg-selected);
  color: var(--text-primary);
  border-bottom-color: var(--accent);
}

.nav-badge {
  font-family: var(--font-mono);
  font-variant-numeric: tabular-nums;
  font-size: 0.7rem;
  padding: 0 5px;
  border-radius: 999px;
  background: var(--bg-hover);
  color: var(--text-primary);
  border: 1px solid var(--border);
}

.cmd-actions {
  display: flex;
  align-items: center;
  gap: 6px;
  flex-wrap: wrap;
}

.search-box {
  position: relative;
  display: flex;
  align-items: center;
}

.search-box .ico {
  position: absolute;
  left: 9px;
  color: var(--text-secondary);
  pointer-events: none;
}

.search-input {
  width: 220px;
  padding: 5px 9px 5px 28px !important;
  font-size: 0.8rem !important;
}

/* Flat Hairline-Divided Telemetry HUD Strip (Non-Card Instrument Bar) */
.hud-strip {
  max-width: 1580px;
  margin: 0 auto;
  border-top: 1px solid var(--border);
  display: grid;
  grid-template-columns: 1.35fr 1.35fr 0.85fr 0.95fr 0.9fr 1fr;
  background: var(--bg-well);
}

.hud-cell {
  padding: 7px 14px;
  border-right: 1px solid var(--border);
  display: flex;
  flex-direction: column;
  gap: 2px;
  min-width: 0;
}

.hud-cell:last-child {
  border-right: none;
}

.hud-lbl {
  font-size: 0.72rem;
  font-weight: 600;
  text-transform: uppercase;
  letter-spacing: 0.05em;
  color: var(--text-secondary);
}

.hud-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 6px;
  min-width: 0;
}

.hud-sub-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 6px;
  flex-wrap: wrap;
}

.hud-val {
  font-family: var(--font-mono);
  font-variant-numeric: tabular-nums;
  font-size: 1.12rem;
  font-weight: 700;
  line-height: 1.2;
  color: var(--text-primary);
  white-space: nowrap;
}

.hud-val-dl {
  color: var(--text-primary);
}

.hud-val-ul {
  color: var(--text-primary);
}

.hud-meta {
  font-family: var(--font-mono);
  font-variant-numeric: tabular-nums;
  font-size: 0.75rem;
  color: var(--text-secondary);
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}

/* Pills & Buttons */
.pill {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  padding: 4px 10px;
  border-radius: 999px;
  font-size: 0.75rem;
  font-weight: 600;
  font-variant-numeric: tabular-nums;
  border: 1px solid var(--border);
  background: var(--bg-well);
  color: var(--text-secondary);
  white-space: nowrap;
}

.pill-btn {
  cursor: pointer;
  font-family: var(--font-mono);
  font-size: 0.75rem;
  padding: 3px 9px;
  transition: border-color 0.15s ease, color 0.15s ease;
}

.pill-btn:hover {
  border-color: var(--accent);
  color: var(--text-primary);
}

.pill-live {
  background: var(--ok-soft);
  color: var(--ok);
  border-color: transparent;
}

.pill-warn {
  background: var(--warn-soft);
  color: var(--warn);
  border-color: transparent;
}

.pill-err {
  background: var(--err-soft);
  color: var(--err);
  border-color: transparent;
}

.pill-info {
  background: var(--bg-selected);
  color: var(--text-primary);
  border-color: var(--border);
}

.pill-violet {
  background: var(--violet-soft);
  color: var(--violet);
  border-color: transparent;
}

.dot {
  width: 6px;
  height: 6px;
  border-radius: 50%;
  background: currentColor;
  display: inline-block;
  flex-shrink: 0;
}

.btn {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  gap: 5px;
  padding: 6px 12px;
  border-radius: 7px;
  font-family: var(--font-sans);
  font-size: 0.8rem;
  font-weight: 600;
  border: 1px solid var(--border);
  background: var(--bg-surface);
  color: var(--text-primary);
  cursor: pointer;
  white-space: nowrap;
  transition: background-color 0.15s ease, border-color 0.15s ease, color 0.15s ease, opacity 0.15s ease;
}

.btn:hover:not(:disabled) {
  background: var(--bg-hover);
  border-color: var(--border-strong);
}

.btn:disabled {
  opacity: 0.48;
  cursor: not-allowed;
}

.btn-primary {
  background: var(--accent);
  color: var(--accent-ink);
  border-color: var(--accent);
}

.btn-primary:hover:not(:disabled) {
  opacity: 0.92;
  background: var(--accent);
  border-color: var(--accent);
}

.btn-danger {
  background: transparent;
  color: var(--err);
  border-color: var(--border);
}

.btn-danger:hover:not(:disabled) {
  background: var(--err-soft);
  border-color: var(--err);
  color: var(--err);
}

.btn-success {
  background: transparent;
  color: var(--ok);
  border-color: var(--border);
}

.btn-success:hover:not(:disabled) {
  background: var(--ok-soft);
  border-color: var(--ok);
  color: var(--ok);
}

.btn-active-toggle {
  background: var(--bg-selected);
  color: var(--text-primary);
  border-color: var(--accent);
}

.btn-sm {
  padding: 4px 9px;
  font-size: 0.75rem;
}

/* Workspace & Banners */
.workspace {
  max-width: 1580px;
  margin: 0 auto;
  padding: 12px 18px 40px;
}

.banner {
  margin-bottom: 12px;
  padding: 8px 14px;
  border-radius: 8px;
  border: 1px solid var(--border);
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  font-size: 0.83rem;
  font-weight: 500;
  flex-wrap: wrap;
}

.banner-body {
  display: flex;
  align-items: center;
  gap: 10px;
  flex-wrap: wrap;
}

.banner-danger {
  background: var(--err-soft);
  border-color: var(--err);
  color: var(--text-primary);
}

.banner-warn {
  background: var(--warn-soft);
  border-color: var(--warn);
  color: var(--text-primary);
}

.banner-danger .pill-err {
  background: var(--bg-canvas);
  border-color: var(--err);
}

.banner-warn .pill-warn {
  background: var(--bg-canvas);
  border-color: var(--warn);
}

.banner-offline {
  background: var(--bg-surface);
  border-color: var(--border-strong);
  color: var(--text-primary);
}

/* Mission Control Grid */
.mc-grid {
  display: grid;
  grid-template-columns: minmax(0, 1fr) 316px;
  gap: 14px;
  align-items: start;
}

.mc-main {
  display: flex;
  flex-direction: column;
  gap: 14px;
  min-width: 0;
}

/* Central Telemetry Stage (Open Canvas Band, Non-Card Focal Point) */
.telemetry-stage {
  display: grid;
  grid-template-columns: 1fr;
  border-bottom: 1px solid var(--border);
  padding-bottom: 14px;
}

.stage-chart-pane {
  padding: 6px 0;
  min-width: 0;
  display: flex;
  flex-direction: column;
  gap: 8px;
}

.pane-hdr {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
  flex-wrap: wrap;
}

.pane-title-group {
  display: flex;
  align-items: baseline;
  gap: 10px;
  flex-wrap: wrap;
}

.pane-hdr h2,
.rail-hdr h2,
.section-hdr h2 {
  margin: 0;
  font-size: 0.98rem;
  font-weight: 700;
  letter-spacing: -0.01em;
  color: var(--text-primary);
}

.pane-sub {
  font-size: 0.78rem;
  color: var(--text-secondary);
}

.pane-controls {
  display: flex;
  align-items: center;
  gap: 10px;
  flex-wrap: wrap;
}

.pane-stat {
  font-size: 0.78rem;
  color: var(--text-secondary);
}

.pane-stat strong {
  color: var(--text-primary);
  margin-left: 3px;
}

.seg-group {
  display: inline-flex;
  gap: 2px;
  background: var(--bg-well);
  border: 1px solid var(--border);
  border-radius: 7px;
  padding: 4px;
}

.seg-btn {
  border: 1px solid transparent;
  background: transparent;
  color: var(--text-secondary);
  font-size: 0.76rem;
  font-weight: 600;
  padding: 3px 10px;
  border-radius: 4px;
  cursor: pointer;
  transition: background-color 0.15s ease, color 0.15s ease, border-color 0.15s ease;
}

.seg-btn:hover {
  color: var(--text-primary);
}

.seg-btn.active {
  background: var(--bg-selected);
  color: var(--text-primary);
  border-color: var(--accent);
}

.chart-well,
.flow-well {
  position: relative;
  background: transparent;
  border: none;
  border-radius: 0;
  padding: 2px 0;
  overflow: hidden;
}

.stage-svg {
  width: 100%;
  height: 204px;
  display: block;
}

.wans-svg {
  width: 100%;
  height: 224px;
  display: block;
}

.flow-svg {
  width: 100%;
  max-width: 720px;
  height: 236px;
  margin: 0 auto;
  display: block;
}

.insp-speed-svg {
  width: 100%;
  height: 165px;
  display: block;
}

.chart-tooltip {
  position: absolute;
  top: 10px;
  right: 12px;
  background: var(--bg-surface);
  border: 1px solid var(--border-strong);
  border-radius: 7px;
  padding: 6px 10px;
  font-size: 0.73rem;
  font-family: var(--font-mono);
  font-variant-numeric: tabular-nums;
  pointer-events: none;
  box-shadow: var(--shadow-overlay);
  z-index: 10;
  min-width: 160px;
}

.tooltip-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
}

.tooltip-lbl {
  display: inline-flex;
  align-items: center;
  gap: 6px;
}

.chart-legend {
  display: flex;
  align-items: center;
  gap: 12px;
  flex-wrap: wrap;
  font-size: 0.75rem;
}

.legend-item {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  font-family: var(--font-mono);
  font-variant-numeric: tabular-nums;
  color: var(--text-secondary);
}

.legend-item strong {
  color: var(--text-primary);
}

.swatch {
  width: 9px;
  height: 9px;
  border-radius: 2px;
  display: inline-block;
  flex-shrink: 0;
}

/* Flow diagram animation */
@keyframes flowDash {
  from {
)JUMPUP_HTML",
    // Chunk 1 (13480 bytes)
    R"JUMPUP_HTML(    stroke-dashoffset: 24;
  }
  to {
    stroke-dashoffset: 0;
  }
}

.flow-stream-anim {
  stroke-dasharray: 7 5;
  animation: flowDash 1.2s linear infinite;
}

@media (prefers-reduced-motion: reduce) {
  .flow-stream-anim {
    animation: none;
    stroke-dasharray: none;
  }
  * {
    transition-duration: 0.01ms !important;
  }
}

/* WAN Link Rail (Hairline-Divided Right Flank, Non-Card) */
.wan-rail {
  border-left: 1px solid var(--border);
  padding: 4px 0 4px 18px;
  display: flex;
  flex-direction: column;
  gap: 4px;
}

.rail-hdr {
  display: flex;
  align-items: baseline;
  justify-content: space-between;
  gap: 8px;
  padding-bottom: 10px;
  border-bottom: 1px solid var(--border);
}

.wan-rail-list {
  display: flex;
  flex-direction: column;
  gap: 0;
}

.wan-rail-empty {
  color: var(--text-secondary);
  font-size: 0.8rem;
  padding: 10px 4px;
}

.wan-node {
  background: transparent;
  border: none;
  border-bottom: 1px solid var(--border);
  border-radius: 0;
  padding: 11px 4px;
  display: flex;
  flex-direction: column;
  gap: 6px;
  transition: background-color 0.15s ease;
}

.wan-node:last-child {
  border-bottom: none;
}

.wan-node:hover {
  background: var(--bg-hover);
}

.wan-node.wan-node-filtered {
  background: var(--bg-selected);
  border-radius: 4px;
  padding: 11px 8px;
}

.wan-node-top {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 6px;
}

.wan-node-id {
  display: flex;
  align-items: center;
  gap: 7px;
  min-width: 0;
}

.iface-stack {
  display: flex;
  flex-direction: column;
  min-width: 0;
  line-height: 1.24;
}

.iface-friendly {
  font-family: var(--font-sans);
  font-weight: 700;
  font-size: 0.84rem;
  color: var(--text-primary);
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.iface-sub {
  font-family: var(--font-mono);
  font-size: 0.71rem;
  color: var(--text-secondary);
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.wan-node-name {
  font-family: var(--font-sans);
  font-weight: 700;
  font-size: 0.86rem;
  color: var(--text-primary);
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.wan-node-rates {
  display: flex;
  align-items: center;
  justify-content: space-between;
  font-family: var(--font-mono);
  font-variant-numeric: tabular-nums;
  font-size: 0.77rem;
  color: var(--text-primary);
}

.wan-node-stats {
  display: grid;
  grid-template-columns: repeat(3, minmax(0, 1fr));
  gap: 4px;
  font-size: 0.71rem;
  color: var(--text-secondary);
  font-family: var(--font-mono);
  font-variant-numeric: tabular-nums;
}

.wan-node-actions {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 5px;
  padding-top: 2px;
}

.wan-node-actions .btn-group {
  display: flex;
  gap: 4px;
}

/* Integrated Transfer Deck (Open Hairline List) */
.transfer-deck {
  padding-top: 2px;
}

.deck-controls {
  padding: 0 0 12px;
  border-bottom: 1px solid var(--border);
  display: flex;
  flex-direction: column;
  gap: 8px;
}

.status-pills {
  display: flex;
  align-items: center;
  gap: 4px;
  flex-wrap: wrap;
}

.filter-btn {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  padding: 4px 9px;
  border-radius: 6px;
  border: 1px solid transparent;
  background: transparent;
  color: var(--text-secondary);
  font-size: 0.77rem;
  font-weight: 600;
  cursor: pointer;
  transition: background-color 0.15s ease, color 0.15s ease, border-color 0.15s ease;
}

.filter-btn:hover {
  color: var(--text-primary);
  background: var(--bg-hover);
}

.filter-btn.active {
  background: var(--bg-selected);
  color: var(--text-primary);
  border-color: var(--accent);
}

.filter-count {
  font-family: var(--font-mono);
  font-variant-numeric: tabular-nums;
  font-size: 0.71rem;
  padding: 0 5px;
  border-radius: 999px;
  background: var(--bg-well);
  color: var(--text-secondary);
  border: 1px solid var(--border);
}

.deck-subbar {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
  flex-wrap: wrap;
}

.wan-filter-chips {
  display: flex;
  align-items: center;
  gap: 5px;
  flex-wrap: wrap;
}

.wan-filter-btn {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  padding: 3px 9px;
  border-radius: 999px;
  border: 1px solid var(--border);
  background: var(--bg-well);
  color: var(--text-secondary);
  font-family: var(--font-sans);
  font-variant-numeric: tabular-nums;
  font-size: 0.73rem;
  font-weight: 600;
  cursor: pointer;
}

.wan-filter-btn:hover {
  color: var(--text-primary);
  border-color: var(--border-strong);
}

.wan-filter-btn.active {
  background: var(--bg-selected);
  color: var(--text-primary);
  border-color: var(--accent);
}

.bulk-actions {
  display: flex;
  align-items: center;
  gap: 5px;
  flex-wrap: wrap;
}

.v-sep {
  width: 1px;
  height: 18px;
  background: var(--border);
  margin: 0 3px;
}

/* Tables & Progress Bars */
.table-wrap {
  overflow-x: auto;
}

table {
  width: 100%;
  border-collapse: collapse;
  font-size: 0.8rem;
  font-variant-numeric: tabular-nums;
}

th,
td {
  text-align: left;
  padding: 7px 8px;
  border-bottom: 1px solid var(--border);
  vertical-align: middle;
}

.num-cell {
  white-space: nowrap;
}

th {
  color: var(--text-secondary);
  font-size: 0.7rem;
  font-weight: 700;
  text-transform: uppercase;
  letter-spacing: 0.04em;
  white-space: nowrap;
  background: transparent;
  border-bottom: 1px solid var(--border-strong);
}

th.sortable {
  cursor: pointer;
  user-select: none;
}

th.sortable:hover {
  color: var(--text-primary);
}

tbody tr.torrent-row {
  cursor: pointer;
  transition: background-color 0.12s ease;
}

tbody tr.torrent-row:hover {
  background: var(--bg-hover);
}

tbody tr.torrent-row.selected-row {
  background: var(--bg-selected);
}

.torrent-name {
  font-weight: 600;
  color: var(--text-primary);
  word-break: break-word;
}

.torrent-sub {
  font-family: var(--font-mono);
  font-size: 0.71rem;
  color: var(--text-secondary);
  display: flex;
  align-items: center;
  gap: 6px;
  flex-wrap: wrap;
  margin-top: 2px;
}

.empty-cell {
  color: var(--text-secondary);
  padding: 18px 12px;
  text-align: center;
}

.bar-track {
  height: 6px;
  border-radius: 999px;
  background: var(--bg-well);
  overflow: hidden;
  border: 1px solid var(--border);
}

.bar-fill {
  height: 100%;
  border-radius: 999px;
  background: var(--accent);
  transition: width 0.25s ease;
}

.bar-fill-ok {
  background: var(--ok);
}

.bar-fill-warn {
  background: var(--warn);
}

.bar-fill-err {
  background: var(--err);
}

.wan-stack {
  display: flex;
  height: 6px;
  border-radius: 999px;
  overflow: hidden;
  background: var(--bg-well);
  border: 1px solid var(--border);
  min-width: 96px;
  margin-bottom: 4px;
}

.wan-badges {
  display: flex;
  flex-wrap: wrap;
  gap: 3px;
}

.wan-chip {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  font-size: 0.68rem;
  padding: 1px 5px;
  border-radius: 4px;
  font-family: var(--font-mono);
  font-variant-numeric: tabular-nums;
  border: 1px solid var(--border);
  background: var(--bg-well);
  color: var(--text-primary);
  white-space: nowrap;
}

/* Docked Per-Torrent Inspector */
.inspector {
  margin-top: 14px;
  border-top: 2px solid var(--border-strong);
  border-bottom: 1px solid var(--border);
  background: var(--bg-well);
  padding: 14px 16px;
}

.inspector-hdr {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
  padding-bottom: 10px;
  margin-bottom: 10px;
  border-bottom: 1px solid var(--border);
  flex-wrap: wrap;
}

.insp-title-wrap {
  display: flex;
  align-items: baseline;
  gap: 8px;
  flex-wrap: wrap;
}

.insp-controls {
  display: flex;
  align-items: center;
  gap: 8px;
  flex-wrap: wrap;
}

.inspector-tabs {
  display: flex;
  gap: 4px;
  flex-wrap: wrap;
}

.insp-tab-btn {
  background: var(--bg-surface);
  color: var(--text-secondary);
  border: 1px solid var(--border);
  padding: 4px 10px;
  border-radius: 6px;
  font-size: 0.76rem;
  font-weight: 600;
  cursor: pointer;
}

.insp-tab-btn:hover {
  color: var(--text-primary);
}

.insp-tab-btn.active {
  background: var(--bg-selected);
  color: var(--text-primary);
  border-color: var(--accent);
}

.insp-grid {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(210px, 1fr));
  gap: 6px 18px;
}

.insp-kv {
  background: transparent;
  border: none;
  border-bottom: 1px solid var(--border);
  border-radius: 0;
  padding: 7px 2px;
}

.insp-kv span {
  display: block;
  font-size: 0.7rem;
  color: var(--text-secondary);
  margin-bottom: 2px;
}

.insp-kv strong {
  font-family: var(--font-mono);
  font-variant-numeric: tabular-nums;
  word-break: break-all;
}

.insp-note {
  margin: 8px 0 0;
  font-size: 0.78rem;
  color: var(--text-secondary);
}

.insp-speed-hdr {
  display: flex;
  gap: 16px;
  flex-wrap: wrap;
  font-size: 0.78rem;
  color: var(--text-secondary);
  margin-bottom: 8px;
}

.insp-speed-hdr strong {
  color: var(--text-primary);
}

/* Secondary Panels (Open Editorial Sections, Non-Card) */
.surface-block {
  border-bottom: 1px solid var(--border);
  padding: 0 0 22px;
  margin-bottom: 22px;
}

.surface-block:last-child {
  border-bottom: none;
  padding-bottom: 0;
  margin-bottom: 0;
}

.section-hdr {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  margin: 18px 0 12px;
  flex-wrap: wrap;
}

.block-title {
  margin: 0 0 10px;
  font-size: 0.92rem;
  font-weight: 700;
}

.toolbar-group {
  display: flex;
  align-items: center;
  gap: 6px;
  flex-wrap: wrap;
}

/* WAN Interfaces Matrix & Expandable 3-Column Drawer */
.wans-matrix {
  border-top: 1px solid var(--border-strong);
  border-bottom: 1px solid var(--border);
}

.wan-matrix-item {
  border-bottom: 1px solid var(--border);
}

.wan-matrix-item:last-child {
  border-bottom: none;
}

.wan-matrix-row {
  display: grid;
  grid-template-columns: 28px minmax(145px, 1.2fr) minmax(108px, auto) 118px 88px 88px 106px 58px 50px 64px 86px 120px 78px;
  align-items: center;
  gap: 10px;
  padding: 10px 12px;
  font-size: 0.8rem;
  transition: background-color 0.12s ease;
}

.wan-matrix-row > * {
  min-width: 0;
}

.wan-matrix-row .pill {
  max-width: 100%;
  overflow: hidden;
  text-overflow: ellipsis;
}

.wan-matrix-row:hover {
  background: var(--bg-hover);
}

.wan-matrix-hdr {
  background: transparent;
  color: var(--text-secondary);
  font-size: 0.7rem;
  font-weight: 700;
  text-transform: uppercase;
  letter-spacing: 0.04em;
  border-bottom: 1px solid var(--border-strong);
}

.wan-matrix-hdr:hover {
  background: transparent;
}

.wan-expand-btn {
  width: 24px;
  height: 24px;
  display: inline-flex;
  align-items: center;
  justify-content: center;
  border: 1px solid var(--border);
  border-radius: 5px;
  background: var(--bg-well);
  color: var(--text-secondary);
  cursor: pointer;
}

.wan-expand-btn:hover {
  color: var(--text-primary);
  border-color: var(--border-strong);
}

.spark-svg {
  width: 120px;
  height: 28px;
  display: block;
}

.wan-drawer {
  background: var(--bg-well);
  border-top: 1px solid var(--border);
  padding: 14px 16px;
}

.wan-drawer-cols {
  display: grid;
  grid-template-columns: repeat(3, minmax(0, 1fr));
  gap: 18px;
}

.drawer-col h4 {
  margin: 0 0 8px;
  font-size: 0.72rem;
  font-weight: 700;
  text-transform: uppercase;
  letter-spacing: 0.05em;
  color: var(--text-secondary);
}

.kv-table {
  display: flex;
  flex-direction: column;
  gap: 5px;
}

.kv-line {
  display: flex;
  justify-content: space-between;
  gap: 12px;
  font-size: 0.78rem;
}

.kv-line span {
  color: var(--text-secondary);
}

.kv-line strong {
  font-family: var(--font-mono);
  font-variant-numeric: tabular-nums;
  text-align: right;
  word-break: break-all;
}

.quota-box {
  margin-top: 8px;
}

.quota-hdr {
  display: flex;
  justify-content: space-between;
  font-size: 0.74rem;
  color: var(--text-secondary);
  margin-bottom: 4px;
}

.policy-form {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 9px 10px;
  align-items: end;
}

/* Diagnostics Strip */
.diag-hud-strip {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  background: var(--bg-well);
  border-top: 1px solid var(--border);
  border-left: 1px solid var(--border);
  margin-bottom: 20px;
}

.diag-cell {
  padding: 11px 14px;
  border-right: 1px solid var(--border);
  border-bottom: 1px solid var(--border);
  display: flex;
  flex-direction: column;
  gap: 3px;
  min-width: 0;
}

/* Forms */
.form-grid {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(175px, 1fr));
  gap: 12px;
}

.mptcp-grid {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(170px, 1fr));
  gap: 12px;
  align-items: end;
}

.field {
  display: flex;
  flex-direction: column;
  gap: 4px;
  font-size: 0.75rem;
  color: var(--text-secondary);
}

.field-row {
  display: flex;
  align-items: center;
  gap: 7px;
  font-size: 0.81rem;
  color: var(--text-primary);
  cursor: pointer;
}

input[type="text"],
input[type="password"],
input[type="number"],
select {
  background: var(--bg-well);
  color: var(--text-primary);
  border: 1px solid var(--border);
  border-radius: 6px;
  padding: 6px 9px;
  font-family: var(--font-sans);
  font-size: 0.82rem;
  width: 100%;
}

input::placeholder {
  color: var(--text-secondary);
  opacity: 0.9;
}

input[type="text"]:focus,
input[type="password"]:focus,
)JUMPUP_HTML",
    // Chunk 2 (13430 bytes)
    R"JUMPUP_HTML(input[type="number"]:focus,
select:focus {
  border-color: var(--accent);
  outline: 2px solid var(--accent);
  outline-offset: -1px;
}

/* Modals & Toasts */
.modal-backdrop {
  position: fixed;
  inset: 0;
  z-index: 80;
  background: var(--scrim);
  display: flex;
  align-items: center;
  justify-content: center;
  padding: 16px;
}

.modal-card {
  width: 100%;
  max-width: 560px;
  background: var(--bg-surface);
  border: 1px solid var(--border-strong);
  border-radius: 10px;
  padding: 18px;
  box-shadow: var(--shadow-overlay);
  max-height: 90vh;
  overflow-y: auto;
}

.modal-card-wide {
  max-width: 680px;
}

.onb-steps {
  display: flex;
  align-items: center;
  gap: 6px;
  flex-wrap: wrap;
}

.onb-wan-list {
  display: flex;
  flex-direction: column;
  gap: 8px;
  max-height: 320px;
  overflow-y: auto;
}

.onb-wan-item {
  border: 1px solid var(--border);
  background: var(--bg-well);
  border-radius: 8px;
  padding: 10px 12px;
  display: flex;
  flex-direction: column;
  gap: 8px;
}

.onb-wan-top {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
  flex-wrap: wrap;
}

.onb-wan-controls {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  flex-wrap: wrap;
}

.onb-cap-wrap {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  font-size: 0.78rem;
  color: var(--text-secondary);
}

.onb-cap-wrap input[type="number"] {
  width: 105px;
}

.onb-summary {
  border: 1px solid var(--border);
  background: var(--bg-well);
  border-radius: 8px;
  padding: 12px 14px;
  display: flex;
  flex-direction: column;
  gap: 6px;
}

.onb-summary-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  font-size: 0.82rem;
  border-bottom: 1px solid var(--border);
  padding-bottom: 5px;
}

.onb-summary-row:last-child {
  border-bottom: none;
  padding-bottom: 0;
}

.auth-or-sep {
  display: flex;
  align-items: center;
  gap: 10px;
  margin: 10px 0;
  color: var(--text-secondary);
  font-size: 0.75rem;
}

.auth-or-sep::before,
.auth-or-sep::after {
  content: "";
  flex: 1;
  height: 1px;
  background: var(--border);
}

.auth-error {
  margin-top: 6px;
  padding: 8px 10px;
  border-radius: 6px;
  background: var(--err-soft);
  border: 1px solid var(--err);
  color: var(--text-primary);
  font-size: 0.8rem;
}

.modal-hdr {
  display: flex;
  align-items: center;
  justify-content: space-between;
  margin-bottom: 14px;
  padding-bottom: 10px;
  border-bottom: 1px solid var(--border);
}

.modal-hdr h3 {
  margin: 0;
  font-size: 1rem;
  font-weight: 700;
}

.modal-actions {
  display: flex;
  justify-content: flex-end;
  gap: 8px;
  margin-top: 16px;
  flex-wrap: wrap;
}

.drop-zone {
  margin-top: 10px;
  padding: 14px;
  border: 1px dashed var(--border-strong);
  border-radius: 8px;
  text-align: center;
  background: var(--bg-well);
  color: var(--text-secondary);
  font-size: 0.81rem;
}

.drop-zone.drag-over {
  border-color: var(--accent);
  background: var(--accent-soft);
  color: var(--text-primary);
}

.modal-backdrop-top {
  z-index: 90;
}

.input-with-btn {
  display: flex;
  align-items: stretch;
  gap: 6px;
}

.input-with-btn input {
  flex: 1 1 auto;
  min-width: 0;
}

.input-with-btn .btn {
  flex-shrink: 0;
  white-space: nowrap;
}

.dir-picker-toolbar {
  display: flex;
  align-items: center;
  gap: 8px;
  margin-bottom: 10px;
  flex-wrap: wrap;
}

.dir-breadcrumbs {
  flex: 1 1 260px;
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 3px;
  padding: 5px 8px;
  border: 1px solid var(--border);
  border-radius: 6px;
  background: var(--bg-well);
  min-height: 32px;
  font-family: var(--font-mono);
  font-size: 0.76rem;
}

.dir-crumb-btn {
  border: none;
  background: transparent;
  color: var(--accent);
  cursor: pointer;
  padding: 1px 4px;
  border-radius: 4px;
  font-family: inherit;
  font-size: inherit;
}

.dir-crumb-btn:hover {
  background: var(--bg-hover);
}

.dir-crumb-sep {
  color: var(--text-secondary);
}

.dir-picker-layout {
  display: grid;
  grid-template-columns: 175px 1fr;
  gap: 10px;
  margin-bottom: 10px;
}

.dir-shortcuts-pane,
.dir-entries-pane {
  border: 1px solid var(--border);
  border-radius: 8px;
  background: var(--bg-well);
  display: flex;
  flex-direction: column;
  min-height: 240px;
  max-height: 280px;
  overflow: hidden;
}

.dir-pane-hdr {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 6px;
  padding: 6px 10px;
  border-bottom: 1px solid var(--border);
  font-size: 0.72rem;
  font-weight: 600;
  text-transform: uppercase;
  letter-spacing: 0.04em;
  color: var(--text-secondary);
  background: var(--bg-surface);
}

.dir-shortcuts-list,
.dir-entries-list {
  flex: 1 1 auto;
  overflow-y: auto;
  padding: 4px;
  display: flex;
  flex-direction: column;
  gap: 2px;
}

.dir-item-btn {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  width: 100%;
  text-align: left;
  padding: 6px 8px;
  border: 1px solid transparent;
  border-radius: 6px;
  background: transparent;
  color: var(--text-primary);
  cursor: pointer;
  font-family: var(--font-sans);
  font-size: 0.81rem;
}

.dir-item-btn:hover {
  background: var(--bg-hover);
  border-color: var(--border);
}

.dir-item-btn.active {
  background: var(--bg-selected);
  border-color: var(--accent);
}

.dir-item-label {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  min-width: 0;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.dir-mkdir-row {
  display: flex;
  align-items: center;
  gap: 8px;
  margin-bottom: 12px;
}

.dir-mkdir-row input {
  flex: 1 1 auto;
  min-width: 0;
}

.dir-picker-footer {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
  flex-wrap: wrap;
  padding-top: 10px;
  border-top: 1px solid var(--border);
}

.dir-selected-bar {
  display: flex;
  align-items: center;
  gap: 6px;
  flex: 1 1 240px;
  min-width: 0;
}

.toast-box {
  position: fixed;
  right: 14px;
  bottom: 14px;
  z-index: 95;
  display: flex;
  flex-direction: column;
  gap: 6px;
  max-width: 340px;
}

.toast {
  padding: 8px 12px;
  border-radius: 8px;
  border: 1px solid var(--border-strong);
  background: var(--bg-surface);
  color: var(--text-primary);
  box-shadow: var(--shadow-overlay);
  font-size: 0.8rem;
}

.toast-success {
  border-color: var(--ok);
}

.toast-error {
  border-color: var(--err);
}

.toast-warn {
  border-color: var(--warn);
}

/* Responsive Breakpoints */
@media (max-width: 1360px) {
  .wans-matrix {
    overflow-x: auto;
  }
  .wan-matrix-item,
  .wan-matrix-hdr {
    min-width: 1290px;
  }
}

@media (max-width: 1199px) {
  .mc-grid {
    grid-template-columns: 1fr;
  }
  .wan-rail {
    border-left: none;
    border-top: 1px solid var(--border);
    padding: 14px 0 0;
  }
  .wan-rail-list {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(255px, 1fr));
    gap: 10px 18px;
  }
  .hud-strip {
    grid-template-columns: repeat(3, minmax(0, 1fr));
  }
  .hud-cell {
    border-bottom: 1px solid var(--border);
  }
}

@media (max-width: 960px) {
  .telemetry-stage {
    grid-template-columns: 1fr;
  }
  .stage-chart-pane {
    padding: 6px 0;
  }
  .wan-drawer-cols {
    grid-template-columns: 1fr;
  }
  .diag-hud-strip {
    grid-template-columns: repeat(2, minmax(0, 1fr));
  }
}

@media (max-width: 767px) {
  .workspace {
    padding: 10px 12px 32px;
  }
  .cmd-bar-main {
    padding: 8px 12px;
  }
  .hud-strip {
    grid-template-columns: repeat(2, minmax(0, 1fr));
  }
  .search-input {
    width: 170px;
  }
  .diag-hud-strip {
    grid-template-columns: 1fr;
  }
  .modal-card {
    max-width: calc(100vw - 24px);
    padding: 14px;
  }
}
</style>
</head>
<body>
<header class="cmd-bar">
  <div class="cmd-bar-main">
    <div class="cmd-brand">
      <svg class="brand-mark" width="28" height="28" viewBox="0 0 28 28" fill="none" stroke="currentColor" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
        <path d="M4 20L14 14L24 20" opacity="0.55"></path>
        <path d="M4 14L14 9L24 14" opacity="0.8"></path>
        <path d="M14 4V24"></path>
        <path d="M9.5 8.5L14 4L18.5 8.5"></path>
        <circle cx="4" cy="20" r="1.5" fill="currentColor" stroke="none"></circle>
        <circle cx="24" cy="20" r="1.5" fill="currentColor" stroke="none"></circle>
        <circle cx="14" cy="24" r="1.5" fill="currentColor" stroke="none"></circle>
      </svg>
      <h1 class="brand-title">JumpUp</h1>
      <span id="ws-badge" class="pill pill-warn"><span class="dot"></span><span id="ws-status-text">Connecting…</span></span>
    </div>

    <nav class="cmd-nav" aria-label="Dashboard sections">
      <button id="tab-btn-torrents" type="button" class="tab-btn active" data-tab="torrents">Downloads</button>
      <button id="tab-btn-wans" type="button" class="tab-btn" data-tab="wans">Connections</button>
      <button id="tab-btn-settings" type="button" class="tab-btn" data-tab="settings">Settings</button>
      <button id="tab-btn-alerts" type="button" class="tab-btn" data-tab="alerts">Log <span id="alerts-count" class="nav-badge">0</span></button>
      <button id="tab-btn-diag" type="button" class="tab-btn" data-tab="diagnostics">Diagnostics</button>
    </nav>

    <div class="cmd-actions">
      <div class="search-box">
        <svg class="ico" width="14" height="14" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
          <circle cx="7" cy="7" r="4.75"></circle>
          <path d="M10.5 10.5L14 14"></path>
        </svg>
        <input id="filter-query" name="filter_query" class="search-input" type="text" placeholder="Search by name or hash (/)" aria-label="Filter items" autocomplete="off">
      </div>
      <button id="btn-open-new-modal" type="button" class="btn btn-primary btn-sm">+ New Torrent</button>
      <button id="btn-open-settings-modal" type="button" class="btn btn-sm">BT Settings</button>
      <button id="btn-refresh-now" type="button" class="btn btn-sm" aria-label="Refresh telemetry">Refresh</button>
      <button id="btn-theme-toggle" type="button" class="btn btn-sm" aria-label="Toggle color theme">Light Theme</button>
      <button id="btn-auth-logout" type="button" class="btn btn-sm hidden">Sign Out</button>
    </div>
  </div>

  <div class="hud-strip" aria-label="Live global telemetry">
    <div class="hud-cell">
      <div class="hud-lbl">Download</div>
      <div class="hud-row">
        <strong id="kpi-dl-rate" class="hud-val hud-val-dl">0 B/s</strong>
      </div>
      <div class="hud-sub-row">
        <span id="kpi-rx-total" class="hud-meta">Rx: 0 B</span>
        <button id="btn-dl-cap-pill" type="button" class="pill pill-btn">DL Cap: Unlimited</button>
      </div>
    </div>
    <div class="hud-cell">
      <div class="hud-lbl">Upload</div>
      <div class="hud-row">
        <strong id="kpi-ul-rate" class="hud-val hud-val-ul">0 B/s</strong>
      </div>
      <div class="hud-sub-row">
        <span id="kpi-tx-total" class="hud-meta">Tx: 0 B</span>
        <button id="btn-ul-cap-pill" type="button" class="pill pill-btn">UL Cap: Unlimited</button>
      </div>
    </div>
    <div class="hud-cell">
      <div class="hud-lbl">Active Items</div>
      <div class="hud-row">
        <strong id="kpi-torrents" class="hud-val">0 / 0</strong>
      </div>
      <div class="hud-meta">Running / Total</div>
    </div>
    <div class="hud-cell">
      <div class="hud-lbl">Swarm Peers</div>
      <div class="hud-row">
        <strong id="kpi-peers" class="hud-val">0</strong>
      </div>
      <div id="kpi-wans-summary" class="hud-meta">0 / 0 connections online</div>
    </div>
    <div class="hud-cell">
      <div class="hud-lbl">Verified Data</div>
      <div class="hud-row">
        <strong id="kpi-verified" class="hud-val">0 B</strong>
      </div>
      <div class="hud-meta">Integrity checked</div>
    </div>
    <div class="hud-cell">
      <div class="hud-lbl">Free Disk Space</div>
      <div class="hud-row">
        <strong id="kpi-disk-free" class="hud-val">--</strong>
      </div>
      <div id="kpi-disk-sub" class="hud-meta">Download folder</div>
    </div>
  </div>
</header>

<main class="workspace">
  <div id="all-down-banner" class="banner banner-danger hidden" role="alert">
    <div class="banner-body">
      <span class="pill pill-err">PAUSED</span>
      <span id="all-down-msg">All WAN interfaces are disabled or offline</span>
    </div>
  </div>

  <div id="disk-banner" class="banner banner-warn hidden" role="alert">
    <div class="banner-body">
      <span id="disk-banner-pill" class="pill pill-warn">LOW DISK</span>
      <span id="disk-banner-msg">Low disk space on download directory.</span>
    </div>
    <button id="btn-disk-banner-settings" type="button" class="btn btn-sm">Settings</button>
  </div>

  <div id="offline-banner" class="banner banner-offline hidden" role="status">
    <div class="banner-body">
      <span class="pill">OFFLINE</span>
      <span id="offline-msg">Unable to reach JumpUp daemon telemetry API.</span>
    </div>
    <button id="btn-offline-retry" type="button" class="btn btn-primary btn-sm">Retry</button>
  </div>

  <section id="panel-torrents">
    <div class="mc-grid">
      <div class="mc-main">
)JUMPUP_HTML",
    // Chunk 3 (13437 bytes)
    R"JUMPUP_HTML(        <section class="telemetry-stage" aria-label="Live throughput telemetry">
          <div class="stage-chart-pane">
            <div class="pane-hdr">
              <div class="pane-title-group">
                <h2>Combined Throughput</h2>
                <span class="pane-sub">Rolling 60s</span>
              </div>
              <div class="pane-controls">
                <div class="seg-group" role="group" aria-label="Chart direction">
                  <button id="mc-mode-dl" type="button" class="seg-btn active">Download</button>
                  <button id="mc-mode-ul" type="button" class="seg-btn">Upload</button>
                </div>
                <span class="pane-stat">Total <strong id="mc-chart-total" class="mono">0 B/s</strong></span>
                <span class="pane-stat">Peak <strong id="mc-chart-peak" class="mono">0 B/s</strong></span>
              </div>
            </div>
            <div class="chart-well">
              <svg id="mc-chart-svg" class="stage-svg" viewBox="0 0 680 210" preserveAspectRatio="none" role="img" aria-label="Live combined stacked throughput chart">
                <line x1="64" y1="16" x2="668" y2="16" stroke="var(--border)" stroke-dasharray="3 3"></line>
                <line x1="64" y1="98" x2="668" y2="98" stroke="var(--border)" stroke-dasharray="3 3"></line>
                <line x1="64" y1="180" x2="668" y2="180" stroke="var(--border)"></line>
                <text id="mc-y-max" x="4" y="20" fill="var(--text-secondary)" font-size="11">1 MiB/s</text>
                <text id="mc-y-mid" x="4" y="102" fill="var(--text-secondary)" font-size="11">512 KiB/s</text>
                <text x="4" y="183" fill="var(--text-secondary)" font-size="11">0 B/s</text>
                <text x="64" y="200" fill="var(--text-secondary)" font-size="11">-60s</text>
                <text x="358" y="200" fill="var(--text-secondary)" font-size="11">-30s</text>
                <text x="646" y="200" fill="var(--text-secondary)" font-size="11">now</text>
                <g id="mc-stacked-layers"></g>
                <polyline id="mc-total-line" fill="none" stroke="var(--text-primary)" stroke-width="1.6" stroke-opacity="0.7" points=""></polyline>
                <line id="mc-crosshair" x1="0" y1="16" x2="0" y2="180" stroke="var(--text-secondary)" stroke-width="1" stroke-dasharray="3 3" class="hidden"></line>
                <rect id="mc-hover-overlay" x="64" y="12" width="604" height="170" fill="transparent" style="cursor:crosshair;"></rect>
              </svg>
              <div id="mc-chart-tooltip" class="chart-tooltip hidden"></div>
            </div>
            <div id="mc-chart-legend" class="chart-legend"></div>
          </div>
        </section>

        <section class="transfer-deck" aria-label="Torrent transfers">
          <div class="deck-controls">
            <div class="status-pills" role="group" aria-label="Status filters">
              <button id="flt-all" type="button" class="filter-btn active" data-filter="all"><span>All</span><span id="cnt-all" class="filter-count">0</span></button>
              <button id="flt-downloading" type="button" class="filter-btn" data-filter="downloading"><span>Downloading</span><span id="cnt-downloading" class="filter-count">0</span></button>
              <button id="flt-seeding" type="button" class="filter-btn" data-filter="seeding"><span>Seeding</span><span id="cnt-seeding" class="filter-count">0</span></button>
              <button id="flt-completed" type="button" class="filter-btn" data-filter="completed"><span>Completed</span><span id="cnt-completed" class="filter-count">0</span></button>
              <button id="flt-paused" type="button" class="filter-btn" data-filter="paused"><span>Paused</span><span id="cnt-paused" class="filter-count">0</span></button>
              <button id="flt-checking" type="button" class="filter-btn" data-filter="checking"><span>Checking</span><span id="cnt-checking" class="filter-count">0</span></button>
              <button id="flt-active" type="button" class="filter-btn" data-filter="active"><span>Active</span><span id="cnt-active" class="filter-count">0</span></button>
              <button id="flt-inactive" type="button" class="filter-btn" data-filter="inactive"><span>Inactive</span><span id="cnt-inactive" class="filter-count">0</span></button>
              <button id="flt-hash_failures" type="button" class="filter-btn" data-filter="hash_failures"><span>Hash failures</span><span id="cnt-hash_failures" class="filter-count">0</span></button>
              <button id="flt-errored" type="button" class="filter-btn" data-filter="errored"><span>Errored</span><span id="cnt-errored" class="filter-count">0</span></button>
            </div>

            <div class="deck-subbar">
              <div id="wan-filter-chips" class="wan-filter-chips" aria-label="Filter transfers by connection"></div>
              <div class="bulk-actions">
                <span id="selection-count" class="hud-meta hidden">0 selected</span>
                <button id="btn-bulk-resume" type="button" class="btn btn-sm">Resume Selected</button>
                <button id="btn-bulk-pause" type="button" class="btn btn-sm">Pause Selected</button>
                <button id="btn-bulk-remove" type="button" class="btn btn-sm btn-danger">Remove Selected</button>
                <span class="v-sep" aria-hidden="true"></span>
                <button id="btn-resume-all" type="button" class="btn btn-sm btn-success">Resume All</button>
                <button id="btn-pause-all" type="button" class="btn btn-sm">Pause All</button>
              </div>
            </div>
          </div>

          <div class="table-wrap">
            <table>
              <thead>
                <tr>
                  <th style="width:32px;"><input id="chk-select-all" type="checkbox" aria-label="Select all rows"></th>
                  <th class="sortable" data-sort="name">Name <span id="sort-name"></span></th>
                  <th class="sortable" data-sort="size">Size <span id="sort-size"></span></th>
                  <th class="sortable" data-sort="progress">Progress <span id="sort-progress"></span></th>
                  <th class="sortable" data-sort="state">Status <span id="sort-state"></span></th>
                  <th class="sortable" data-sort="peers">Peers <span id="sort-peers"></span></th>
                  <th class="sortable" data-sort="dl">Down Speed <span id="sort-dl"></span></th>
                  <th class="sortable" data-sort="ul">Up Speed <span id="sort-ul"></span></th>
                  <th class="sortable" data-sort="eta">ETA <span id="sort-eta"></span></th>
                  <th>Connections</th>
                  <th>Actions</th>
                </tr>
              </thead>
              <tbody id="torrents-tbody">
                <tr><td colspan="11" class="empty-cell">No active items. Click "+ New Torrent" to start.</td></tr>
              </tbody>
            </table>
          </div>

          <section id="torrent-inspector" class="inspector hidden" aria-label="Torrent details">
            <div class="inspector-hdr">
              <div class="insp-title-wrap">
                <strong id="insp-title">Select an item</strong>
                <span id="insp-subtitle" class="mono muted-text"></span>
              </div>
              <div class="insp-controls">
                <div class="inspector-tabs">
                  <button id="insp-btn-general" type="button" class="insp-tab-btn active" data-insp="general">General</button>
                  <button id="insp-btn-wan_peers" type="button" class="insp-tab-btn" data-insp="wan_peers">Connection Split</button>
                  <button id="insp-btn-speed" type="button" class="insp-tab-btn" data-insp="speed">Speed</button>
                  <button id="insp-btn-trackers" type="button" class="insp-tab-btn" data-insp="trackers">Trackers</button>
                  <button id="insp-btn-peers" type="button" class="insp-tab-btn" data-insp="peers">Peers</button>
                  <button id="insp-btn-content" type="button" class="insp-tab-btn" data-insp="content">Content</button>
                </div>
                <button id="btn-insp-refresh" type="button" class="btn btn-sm">Refresh</button>
                <button id="btn-insp-close" type="button" class="btn btn-sm">Close</button>
              </div>
            </div>

            <div id="insp-pane-general"></div>

            <div id="insp-pane-wan_peers" class="hidden table-wrap">
              <table>
                <thead>
                  <tr><th>Connection</th><th>Type</th><th>State</th><th>Peers</th><th>Share of this torrent</th><th>Link down</th><th>Link up</th></tr>
                </thead>
                <tbody id="insp-wan-peers-tbody"></tbody>
              </table>
              <p class="insp-note">Peer counts come from the engine; link rates reflect the whole connection, including other downloads and background traffic.</p>
            </div>

            <div id="insp-pane-speed" class="hidden">
              <div class="insp-speed-hdr">
                <span>Download: <strong id="insp-speed-dl-cur" class="mono">0 B/s</strong> (Peak <strong id="insp-speed-dl-peak" class="mono">0 B/s</strong>)</span>
                <span>Upload: <strong id="insp-speed-ul-cur" class="mono">0 B/s</strong> (Peak <strong id="insp-speed-ul-peak" class="mono">0 B/s</strong>)</span>
                <span>Avg DL: <strong id="insp-speed-dl-avg" class="mono">0 B/s</strong></span>
              </div>
              <div class="chart-well">
                <svg id="insp-speed-svg" class="insp-speed-svg" viewBox="0 0 680 165" preserveAspectRatio="none" role="img" aria-label="Per-torrent speed history chart">
                  <line x1="60" y1="14" x2="668" y2="14" stroke="var(--border)" stroke-dasharray="3 3"></line>
                  <line x1="60" y1="78" x2="668" y2="78" stroke="var(--border)" stroke-dasharray="3 3"></line>
                  <line x1="60" y1="142" x2="668" y2="142" stroke="var(--border)"></line>
                  <text id="insp-speed-ymax" x="4" y="18" fill="var(--text-secondary)" font-size="11">1 KiB/s</text>
                  <text id="insp-speed-ymid" x="4" y="82" fill="var(--text-secondary)" font-size="11">512 B/s</text>
                  <text x="4" y="145" fill="var(--text-secondary)" font-size="11">0 B/s</text>
                  <text x="60" y="159" fill="var(--text-secondary)" font-size="11">-60s</text>
                  <text x="358" y="159" fill="var(--text-secondary)" font-size="11">-30s</text>
                  <text x="646" y="159" fill="var(--text-secondary)" font-size="11">now</text>
                  <polygon id="insp-speed-dl-area" fill="var(--bg-hover)" points=""></polygon>
                  <polyline id="insp-speed-dl-line" fill="none" stroke="var(--text-primary)" stroke-width="1.8" points=""></polyline>
                  <polyline id="insp-speed-ul-line" fill="none" stroke="var(--ok)" stroke-width="1.6" points=""></polyline>
                </svg>
              </div>
            </div>

            <div id="insp-pane-trackers" class="hidden table-wrap">
              <table>
                <thead><tr><th>URL</th><th>Tier</th><th>Status</th><th>Peers</th><th>Next Announce</th><th>Message</th></tr></thead>
                <tbody id="insp-trackers-tbody"></tbody>
              </table>
            </div>

            <div id="insp-pane-peers" class="hidden table-wrap">
              <table>
                <thead><tr><th>Remote</th><th>Local</th><th>Connection</th><th>Proto</th><th>Client</th><th>Flags</th><th>DL</th><th>UL</th><th>Progress</th></tr></thead>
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
        </section>
      </div>

      <aside id="wan-rail" class="wan-rail" aria-label="Connections telemetry rail">
        <div class="rail-hdr">
          <h2>Connections</h2>
          <span id="rail-summary" class="pane-sub">0 online</span>
        </div>
        <div id="wan-rail-list" class="wan-rail-list">
          <div class="wan-rail-empty">Discovering connections...</div>
        </div>
      </aside>
    </div>
  </section>

  <section id="panel-wans" class="hidden">
    <div class="surface-block">
      <div class="pane-hdr">
        <div class="pane-title-group">
          <h2>Throughput by Connection</h2>
          <div class="seg-group" role="group" aria-label="Connection chart direction">
            <button id="wans-mode-dl" type="button" class="seg-btn active">Download</button>
            <button id="wans-mode-ul" type="button" class="seg-btn">Upload</button>
          </div>
          <span class="pane-stat">Total <strong id="wans-chart-total" class="mono">0 B/s</strong></span>
        </div>
        <span class="pane-sub">Combined connection speed over the last 2 minutes.</span>
      </div>
      <div class="chart-well">
        <svg id="wans-chart-svg" class="wans-svg" viewBox="0 0 960 220" preserveAspectRatio="none" role="img" aria-label="Throughput by connection stacked chart">
)JUMPUP_HTML",
    // Chunk 4 (13456 bytes)
    R"JUMPUP_HTML(          <line x1="68" y1="16" x2="946" y2="16" stroke="var(--border)" stroke-dasharray="3 3"></line>
          <line x1="68" y1="102" x2="946" y2="102" stroke="var(--border)" stroke-dasharray="3 3"></line>
          <line x1="68" y1="188" x2="946" y2="188" stroke="var(--border)"></line>
          <text id="wans-y-max" x="4" y="20" fill="var(--text-secondary)" font-size="11">1 MiB/s</text>
          <text id="wans-y-mid" x="4" y="106" fill="var(--text-secondary)" font-size="11">512 KiB/s</text>
          <text x="4" y="191" fill="var(--text-secondary)" font-size="11">0 B/s</text>
          <text x="68" y="209" fill="var(--text-secondary)" font-size="11">-2 min</text>
          <text x="500" y="209" fill="var(--text-secondary)" font-size="11">-1 min</text>
          <text x="922" y="209" fill="var(--text-secondary)" font-size="11">now</text>
          <g id="wans-stacked-layers"></g>
          <polyline id="wans-total-line" fill="none" stroke="var(--text-primary)" stroke-width="1.6" stroke-opacity="0.7" points=""></polyline>
          <line id="wans-crosshair" x1="0" y1="16" x2="0" y2="188" stroke="var(--text-secondary)" stroke-width="1" stroke-dasharray="3 3" class="hidden"></line>
          <rect id="wans-hover-overlay" x="68" y="12" width="878" height="178" fill="transparent" style="cursor:crosshair;"></rect>
        </svg>
        <div id="wans-chart-tooltip" class="chart-tooltip hidden"></div>
      </div>
      <div id="wans-chart-legend" class="chart-legend"></div>
    </div>

    <section id="flow-section" class="surface-block" aria-label="Live traffic flow">
      <div class="pane-hdr">
        <div class="pane-title-group">
          <h2>Live Traffic Flow</h2>
          <span id="flow-summary" class="pane-sub">Swarm → Active Connections → JumpUp</span>
        </div>
        <button id="btn-toggle-flow" type="button" class="btn btn-sm" aria-expanded="true" aria-controls="flow-collapsible">Hide</button>
      </div>
      <div id="flow-collapsible" class="flow-well">
        <svg id="flow-svg" class="flow-svg" viewBox="0 0 500 246" role="img" aria-label="Live multi-connection traffic flow"></svg>
      </div>
    </section>

    <div class="section-hdr">
      <h2>Connections</h2>
      <div class="toolbar-group">
        <span id="iface-summary" class="pane-sub">0 online</span>
        <button id="btn-toggle-inactive-wans" type="button" class="btn btn-sm hidden">Show inactive</button>
      </div>
    </div>
    <div id="interfaces-grid" class="wans-matrix">
      <div class="empty-cell">Loading connections...</div>
    </div>
  </section>

  <section id="panel-settings" class="hidden">
    <div class="surface-block">
      <div class="section-hdr" style="margin-top:0;">
        <div class="pane-title-group">
          <h2>Optional Single-Stream Bonding (MPTCP / VPS)</h2>
          <span id="mptcp-optional-badge" class="pill pill-info">Optional Advanced Feature</span>
        </div>
        <span id="mptcp-status-pill" class="pill">Checking...</span>
      </div>
      <p id="mptcp-optional-note" class="pane-sub" style="margin:0 0 12px;">
        Standard Multi-WAN torrenting works out of the box using direct Policy-Based Routing without MPTCP or a remote VPS. MPTCP tunnel mode is disabled by default and is only needed for advanced single-seeder bonding or strict CGNAT port-forwarding.
      </p>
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
        <div style="display:flex;align-items:end;">
          <button id="btn-save-mptcp" type="button" class="btn btn-primary">Save MPTCP</button>
        </div>
      </form>
    </div>

    <div class="surface-block">
      <div class="section-hdr" style="margin-top:0;">
        <h2>Global BitTorrent &amp; Speed Limit Settings</h2>
      </div>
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
          <div class="input-with-btn">
            <input id="tab-save-dir" type="text" value="" placeholder="~/Downloads">
            <button id="btn-browse-tab-save-dir" type="button" class="btn btn-sm">Browse…</button>
          </div>
        </div>
        <div class="field">
          <label for="tab-disk-warn-mib">Low Disk Warning (MiB, 0=off)</label>
          <input id="tab-disk-warn-mib" type="number" min="0" value="1024">
        </div>
        <label class="field-row"><input id="tab-enable-tcp" type="checkbox" checked> Enable TCP</label>
        <label class="field-row"><input id="tab-enable-utp" type="checkbox" checked> Enable uTP</label>
        <label class="field-row"><input id="tab-enable-dht" type="checkbox" checked> Enable DHT</label>
        <label class="field-row"><input id="tab-enable-pex" type="checkbox" checked> Enable PEX</label>
        <label class="field-row"><input id="tab-enable-lsd" type="checkbox"> Enable LSD</label>
        <label class="field-row"><input id="tab-enable-upnp" type="checkbox"> Enable UPnP</label>
        <label class="field-row"><input id="tab-enable-natpmp" type="checkbox"> Enable NAT-PMP</label>
        <label class="field-row"><input id="tab-enable-notifications" type="checkbox" checked> Desktop Notifications</label>
        <label class="field-row"><input id="tab-pause-on-disk-full" type="checkbox" checked> Pause on Disk Full</label>
        <label class="field-row"><input id="tab-enable-tray" type="checkbox" checked> System Tray Icon</label>
        <div style="display:flex;align-items:end;">
          <button id="btn-save-tab-settings" type="button" class="btn btn-primary">Save Settings</button>
        </div>
      </form>
    </div>

    <div class="surface-block">
      <div class="section-hdr" style="margin-top:0;">
        <div>
          <h2>Setup &amp; Daemon Control</h2>
          <p class="pane-sub" style="margin:4px 0 0;">Re-run first-time configuration or stop the JumpUp daemon safely.</p>
        </div>
        <div class="toolbar-group">
          <button id="btn-run-setup-wizard" type="button" class="btn">Run Setup Wizard</button>
          <button id="btn-quit-daemon" type="button" class="btn btn-danger">Quit JumpUp Daemon</button>
        </div>
      </div>
    </div>
  </section>

  <section id="panel-alerts" class="hidden">
    <div class="surface-block">
      <div class="section-hdr" style="margin-top:0;">
        <h2>System Log</h2>
        <div class="toolbar-group">
          <select id="alert-sev-filter" aria-label="Filter log by severity" style="width:auto;">
            <option value="ALL">All Severities</option>
            <option value="INFO">INFO</option>
            <option value="WARNING">WARNING</option>
            <option value="ERROR">ERROR</option>
            <option value="CRITICAL">CRITICAL</option>
          </select>
          <select id="alert-iface-filter" aria-label="Filter log by connection" style="width:auto;">
            <option value="ALL">All Connections</option>
          </select>
          <button id="btn-refresh-alerts" type="button" class="btn btn-sm">Refresh Log</button>
        </div>
      </div>
      <div class="table-wrap">
        <table>
          <thead>
            <tr><th>Time</th><th>Severity</th><th>Component</th><th>Interface</th><th>Code</th><th>Message</th></tr>
          </thead>
          <tbody id="alerts-tbody">
            <tr><td colspan="6" class="empty-cell">No log entries recorded.</td></tr>
          </tbody>
        </table>
      </div>
    </div>
  </section>

  <section id="panel-diagnostics" class="hidden">
    <div class="section-hdr" style="margin-top:0;">
      <h2>System &amp; Anti-Leak Diagnostics</h2>
      <button id="btn-refresh-diag" type="button" class="btn btn-sm">Collect Snapshot</button>
    </div>

    <div id="diag-summary-grid" class="diag-hud-strip"></div>

    <div class="surface-block">
      <h3 class="block-title">Active Peer Sockets</h3>
      <div class="table-wrap">
        <table>
          <thead><tr><th>Proto</th><th>State</th><th>Local</th><th>Remote</th><th>fwmark</th><th>Process</th></tr></thead>
          <tbody id="diag-sockets-tbody">
            <tr><td colspan="6" class="empty-cell">Click "Collect Snapshot" to query /api/v1/diagnostics.</td></tr>
          </tbody>
        </table>
      </div>
    </div>

    <div class="surface-block">
      <h3 class="block-title">PBR Rules &amp; Route Status</h3>
      <div class="table-wrap">
        <table>
          <thead><tr><th>Interface</th><th>Active</th><th>Link</th><th>fwmark</th><th>Table</th><th>Rules / Routes</th><th>Warnings</th></tr></thead>
          <tbody id="diag-routes-tbody">
            <tr><td colspan="7" class="empty-cell">Click "Collect Snapshot" to query /api/v1/diagnostics.</td></tr>
          </tbody>
        </table>
      </div>
    </div>

    <div class="surface-block">
      <h3 class="block-title">Quarantined IPs, Strikes &amp; Block Latency</h3>
      <div id="diag-extra-box" class="pane-sub">Click "Collect Snapshot" to query /api/v1/diagnostics.</div>
    </div>
  </section>
</main>

<div id="add-torrent-modal" class="modal-backdrop hidden" role="dialog" aria-modal="true" aria-labelledby="add-modal-title">
  <div class="modal-card">
    <div class="modal-hdr">
      <h3 id="add-modal-title">New Torrent</h3>
      <button id="btn-close-new-modal" type="button" class="btn btn-sm">Close</button>
    </div>
    <form id="add-torrent-form">
      <div class="field" style="margin-bottom:12px;">
        <label for="magnet-input">Magnet URI</label>
        <input id="magnet-input" name="magnet" type="text" placeholder="magnet:?xt=urn:btih:... (paste magnet URI)" autocomplete="off">
      </div>
      <div class="field" style="margin-bottom:12px;">
        <label for="save-dir-input">Save Directory (optional)</label>
        <div class="input-with-btn">
          <input id="save-dir-input" name="save_dir" type="text" placeholder="~/Downloads">
          <button id="btn-browse-add-save-dir" type="button" class="btn btn-sm">Browse…</button>
        </div>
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
    <p id="confirm-remove-msg" style="margin:0 0 12px;font-size:0.86rem;">Remove selected item(s)?</p>
    <label class="field-row">
      <input id="confirm-delete-files" type="checkbox"> Delete downloaded files from disk
    </label>
    <div class="modal-actions">
      <button id="btn-cancel-remove" type="button" class="btn">Cancel</button>
      <button id="btn-confirm-remove" type="button" class="btn btn-danger">Confirm Remove</button>
    </div>
  </div>
</div>

)JUMPUP_HTML",
    // Chunk 5 (13479 bytes)
    R"JUMPUP_HTML(<div id="settings-modal" class="modal-backdrop hidden" role="dialog" aria-modal="true" aria-labelledby="settings-modal-title">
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
        <div class="input-with-btn">
          <input id="mod-save-dir" type="text" value="" placeholder="~/Downloads">
          <button id="btn-browse-mod-save-dir" type="button" class="btn btn-sm">Browse…</button>
        </div>
      </div>
      <div class="field">
        <label for="mod-disk-warn-mib">Low Disk Warning (MiB, 0=off)</label>
        <input id="mod-disk-warn-mib" type="number" min="0" value="1024">
      </div>
      <label class="field-row"><input id="mod-enable-tcp" type="checkbox" checked> Enable TCP</label>
      <label class="field-row"><input id="mod-enable-utp" type="checkbox" checked> Enable uTP</label>
      <label class="field-row"><input id="mod-enable-dht" type="checkbox" checked> Enable DHT</label>
      <label class="field-row"><input id="mod-enable-pex" type="checkbox" checked> Enable PEX</label>
      <label class="field-row"><input id="mod-enable-lsd" type="checkbox"> Enable LSD</label>
      <label class="field-row"><input id="mod-enable-upnp" type="checkbox"> Enable UPnP</label>
      <label class="field-row"><input id="mod-enable-natpmp" type="checkbox"> Enable NAT-PMP</label>
      <label class="field-row"><input id="mod-enable-notifications" type="checkbox" checked> Desktop Notifications</label>
      <label class="field-row"><input id="mod-pause-on-disk-full" type="checkbox" checked> Pause on Disk Full</label>
      <label class="field-row"><input id="mod-enable-tray" type="checkbox" checked> System Tray Icon</label>
    </form>
    <div class="modal-actions">
      <button id="btn-cancel-settings-modal" type="button" class="btn">Cancel</button>
      <button id="btn-save-modal-settings" type="button" class="btn btn-primary">Save Settings</button>
    </div>
  </div>
</div>

<div id="onboarding-modal" class="modal-backdrop hidden" role="dialog" aria-modal="true" aria-labelledby="onb-modal-title">
  <div class="modal-card modal-card-wide">
    <div class="modal-hdr">
      <div>
        <h3 id="onb-modal-title">Welcome to JumpUp</h3>
        <div class="pane-sub">Quick 3-step setup for storage, port forwarding, and WAN policies.</div>
      </div>
      <div class="onb-steps" aria-label="Setup steps">
        <span id="onb-step-ind-1" class="pill pill-info">1. Storage</span>
        <span id="onb-step-ind-2" class="pill">2. Connections</span>
        <span id="onb-step-ind-3" class="pill">3. Finish</span>
      </div>
    </div>

    <div id="onb-step-1" class="onb-step-pane">
      <div class="field" style="margin-bottom:12px;">
        <label for="onb-save-dir">Download Save Directory</label>
        <div class="input-with-btn">
          <input id="onb-save-dir" type="text" placeholder="~/Downloads">
          <button id="btn-browse-onb-save-dir" type="button" class="btn btn-sm">Browse…</button>
        </div>
      </div>
      <div class="form-grid" style="margin-bottom:8px;">
        <label class="field-row"><input id="onb-enable-upnp" type="checkbox"> Enable UPnP Port Forwarding</label>
        <label class="field-row"><input id="onb-enable-natpmp" type="checkbox"> Enable NAT-PMP / PCP</label>
        <label class="field-row"><input id="onb-enable-notifications" type="checkbox" checked> Desktop Notifications</label>
      </div>
      <p class="pane-sub" style="margin:6px 0 0;">Standard Multi-WAN torrenting works directly without MPTCP or a remote VPS.</p>
    </div>

    <div id="onb-step-2" class="onb-step-pane hidden">
      <p class="pane-sub" style="margin:0 0 10px;">Enable or disable detected connections and mark cellular or capped links as metered.</p>
      <div id="onb-wan-list" class="onb-wan-list"></div>
    </div>

    <div id="onb-step-3" class="onb-step-pane hidden">
      <div id="onb-summary" class="onb-summary"></div>
    </div>

    <div class="modal-actions" style="justify-content:space-between;">
      <button id="btn-onboarding-skip" type="button" class="btn">Skip Setup</button>
      <div class="toolbar-group">
        <button id="btn-onboarding-prev" type="button" class="btn hidden">Back</button>
        <button id="btn-onboarding-next" type="button" class="btn btn-primary">Next</button>
        <button id="btn-onboarding-finish" type="button" class="btn btn-primary hidden">Finish Setup</button>
      </div>
    </div>
  </div>
</div>

<div id="auth-login-modal" class="modal-backdrop hidden" role="dialog" aria-modal="true" aria-labelledby="auth-modal-title">
  <div class="modal-card" style="max-width:460px;">
    <div class="modal-hdr">
      <h3 id="auth-modal-title">Sign In to JumpUp</h3>
      <span class="pill pill-warn">AUTH REQUIRED</span>
    </div>
    <p class="pane-sub" style="margin:0 0 12px;">
      Authenticate with your UI token or username and password. For LAN binds with an auto-generated token, read <span class="mono">$XDG_RUNTIME_DIR/jumpup/ui.token</span> on the host.
    </p>
    <form id="auth-login-form">
      <div class="field" style="margin-bottom:10px;">
        <label for="auth-token-input">API / UI Token</label>
        <input id="auth-token-input" name="token" type="password" placeholder="Paste bearer token (optional if using password)" autocomplete="current-password">
      </div>
      <div class="auth-or-sep"><span>OR username &amp; password</span></div>
      <div class="form-grid" style="margin-bottom:10px;">
        <div class="field">
          <label for="auth-username-input">Username</label>
          <input id="auth-username-input" name="username" type="text" value="jumpup" autocomplete="username">
        </div>
        <div class="field">
          <label for="auth-password-input">Password</label>
          <input id="auth-password-input" name="password" type="password" placeholder="Password" autocomplete="current-password">
        </div>
      </div>
      <div id="auth-login-error" class="auth-error hidden" role="alert"></div>
      <div class="modal-actions">
        <button id="btn-auth-login" type="submit" class="btn btn-primary">Sign In</button>
      </div>
    </form>
  </div>
</div>

<div id="confirm-quit-modal" class="modal-backdrop hidden" role="dialog" aria-modal="true" aria-labelledby="quit-modal-title">
  <div class="modal-card" style="max-width:420px;">
    <div class="modal-hdr">
      <h3 id="quit-modal-title">Quit JumpUp Daemon</h3>
      <button id="btn-close-quit-modal" type="button" class="btn btn-sm">Close</button>
    </div>
    <p style="margin:0 0 12px;font-size:0.86rem;">
      Stop active transfers, clean up routing rules, and shut down the JumpUp daemon?
    </p>
    <div class="modal-actions">
      <button id="btn-cancel-quit" type="button" class="btn">Cancel</button>
      <button id="btn-confirm-quit" type="button" class="btn btn-danger">Quit Daemon</button>
    </div>
  </div>
</div>

<div id="dir-picker-modal" class="modal-backdrop modal-backdrop-top hidden" role="dialog" aria-modal="true" aria-labelledby="dir-picker-title">
  <div class="modal-card modal-card-wide">
    <div class="modal-hdr">
      <h3 id="dir-picker-title">Choose Download Folder</h3>
      <div class="toolbar-group">
        <button id="btn-dir-native" type="button" class="btn btn-sm hidden">System Dialog…</button>
        <button id="btn-close-dir-picker" type="button" class="btn btn-sm">Close</button>
      </div>
    </div>

    <div class="dir-picker-toolbar">
      <button id="btn-dir-up" type="button" class="btn btn-sm">Up</button>
      <div id="dir-breadcrumbs" class="dir-breadcrumbs" aria-label="Current folder path"></div>
      <label class="field-row" style="font-size:0.75rem;white-space:nowrap;">
        <input id="chk-dir-hidden" type="checkbox"> Show hidden
      </label>
    </div>

    <div class="dir-picker-layout">
      <aside class="dir-shortcuts-pane">
        <div class="dir-pane-hdr">Quick Locations</div>
        <div id="dir-shortcuts" class="dir-shortcuts-list"></div>
      </aside>
      <div class="dir-entries-pane">
        <div class="dir-pane-hdr">
          <span>Folders</span>
          <span id="dir-free-space" class="mono muted-text"></span>
        </div>
        <div id="dir-list" class="dir-entries-list" role="listbox" aria-label="Subfolders"></div>
      </div>
    </div>

    <div class="dir-mkdir-row">
      <input id="dir-new-name" type="text" placeholder="New folder name…" autocomplete="off">
      <button id="btn-dir-mkdir" type="button" class="btn btn-sm">+ Create Folder</button>
    </div>

    <div class="dir-picker-footer">
      <div class="dir-selected-bar">
        <span class="muted-text" style="font-size:0.75rem;">Selected:</span>
        <span id="dir-current-path" class="mono" style="font-size:0.8rem;word-break:break-all;">--</span>
      </div>
      <div class="toolbar-group">
        <button id="btn-cancel-dir-picker" type="button" class="btn">Cancel</button>
        <button id="btn-dir-select" type="button" class="btn btn-primary">Use This Folder</button>
      </div>
    </div>
  </div>
</div>

<div id="toast-box" class="toast-box" aria-live="polite"></div>
<script>
(function() {
  "use strict";

  var API_BASE = "/api/v1/";
  var WAN_PALETTE_DARK = ["#83B69A", "#C5A46D", "#7FA4BA", "#CF8580", "#A99AC8", "#95A87D"];
  var WAN_PALETTE_LIGHT = ["#397653", "#876B3D", "#3B6B85", "#A3423D", "#705A99", "#5B7542"];

  var state = {
    theme: "dark",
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
    selectedBase64: "",
    selectedFileName: "",
    addingTorrent: false,
    activeTab: "torrents",
    filterStatus: "all",
    filterWan: "ALL",
    filterQuery: "",
    sortKey: "name",
    sortAsc: true,
    selectedIds: Object.create(null),
    inspectorId: "",
    inspectorTab: "general",
    inspectorData: null,
    pendingRemoveIds: [],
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

  function fmtRate(bps) {
    return fmtBytes(bps) + "/s";
  }

  function updateDocumentTitle() {
)JUMPUP_HTML",
    // Chunk 6 (13451 bytes)
    R"JUMPUP_HTML(    if (typeof document === "undefined") return;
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
      var ifaces = state.interfaces || [];
      var activeConns = 0;
      for (var i = 0; i < ifaces.length; i++) {
        var inf = ifaces[i];
        if (!inf) continue;
        var infSt = String(inf.state || "DOWN").toUpperCase();
        if (inf.enabled !== false && infSt !== "DISABLED_BY_USER" && infSt !== "DOWN") {
          activeConns++;
        }
      }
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
    if (!isFinite(s) || s < 0) return "∞";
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
    var used = Object.create(null);
    var keys = Object.keys(state.wanColorSlot);
    for (var k = 0; k < keys.length; k++) {
      used[state.wanColorSlot[keys[k]]] = true;
    }
    for (var i = 0; i < ifaces.length; i++) {
      var name = ifaces[i].ifname || ifaces[i].name;
      if (!name || state.wanColorSlot[name] !== undefined) continue;
      var h = 0;
      for (var c = 0; c < name.length; c++) h = (h * 31 + name.charCodeAt(c)) >>> 0;
      var slot = h % palLen;
      var tries = 0;
      while (used[slot] && tries < palLen) {
        slot = (slot + 1) % palLen;
        tries++;
      }
      state.wanColorSlot[name] = slot;
      used[slot] = true;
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
        return String(msg) + " — " + String(hint);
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
    var btn = $("btn-theme-toggle");
    if (btn) btn.textContent = t === "dark" ? "Light Theme" : "Dark Theme";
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

    if (state.interfaces.length > 0) {
      var actNow = getActiveInterfaces(state.interfaces);
      var sigParts = [];
      for (var ai = 0; ai < actNow.length; ai++) {
        sigParts.push(actNow[ai].ifname || actNow[ai].name || ("iface" + ai));
      }
      if (sigParts.join("|") !== state.lastActiveIfaceSig) {
        syncActiveInterfaceViews();
      }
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
    if (tab === "wans") {
      updateStackedCharts();
      renderTrafficFlow();
    }
    if (tab === "diagnostics") refreshDiagnostics();
    if (tab === "alerts") refreshAlerts();
    if (tab === "settings") refreshSettings();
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
  // Multi-WAN Stacked Throughput Charts (Mission Control + WAN Interfaces)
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
      var rx = Math.max(0, Number(iface.rx_bps) || 0);
      var tx = Math.max(0, Number(iface.tx_bps) || 0);
      entry.byIface[name] = { rx: rx, tx: tx };
      entry.dlTotal += rx;
      entry.ulTotal += tx;
      if (!state.ifaceHistory[name]) state.ifaceHistory[name] = [];
      state.ifaceHistory[name].push({ rx: rx, tx: tx });
      if (state.ifaceHistory[name].length > 120) state.ifaceHistory[name].shift();
    }
    state.wanStackHistory.push(entry);
)JUMPUP_HTML",
    // Chunk 7 (13327 bytes)
    R"JUMPUP_HTML(    if (state.wanStackHistory.length > 120) state.wanStackHistory.shift();
  }

  function getActiveInterfaces(allList) {
    var list = Array.isArray(allList) ? allList : [];
    var hasActiveTorrents = false;
    var torrentPeersByWan = Object.create(null);
    for (var tIdx = 0; tIdx < state.torrents.length; tIdx++) {
      var tor = state.torrents[tIdx];
      if (!tor || tor.paused || String(tor.state || "").toLowerCase() === "paused") continue;
      if ((Number(tor.dl_rate) || 0) > 0 || (Number(tor.ul_rate) || 0) > 0 || (Number(tor.active_peers) || 0) > 0) {
        hasActiveTorrents = true;
      }
      var pMap = tor.peers_by_wan || {};
      var pKeys = Object.keys(pMap);
      for (var pk = 0; pk < pKeys.length; pk++) {
        var wk = pKeys[pk];
        torrentPeersByWan[wk] = (torrentPeersByWan[wk] || 0) + (Number(pMap[wk]) || 0);
      }
    }

    var enabledUp = [];
    var torrentUsed = [];
    for (var i = 0; i < list.length; i++) {
      var inf = list[i];
      if (!inf) continue;
      var name = inf.ifname || inf.name || ("iface" + i);
      var st = String(inf.state || "DOWN").toUpperCase();
      var isDownOrDisabled = inf.enabled === false || st === "DISABLED_BY_USER" || st === "DOWN";
      if (isDownOrDisabled) continue;
      enabledUp.push(inf);
      var hasUsage = (Number(inf.active_peers) || 0) > 0 ||
        (Number(inf.connecting_peers) || 0) > 0 ||
        (Number(inf.torrent_rx_bps) || 0) > 0 ||
        (Number(inf.torrent_tx_bps) || 0) > 0 ||
        (torrentPeersByWan[name] || 0) > 0;
      if (hasUsage) torrentUsed.push(inf);
    }

    if (hasActiveTorrents && torrentUsed.length > 0) {
      return torrentUsed;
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
        var rate = isDl ? (Number(inf.rx_bps) || 0) : (Number(inf.tx_bps) || 0);
        var item = makeEl("span", "legend-item");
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
      yBot: 180,
      h: 164
    });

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

    // Column headers
    var hSwarm = makeSvgEl("text", { x: 10, y: 16, fill: "var(--text-secondary)", "font-size": "10.5", "font-weight": "700" });
    hSwarm.textContent = "SWARM PEERS";
    svg.appendChild(hSwarm);
    var hGates = makeSvgEl("text", { x: 144, y: 16, fill: "var(--text-secondary)", "font-size": "10.5", "font-weight": "700" });
    hGates.textContent = "ACTIVE LINKS";
    svg.appendChild(hGates);
    var hEng = makeSvgEl("text", { x: 368, y: 16, fill: "var(--text-secondary)", "font-size": "10.5", "font-weight": "700" });
    hEng.textContent = "JUMPUP ENGINE";
    svg.appendChild(hEng);

    // Left: Swarm Peers node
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
)JUMPUP_HTML",
    // Chunk 8 (13472 bytes)
    R"JUMPUP_HTML(    var swRate = makeSvgEl("text", { x: 58, y: swarmY + 92, "text-anchor": "middle", fill: "var(--text-secondary)", "font-size": "10.8", "font-weight": "600", "font-family": "var(--font-mono)" });
    swRate.textContent = "↓ " + fmtRate(st.dl_rate || 0);
    svg.appendChild(swRate);

    // Right: JumpUp Engine & Verified Storage node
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
    eDl.textContent = "↓ " + fmtRate(st.dl_rate || 0);
    svg.appendChild(eDl);
    var eUl = makeSvgEl("text", { x: engX + engW / 2, y: engY + 86, "text-anchor": "middle", fill: "var(--text-secondary)", "font-size": "11.5", "font-weight": "600", "font-family": "var(--font-mono)" });
    eUl.textContent = "↑ " + fmtRate(st.ul_rate || 0);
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
      var rxm = Number(ifaces[m].rx_bps) || 0;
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
      var rx = Number(inf.rx_bps) || 0;
      var tx = Number(inf.tx_bps) || 0;
      var activeFlow = !down && (rx + tx) > 500;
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

      // Gate pill node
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
  }

  function updateAllDownBanner() {
    var banner = $("all-down-banner");
    var msgEl = $("all-down-msg");
    if (!banner) return;
    var st = state.status || {};
    var ifaces = state.interfaces || [];
    var usableWans = 0;
    for (var i = 0; i < ifaces.length; i++) {
      var inf = ifaces[i];
      if (!inf) continue;
      var wanSt = String(inf.state || "DOWN").toUpperCase();
      if (inf.enabled !== false && wanSt !== "DISABLED_BY_USER" && wanSt !== "DOWN") {
        usableWans++;
      }
    }
    if (state.interfacesLoaded && ifaces.length === 0) {
      if (msgEl) msgEl.textContent = "No WAN interfaces detected — downloads paused to prevent leaks";
      banner.classList.remove("hidden");
    } else if ((state.interfacesLoaded && usableWans === 0) || Boolean(st.all_wans_down_paused)) {
      if (msgEl) msgEl.textContent = "All WAN interfaces are disabled or offline";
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
        msg.textContent = "Disk full (" + fmtBytes(disk.available_bytes || 0) + " free" + (disk.path ? (" on " + disk.path) : "") + ") — active downloads paused.";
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
)JUMPUP_HTML",
    // Chunk 9 (13481 bytes)
    R"JUMPUP_HTML(      if (valEl) valEl.textContent = "--";
      if (subEl) subEl.textContent = "Download folder";
    }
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
    if ($("kpi-rx-total")) $("kpi-rx-total").textContent = "Rx: " + fmtBytes(st.total_rx_bytes || 0);
    if ($("kpi-tx-total")) $("kpi-tx-total").textContent = "Tx: " + fmtBytes(st.total_tx_bytes || 0);
    if ($("kpi-torrents")) $("kpi-torrents").textContent = (st.active_torrents || 0) + " / " + (st.total_torrents || 0);
    if ($("kpi-peers")) $("kpi-peers").textContent = String(st.active_peers || 0);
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
  // WAN Interfaces: Right Rail (Mission Control) + Telemetry Matrix (#panel-wans)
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
    node.appendChild(top);

    var rates = makeEl("div", "wan-node-rates");
    var rxEl = makeEl("span", "", "\u2193 0 B/s");
    var txEl = makeEl("span", "muted-text", "\u2191 0 B/s");
    rates.appendChild(rxEl);
    rates.appendChild(txEl);
    node.appendChild(rates);

    var stats = makeEl("div", "wan-node-stats");
    var rttEl = makeEl("span", "", "RTT --");
    var scoreEl = makeEl("span", "", "Score --");
    var peersEl = makeEl("span", "", "Peers 0/0");
    stats.appendChild(rttEl);
    stats.appendChild(scoreEl);
    stats.appendChild(peersEl);
    node.appendChild(stats);

    var mBar = makeEl("div", "bar-track hidden");
    var mFill = makeEl("div", "bar-fill bar-fill-warn");
    mBar.appendChild(mFill);
    node.appendChild(mBar);

    var actions = makeEl("div", "wan-node-actions");
    var btnGroup = makeEl("div", "btn-group");

    var btnFilter = makeEl("button", "btn btn-sm", "Filter");
    btnFilter.type = "button";
    btnFilter.setAttribute("aria-label", "Filter transfers by " + name);
    btnFilter.addEventListener("click", function() {
      toggleWanFilter(name);
    });

    var btnInspect = makeEl("button", "btn btn-sm", "Inspect");
    btnInspect.type = "button";
    btnInspect.setAttribute("aria-label", "Inspect " + name + " interface");
    btnInspect.addEventListener("click", function() {
      state.expandedWans[name] = true;
      switchTab("wans");
      renderInterfaces(state.interfaces);
    });

    btnGroup.appendChild(btnFilter);
    btnGroup.appendChild(btnInspect);

    var btnToggle = makeEl("button", "btn btn-sm", "Disable");
    btnToggle.type = "button";
    btnToggle.setAttribute("data-iface", name);
    btnToggle.setAttribute("data-action", "disable");
    btnToggle.setAttribute("aria-label", "Disable " + name);
    var ref = {
      root: node,
      name: name,
      iface: iface,
      swatch: swatch,
      friendlyEl: friendlyEl,
      subNameEl: subNameEl,
      stBadge: stBadge,
      rxEl: rxEl,
      txEl: txEl,
      rttEl: rttEl,
      scoreEl: scoreEl,
      peersEl: peersEl,
      mBar: mBar,
      mFill: mFill,
      btnFilter: btnFilter,
      btnToggle: btnToggle
    };

    btnToggle.addEventListener("click", function() {
      handleToggleIface(ref.iface, btnToggle);
    });

    actions.appendChild(btnGroup);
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
    ref.root.classList.toggle("wan-node-filtered", state.filterWan === name);
    ref.btnFilter.classList.toggle("btn-active-toggle", state.filterWan === name);

    var rx = Number(iface.rx_bps) || 0;
    var tx = Number(iface.tx_bps) || 0;
    ref.rxEl.textContent = "\u2193 " + fmtRate(rx);
    ref.txEl.textContent = "\u2191 " + fmtRate(tx);

    var rtt = Number(iface.ewma_rtt_ms) || 0;
    var loss = (Number(iface.ewma_loss) || 0) * 100;
    ref.rttEl.textContent = isDisabled || st === "DOWN" ? "RTT --" : (rtt.toFixed(0) + "ms \u00b7 " + loss.toFixed(1) + "%");
    ref.scoreEl.textContent = isDisabled || st === "DOWN" ? "Score --" : ("Score " + (Number(iface.score) || 0).toFixed(0));
    ref.peersEl.textContent = (iface.active_peers || 0) + "/" + (iface.max_peers != null ? iface.max_peers : 64) + "p";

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
    ref.btnToggle.textContent = isDisabled ? "Enable" : "Disable";
    ref.btnToggle.className = isDisabled ? "btn btn-sm btn-success" : "btn btn-sm btn-danger";
  }

  function createIfaceMatrixItem(iface, idx) {
    var name = iface.ifname || iface.name || "unknown";
    var wrap = makeEl("div", "wan-matrix-item");
    wrap.setAttribute("data-iface", name);

    var row = makeEl("div", "wan-matrix-row");

    var btnExpand = makeEl("button", "wan-expand-btn", "\u25b8");
    btnExpand.type = "button";
    btnExpand.setAttribute("aria-expanded", "false");
    btnExpand.setAttribute("aria-label", "Expand details for " + name);
    row.appendChild(btnExpand);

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

    var typeEl = makeEl("span", "muted-text", friendlyTypeLabel(iface.type, name));
    row.appendChild(typeEl);

    var stWrap = makeEl("div", "");
    var hs0 = humanWanState(iface.state, iface.enabled);
    var stBadge = makeEl("span", hs0.cls, hs0.label);
    stWrap.appendChild(stBadge);
    row.appendChild(stWrap);

    var dlEl = makeEl("span", "mono", "0 B/s");
    var ulEl = makeEl("span", "mono", "0 B/s");
    var rttEl = makeEl("span", "mono", "--");
    var lossEl = makeEl("span", "mono", "--");
    var scoreEl = makeEl("span", "mono", "--");
    var peersEl = makeEl("span", "mono", "0 / 0");
    row.appendChild(dlEl);
    row.appendChild(ulEl);
    row.appendChild(rttEl);
    row.appendChild(lossEl);
    row.appendChild(scoreEl);
    row.appendChild(peersEl);

    var useWrap = makeEl("div", "");
    var useTrack = makeEl("div", "bar-track");
    var useFill = makeEl("div", "bar-fill");
    useTrack.appendChild(useFill);
    useWrap.appendChild(useTrack);
    row.appendChild(useWrap);

    var spark = makeSvgEl("svg", { class: "spark-svg", viewBox: "0 0 132 28", preserveAspectRatio: "none" });
    spark.appendChild(makeSvgEl("polyline", { fill: "none", stroke: "var(--text-primary)", "stroke-opacity": "0.78", "stroke-width": "1.5" }));
    spark.appendChild(makeSvgEl("polyline", { fill: "none", stroke: "var(--ok)", "stroke-width": "1.2" }));
    row.appendChild(spark);

    var btnToggle = makeEl("button", "btn btn-sm", "Disable");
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

    // Expandable 3-column Drawer: Addressing & Routing | Traffic | Policy
    var drawer = makeEl("div", "wan-drawer hidden");
    var cols = makeEl("div", "wan-drawer-cols");

    // Col 1: Addressing & Routing
    var colAddr = makeEl("div", "drawer-col");
    colAddr.appendChild(makeEl("h4", "", "Addressing & Routing"));
    var addrTable = makeEl("div", "kv-table");
    var mkKv = function(parent, label) {
      var line = makeEl("div", "kv-line");
      line.appendChild(makeEl("span", "", label));
      var val = makeEl("strong", "", "--");
      line.appendChild(val);
      parent.appendChild(line);
      return val;
    };
    var kvIpv4 = mkKv(addrTable, "IPv4");
    var kvIpv6 = mkKv(addrTable, "IPv6");
    var kvGw = mkKv(addrTable, "Gateway");
    var kvMark = mkKv(addrTable, "fwmark / table");
    var kvMacMtu = mkKv(addrTable, "MAC / MTU");
    var kvLink = mkKv(addrTable, "Link");
    colAddr.appendChild(addrTable);
    cols.appendChild(colAddr);

    // Col 2: Traffic (incl. ewma_block_latency_ms & Metered Quota)
    var colTraf = makeEl("div", "drawer-col");
    colTraf.appendChild(makeEl("h4", "", "Traffic"));
    var trafTable = makeEl("div", "kv-table");
    var kvTorrentTraffic = mkKv(trafTable, "Torrent traffic");
    var kvBgTraffic = mkKv(trafTable, "OS background");
    var kvTotals = mkKv(trafTable, "Total since start");
    var kvPeerBreakdown = mkKv(trafTable, "Peers");
    var kvBlockLat = mkKv(trafTable, "Block latency");
    var kvCapEst = mkKv(trafTable, "Capacity est.");
    colTraf.appendChild(trafTable);

    var quotaBox = makeEl("div", "quota-box");
    var quotaHdr = makeEl("div", "quota-hdr");
    quotaHdr.appendChild(makeEl("span", "", "Metered quota"));
    var quotaTxt = makeEl("span", "mono", "Unmetered");
)JUMPUP_HTML",
    // Chunk 10 (13471 bytes)
    R"JUMPUP_HTML(    quotaHdr.appendChild(quotaTxt);
    var quotaTrack = makeEl("div", "bar-track");
    var quotaFill = makeEl("div", "bar-fill bar-fill-warn");
    quotaTrack.appendChild(quotaFill);
    quotaBox.appendChild(quotaHdr);
    quotaBox.appendChild(quotaTrack);
    colTraf.appendChild(quotaBox);
    cols.appendChild(colTraf);

    // Col 3: Policy
    var colPol = makeEl("div", "drawer-col");
    colPol.appendChild(makeEl("h4", "", "Policy"));
    var pForm = makeEl("form", "policy-form");
    var mkInput = function(lbl, type, val, step) {
      var wrapF = makeEl("div", "field");
      wrapF.appendChild(makeEl("span", "", lbl));
      var inp = document.createElement("input");
      inp.type = type;
      if (type === "checkbox") inp.checked = Boolean(val);
      else inp.value = String(val);
      if (step) inp.setAttribute("step", step);
      wrapF.appendChild(inp);
      pForm.appendChild(wrapF);
      return inp;
    };
    var inpMetered = mkInput("Metered", "checkbox", iface.metered);
    var inpCap = mkInput("Cap (MB, 0=none)", "number", iface.metered_cap_mb || 0);
    var inpCost = mkInput("Cost weight (>= 1)", "number", iface.cost_weight || 1.0, "0.1");
    var inpMaxP = mkInput("Max peers", "number", iface.max_peers != null ? iface.max_peers : 64);
    var inpTgtP = mkInput("Target peers", "number", iface.target_peers != null ? iface.target_peers : 16);
    var inpOut = mkInput("Outbound only", "checkbox", iface.outbound_only);
    var btnSave = makeEl("button", "btn btn-primary btn-sm", "Save policy");
    btnSave.type = "button";
    pForm.appendChild(btnSave);
    colPol.appendChild(pForm);
    cols.appendChild(colPol);

    drawer.appendChild(cols);
    wrap.appendChild(drawer);

    var ref = {
      root: wrap,
      name: name,
      iface: iface,
      swatch: swatch,
      friendlyEl: friendlyEl,
      subNameEl: subNameEl,
      btnExpand: btnExpand,
      typeEl: typeEl,
      stBadge: stBadge,
      dlEl: dlEl,
      ulEl: ulEl,
      rttEl: rttEl,
      lossEl: lossEl,
      scoreEl: scoreEl,
      peersEl: peersEl,
      useFill: useFill,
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
      ref.btnExpand.textContent = nextOpen ? "▾" : "▸";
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
    ref.typeEl.textContent = friendlyTypeLabel(iface.type, name);
    ref.stBadge.className = hs.cls;
    ref.stBadge.textContent = hs.label;

    var rx = Number(iface.rx_bps) || 0;
    var tx = Number(iface.tx_bps) || 0;
    ref.dlEl.textContent = fmtRate(rx);
    ref.ulEl.textContent = fmtRate(tx);
    ref.rttEl.textContent = isDown ? "--" : ((Number(iface.ewma_rtt_ms) || 0).toFixed(1) + " / " + (Number(iface.ewma_jitter_ms) || 0).toFixed(1) + " ms");
    ref.lossEl.textContent = isDown ? "--" : (((Number(iface.ewma_loss) || 0) * 100).toFixed(2) + "%");
    ref.scoreEl.textContent = isDown ? "--" : (Number(iface.score) || 0).toFixed(1);
    ref.peersEl.textContent = (iface.active_peers || 0) + " / " + (iface.max_peers != null ? iface.max_peers : 64);

    var utilPct = Math.min(100, Math.max(0, (Number(iface.dl_utilization) || 0) * 100));
    ref.useFill.style.width = utilPct.toFixed(1) + "%";
    updateSparkline(ref.spark, state.ifaceHistory[name] || []);

    var nextAction = isDisabled ? "enable" : "disable";
    ref.btnToggle.setAttribute("data-action", nextAction);
    ref.btnToggle.setAttribute("aria-label", (isDisabled ? "Enable " : "Disable ") + name);
    ref.btnToggle.textContent = isDisabled ? "Enable" : "Disable";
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

    ref.kvTorrentTraffic.textContent = "\u2193 " + fmtRate(iface.torrent_rx_bps || 0) + " \u2191 " + fmtRate(iface.torrent_tx_bps || 0);
    ref.kvBgTraffic.textContent = "\u2193 " + fmtRate(iface.background_rx_bps || 0) + " \u2191 " + fmtRate(iface.background_tx_bps || 0);
    ref.kvTotals.textContent = "\u2193 " + fmtBytes(iface.total_rx_bytes || 0) + " \u2191 " + fmtBytes(iface.total_tx_bytes || 0);
    ref.kvPeerBreakdown.textContent = (iface.established_peers || 0) + " established, " + (iface.connecting_peers || 0) + " connecting";
    ref.kvBlockLat.textContent = (Number(iface.ewma_block_latency_ms) || 0).toFixed(0) + " ms";
    ref.kvCapEst.textContent = "\u2193 " + fmtRate((Number(iface.ewma_dl_capacity_mbps) || 0) * 125000) + " \u2191 " + fmtRate((Number(iface.ewma_ul_capacity_mbps) || 0) * 125000);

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

    var activeIfaces = getActiveInterfaces(state.interfaces);
    for (var i = 0; i < activeIfaces.length; i++) {
      (function(inf, idx) {
        var name = inf.ifname || inf.name || ("iface" + idx);
        var label = friendlyIfaceLabel(inf);
        var btn = makeEl("button", "wan-filter-btn" + (state.filterWan === name ? " active" : ""));
        btn.type = "button";
        btn.setAttribute("data-wan", name);
        var sw = makeEl("span", "swatch");
        sw.style.background = wanColor(name, idx);
        btn.appendChild(sw);
        btn.appendChild(document.createTextNode(label + " "));
        btn.appendChild(makeEl("span", "muted-text mono", name + " "));
        btn.appendChild(makeEl("span", "muted-text mono", fmtRate(inf.rx_bps || 0)));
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

    var healthyCount = 0;
    var inactiveCount = 0;
    var railSeen = Object.create(null);
    var matSeen = Object.create(null);

    if (state.interfaces.length === 0) {
      if (railList) {
        railList.innerHTML = "";
        railList.appendChild(makeEl("div", "wan-rail-empty", "No active connections used by downloads."));
      }
      if (grid) {
        grid.innerHTML = "";
        grid.appendChild(makeEl("div", "empty-cell", "No active connections discovered."));
      }
      state.railNodes = Object.create(null);
      state.matrixRefs = Object.create(null);
      if (summary) summary.textContent = "0 online";
      if (railSummary) railSummary.textContent = "0 online";
      if (wanKpiSub) wanKpiSub.textContent = "0 / 0 connections online";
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
      var hdrCols = ["", "Connection", "Type", "State", "Down", "Up", "RTT / Jitter", "Loss", "Score", "Peers", "Link use", "Last 2 min", "Control"];
      for (var hc = 0; hc < hdrCols.length; hc++) {
        hdr.appendChild(makeEl("span", "", hdrCols[hc]));
      }
      grid.appendChild(hdr);
    }

    for (var i = 0; i < state.interfaces.length; i++) {
      var iface = state.interfaces[i];
      var name = iface.ifname || iface.name || ("iface" + i);
      var isActivePort = Boolean(activeMap[name]);
      if (!isActivePort) inactiveCount++;
      if (isActivePort && String(iface.state || "").toUpperCase() === "UP_HEALTHY") healthyCount++;

      if (railList && isActivePort) {
        railSeen[name] = true;
        var railRef = state.railNodes[name];
        if (!railRef) {
          railRef = createWanRailNode(iface, i);
          state.railNodes[name] = railRef;
          railList.appendChild(railRef.root);
        }
        updateWanRailNode(railRef, iface, i);
      }

      if (grid && (isActivePort || state.showInactiveWans || state.sessionToggledWans[name])) {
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

)JUMPUP_HTML",
    // Chunk 11 (13473 bytes)
    R"JUMPUP_HTML(    var rKeys = Object.keys(state.railNodes);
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
      summary.textContent = activeList.length + " online" + (inactiveCount > 0 ? (" \u00b7 " + inactiveCount + " inactive hidden") : "");
    }
    if (railSummary) {
      railSummary.textContent = activeList.length + " online";
    }
    if (wanKpiSub) {
      wanKpiSub.textContent = healthyCount + " / " + state.interfaces.length + " connections online";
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

  function renderInterfaces(list) {
    state.interfaces = Array.isArray(list) ? list : [];
    state.interfacesLoaded = true;
    assignWanSlots(state.interfaces);
    pushWanHistorySample(state.interfaces);
    syncActiveInterfaceViews();
    updateAllDownBanner();
    if ($("onboarding-modal") && !$("onboarding-modal").classList.contains("hidden") && state.onboardingStep === 2) {
      renderOnboardingWans();
    }
  }

  function ifaceRouteId(ifaceOrName) {
    if (!ifaceOrName) return "";
    if (typeof ifaceOrName === "string") return ifaceOrName;
    return ifaceOrName.native_id || ifaceOrName.ifname || ifaceOrName.name || "";
  }

  async function handleToggleIface(ifaceOrName, btn) {
    var action = btn.getAttribute("data-action") === "enable" ? "enable" : "disable";
    var iface = (ifaceOrName && typeof ifaceOrName === "object") ? ifaceOrName : null;
    var routeId = iface ? (iface.native_id || iface.ifname || iface.name || "") : String(ifaceOrName || "");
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
      toast("Interface " + name + " " + action + "d", "success");
    } catch (err) {
      toast("Failed to " + action + " " + name + ": " + humanizeError(err), "error");
    } finally {
      btn.disabled = false;
    }
  }

  async function handleSavePolicy(ifaceOrName, ref) {
    var iface = (ifaceOrName && typeof ifaceOrName === "object") ? ifaceOrName : null;
    var routeId = iface ? (iface.native_id || iface.ifname || iface.name || "") : String(ifaceOrName || "");
    var name = iface ? (iface.ifname || iface.name || routeId) : routeId;
    var cost = Number(ref.inpCost.value);
    var cap = Number(ref.inpCap.value);
    var maxP = Number(ref.inpMaxP.value);
    var tgtP = Number(ref.inpTgtP.value);
    if (!isFinite(cost) || cost < 1.0) {
      toast("cost_weight must be >= 1.0", "error");
      return;
    }
    if (!isFinite(cap) || cap < 0) {
      toast("metered_cap_mb must be >= 0", "error");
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
      toast("Saved policy for " + name, "success");
    } catch (err) {
      toast("Policy error on " + name + ": " + humanizeError(err), "error");
    } finally {
      ref.btnSave.disabled = false;
    }
  }

  // ============================================================================
  // Torrents: Classification, Filtering, Sorting, Table & Inspector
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
    var isSeeding = !isPaused && !isChecking && !isErrored && (st === "seeding" || (isCompleted && st === "finished"));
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
    } else if (st === "finished" || st === "completed") {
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
      if (key === "size") { va = Number(a.total_bytes) || 0; vb = Number(b.total_bytes) || 0; }
      else if (key === "progress") { va = Number(a.progress) || 0; vb = Number(b.progress) || 0; }
      else if (key === "dl") { va = Number(a.dl_rate) || 0; vb = Number(b.dl_rate) || 0; }
      else if (key === "ul") { va = Number(a.ul_rate) || 0; vb = Number(b.ul_rate) || 0; }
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
    var el = $("selection-count");
    if (!el) return;
    el.textContent = cnt + " selected";
    el.classList.toggle("hidden", cnt === 0);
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

  function renderTorrents(list) {
    state.torrents = Array.isArray(list) ? list : [];
    recordTorrentHistories(state.torrents);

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
    for (var c = 0; c < state.torrents.length; c++) {
      var ct = state.torrents[c];
      var cid = ct.id || ct.infohash || "";
      if (cid) presentIds[cid] = true;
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
    updateSortIndicators();

    var view = getFilteredSortedTorrents();
    var tbody = $("torrents-tbody");
    if (!tbody) return;
    tbody.innerHTML = "";
    if (view.length === 0) {
      if ($("chk-select-all")) $("chk-select-all").checked = false;
      var emptyRow = document.createElement("tr");
      var emptyTd = makeEl(
        "td",
        "empty-cell",
        state.torrents.length === 0
          ? "No active items. Click \"+ New Torrent\" to start."
          : "No items match current filter."
      );
      emptyTd.setAttribute("colspan", "11");
      emptyRow.appendChild(emptyTd);
      tbody.appendChild(emptyRow);
      return;
    }

    var allChecked = view.length > 0;
    for (var i = 0; i < view.length; i++) {
      (function(t) {
        var tid = t.id || t.infohash || "";
        var cls = classifyTorrent(t);
        var tr = document.createElement("tr");
        tr.className = "torrent-row" + (state.inspectorId === tid ? " selected-row" : "");
        tr.addEventListener("click", function() { openInspector(tid); });

        var tdChk = document.createElement("td");
        var chk = document.createElement("input");
        chk.type = "checkbox";
        chk.setAttribute("aria-label", "Select " + (t.name || tid));
        chk.checked = Boolean(state.selectedIds[tid]);
        if (!chk.checked) allChecked = false;
        chk.addEventListener("click", function(ev) { ev.stopPropagation(); });
        chk.addEventListener("change", function() {
)JUMPUP_HTML",
    // Chunk 12 (13495 bytes)
    R"JUMPUP_HTML(          if (chk.checked) state.selectedIds[tid] = true;
          else delete state.selectedIds[tid];
          updateSelectionSummary();
        });
        tdChk.appendChild(chk);
        tr.appendChild(tdChk);

        var tdName = document.createElement("td");
        tdName.appendChild(makeEl("div", "torrent-name", t.name || tid));
        var subRow = makeEl("div", "torrent-sub");
        subRow.appendChild(makeEl("span", "", (t.infohash || "").slice(0, 14)));
        if (t.hash_fail_count) {
          subRow.appendChild(makeEl("span", "pill pill-err", "hash fails: " + t.hash_fail_count));
        }
        tdName.appendChild(subRow);
        tr.appendChild(tdName);

        tr.appendChild(makeEl("td", "mono num-cell", t.total_bytes ? fmtBytes(t.total_bytes) : "—"));

        var tdProg = document.createElement("td");
        var pct = Math.min(100, Math.max(0, (Number(t.progress) || 0) * 100));
        tdProg.appendChild(makeEl("div", "mono num-cell", pct.toFixed(1) + "%"));
        var pTrack = makeEl("div", "bar-track");
        pTrack.style.marginTop = "3px";
        var pFill = makeEl("div", "bar-fill" + (cls.seeding || cls.completed ? " bar-fill-ok" : (cls.checking ? " bar-fill-warn" : "")));
        pFill.style.width = pct.toFixed(1) + "%";
        pTrack.appendChild(pFill);
        tdProg.appendChild(pTrack);
        tr.appendChild(tdProg);

        var tdState = document.createElement("td");
        tdState.appendChild(makeEl("span", cls.pillCls, cls.label));
        tr.appendChild(tdState);

        tr.appendChild(makeEl("td", "mono num-cell", String(t.active_peers || 0)));
        tr.appendChild(makeEl("td", "mono num-cell", Number(t.dl_rate) > 0 ? fmtRate(t.dl_rate) : ""));
        tr.appendChild(makeEl("td", "mono num-cell", Number(t.ul_rate) > 0 ? fmtRate(t.ul_rate) : ""));
        tr.appendChild(makeEl("td", "mono num-cell", (cls.seeding || cls.paused) ? "" : fmtEta(t.eta_sec)));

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
            var chip = makeEl("span", "wan-chip");
            var dot = makeEl("span", "swatch");
            dot.style.width = "6px";
            dot.style.height = "6px";
            dot.style.background = col;
            chip.appendChild(dot);
            var wIface = findInterfaceByName(wk);
            chip.appendChild(document.createTextNode(friendlyIfaceLabel(wIface || wk) + " (" + wk + "): " + cnt));
            badges.appendChild(chip);
          }
          tdWan.appendChild(stack);
          tdWan.appendChild(badges);
        } else {
          tdWan.appendChild(makeEl("span", "muted-text", "—"));
        }
        tr.appendChild(tdWan);

        var tdAct = document.createElement("td");
        tdAct.style.whiteSpace = "nowrap";
        var btnPR = makeEl("button", "btn btn-sm", cls.paused ? "Resume" : "Pause");
        btnPR.type = "button";
        btnPR.style.marginRight = "4px";
        btnPR.addEventListener("click", function(ev) {
          ev.stopPropagation();
          torrentAction(tid, cls.paused ? "resume" : "pause");
        });
        var btnRm = makeEl("button", "btn btn-sm btn-danger", "Remove");
        btnRm.type = "button";
        btnRm.addEventListener("click", function(ev) {
          ev.stopPropagation();
          openConfirmRemove([tid], t.name || tid);
        });
        tdAct.appendChild(btnPR);
        tdAct.appendChild(btnRm);
        tr.appendChild(tdAct);
        tbody.appendChild(tr);
      })(view[i]);
    }
    var selAll = $("chk-select-all");
    if (selAll) selAll.checked = allChecked;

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
      toast("Item " + action + "d", "success");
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
      refreshStatusOnly();
    } catch (err) {
      toast("Bulk " + action + " failed: " + humanizeError(err), "error");
    }
  }

  function openConfirmRemove(ids, label) {
    if (!ids || !ids.length) {
      toast("Select one or more rows to remove", "warn");
      return;
    }
    state.pendingRemoveIds = ids.slice();
    if ($("confirm-delete-files")) $("confirm-delete-files").checked = false;
    if ($("confirm-remove-msg")) {
      $("confirm-remove-msg").textContent = ids.length === 1
        ? ("Remove \"" + (label || ids[0]) + "\" from JumpUp?")
        : ("Remove " + ids.length + " selected items from JumpUp?");
    }
    $("confirm-remove-modal").classList.remove("hidden");
  }

  function closeConfirmRemove() {
    state.pendingRemoveIds = [];
    $("confirm-remove-modal").classList.add("hidden");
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
  // Per-Torrent Inspector (General, WAN peers, Speed, Trackers, Peers, Content)
  // ============================================================================

  function switchInspectorTab(tab) {
    state.inspectorTab = tab;
    var panes = ["general", "wan_peers", "speed", "trackers", "peers", "content"];
    for (var i = 0; i < panes.length; i++) {
      var p = panes[i];
      if ($("insp-pane-" + p)) $("insp-pane-" + p).classList.toggle("hidden", p !== tab);
      if ($("insp-btn-" + p)) $("insp-btn-" + p).classList.toggle("active", p === tab);
    }
    if (tab === "speed" && state.inspectorId) {
      renderInspectorSpeedChart(state.inspectorId);
    }
    if (tab === "wan_peers" && state.inspectorData) {
      renderInspectorWanPeers(state.inspectorData);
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
      track.style.width = "120px";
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

      tr.appendChild(makeEl("td", "mono", iface ? fmtRate(iface.rx_bps || 0) : "--"));
      tr.appendChild(makeEl("td", "mono", iface ? fmtRate(iface.tx_bps || 0) : "--"));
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
)JUMPUP_HTML",
    // Chunk 13 (13472 bytes)
    R"JUMPUP_HTML(      var slotIdx = maxSlots - n + j;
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
    if ($("insp-title")) $("insp-title").textContent = sum.name || state.inspectorId;
    if ($("insp-subtitle")) $("insp-subtitle").textContent = sum.infohash || "";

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
      addKv("State", classifyTorrent(sum).label + " (" + (sum.state || "--") + ")");
      addKv("Verified / Total", fmtBytes(sum.verified_bytes || 0) + " / " + fmtBytes(sum.total_bytes || 0));
      addKv("Speeds (DL / UL)", fmtRate(sum.dl_rate || 0) + " / " + fmtRate(sum.ul_rate || 0));
      addKv("Hash Fails / ETA", String(sum.hash_fail_count || 0) + " / " + fmtEta(sum.eta_sec));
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

  function openAddModal() {
    $("add-torrent-modal").classList.remove("hidden");
  }

  function closeAddModal() {
    $("add-torrent-modal").classList.add("hidden");
  }

  function openSettingsModal() {
    state.modSettingsDirty = false;
    if (state.general) renderGeneralSettings(state.general);
    $("settings-modal").classList.remove("hidden");
  }

  function closeSettingsModal() {
    state.modSettingsDirty = false;
    $("settings-modal").classList.add("hidden");
  }

  function handleSelectedFile(file) {
    if (!file || typeof FileReader === "undefined") {
      clearSelectedFile();
      return;
    }
    var reader = new FileReader();
    reader.onload = function() {
      var res = String(reader.result || "");
      var comma = res.indexOf(",");
      state.selectedBase64 = comma >= 0 ? res.slice(comma + 1) : res;
      state.selectedFileName = file.name || "selected.torrent";
      if ($("file-chosen-name")) $("file-chosen-name").textContent = state.selectedFileName;
      if ($("btn-clear-file")) $("btn-clear-file").classList.remove("hidden");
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
      closeAddModal();
      toast("Added: " + ((res && (res.name || res.infohash)) || "OK"), "success");
      refreshTorrents();
      refreshStatusOnly();
    } catch (err) {
      toast("Add failed: " + humanizeError(err), "error");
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
    var diskWarnEl = $(prefix + "-disk-warn-mib");
    var diskWarnMib = diskWarnEl ? Number(diskWarnEl.value) : 1024;
    if (!isFinite(dlKib) || dlKib < 0 || !isFinite(ulKib) || ulKib < 0) {
      toast("Rate limits must be >= 0", "error");
      return;
    }
    if (!isFinite(maxConn) || maxConn < 0 || !isFinite(maxConnItem) || maxConnItem < 0) {
      toast("Connection limits must be >= 0", "error");
      return;
    }
    if (!isFinite(diskWarnMib) || diskWarnMib < 0) {
      toast("Disk warning threshold must be >= 0", "error");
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
)JUMPUP_HTML",
    // Chunk 14 (13439 bytes)
    R"JUMPUP_HTML(      if (closeModalOnSuccess) closeSettingsModal();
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
        errEl.textContent = "Enter an API token or both username and password.";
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
    var g = state.general || {};
    if ($("onb-save-dir")) $("onb-save-dir").value = g.save_dir || "";
    if ($("onb-enable-upnp")) $("onb-enable-upnp").checked = Boolean(g.enable_upnp);
    if ($("onb-enable-natpmp")) $("onb-enable-natpmp").checked = Boolean(g.enable_natpmp);
    if ($("onb-enable-notifications")) $("onb-enable-notifications").checked = g.enable_notifications !== false;
    setOnboardingStep(1);
    modal.classList.remove("hidden");
  }

  function closeOnboardingModal() {
    var modal = $("onboarding-modal");
    if (modal) modal.classList.add("hidden");
  }

  function renderOnboardingWans() {
    var listEl = $("onb-wan-list");
    if (!listEl) return;
    listEl.innerHTML = "";
    var ifaces = state.interfaces || [];
    if (!ifaces.length) {
      listEl.appendChild(makeEl("div", "empty-cell", "No connections detected yet. Downloads stay paused until a connection is available."));
      return;
    }
    for (var i = 0; i < ifaces.length; i++) {
      (function(iface) {
        var name = iface.ifname || iface.name || "unknown";
        var routeId = iface.native_id || iface.ifname || iface.name || name;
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
        left.appendChild(makeEl("span", hs.cls, hs.label));
        top.appendChild(left);

        var btnEn = makeEl("button", isDisabled ? "btn btn-sm btn-success" : "btn btn-sm btn-danger", isDisabled ? "Enable" : "Disable");
        btnEn.type = "button";
        btnEn.setAttribute("data-onb-toggle", name);
        btnEn.addEventListener("click", async function() {
          var action = isDisabled ? "enable" : "disable";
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
        metLbl.appendChild(metChk);
        metLbl.appendChild(document.createTextNode("Metered / Cellular"));
        ctrls.appendChild(metLbl);

        var capWrap = makeEl("div", "onb-cap-wrap");
        capWrap.appendChild(makeEl("span", "", "Cap (MiB, 0=none):"));
        var capInp = document.createElement("input");
        capInp.type = "number";
        capInp.min = "0";
        capInp.value = String(capMb);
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
            toast("Updated " + name + " metered policy", "success");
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
    addRow("Save Directory", saveDir || "(default)");
    addRow("UPnP / NAT-PMP", (upnp ? "UPnP On" : "UPnP Off") + " \u00b7 " + (natpmp ? "NAT-PMP On" : "NAT-PMP Off"));
    addRow("Desktop Notifications", notif ? "Enabled" : "Disabled");
    addRow("Enabled Connections", enabledWans.length ? enabledWans.join(", ") : "None");
    addRow("Metered Connections", meteredWans.length ? meteredWans.join(", ") : "None");
  }

  async function submitOnboardingComplete(skipped) {
    var saveDir = $("onb-save-dir") ? $("onb-save-dir").value.trim() : "";
    if (!skipped && !saveDir) {
      toast("Enter a download save directory", "warn");
      setOnboardingStep(1);
      return;
    }
    var payload = skipped
      ? { skipped: true }
      : {
          skipped: false,
          save_dir: saveDir,
          enable_upnp: Boolean($("onb-enable-upnp") && $("onb-enable-upnp").checked),
)JUMPUP_HTML",
    // Chunk 15 (13483 bytes)
    R"JUMPUP_HTML(          enable_natpmp: Boolean($("onb-enable-natpmp") && $("onb-enable-natpmp").checked),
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
    if ($("confirm-quit-modal")) $("confirm-quit-modal").classList.remove("hidden");
  }

  function closeQuitModal() {
    if ($("confirm-quit-modal")) $("confirm-quit-modal").classList.add("hidden");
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
          var lbl = makeEl("span", "dir-item-label", sc.label);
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
            left.appendChild(makeEl("span", "mono muted-text", "[dir]"));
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
    state.dirPickerTargetId = targetInputId || "";
    if ($("dir-new-name")) $("dir-new-name").value = "";
    var targetEl = targetInputId ? $(targetInputId) : null;
    var initPath = targetEl ? targetEl.value.trim() : "";
    modal.classList.remove("hidden");
    loadDirBrowser(initPath);
  }

  function closeDirPicker() {
    var modal = $("dir-picker-modal");
    if (modal) modal.classList.add("hidden");
    state.dirPickerTargetId = "";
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
      // Daemon may close connection right after accepting shutdown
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
      var d = makeEl("td", "empty-cell", "No log entries match current filter.");
      d.setAttribute("colspan", "6");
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
    // Chunk 16 (13469 bytes)
    R"JUMPUP_HTML(  function renderDiagnostics(d) {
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
    if (tasks[1].status === "fulfilled" && tasks[1].value) { anyOk = true; renderInterfaces(tasks[1].value.interfaces || tasks[1].value); }
    if (tasks[2].status === "fulfilled" && tasks[2].value) { anyOk = true; renderTorrents(tasks[2].value.torrents || tasks[2].value); }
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
    if (snap.interfaces) renderInterfaces(snap.interfaces);
    if (snap.torrents) renderTorrents(snap.torrents);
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

  function bindEvents() {
    $("btn-theme-toggle").addEventListener("click", function() {
      var cur = document.documentElement.getAttribute("data-theme") || "dark";
      applyTheme(cur === "dark" ? "light" : "dark");
    });
    $("btn-refresh-now").addEventListener("click", function() {
      state.tabSettingsDirty = false;
      state.modSettingsDirty = false;
      state.mptcpDirty = false;
      fetchAllCore();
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

    $("btn-open-new-modal").addEventListener("click", openAddModal);
    $("btn-close-new-modal").addEventListener("click", closeAddModal);
    $("btn-cancel-new-modal").addEventListener("click", closeAddModal);
    $("btn-add-torrent").addEventListener("click", submitAddTorrent);
    $("add-torrent-form").addEventListener("submit", function(ev) {
      ev.preventDefault();
      submitAddTorrent();
    });
    $("btn-clear-file").addEventListener("click", clearSelectedFile);
    $("file-picker").addEventListener("change", function(ev) {
      var files = ev.target && ev.target.files;
)JUMPUP_HTML",
    // Chunk 17 (10543 bytes)
    R"JUMPUP_HTML(      handleSelectedFile(files && files[0]);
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
      updateSelectionSummary();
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
          else {
            state.sortKey = key;
            state.sortAsc = true;
          }
          renderTorrents(state.torrents);
        });
      })(sortThs[s]);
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

    var markDirty = function(formEl, key) {
      if (!formEl) return;
      var setDirty = function() { state[key] = true; };
      formEl.addEventListener("input", setDirty);
      formEl.addEventListener("change", setDirty);
    };
    markDirty($("panel-settings-form"), "tabSettingsDirty");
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
            toast("Enter a download save directory", "warn");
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

    document.addEventListener("keydown", function(ev) {
      if (ev.key === "Escape") {
        if ($("dir-picker-modal") && !$("dir-picker-modal").classList.contains("hidden")) closeDirPicker();
        else if ($("confirm-quit-modal") && !$("confirm-quit-modal").classList.contains("hidden")) closeQuitModal();
        else if ($("add-torrent-modal") && !$("add-torrent-modal").classList.contains("hidden")) closeAddModal();
        else if ($("confirm-remove-modal") && !$("confirm-remove-modal").classList.contains("hidden")) closeConfirmRemove();
        else if ($("settings-modal") && !$("settings-modal").classList.contains("hidden")) closeSettingsModal();
        else if (state.inspectorId) closeInspector();
      } else if (ev.key === "/") {
        var active = typeof document !== "undefined" ? document.activeElement : null;
        var tag = active && active.tagName ? active.tagName.toUpperCase() : "";
        if (tag !== "INPUT" && tag !== "TEXTAREA" && tag !== "SELECT") {
          ev.preventDefault();
          var fq = $("filter-query");
          if (fq && typeof fq.focus === "function") fq.focus();
        }
      }
    });
  }

  function boot() {
    initTheme();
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
</script>
</body>
</html>
)JUMPUP_HTML"
};

inline constexpr std::array<std::string_view, 1> kFaviconSvgChunks = {
    // Chunk 0 (986 bytes)
    R"JUMPUP_SVG(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 128 128" width="128" height="128" role="img" aria-label="JumpUp">
  <defs>
    <linearGradient id="jumpupBg" x1="0%" y1="0%" x2="100%" y2="100%">
      <stop offset="0%" stop-color="#0f172a"/>
      <stop offset="100%" stop-color="#1e3a8a"/>
    </linearGradient>
    <linearGradient id="jumpupBolt" x1="0%" y1="0%" x2="100%" y2="100%">
      <stop offset="0%" stop-color="#38bdf8"/>
      <stop offset="100%" stop-color="#22d3ee"/>
    </linearGradient>
  </defs>
  <rect x="8" y="8" width="112" height="112" rx="24" fill="url(#jumpupBg)"/>
  <path d="M28 92 L48 64 L40 64 L54 44" fill="none" stroke="#38bdf8" stroke-width="6" stroke-linecap="round" stroke-linejoin="round" opacity="0.75"/>
  <path d="M100 92 L80 64 L88 64 L74 44" fill="none" stroke="#22d3ee" stroke-width="6" stroke-linecap="round" stroke-linejoin="round" opacity="0.75"/>
  <path d="M64 24 L44 66 L62 66 L54 104 L84 58 L66 58 Z" fill="url(#jumpupBolt)"/>
</svg>
)JUMPUP_SVG"
};

inline constexpr std::array<std::string_view, 1> kManifestWebmanifestChunks = {
    // Chunk 0 (356 bytes)
    R"JUMPUP_MANIFEST({
  "name": "JumpUp",
  "short_name": "JumpUp",
  "description": "Multi-WAN BitTorrent Client",
  "start_url": "/",
  "scope": "/",
  "display": "standalone",
  "background_color": "#17191C",
  "theme_color": "#17191C",
  "icons": [
    {
      "src": "/favicon.svg",
      "sizes": "any",
      "type": "image/svg+xml",
      "purpose": "any"
    }
  ]
}
)JUMPUP_MANIFEST"
};

template <std::size_t N>
[[nodiscard]] inline std::string join_chunks(
    const std::array<std::string_view, N>& chunks) {
    std::size_t total = 0;
    for (const auto chunk : chunks) {
        total += chunk.size();
    }
    std::string out;
    out.reserve(total);
    for (const auto chunk : chunks) {
        out.append(chunk);
    }
    return out;
}

}  // namespace detail

[[nodiscard]] inline std::string_view dashboard_html() {
    static const std::string assembled = detail::join_chunks(detail::kDashboardHtmlChunks);
    return assembled;
}

[[nodiscard]] inline std::string_view favicon_svg() {
    static const std::string assembled = detail::join_chunks(detail::kFaviconSvgChunks);
    return assembled;
}

[[nodiscard]] inline std::string_view manifest_webmanifest() {
    static const std::string assembled = detail::join_chunks(detail::kManifestWebmanifestChunks);
    return assembled;
}

}  // namespace jumpup::ui
