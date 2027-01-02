# Born HTTPS Server

Sample concurrent JSON API over TLS for the `thread` and `server`
modules (Born 2.10.0): one OS thread per client, a mutex-guarded
shared counter, keep-alive connections, and JSON responses. It is
the plain-HTTP `examples/apps/api-server/` with one change:
`server.listenTls(port, certFile, keyFile)` instead of
`server.listen(port)`. Everything after that — `server.accept`,
`server.next`, `server.method`/`path`/`body`/`header`,
`server.respond`, `server.closeClient` — is the same API.

TLS is the operating system's stack: OpenSSL (`libssl.so.3`) on
Linux, SChannel on Windows. TLS 1.2 or newer, strong ciphers by
default, ALPN `http/1.1` only (no HTTP/2). The listener binds
dual-stack IPv6+IPv4, so both `https://127.0.0.1:8443/` and
`https://[::1]:8443/` work.

## 1. Make a self-signed certificate (local testing only)

```sh
openssl req -x509 -newkey rsa:2048 -nodes \
  -keyout key.pem -out cert.pem -days 365 \
  -subj "/CN=localhost" \
  -addext "subjectAltName=DNS:localhost,IP:127.0.0.1,IP:::1"
```

On Windows the same `openssl` command works if OpenSSL is
installed. PowerShell's `New-SelfSignedCertificate` exports a
`.pfx`, not the PEM files Born reads, so use OpenSSL (or convert
the PFX to PEM) there too.

A self-signed certificate is for local development only: browsers
and `curl` will warn because no trusted CA signed it. That warning
is correct. Born's own HTTPS client (`net.get`) always verifies
certificates and has no switch to disable that, so it will refuse
a self-signed server unless the certificate is trusted by the OS
store (Windows) or `SSL_CERT_FILE` points at it (Linux).

## 2. Build and run

```sh
born build main.born -o https-server     # Linux
./https-server                           # port 8443, cert.pem, key.pem
./https-server 9443 cert.pem key.pem     # custom port and files

born build main.born --target windows -o https-server.exe
https-server.exe
```

## 3. Try it

```sh
curl -k https://127.0.0.1:8443/
curl -k https://[::1]:8443/api/count
curl -k -X POST -d 'hello' https://localhost:8443/api/echo
```

`-k` tells curl to accept the self-signed certificate for this
local test. Do not use `-k` against real servers.

Endpoints:

| Request | Response |
| --- | --- |
| `GET /` | `{"service":"born-https","version":"2.10.0"}` |
| `GET /api/count` | `{"count":N}` — increments atomically on every call |
| `POST /api/echo` | `{"echo":"<request body, JSON-escaped>"}` |
| anything else | `404 {"error":"not found"}` |

## Production certificates

- Use a certificate from a real CA (for example Let's Encrypt).
  The cert file is PEM, leaf certificate first, then any
  intermediates. The key file is an unencrypted PEM private key
  (RSA 2048+ or EC P-256/P-384/P-521); encrypted keys are
  rejected with a clear error, never a password prompt.
- Protect the key file: only the server user should read it
  (`chmod 600 key.pem` on Linux).
- Restart the server to reload after renewal; there is no hot
  reload, no SNI-based multi-certificate hosting, and no client
  certificates (mTLS) in this version.
- A bad cert/key path, invalid PEM, or a cert/key mismatch fails
  at `server.listenTls` with a catchable error naming the file.
- Header blocks are capped at 16 KiB and bodies at 1 MiB, the TLS
  handshake has a 10-second deadline, and one request must arrive
  within 30 seconds; see SPEC.md section 10.12 for the exact
  rules.
