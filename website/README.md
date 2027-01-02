# Born website

The official Born language website: home, tutorial, language spec,
examples, playground, download/build instructions, limitations and
changelog.

Static site, no framework and no dependencies. Pages are generated
from the markdown docs in the repository root (`TUTORIAL.md`,
`SPEC.md`, `LIMITATIONS.md`, `CHANGELOG.md`, `docs/STDLIB.md`,
`docs/FAQ.md`) plus the real programs
in `examples/`, so the site stays in sync with the docs. The
hand-written copy in `build.py` (home, download, FAQ) states the
current release (3.3.0, including sockets, streams, exact
big/dec arithmetic, direct URL imports, the library pack and FFI, and
the Android ARM64 target with
its minimal Java host shell, device-tested on an OPPO A18);
keep it in sync with the markdown docs in the same change.

The playground runs the real Born compiler in the browser:
`website/born.wasm` is the Born compiler compiled to WebAssembly
(`--target wasm`), copied to `dist/born.wasm` by the build when
present and downloaded lazily on the first Run. The JavaScript in
the generated `dist/playground.js` is host glue only (the same
`env` import surface as `tools/wasm-host.mjs`); it also loads under
Node via `module.exports`, so the browser compile-and-run path can
be tested headlessly against `born.wasm`.

## Build

```sh
python3 website/build.py    # writes website/dist/
```

Edit the markdown docs, re-run the build, redeploy `website/dist/`.
Dark mode only, mobile-first, no ads, no tracking.
