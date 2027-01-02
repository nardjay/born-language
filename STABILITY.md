# Born stability promise (since 3.0.0; current release 3.3.0)

Born 3.0.0 is the first release with a written stability promise.
This document is that promise. It is deliberately simple: no
editions, no feature flags, no compiler switches that change the
language. One language, versioned with semantic versioning.

## The promise in one line

Within a major version (all of 3.x), a program that compiles and
runs correctly on 3.0.0 keeps compiling with the same meaning on
every later 3.x release. If a change would break that, it waits
for 4.0.0, is announced in [CHANGELOG.md](CHANGELOG.md) with a
migration note, and — where practical — is warned about in a 3.x
release first.

## Semantic versioning rules

- **Patch (3.0.x):** bug fixes only. No new features, no behavior
  changes except fixing behavior that was wrong (a crash, a wrong
  result, a security hole). A fix that changes output is only
  shipped in a patch if the old output was a bug.
- **Minor (3.x.0):** new features that are backward compatible:
  new standard-library functions/modules, new CLI commands or
  flags, new syntax that does not change the meaning of existing
  programs. Existing programs keep compiling with the same
  meaning.
- **Major (4.0.0):** anything breaking (below). A major release
  includes a migration note in CHANGELOG.md describing every
  breaking change and how to update code.

## What counts as breaking

Any of these requires a major version bump:

- **Syntax:** removing or renaming a keyword; changing grammar so
  a previously valid program no longer parses; changing operator
  precedence or meaning; making a previously optional construct
  required (for example, a new required import).
- **Semantics:** changing what a valid program computes — integer
  overflow behavior, string/list/map behavior, error behavior
  (`try`/`fail`/`lastError()`), evaluation order where it is
  observable, or the meaning of a standard-library function.
- **Standard library:** removing or renaming a module, function,
  or constant; changing a function's parameters or return type;
  tightening accepted input so previously working calls fail.
  Adding functions or modules is not breaking.
- **CLI:** removing or renaming a command or flag; changing a
  flag's meaning; changing exit codes for success/failure;
  changing the shape of machine-readable output (`born check
  --json`, `born search --json`) in a way that breaks parsers.
  Adding commands, flags, or new JSON fields is not breaking.
  Human-readable message wording (errors, help text) may improve
  in any release; scripts should rely on exit codes and `--json`,
  not on message text.
- **Package format:** changing `born.toml` or `born.lock` so an
  existing manifest/lockfile stops working or means something
  different; changing the registry index format (`registry/
  index.json`, format `version: 1`) incompatibly; changing how
  dependencies resolve for an existing lockfile. Adding optional
  keys is not breaking.
- **Targets:** dropping a supported target (below) or changing
  generated-program behavior on it.

Not breaking, and therefore allowed in minor/patch releases:
performance changes, binary size changes, better error messages,
new warnings (warnings never fail a build), stricter rejection of
programs that were already invalid or undefined, and security
fixes even when they reject input that was previously accepted
(for example, a malformed registry index or a TLS downgrade).

## Deprecation policy

- A feature is deprecated only in a minor release, announced in
  CHANGELOG.md, and keeps working for the rest of the major
  version. Removal happens at the next major version at the
  earliest.
- Where the compiler can detect use of a deprecated feature, it
  prints a warning naming the replacement. Warnings do not fail
  builds.
- Nothing is removed silently. If it worked in 3.0.0 and is gone
  in 3.x without a deprecation notice, that is a bug; report it.

## Supported platforms

Stable (covered by this promise and the test suite):

- **Windows x86-64** — native `.exe` output and the `born.exe`
  compiler. Verified under Wine and in Windows CI on every push;
  a run on a physical Windows PC is still outstanding (see
  LIMITATIONS.md), so treat Windows as supported but not yet
  physical-PC-proven.
- **Linux x86-64** — native ELF output and the `born` compiler.
  The full test suite runs on Linux under both compilers.
- **WebAssembly** — `--target wasm`, the console core of the
  language (no `net`/`gui`/`thread`/`server`/`audio`/`notify`/`ffi`; see SPEC.md
  section 13.2). The wasm host interface described in SPEC.md is
  part of the promise within 3.x.
- **Android ARM64** (since 3.1.0) — `--target android` (signed
  APK with a minimal Java host shell) and
  `--target android-console` (ARM64 ELF); see SPEC.md section
  13.5 for the stated gaps (HTTPS fails cleanly, 128 MiB heap,
  ASCII bitmap font). The ARM64 code is qemu-tested and APKs
  are structurally and signature verified, and Born Notes was
  device-tested on an OPPO A18 (UI and keyboard working, no
  crash). Other Android devices are not yet tested.

Not supported in 3.x: macOS and 32-bit targets. Adding a
platform is a minor release; it will only happen with real
testing capacity behind it.

## Support window, stated honestly

Born is maintained by one person. That sets the honest limits of
this promise:

- Only the **latest 3.x release** receives fixes. There are no
  long-term-support branches and no backports to older minors,
  except that a critical security fix may be issued as a patch
  on the latest release line.
- There is no support SLA, no guaranteed response time, and no
  paid support. Bug reports with a minimal reproducing program
  get fixed fastest (see README.md).
- If maintenance ever stops, the code, spec, tests, and this
  document are MIT-licensed and self-contained: the compiler
  builds from source with one command and depends on no service,
  so existing programs keep building offline.

## What is not promised

- **Ecosystem size.** The package registry is a seed index
  (example packages only); there is no promise of third-party
  packages, and registry entries are other people's code.
- **Performance of any single workload.** Born aims to stay at or
  ahead of C/C++ on the published benchmark suite
  (benchmarks/RESULTS.md), and regressions found there are treated
  as bugs, but exact timings depend on hardware and are not part
  of the compatibility promise.
- **Undocumented behavior.** Behavior not described in SPEC.md
  (including compiler internals, the `.bdbg` debug format, and
  exact generated-code layout) may change in any release.
- **Independent audit.** Born's safety evidence is its own test
  suite, fuzzing, and audits by its author and AI assistants —
  not an independent security audit. Do not run untrusted Born
  programs; there is no sandbox (see SECURITY.md).

## Version history of this promise

- 3.0.0: this document introduced. The 2.x line followed the same
  semantic-versioning intent informally (see README.md); 3.0.0
  makes it a written commitment and is itself a major bump so the
  promise starts clean.
- 3.3.0: `socket`, `stream`, `big`, `dec` modules, `gc.pin`/
  `gc.unpin`, `math` statistics/formatting, `str` padding and
  grapheme clusters, and direct URL imports added; GC heap
  grown 512 MiB -> 1 GiB (a capacity increase, not a semantic
  change); generated standard-library reference
  (docs/STDLIB.md) becomes part of the documented surface.
- 3.2.0: library pack and FFI added (`crypto`, `db`, `regex`,
  `zip`, `csv`, `audio`, `notify`, `game`, `ffi`); `ffi` is
  explicitly unsafe and outside the memory-safety guarantee.
- 3.1.0: Android ARM64 added as a supported platform (minor
  release, backward compatible; device-tested on an OPPO A18).
