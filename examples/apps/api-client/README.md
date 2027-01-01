# api-client — a sample app written in Born

A small real-world console app: current weather, exchange rates,
and a generic JSON GET, using Born's `net`, `json`, `str`, and
`os` modules with `try/else` error handling. One `.born` file,
compiles to a single native executable, no dependencies to install
(on Linux, programs using `net` link the system `libssl.so.3`;
on Windows they use the OS `ws2_32.dll`/`winhttp.dll`).

## Commands

```text
api-client weather [city]         current weather (default manila)
api-client fx [FROM] [TO] [AMT]   exchange rate (default USD PHP 1)
api-client get <url>              GET a URL, pretty-print JSON
api-client help                   help
```

Cities: `manila cebu davao baguio iloilo cagayan tokyo singapore`.

Endpoints (no API key, no custom headers):

- weather: `https://api.open-meteo.com/v1/forecast` (Open-Meteo)
- fx: `https://open.er-api.com/v6/latest/<FROM>` (open.er-api.com)

For testing against a local server, `API_CLIENT_WEATHER_BASE` and
`API_CLIENT_FX_BASE` override the base URL, e.g.
`API_CLIENT_WEATHER_BASE=http://127.0.0.1:8080`.

## Build

With the self-hosted (Born-written) compiler or the C++ bootstrap —
both produce the same app:

```sh
# Linux
born build examples/apps/api-client/main.born -o api-client
./api-client weather
./api-client fx USD PHP 100

# Windows (cross-build from Linux, or build on Windows)
born build examples/apps/api-client/main.born -o api-client.exe --target windows
api-client.exe weather cebu
```

## Example output

```text
$ api-client weather
Manila weather (2027-01-01T19:50)
  29.4 C, rain
  humidity 71%, wind 12.3 km/h

$ api-client fx USD PHP 100
100 USD = 5825 PHP
  rate: 1 USD = 58.25 PHP
  updated: Fri, 01 Jan 2027 00:00:01 +0000

$ api-client get https://example.com/data.json
received 57 bytes          (stderr)
{
  "hello": "world"
}
```

Errors are clear and exit nonzero, never crash or stay silent:

```text
$ api-client weather nowhere
unknown city: nowhere      (stderr, exit 2)

$ api-client weather       (network down)
weather failed: net: cannot connect to 'api.open-meteo.com'   (exit 1)
```

## Honest limits

- Born's `net` has no custom headers, cookies, or redirect
  following, and is IPv4-only; endpoints were picked to need none
  of those. HTTPS certificate verification is always on.
- Verified against a local HTTP/HTTPS test server with fixture
  JSON (success and failure paths, Linux and Windows under Wine).
  The build VM blocks outbound connections, so the real public
  endpoints are **not yet verified from here** — first run on a
  real PC with internet is the proof.
- Weather cities are a fixed preset list (no geocoding lookup).
