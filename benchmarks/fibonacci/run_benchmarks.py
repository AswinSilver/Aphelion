#!/usr/bin/env python3
"""Reproducible recursive fib(35) benchmark for Aphelion, CPython, and Lua.

Each measurement runs a fresh process, which includes source reading, parsing,
compilation, and execution for every language.  The Aphelion invocation raises
the VM instruction limit explicitly; the CLI's default limit is deliberately
low (10,000,000) and would stop fib(35) early.

Usage:
    python run_benchmarks.py [--aphelion PATH] [--runs N] [--warmups N]
                             [--lua PATH] [--json PATH]
"""

from __future__ import annotations

import argparse
import json
import os
import platform
import shutil
import statistics
import subprocess
import sys
import time
from pathlib import Path


HERE = Path(__file__).resolve().parent
EXPECTED = "9227465"
INSTRUCTION_LIMIT = "2000000000"


def executable(root: Path, name: str) -> Path:
    suffix = ".exe" if sys.platform == "win32" else ""
    return root / (name + suffix)


def first_line(command: list[str]) -> str | None:
    try:
        result = subprocess.run(
            command,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=30,
        )
    except (OSError, subprocess.SubprocessError):
        return None
    if result.returncode != 0:
        return None
    lines = [line.strip() for line in (result.stdout + result.stderr).splitlines()]
    return next((line for line in lines if line), None)


def run_once(command: list[str], cwd: Path) -> float:
    started = time.perf_counter()
    result = subprocess.run(
        command,
        cwd=cwd,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=600,
    )
    elapsed = time.perf_counter() - started
    if result.returncode != 0:
        raise RuntimeError(
            f"command failed ({result.returncode}): {' '.join(command)}\n"
            f"{result.stderr[-2000:]}"
        )
    if result.stdout.strip() != EXPECTED:
        raise RuntimeError(
            f"unexpected output from {' '.join(command)}: {result.stdout!r}"
        )
    return elapsed


def summarize(samples: list[float]) -> dict[str, float]:
    ordered = sorted(samples)
    return {
        "runs": len(ordered),
        "median_s": statistics.median(ordered),
        "min_s": ordered[0],
        "max_s": ordered[-1],
        "mean_s": statistics.fmean(ordered),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--aphelion", type=Path, default=None)
    parser.add_argument("--lua", default="lua")
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--warmups", type=int, default=1)
    parser.add_argument("--json", type=Path, default=HERE / "results.json")
    args = parser.parse_args()
    if args.runs < 1 or args.warmups < 0:
        parser.error("--runs must be >= 1 and --warmups must be >= 0")

    root = HERE.parent.parent
    aphelion = args.aphelion or executable(root, "aphelion")
    if not aphelion.is_file():
        parser.error(f"Aphelion executable not found: {aphelion}")

    lua = shutil.which(args.lua)
    languages: dict[str, dict[str, object]] = {}

    languages["Aphelion"] = {
        "invocation": f"aphelion run --instruction-limit {INSTRUCTION_LIMIT} fib.agne",
        "command": [
            str(aphelion),
            "run",
            "--instruction-limit",
            INSTRUCTION_LIMIT,
            str(HERE / "fib.agne"),
        ],
        "version": first_line([str(aphelion), "--version"]),
    }
    languages["Python"] = {
        "invocation": "python fib.py",
        "command": [sys.executable, str(HERE / "fib.py")],
        "version": platform.python_version(),
    }
    if lua is not None:
        languages["Lua"] = {
            "invocation": "lua fib.lua",
            "command": [lua, str(HERE / "fib.lua")],
            "version": first_line([lua, "-v"]),
        }

    for language, details in languages.items():
        command = details.pop("command")
        for _ in range(args.warmups):
            run_once(command, HERE)
        samples = [run_once(command, HERE) for _ in range(args.runs)]
        details["samples_s"] = samples
        details["summary"] = summarize(samples)
        print(
            f"{language:9s} median {details['summary']['median_s']:.3f}s "
            f"min {details['summary']['min_s']:.3f}s "
            f"max {details['summary']['max_s']:.3f}s",
            flush=True,
        )

    if "Lua" not in languages:
        print("Lua was not found on PATH; the Lua row is omitted.", file=sys.stderr)

    results = {
        "benchmark": "recursive fib(35)",
        "expected_output": EXPECTED,
        "runs": args.runs,
        "warmups": args.warmups,
        "platform": {
            "system": platform.platform(),
            "machine": platform.machine(),
            "processor": platform.processor()
            or os.environ.get("PROCESSOR_IDENTIFIER", "unknown"),
            "python": platform.python_version(),
        },
        "aphelion_build": {
            "compiler": first_line([os.environ.get("CC", "gcc"), "--version"])
            or "unknown (set CC to the compiler used)",
            "flags": os.environ.get(
                "APHELION_BENCH_FLAGS",
                "-O2 -std=c11 -Wall -Wextra -Wpedantic -Werror",
            ),
        },
        "languages": languages,
    }
    args.json.write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print(f"wrote {args.json}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
