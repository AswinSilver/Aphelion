# Windows/Linux release gate

Configured jobs are not evidence of successful native runs. See the current
section of `../DEVELOPMENT_STATUS.md` for actual environment/results. A native
Windows i686 MinGW build and a fresh x86-64 Debian WSL2 build have passed
locally, including the latter's ASan/UBSan/leak checks. The hosted Stage 1 run
passed the distinct UCRT64 x86-64 and Ubuntu Linux packaging jobs. Aphelion's
official release targets are Windows x64 and Linux x64; macOS is not
a release or required CI target. No memory-safety proof or exhaustive fuzzing
is claimed.

The manual Stage 1 binary packaging workflow is documented in
[`RELEASE.md`](RELEASE.md). It consumes native artifacts only after these
build/smoke/dependency gates and creates review-only Actions artifacts; it does
not create a GitHub Release or publish packages.

The separate `public-release.yml` workflow is manual and requires an existing
`vX.Y.Z` tag. It validates the tag's commit SHA and version against
`include/aphelion/version.h` and the tested binaries, builds both supported
targets, and only creates a public GitHub Release from the protected
`public-release` environment job. It never pushes tags. Configure that
environment's required reviewers before using the workflow. The repository
uses the MIT License in the root `LICENSE` file; the release packager requires
that file and includes it in every archive's manifest and checksum set.

## Native Windows (MSYS2 UCRT64)

Install MSYS2, open its **UCRT64** terminal, update it (reopen if requested),
then install the actual native packages used by CI:

```sh
pacman -Syu
pacman -S --needed file make mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-make mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-python mingw-w64-ucrt-x86_64-python-pytest mingw-w64-ucrt-x86_64-openssl
gcc -dumpmachine                 # expect x86_64-w64-mingw32
make OS=Windows_NT CC=gcc build
make OS=Windows_NT CC=gcc test
python tools/release_smoke.py --executable ./aphelion.exe
cmake -S . -B build-windows -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build-windows --config Release --parallel
ctest --test-dir build-windows -C Release --output-on-failure --no-tests=error
file aphelion.exe
objdump -p aphelion.exe
```

Use native UCRT64 GCC/Python, not MSYS/Cygwin compilers or an unrelated Python.
The workflow checks the compiler triple and PE x86-64 imports. A local
32-bit MinGW toolchain can use `mingw32-make` instead of `make`, but its result
does not verify the configured 64-bit CI toolchain. See `QUICKSTART.md` for
the direct GCC/PowerShell source-list command. An `.exe` suffix alone does not
establish native Windows support. Rebuild after switching platforms; never
reuse another platform's objects or CMake cache.

### Native is not necessarily standalone

Inspect imports for each actual release toolchain. The locally verified i686
GCC 16.1.0 binaries import `libmcfgthread-2.dll` and, because of the ACSL and
ANSL native modules, `libssl-3.dll` and `libcrypto-3.dll`, as well as Windows
CRT/system DLLs; they have no MSYS/Cygwin runtime imports. A copy of
`aphelion.exe` with only those DLLs beside it, run with PATH restricted to that
directory and `System32`, printed the version and ran `examples/acsl_demo.agne`
and `examples/ansl_demo.agne` correctly, so the OpenSSL runtime dependency
resolves from the package directory.

The CI UCRT64 x64 build has a different import set: it bundles the OpenSSL
runtime DLLs from MSYS2's OpenSSL package (`libssl-<major>-x64.dll` and
`libcrypto-<major>-x64.dll`), and its `manifest.json` records them as
non-system dependencies. The bundled DLL names therefore follow the OpenSSL
major version; do not hard-code one spelling.

Before distributing binaries, supply any required redistributable toolchain
DLLs with their licenses, or use and verify an appropriate self-contained
link configuration. `tools/release_package.py windows` resolves every
non-system DLL from the executable directory, Windows system directories, and
PATH, then bundles the resolved files beside `aphelion.exe`; the release
package therefore contains the OpenSSL runtime named above (and its own
non-system dependencies, if any). Then run the portable release smoke on a
clean target without the developer toolchain on PATH. The full pytest suite
separately requires a C compiler for its native test drivers. The
`workflow_dispatch` "Stage 1 release packages" run does the whole sequence on
GitHub: build, smoke, package, verify the archive, and execute the extracted
package with a sanitized PATH.

Windows arguments and source/APB file operations use checked native wide APIs
with UTF-8 at the C boundary. Unicode/spaced filenames and module roots are
regression-tested; no active ANSI-code-page workaround is needed for paths.
Source text/identifier/glyph support remains as specified in `LANGUAGE_SPEC.md`.

## Linux

For Debian/Ubuntu, install a compiler **and C development headers**, Make,
CMake, Python >=3.10/pytest, and the artifact inspection tools. For example:

```sh
sudo apt-get update
sudo apt-get install gcc libc6-dev libssl-dev make cmake python3 python3-pytest binutils file
make CC=gcc PYTHON=python3 build
make CC=gcc PYTHON=python3 test
python3 tools/release_smoke.py --executable ./aphelion
cmake -S . -B build-linux -DCMAKE_C_COMPILER=gcc -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build-linux --config Release --parallel
ctest --test-dir build-linux -C Release --output-on-failure --no-tests=error
```

Sanitizer commands and the documented container-specific PIE workaround are
in `QUICKSTART.md`. Missing sanitizer libraries must fail, not disable checks.

## Run the actual GitHub gates

The repository records the hosted results in `DEVELOPMENT_STATUS.md`. A future
remote run requires an authenticated GitHub account and explicit approval; do
not publish generated binaries, private `.omnirush` state, credentials, or
temporary reports. This local review does not dispatch workflows or publish
anything.

On GitHub, select **Actions > CI > Run workflow**, choose that branch, and run
it. `workflow_dispatch` must be available on the repository's default branch.
Alternatively, from an authenticated GitHub CLI terminal:

```sh
gh workflow run ci.yml --repo OWNER/REPO --ref BRANCH
gh run list --repo OWNER/REPO --workflow ci.yml --limit 5
gh run watch RUN_ID --repo OWNER/REPO --exit-status
gh run view RUN_ID --repo OWNER/REPO --log-failed
```

Review all three official jobs: Windows MinGW, Linux build/test, and Linux
sanitizers. Record the run URL, commit SHA, compiler versions, test/skip counts,
and failures in `DEVELOPMENT_STATUS.md`. Do not infer a pass from workflow YAML
parsing, a cross-compile, a Linux binary named `.exe`, or the local source-copy
test. A source-only temporary copy was tested locally; an actual clean Git
clone is still checked by Actions' checkout/build steps.
