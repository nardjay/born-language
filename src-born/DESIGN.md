# Born-in-Born compiler: shared design (all parts MUST follow)

Goal: functionally equivalent to the C++ bootstrap compiler
src/born.cpp. Achieved in Born 2.0.0: both compilers pass the
same 154 tests and this compiler compiles itself to a
byte-identical fixed point (stage 2 == stage 3). Known
code-generation speed gaps are listed in codegen.born's header
and LIMITATIONS.md.
Read the C++ section you port; match behavior, error messages, CLI.

## Files (one namespace, main imports all)
- common.born  — Node/Token/Program records, type encoding, errors, utils
- lexer.born   — tokenize(file, src) -> list Token
- parser.born  — parseProgram(file, toks, isMain) -> Program
- checker.born — checkProgram(prog) annotates Node.typ/sym fields, errors
- loader.born  — loadProgram(mainFile) -> Program (modules merged)
- optimizer.born — optimizeProgram(prog)
- asm.born     — assembler + fixups + PE/ELF writers
- codegen.born — generate(prog, target) -> list int bytes
- runtime-data.born — GENERATED runtime chunks (tools/gen_runtime_born.py)
- fmt.born     — formatSource(src) -> str
- package.born — born.toml packages, git/path dependencies, born.lock,
  JSON registry index (born add <name> / born search, SPEC 3.4)
- lsp.born     — born lsp language server on stdio (SPEC 13.3)
- debug.born   — born debug / build --debug transform (SPEC 13.4):
                 statement hooks with variable snapshots, site
                 table, .bdbg debug info; optimizer skipped
- debug-runtime.born — the in-program debugger prompt merged into
                 debug builds (not imported by the compiler)
- debug-data.born — GENERATED debug-runtime source lines
                 (tools/gen_debug_data.py --check verifies)
- main.born    — CLI build/check/fmt/--json/--version, start block

## Core records (define in common.born, use everywhere)
```text
type Node
  kind str        // expr/stmt kind name, e.g. "IntLit","Binary","VarDecl","If"
  name str        // identifier / operator / field / callee
  ival int
  fval float
  sval str
  typ str         // encoded type (below), checker fills
  decl str        // declared/expected type where relevant
  kids list Node  // children (exprs, stmts, params, fields...)
  strs list str   // names, string parts flags as "t:"/"e:" prefixed
  line int
  col int
  file str
  a int           // misc: slot/reg/flags/depth
  b int
  c int
  sym int         // symbol id (checker assigns, codegen uses), -1 none
end
type Token
  kind str  // "Ident","Int","Float","Str","Newline","Eof", or symbol text
  text str
  ival int
  fval float
  parts list str  // string parts, "t:"+text or "e:"+exprSource
  line int
  col int
end
type Program
  funcs list Node     // kind "Func": name, decl=return type, kids=[params..., body stmts], strs=[param names], a=param count
  records list Node   // kind "Record": name, kids=fields (Node name+decl type)
  globals list Node   // kind "Global": name, decl type, kids=[init?] a=1 if fix
  startBody list Node // stmts
  imports list str    // std modules imported (per merged program; checker also needs per-file: Node.file + fileImports map)
  fileImports map str str // file -> comma-joined module names
  hasStart bool
end
```
Param node: kind "Param", name, decl=type. Field node: kind "Field", name, decl=type.

## Type encoding (strings)
"int" "float" "bool" "str" "void" "unknown" | "list T" | "map str T" |
record name as-is e.g. "Player". Helpers in common: typeEq(a,b),
assignable(to,from), elemType(t), isNumeric(t), typeStr(t)=t.

## Errors
Compile errors: fail with message encoded "file\tline\tcol\tmessage" via
fun compileError(file str, line int, col int, msg str) in common (uses fail).
main catches with try/else and prints exactly like C++ printError/printJsonError.
Suggestion text appended to msg by checker like C++.

## Symbols
Checker assigns sym ids; symbol table global in checker.born:
lists symName/symType/symKind("var"/"fix"/"param"/"global")/symA(reg/slot info for codegen).
Codegen reads via accessor functions exported from checker.born:
symCount(), symNameOf(id), symTypeOf(id), symKindOf(id).
Codegen may keep its own per-function slot/reg maps keyed by sym id (map str int with str(id)).

## Rules
- No language changes. Max 8 params. One namespace: prefix helper names per file (lex*, parse*, chk*, opt*, cg*, asm*).
- Match C++ semantics incl. limits (nesting 256, AST depth 8192, imports 512, source 64MiB) and error texts where feasible.
- Optimizer: port 1.5 optimizations that affect benchmarks; document gaps.
- Generated code need not be byte-identical to C++ compiler output, but
  born-born compiling itself twice MUST be byte-identical (deterministic:
  no map iteration order dependence in output — sort keys where needed;
  Born maps iterate insertion order, keep deterministic).
- Test your part: compile with C++ born (~/workspace/born-language/born)
  via a small driver main in /tmp, run cases.
