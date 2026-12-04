"""Regressions for Makefile incremental builds and portable cleaning.

GNU make does not consider changed command-line variables to be out-of-date
prerequisites, so the Makefile records the effective build flags in a stamp.
These tests use a small synthetic project so they exercise the real Makefile
without depending on OpenSSL or the full source tree.
"""

from __future__ import annotations

import os
import re
import shutil
import subprocess
from pathlib import Path

import pytest

from conftest import ROOT


MAKE = shutil.which("mingw32-make") if os.name == "nt" else None
if MAKE is None:
    MAKE = shutil.which("make")
COMPILER = shutil.which("gcc") or shutil.which("cc")

MINIMAL_FLAGS = ("APHELION_ENABLE_ACSL=0", "APHELION_ENABLE_ANSL_TLS=0")
FULL_FLAGS = ("APHELION_ENABLE_ACSL=1", "APHELION_ENABLE_ANSL_TLS=1")


def supports_file_function(make: str) -> bool:
    try:
        result = subprocess.run(
            [make, "--version"], capture_output=True, text=True,
            encoding="utf-8", errors="replace", timeout=30, check=False,
        )
    except OSError:
        return False
    match = re.search(r"GNU Make (\d+)\.(\d+)", result.stdout)
    if match is None:
        return False
    return (int(match.group(1)), int(match.group(2))) >= (4, 0)


pytestmark = [
    pytest.mark.skipif(MAKE is None, reason="GNU make is unavailable"),
    pytest.mark.skipif(COMPILER is None, reason="a C compiler is unavailable"),
    pytest.mark.skipif(
        MAKE is not None and not supports_file_function(MAKE),
        reason="the Makefile requires GNU make >= 4.0",
    ),
]


@pytest.fixture()
def make_project(tmp_path: Path) -> Path:
    project = tmp_path / "make project"
    source = project / "src"
    source.mkdir(parents=True)
    shutil.copyfile(ROOT / "Makefile", project / "Makefile")
    (source / "core.c").write_text(
        "int main(void) { return 0; }\n", encoding="utf-8")
    (source / "acsl_stub.c").write_text(
        "int acsl_stub_marker(void) { return 0; }\n", encoding="utf-8")
    (source / "ansl_tls.c").write_text(
        "int ansl_tls_marker(void) { return 0; }\n", encoding="utf-8")
    (source / "ansl_tls_stub.c").write_text(
        "int ansl_tls_stub_marker(void) { return 0; }\n", encoding="utf-8")
    return project


def run_make(project: Path, *arguments: str,
             dry_run: bool = False) -> subprocess.CompletedProcess[str]:
    command = [MAKE, "-C", str(project)]
    if dry_run:
        command.append("-n")
    command.append(f"CC={COMPILER}")
    if os.name == "nt":
        command.append("OS=Windows_NT")
    command.extend(arguments)
    return subprocess.run(
        command, capture_output=True, text=True, encoding="utf-8",
        errors="replace", timeout=300, check=False,
    )


def compiled_sources(result: subprocess.CompletedProcess[str]) -> set[str]:
    return set(re.findall(r'-c -o "[^"]+" "([^"]+)"', result.stdout))


def test_changing_feature_flags_recompiles_every_source(make_project: Path) -> None:
    build = run_make(make_project, *MINIMAL_FLAGS)
    assert build.returncode == 0, build.stdout + build.stderr

    toggled = run_make(make_project, *FULL_FLAGS, dry_run=True)
    assert toggled.returncode == 0, toggled.stdout + toggled.stderr
    assert compiled_sources(toggled) >= {
        "src/core.c", "src/acsl_stub.c", "src/ansl_tls.c",
    }
    assert "-DAPHELION_ENABLE_ACSL=1" in toggled.stdout

    back = run_make(make_project, *MINIMAL_FLAGS, dry_run=True)
    assert back.returncode == 0, back.stdout + back.stderr
    assert "src/core.c" in compiled_sources(back)
    assert "src/ansl_tls_stub.c" in compiled_sources(back)


def test_repeated_build_with_same_flags_is_incremental(make_project: Path) -> None:
    build = run_make(make_project, *MINIMAL_FLAGS)
    assert build.returncode == 0, build.stdout + build.stderr

    repeated = run_make(make_project, *MINIMAL_FLAGS, dry_run=True)
    assert repeated.returncode == 0, repeated.stdout + repeated.stderr
    assert compiled_sources(repeated) == set()


def test_changing_compiler_flags_recompiles_objects(make_project: Path) -> None:
    build = run_make(make_project, *MINIMAL_FLAGS)
    assert build.returncode == 0, build.stdout + build.stderr

    changed = run_make(
        make_project, *MINIMAL_FLAGS, "CFLAGS=-O1", dry_run=True)
    assert changed.returncode == 0, changed.stdout + changed.stderr
    assert "src/core.c" in compiled_sources(changed)
    assert "-O1" in changed.stdout


def test_clean_removes_artifacts_and_succeeds_when_empty(make_project: Path) -> None:
    build = run_make(make_project, *MINIMAL_FLAGS)
    assert build.returncode == 0, build.stdout + build.stderr
    executable = make_project / (
        "aphelion.exe" if os.name == "nt" else "aphelion")
    assert executable.exists()
    assert list((make_project / "src").glob("*.o"))
    # Cross-platform leftovers and sanitizer artifacts are cleaned as before.
    (make_project / "aphelion-sanitize").write_bytes(b"")
    (make_project / "aphelion-sanitize.exe").write_bytes(b"")
    if os.name != "nt":
        (make_project / "aphelion.exe").write_bytes(b"")

    first = run_make(make_project, *MINIMAL_FLAGS, "clean")
    assert first.returncode == 0, first.stdout + first.stderr
    assert not executable.exists()
    assert not (make_project / "aphelion-sanitize").exists()
    assert not (make_project / "aphelion-sanitize.exe").exists()
    assert not (make_project / "aphelion.exe").exists()
    assert not list((make_project / "src").glob("*.o"))
    assert not list((make_project / "src").glob("*.d"))
    assert (make_project / "src" / "core.c").exists()

    second = run_make(make_project, *MINIMAL_FLAGS, "clean")
    assert second.returncode == 0, second.stdout + second.stderr
