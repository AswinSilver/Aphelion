"""End-to-end tests for the ANSL native networking module.

The tests drive the real compiler and VM.  Network checks use deterministic
local servers: TCP, HTTP, and TLS peers are created on the loopback interface
with ephemeral ports, and the TLS fixtures are committed under tests/fixtures
so the suite never needs internet access or an external certificate tool.
"""

from __future__ import annotations

import contextlib
import json
import os
import socket
import ssl
import subprocess
import threading

import pytest

from conftest import (ROOT, compiler_command, crypto_include_flags, crypto_libraries,
                      math_libraries, native_executable_name,
                      test_cflags as extra_cflags)

FIXTURES = ROOT / "tests" / "fixtures"
CA_FILE = FIXTURES / "ca.pem"
PREAMBLE = "summon ansl\n"


# ---------------------------------------------------------------------------
# Harness helpers
# ---------------------------------------------------------------------------

def write_program(tmp_path, body, name="ansl.agne"):
    path = tmp_path / name
    path.write_text(PREAMBLE + body, encoding="utf-8")
    return path


def run_source(executable, tmp_path, body, name="ansl.agne", command="run",
               env=None, timeout=120):
    path = write_program(tmp_path, body, name)
    child_env = dict(os.environ)
    if env:
        child_env.update(env)
    return subprocess.run(
        [str(executable), command, str(path)],
        cwd=ROOT,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=timeout,
        env=child_env,
    )


def lines(result):
    assert result.returncode == 0, result.stderr
    return result.stdout.splitlines()


def single(result):
    values = lines(result)
    assert len(values) == 1, result.stdout
    return values[0]


def report(result):
    assert result.returncode == 0, result.stderr
    fields = {}
    for line in result.stdout.splitlines():
        if "=" in line:
            key, value = line.split("=", 1)
            fields[key] = value
    return fields


def text_literal(value):
    escaped = (value.replace("\\", "\\\\").replace('"', '\\"')
               .replace("\n", "\\n").replace("\r", "\\r").replace("\t", "\\t"))
    return '"' + escaped + '"'


def report_body(report_text, key):
    return f'reveal(ansl.report_field({report_text}, {text_literal(key)}))\n'


@contextlib.contextmanager
def tcp_server(respond=None):
    """Accept connections on 127.0.0.1 and either close or send *respond*."""
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 0))
    listener.listen(8)
    port = listener.getsockname()[1]
    requests = []
    stop = threading.Event()

    def serve():
        while not stop.is_set():
            try:
                connection, _ = listener.accept()
            except OSError:
                return
            try:
                if respond is not None:
                    connection.settimeout(10)
                    data = b""
                    while b"\r\n\r\n" not in data and len(data) < 65536:
                        chunk = connection.recv(4096)
                        if not chunk:
                            break
                        data += chunk
                    requests.append(data)
                    connection.sendall(respond)
            except OSError:
                pass
            finally:
                connection.close()

    thread = threading.Thread(target=serve, daemon=True)
    thread.start()
    try:
        yield port, requests
    finally:
        stop.set()
        listener.close()
        thread.join(timeout=5)


@contextlib.contextmanager
def tls_server(certificate, key):
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(str(FIXTURES / certificate), str(FIXTURES / key))
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 0))
    listener.listen(8)
    port = listener.getsockname()[1]
    stop = threading.Event()

    def serve():
        while not stop.is_set():
            try:
                connection, _ = listener.accept()
            except OSError:
                return
            try:
                connection.settimeout(10)
                session = context.wrap_socket(connection, server_side=True)
                try:
                    try:
                        session.recv(4096)
                    except OSError:
                        pass
                finally:
                    session.close()
            except (OSError, ssl.SSLError):
                pass
            finally:
                try:
                    connection.close()
                except OSError:
                    pass

    thread = threading.Thread(target=serve, daemon=True)
    thread.start()
    try:
        yield port
    finally:
        stop.set()
        listener.close()
        thread.join(timeout=5)


def unused_tcp_port():
    probe = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    probe.bind(("127.0.0.1", 0))
    port = probe.getsockname()[1]
    probe.close()
    return port


# ---------------------------------------------------------------------------
# Import syntax and front-end diagnostics
# ---------------------------------------------------------------------------

def test_unquoted_and_quoted_summon_imports_both_work(aphelion_executable, tmp_path):
    for text in ("summon ansl\n", 'summon "ansl"\n'):
        path = tmp_path / "import.agne"
        path.write_text(text + 'reveal(ansl.is_ipv4("192.168.1.1"))\n',
                        encoding="utf-8")
        result = subprocess.run([str(aphelion_executable), "run", str(path)],
                                cwd=ROOT, capture_output=True, text=True,
                                encoding="utf-8", timeout=30)
        assert result.returncode == 0, result.stderr
        assert result.stdout.strip() == "bright"


def test_native_member_requires_the_summon_import(aphelion_executable, tmp_path):
    path = tmp_path / "missing.agne"
    path.write_text('reveal(ansl.is_ipv4("192.168.1.1"))\n', encoding="utf-8")
    result = subprocess.run([str(aphelion_executable), "check", str(path)],
                            cwd=ROOT, capture_output=True, text=True,
                            encoding="utf-8", timeout=30)
    assert result.returncode == 1
    assert "not imported" in result.stderr
    assert "summon ansl" in result.stderr


@pytest.mark.parametrize(("body", "message"), [
    ('reveal(ansl.no_such_function("x"))\n', "has no function"),
    ('reveal(ansl.is_ipv4)\n', "must be called"),
    ('forge x = ansl.is_ipv4("a", "b")\n', "expects 1 argument"),
    ('forge x = ansl.is_ipv4(12)\n', "expected text"),
    ('forge x = ansl.tcp_check("localhost", "80")\n', "expected whole"),
])
def test_native_call_diagnostics(aphelion_executable, tmp_path, body, message):
    result = run_source(aphelion_executable, tmp_path, body, command="check")
    assert result.returncode == 1
    assert message in result.stderr


# ---------------------------------------------------------------------------
# IP parsing and classification
# ---------------------------------------------------------------------------

@pytest.mark.parametrize(("address", "expected"), [
    ("192.168.1.1", "bright"),
    ("0.0.0.0", "bright"),
    ("255.255.255.255", "bright"),
    ("01.2.3.4", "dim"),
    ("1.2.3", "dim"),
    ("256.1.1.1", "dim"),
    ("1.2.3.4.5", "dim"),
    ("::1", "dim"),
    ("", "dim"),
    ("192.168.1.1/24", "dim"),
    (" 1.2.3.4", "dim"),
])
def test_is_ipv4(aphelion_executable, tmp_path, address, expected):
    result = run_source(aphelion_executable, tmp_path,
                        f'reveal(ansl.is_ipv4({text_literal(address)}))\n')
    assert single(result) == expected


@pytest.mark.parametrize(("address", "expected"), [
    ("::1", "bright"),
    ("2001:db8::1", "bright"),
    ("::ffff:192.168.1.1", "bright"),
    ("192.168.1.1", "dim"),
    ("2001:db8::1::1", "dim"),
    ("fe80::1%eth0", "dim"),
])
def test_is_ipv6(aphelion_executable, tmp_path, address, expected):
    result = run_source(aphelion_executable, tmp_path,
                        f'reveal(ansl.is_ipv6({text_literal(address)}))\n')
    assert single(result) == expected


@pytest.mark.parametrize(("address", "expected"), [
    ("10.0.0.1", "4"), ("::1", "6"), ("not-an-ip", "0"), ("", "0"),
])
def test_ip_version(aphelion_executable, tmp_path, address, expected):
    result = run_source(aphelion_executable, tmp_path,
                        f'reveal(ansl.ip_version({text_literal(address)}))\n')
    assert single(result) == expected


@pytest.mark.parametrize(("address", "expected"), [
    ("10.1.2.3", "private"),
    ("172.16.0.1", "private"),
    ("172.32.0.1", "public"),
    ("192.168.1.1", "private"),
    ("127.0.0.1", "loopback"),
    ("169.254.10.10", "link-local"),
    ("100.64.0.1", "shared"),
    ("192.0.2.1", "documentation"),
    ("224.0.0.1", "multicast"),
    ("255.255.255.255", "broadcast"),
    ("8.8.8.8", "public"),
    ("::1", "loopback"),
    ("fe80::1", "link-local"),
    ("fd00::1", "unique-local"),
    ("2001:db8::1", "documentation"),
    ("2606:4700::1111", "global"),
])
def test_ip_class(aphelion_executable, tmp_path, address, expected):
    result = run_source(aphelion_executable, tmp_path,
                        f'reveal(ansl.ip_class({text_literal(address)}))\n')
    assert single(result) == expected


@pytest.mark.parametrize(("address", "expected"), [
    ("10.1.2.3", "bright"),
    ("127.0.0.1", "bright"),
    ("::1", "bright"),
    ("fd00::1", "bright"),
    ("8.8.8.8", "dim"),
    ("2606:4700::1111", "dim"),
    ("not-an-ip", "dim"),
])
def test_is_private_ip(aphelion_executable, tmp_path, address, expected):
    result = run_source(aphelion_executable, tmp_path,
                        f'reveal(ansl.is_private_ip({text_literal(address)}))\n')
    assert single(result) == expected


@pytest.mark.parametrize(("address", "expected"), [
    ("192.168.1.1", "192.168.1.1"),
    ("2001:0DB8:0000:0000:0000:0000:0000:0001", "2001:db8::1"),
    ("0000:0000:0000:0000:0000:0000:0000:0000", "::"),
])
def test_normalize_ip(aphelion_executable, tmp_path, address, expected):
    result = run_source(aphelion_executable, tmp_path,
                        f'reveal(ansl.normalize_ip({text_literal(address)}))\n')
    assert single(result) == expected


def test_invalid_ip_is_an_error(aphelion_executable, tmp_path):
    result = run_source(aphelion_executable, tmp_path,
                        'reveal(ansl.ip_class("not-an-ip"))\n')
    assert result.returncode == 1
    assert "invalid IP address" in result.stderr


# ---------------------------------------------------------------------------
# CIDR arithmetic
# ---------------------------------------------------------------------------

def test_cidr_info_for_ipv4(aphelion_executable, tmp_path):
    fields = report(run_source(
        aphelion_executable, tmp_path,
        'reveal(ansl.cidr_info("192.168.1.10/24"))\n'))
    assert fields["version"] == "4"
    assert fields["prefix"] == "24"
    assert fields["cidr"] == "192.168.1.10/24"
    assert fields["network"] == "192.168.1.0"
    assert fields["broadcast"] == "192.168.1.255"
    assert fields["netmask"] == "255.255.255.0"
    assert fields["addresses"] == "254"
    assert fields["first_host"] == "192.168.1.1"
    assert fields["last_host"] == "192.168.1.254"


@pytest.mark.parametrize(("cidr", "network", "broadcast", "addresses"), [
    ("10.1.2.3/8", "10.0.0.0", "10.255.255.255", "16777214"),
    ("10.1.2.3/31", "10.1.2.2", "10.1.2.3", "2"),
    ("10.1.2.3/32", "10.1.2.3", "10.1.2.3", "1"),
    ("0.0.0.0/0", "0.0.0.0", "255.255.255.255", "4294967294"),
])
def test_cidr_info_boundaries(aphelion_executable, tmp_path, cidr, network,
                              broadcast, addresses):
    fields = report(run_source(
        aphelion_executable, tmp_path,
        f'reveal(ansl.cidr_info({text_literal(cidr)}))\n'))
    assert fields["network"] == network
    assert fields["broadcast"] == broadcast
    assert fields["addresses"] == addresses


def test_cidr_info_for_ipv6(aphelion_executable, tmp_path):
    fields = report(run_source(
        aphelion_executable, tmp_path,
        'reveal(ansl.cidr_info("2001:db8::1/64"))\n'))
    assert fields["version"] == "6"
    assert fields["network"] == "2001:db8::"
    assert fields["broadcast"] == ""
    assert fields["netmask"] == "ffff:ffff:ffff:ffff::"
    assert fields["addresses"] == "18446744073709551616"


@pytest.mark.parametrize(("function", "cidr", "expected"), [
    ("network_address", "192.168.1.10/24", "192.168.1.0"),
    ("broadcast_address", "192.168.1.10/24", "192.168.1.255"),
    ("subnet_mask", "192.168.1.10/24", "255.255.255.0"),
    ("network_address", "2001:db8::1/48", "2001:db8::"),
    ("subnet_mask", "2001:db8::1/48", "ffff:ffff:ffff::"),
])
def test_address_helpers(aphelion_executable, tmp_path, function, cidr, expected):
    result = run_source(
        aphelion_executable, tmp_path,
        f'reveal(ansl.{function}({text_literal(cidr)}))\n')
    assert single(result) == expected


@pytest.mark.parametrize(("cidr", "message"), [
    ("192.168.1.1", "invalid CIDR"),
    ("192.168.1.1/33", "invalid CIDR"),
    ("2001:db8::1/129", "invalid CIDR"),
    ("192.168.1.1/x", "invalid CIDR"),
    ("192.168.1.1/24/8", "invalid CIDR"),
])
def test_invalid_cidr_is_an_error(aphelion_executable, tmp_path, cidr, message):
    result = run_source(aphelion_executable, tmp_path,
                        f'reveal(ansl.cidr_info({text_literal(cidr)}))\n')
    assert result.returncode == 1
    assert message in result.stderr


@pytest.mark.parametrize(("address", "cidr", "expected"), [
    ("10.1.2.3", "10.0.0.0/8", "bright"),
    ("10.1.2.3", "10.1.2.0/24", "bright"),
    ("10.1.2.3", "10.1.3.0/24", "dim"),
    ("11.1.2.3", "10.0.0.0/8", "dim"),
    ("2001:db8::1", "2001:db8::/32", "bright"),
    ("2001:db9::1", "2001:db8::/32", "dim"),
    ("10.1.2.3", "2001:db8::/32", "dim"),
])
def test_ip_in_range(aphelion_executable, tmp_path, address, cidr, expected):
    result = run_source(
        aphelion_executable, tmp_path,
        f'reveal(ansl.ip_in_range({text_literal(address)}, '
        f'{text_literal(cidr)}))\n')
    assert single(result) == expected


# ---------------------------------------------------------------------------
# DNS
# ---------------------------------------------------------------------------

def test_resolve_returns_text_list(aphelion_executable, tmp_path):
    result = run_source(
        aphelion_executable, tmp_path,
        'forge a = ansl.resolve_with_timeout("localhost", 3000)\n'
        'assert(length(a) >= 1)\n'
        'assert(ansl.is_ip(a[0]))\n'
        'reveal(a)\n')
    values = json.loads(single(result))
    assert isinstance(values, list) and values
    assert all(isinstance(value, str) for value in values)


def test_resolve_ipv4_contains_loopback(aphelion_executable, tmp_path):
    result = run_source(
        aphelion_executable, tmp_path,
        'reveal(ansl.resolve_ipv4_with_timeout("localhost", 3000))\n')
    values = json.loads(single(result))
    assert "127.0.0.1" in values


def test_resolve_literal_short_circuits(aphelion_executable, tmp_path):
    result = run_source(aphelion_executable, tmp_path,
                        'reveal(ansl.resolve("127.0.0.1"))\n')
    assert json.loads(single(result)) == ["127.0.0.1"]


def test_resolve_ipv6_literal(aphelion_executable, tmp_path):
    result = run_source(aphelion_executable, tmp_path,
                        'reveal(ansl.resolve_ipv6("::1"))\n')
    assert json.loads(single(result)) == ["::1"]


@pytest.mark.parametrize(("host", "message"), [
    ("", "must not be empty"),
    ("bad host", "invalid character"),
    ("-bad.example", "must not start"),
    ("a" * 64 + ".example", "oversized label"),
])
def test_invalid_dns_hosts_are_rejected(aphelion_executable, tmp_path, host,
                                        message):
    result = run_source(
        aphelion_executable, tmp_path,
        f'reveal(ansl.resolve({text_literal(host)}))\n')
    assert result.returncode == 1
    assert message in result.stderr


def test_dns_failure_is_reported(aphelion_executable, tmp_path):
    result = run_source(
        aphelion_executable, tmp_path,
        'reveal(ansl.resolve_with_timeout("ansl-does-not-exist.invalid", 3000))\n')
    assert result.returncode == 1
    assert "DNS resolution failed" in result.stderr


@pytest.mark.parametrize("timeout", [0, 60001])
def test_dns_timeout_validation(aphelion_executable, tmp_path, timeout):
    result = run_source(
        aphelion_executable, tmp_path,
        f'reveal(ansl.resolve_with_timeout("localhost", {timeout}))\n')
    assert result.returncode == 1
    assert "timeout" in result.stderr.lower()


def test_reverse_lookup_invalid_input(aphelion_executable, tmp_path):
    result = run_source(aphelion_executable, tmp_path,
                        'reveal(ansl.reverse("not-an-ip"))\n')
    assert result.returncode == 1
    assert "valid IP" in result.stderr


# ---------------------------------------------------------------------------
# TCP diagnostics
# ---------------------------------------------------------------------------

def test_tcp_check_open(aphelion_executable, tmp_path):
    with tcp_server() as (port, _):
        fields = report(run_source(
            aphelion_executable, tmp_path,
            f'reveal(ansl.tcp_check_with_timeout("127.0.0.1", {port}, 4000))\n'))
    assert fields["state"] == "open"
    assert fields["address"] == "127.0.0.1"
    assert fields["port"] == str(port)
    assert int(fields["elapsed_ms"]) < 4000


def test_tcp_check_closed(aphelion_executable, tmp_path):
    port = unused_tcp_port()
    fields = report(run_source(
        aphelion_executable, tmp_path,
        f'reveal(ansl.tcp_check_with_timeout("127.0.0.1", {port}, 6000))\n'))
    assert fields["state"] == "closed"
    assert "refused" in fields["detail"]


def test_tcp_check_timeout(aphelion_executable, tmp_path):
    # TEST-NET-1 is reserved; a router either drops the SYN (timeout) or
    # reports the network as unreachable.  Both are diagnostic outcomes.
    fields = report(run_source(
        aphelion_executable, tmp_path,
        'reveal(ansl.tcp_check_with_timeout("192.0.2.1", 81, 300))\n'))
    assert fields["state"] in {"timeout", "error"}
    assert int(fields["elapsed_ms"]) < 3000
    if fields["state"] == "error":
        pytest.skip(f"environment rejects TEST-NET-1 immediately: {fields['detail']}")


@pytest.mark.parametrize("port", [0, 65536, -1])
def test_invalid_ports_are_rejected(aphelion_executable, tmp_path, port):
    result = run_source(
        aphelion_executable, tmp_path,
        f'reveal(ansl.tcp_check("127.0.0.1", {port}))\n')
    assert result.returncode == 1
    assert "port must be between" in result.stderr


def test_invalid_tcp_host_is_rejected(aphelion_executable, tmp_path):
    result = run_source(aphelion_executable, tmp_path,
                        'reveal(ansl.tcp_check("bad host", 80))\n')
    assert result.returncode == 1
    assert "invalid character" in result.stderr


# ---------------------------------------------------------------------------
# TLS inspection
# ---------------------------------------------------------------------------

def tls_reports(executable, tmp_path, certificate, key, *, host="127.0.0.1",
                function="tls_inspect_with_timeout", trust=True):
    with tls_server(certificate, key) as port:
        env = {"SSL_CERT_FILE": str(CA_FILE)} if trust else {}
        return report(run_source(
            executable, tmp_path,
            f'reveal(ansl.{function}("{host}", {port}, 8000))\n',
            env=env, timeout=60))


def test_tls_inspect_valid_certificate(aphelion_executable, tmp_path):
    fields = tls_reports(aphelion_executable, tmp_path, "valid.pem",
                         "valid-key.pem")
    assert fields["state"] == "ok"
    assert fields["verified"] == "yes"
    assert fields["verify_state"] == "verified"
    assert fields["verify_code"] == "0"
    assert fields["hostname_match"] == "yes"
    assert fields["certificate_retrieved"] == "yes"
    assert fields["expired"] == "no"
    assert fields["self_signed"] == "no"
    assert "CN=localhost" in fields["subject"]
    assert "ANSL Test CA" in fields["issuer"]
    assert fields["not_after"].startswith("2039-01-01")
    assert fields["protocol"].startswith("TLSv1.")
    assert int(fields["chain_depth"]) >= 1


def test_tls_inspect_by_hostname_uses_sni_and_name_checks(aphelion_executable,
                                                          tmp_path):
    fields = tls_reports(aphelion_executable, tmp_path, "valid.pem",
                         "valid-key.pem", host="localhost")
    assert fields["state"] == "ok"
    assert fields["verified"] == "yes"
    assert fields["hostname_match"] == "yes"


def test_tls_inspect_expired_certificate(aphelion_executable, tmp_path):
    fields = tls_reports(aphelion_executable, tmp_path, "expired.pem",
                         "expired-key.pem")
    assert fields["state"] == "ok"
    assert fields["verified"] == "no"
    assert fields["verify_state"] == "failed"
    assert fields["expired"] == "yes"
    assert "expired" in fields["verify_error"].lower()
    assert fields["certificate_retrieved"] == "yes"
    assert "CN=localhost" in fields["subject"]


def test_tls_inspect_wrong_hostname(aphelion_executable, tmp_path):
    fields = tls_reports(aphelion_executable, tmp_path, "wronghost.pem",
                         "wronghost-key.pem")
    assert fields["state"] == "ok"
    assert fields["verified"] == "no"
    assert fields["hostname_match"] == "no"
    assert "mismatch" in fields["verify_error"].lower()


def test_tls_inspect_self_signed_certificate(aphelion_executable, tmp_path):
    fields = tls_reports(aphelion_executable, tmp_path, "selfsigned.pem",
                         "selfsigned-key.pem")
    assert fields["state"] == "ok"
    assert fields["verified"] == "no"
    assert fields["self_signed"] == "yes"
    assert "self-signed" in fields["verify_error"].lower()


def test_tls_inspect_against_plain_tcp_peer(aphelion_executable, tmp_path):
    with tcp_server() as (port, _):
        fields = report(run_source(
            aphelion_executable, tmp_path,
            f'reveal(ansl.tls_inspect_with_timeout("127.0.0.1", {port}, 4000))\n'))
    assert fields["state"] == "handshake-failed"
    assert fields["verified"] == "no"
    assert fields["error"]


def test_tls_verify_signal(aphelion_executable, tmp_path):
    with tls_server("valid.pem", "valid-key.pem") as port:
        body = (f'reveal(ansl.tls_verify_with_timeout("127.0.0.1", {port}, 8000))\n')
        result = run_source(aphelion_executable, tmp_path, body,
                            env={"SSL_CERT_FILE": str(CA_FILE)})
    assert single(result) == "bright"

    with tls_server("expired.pem", "expired-key.pem") as port:
        body = (f'reveal(ansl.tls_verify_with_timeout("127.0.0.1", {port}, 8000))\n')
        result = run_source(aphelion_executable, tmp_path, body,
                            env={"SSL_CERT_FILE": str(CA_FILE)})
    assert single(result) == "dim"


def test_tls_certificate_pem_retrieval_does_not_validate(aphelion_executable,
                                                         tmp_path):
    with tls_server("expired.pem", "expired-key.pem") as port:
        result = run_source(
            aphelion_executable, tmp_path,
            f'reveal(ansl.tls_certificate_pem_with_timeout("127.0.0.1", '
            f'{port}, 8000))\n', env={"SSL_CERT_FILE": str(CA_FILE)})
    assert result.returncode == 0, result.stderr
    assert "-----BEGIN CERTIFICATE-----" in result.stdout
    assert "-----END CERTIFICATE-----" in result.stdout


@pytest.mark.parametrize("port", [0, 65536])
def test_tls_invalid_ports(aphelion_executable, tmp_path, port):
    result = run_source(aphelion_executable, tmp_path,
                        f'reveal(ansl.tls_inspect("127.0.0.1", {port}))\n')
    assert result.returncode == 1
    assert "port must be between" in result.stderr


def test_tls_connection_refused_is_reported(aphelion_executable, tmp_path):
    port = unused_tcp_port()
    fields = report(run_source(
        aphelion_executable, tmp_path,
        f'reveal(ansl.tls_inspect_with_timeout("127.0.0.1", {port}, 8000))\n'))
    assert fields["state"] == "connect-failed"
    assert fields["verified"] == "no"
    assert "refused" in fields["error"].lower()


# ---------------------------------------------------------------------------
# HTTP inspection
# ---------------------------------------------------------------------------

SECURE_RESPONSE = (
    b"HTTP/1.1 200 OK\r\n"
    b"Server: ANSL-Test\r\n"
    b"Content-Type: text/plain\r\n"
    b"Content-Length: 5\r\n"
    b"Strict-Transport-Security: max-age=31536000\r\n"
    b"Content-Security-Policy: default-src 'self'\r\n"
    b"X-Content-Type-Options: nosniff\r\n"
    b"X-Frame-Options: DENY\r\n"
    b"Referrer-Policy: no-referrer\r\n"
    b"Permissions-Policy: geolocation=()\r\n"
    b"Connection: close\r\n\r\nhello"
)

PLAIN_RESPONSE = (
    b"HTTP/1.0 204 No Content\r\n"
    b"Server: Plain\r\n"
    b"Connection: close\r\n\r\n"
)


def test_http_inspect_security_headers(aphelion_executable, tmp_path):
    with tcp_server(SECURE_RESPONSE) as (port, requests):
        fields = report(run_source(
            aphelion_executable, tmp_path,
            f'reveal(ansl.http_inspect_with_timeout("127.0.0.1", {port}, 4000))\n'))
    assert fields["state"] == "ok"
    assert fields["version"] == "HTTP/1.1"
    assert fields["status"] == "200"
    assert fields["reason"] == "OK"
    assert fields["server"] == "ANSL-Test"
    assert fields["content_type"] == "text/plain"
    assert fields["content_length"] == "5"
    assert fields["redirect"] == "no"
    assert fields["strict_transport_security"] == "yes"
    assert fields["strict_transport_security_value"] == "max-age=31536000"
    assert fields["content_security_policy"] == "yes"
    assert fields["x_content_type_options"] == "yes"
    assert fields["x_frame_options"] == "yes"
    assert fields["referrer_policy"] == "yes"
    assert fields["permissions_policy"] == "yes"
    assert requests and requests[0].startswith(b"GET / HTTP/1.1\r\n")


def test_http_inspect_without_security_headers(aphelion_executable, tmp_path):
    with tcp_server(PLAIN_RESPONSE) as (port, _):
        fields = report(run_source(
            aphelion_executable, tmp_path,
            f'reveal(ansl.http_inspect_with_timeout("127.0.0.1", {port}, 4000))\n'))
    assert fields["state"] == "ok"
    assert fields["status"] == "204"
    assert fields["strict_transport_security"] == "no"
    assert fields["content_security_policy"] == "no"
    assert fields["x_content_type_options"] == "no"
    assert fields["x_frame_options"] == "no"
    assert fields["referrer_policy"] == "no"
    assert fields["permissions_policy"] == "no"


def test_http_inspect_redirect(aphelion_executable, tmp_path):
    response = (
        b"HTTP/1.1 302 Found\r\n"
        b"Location: https://example.test/\r\n"
        b"Connection: close\r\n\r\n")
    with tcp_server(response) as (port, _):
        fields = report(run_source(
            aphelion_executable, tmp_path,
            f'reveal(ansl.http_inspect_with_timeout("127.0.0.1", {port}, 4000))\n'))
    assert fields["status"] == "302"
    assert fields["redirect"] == "yes"
    assert fields["location"] == "https://example.test/"


def test_http_inspect_path_is_sent(aphelion_executable, tmp_path):
    with tcp_server(SECURE_RESPONSE) as (port, requests):
        result = run_source(
            aphelion_executable, tmp_path,
            f'reveal(ansl.http_inspect_path_with_timeout("127.0.0.1", {port}, '
            f'"/status?q=1", 4000))\n')
    assert report(result)["status"] == "200"
    assert requests and requests[0].startswith(b"GET /status?q=1 HTTP/1.1\r\n")


def test_http_inspect_malformed_response(aphelion_executable, tmp_path):
    with tcp_server(b"NOT HTTP AT ALL\r\n\r\n") as (port, _):
        fields = report(run_source(
            aphelion_executable, tmp_path,
            f'reveal(ansl.http_inspect_with_timeout("127.0.0.1", {port}, 4000))\n'))
    assert fields["state"] == "error"
    assert "malformed" in fields["error"]


def test_http_inspect_closed_connection(aphelion_executable, tmp_path):
    with tcp_server(b"") as (port, _):
        fields = report(run_source(
            aphelion_executable, tmp_path,
            f'reveal(ansl.http_inspect_with_timeout("127.0.0.1", {port}, 4000))\n'))
    assert fields["state"] == "error"
    assert fields["error"]


@pytest.mark.parametrize("path", ["", "relative", "/bad path", "/bad\npath"])
def test_http_invalid_paths_are_rejected(aphelion_executable, tmp_path, path):
    result = run_source(
        aphelion_executable, tmp_path,
        f'reveal(ansl.http_inspect_path("127.0.0.1", 80, '
        f'{text_literal(path)}))\n')
    assert result.returncode == 1
    assert "HTTP path" in result.stderr


def test_http_invalid_port_is_rejected(aphelion_executable, tmp_path):
    result = run_source(aphelion_executable, tmp_path,
                        'reveal(ansl.http_inspect("127.0.0.1", 0))\n')
    assert result.returncode == 1
    assert "port must be between" in result.stderr


# ---------------------------------------------------------------------------
# Allocation-failure and runtime-validation driver
# ---------------------------------------------------------------------------

@pytest.fixture(scope="session")
def ansl_checks_executable(tmp_path_factory):
    build = tmp_path_factory.mktemp("ansl-checks")
    support = ROOT / "tests" / "support"
    flags = [*compiler_command(), "-std=c11", "-Wall", "-Wextra", "-Wpedantic",
             "-Werror", *extra_cflags(), f"-I{ROOT / 'include'}", f"-I{support}",
             *crypto_include_flags()]
    objects = []
    for source in sorted((ROOT / "src").glob("*.c")):
        if source.name == "main.c":
            continue
        output = build / (source.stem + ".o")
        result = subprocess.run([*flags, "-include", str(support / "fail_alloc.h"),
                                 "-c", str(source), "-o", str(output)],
                                cwd=ROOT, capture_output=True, text=True,
                                encoding="utf-8", timeout=180)
        assert result.returncode == 0, result.stderr
        objects.append(str(output))
    executable = build / native_executable_name("ansl-checks")
    result = subprocess.run([*flags, *objects, str(support / "fail_alloc.c"),
                             str(support / "ansl_checks.c"), *math_libraries(),
                             *crypto_libraries(), "-o", str(executable)],
                            cwd=ROOT, capture_output=True, text=True,
                            encoding="utf-8", timeout=180)
    assert result.returncode == 0, result.stderr
    return executable


def test_allocation_failures_release_ansl_buffers(ansl_checks_executable):
    result = subprocess.run([str(ansl_checks_executable)], capture_output=True,
                            text=True, encoding="utf-8", timeout=300)
    assert result.returncode == 0, result.stderr[-4000:]
    assert "ANSL allocation and validation checks passed" in result.stdout
