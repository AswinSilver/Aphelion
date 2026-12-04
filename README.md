# Aphelion

[![CI](https://github.com/AswinSilver/Aphelion/actions/workflows/ci.yml/badge.svg)](https://github.com/AswinSilver/Aphelion/actions/workflows/ci.yml)

Aphelion is a small, statically typed programming language implemented from
scratch in C11. Source files use the `.agne` extension and are compiled to a
custom stack-based bytecode before executing in the Aphelion virtual machine.

The project is a real compiler pipeline, not a wrapper around another language:

```text
.agne source -> lexer -> AST parser -> semantic checker -> bytecode compiler
             -> .apb bytecode -> stack VM
```

A first program:

```agne
orbit greet(name: text) -> text {
    yield "Hello, " + name
}

reveal(greet("Aphelion"))
```

```text
Hello, Aphelion
```

![Aphelion CLI demo: version, a Records program, compile/disasm, and the REPL](assets/aphelion-demo.gif)

The animation is rendered from the actual stdout of the checked-in programs in
this repository. It is not fabricated output.

## Why another language?

Aphelion explores what a complete, readable language toolchain looks like when
every stage is written and documented in one C codebase: a hand-written lexer
and parser, an explicit AST and semantic pass, a portable bytecode format, and a
bounded interpreter. It is intentionally small enough to read end to end and
strict enough to reject malformed programs and hostile bytecode.

The design goals are:

- **Explicit semantics.** Types are inferred or annotated, checked before
  execution, and enforced again in the VM where it matters.
- **Bounded execution.** Parser depth, file sizes, call depth, stack usage, and
  instruction counts have controlled limits instead of crashing.
- **Portable bytecode.** `.apb` files are versioned, little-endian, validated
  before execution, and inspectable with `disasm`.
- **Predictable memory.** Runtime storage is reference counted and immutable
  where shared; there is no tracing garbage collector.
- **Honest scope.** Unsupported features are documented as unsupported rather
  than accepted as fake syntax.

## Features

**Language**

- `whole`, `decimal`, `signal`, `text`, and `glyph` values; `silent` as a
  function-return type.
- `forge` immutable bindings, `shift` mutable bindings, and `anchor`
  constant-expression bindings.
- `orbit` functions with typed parameters, typed returns, recursion, local
  variables, and `yield`.
- `when`/`otherwise`, `cycle`, `escape`, and `skip` control flow.
- Arithmetic, comparisons, short-circuit `and`/`or`, unary `not`, assignment,
  compound assignment, calls, strings, glyphs, `bright`, `dim`, and `hollow`.
- Immutable homogeneous primitive lists with typed annotations such as
  `[whole]`, checked indexing, and `traverse item in list` iteration.
- **Records**: named, typed field sets with nested construction, field access,
  nested assignment, structural equality, and copy-on-write semantics.
- Root-relative source modules via `summon "lib/math"` with canonical path
  checks and cycle detection.
- Builtins: `reveal`, `receive`, `to_text`, `to_whole`, `to_decimal`, `length`,
  `kind`, and `assert`.

**Toolchain**

- UTF-8 source input with line and column diagnostics.
- Bounded parser recursion and depth limits.
- A portable `.apb` bytecode format with validation and disassembly.
- A stack VM with tagged values, reference-counted text/lists/records, and
  controlled failure modes.
- One-line, fresh-scope `repl` with compiler-driven expression echo.
- Commands for `run`, `check`, `compile`, `tokens`, `ast`, `disasm`, `repl`,
  `--version`, and `--help`.

**Native modules**

- `summon acsl` — an optional typed native binding over OpenSSL `libcrypto`
  (plus vendored Argon2) for hashing, HMAC, AES-256-GCM, ChaCha20-Poly1305,
  CSPRNG, Argon2id, and PBKDF2. See [`docs/ACSL.md`](docs/ACSL.md). Enabled by
  default; disable it with `APHELION_ENABLE_ACSL=OFF` (CMake) or
  `APHELION_ENABLE_ACSL=0` (Make).
- `summon ansl` — IP/CIDR utilities, DNS lookups, bounded TCP checks, TLS
  inspection, and HTTP security-header inspection, built on the platform
  resolver and OpenSSL `libssl`. See [`docs/ANSL.md`](docs/ANSL.md). IP, CIDR,
  DNS, TCP, and plain HTTP work without OpenSSL; TLS is the separate
  `APHELION_ENABLE_ANSL_TLS` option (enabled by default).

Native modules are compiled in when enabled; no code or library is loaded at
runtime.

## Platforms

| Platform | Status |
| --- | --- |
| Windows x64 | Supported release target (UCRT64/MinGW toolchain). |
| Linux x64 (glibc 2.35+) | Supported release target. |
| Windows i686 | Builds locally for development; not a release target. |
| macOS / other | Not supported. |

Full release binaries link OpenSSL dynamically for ACSL and ANSL TLS. Windows
packages ship the matching `libssl-<major>-x64.dll` and
`libcrypto-<major>-x64.dll`; Linux uses the distribution's `libssl.so.3` and
`libcrypto.so.3`. Minimal builds with `APHELION_ENABLE_ACSL=OFF` and
`APHELION_ENABLE_ANSL_TLS=OFF` require no OpenSSL headers, libraries, or runtime
DLLs. See [`docs/BUILDING.md`](docs/BUILDING.md),
[`docs/RELEASE.md`](docs/RELEASE.md), and [`docs/QUICKSTART.md`](docs/QUICKSTART.md).

## Installation

Build from source with a C11 compiler. The default build includes ACSL and ANSL
TLS and therefore needs OpenSSL 3.0+ development files:

```sh
git clone https://github.com/AswinSilver/Aphelion.git
cd Aphelion
make CFLAGS=-O2 build
make test
```

For a build with no OpenSSL dependency at all, disable both optional features:

```sh
make APHELION_ENABLE_ACSL=0 APHELION_ENABLE_ANSL_TLS=0 build
```

On Windows with MinGW, use `mingw32-make`, and set `OPENSSL_CFLAGS` /
`OPENSSL_LIBS` if OpenSSL is not on the default search path:

```powershell
mingw32-make OS=Windows_NT CC=gcc PYTHON=python `
  OPENSSL_CFLAGS=-IC:/mingw32/opt/include `
  OPENSSL_LIBS="-LC:/mingw32/opt/lib -lssl -lcrypto" build
```

A direct compiler invocation also works; see `docs/QUICKSTART.md`. CMake is
supported for both platforms. Packaged releases are produced by the workflow in
`docs/RELEASE.md`; no prebuilt binary is claimed here.

## Records

Records are named, typed field sets with nested construction, field access,
nested assignment, structural equality, and copy-on-write semantics. This
example also shows a function returning a record:

```agne
record Point {
    x: whole
    y: whole
}

record Segment {
    start: Point
    end: Point
    label: text
}

orbit midpoint(segment: Segment) -> Point {
    yield assemble Point {
        x: (segment.start.x + segment.end.x) / 2
        y: (segment.start.y + segment.end.y) / 2
    }
}

shift segment = assemble Segment {
    start: assemble Point { x: 0, y: 0 }
    end: assemble Point { x: 10, y: 4 }
    label: "diagonal"
}

reveal(midpoint(segment))
segment.end.x = 20
reveal(segment.end.x)
reveal(kind(segment))
```

```
Point { x: 5, y: 2 }
20
record
```

`record` and `assemble` are contextual words, not reserved keywords, so existing
programs that use those names keep working. Field values are copied on
assignment, and `forge`/`anchor` bindings cannot have their fields assigned.
Records may not be recursive and lists remain scalar-only, so cycles cannot be
created from source.

## Command line

```text
aphelion run file.agne                     compile and execute source
aphelion run --instruction-limit N file.agne
aphelion check file.agne                   parse and type-check only
aphelion compile file.agne                 write file.apb beside the source
aphelion tokens file.agne                  print lexer tokens and locations
aphelion ast file.agne                     print the parsed AST
aphelion disasm file.apb                   print bytecode instructions
aphelion repl                              one-line, fresh-scope REPL
aphelion --version                         print the compiler version
aphelion --help                            print command help
```

The VM has a defensive default limit of 10,000,000 executed instructions. Use
`--instruction-limit N` for deliberately long-running workloads; exhausting the
limit is a controlled runtime error, not a crash. See [`docs/CLI.md`](docs/CLI.md).

## Architecture

```text
        .agne source
             |
        +----v-----+     +----------+     +-----------+     +----------+
        |  lexer   | --> |  parser  | --> | semantic  | --> | compiler |
        +----------+     +----------+     +-----------+     +----+-----+
                                                                 |
                                            +--------------------+--------------------+
                                            |                                         |
                                     in-memory bytecode                       .apb writer/reader
                                            |                                         |
                                     +------v------+                           +------v------+
                                     | stack VM    | <------------------------ | validated   |
                                     | (bounded)   |                           | bytecode    |
                                     +------+------+                           +-------------+
                                            |
                              +-------------+-------------+
                              |                           |
                        built-in runtime            native registry
                        (text/list/record)          (acsl, ansl)
```

Module loading parses imported sources independently, checks canonical paths and
cycles, and links them into one self-contained program before bytecode
generation. The VM never evaluates source text or loads code at runtime.

See [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) for module boundaries and
ownership rules.

## Benchmarks

The repository includes a reproducible recursive `fib(35)` benchmark comparing
Aphelion, CPython, and Lua. Each language runs the same naive recursion in a
fresh process, one warm-up plus five measured runs, medians reported.

Measured on Windows 10 / AMD64, GCC 16.1.0 (i686 MinGW) at `-O2`:

| Language | Median | Min | Max | Relative |
| --- | ---: | ---: | ---: | ---: |
| Lua 5.4.6 | 0.565 s | 0.554 s | 0.581 s | 1.00x |
| CPython 3.11.9 | 1.337 s | 1.296 s | 1.363 s | 2.37x |
| Aphelion 0.2.0 | 9.866 s | 9.509 s | 10.091 s | 17.46x |

**Aphelion is slower than both Python and Lua on this workload.** That is the
honest result: a tagged-union stack interpreter with no JIT or inline caching is
not competitive with mature runtimes on call-heavy integer recursion. The
benchmark does show that Aphelion executes ~30 million recursive calls with
correct results and bounded memory. Sources, the runner, raw samples, and the
full methodology are in [`benchmarks/README.md`](benchmarks/README.md).

## Memory management

Aphelion does **not** have a tracing garbage collector. Runtime storage uses
explicit ownership and reference counting:

- Scalars are copied by value and own no heap storage.
- `text`, typed lists, and records are reference counted. Copies retain, the
  last release frees.
- Lists and records are immutable; mutation is copy-on-write, so aliases never
  observe a change.
- Recursive record types and lists of records are rejected, so cycles cannot be
  constructed from Aphelion source.
- Reference counts are not atomic; a VM must not be run from multiple threads.

The full design, ownership rules, error-path cleanup, and the audit performed
for this release are in [`docs/MEMORY.md`](docs/MEMORY.md). Passing the test
suite is evidence about tested paths, not a formal proof of memory safety.

## ACSL and ANSL

ACSL and ANSL are **native bindings**, not independent cryptography or
networking implementations.

- **ACSL** owns a typed function surface, argument/length validation, byte-buffer
  conversion, bounded allocation, error translation, and cleanup. The
  cryptographic algorithms come from OpenSSL `libcrypto` and the vendored
  upstream Argon2 source. `libssl` belongs to ANSL/TLS, not ACSL's operations.
  ACSL is optional at build time (`APHELION_ENABLE_ACSL`); when it is absent,
  imports fail with a clear "unavailable in this build" diagnostic.
- **ANSL** owns host/port/CIDR/path validation, bounded timeouts, HTTP parsing,
  report formatting, and error translation. DNS and TLS come from the platform
  resolver and OpenSSL `libssl`. IP/CIDR/DNS/TCP/HTTP do not need OpenSSL; only
  the `tls_*` functions require `APHELION_ENABLE_ANSL_TLS`.

Passing the ACSL/ANSL tests is **not** an independent security audit, formal
verification, or proof that a deployment is secure. See
[`docs/ACSL.md`](docs/ACSL.md) and [`docs/ANSL.md`](docs/ANSL.md) for the exact
scope, limits, and security notes.

## Building from source

Requirements: a C11 compiler; Python 3.10+ and pytest for the test suite; and,
only for the optional native modules, OpenSSL 3.0+ development files. Argon2 is
vendored under `third_party/argon2`.

```sh
make build          # ACSL and ANSL TLS enabled (requires OpenSSL)
make test
make sanitize       # requires ASan/UBSan runtime support
make clean
```

Minimal build without OpenSSL headers or libraries:

```sh
make APHELION_ENABLE_ACSL=0 APHELION_ENABLE_ANSL_TLS=0 build
```

CMake equivalents:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure --no-tests=error

cmake -S . -B build-minimal \
  -DAPHELION_ENABLE_ACSL=OFF -DAPHELION_ENABLE_ANSL_TLS=OFF
cmake --build build-minimal
```

`OPENSSL_CFLAGS`/`OPENSSL_LIBS` (Make) and `OpenSSL_ROOT_DIR` (CMake) override
OpenSSL discovery. Native Windows builds also link `-lws2_32 -lshell32`; Linux
links `-lm -pthread`. See [`docs/BUILDING.md`](docs/BUILDING.md) for Windows and
Linux requirements, both feature configurations, runtime dependencies, and
release packaging.

## Testing

```sh
python -m pip install pytest
python -m pytest -q
```

The suite builds all `src/*.c` files with warnings as errors and tests the
public CLI, lexer/parser/semantic/bytecode pipeline, runtime behavior, records,
modules, ACSL, ANSL, malformed bytecode, injected allocation failures, and
bounded fuzzing. ANSL network tests use loopback servers and committed TLS
fixtures, so they do not require internet access.

For a build with either optional feature disabled, run the focused contract
tests against that exact binary:

```sh
APHELION_TEST_EXECUTABLE=./aphelion \
APHELION_TEST_ACSL=0 APHELION_TEST_ANSL_TLS=0 \
  python -m pytest -q tests/test_minimal_build.py
```

Those tests cover core/Records execution, IP/CIDR/DNS/TCP, and the explicit
unavailable-module diagnostics. The default configuration still runs the full
suite, including ACSL and ANSL TLS behavior.

```sh
python tools/fuzz_harness.py source --executable ./aphelion --cases 500 --seed 2026
python tools/fuzz_harness.py bytecode --executable ./aphelion --cases 500 --seed 2026
```

Fuzzing checks bounded finite corpora, not exhaustive safety. The authoritative
Linux and sanitizer gates run in CI; local environment gaps are documented in
`DEVELOPMENT_STATUS.md`.

## Documentation

- [`docs/LANGUAGE_SPEC.md`](docs/LANGUAGE_SPEC.md): implemented semantics and
  vocabulary, including Records.
- [`docs/GRAMMAR.md`](docs/GRAMMAR.md): lexical and syntactic grammar.
- [`docs/BYTECODE.md`](docs/BYTECODE.md): instruction set and `.apb` layout.
- [`docs/MEMORY.md`](docs/MEMORY.md): reference-counted memory design and audit.
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md): module boundaries and
  ownership.
- [`docs/CLI.md`](docs/CLI.md): command behavior and exit statuses.
- [`docs/BUILDING.md`](docs/BUILDING.md): Windows/Linux builds, optional ACSL
  and ANSL TLS, OpenSSL discovery, runtime dependencies, and release packages.
- [`docs/QUICKSTART.md`](docs/QUICKSTART.md): install, build, run, troubleshoot.
- [`docs/RELIABILITY.md`](docs/RELIABILITY.md): semantics, limits, safety scope.
- [`docs/RELEASE.md`](docs/RELEASE.md) and
  [`docs/RELEASE_GATE.md`](docs/RELEASE_GATE.md): packaging and CI gates.
- [`docs/COLLECTIONS_DESIGN.md`](docs/COLLECTIONS_DESIGN.md): immutable lists.
- [`docs/MODULES_DESIGN.md`](docs/MODULES_DESIGN.md): module loading/linking.
- [`docs/REPL.md`](docs/REPL.md): interactive behavior and limits.
- [`benchmarks/README.md`](benchmarks/README.md): benchmark methodology.
- [`DEVELOPMENT_STATUS.md`](DEVELOPMENT_STATUS.md): verified checks and known
  environment gaps.

## Contributing

Keep changes consistent with the existing pipeline: a language change normally
touches the lexer, parser/AST, semantic checker, compiler, bytecode validation,
VM, disassembly, tests, and docs together. Run the full suite before proposing a
change. Do not weaken warnings-as-errors, remove tests to make a change pass, or
claim a platform/sanitizer result that was not actually run. See
`docs/ARCHITECTURE.md` and `DEVELOPMENT_STATUS.md` first.

## License

Aphelion is distributed under the MIT License. See [`LICENSE`](LICENSE) for the
complete text.
