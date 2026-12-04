# ANSL — Aphelion Network Security Library

ANSL is a compiled-in native module for Aphelion.  Programs import it with
`summon ansl` and call functions as members of the `ansl` name:

```agne
summon ansl

reveal(ansl.is_ipv4("192.168.1.10"))
reveal(ansl.ip_class("192.168.1.10"))
```

The module is split internally into IP utilities, DNS, TCP diagnostics, TLS
inspection, and HTTP security inspection, but it exposes one public namespace.
It is part of the normal Aphelion build, like ACSL; there is no separate package
or dynamic plugin to install.

Supported platforms are **Windows x64** and **Linux x64**.  macOS is not a
supported target.

## Scope and authorized use

ANSL is a diagnostic library, not an attack toolkit.  It deliberately provides:

- strict IP/CIDR parsing and classification;
- forward and reverse DNS lookups;
- a TCP connection check against one explicitly supplied host and port;
- TLS certificate retrieval and validation;
- HTTP response and security-header inspection.

It does **not** implement stealth scanning, port sweeping, service
fingerprinting, exploitation, proxy rotation, evasion, or unrestricted
internet-wide scanning.  Every network function takes a host and port (or a
host alone for DNS) from the caller.  Use it only against systems you are
authorized to test.

`http_inspect` follows no redirects, sends no credentials or cookies, and does
not read a response body.  It requests one path and reports the response
headers it received.

## Installation

### Build requirements

- A C11 compiler and the platform C runtime.
- OpenSSL 3.0 or newer development headers, `libssl`, and `libcrypto` for the
  `tls_*` functions only. IP/CIDR/DNS/TCP/HTTP inspection needs no OpenSSL.
  Disable TLS with `APHELION_ENABLE_ANSL_TLS=OFF` (CMake) or
  `APHELION_ENABLE_ANSL_TLS=0` (Make); `tls_*` calls then report an explicit
  unavailable-build diagnostic.
- A POSIX thread library on Linux (`-pthread`); Windows uses `ws2_32`.
- Argon2 is vendored for ACSL, so no separate Argon2 package is needed.

Linux (Debian/Ubuntu):

```sh
sudo apt install build-essential libssl-dev
make build
```

A no-OpenSSL ANSL build (TLS disabled):

```sh
make APHELION_ENABLE_ANSL_TLS=0 build
```

Windows (MSYS2 UCRT64):

```sh
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-openssl
make build
```

A direct GCC build needs both OpenSSL libraries and the platform socket/thread
libraries:

```sh
# Linux
gcc -std=c11 -Wall -Wextra -Wpedantic -Werror \
    -Iinclude -Ithird_party/argon2/include src/*.c \
    -lssl -lcrypto -lm -pthread -o aphelion

# Windows (MinGW)
gcc -std=c11 -Wall -Wextra -Wpedantic -Werror \
    -Iinclude -Ithird_party/argon2/include src/*.c \
    -lssl -lcrypto -lws2_32 -lshell32 -o aphelion.exe
```

`OPENSSL_CFLAGS` and `OPENSSL_LIBS` override OpenSSL discovery in the
`Makefile`; CMake uses
`find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto SSL)` only when ANSL TLS is
enabled, and honours `OpenSSL_ROOT_DIR`.

### Runtime dependencies

When ANSL TLS is enabled, `libssl` and `libcrypto` are linked dynamically.  End
users do not need a compiler or development headers, but both OpenSSL runtime
libraries must be available:

- **Linux x64**: the distribution's `libssl.so.3` and `libcrypto.so.3`
  (OpenSSL 3.x) or the equivalent OpenSSL 4 runtime, normally installed by
  `libssl3`/`openssl-libs`.
- **Windows x64**: the matching `libssl-<major>-x64.dll` and
  `libcrypto-<major>-x64.dll`, shipped next to `aphelion.exe` in the release
  package.

If a library is missing, the operating system reports a load failure before
Aphelion starts; the program itself cannot report it.

## Import syntax

```agne
summon ansl        // unquoted native import (preferred)
summon "ansl"      // quoted form, accepted for consistency with file modules
```

`summon` must appear in the top-level preamble before any declaration or work.
The import cannot be repeated, and `ansl` members are only available after it.

## Reports

Functions that inspect a remote endpoint return a newline-separated report of
`key=value` lines instead of discarding partial observations.  Read one field
with `ansl.report_field(report, key)`:

```agne
summon ansl

forge tcp = ansl.tcp_check_with_timeout("127.0.0.1", 22, 2000)
reveal(ansl.report_field(tcp, "state"))
reveal(ansl.report_field(tcp, "detail"))
```

`report_field` returns empty text when the key is absent.  An empty key, or a
key containing `=`, CR, or LF, is an error.  Report values have CR, LF, and TAB
replaced with spaces and are bounded, so remote text cannot forge extra lines.
Values may themselves contain `=`; only the first `=` on a line separates the
key from the value.  Report field names are stable and documented below.

## IP utilities

These functions are offline and never touch the network.

| Function | Result |
| --- | --- |
| `ansl.is_ipv4(text) -> signal` | true for a strict dotted-quad IPv4 literal |
| `ansl.is_ipv6(text) -> signal` | true for a strict IPv6 literal |
| `ansl.is_ip(text) -> signal` | true for either literal form |
| `ansl.is_private_ip(text) -> signal` | true for private, loopback, link-local, unique-local, shared, unspecified, documentation, benchmarking, reserved, or broadcast space |
| `ansl.ip_version(text) -> whole` | `4`, `6`, or `0` when the text is not an IP literal |
| `ansl.ip_class(text) -> text` | classification label; invalid text is an error |
| `ansl.normalize_ip(text) -> text` | canonical compressed form; invalid text is an error |

Parsing is strict: leading zeros in IPv4 octets, missing or extra octets,
out-of-range octets, IPv6 zone identifiers (`%eth0`), surrounding whitespace,
and CIDR suffixes are rejected.  `is_ipv4`, `is_ipv6`, `is_ip`, and `ip_version`
return a signal or `0` for invalid text; the other functions raise a runtime
error.

IPv4 classes include `unspecified`, `this-network`, `private`, `loopback`,
`link-local`, `shared`, `documentation`, `benchmarking`, `multicast`,
`broadcast`, `reserved`, and `public`.  IPv6 classes include `unspecified`,
`loopback`, `link-local`, `unique-local`, `multicast`, `documentation`, `6to4`,
`teredo`, `ipv4-mapped`, and `global`.

### CIDR

`ansl.cidr_info(text) -> text` accepts an address with a prefix length and
returns:

| Field | Meaning |
| --- | --- |
| `valid` | always `bright` for a successful report |
| `version` | `4` or `6` |
| `cidr` | the normalized input address and prefix |
| `network` | first address in the network |
| `broadcast` | last address for IPv4; empty for IPv6 |
| `netmask` | network mask in address form |
| `prefix` | prefix length |
| `addresses` | usable host count for IPv4, total address count for IPv6 |
| `first_host` | first usable IPv4 host, or the network address otherwise |
| `last_host` | last usable IPv4 host, or the last address otherwise |

For IPv4, `addresses` excludes the network and broadcast addresses for prefixes
`/0` through `/30`; `/31` and `/32` report their full counts because point-to-
point and host routes have no reserved pair.  For IPv6, `addresses` is the exact
power of two (`/64` reports `18446744073709551616`).  IPv6 has no broadcast
address, so `broadcast` is empty.

Companion helpers accept the same CIDR text:

```agne
ansl.network_address("192.168.1.10/24")   // 192.168.1.0
ansl.broadcast_address("192.168.1.10/24") // 192.168.1.255
ansl.subnet_mask("10.1.2.3/8")            // 255.0.0.0
ansl.ip_in_range("10.1.2.3", "10.0.0.0/8") // bright
```

`ip_in_range` returns `dim` when the address is outside the range or when the
two values use different address families.  An invalid address or CIDR is an
error.  `broadcast_address` is IPv4-only and raises an error for an IPv6
prefix, because IPv6 has no broadcast address.

## DNS

| Function | Result |
| --- | --- |
| `ansl.resolve(host) -> [text]` | addresses from the system resolver |
| `ansl.resolve_with_timeout(host, timeout_ms) -> [text]` | bounded lookup |
| `ansl.resolve_ipv4(host) -> [text]` | IPv4 addresses only |
| `ansl.resolve_ipv4_with_timeout(host, timeout_ms) -> [text]` | bounded IPv4 lookup |
| `ansl.resolve_ipv6(host) -> [text]` | IPv6 addresses only |
| `ansl.resolve_ipv6_with_timeout(host, timeout_ms) -> [text]` | bounded IPv6 lookup |
| `ansl.reverse(ip) -> text` | reverse name for an IP literal |
| `ansl.reverse_with_timeout(ip, timeout_ms) -> text` | bounded reverse lookup |

The default timeout is 5000 ms.  Explicit timeouts must be between 1 and 60000
ms.  A lookup returns at most 64 unique addresses; ordering is whatever the
system resolver produced and is not guaranteed.  IPv4-mapped IPv6 results may
appear when the resolver reports them.

An IP literal is handled without calling the resolver, and a family-specific
lookup of a literal from the wrong family is an error (for example,
`resolve_ipv4("::1")`).  Hostnames are validated before lookup: empty text,
empty or oversized labels, labels beginning or ending with `-`, embedded NULs,
and characters outside letters, digits, `-`, `_`, and `.` are rejected.  The
underscore is accepted for service-style names.  One trailing root dot is
accepted.

DNS failure, a timeout, or an allocation failure is a runtime error with a
diagnostic; a successful lookup returns a `[text]` list.  `reverse` requires an
IP literal and returns the reverse name reported by the system.

## TCP diagnostics

```agne
ansl.tcp_check(host, port) -> text
ansl.tcp_check_with_timeout(host, port, timeout_ms) -> text
```

The default timeout is 3000 ms; explicit timeouts are 1–60000 ms.  Ports must be
in 1–65535.  The check resolves the host, attempts a normal TCP connection to
each resolved address within the remaining budget, and closes the socket
immediately.  It does not send application data.

Report fields:

| Field | Meaning |
| --- | --- |
| `state` | `open`, `closed`, `timeout`, or `error` |
| `host` | the host text supplied by the caller |
| `port` | the port number |
| `address` | the address that accepted the connection, or empty |
| `elapsed_ms` | wall-clock time spent by the check |
| `detail` | `connected`, `connection refused`, a timeout message, or a socket error |

`closed` means the peer actively refused the connection.  `timeout` means no
answer arrived within the budget.  `error` covers local failures such as an
unusable address family or socket creation failure.  Some networks reject a
reserved address immediately instead of dropping it, so a timeout test can
legitimately observe `error` in that environment.

## TLS inspection

| Function | Result |
| --- | --- |
| `ansl.tls_inspect(host, port) -> text` | connect, validate, and describe the certificate |
| `ansl.tls_inspect_with_timeout(host, port, timeout_ms) -> text` | bounded inspection |
| `ansl.tls_verify(host, port) -> signal` | `bright` only when validation succeeds |
| `ansl.tls_verify_with_timeout(host, port, timeout_ms) -> signal` | bounded verification |
| `ansl.tls_certificate_pem(host, port) -> text` | retrieve the leaf certificate as PEM |
| `ansl.tls_certificate_pem_with_timeout(host, port, timeout_ms) -> text` | bounded retrieval |

The default timeout is 5000 ms; explicit timeouts are 1–60000 ms.  For a
hostname, ANSL sends SNI and checks the certificate against that name.  For an
IP literal, it checks the certificate's IP subject alternative names.

**Verification is on by default and is never silently disabled.**
`tls_inspect` and `tls_verify` validate the peer chain and hostname using
OpenSSL's default trust store.  On Linux and Windows the standard
`SSL_CERT_FILE` and `SSL_CERT_DIR` environment variables can point at a custom
CA bundle, which is useful for private deployments and deterministic tests.
`tls_verify` returns a signal: `bright` when the chain and name are valid,
`dim` when the handshake completed but validation failed.  A connection or
handshake failure is a runtime error instead.

`tls_certificate_pem` is deliberately retrieval-only: it performs the TLS
handshake with verification disabled so an expired, self-signed, or otherwise
invalid certificate can still be retrieved for analysis.  It does not claim the
certificate is trusted.  Use `tls_inspect` or `tls_verify` when a trust
decision is required.

When validation fails during `tls_inspect`, ANSL continues the handshake so the
certificate details remain available, then reports the failure through
`verified=no` and `verify_state=failed`.  This is reporting, not acceptance: no
later function treats the connection as verified.

`tls_inspect` report fields:

| Field | Meaning |
| --- | --- |
| `state` | `ok`, `handshake-failed`, or `connect-failed` |
| `address` | the resolved peer address |
| `protocol` | negotiated protocol, for example `TLSv1.3` |
| `cipher` | negotiated cipher suite |
| `verify_state` | `verified`, `failed`, or `not-checked` |
| `verified` | `yes` or `no` |
| `verify_code` | OpenSSL verification result code (`0` when valid) |
| `verify_error` | readable verification result (`ok` when valid) |
| `subject` | leaf certificate subject in RFC 2253 form |
| `issuer` | leaf certificate issuer |
| `not_before` | certificate start time in UTC |
| `not_after` | certificate expiry time in UTC |
| `expired` | `yes` or `no` |
| `self_signed` | `yes` or `no` |
| `hostname_match` | `yes` or `no` |
| `chain_depth` | peer certificate chain depth, `0` when unavailable |
| `certificate_retrieved` | `yes` or `no` |
| `error` | connection/handshake diagnostic, empty on success |

A plain TCP peer, a refused port, or a handshake timeout produces
`state=connect-failed` or `state=handshake-failed` with an `error` value and
`certificate_retrieved=no`; the report is still returned so the caller can
distinguish those cases.

## HTTP security inspection

```agne
ansl.http_inspect(host, port) -> text
ansl.http_inspect_with_timeout(host, port, timeout_ms) -> text
ansl.http_inspect_path(host, port, path) -> text
ansl.http_inspect_path_with_timeout(host, port, path, timeout_ms) -> text
```

The default timeout is 5000 ms; explicit timeouts are 1–60000 ms.  The function
opens a plain TCP connection, sends one `GET` request with `Connection: close`,
and reads response headers up to a 16 KiB limit.  It does not follow redirects,
send cookies or credentials, or read a response body.  The default path is `/`.
A custom path must begin with `/`, contain no spaces or control characters, and
be at most 2048 bytes.

This function is HTTP-only.  For HTTPS, inspect the TLS endpoint with
`tls_inspect`/`tls_verify`; ANSL does not silently upgrade or fall back between
the two protocols.

Report fields:

| Field | Meaning |
| --- | --- |
| `state` | `ok` or `error` |
| `error` | diagnostic when `state=error` |
| `version` | response protocol, for example `HTTP/1.1` |
| `status` | numeric status code |
| `reason` | reason phrase |
| `server` | `Server` header value, or empty |
| `content_type` | `Content-Type` value, or empty |
| `content_length` | `Content-Length` value, or empty |
| `location` | `Location` value, or empty |
| `redirect` | `yes` for a 3xx response with a non-empty `Location` |
| `strict_transport_security` | `yes` when HSTS is present and non-empty |
| `strict_transport_security_value` | HSTS value, or empty |
| `content_security_policy` | `yes` when CSP is present and non-empty |
| `content_security_policy_value` | CSP value, or empty |
| `x_content_type_options` | `yes` when present and non-empty |
| `x_frame_options` | `yes` when present and non-empty |
| `referrer_policy` | `yes` when present and non-empty |
| `permissions_policy` | `yes` when present and non-empty |
| `headers` | number of parsed header lines |
| `header_bytes` | bytes consumed by the header block |

Header presence means the header exists with a non-empty value; ANSL does not
judge whether a policy value is strong enough for a particular application.
Malformed status lines, a closed connection, or a timeout produce `state=error`
with an `error` value.  The header reader stops at 16 KiB; if the block does not
terminate within that limit, the received bytes are parsed as-is.

## Errors and limits

Invalid argument types, invalid hosts, invalid ports, invalid CIDR text, invalid
timeouts, and invalid HTTP paths are runtime errors with a non-empty
diagnostic.  Network failures are reported in the returned report for TCP, TLS,
and HTTP inspection; DNS failures and `tls_verify` connection failures are
runtime errors.

| Limit | Value |
| --- | --- |
| Maximum host length | 253 bytes |
| Maximum address results per lookup | 64 |
| Timeout range | 1–60000 ms |
| Default DNS / TCP / TLS / HTTP timeout | 5000 / 3000 / 5000 / 5000 ms |
| Maximum HTTP path | 2048 bytes |
| Maximum HTTP header block | 16 KiB |

All buffers are bounded and every allocation failure is reported as a normal
runtime error rather than a crash.

## What ANSL is and is not

ANSL is a native binding over the platform resolver and OpenSSL's `libssl` TLS
implementation.  It owns host/port/CIDR/path validation, bounded timeouts, HTTP
parsing, report formatting, allocation, and error translation.  It does not
implement DNS, TCP, TLS, certificate parsing, or cryptography itself.

Passing the deterministic test suite is not an independent security audit and
does not prove that a deployment is secure.  TLS verification is on by default
for `tls_inspect`/`tls_verify`, but callers remain responsible for trust-store
configuration, protocol choices, hostname policy, and authorized use.  See the
TLS section for the deliberate retrieval-only exception.

## Testing without the internet

The test suite uses deterministic local servers for TCP, HTTP, and TLS.  TLS
fixtures live in `tests/fixtures` and are committed, so CI does not need the
`cryptography` package, an OpenSSL command-line tool, or internet access.  The
fixtures include a test CA and valid, expired, wrong-host, and self-signed leaf
certificates.  IP, CIDR, DNS-literal, validation, and allocation-failure tests
are fully offline.  External network tests are optional and never required for
CI.

## Example

`examples/ansl_demo.agne` is an offline demonstration of IP parsing, CIDR
arithmetic, classification, and range checks:

```agne
summon ansl

forge range = ansl.cidr_info("192.168.1.10/24")
reveal(ansl.report_field(range, "network"))
reveal(ansl.report_field(range, "broadcast"))
reveal(ansl.report_field(range, "addresses"))
```

Run it with:

```sh
aphelion run examples/ansl_demo.agne
```
