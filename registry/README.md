# Born package registry

This folder holds the default Born package registry index,
[`index.json`](index.json). It is one JSON file — there is no
registry server, account, or upload API. `born add mathx` and
`born search math` fetch this file over HTTPS from

```text
https://raw.githubusercontent.com/nardjay/born-language/main/registry/index.json
```

resolve the name to a git repository and tag, and then write an
ordinary git dependency into your `born.toml`. From there
everything is the existing package system: `born.lock` pins the
commit and a SHA-256 hash of the package files, builds verify
the lock, and installed packages build offline from the cache
(`$BORN_CACHE`, else `~/.born/cache`) with no registry contact.

The two seed entries, `mathx` and `textx`, are sample entries:
they point at the example packages in `examples/packages/` in
this repository (through the `subdir` field) at the `v3.0.0`
tag, with the lock hash of those folders pinned in the index.
They become installable from the default registry once this
release is pushed and tagged; until then they show the format.

## Using a different registry

Anyone can host an index — a company, a class, a mirror — as a
single JSON file on any HTTPS host, or as a local file. Point
Born at it per project:

```toml
[registry]
url = "https://example.com/born/index.json"
```

or per machine / CI run with the environment (the environment
wins over `born.toml`):

```sh
BORN_REGISTRY=https://example.com/born/index.json born add mathx
BORN_REGISTRY=file:///path/to/index.json born search math
```

Registry URLs must be `https://` (fetched with `curl` or
`wget`, TLS always verified), `file://` for a local index, or
`http://127.0.0.1/...` / `http://localhost/...` for local
development only. Plain `http://` to any other host is
rejected before fetching.

## Publishing a package

1. Put the package in a git repository: a folder with
   `born.toml` (`[package] name`, `version`, `main`) and its
   `.born` files. The package name in `born.toml` must match
   the registry name.
2. Tag the release in git, for example `v1.0.0`. Tags are the
   version anchor: never move or reuse a published tag.
3. Add an entry to the index by pull request to this
   repository (or to your own registry's index):

   ```json
   {
     "version": 1,
     "packages": {
       "mathx": {
         "description": "Small math helpers",
         "versions": {
           "1.0.0": {
             "git": "https://github.com/user/mathx",
             "tag": "v1.0.0",
             "sha256": "<64 hex digits, optional but recommended>"
           },
           "1.1.0": {
             "git": "https://github.com/user/mathx",
             "tag": "v1.1.0"
           }
         }
       }
     }
   }
   ```

   Fields per version: `git` (required), `tag` or `rev` (at
   most one; the default is the tag `v<version>`), `subdir`
   (the package folder inside a monorepo), `sha256` (the
   `born.lock` hash of the package files — install the package
   once with `born add <git-url>@<tag>` and copy the `sha256`
   from `born.lock`), and `description` (also allowed once per
   package). Unknown fields are rejected, so typos fail loudly
   instead of silently changing meaning.

A registry entry is a pointer, not a copy: the code stays in
your repository, under your license. Removing an entry stops
new `born add` resolutions; projects that already added the
package keep building from their `born.toml` + `born.lock` +
cache, because the dependency itself is a plain git URL.

## Name and version rules

- Package names are `[a-z][a-z0-9_]*` (lowercase letters,
  digits, underscores, starting with a letter) — a name is
  always a valid import alias. Names colliding with a Born
  standard library module (`fs`, `net`, `json`, ...) or a
  keyword are rejected by the index parser.
- First come, first served within one index: a name belongs to
  the entry that claimed it. The index parser rejects
  duplicate names, and `born add` refuses to replace an
  existing dependency that came from a different source, so a
  registry entry can never silently swap a project's package.
- Versions are semantic versions, `MAJOR.MINOR.PATCH` with
  optional `-prerelease` and `+build`. `born add mathx` picks
  the highest version by semantic-version precedence (a
  prerelease ranks below its release); `born add mathx@1.0.0`
  picks exactly that one. Within a major version, keep the
  package's public `pub` API compatible; breaking changes bump
  the major version.
- One name resolves to one source per project: transitive
  dependencies are flat, and two packages asking for the same
  name from different sources or refs is a conflict error, as
  before.

## Security model

- The index is untrusted input. It is size-capped (4 MiB),
  strictly parsed (duplicate keys, unknown fields, invalid
  names/versions/URLs/refs are errors), and it can only name
  a git URL, a ref, an optional subfolder, and an optional
  hash. It cannot name a local path or a command.
- Installing never runs package code — unchanged from git/path
  dependencies. The only external programs are `git` and
  `curl`/`wget` for the index fetch, always with argument
  lists, never a shell, with validated URLs.
- Trust is pinned at add time: `born add` writes the git URL
  and tag into `born.toml` and the resolved commit plus
  SHA-256 of the package files into `born.lock`. Later builds
  verify the lock and never re-read the registry, so a changed
  or compromised index cannot alter an existing project's
  packages. When the index lists a `sha256`, `born add`
  verifies the installed files against it and rolls
  `born.toml`/`born.lock` back on mismatch.
- Review what you add: a package is Born source that compiles
  into your program. Read it like any other dependency; the
  lock hash tells you the files did not change, not that they
  are safe.
