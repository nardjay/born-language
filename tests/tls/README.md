# Test TLS certificate

These files exist only so `tests/run_tests.py` can start local
HTTPS servers and verify that Born accepts a trusted certificate,
rejects an untrusted one, and serves HTTPS itself
(`server.listenTls`) over IPv4 and IPv6 loopback.

- `ca.pem` is a self-signed test CA certificate. Its private key
  is not included.
- `server.pem` and `server.key` are the local test server's
  certificate and key. The certificate is for `localhost` with
  subject alternative names `DNS:localhost`, `IP:127.0.0.1`, and
  `IP:::1`. The key is intentionally public test material for this
  repository's localhost test server only.

Do not trust or install this CA outside the test run, and do not use
these files for any real server or production purpose.

Regenerate (the CA key is used once and then deleted):

```sh
openssl req -x509 -newkey rsa:2048 -nodes -keyout ca.key \
  -out ca.pem -days 3650 -subj "/CN=Born Test CA (test only)" \
  -addext "basicConstraints=critical,CA:TRUE"
openssl req -newkey rsa:2048 -nodes -keyout server.key \
  -out server.csr -subj "/CN=localhost"
openssl x509 -req -in server.csr -CA ca.pem -CAkey ca.key \
  -CAcreateserial -out server.pem -days 3650 \
  -extfile <(printf 'subjectAltName=DNS:localhost,IP:127.0.0.1,IP:::1\n')
rm ca.key server.csr ca.srl
openssl verify -CAfile ca.pem server.pem
```
