// Headless test of editors/vscode/extension.js: a minimal vscode
// API stub, the real extension, and the real `born lsp` server.
// Usage: node tests/vscode_ext_test.js <born> <extension.js>
// Exits nonzero and prints the failure when a check fails.
'use strict';

const fs = require('fs');
const os = require('os');
const path = require('path');
const Module = require('module');

const bornPath = process.argv[2];
const extensionPath = process.argv[3];
if (!bornPath || !extensionPath) {
  console.error('usage: node vscode_ext_test.js <born> <extension.js>');
  process.exit(2);
}

const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'born-vscode-'));
const mainPath = path.join(tmp, 'main.born');
const badText = 'import fs\n\nstart\n  var count = 1\n  out coutn\nend\n';
const goodText = badText.replace('coutn', 'count');
fs.writeFileSync(mainPath, goodText);

const providers = {};
const handlers = {};
const diagSets = [];
let docText = badText;

class Range {
  constructor(sl, sc, el, ec) {
    this.start = { line: sl, character: sc };
    this.end = { line: el, character: ec };
  }
}
class Uri {
  constructor(s) { this.s = s; }
  toString() { return this.s; }
  get fsPath() { return decodeURIComponent(this.s.replace(/^file:\/\//, '')); }
  static parse(s) { return new Uri(s); }
  static file(p) { return new Uri('file://' + p); }
}
const doc = {
  uri: Uri.file(mainPath),
  languageId: 'born',
  version: 1,
  getText: () => docText,
};

const vscodeStub = {
  Range,
  Uri,
  Diagnostic: class {
    constructor(range, message, severity) {
      this.range = range; this.message = message; this.severity = severity;
    }
  },
  DiagnosticSeverity: { Error: 0, Warning: 1, Information: 2, Hint: 3 },
  CompletionItem: class {
    constructor(label, kind) { this.label = label; this.kind = kind; }
  },
  CompletionItemKind: { Text: 0, Method: 1, Function: 2, Field: 3, Variable: 4, Module: 5, Keyword: 6, Constant: 7, Struct: 8 },
  MarkdownString: class { constructor(v) { this.value = v; } },
  SnippetString: class { constructor(v) { this.value = v; } },
  Hover: class {
    constructor(contents, range) { this.contents = contents; this.range = range; }
  },
  Location: class {
    constructor(uri, range) { this.uri = uri; this.range = range; }
  },
  DocumentSymbol: class {
    constructor(name, detail, kind, range, selectionRange) {
      this.name = name; this.detail = detail; this.kind = kind;
      this.range = range; this.selectionRange = selectionRange;
      this.children = [];
    }
  },
  SymbolKind: { Field: 7, Function: 11, Variable: 12, Constant: 13, Struct: 22 },
  TextEdit: { replace: (range, newText) => ({ range, newText }) },
  window: {
    createOutputChannel: () => ({
      append: () => {}, appendLine: () => {}, dispose: () => {},
    }),
    showErrorMessage: async () => undefined,
  },
  languages: {
    createDiagnosticCollection: () => ({
      set: (uri, list) => diagSets.push({ uri: uri.toString(), list }),
      delete: () => {}, clear: () => {}, dispose: () => {},
    }),
    registerCompletionItemProvider: (sel, provider) => {
      providers.completion = provider; return { dispose: () => {} };
    },
    registerHoverProvider: (sel, provider) => {
      providers.hover = provider; return { dispose: () => {} };
    },
    registerDefinitionProvider: (sel, provider) => {
      providers.definition = provider; return { dispose: () => {} };
    },
    registerDocumentSymbolProvider: (sel, provider) => {
      providers.symbols = provider; return { dispose: () => {} };
    },
    registerDocumentFormattingEditProvider: (sel, provider) => {
      providers.formatting = provider; return { dispose: () => {} };
    },
  },
  commands: {
    registerCommand: () => ({ dispose: () => {} }),
    executeCommand: async () => undefined,
  },
  workspace: {
    workspaceFolders: [{ uri: Uri.file(tmp) }],
    textDocuments: [doc],
    getConfiguration: () => ({
      get: (key, fallback) => (key === 'serverPath' ? bornPath : fallback),
    }),
    onDidOpenTextDocument: (fn) => { handlers.open = fn; return { dispose: () => {} }; },
    onDidChangeTextDocument: (fn) => { handlers.change = fn; return { dispose: () => {} }; },
    onDidSaveTextDocument: (fn) => { handlers.save = fn; return { dispose: () => {} }; },
    onDidCloseTextDocument: (fn) => { handlers.close = fn; return { dispose: () => {} }; },
    onDidChangeConfiguration: () => ({ dispose: () => {} }),
  },
};

const originalLoad = Module._load;
Module._load = function (request, parent, isMain) {
  if (request === 'vscode') return vscodeStub;
  return originalLoad.call(this, request, parent, isMain);
};

function check(cond, label, extra) {
  if (!cond) {
    console.error('FAIL ' + label + (extra ? ': ' + extra : ''));
    process.exit(1);
  }
  console.log('ok ' + label);
}

async function waitFor(fn, label, timeoutMs) {
  const start = Date.now();
  while (Date.now() - start < (timeoutMs || 15000)) {
    const value = fn();
    if (value) return value;
    await new Promise((resolve) => setTimeout(resolve, 50));
  }
  throw new Error('timeout waiting for ' + label);
}

async function main() {
  const extension = require(path.resolve(extensionPath));
  const context = { subscriptions: [] };
  extension.activate(context);

  const bad = await waitFor(
    () => diagSets.find((d) => d.list.length === 1), 'diagnostic');
  check(bad.list[0].message.includes('coutn'), 'diagnostic message',
    bad.list[0].message);
  check(bad.list[0].range.start.line === 4, 'diagnostic line',
    JSON.stringify(bad.list[0].range));

  docText = goodText;
  doc.version = 2;
  handlers.change({ document: doc });
  await waitFor(
    () => diagSets.some((d) => d.list.length === 0), 'diagnostics cleared');
  check(true, 'diagnostics cleared after fix');

  const completions = await providers.completion
    .provideCompletionItems(doc, { line: 4, character: 6 });
  const labels = completions.map((item) => item.label);
  check(labels.includes('count') && labels.includes('start') &&
        labels.includes('fs'), 'completion labels', labels.join(','));

  const memberCompletions = await providers.completion
    .provideCompletionItems(doc, { line: 0, character: 9 });
  check(Array.isArray(memberCompletions), 'completion provider answers');

  const hover = await providers.hover
    .provideHover(doc, { line: 4, character: 7 });
  check(hover && hover.contents.value.includes('var count int'),
    'hover local', hover && hover.contents.value);

  const definition = await providers.definition
    .provideDefinition(doc, { line: 4, character: 7 });
  check(definition && definition[0].range.start.line === 3,
    'definition local', JSON.stringify(definition));

  const symbols = await providers.symbols.provideDocumentSymbols(doc);
  check(symbols.length === 1 && symbols[0].name === 'start',
    'document symbols', JSON.stringify(symbols.map((s) => s.name)));

  docText = 'start\nout 1\nend\n';
  doc.version = 3;
  handlers.change({ document: doc });
  const edits = await providers.formatting
    .provideDocumentFormattingEdits(doc, { tabSize: 2, insertSpaces: true });
  check(edits.length === 1 && edits[0].newText === 'start\n  out 1\nend\n',
    'formatting edit', JSON.stringify(edits));

  await extension.deactivate();
  console.log('vscode extension test passed');
}

main().catch((err) => {
  console.error('FAIL ' + (err && err.stack || err));
  process.exit(1);
});
