# Born packages example

Two packages (`mathx`, `textx`) and an app that depends on both by
local path. Both packages export a `describe` function; namespaces
keep them apart.

```sh
cd app
born install
born build
./app
```

Expected output:

```text
mathx doubled 21 to 42
textx says 21
25
BORN PACKAGES!
```

`born install` resolves the dependencies in `app/born.toml` and
writes `app/born.lock` with a SHA-256 hash of each package.
A git dependency looks like:

```toml
[dependencies]
mathx = { git = "https://github.com/user/mathx", tag = "v1.0.0" }
```

or from the command line: `born add https://github.com/user/mathx@v1.0.0`.

These two packages are also the seed entries of the Born package
registry (`registry/index.json` in the repository root), pointing
back at this folder through the `subdir` field, so once the
release is pushed and tagged they can be added by name:

```sh
born search math
born add mathx
```

See `registry/README.md` for the index format and publishing
rules.
