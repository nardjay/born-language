#!/usr/bin/env python3
"""Born test runner.

Usage:
    python3 tests/run_tests.py [--born PATH] [FILTER]

Compiles every test program with the Born compiler for the host
operating system (Linux target on Linux, Windows target with an .exe
suffix on Windows) and runs it in a fresh temporary working
directory, so file tests never touch the repository and never see
each other's files.

Positive cases live in tests/cases/:
    NAME.born    the program
    NAME.out     expected stdout, compared exactly (default: empty)
    NAME.stdin   text fed to standard input (default: empty)
    NAME.exit    expected exit code (default: 0)
    NAME.err     substring expected in stderr (for runtime errors)
    NAME.args    command-line arguments, whitespace separated
    The runner sets BORN_TEST_VALUE=born-test in the environment.

Error cases live in tests/errors/:
    NAME.born    a program the compiler must reject
    NAME.err     substring expected in the compiler's stderr
    The build must fail with a nonzero exit code.

Net tests talk to a local HTTP server this runner starts itself on
127.0.0.1:18791 (GET / answers "hello from server", POST /echo
answers "echo:" plus the request body; further routes echo request
headers, redirect in every shape, and return chosen statuses). If
that port is already in
use, the runner checks whether the service already there answers the
same way; if it does not, the net tests are skipped with a warning
instead of failing.

HTTPS tests use a local TLS server on 127.0.0.1:18793 with the
test-only certificate in tests/tls/ (self-signed CA for localhost;
the private key in that folder is for this local test server only).
The trusted case runs with SSL_CERT_FILE pointing at the test CA so
OpenSSL verification passes; the untrusted case runs without it and
must be rejected. On Windows, WinHTTP uses the Windows certificate
store instead of SSL_CERT_FILE, so the trusted HTTPS case is skipped
there unless BORN_TEST_HTTPS_TRUSTED=1 is set.

Server integration tests compile tests/server/server-fixture.born
and drive it with Python clients: HTTPS verified over IPv4/IPv6,
keep-alive and chunked parity, plain HTTP and garbage rejected by
the TLS port, hostile inputs, dual-stack and IPv6-only listeners,
and a concurrent HTTPS load burst. The runner sets
BORN_TEST_TLS_CERT / BORN_TEST_TLS_KEY / BORN_TEST_TLS_CA to the
test-only files in tests/tls/ for cases that start a TLS server.

Formatter, JSON-diagnostics, package, debugger, and LSP protocol
tests run after the program cases. The debugger tests drive
scripted `born debug` sessions (breakpoints, stepping, print,
backtrace, conditional breakpoints, runtime-error stops) and
check `build --debug` debug info; they report SKIP when the
compiler under test is a C++ bootstrap with no Born-built
compiler beside it to delegate to. The LSP tests drive scripted editor
sessions against `born lsp` (diagnostics, completion, hover,
definition, symbols, formatting, UTF-16/UTF-8 positions, large
documents, package imports, protocol fuzz) plus the VS Code
extension client under Node when Node is available; they report
SKIP when the compiler under test is a C++ bootstrap with no
Born-built compiler beside it to delegate to.

Formatter and JSON-diagnostics tests run after the program cases:
born fmt must turn tests/fmt/messy.born into messy.formatted,
formatting must be idempotent on every example, and
born check --json must emit parseable JSON with a suggestion.

Prints PASS/FAIL (or SKIP) per test and a summary. Exits nonzero if
any test fails.
"""

import argparse
import os
import json
import shutil
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import urllib.request
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

HOST_TARGET = "windows" if os.name == "nt" else "linux"
EXE_SUFFIX = ".exe" if os.name == "nt" else ""
NET_PORT = 18791
TLS_PORT = 18793
NET_BODY = b"hello from server"
BUILD_TIMEOUT = 30
RUN_TIMEOUT = 10


class NetHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        self._handle(b"")

    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        self._handle(self.rfile.read(length))

    def _handle(self, data):
        path, _, query = self.path.partition("?")
        if path == "/echo":
            self._reply(b"echo:" + data)
        elif path == "/headers":
            lines = [
                "x-test=" + self.headers.get("X-Test", ""),
                "authorization=" + self.headers.get("Authorization", ""),
                "cookie=" + self.headers.get("Cookie", ""),
                "content-type=" + self.headers.get("Content-Type", ""),
                "x-empty=" + self.headers.get("X-Empty", ""),
                "body=" + data.decode("utf-8", "replace"),
            ]
            self._reply("\n".join(lines).encode())
        elif path == "/echo-method":
            body = "%s:%s:%s" % (
                self.command, data.decode("utf-8", "replace"),
                self.headers.get("Content-Type", ""))
            self._reply(body.encode())
        elif path == "/final":
            self._reply(b"final", headers=[("X-Final", "yes")])
        elif path == "/status201":
            self._reply(b"created", status=201,
                        headers=[("X-Reply", "hello"),
                                 ("X-Multi", "one"), ("X-Multi", "two")])
        elif path == "/notfound":
            self._reply(b"missing", status=404)
        elif path in ("/a/c",):
            self._reply(b"merged")
        elif path == "/chunked":
            self.send_response(200)
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            self.wfile.write(b"7\r\nchunked\r\n5\r\n-body\r\n0\r\n\r\n")
        elif path == "/empty204":
            # 204 with a stray Content-Length: no body follows.
            self.send_response(204)
            self.send_header("Content-Length", "5")
            self.end_headers()
        elif path == "/dup-cl":
            # Differing duplicate Content-Length: a bad response.
            self.send_response(200)
            self.send_header("Content-Length", "5")
            self.send_header("Content-Length", "9")
            self.end_headers()
            self.wfile.write(b"12345")
        elif path == "/dup-te":
            self.send_response(200)
            self.send_header("Transfer-Encoding", "gzip")
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            self.wfile.write(b"2\r\nok\r\n0\r\n\r\n")
        elif path == "/early":
            self.wfile.write(
                b"HTTP/1.1 103 Early Hints\r\nLink: </style>\r\n\r\n")
            self._reply(b"after hints")
        elif path == "/rq" and "done=1" in query:
            self._reply(b"query done")
        elif path in REDIRECTS:
            status, location = REDIRECTS[path]
            headers = [] if location is None else [("Location", location)]
            self._reply(b"redirecting" if location else b"no location",
                        status=status, headers=headers)
        else:
            self._reply(NET_BODY)

    def _reply(self, body, status=200, headers=()):
        self.send_response(status)
        self.send_header("Content-Type", "text/plain")
        for name, value in headers:
            self.send_header(name, value)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


# Redirect routes: path -> (status, Location or None). The same
# handler serves the TLS port, so /downgrade and /upgrade cross
# between the two test servers.
REDIRECTS = {
    "/redirect-rel": (302, "/final"),
    "/redirect-abs": (302, "http://127.0.0.1:18791/final"),
    "/redirect-scheme-rel": (302, "//127.0.0.1:18791/final"),
    "/redirect-to-headers": (302, "/headers"),
    "/redirect-cross-host": (302, "http://localhost:18791/headers"),
    "/a/b": (302, "c"),
    "/a/b/deep": (302, "../c"),
    "/rq": (302, "?done=1"),
    "/chain1": (302, "/chain2"),
    "/chain2": (302, "final"),
    "/loop": (302, "/loop"),
    "/r301": (301, "/echo-method"),
    "/r302": (302, "/echo-method"),
    "/r303": (303, "/echo-method"),
    "/r307": (307, "/echo-method"),
    "/r308": (308, "/echo-method"),
    "/bad-scheme": (302, "ftp://127.0.0.1/final"),
    "/no-location": (302, None),
    "/downgrade": (302, "http://127.0.0.1:18791/final"),
    "/upgrade": (302, "https://localhost:18793/final"),
}


def start_net_server():
    """Return (server_or_None, usable_bool).

    usable is True when a server answering like ours is reachable on
    NET_PORT, whether this runner started it or one was already there.
    """
    try:
        server = HTTPServer(("127.0.0.1", NET_PORT), NetHandler)
    except OSError:
        # Port busy: reuse the existing service only if it answers
        # exactly like the test server would.
        try:
            with urllib.request.urlopen(
                f"http://127.0.0.1:{NET_PORT}/", timeout=2
            ) as response:
                if response.read() == NET_BODY:
                    print(f"note: port {NET_PORT} already serves the test "
                          "responses; reusing it")
                    return None, True
        except Exception:
            pass
        print(f"warning: port {NET_PORT} is busy and does not answer like "
              "the test server; net tests will be skipped")
        return None, False
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    return server, True


def read_optional(path):
    if path.exists():
        return path.read_text(encoding="utf-8")
    return None


def describe_exit(returncode):
    if returncode < 0:
        return f"exit code {returncode} (killed by signal {-returncode})"
    return f"exit code {returncode}"


def run_case(born, source_path, net_usable, tls_usable=False):
    """Run one positive case. Return (status, detail) where status is
    'PASS', 'FAIL', or 'SKIP'."""
    stem = source_path.with_suffix("")
    source_text = source_path.read_text(encoding="utf-8")
    if not net_usable and str(NET_PORT) in source_text:
        return "SKIP", f"net test server unavailable on port {NET_PORT}"
    if "[::1]" in source_text and not ipv6_loopback_available():
        return "SKIP", "IPv6 loopback unavailable on this machine"
    if "socket.udpBind" in source_text and not udp_loopback_available():
        return "SKIP", "UDP loopback unavailable on this machine"
    env = None
    trusted_https = (str(TLS_PORT) in source_text
                     or ("listenTls" in source_text
                         and "https://" in source_text))
    if trusted_https:
        if str(TLS_PORT) in source_text and not tls_usable:
            return "SKIP", f"TLS test server unavailable on port {TLS_PORT}"
        if "untrusted" not in source_path.name:
            if os.name == "nt" and not os.environ.get("BORN_TEST_HTTPS_TRUSTED"):
                return ("SKIP", "trusted HTTPS case needs the test CA in "
                                "the Windows store (set "
                                "BORN_TEST_HTTPS_TRUSTED=1 when installed)")
            env = dict(os.environ)
            ca = Path(__file__).resolve().parent / "tls" / "ca.pem"
            env["SSL_CERT_FILE"] = str(ca)

    expected_out = read_optional(stem.with_suffix(".out")) or ""
    stdin_text = read_optional(stem.with_suffix(".stdin")) or ""
    exit_text = read_optional(stem.with_suffix(".exit"))
    expected_exit = int(exit_text.strip()) if exit_text else 0
    expected_err = read_optional(stem.with_suffix(".err"))
    args_text = read_optional(stem.with_suffix(".args")) or ""
    prog_args = args_text.split()
    if env is None:
        env = dict(os.environ)
    env["BORN_TEST_VALUE"] = "born-test"
    tls_dir = Path(__file__).resolve().parent / "tls"
    env["BORN_TEST_TLS_CERT"] = str(tls_dir / "server.pem")
    env["BORN_TEST_TLS_KEY"] = str(tls_dir / "server.key")
    env["BORN_TEST_TLS_CA"] = str(tls_dir / "ca.pem")
    if expected_err is not None:
        expected_err = expected_err.rstrip("\n")

    with tempfile.TemporaryDirectory(prefix="born-test-") as tmp:
        tmp_path = Path(tmp)
        program = tmp_path / ("program" + EXE_SUFFIX)
        workdir = tmp_path / "cwd"
        workdir.mkdir()
        try:
            build = subprocess.run(
                [str(born), "build", str(source_path), "-o", str(program),
                 "--target", HOST_TARGET],
                capture_output=True, text=True, timeout=BUILD_TIMEOUT,
            )
        except subprocess.TimeoutExpired:
            return "FAIL", f"compiler timed out after {BUILD_TIMEOUT}s"
        if build.returncode != 0:
            return "FAIL", (f"build failed with {describe_exit(build.returncode)}"
                            f"\n{build.stdout}{build.stderr}".rstrip())
        try:
            run = subprocess.run(
                [str(program)] + prog_args,
                input=stdin_text, capture_output=True, text=True,
                timeout=RUN_TIMEOUT, cwd=workdir, env=env,
            )
        except subprocess.TimeoutExpired:
            return "FAIL", f"program timed out after {RUN_TIMEOUT}s"

    problems = []
    if run.returncode != expected_exit:
        problems.append(f"expected exit code {expected_exit}, "
                        f"got {describe_exit(run.returncode)}")
    if run.stdout != expected_out:
        problems.append(f"stdout mismatch\nexpected: {expected_out!r}\n"
                        f"actual:   {run.stdout!r}")
    if expected_err is not None and expected_err not in run.stderr:
        problems.append(f"stderr does not contain {expected_err!r}\n"
                        f"stderr: {run.stderr!r}")
    if problems:
        detail = "\n".join(problems)
        if run.stderr and expected_err is None:
            detail += f"\nstderr: {run.stderr!r}"
        return "FAIL", detail
    return "PASS", ""


def run_error_case(born, source_path):
    """Run one error case: the build must fail and stderr must contain
    the substring from the .err file."""
    stem = source_path.with_suffix("")
    expected_err = read_optional(stem.with_suffix(".err"))
    if expected_err is None:
        return "FAIL", "missing .err file with the expected error substring"
    expected_err = expected_err.rstrip("\n")

    with tempfile.TemporaryDirectory(prefix="born-test-") as tmp:
        program = Path(tmp) / ("program" + EXE_SUFFIX)
        try:
            build = subprocess.run(
                [str(born), "build", str(source_path), "-o", str(program),
                 "--target", HOST_TARGET],
                capture_output=True, text=True, timeout=BUILD_TIMEOUT,
            )
        except subprocess.TimeoutExpired:
            return "FAIL", f"compiler timed out after {BUILD_TIMEOUT}s"

    if build.returncode == 0:
        return "FAIL", "build succeeded, but this program must be rejected"
    if expected_err not in build.stderr:
        return "FAIL", (f"compiler stderr does not contain {expected_err!r}\n"
                        f"stderr: {build.stderr!r}")
    return "PASS", ""


def start_tls_server():
    """Local HTTPS server with the test certificate. (server, usable)."""
    tls_dir = Path(__file__).resolve().parent / "tls"
    cert = tls_dir / "server.pem"
    key = tls_dir / "server.key"
    if not cert.exists() or not key.exists():
        print("warning: tests/tls certificate missing; HTTPS tests skipped")
        return None, False
    try:
        server = HTTPServer(("127.0.0.1", TLS_PORT), NetHandler)
    except OSError:
        print(f"warning: port {TLS_PORT} busy; HTTPS tests will be skipped")
        return None, False
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(str(cert), str(key))
    server.socket = ctx.wrap_socket(server.socket, server_side=True)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    return server, True


def run_tooling_tests(born):
    """born fmt + --json diagnostics. Returns list of (status, name, detail)."""
    results = []
    tests_dir = Path(__file__).resolve().parent
    root = tests_dir.parent
    with tempfile.TemporaryDirectory(prefix="born-fmt-") as tmp:
        tmp_path = Path(tmp)
        # messy fixture formats to the expected canonical text, twice.
        messy = tmp_path / "messy.born"
        messy.write_text((tests_dir / "fmt" / "messy.born").read_text())
        expected = (tests_dir / "fmt" / "messy.formatted").read_text()
        ok = True
        detail = ""
        for _ in range(2):
            r = subprocess.run([str(born), "fmt", str(messy)],
                               capture_output=True, text=True, timeout=30)
            if r.returncode != 0:
                ok, detail = False, r.stdout + r.stderr
                break
            if messy.read_text() != expected:
                ok = False
                detail = f"formatted text mismatch:\n{messy.read_text()}"
                break
        r = subprocess.run([str(born), "fmt", "--check", str(messy)],
                           capture_output=True, text=True, timeout=30)
        if ok and r.returncode != 0:
            ok, detail = False, "fmt --check rejected formatted file"
        results.append(("PASS" if ok else "FAIL", "tooling/fmt-messy", detail))
        # Every example is already canonical and stays identical.
        bad = []
        for example in sorted((root / "examples").rglob("*.born")):
            copy = tmp_path / example.name
            copy.write_text(example.read_text())
            r = subprocess.run([str(born), "fmt", "--check", str(copy)],
                               capture_output=True, text=True, timeout=30)
            if r.returncode != 0:
                bad.append(example.name)
        results.append(("PASS" if not bad else "FAIL",
                        "tooling/fmt-examples-canonical",
                        "not canonical: " + ", ".join(bad) if bad else ""))
        # JSON diagnostics: parseable, with file/line/column/suggestion.
        bad_src = tmp_path / "bad.born"
        bad_src.write_text("start\n  var count = 1\n  out coutn\nend\n")
        r = subprocess.run([str(born), "check", "--json", str(bad_src)],
                           capture_output=True, text=True, timeout=30)
        ok = r.returncode != 0
        detail = ""
        try:
            doc = json.loads(r.stdout)
            diag = doc["diagnostics"][0]
            ok = ok and doc["ok"] is False and diag["line"] == 3 \
                and diag["column"] == 7 and diag["suggestion"] == "count" \
                and "coutn" in diag["message"]
        except Exception as e:
            ok, detail = False, f"bad JSON: {e}: {r.stdout!r} {r.stderr!r}"
        results.append(("PASS" if ok else "FAIL",
                        "tooling/json-diagnostics", detail))
        good_src = tmp_path / "good.born"
        good_src.write_text("start\n  out 1\nend\n")
        r = subprocess.run([str(born), "check", "--json", str(good_src)],
                           capture_output=True, text=True, timeout=30)
        ok = r.returncode == 0 and json.loads(r.stdout)["ok"] is True
        results.append(("PASS" if ok else "FAIL",
                        "tooling/json-ok", "" if ok else r.stdout + r.stderr))
    return results


_ipv6_loopback = None


def ipv6_loopback_available():
    global _ipv6_loopback
    if _ipv6_loopback is None:
        try:
            sock = socket.socket(socket.AF_INET6, socket.SOCK_STREAM)
            sock.bind(("::1", 0))
            sock.close()
            _ipv6_loopback = True
        except OSError:
            _ipv6_loopback = False
    return _ipv6_loopback

_udp_loopback = None


def udp_loopback_available():
    """True when UDP datagrams actually round-trip on loopback.

    Some sandboxes block UDP sendto/delivery entirely (EPERM);
    the socket.udpBind case is skipped there with a warning,
    like the net cases when their test server is unavailable.
    """
    global _udp_loopback
    if _udp_loopback is None:
        try:
            a = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            b = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            a.bind(("127.0.0.1", 0))
            b.bind(("127.0.0.1", 0))
            b.settimeout(1)
            a.sendto(b"ping", b.getsockname())
            data, _ = b.recvfrom(16)
            _udp_loopback = data == b"ping"
            a.close()
            b.close()
        except OSError:
            _udp_loopback = False
    return _udp_loopback


def run_server_tests(born):
    """Drive the compiled server fixture with Python clients.

    Covers the HTTPS server (verified TLS, IPv4/IPv6, keep-alive,
    chunked, hostile clients, concurrent load) and the plain HTTP
    listener shapes (dual-stack, IPv6-only)."""
    import http.client
    import queue
    import time

    results = []

    def record(name, fn):
        try:
            detail = fn() or ""
            results.append(("PASS", name, detail))
        except SkipTest as exc:
            results.append(("SKIP", name, str(exc)))
        except Exception as exc:
            results.append(("FAIL", name, "%s: %s" % (type(exc).__name__, exc)))

    class SkipTest(Exception):
        pass

    tests_dir = Path(__file__).resolve().parent
    fixture = tests_dir / "server" / "server-fixture.born"
    tls_dir = tests_dir / "tls"
    ca = str(tls_dir / "ca.pem")
    cert = str(tls_dir / "server.pem")
    key = str(tls_dir / "server.key")
    tmp = tempfile.TemporaryDirectory(prefix="born-server-test-")
    program = Path(tmp.name) / ("server-fixture" + EXE_SUFFIX)
    build = subprocess.run(
        [str(born), "build", str(fixture), "-o", str(program),
         "--target", HOST_TARGET],
        capture_output=True, text=True, timeout=BUILD_TIMEOUT)
    if build.returncode != 0:
        results.append(("FAIL", "server/fixture-build",
                        (build.stdout + build.stderr).rstrip()))
        tmp.cleanup()
        return results

    def free_port():
        sock = socket.socket()
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
        sock.close()
        return port

    class Fixture:
        def __init__(self, mode):
            self.mode = mode
            self.port = free_port()
            args = [str(program), mode, str(self.port)]
            if mode.startswith("https"):
                args += [cert, key]
            self.proc = subprocess.Popen(
                args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                text=True)
            lines = queue.Queue()

            def pump():
                try:
                    for line in self.proc.stdout:
                        lines.put(line)
                except Exception:
                    pass
            threading.Thread(target=pump, daemon=True).start()
            self.lines = lines
            deadline = time.time() + 10
            while time.time() < deadline:
                try:
                    line = lines.get(timeout=0.2)
                except queue.Empty:
                    if self.proc.poll() is not None:
                        raise AssertionError(
                            "fixture %s exited early rc=%s"
                            % (mode, self.proc.returncode))
                    continue
                if line.startswith("listening"):
                    return
            raise AssertionError("fixture %s did not start" % mode)

        def stop(self):
            if self.proc.poll() is None:
                self.proc.terminate()
                try:
                    self.proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    self.proc.kill()
                    self.proc.wait(timeout=5)

    def https_conn(host, port, timeout=10):
        ctx = ssl.create_default_context(cafile=ca)
        return http.client.HTTPSConnection(host, port, timeout=timeout,
                                           context=ctx)

    def expect(cond, what, extra=""):
        if not cond:
            raise AssertionError("%s %s" % (what, extra))

    def https_verified():
        fx = Fixture("https")
        try:
            conn = https_conn("127.0.0.1", fx.port)
            conn.request("GET", "/hello", headers={"X-Test": "v4"})
            resp = conn.getresponse()
            body = resp.read().decode()
            expect(resp.status == 200 and body == "GET /hello  v4",
                   "https ipv4 reply", repr(body))
            expect(resp.version == 11, "http/1.1", resp.version)
            conn.close()
            if ipv6_loopback_available():
                conn = https_conn("::1", fx.port)
                conn.request("POST", "/echo", body="ping6")
                resp = conn.getresponse()
                body = resp.read().decode()
                expect(resp.status == 200 and body == "POST /echo ping6 ",
                       "https ipv6 reply", repr(body))
                conn.close()
            else:
                return "ipv6 part skipped (no IPv6 loopback)"
        finally:
            fx.stop()

    def https_keepalive_chunked():
        fx = Fixture("https")
        try:
            conn = https_conn("127.0.0.1", fx.port)
            for i in range(5):
                conn.request("GET", "/k%d" % i)
                resp = conn.getresponse()
                body = resp.read().decode()
                expect(body == "GET /k%d  " % i, "keep-alive reply", repr(body))
            conn.request("POST", "/chunked", body=[b"ab", b"cd", b"ef"],
                         encode_chunked=True)
            resp = conn.getresponse()
            body = resp.read().decode()
            expect(body == "POST /chunked abcdef ", "chunked reply", repr(body))
            conn.close()
        finally:
            fx.stop()

    def https_hostile():
        fx = Fixture("https")
        try:
            # Plain HTTP to the TLS port: no HTTP response, clean close.
            sock = socket.create_connection(("127.0.0.1", fx.port), timeout=5)
            sock.sendall(b"GET / HTTP/1.1\r\nHost: x\r\n\r\n")
            sock.settimeout(5)
            data = b""
            try:
                while True:
                    chunk = sock.recv(4096)
                    if not chunk:
                        break
                    data += chunk
            except (ConnectionResetError, socket.timeout):
                pass
            sock.close()
            expect(b"200" not in data and b"GET /" not in data,
                   "plain HTTP must not be answered", repr(data[:80]))
            # Garbage bytes, then a slow-loris handshake left hanging:
            # other clients must still be served meanwhile.
            junk = socket.create_connection(("127.0.0.1", fx.port), timeout=5)
            junk.sendall(b"\x00\x01\x02garbagegarbage")
            loris = socket.create_connection(("127.0.0.1", fx.port), timeout=5)
            loris.sendall(b"\x16\x03\x01\x00")
            started = time.time()
            conn = https_conn("127.0.0.1", fx.port, timeout=5)
            conn.request("GET", "/alive")
            resp = conn.getresponse()
            body = resp.read().decode()
            expect(body == "GET /alive  ", "server survives hostile clients",
                   repr(body))
            expect(time.time() - started < 4, "hostile clients block others")
            conn.close()
            junk.close()
            loris.close()
            # Oversized header block over TLS is rejected, server lives.
            ctx = ssl.create_default_context(cafile=ca)
            raw = socket.create_connection(("127.0.0.1", fx.port), timeout=5)
            tls = ctx.wrap_socket(raw, server_hostname="localhost")
            tls.sendall(b"GET / HTTP/1.1\r\nHost: x\r\nX-Big: "
                        + b"a" * 40000 + b"\r\n\r\n")
            tls.settimeout(5)
            data = b""
            try:
                while b"\r\n\r\n" not in data:
                    chunk = tls.recv(4096)
                    if not chunk:
                        break
                    data += chunk
            except (ssl.SSLError, ConnectionResetError, socket.timeout):
                pass
            tls.close()
            expect(b" 200 " not in data, "oversized header answered 200",
                   repr(data[:80]))
            conn = https_conn("127.0.0.1", fx.port)
            conn.request("GET", "/still")
            resp = conn.getresponse()
            expect(resp.read().decode() == "GET /still  ", "server still alive")
            conn.close()
        finally:
            fx.stop()

    def https_load():
        fx = Fixture("https")
        try:
            total, workers = 200, 20
            errors = []
            done = [0]
            lock = threading.Lock()

            def worker(n):
                try:
                    for i in range(n):
                        conn = https_conn("127.0.0.1", fx.port, timeout=15)
                        conn.request("GET", "/load")
                        resp = conn.getresponse()
                        body = resp.read().decode()
                        conn.close()
                        if resp.status != 200 or body != "GET /load  ":
                            with lock:
                                errors.append("bad reply %r" % body)
                        with lock:
                            done[0] += 1
                except Exception as exc:
                    with lock:
                        errors.append("%s: %s" % (type(exc).__name__, exc))

            threads = [threading.Thread(target=worker,
                                         args=(total // workers,))
                       for _ in range(workers)]
            started = time.time()
            for t in threads:
                t.start()
            for t in threads:
                t.join(timeout=60)
            elapsed = time.time() - started
            expect(not errors, "load errors", "; ".join(errors[:3]))
            expect(done[0] == total, "load count", str(done[0]))
            return "%d https requests, %d workers, %.2fs (%.0f req/s)" % (
                total, workers, elapsed, total / elapsed)
        finally:
            fx.stop()

    def http_dual_stack():
        fx = Fixture("http")
        try:
            for host in ("127.0.0.1", "::1"):
                if host == "::1" and not ipv6_loopback_available():
                    continue
                conn = http.client.HTTPConnection(host, fx.port, timeout=5)
                conn.request("GET", "/dual")
                resp = conn.getresponse()
                expect(resp.read().decode() == "GET /dual  ",
                       "dual-stack reply from " + host)
                conn.close()
        finally:
            fx.stop()

    def http6_only():
        if not ipv6_loopback_available():
            raise SkipTest("IPv6 loopback unavailable")
        fx = Fixture("http6")
        try:
            conn = http.client.HTTPConnection("::1", fx.port, timeout=5)
            conn.request("GET", "/v6")
            resp = conn.getresponse()
            expect(resp.read().decode() == "GET /v6  ", "ipv6-only reply")
            conn.close()
            try:
                sock = socket.create_connection(("127.0.0.1", fx.port),
                                                timeout=2)
                sock.close()
                raise AssertionError("ipv6-only listener answered on IPv4")
            except (ConnectionRefusedError, socket.timeout, OSError):
                pass
        finally:
            fx.stop()

    record("server/https-verified", https_verified)
    record("server/https-keepalive-chunked", https_keepalive_chunked)
    record("server/https-hostile", https_hostile)
    record("server/https-load", https_load)
    record("server/http-dual-stack", http_dual_stack)
    record("server/http6-only", http6_only)
    tmp.cleanup()
    return results


def run_package_tests(born):
    """Package manager tests: path deps, git deps, lock hashes,
    offline reuse, manifest errors, and the registry index
    (search/add/version select/collisions/hash pin/config/
    subdir/http+https fetch). Each returns (status, name,
    detail) like the tooling tests."""
    results = []

    def run(cmd, cwd, env):
        return subprocess.run([str(c) for c in cmd], cwd=cwd, env=env,
                              capture_output=True, text=True, timeout=60)

    def write(path, text):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)

    with tempfile.TemporaryDirectory(prefix="born-pkg-test-") as td:
        root = Path(td)
        env = dict(os.environ)
        env["BORN_CACHE"] = str(root / "cache")
        env.pop("BORN_REGISTRY", None)
        # Two path packages exporting the same function name.
        for name, word in (("mathx", "mathx"), ("textx", "textx")):
            write(root / name / "born.toml",
                  f'[package]\nname = "{name}"\nversion = "1.0.0"\n'
                  'main = "main.born"\n')
            write(root / name / "main.born",
                  f'pub fun describe(n int) str\n'
                  f'  ret "{word} {{n}}"\nend\n'
                  'fun hidden() int\n  ret 1\nend\n')
        write(root / "app" / "born.toml",
              '[package]\nname = "app"\nversion = "0.1.0"\n'
              'main = "main.born"\n\n[dependencies]\n'
              'mathx = { path = "../mathx" }\n'
              'textx = { path = "../textx" }\n')
        write(root / "app" / "main.born",
              'import "mathx"\nimport "textx"\n\nstart\n'
              '  out mathx.describe(1)\n  out textx.describe(2)\nend\n')
        r = run([born, "install"], root / "app", env)
        lock = root / "app" / "born.lock"
        ok = r.returncode == 0 and lock.exists() \
            and "sha256" in lock.read_text()
        results.append(("PASS" if ok else "FAIL", "packages/path-install",
                        "" if ok else r.stdout + r.stderr))
        r = run([born, "build"], root / "app", env)
        exe = root / "app" / ("app" + EXE_SUFFIX)
        out = ""
        if r.returncode == 0 and exe.exists():
            out = run([exe], root / "app", env).stdout
        ok = out == "mathx 1\ntextx 2\n"
        results.append(("PASS" if ok else "FAIL", "packages/path-build",
                        "" if ok else r.stdout + r.stderr + repr(out)))
        # Hash mismatch: change a dependency after install.
        with open(root / "mathx" / "main.born", "a") as f:
            f.write("// changed\n")
        r = run([born, "build"], root / "app", env)
        ok = r.returncode != 0 and "born.lock" in (r.stdout + r.stderr)
        results.append(("PASS" if ok else "FAIL", "packages/lock-hash",
                        "" if ok else r.stdout + r.stderr))
        r = run([born, "install"], root / "app", env)
        r2 = run([born, "build", "--offline"], root / "app", env)
        ok = r.returncode == 0 and r2.returncode == 0
        results.append(("PASS" if ok else "FAIL", "packages/offline",
                        "" if ok else r.stdout + r.stderr
                        + r2.stdout + r2.stderr))
        # Git dependency from a local repository over file://.
        write(root / "gitx" / "born.toml",
              '[package]\nname = "gitx"\nversion = "1.0.0"\n'
              'main = "main.born"\n')
        write(root / "gitx" / "main.born",
              'pub fun value() int\n  ret 42\nend\n')
        git_env = dict(env)
        git_env.update({"GIT_AUTHOR_NAME": "Born Test",
                        "GIT_AUTHOR_EMAIL": "test@example.com",
                        "GIT_COMMITTER_NAME": "Born Test",
                        "GIT_COMMITTER_EMAIL": "test@example.com"})
        for cmd in (["git", "init", "--quiet"],
                    ["git", "add", "-A"],
                    ["git", "commit", "--quiet", "-m", "gitx 1.0.0"],
                    ["git", "tag", "v1.0.0"]):
            run(cmd, root / "gitx", git_env)
        write(root / "gapp" / "main.born",
              'import "gitx"\n\nstart\n  out gitx.value()\nend\n')
        url = (root / "gitx").as_uri()
        r = run([born, "add", url + "@v1.0.0"], root / "gapp", env)
        ok = r.returncode == 0 \
            and (root / "gapp" / "born.toml").exists() \
            and (root / "gapp" / "born.lock").exists()
        results.append(("PASS" if ok else "FAIL", "packages/git-add",
                        "" if ok else r.stdout + r.stderr))
        r = run([born, "build", "--offline"], root / "gapp", env)
        exe = root / "gapp" / ("gapp" + EXE_SUFFIX)
        out = ""
        if r.returncode == 0 and exe.exists():
            out = run([exe], root / "gapp", env).stdout
        ok = out == "42\n"
        results.append(("PASS" if ok else "FAIL", "packages/git-build",
                        "" if ok else r.stdout + r.stderr + repr(out)))
        # Direct URL import (3.3.0): import "file://.../gitx@v1.0.0"
        # with no born.toml. The first build fetches into the cache
        # and pins commit+sha in a born.lock beside the source;
        # --offline then builds from the cache. Fetching runs no
        # package code (the marker script in the repo never runs).
        write(root / "gitx" / "marker.sh",
              "touch marker-ran\n")
        run(["git", "add", "-A"], root / "gitx", git_env)
        run(["git", "commit", "--quiet", "-m", "marker"], root / "gitx",
            git_env)
        run(["git", "tag", "v1.0.1"], root / "gitx", git_env)
        write(root / "uapp" / "main.born",
              f'import "{url}@v1.0.1"\n\nstart\n'
              '  out gitx.value()\nend\n')
        r = run([born, "build", "main.born", "-o",
                 "uapp" + EXE_SUFFIX], root / "uapp", env)
        exe = root / "uapp" / ("uapp" + EXE_SUFFIX)
        out = run([exe], root / "uapp", env).stdout \
            if r.returncode == 0 and exe.exists() else ""
        lock_text = (root / "uapp" / "born.lock").read_text() \
            if (root / "uapp" / "born.lock").exists() else ""
        ok = out == "42\n" and "commit" in lock_text \
            and "sha256" in lock_text \
            and not (root / "uapp" / "marker-ran").exists() \
            and not list((root / "cache").rglob("marker-ran"))
        results.append(("PASS" if ok else "FAIL",
                        "packages/url-import",
                        "" if ok else r.stdout + r.stderr + repr(out)
                        + lock_text))
        r = run([born, "build", "main.born", "--offline", "-o",
                 "uapp2" + EXE_SUFFIX], root / "uapp", env)
        exe = root / "uapp" / ("uapp2" + EXE_SUFFIX)
        out = run([exe], root / "uapp", env).stdout \
            if r.returncode == 0 and exe.exists() else ""
        ok = out == "42\n"
        results.append(("PASS" if ok else "FAIL",
                        "packages/url-import-offline",
                        "" if ok else r.stdout + r.stderr + repr(out)))
        # Tampered lock pin is a clear error, not a silent refetch.
        lock_path = root / "uapp" / "born.lock"
        good_lock = lock_path.read_text()
        lock_path.write_text(good_lock.replace(
            good_lock.split('sha256 = "')[1][:8], "deadbeef"))
        r = run([born, "build", "main.born", "-o",
                 "uapp3" + EXE_SUFFIX], root / "uapp", env)
        ok = r.returncode != 0 and "born.lock" in (r.stdout + r.stderr)
        results.append(("PASS" if ok else "FAIL",
                        "packages/url-import-lock-tamper",
                        "" if ok else r.stdout + r.stderr))
        lock_path.write_text(good_lock)
        # Alias form + transitive URL import: wrap imports gitx by
        # URL; the app imports wrap by URL with an alias.
        write(root / "wrap" / "born.toml",
              '[package]\nname = "wrap"\nversion = "1.0.0"\n'
              'main = "main.born"\n')
        write(root / "wrap" / "main.born",
              f'import "{url}@v1.0.1"\n\n'
              'pub fun value() int\n  ret gitx.value() + 1\nend\n')
        for cmd in (["git", "init", "--quiet"], ["git", "add", "-A"],
                    ["git", "commit", "--quiet", "-m", "wrap"],
                    ["git", "tag", "v1.0.0"]):
            run(cmd, root / "wrap", git_env)
        wrap_url = (root / "wrap").as_uri()
        write(root / "uapp2" / "main.born",
              f'import "{wrap_url}@v1.0.0" as w\n\nstart\n'
              '  out w.value()\nend\n')
        r = run([born, "build", "main.born", "-o",
                 "uapp2" + EXE_SUFFIX], root / "uapp2", env)
        exe = root / "uapp2" / ("uapp2" + EXE_SUFFIX)
        out = run([exe], root / "uapp2", env).stdout \
            if r.returncode == 0 and exe.exists() else ""
        lock_text = (root / "uapp2" / "born.lock").read_text() \
            if (root / "uapp2" / "born.lock").exists() else ""
        ok = out == "43\n" and lock_text.count("[[package]]") == 2
        results.append(("PASS" if ok else "FAIL",
                        "packages/url-import-transitive",
                        "" if ok else r.stdout + r.stderr + repr(out)
                        + lock_text))
        r = run([born, "build", "main.born", "--offline", "-o",
                 "uapp2b" + EXE_SUFFIX], root / "uapp2", env)
        exe = root / "uapp2" / ("uapp2b" + EXE_SUFFIX)
        out = run([exe], root / "uapp2", env).stdout \
            if r.returncode == 0 and exe.exists() else ""
        ok = out == "43\n"
        results.append(("PASS" if ok else "FAIL",
                        "packages/url-import-transitive-offline",
                        "" if ok else r.stdout + r.stderr + repr(out)))
        # Manifest errors are clear, not crashes.
        write(root / "bad" / "born.toml",
              '[package]\nname = "Bad Name"\n')
        write(root / "bad" / "main.born", "start\n  out 1\nend\n")
        r = run([born, "install"], root / "bad", env)
        ok = r.returncode != 0 and "born.toml" in (r.stdout + r.stderr)
        results.append(("PASS" if ok else "FAIL",
                        "packages/manifest-error",
                        "" if ok else r.stdout + r.stderr))
        # Registry (2.14.0): a JSON index naming git packages.
        # file:// index + file:// git repos, so no network.
        import hashlib

        def make_repo(path, files, tag):
            for rel, text in files.items():
                write(path / rel, text)
            for cmd in (["git", "init", "--quiet"],
                        ["git", "add", "-A"],
                        ["git", "commit", "--quiet", "-m", tag],
                        ["git", "tag", tag]):
                run(cmd, path, git_env)

        def pkg_hash(files):
            h = hashlib.sha256()
            for rel in sorted(files):
                h.update(rel.encode())
                h.update(b"\n")
                h.update(files[rel].encode())
                h.update(b"\n")
            return h.hexdigest()

        mathx_v1 = {
            "born.toml": '[package]\nname = "mathx"\n'
                         'version = "1.0.0"\nmain = "main.born"\n',
            "main.born": "pub fun value() int\n  ret 1\nend\n",
        }
        make_repo(root / "regmathx", mathx_v1, "v1.0.0")
        write(root / "regmathx" / "born.toml",
              '[package]\nname = "mathx"\nversion = "1.1.0"\n'
              'main = "main.born"\n')
        write(root / "regmathx" / "main.born",
              "pub fun value() int\n  ret 2\nend\n")
        for cmd in (["git", "add", "-A"],
                    ["git", "commit", "--quiet", "-m", "v1.1.0"],
                    ["git", "tag", "v1.1.0"]):
            run(cmd, root / "regmathx", git_env)
        make_repo(root / "regtextx", {
            "born.toml": '[package]\nname = "textx"\n'
                         'version = "2.0.0"\nmain = "main.born"\n',
            "main.born": "pub fun value() int\n  ret 7\nend\n",
        }, "v2.0.0")
        make_repo(root / "regmono", {
            "pkgs/zipx/born.toml": '[package]\nname = "zipx"\n'
                                   'version = "3.0.0"\n'
                                   'main = "main.born"\n',
            "pkgs/zipx/main.born":
                "pub fun value() int\n  ret 9\nend\n",
            "README.md": "monorepo\n",
        }, "v3.0.0")
        index = {"version": 1, "packages": {
            "mathx": {"description": "Math helpers", "versions": {
                "1.0.0": {"git": (root / "regmathx").as_uri(),
                          "tag": "v1.0.0",
                          "sha256": pkg_hash(mathx_v1)},
                "1.1.0": {"git": (root / "regmathx").as_uri(),
                          "tag": "v1.1.0"}}},
            # No tag: defaults to v<version>.
            "textx": {"description": "Text helpers", "versions": {
                "2.0.0": {"git": (root / "regtextx").as_uri()}}},
            "zipx": {"description": "Monorepo package", "versions": {
                "3.0.0": {"git": (root / "regmono").as_uri(),
                          "tag": "v3.0.0",
                          "subdir": "pkgs/zipx"}}},
        }}
        write(root / "index.json", json.dumps(index))
        reg_env = dict(env)
        reg_env["BORN_CACHE"] = str(root / "cache-reg")
        reg_env["BORN_REGISTRY"] = (root / "index.json").as_uri()
        write(root / "rapp" / "main.born",
              'import "mathx"\n\nstart\n  out mathx.value()\nend\n')

        def reg_result(name, ok, detail=""):
            results.append(("PASS" if ok else "FAIL", name,
                            "" if ok else detail))

        r = run([born, "search", "math"], root / "rapp", reg_env)
        rj = run([born, "search", "--json"], root / "rapp", reg_env)
        rn = run([born, "search", "zzz"], root / "rapp", reg_env)
        try:
            found = json.loads(rj.stdout)["packages"]
        except Exception:
            found = []
        reg_result(
            "packages/registry-search",
            r.returncode == 0
            and r.stdout == "mathx 1.1.0, 1.0.0 - Math helpers\n"
            and [p["name"] for p in found] ==
                ["mathx", "textx", "zipx"]
            and rn.stdout == "no packages match 'zzz'\n",
            r.stdout + r.stderr + rj.stdout + rn.stdout)
        # Version select (pinned by registry sha256), then the
        # latest version as an upgrade from the same git URL.
        r = run([born, "add", "mathx@1.0.0"], root / "rapp", reg_env)
        manifest = (root / "rapp" / "born.toml").read_text() \
            if (root / "rapp" / "born.toml").exists() else ""
        rb = run([born, "build", "--offline"], root / "rapp", reg_env)
        exe = root / "rapp" / ("rapp" + EXE_SUFFIX)
        out1 = run([exe], root / "rapp", reg_env).stdout \
            if rb.returncode == 0 and exe.exists() else ""
        r2 = run([born, "add", "mathx"], root / "rapp", reg_env)
        rb2 = run([born, "build", "--offline"], root / "rapp",
                  reg_env)
        out2 = run([exe], root / "rapp", reg_env).stdout \
            if rb2.returncode == 0 and exe.exists() else ""
        reg_result(
            "packages/registry-add-build",
            r.returncode == 0
            and "added mathx@1.0.0 from registry" in r.stdout
            and 'tag = "v1.0.0"' in manifest
            and (root / "rapp" / "born.lock").exists()
            and out1 == "1\n" and r2.returncode == 0
            and "added mathx@1.1.0 from registry" in r2.stdout
            and out2 == "2\n",
            r.stdout + r.stderr + manifest + r2.stdout + r2.stderr
            + repr((out1, out2)))
        # Offline: index and source repo gone, cache + lock only.
        (root / "index.json").rename(root / "index.json.away")
        (root / "regmathx").rename(root / "regmathx-away")
        r = run([born, "build", "--offline"], root / "rapp", reg_env)
        out = run([exe], root / "rapp", reg_env).stdout \
            if r.returncode == 0 and exe.exists() else ""
        https_env = dict(reg_env)
        https_env["BORN_REGISTRY"] = \
            "https://example.com/index.json"
        ro = run([born, "search", "math", "--offline"],
                 root / "rapp", https_env)
        (root / "index.json.away").rename(root / "index.json")
        (root / "regmathx-away").rename(root / "regmathx")
        reg_result(
            "packages/registry-offline-cache",
            r.returncode == 0 and out == "2\n"
            and ro.returncode != 0
            and "--offline was given" in (ro.stdout + ro.stderr),
            r.stdout + r.stderr + repr(out)
            + ro.stdout + ro.stderr)
        # Unknown package and unknown version; manifest untouched.
        before = (root / "rapp" / "born.toml").read_text()
        r = run([born, "add", "nope"], root / "rapp", reg_env)
        r2 = run([born, "add", "mathx@9.9.9"], root / "rapp",
                 reg_env)
        reg_result(
            "packages/registry-unknown",
            r.returncode != 0
            and "not found in registry" in (r.stdout + r.stderr)
            and r2.returncode != 0
            and "available: 1.1.0, 1.0.0" in (r2.stdout + r2.stderr)
            and (root / "rapp" / "born.toml").read_text() == before,
            r.stdout + r.stderr + r2.stdout + r2.stderr)
        # Malformed indexes are clean errors, never crashes.
        bad_indexes = [
            "not json",
            '{"version":1,"packages":{"mathx":{"versions":'
            '{"1.0.0":{"git":"https://example.com/mathx"}}},'
            '"mathx":{"versions":'
            '{"1.0.0":{"git":"https://example.com/mathx"}}}}}',
            '{"version":1,"packages":{"Bad Name":{"versions":'
            '{"1.0.0":{"git":"https://example.com/x"}}}}}',
            '{"version":1,"packages":{"mathx":{"versions":'
            '{"1.0":{"git":"https://example.com/mathx"}}}}}',
            '{"version":1,"packages":{"mathx":{"versions":'
            '{"1.0.0":{"git":"https://example.com/mathx",'
            '"tag":"v1","rev":"abc"}}}}}',
            '{"version":1,"packages":{"mathx":{"versions":'
            '{"1.0.0":{"git":"https://example.com/mathx",'
            '"sha256":"xyz"}}}}}',
            '{"version":2,"packages":{}}',
            '{"version":1,"packages":{"net":{"versions":'
            '{"1.0.0":{"git":"https://example.com/net"}}}}}',
        ]
        bad_detail = ""
        bad_ok = True
        for i, bad in enumerate(bad_indexes):
            write(root / "bad-index.json", bad)
            bad_env = dict(reg_env)
            bad_env["BORN_REGISTRY"] = \
                (root / "bad-index.json").as_uri()
            r = run([born, "search", "math"], root / "rapp",
                    bad_env)
            if r.returncode == 0 or \
                    "malformed" not in (r.stdout + r.stderr):
                bad_ok = False
                bad_detail += f"[{i}] rc={r.returncode} " \
                              + r.stdout + r.stderr
        reg_result("packages/registry-malformed", bad_ok, bad_detail)
        # Name collisions: existing path dependency from another
        # source, and the root package's own name.
        write(root / "capp" / "born.toml",
              '[package]\nname = "capp"\nversion = "0.1.0"\n'
              'main = "main.born"\n\n[dependencies]\n'
              'mathx = { path = "../mathx" }\n')
        write(root / "capp" / "main.born",
              'import "mathx"\n\nstart\n  out mathx.describe(1)\n'
              'end\n')
        before = (root / "capp" / "born.toml").read_text()
        r = run([born, "add", "mathx"], root / "capp", reg_env)
        write(root / "selfapp" / "born.toml",
              '[package]\nname = "mathx"\nversion = "0.1.0"\n'
              'main = "main.born"\n')
        write(root / "selfapp" / "main.born",
              "start\n  out 1\nend\n")
        r2 = run([born, "add", "mathx"], root / "selfapp", reg_env)
        reg_result(
            "packages/registry-name-collision",
            r.returncode != 0
            and "different source" in (r.stdout + r.stderr)
            and (root / "capp" / "born.toml").read_text() == before
            and r2.returncode != 0
            and "collides with this package" in
                (r2.stdout + r2.stderr),
            r.stdout + r.stderr + r2.stdout + r2.stderr)
        # Registry hash mismatch: add fails and rolls back.
        bad_hash = {"version": 1, "packages": {"mathx": {
            "versions": {"1.0.0": {
                "git": (root / "regmathx").as_uri(),
                "tag": "v1.0.0", "sha256": "0" * 64}}}}}
        write(root / "bad-hash.json", json.dumps(bad_hash))
        hash_env = dict(reg_env)
        hash_env["BORN_REGISTRY"] = (root / "bad-hash.json").as_uri()
        write(root / "happ" / "main.born",
              'import "mathx"\n\nstart\n  out mathx.value()\nend\n')
        r = run([born, "add", "mathx@1.0.0"], root / "happ",
                hash_env)
        reg_result(
            "packages/registry-hash-mismatch",
            r.returncode != 0
            and "hash mismatch" in (r.stdout + r.stderr)
            and not (root / "happ" / "born.toml").exists()
            and not (root / "happ" / "born.lock").exists(),
            r.stdout + r.stderr)
        # [registry] url in born.toml, env override wins, and a
        # default v<version> tag.
        write(root / "cfgapp" / "born.toml",
              '[package]\nname = "cfgapp"\nversion = "0.1.0"\n'
              'main = "main.born"\n\n[registry]\nurl = "'
              + (root / "index.json").as_uri() + '"\n')
        write(root / "cfgapp" / "main.born",
              'import "textx"\n\nstart\n  out textx.value()\nend\n')
        cfg_env = dict(reg_env)
        del cfg_env["BORN_REGISTRY"]
        r = run([born, "search", "text"], root / "cfgapp", cfg_env)
        r2 = run([born, "add", "textx"], root / "cfgapp", cfg_env)
        rb = run([born, "build", "--offline"], root / "cfgapp",
                 cfg_env)
        exe = root / "cfgapp" / ("cfgapp" + EXE_SUFFIX)
        out = run([exe], root / "cfgapp", cfg_env).stdout \
            if rb.returncode == 0 and exe.exists() else ""
        only_text = {"version": 1, "packages": {
            "textx": index["packages"]["textx"]}}
        write(root / "only-text.json", json.dumps(only_text))
        over_env = dict(cfg_env)
        over_env["BORN_REGISTRY"] = \
            (root / "only-text.json").as_uri()
        r3 = run([born, "search", "math"], root / "cfgapp",
                 over_env)
        reg_result(
            "packages/registry-config",
            r.returncode == 0 and "textx 2.0.0" in r.stdout
            and r2.returncode == 0 and out == "7\n"
            and 'tag = "v2.0.0"' in
                (root / "cfgapp" / "born.toml").read_text()
            and r3.stdout == "no packages match 'math'\n",
            r.stdout + r.stderr + r2.stdout + r2.stderr
            + repr(out) + r3.stdout + r3.stderr)
        # Monorepo subdir package.
        write(root / "zapp" / "main.born",
              'import "zipx"\n\nstart\n  out zipx.value()\nend\n')
        r = run([born, "add", "zipx"], root / "zapp", reg_env)
        rb = run([born, "build", "--offline"], root / "zapp",
                 reg_env)
        exe = root / "zapp" / ("zapp" + EXE_SUFFIX)
        out = run([exe], root / "zapp", reg_env).stdout \
            if rb.returncode == 0 and exe.exists() else ""
        lock = (root / "zapp" / "born.lock").read_text() \
            if (root / "zapp" / "born.lock").exists() else ""
        reg_result(
            "packages/registry-subdir",
            r.returncode == 0 and out == "9\n"
            and 'subdir = "pkgs/zipx"' in
                (root / "zapp" / "born.toml").read_text()
            and "#pkgs/zipx" in lock,
            r.stdout + r.stderr + rb.stdout + rb.stderr
            + repr(out) + lock)
        # http:// loopback and https:// (local TLS, test CA via
        # CURL_CA_BUNDLE; skipped on Windows where curl uses the
        # system store) registry fetches; plain http elsewhere
        # is rejected before any fetch.
        index_bytes = (root / "index.json").read_bytes()

        class IndexHandler(BaseHTTPRequestHandler):
            def do_GET(self):
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length",
                                 str(len(index_bytes)))
                self.end_headers()
                self.wfile.write(index_bytes)

            def log_message(self, *args):
                pass

        http_server = HTTPServer(("127.0.0.1", 0), IndexHandler)
        threading.Thread(target=http_server.serve_forever,
                         daemon=True).start()
        http_env = dict(reg_env)
        http_env["BORN_REGISTRY"] = (
            "http://127.0.0.1:%d/index.json"
            % http_server.server_address[1])
        r = run([born, "search", "math"], root / "rapp", http_env)
        http_server.shutdown()
        bad_http_env = dict(reg_env)
        bad_http_env["BORN_REGISTRY"] = \
            "http://example.com/index.json"
        r2 = run([born, "search", "math"], root / "rapp",
                 bad_http_env)
        https_ok = True
        https_detail = ""
        if os.name != "nt":
            tls_dir = Path(__file__).resolve().parent / "tls"
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            ctx.load_cert_chain(tls_dir / "server.pem",
                                tls_dir / "server.key")
            https_server = HTTPServer(("127.0.0.1", 0),
                                      IndexHandler)
            https_server.socket = ctx.wrap_socket(
                https_server.socket, server_side=True)
            threading.Thread(target=https_server.serve_forever,
                             daemon=True).start()
            https_env = dict(reg_env)
            https_env["BORN_REGISTRY"] = (
                "https://localhost:%d/index.json"
                % https_server.server_address[1])
            https_env["CURL_CA_BUNDLE"] = str(tls_dir / "ca.pem")
            r3 = run([born, "search", "math"], root / "rapp",
                     https_env)
            https_server.shutdown()
            https_ok = r3.returncode == 0 and \
                "mathx 1.1.0" in r3.stdout
            https_detail = r3.stdout + r3.stderr
        reg_result(
            "packages/registry-http-https",
            r.returncode == 0 and "mathx 1.1.0" in r.stdout
            and r2.returncode != 0
            and "invalid registry URL" in (r2.stdout + r2.stderr)
            and https_ok,
            r.stdout + r.stderr + r2.stdout + r2.stderr
            + https_detail)
    return results


class LspClient:
    """Minimal LSP client for the born lsp protocol tests.

    A reader thread parses Content-Length framing into a queue so
    the tests work the same on Linux and Windows pipes.
    """

    def __init__(self, born, cwd):
        import queue
        self.proc = subprocess.Popen(
            [str(born), "lsp"], stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, cwd=cwd)
        self.messages = queue.Queue()
        self.notes = []
        self.next_id = 1
        self.reader = threading.Thread(target=self._read_loop, daemon=True)
        self.reader.start()

    def _read_loop(self):
        buf = b""
        try:
            while True:
                while b"\r\n\r\n" not in buf:
                    chunk = self.proc.stdout.read1(65536)
                    if not chunk:
                        self.messages.put(None)
                        return
                    buf += chunk
                head, rest = buf.split(b"\r\n\r\n", 1)
                length = None
                for line in head.split(b"\r\n"):
                    if line.lower().startswith(b"content-length:"):
                        length = int(line.split(b":", 1)[1])
                while len(rest) < length:
                    chunk = self.proc.stdout.read1(65536)
                    if not chunk:
                        self.messages.put(None)
                        return
                    rest += chunk
                body, buf = rest[:length], rest[length:]
                self.messages.put(json.loads(body))
        except Exception as exc:  # surfaced to the waiting test
            self.messages.put(exc)

    def send_raw(self, body):
        self.proc.stdin.write(
            b"Content-Length: %d\r\n\r\n" % len(body) + body)
        self.proc.stdin.flush()

    def send(self, obj):
        self.send_raw(json.dumps(obj).encode())

    def read_msg(self, timeout=30):
        msg = self.messages.get(timeout=timeout)
        if msg is None:
            raise EOFError("born lsp closed its output")
        if isinstance(msg, Exception):
            raise msg
        return msg

    def request(self, method, params=None):
        req_id = self.next_id
        self.next_id += 1
        self.send({"jsonrpc": "2.0", "id": req_id, "method": method,
                   "params": params or {}})
        while True:
            msg = self.read_msg()
            if msg.get("id") == req_id:
                return msg
            self.notes.append(msg)

    def notify(self, method, params=None):
        self.send({"jsonrpc": "2.0", "method": method,
                   "params": params or {}})

    def wait_note(self, method, uri=None):
        for i, msg in enumerate(self.notes):
            if msg.get("method") == method and (
                    uri is None or msg["params"].get("uri") == uri):
                return self.notes.pop(i)
        while True:
            msg = self.read_msg()
            if msg.get("method") == method and (
                    uri is None or msg["params"].get("uri") == uri):
                return msg
            self.notes.append(msg)

    def initialize(self, encodings=("utf-16",), hier=True):
        result = self.request("initialize", {"capabilities": {
            "general": {"positionEncodings": list(encodings)},
            "textDocument": {"documentSymbol": {
                "hierarchicalDocumentSymbolSupport": hier}}}})
        self.notify("initialized", {})
        return result

    def shutdown_exit(self):
        self.request("shutdown")
        self.notify("exit")
        return self.proc.wait(timeout=15)


def run_lsp_tests(born):
    """born lsp protocol tests: scripted editor sessions against
    the real server. Returns (status, name, detail) results. When
    the compiler under test is the C++ bootstrap with no
    Born-built compiler beside it, the server cannot start and
    every test reports SKIP with the bootstrap's own message,
    like the trusted-HTTPS skip."""
    results = []

    def record(name, fn):
        try:
            detail = fn()
            results.append(("PASS", name, detail or ""))
        except Exception as exc:
            results.append(("FAIL", name, str(exc)))

    def expect(cond, label, extra=""):
        if not cond:
            raise AssertionError(label + (": " + str(extra) if extra else ""))

    # Probe once: can this compiler serve LSP at all?
    with tempfile.TemporaryDirectory(prefix="born-lsp-probe-") as td:
        probe = subprocess.Popen(
            [str(born), "lsp"], stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, cwd=td)
        try:
            body = json.dumps({"jsonrpc": "2.0", "id": 1,
                               "method": "initialize",
                               "params": {"capabilities": {}}}).encode()
            out, err = probe.communicate(
                b"Content-Length: %d\r\n\r\n" % len(body) + body, timeout=20)
        except subprocess.TimeoutExpired:
            probe.kill()
            out, err = b"", b"timeout"
        if b'"result"' not in out:
            detail = err.decode("utf-8", "replace").strip().splitlines()
            why = detail[0] if detail else "born lsp did not answer"
            for name in ("lsp/session", "lsp/positions", "lsp/modules",
                         "lsp/large-document", "lsp/package-imports",
                         "lsp/fuzz-protocol", "lsp/vscode-extension"):
                results.append(("SKIP", name, why))
            return results

    def session():
        with tempfile.TemporaryDirectory(prefix="born-lsp-") as td:
            root = Path(td)
            (root / "helper.born").write_text(
                'pub type Point\n  x int\n  y int\nend\n\n'
                'pub fix ANSWER = 42\n\n'
                '// Greets someone by name.\n'
                'pub fun greet(name str) str\n'
                '  ret "hello {name}"\nend\n\n'
                'fun helperValue() int\n  ret ANSWER\nend\n')
            (root / "mathx.born").write_text(
                'pub fun double(n int) int\n  ret n * 2\nend\n\n'
                'fun hidden() int\n  ret 1\nend\n')
            bad = ('import fs\nimport "helper.born"\n'
                   'import "mathx.born" as mathx\n\n'
                   'type Player\n  name str\n  hp int\nend\n\n'
                   'fun score(p Player) int\n  ret p.hp * 2\nend\n\n'
                   'start\n  var count = 1\n'
                   '  var p = Point { x: 3, y: 4 }\n'
                   '  out coutn\n  out fs.read("notes.txt")\n'
                   '  out greet("Xay")\n  out mathx.double(count)\n'
                   '  out p.x\nend\n')
            good = bad.replace("coutn", "count")
            (root / "main.born").write_text(good)
            uri = (root / "main.born").as_uri()
            lines = good.split("\n")
            lsp = LspClient(born, td)
            r = lsp.request("textDocument/hover", {
                "textDocument": {"uri": uri},
                "position": {"line": 0, "character": 0}})
            expect(r.get("error", {}).get("code") == -32002,
                   "request before initialize", r)
            r = lsp.initialize(encodings=("utf-16", "utf-8"))
            caps = r["result"]["capabilities"]
            expect(caps["positionEncoding"] == "utf-16" and
                   caps["hoverProvider"] and caps["definitionProvider"] and
                   caps["textDocumentSync"]["change"] == 1,
                   "initialize capabilities", caps)
            expect(r["result"]["serverInfo"]["name"] == "born-lsp",
                   "serverInfo", r["result"])
            lsp.notify("textDocument/didOpen", {"textDocument": {
                "uri": uri, "languageId": "born", "version": 1,
                "text": bad}})
            note = lsp.wait_note("textDocument/publishDiagnostics", uri)
            diags = note["params"]["diagnostics"]
            bad_line = [i for i, text in enumerate(bad.split("\n"))
                        if "coutn" in text][0]
            expect(len(diags) == 1 and diags[0]["severity"] == 1 and
                   "coutn" in diags[0]["message"] and
                   "did you mean 'count'" in diags[0]["message"],
                   "diagnostic for bad file", diags)
            expect(diags[0]["range"]["start"] ==
                   {"line": bad_line, "character": 6} and
                   diags[0]["range"]["end"]["character"] == 11,
                   "diagnostic range", diags)
            lsp.notify("textDocument/didChange", {
                "textDocument": {"uri": uri, "version": 2},
                "contentChanges": [{"text": good}]})
            note = lsp.wait_note("textDocument/publishDiagnostics", uri)
            expect(note["params"]["diagnostics"] == [],
                   "diagnostics clear after fix", note)

            def line_of(substr):
                return [i for i, text in enumerate(lines)
                        if substr in text][0]

            def labels_at(line, character):
                r = lsp.request("textDocument/completion", {
                    "textDocument": {"uri": uri},
                    "position": {"line": line, "character": character}})
                return r["result"]["items"]

            items = labels_at(line_of("var count"), 3)
            labels = [item["label"] for item in items]
            for want in ("start", "fun", "count", "helperValue", "greet",
                         "mathx", "fs", "len", "Point", "Player", "score"):
                expect(want in labels, "general completion " + want, labels)
            fs_line = line_of("fs.read")
            items = labels_at(fs_line, lines[fs_line].index("fs.") + 3)
            labels = [item["label"] for item in items]
            expect("read" in labels and "write" in labels,
                   "fs. completion", labels)
            detail = [item.get("detail", "") for item in items
                      if item["label"] == "read"][0]
            expect(detail == "fs.read(str) str", "fs.read detail", detail)
            mx_line = line_of("mathx.double")
            items = labels_at(mx_line, lines[mx_line].index("mathx.") + 6)
            expect([item["label"] for item in items] == ["double"],
                   "namespace completion is pub-only", items)
            p_line = line_of("out p.x")
            items = labels_at(p_line, lines[p_line].index("p.") + 2)
            expect([item["label"] for item in items] == ["x", "y"],
                   "record field completion", items)

            def hover_at(line, character):
                r = lsp.request("textDocument/hover", {
                    "textDocument": {"uri": uri},
                    "position": {"line": line, "character": character}})
                return r["result"]["contents"]["value"]

            value = hover_at(fs_line, lines[fs_line].index("read") + 1)
            expect("fs.read(str) str" in value and "whole file" in value,
                   "hover fs.read", value)
            value = hover_at(mx_line, lines[mx_line].index("double") + 1)
            expect("fun double(n int) int" in value,
                   "hover namespace member", value)
            count_line = line_of("out count")
            value = hover_at(count_line, lines[count_line].index("count") + 1)
            expect("var count int" in value, "hover local", value)

            def definition_at(line, character):
                r = lsp.request("textDocument/definition", {
                    "textDocument": {"uri": uri},
                    "position": {"line": line, "character": character}})
                return r["result"]

            g_line = line_of("greet(")
            loc = definition_at(g_line, lines[g_line].index("greet") + 1)
            expect(loc["uri"].endswith("helper.born") and
                   loc["range"]["start"]["line"] == 8,
                   "definition across plain import", loc)
            loc = definition_at(mx_line, lines[mx_line].index("double") + 1)
            expect(loc["uri"].endswith("mathx.born") and
                   loc["range"]["start"]["line"] == 0,
                   "definition across namespace import", loc)
            loc = definition_at(count_line,
                                lines[count_line].index("count") + 1)
            expect(loc["uri"] == uri and
                   loc["range"]["start"]["line"] == line_of("var count"),
                   "definition of local", loc)

            r = lsp.request("textDocument/documentSymbol",
                            {"textDocument": {"uri": uri}})
            names = [sym["name"] for sym in r["result"]]
            expect(names == ["Player", "score", "start"],
                   "document symbols", names)
            children = [c["name"] for c in r["result"][0].get("children", [])]
            expect(children == ["name", "hp"], "symbol children", children)

            messy = "start\nout 1\n    out 2\nend\n"
            (root / "messy.born").write_text(messy)
            muri = (root / "messy.born").as_uri()
            lsp.notify("textDocument/didOpen", {"textDocument": {
                "uri": muri, "languageId": "born", "version": 1,
                "text": messy}})
            lsp.wait_note("textDocument/publishDiagnostics", muri)
            r = lsp.request("textDocument/formatting", {
                "textDocument": {"uri": muri},
                "options": {"tabSize": 2, "insertSpaces": True}})
            expect(len(r["result"]) == 1 and
                   r["result"][0]["newText"] ==
                   "start\n  out 1\n  out 2\nend\n",
                   "formatting", r)

            r = lsp.request("textDocument/references", {
                "textDocument": {"uri": uri},
                "position": {"line": 0, "character": 0}})
            expect(r.get("error", {}).get("code") == -32601,
                   "unknown method", r)
            lsp.send_raw(b"{not json")
            msg = lsp.read_msg()
            expect(msg.get("error", {}).get("code") == -32700 and
                   msg.get("id") is None, "malformed JSON", msg)
            r = lsp.request("shutdown")
            expect(r.get("result") is None, "shutdown result", r)
            r = lsp.request("textDocument/hover", {
                "textDocument": {"uri": uri},
                "position": {"line": 0, "character": 0}})
            expect(r.get("error", {}).get("code") == -32600,
                   "request after shutdown", r)
            lsp.notify("exit")
            expect(lsp.proc.wait(timeout=15) == 0,
                   "exit code after shutdown")

    def positions():
        # The checker's byte columns become UTF-16 units by
        # default and stay bytes for a utf-8-only client; an emoji
        # before the error makes the two encodings differ.
        text = 'start\n  var count = 1\n  out "\U0001F600" + coutn\nend\n'
        with tempfile.TemporaryDirectory(prefix="born-lsp-pos-") as td:
            uri = (Path(td) / "emoji.born").as_uri()
            for encodings, want_enc, want_char in (
                    (("utf-16",), "utf-16", 13), (("utf-8",), "utf-8", 15)):
                lsp = LspClient(born, td)
                r = lsp.initialize(encodings=encodings)
                expect(r["result"]["capabilities"]["positionEncoding"] ==
                       want_enc, "negotiated " + want_enc, r)
                lsp.notify("textDocument/didOpen", {"textDocument": {
                    "uri": uri, "languageId": "born", "version": 1,
                    "text": text}})
                note = lsp.wait_note("textDocument/publishDiagnostics", uri)
                diag = note["params"]["diagnostics"][0]
                expect(diag["range"]["start"] ==
                       {"line": 2, "character": want_char},
                       want_enc + " diagnostic character", diag)
                expect(lsp.shutdown_exit() == 0, want_enc + " exit")

    def modules():
        with tempfile.TemporaryDirectory(prefix="born-lsp-mod-") as td:
            root = Path(td)
            (root / "badmod.born").write_text(
                'pub fun f() int\n  ret nope\nend\n')
            uses = 'import "badmod.born"\n\nstart\n  out f()\nend\n'
            (root / "uses.born").write_text(uses)
            lsp = LspClient(born, td)
            lsp.initialize()
            muri = (root / "mod.born").as_uri()
            lsp.notify("textDocument/didOpen", {"textDocument": {
                "uri": muri, "languageId": "born", "version": 1,
                "text": 'pub fun ok() int\n  ret 1\nend\n'}})
            note = lsp.wait_note("textDocument/publishDiagnostics", muri)
            expect(note["params"]["diagnostics"] == [],
                   "module without start is clean", note)
            uuri = (root / "uses.born").as_uri()
            lsp.notify("textDocument/didOpen", {"textDocument": {
                "uri": uuri, "languageId": "born", "version": 1,
                "text": uses}})
            note = lsp.wait_note("textDocument/publishDiagnostics",
                                 (root / "badmod.born").as_uri())
            expect(len(note["params"]["diagnostics"]) == 1 and
                   "nope" in note["params"]["diagnostics"][0]["message"],
                   "error published on imported file", note)
            lsp.notify("textDocument/didSave",
                       {"textDocument": {"uri": muri}})
            note = lsp.wait_note("textDocument/publishDiagnostics", muri)
            expect(note["params"]["diagnostics"] == [],
                   "didSave rechecks", note)
            lsp.notify("textDocument/didClose",
                       {"textDocument": {"uri": muri}})
            note = lsp.wait_note("textDocument/publishDiagnostics", muri)
            expect(note["params"]["diagnostics"] == [],
                   "didClose clears", note)
            lsp.send({"jsonrpc": "2.0", "id": "abc-1",
                      "method": "textDocument/documentSymbol",
                      "params": {"textDocument": {"uri": uuri}}})
            expect(lsp.read_msg().get("id") == "abc-1", "string id echo")
            expect(lsp.shutdown_exit() == 0, "modules exit")
            # Flat SymbolInformation when hierarchy is unsupported.
            lsp = LspClient(born, td)
            lsp.initialize(hier=False)
            turi = (root / "types.born").as_uri()
            lsp.notify("textDocument/didOpen", {"textDocument": {
                "uri": turi, "languageId": "born", "version": 1,
                "text": 'type Player\n  name str\nend\n\n'
                        'start\n  out 1\nend\n'}})
            lsp.wait_note("textDocument/publishDiagnostics", turi)
            r = lsp.request("textDocument/documentSymbol",
                            {"textDocument": {"uri": turi}})
            expect([s["name"] for s in r["result"]] ==
                   ["Player", "name", "start"] and
                   r["result"][1].get("containerName") == "Player",
                   "flat symbols", r)
            expect(lsp.shutdown_exit() == 0, "flat symbols exit")

    def large_document():
        big = ("// padding line for a large document test 0123456789\n"
               * 30000 + "start\n  var count = 1\n  out count\nend\n")
        with tempfile.TemporaryDirectory(prefix="born-lsp-big-") as td:
            uri = (Path(td) / "big.born").as_uri()
            lsp = LspClient(born, td)
            lsp.initialize()
            lsp.notify("textDocument/didOpen", {"textDocument": {
                "uri": uri, "languageId": "born", "version": 1,
                "text": big}})
            note = lsp.wait_note("textDocument/publishDiagnostics", uri)
            expect(note["params"]["diagnostics"] == [],
                   "large document clean", note["params"])
            r = lsp.request("textDocument/completion", {
                "textDocument": {"uri": uri},
                "position": {"line": 30002, "character": 2}})
            labels = [item["label"] for item in r["result"]["items"]]
            expect("count" in labels, "large document completion", labels)
            expect(lsp.shutdown_exit() == 0, "large document exit")

    def package_imports():
        with tempfile.TemporaryDirectory(prefix="born-lsp-pkg-") as td:
            root = Path(td)
            pkg = root / "mathx"
            pkg.mkdir()
            (pkg / "born.toml").write_text(
                '[package]\nname = "mathx"\nversion = "1.0.0"\n'
                'main = "main.born"\n')
            (pkg / "main.born").write_text(
                'pub fun describe(n int) str\n  ret "mathx {n}"\nend\n'
                'fun hidden() int\n  ret 1\nend\n')
            app = root / "app"
            app.mkdir()
            (app / "born.toml").write_text(
                '[package]\nname = "app"\nversion = "0.1.0"\n'
                'main = "main.born"\n\n[dependencies]\n'
                'mathx = { path = "../mathx" }\n')
            main_text = 'import "mathx"\n\nstart\n  out mathx.describe(1)\nend\n'
            (app / "main.born").write_text(main_text)
            env = dict(os.environ)
            env["BORN_CACHE"] = str(root / "cache")
            env.pop("BORN_REGISTRY", None)
            r = subprocess.run([str(born), "install"], cwd=app, env=env,
                               capture_output=True, text=True, timeout=60)
            expect(r.returncode == 0, "install for lsp package test",
                   r.stdout + r.stderr)
            lsp = LspClient(born, str(app))
            lsp.initialize()
            uri = (app / "main.born").as_uri()
            lsp.notify("textDocument/didOpen", {"textDocument": {
                "uri": uri, "languageId": "born", "version": 1,
                "text": main_text}})
            note = lsp.wait_note("textDocument/publishDiagnostics", uri)
            expect(note["params"]["diagnostics"] == [],
                   "package document clean", note)
            r = lsp.request("textDocument/completion", {
                "textDocument": {"uri": uri},
                "position": {"line": 3, "character": 12}})
            labels = [item["label"] for item in r["result"]["items"]]
            expect(labels == ["describe"],
                   "package completion is pub-only", labels)
            expect(lsp.shutdown_exit() == 0, "package exit")

    def fuzz_protocol():
        # Garbage in must never crash or hang the server: it
        # answers with a protocol error or exits cleanly at EOF.
        cases = [
            b"garbage\r\n\r\n",
            b"Content-Length: abc\r\n\r\nhello",
            b"Content-Length: 999999999999\r\n\r\n{}",
            b"Content-Length: 5\r\n\r\n{}",
            b"\x00\x01\x02\xff\xfe\r\n\r\n",
            b"Content-Length: 2\r\n\r\n[]",
            b"Content-Length: 4\r\n\r\nnull",
            b'Content-Length: 30\r\n\r\n{"jsonrpc":"2.0","method":123}',
            b"X: y\r\n" * 5000,
            b"Content-Length: 100000\r\n\r\n" + b"[" * 50000,
        ]
        for i, payload in enumerate(cases):
            proc = subprocess.Popen(
                [str(born), "lsp"], stdin=subprocess.PIPE,
                stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            try:
                proc.communicate(payload, timeout=20)
            except subprocess.TimeoutExpired:
                proc.kill()
                raise AssertionError("fuzz case %d hung" % i)
            expect(proc.returncode in (0, 1, 2),
                   "fuzz case %d exit code" % i, proc.returncode)
        # Exit without shutdown and EOF without shutdown are 1.
        body = json.dumps({"jsonrpc": "2.0", "method": "exit"}).encode()
        proc = subprocess.Popen([str(born), "lsp"], stdin=subprocess.PIPE,
                                stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE)
        proc.communicate(b"Content-Length: %d\r\n\r\n" % len(body) + body,
                         timeout=20)
        expect(proc.returncode == 1, "exit without shutdown", proc.returncode)
        proc = subprocess.Popen([str(born), "lsp"], stdin=subprocess.PIPE,
                                stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE)
        proc.communicate(b"", timeout=20)
        expect(proc.returncode == 1, "EOF without shutdown", proc.returncode)
        # Deep JSON nesting is a parse error; the server survives.
        msgs = b""
        for body in (b"[" * 500 + b"]" * 500,
                     json.dumps({"jsonrpc": "2.0", "id": 9,
                                 "method": "initialize",
                                 "params": {"capabilities": {}}}).encode(),
                     json.dumps({"jsonrpc": "2.0", "id": 10,
                                 "method": "shutdown"}).encode(),
                     json.dumps({"jsonrpc": "2.0",
                                 "method": "exit"}).encode()):
            msgs += b"Content-Length: %d\r\n\r\n" % len(body) + body
        proc = subprocess.Popen([str(born), "lsp"], stdin=subprocess.PIPE,
                                stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE)
        out, _ = proc.communicate(msgs, timeout=20)
        expect(proc.returncode == 0 and b"-32700" in out and
               b'"id":9' in out, "deep JSON survives", out[:200])

    def vscode_extension():
        import shutil
        node = shutil.which("node")
        if node is None:
            results.append(("SKIP", "lsp/vscode-extension",
                            "node not available"))
            return "skip"
        root = Path(__file__).resolve().parent.parent
        r = subprocess.run(
            [node, str(root / "tests" / "vscode_ext_test.js"), str(born),
             str(root / "editors" / "vscode" / "extension.js")],
            capture_output=True, text=True, timeout=60)
        expect(r.returncode == 0, "vscode extension session",
               r.stdout + r.stderr)
        return ""

    record("lsp/session", session)
    record("lsp/positions", positions)
    record("lsp/modules", modules)
    record("lsp/large-document", large_document)
    record("lsp/package-imports", package_imports)
    record("lsp/fuzz-protocol", fuzz_protocol)
    # vscode_extension records its own SKIP when node is missing.
    before = len(results)
    record("lsp/vscode-extension", vscode_extension)
    if len(results) > before + 1:
        results.pop()
    return results

def run_debug_tests(born):
    """born debug / build --debug scripted sessions (2.12.0).

    Each test drives the real debugger prompt over stdin and
    checks the transcript. When the compiler under test is the
    C++ bootstrap with no Born-built compiler beside it to
    delegate to, every test reports SKIP with the bootstrap's
    own message, like the LSP tests."""
    results = []

    def record(name, fn):
        try:
            detail = fn()
            results.append(("PASS", name, detail or ""))
        except Exception as exc:
            results.append(("FAIL", name, str(exc)))

    def expect(cond, label, extra=""):
        if not cond:
            raise AssertionError(label + (": " + str(extra) if extra else ""))

    def session(source, commands, extra_args=(), env_extra=None):
        with tempfile.TemporaryDirectory(prefix="born-debug-test-") as td:
            root = Path(td)
            (root / "main.born").write_text(source)
            env = dict(os.environ)
            if env_extra:
                env.update(env_extra)
            r = subprocess.run(
                [str(born), "debug", "main.born"] + list(extra_args),
                input=commands, capture_output=True, text=True,
                timeout=60, cwd=td, env=env)
            return r

    # Probe once: can this compiler debug at all?
    probe = session("start\n  out 1\nend\n", "quit\n")
    if "Stopped: entry" not in probe.stdout:
        detail = (probe.stderr or probe.stdout).strip().splitlines()
        why = detail[0] if detail else "born debug did not stop at entry"
        for name in ("debug/breakpoint-step-print",
                     "debug/conditional-and-function-break",
                     "debug/runtime-error", "debug/quit-and-eof",
                     "debug/build-debug-info",
                     "debug/values-and-globals",
                     "debug/threads-main", "debug/cli-errors"):
            results.append(("SKIP", name, why))
        return results

    loop_src = (
        "fun add(a int, b int) int\n"
        "  var sum = a + b\n"
        "  ret sum\n"
        "end\n"
        "\n"
        "start\n"
        "  var total = 0\n"
        "  for i in 1..=3\n"
        "    total = add(total, i)\n"
        "  end\n"
        "  out total\n"
        "end\n")

    def breakpoint_step_print():
        r = session(loop_src,
                    "help\n"
                    "break 9\n"
                    "run\n"
                    "print total\n"
                    "print i\n"
                    "step\n"
                    "print a\n"
                    "locals\n"
                    "bt\n"
                    "next\n"
                    "print sum\n"
                    "finish\n"
                    "print total\n"
                    "list\n"
                    "continue\n"
                    "print total\n"
                    "continue\n"
                    "print total\n"
                    "continue\n")
        out = r.stdout
        expect(r.returncode == 0, "exit code", r.returncode)
        for needle in ("break <line>", "Breakpoint 1 at main.born:9",
                       "Stopped: breakpoint 1 at main.born:9 in start",
                       "total = 0", "i = 1",
                       "Stopped: step at main.born:2 in add",
                       "a = 0", "a (int) = 0", "b (int) = 1",
                       "#0 add at main.born:2", "#1 start at main.born:9",
                       "Stopped: next at main.born:3 in add",
                       "sum = 1", "total = 1", "total = 3",
                       "=>     8", "*    9"):
            expect(needle in out, "transcript has " + needle, out)
        expect(out.rstrip().endswith("6"), "program output", out)

    def conditional_and_function_break():
        r = session(loop_src,
                    "break add\n"
                    "break 9 if i == 3\n"
                    "breakpoints\n"
                    "run\n"
                    "print a\n"
                    "delete 1\n"
                    "continue\n"
                    "print i\n"
                    "print total\n"
                    "continue\n")
        out = r.stdout
        expect(r.returncode == 0, "exit code", r.returncode)
        for needle in ("Breakpoint 1 at main.born:2",
                       "Breakpoint 2 at main.born:9 if i == 3",
                       "Deleted breakpoint 1",
                       "i = 3", "total = 3"):
            expect(needle in out, "transcript has " + needle, out)
        # The conditional breakpoint stops exactly once.
        expect(out.count("Stopped: breakpoint 2") == 1,
               "conditional hits once", out)
        # --break on the command line, with a condition.
        r = session(loop_src, "run\nprint i\ncontinue\n",
                    extra_args=("--break", "9 if i == 2"))
        expect("i = 2" in r.stdout, "--break condition", r.stdout)
        expect(r.returncode == 0, "--break exit code", r.returncode)

    def runtime_error():
        src = ("fun boom(n int) int\n"
               "  var d = n - 2\n"
               "  ret 10 / d\n"
               "end\n"
               "\n"
               "start\n"
               "  var x = boom(2)\n"
               "  out x\n"
               "end\n")
        r = session(src, "run\nprint n\nprint d\nbt\ncontinue\n")
        out = r.stdout
        expect(r.returncode == 1, "exit code", r.returncode)
        for needle in ("Stopped: runtime error: division by zero "
                       "at main.born:3 in boom",
                       "n = 2", "d = 0",
                       "#0 boom at main.born:3",
                       "#1 start at main.born:7"):
            expect(needle in out, "transcript has " + needle, out)
        # fail traps the same way; quit in the error state exits 1.
        src = ("start\n"
               "  var ready = false\n"
               "  fail \"not ready\"\n"
               "end\n")
        r = session(src, "run\nprint ready\nquit\n")
        expect(r.returncode == 1, "fail exit code", r.returncode)
        expect("runtime error: not ready" in r.stdout,
               "fail message", r.stdout)
        expect("ready = false" in r.stdout, "fail locals", r.stdout)

    def quit_and_eof():
        r = session(loop_src, "break 9\nrun\nquit\n")
        expect(r.returncode == 0, "quit exit code", r.returncode)
        expect("\n6" not in r.stdout, "quit stops program", r.stdout)
        # End of input detaches and runs to completion.
        r = session(loop_src, "break 9\nrun\n")
        expect(r.returncode == 0, "eof exit code", r.returncode)
        expect("end of input, running to completion" in r.stdout,
               "eof message", r.stdout)
        expect(r.stdout.rstrip().endswith("6"), "eof completes",
               r.stdout)
        # Program arguments pass through after --.
        src = ("import os\n"
               "\n"
               "start\n"
               "  out os.args()[0]\n"
               "end\n")
        r = session(src, "run\n", extra_args=("--", "hello-arg"))
        expect("hello-arg" in r.stdout, "program args", r.stdout)

    def build_debug_info():
        with tempfile.TemporaryDirectory(prefix="born-dbginfo-") as td:
            root = Path(td)
            (root / "main.born").write_text(loop_src)
            exe = root / ("main-dbg" + EXE_SUFFIX)
            r = subprocess.run(
                [str(born), "build", "main.born", "--debug",
                 "-o", str(exe), "--target", HOST_TARGET],
                capture_output=True, text=True, timeout=60, cwd=td)
            expect(r.returncode == 0, "debug build", r.stdout + r.stderr)
            info_path = Path(str(exe) + ".bdbg")
            expect(info_path.exists(), ".bdbg written")
            info = json.loads(info_path.read_text())
            expect(info["format"] == "born-debug-info", "format", info)
            expect(info["version"] == 1, "version", info)
            sites = info["sites"]
            expect(any(s["line"] == 9 and s["function"] == "start"
                       and any(v["name"] == "total"
                               and v["scope"] == "local"
                               and v["location"].startswith(
                                   "frame snapshot")
                               for v in s["vars"])
                       for s in sites),
                   "line table with variable locations", sites)
            expect(any(f["name"] == "add" for f in info["functions"]),
                   "functions table", info["functions"])
            # The debug executable stops at entry and honors
            # BORN_DEBUG_BREAKS when run directly.
            env = dict(os.environ)
            env["BORN_DEBUG_BREAKS"] = "9"
            r = subprocess.run(
                [str(exe)], input="run\nprint i\ncontinue\n"
                "continue\ncontinue\n",
                capture_output=True, text=True, timeout=60, cwd=td,
                env=env)
            expect(r.returncode == 0, "debug exe exit", r.returncode)
            expect("i = 1" in r.stdout, "env breakpoint", r.stdout)
            # A release build writes no .bdbg and runs clean.
            rel = root / ("main-rel" + EXE_SUFFIX)
            r = subprocess.run(
                [str(born), "build", "main.born", "-o", str(rel),
                 "--target", HOST_TARGET],
                capture_output=True, text=True, timeout=60, cwd=td)
            expect(r.returncode == 0, "release build",
                   r.stdout + r.stderr)
            expect(not Path(str(rel) + ".bdbg").exists(),
                   "no .bdbg for release")
            r = subprocess.run([str(rel)], capture_output=True,
                               text=True, timeout=30, cwd=td)
            expect(r.stdout == "6\n", "release output", r.stdout)
            # --debug with the wasm target is a clean error.
            r = subprocess.run(
                [str(born), "build", "main.born", "--debug",
                 "--target", "wasm", "-o", str(root / "main.wasm")],
                capture_output=True, text=True, timeout=60, cwd=td)
            expect(r.returncode != 0, "wasm debug rejected")
            expect("--debug is not supported" in r.stdout + r.stderr,
                   "wasm debug message", r.stdout + r.stderr)

    def values_and_globals():
        src = ("import fs\n"
               "\n"
               "type Player\n"
               "  name str\n"
               "  hp int\n"
               "end\n"
               "\n"
               "var score = 10\n"
               "fix LIMIT = 100\n"
               "\n"
               "start\n"
               "  var hero = Player { name: \"Xay\", hp: 50 }\n"
               "  var items = [3, 1, 4]\n"
               "  var bag map str int = map()\n"
               "  bag[\"gold\"] = 7\n"
               "  var ratio = 1.5\n"
               "  var text = fs.read(\"missing-xyz.txt\")\n"
               "  out \"err=[{lastError()}]\"\n"
               "  out hero.hp + items[2] + bag[\"gold\"]\n"
               "end\n")
        r = session(src,
                    "break 18\n"
                    "run\n"
                    "print hero\n"
                    "print items\n"
                    "print bag\n"
                    "print ratio * 2\n"
                    "print hero.hp + score\n"
                    "print len(items)\n"
                    "globals\n"
                    "continue\n")
        out = r.stdout
        expect(r.returncode == 0, "exit code", r.returncode)
        for needle in ('hero = Player { name: "Xay", hp: 50 }',
                       "items = [3, 1, 4]",
                       'bag = {"gold": 7}',
                       "ratio * 2 = 3",
                       "hero.hp + score = 60",
                       "len(items) = 3",
                       "score (int) = 10",
                       "LIMIT (int) = 100",
                       # Instrumentation must not clear lastError.
                       "err=[fs.read: cannot open "
                       "'missing-xyz.txt']"):
            expect(needle in out, "transcript has " + needle, out)

    def threads_main():
        src = ("import thread\n"
               "\n"
               "fun worker(n int) int\n"
               "  var total = 0\n"
               "  for i in 1..=n\n"
               "    total += i\n"
               "  end\n"
               "  ret total\n"
               "end\n"
               "\n"
               "start\n"
               "  var t = thread.spawn(worker, 100)\n"
               "  var result = thread.join(t)\n"
               "  out result\n"
               "end\n")
        r = session(src, "break 14\nrun\nprint result\ncontinue\n")
        expect(r.returncode == 0, "exit code", r.returncode)
        expect("result = 5050" in r.stdout, "thread result",
               r.stdout)
        expect(r.stdout.rstrip().endswith("5050"),
               "program output", r.stdout)

    def cli_errors():
        r = session(loop_src, "quit\n",
                    extra_args=("--break", "99"))
        expect(r.returncode != 0, "bad --break rejected")
        expect("no statement at '99'" in r.stdout + r.stderr,
               "bad --break message", r.stdout + r.stderr)
        r = session(loop_src,
                    "break 99\n"
                    "break nowhere.born:3\n"
                    "frobnicate\n"
                    "print nosuchvar\n"
                    "print 1 / 0\n"
                    "delete 42\n"
                    "quit\n")
        out = r.stdout
        expect(r.returncode == 0, "exit code", r.returncode)
        for needle in ("no statement at '99'",
                       "no statement at 'nowhere.born:3'",
                       "unknown command 'frobnicate'",
                       "no variable named 'nosuchvar'",
                       "error: division by zero",
                       "no breakpoint 42"):
            expect(needle in out, "transcript has " + needle, out)

    record("debug/breakpoint-step-print", breakpoint_step_print)
    record("debug/conditional-and-function-break",
           conditional_and_function_break)
    record("debug/runtime-error", runtime_error)
    record("debug/quit-and-eof", quit_and_eof)
    record("debug/build-debug-info", build_debug_info)
    record("debug/values-and-globals", values_and_globals)
    record("debug/threads-main", threads_main)
    record("debug/cli-errors", cli_errors)
    return results



class SkipLibrary(Exception):
    pass


def run_library_tests(born):
    """Library pack (3.2.0) interop: Python zipfile <-> Born zip,
    db persistence across two separate program runs, and ffi
    calls into a C shared library built by the runner."""
    import zipfile
    results = []

    def record(name, fn):
        try:
            fn()
            results.append(("PASS", name, ""))
        except Exception as exc:
            results.append(("FAIL", name, str(exc)))

    def build_run(tmp, name, source):
        src = tmp / (name + ".born")
        src.write_text(source)
        prog = tmp / (name + EXE_SUFFIX)
        build = subprocess.run(
            [str(born), "build", str(src), "-o", str(prog),
             "--target", HOST_TARGET],
            capture_output=True, text=True, timeout=BUILD_TIMEOUT)
        if build.returncode != 0:
            raise AssertionError("build failed: " + build.stdout
                                 + build.stderr)
        run = subprocess.run([str(prog)], capture_output=True,
                             text=True, timeout=RUN_TIMEOUT, cwd=tmp)
        if run.returncode != 0:
            raise AssertionError("run failed: " + run.stdout
                                 + run.stderr)
        return run.stdout

    def zip_interop():
        with tempfile.TemporaryDirectory(prefix="born-lib-") as td:
            tmp = Path(td)
            big = "abcd" * 5000
            with zipfile.ZipFile(tmp / "py.zip", "w",
                                 zipfile.ZIP_DEFLATED) as z:
                z.writestr("big.txt", big)
                z.writestr("bin.dat", bytes(range(256)) * 4)
            with zipfile.ZipFile(tmp / "py-store.zip", "w",
                                 zipfile.ZIP_STORED) as z:
                z.writestr("s.txt", "stored data")
            out = build_run(tmp, "zipread", (
                "import zip\nimport str\n\nstart\n"
                "  out zip.read(\"py.zip\", \"big.txt\")"
                " == str.repeat(\"abcd\", 5000)\n"
                "  out len(zip.read(\"py.zip\", \"bin.dat\"))\n"
                "  out zip.read(\"py-store.zip\", \"s.txt\")\n"
                "  out zip.write(\"born.zip\","
                " [\"a.txt\", \"dir/b.txt\"],"
                " [\"hello hello hello\", str.repeat(\"xy\", 3000)])\n"
                "end\n"))
            assert out == "true\n1024\nstored data\ntrue\n", repr(out)
            with zipfile.ZipFile(tmp / "born.zip") as z:
                assert z.testzip() is None
                assert z.namelist() == ["a.txt", "dir/b.txt"]
                assert z.read("a.txt") == b"hello hello hello"
                assert z.read("dir/b.txt") == b"xy" * 3000
                methods = {i.compress_type for i in z.infolist()}
                assert methods == {zipfile.ZIP_DEFLATED}, methods

    def db_persistence():
        with tempfile.TemporaryDirectory(prefix="born-lib-") as td:
            tmp = Path(td)
            out = build_run(tmp, "dbwrite", (
                "import db\n\nstart\n"
                "  var d = db.open(\"app.db\")\n"
                "  out db.put(d, \"users\", \"xay\", \"admin\")\n"
                "  db.close(d)\nend\n"))
            assert out == "true\n", repr(out)
            out = build_run(tmp, "dbread", (
                "import db\n\nstart\n"
                "  var d = db.open(\"app.db\")\n"
                "  out db.get(d, \"users\", \"xay\")\n"
                "  db.close(d)\nend\n"))
            assert out == "admin\n", repr(out)
            # A truncated file is a clear error, not a guess.
            data = (tmp / "app.db").read_bytes()
            (tmp / "app.db").write_bytes(data[:len(data) - 3])
            out = build_run(tmp, "dbcorrupt", (
                "import db\n\nstart\n"
                "  try\n    out db.open(\"app.db\")\n"
                "  else err\n    out err\n  end\nend\n"))
            assert "corrupt database file" in out, repr(out)

    def ffi_native():
        # Compile a tiny C shared library and call it from Born.
        # Skips (by raising SkipTest-style message handled below as
        # a pass-with-note is wrong; instead record SKIP) when no
        # C compiler is available.
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        if os.name == "nt":
            cc = shutil.which("gcc") or shutil.which("clang")
        if not cc:
            raise SkipLibrary("no C compiler available for the ffi fixture")
        with tempfile.TemporaryDirectory(prefix="born-lib-") as td:
            tmp = Path(td)
            (tmp / "fixture.c").write_text(
                "#include <string.h>\n"
                "static int counter = 0;\n"
                "long born_add(long a, long b) { return a + b; }\n"
                "long born_sum8(long a,long b,long c,long d,"
                "long e,long f,long g,long h)"
                "{ return a+b+c+d+e+f+g+h; }\n"
                "const char* born_greet(const char* name) {"
                " static char buf[128]; strcpy(buf, \"hello \");"
                " strcat(buf, name); return buf; }\n"
                "const char* born_null(void) { return 0; }\n"
                "void born_bump(long n) { counter += (int)n; }\n"
                "long born_counter(void) { return counter; }\n"
                "double born_mix(double a, double b)"
                " { return a * b + 0.5; }\n")
            lib_name = "fixture.dll" if os.name == "nt" else "libfixture.so"
            cmd = [cc, "-shared", "-fPIC", "-o", str(tmp / lib_name),
                   str(tmp / "fixture.c")]
            if os.name == "nt":
                cmd = [cc, "-shared", "-o", str(tmp / lib_name),
                       str(tmp / "fixture.c")]
            build = subprocess.run(cmd, capture_output=True, text=True,
                                   timeout=BUILD_TIMEOUT)
            if build.returncode != 0:
                raise SkipLibrary("C compiler could not build the ffi "
                                  "fixture: " + build.stderr[:200])
            out = build_run(tmp, "fficall", (
                "import ffi\n\nstart\n"
                "  var lib = ffi.load(\"./" + lib_name + "\")\n"
                "  out ffi.has(lib, \"born_add\")\n"
                "  out ffi.has(lib, \"born_nope\")\n"
                "  out ffi.callInt(lib, \"born_add\", [40, 2])\n"
                "  out ffi.callInt(lib, \"born_sum8\","
                " [1, 2, 3, 4, 5, 6, 7, 8])\n"
                "  var name = ffi.cstr(\"Xay\")\n"
                "  out ffi.callStr(lib, \"born_greet\", [name])\n"
                "  out ffi.readCstr(name)\n"
                "  out ffi.freeCstr(name)\n"
                "  out ffi.callVoid(lib, \"born_bump\", [5])\n"
                "  out ffi.callInt(lib, \"born_counter\", [])\n"
                "  out ffi.callFloat(lib, \"born_mix\", [2.0, 3.0])\n"
                "  try\n    out ffi.callStr(lib, \"born_null\", [])\n"
                "  else err\n    out err\n  end\n"
                "  try\n    out ffi.callInt(lib, \"born_nope\", [])\n"
                "  else err\n    out \"missing symbol caught\"\n  end\n"
                "  try\n    out ffi.load(\"./missing-lib.so\")\n"
                "  else err\n    out \"missing library caught\"\n  end\n"
                "  out ffi.close(lib)\n"
                "  try\n    out ffi.callInt(lib, \"born_add\", [1, 2])\n"
                "  else err\n    out err\n  end\n"
                "end\n"))
            assert out == (
                "true\nfalse\n42\n36\nhello Xay\nXay\ntrue\n"
                "true\n5\n6.5\n"
                "ffi.callStr: function returned a null pointer\n"
                "missing symbol caught\nmissing library caught\n"
                "true\n"
                "ffi.callInt: invalid or closed library handle\n"), repr(out)

    record("library/zip-python-interop", zip_interop)
    record("library/db-persistence", db_persistence)
    try:
        ffi_native()
        results.append(("PASS", "library/ffi-native", ""))
    except SkipLibrary as exc:
        results.append(("SKIP", "library/ffi-native", str(exc)))
    except Exception as exc:
        results.append(("FAIL", "library/ffi-native", str(exc)))
    return results

def main():
    parser = argparse.ArgumentParser(description="Run the Born test suite.")
    parser.add_argument("--born", default=None,
                        help="path to the born compiler "
                             "(default: ../born next to this script, "
                             "or $BORN)")
    parser.add_argument("filter", nargs="?", default="",
                        help="only run tests whose name contains this text")
    args = parser.parse_args()

    tests_dir = Path(__file__).resolve().parent
    if args.born:
        born = Path(args.born).resolve()
    elif os.environ.get("BORN"):
        born = Path(os.environ["BORN"]).resolve()
    else:
        born = tests_dir.parent / ("born" + EXE_SUFFIX)
    if not born.exists():
        print(f"error: compiler not found at {born}")
        print("build it first: ./build.sh (Linux) or build.bat (Windows)")
        return 2

    cases = sorted((tests_dir / "cases").glob("*.born"))
    errors = sorted((tests_dir / "errors").glob("*.born"))
    if args.filter:
        cases = [p for p in cases if args.filter in p.name]
        errors = [p for p in errors if args.filter in p.name]
    if not cases and not errors and not any(
            word in args.filter
            for word in ("package", "registry", "tooling", "fmt",
                         "json", "lsp", "server", "debug", "library")):
        print("no tests matched")
        return 2

    server, net_usable = start_net_server()
    tls_server, tls_usable = start_tls_server()
    passed = failed = skipped = 0
    try:
        for source_path in cases:
            status, detail = run_case(born, source_path, net_usable,
                                      tls_usable)
            print(f"{status} cases/{source_path.name}")
            if detail:
                for line in detail.splitlines():
                    print(f"     {line}")
            passed += status == "PASS"
            failed += status == "FAIL"
            skipped += status == "SKIP"
        for source_path in errors:
            status, detail = run_error_case(born, source_path)
            print(f"{status} errors/{source_path.name}")
            if detail:
                for line in detail.splitlines():
                    print(f"     {line}")
            passed += status == "PASS"
            failed += status == "FAIL"
            skipped += status == "SKIP"
        if not args.filter or "server" in args.filter:
            for status, name, detail in run_server_tests(born):
                print(f"{status} {name}")
                if detail:
                    for line in detail.splitlines():
                        print(f"     {line}")
                passed += status == "PASS"
                failed += status == "FAIL"
                skipped += status == "SKIP"
        if not args.filter or "package" in args.filter \
                or "registry" in args.filter:
            for status, name, detail in run_package_tests(born):
                print(f"{status} {name}")
                if detail:
                    for line in detail.splitlines():
                        print(f"     {line}")
                passed += status == "PASS"
                failed += status == "FAIL"
                skipped += status == "SKIP"
        if not args.filter or "tooling" in args.filter or "fmt" in args.filter \
                or "json" in args.filter:
            for status, name, detail in run_tooling_tests(born):
                print(f"{status} {name}")
                if detail:
                    for line in detail.splitlines():
                        print(f"     {line}")
                passed += status == "PASS"
                failed += status == "FAIL"
                skipped += status == "SKIP"
        if not args.filter or "library" in args.filter:
            for status, name, detail in run_library_tests(born):
                print(f"{status} {name}")
                if detail:
                    for line in detail.splitlines():
                        print(f"     {line}")
                passed += status == "PASS"
                failed += status == "FAIL"
                skipped += status == "SKIP"
        if not args.filter or "debug" in args.filter:
            for status, name, detail in run_debug_tests(born):
                print(f"{status} {name}")
                if detail:
                    for line in detail.splitlines():
                        print(f"     {line}")
                passed += status == "PASS"
                failed += status == "FAIL"
                skipped += status == "SKIP"
        if not args.filter or "lsp" in args.filter or \
                "tooling" in args.filter:
            for status, name, detail in run_lsp_tests(born):
                print(f"{status} {name}")
                if detail:
                    for line in detail.splitlines():
                        print(f"     {line}")
                passed += status == "PASS"
                failed += status == "FAIL"
                skipped += status == "SKIP"
    finally:
        if server is not None:
            server.shutdown()
            server.server_close()
        if tls_server is not None:
            tls_server.shutdown()
            tls_server.server_close()

    total = passed + failed + skipped
    print(f"\n{passed} passed, {failed} failed, {skipped} skipped "
          f"({total} tests)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
