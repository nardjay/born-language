# Born website

The official Born language website: home, tutorial, language spec,
examples, download/build instructions, limitations and changelog.

Static site, no framework and no dependencies. Pages are generated
from the markdown docs in the repository root (`TUTORIAL.md`,
`SPEC.md`, `LIMITATIONS.md`, `CHANGELOG.md`) plus the real programs
in `examples/`, so the site stays in sync with the docs.

## Build

```sh
python3 website/build.py    # writes website/dist/
```

Edit the markdown docs, re-run the build, redeploy `website/dist/`.
Dark mode only, mobile-first, no ads, no tracking.
