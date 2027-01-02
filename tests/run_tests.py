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
    env = None
    if str(TLS_PORT) in source_text:
        if not tls_usable:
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


def run_package_tests(born):
    """Package manager tests: path deps, git deps, lock hashes,
    offline reuse, manifest errors. Each returns (status, name,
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
        # Manifest errors are clear, not crashes.
        write(root / "bad" / "born.toml",
              '[package]\nname = "Bad Name"\n')
        write(root / "bad" / "main.born", "start\n  out 1\nend\n")
        r = run([born, "install"], root / "bad", env)
        ok = r.returncode != 0 and "born.toml" in (r.stdout + r.stderr)
        results.append(("PASS" if ok else "FAIL",
                        "packages/manifest-error",
                        "" if ok else r.stdout + r.stderr))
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
    if not cases and not errors:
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
        if not args.filter or "package" in args.filter:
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
