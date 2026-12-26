# Security Policy

## Supported Versions

| Version | Supported          |
|:--------|:-------------------|
| 1.0.x   | ✅ Current GA release (Linux `x86_64`; Windows/macOS Beta `NOT TESTED` live) |
| 0.1.x   | ⚠️ Prior release (upgrade to `1.0.x`) |

## Reporting a Vulnerability

JumpUp manages network routing, firewall rules, and socket bindings at the kernel level. Security issues are taken seriously.

### How to Report

**Do NOT open a public GitHub issue for security vulnerabilities.**

Instead, report security issues via:

1. **GitHub Security Advisories**: [Report a vulnerability](https://github.com/JustPirate/Jumpup/security/advisories/new)
2. **Email**: Contact the maintainer directly (see GitHub profile)

### What to Include

- Description of the vulnerability
- Steps to reproduce
- Potential impact (traffic leak, privilege escalation, firewall bypass, etc.)
- Suggested fix (if any)

### Response Timeline

- **Acknowledgment**: Within 48 hours
- **Initial assessment**: Within 1 week
- **Fix or mitigation**: Dependent on severity

### Security-Sensitive Areas

The following components are security-critical and receive extra scrutiny:

| Component | Risk |
|:----------|:-----|
| `route_mgr` (nftables rules) | Traffic leaks through wrong interfaces |
| Anti-leak firewall | DNS/DHT/tracker data exfiltration |
| `SO_MARK` / `SO_BINDTODEVICE` binding | Connections escaping designated WAN |
| Socket steering hooks | Peer traffic on disabled interfaces |
| MPTCP tunnel configuration | Tunnel bypass or credential exposure |
| Configuration file parsing | Path traversal, injection |

### Verification Requirements

Per [RULES.md](RULES.md), all security-sensitive changes must be verified with:

- Packet captures (`tcpdump` / `tshark`)
- Socket inspection (`ss -tinmp`)
- Network namespace isolation tests
- Firewall rule audits (`nft list ruleset`)

## Disclosure Policy

We follow coordinated disclosure. We will:

1. Confirm the vulnerability
2. Develop and test a fix
3. Release the fix
4. Credit the reporter (unless anonymity is requested)
5. Publish a security advisory
