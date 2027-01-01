#!/usr/bin/env python3
"""Born test runner.

Usage:
    python3 tests/run_tests.py [--born PATH] [FILTER]

Compiles every test program with the Born compiler (Linux target) and
runs it in a fresh temporary working directory, so file tests never
touch the repository and never see each other's files.

Positive cases live in tests/cases/:
    NAME.born    the program
    NAME.out     expected stdout, compared exactly (default: empty)
    NAME.stdin   text fed to standard input (default: empty)
    NAME.exit    expected exit code (default: 0)
    NAME.err     substring expected in stderr (for runtime errors)

Error cases live in tests/errors/:
    NAME.born    a program the compiler must reject
    NAME.err     substring expected in the compiler's stderr
    The build must fail with a nonzero exit code.

Net tests talk to a local HTTP server this runner starts itself on
127.0.0.1:18791 (GET / answers "hello from server", POST /echo
answers "echo:" plus the request body). If that port is already in
use, the runner checks whether the service already there answers the
same way; if it does not, the net tests are skipped with a warning
instead of failing.

Prints PASS/FAIL (or SKIP) per test and a summary. Exits nonzero if
any test fails.
"""

import argparse
import os
import subprocess
import sys
import tempfile
import threading
import urllib.request
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

NET_PORT = 18791
NET_BODY = b"hello from server"
BUILD_TIMEOUT = 30
RUN_TIMEOUT = 10


class NetHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        self._reply(NET_BODY)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        data = self.rfile.read(length)
        self._reply(b"echo:" + data)

    def _reply(self, body):
        self.send_response(200)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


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


def run_case(born, source_path, net_usable):
    """Run one positive case. Return (status, detail) where status is
    'PASS', 'FAIL', or 'SKIP'."""
    stem = source_path.with_suffix("")
    source_text = source_path.read_text(encoding="utf-8")
    if not net_usable and str(NET_PORT) in source_text:
        return "SKIP", f"net test server unavailable on port {NET_PORT}"

    expected_out = read_optional(stem.with_suffix(".out")) or ""
    stdin_text = read_optional(stem.with_suffix(".stdin")) or ""
    exit_text = read_optional(stem.with_suffix(".exit"))
    expected_exit = int(exit_text.strip()) if exit_text else 0
    expected_err = read_optional(stem.with_suffix(".err"))
    if expected_err is not None:
        expected_err = expected_err.rstrip("\n")

    with tempfile.TemporaryDirectory(prefix="born-test-") as tmp:
        tmp_path = Path(tmp)
        program = tmp_path / "program"
        workdir = tmp_path / "cwd"
        workdir.mkdir()
        try:
            build = subprocess.run(
                [str(born), "build", str(source_path), "-o", str(program),
                 "--target", "linux"],
                capture_output=True, text=True, timeout=BUILD_TIMEOUT,
            )
        except subprocess.TimeoutExpired:
            return "FAIL", f"compiler timed out after {BUILD_TIMEOUT}s"
        if build.returncode != 0:
            return "FAIL", (f"build failed with {describe_exit(build.returncode)}"
                            f"\n{build.stdout}{build.stderr}".rstrip())
        try:
            run = subprocess.run(
                [str(program)],
                input=stdin_text, capture_output=True, text=True,
                timeout=RUN_TIMEOUT, cwd=workdir,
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
        program = Path(tmp) / "program"
        try:
            build = subprocess.run(
                [str(born), "build", str(source_path), "-o", str(program),
                 "--target", "linux"],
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
        born = tests_dir.parent / "born"
    if not born.exists():
        print(f"error: compiler not found at {born}")
        print("build it first: g++ -O2 -std=c++17 -o born src/born.cpp")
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
    passed = failed = skipped = 0
    try:
        for source_path in cases:
            status, detail = run_case(born, source_path, net_usable)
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
    finally:
        if server is not None:
            server.shutdown()
            server.server_close()

    total = passed + failed + skipped
    print(f"\n{passed} passed, {failed} failed, {skipped} skipped "
          f"({total} tests)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
