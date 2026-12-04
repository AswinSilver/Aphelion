"""Focused contracts for minimal (OpenSSL-free) builds.

The full suite builds helper executables that link the optional ACSL and ANSL
TLS sources.  This module instead runs against the exact binary supplied by the
build under test, so it works for both full and minimal configurations.
"""

from __future__ import annotations

import contextlib
import os
import socket
import subprocess
import threading
from pathlib import Path

from conftest import ROOT


ACSL = os.environ.get("APHELION_TEST_ACSL", "1") != "0"
ANSL_TLS = os.environ.get("APHELION_TEST_ANSL_TLS", "1") != "0"


def run_source(executable: Path, directory: Path, source: str,
               command: str = "run") -> subprocess.CompletedProcess[str]:
    path = directory / "program.agne"
    path.write_text(source, encoding="utf-8")
    return subprocess.run(
        [str(executable), command, str(path)],
        cwd=ROOT,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
        timeout=30,
    )


@contextlib.contextmanager
def tcp_server():
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 0))
    listener.listen(4)
    port = listener.getsockname()[1]
    stop = threading.Event()

    def serve():
        while not stop.is_set():
            try:
                connection, _ = listener.accept()
            except OSError:
                return
            with connection:
                connection.sendall(b"ok\n")

    thread = threading.Thread(target=serve, daemon=True)
    thread.start()
    try:
        yield port
    finally:
        stop.set()
        listener.close()
        thread.join(timeout=5)


def test_core_and_records(aphelion_executable: Path, tmp_path: Path) -> None:
    result = run_source(aphelion_executable, tmp_path, """
record Point {
  x: whole
  y: whole
}

forge p = assemble Point { x: 1, y: 2 }
reveal(p.x)
reveal(p.y)
""")
    assert result.returncode == 0, result.stderr
    assert result.stdout.splitlines() == ["1", "2"]


def test_non_tls_ansl_stays_available(aphelion_executable: Path,
                                      tmp_path: Path) -> None:
    result = run_source(aphelion_executable, tmp_path, """
summon ansl
reveal(ansl.is_ipv4("192.168.1.10"))
reveal(ansl.network_address("10.1.2.3/8"))
reveal(ansl.resolve("127.0.0.1"))
""")
    assert result.returncode == 0, result.stderr
    assert result.stdout.splitlines() == [
        "bright",
        "10.0.0.0",
        '["127.0.0.1"]',
    ]


def test_non_tls_tcp_stays_available(aphelion_executable: Path,
                                     tmp_path: Path) -> None:
    with tcp_server() as port:
        result = run_source(
            aphelion_executable, tmp_path,
            'summon ansl\n'
            f'reveal(ansl.tcp_check_with_timeout("127.0.0.1", {port}, 4000))\n')
    assert result.returncode == 0, result.stderr
    assert "state=open" in result.stdout


def test_acsl_unavailable_diagnostic(aphelion_executable: Path,
                                     tmp_path: Path) -> None:
    if ACSL:
        return
    result = run_source(
        aphelion_executable, tmp_path,
        'summon acsl\nreveal(acsl.sha256("aphelion"))\n')
    assert result.returncode == 1
    assert "acsl" in result.stderr
    assert "unavailable in this build" in result.stderr
    assert "APHELION_ENABLE_ACSL=ON" in result.stderr


def test_ansl_tls_unavailable_diagnostic(aphelion_executable: Path,
                                         tmp_path: Path) -> None:
    if ANSL_TLS:
        return
    result = run_source(
        aphelion_executable, tmp_path,
        'summon ansl\nreveal(ansl.tls_verify("example.com", 443))\n')
    assert result.returncode == 1
    assert "TLS" in result.stderr
    assert "unavailable in this build" in result.stderr
    assert "APHELION_ENABLE_ANSL_TLS=ON" in result.stderr
