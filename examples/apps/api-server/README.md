# Born API Server

Sample concurrent JSON API for the `thread` and `server` modules
(Born 2.6.0): one OS thread per client, a mutex-guarded shared
counter, keep-alive connections, and JSON responses.

```sh
born build main.born -o api-server        # Linux, fully static
./api-server                              # port 8080
./api-server 9000                         # custom port

born build main.born --target windows -o api-server.exe
api-server.exe
```

Endpoints:

| Request | Response |
| --- | --- |
| `GET /` | `{"service":"born-api","version":"2.6.0"}` |
| `GET /api/count` | `{"count":N}` — increments atomically on every call |
| `POST /api/echo` | `{"echo":"<request body, JSON-escaped>"}` |
| anything else | `404 {"error":"not found"}` |

Try it:

```sh
curl http://127.0.0.1:8080/
curl http://127.0.0.1:8080/api/count
curl -X POST -d 'hello' http://127.0.0.1:8080/api/echo
```

Notes:

- Plain HTTP only, bound to `0.0.0.0` (all interfaces). There is no
  HTTPS server yet; put a TLS-terminating proxy in front for public
  use.
- Worker threads are not joined — the process serves until killed,
  and `start` returning (or Ctrl+C) exits even with live threads.
- Header blocks are capped at 16 KiB and bodies at 1 MiB; see
  SPEC.md, "Threads and the HTTP server", for the exact rules.
