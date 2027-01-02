# Born for VS Code

Syntax highlighting, snippets, and language-server features for
Born (`.born` files): diagnostics from the real Born checker,
completion, hover, go-to-definition, document symbols, and
formatting. The server is `born lsp`, part of the Born compiler
itself (written in Born, since 2.9.0). The extension is plain
JavaScript with no dependencies and no build step — there is
nothing to `npm install`.

## Requirements

- VS Code 1.75 or newer.
- The Born compiler: `born` on your PATH (Linux), `born.exe` on
  your PATH (Windows), or set `born.serverPath` to the full path
  of the executable. Check with `born --version` (2.13.0 or newer
  for `born lsp`).

Note: a compiler built only from the C++ bootstrap
(`./build.sh`) delegates `born lsp` to a Born-built compiler
beside it (`born-born2` / `born-born`) or to
`$BORN_LSP_COMPILER`, and otherwise prints how to build one.
The shipped `born.exe` and a self-hosted `born-born` run the
server directly.

## Install

The extension is not on the Marketplace yet. Install it from
this folder, either way:

**Copy into the extensions folder** (works with the release zip
and with a repo checkout):

```sh
# Linux / macOS
cp -r editors/vscode ~/.vscode/extensions/born-3.0.0
```

```bat
:: Windows (cmd), from the born folder
xcopy /E /I editors\vscode %USERPROFILE%\.vscode\extensions\born-3.0.0
```

Then reload VS Code (`Developer: Reload Window`). To update,
copy the folder again over the old one and reload.

**Or run it in a development host:** open `editors/vscode/` as a
folder in VS Code and press F5. A second VS Code window opens
with the extension loaded; open a `.born` file there.

## Settings

```jsonc
{
  // Only needed when born is not on PATH:
  "born.serverPath": "C:\\born\\born.exe",
  // "messages" logs every LSP message to the
  // "Born Language Server" output channel:
  "born.trace.server": "off"
}
```

Command: **Born: Restart Language Server** restarts `born lsp`
(also automatic when `born.serverPath` changes).

## What works

- Diagnostics as you type, from the same loader + checker as
  `born check`, on the unsaved buffer. Imports resolve relative
  to the real file; namespace and package imports work, with
  packages resolved offline from `born.toml` / `born.lock` (run
  `born install` first — the server never uses the network).
  The checker stops at the first error, so one diagnostic shows
  at a time, in the file it belongs to.
- Completion: keywords (with snippets for blocks), builtins,
  standard library modules and members (`fs.` lists them, with
  signatures), namespace/package `pub` names (`mathx.`), record
  fields (`player.`), and locals/params/globals/functions/types
  in scope, including plain-imported names.
- Hover: signatures and docs for standard library members,
  functions, variables, record types and fields, keywords.
- Go-to-definition: locals, functions, types, fields, and names
  from plain, namespace, and package imports; Ctrl+click an
  import path to open that file.
- Outline (document symbols) with record fields nested.
- Format Document runs the canonical `born fmt` formatter. A
  file that does not parse yet is left unchanged; the
  diagnostic already says why.
- A file with no `start` block is checked as a module, so
  library files do not get a missing-start error.

## Limits

- Completion/hover/definition are lexical scans, so they keep
  working while the code does not parse; an inferred local type
  comes from the declaration text, not full type inference.
- No rename, references, signature help, or semantic tokens yet.
- Positions are UTF-16 (the LSP default); the server also
  speaks UTF-8 to clients that offer only that.
