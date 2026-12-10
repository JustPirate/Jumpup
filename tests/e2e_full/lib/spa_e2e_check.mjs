#!/usr/bin/env node
/**
 * Pure Node.js (v26+ stdlib) headless Web Dashboard SPA verifier for JumpUp.
 * Uses ONLY node:vm, node:process, and global fetch / WebSocket.
 *
 * Usage:
 *   node spa_e2e_check.mjs --url http://127.0.0.1:18080 [options]
 *
 * Options:
 *   --url <http://host:port>   Base URL of running JumpUp Web Dashboard (required)
 *   --check-ws                 Verify live WS /api/v1/ws telemetry updates DOM state
 *   --test-controls            Exercise R3 DOM controls (iface enable/disable, magnet add)
 *   --iface <name>             Interface name for --test-controls (default: wan0)
 *   --torrent-magnet <uri>     Optional magnet URI for --test-controls torrent lifecycle
 *   --ws-count <n>             Minimum WS frames to observe with --check-ws (default: 1)
 *   --timeout-ms <ms>          Timeout for async REST/WS settlement (default: 4500)
 *   --verbose                  Print detailed DOM/API/WS diagnostics
 *   -h, --help                 Show usage
 */

import vm from "node:vm";
import process from "node:process";

function usage() {
  process.stdout.write(
    [
      "Usage: node spa_e2e_check.mjs --url <http://host:port> [options]",
      "",
      "Options:",
      "  --url <http://host:port>   Base URL of running JumpUp Web Dashboard (required)",
      "  --check-ws                 Verify live WS /api/v1/ws telemetry updates DOM state",
      "  --test-controls            Exercise R3 DOM controls end-to-end",
      "  --iface <name>             Target interface for --test-controls (default: wan0)",
      "  --torrent-magnet <uri>     Optional magnet URI for torrent add/control test",
      "  --ws-count <n>             Min WS frames to observe (default: 1)",
      "  --timeout-ms <ms>          Async wait timeout in ms (default: 4500)",
      "  --verbose                  Verbose diagnostic logging",
      "  -h, --help                 Show help",
      "",
    ].join("\n")
  );
}

function parseArgs(argv) {
  const opts = {
    url: "",
    checkWs: false,
    testControls: false,
    iface: "wan0",
    torrentMagnet: "",
    wsCount: 1,
    timeoutMs: 4500,
    verbose: false,
  };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === "--url" && i + 1 < argv.length) {
      opts.url = argv[++i];
    } else if (a === "--check-ws") {
      opts.checkWs = true;
    } else if (a === "--test-controls") {
      opts.testControls = true;
    } else if (a === "--iface" && i + 1 < argv.length) {
      opts.iface = argv[++i];
    } else if (a === "--torrent-magnet" && i + 1 < argv.length) {
      opts.torrentMagnet = argv[++i];
    } else if (a === "--ws-count" && i + 1 < argv.length) {
      opts.wsCount = Math.max(1, Number.parseInt(argv[++i], 10) || 1);
    } else if (a === "--timeout-ms" && i + 1 < argv.length) {
      opts.timeoutMs = Math.max(500, Number.parseInt(argv[++i], 10) || 4500);
    } else if (a === "--verbose") {
      opts.verbose = true;
    } else if (a === "-h" || a === "--help") {
      usage();
      process.exit(0);
    } else {
      throw new Error(`Unknown or incomplete argument: ${a}`);
    }
  }
  if (!opts.url) {
    throw new Error("--url is required");
  }
  opts.url = opts.url.replace(/\/+$/, "");
  return opts;
}

function decodeHtmlEntities(str) {
  return String(str)
    .replace(/&lt;/g, "<")
    .replace(/&gt;/g, ">")
    .replace(/&amp;/g, "&")
    .replace(/&quot;/g, '"')
    .replace(/&#39;/g, "'")
    .replace(/&nbsp;/g, " ");
}

function parseAttributes(attrStr) {
  const attrs = Object.create(null);
  if (!attrStr) return attrs;
  const re = /([A-Za-z_:][A-Za-z0-9_.:-]*)(?:\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s"'=<>`]+)))?/g;
  let m;
  while ((m = re.exec(attrStr)) !== null) {
    const name = m[1].toLowerCase();
    const val = m[2] ?? m[3] ?? m[4] ?? "";
    attrs[name] = decodeHtmlEntities(val);
  }
  return attrs;
}

const VOID_TAGS = new Set([
  "area", "base", "br", "col", "embed", "hr", "img", "input",
  "link", "meta", "param", "source", "track", "wbr",
]);

class MockEvent {
  constructor(type, init = {}) {
    this.type = String(type);
    this.bubbles = Boolean(init.bubbles);
    this.cancelable = Boolean(init.cancelable);
    this.defaultPrevented = false;
    this.propagationStopped = false;
    this.target = init.target || null;
    this.currentTarget = null;
    this.detail = init.detail;
    this.key = init.key || "";
  }
  preventDefault() {
    this.defaultPrevented = true;
  }
  stopPropagation() {
    this.propagationStopped = true;
  }
}

class MockClassList {
  constructor(el) {
    this._el = el;
  }
  _tokens() {
    const raw = this._el._attrs.class || "";
    return raw.trim() ? raw.trim().split(/\s+/) : [];
  }
  _setTokens(arr) {
    this._el._attrs.class = arr.join(" ");
  }
  add(...names) {
    const s = new Set(this._tokens());
    for (const n of names) if (n) s.add(String(n));
    this._setTokens([...s]);
  }
  remove(...names) {
    const rm = new Set(names.map(String));
    this._setTokens(this._tokens().filter((t) => !rm.has(t)));
  }
  toggle(name, force) {
    const s = new Set(this._tokens());
    const has = s.has(name);
    const shouldAdd = force !== undefined ? Boolean(force) : !has;
    if (shouldAdd) s.add(name);
    else s.delete(name);
    this._setTokens([...s]);
    return shouldAdd;
  }
  contains(name) {
    return this._tokens().includes(String(name));
  }
  toString() {
    return this._el._attrs.class || "";
  }
}

class MockNode {
  constructor(nodeType, ownerDocument) {
    this.nodeType = nodeType;
    this.ownerDocument = ownerDocument;
    this.parentNode = null;
    this.childNodes = [];
  }
  get children() {
    return this.childNodes.filter((n) => n.nodeType === 1);
  }
  get firstChild() {
    return this.childNodes[0] || null;
  }
  get lastChild() {
    return this.childNodes[this.childNodes.length - 1] || null;
  }
  get nextSibling() {
    if (!this.parentNode) return null;
    const idx = this.parentNode.childNodes.indexOf(this);
    return idx >= 0 && idx + 1 < this.parentNode.childNodes.length
      ? this.parentNode.childNodes[idx + 1]
      : null;
  }
  appendChild(node) {
    if (!node) return node;
    if (node.nodeType === 11) {
      const items = [...node.childNodes];
      for (const ch of items) this.appendChild(ch);
      return node;
    }
    if (node.parentNode) node.parentNode.removeChild(node);
    node.parentNode = this;
    this.childNodes.push(node);
    return node;
  }
  prepend(...nodes) {
    for (let i = nodes.length - 1; i >= 0; i--) {
      const n = typeof nodes[i] === "string" ? this.ownerDocument.createTextNode(nodes[i]) : nodes[i];
      if (n.parentNode) n.parentNode.removeChild(n);
      n.parentNode = this;
      this.childNodes.unshift(n);
    }
  }
  insertBefore(newNode, refNode) {
    if (!refNode) return this.appendChild(newNode);
    if (newNode.parentNode) newNode.parentNode.removeChild(newNode);
    const idx = this.childNodes.indexOf(refNode);
    if (idx === -1) return this.appendChild(newNode);
    newNode.parentNode = this;
    this.childNodes.splice(idx, 0, newNode);
    return newNode;
  }
  removeChild(node) {
    const idx = this.childNodes.indexOf(node);
    if (idx >= 0) {
      this.childNodes.splice(idx, 1);
      node.parentNode = null;
    }
    return node;
  }
  replaceChildren(...nodes) {
    for (const ch of [...this.childNodes]) ch.parentNode = null;
    this.childNodes = [];
    for (const n of nodes) {
      this.appendChild(typeof n === "string" ? this.ownerDocument.createTextNode(n) : n);
    }
  }
  remove() {
    if (this.parentNode) this.parentNode.removeChild(this);
  }
}

class MockText extends MockNode {
  constructor(text, ownerDocument) {
    super(3, ownerDocument);
    this.nodeValue = String(text ?? "");
  }
  get textContent() {
    return this.nodeValue;
  }
  set textContent(v) {
    this.nodeValue = String(v ?? "");
  }
  cloneNode() {
    return new MockText(this.nodeValue, this.ownerDocument);
  }
}

class MockDocumentFragment extends MockNode {
  constructor(ownerDocument) {
    super(11, ownerDocument);
  }
  get textContent() {
    return this.childNodes.map((c) => c.textContent).join("");
  }
  cloneNode(deep = false) {
    const frag = new MockDocumentFragment(this.ownerDocument);
    if (deep) for (const c of this.childNodes) frag.appendChild(c.cloneNode(true));
    return frag;
  }
}

class MockElement extends MockNode {
  constructor(tagName, ownerDocument, attrs = {}) {
    super(1, ownerDocument);
    this.tagName = String(tagName || "div").toUpperCase();
    this.nodeName = this.tagName;
    this._attrs = Object.assign(Object.create(null), attrs);
    this._listeners = new Map();
    this._rawInnerHtml = null;
    this._value = this._attrs.value !== undefined ? String(this._attrs.value) : "";
    this._checked = "checked" in this._attrs;
    this.disabled = "disabled" in this._attrs;
    this.classList = new MockClassList(this);
    this.style = new Proxy(Object.create(null), {
      set(target, prop, val) {
        target[prop] = val;
        return true;
      },
      get(target, prop) {
        if (prop === "setProperty") return (k, v) => { target[k] = v; };
        if (prop === "removeProperty") return (k) => { delete target[k]; };
        return target[prop] ?? "";
      },
    });
    const self = this;
    this.dataset = new Proxy(Object.create(null), {
      get(_t, prop) {
        if (typeof prop !== "string") return undefined;
        const attrName = "data-" + prop.replace(/[A-Z]/g, (m) => "-" + m.toLowerCase());
        return self._attrs[attrName];
      },
      set(_t, prop, val) {
        if (typeof prop !== "string") return false;
        const attrName = "data-" + prop.replace(/[A-Z]/g, (m) => "-" + m.toLowerCase());
        self._attrs[attrName] = String(val);
        return true;
      },
      has(_t, prop) {
        if (typeof prop !== "string") return false;
        const attrName = "data-" + prop.replace(/[A-Z]/g, (m) => "-" + m.toLowerCase());
        return attrName in self._attrs;
      },
      ownKeys() {
        return Object.keys(self._attrs)
          .filter((k) => k.startsWith("data-"))
          .map((k) => k.slice(5).replace(/-([a-z])/g, (_, c) => c.toUpperCase()));
      },
      getOwnPropertyDescriptor(_t, prop) {
        const attrName = "data-" + String(prop).replace(/[A-Z]/g, (m) => "-" + m.toLowerCase());
        if (attrName in self._attrs) {
          return { enumerable: true, configurable: true, value: self._attrs[attrName] };
        }
        return undefined;
      },
    });
  }

  get id() {
    return this._attrs.id || "";
  }
  set id(v) {
    this._attrs.id = String(v);
  }
  get className() {
    return this._attrs.class || "";
  }
  set className(v) {
    this._attrs.class = String(v);
  }
  get type() {
    return this._attrs.type || "";
  }
  set type(v) {
    this._attrs.type = String(v);
  }
  get name() {
    return this._attrs.name || "";
  }
  set name(v) {
    this._attrs.name = String(v);
  }
  get value() {
    return this._value;
  }
  set value(v) {
    this._value = String(v ?? "");
    this._attrs.value = this._value;
  }
  get checked() {
    return this._checked;
  }
  set checked(v) {
    this._checked = Boolean(v);
  }
  get hidden() {
    return "hidden" in this._attrs;
  }
  set hidden(v) {
    if (v) this._attrs.hidden = "";
    else delete this._attrs.hidden;
  }

  getAttribute(k) {
    const key = String(k).toLowerCase();
    return key in this._attrs ? this._attrs[key] : null;
  }
  setAttribute(k, v) {
    const key = String(k).toLowerCase();
    this._attrs[key] = String(v ?? "");
    if (key === "value") this._value = String(v ?? "");
    if (key === "disabled") this.disabled = true;
    if (key === "checked") this._checked = true;
  }
  hasAttribute(k) {
    return String(k).toLowerCase() in this._attrs;
  }
  removeAttribute(k) {
    const key = String(k).toLowerCase();
    delete this._attrs[key];
    if (key === "disabled") this.disabled = false;
    if (key === "checked") this._checked = false;
  }

  get textContent() {
    return this.childNodes.map((c) => c.textContent).join("");
  }
  set textContent(v) {
    this._rawInnerHtml = null;
    for (const c of this.childNodes) c.parentNode = null;
    this.childNodes = [];
    const s = String(v ?? "");
    if (s.length > 0) this.appendChild(new MockText(s, this.ownerDocument));
  }
  get innerText() {
    return this.textContent;
  }
  set innerText(v) {
    this.textContent = v;
  }

  get innerHTML() {
    if (this._rawInnerHtml !== null && this.childNodes.length === 0) {
      return this._rawInnerHtml;
    }
    return this.childNodes
      .map((c) => {
        if (c.nodeType === 3) return c.nodeValue;
        if (c.nodeType === 1) return c.outerHTML;
        return "";
      })
      .join("");
  }

  set innerHTML(htmlStr) {
    for (const c of this.childNodes) c.parentNode = null;
    this.childNodes = [];
    const s = String(htmlStr ?? "");
    this._rawInnerHtml = s;
    if (s.trim()) {
      parseHtmlIntoParent(s, this, this.ownerDocument);
    }
  }

  get outerHTML() {
    const tag = this.tagName.toLowerCase();
    const attrParts = Object.entries(this._attrs).map(([k, v]) =>
      v === "" ? k : `${k}="${String(v).replace(/"/g, "&quot;")}"`
    );
    const open = attrParts.length ? `<${tag} ${attrParts.join(" ")}>` : `<${tag}>`;
    if (VOID_TAGS.has(tag)) return open;
    return `${open}${this.innerHTML}</${tag}>`;
  }

  addEventListener(type, fn) {
    if (typeof fn !== "function") return;
    const key = String(type);
    if (!this._listeners.has(key)) this._listeners.set(key, []);
    const arr = this._listeners.get(key);
    if (!arr.includes(fn)) arr.push(fn);
  }
  removeEventListener(type, fn) {
    const arr = this._listeners.get(String(type));
    if (!arr) return;
    const idx = arr.indexOf(fn);
    if (idx >= 0) arr.splice(idx, 1);
  }
  dispatchEvent(ev) {
    if (!ev.target) ev.target = this;
    let cur = this;
    while (cur) {
      ev.currentTarget = cur;
      const inlineProp = cur[`on${ev.type}`];
      if (typeof inlineProp === "function") {
        inlineProp.call(cur, ev);
      }
      const inlineAttr = cur._attrs && cur._attrs[`on${ev.type}`];
      if (typeof inlineAttr === "string" && inlineAttr.trim() && this.ownerDocument._evalInline) {
        this.ownerDocument._evalInline(inlineAttr, cur, ev);
      }
      if (cur._listeners) {
        const list = [...(cur._listeners.get(ev.type) || [])];
        for (const fn of list) {
          fn.call(cur, ev);
        }
      }
      if (!ev.bubbles || ev.propagationStopped) break;
      cur = cur.parentNode;
    }
    return !ev.defaultPrevented;
  }

  click() {
    if (this.disabled) return;
    if (this.tagName === "INPUT" && (this.type === "checkbox" || this.type === "radio")) {
      this.checked = !this.checked;
      this.dispatchEvent(new MockEvent("change", { bubbles: true, cancelable: true }));
    }
    this.dispatchEvent(new MockEvent("click", { bubbles: true, cancelable: true }));
  }
  submit() {
    this.dispatchEvent(new MockEvent("submit", { bubbles: true, cancelable: true }));
  }
  focus() {}
  blur() {}

  querySelector(selector) {
    return querySelectorAllIn(this, selector)[0] || null;
  }
  querySelectorAll(selector) {
    return querySelectorAllIn(this, selector);
  }
  getElementsByTagName(tag) {
    const t = String(tag).toUpperCase();
    const out = [];
    walkElements(this, (el) => {
      if (t === "*" || el.tagName === t) out.push(el);
    }, false);
    return out;
  }
  getElementsByClassName(cls) {
    const names = String(cls).trim().split(/\s+/).filter(Boolean);
    const out = [];
    walkElements(this, (el) => {
      if (names.every((n) => el.classList.contains(n))) out.push(el);
    }, false);
    return out;
  }
  closest(selector) {
    let cur = this;
    while (cur && cur.nodeType === 1) {
      if (matchesSimpleOrCompound(cur, selector)) return cur;
      cur = cur.parentNode;
    }
    return null;
  }
  cloneNode(deep = false) {
    const cp = new MockElement(this.tagName, this.ownerDocument, this._attrs);
    cp._value = this._value;
    cp._checked = this._checked;
    cp.disabled = this.disabled;
    if (deep) for (const c of this.childNodes) cp.appendChild(c.cloneNode(true));
    return cp;
  }
}

function walkElements(root, cb, includeRoot = false) {
  if (includeRoot && root.nodeType === 1) cb(root);
  for (const ch of root.childNodes || []) {
    if (ch.nodeType === 1) {
      cb(ch);
      walkElements(ch, cb, false);
    }
  }
}

function matchesSingleCompound(el, sel) {
  let s = sel.trim();
  if (!s) return false;
  if (s === "*") return true;
  // Extract attribute selectors [...]
  const attrChecks = [];
  s = s.replace(/\[([^\]]+)\]/g, (_m, inner) => {
    const eqIdx = inner.indexOf("=");
    if (eqIdx === -1) {
      attrChecks.push({ name: inner.trim().toLowerCase(), val: null });
    } else {
      const name = inner.slice(0, eqIdx).trim().toLowerCase();
      let val = inner.slice(eqIdx + 1).trim();
      if ((val.startsWith('"') && val.endsWith('"')) || (val.startsWith("'") && val.endsWith("'"))) {
        val = val.slice(1, -1);
      }
      attrChecks.push({ name, val });
    }
    return "";
  });
  // Extract #id and .class parts and optional leading tag
  let tag = "";
  const idChecks = [];
  const classChecks = [];
  const tagM = s.match(/^[A-Za-z0-9_-]+/);
  if (tagM) {
    tag = tagM[0].toUpperCase();
    s = s.slice(tagM[0].length);
  }
  const tokenRe = /([#.])([A-Za-z0-9_-]+)/g;
  let tm;
  while ((tm = tokenRe.exec(s)) !== null) {
    if (tm[1] === "#") idChecks.push(tm[2]);
    else classChecks.push(tm[2]);
  }
  if (tag && el.tagName !== tag) return false;
  for (const id of idChecks) if (el.id !== id) return false;
  for (const cl of classChecks) if (!el.classList.contains(cl)) return false;
  for (const ac of attrChecks) {
    const has = el.hasAttribute(ac.name);
    if (!has) return false;
    if (ac.val !== null && el.getAttribute(ac.name) !== ac.val) return false;
  }
  return true;
}

function matchesComplexSelector(el, selector) {
  const parts = selector.trim().replace(/\s*>\s*/g, " > ").split(/\s+/);
  if (parts.length === 0) return false;
  if (!matchesSingleCompound(el, parts[parts.length - 1])) return false;
  let idx = parts.length - 2;
  let cur = el.parentNode;
  while (idx >= 0) {
    if (parts[idx] === ">") {
      idx--;
      if (idx < 0 || !cur || cur.nodeType !== 1 || !matchesSingleCompound(cur, parts[idx])) return false;
      cur = cur.parentNode;
      idx--;
    } else {
      while (cur && cur.nodeType === 1 && !matchesSingleCompound(cur, parts[idx])) {
        cur = cur.parentNode;
      }
      if (!cur || cur.nodeType !== 1) return false;
      cur = cur.parentNode;
      idx--;
    }
  }
  return true;
}

function matchesSimpleOrCompound(el, selector) {
  return selector
    .split(",")
    .map((s) => s.trim())
    .filter(Boolean)
    .some((part) => matchesComplexSelector(el, part));
}

function querySelectorAllIn(root, selector) {
  const parts = String(selector)
    .split(",")
    .map((s) => s.trim())
    .filter(Boolean);
  const out = [];
  const seen = new Set();
  walkElements(root, (el) => {
    for (const part of parts) {
      if (matchesComplexSelector(el, part) && !seen.has(el)) {
        seen.add(el);
        out.push(el);
        break;
      }
    }
  }, false);
  return out;
}

function parseHtmlIntoParent(html, rootParent, doc) {
  const stack = [rootParent];
  const tokenRe = /<!doctype[^>]*>|<!--[\s\S]*?-->|<\/([A-Za-z][A-Za-z0-9:-]*)\s*>|<([A-Za-z][A-Za-z0-9:-]*)(\s+[^<>]*?)?\s*(\/?)>/gi;
  let lastIndex = 0;
  let m;
  while ((m = tokenRe.exec(html)) !== null) {
    if (m.index > lastIndex) {
      const txt = decodeHtmlEntities(html.slice(lastIndex, m.index));
      if (txt) stack[stack.length - 1].appendChild(new MockText(txt, doc));
    }
    lastIndex = tokenRe.lastIndex;
    if (m[0].startsWith("<!--") || m[0].toLowerCase().startsWith("<!doctype")) {
      continue;
    }
    if (m[1]) {
      const closeTag = m[1].toUpperCase();
      for (let i = stack.length - 1; i >= 1; i--) {
        if (stack[i].tagName === closeTag) {
          stack.length = i;
          break;
        }
      }
      continue;
    }
    const tag = m[2].toLowerCase();
    const attrs = parseAttributes(m[3] || "");
    const selfClose = Boolean(m[4]) || VOID_TAGS.has(tag);
    const el = new MockElement(tag, doc, attrs);
    stack[stack.length - 1].appendChild(el);

    if ((tag === "script" || tag === "style") && !selfClose) {
      const endTagRe = new RegExp(`</${tag}\\s*>`, "i");
      const rest = html.slice(lastIndex);
      const endMatch = endTagRe.exec(rest);
      if (endMatch) {
        const inner = rest.slice(0, endMatch.index);
        if (inner) el.appendChild(new MockText(inner, doc));
        lastIndex += endMatch.index + endMatch[0].length;
        tokenRe.lastIndex = lastIndex;
        continue;
      }
    }

    if (!selfClose) {
      stack.push(el);
    }
  }
  if (lastIndex < html.length) {
    const tail = decodeHtmlEntities(html.slice(lastIndex));
    if (tail) stack[stack.length - 1].appendChild(new MockText(tail, doc));
  }
}

class MockDocument {
  constructor() {
    this.nodeType = 9;
    this.readyState = "loading";
    this.documentElement = new MockElement("html", this);
    this.head = new MockElement("head", this);
    this.body = new MockElement("body", this);
    this.documentElement.appendChild(this.head);
    this.documentElement.appendChild(this.body);
    this._listeners = new Map();
    this._evalInline = null;
  }
  createElement(tag) {
    return new MockElement(tag, this);
  }
  createElementNS(_ns, tag) {
    return new MockElement(tag, this);
  }
  createTextNode(text) {
    return new MockText(text, this);
  }
  createDocumentFragment() {
    return new MockDocumentFragment(this);
  }
  getElementById(id) {
    let found = null;
    walkElements(this.documentElement, (el) => {
      if (!found && el.id === String(id)) found = el;
    }, true);
    return found;
  }
  querySelector(sel) {
    return querySelectorAllIn(this.documentElement, sel)[0] || null;
  }
  querySelectorAll(sel) {
    return querySelectorAllIn(this.documentElement, sel);
  }
  getElementsByTagName(tag) {
    return this.documentElement.getElementsByTagName(tag);
  }
  getElementsByClassName(cls) {
    return this.documentElement.getElementsByClassName(cls);
  }
  addEventListener(type, fn) {
    if (typeof fn !== "function") return;
    if (!this._listeners.has(type)) this._listeners.set(type, []);
    this._listeners.get(type).push(fn);
  }
  removeEventListener(type, fn) {
    const arr = this._listeners.get(type);
    if (!arr) return;
    const idx = arr.indexOf(fn);
    if (idx >= 0) arr.splice(idx, 1);
  }
  dispatchEvent(ev) {
    ev.target = this;
    ev.currentTarget = this;
    for (const fn of [...(this._listeners.get(ev.type) || [])]) {
      fn.call(this, ev);
    }
    return !ev.defaultPrevented;
  }
}

function resolveHttpUrl(input, baseUrl) {
  if (typeof input === "string") {
    return new URL(input, baseUrl).toString();
  }
  if (input instanceof URL) return input.toString();
  if (input && typeof input.url === "string") return new URL(input.url, baseUrl).toString();
  return String(input);
}

function resolveWsUrl(input, baseUrl) {
  const httpBase = new URL(baseUrl);
  const wsProto = httpBase.protocol === "https:" ? "wss:" : "ws:";
  if (typeof input === "string" && (input.startsWith("ws://") || input.startsWith("wss://"))) {
    return input;
  }
  const u = new URL(String(input), baseUrl);
  u.protocol = wsProto;
  return u.toString();
}

async function fetchText(url) {
  const res = await fetch(url);
  if (!res.ok) {
    throw new Error(`HTTP ${res.status} fetching ${url}`);
  }
  return { res, text: await res.text() };
}

function checkR3Coverage(html, scriptsText, doc) {
  const combined = [
    html,
    doc.body.innerHTML,
    doc.body.textContent,
    ...scriptsText,
  ]
    .join("\n")
    .toLowerCase();

  const missing = [];
  const checkAny = (label, patterns) => {
    if (!patterns.some((p) => (p instanceof RegExp ? p.test(combined) : combined.includes(p)))) {
      missing.push(label);
    }
  };

  // Global stats bar
  checkAny("global stats bar (dl/ul rate, peers, torrents, verified bytes)", [
    /dl[_ -]?rate|download/i,
  ]);
  checkAny("global stats bar upload/peers", [
    /ul[_ -]?rate|upload/i,
  ]);
  checkAny("verified bytes / active peers telemetry", [
    /verified|peers/,
  ]);
  // Per-WAN cards + health state + throughput/RTT
  checkAny("interface status / per-WAN cards (/api/v1/interfaces)", [
    "/api/v1/interfaces",
  ]);
  // Enable / disable interface toggle
  checkAny("interface enable/disable control", [
    /\/enable|\/disable/,
    /(?=.*\benable\b)(?=.*\bdisable\b)/s,
  ]);
  // Metered policy control
  checkAny("metered policy control", [
    /metered/,
  ]);
  // Torrent lifecycle controls (add, pause, resume, remove)
  checkAny("torrent API binding (/api/v1/torrents)", [
    "/api/v1/torrents",
  ]);
  checkAny("torrent pause/resume/remove controls", [
    /pause/,
  ]);
  checkAny("torrent resume control", [
    /resume/,
  ]);
  checkAny("torrent remove control", [
    /remove/,
  ]);
  // Alerts & diagnostics panels
  checkAny("alerts panel (/api/v1/alerts)", [
    "/api/v1/alerts",
  ]);
  checkAny("diagnostics panel (/api/v1/diagnostics)", [
    "/api/v1/diagnostics",
  ]);
  // MPTCP tunnel toggle
  checkAny("MPTCP tunnel control (/api/v1/mptcp)", [
    "/api/v1/mptcp",
  ]);
  // WebSocket live telemetry
  checkAny("WebSocket /api/v1/ws client subscription", [
    "/api/v1/ws",
  ]);

  if (missing.length > 0) {
    throw new Error(`SPA missing required R3 dashboard elements/bindings: ${missing.join("; ")}`);
  }
}

async function pollUntil(fn, timeoutMs, intervalMs = 50) {
  const deadline = Date.now() + timeoutMs;
  while (Date.now() < deadline) {
    const val = await fn();
    if (val) return val;
    await new Promise((r) => setTimeout(r, intervalMs));
  }
  return await fn();
}

async function runCheck(opts) {
  const log = (...args) => {
    if (opts.verbose) process.stderr.write(`[spa_e2e_check] ${args.join(" ")}\n`);
  };

  // 1. Fetch GET /
  const { res: rootRes, text: html } = await fetchText(`${opts.url}/`);
  if (!html || html.trim().length < 32) {
    throw new Error(`GET / returned empty or trivially small HTML (${html.length} bytes)`);
  }
  const ctype = (rootRes.headers.get("content-type") || "").toLowerCase();
  if (ctype && !ctype.includes("html")) {
    throw new Error(`GET / unexpected Content-Type '${ctype}'`);
  }
  if (!/<html|<!doctype/i.test(html)) {
    throw new Error("GET / body missing <html or <!doctype");
  }
  log(`Fetched GET / (${html.length} bytes, content-type=${ctype || "unset"})`);

  // 2. Build DOM from HTML (avoid duplicate <html>/<body> wrappers)
  const doc = new MockDocument();
  doc.documentElement.replaceChildren();
  const frag = doc.createDocumentFragment();
  parseHtmlIntoParent(html, frag, doc);
  const parsedHtmlEl = frag.children.find((c) => c.tagName === "HTML");
  if (parsedHtmlEl) {
    for (const ch of [...parsedHtmlEl.childNodes]) {
      doc.documentElement.appendChild(ch);
    }
  } else {
    for (const ch of [...frag.childNodes]) {
      doc.documentElement.appendChild(ch);
    }
  }
  let headEl = doc.documentElement.children.find((c) => c.tagName === "HEAD");
  if (!headEl) {
    headEl = doc.createElement("head");
    doc.documentElement.prepend(headEl);
  }
  let bodyEl = doc.documentElement.children.find((c) => c.tagName === "BODY");
  if (!bodyEl) {
    bodyEl = doc.createElement("body");
    for (const ch of [...doc.documentElement.childNodes]) {
      if (ch !== headEl) bodyEl.appendChild(ch);
    }
    doc.documentElement.appendChild(bodyEl);
  }
  doc.head = headEl;
  doc.body = bodyEl;

  // Verify local stylesheet assets if referenced
  for (const link of doc.querySelectorAll("link")) {
    const rel = (link.getAttribute("rel") || "").toLowerCase();
    const href = link.getAttribute("href") || "";
    if (rel === "stylesheet" && href && !/^https?:\/\//i.test(href)) {
      const cssUrl = resolveHttpUrl(href, `${opts.url}/`);
      const { text: cssText } = await fetchText(cssUrl);
      if (!cssText.trim()) throw new Error(`Empty CSS asset: ${cssUrl}`);
      log(`Verified CSS asset ${cssUrl} (${cssText.length} bytes)`);
    }
  }

  // 3. Collect and compile all scripts via node:vm Script
  const scriptEls = doc.querySelectorAll("script");
  const compiledScripts = [];
  const rawScriptTexts = [];
  let inlineCount = 0;

  for (const sc of scriptEls) {
    const stype = (sc.getAttribute("type") || "").trim().toLowerCase();
    if (stype === "application/json" || stype === "importmap") continue;
    const src = sc.getAttribute("src");
    if (src) {
      if (/^https?:\/\//i.test(src) && !src.startsWith(opts.url)) {
        throw new Error(`External non-local script reference disallowed in offline SPA: ${src}`);
      }
      const jsUrl = resolveHttpUrl(src, `${opts.url}/`);
      const { text: jsCode } = await fetchText(jsUrl);
      if (!jsCode.trim()) throw new Error(`Empty JS asset: ${jsUrl}`);
      rawScriptTexts.push(jsCode);
      compiledScripts.push(new vm.Script(jsCode, { filename: jsUrl }));
      log(`Compiled external script ${jsUrl} (${jsCode.length} bytes)`);
    } else {
      const jsCode = sc.textContent || "";
      if (jsCode.trim()) {
        inlineCount++;
        rawScriptTexts.push(jsCode);
        compiledScripts.push(new vm.Script(jsCode, { filename: `inline-script-${inlineCount}.js` }));
        log(`Compiled inline script #${inlineCount} (${jsCode.length} bytes)`);
      }
    }
  }

  if (compiledScripts.length === 0) {
    throw new Error("SPA HTML contains zero executable <script> tags");
  }

  // 4. Prepare sandboxed window/document with live fetch & WebSocket
  const activeTimers = new Set();
  const activeIntervals = new Set();
  const openSockets = [];
  const apiCalls = [];
  const wsMessages = [];
  const wsUrlsOpened = [];
  const runtimeErrors = [];
  const windowListeners = new Map();
  const storageMap = new Map();
  const sessionStorageMap = new Map();

  const makeStorage = (map) => ({
    getItem: (k) => (map.has(String(k)) ? map.get(String(k)) : null),
    setItem: (k, v) => { map.set(String(k), String(v)); },
    removeItem: (k) => { map.delete(String(k)); },
    clear: () => { map.clear(); },
  });

  const sandbox = {
    document: doc,
    location: new URL(`${opts.url}/`),
    navigator: { userAgent: "JumpUp-SPA-E2E-Node/1.0", language: "en-US" },
    history: { replaceState() {}, pushState() {} },
    localStorage: makeStorage(storageMap),
    sessionStorage: makeStorage(sessionStorageMap),
    URL,
    URLSearchParams,
    Headers,
    Request,
    Response,
    AbortController,
    TextEncoder,
    TextDecoder,
    Event: MockEvent,
    CustomEvent: MockEvent,
    MouseEvent: MockEvent,
    KeyboardEvent: MockEvent,
    atob: (s) => Buffer.from(String(s), "base64").toString("binary"),
    btoa: (s) => Buffer.from(String(s), "binary").toString("base64"),
    console: {
      log: (...a) => log("[spa:log]", ...a),
      info: (...a) => log("[spa:info]", ...a),
      warn: (...a) => log("[spa:warn]", ...a),
      error: (...a) => {
        log("[spa:error]", ...a);
      },
      debug: (...a) => log("[spa:debug]", ...a),
    },
    setTimeout(fn, ms, ...args) {
      const id = globalThis.setTimeout(() => {
        activeTimers.delete(id);
        try {
          if (typeof fn === "function") fn(...args);
        } catch (err) {
          runtimeErrors.push(err);
        }
      }, ms);
      activeTimers.add(id);
      return id;
    },
    clearTimeout(id) {
      activeTimers.delete(id);
      globalThis.clearTimeout(id);
    },
    setInterval(fn, ms, ...args) {
      const id = globalThis.setInterval(() => {
        try {
          if (typeof fn === "function") fn(...args);
        } catch (err) {
          runtimeErrors.push(err);
        }
      }, Math.max(10, Number(ms) || 1000));
      activeIntervals.add(id);
      return id;
    },
    clearInterval(id) {
      activeIntervals.delete(id);
      globalThis.clearInterval(id);
    },
    requestAnimationFrame(cb) {
      return sandbox.setTimeout(() => cb(Date.now()), 16);
    },
    cancelAnimationFrame(id) {
      sandbox.clearTimeout(id);
    },
    addEventListener(type, fn) {
      if (typeof fn !== "function") return;
      if (!windowListeners.has(type)) windowListeners.set(type, []);
      windowListeners.get(type).push(fn);
    },
    removeEventListener(type, fn) {
      const arr = windowListeners.get(type);
      if (!arr) return;
      const idx = arr.indexOf(fn);
      if (idx >= 0) arr.splice(idx, 1);
    },
    dispatchEvent(ev) {
      ev.target = sandbox;
      ev.currentTarget = sandbox;
      for (const fn of [...(windowListeners.get(ev.type) || [])]) {
        fn.call(sandbox, ev);
      }
      return true;
    },
    alert: () => {},
    confirm: () => true,
    prompt: () => "",
    fetch: async (input, init = {}) => {
      const resolved = resolveHttpUrl(input, `${opts.url}/`);
      const method = (init && init.method ? init.method : "GET").toUpperCase();
      const rec = { method, url: resolved, status: 0, ts: Date.now() };
      apiCalls.push(rec);
      const resp = await globalThis.fetch(resolved, init);
      rec.status = resp.status;
      log(`fetch ${method} ${resolved} -> ${resp.status}`);
      return resp;
    },
    WebSocket: class WrappedWebSocket {
      static CONNECTING = 0;
      static OPEN = 1;
      static CLOSING = 2;
      static CLOSED = 3;

      constructor(wsInput, protocols) {
        const resolved = resolveWsUrl(wsInput, `${opts.url}/`);
        wsUrlsOpened.push(resolved);
        log(`SPA opening WebSocket: ${resolved}`);
        const ws = protocols !== undefined
          ? new globalThis.WebSocket(resolved, protocols)
          : new globalThis.WebSocket(resolved);
        this._ws = ws;
        openSockets.push(ws);

        this.onopen = null;
        this.onmessage = null;
        this.onerror = null;
        this.onclose = null;
        this._listeners = new Map();

        ws.addEventListener("open", (ev) => {
          try {
            if (typeof this.onopen === "function") this.onopen(ev);
            for (const fn of this._listeners.get("open") || []) fn.call(this, ev);
          } catch (err) {
            runtimeErrors.push(err);
          }
        });
        ws.addEventListener("message", (ev) => {
          wsMessages.push({ ts: Date.now(), data: ev.data });
          try {
            if (typeof this.onmessage === "function") this.onmessage(ev);
            for (const fn of this._listeners.get("message") || []) fn.call(this, ev);
          } catch (err) {
            runtimeErrors.push(err);
          }
        });
        ws.addEventListener("error", (ev) => {
          try {
            if (typeof this.onerror === "function") this.onerror(ev);
            for (const fn of this._listeners.get("error") || []) fn.call(this, ev);
          } catch (err) {
            runtimeErrors.push(err);
          }
        });
        ws.addEventListener("close", (ev) => {
          try {
            if (typeof this.onclose === "function") this.onclose(ev);
            for (const fn of this._listeners.get("close") || []) fn.call(this, ev);
          } catch (err) {
            runtimeErrors.push(err);
          }
        });
      }
      get readyState() { return this._ws.readyState; }
      get url() { return this._ws.url; }
      send(data) { return this._ws.send(data); }
      close(code, reason) { return this._ws.close(code, reason); }
      addEventListener(t, fn) {
        if (!this._listeners.has(t)) this._listeners.set(t, []);
        this._listeners.get(t).push(fn);
      }
      removeEventListener(t, fn) {
        const arr = this._listeners.get(t);
        if (!arr) return;
        const idx = arr.indexOf(fn);
        if (idx >= 0) arr.splice(idx, 1);
      }
    },
  };
  sandbox.window = sandbox;
  sandbox.self = sandbox;
  sandbox.globalThis = sandbox;

  const ctx = vm.createContext(sandbox);
  doc._evalInline = (code, thisArg, ev) => {
    try {
      const fn = vm.runInContext(`(function(event){${code}})`, ctx);
      fn.call(thisArg, ev);
    } catch (err) {
      runtimeErrors.push(err);
    }
  };

  try {
    // 5. Execute SPA scripts in context
    for (const script of compiledScripts) {
      script.runInContext(ctx);
    }
    doc.readyState = "interactive";
    doc.dispatchEvent(new MockEvent("DOMContentLoaded", { bubbles: true }));
    doc.readyState = "complete";
    sandbox.dispatchEvent(new MockEvent("load", { bubbles: false }));

    // Fetch authoritative interface list to know what live DOM should render
    const { text: ifacesRaw } = await fetchText(`${opts.url}/api/v1/interfaces`);
    const ifacesParsed = JSON.parse(ifacesRaw);
    const ifaceItems = Array.isArray(ifacesParsed) ? ifacesParsed : (ifacesParsed.interfaces || []);
    const activeIfaceNames = ifaceItems.map((it) => it.ifname || it.name).filter(Boolean);

    // Wait for initial async fetch() calls, live DOM rendering, and WS messages (if requested)
    await pollUntil(async () => {
      const fetchesDone = apiCalls.length > 0 && apiCalls.every((c) => c.status !== 0);
      const bodySnap = (doc.body.textContent + "\n" + doc.body.innerHTML).toLowerCase();
      const domReady =
        activeIfaceNames.length === 0 ||
        activeIfaceNames.some((n) => bodySnap.includes(n.toLowerCase()));
      if (opts.checkWs) {
        return fetchesDone && domReady && wsMessages.length >= opts.wsCount;
      }
      return fetchesDone && domReady && (wsUrlsOpened.length === 0 || wsMessages.length > 0);
    }, opts.timeoutMs, 50);

    // Give microtasks/DOM updates a short settle tick
    await new Promise((r) => setTimeout(r, 80));

    if (runtimeErrors.length > 0) {
      throw new Error(`SPA threw runtime error(s): ${runtimeErrors.map((e) => e.stack || e.message || String(e)).join("\n")}`);
    }

    // 6. Verify R3 dashboard controls & bindings
    checkR3Coverage(html, rawScriptTexts, doc);

    // 6b. Handle first-run onboarding modal if open (onboarding_completed === false)
    const onbModal = doc.getElementById("onboarding-modal");
    if (onbModal && !onbModal.classList.contains("hidden")) {
      const saveDirInp = doc.getElementById("onb-save-dir");
      if (saveDirInp && !saveDirInp.value) {
        saveDirInp.value = "/tmp/jumpup-downloads";
      }
      const nextBtn = doc.getElementById("btn-onboarding-next");
      const finishBtn = doc.getElementById("btn-onboarding-finish");
      if (nextBtn) nextBtn.click();
      if (nextBtn) nextBtn.click();
      if (finishBtn) finishBtn.click();
      const onbClosed = await pollUntil(
        async () => onbModal.classList.contains("hidden"),
        opts.timeoutMs,
        50
      );
      if (!onbClosed) {
        throw new Error("Onboarding modal did not close after clicking #btn-onboarding-finish");
      }
      log("Verified #onboarding-modal completion in SPA E2E check");
    }

    // Verify SPA actually fetched live API or received live WS telemetry and updated DOM
    const bodySnapshot = (doc.body.textContent + "\n" + doc.body.innerHTML).toLowerCase();
    if (activeIfaceNames.length > 0 && !activeIfaceNames.some((n) => bodySnapshot.includes(n.toLowerCase()))) {
      throw new Error(
        `Live SPA DOM did not render any interface from /api/v1/interfaces (${activeIfaceNames.join(", ")})`
      );
    }

    if (opts.checkWs) {
      if (wsUrlsOpened.length === 0 || !wsUrlsOpened.some((u) => u.includes("/api/v1/ws"))) {
        throw new Error(`SPA did not open WebSocket /api/v1/ws (opened: ${JSON.stringify(wsUrlsOpened)})`);
      }
      if (wsMessages.length < opts.wsCount) {
        throw new Error(`Expected >= ${opts.wsCount} WS /api/v1/ws telemetry frame(s), received ${wsMessages.length}`);
      }
      for (const m of wsMessages) {
        const parsed = JSON.parse(m.data);
        if (!parsed || typeof parsed !== "object") {
          throw new Error(`WS telemetry frame is not a JSON object: ${m.data}`);
        }
      }
      log(`Verified live WS /api/v1/ws: ${wsMessages.length} valid JSON frame(s) processed by SPA`);
    }

    // 7. Optional end-to-end DOM control dispatch (--test-controls)
    if (opts.testControls) {
      await runControlTests(opts, doc, apiCalls, log);
    }

    if (runtimeErrors.length > 0) {
      throw new Error(`SPA threw runtime error(s) during interaction: ${runtimeErrors.map((e) => e.message).join("; ")}`);
    }

    process.stdout.write(
      JSON.stringify({
        ok: true,
        scripts_compiled: compiledScripts.length,
        api_calls: apiCalls.length,
        ws_opened: wsUrlsOpened,
        ws_frames: wsMessages.length,
        controls_tested: opts.testControls,
      }) + "\n"
    );
  } finally {
    for (const id of activeTimers) globalThis.clearTimeout(id);
    for (const id of activeIntervals) globalThis.clearInterval(id);
    for (const ws of openSockets) {
      try {
        ws.close();
      } catch {
        // ignore close errors during teardown
      }
    }
  }
}

function findIfaceControl(doc, iface, desiredAction) {
  const buttons = doc.querySelectorAll("button, input[type='checkbox'], input[type='button'], [role='button']");
  const ifaceLower = iface.toLowerCase();
  const actionRe = desiredAction === "disable" ? /\bdisable\b/i : /\benable\b/i;

  // Priority 1: explicit attributes referencing both iface and action
  for (const el of buttons) {
    const sig = [
      el.id,
      el.className,
      el.getAttribute("data-iface") || "",
      el.getAttribute("data-ifname") || "",
      el.getAttribute("data-action") || "",
      el.getAttribute("onclick") || "",
      el.getAttribute("aria-label") || "",
      el.textContent || "",
    ]
      .join(" ")
      .toLowerCase();
    if (sig.includes(ifaceLower) && actionRe.test(sig)) {
      return el;
    }
  }

  // Priority 2: button/checkbox inside a container card mentioning iface
  for (const el of buttons) {
    const elSig = [
      el.id,
      el.getAttribute("data-action") || "",
      el.getAttribute("aria-label") || "",
      el.textContent || "",
    ]
      .join(" ")
      .toLowerCase();
    if (!actionRe.test(elSig) && !(el.tagName === "INPUT" && el.type === "checkbox")) continue;
    let p = el.parentNode;
    let depth = 0;
    while (p && p.nodeType === 1 && depth < 6) {
      const pTxt = (p.id + " " + p.className + " " + (p.getAttribute("data-iface") || "") + " " + p.textContent).toLowerCase();
      if (pTxt.includes(ifaceLower)) {
        // Avoid matching a container that holds ALL interfaces at once
        if (p.tagName !== "BODY" && p.tagName !== "MAIN" && p.tagName !== "TABLE") {
          return el;
        }
      }
      p = p.parentNode;
      depth++;
    }
  }
  return null;
}

async function getIfaceObj(baseUrl, iface) {
  const { text } = await fetchText(`${baseUrl}/api/v1/interfaces`);
  const parsed = JSON.parse(text);
  const items = Array.isArray(parsed) ? parsed : (parsed.interfaces || []);
  return items.find((it) => (it.ifname || it.name) === iface) || null;
}

async function runControlTests(opts, doc, apiCalls, log) {
  const iface = opts.iface;
  const before = await getIfaceObj(opts.url, iface);
  if (!before) {
    throw new Error(`--test-controls: interface '${iface}' not present in GET /api/v1/interfaces`);
  }

  // Disable interface via DOM control
  const disableBtn = findIfaceControl(doc, iface, "disable");
  if (!disableBtn) {
    const summary = doc
      .querySelectorAll("button, input")
      .map((e) => `<${e.tagName.toLowerCase()} id="${e.id}" text="${e.textContent.trim()}">`)
      .join(", ");
    throw new Error(`--test-controls: could not locate DOM disable control for '${iface}'. Controls found: ${summary}`);
  }
  const callsBeforeDisable = apiCalls.length;
  disableBtn.click();

  const disabledOk = await pollUntil(async () => {
    const cur = await getIfaceObj(opts.url, iface);
    if (!cur) return false;
    const st = String(cur.state || "").toUpperCase();
    return cur.enabled === false || st.includes("DISABLED");
  }, opts.timeoutMs, 80);
  if (!disabledOk) {
    throw new Error(`--test-controls: clicking disable control for '${iface}' did not transition backend state to DISABLED`);
  }
  const postCallsDisable = apiCalls.slice(callsBeforeDisable);
  log(`Verified DOM disable control on '${iface}' (${postCallsDisable.length} API calls fired)`);

  // Re-enable interface via DOM control
  await new Promise((r) => setTimeout(r, 120));
  const enableBtn = findIfaceControl(doc, iface, "enable") || disableBtn;
  enableBtn.click();
  const enabledOk = await pollUntil(async () => {
    const cur = await getIfaceObj(opts.url, iface);
    if (!cur) return false;
    const st = String(cur.state || "").toUpperCase();
    return cur.enabled === true && !st.includes("DISABLED");
  }, opts.timeoutMs, 80);
  if (!enabledOk) {
    throw new Error(`--test-controls: clicking enable control for '${iface}' did not re-enable backend interface`);
  }
  log(`Verified DOM enable control on '${iface}'`);

  // Optional torrent add via magnet input if provided
  if (opts.torrentMagnet) {
    const inputs = doc.querySelectorAll("input, textarea");
    const magnetInput = inputs.find((el) => {
      const sig = [el.id, el.name, el.getAttribute("placeholder") || "", el.getAttribute("aria-label") || ""]
        .join(" ")
        .toLowerCase();
      return sig.includes("magnet") || sig.includes("torrent") || sig.includes("uri") || sig.includes("url");
    });
    if (!magnetInput) {
      throw new Error("--test-controls: --torrent-magnet given but no torrent/magnet input found in DOM");
    }
    magnetInput.value = opts.torrentMagnet;
    magnetInput.dispatchEvent(new MockEvent("input", { bubbles: true }));
    magnetInput.dispatchEvent(new MockEvent("change", { bubbles: true }));

    const form = magnetInput.closest("form");
    const addBtn = doc.querySelectorAll("button").find((b) => /\badd\b|submit/i.test(b.textContent + " " + b.id));
    if (addBtn) addBtn.click();
    else if (form) form.submit();
    else throw new Error("--test-controls: no add button or form found for magnet input");

    const addedOk = await pollUntil(async () => {
      const { text } = await fetchText(`${opts.url}/api/v1/torrents`);
      const d = JSON.parse(text);
      const items = Array.isArray(d) ? d : (d.torrents || []);
      return items.length > 0;
    }, opts.timeoutMs, 80);
    if (!addedOk) {
      throw new Error("--test-controls: DOM magnet add did not register a torrent in GET /api/v1/torrents");
    }
    log("Verified DOM magnet torrent add control");
  }
}

try {
  const opts = parseArgs(process.argv.slice(2));
  await runCheck(opts);
  process.exit(0);
} catch (err) {
  process.stderr.write(`[spa_e2e_check:error] ${err && err.stack ? err.stack : String(err)}\n`);
  process.exit(1);
}
