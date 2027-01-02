// Born VS Code extension: syntax highlighting, snippets, and a
// zero-dependency client for `born lsp` (the Born language
// server, written in Born). No npm install and no build step:
// this file is plain JavaScript using only the vscode API and
// Node's child_process, speaking LSP JSON-RPC with
// Content-Length framing directly.
//
// Features from the server: diagnostics from the real checker,
// completion (keywords, standard library, imports, locals),
// hover, go-to-definition, document symbols, and formatting.
// Full document sync; positions are UTF-16 on both sides.

'use strict';

const vscode = require('vscode');
const { spawn } = require('child_process');

let client = null;
let output = null;
let diagnostics = null;

function isBorn(doc) {
  return doc && (doc.languageId === 'born' || doc.uri.fsPath.endsWith('.born'));
}

function toRange(r) {
  return new vscode.Range(
    r.start.line, r.start.character, r.end.line, r.end.character);
}

class LspClient {
  constructor(serverPath) {
    this.nextId = 1;
    this.pending = new Map();
    this.buffer = Buffer.alloc(0);
    this.ready = false;
    this.stopped = false;
    const folders = vscode.workspace.workspaceFolders;
    const cwd = folders && folders.length ? folders[0].uri.fsPath : undefined;
    this.proc = spawn(serverPath, ['lsp'], { cwd });
    this.proc.stdout.on('data', (chunk) => this.onData(chunk));
    this.proc.stderr.on('data', (chunk) => {
      output.append(chunk.toString());
    });
    this.proc.on('error', (err) => {
      this.failAll(err);
      if (!this.stopped) {
        vscode.window.showErrorMessage(
          'Born language server failed to start (' + serverPath + ' lsp): ' +
          err.message + '. Set born.serverPath to your born executable.',
          'Open Settings').then((choice) => {
            if (choice === 'Open Settings') {
              vscode.commands.executeCommand(
                'workbench.action.openSettings', 'born.serverPath');
            }
          });
      }
    });
    this.proc.on('exit', (code) => {
      this.ready = false;
      this.failAll(new Error('born lsp exited with code ' + code));
      if (!this.stopped && code !== 0) {
        vscode.window.showErrorMessage(
          'Born language server exited with code ' + code +
          '. See the Born Language Server output channel.',
          'Restart').then((choice) => {
            if (choice === 'Restart') restart();
          });
      }
    });
  }

  trace(direction, body) {
    const mode = vscode.workspace.getConfiguration('born')
      .get('trace.server', 'off');
    if (mode === 'messages') {
      output.appendLine(direction + ' ' + body);
    }
  }

  send(obj) {
    const body = JSON.stringify(obj);
    this.trace('-->', body);
    const header = 'Content-Length: ' + Buffer.byteLength(body) + '\r\n\r\n';
    this.proc.stdin.write(header + body);
  }

  request(method, params) {
    const id = this.nextId++;
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject });
      this.send({ jsonrpc: '2.0', id, method, params: params || {} });
    });
  }

  notify(method, params) {
    this.send({ jsonrpc: '2.0', method, params: params || {} });
  }

  failAll(err) {
    for (const entry of this.pending.values()) entry.reject(err);
    this.pending.clear();
  }

  onData(chunk) {
    this.buffer = Buffer.concat([this.buffer, chunk]);
    for (;;) {
      const headerEnd = this.buffer.indexOf('\r\n\r\n');
      if (headerEnd < 0) return;
      const header = this.buffer.slice(0, headerEnd).toString('ascii');
      let length = -1;
      for (const line of header.split('\r\n')) {
        const m = /^content-length:\s*(\d+)$/i.exec(line.trim());
        if (m) length = parseInt(m[1], 10);
      }
      if (length < 0) {
        output.appendLine('born lsp: bad header block, dropping it');
        this.buffer = this.buffer.slice(headerEnd + 4);
        continue;
      }
      if (this.buffer.length < headerEnd + 4 + length) return;
      const body = this.buffer
        .slice(headerEnd + 4, headerEnd + 4 + length).toString('utf8');
      this.buffer = this.buffer.slice(headerEnd + 4 + length);
      this.trace('<--', body);
      let msg;
      try {
        msg = JSON.parse(body);
      } catch (err) {
        output.appendLine('born lsp: invalid JSON from server: ' + body);
        continue;
      }
      this.onMessage(msg);
    }
  }

  onMessage(msg) {
    if (msg.id !== undefined && msg.id !== null &&
        this.pending.has(msg.id)) {
      const entry = this.pending.get(msg.id);
      this.pending.delete(msg.id);
      if (msg.error) {
        entry.reject(new Error(msg.error.message || 'LSP error'));
      } else {
        entry.resolve(msg.result === undefined ? null : msg.result);
      }
      return;
    }
    if (msg.method === 'textDocument/publishDiagnostics' && msg.params) {
      const uri = vscode.Uri.parse(msg.params.uri);
      const list = (msg.params.diagnostics || []).map((d) => {
        const severity = d.severity === 2
          ? vscode.DiagnosticSeverity.Warning
          : d.severity === 3
            ? vscode.DiagnosticSeverity.Information
            : d.severity === 4
              ? vscode.DiagnosticSeverity.Hint
              : vscode.DiagnosticSeverity.Error;
        const diag = new vscode.Diagnostic(
          toRange(d.range), d.message, severity);
        diag.source = d.source || 'born';
        return diag;
      });
      diagnostics.set(uri, list);
    }
  }

  async start() {
    const folders = vscode.workspace.workspaceFolders;
    const result = await this.request('initialize', {
      processId: process.pid,
      rootUri: folders && folders.length ? folders[0].uri.toString() : null,
      capabilities: {
        general: { positionEncodings: ['utf-16'] },
        textDocument: {
          publishDiagnostics: { relatedInformation: false },
          completion: { completionItem: { snippetSupport: true } },
          hover: { contentFormat: ['markdown', 'plaintext'] },
          documentSymbol: { hierarchicalDocumentSymbolSupport: true },
        },
      },
    });
    this.notify('initialized', {});
    this.ready = true;
    const version = result && result.serverInfo
      ? result.serverInfo.version : '?';
    output.appendLine('born lsp ' + version + ' ready');
    for (const doc of vscode.workspace.textDocuments) {
      if (isBorn(doc)) this.didOpen(doc);
    }
  }

  didOpen(doc) {
    this.notify('textDocument/didOpen', {
      textDocument: {
        uri: doc.uri.toString(),
        languageId: 'born',
        version: doc.version,
        text: doc.getText(),
      },
    });
  }

  async stop() {
    this.stopped = true;
    if (!this.proc || this.proc.exitCode !== null) return;
    try {
      await Promise.race([
        this.request('shutdown', {}),
        new Promise((resolve) => setTimeout(resolve, 2000)),
      ]);
      this.notify('exit', {});
    } catch (err) {
      // Server already gone; nothing to shut down cleanly.
    }
    setTimeout(() => {
      if (this.proc.exitCode === null) this.proc.kill();
    }, 2000).unref();
  }
}

function positionParams(doc, position) {
  return {
    textDocument: { uri: doc.uri.toString() },
    position: { line: position.line, character: position.character },
  };
}

const completionKinds = {
  1: vscode.CompletionItemKind.Text,
  2: vscode.CompletionItemKind.Method,
  3: vscode.CompletionItemKind.Function,
  5: vscode.CompletionItemKind.Field,
  6: vscode.CompletionItemKind.Variable,
  9: vscode.CompletionItemKind.Module,
  14: vscode.CompletionItemKind.Keyword,
  21: vscode.CompletionItemKind.Constant,
  22: vscode.CompletionItemKind.Struct,
};

const symbolKinds = {
  8: vscode.SymbolKind.Field,
  12: vscode.SymbolKind.Function,
  13: vscode.SymbolKind.Variable,
  14: vscode.SymbolKind.Constant,
  23: vscode.SymbolKind.Struct,
};

function registerProviders(context) {
  const selector = { language: 'born', scheme: 'file' };
  const untitled = { language: 'born', scheme: 'untitled' };
  const selectors = [selector, untitled];

  context.subscriptions.push(
    vscode.languages.registerCompletionItemProvider(selectors, {
      async provideCompletionItems(doc, position) {
        if (!client || !client.ready) return [];
        const result = await client.request(
          'textDocument/completion', positionParams(doc, position));
        const items = (result && result.items) || result || [];
        return items.map((item) => {
          const out = new vscode.CompletionItem(
            item.label,
            completionKinds[item.kind] || vscode.CompletionItemKind.Text);
          if (item.detail) out.detail = item.detail;
          if (item.documentation) {
            out.documentation = new vscode.MarkdownString(
              item.documentation.value || item.documentation);
          }
          if (item.insertText) {
            out.insertText = item.insertTextFormat === 2
              ? new vscode.SnippetString(item.insertText)
              : item.insertText;
          }
          return out;
        });
      },
    }, '.'));

  context.subscriptions.push(
    vscode.languages.registerHoverProvider(selectors, {
      async provideHover(doc, position) {
        if (!client || !client.ready) return null;
        const result = await client.request(
          'textDocument/hover', positionParams(doc, position));
        if (!result || !result.contents) return null;
        const md = new vscode.MarkdownString(result.contents.value || '');
        return new vscode.Hover(
          md, result.range ? toRange(result.range) : undefined);
      },
    }));

  context.subscriptions.push(
    vscode.languages.registerDefinitionProvider(selectors, {
      async provideDefinition(doc, position) {
        if (!client || !client.ready) return null;
        const result = await client.request(
          'textDocument/definition', positionParams(doc, position));
        if (!result) return null;
        const list = Array.isArray(result) ? result : [result];
        return list.map((loc) => new vscode.Location(
          vscode.Uri.parse(loc.uri), toRange(loc.range)));
      },
    }));

  context.subscriptions.push(
    vscode.languages.registerDocumentSymbolProvider(selectors, {
      async provideDocumentSymbols(doc) {
        if (!client || !client.ready) return [];
        const result = await client.request('textDocument/documentSymbol', {
          textDocument: { uri: doc.uri.toString() },
        });
        const convert = (sym) => {
          const out = new vscode.DocumentSymbol(
            sym.name, sym.detail || '',
            symbolKinds[sym.kind] || vscode.SymbolKind.Variable,
            toRange(sym.range), toRange(sym.selectionRange));
          out.children = (sym.children || []).map(convert);
          return out;
        };
        return (result || []).map(convert);
      },
    }));

  context.subscriptions.push(
    vscode.languages.registerDocumentFormattingEditProvider(selectors, {
      async provideDocumentFormattingEdits(doc, options) {
        if (!client || !client.ready) return [];
        const result = await client.request('textDocument/formatting', {
          textDocument: { uri: doc.uri.toString() },
          options: {
            tabSize: options.tabSize,
            insertSpaces: options.insertSpaces,
          },
        });
        return (result || []).map((edit) =>
          vscode.TextEdit.replace(toRange(edit.range), edit.newText));
      },
    }));
}

async function startServer() {
  const serverPath = vscode.workspace.getConfiguration('born')
    .get('serverPath', 'born');
  client = new LspClient(serverPath);
  try {
    await client.start();
  } catch (err) {
    output.appendLine('born lsp failed to initialize: ' + err.message);
  }
}

async function restart() {
  if (client) await client.stop();
  if (diagnostics) diagnostics.clear();
  await startServer();
}

function activate(context) {
  output = vscode.window.createOutputChannel('Born Language Server');
  diagnostics = vscode.languages.createDiagnosticCollection('born');
  context.subscriptions.push(output, diagnostics);
  registerProviders(context);
  context.subscriptions.push(
    vscode.commands.registerCommand('born.restartServer', restart));
  context.subscriptions.push(
    vscode.workspace.onDidOpenTextDocument((doc) => {
      if (client && client.ready && isBorn(doc)) client.didOpen(doc);
    }));
  context.subscriptions.push(
    vscode.workspace.onDidChangeTextDocument((event) => {
      if (client && client.ready && isBorn(event.document)) {
        client.notify('textDocument/didChange', {
          textDocument: {
            uri: event.document.uri.toString(),
            version: event.document.version,
          },
          contentChanges: [{ text: event.document.getText() }],
        });
      }
    }));
  context.subscriptions.push(
    vscode.workspace.onDidSaveTextDocument((doc) => {
      if (client && client.ready && isBorn(doc)) {
        client.notify('textDocument/didSave', {
          textDocument: { uri: doc.uri.toString() },
        });
      }
    }));
  context.subscriptions.push(
    vscode.workspace.onDidCloseTextDocument((doc) => {
      if (client && client.ready && isBorn(doc)) {
        client.notify('textDocument/didClose', {
          textDocument: { uri: doc.uri.toString() },
        });
        diagnostics.delete(doc.uri);
      }
    }));
  context.subscriptions.push(
    vscode.workspace.onDidChangeConfiguration((event) => {
      if (event.affectsConfiguration('born.serverPath')) restart();
    }));
  startServer();
}

async function deactivate() {
  if (client) await client.stop();
  client = null;
}

module.exports = { activate, deactivate };
