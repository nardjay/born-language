# Test TLS certificate

These files exist only so `tests/run_tests.py` can start a local
HTTPS server and verify that Born accepts a trusted certificate and
rejects an untrusted one.

- `ca.pem` is a self-signed test CA certificate for `localhost` and
  `127.0.0.1` tests. Its private key is not included.
- `server.pem` and `server.key` are the local test server's
  certificate and key. The key is intentionally public test material
  for this repository's localhost test server only.

Do not trust or install this CA outside the test run, and do not use
these files for any real server or production purpose.
