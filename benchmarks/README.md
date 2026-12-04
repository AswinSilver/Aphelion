# Benchmarks

These benchmarks are small, transparent, and reproducible. They are not a
marketing ranking: they measure the checked-in implementations on one machine
with the toolchain and commands recorded below. Different CPUs, compilers,
Python builds, and Lua builds will produce different numbers.

## Recursive `fib(35)`

The workload is the naive recursive Fibonacci function, which makes about
29.9 million calls and returns `9227465`. All three programs compute the same
value and run in a fresh process, so each measurement includes reading,
parsing/loading, compiling, and executing the source.

Sources:

- `fibonacci/fib.agne` — Aphelion `orbit` recursion.
- `fibonacci/fib.py` — CPython recursion.
- `fibonacci/fib.lua` — Lua 5.4 recursion.

The Aphelion VM has a defensive default limit of 10,000,000 executed
instructions. The benchmark intentionally raises it:

```text
aphelion run --instruction-limit 2000000000 fibonacci/fib.agne
```

Without the override, `fib(35)` stops with a controlled `instruction limit`
runtime error. The limit is a safety bound, not a benchmark-only feature.

### Method

`fibonacci/run_benchmarks.py`:

1. runs one warm-up per language (not recorded);
2. runs five fresh processes per language;
3. verifies every process printed `9227465`;
4. reports the median, minimum, maximum, and mean wall-clock time;
5. writes the raw samples and environment metadata to `fibonacci/results.json`.

Run it from the repository root after building an optimized Aphelion binary:

```sh
make CFLAGS=-O2 build
python benchmarks/fibonacci/run_benchmarks.py --runs 5 --warmups 1
```

On Windows with MinGW, use `mingw32-make` and the OpenSSL overrides described
in the main README. Put the OpenSSL runtime directory and the Lua binary on
`PATH`.

### Measured result

Environment and versions:

| Item | Value |
| --- | --- |
| OS | Windows 10 (10.0.26300), AMD64 |
| CPU | Intel64 Family 6 Model 141 Stepping 1 |
| Aphelion | 0.2.0 |
| Compiler | GCC 16.1.0 (i686 MinGW), `-O2 -Wall -Wextra -Wpedantic -Werror` |
| Python | CPython 3.11.9 |
| Lua | Lua 5.4.6 |
| Iterations | 5 measured, 1 warm-up |

| Language | Median | Min | Max | Relative to fastest |
| --- | ---: | ---: | ---: | ---: |
| Lua 5.4.6 | 0.565 s | 0.554 s | 0.581 s | 1.00x |
| CPython 3.11.9 | 1.337 s | 1.296 s | 1.363 s | 2.37x |
| Aphelion 0.2.0 | 9.866 s | 9.509 s | 10.091 s | 17.46x |

**Aphelion is slower than both Python and Lua on this workload.** It is about
7.4x slower than CPython and 17.5x slower than Lua in this run. This is the
honest result; it is not being presented as a win.

Likely reasons, based on the implementation rather than speculation about the
other runtimes:

- Aphelion executes a tagged-union stack bytecode with an interpreter dispatch
  loop; it has no JIT and no inline caching.
- Every recursive call allocates a VM call frame and copies argument values.
- Most operations are generic runtime checks on `AphelionValue` tags rather
  than specialized integer paths.
- CPython and Lua both use mature, highly tuned interpreter implementations in
  C; Lua in particular has very low per-call overhead.

The benchmark does show that Aphelion's recursive functions, conditions, and
integer arithmetic produce the correct result over ~30 million calls without
exhausting the VM stack or leaking memory. It does not show competitive
performance, and no claim of competitive performance is made.

### Verification rerun

After the optional-build changes, the same workload was rerun on the same
Windows/AMD64 machine with a freshly built `-O2` Aphelion binary. Lua was not on
`PATH`, so that row was omitted rather than invented:

| Language | Median | Min | Max |
| --- | ---: | ---: | ---: |
| CPython 3.11.9 | 1.303 s | 1.295 s | 1.349 s |
| Aphelion `-O2` | 9.627 s | 9.554 s | 9.703 s |

This is consistent with the table above (normal run-to-run variation on the same
host). The committed `results.json` remains the complete three-language run
because it is the only measurement here that includes Lua. The benchmark sources,
warm-up, five measured fresh processes, output verification, and median logic
were unchanged.

### Reproducibility limits

- Only the Windows i686 build above has been measured locally. Linux x64 and
  Windows x64 measurements must be produced by the corresponding CI/release
  toolchain before being quoted.
- Timings include process startup and compilation, matching the fresh-process
  model used for all three languages.
- Results are sensitive to CPU frequency scaling, background load, and the
  Python/Lua builds. `results.json` records the exact environment observed by
  the script so a later run can be compared rather than guessed.
