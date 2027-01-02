// Run tests/cases as WebAssembly and compare with expected output.
//   node tools/run_wasm_tests.mjs [--born PATH] [FILTER]
// Cases importing net/gui/thread/server/audio/notify/ffi/socket are skipped (not supported
// on the wasm target), as are cases using os.run/os.capture (no
// processes in the browser sandbox). Everything else must match the native
// expected stdout / exit code / stderr substring exactly.
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { execFileSync } from "node:child_process";
import { runWasm } from "./wasm-host.mjs";

const argv = process.argv.slice(2);
let born = "./born-born2";
let filter = "";
for (let i = 0; i < argv.length; i++) {
  if (argv[i] === "--born") born = argv[++i];
  else filter = argv[i];
}
const casesDir = "tests/cases";
const names = fs.readdirSync(casesDir)
  .filter((n) => n.endsWith(".born"))
  .map((n) => n.slice(0, -5))
  .filter((n) => !filter || n.includes(filter))
  .sort();
let pass = 0, fail = 0, skip = 0;
const failures = [];
for (const name of names) {
  const src = fs.readFileSync(path.join(casesDir, name + ".born"), "utf8");
  if (/^import (net|gui|thread|server|audio|notify|ffi|socket)\b/m.test(src) || /\bos\.(run|capture)\b/.test(src)) { skip++; continue; }
  const read = (ext) => {
    const p = path.join(casesDir, name + ext);
    return fs.existsSync(p) ? fs.readFileSync(p, "utf8") : null;
  };
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), "born-wasm-"));
  const wasmPath = path.join(tmp, "case.wasm");
  try {
    execFileSync(born, ["build", path.join(casesDir, name + ".born"),
      "--target", "wasm", "-o", wasmPath], { stdio: "pipe", timeout: 60000 });
  } catch (e) {
    fail++; failures.push(name + ": compile failed: " + e.stderr);
    continue;
  }
  const args = (read(".args") || "").trim().split(/\s+/).filter(Boolean);
  let r;
  try {
    r = await runWasm(fs.readFileSync(wasmPath), {
      args, stdin: read(".stdin") || "",
      files: new Map(), cwd: "/",
      env: { BORN_TEST_VALUE: "born-test" },
      onWrite() {},
    });
  } catch (e) {
    fail++; failures.push(name + ": trap: " + e.message);
    continue;
  }
  const wantOut = read(".out") ?? "";
  const wantExit = parseInt(read(".exit") || "0", 10);
  const wantErr = read(".err");
  const problems = [];
  if (r.stdout !== wantOut) problems.push("stdout " + JSON.stringify(r.stdout) + " != " + JSON.stringify(wantOut));
  if (r.code !== wantExit) problems.push("exit " + r.code + " != " + wantExit);
  if (wantErr && !r.stderr.includes(wantErr.trim())) problems.push("stderr " + JSON.stringify(r.stderr) + " lacks " + JSON.stringify(wantErr.trim()));
  if (problems.length) { fail++; failures.push(name + ": " + problems.join("; ")); }
  else pass++;
  fs.rmSync(tmp, { recursive: true, force: true });
}
for (const f of failures) console.log("FAIL", f);
console.log(`wasm cases: ${pass} passed, ${fail} failed, ${skip} skipped (net/gui/thread/server/audio/notify/ffi/socket/os.run)`);
process.exit(fail ? 1 : 0);
