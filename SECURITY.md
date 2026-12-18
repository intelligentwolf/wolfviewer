# Security Policy

**WolfViewer** is the official 3D & VR desktop engine for **[Wolf Territories Grid](https://wolf-grid.com)** — a free 3D & VR online virtual world built by **[IntelligentWolf Ltd](https://wolf.uk.com)** for Windows, macOS, and Linux.

We take the security and privacy of residents, content creators, and connected virtual worlds seriously.

## Supported Versions

WolfViewer ships rolling signed updates via its built-in cryptographically signed updater, the official download page at **[wolf-grid.com/viewers.php](https://wolf-grid.com/viewers.php)**, and our signed native Linux package repositories (**[wolf-grid.com/linux.php](https://wolf-grid.com/linux.php)**). Only the current release receives security patches.

| Version | Supported |
| --- | --- |
| Latest `7.2.5.x` signed release (`wolfviewer` branch) | :white_check_mark: Yes |
| Older `7.2.5.x` / `7.2.4.x` builds | :x: No — update via built-in updater or [wolf-grid.com/viewers.php](https://wolf-grid.com/viewers.php) |

## Reporting a Vulnerability

**Please do not report security vulnerabilities in public GitHub issues, pull requests, or public chat channels.**

### Preferred Channel — GitHub Private Vulnerability Reporting
Submit a confidential advisory directly through GitHub:
- **[Report a vulnerability privately on GitHub](https://github.com/intelligentwolf/wolfviewer/security/advisories/new)**

### Alternative Email Contact
If you are unable to use GitHub Private Vulnerability Reporting, email **`lonewolf@wolfterritories.org`** with `[WolfViewer Security]` in the subject line.

### What to Include
- Affected WolfViewer version and operating system (Windows, macOS, or Linux)
- Exact source file(s), function(s), or component(s) involved
- Clear step-by-step reproduction instructions or minimal proof-of-concept
- Impact assessment (for example: remote code execution, credential exposure, permission bypass, or network privacy leak)

### Response & Coordinated Disclosure Timeline
- **Acknowledgement:** Within **48 hours** of receipt
- **Initial triage & severity assessment:** Within **7 days**
- **Remediation & release:** Critical and high-severity issues are prioritized for an immediate signed hotfix release via WolfViewer's signed auto-updater and Linux repositories before public disclosure.
- We credit reporters in our release notes and GitHub Security Advisories unless anonymity is requested.

## Safe Harbor & Testing Rules

- Good-faith security research conducted on your own local WolfViewer installation and test assets is welcomed.
- **Never** run port scans, automated vulnerability scanners, denial-of-service tests, or path probes against live **[Wolf Territories Grid](https://wolf-grid.com)** servers, gateways, or infrastructure, and never test against other residents' accounts or content without authorization.

## WolfViewer Security & Privacy Baseline

- **Cryptographically Signed Releases & Updates:** Windows installers and binaries are Authenticode-signed by **IntelligentWolf Ltd**; automatic update manifests (`latest.json`) and native Linux (`apt`, `rpm`, `pacman`) repositories are cryptographically signed and verified before installation.
- **Encrypted Credential Vault:** Grid login credentials, third-party OAuth tokens, and translation API keys are stored in the encrypted credential store (`gSecAPIHandler`), never in plaintext XML settings or viewer logs.
- **Hardened Network & Asset Boundaries:** HTTP/HTTPS redirect enforcement blocks cross-protocol redirects (such as `ftp://`, `tftp://`, or `file://` / UNC credential-leak paths in network assets), and bundled core libraries (`libcurl`, `OpenSSL 3.5 LTS`, `nghttp2`, `expat`, `libpng`, `OpenJPEG`, `FreeType`, `libxml2`, `libwebrtc`) are actively maintained against upstream CVEs (see `SECURITY-UPDATES.md` on the `wolfviewer` branch for historical library audit details).
- **Privacy by Default:** Local private IM and chat disk transcripts default to off until explicitly opted in, and optional third-party social integrations never transmit resident identifiers prior to explicit user authorization.
