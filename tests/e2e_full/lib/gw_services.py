#!/usr/bin/env python3
"""
Self-contained gateway services & protocol helpers for JumpUp tests/e2e_full/.
Uses ONLY Python 3 stdlib + python3-libtorrent (zero external pip packages).
"""

import argparse
import base64
import errno
import hashlib
import http.client
import http.server
import json
import os
import random
import select
import signal
import socket
import socketserver
import struct
import sys
import threading
import time
import urllib.parse
import warnings

try:
    import libtorrent as lt
except ImportError:
    lt = None

IPPROTO_MPTCP = 262
SO_MARK = 36
SO_BINDTODEVICE = 25


def parse_host_port(spec: str):
    spec = spec.strip()
    if spec.startswith("["):
        end = spec.find("]")
        if end == -1 or end + 1 >= len(spec) or spec[end + 1] != ":":
            raise ValueError(f"Invalid IPv6 host:port '{spec}'")
        host = spec[1:end]
        port = int(spec[end + 2 :])
        return host, port, socket.AF_INET6
    if spec.count(":") > 1:
        host, port_s = spec.rsplit(":", 1)
        return host, int(port_s), socket.AF_INET6
    host, port_s = spec.rsplit(":", 1)
    return host, int(port_s), socket.AF_INET


def bencode(obj):
    if isinstance(obj, bool):
        return b"i1e" if obj else b"i0e"
    if isinstance(obj, int):
        return f"i{obj}e".encode("ascii")
    if isinstance(obj, bytes):
        return f"{len(obj)}:".encode("ascii") + obj
    if isinstance(obj, str):
        b = obj.encode("utf-8")
        return f"{len(b)}:".encode("ascii") + b
    if isinstance(obj, (list, tuple)):
        return b"l" + b"".join(bencode(x) for x in obj) + b"e"
    if isinstance(obj, dict):
        items = []
        for k in sorted(obj.keys(), key=lambda x: x.encode("utf-8") if isinstance(x, str) else x):
            kb = k.encode("utf-8") if isinstance(k, str) else k
            items.append(bencode(kb) + bencode(obj[k]))
        return b"d" + b"".join(items) + b"e"
    raise TypeError(f"Cannot bencode {type(obj)}")


def bdecode(data: bytes):
    def _dec(idx: int):
        if idx >= len(data):
            raise ValueError("Truncated bencode")
        ch = data[idx : idx + 1]
        if ch == b"i":
            end = data.index(b"e", idx + 1)
            return int(data[idx + 1 : end]), end + 1
        if ch == b"l":
            idx += 1
            res = []
            while data[idx : idx + 1] != b"e":
                val, idx = _dec(idx)
                res.append(val)
            return res, idx + 1
        if ch == b"d":
            idx += 1
            res = {}
            while data[idx : idx + 1] != b"e":
                k, idx = _dec(idx)
                v, idx = _dec(idx)
                res[k] = v
            return res, idx + 1
        if ch.isdigit():
            colon = data.index(b":", idx)
            n = int(data[idx:colon])
            start = colon + 1
            end = start + n
            if end > len(data):
                raise ValueError("Truncated bencode string")
            return data[start:end], end
        raise ValueError(f"Unexpected bencode prefix at {idx}: {ch!r}")

    obj, _ = _dec(0)
    return obj


def deterministic_bytes(size: int, seed: int = 0x4A554D50) -> bytes:
    out = bytearray()
    counter = 0
    seed_b = struct.pack(">Q", seed)
    while len(out) < size:
        h = hashlib.sha256(seed_b + struct.pack(">Q", counter)).digest()
        out.extend(h)
        counter += 1
    return bytes(out[:size])


class ImpairmentStore:
    def __init__(self):
        self._lock = threading.Lock()
        self._rules = {}  # key -> {"delay_ms": 0, "jitter_ms": 0, "drop_pct": 0.0, "down": False}

    def set_rule(self, key: str, delay_ms: float = 0.0, jitter_ms: float = 0.0,
                 drop_pct: float = 0.0, down: bool = False):
        with self._lock:
            self._rules[key] = {
                "delay_ms": float(delay_ms),
                "jitter_ms": float(jitter_ms),
                "drop_pct": float(drop_pct),
                "down": bool(down),
            }

    def clear_rule(self, key: str):
        with self._lock:
            self._rules.pop(key, None)

    def get_all(self):
        with self._lock:
            return dict(self._rules)

    def check_and_delay(self, listener_key: str, client_ip: str) -> bool:
        """Returns True if packet/connection should be processed, False if dropped."""
        with self._lock:
            rule = (
                self._rules.get(f"{listener_key}|{client_ip}")
                or self._rules.get(client_ip)
                or self._rules.get(listener_key)
                or self._rules.get("*")
            )
            rule = dict(rule) if rule else None
        if not rule:
            return True
        if rule.get("down"):
            return False
        drop_pct = rule.get("drop_pct", 0.0)
        if drop_pct > 0.0 and (random.random() * 100.0) < drop_pct:
            return False
        delay = rule.get("delay_ms", 0.0)
        jitter = rule.get("jitter_ms", 0.0)
        if jitter > 0.0:
            delay += random.uniform(-jitter, jitter)
        if delay > 0.0:
            time.sleep(delay / 1000.0)
        return True


def rst_close(sock: socket.socket):
    try:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
    except OSError:
        pass
    try:
        sock.close()
    except OSError:
        pass


class GatewayState:
    def __init__(self):
        self.impairments = ImpairmentStore()
        self.lock = threading.Lock()
        self.tracker_logs = []
        self.dht_logs = []
        self.peers_by_ih = {}  # info_hash_hex -> dict of (ip, port) -> {"ip": str, "port": int, "ts": float}
        self.bulk_requests = []
        self.mptcp_connections = []
        self.stop_event = threading.Event()
        self.sockets = []
        self.lt_sessions = []

    def log_tracker(self, proto: str, client_ip: str, client_port: int,
                    info_hash_hex: str, peer_port: int, event: str):
        with self.lock:
            entry = {
                "ts": time.time(),
                "proto": proto,
                "client_ip": client_ip,
                "client_port": client_port,
                "info_hash": info_hash_hex,
                "port": peer_port,
                "event": event,
            }
            self.tracker_logs.append(entry)
            peers = self.peers_by_ih.setdefault(info_hash_hex, {})
            if event == "stopped":
                peers.pop((client_ip, peer_port), None)
            else:
                peers[(client_ip, peer_port)] = {
                    "ip": client_ip,
                    "port": peer_port,
                    "ts": entry["ts"],
                }

    def get_peers(self, info_hash_hex: str):
        with self.lock:
            return list(self.peers_by_ih.get(info_hash_hex, {}).values())

    def log_dht(self, client_ip: str, client_port: int, query: str, info_hash_hex: str = ""):
        with self.lock:
            self.dht_logs.append({
                "ts": time.time(),
                "client_ip": client_ip,
                "client_port": client_port,
                "query": query,
                "info_hash": info_hash_hex,
            })


def start_probe_http_server(state: GatewayState, spec: str):
    host, port, family = parse_host_port(spec)
    listener_key = f"http:{host}:{port}"

    class ThreadingHTTP(socketserver.ThreadingMixIn, http.server.HTTPServer):
        address_family = family
        daemon_threads = True
        allow_reuse_address = True

    class Handler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, format, *args):
            return

        def do_GET(self):
            cip = self.client_address[0]
            if not state.impairments.check_and_delay(listener_key, cip):
                rst_close(self.connection)
                return
            body = json.dumps({"ok": True, "listener": listener_key, "client_ip": cip}).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    srv = ThreadingHTTP((host, port), Handler)
    state.sockets.append(srv.socket)
    t = threading.Thread(target=srv.serve_forever, daemon=True)
    t.start()
    return srv


def start_probe_tcp_server(state: GatewayState, spec: str):
    host, port, family = parse_host_port(spec)
    listener_key = f"tcp:{host}:{port}"
    srv = socket.socket(family, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, port))
    srv.listen(64)
    state.sockets.append(srv)

    def handle_conn(conn, addr):
        cip = addr[0]
        try:
            if not state.impairments.check_and_delay(listener_key, cip):
                rst_close(conn)
                return
            conn.settimeout(5.0)
            data = conn.recv(4096)
            if data:
                conn.sendall(b"ACK:" + data)
            else:
                conn.sendall(b"OK\n")
        except OSError:
            pass
        finally:
            try:
                conn.close()
            except OSError:
                pass

    def accept_loop():
        while not state.stop_event.is_set():
            try:
                srv.settimeout(0.5)
                conn, addr = srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=handle_conn, args=(conn, addr), daemon=True).start()

    threading.Thread(target=accept_loop, daemon=True).start()
    return srv


def start_probe_udp_server(state: GatewayState, spec: str):
    host, port, family = parse_host_port(spec)
    listener_key = f"udp:{host}:{port}"
    srv = socket.socket(family, socket.SOCK_DGRAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, port))
    state.sockets.append(srv)

    def handle_pkt(data, addr):
        cip = addr[0]
        if not state.impairments.check_and_delay(listener_key, cip):
            return
        try:
            srv.sendto(b"UACK:" + data, addr)
        except OSError:
            pass

    def recv_loop():
        while not state.stop_event.is_set():
            try:
                srv.settimeout(0.5)
                data, addr = srv.recvfrom(4096)
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=handle_pkt, args=(data, addr), daemon=True).start()

    threading.Thread(target=recv_loop, daemon=True).start()
    return srv


def start_tcp_sink_server(state: GatewayState, spec: str):
    host, port, family = parse_host_port(spec)
    srv = socket.socket(family, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, port))
    srv.listen(64)
    state.sockets.append(srv)

    def handle_conn(conn):
        try:
            conn.settimeout(10.0)
            while not state.stop_event.is_set():
                data = conn.recv(65536)
                if not data:
                    break
        except OSError:
            pass
        finally:
            try:
                conn.close()
            except OSError:
                pass

    def accept_loop():
        while not state.stop_event.is_set():
            try:
                srv.settimeout(0.5)
                conn, _ = srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=handle_conn, args=(conn,), daemon=True).start()

    threading.Thread(target=accept_loop, daemon=True).start()
    return srv


def start_bulk_http_server(state: GatewayState, spec: str, rate_kbps: int = 0):
    host, port, family = parse_host_port(spec)

    class ThreadingHTTP(socketserver.ThreadingMixIn, http.server.HTTPServer):
        address_family = family
        daemon_threads = True
        allow_reuse_address = True

    class Handler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, format, *args):
            return

        def do_GET(self):
            parsed = urllib.parse.urlparse(self.path)
            parts = [p for p in parsed.path.split("/") if p]
            size = 1048576
            if len(parts) >= 2 and parts[0] in ("bulk", "file"):
                try:
                    size = max(1, min(64 * 1024 * 1024, int(parts[1])))
                except ValueError:
                    size = 1048576
            qs = urllib.parse.parse_qs(parsed.query)
            req_kbps = int(qs.get("rate_kbps", [rate_kbps])[0])
            with state.lock:
                state.bulk_requests.append({
                    "ts": time.time(),
                    "client_ip": self.client_address[0],
                    "path": self.path,
                    "size": size,
                })
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(size))
            self.end_headers()
            chunk = b"J" * 32768
            sent = 0
            t0 = time.monotonic()
            while sent < size and not state.stop_event.is_set():
                to_send = min(len(chunk), size - sent)
                try:
                    self.wfile.write(chunk[:to_send])
                    self.wfile.flush()
                except OSError:
                    break
                sent += to_send
                if req_kbps > 0:
                    target_elapsed = sent / ((req_kbps * 1000.0) / 8.0)
                    actual = time.monotonic() - t0
                    if target_elapsed > actual:
                        time.sleep(target_elapsed - actual)

    srv = ThreadingHTTP((host, port), Handler)
    state.sockets.append(srv.socket)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


def start_tracker_http_server(state: GatewayState, spec: str):
    host, port, family = parse_host_port(spec)

    class ThreadingHTTP(socketserver.ThreadingMixIn, http.server.HTTPServer):
        address_family = family
        daemon_threads = True
        allow_reuse_address = True

    class Handler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.0"

        def log_message(self, format, *args):
            return

        def do_GET(self):
            parsed = urllib.parse.urlparse(self.path)
            if parsed.path != "/announce":
                self.send_response(404)
                self.end_headers()
                return
            # Parse raw query bytes so binary info_hash is preserved losslessly
            raw_params = dict(urllib.parse.parse_qsl(parsed.query, keep_blank_values=True, encoding="latin-1"))
            ih_b = raw_params.get("info_hash", "").encode("latin-1")
            ih_hex = ih_b.hex()
            peer_port = int(raw_params.get("port", "6881"))
            event = raw_params.get("event", "")
            cip = self.client_address[0]
            cport = self.client_address[1]
            state.log_tracker("http", cip, cport, ih_hex, peer_port, event)

            peers = state.get_peers(ih_hex)
            compact = raw_params.get("compact", "1") == "1"
            if compact:
                p4 = bytearray()
                p6 = bytearray()
                for p in peers:
                    try:
                        p4.extend(socket.inet_aton(p["ip"]) + struct.pack(">H", p["port"]))
                    except OSError:
                        try:
                            p6.extend(socket.inet_pton(socket.AF_INET6, p["ip"]) + struct.pack(">H", p["port"]))
                        except OSError:
                            pass
                resp = bencode({"interval": 5, "peers": bytes(p4), "peers6": bytes(p6)})
            else:
                plist = [{"ip": p["ip"], "port": p["port"]} for p in peers]
                resp = bencode({"interval": 5, "peers": plist})
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(resp)))
            self.end_headers()
            self.wfile.write(resp)

    srv = ThreadingHTTP((host, port), Handler)
    state.sockets.append(srv.socket)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


def start_tracker_udp_server(state: GatewayState, spec: str):
    host, port, family = parse_host_port(spec)
    srv = socket.socket(family, socket.SOCK_DGRAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, port))
    state.sockets.append(srv)

    def serve():
        conn_id = 0x41727101980
        while not state.stop_event.is_set():
            try:
                srv.settimeout(0.5)
                data, addr = srv.recvfrom(4096)
            except socket.timeout:
                continue
            except OSError:
                break
            if len(data) < 16:
                continue
            _, action, tx_id = struct.unpack(">QII", data[:16])
            cip, cport = addr[0], addr[1]
            if action == 0:
                reply = struct.pack(">IIQ", 0, tx_id, conn_id)
                srv.sendto(reply, addr)
            elif action == 1 and len(data) >= 98:
                info_hash = data[16:36]
                event_id = struct.unpack(">I", data[80:84])[0]
                peer_port = struct.unpack(">H", data[96:98])[0]
                ev_map = {0: "", 1: "completed", 2: "started", 3: "stopped"}
                ih_hex = info_hash.hex()
                state.log_tracker("udp", cip, cport, ih_hex, peer_port, ev_map.get(event_id, ""))
                peers = state.get_peers(ih_hex)
                p4 = bytearray()
                for p in peers:
                    try:
                        p4.extend(socket.inet_aton(p["ip"]) + struct.pack(">H", p["port"]))
                    except OSError:
                        pass
                header = struct.pack(">IIIII", 1, tx_id, 5, 0, len(peers))
                srv.sendto(header + bytes(p4), addr)

    threading.Thread(target=serve, daemon=True).start()
    return srv


def start_dht_udp_server(state: GatewayState, spec: str):
    host, port, family = parse_host_port(spec)
    srv = socket.socket(family, socket.SOCK_DGRAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, port))
    state.sockets.append(srv)
    node_id = hashlib.sha1(f"jumpup-gw-dht:{host}:{port}".encode("utf-8")).digest()

    def _compact_nodes():
        if family == socket.AF_INET:
            return node_id + socket.inet_pton(socket.AF_INET, host) + struct.pack(">H", port)
        return b""

    def serve():
        while not state.stop_event.is_set():
            try:
                srv.settimeout(0.5)
                data, addr = srv.recvfrom(4096)
            except socket.timeout:
                continue
            except OSError:
                break
            try:
                msg = bdecode(data)
            except (ValueError, IndexError):
                continue
            if not isinstance(msg, dict) or msg.get(b"y") != b"q":
                continue
            tx = msg.get(b"t", b"aa")
            q_b = msg.get(b"q", b"")
            q = q_b.decode("ascii", errors="replace") if isinstance(q_b, bytes) else str(q_b)
            args_d = msg.get(b"a", {}) if isinstance(msg.get(b"a"), dict) else {}
            ih_b = args_d.get(b"info_hash", b"")
            ih_hex = ih_b.hex() if isinstance(ih_b, bytes) else ""
            state.log_dht(addr[0], addr[1], q, ih_hex)

            r_body = {b"id": node_id}
            if q == "find_node":
                if family == socket.AF_INET6:
                    r_body[b"nodes6"] = node_id + socket.inet_pton(socket.AF_INET6, host) + struct.pack(">H", port)
                else:
                    r_body[b"nodes"] = _compact_nodes()
            elif q == "get_peers":
                r_body[b"token"] = b"jup0"
                peers = state.get_peers(ih_hex) if ih_hex else []
                vals = []
                for p in peers:
                    try:
                        vals.append(socket.inet_aton(p["ip"]) + struct.pack(">H", p["port"]))
                    except OSError:
                        try:
                            vals.append(socket.inet_pton(socket.AF_INET6, p["ip"]) + struct.pack(">H", p["port"]))
                        except OSError:
                            pass
                if vals:
                    r_body[b"values"] = vals
                r_body[b"nodes"] = _compact_nodes() if family == socket.AF_INET else b""
            resp = bencode({b"t": tx, b"y": b"r", b"r": r_body})
            try:
                srv.sendto(resp, addr)
            except OSError:
                pass

    threading.Thread(target=serve, daemon=True).start()
    return srv


def start_mptcp_or_tcp_echo(state: GatewayState, spec: str, use_mptcp: bool):
    host, port, family = parse_host_port(spec)
    proto = IPPROTO_MPTCP if use_mptcp else socket.IPPROTO_TCP
    srv = socket.socket(family, socket.SOCK_STREAM, proto)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, port))
    srv.listen(32)
    state.sockets.append(srv)

    def handle(conn, addr):
        with state.lock:
            state.mptcp_connections.append({"ts": time.time(), "peer": addr[0], "port": addr[1], "mptcp": use_mptcp})
        try:
            conn.settimeout(5.0)
            while not state.stop_event.is_set():
                data = conn.recv(65536)
                if not data:
                    break
                prefix = b"MPTCP:" if use_mptcp else b"TCP:"
                conn.sendall(prefix + data)
        except OSError:
            pass
        finally:
            try:
                conn.close()
            except OSError:
                pass

    def accept_loop():
        while not state.stop_event.is_set():
            try:
                srv.settimeout(0.5)
                conn, addr = srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=handle, args=(conn, addr), daemon=True).start()

    threading.Thread(target=accept_loop, daemon=True).start()
    return srv


def start_mptcp_relay(state: GatewayState, listen_spec: str, upstream_spec: str = None):
    lhost, lport, lfam = parse_host_port(listen_spec)
    if upstream_spec:
        parse_host_port(upstream_spec)
    srv = socket.socket(lfam, socket.SOCK_STREAM, IPPROTO_MPTCP)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((lhost, lport))
    srv.listen(32)
    state.sockets.append(srv)

    def recv_exact(sock, n):
        buf = bytearray()
        while len(buf) < n:
            chunk = sock.recv(n - len(buf))
            if not chunk:
                return None
            buf.extend(chunk)
        return bytes(buf)

    def pump(src, dst, conn_rec, stat_key):
        try:
            while not state.stop_event.is_set():
                buf = src.recv(65536)
                if not buf:
                    break
                dst.sendall(buf)
                with state.lock:
                    conn_rec[stat_key] += len(buf)
        except OSError:
            pass
        finally:
            for s in (src, dst):
                try:
                    s.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass

    def handle(client, addr):
        up = None
        conn_rec = {
            "ts": time.time(),
            "peer": addr[0],
            "port": addr[1],
            "mptcp": True,
            "mode": "pending",
            "relay": upstream_spec or "",
            "target": "",
            "bytes_up": 0,
            "bytes_down": 0,
        }
        with state.lock:
            state.mptcp_connections.append(conn_rec)
        try:
            client.settimeout(5.0)
            first = recv_exact(client, 1)
            if not first:
                return

            if first[0] == 0x05:
                # RFC 1928 SOCKS5 greeting over IPPROTO_MPTCP
                nmethods_b = recv_exact(client, 1)
                if not nmethods_b:
                    return
                nmethods = nmethods_b[0]
                methods = recv_exact(client, nmethods)
                if methods is None:
                    return
                if 0x00 not in methods:
                    client.sendall(b"\x05\xff")
                    return
                client.sendall(b"\x05\x00")

                req_hdr = recv_exact(client, 4)
                if not req_hdr:
                    return
                ver, cmd, _rsv, atyp = req_hdr
                if ver != 0x05:
                    return
                if cmd != 0x01:
                    client.sendall(b"\x05\x07\x00\x01\x00\x00\x00\x00\x00\x00")
                    return

                dst_fam = None
                if atyp == 0x01:
                    raw_ip = recv_exact(client, 4)
                    if not raw_ip:
                        return
                    dst_host = socket.inet_ntop(socket.AF_INET, raw_ip)
                    dst_fam = socket.AF_INET
                elif atyp == 0x03:
                    dlen_b = recv_exact(client, 1)
                    if not dlen_b:
                        return
                    dom_b = recv_exact(client, dlen_b[0])
                    if dom_b is None:
                        return
                    dst_host = dom_b.decode("utf-8", errors="strict")
                elif atyp == 0x04:
                    raw_ip = recv_exact(client, 16)
                    if not raw_ip:
                        return
                    dst_host = socket.inet_ntop(socket.AF_INET6, raw_ip)
                    dst_fam = socket.AF_INET6
                else:
                    client.sendall(b"\x05\x08\x00\x01\x00\x00\x00\x00\x00\x00")
                    return

                port_b = recv_exact(client, 2)
                if not port_b:
                    return
                dst_port = struct.unpack(">H", port_b)[0]
                with state.lock:
                    conn_rec["mode"] = "socks5"
                    conn_rec["target"] = f"{dst_host}:{dst_port}"

                try:
                    if dst_fam is not None:
                        up = socket.socket(dst_fam, socket.SOCK_STREAM, socket.IPPROTO_TCP)
                        up.settimeout(5.0)
                        up.connect((dst_host, dst_port))
                    else:
                        up = socket.create_connection((dst_host, dst_port), timeout=5.0)
                except OSError as exc:
                    rep = 0x05 if exc.errno == errno.ECONNREFUSED else (
                        0x04 if exc.errno in (errno.EHOSTUNREACH, errno.ENETUNREACH) else 0x01
                    )
                    try:
                        client.sendall(bytes([0x05, rep, 0x00, 0x01, 0, 0, 0, 0, 0, 0]))
                    except OSError:
                        pass
                    return

                bnd_addr = up.getsockname()
                if up.family == socket.AF_INET6:
                    bnd_ip_b = socket.inet_pton(socket.AF_INET6, bnd_addr[0].split("%", 1)[0])
                    reply = b"\x05\x00\x00\x04" + bnd_ip_b + struct.pack(">H", bnd_addr[1])
                else:
                    bnd_ip_b = socket.inet_pton(socket.AF_INET, bnd_addr[0])
                    reply = b"\x05\x00\x00\x01" + bnd_ip_b + struct.pack(">H", bnd_addr[1])
                client.sendall(reply)
            else:
                if not upstream_spec:
                    with state.lock:
                        conn_rec["mode"] = "rejected_non_socks5"
                    return
                uhost, uport, ufam = parse_host_port(upstream_spec)
                with state.lock:
                    conn_rec["mode"] = "raw"
                    conn_rec["target"] = upstream_spec
                    conn_rec["bytes_up"] += len(first)
                up = socket.socket(ufam, socket.SOCK_STREAM, socket.IPPROTO_TCP)
                up.settimeout(5.0)
                up.connect((uhost, uport))
                up.sendall(first)

            client.settimeout(None)
            up.settimeout(None)
            t1 = threading.Thread(target=pump, args=(client, up, conn_rec, "bytes_up"), daemon=True)
            t2 = threading.Thread(target=pump, args=(up, client, conn_rec, "bytes_down"), daemon=True)
            t1.start()
            t2.start()
            t1.join()
            t2.join()
        except (OSError, UnicodeDecodeError):
            pass
        finally:
            for s in (client, up):
                if s is not None:
                    try:
                        s.close()
                    except OSError:
                        pass

    def accept_loop():
        while not state.stop_event.is_set():
            try:
                srv.settimeout(0.5)
                conn, addr = srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=handle, args=(conn, addr), daemon=True).start()

    threading.Thread(target=accept_loop, daemon=True).start()
    return srv


def start_lt_seeder(state: GatewayState, listen_spec: str, torrent_path: str,
                    save_dir: str, rate_limit: int = 0):
    if lt is None:
        raise RuntimeError("python3-libtorrent is not available")
    host, _, _ = parse_host_port(listen_spec)
    settings = {
        "listen_interfaces": listen_spec,
        "enable_dht": False,
        "enable_lsd": False,
        "enable_upnp": False,
        "enable_natpmp": False,
        "allow_multiple_connections_per_ip": True,
        "upload_rate_limit": int(rate_limit),
    }
    if host and host not in ("0.0.0.0", "::", "*"):
        settings["outgoing_interfaces"] = host
    ses = lt.session(settings)
    if int(rate_limit) > 0:
        rl = int(rate_limit)
        ipf = lt.ip_filter()
        ipf.add_rule("0.0.0.0", "255.255.255.255", 1 << lt.session.global_peer_class_id)
        ipf.add_rule("::", "ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff", 1 << lt.session.global_peer_class_id)
        ses.set_peer_class_filter(ipf)
        for cls_id in (lt.session.global_peer_class_id, lt.session.local_peer_class_id):
            cls = ses.get_peer_class(cls_id)
            cls["upload_limit"] = rl
            ses.set_peer_class(cls_id, cls)
    ti = lt.torrent_info(torrent_path)
    atp = lt.add_torrent_params()
    atp.ti = ti
    atp.save_path = save_dir
    atp.flags |= lt.torrent_flags.seed_mode
    h = ses.add_torrent(atp)
    if int(rate_limit) > 0:
        h.set_upload_limit(int(rate_limit))
    state.lt_sessions.append((ses, h))
    return ses, h


def _send_http_tracker_announce(tracker_url: str, source_ip: str, ih_bytes: bytes,
                                peer_id: bytes, peer_port: int, event: str = "") -> bool:
    parsed = urllib.parse.urlparse(tracker_url)
    if parsed.scheme != "http" or not parsed.hostname:
        return False
    tr_host = parsed.hostname
    tr_port = parsed.port or 80
    path = parsed.path or "/announce"
    params = (
        f"info_hash={urllib.parse.quote_from_bytes(ih_bytes, safe='')}"
        f"&peer_id={urllib.parse.quote_from_bytes(peer_id, safe='')}"
        f"&port={int(peer_port)}"
        f"&uploaded=0&downloaded=0&left=0&compact=1"
    )
    if event:
        params += f"&event={urllib.parse.quote(event, safe='')}"
    sep = "&" if parsed.query else "?"
    full_path = f"{path}?{parsed.query}{sep}{params}" if parsed.query else f"{path}?{params}"
    src_addr = (source_ip, 0) if source_ip and source_ip not in ("0.0.0.0", "::", "*") else None
    conn = None
    try:
        conn = http.client.HTTPConnection(tr_host, tr_port, timeout=2.0, source_address=src_addr)
        conn.request("GET", full_path)
        resp = conn.getresponse()
        resp.read()
        return 200 <= resp.status < 300
    except OSError:
        return False
    finally:
        if conn is not None:
            try:
                conn.close()
            except OSError:
                pass


def run_corrupt_bep3_peer(listen_spec: str, torrent_path: str, ready_file: str = "",
                          timeout_sec: int = 30, stop_event: threading.Event = None):
    if lt is None:
        raise RuntimeError("python3-libtorrent is not available")
    ti = lt.torrent_info(torrent_path)
    ih_bytes = ti.info_hashes().v1.to_bytes() if ti.info_hashes().has_v1() else ti.info_hashes().v2.to_bytes()[:20]
    tracker_urls = [tr.url for tr in ti.trackers() if getattr(tr, "url", "")]
    num_pieces = ti.num_pieces()
    bf_len = (num_pieces + 7) // 8
    bf = bytearray([0xFF] * bf_len)
    rem = num_pieces % 8
    if rem != 0:
        bf[-1] = (0xFF << (8 - rem)) & 0xFF
    peer_id = b"-JU9999-CORRUPTPEER0"

    host, port, family = parse_host_port(listen_spec)
    srv = socket.socket(family, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, port))
    srv.listen(16)

    local_stop = threading.Event()

    def announce_loop():
        started_sent = False
        while not local_stop.is_set() and (stop_event is None or not stop_event.is_set()):
            any_ok = False
            ev = "" if started_sent else "started"
            for tr_url in tracker_urls:
                if _send_http_tracker_announce(tr_url, host, ih_bytes, peer_id, port, ev):
                    any_ok = True
            if any_ok:
                started_sent = True
                wait_s = 5.0
            else:
                wait_s = 0.5
            local_stop.wait(wait_s)

    ann_thread = None
    if tracker_urls:
        # Send initial announce synchronously (best-effort) before signaling ready
        for tr_url in tracker_urls:
            _send_http_tracker_announce(tr_url, host, ih_bytes, peer_id, port, "started")
        ann_thread = threading.Thread(target=announce_loop, daemon=True)
        ann_thread.start()

    if ready_file:
        with open(ready_file, "w", encoding="utf-8") as fh:
            fh.write("ready\n")

    def recvall(conn, n):
        buf = bytearray()
        while len(buf) < n:
            chunk = conn.recv(n - len(buf))
            if not chunk:
                return None
            buf.extend(chunk)
        return bytes(buf)

    def handle(conn):
        try:
            conn.settimeout(5.0)
            proto_hdr = recvall(conn, 20)
            if not proto_hdr or proto_hdr != b"\x13BitTorrent protocol":
                return
            rest_hs = recvall(conn, 48)
            if not rest_hs or len(rest_hs) < 48:
                return
            reply_hs = b"\x13BitTorrent protocol" + (b"\x00" * 8) + ih_bytes + peer_id
            conn.sendall(reply_hs)
            # Send BITFIELD (5) and UNCHOKE (1)
            conn.sendall(struct.pack(">IB", 1 + len(bf), 5) + bytes(bf))
            conn.sendall(struct.pack(">IB", 1, 1))
            while True:
                hdr = recvall(conn, 4)
                if not hdr:
                    break
                length = struct.unpack(">I", hdr)[0]
                if length == 0:
                    continue
                payload = recvall(conn, length)
                if not payload:
                    break
                msg_id = payload[0]
                if msg_id == 6 and len(payload) == 13:
                    idx, begin, req_len = struct.unpack(">III", payload[1:13])
                    bad_block = bytes([0xA5 ^ (idx & 0xFF)]) * req_len
                    msg = struct.pack(">IBII", 9 + req_len, 7, idx, begin) + bad_block
                    conn.sendall(msg)
        except OSError:
            pass
        finally:
            try:
                conn.close()
            except OSError:
                pass

    deadline = time.monotonic() + timeout_sec
    srv.settimeout(0.25)
    while time.monotonic() < deadline and (stop_event is None or not stop_event.is_set()):
        try:
            conn, _ = srv.accept()
            threading.Thread(target=handle, args=(conn,), daemon=True).start()
        except socket.timeout:
            continue
        except OSError:
            break
    local_stop.set()
    for tr_url in tracker_urls:
        _send_http_tracker_announce(tr_url, host, ih_bytes, peer_id, port, "stopped")
    if ann_thread is not None:
        ann_thread.join(timeout=1.0)
    srv.close()


def _prepare_unix_sock_target(sock_path: str):
    """Avoid Linux 108-byte sun_path limit via /proc/self/fd/<dir_fd>/<basename>."""
    if len(sock_path.encode("utf-8")) < 104:
        return sock_path, None
    abs_path = os.path.abspath(sock_path)
    parent = os.path.dirname(abs_path) or "."
    base = os.path.basename(abs_path)
    dir_fd = os.open(parent, os.O_RDONLY | os.O_DIRECTORY)
    return f"/proc/self/fd/{dir_fd}/{base}", dir_fd


def start_ctrl_unix_server(state: GatewayState, sock_path: str):
    parent = os.path.dirname(os.path.abspath(sock_path))
    if parent:
        os.makedirs(parent, exist_ok=True)
    if os.path.lexists(sock_path):
        os.unlink(sock_path)
    srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    target_path, dir_fd = _prepare_unix_sock_target(sock_path)
    try:
        srv.bind(target_path)
    finally:
        if dir_fd is not None:
            os.close(dir_fd)
    srv.listen(32)
    state.sockets.append(srv)

    def handle(conn):
        try:
            raw = conn.recv(65536).decode("utf-8").strip()
            if not raw:
                return
            req = json.loads(raw)
            cmd = req.get("cmd")
            if cmd == "ping":
                resp = {"ok": True}
            elif cmd == "set_impairment":
                state.impairments.set_rule(
                    req["key"],
                    req.get("delay_ms", 0.0),
                    req.get("jitter_ms", 0.0),
                    req.get("drop_pct", 0.0),
                    req.get("down", False),
                )
                resp = {"ok": True, "rules": state.impairments.get_all()}
            elif cmd == "clear_impairment":
                state.impairments.clear_rule(req["key"])
                resp = {"ok": True}
            elif cmd == "get_tracker_log":
                with state.lock:
                    resp = {"ok": True, "entries": list(state.tracker_logs)}
            elif cmd == "clear_tracker_log":
                with state.lock:
                    state.tracker_logs.clear()
                resp = {"ok": True}
            elif cmd == "get_dht_log":
                with state.lock:
                    resp = {"ok": True, "entries": list(state.dht_logs)}
            elif cmd == "clear_dht_log":
                with state.lock:
                    state.dht_logs.clear()
                resp = {"ok": True}
            elif cmd == "get_stats":
                with state.lock:
                    mptcp_conns = [dict(c) for c in state.mptcp_connections]
                    resp = {
                        "ok": True,
                        "tracker_count": len(state.tracker_logs),
                        "dht_count": len(state.dht_logs),
                        "bulk_requests": [dict(b) for b in state.bulk_requests],
                        "mptcp_connections": mptcp_conns,
                        "mptcp_relay_stats": {
                            "connections": len(mptcp_conns),
                            "socks5_connections": sum(1 for c in mptcp_conns if c.get("mode") == "socks5"),
                            "raw_connections": sum(1 for c in mptcp_conns if c.get("mode") == "raw"),
                            "bytes_up": sum(int(c.get("bytes_up", 0)) for c in mptcp_conns),
                            "bytes_down": sum(int(c.get("bytes_down", 0)) for c in mptcp_conns),
                        },
                        "impairments": state.impairments.get_all(),
                    }
            elif cmd == "stop":
                state.stop_event.set()
                resp = {"ok": True}
            else:
                resp = {"ok": False, "error": f"unknown cmd: {cmd}"}
            conn.sendall((json.dumps(resp) + "\n").encode("utf-8"))
        except Exception as exc:
            try:
                conn.sendall((json.dumps({"ok": False, "error": str(exc)}) + "\n").encode("utf-8"))
            except OSError:
                pass
        finally:
            try:
                conn.close()
            except OSError:
                pass

    def accept_loop():
        while not state.stop_event.is_set():
            try:
                srv.settimeout(0.5)
                conn, _ = srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=handle, args=(conn,), daemon=True).start()

    threading.Thread(target=accept_loop, daemon=True).start()
    return srv


def cmd_serve(args):
    state = GatewayState()
    if args.ctrl_sock:
        start_ctrl_unix_server(state, args.ctrl_sock)
    for spec in args.probe_http:
        start_probe_http_server(state, spec)
    for spec in args.probe_tcp:
        start_probe_tcp_server(state, spec)
    for spec in args.probe_udp:
        start_probe_udp_server(state, spec)
    for spec in args.tcp_sink:
        start_tcp_sink_server(state, spec)
    for spec in args.http_bulk:
        start_bulk_http_server(state, spec, args.bulk_rate_kbps)
    for spec in args.tracker_http:
        start_tracker_http_server(state, spec)
    for spec in args.tracker_udp:
        start_tracker_udp_server(state, spec)
    for spec in args.dht_udp:
        start_dht_udp_server(state, spec)
    for spec in args.mptcp_echo:
        start_mptcp_or_tcp_echo(state, spec, True)
    for spec in args.tcp_echo:
        start_mptcp_or_tcp_echo(state, spec, False)
    for spec in args.mptcp_relay:
        l_spec, u_spec = spec.split("=", 1)
        start_mptcp_relay(state, l_spec, u_spec)
    for spec in args.mptcp_socks5:
        start_mptcp_relay(state, spec, None)
    for spec in args.seed:
        parts = spec.split("|")
        listen_s, tpath, sdir = parts[0], parts[1], parts[2]
        rl = int(parts[3]) if len(parts) > 3 else 0
        start_lt_seeder(state, listen_s, tpath, sdir, rl)

    def on_sig(_sig, _frame):
        state.stop_event.set()

    signal.signal(signal.SIGTERM, on_sig)
    signal.signal(signal.SIGINT, on_sig)

    if args.ready_file:
        with open(args.ready_file, "w", encoding="utf-8") as fh:
            fh.write("ready\n")

    deadline = time.monotonic() + args.timeout_sec if args.timeout_sec > 0 else None
    while not state.stop_event.is_set():
        if deadline is not None and time.monotonic() >= deadline:
            break
        state.stop_event.wait(0.25)

    for s in state.sockets:
        try:
            s.close()
        except OSError:
            pass
    if args.ctrl_sock and os.path.lexists(args.ctrl_sock):
        try:
            os.unlink(args.ctrl_sock)
        except OSError:
            pass
    return 0


def cmd_ctl(args):
    req = {"cmd": args.command}
    if args.key is not None:
        req["key"] = args.key
    if args.delay_ms is not None:
        req["delay_ms"] = args.delay_ms
    if args.jitter_ms is not None:
        req["jitter_ms"] = args.jitter_ms
    if args.drop_pct is not None:
        req["drop_pct"] = args.drop_pct
    if args.down:
        req["down"] = True
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(5.0)
    target_path, dir_fd = _prepare_unix_sock_target(args.sock)
    try:
        s.connect(target_path)
    finally:
        if dir_fd is not None:
            os.close(dir_fd)
    s.sendall((json.dumps(req) + "\n").encode("utf-8"))
    chunks = []
    while True:
        buf = s.recv(65536)
        if not buf:
            break
        chunks.append(buf)
    s.close()
    out = b"".join(chunks).decode("utf-8").strip()
    print(out)
    data = json.loads(out)
    return 0 if data.get("ok") else 1


def cmd_make_torrent(args):
    if lt is None:
        raise RuntimeError("python3-libtorrent is not available")
    os.makedirs(args.out_dir, exist_ok=True)
    payload_path = os.path.join(args.out_dir, args.name)
    data = deterministic_bytes(args.size_bytes, args.seed)
    with open(payload_path, "wb") as fh:
        fh.write(data)
    sha256_hex = hashlib.sha256(data).hexdigest()
    sha1_hex = hashlib.sha1(data).hexdigest()

    with warnings.catch_warnings():
        warnings.simplefilter("ignore", DeprecationWarning)
        fs = lt.file_storage()
        lt.add_files(fs, payload_path)
        flags = 0
        if args.version == "v1":
            flags = lt.create_torrent.v1_only
        elif args.version == "v2":
            flags = lt.create_torrent.v2_only
        ct = lt.create_torrent(fs, args.piece_size, flags)
    for tr in args.tracker:
        ct.add_tracker(tr)
    for node_spec in args.dht_node:
        nhost, nport, _ = parse_host_port(node_spec)
        ct.add_node(nhost, nport)
    ct.set_creator("JumpUp-E2E-Full")
    lt.set_piece_hashes(ct, args.out_dir)
    t_bytes = lt.bencode(ct.generate())
    with open(args.out_torrent, "wb") as fh:
        fh.write(t_bytes)

    ti = lt.torrent_info(args.out_torrent)
    ih = ti.info_hashes()
    meta = {
        "torrent": args.out_torrent,
        "payload": payload_path,
        "size_bytes": args.size_bytes,
        "sha256": sha256_hex,
        "sha1": sha1_hex,
        "info_hash_v1": str(ih.v1) if ih.has_v1() else "",
        "info_hash_v2": str(ih.v2) if ih.has_v2() else "",
        "magnet": lt.make_magnet_uri(ti),
    }
    print(json.dumps(meta))
    return 0


def cmd_seed(args):
    if args.corrupt:
        stop_ev = threading.Event()
        signal.signal(signal.SIGTERM, lambda _s, _f: stop_ev.set())
        signal.signal(signal.SIGINT, lambda _s, _f: stop_ev.set())
        run_corrupt_bep3_peer(args.listen, args.torrent, args.ready_file, args.timeout_sec, stop_ev)
        return 0
    state = GatewayState()
    start_lt_seeder(state, args.listen, args.torrent, args.save_dir, args.rate_limit)
    signal.signal(signal.SIGTERM, lambda _s, _f: state.stop_event.set())
    signal.signal(signal.SIGINT, lambda _s, _f: state.stop_event.set())
    if args.ready_file:
        with open(args.ready_file, "w", encoding="utf-8") as fh:
            fh.write("ready\n")
    deadline = time.monotonic() + args.timeout_sec
    while not state.stop_event.is_set() and time.monotonic() < deadline:
        state.stop_event.wait(0.25)
    return 0


def ws_recv_frames(url: str, count: int, timeout_sec: float):
    parsed = urllib.parse.urlparse(url)
    host = parsed.hostname or "127.0.0.1"
    port = parsed.port or (443 if parsed.scheme == "wss" else 80)
    path = parsed.path or "/"
    if parsed.query:
        path += "?" + parsed.query

    sock = socket.create_connection((host, port), timeout=timeout_sec)
    key = base64.b64encode(os.urandom(16)).decode("ascii")
    req = (
        f"GET {path} HTTP/1.1\r\n"
        f"Host: {host}:{port}\r\n"
        f"Upgrade: websocket\r\n"
        f"Connection: Upgrade\r\n"
        f"Sec-WebSocket-Key: {key}\r\n"
        f"Sec-WebSocket-Version: 13\r\n\r\n"
    ).encode("ascii")
    sock.sendall(req)

    buf = bytearray()
    while b"\r\n\r\n" not in buf:
        chunk = sock.recv(4096)
        if not chunk:
            raise RuntimeError("WS handshake closed prematurely")
        buf.extend(chunk)
    hdr_end = buf.index(b"\r\n\r\n") + 4
    hdr_text = bytes(buf[:hdr_end]).decode("latin-1")
    extra = bytearray(buf[hdr_end:])
    lines = hdr_text.split("\r\n")
    if " 101 " not in lines[0]:
        raise RuntimeError(f"Expected HTTP 101, got: {lines[0]}")
    headers = {}
    for ln in lines[1:]:
        if ":" in ln:
            k, v = ln.split(":", 1)
            headers[k.strip().lower()] = v.strip()
    expected_accept = base64.b64encode(
        hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode("ascii")).digest()
    ).decode("ascii")
    if headers.get("sec-websocket-accept") != expected_accept:
        raise RuntimeError(f"Bad Sec-WebSocket-Accept: {headers.get('sec-websocket-accept')}")

    def read_exact(n):
        while len(extra) < n:
            chunk = sock.recv(max(4096, n - len(extra)))
            if not chunk:
                raise EOFError("WS stream closed")
            extra.extend(chunk)
        res = bytes(extra[:n])
        del extra[:n]
        return res

    def send_frame(opcode: int, payload: bytes = b""):
        mask = os.urandom(4)
        hdr = bytearray([0x80 | opcode])
        plen = len(payload)
        if plen < 126:
            hdr.append(0x80 | plen)
        elif plen < 65536:
            hdr.append(0x80 | 126)
            hdr.extend(struct.pack(">H", plen))
        else:
            hdr.append(0x80 | 127)
            hdr.extend(struct.pack(">Q", plen))
        hdr.extend(mask)
        masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        sock.sendall(bytes(hdr) + masked)

    frames = []
    frag_buf = None
    deadline = time.monotonic() + timeout_sec
    while len(frames) < count and time.monotonic() < deadline:
        sock.settimeout(max(0.2, deadline - time.monotonic()))
        b1, b2 = read_exact(2)
        fin = (b1 & 0x80) != 0
        opcode = b1 & 0x0F
        masked = (b2 & 0x80) != 0
        plen = b2 & 0x7F
        if plen == 126:
            plen = struct.unpack(">H", read_exact(2))[0]
        elif plen == 127:
            plen = struct.unpack(">Q", read_exact(8))[0]
        mask_key = read_exact(4) if masked else None
        payload = read_exact(plen)
        if mask_key:
            payload = bytes(b ^ mask_key[i % 4] for i, b in enumerate(payload))
        if opcode == 0x8:  # close
            break
        if opcode == 0x9:  # ping -> pong
            send_frame(0xA, payload)
            continue
        if opcode == 0xA:  # pong
            continue
        if opcode in (0x1, 0x2):
            if fin:
                frag_buf = None
                frames.append({"ts": time.monotonic(), "text": payload.decode("utf-8")})
            else:
                frag_buf = bytearray(payload)
        elif opcode == 0x0 and frag_buf is not None:
            frag_buf.extend(payload)
            if fin:
                msg_bytes = bytes(frag_buf)
                frag_buf = None
                frames.append({"ts": time.monotonic(), "text": msg_bytes.decode("utf-8")})
    try:
        send_frame(0x8, b"")
    except OSError:
        pass
    sock.close()
    return frames


def cmd_ws_client(args):
    frames = ws_recv_frames(args.url, args.count, args.timeout)
    if len(frames) < args.count:
        raise RuntimeError(f"Expected {args.count} WS frames, received {len(frames)}")
    parsed = []
    for f in frames:
        obj = json.loads(f["text"])
        parsed.append({"ts": f["ts"], "payload": obj})
    if args.out:
        with open(args.out, "w", encoding="utf-8") as fh:
            for item in parsed:
                fh.write(json.dumps(item) + "\n")
    else:
        for item in parsed:
            print(json.dumps(item))
    return 0


def cmd_ws_selftest(_args):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.bind(("127.0.0.1", 0))
    srv.listen(4)
    port = srv.getsockname()[1]

    def server_fn():
        conn, _ = srv.accept()
        buf = bytearray()
        while b"\r\n\r\n" not in buf:
            buf.extend(conn.recv(4096))
        req = bytes(buf).decode("latin-1")
        key = ""
        for ln in req.split("\r\n"):
            if ln.lower().startswith("sec-websocket-key:"):
                key = ln.split(":", 1)[1].strip()
        accept = base64.b64encode(
            hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode("ascii")).digest()
        ).decode("ascii")
        conn.sendall(
            (
                "HTTP/1.1 101 Switching Protocols\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                f"Sec-WebSocket-Accept: {accept}\r\n\r\n"
            ).encode("ascii")
        )
        for i in range(2):
            msg = json.dumps({"ok": True, "seq": i}).encode("utf-8")
            conn.sendall(bytes([0x81, len(msg)]) + msg)
            time.sleep(0.05)
        conn.close()
        srv.close()

    t = threading.Thread(target=server_fn, daemon=True)
    t.start()
    frames = ws_recv_frames(f"ws://127.0.0.1:{port}/api/v1/ws", 2, 5.0)
    t.join(timeout=2.0)
    assert len(frames) == 2
    assert json.loads(frames[0]["text"])["seq"] == 0
    assert json.loads(frames[1]["text"])["seq"] == 1
    print("WS_SELFTEST_OK")
    return 0


def cmd_mptcp_client(args):
    host, port, fam = parse_host_port(args.target)
    s = socket.socket(fam, socket.SOCK_STREAM, IPPROTO_MPTCP)
    if args.mark is not None:
        s.setsockopt(socket.SOL_SOCKET, SO_MARK, int(args.mark, 0))
    s.settimeout(args.timeout)
    s.connect((host, port))
    if args.socks5_target:
        thost, tport, _ = parse_host_port(args.socks5_target)
        s.sendall(b"\x05\x01\x00")
        greeting_resp = s.recv(2)
        if greeting_resp != b"\x05\x00":
            s.close()
            raise RuntimeError(f"SOCKS5 greeting failed: {greeting_resp!r}")
        try:
            addr_b = socket.inet_pton(socket.AF_INET, thost)
            req = b"\x05\x01\x00\x01" + addr_b + struct.pack(">H", tport)
        except OSError:
            try:
                addr_b = socket.inet_pton(socket.AF_INET6, thost)
                req = b"\x05\x01\x00\x04" + addr_b + struct.pack(">H", tport)
            except OSError:
                dom_b = thost.encode("utf-8")
                req = b"\x05\x01\x00\x03" + bytes([len(dom_b)]) + dom_b + struct.pack(">H", tport)
        s.sendall(req)
        hdr = s.recv(4)
        if len(hdr) < 4 or hdr[1] != 0x00:
            s.close()
            raise RuntimeError(f"SOCKS5 CONNECT failed: {hdr!r}")
        atyp = hdr[3]
        if atyp == 0x01:
            s.recv(6)
        elif atyp == 0x04:
            s.recv(18)
        elif atyp == 0x03:
            dlen = s.recv(1)[0]
            s.recv(dlen + 2)
    payload = args.payload.encode("utf-8")
    s.sendall(payload)
    reply = s.recv(4096)
    if args.hold_sec > 0:
        if args.ready_file:
            with open(args.ready_file, "w", encoding="utf-8") as fh:
                fh.write("connected\n")
        time.sleep(args.hold_sec)
    s.close()
    print(reply.decode("utf-8", errors="replace"))
    return 0 if reply.endswith(payload) else 1


def cmd_lt_selftest(args):
    if lt is None:
        raise RuntimeError("python3-libtorrent missing")
    ti = lt.torrent_info(args.torrent)
    settings = {
        "listen_interfaces": args.listen,
        "enable_dht": False,
        "enable_lsd": False,
        "enable_upnp": False,
        "enable_natpmp": False,
        "allow_multiple_connections_per_ip": True,
    }
    if args.outgoing_interfaces:
        settings["outgoing_interfaces"] = args.outgoing_interfaces
    ses = lt.session(settings)
    atp = lt.add_torrent_params()
    atp.ti = ti
    atp.save_path = args.save_dir
    h = ses.add_torrent(atp)
    peer_host, peer_port, _ = parse_host_port(args.peer)
    h.connect_peer((peer_host, peer_port))
    deadline = time.monotonic() + args.timeout
    while time.monotonic() < deadline:
        st = h.status()
        if st.is_seeding or st.is_finished:
            print(json.dumps({"finished": True, "total_done": st.total_done}))
            return 0
        time.sleep(0.1)
    st = h.status()
    print(json.dumps({"finished": False, "total_done": st.total_done, "state": str(st.state)}), file=sys.stderr)
    return 1


def main():
    p = argparse.ArgumentParser(prog="gw_services.py")
    sub = p.add_subparsers(dest="subcmd", required=True)

    ps = sub.add_parser("serve")
    ps.add_argument("--ctrl-sock", default="")
    ps.add_argument("--ready-file", default="")
    ps.add_argument("--timeout-sec", type=int, default=120)
    ps.add_argument("--probe-http", action="append", default=[])
    ps.add_argument("--probe-tcp", action="append", default=[])
    ps.add_argument("--probe-udp", action="append", default=[])
    ps.add_argument("--tcp-sink", action="append", default=[])
    ps.add_argument("--http-bulk", action="append", default=[])
    ps.add_argument("--bulk-rate-kbps", type=int, default=0)
    ps.add_argument("--tracker-http", action="append", default=[])
    ps.add_argument("--tracker-udp", action="append", default=[])
    ps.add_argument("--dht-udp", action="append", default=[])
    ps.add_argument("--mptcp-echo", action="append", default=[])
    ps.add_argument("--tcp-echo", action="append", default=[])
    ps.add_argument("--mptcp-relay", action="append", default=[])
    ps.add_argument("--mptcp-socks5", action="append", default=[])
    ps.add_argument("--seed", action="append", default=[])
    ps.set_defaults(func=cmd_serve)

    pc = sub.add_parser("ctl")
    pc.add_argument("--sock", required=True)
    pc.add_argument("command")
    pc.add_argument("--key")
    pc.add_argument("--delay-ms", type=float)
    pc.add_argument("--jitter-ms", type=float)
    pc.add_argument("--drop-pct", type=float)
    pc.add_argument("--down", action="store_true")
    pc.set_defaults(func=cmd_ctl)

    pm = sub.add_parser("make-torrent")
    pm.add_argument("--out-dir", required=True)
    pm.add_argument("--out-torrent", required=True)
    pm.add_argument("--name", default="payload.bin")
    pm.add_argument("--size-bytes", type=int, default=1048576)
    pm.add_argument("--piece-size", type=int, default=65536)
    pm.add_argument("--seed", type=int, default=1246579)
    pm.add_argument("--version", choices=["v1", "v2", "hybrid"], default="v1")
    pm.add_argument("--tracker", action="append", default=[])
    pm.add_argument("--dht-node", action="append", default=[])
    pm.set_defaults(func=cmd_make_torrent)

    psd = sub.add_parser("seed")
    psd.add_argument("--listen", required=True)
    psd.add_argument("--torrent", required=True)
    psd.add_argument("--save-dir", required=True)
    psd.add_argument("--rate-limit", type=int, default=0)
    psd.add_argument("--timeout-sec", type=int, default=60)
    psd.add_argument("--ready-file", default="")
    psd.add_argument("--corrupt", action="store_true")
    psd.set_defaults(func=cmd_seed)

    pw = sub.add_parser("ws-client")
    pw.add_argument("--url", required=True)
    pw.add_argument("--count", type=int, default=3)
    pw.add_argument("--timeout", type=float, default=10.0)
    pw.add_argument("--out", default="")
    pw.set_defaults(func=cmd_ws_client)

    pws = sub.add_parser("ws-selftest")
    pws.set_defaults(func=cmd_ws_selftest)

    pmc = sub.add_parser("mptcp-client")
    pmc.add_argument("--target", required=True)
    pmc.add_argument("--mark", default=None)
    pmc.add_argument("--socks5-target", default="")
    pmc.add_argument("--payload", default="hello-mptcp-subflows")
    pmc.add_argument("--timeout", type=float, default=5.0)
    pmc.add_argument("--hold-sec", type=float, default=0.0)
    pmc.add_argument("--ready-file", default="")
    pmc.set_defaults(func=cmd_mptcp_client)

    pls = sub.add_parser("lt-selftest")
    pls.add_argument("--torrent", required=True)
    pls.add_argument("--save-dir", required=True)
    pls.add_argument("--listen", required=True)
    pls.add_argument("--peer", required=True)
    pls.add_argument("--outgoing-interfaces", default="")
    pls.add_argument("--timeout", type=float, default=15.0)
    pls.set_defaults(func=cmd_lt_selftest)

    args = p.parse_args()
    sys.exit(args.func(args))


if __name__ == "__main__":
    main()
