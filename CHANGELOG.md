# Changelog

All notable changes to JumpUp will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added
- Project architecture specification with Hybrid Networking design (Architecture C)
- Core module implementations:
  - `net_discover` — interface detection via rtnetlink / D-Bus
  - `health_mon` — per-interface health probes and state machine
  - `bw_meter` — kernel byte counter bandwidth measurement
  - `route` — policy-based routing manager with libmnl and libnftables
  - `steer` — peer connection scheduling and WAN assignment
  - `config` — TOML configuration management
  - `diag` — structured logging, alerts, and diagnostics
  - `platform` — OS abstraction layer (Linux, macOS, Windows backends)
- CMake build system with Ninja support
- Makefile fallback build
- AddressSanitizer and UndefinedBehaviorSanitizer support
- Google Test unit test suites for all modules
- Network namespace (netns) integration tests
- E2E multi-WAN simulation test harness
- E2E full-stack test suite with gateway services
- GitHub Actions CI pipeline (GCC, Clang, sanitizers, netns E2E)
- Comprehensive documentation:
  - Architecture specification (`MULTI_WAN_BITTORRENT_SPEC.md`)
  - Dependencies manifest with verified versions (`DEPENDENCIES.md`)
  - Networking research findings (`NETWORKING_RESEARCH.md`)
  - Real-world test plan (`REAL_WORLD_TEST_PLAN.md`)
  - Phase 1 findings (`PHASE1_FINDINGS.md`)
- Project rules for engineering integrity (`RULES.md`)
- GPL-2.0 license
- Contributing guidelines
- Code of Conduct (Contributor Covenant v2.1)
- Security policy

[Unreleased]: https://github.com/JustPirate/Jumpup/commits/main
