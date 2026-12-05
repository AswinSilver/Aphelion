# Changelog

All notable changes to Aphelion releases will be documented here.

## [0.2.0]

- Added **Records**: contextual `record Name { field: type }` declarations and
  `assemble Name { field: value }` construction, with nested records, typed
  field access, nested copy-on-write assignment, structural equality,
  deterministic formatting, and semantic/runtime diagnostics.
- Added `ASSEMBLE`, `GET_FIELD`, and `SET_FIELD` bytecode instructions; the
  `.apb` layout and version remain backward compatible.
- Added reference-counted record storage and extended the allocation-failure
  sweep to nested construction, assignment, formatting, and error cleanup.
- Fixed a pre-existing parser double free when a member-name allocation failed
  while the new member node owned the target expression.
- Added `run --instruction-limit N` for deliberately long-running programs; the
  default instruction bound remains 10,000,000.
- Added `docs/MEMORY.md` describing the reference-counted design, ownership
  rules, audit results, and explicit non-goals (no GC, no cycle collection).
- Added a reproducible `fib(35)` benchmark and honest results in
  `benchmarks/README.md`; Aphelion is slower than CPython and Lua on that
  workload, and the documentation says so.
- Rewrote the README with a captured CLI demo GIF, architecture diagram,
  features, platform support, installation, benchmarks, memory, and native
  module positioning.
- Clarified that ACSL is a binding over OpenSSL `libcrypto` (and vendored
  Argon2), that `libssl` belongs to ANSL/TLS, and that passing tests are not an
  independent security audit or formal verification.
- Added ANSL, the Aphelion Network Security Library, as a compiled-in native
  module imported with `summon ansl`.
- Added strict IPv4/IPv6 and CIDR utilities, including classification,
  normalization, network/broadcast/mask helpers, and range checks.
- Added bounded DNS forward/reverse lookups with optional explicit timeouts.
- Added bounded TCP connection diagnostics with open/closed/timeout/error
  classification.
- Added TLS certificate inspection and validation through OpenSSL, including
  chain/hostname checks, expiry and self-signed reporting, PEM retrieval, and
  verification enabled by default.
- Added plain-HTTP response inspection and security-header reporting.
- Added deterministic local network tests, committed TLS fixtures, and
  allocation-failure coverage for the new module.
- Updated the build and release packages to link and bundle both `libssl` and
  `libcrypto`, and documented the new runtime dependency.
- Made ACSL and ANSL TLS optional at build time through `APHELION_ENABLE_ACSL`
  and `APHELION_ENABLE_ANSL_TLS`, both enabled by default. Minimal builds need
  no OpenSSL headers, libraries, or runtime DLLs, and a missing feature reports
  an explicit "unavailable in this build" diagnostic.
- Fixed ANSL TLS builds against OpenSSL 4.x, which deprecates several
  certificate helpers that the strict `-Werror` toolchains promote to errors.
- Fixed the Makefile so a change to compiler or feature flags rebuilds objects
  instead of silently reusing stale ones, and made `make clean` work on native
  Windows toolchains without `rm`; both fixes have regression tests.
- Added a single checked-in release identity in `include/aphelion/version.h`.
- Added source, binary, tag, and package version consistency checks to release
  validation.
- Added the MIT License at the repository root and require it in release
  archives, manifests, and checksum coverage.
- Added a manual, environment-protected public release workflow that requires
  an existing `vX.Y.Z` tag and never pushes tags.
- Documented the MIT licensing and archive inclusion requirements.

## [0.1.0]

- Initial Stage 1 compiler, VM, CLI, and review-only binary packaging baseline.
