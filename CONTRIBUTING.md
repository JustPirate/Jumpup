# Contributing to JumpUp

Thank you for your interest in contributing to JumpUp! This guide will help you get started.

## 📋 Before You Start

1. **Read [`RULES.md`](RULES.md)** — JumpUp has strict engineering integrity rules. No fabricated results, no unverified claims, no placeholder code disguised as working features.
2. **Read the [Architecture Spec](docs/MULTI_WAN_BITTORRENT_SPEC.md)** — understand the design before proposing changes.
3. **Check existing issues** — your idea may already be tracked.

## 🛠 Development Setup

### Prerequisites

Arch Linux (x86_64) with:

```bash
sudo pacman -Syu --noconfirm --needed \
  git base-devel cmake ninja pkgconf gcc clang \
  boost boost-libs libtorrent-rasterbar \
  iproute2 nftables libmnl libnftnl libnetfilter_conntrack libnl \
  openssl zlib gtest procps-ng python tcpdump util-linux
```

### Build & Test

```bash
cmake -B build -G Ninja \
  -DCMAKE_CXX_COMPILER=g++ \
  -DJUMPUP_ENABLE_ENGINE=ON \
  -DJUMPUP_BUILD_TESTS=ON

cmake --build build
ctest --test-dir build --output-on-failure
```

## 🔄 Workflow

1. **Fork** the repository
2. **Create a feature branch** from `main`:
   ```bash
   git checkout -b feature/your-feature-name
   ```
3. **Make your changes** — follow the code style (see below)
4. **Write tests** — every networking feature needs an integration test
5. **Run the full test suite** — all tests must pass
6. **Commit with clean, meaningful messages**:
   ```
   module: Short description of change

   Longer explanation if needed. Reference issue numbers
   with #123 syntax.
   ```
7. **Push** and open a **Pull Request**

## 📝 Commit Guidelines

- **Separate concerns**: documentation, implementation, and tests should be in separate commits
- **Use conventional prefixes**: `net_discover:`, `route:`, `health_mon:`, `steer:`, `docs:`, `ci:`, `tests:`
- **Never commit unverified generated outputs**
- **Keep commits atomic** — one logical change per commit

## 🎨 Code Style

- **Language**: C++20
- **Formatting**: Follow the project `.clang-format` configuration
- **Naming**:
  - `snake_case` for functions, variables, and file names
  - `PascalCase` for types and classes
  - `UPPER_SNAKE_CASE` for constants and macros
  - `k` prefix for compile-time constants (`kMaxRetries`)
- **Headers**: Use `#pragma once`
- **Includes**: Project headers with `""`, system/library headers with `<>`
- **Documentation**: Doxygen-style comments for public APIs

## ✅ Pull Request Checklist

Before submitting a PR, verify:

- [ ] Code compiles with both GCC and Clang without warnings
- [ ] All existing tests pass (`ctest --test-dir build --output-on-failure`)
- [ ] New features have corresponding tests
- [ ] No fabricated test outputs or metrics
- [ ] Documentation updated if architecture changed
- [ ] Commits are clean and well-described
- [ ] No unrelated changes mixed in

## 🧪 Testing Requirements

| Change Type | Required Tests |
|:------------|:---------------|
| Core logic | Unit test (Google Test) |
| Networking feature | Integration test (netns) |
| Routing/firewall | E2E test with packet verification |
| Performance claim | Repeatable benchmark with documented hardware |

> **Important**: If hardware is unavailable for a test, mark it `NOT TESTED`. Never fabricate results.

## 🐛 Reporting Bugs

Use the [Bug Report](https://github.com/JustPirate/Jumpup/issues/new?template=bug_report.md) issue template. Include:

- Kernel version (`uname -a`)
- Network interfaces involved (`ip link show`)
- Steps to reproduce
- Expected vs actual behavior
- Relevant logs

## 💡 Requesting Features

Use the [Feature Request](https://github.com/JustPirate/Jumpup/issues/new?template=feature_request.md) issue template. Describe:

- The problem you're trying to solve
- Your proposed solution
- Alternative approaches considered

## ❓ Questions

Open a [Discussion](https://github.com/JustPirate/Jumpup/discussions) for general questions about usage, architecture, or development.

## 📄 License

By contributing to JumpUp, you agree that your contributions will be licensed under the [GPL-2.0 License](LICENSE).
