# Building Aphelion

This document covers supported build configurations, optional native modules,
runtime dependencies, tests, and release packages. Aphelion is C11; the core
compiler, bytecode format, VM, Records, and non-TLS ANSL features do not need
OpenSSL.

## Supported targets

| Platform | Toolchain | Status |
| --- | --- | --- |
| Windows x64 | MSYS2 UCRT64, GCC, MinGW Make or CMake | Release target |
| Linux x64 | GCC (CI-tested), GNU Make or CMake | Release target (glibc 2.35+) |
| Windows i686 | MinGW | Development builds only |
| macOS / other | C11 compiler | Not a supported release target |

## Build-time requirements

Core build:

- A C11 compiler. The current workflows build with GCC; Clang and MSVC are not
  covered by them and are not claimed as validated toolchains.
- GNU Make 4.0 or newer when building with the Makefile (it uses `$(file)` to
  detect changed feature and compiler flags); CMake does not require GNU Make.
- Python 3.10+ with pytest only when `BUILD_TESTING=ON` or `make test` is used.
- On Linux, `pthread` and `libm` come from the system toolchain.
- On Windows, the native Win32 socket and shell libraries (`ws2_32`,
  `shell32`) come from the MinGW runtime.

Optional ACSL (`APHELION_ENABLE_ACSL=ON`, default):

- OpenSSL 3.0+ development headers.
- OpenSSL `libcrypto` at link time.
- The vendored Argon2 sources under `third_party/argon2` (no external package).

Optional ANSL TLS (`APHELION_ENABLE_ANSL_TLS=ON`, default):

- OpenSSL 3.0+ development headers.
- OpenSSL `libssl` and `libcrypto` at link time.

ANSL IP, CIDR, DNS, TCP, and plain HTTP inspection do not use OpenSSL and remain
available in every configuration. ANSL TLS is the only ANSL feature that needs
`libssl`.

The CI toolchains use recent MSYS2 UCRT64 OpenSSL and Ubuntu `libssl-dev`.
OpenSSL 3.x and 4.x have both been used; the build requires the OpenSSL 3.0 API
baseline or newer.

## Feature options

| Makefile variable | CMake option | Default | Effect when `0`/`OFF` |
| --- | --- | --- | --- |
| `APHELION_ENABLE_ACSL` | `APHELION_ENABLE_ACSL` | `1` / `ON` | Omit all ACSL sources, headers, registration, and `libcrypto`; `summon acsl` reports an unavailable-module error. |
| `APHELION_ENABLE_ANSL_TLS` | `APHELION_ENABLE_ANSL_TLS` | `1` / `ON` | Omit `ansl_tls.c` and `libssl`; ANSL keeps its registry shape, and `ansl.tls_*` calls report that TLS is unavailable. |

The two options are independent. For example, ACSL can be enabled while ANSL TLS
is disabled when the environment has `libcrypto` but not `libssl`.

ACSL is registered before ANSL in every configuration. Its function-index range
is reserved even when ACSL is disabled, so ANSL native indices in existing
`.apb` files do not move. The build has a static assertion that keeps that count
in sync with the ACSL registry.

## Linux

Install a compiler, `make`, and (for the default configuration) OpenSSL
development files:

```sh
sudo apt-get update
sudo apt-get install --no-install-recommends --yes \
  build-essential make libssl-dev
```

Build and test:

```sh
make CC=gcc build
make CC=gcc test
```

Minimal build with no OpenSSL development package:

```sh
make CC=gcc APHELION_ENABLE_ACSL=0 APHELION_ENABLE_ANSL_TLS=0 build
```

CMake:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure --no-tests=error

cmake -S . -B build-minimal \
  -DAPHELION_ENABLE_ACSL=OFF -DAPHELION_ENABLE_ANSL_TLS=OFF
cmake --build build-minimal --config Release --parallel
```

The minimal CMake configuration runs `tests/test_minimal_build.py` through
CTest, because the helper executables used by the full suite link the optional
OpenSSL-backed modules directly.

## Windows (MSYS2 UCRT64)

Install the UCRT64 toolchain, Make, CMake, Python, pytest, and OpenSSL for the
default configuration:

```sh
pacman -S --needed \
  mingw-w64-ucrt-x86_64-gcc \
  mingw-w64-ucrt-x86_64-make \
  mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-python \
  mingw-w64-ucrt-x86_64-python-pytest \
  mingw-w64-ucrt-x86_64-openssl
```

From an MSYS2 UCRT64 shell:

```sh
mingw32-make OS=Windows_NT CC=gcc PYTHON=python build
mingw32-make OS=Windows_NT CC=gcc PYTHON=python test
```

If OpenSSL is installed under a custom prefix such as `C:/mingw32/opt`, pass:

```sh
mingw32-make OS=Windows_NT CC=gcc PYTHON=python \
  OPENSSL_CFLAGS=-IC:/mingw32/opt/include \
  OPENSSL_LIBS="-LC:/mingw32/opt/lib -lssl -lcrypto" build
```

Minimal Windows build:

```sh
mingw32-make OS=Windows_NT CC=gcc \
  APHELION_ENABLE_ACSL=0 APHELION_ENABLE_ANSL_TLS=0 build
```

CMake with MinGW Makefiles:

```sh
cmake -S . -B build -G "MinGW Makefiles" \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure --no-tests=error
```

Set `-DAPHELION_ENABLE_ACSL=OFF -DAPHELION_ENABLE_ANSL_TLS=OFF` for a minimal
build. The release workflow builds with the UCRT64 GCC toolchain and checks that
the executable is a native x86-64 PE image with no MSYS/Cygwin runtime imports.

## Runtime dependencies

Build-time dependencies and runtime dependencies are different:

| Configuration | Windows runtime | Linux runtime |
| --- | --- | --- |
| Default (ACSL + ANSL TLS) | `libssl-<major>-x64.dll` and `libcrypto-<major>-x64.dll` beside `aphelion.exe`, or discoverable on `PATH` | System `libssl.so.3` and `libcrypto.so.3` |
| ACSL only | `libcrypto-<major>-x64.dll` | System `libcrypto.so.3` |
| ANSL TLS only | `libssl-<major>-x64.dll` and `libcrypto-<major>-x64.dll` | System `libssl.so.3` and `libcrypto.so.3` |
| Minimal (both off) | No OpenSSL DLLs | No OpenSSL libraries |

The Windows release package bundles the exact OpenSSL DLLs it links against and
verifies the imports before packaging. Linux release binaries link the
distribution OpenSSL and require a compatible `libssl.so.3`/`libcrypto.so.3` at
runtime. Minimal builds have no OpenSSL runtime requirement.

Aphelion does not load compiler code, bytecode, or native modules dynamically at
runtime. `summon acsl`/`summon ansl` select compiled-in functions; they never
open a shared library.

## Tests

Full configuration:

```sh
python -m pytest -q
```

Minimal or partially enabled configuration:

```sh
APHELION_TEST_EXECUTABLE=./aphelion \
APHELION_TEST_ACSL=0 APHELION_TEST_ANSL_TLS=0 \
  python -m pytest -q tests/test_minimal_build.py
```

`tests/test_minimal_build.py` checks core execution, Records, IP/CIDR, DNS
literal resolution, a loopback TCP connection, and the unavailable-module
diagnostics for ACSL and ANSL TLS. The full suite additionally exercises ACSL,
ANSL TLS, allocation-failure paths, malformed bytecode, and bounded fuzzing.
Sanitizer builds are configured with `APHELION_ENABLE_SANITIZERS=ON` in CMake or
`make sanitize`, and must not be reported as passing unless the sanitizer
runtime actually linked.

## Release packages

Release packaging keeps the existing targets:

- Windows x64, native UCRT64 toolchain.
- Linux x64, glibc 2.35 baseline.

The release workflow builds the default full configuration, runs the full test
suite and CTest, inspects the executable identity and runtime imports/dependencies,
then packages the binary, examples, `LICENSE`, manifest, and checksums. Clean
install jobs extract the package, verify `SHA256SUMS`, sanitize `PATH`, and run
the version, hello, module, ACSL, and ANSL examples without a development
toolchain. Minimal packages are not produced by the current workflow; the
minimal configuration is covered by CI builds and contract tests.
