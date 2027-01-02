// Host glue for Born WebAssembly programs (node test harness).
// This is NOT a Born implementation: it only provides the `env`
// imports a Born .wasm module expects (stdout/stdin, clock, math
// libm equivalents, a virtual file system, args/env). The Born
// program itself — compiler included — runs as WebAssembly.
//
// Usage:
//   node tools/wasm-host.mjs program.wasm [-- args...]
//   node tools/wasm-host.mjs --selftest program.wasm
//
// Virtual FS: files are read from / written to the real FS relative
// to the current directory for the CLI harness; the playground uses
// an in-memory map with the same import surface (website build).
import fs from "node:fs";
import path from "node:path";

export class BornExit extends Error {
  constructor(code) { super("born exit " + code); this.code = code; }
}

// makeHost(opts) -> { imports, state }
// opts: { args: [..] (after program name), stdin: string,
//         files: Map<string,Uint8Array> | null (null = real FS),
//         env: {NAME: value}, cwd: string,
//         onWrite(fd, text) }
export function makeHost(opts = {}) {
  const state = {
    stdout: "", stderr: "", exitCode: null,
    files: opts.files || null,
    handles: new Map(), nextHandle: 3,
    stdin: new TextEncoder().encode(opts.stdin || ""), stdinPos: 0,
    memory: null,
  };
  // os.args() on wasm is exactly this list (no program name).
  const args = [...(opts.args || [])];
  const envMap = opts.env || {};
  const cwd = opts.cwd || "/";
  const dec = new TextDecoder();
  const enc = new TextEncoder();
  function mem() { return new Uint8Array(state.memory.buffer); }
  function readStr(ptr, len) { return dec.decode(mem().subarray(ptr, ptr + len)); }
  function writeBytes(ptr, bytes, cap) {
    const n = Math.min(bytes.length, cap);
    mem().set(bytes.subarray(0, n), ptr);
    return n;
  }
  function vfsRead(p) {
    if (state.files) {
      const b = state.files.get(p) ?? state.files.get(p.replace(/^\.\//, ""));
      return b === undefined ? null : b;
    }
    try { return fs.readFileSync(p); } catch { return null; }
  }
  function vfsWrite(p, bytes, append) {
    if (state.files) {
      if (append && state.files.has(p)) {
        const old = state.files.get(p);
        const merged = new Uint8Array(old.length + bytes.length);
        merged.set(old); merged.set(bytes, old.length);
        state.files.set(p, merged);
      } else state.files.set(p, bytes.slice());
      return true;
    }
    try {
      if (append) fs.appendFileSync(p, bytes); else fs.writeFileSync(p, bytes);
      return true;
    } catch { return false; }
  }
  const imports = { env: {
    write(fd, ptr, len) {
      const text = readStr(ptr, len);
      if (fd === 2) state.stderr += text; else state.stdout += text;
      if (opts.onWrite) opts.onWrite(fd, text);
      else process[fd === 2 ? "stderr" : "stdout"].write(text);
      return len;
    },
    read_stdin(ptr, cap) {
      const n = Math.min(cap, state.stdin.length - state.stdinPos);
      if (n <= 0) return 0;
      mem().set(state.stdin.subarray(state.stdinPos, state.stdinPos + n), ptr);
      state.stdinPos += n;
      return n;
    },
    exit(code) { state.exitCode = code; throw new BornExit(code); },
    now_ms() { return BigInt(Date.now()); },
    sleep_ms(ms) {
      const end = Date.now() + Number(ms);
      while (Date.now() < end) { /* host sleep; capped by caller */ }
    },
    sin: Math.sin, cos: Math.cos, pow: Math.pow,
    fs_open_read(ptr, len) {
      const p = readStr(ptr, len);
      const data = vfsRead(p);
      if (data === null) return -1;
      const h = state.nextHandle++;
      state.handles.set(h, { data: new Uint8Array(data), pos: 0, write: null });
      return h;
    },
    fs_read(h, ptr, cap) {
      const e = state.handles.get(h);
      if (!e || !e.data) return -1;
      const n = Math.min(cap, e.data.length - e.pos);
      if (n <= 0) return 0;
      mem().set(e.data.subarray(e.pos, e.pos + n), ptr);
      e.pos += n;
      return n;
    },
    fs_open_write(ptr, len, append) {
      const p = readStr(ptr, len);
      const h = state.nextHandle++;
      state.handles.set(h, { data: null, pos: 0, write: { path: p, chunks: [], append: !!append } });
      return h;
    },
    fs_write(h, ptr, len) {
      const e = state.handles.get(h);
      if (!e || !e.write) return 0;
      e.write.chunks.push(mem().slice(ptr, ptr + len));
      return 1;
    },
    fs_close(h) {
      const e = state.handles.get(h);
      if (e && e.write) {
        let total = 0;
        for (const c of e.write.chunks) total += c.length;
        const all = new Uint8Array(total);
        let off = 0;
        for (const c of e.write.chunks) { all.set(c, off); off += c.length; }
        vfsWrite(e.write.path, all, e.write.append);
      }
      state.handles.delete(h);
    },
    fs_exists(ptr, len) {
      const p = readStr(ptr, len);
      if (state.files) return state.files.has(p) ? 1 : 0;
      return fs.existsSync(p) ? 1 : 0;
    },
    fs_remove(ptr, len) {
      const p = readStr(ptr, len);
      if (state.files) return state.files.delete(p) ? 1 : 0;
      try { fs.unlinkSync(p); return 1; } catch { return 0; }
    },
    fs_size(ptr, len) {
      const data = vfsRead(readStr(ptr, len));
      return data === null ? -1n : BigInt(data.length);
    },
    fs_is_dir(ptr, len) {
      const p = readStr(ptr, len);
      if (state.files) {
        if (p === "." || p === "/" || p === "") return 1;
        if (state.files.has(p.replace(/\/?$/, "/"))) return 1;
        const prefix = p.replace(/\/?$/, "/");
        for (const k of state.files.keys()) if (k.startsWith(prefix)) return 1;
        return 0;
      }
      try { return fs.statSync(p).isDirectory() ? 1 : 0; } catch { return 0; }
    },
    fs_mkdir(ptr, len) {
      const p = readStr(ptr, len);
      if (state.files) {
        const key = p.replace(/\/?$/, "/");
        if (state.files.has(key)) return 0;
        state.files.set(key, new Uint8Array(0));
        return 1;
      }
      try { fs.mkdirSync(p); return 1; } catch { return 0; }
    },
    fs_list(ptr, len, buf, cap) {
      const p = readStr(ptr, len);
      let names = null;
      if (state.files) {
        const prefix = p === "." || p === "" ? "" : p.replace(/\/?$/, "/");
        const seen = new Set();
        for (const k of state.files.keys()) {
          if (prefix && !k.startsWith(prefix)) continue;
          const rest = k.slice(prefix.length);
          if (rest) seen.add(rest.split("/")[0]);
        }
        names = [...seen].sort();
      } else {
        try { names = fs.readdirSync(p).sort(); } catch { return -1; }
      }
      return writeBytes(buf, enc.encode(names.join("\n")), cap);
    },
    fs_chmod(ptr, len) {
      const p = readStr(ptr, len);
      if (state.files) return state.files.has(p) ? 1 : 0;
      return fs.existsSync(p) ? 1 : 0;
    },
    arg_count() { return args.length; },
    arg_len(i) { return i >= 0 && i < args.length ? enc.encode(args[i]).length : -1; },
    arg_copy(i, ptr, cap) {
      if (i < 0 || i >= args.length) return -1;
      return writeBytes(ptr, enc.encode(args[i]), cap);
    },
    env_len(ptr, len) {
      const name = readStr(ptr, len);
      return name in envMap ? enc.encode(envMap[name]).length : -1;
    },
    env_copy(ptr, len, buf, cap) {
      const name = readStr(ptr, len);
      if (!(name in envMap)) return -1;
      return writeBytes(buf, enc.encode(envMap[name]), cap);
    },
    cwd_copy(ptr, cap) { return writeBytes(ptr, enc.encode(cwd), cap); },
  } };
  return { imports, state };
}

export async function runWasm(bytes, opts = {}) {
  const host = makeHost(opts);
  const { instance } = await WebAssembly.instantiate(bytes, host.imports);
  host.state.memory = instance.exports.memory;
  let code = 0;
  try {
    code = instance.exports.main();
  } catch (e) {
    if (e instanceof BornExit) code = e.code;
    else if (e instanceof RangeError) {
      // Host call-stack limit hit before Born's own depth check.
      host.state.stderr += "runtime error: stack overflow\n";
      code = 1;
    } else throw e;
  }
  return { code, stdout: host.state.stdout, stderr: host.state.stderr, state: host.state, instance };
}

if (import.meta.url === `file://${process.argv[1]}`) {
  const argv = process.argv.slice(2);
  const sep = argv.indexOf("--");
  const wasmPath = argv[0];
  const args = sep >= 0 ? argv.slice(sep + 1) : argv.slice(1);
  const bytes = fs.readFileSync(wasmPath);
  const stdin = fs.readFileSync(0, "utf8");
  const r = await runWasm(bytes, { args, stdin, cwd: process.cwd() });
  process.exit(r.code);
}
