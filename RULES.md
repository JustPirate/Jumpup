# JumpUp Project Rules

This document establishes permanent, non-negotiable engineering rules for the **JumpUp** Multi-WAN BitTorrent Client project. All contributors and coding agents must read and follow these rules before writing code, running experiments, or updating documentation.

## 1. Truthfulness and Evidence Integrity

1. **No fabricated implementation claims.** Never report an unimplemented, stubbed, or unavailable feature as completed or working.
2. **No fabricated benchmark results.** Never invent, extrapolate, or estimate throughput, latency, packet loss, CPU, or memory numbers. Every reported metric must come from a recorded, repeatable measurement.
3. **No fake networking demonstrations.** Never use synthetic, mocked, or simulated peers/networks as proof of real-world multi-WAN BitTorrent functionality.
4. **No mock services as proof of functionality.** Unit tests may use mocks for isolated logic verification, but integration and performance claims must use real network interfaces and real BitTorrent swarms (e.g., official Linux distribution torrents).
5. **No invented API capabilities.** Do not assume or claim that `libtorrent`, the Linux kernel, NetworkManager, `systemd-networkd`, or any library supports a behavior without verifying it in official documentation, headers, or source code.
6. **Do not silently replace a real implementation with a placeholder.** If a feature cannot be implemented as specified, mark it explicitly as unimplemented or blocked and document why.

## 2. Code and Dependency Discipline

7. **No unverified third-party code.** Every external library, kernel module, or tool must be vetted for license, maintenance status, and exact API behavior before adoption.
8. **All external dependencies must be documented.** Record exact package names, minimum versions, and rationale in project documentation and build manifests.
9. **Protocol compliance must be verified against specifications.** BitTorrent (BEP 3, BEP 29, DHT, trackers) and Linux networking behaviors must be validated against official specs and packet/socket-level observations.

## 3. Testing and Verification

10. **Every significant networking feature requires a real integration test.** Interface binding, policy routing, failover, recovery, and leak prevention must be verified on real Linux interfaces (or clearly labeled Linux network namespace integration tests for CI, separate from physical hardware benchmarks).
11. **Performance improvements require repeatable measurements.** Document exact hardware, kernel version, interface types, torrent infohash, swarm conditions, dates, and software versions for every benchmark.
12. **Security-sensitive networking changes require explicit verification.** DNS leak prevention, firewall rules, kill-switch behavior, and socket binding must be verified with packet captures (`tcpdump`/`tshark`) or socket inspection (`ss`).
13. **Failed experiments must be recorded honestly.** Negative results, regressions, and hardware/environment limitations (marked `NOT TESTED` when hardware is unavailable) must be preserved in test logs.

## 4. Architecture and Documentation

14. **All major architectural decisions must be documented.** Update `docs/MULTI_WAN_BITTORRENT_SPEC.md` or add an Architecture Decision Record (ADR) whenever networking architecture, scheduling algorithms, or core dependencies change.
15. **Keep documentation synchronized with code.** Do not leave stale diagrams, unverified assumptions, or outdated configuration examples in `docs/`.
