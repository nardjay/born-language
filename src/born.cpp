// Born compiler.
//
// Born is a programming language that is easy to write and stupidly fast.
// This compiler translates Born source directly to native x86-64 machine
// code: a Windows PE executable (.exe) or a Linux ELF executable. There is
// no interpreter and no transpilation step; the output is a standalone
// native program with the Born runtime machine code embedded in it.
//
// Build (Linux):   g++ -O2 -std=c++17 src/born.cpp -o born
// Build (Windows): see build.bat (MinGW g++ or MSVC cl)

#include <algorithm>
#include <cctype>
#include <chrono>
#include <exception>
#include <limits>
#include <random>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "runtime_blobs.h"

#ifndef _WIN32
#include <cerrno>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

static const char* kVersion = "Born 3.3.0";
// The raw module (raw memory / syscall / OS-call intrinsics) exists
// only so the Born-written runtime (runtime-born/) can be compiled.
// It is enabled solely by `born emit-runtime`; normal programs that
// try to import it get a clear error. See SPEC.md "Runtime-only raw
// intrinsics".
static bool gAllowRaw = false;

// Safety limits. The compiler must report a clean error, never crash
// with a stack overflow, on hostile or generated input -- including on
// Windows, where the main thread stack can be as small as 1-2 MB.
// Measured on a 1 MB stack: ~400 nested parentheses or ~800 nested
// blocks already overflow, so recursive nesting (parentheses, calls,
// lists, unary/not, types, blocks, interpolation) is capped well
// below that. Flat operator chains (a + a + a + ...) are different:
// the parser builds them iteratively and the checker, optimizer, and
// code generator walk the left spine iteratively, so they get a much
// larger depth cap. Import chains recurse one Loader frame per file;
// 512 was verified safe on a 1 MB stack.
static const int kMaxNesting = 256;       // recursive parser nesting
static const int kMaxExprDepth = 8192;    // AST depth (flat chains)
static const int kMaxImportDepth = 512;   // import "file.born" chain
static const size_t kMaxSourceBytes = 64u * 1024 * 1024;  // per file
static const int kMaxCseNodes = 200;      // skip CSE above this size
static const size_t kMaxFoldedString = 64u * 1024;  // concat folding
// Generated images use 32-bit displacements and PE size fields; keep
// the whole image comfortably below 2 GB.
static const size_t kMaxImageBytes = 0x7E000000u;

// ------------------------------------------------------------------ errors

struct CompileError {
  std::string file;
  int line = 0, col = 0;
  std::string message;
  std::string sourceLine;
  std::string suggestion;  // e.g. the did-you-mean name, or empty
};

[[noreturn]] static void fail(const std::string& file, int line, int col,
                              const std::string& msg, const std::string& srcLine,
                              const std::string& suggestion = "") {
  throw CompileError{file, line, col, msg, srcLine, suggestion};
}

// Source lines of every file loaded in this compilation (main file plus
// imported .born files), so errors point at the right file and line.
static std::map<std::string, std::vector<std::string>> g_sourceLines;
static std::string sourceLineOf(const std::string& file, int line) {
  auto it = g_sourceLines.find(file);
  if (it == g_sourceLines.end()) return "";
  if (line >= 1 && line <= (int)it->second.size()) return it->second[line - 1];
  return "";
}

// Edit distance for did-you-mean suggestions. Only distances below 3
// matter, so the result is capped at 3: candidates whose length
// differs by more than 2 are skipped outright (a huge unknown name
// must not allocate a quadratic matrix), DP values are capped at 3,
// and only two rows are kept.
static int editDistance(const std::string& a, const std::string& b) {
  size_t n = a.size(), m = b.size();
  if (n > m + 2 || m > n + 2) return 3;
  std::vector<int> prev(m + 1), cur(m + 1);
  for (size_t j = 0; j <= m; j++) prev[j] = std::min<int>((int)j, 3);
  for (size_t i = 1; i <= n; i++) {
    cur[0] = std::min<int>((int)i, 3);
    int rowMin = cur[0];
    for (size_t j = 1; j <= m; j++) {
      int v = std::min({prev[j] + 1, cur[j - 1] + 1,
                        prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
      cur[j] = std::min(v, 3);
      rowMin = std::min(rowMin, cur[j]);
    }
    if (rowMin >= 3) return 3;
    prev.swap(cur);
  }
  return prev[m];
}

// FNV-1a hashes. The 32-bit form names namespace instances
// (alias$<hex8>$member, see the Loader); the 64-bit form names
// package cache directories (see the package manager in the CLI).
static uint32_t fnv1a32(const std::string& s) {
  uint32_t h = 2166136261u;
  for (unsigned char c : s) h = (h ^ c) * 16777619u;
  return h;
}
static uint64_t fnv1a64(const std::string& s) {
  uint64_t h = 14695981039346656037ull;
  for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
  return h;
}
static std::string hexPadded(uint64_t v, int width) {
  char buf[32];
  snprintf(buf, sizeof(buf), "%0*llx", width, (unsigned long long)v);
  return buf;
}
// Display form of a declaration name: a namespaced member's
// internal name mathx$abcd1234$Point reads as mathx.Point in
// diagnostics and type strings. Ordinary names (which cannot
// contain '$') pass through unchanged.
static std::string prettyName(const std::string& name) {
  size_t first = name.find('$');
  if (first == std::string::npos || first == 0) return name;
  if (name.size() < first + 10 || name[first + 9] != '$') return name;
  for (size_t i = first + 1; i < first + 9; i++)
    if (!std::isxdigit((unsigned char)name[i])) return name;
  return name.substr(0, first) + "." + name.substr(first + 10);
}

// ------------------------------------------------------------------ types

enum class TypeKind { Int, Float, Bool, Str, List, Map, Record, Void, Unknown };

struct Type {
  TypeKind kind = TypeKind::Unknown;
  std::shared_ptr<Type> elem;   // for List
  std::string record;           // for Record
  static Type simple(TypeKind k) { Type t; t.kind = k; return t; }
  static Type listOf(Type e) {
    Type t; t.kind = TypeKind::List; t.elem = std::make_shared<Type>(e); return t;
  }
  static Type mapOf(Type e) {  // map str e: keys are always str
    Type t; t.kind = TypeKind::Map; t.elem = std::make_shared<Type>(e); return t;
  }
  static Type recordOf(const std::string& name) {
    Type t; t.kind = TypeKind::Record; t.record = name; return t;
  }
  bool isNumeric() const { return kind == TypeKind::Int || kind == TypeKind::Float; }
  std::string str() const {
    switch (kind) {
      case TypeKind::Int: return "int";
      case TypeKind::Float: return "float";
      case TypeKind::Bool: return "bool";
      case TypeKind::Str: return "str";
      case TypeKind::Void: return "nothing";
      case TypeKind::List: return "list " + (elem ? elem->str() : std::string("?"));
      case TypeKind::Map: return "map str " + (elem ? elem->str() : std::string("?"));
      case TypeKind::Record: return prettyName(record);
      default: return "?";
    }
  }
};

static bool typeEq(const Type& a, const Type& b) {
  if (a.kind != b.kind) return false;
  if (a.kind == TypeKind::List || a.kind == TypeKind::Map)
    return a.elem && b.elem && typeEq(*a.elem, *b.elem);
  if (a.kind == TypeKind::Record) return a.record == b.record;
  return true;
}
// Can a value of type `from` be stored in a place of type `to`?
static bool assignable(const Type& to, const Type& from) {
  if (typeEq(to, from)) return true;
  if (to.kind == TypeKind::Float && from.kind == TypeKind::Int) return true;
  return false;
}

// ------------------------------------------------------------------ lexer

enum class Tok {
  End, Newline, Ident, IntLit, FloatLit, StrLit,
  Plus, Minus, Star, Slash, Percent,
  EqEq, NotEq, Lt, Gt, LtEq, GtEq, Assign,
  PlusEq, MinusEq, StarEq, SlashEq,
  LParen, RParen, LBracket, RBracket, Comma, Dot, DotDot, DotDotEq,
  Colon, LBrace, RBrace,
};

struct StrPart { bool isExpr; std::string text; };

struct Token {
  Tok kind;
  std::string text;              // identifier or literal text
  int64_t intVal = 0;
  double floatVal = 0;
  std::vector<StrPart> parts;    // for StrLit
  int line = 1, col = 1;
};

static const std::set<std::string> kKeywords = {
    "start", "end", "fun", "ret", "var", "fix", "if", "else", "for",
    "while", "break", "continue", "import", "type", "out", "ask",
    "and", "or", "not", "true", "false", "try", "fail"};

struct Lexer {
  std::string file;
  std::string src;
  std::vector<std::string> lines;
  size_t pos = 0;
  int line = 1, col = 1;

  // registerSource is false for the interpolation sub-lexer: it lexes
  // a fragment of a line, and must not overwrite the real source
  // lines recorded for the file (later errors would lose their
  // source line and caret).
  Lexer(std::string f, std::string s, bool registerSource = true)
      : file(std::move(f)), src(std::move(s)) {
    std::istringstream in(src);
    std::string l;
    while (std::getline(in, l)) lines.push_back(l);
    if (lines.empty()) lines.push_back("");
    if (registerSource) g_sourceLines[file] = lines;
  }
  std::string srcLine(int ln) const {
    if (ln >= 1 && ln <= (int)lines.size()) return lines[ln - 1];
    return "";
  }
  [[noreturn]] void error(int ln, int cl, const std::string& msg) const {
    fail(file, ln, cl, msg, srcLine(ln));
  }
  char peek(size_t off = 0) const {
    return pos + off < src.size() ? src[pos + off] : '\0';
  }
  char get() {
    char c = peek();
    if (c) { pos++; if (c == '\n') { line++; col = 1; } else col++; }
    return c;
  }

  std::vector<Token> run() {
    std::vector<Token> out;
    for (;;) {
      // Skip spaces/tabs/CR and comments, but keep newlines.
      for (;;) {
        char c = peek();
        if (c == ' ' || c == '\t' || c == '\r') { get(); continue; }
        if (c == '/' && peek(1) == '/') {
          while (peek() && peek() != '\n') get();
          continue;
        }
        break;
      }
      Token t;
      t.line = line; t.col = col;
      char c = peek();
      if (!c) { t.kind = Tok::End; out.push_back(t); break; }
      if (c == '\n') { get(); t.kind = Tok::Newline; out.push_back(t); continue; }
      if (std::isalpha((unsigned char)c) || c == '_') {
        std::string s;
        while (std::isalnum((unsigned char)peek()) || peek() == '_') s += get();
        t.kind = Tok::Ident; t.text = s; out.push_back(t); continue;
      }
      if (std::isdigit((unsigned char)c)) {
        std::string s;
        bool isFloat = false;
        while (std::isdigit((unsigned char)peek())) s += get();
        // A '.' starts a fraction only if a digit follows (1..10 is a range).
        if (peek() == '.' && std::isdigit((unsigned char)peek(1))) {
          isFloat = true; s += get();
          while (std::isdigit((unsigned char)peek())) s += get();
        }
        if (peek() == 'e' || peek() == 'E') {
          size_t save = pos; int sl = line, sc = col;
          std::string es; es += get();
          if (peek() == '+' || peek() == '-') es += get();
          if (std::isdigit((unsigned char)peek())) {
            isFloat = true;
            while (std::isdigit((unsigned char)peek())) es += get();
            s += es;
          } else { pos = save; line = sl; col = sc; }
        }
        t.text = s;
        if (isFloat) { t.kind = Tok::FloatLit; t.floatVal = std::strtod(s.c_str(), nullptr); }
        else {
          t.kind = Tok::IntLit;
          try { t.intVal = std::stoll(s); }
          catch (...) { error(t.line, t.col, "integer literal is too large: " + s); }
        }
        out.push_back(t); continue;
      }
      if (c == '"') {
        get();
        t.kind = Tok::StrLit;
        std::string cur;
        for (;;) {
          char ch = peek();
          if (!ch || ch == '\n') error(t.line, t.col, "string is not closed with a quote");
          if (ch == '"') { get(); break; }
          if (ch == '\\') {
            get();
            char e = get();
            switch (e) {
              case 'n': cur += '\n'; break;
              case 't': cur += '\t'; break;
              case 'r': cur += '\r'; break;
              case '"': cur += '"'; break;
              case '\\': cur += '\\'; break;
              case '{': cur += '{'; break;
              case '}': cur += '}'; break;
              default: error(line, col, std::string("unknown escape '\\") + e + "' in string");
            }
            continue;
          }
          if (ch == '{') {
            // Interpolation: capture until matching '}' (no nested strings).
            if (!cur.empty()) { t.parts.push_back({false, cur}); cur.clear(); }
            get();
            std::string expr;
            int depth = 1;
            for (;;) {
              char e = peek();
              if (!e || e == '\n') error(t.line, t.col, "interpolation { is not closed with }");
              if (e == '{') depth++;
              if (e == '}') { depth--; if (depth == 0) { get(); break; } }
              expr += get();
            }
            if (expr.empty()) error(t.line, t.col, "empty {} in string");
            t.parts.push_back({true, expr});
            continue;
          }
          cur += get();
        }
        if (!cur.empty() || t.parts.empty()) t.parts.push_back({false, cur});
        out.push_back(t); continue;
      }
      auto two = [&](const char* s, Tok k) -> bool {
        if (peek() == s[0] && peek(1) == s[1]) {
          get(); get(); t.kind = k; out.push_back(t); return true;
        }
        return false;
      };
      if (peek() == '.' && peek(1) == '.' && peek(2) == '=') {
        get(); get(); get(); t.kind = Tok::DotDotEq; out.push_back(t); continue;
      }
      if (two("..", Tok::DotDot) || two("==", Tok::EqEq) || two("!=", Tok::NotEq) ||
          two("<=", Tok::LtEq) || two(">=", Tok::GtEq) || two("+=", Tok::PlusEq) ||
          two("-=", Tok::MinusEq) || two("*=", Tok::StarEq) || two("/=", Tok::SlashEq))
        continue;
      get();
      switch (c) {
        case '+': t.kind = Tok::Plus; break;
        case '-': t.kind = Tok::Minus; break;
        case '*': t.kind = Tok::Star; break;
        case '/': t.kind = Tok::Slash; break;
        case '%': t.kind = Tok::Percent; break;
        case '<': t.kind = Tok::Lt; break;
        case '>': t.kind = Tok::Gt; break;
        case '=': t.kind = Tok::Assign; break;
        case '(': t.kind = Tok::LParen; break;
        case ')': t.kind = Tok::RParen; break;
        case '[': t.kind = Tok::LBracket; break;
        case ']': t.kind = Tok::RBracket; break;
        case ',': t.kind = Tok::Comma; break;
        case '.': t.kind = Tok::Dot; break;
        case ':': t.kind = Tok::Colon; break;
        case '{': t.kind = Tok::LBrace; break;
        case '}': t.kind = Tok::RBrace; break;
        default:
          error(t.line, t.col, std::string("unexpected character '") + c + "'");
      }
      out.push_back(t);
    }
    return out;
  }
};

// ------------------------------------------------------------------ AST

struct Symbol {
  std::string name;
  Type type;
  bool fix = false;
  enum Kind { Local, Global } kind = Local;
  int index = -1;      // global slot index, or local declaration order
  int reg = -1;        // assigned register (codegen) or -1 for stack slot
  int slot = -1;       // stack slot (codegen)
  bool nonneg = false; // optimizer-proven >= 0 wherever read
};

struct Expr;
using ExprPtr = std::shared_ptr<Expr>;

struct Expr {
  enum Kind {
    IntLit, FloatLit, BoolLit, StrLit, Interp, Ident, ListLit, RecordLit,
    Call, ModuleCall, ModuleConst, Field, Index, Unary, Binary, Ask, Cond
  } kind;
  int line = 1, col = 1;
  std::string file;
  Type type;                       // filled by checker
  int64_t intVal = 0;
  double floatVal = 0;
  bool boolVal = false;
  std::string text;                // string literal / name / operator / module
  std::string text2;               // field or function name for module calls
  std::vector<ExprPtr> args;       // operands / call args / list elements
  std::vector<std::pair<std::string, ExprPtr>> fields;  // record literal
  std::shared_ptr<Symbol> symbol;  // for Ident
  int astDepth = 1;                // depth of this subtree (parser-set)

  // A flat operator chain is a left-deep tree thousands of nodes
  // deep; the default shared_ptr destructor chain would recurse
  // that deep and overflow the stack. Dismantle uniquely-owned
  // children iteratively instead. Shared children (optimizer
  // substitution) are left for their other owner.
  ~Expr() {
    if (args.empty() && fields.empty()) return;
    std::vector<ExprPtr> stack;
    for (auto& a : args) stack.push_back(std::move(a));
    for (auto& f : fields) stack.push_back(std::move(f.second));
    args.clear();
    fields.clear();
    while (!stack.empty()) {
      ExprPtr p = std::move(stack.back());
      stack.pop_back();
      if (!p || p.use_count() != 1) continue;
      for (auto& a : p->args) stack.push_back(std::move(a));
      for (auto& f : p->fields) stack.push_back(std::move(f.second));
      p->args.clear();
      p->fields.clear();
      // p is released here with no children: shallow destruction.
    }
  }
};

struct Stmt;
using StmtPtr = std::shared_ptr<Stmt>;

struct Stmt {
  enum Kind {
    VarDecl, Assign, CompoundAssign, Out, ExprStmt, If, While, ForRange,
    ForList, Break, Continue, Ret, Try, Fail
  } kind;
  int line = 1, col = 1;
  std::string file;
  std::string name;                // variable / loop variable name
  std::string op;                  // compound assignment operator
  Type declaredType;               // VarDecl annotation (Unknown = infer)
  bool isFix = false;
  ExprPtr expr;                    // initializer / value / condition / iterable
  ExprPtr expr2;                   // range end
  bool inclusive = false;          // range ..=
  ExprPtr target;                  // assignment target
  std::vector<StmtPtr> body;
  std::vector<std::pair<ExprPtr, std::vector<StmtPtr>>> elseIfs;
  std::vector<StmtPtr> elseBody;
  bool hasElse = false;
  std::shared_ptr<Symbol> symbol;        // declared / loop variable
  std::shared_ptr<Symbol> hidden;        // hidden end/index variable (loops)
  std::shared_ptr<Symbol> hidden2;       // hidden list variable (for-list)
  std::shared_ptr<Symbol> hidden3;       // hidden list length (for-list)
  std::shared_ptr<Symbol> hidden4;       // hidden elements pointer (for-list)
};

struct Param { std::string name; Type type; int line, col; std::string file; };

struct FuncDecl {
  std::string name;
  bool isPub = false;  // exported through a namespace alias
  std::vector<Param> params;
  Type returnType = Type::simple(TypeKind::Void);
  std::vector<StmtPtr> body;
  int line = 1, col = 1;
  std::string file;
  std::vector<std::shared_ptr<Symbol>> localsInOrder;  // filled by checker
  bool pure = false;  // optimizer purity analysis (codegen CSE)
};

struct RecordDecl {
  std::string name;
  bool isPub = false;
  std::vector<std::pair<std::string, Type>> fields;
  int line = 1, col = 1;
  std::string file;
  int fieldIndex(const std::string& f) const {
    for (int i = 0; i < (int)fields.size(); i++)
      if (fields[i].first == f) return i;
    return -1;
  }
};

struct GlobalDecl {
  std::string name;
  Type declaredType;
  bool isFix = false;
  bool isPub = false;
  ExprPtr init;
  int line = 1, col = 1;
  std::string file;
  std::shared_ptr<Symbol> symbol;
};

struct FileImport {
  std::string path;  // as written in the import string
  int line = 1, col = 1;
  std::string file;  // importing file
  // Namespaced imports: import "mathx.born" as mathx, or a package
  // import import "mathx" [as mx] (path is then the package name
  // and alias defaults to it). Plain file imports have no alias.
  std::string alias;
  int aliasLine = 1, aliasCol = 1;
  bool namespaced = false;
  bool package = false;
  // Direct URL import: import "https://github.com/user/repo"
  // (path is the full spec, optionally with @ref). Resolved
  // through the package system by the CLI (see Loader).
  bool url = false;
};

struct Program {
  std::set<std::string> imports;
  // Std module imports in first-import order (children merged
  // before the importing file, as in the Born loader); the wasm
  // backend reports the first unsupported module in this order.
  std::vector<std::string> importOrder;
  // Built-in module imports are per file: a file may use fs only if
  // that file itself says import fs.
  std::map<std::string, std::set<std::string>> importsByFile;
  std::vector<FileImport> fileImports;
  std::vector<GlobalDecl> globals;
  std::map<std::string, RecordDecl> records;
  std::vector<std::string> recordOrder;
  std::map<std::string, FuncDecl> functions;
  std::vector<std::string> functionOrder;
  std::vector<StmtPtr> startBody;
  bool hasStart = false;
  int startLine = 1;
};

// ------------------------------------------------------------------ parser

// Direct URL imports (3.3.0): import "https://github.com/u/r"
// (optionally @ref, optionally `as alias`). Mirrors
// isUrlImportSpec / urlImportAlias in src-born/common.born.
static bool isUrlImportSpec(const std::string& path) {
  return path.find("://") != std::string::npos ||
         path.rfind("git@", 0) == 0;
}
static bool isStdModuleName(const std::string& name) {
  static const std::set<std::string> modules = {
      "fs", "net", "json", "math", "time", "str", "os", "bit", "gc",
      "gui", "thread", "server", "crypto", "db", "regex", "zip",
      "csv", "audio", "notify", "game", "ffi", "socket", "stream",
      "raw"};
  return modules.count(name) != 0;
}
// Default alias / package name for a URL import spec: the repo
// basename without any @ref or .git, lowercased, with anything
// outside [a-z0-9_] turned into "_" and leading non-letters
// dropped. "" when nothing usable remains or the result would
// collide with a standard module or keyword.
static std::string urlImportAlias(const std::string& spec) {
  std::string s = spec;
  size_t lastSlash = s.rfind('/');
  size_t at = s.rfind('@');
  if (at != std::string::npos &&
      (lastSlash == std::string::npos || at > lastSlash))
    s = s.substr(0, at);
  while (s.size() > 1 && s.back() == '/') s.pop_back();
  if (s.size() >= 4 && s.substr(s.size() - 4) == ".git")
    s = s.substr(0, s.size() - 4);
  size_t cut = s.find_last_of("/:");
  std::string base =
      cut == std::string::npos ? s : s.substr(cut + 1);
  std::string joined;
  for (char c : base) {
    char lower = (char)std::tolower((unsigned char)c);
    if (std::islower((unsigned char)lower) ||
        std::isdigit((unsigned char)lower) || lower == '_')
      joined += lower;
    else
      joined += '_';
  }
  size_t startPos = 0;
  while (startPos < joined.size() &&
         !std::islower((unsigned char)joined[startPos]))
    startPos++;
  std::string result = joined.substr(startPos);
  if (result.empty() || isStdModuleName(result) ||
      kKeywords.count(result))
    return "";
  return result;
}

struct Parser {
  std::string file;
  Lexer& lexer;
  std::vector<Token> toks;
  size_t pos = 0;
  int depth = 0;  // current recursive nesting (see kMaxNesting)
  std::set<std::string> importAliases;  // namespace aliases in this file

  Parser(std::string f, Lexer& lx, std::vector<Token> t)
      : file(std::move(f)), lexer(lx), toks(std::move(t)) {}

  // RAII nesting guard: every recursive parse step (nested
  // expression, block, type, unary/not) holds one of these, so the
  // total parser stack stays bounded no matter how constructs mix.
  struct Guard {
    Parser& p;
    Guard(Parser& pp, const Token& t) : p(pp) {
      if (++p.depth > kMaxNesting)
        p.error(t, "program is nested too deeply (limit " +
                       std::to_string(kMaxNesting) +
                       " levels); split it into smaller pieces");
    }
    ~Guard() { p.depth--; }
  };
  // Record the subtree depth of a finished node and enforce the AST
  // depth cap. This is what bounds flat left-deep chains, which the
  // nesting guard cannot see because the parser builds them in a
  // loop. Children already carry their depths.
  ExprPtr finish(ExprPtr e) {
    int d = 1;
    for (auto& a : e->args) d = std::max(d, a->astDepth + 1);
    for (auto& f : e->fields) d = std::max(d, f.second->astDepth + 1);
    e->astDepth = d;
    if (d > kMaxExprDepth)
      fail(file, e->line, e->col,
           "expression is too deep (limit " +
               std::to_string(kMaxExprDepth) +
               " levels); split it into smaller pieces",
           lexer.srcLine(e->line));
    return e;
  }

  const Token& cur() const { return toks[pos]; }
  const Token& peekAt(size_t off) const {
    return toks[std::min(pos + off, toks.size() - 1)];
  }
  Token take() { return toks[pos++]; }
  bool isKw(const char* kw) const {
    return cur().kind == Tok::Ident && cur().text == kw;
  }
  bool eatKw(const char* kw) { if (isKw(kw)) { pos++; return true; } return false; }
  bool eat(Tok k) { if (cur().kind == k) { pos++; return true; } return false; }
  [[noreturn]] void error(const Token& t, const std::string& msg) const {
    fail(file, t.line, t.col, msg, lexer.srcLine(t.line));
  }
  void expect(Tok k, const std::string& what) {
    if (cur().kind != k) error(cur(), "expected " + what);
    pos++;
  }
  void expectKw(const char* kw) {
    if (!isKw(kw)) error(cur(), std::string("expected '") + kw + "'");
    pos++;
  }
  void skipNewlines() { while (cur().kind == Tok::Newline) pos++; }
  void endOfLine() {
    if (cur().kind == Tok::Newline) { skipNewlines(); return; }
    if (cur().kind == Tok::End || isKw("end") || isKw("else")) return;
    error(cur(), "expected end of line");
  }
  std::string expectName(const std::string& what) {
    if (cur().kind != Tok::Ident || kKeywords.count(cur().text))
      error(cur(), "expected " + what + " name");
    return take().text;
  }

  Type parseType() {
    Token t = cur();
    if (isKw("list")) {
      // 'list' is not a keyword; handled below as identifier.
    }
    if (cur().kind == Tok::Ident && cur().text == "list") {
      take();
      Guard guard(*this, t);
      return Type::listOf(parseType());
    }
    if (cur().kind == Tok::Ident && cur().text == "map") {
      take();
      Guard guard(*this, t);
      Type key = parseType();
      if (key.kind != TypeKind::Str)
        error(t, "map keys are str; write: map str int");
      return Type::mapOf(parseType());
    }
    if (cur().kind != Tok::Ident) error(t, "expected a type (int, float, bool, str, list ..., or a type name)");
    std::string name = take().text;
    if (name == "int") return Type::simple(TypeKind::Int);
    if (name == "float") return Type::simple(TypeKind::Float);
    if (name == "bool") return Type::simple(TypeKind::Bool);
    if (name == "str") return Type::simple(TypeKind::Str);
    // Namespaced record type: alias.Point. The dotted name is
    // rewritten to the module instance's internal name by the
    // loader, which checks the alias and the pub marker.
    if (cur().kind == Tok::Dot && peekAt(1).kind == Tok::Ident &&
        !kKeywords.count(peekAt(1).text)) {
      take();  // dot
      name += "." + take().text;
    }
    return Type::recordOf(name);
  }
  bool startsType() const {
    if (cur().kind != Tok::Ident) return false;
    const std::string& s = cur().text;
    if (s == "int" || s == "float" || s == "bool" || s == "str" ||
        s == "list" || s == "map" ||
        (!s.empty() && std::isupper((unsigned char)s[0])))
      return true;
    // alias.Point annotation (the alias starts lowercase).
    return peekAt(1).kind == Tok::Dot && peekAt(2).kind == Tok::Ident;
  }

  // isMain: this is the program's main file (the only file that may
  // contain start). requireStart: false only for `born fmt`, which
  // formats one file without judging whether it is a whole program.
  Program parseProgram(bool isMain = true, bool requireStart = true) {
    Program prog;
    // Record this file even when it imports no std module, so the
    // checker enforces per-file imports for it too (a file that
    // never says `import fs` may not use fs just because another
    // file imported it).
    prog.importsByFile[file];
    skipNewlines();
    while (cur().kind != Tok::End) {
      if (isKw("import")) {
        take();
        Token t = cur();
        if (t.kind == Tok::StrLit) {
          // User module: import "helper.born" (relative to this file).
          take();
          std::string path;
          for (auto& part : t.parts) {
            if (part.isExpr)
              error(t, "import path must be a plain string, like: import \"helper.born\"");
            path += part.text;
          }
          bool isBornFile = path.size() >= 6 &&
                            path.substr(path.size() - 5) == ".born";
          FileImport imp;
          imp.path = path;
          imp.line = t.line; imp.col = t.col; imp.file = file;
          imp.aliasLine = t.line; imp.aliasCol = t.col;
          if (isUrlImportSpec(path)) {
            // Direct URL import: the alias defaults to the
            // sanitized repo name; `as alias` below may rename it.
            imp.url = true;
            imp.package = true;
            imp.namespaced = true;
            imp.alias = urlImportAlias(path);
            if (imp.alias.empty() && !isKw("as"))
              error(t, "cannot derive a module name from '" + path +
                           "'; add an alias, like: import \"" + path +
                           "\" as mylib");
          } else if (!isBornFile) {
            // Not a file: a package import, import "mathx". A path
            // with a slash or a dot was meant as a file.
            bool packageName = !path.empty() &&
                std::islower((unsigned char)path[0]);
            for (char c : path)
              if (!std::islower((unsigned char)c) &&
                  !std::isdigit((unsigned char)c) && c != '_')
                packageName = false;
            if (!packageName)
              error(t, "imported file must be a .born file: import \"" +
                           path +
                           "\" (for a package write: import "
                           "\"mathx\", or import a git URL directly: "
                           "import \"https://github.com/user/mathx\")");
            imp.package = true;
            imp.namespaced = true;
            imp.alias = path;
          }
          if (isKw("as")) {
            take();
            Token at = cur();
            if (at.kind != Tok::Ident)
              error(at, "expected an import alias after 'as', like: "
                        "import \"mathx.born\" as mathx");
            if (kKeywords.count(at.text))
              error(at, "import alias '" + at.text +
                            "' is a keyword; pick another alias");
            take();
            static const std::set<std::string> stdModules = {
                "fs", "net", "json", "math", "time", "str", "os",
                "bit", "gc", "gui", "thread", "server", "crypto",
                "db", "regex", "zip", "csv", "audio", "notify",
                "game", "ffi", "socket", "stream", "big", "dec", "raw"};
            if (stdModules.count(at.text))
              error(at, "import alias '" + at.text +
                            "' is a standard library module name; "
                            "pick another alias");
            imp.alias = at.text;
            imp.aliasLine = at.line; imp.aliasCol = at.col;
            imp.namespaced = true;
          }
          if (imp.namespaced) {
            static const std::set<std::string> stdModules = {
                "fs", "net", "json", "math", "time", "str", "os",
                "bit", "gc", "gui", "thread", "server", "crypto",
                "db", "regex", "zip", "csv", "audio", "notify",
                "game", "ffi", "socket", "stream", "big", "dec", "raw"};
            if (stdModules.count(imp.alias))
              error(t, "import alias '" + imp.alias +
                           "' is a standard library module name; "
                           "import it with another alias, like: "
                           "import \"" + path + "\" as " + path + "x");
            if (!importAliases.insert(imp.alias).second)
              error(t, "import alias '" + imp.alias +
                           "' is already used in this file");
          }
          prog.fileImports.push_back(imp);
          endOfLine();
          skipNewlines();
          continue;
        }
        std::string mod = expectName("module");
        static const std::set<std::string> known = {"fs", "net", "json", "math", "time", "str", "os", "bit", "gc", "gui", "thread", "server", "crypto", "db", "regex", "zip", "csv", "audio", "notify", "game", "ffi", "socket", "stream", "big", "dec", "raw"};
        if (mod == "raw" && !gAllowRaw)
          error(t, "module 'raw' is runtime-only (it exists so the Born "
                   "runtime itself can be written in Born); normal "
                   "programs cannot import it");
        if (!known.count(mod))
          error(t, "unknown module '" + mod +
                       "' (modules are: fs, net, json, math, time, str, os, bit, gc, gui, thread, server, crypto, db, regex, zip, csv, audio, notify, game, ffi, socket, stream, big, dec; "
                       "for your own file write: import \"helper.born\")");
        prog.imports.insert(mod);
        if (std::find(prog.importOrder.begin(), prog.importOrder.end(),
                      mod) == prog.importOrder.end())
          prog.importOrder.push_back(mod);
        prog.importsByFile[file].insert(mod);
        endOfLine();
      } else if (isKw("pub") &&
                 (peekAt(1).text == "type" || peekAt(1).text == "fun" ||
                  peekAt(1).text == "var" || peekAt(1).text == "fix") &&
                 peekAt(1).kind == Tok::Ident) {
        // pub is contextual (not a keyword): it exports the
        // declaration after it through a namespace alias.
        take();  // pub
        if (isKw("type")) parseRecord(prog, true);
        else if (isKw("fun")) parseFunction(prog, true);
        else parseGlobal(prog, true);
      } else if (isKw("type")) {
        parseRecord(prog);
      } else if (isKw("fun")) {
        parseFunction(prog);
      } else if (isKw("start")) {
        Token t = take();
        if (!isMain)
          error(t, "an imported file cannot have a start block; start "
                   "belongs in the main file");
        if (prog.hasStart) error(t, "program already has a start block");
        prog.hasStart = true;
        prog.startLine = t.line;
        endOfLine();
        prog.startBody = parseBlock();
        expectKw("end");
        endOfLine();
      } else if (isKw("var") || isKw("fix")) {
        parseGlobal(prog);
      } else {
        error(cur(), "expected import, type, fun, var, fix, or start at top level");
      }
      skipNewlines();
    }
    if (!prog.hasStart && requireStart)
      error(cur(), "program has no start block (every Born program runs inside start ... end)");
    return prog;
  }

  void parseRecord(Program& prog, bool isPub = false) {
    Token t = take();  // type
    RecordDecl rec;
    rec.isPub = isPub;
    rec.line = t.line; rec.col = t.col; rec.file = file;
    rec.name = expectName("type");
    if (prog.records.count(rec.name)) error(t, "type '" + prettyName(rec.name) + "' is already defined");
    endOfLine();
    skipNewlines();
    while (!isKw("end")) {
      if (cur().kind == Tok::End) error(cur(), "type '" + prettyName(rec.name) + "' is missing its end");
      Token ft = cur();
      std::string fname = expectName("field");
      Type ftype = parseType();
      for (auto& f : rec.fields)
        if (f.first == fname) error(ft, "field '" + fname + "' is defined twice");
      rec.fields.push_back({fname, ftype});
      endOfLine();
      skipNewlines();
    }
    take();  // end
    endOfLine();
    prog.recordOrder.push_back(rec.name);
    prog.records[rec.name] = rec;
  }

  void parseGlobal(Program& prog, bool isPub = false) {
    Token t = cur();
    GlobalDecl g;
    g.isPub = isPub;
    g.line = t.line; g.col = t.col; g.file = file;
    g.isFix = isKw("fix");
    take();
    g.name = expectName("variable");
    if (startsType() && cur().text != "list")
      g.declaredType = parseType();
    else if (cur().kind == Tok::Ident && cur().text == "list" || cur().text == "map")
      g.declaredType = parseType();
    expect(Tok::Assign, "'=' and a value (globals need an initial value)");
    g.init = parseExpr();
    endOfLine();
    prog.globals.push_back(g);
  }

  void parseFunction(Program& prog, bool isPub = false) {
    Token t = take();  // fun
    FuncDecl fn;
    fn.isPub = isPub;
    fn.line = t.line; fn.col = t.col; fn.file = file;
    fn.name = expectName("function");
    if (prog.functions.count(fn.name)) error(t, "function '" + prettyName(fn.name) + "' is already defined");
    expect(Tok::LParen, "'(' after function name");
    skipNewlines();
    if (cur().kind != Tok::RParen) {
      for (;;) {
        Token pt = cur();
        Param p;
        p.line = pt.line; p.col = pt.col; p.file = file;
        p.name = expectName("parameter");
        p.type = parseType();
        fn.params.push_back(p);
        skipNewlines();
        if (!eat(Tok::Comma)) break;
        skipNewlines();
      }
    }
    expect(Tok::RParen, "')' after parameters");
    if (startsType()) fn.returnType = parseType();
    endOfLine();
    fn.body = parseBlock();
    expectKw("end");
    endOfLine();
    prog.functionOrder.push_back(fn.name);
    prog.functions[fn.name] = fn;
  }

  // Statements until 'end' or 'else' (not consumed).
  std::vector<StmtPtr> parseBlock() {
    Guard guard(*this, cur());
    std::vector<StmtPtr> body;
    skipNewlines();
    while (cur().kind != Tok::End && !isKw("end") && !isKw("else")) {
      body.push_back(parseStatement());
      skipNewlines();
    }
    if (cur().kind == Tok::End) error(cur(), "block is missing its end");
    return body;
  }

  StmtPtr makeStmt(Stmt::Kind k, const Token& t) {
    auto s = std::make_shared<Stmt>();
    s->kind = k; s->line = t.line; s->col = t.col; s->file = file;
    return s;
  }

  StmtPtr parseStatement() {
    Token t = cur();
    if (isKw("var") || isKw("fix")) {
      auto s = makeStmt(Stmt::VarDecl, t);
      s->isFix = isKw("fix");
      take();
      s->name = expectName("variable");
      if (cur().kind == Tok::Ident && cur().text == "list" || cur().text == "map")
        s->declaredType = parseType();
      else if (startsType())
        s->declaredType = parseType();
      if (eat(Tok::Assign)) s->expr = parseExpr();
      else if (s->isFix) error(t, "fix needs a value: fix " + s->name + " = ...");
      else if (s->declaredType.kind == TypeKind::Unknown)
        error(t, "var needs a value or a type: var " + s->name + " = ...");
      endOfLine();
      return s;
    }
    if (isKw("out")) {
      auto s = makeStmt(Stmt::Out, t);
      take();
      if (cur().kind != Tok::Newline && cur().kind != Tok::End &&
          !isKw("end") && !isKw("else"))
        s->expr = parseExpr();
      endOfLine();
      return s;
    }
    if (isKw("ret")) {
      auto s = makeStmt(Stmt::Ret, t);
      take();
      if (cur().kind != Tok::Newline && cur().kind != Tok::End &&
          !isKw("end") && !isKw("else"))
        s->expr = parseExpr();
      endOfLine();
      return s;
    }
    if (isKw("if")) {
      auto s = makeStmt(Stmt::If, t);
      take();
      s->expr = parseExpr();
      endOfLine();
      s->body = parseBlock();
      while (isKw("else")) {
        take();
        if (eatKw("if")) {
          ExprPtr cond = parseExpr();
          endOfLine();
          auto blk = parseBlock();
          s->elseIfs.push_back({cond, blk});
        } else {
          endOfLine();
          s->hasElse = true;
          s->elseBody = parseBlock();
          break;
        }
      }
      expectKw("end");
      endOfLine();
      return s;
    }
    if (isKw("while")) {
      auto s = makeStmt(Stmt::While, t);
      take();
      s->expr = parseExpr();
      endOfLine();
      s->body = parseBlock();
      expectKw("end");
      endOfLine();
      return s;
    }
    if (isKw("for")) {
      take();
      std::string varName = expectName("loop variable");
      expectKw("in");
      ExprPtr first = parseExpr();
      StmtPtr s;
      if (cur().kind == Tok::DotDot || cur().kind == Tok::DotDotEq) {
        s = makeStmt(Stmt::ForRange, t);
        s->inclusive = cur().kind == Tok::DotDotEq;
        take();
        s->expr = first;
        s->expr2 = parseExpr();
      } else {
        s = makeStmt(Stmt::ForList, t);
        s->expr = first;
      }
      s->name = varName;
      endOfLine();
      s->body = parseBlock();
      expectKw("end");
      endOfLine();
      return s;
    }
    if (isKw("try")) {
      auto s = makeStmt(Stmt::Try, t);
      take();
      endOfLine();
      s->body = parseBlock();
      if (!isKw("else"))
        error(cur(), "try needs an else block for the error: "
                     "try ... else err ... end");
      take();  // else
      s->name = expectName("error variable");
      endOfLine();
      s->hasElse = true;
      s->elseBody = parseBlock();
      expectKw("end");
      endOfLine();
      return s;
    }
    if (isKw("fail")) {
      auto s = makeStmt(Stmt::Fail, t);
      take();
      s->expr = parseExpr();
      endOfLine();
      return s;
    }
    if (isKw("break")) { take(); endOfLine(); return makeStmt(Stmt::Break, t); }
    if (isKw("continue")) { take(); endOfLine(); return makeStmt(Stmt::Continue, t); }
    // Assignment or expression statement.
    ExprPtr e = parseExpr();
    if (cur().kind == Tok::Assign || cur().kind == Tok::PlusEq ||
        cur().kind == Tok::MinusEq || cur().kind == Tok::StarEq ||
        cur().kind == Tok::SlashEq) {
      Token op = take();
      auto s = makeStmt(op.kind == Tok::Assign ? Stmt::Assign : Stmt::CompoundAssign, t);
      s->target = e;
      s->op = op.kind == Tok::PlusEq ? "+" : op.kind == Tok::MinusEq ? "-"
              : op.kind == Tok::StarEq ? "*" : "/";
      s->expr = parseExpr();
      endOfLine();
      return s;
    }
    auto s = makeStmt(Stmt::ExprStmt, t);
    s->expr = e;
    endOfLine();
    return s;
  }

  ExprPtr makeExpr(Expr::Kind k, const Token& t) {
    auto e = std::make_shared<Expr>();
    e->kind = k; e->line = t.line; e->col = t.col; e->file = file;
    return e;
  }

  ExprPtr parseExpr() {
    Guard guard(*this, cur());
    return parseOr();
  }
  ExprPtr parseOr() {
    ExprPtr left = parseAnd();
    while (isKw("or")) {
      Token t = take();
      auto e = makeExpr(Expr::Binary, t);
      e->text = "or";
      e->args = {left, parseAnd()};
      left = finish(e);
    }
    return left;
  }
  ExprPtr parseAnd() {
    ExprPtr left = parseNot();
    while (isKw("and")) {
      Token t = take();
      auto e = makeExpr(Expr::Binary, t);
      e->text = "and";
      e->args = {left, parseNot()};
      left = finish(e);
    }
    return left;
  }
  ExprPtr parseNot() {
    if (isKw("not")) {
      Token t = take();
      Guard guard(*this, t);
      auto e = makeExpr(Expr::Unary, t);
      e->text = "not";
      e->args = {parseNot()};
      return finish(e);
    }
    return parseCompare();
  }
  ExprPtr parseCompare() {
    ExprPtr left = parseAdd();
    for (;;) {
      std::string op;
      switch (cur().kind) {
        case Tok::EqEq: op = "=="; break;
        case Tok::NotEq: op = "!="; break;
        case Tok::Lt: op = "<"; break;
        case Tok::Gt: op = ">"; break;
        case Tok::LtEq: op = "<="; break;
        case Tok::GtEq: op = ">="; break;
        default: return left;
      }
      Token t = take();
      auto e = makeExpr(Expr::Binary, t);
      e->text = op;
      e->args = {left, parseAdd()};
      left = finish(e);
    }
  }
  ExprPtr parseAdd() {
    ExprPtr left = parseMul();
    while (cur().kind == Tok::Plus || cur().kind == Tok::Minus) {
      Token t = take();
      auto e = makeExpr(Expr::Binary, t);
      e->text = t.kind == Tok::Plus ? "+" : "-";
      e->args = {left, parseMul()};
      left = finish(e);
    }
    return left;
  }
  ExprPtr parseMul() {
    ExprPtr left = parseUnary();
    while (cur().kind == Tok::Star || cur().kind == Tok::Slash ||
           cur().kind == Tok::Percent) {
      Token t = take();
      auto e = makeExpr(Expr::Binary, t);
      e->text = t.kind == Tok::Star ? "*" : t.kind == Tok::Slash ? "/" : "%";
      e->args = {left, parseUnary()};
      left = finish(e);
    }
    return left;
  }
  ExprPtr parseUnary() {
    if (cur().kind == Tok::Minus) {
      Token t = take();
      Guard guard(*this, t);
      auto e = makeExpr(Expr::Unary, t);
      e->text = "-";
      e->args = {parseUnary()};
      return finish(e);
    }
    return parsePostfix();
  }
  ExprPtr parsePostfix() {
    ExprPtr e = parsePrimary();
    for (;;) {
      if (cur().kind == Tok::Dot) {
        Token t = take();
        std::string field = expectName("field");
        auto f = makeExpr(Expr::Field, t);
        f->text = field;
        f->args = {e};
        e = finish(f);
      } else if (cur().kind == Tok::LBracket) {
        Token t = take();
        skipNewlines();
        ExprPtr idx = parseExpr();
        skipNewlines();
        expect(Tok::RBracket, "']'");
        auto ix = makeExpr(Expr::Index, t);
        ix->args = {e, idx};
        e = finish(ix);
      } else break;
    }
    return e;
  }

  ExprPtr parseStringToken(const Token& t) {
    bool hasExpr = false;
    for (auto& p : t.parts) if (p.isExpr) hasExpr = true;
    if (!hasExpr) {
      auto e = makeExpr(Expr::StrLit, t);
      for (auto& p : t.parts) e->text += p.text;
      return e;
    }
    auto e = makeExpr(Expr::Interp, t);
    for (auto& p : t.parts) {
      if (!p.isExpr) {
        auto lit = makeExpr(Expr::StrLit, t);
        lit->text = p.text;
        e->args.push_back(lit);
      } else {
        // Parse the interpolation expression with a fresh lexer/parser.
        // The sub-lexer must not overwrite the file's source lines,
        // and the sub-parser inherits the nesting depth so nested
        // interpolation cannot recurse past the limit.
        Lexer subLexer(file, p.text, false);
        ExprPtr inner;
        try {
          Parser sub(file, subLexer, subLexer.run());
          sub.depth = depth;
          inner = sub.parseExpr();
        } catch (const CompileError& err) {
          // Report interpolation errors on the string's own line. A common
          // cause is a literal { that should be escaped as \{.
          error(t, "bad expression inside string {" + p.text + "}: " + err.message +
                       " (write \\{ for a literal brace)");
        }
        // Point every node of the interpolation at the string token so
        // checker errors report the right line and column.
        std::vector<ExprPtr> stack = {inner};
        while (!stack.empty()) {
          ExprPtr n = stack.back();
          stack.pop_back();
          n->line = t.line;
          n->col = t.col;
          for (auto& a : n->args) stack.push_back(a);
          for (auto& f : n->fields) stack.push_back(f.second);
        }
        e->args.push_back(inner);
      }
    }
    return finish(e);
  }

  ExprPtr parsePrimary() {
    Token t = cur();
    if (t.kind == Tok::IntLit) {
      take();
      auto e = makeExpr(Expr::IntLit, t);
      e->intVal = t.intVal;
      return e;
    }
    if (t.kind == Tok::FloatLit) {
      take();
      auto e = makeExpr(Expr::FloatLit, t);
      e->floatVal = t.floatVal;
      return e;
    }
    if (t.kind == Tok::StrLit) { take(); return parseStringToken(t); }
    if (isKw("true") || isKw("false")) {
      take();
      auto e = makeExpr(Expr::BoolLit, t);
      e->boolVal = t.text == "true";
      return e;
    }
    if (isKw("ask")) {
      take();
      auto e = makeExpr(Expr::Ask, t);
      // Optional prompt: a string literal or parenthesized expression.
      if (cur().kind == Tok::StrLit) {
        Token pt = take();
        e->args = {parseStringToken(pt)};
      } else if (cur().kind == Tok::LParen) {
        take(); skipNewlines();
        e->args = {parseExpr()};
        skipNewlines();
        expect(Tok::RParen, "')' after ask prompt");
      }
      return finish(e);
    }
    if (t.kind == Tok::LParen) {
      take(); skipNewlines();
      ExprPtr e = parseExpr();
      skipNewlines();
      expect(Tok::RParen, "')'");
      return e;
    }
    if (t.kind == Tok::LBracket) {
      take(); skipNewlines();
      auto e = makeExpr(Expr::ListLit, t);
      if (cur().kind != Tok::RBracket) {
        for (;;) {
          e->args.push_back(parseExpr());
          skipNewlines();
          if (!eat(Tok::Comma)) break;
          skipNewlines();
        }
      }
      skipNewlines();
      expect(Tok::RBracket, "']' after list");
      return finish(e);
    }
    if (t.kind == Tok::Ident && !kKeywords.count(t.text)) {
      take();
      std::string name = t.text;
      // Module call or constant: fs.read(...), math.PI
      static const std::set<std::string> modules = {"fs", "net", "json", "math", "time", "str", "os", "bit", "gc", "gui", "thread", "server", "crypto", "db", "regex", "zip", "csv", "audio", "notify", "game", "ffi", "socket", "stream", "big", "dec", "raw"};
      if (modules.count(name) && cur().kind == Tok::Dot &&
          peekAt(1).kind == Tok::Ident) {
        take();  // dot
        std::string member = take().text;
        if (cur().kind == Tok::LParen) {
          auto e = makeExpr(Expr::ModuleCall, t);
          e->text = name; e->text2 = member;
          e->args = parseCallArgs();
          return finish(e);
        }
        auto e = makeExpr(Expr::ModuleConst, t);
        e->text = name; e->text2 = member;
        return e;
      }
      // Namespaced call or record literal: mathx.describe(21),
      // mathx.Vec { x: 1, y: 2 }. The dotted name is rewritten by
      // the loader (which knows this file's import aliases); a
      // plain mathx.counter stays a Field node for the loader to
      // resolve or leave as a local's field.
      if (cur().kind == Tok::Dot && peekAt(1).kind == Tok::Ident &&
          !kKeywords.count(peekAt(1).text) &&
          (peekAt(2).kind == Tok::LParen ||
           peekAt(2).kind == Tok::LBrace)) {
        take();  // dot
        name += "." + take().text;
        if (cur().kind == Tok::LParen) {
          auto e = makeExpr(Expr::Call, t);
          e->text = name;
          e->args = parseCallArgs();
          return finish(e);
        }
      }
      // Record literal: Player { name: "Xay", hp: 100 }
      if (cur().kind == Tok::LBrace) {
        take(); skipNewlines();
        auto e = makeExpr(Expr::RecordLit, t);
        e->text = name;
        if (cur().kind != Tok::RBrace) {
          for (;;) {
            std::string fname = expectName("field");
            expect(Tok::Colon, "':' after field name");
            skipNewlines();
            ExprPtr val = parseExpr();
            e->fields.push_back({fname, val});
            skipNewlines();
            if (!eat(Tok::Comma)) break;
            skipNewlines();
          }
        }
        skipNewlines();
        expect(Tok::RBrace, "'}' after record fields");
        return finish(e);
      }
      // Function call.
      if (cur().kind == Tok::LParen) {
        auto e = makeExpr(Expr::Call, t);
        e->text = name;
        e->args = parseCallArgs();
        return finish(e);
      }
      auto e = makeExpr(Expr::Ident, t);
      e->text = name;
      return e;
    }
    error(t, "expected a value (number, string, name, or expression)");
  }

  std::vector<ExprPtr> parseCallArgs() {
    expect(Tok::LParen, "'('");
    skipNewlines();
    std::vector<ExprPtr> args;
    if (cur().kind != Tok::RParen) {
      for (;;) {
        args.push_back(parseExpr());
        skipNewlines();
        if (!eat(Tok::Comma)) break;
        skipNewlines();
      }
    }
    skipNewlines();
    expect(Tok::RParen, "')' after arguments");
    return args;
  }
};

// ------------------------------------------------------------------ checker

struct ModuleSig {
  std::vector<Type> params;
  Type ret;
  bool variadicNumeric = false;  // math.min/max/abs style handled specially
};

struct Checker {
  std::string file;  // main file (fallback for nodes without a file)
  Program& prog;
  std::vector<std::map<std::string, std::shared_ptr<Symbol>>> scopes;
  std::map<std::string, std::shared_ptr<Symbol>> globals;
  FuncDecl* currentFunc = nullptr;
  bool inStart = false;
  int loopDepth = 0;
  int exprDepth = 0;  // checkExpr recursion guard (belt and braces)
  std::vector<std::shared_ptr<Symbol>>* localsSink = nullptr;

  Checker(std::string f, Program& p) : file(std::move(f)), prog(p) {}

  [[noreturn]] void errorIn(const std::string& f, int line, int col,
                            const std::string& msg,
                            const std::string& suggestion = "") const {
    std::string useFile = f.empty() ? file : f;
    fail(useFile, line, col, msg, sourceLineOf(useFile, line), suggestion);
  }
  [[noreturn]] void error(int line, int col, const std::string& msg) const {
    errorIn(file, line, col, msg);
  }
  [[noreturn]] void errorAt(const Expr& e, const std::string& msg,
                            const std::string& suggestion = "") const {
    errorIn(e.file, e.line, e.col, msg, suggestion);
  }
  [[noreturn]] void errorAt(const Stmt& s, const std::string& msg) const {
    errorIn(s.file, s.line, s.col, msg);
  }

  void validateType(const Type& t, int line, int col,
                    const std::string& f = "") {
    if (t.kind == TypeKind::Record && !prog.records.count(t.record))
      errorIn(f, line, col, "unknown type '" + prettyName(t.record) + "'");
    if ((t.kind == TypeKind::List || t.kind == TypeKind::Map) && t.elem) validateType(*t.elem, line, col, f);
  }

  std::shared_ptr<Symbol> lookup(const std::string& name) {
    for (int i = (int)scopes.size() - 1; i >= 0; i--) {
      auto it = scopes[i].find(name);
      if (it != scopes[i].end()) return it->second;
    }
    auto it = globals.find(name);
    if (it != globals.end()) return it->second;
    return nullptr;
  }
  std::string suggestion(const std::string& name) {
    std::string best;
    int bestDist = 3;
    auto consider = [&](const std::string& cand) {
      // A suggestion must be within distance 2, so a candidate whose
      // length differs by more cannot qualify; skipping it also
      // keeps huge names out of the edit-distance DP entirely.
      if (name.size() > cand.size() + 2 || cand.size() > name.size() + 2)
        return;
      // Namespaced members have internal $-names; never suggest
      // one for an unqualified typo.
      if (cand.find('$') != std::string::npos) return;
      int d = editDistance(name, cand);
      if (d < bestDist) { bestDist = d; best = cand; }
    };
    for (auto& sc : scopes) for (auto& kv : sc) consider(kv.first);
    for (auto& kv : globals) consider(kv.first);
    for (auto& kv : prog.functions) consider(kv.first);
    return best;
  }

  void declareLocal(const Stmt& s, std::shared_ptr<Symbol> sym) {
    if (scopes.back().count(sym->name))
      errorAt(s, "'" + sym->name + "' is already declared in this block");
    scopes.back()[sym->name] = sym;
    if (localsSink) {
      sym->index = (int)localsSink->size();
      localsSink->push_back(sym);
    }
  }

  void run() {
    // Validate record field types.
    for (auto& name : prog.recordOrder) {
      auto& rec = prog.records[name];
      for (auto& f : rec.fields)
        validateType(f.second, rec.line, rec.col, rec.file);
    }
    // Globals: declare all first (forward references allowed), then check inits.
    int gidx = 0;
    for (auto& g : prog.globals) {
      if (globals.count(g.name))
        errorIn(g.file, g.line, g.col, "'" + prettyName(g.name) + "' is already declared");
      if (prog.functions.count(g.name) || prog.records.count(g.name))
        errorIn(g.file, g.line, g.col,
                "'" + prettyName(g.name) + "' is already used by a function or type");
      auto sym = std::make_shared<Symbol>();
      sym->name = g.name; sym->fix = g.isFix;
      sym->kind = Symbol::Global; sym->index = gidx++;
      sym->type = g.declaredType;
      g.symbol = sym;
      globals[g.name] = sym;
    }
    for (auto& g : prog.globals) {
      validateType(g.declaredType, g.line, g.col, g.file);
      Type initType = checkExpr(g.init, g.declaredType);
      if (g.declaredType.kind == TypeKind::Unknown) {
        if (initType.kind == TypeKind::Unknown)
          errorIn(g.file, g.line, g.col, "cannot tell the type of '" + prettyName(g.name) + "'; write it like: var " + g.name + " list int = []");
        g.symbol->type = initType;
      } else if (!assignable(g.declaredType, initType)) {
        errorIn(g.file, g.line, g.col, "'" + prettyName(g.name) + "' is " + g.declaredType.str() +
              " but the value is " + initType.str());
      }
    }
    // Functions.
    for (auto& name : prog.functionOrder) {
      FuncDecl& fn = prog.functions[name];
      if (fn.params.size() > 8)
        errorIn(fn.file, fn.line, fn.col,
                "function '" + prettyName(fn.name) + "' has more than 8 parameters");
      for (auto& p : fn.params) validateType(p.type, p.line, p.col, p.file);
      validateType(fn.returnType, fn.line, fn.col, fn.file);
      currentFunc = &fn;
      inStart = false;
      localsSink = &fn.localsInOrder;
      scopes.clear();
      scopes.push_back({});
      std::set<std::string> seen;
      for (auto& p : fn.params) {
        if (!seen.insert(p.name).second)
          errorIn(p.file, p.line, p.col, "parameter '" + p.name + "' is used twice");
        auto sym = std::make_shared<Symbol>();
        sym->name = p.name; sym->type = p.type; sym->kind = Symbol::Local;
        sym->index = (int)fn.localsInOrder.size();
        fn.localsInOrder.push_back(sym);
        scopes.back()[p.name] = sym;
      }
      checkBlock(fn.body);
      if (fn.returnType.kind != TypeKind::Void && !blockReturns(fn.body))
        errorIn(fn.file, fn.line, fn.col, "function '" + prettyName(fn.name) + "' must ret a " +
              fn.returnType.str() + " on every path");
      scopes.clear();
    }
    // Start block.
    currentFunc = nullptr;
    inStart = true;
    startLocals.clear();
    localsSink = &startLocals;
    scopes.clear();
    scopes.push_back({});
    checkBlock(prog.startBody);
    scopes.clear();
    localsSink = nullptr;
  }
  std::vector<std::shared_ptr<Symbol>> startLocals;

  bool blockReturns(const std::vector<StmtPtr>& body) {
    if (body.empty()) return false;
    const Stmt& last = *body.back();
    if (last.kind == Stmt::Ret || last.kind == Stmt::Fail) return true;
    if (last.kind == Stmt::Try)
      return blockReturns(last.body) && blockReturns(last.elseBody);
    if (last.kind == Stmt::If && last.hasElse) {
      if (!blockReturns(last.body) || !blockReturns(last.elseBody)) return false;
      for (auto& ei : last.elseIfs) if (!blockReturns(ei.second)) return false;
      return true;
    }
    return false;
  }

  void checkBlock(std::vector<StmtPtr>& body) {
    for (auto& s : body) checkStmt(s);
  }
  void checkScopedBlock(std::vector<StmtPtr>& body) {
    scopes.push_back({});
    checkBlock(body);
    scopes.pop_back();
  }

  void checkStmt(StmtPtr s) {
    switch (s->kind) {
      case Stmt::VarDecl: {
        validateType(s->declaredType, s->line, s->col, s->file);
        Type varType = s->declaredType;
        if (s->expr) {
          Type initType = checkExpr(s->expr, varType);
          if (varType.kind == TypeKind::Unknown) {
            if (initType.kind == TypeKind::Unknown)
              errorAt(*s, "cannot tell the type of '" + s->name + "'; write it like: var " + s->name + " list int = []");
            varType = initType;
          } else if (!assignable(varType, initType)) {
            errorAt(*s, "'" + s->name + "' is " + varType.str() +
                    " but the value is " + initType.str());
          }
        }
        if (varType.kind == TypeKind::Void)
          errorAt(*s, "'" + s->name + "' cannot hold nothing");
        auto sym = std::make_shared<Symbol>();
        sym->name = s->name; sym->type = varType; sym->fix = s->isFix;
        sym->kind = Symbol::Local;
        s->symbol = sym;
        declareLocal(*s, sym);
        break;
      }
      case Stmt::Assign:
      case Stmt::CompoundAssign: {
        Type targetType = checkLvalue(s->target, s->kind == Stmt::CompoundAssign);
        Type valueType = checkExpr(s->expr, targetType);
        if (s->kind == Stmt::Assign) {
          if (!assignable(targetType, valueType))
            errorAt(*s, "cannot put " + valueType.str() + " into " + targetType.str());
        } else {
          checkBinaryOp(*s, s->op, targetType, valueType);
        }
        break;
      }
      case Stmt::Out: {
        if (s->expr) {
          Type t = checkExpr(s->expr, Type());
          if (t.kind == TypeKind::Void) errorAt(*s, "out cannot print nothing");
          if (t.kind == TypeKind::List || t.kind == TypeKind::Map || t.kind == TypeKind::Record)
            errorAt(*s, "out cannot print a " + t.str() + " directly; print its parts");
        }
        break;
      }
      case Stmt::ExprStmt: {
        checkExpr(s->expr, Type());
        break;
      }
      case Stmt::If: {
        Type c = checkExpr(s->expr, Type());
        if (c.kind != TypeKind::Bool) errorAt(*s, "if condition must be bool, got " + c.str());
        checkScopedBlock(s->body);
        for (auto& ei : s->elseIfs) {
          Type ec = checkExpr(ei.first, Type());
          if (ec.kind != TypeKind::Bool) errorAt(*s, "else if condition must be bool, got " + ec.str());
          checkScopedBlock(ei.second);
        }
        if (s->hasElse) checkScopedBlock(s->elseBody);
        break;
      }
      case Stmt::While: {
        Type c = checkExpr(s->expr, Type());
        if (c.kind != TypeKind::Bool) errorAt(*s, "while condition must be bool, got " + c.str());
        loopDepth++;
        checkScopedBlock(s->body);
        loopDepth--;
        break;
      }
      case Stmt::ForRange: {
        Type a = checkExpr(s->expr, Type());
        Type b = checkExpr(s->expr2, Type());
        if (a.kind != TypeKind::Int || b.kind != TypeKind::Int)
          errorAt(*s, "for range bounds must be int");
        auto sym = std::make_shared<Symbol>();
        sym->name = s->name; sym->type = Type::simple(TypeKind::Int);
        sym->fix = true; sym->kind = Symbol::Local;
        s->symbol = sym;
        auto hidden = std::make_shared<Symbol>();
        hidden->name = "$end"; hidden->type = Type::simple(TypeKind::Int);
        hidden->kind = Symbol::Local;
        s->hidden = hidden;
        scopes.push_back({});
        declareLocal(*s, sym);
        if (localsSink) { hidden->index = (int)localsSink->size(); localsSink->push_back(hidden); }
        loopDepth++;
        checkBlock(s->body);
        loopDepth--;
        scopes.pop_back();
        break;
      }
      case Stmt::ForList: {
        Type listType = checkExpr(s->expr, Type());
        if (listType.kind != TypeKind::List && listType.kind != TypeKind::Map)
          errorAt(*s, "for can only loop over a range, a list, or a map, got " + listType.str());
        auto sym = std::make_shared<Symbol>();
        sym->name = s->name;
        sym->type = listType.kind == TypeKind::Map
                        ? Type::simple(TypeKind::Str) : *listType.elem;
        sym->fix = true; sym->kind = Symbol::Local;
        s->symbol = sym;
        auto hiddenList = std::make_shared<Symbol>();
        hiddenList->name = "$list";
        hiddenList->type = listType.kind == TypeKind::Map
                               ? Type::listOf(Type::simple(TypeKind::Str))
                               : listType;
        hiddenList->kind = Symbol::Local;
        s->hidden2 = hiddenList;
        auto hiddenIdx = std::make_shared<Symbol>();
        hiddenIdx->name = "$index"; hiddenIdx->type = Type::simple(TypeKind::Int);
        hiddenIdx->kind = Symbol::Local;
        s->hidden = hiddenIdx;
        auto hiddenLen = std::make_shared<Symbol>();
        hiddenLen->name = "$len"; hiddenLen->type = Type::simple(TypeKind::Int);
        hiddenLen->kind = Symbol::Local;
        s->hidden3 = hiddenLen;
        auto hiddenElems = std::make_shared<Symbol>();
        hiddenElems->name = "$elems"; hiddenElems->type = Type::simple(TypeKind::Int);
        hiddenElems->kind = Symbol::Local;
        s->hidden4 = hiddenElems;
        scopes.push_back({});
        declareLocal(*s, sym);
        if (localsSink) {
          hiddenList->index = (int)localsSink->size(); localsSink->push_back(hiddenList);
          hiddenIdx->index = (int)localsSink->size(); localsSink->push_back(hiddenIdx);
          hiddenLen->index = (int)localsSink->size(); localsSink->push_back(hiddenLen);
          hiddenElems->index = (int)localsSink->size(); localsSink->push_back(hiddenElems);
        }
        loopDepth++;
        checkBlock(s->body);
        loopDepth--;
        scopes.pop_back();
        break;
      }
      case Stmt::Try: {
        checkScopedBlock(s->body);
        auto sym = std::make_shared<Symbol>();
        sym->name = s->name;
        sym->type = Type::simple(TypeKind::Str);
        sym->fix = true;
        sym->kind = Symbol::Local;
        s->symbol = sym;
        scopes.push_back({});
        declareLocal(*s, sym);
        checkBlock(s->elseBody);
        scopes.pop_back();
        break;
      }
      case Stmt::Fail: {
        Type t = checkExpr(s->expr, Type());
        if (t.kind != TypeKind::Str)
          errorAt(*s, "fail needs a str message, got " + t.str() +
                          "; write: fail \"what went wrong\"");
        break;
      }
      case Stmt::Break:
        if (loopDepth == 0) errorAt(*s, "break is only allowed inside a loop");
        break;
      case Stmt::Continue:
        if (loopDepth == 0) errorAt(*s, "continue is only allowed inside a loop");
        break;
      case Stmt::Ret: {
        if (inStart) {
          if (s->expr) {
            Type t = checkExpr(s->expr, Type());
            if (t.kind != TypeKind::Int)
              errorAt(*s, "ret in start sets the exit code, so it must be int");
          }
        } else {
          Type want = currentFunc->returnType;
          if (want.kind == TypeKind::Void) {
            if (s->expr) errorAt(*s, "function '" + prettyName(currentFunc->name) + "' returns nothing, so ret cannot have a value");
          } else {
            if (!s->expr) errorAt(*s, "function '" + prettyName(currentFunc->name) + "' must ret a " + want.str());
            Type t = checkExpr(s->expr, want);
            if (!assignable(want, t))
              errorAt(*s, "function '" + prettyName(currentFunc->name) + "' must ret " + want.str() + ", got " + t.str());
          }
        }
        break;
      }
    }
  }

  // Returns target type; verifies the target can be assigned.
  Type checkLvalue(ExprPtr e, bool compound) {
    if (e->kind == Expr::Ident) {
      auto sym = lookup(e->text);
      if (!sym) unknownName(*e);
      if (sym->fix) errorAt(*e, "'" + prettyName(e->text) + "' is fix and cannot be changed");
      e->symbol = sym;
      e->type = sym->type;
      return sym->type;
    }
    if (e->kind == Expr::Field || e->kind == Expr::Index) {
      // Walk a field/index chain (a.b.c, xs[0][1], mixes) iteratively:
      // it can be thousands deep as a flat postfix chain.
      std::vector<ExprPtr> spine;
      ExprPtr cur = e;
      while (cur->kind == Expr::Field || cur->kind == Expr::Index) {
        spine.push_back(cur);
        cur = cur->args[0];
      }
      Type obj = checkExpr(cur, Type());
      for (size_t i = spine.size(); i-- > 0;) {
        ExprPtr node = spine[i];
        if (node->kind == Expr::Field) {
          if (obj.kind != TypeKind::Record)
            errorAt(*node, "cannot set a field on " + obj.str());
          const RecordDecl& rec = prog.records[obj.record];
          int idx = rec.fieldIndex(node->text);
          if (idx < 0)
            errorAt(*node, "type " + prettyName(obj.record) + " has no field '" + node->text + "'");
          obj = rec.fields[idx].second;
        } else {
          Type idx = checkExpr(node->args[1], Type());
          if (obj.kind == TypeKind::Map) {
            if (idx.kind != TypeKind::Str)
              errorAt(*node, "map key must be str, got " + idx.str());
          } else {
            if (idx.kind != TypeKind::Int) errorAt(*node, "index must be int");
            if (obj.kind == TypeKind::Str)
              errorAt(*node, "strings cannot be changed by index; build a new string");
            if (obj.kind != TypeKind::List)
              errorAt(*node, "cannot index " + obj.str());
          }
          obj = *obj.elem;
        }
        node->type = obj;
      }
      return obj;
    }
    (void)compound;
    errorAt(*e, "left side of = must be a variable, field, or list item");
  }

  [[noreturn]] void unknownName(const Expr& e) {
    std::string msg = "unknown name '" + e.text + "'";
    std::string sug = suggestion(e.text);
    if (!sug.empty()) msg += " (did you mean '" + sug + "'?)";
    errorAt(e, msg, sug);
  }

  Type checkBinaryOp(const Stmt& s, const std::string& op, Type a, Type b) {
    return checkBinaryOpImpl(s.file, s.line, s.col, op, a, b);
  }
  Type checkBinaryOpImpl(const std::string& f, int line, int col,
                         const std::string& op, Type a, Type b) {
    if (op == "+" && a.kind == TypeKind::Str && b.kind == TypeKind::Str)
      return Type::simple(TypeKind::Str);
    if (a.isNumeric() && b.isNumeric()) {
      if (op == "%" && (a.kind == TypeKind::Float || b.kind == TypeKind::Float))
        errorIn(f, line, col, "% works on int values; use math functions for float");
      if (a.kind == TypeKind::Float || b.kind == TypeKind::Float)
        return Type::simple(TypeKind::Float);
      return Type::simple(TypeKind::Int);
    }
    errorIn(f, line, col, "cannot use '" + op + "' on " + a.str() + " and " + b.str());
  }

  static const std::map<std::string, ModuleSig>& moduleSigs() {
    static std::map<std::string, ModuleSig> sigs;
    if (sigs.empty()) {
      auto T = [](TypeKind k) { return Type::simple(k); };
      auto listStr = Type::listOf(T(TypeKind::Str));
      auto listInt = Type::listOf(T(TypeKind::Int));
      sigs["fs.read"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["fs.write"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["fs.append"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["fs.exists"] = {{T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["fs.remove"] = {{T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["fs.list"] = {{T(TypeKind::Str)}, listStr};
      sigs["math.sqrt"] = {{T(TypeKind::Float)}, T(TypeKind::Float)};
      sigs["math.pow"] = {{T(TypeKind::Float), T(TypeKind::Float)}, T(TypeKind::Float)};
      sigs["math.sin"] = {{T(TypeKind::Float)}, T(TypeKind::Float)};
      sigs["math.cos"] = {{T(TypeKind::Float)}, T(TypeKind::Float)};
      sigs["math.floor"] = {{T(TypeKind::Float)}, T(TypeKind::Int)};
      sigs["math.ceil"] = {{T(TypeKind::Float)}, T(TypeKind::Int)};
      sigs["math.round"] = {{T(TypeKind::Float)}, T(TypeKind::Int)};
      sigs["time.now"] = {{}, T(TypeKind::Int)};
      sigs["time.millis"] = {{}, T(TypeKind::Int)};
      sigs["time.sleep"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["time.date"] = {{}, T(TypeKind::Str)};
      sigs["json.valid"] = {{T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["json.get"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["json.getInt"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["json.getFloat"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Float)};
      sigs["json.getBool"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["json.escape"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["json.quote"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["net.get"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["net.post"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["net.getH"] = {{T(TypeKind::Str), Type::mapOf(T(TypeKind::Str))},
                          T(TypeKind::Str)};
      sigs["net.postH"] = {{T(TypeKind::Str), T(TypeKind::Str),
                            Type::mapOf(T(TypeKind::Str))},
                           T(TypeKind::Str)};
      sigs["net.status"] = {{}, T(TypeKind::Int)};
      sigs["net.header"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["str.split"] = {{T(TypeKind::Str), T(TypeKind::Str)}, listStr};
      sigs["str.trim"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["str.contains"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["str.replace"] = {{T(TypeKind::Str), T(TypeKind::Str), T(TypeKind::Str)},
                             T(TypeKind::Str)};
      sigs["str.upper"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["str.lower"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["str.startsWith"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["str.endsWith"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["str.join"] = {{listStr, T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["str.byte"] = {{T(TypeKind::Str), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["str.char"] = {{T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["str.slice"] = {{T(TypeKind::Str), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["str.indexOf"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["str.repeat"] = {{T(TypeKind::Str), T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["str.charLen"] = {{T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["str.charAt"] = {{T(TypeKind::Str), T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["str.codePointAt"] = {{T(TypeKind::Str), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["str.charSlice"] = {{T(TypeKind::Str), T(TypeKind::Int), T(TypeKind::Int)},
                               T(TypeKind::Str)};
      sigs["str.fromCodePoint"] = {{T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["str.validUtf8"] = {{T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["str.reverse"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["str.chars"] = {{T(TypeKind::Str)}, listStr};
      sigs["str.indexOfChar"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["fs.readBytes"] = {{T(TypeKind::Str)}, listInt};
      sigs["fs.writeBytes"] = {{T(TypeKind::Str), listInt}, T(TypeKind::Bool)};
      sigs["fs.appendBytes"] = {{T(TypeKind::Str), listInt}, T(TypeKind::Bool)};
      sigs["fs.size"] = {{T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["fs.isDir"] = {{T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["fs.mkdir"] = {{T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["fs.join"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["fs.dirname"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["fs.basename"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["fs.chmod"] = {{T(TypeKind::Str), T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["os.args"] = {{}, listStr};
      sigs["os.exit"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["os.env"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["os.name"] = {{}, T(TypeKind::Str)};
      sigs["os.err"] = {{T(TypeKind::Str)}, T(TypeKind::Void)};
      sigs["os.cwd"] = {{}, T(TypeKind::Str)};
      sigs["os.writeStdout"] = {{T(TypeKind::Str)}, T(TypeKind::Void)};
      sigs["os.readStdin"] = {{T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["os.run"] = {{listStr}, T(TypeKind::Int)};
      sigs["os.capture"] = {{listStr}, T(TypeKind::Str)};
      for (const char* f : {"and", "or", "xor", "shl", "shr", "ushr"})
        sigs[std::string("bit.") + f] = {{T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["bit.not"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gc.collect"] = {{}, T(TypeKind::Void)};
      sigs["gc.liveBytes"] = {{}, T(TypeKind::Int)};
      sigs["gc.heapUsed"] = {{}, T(TypeKind::Int)};
      sigs["gc.collections"] = {{}, T(TypeKind::Int)};
      sigs["gc.allocations"] = {{}, T(TypeKind::Int)};
      sigs["gui.window"] = {{T(TypeKind::Str), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Void)};
      for (const char* f : {"label", "button", "input", "checkbox"})
        sigs[std::string("gui.") + f] = {{T(TypeKind::Str), T(TypeKind::Int),
            T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.list"] = {{T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.listAdd"] = {{T(TypeKind::Int), T(TypeKind::Str)}, T(TypeKind::Void)};
      sigs["gui.listClear"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["gui.selected"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.setText"] = {{T(TypeKind::Int), T(TypeKind::Str)}, T(TypeKind::Void)};
      sigs["gui.text"] = {{T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["gui.setChecked"] = {{T(TypeKind::Int), T(TypeKind::Bool)}, T(TypeKind::Void)};
      sigs["gui.checked"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["gui.poll"] = {{}, T(TypeKind::Bool)};
      sigs["gui.clicked"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["gui.changed"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["gui.close"] = {{}, T(TypeKind::Void)};
      sigs["gui.width"] = {{}, T(TypeKind::Int)};
      sigs["gui.height"] = {{}, T(TypeKind::Int)};
      sigs["gui.row"] = {{T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.col"] = {{T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.add"] = {{T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["gui.x"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.y"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.w"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.h"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.setPos"] = {{T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["gui.redraw"] = {{}, T(TypeKind::Void)};
      sigs["gui.loadImage"] = {{T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["gui.image"] = {{T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.imageWidth"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.imageHeight"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.setImage"] = {{T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["gui.menu"] = {{T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["gui.menuItem"] = {{T(TypeKind::Int), T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["gui.menuSeparator"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.menuClicked"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["gui.timer"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.stopTimer"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["gui.timerFired"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["gui.canvas"] = {{T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.canvasClear"] = {{T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["gui.canvasRect"] = {{T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["gui.canvasCircle"] = {{T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["gui.canvasLine"] = {{T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["gui.canvasPixel"] = {{T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["gui.canvasPixelAt"] = {{T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["gui.canvasText"] = {{T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Str), T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["gui.mouseX"] = {{}, T(TypeKind::Int)};
      sigs["gui.mouseY"] = {{}, T(TypeKind::Int)};
      sigs["gui.mouseDown"] = {{}, T(TypeKind::Bool)};
      sigs["gui.key"] = {{}, T(TypeKind::Int)};
      sigs["gui.keyPressed"] = {{}, T(TypeKind::Bool)};
      sigs["gui.keyHeld"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["gui.imagePixelAt"] = {{T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Int)};
      // thread.spawn is checked specially below (its first argument
      // is a bare function name, not a value).
      sigs["thread.join"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["thread.detach"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["thread.sleep"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["thread.yield"] = {{}, T(TypeKind::Void)};
      sigs["thread.id"] = {{}, T(TypeKind::Int)};
      sigs["thread.mutex"] = {{}, T(TypeKind::Int)};
      sigs["thread.lock"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["thread.unlock"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["thread.channel"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["thread.send"] = {{T(TypeKind::Int), T(TypeKind::Int)},
                              T(TypeKind::Void)};
      sigs["thread.recv"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["thread.close"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["server.listen"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["server.listen6"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["server.listenTls"] = {{T(TypeKind::Int), T(TypeKind::Str),
                                   T(TypeKind::Str)},
                                  T(TypeKind::Int)};
      sigs["server.listenTls6"] = {{T(TypeKind::Int), T(TypeKind::Str),
                                    T(TypeKind::Str)},
                                   T(TypeKind::Int)};
      sigs["server.accept"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["server.next"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["server.method"] = {{T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["server.path"] = {{T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["server.body"] = {{T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["server.header"] = {{T(TypeKind::Int), T(TypeKind::Str)},
                                T(TypeKind::Str)};
      sigs["server.respond"] = {{T(TypeKind::Int), T(TypeKind::Int),
                                  T(TypeKind::Str), T(TypeKind::Str)},
                                 T(TypeKind::Void)};
      sigs["server.closeClient"] = {{T(TypeKind::Int)},
                                     T(TypeKind::Void)};
      sigs["server.close"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["crypto.sha256"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["crypto.sha256Bytes"] = {{listInt}, listInt};
      sigs["crypto.hmac"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["crypto.randomBytes"] = {{T(TypeKind::Int)}, listInt};
      sigs["crypto.hexEncode"] = {{listInt}, T(TypeKind::Str)};
      sigs["crypto.hexDecode"] = {{T(TypeKind::Str)}, listInt};
      sigs["crypto.base64Encode"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["crypto.base64Decode"] = {{T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["crypto.base64EncodeBytes"] = {{listInt}, T(TypeKind::Str)};
      sigs["crypto.base64DecodeBytes"] = {{T(TypeKind::Str)}, listInt};
      sigs["db.open"] = {{T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["db.put"] = {{T(TypeKind::Int), T(TypeKind::Str), T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["db.get"] = {{T(TypeKind::Int), T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["db.has"] = {{T(TypeKind::Int), T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["db.delete"] = {{T(TypeKind::Int), T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["db.keys"] = {{T(TypeKind::Int), T(TypeKind::Str)}, listStr};
      sigs["db.count"] = {{T(TypeKind::Int), T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["db.tables"] = {{T(TypeKind::Int)}, listStr};
      sigs["db.close"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["regex.match"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["regex.find"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["regex.findAll"] = {{T(TypeKind::Str), T(TypeKind::Str)}, listStr};
      sigs["regex.replace"] = {{T(TypeKind::Str), T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["regex.split"] = {{T(TypeKind::Str), T(TypeKind::Str)}, listStr};
      sigs["zip.write"] = {{T(TypeKind::Str), listStr, listStr}, T(TypeKind::Bool)};
      sigs["zip.list"] = {{T(TypeKind::Str)}, listStr};
      sigs["zip.read"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["zip.has"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["csv.parse"] = {{T(TypeKind::Str)}, Type::listOf(listStr)};
      sigs["csv.write"] = {{Type::listOf(listStr)}, T(TypeKind::Str)};
      sigs["csv.parseLine"] = {{T(TypeKind::Str)}, listStr};
      sigs["csv.writeLine"] = {{listStr}, T(TypeKind::Str)};
      sigs["audio.beep"] = {{T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["audio.playWav"] = {{T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["notify.show"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["game.clamp"] = {{T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float)}, T(TypeKind::Float)};
      sigs["game.lerp"] = {{T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float)}, T(TypeKind::Float)};
      sigs["game.distance"] = {{T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float)}, T(TypeKind::Float)};
      sigs["game.rectHit"] = {{T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float)}, T(TypeKind::Bool)};
      sigs["game.circleHit"] = {{T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float), T(TypeKind::Float)}, T(TypeKind::Bool)};
      sigs["ffi.load"] = {{T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["ffi.close"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["ffi.has"] = {{T(TypeKind::Int), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["ffi.callInt"] = {{T(TypeKind::Int), T(TypeKind::Str), listInt}, T(TypeKind::Int)};
      sigs["ffi.callVoid"] = {{T(TypeKind::Int), T(TypeKind::Str), listInt}, T(TypeKind::Bool)};
      sigs["ffi.callStr"] = {{T(TypeKind::Int), T(TypeKind::Str), listInt}, T(TypeKind::Str)};
      sigs["ffi.callFloat"] = {{T(TypeKind::Int), T(TypeKind::Str), Type::listOf(T(TypeKind::Float))}, T(TypeKind::Float)};
      sigs["ffi.cstr"] = {{T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["ffi.freeCstr"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["ffi.readCstr"] = {{T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["gc.unpin"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      // Raw sockets and buffered streams (3.3.0). gc.pin is
      // checked specially below (its argument is any heap value).
      // Runtime: runtime-born/socket.born and the stream section
      // of fs-os.born.
      sigs["socket.connect"] = {{T(TypeKind::Str), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["socket.listen"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["socket.accept"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["socket.send"] = {{T(TypeKind::Int), T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["socket.recv"] = {{T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["socket.udpBind"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["socket.sendTo"] = {{T(TypeKind::Int), T(TypeKind::Str), T(TypeKind::Int), T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["socket.recvFrom"] = {{T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["socket.fromHost"] = {{T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["socket.fromPort"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["socket.localPort"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["socket.setTimeout"] = {{T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["socket.close"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["stream.openRead"] = {{T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["stream.openWrite"] = {{T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["stream.openAppend"] = {{T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["stream.readLine"] = {{T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["stream.readBytes"] = {{T(TypeKind::Int), T(TypeKind::Int)}, listInt};
      sigs["stream.write"] = {{T(TypeKind::Int), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["stream.writeBytes"] = {{T(TypeKind::Int), listInt}, T(TypeKind::Bool)};
      sigs["stream.writeLine"] = {{T(TypeKind::Int), T(TypeKind::Str)}, T(TypeKind::Bool)};
      sigs["stream.flush"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["stream.eof"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      sigs["stream.close"] = {{T(TypeKind::Int)}, T(TypeKind::Bool)};
      // Exact big integers, decimals, statistics, formatting,
      // padding, and grapheme clusters (3.3.0).
      sigs["big.fromInt"] = {{T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["big.add"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["big.sub"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["big.mul"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["big.div"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["big.mod"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["big.cmp"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["big.pow"] = {{T(TypeKind::Str), T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["dec.add"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["dec.sub"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["dec.mul"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["dec.div"] = {{T(TypeKind::Str), T(TypeKind::Str), T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["dec.round"] = {{T(TypeKind::Str), T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["dec.cmp"] = {{T(TypeKind::Str), T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["math.gcd"] = {{T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["math.lcm"] = {{T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["math.sum"] = {{Type::listOf(T(TypeKind::Float))}, T(TypeKind::Float)};
      sigs["math.mean"] = {{Type::listOf(T(TypeKind::Float))}, T(TypeKind::Float)};
      sigs["math.median"] = {{Type::listOf(T(TypeKind::Float))}, T(TypeKind::Float)};
      sigs["math.variance"] = {{Type::listOf(T(TypeKind::Float))}, T(TypeKind::Float)};
      sigs["math.stddev"] = {{Type::listOf(T(TypeKind::Float))}, T(TypeKind::Float)};
      sigs["math.minOf"] = {{Type::listOf(T(TypeKind::Float))}, T(TypeKind::Float)};
      sigs["math.maxOf"] = {{Type::listOf(T(TypeKind::Float))}, T(TypeKind::Float)};
      sigs["math.fixed"] = {{T(TypeKind::Float), T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["math.grouped"] = {{T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["str.padLeft"] = {{T(TypeKind::Str), T(TypeKind::Int), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["str.padRight"] = {{T(TypeKind::Str), T(TypeKind::Int), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["str.center"] = {{T(TypeKind::Str), T(TypeKind::Int), T(TypeKind::Str)}, T(TypeKind::Str)};
      sigs["str.graphemes"] = {{T(TypeKind::Str)}, listStr};
      sigs["str.graphemeLen"] = {{T(TypeKind::Str)}, T(TypeKind::Int)};
      sigs["str.graphemeSlice"] = {{T(TypeKind::Str), T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Str)};
      // Runtime-only raw intrinsics (see gAllowRaw). raw.call and
      // raw.addr are variadic / generic and checked specially below.
      for (const char* f : {"load8", "load16", "load32", "load64"})
        sigs[std::string("raw.") + f] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      for (const char* f : {"store8", "store16", "store32", "store64"})
        sigs[std::string("raw.") + f] = {
            {T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["raw.syscall"] = {{T(TypeKind::Int), T(TypeKind::Int),
                              T(TypeKind::Int), T(TypeKind::Int),
                              T(TypeKind::Int), T(TypeKind::Int),
                              T(TypeKind::Int)},
                             T(TypeKind::Int)};
      sigs["raw.toStr"] = {{T(TypeKind::Int)}, T(TypeKind::Str)};
      sigs["raw.floatBits"] = {{T(TypeKind::Float)}, T(TypeKind::Int)};
      sigs["raw.bitsFloat"] = {{T(TypeKind::Int)}, T(TypeKind::Float)};
      sigs["raw.tryEnter"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["raw.throw"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["raw.sigRestorer"] = {{}, T(TypeKind::Int)};
      sigs["raw.vehHandler"] = {{}, T(TypeKind::Int)};
      sigs["raw.sinX87"] = {{T(TypeKind::Float)}, T(TypeKind::Float)};
      sigs["raw.cosX87"] = {{T(TypeKind::Float)}, T(TypeKind::Float)};
      sigs["raw.powX87"] = {{T(TypeKind::Float), T(TypeKind::Float)},
                             T(TypeKind::Float)};
      for (const char* f : {"band", "bor", "bxor", "shl", "shr", "ushr"})
        sigs[std::string("raw.") + f] = {
            {T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["raw.bnot"] = {{T(TypeKind::Int)}, T(TypeKind::Int)};
      sigs["raw.gcCollect"] = {{}, T(TypeKind::Void)};
      sigs["raw.cas"] = {{T(TypeKind::Int), T(TypeKind::Int),
                           T(TypeKind::Int)},
                          T(TypeKind::Int)};
      sigs["raw.atomicAdd"] = {{T(TypeKind::Int), T(TypeKind::Int)},
                                T(TypeKind::Int)};
      sigs["raw.callPtr"] = {{T(TypeKind::Int), T(TypeKind::Int)},
                              T(TypeKind::Int)};
      sigs["raw.fence"] = {{}, T(TypeKind::Void)};
      sigs["raw.pause"] = {{}, T(TypeKind::Void)};
      sigs["raw.tid"] = {{}, T(TypeKind::Int)};
      sigs["raw.sp"] = {{}, T(TypeKind::Int)};
      sigs["raw.cloneCall"] = {{T(TypeKind::Int), T(TypeKind::Int),
                                 T(TypeKind::Int)},
                                T(TypeKind::Int)};
      sigs["raw.winThreadEntry"] = {{}, T(TypeKind::Int)};
      // Wasm host imports (platform-wasm.born only): all int args
      // and returns; the wasm backend wraps/extends at the env.*
      // import call. Native codegen leaves these unmapped
      // (internal error).
      for (const char* f : {"hostWrite", "hostFsRead", "hostFsOpenWrite",
                            "hostFsWrite", "hostFsChmod", "hostArgCopy"})
        sigs[std::string("raw.") + f] = {
            {T(TypeKind::Int), T(TypeKind::Int), T(TypeKind::Int)},
            T(TypeKind::Int)};
      for (const char* f : {"hostReadStdin", "hostFsOpenRead",
                            "hostFsExists", "hostFsRemove", "hostFsSize",
                            "hostFsIsDir", "hostFsMkdir", "hostEnvLen",
                            "hostCwdCopy"})
        sigs[std::string("raw.") + f] = {
            {T(TypeKind::Int), T(TypeKind::Int)}, T(TypeKind::Int)};
      for (const char* f : {"hostFsList", "hostEnvCopy"})
        sigs[std::string("raw.") + f] = {{T(TypeKind::Int),
                                          T(TypeKind::Int),
                                          T(TypeKind::Int),
                                          T(TypeKind::Int)},
                                         T(TypeKind::Int)};
      for (const char* f : {"hostArgLen", "hostMemGrow"})
        sigs[std::string("raw.") + f] = {{T(TypeKind::Int)},
                                         T(TypeKind::Int)};
      for (const char* f : {"hostNowMs", "hostArgCount", "hostMemSize"})
        sigs[std::string("raw.") + f] = {{}, T(TypeKind::Int)};
      sigs["raw.hostExit"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["raw.hostSleepMs"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
      sigs["raw.hostFsClose"] = {{T(TypeKind::Int)}, T(TypeKind::Void)};
    }
    return sigs;
  }

  bool moduleImported(const ExprPtr& e) {
    auto it = prog.importsByFile.find(e->file);
    if (it != prog.importsByFile.end()) return it->second.count(e->text) > 0;
    return prog.imports.count(e->text) > 0;
  }

  // Type of one binary node from its operand types.
  Type checkBinaryNode(const ExprPtr& e, Type a, Type b) {
    const std::string& op = e->text;
    if (op == "and" || op == "or") {
      if (a.kind != TypeKind::Bool || b.kind != TypeKind::Bool)
        errorAt(*e, op + " needs bool values, got " + a.str() + " and " + b.str());
      return Type::simple(TypeKind::Bool);
    }
    if (op == "==" || op == "!=" || op == "<" || op == ">" ||
        op == "<=" || op == ">=") {
      bool ok = (a.isNumeric() && b.isNumeric()) ||
                (a.kind == TypeKind::Str && b.kind == TypeKind::Str) ||
                (a.kind == TypeKind::Bool && b.kind == TypeKind::Bool &&
                 (op == "==" || op == "!="));
      if (!ok) errorAt(*e, "cannot compare " + a.str() + " and " + b.str() + " with " + op);
      return Type::simple(TypeKind::Bool);
    }
    return checkBinaryOpImpl(e->file, e->line, e->col, op, a, b);
  }

  Type checkExpr(ExprPtr e, Type expected) {
    if (++exprDepth > 4096)
      errorAt(*e, "expression is nested too deeply");
    Type result;
    switch (e->kind) {
      case Expr::IntLit: result = Type::simple(TypeKind::Int); break;
      case Expr::FloatLit: result = Type::simple(TypeKind::Float); break;
      case Expr::BoolLit: result = Type::simple(TypeKind::Bool); break;
      case Expr::StrLit: result = Type::simple(TypeKind::Str); break;
      case Expr::Interp: {
        for (auto& part : e->args) {
          Type t = checkExpr(part, Type());
          if (t.kind == TypeKind::List || t.kind == TypeKind::Map || t.kind == TypeKind::Record ||
              t.kind == TypeKind::Void)
            errorAt(*part, "cannot put a " + t.str() + " inside a string");
        }
        result = Type::simple(TypeKind::Str);
        break;
      }
      case Expr::Ident: {
        auto sym = lookup(e->text);
        if (!sym) unknownName(*e);
        e->symbol = sym;
        result = sym->type;
        break;
      }
      case Expr::Ask: {
        if (!e->args.empty()) {
          Type t = checkExpr(e->args[0], Type());
          if (t.kind != TypeKind::Str) errorAt(*e, "ask prompt must be str");
        }
        result = Type::simple(TypeKind::Str);
        break;
      }
      case Expr::ListLit: {
        if (e->args.empty()) {
          if (expected.kind == TypeKind::List) result = expected;
          else result = Type::simple(TypeKind::Unknown);
          break;
        }
        Type elemExpected = expected.kind == TypeKind::List && expected.elem
                                ? *expected.elem : Type();
        Type elem = checkExpr(e->args[0], elemExpected);
        for (size_t i = 1; i < e->args.size(); i++) {
          Type t = checkExpr(e->args[i], elem);
          if (assignable(elem, t)) continue;
          if (assignable(t, elem)) { elem = t; continue; }
          errorAt(*e->args[i], "list items must all have the same type; first is " +
                  elem.str() + ", this one is " + t.str());
        }
        result = Type::listOf(elem);
        break;
      }
      case Expr::RecordLit: {
        auto it = prog.records.find(e->text);
        if (it == prog.records.end())
          errorAt(*e, "unknown type '" + prettyName(e->text) + "'");
        const RecordDecl& rec = it->second;
        std::set<std::string> seen;
        for (auto& f : e->fields) {
          int idx = rec.fieldIndex(f.first);
          if (idx < 0) errorAt(*e, "type " + rec.name + " has no field '" + f.first + "'");
          if (!seen.insert(f.first).second)
            errorAt(*e, "field '" + f.first + "' is given twice");
          Type want = rec.fields[idx].second;
          Type got = checkExpr(f.second, want);
          if (!assignable(want, got))
            errorAt(*f.second, "field '" + f.first + "' is " + want.str() +
                    " but the value is " + got.str());
        }
        for (auto& f : rec.fields)
          if (!seen.count(f.first))
            errorAt(*e, "missing field '" + f.first + "' for type " + prettyName(rec.name));
        result = Type::recordOf(rec.name);
        break;
      }
      case Expr::Field:
      case Expr::Index: {
        // Iterative field/index spine (flat postfix chains).
        std::vector<ExprPtr> spine;
        ExprPtr cur = e;
        while (cur->kind == Expr::Field || cur->kind == Expr::Index) {
          spine.push_back(cur);
          cur = cur->args[0];
        }
        Type obj = checkExpr(cur, Type());
        for (size_t i = spine.size(); i-- > 0;) {
          ExprPtr node = spine[i];
          if (node->kind == Expr::Field) {
            if (obj.kind != TypeKind::Record)
              errorAt(*node, "cannot read a field from " + obj.str());
            const RecordDecl& rec = prog.records[obj.record];
            int idx = rec.fieldIndex(node->text);
            if (idx < 0)
              errorAt(*node, "type " + prettyName(obj.record) + " has no field '" + node->text + "'");
            obj = rec.fields[idx].second;
          } else {
            Type idx = checkExpr(node->args[1], Type());
            if (obj.kind == TypeKind::Map) {
              if (idx.kind != TypeKind::Str)
                errorAt(*node, "map key must be str, got " + idx.str());
              obj = *obj.elem;
            } else {
              if (idx.kind != TypeKind::Int) errorAt(*node, "index must be int");
              if (obj.kind == TypeKind::List) obj = *obj.elem;
              else if (obj.kind == TypeKind::Str) obj = Type::simple(TypeKind::Str);
              else errorAt(*node, "cannot index " + obj.str());
            }
          }
          node->type = obj;
        }
        result = obj;
        break;
      }
      case Expr::Unary: {
        Type t = checkExpr(e->args[0], Type());
        if (e->text == "not") {
          if (t.kind != TypeKind::Bool) errorAt(*e, "not needs a bool, got " + t.str());
          result = Type::simple(TypeKind::Bool);
        } else {
          if (!t.isNumeric()) errorAt(*e, "cannot negate " + t.str());
          result = t;
        }
        break;
      }
      case Expr::Binary: {
        // Iterative left spine: a flat chain (a + a + a + ...) is a
        // left-deep tree thousands of nodes deep and must not be
        // checked recursively. Order matches the recursive walk:
        // leftmost operand, then each right operand and its node.
        std::vector<ExprPtr> spine;
        ExprPtr cur = e;
        while (cur->kind == Expr::Binary) {
          spine.push_back(cur);
          cur = cur->args[0];
        }
        Type left = checkExpr(cur, Type());
        for (size_t i = spine.size(); i-- > 0;) {
          ExprPtr node = spine[i];
          Type right = checkExpr(node->args[1], Type());
          left = checkBinaryNode(node, left, right);
          node->type = left;
        }
        result = left;
        break;
      }
      case Expr::Call: {
        result = checkCall(e, expected);
        break;
      }
      case Expr::ModuleCall: {
        if (!moduleImported(e))
          errorAt(*e, "module '" + e->text + "' is not imported; add: import " + e->text);
        std::string key = e->text + "." + e->text2;
        // Numeric-generic math functions.
        if (key == "math.abs" || key == "math.min" || key == "math.max") {
          size_t want = key == "math.abs" ? 1 : 2;
          if (e->args.size() != want)
            errorAt(*e, key + " takes " + std::to_string(want) + " argument(s)");
          Type a = checkExpr(e->args[0], Type());
          if (!a.isNumeric()) errorAt(*e, key + " needs a number");
          result = a;
          if (want == 2) {
            Type b = checkExpr(e->args[1], Type());
            if (!b.isNumeric()) errorAt(*e, key + " needs numbers");
            if (a.kind == TypeKind::Float || b.kind == TypeKind::Float)
              result = Type::simple(TypeKind::Float);
          }
          break;
        }
        if (key == "gc.pin") {
          // gc.pin(value): pin a heap value (str, list, map, or
          // record) against collection and return its data
          // address as an int for ffi calls (UNSAFE, like ffi
          // itself). The kind word for the runtime is derived
          // from the type by each backend.
          if (e->args.size() != 1)
            errorAt(*e, "gc.pin takes 1 argument(s), got " +
                            std::to_string(e->args.size()));
          Type pinType = checkExpr(e->args[0], Type());
          if (pinType.kind != TypeKind::Str &&
              pinType.kind != TypeKind::List &&
              pinType.kind != TypeKind::Map &&
              pinType.kind != TypeKind::Record)
            errorAt(*e->args[0],
                    "gc.pin needs a heap value (str, list, map, or "
                    "record), got " +
                        pinType.str());
          result = Type::simple(TypeKind::Int);
          break;
        }
        if (key == "thread.spawn") {
          // thread.spawn(worker, arg): worker is the bare name of a
          // fun(int) int function, not a value (Born has no function
          // values). It is checked here and turned into the
          // function's address by codegen; the optimizer must never
          // substitute it (it has no symbol).
          if (e->args.size() != 2)
            errorAt(*e, "thread.spawn takes 2 argument(s), got " +
                        std::to_string(e->args.size()));
          ExprPtr w = e->args[0];
          if (w->kind != Expr::Ident)
            errorAt(*w, "thread.spawn needs a function name, like: "
                        "thread.spawn(worker, 42)");
          if (lookup(w->text))
            errorAt(*w, "'" + w->text + "' is a variable, not a "
                        "function; thread.spawn needs a function name");
          auto fit = prog.functions.find(w->text);
          if (fit == prog.functions.end()) unknownName(*w);
          FuncDecl& fn = fit->second;
          if (fn.params.size() != 1 ||
              fn.params[0].type.kind != TypeKind::Int ||
              fn.returnType.kind != TypeKind::Int) {
            std::string sig = "fun(";
            for (size_t i = 0; i < fn.params.size(); i++) {
              if (i) sig += ", ";
              sig += fn.params[i].type.str();
            }
            sig += ") " + fn.returnType.str();
            errorAt(*w, "thread.spawn worker '" + w->text +
                        "' must be fun(int) int, got " + sig);
          }
          w->type = Type::simple(TypeKind::Int);
          Type got = checkExpr(e->args[1], Type::simple(TypeKind::Int));
          if (!assignable(Type::simple(TypeKind::Int), got))
            errorAt(*e->args[1], "thread.spawn argument 2 must be int, "
                    "got " + got.str());
          result = Type::simple(TypeKind::Int);
          break;
        }
        if (key == "raw.call" || key == "raw.callF" || key == "raw.callAddr" ||
            key == "raw.callAddrF" || key == "raw.addr" ||
            key == "raw.funcAddr") {
          if (key == "raw.addr") {
            if (e->args.size() != 1)
              errorAt(*e, "raw.addr takes 1 argument");
            checkExpr(e->args[0], Type());
            result = Type::simple(TypeKind::Int);
            break;
          }
          if (key == "raw.funcAddr") {
            if (e->args.size() != 1 ||
                e->args[0]->kind != Expr::StrLit)
              errorAt(*e, "raw.funcAddr needs one plain string literal, "
                          "like raw.funcAddr(\"rt_segv_handler\")");
            result = Type::simple(TypeKind::Int);
            break;
          }
          if (key == "raw.callAddr" || key == "raw.callAddrF") {
            if (e->args.size() < 1 || e->args.size() > 9)
              errorAt(*e, "raw.callAddr needs a function pointer plus up to 8 arguments");
            Type fnGot = checkExpr(e->args[0], Type::simple(TypeKind::Int));
            if (fnGot.kind != TypeKind::Int)
              errorAt(*e->args[0], "raw.callAddr function pointer must be int");
            for (size_t i = 1; i < e->args.size(); i++) {
              if (key == "raw.callAddrF") {
                Type got = checkExpr(e->args[i], Type::simple(TypeKind::Float));
                if (got.kind != TypeKind::Float && got.kind != TypeKind::Int)
                  errorAt(*e->args[i], "raw.callAddrF arguments must be float");
              } else {
                Type got = checkExpr(e->args[i], Type::simple(TypeKind::Int));
                if (got.kind != TypeKind::Int && got.kind != TypeKind::Bool)
                  errorAt(*e->args[i], "raw.callAddr arguments must be int");
              }
            }
            result = Type::simple(key == "raw.callAddrF" ? TypeKind::Float
                                                         : TypeKind::Int);
            break;
          }
          // raw.call("dll", "Name", intArgs...) -- OS function call.
          if (e->args.size() < 2 || e->args.size() > 18 ||
              e->args[0]->kind != Expr::StrLit ||
              e->args[1]->kind != Expr::StrLit)
            errorAt(*e, "raw.call needs a dll and function name as plain "
                        "string literals plus up to 16 int arguments");
          for (size_t i = 2; i < e->args.size(); i++) {
            Type got = checkExpr(e->args[i], Type::simple(TypeKind::Int));
            if (got.kind != TypeKind::Int && got.kind != TypeKind::Bool)
              errorAt(*e->args[i], "raw.call arguments must be int");
          }
          result = Type::simple(key == "raw.callF" ? TypeKind::Float
                                                    : TypeKind::Int);
          break;
        }
        auto it = moduleSigs().find(key);
        if (it == moduleSigs().end())
          errorAt(*e, "module '" + e->text + "' has no function '" + e->text2 + "'");
        const ModuleSig& sig = it->second;
        if (e->args.size() != sig.params.size())
          errorAt(*e, key + " takes " + std::to_string(sig.params.size()) +
                  " argument(s), got " + std::to_string(e->args.size()));
        for (size_t i = 0; i < e->args.size(); i++) {
          Type got = checkExpr(e->args[i], sig.params[i]);
          if (!assignable(sig.params[i], got))
            errorAt(*e->args[i], key + " argument " + std::to_string(i + 1) +
                    " must be " + sig.params[i].str() + ", got " + got.str());
        }
        result = sig.ret;
        break;
      }
      case Expr::ModuleConst: {
        if (!moduleImported(e))
          errorAt(*e, "module '" + e->text + "' is not imported; add: import " + e->text);
        if (e->text == "math" && (e->text2 == "PI" || e->text2 == "E"))
          result = Type::simple(TypeKind::Float);
        else
          errorAt(*e, "module '" + e->text + "' has no constant '" + e->text2 + "'");
        break;
      }
      case Expr::Cond:
        // Created by the optimizer after checking; never seen here.
        result = e->type;
        break;
    }
    e->type = result;
    exprDepth--;
    return result;
  }

  Type checkCall(ExprPtr e, Type expected = Type()) {
    const std::string& name = e->text;
    // Built-in functions.
    if (name == "len") {
      if (e->args.size() != 1) errorAt(*e, "len takes 1 argument");
      Type t = checkExpr(e->args[0], Type());
      if (t.kind != TypeKind::Str && t.kind != TypeKind::List &&
          t.kind != TypeKind::Map)
        errorAt(*e, "len works on str, list, and map, got " + t.str());
      return Type::simple(TypeKind::Int);
    }
    if (name == "lastError") {
      if (e->args.size() != 0) errorAt(*e, "lastError takes no arguments");
      return Type::simple(TypeKind::Str);
    }
    if (name == "map") {
      if (e->args.size() != 0) errorAt(*e, "map takes no arguments: var m map str int = map()");
      if (expected.kind != TypeKind::Map)
        errorAt(*e, "map() needs a map type; write: var m map str int = map()");
      return expected;
    }
    if (name == "has" || name == "erase") {
      if (e->args.size() != 2) errorAt(*e, name + " takes 2 arguments: " + name + "(map, key)");
      Type t = checkExpr(e->args[0], Type());
      if (t.kind != TypeKind::Map) errorAt(*e, name + " needs a map first");
      Type k = checkExpr(e->args[1], Type::simple(TypeKind::Str));
      if (k.kind != TypeKind::Str) errorAt(*e->args[1], "map key must be str");
      return Type::simple(TypeKind::Bool);
    }
    if (name == "keys") {
      if (e->args.size() != 1) errorAt(*e, "keys takes 1 argument: keys(map)");
      Type t = checkExpr(e->args[0], Type());
      if (t.kind != TypeKind::Map) errorAt(*e, "keys needs a map");
      return Type::listOf(Type::simple(TypeKind::Str));
    }
    if (name == "sort") {
      if (e->args.size() != 1) errorAt(*e, "sort takes 1 argument: sort(list)");
      Type t = checkExpr(e->args[0], Type());
      if (t.kind != TypeKind::List) errorAt(*e, "sort needs a list");
      TypeKind ek = t.elem->kind;
      if (ek != TypeKind::Int && ek != TypeKind::Float &&
          ek != TypeKind::Str && ek != TypeKind::Bool)
        errorAt(*e, "sort works on list int, list float, list str, and list bool");
      return Type::simple(TypeKind::Void);
    }
    if (name == "push") {
      if (e->args.size() != 2) errorAt(*e, "push takes 2 arguments: push(list, value)");
      Type t = checkExpr(e->args[0], Type());
      if (t.kind != TypeKind::List) errorAt(*e, "push needs a list first");
      Type v = checkExpr(e->args[1], *t.elem);
      if (!assignable(*t.elem, v))
        errorAt(*e->args[1], "list holds " + t.elem->str() + ", cannot push " + v.str());
      return Type::simple(TypeKind::Void);
    }
    if (name == "int" || name == "float" || name == "str") {
      if (e->args.size() != 1) errorAt(*e, name + " takes 1 argument");
      Type t = checkExpr(e->args[0], Type());
      if (t.kind == TypeKind::List || t.kind == TypeKind::Map || t.kind == TypeKind::Record ||
          t.kind == TypeKind::Void)
        errorAt(*e, "cannot convert " + t.str() + " with " + name + "()");
      if (name == "int") return Type::simple(TypeKind::Int);
      if (name == "float") return Type::simple(TypeKind::Float);
      return Type::simple(TypeKind::Str);
    }
    auto it = prog.functions.find(name);
    if (it == prog.functions.end()) {
      if (lookup(name))
        errorAt(*e, "'" + name + "' is a variable, not a function");
      unknownName(*e);
    }
    FuncDecl& fn = it->second;
    if (e->args.size() != fn.params.size())
      errorAt(*e, "function '" + prettyName(name) + "' takes " +
              std::to_string(fn.params.size()) + " argument(s), got " +
              std::to_string(e->args.size()));
    for (size_t i = 0; i < e->args.size(); i++) {
      Type got = checkExpr(e->args[i], fn.params[i].type);
      if (!assignable(fn.params[i].type, got))
        errorAt(*e->args[i], "argument " + std::to_string(i + 1) + " of '" + name +
                "' must be " + fn.params[i].type.str() + ", got " + got.str());
    }
    return fn.returnType;
  }
};

// ------------------------------------------------------------------ assembler

// Register numbers: rax0 rcx1 rdx2 rbx3 rsp4 rbp5 rsi6 rdi7 r8..r15
enum Reg { RAX = 0, RCX = 1, RDX = 2, RBX = 3, RSP = 4, RBP = 5, RSI = 6, RDI = 7 };

struct Fixup {
  size_t offset;       // offset of the 32-bit field in code
  enum Kind { CodeLabel, DataLabel, Import, RuntimeSym } kind;
  std::string name;
  int64_t addend = 0;
};

struct Asm {
  std::vector<uint8_t> code;
  std::map<std::string, size_t> labels;
  std::vector<Fixup> fixups;

  void byte(uint8_t b) { code.push_back(b); }
  void bytes(std::initializer_list<int> bs) { for (int b : bs) code.push_back((uint8_t)b); }
  void imm32(int32_t v) { for (int i = 0; i < 4; i++) code.push_back((uint8_t)(v >> (8 * i))); }
  void imm64(uint64_t v) { for (int i = 0; i < 8; i++) code.push_back((uint8_t)(v >> (8 * i))); }
  void label(const std::string& name) { labels[name] = code.size(); }
  size_t here() const { return code.size(); }

  void rex(bool w, int reg, int index, int rm) {
    uint8_t r = 0x40 | (w ? 8 : 0) | ((reg & 8) ? 4 : 0) |
                ((index & 8) ? 2 : 0) | ((rm & 8) ? 1 : 0);
    byte(r);
  }
  void modrm(int mod, int reg, int rm) {
    byte((uint8_t)((mod << 6) | ((reg & 7) << 3) | (rm & 7)));
  }
  // op reg, rm (register direct), 64-bit
  void rr(int opcode, int reg, int rm) {
    rex(true, reg, 0, rm); byte((uint8_t)opcode); modrm(3, reg, rm);
  }
  void pushReg(int r) { if (r >= 8) byte(0x41); byte((uint8_t)(0x50 + (r & 7))); }
  void popReg(int r) { if (r >= 8) byte(0x41); byte((uint8_t)(0x58 + (r & 7))); }
  void movRegReg(int dst, int src) { rr(0x89, src, dst); }
  void movRegImm64(int dst, uint64_t v) {
    if (v <= 0x7FFFFFFFULL) {
      if (dst >= 8) byte(0x41);
      byte((uint8_t)(0xB8 + (dst & 7))); imm32((int32_t)v);
    } else if ((int64_t)v >= -2147483648LL && (int64_t)v < 0) {
      rex(true, 0, 0, dst); byte(0xC7); modrm(3, 0, dst); imm32((int32_t)v);
    } else {
      rex(true, 0, 0, dst); byte((uint8_t)(0xB8 + (dst & 7))); imm64(v);
    }
  }
  void aluRegImm(int ext, int reg, int32_t imm) {  // /0 add /5 sub /7 cmp /4 and /1 or /6 xor
    rex(true, 0, 0, reg);
    if (imm >= -128 && imm <= 127) { byte(0x83); modrm(3, ext, reg); byte((uint8_t)imm); }
    else { byte(0x81); modrm(3, ext, reg); imm32(imm); }
  }
  void addRegImm(int reg, int32_t imm) { aluRegImm(0, reg, imm); }
  void subRegImm(int reg, int32_t imm) { aluRegImm(5, reg, imm); }
  void cmpRegImm(int reg, int32_t imm) { aluRegImm(7, reg, imm); }
  void addRegReg(int dst, int src) { rr(0x01, src, dst); }
  void subRegReg(int dst, int src) { rr(0x29, src, dst); }
  void cmpRegReg(int a, int b) { rr(0x39, b, a); }       // cmp a, b
  void cmpRegMem(int reg, int base, int32_t disp) {  // cmp reg, [base+disp]
    rex(true, reg, 0, base); byte(0x3B);
    if (disp >= -128 && disp <= 127) {
      modrm(1, reg, base);
      if ((base & 7) == 4) byte(0x24);  // SIB: no index, base = rsp/r12
      byte((uint8_t)disp);
    } else {
      modrm(2, reg, base);
      if ((base & 7) == 4) byte(0x24);
      imm32(disp);
    }
  }
  // SIB addressing [base + index*2^scaleLog] tail (modrm + SIB).
  // Traps: base rbp/r13 with mod 0 means "no base, disp32 follows",
  // so use mod 1 with disp8 0; index rsp/r12 cannot be encoded at
  // all (SIB index 100 means no index), so callers route that case
  // through a scratch register (sibScratch below).
  void sibTail(int regField, int base, int index, int scaleLog) {
    if ((base & 7) == 5) {
      modrm(1, regField, 4);
      byte((uint8_t)((scaleLog << 6) | ((index & 7) << 3) | (base & 7)));
      byte(0);
    } else {
      modrm(0, regField, 4);
      byte((uint8_t)((scaleLog << 6) | ((index & 7) << 3) | (base & 7)));
    }
  }
  static int sibScratch(int a, int b, int c) {
    for (int r : {RCX, RAX, RDX})
      if (r != a && r != b && r != c) return r;
    return RCX;
  }
  void testRegReg(int a, int b) { rr(0x85, b, a); }
  void xorRegReg(int dst, int src) { rr(0x31, src, dst); }
  void andRegReg(int dst, int src) { rr(0x21, src, dst); }
  void orRegReg(int dst, int src) { rr(0x09, src, dst); }
  void imulRegReg(int dst, int src) {
    rex(true, dst, 0, src); byte(0x0F); byte(0xAF); modrm(3, dst, src);
  }
  void negReg(int r) { rex(true, 0, 0, r); byte(0xF7); modrm(3, 3, r); }
  void imulRegImm(int dst, int src, int32_t imm) {
    rex(true, dst, 0, src);
    if (imm >= -128 && imm <= 127) { byte(0x6B); modrm(3, dst, src); byte((uint8_t)imm); }
    else { byte(0x69); modrm(3, dst, src); imm32(imm); }
  }
  void shlRegImm(int r, int imm) {
    rex(true, 0, 0, r); byte(0xC1); modrm(3, 4, r); byte((uint8_t)imm);
  }
  void sarRegImm(int r, int imm) {
    rex(true, 0, 0, r); byte(0xC1); modrm(3, 7, r); byte((uint8_t)imm);
  }
  void shrRegImm(int r, int imm) {
    rex(true, 0, 0, r); byte(0xC1); modrm(3, 5, r); byte((uint8_t)imm);
  }
  // test reg, imm32
  void testLowByteImm(int r, uint8_t imm) {  // test r8b, imm8
    if (r >= 8) byte(0x41);       // REX.B
    else if (r >= 4) byte(0x40);  // REX for spl/bpl/sil/dil
    byte(0xF6); modrm(3, 0, r & 7); byte(imm);
  }
  void testRegImm(int r, int32_t imm) {
    if (r == RAX && imm >= 0 && imm <= 255) {
      byte(0xA8); byte((uint8_t)imm);  // test al, imm8 (ZF is exact)
      return;
    }
    rex(true, 0, 0, r); byte(0xF7); modrm(3, 0, r); imm32(imm);
  }
  // lea dst, [base + index*scale] with scale 1/2/4/8
  void leaRegScaled(int dst, int base, int index, int scale) {
    int s = scale == 1 ? 0 : scale == 2 ? 1 : scale == 4 ? 2 : 3;
    if ((index & 7) == 4) {  // rsp/r12 cannot be a SIB index
      int scratch = sibScratch(dst, base, index);
      pushReg(scratch); movRegReg(scratch, index);
      leaRegScaled(dst, base, scratch, scale);
      popReg(scratch);
      return;
    }
    rex(true, dst, index, base);
    byte(0x8D);
    sibTail(dst, base, index, s);
  }
  void mulReg(int r) {  // unsigned mul r/m64: rdx:rax = rax * r
    rex(true, 0, 0, r); byte(0xF7); modrm(3, 4, r);
  }
  void imulOneReg(int r) {  // signed imul r/m64: rdx:rax = rax * r
    rex(true, 0, 0, r); byte(0xF7); modrm(3, 5, r);
  }
  void mulOneReg(int r) {  // unsigned mul r/m64: rdx:rax = rax * r
    rex(true, 0, 0, r); byte(0xF7); modrm(3, 4, r);
  }
  void andRegImm(int reg, int32_t imm) { aluRegImm(4, reg, imm); }
  // lea dst, [base + index]
  void leaRegBaseIndex(int dst, int base, int index) {
    if ((index & 7) == 4) {  // rsp/r12 cannot be a SIB index
      int scratch = sibScratch(dst, base, index);
      pushReg(scratch); movRegReg(scratch, index);
      leaRegBaseIndex(dst, base, scratch);
      popReg(scratch);
      return;
    }
    rex(true, dst, index, base);
    byte(0x8D);
    sibTail(dst, base, index, 0);
  }
  // lea dst, [src + disp]
  void leaRegDisp(int dst, int src, int32_t disp) {
    rex(true, dst, 0, src); byte(0x8D);
    if (disp == 0 && (src & 7) != 5) {
      modrm(0, dst, src);
      if ((src & 7) == 4) byte(0x24);  // SIB: no index, base = src
    } else if (disp >= -128 && disp <= 127) {
      modrm(1, dst, src);
      if ((src & 7) == 4) byte(0x24);
      byte((uint8_t)disp);
    } else {
      modrm(2, dst, src);
      if ((src & 7) == 4) byte(0x24);
      imm32(disp);
    }
  }
  void cmov(int cond, int dst, int src) {
    rex(true, dst, 0, src); byte(0x0F); byte((uint8_t)(0x40 + cond)); modrm(3, dst, src);
  }
  // mov dst, [base + disp]
  void load(int dst, int base, int32_t disp) {
    rex(true, dst, 0, base); byte(0x8B);
    if (disp == 0 && (base & 7) != 5) {
      modrm(0, dst, base);
      if ((base & 7) == 4) byte(0x24);
    } else if (disp >= -128 && disp <= 127) {
      modrm(1, dst, base);
      if ((base & 7) == 4) byte(0x24);
      byte((uint8_t)disp);
    } else {
      modrm(2, dst, base);
      if ((base & 7) == 4) byte(0x24);
      imm32(disp);
    }
  }
  // rsp-relative accesses use these dedicated forms (SIB byte required).
  void loadRsp(int dst, int32_t disp) {
    rex(true, dst, 0, 4); byte(0x8B);
    if (disp >= -128 && disp <= 127) { modrm(1, dst, 4); byte(0x24); byte((uint8_t)disp); }
    else { modrm(2, dst, 4); byte(0x24); imm32(disp); }
  }
  void store(int base, int32_t disp, int src) {
    rex(true, src, 0, base); byte(0x89);
    if (disp == 0 && (base & 7) != 5) {
      modrm(0, src, base);
      if ((base & 7) == 4) byte(0x24);
    } else if (disp >= -128 && disp <= 127) {
      modrm(1, src, base);
      if ((base & 7) == 4) byte(0x24);
      byte((uint8_t)disp);
    } else {
      modrm(2, src, base);
      if ((base & 7) == 4) byte(0x24);
      imm32(disp);
    }
  }
  void storeImm(int base, int32_t disp, int32_t imm) {
    rex(true, 0, 0, base); byte(0xC7);
    if (disp == 0 && (base & 7) != 5) {
      modrm(0, 0, base);
      if ((base & 7) == 4) byte(0x24);
    } else if (disp >= -128 && disp <= 127) {
      modrm(1, 0, base);
      if ((base & 7) == 4) byte(0x24);
      byte((uint8_t)disp);
    } else {
      modrm(2, 0, base);
      if ((base & 7) == 4) byte(0x24);
      imm32(disp);
    }
    imm32(imm);
  }
  // mov dst, [base + index*8]
  void loadSIB(int dst, int base, int index) {
    if ((index & 7) == 4) {  // rsp/r12 cannot be a SIB index
      int scratch = sibScratch(dst, base, index);
      pushReg(scratch); movRegReg(scratch, index);
      loadSIB(dst, base, scratch);
      popReg(scratch);
      return;
    }
    rex(true, dst, index, base); byte(0x8B);
    sibTail(dst, base, index, 3);
  }
  void storeSIB(int base, int index, int src) {
    if ((index & 7) == 4) {  // rsp/r12 cannot be a SIB index
      int scratch = sibScratch(src, base, index);
      pushReg(scratch); movRegReg(scratch, index);
      storeSIB(base, scratch, src);
      popReg(scratch);
      return;
    }
    rex(true, src, index, base); byte(0x89);
    sibTail(src, base, index, 3);
  }
  void leaRip(int dst, const std::string& dataLabel, int64_t addend = 0) {
    rex(true, dst, 0, 0); byte(0x8D); modrm(0, dst, 5);
    fixups.push_back({code.size(), Fixup::DataLabel, dataLabel, addend});
    imm32(0);
  }
  void loadRip(int dst, const std::string& dataLabel, int64_t addend = 0) {
    rex(true, dst, 0, 0); byte(0x8B); modrm(0, dst, 5);
    fixups.push_back({code.size(), Fixup::DataLabel, dataLabel, addend});
    imm32(0);
  }
  void storeRip(const std::string& dataLabel, int64_t addend, int src) {
    rex(true, src, 0, 0); byte(0x89); modrm(0, src, 5);
    fixups.push_back({code.size(), Fixup::DataLabel, dataLabel, addend});
    imm32(0);
  }
  void leaCode(int dst, const std::string& name) {  // lea dst, [rip+disp] to code label
    rex(true, dst, 0, 0); byte(0x8D); modrm(0, dst, 5);
    fixups.push_back({code.size(), Fixup::CodeLabel, name, 0});
    imm32(0);
  }
  void callLabel(const std::string& name) {
    byte(0xE8);
    fixups.push_back({code.size(), Fixup::CodeLabel, name, 0});
    imm32(0);
  }
  void callRuntime(const std::string& name) {
    byte(0xE8);
    fixups.push_back({code.size(), Fixup::RuntimeSym, name, 0});
    imm32(0);
  }
  // RIP-relative access to a runtime global (exported as a data
  // symbol by emit-runtime; see genRecordAlloc).
  void loadRipRuntime(int dst, const std::string& name) {
    rex(true, dst, 0, 0); byte(0x8B); modrm(0, dst, 5);
    fixups.push_back({code.size(), Fixup::RuntimeSym, name, 0});
    imm32(0);
  }
  void storeRipRuntime(const std::string& name, int src) {
    rex(true, src, 0, 0); byte(0x89); modrm(0, src, 5);
    fixups.push_back({code.size(), Fixup::RuntimeSym, name, 0});
    imm32(0);
  }
  void cmpRegRipRuntime(int reg, const std::string& name) {
    rex(true, reg, 0, 0); byte(0x3B); modrm(0, reg, 5);
    fixups.push_back({code.size(), Fixup::RuntimeSym, name, 0});
    imm32(0);
  }
  void aluRipImmRuntime(int ext, const std::string& name, int32_t imm) {
    rex(true, 0, 0, 0); byte(0x81); modrm(0, ext, 5);
    // Addend -4: the imm32 follows the displacement field, so RIP
    // at the next instruction is 4 bytes past the usual point.
    fixups.push_back({code.size(), Fixup::RuntimeSym, name, -4});
    imm32(0); imm32(imm);
  }
  void callImport(const std::string& name) {
    byte(0xFF); byte(0x15);
    fixups.push_back({code.size(), Fixup::Import, name, 0});
    imm32(0);
  }
  // Direct call to a Linux PLT stub (the import slot VA the linker
  // assigns on Linux is the stub itself, not a GOT slot).
  void callImportDirect(const std::string& name) {
    byte(0xE8);
    fixups.push_back({code.size(), Fixup::Import, name, 0});
    imm32(0);
  }
  void jmpLabel(const std::string& name) {
    byte(0xE9);
    fixups.push_back({code.size(), Fixup::CodeLabel, name, 0});
    imm32(0);
  }
  // cond: 0x4 eq, 0x5 ne, 0xC lt, 0xD ge, 0xE le, 0xF gt, 0x2 below, 0x3 ae, 0x6 be, 0x7 above
  void jcc(int cond, const std::string& name) {
    byte(0x0F); byte((uint8_t)(0x80 + cond));
    fixups.push_back({code.size(), Fixup::CodeLabel, name, 0});
    imm32(0);
  }
  void setcc(int cond) {  // setcc al; movzx eax, al
    byte(0x0F); byte((uint8_t)(0x90 + cond)); byte(0xC0);
    byte(0x0F); byte(0xB6); byte(0xC0);
  }
  void setccReg(int cond, int r) {  // setcc r8b; movzx r, r8b
    if (r >= 8) byte(0x41);
    else if (r >= 4) byte(0x40);  // spl/bpl/sil/dil need a REX (else ah/ch/dh/bh)
    byte(0x0F); byte((uint8_t)(0x90 + cond)); modrm(3, 0, r);
    rex(false, r, 0, r); byte(0x0F); byte(0xB6); modrm(3, r, r);
  }
  void leaRspDisp(int32_t disp) {  // lea rsp, [rbp + disp]
    rex(true, RSP, 0, RBP); byte(0x8D);
    if (disp >= -128 && disp <= 127) { modrm(1, RSP, RBP); byte((uint8_t)disp); }
    else { modrm(2, RSP, RBP); imm32(disp); }
  }
  void ret() { byte(0xC3); }
  // SSE helpers (xmm0/xmm1 only)
  void movqXmmReg(int xmm, int reg) {
    byte(0x66); rex(true, xmm, 0, reg); byte(0x0F); byte(0x6E); modrm(3, xmm, reg);
  }
  void movqRegXmm(int reg, int xmm) {
    byte(0x66); rex(true, xmm, 0, reg); byte(0x0F); byte(0x7E); modrm(3, xmm, reg);
  }
  void movqXmmRsp(int xmm, int32_t disp) {  // movq xmm, [rsp+disp]
    byte(0xF3); rex(false, xmm, 0, 4); byte(0x0F); byte(0x7E);
    if (disp >= -128 && disp <= 127) { modrm(1, xmm, 4); byte(0x24); byte((uint8_t)disp); }
    else { modrm(2, xmm, 4); byte(0x24); imm32(disp); }
  }
  void sseOp(int opcode, int dst, int src) {  // addsd/subsd/mulsd/divsd/minsd/maxsd
    byte(0xF2); byte(0x0F); byte((uint8_t)opcode); modrm(3, dst, src);
  }
  void cvtsi2sd(int xmm, int reg) {
    byte(0xF2); rex(true, xmm, 0, reg); byte(0x0F); byte(0x2A); modrm(3, xmm, reg);
  }
  void cvttsd2si(int reg, int xmm) {
    byte(0xF2); rex(true, reg, 0, xmm); byte(0x0F); byte(0x2C); modrm(3, reg, xmm);
  }
  void ucomisd(int a, int b) {
    byte(0x66); byte(0x0F); byte(0x2E); modrm(3, a, b);
  }
  void sqrtsd(int dst, int src) {
    byte(0xF2); byte(0x0F); byte(0x51); modrm(3, dst, src);
  }
  void roundsd(int dst, int src, int mode) {  // 0 nearest, 1 floor, 2 ceil
    byte(0x66); byte(0x0F); byte(0x3A); byte(0x0B); modrm(3, dst, src); byte((uint8_t)mode);
  }
};



// ------------------------------------------------------------------ loader
//
// Multi-file programs: import "helper.born" brings that file's
// functions, types, and globals into the program-wide namespace (a
// duplicate name in two plainly-imported files is a compile error
// naming both files). import "mathx.born" as mathx (or a package
// import import "mathx") is a separate namespace instance: the
// entry file plus the files it plain-imports, with declarations
// renamed alias$<hash>$name and only pub declarations reachable
// through the alias. Renaming is scope-aware and happens here, so
// the checker, optimizer, and code generators see ordinary names.
// Only the main file may contain start. Imported files may import
// further files; a file imported more than once into one instance
// is included once; circular imports are an error. Paths are
// relative to the importing file. Built-in module imports (fs, net,
// ...) stay per file: each file imports what it uses.

// Read a source file. Only regular files are accepted: a directory,
// FIFO, or device (for example /dev/zero) must error cleanly instead
// of hanging or reading forever. Source size is capped, and a NUL
// byte is rejected rather than silently truncating the program.
// On failure returns false and sets err to a clear message.
static bool readFileText(const std::string& path, std::string& out,
                         std::string& err) {
  std::error_code ec;
  auto st = std::filesystem::status(path, ec);
  if (ec || !std::filesystem::exists(st)) {
    err = "cannot open " + path;
    return false;
  }
  if (!std::filesystem::is_regular_file(st)) {
    err = path + " is not a regular file";
    return false;
  }
  auto size = std::filesystem::file_size(path, ec);
  if (!ec && size > kMaxSourceBytes) {
    err = path + " is too large (source limit is " +
          std::to_string(kMaxSourceBytes / (1024 * 1024)) + " MiB)";
    return false;
  }
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    err = "cannot open " + path;
    return false;
  }
  out.clear();
  char buf[65536];
  while (in) {
    in.read(buf, sizeof(buf));
    std::streamsize got = in.gcount();
    if (got > 0) {
      if (out.size() + (size_t)got > kMaxSourceBytes) {
        err = path + " is too large (source limit is " +
              std::to_string(kMaxSourceBytes / (1024 * 1024)) + " MiB)";
        return false;
      }
      out.append(buf, (size_t)got);
    }
  }
  if (in.bad()) {
    err = "cannot read " + path;
    return false;
  }
  size_t nul = out.find('\0');
  if (nul != std::string::npos) {
    int line = 1;
    for (size_t i = 0; i < nul; i++)
      if (out[i] == '\n') line++;
    err = path + " contains a NUL byte at line " + std::to_string(line) +
          " (Born source is plain text)";
    return false;
  }
  return true;
}

static void mergeProgram(Program& dst, Program& src) {
  for (auto& m : src.imports) dst.imports.insert(m);
  for (auto& m : src.importOrder)
    if (std::find(dst.importOrder.begin(), dst.importOrder.end(), m) ==
        dst.importOrder.end())
      dst.importOrder.push_back(m);
  for (auto& kv : src.importsByFile) {
    dst.importsByFile[kv.first];  // keep files with no std imports
    for (auto& m : kv.second) dst.importsByFile[kv.first].insert(m);
  }
  for (auto& g : src.globals) dst.globals.push_back(g);
  for (auto& name : src.recordOrder) {
    RecordDecl& rec = src.records[name];
    if (dst.records.count(name)) {
      const RecordDecl& other = dst.records[name];
      fail(rec.file, rec.line, rec.col,
           "type '" + prettyName(name) + "' is already defined in " + other.file +
               ":" + std::to_string(other.line),
           sourceLineOf(rec.file, rec.line));
    }
    dst.recordOrder.push_back(name);
    dst.records[name] = rec;
  }
  for (auto& name : src.functionOrder) {
    FuncDecl& fn = src.functions[name];
    if (dst.functions.count(name)) {
      const FuncDecl& other = dst.functions[name];
      fail(fn.file, fn.line, fn.col,
           "function '" + prettyName(name) + "' is already defined in " + other.file +
               ":" + std::to_string(other.line),
           sourceLineOf(fn.file, fn.line));
    }
    dst.functionOrder.push_back(name);
    dst.functions[name] = fn;
  }
  if (src.hasStart) {
    dst.hasStart = true;
    dst.startLine = src.startLine;
    dst.startBody = src.startBody;
  }
}

struct Loader {
  bool requireStart = true;  // false only for emit-runtime
  // Package imports: name -> entry file display path, filled by
  // the CLI package resolution before loading. Empty when there is
  // no manifest context (a package import is then an error).
  std::map<std::string, std::string> packages;
  // Direct URL imports (3.3.0): in pending mode (build/check) an
  // unresolved URL import records its spec here and loads as an
  // empty stub namespace; the CLI resolves the specs through the
  // package system (cache + born.lock), fills `packages` keyed by
  // the exact spec, and reloads. Mirrors src-born/loader.born.
  bool allowUrlPending = false;
  std::vector<std::string> urlPending;

  struct Instance;
  struct FileNode;
  using InstancePtr = std::shared_ptr<Instance>;

  enum class DeclKind { Fun, Record, Global };
  struct DeclInfo {
    bool hasFun = false, hasRecord = false, hasGlobal = false;
    bool funPub = false, recordPub = false, globalPub = false;
    bool globalFix = false;
    std::string funFile, recordFile, globalFile;
    int funLine = 0, recordLine = 0, globalLine = 0;
    int funCol = 0, recordCol = 0, globalCol = 0;
    bool has(DeclKind k) const {
      return k == DeclKind::Fun ? hasFun
             : k == DeclKind::Record ? hasRecord : hasGlobal;
    }
    bool pub(DeclKind k) const {
      return k == DeclKind::Fun ? funPub
             : k == DeclKind::Record ? recordPub : globalPub;
    }
    bool anyPub() const {
      return (hasFun && funPub) || (hasRecord && recordPub) ||
             (hasGlobal && globalPub);
    }
  };
  // One namespace instance: the program-wide plain namespace
  // (prefix ""), or a namespaced module (entry file plus the files
  // it plain-imports, transitively) whose declarations are renamed
  // with prefix alias$<fnv1a32 of the entry canonical path>$.
  struct Instance {
    std::string prefix;
    std::string firstAlias;  // alias of the first import (display)
    std::string entryCanon;
    bool loading = false;
    std::set<std::string> fileCanons;
    std::map<std::string, DeclInfo> decls;  // original name -> decl
    std::vector<FileNode*> files;
  };
  struct FileNode {
    InstancePtr inst;
    std::string canon, display;
    Program own;
    std::map<std::string, InstancePtr> aliases;
    std::map<std::string, FileImport> aliasSites;
    int completion = -1;
  };

  std::vector<std::unique_ptr<FileNode>> nodes;
  std::vector<FileNode*> completionOrder;  // imports before importer
  std::vector<FileNode*> stack;            // import chain (cycles)
  std::vector<InstancePtr> instances;
  std::map<std::string, InstancePtr> nsInstances;  // entry canon -> inst
  InstancePtr globalInst;

  static std::string canonPath(const std::string& displayPath) {
    std::error_code ec;
    return std::filesystem::weakly_canonical(
               std::filesystem::absolute(displayPath, ec), ec)
        .string();
  }
  [[noreturn]] static void failAt(const std::string& file, int line,
                                  int col, const std::string& msg) {
    fail(file, line, col, msg, sourceLineOf(file, line));
  }
  [[noreturn]] static void failExpr(const Expr& e,
                                    const std::string& msg) {
    failAt(e.file, e.line, e.col, msg);
  }

  Program load(const std::string& displayPath, bool isMain,
               const FileImport* site) {
    globalInst = std::make_shared<Instance>();
    instances.push_back(globalInst);
    traverse(globalInst, displayPath, isMain, site);
    collectDecls();
    validateAliases();
    for (FileNode* node : completionOrder) renameFile(node);
    Program result;
    for (FileNode* node : completionOrder)
      mergeProgram(result, node->own);
    return result;
  }

  [[noreturn]] void circular(const FileImport& site, size_t from,
                             const std::string& targetDisplay) {
    std::string chain;
    for (size_t j = from; j < stack.size(); j++)
      chain += stack[j]->display + " -> ";
    chain += targetDisplay;
    failAt(site.file, site.line, site.col, "circular import: " + chain);
  }

  FileNode* traverse(InstancePtr inst, const std::string& displayPath,
                     bool isMain, const FileImport* site) {
    std::string canon = canonPath(displayPath);
    if (inst->fileCanons.count(canon)) {
      for (size_t i = 0; i < stack.size(); i++)
        if (stack[i]->inst == inst && stack[i]->canon == canon && site)
          circular(*site, i, displayPath);
      for (FileNode* f : inst->files)
        if (f->canon == canon) return f;
      return nullptr;  // unreachable: fileCanons and files agree
    }
    // stack holds the main file plus the imports above this one,
    // so this allows kMaxImportDepth imported files in a chain.
    if ((int)stack.size() > kMaxImportDepth) {
      if (site)
        failAt(site->file, site->line, site->col,
               "import chain is too deep (limit " +
                   std::to_string(kMaxImportDepth) + " files)");
      fail(displayPath, 0, 0, "import chain is too deep", "");
    }
    std::string source, readErr;
    if (!readFileText(displayPath, source, readErr)) {
      if (site && site->package)
        failAt(site->file, site->line, site->col,
               "cannot open package '" + site->path + "' entry file " +
                   displayPath + ": " + readErr);
      if (site)
        failAt(site->file, site->line, site->col,
               "cannot open imported file '" + site->path +
                   "' (looked for " + displayPath + "): " + readErr);
      fail(displayPath, 0, 0, readErr, "");
    }
    Lexer lexer(displayPath, source);
    Parser parser(displayPath, lexer, lexer.run());
    auto owner = std::make_unique<FileNode>();
    FileNode* node = owner.get();
    node->inst = inst;
    node->canon = canon;
    node->display = displayPath;
    node->own = parser.parseProgram(isMain, isMain && requireStart);
    nodes.push_back(std::move(owner));
    inst->files.push_back(node);
    inst->fileCanons.insert(canon);
    stack.push_back(node);
    std::filesystem::path dir =
        std::filesystem::path(displayPath).parent_path();
    for (size_t idx = 0; idx < node->own.fileImports.size(); idx++) {
      FileImport imp = node->own.fileImports[idx];
      if (!imp.namespaced) {
        std::filesystem::path child = std::filesystem::path(imp.path);
        if (child.is_relative()) child = dir / child;
        traverse(inst, child.lexically_normal().string(), false, &imp);
        continue;
      }
      std::string targetDisplay;
      if (imp.package) {
        auto it = packages.find(imp.path);
        if (it == packages.end()) {
          if (imp.url && allowUrlPending) {
            if (std::find(urlPending.begin(), urlPending.end(),
                          imp.path) == urlPending.end())
              urlPending.push_back(imp.path);
            std::string stubCanon = "url:" + imp.path;
            InstancePtr stub;
            auto sit = nsInstances.find(stubCanon);
            if (sit != nsInstances.end()) {
              stub = sit->second;
            } else {
              stub = std::make_shared<Instance>();
              stub->firstAlias = imp.alias;
              stub->entryCanon = stubCanon;
              stub->prefix = imp.alias + "$" +
                             hexPadded(fnv1a32(stubCanon), 8) + "$";
              nsInstances[stubCanon] = stub;
              instances.push_back(stub);
            }
            node->aliases[imp.alias] = stub;
            node->aliasSites[imp.alias] = imp;
            continue;
          }
          if (imp.url)
            failAt(imp.file, imp.line, imp.col,
                   "direct URL import '" + imp.path +
                       "' is not resolved here; run born build or "
                       "born check so it can be fetched into the "
                       "package cache and pinned in born.lock");
          failAt(imp.file, imp.line, imp.col,
                 "unknown package '" + imp.path +
                     "' (add it to born.toml dependencies and run: "
                     "born install)");
        }
        targetDisplay = it->second;
      } else {
        std::filesystem::path child = std::filesystem::path(imp.path);
        if (child.is_relative()) child = dir / child;
        targetDisplay = child.lexically_normal().string();
      }
      std::string targetCanon = canonPath(targetDisplay);
      InstancePtr target;
      auto it = nsInstances.find(targetCanon);
      if (it != nsInstances.end()) {
        target = it->second;
        if (target->loading) {
          size_t from = 0;
          for (size_t i = 0; i < stack.size(); i++)
            if (stack[i]->inst == target &&
                stack[i]->canon == targetCanon) {
              from = i;
              break;
            }
          circular(imp, from, targetDisplay);
        }
      } else {
        target = std::make_shared<Instance>();
        target->firstAlias = imp.alias;
        target->entryCanon = targetCanon;
        std::string canonSlash = targetCanon;
        for (char& c : canonSlash)
          if (c == '\\') c = '/';
        target->prefix = imp.alias + "$" +
                         hexPadded(fnv1a32(canonSlash), 8) + "$";
        nsInstances[targetCanon] = target;
        instances.push_back(target);
        target->loading = true;
        traverse(target, targetDisplay, false, &imp);
        target->loading = false;
      }
      node->aliases[imp.alias] = target;
      node->aliasSites[imp.alias] = imp;
    }
    stack.pop_back();
    node->completion = (int)completionOrder.size();
    completionOrder.push_back(node);
    return node;
  }

  static std::string displayDecl(const InstancePtr& inst,
                                 const std::string& name) {
    return inst->prefix.empty() ? name
                                : inst->firstAlias + "." + name;
  }

  void addDecl(const InstancePtr& inst, DeclKind kind,
               const std::string& name, bool isPub, bool isFix,
               const std::string& file, int line, int col) {
    DeclInfo& d = inst->decls[name];
    std::string shown = displayDecl(inst, name);
    if (d.has(kind)) {
      if (kind == DeclKind::Fun)
        failAt(file, line, col,
               "function '" + shown + "' is already defined in " +
                   d.funFile + ":" + std::to_string(d.funLine));
      if (kind == DeclKind::Record)
        failAt(file, line, col,
               "type '" + shown + "' is already defined in " +
                   d.recordFile + ":" + std::to_string(d.recordLine));
      failAt(file, line, col, "'" + shown + "' is already declared");
    }
    // A global cannot share a name with a function or type (the
    // checker rule, applied here so namespace members stay
    // unambiguous). A function and a type may share a name: calls
    // and constructions tell them apart.
    if (kind == DeclKind::Global && (d.hasFun || d.hasRecord))
      failAt(file, line, col,
             "'" + shown + "' is already used by a function or type");
    if (kind != DeclKind::Global && d.hasGlobal)
      failAt(d.globalFile, d.globalLine, d.globalCol,
             "'" + shown + "' is already used by a function or type");
    switch (kind) {
      case DeclKind::Fun:
        d.hasFun = true; d.funPub = isPub;
        d.funFile = file; d.funLine = line; d.funCol = col;
        break;
      case DeclKind::Record:
        d.hasRecord = true; d.recordPub = isPub;
        d.recordFile = file; d.recordLine = line; d.recordCol = col;
        break;
      case DeclKind::Global:
        d.hasGlobal = true; d.globalPub = isPub; d.globalFix = isFix;
        d.globalFile = file; d.globalLine = line; d.globalCol = col;
        break;
    }
  }

  void collectDecls() {
    for (auto& inst : instances) {
      std::vector<FileNode*> files = inst->files;
      std::sort(files.begin(), files.end(),
                [](FileNode* a, FileNode* b) {
                  return a->completion < b->completion;
                });
      for (FileNode* node : files) {
        Program& prog = node->own;
        for (auto& name : prog.recordOrder) {
          RecordDecl& rec = prog.records[name];
          addDecl(inst, DeclKind::Record, name, rec.isPub, false,
                  rec.file, rec.line, rec.col);
        }
        for (auto& name : prog.functionOrder) {
          FuncDecl& fn = prog.functions[name];
          addDecl(inst, DeclKind::Fun, name, fn.isPub, false, fn.file,
                  fn.line, fn.col);
        }
        for (auto& g : prog.globals)
          addDecl(inst, DeclKind::Global, g.name, g.isPub, g.isFix,
                  g.file, g.line, g.col);
      }
    }
  }

  void validateAliases() {
    for (auto& owner : nodes) {
      FileNode* node = owner.get();
      for (auto& kv : node->aliasSites) {
        const std::string& alias = kv.first;
        bool clash = node->own.records.count(alias) ||
                     node->own.functions.count(alias);
        for (auto& g : node->own.globals)
          if (g.name == alias) clash = true;
        if (clash)
          failAt(kv.second.file, kv.second.aliasLine,
                 kv.second.aliasCol,
                 "import alias '" + alias +
                     "' conflicts with a top-level name in this file; "
                     "pick another alias");
      }
    }
  }

  // Resolve alias.member for one wanted kind, checking that the
  // member exists and is pub. Returns the internal (mangled) name.
  std::string resolveMember(FileNode* node, const std::string& alias,
                            const std::string& member, DeclKind want,
                            const std::string& file, int line, int col,
                            const std::string& wrongKind) {
    InstancePtr target = node->aliases[alias];
    if (target->entryCanon.rfind("url:", 0) == 0)
      return target->prefix + member;  // pending URL stub
    auto it = target->decls.find(member);
    if (it == target->decls.end())
      failAt(file, line, col,
             "module '" + alias + "' has no '" + member + "'");
    const DeclInfo& d = it->second;
    if (d.has(want)) {
      if (!d.pub(want))
        failAt(file, line, col,
               "'" + member + "' is private in module '" + alias +
                   "' (mark it pub to export it)");
      return target->prefix + member;
    }
    if (!d.anyPub())
      failAt(file, line, col,
             "'" + member + "' is private in module '" + alias +
                 "' (mark it pub to export it)");
    failAt(file, line, col, wrongKind);
  }
  std::string resolveMemberExpr(FileNode* node,
                                const std::string& alias,
                                const std::string& member,
                                DeclKind want, const Expr& e,
                                const std::string& wrongKind) {
    return resolveMember(node, alias, member, want, e.file, e.line,
                         e.col, wrongKind);
  }

  [[noreturn]] void notModule(FileNode* node, const std::string& alias,
                              const Expr& e, bool isLocal) {
    if (isLocal || node->inst->decls.count(alias))
      failExpr(e, "'" + alias +
                      "' is not a module; only an imported namespace "
                      "alias can be used like " +
                      alias + ".name");
    failExpr(e, "unknown module alias '" + alias +
                    "' (import it first, like: import \"" + alias +
                    ".born\" as " + alias + ")");
  }

  void rewriteType(FileNode* node, Type& t, const std::string& file,
                   int line, int col) {
    if ((t.kind == TypeKind::List || t.kind == TypeKind::Map) && t.elem) {
      rewriteType(node, *t.elem, file, line, col);
      return;
    }
    if (t.kind != TypeKind::Record) return;
    size_t dot = t.record.find('.');
    if (dot != std::string::npos) {
      std::string alias = t.record.substr(0, dot);
      std::string member = t.record.substr(dot + 1);
      if (!node->aliases.count(alias))
        failAt(file, line, col, "unknown type '" + t.record + "'");
      t.record = resolveMember(
          node, alias, member, DeclKind::Record, file, line, col,
          "'" + alias + "." + member + "' is not a type in module '" +
              alias + "'");
      return;
    }
    auto it = node->inst->decls.find(t.record);
    if (it != node->inst->decls.end() && it->second.hasRecord)
      t.record = node->inst->prefix + t.record;
    // Otherwise leave it: the checker reports the unknown type.
  }

  using Scope = std::vector<std::set<std::string>>;
  static bool isLocal(const Scope& scopes, const std::string& name) {
    for (auto& sc : scopes)
      if (sc.count(name)) return true;
    return false;
  }

  // Scope-aware renaming of one expression tree. Iterative: a flat
  // operator chain is thousands of nodes deep. Locals/params shadow
  // globals and (for field access) aliases; a dotted call is
  // always a namespace call.
  void renameExpr(FileNode* node, const ExprPtr& root,
                  const Scope& scopes) {
    if (!root) return;
    const std::string& prefix = node->inst->prefix;
    std::vector<ExprPtr> work = {root};
    auto pushKids = [&](const ExprPtr& e) {
      for (size_t i = e->fields.size(); i-- > 0;)
        work.push_back(e->fields[i].second);
      for (size_t i = e->args.size(); i-- > 0;)
        work.push_back(e->args[i]);
    };
    while (!work.empty()) {
      ExprPtr e = work.back();
      work.pop_back();
      switch (e->kind) {
        case Expr::Ident: {
          if (!isLocal(scopes, e->text)) {
            auto it = node->inst->decls.find(e->text);
            if (it != node->inst->decls.end() && it->second.hasGlobal)
              e->text = prefix + e->text;
          }
          break;
        }
        case Expr::Call: {
          size_t dot = e->text.find('.');
          if (dot != std::string::npos) {
            std::string alias = e->text.substr(0, dot);
            std::string member = e->text.substr(dot + 1);
            if (!node->aliases.count(alias))
              notModule(node, alias, *e, isLocal(scopes, alias));
            e->text = resolveMemberExpr(
                node, alias, member, DeclKind::Fun, *e,
                "'" + alias + "." + member +
                    "' is not a function in module '" + alias +
                    "'; it cannot be called");
          } else if (!isLocal(scopes, e->text)) {
            auto it = node->inst->decls.find(e->text);
            if (it != node->inst->decls.end() && it->second.hasFun)
              e->text = prefix + e->text;
          }
          pushKids(e);
          break;
        }
        case Expr::RecordLit: {
          size_t dot = e->text.find('.');
          if (dot != std::string::npos) {
            std::string alias = e->text.substr(0, dot);
            std::string member = e->text.substr(dot + 1);
            if (!node->aliases.count(alias))
              notModule(node, alias, *e, isLocal(scopes, alias));
            e->text = resolveMemberExpr(
                node, alias, member, DeclKind::Record, *e,
                "'" + alias + "." + member +
                    "' is not a type in module '" + alias +
                    "'; it cannot be constructed");
          } else {
            auto it = node->inst->decls.find(e->text);
            if (it != node->inst->decls.end() && it->second.hasRecord)
              e->text = prefix + e->text;
          }
          pushKids(e);
          break;
        }
        case Expr::Field: {
          ExprPtr base = e->args[0];
          if (base->kind == Expr::Ident &&
              node->aliases.count(base->text) &&
              !isLocal(scopes, base->text)) {
            std::string alias = base->text;
            std::string member = e->text;
            const DeclInfo& d =
                node->aliases[alias]->decls.count(member)
                    ? node->aliases[alias]->decls[member]
                    : DeclInfo();
            std::string what = d.hasFun && d.hasRecord
                                   ? "a function and a type"
                               : d.hasFun ? "a function"
                                          : "a type";
            std::string mangled = resolveMemberExpr(
                node, alias, member, DeclKind::Global, *e,
                "'" + alias + "." + member + "' is " + what +
                    " in module '" + alias + "', not a value");
            e->kind = Expr::Ident;
            e->text = mangled;
            e->text2.clear();
            e->args.clear();
          } else {
            work.push_back(base);
          }
          break;
        }
        case Expr::ModuleCall: {
          if (e->text == "thread" && e->text2 == "spawn" &&
              !e->args.empty()) {
            ExprPtr w = e->args[0];
            if (w->kind == Expr::Field && !w->args.empty() &&
                w->args[0]->kind == Expr::Ident &&
                node->aliases.count(w->args[0]->text) &&
                !isLocal(scopes, w->args[0]->text)) {
              std::string alias = w->args[0]->text;
              std::string member = w->text;
              std::string mangled = resolveMemberExpr(
                  node, alias, member, DeclKind::Fun, *w,
                  "'" + alias + "." + member +
                      "' is not a function in module '" + alias +
                      "'; thread.spawn needs a function");
              w->kind = Expr::Ident;
              w->text = mangled;
              w->text2.clear();
              w->args.clear();
            } else if (w->kind == Expr::Ident &&
                       !isLocal(scopes, w->text)) {
              auto it = node->inst->decls.find(w->text);
              if (it != node->inst->decls.end() && it->second.hasFun)
                w->text = prefix + w->text;
            }
            for (size_t i = e->args.size(); i-- > 1;)
              work.push_back(e->args[i]);
          } else {
            pushKids(e);
          }
          break;
        }
        default:
          pushKids(e);
          break;
      }
    }
  }

  void renameBlock(FileNode* node, std::vector<StmtPtr>& body,
                   Scope& scopes) {
    for (auto& s : body) renameStmt(node, s, scopes);
  }
  void renameScopedBlock(FileNode* node, std::vector<StmtPtr>& body,
                         Scope& scopes) {
    scopes.push_back({});
    renameBlock(node, body, scopes);
    scopes.pop_back();
  }
  void renameStmt(FileNode* node, StmtPtr s, Scope& scopes) {
    switch (s->kind) {
      case Stmt::VarDecl:
        rewriteType(node, s->declaredType, s->file, s->line, s->col);
        if (s->expr) renameExpr(node, s->expr, scopes);
        scopes.back().insert(s->name);
        break;
      case Stmt::Assign:
      case Stmt::CompoundAssign:
        renameExpr(node, s->target, scopes);
        renameExpr(node, s->expr, scopes);
        break;
      case Stmt::Out:
      case Stmt::ExprStmt:
      case Stmt::Fail:
      case Stmt::Ret:
        if (s->expr) renameExpr(node, s->expr, scopes);
        break;
      case Stmt::If:
        renameExpr(node, s->expr, scopes);
        renameScopedBlock(node, s->body, scopes);
        for (auto& ei : s->elseIfs) {
          renameExpr(node, ei.first, scopes);
          renameScopedBlock(node, ei.second, scopes);
        }
        if (s->hasElse) renameScopedBlock(node, s->elseBody, scopes);
        break;
      case Stmt::While:
        renameExpr(node, s->expr, scopes);
        renameScopedBlock(node, s->body, scopes);
        break;
      case Stmt::ForRange:
        renameExpr(node, s->expr, scopes);
        renameExpr(node, s->expr2, scopes);
        scopes.push_back({s->name});
        renameBlock(node, s->body, scopes);
        scopes.pop_back();
        break;
      case Stmt::ForList:
        renameExpr(node, s->expr, scopes);
        scopes.push_back({s->name});
        renameBlock(node, s->body, scopes);
        scopes.pop_back();
        break;
      case Stmt::Try:
        renameScopedBlock(node, s->body, scopes);
        scopes.push_back({s->name});
        renameBlock(node, s->elseBody, scopes);
        scopes.pop_back();
        break;
      case Stmt::Break:
      case Stmt::Continue:
        break;
    }
  }

  void renameFile(FileNode* node) {
    Program& prog = node->own;
    const std::string& prefix = node->inst->prefix;
    {
      std::map<std::string, RecordDecl> records;
      std::vector<std::string> order;
      for (auto& name : prog.recordOrder) {
        RecordDecl rec = prog.records[name];
        for (auto& f : rec.fields)
          rewriteType(node, f.second, rec.file, rec.line, rec.col);
        rec.name = prefix + name;
        order.push_back(rec.name);
        records[rec.name] = rec;
      }
      prog.records = records;
      prog.recordOrder = order;
    }
    {
      std::map<std::string, FuncDecl> functions;
      std::vector<std::string> order;
      for (auto& name : prog.functionOrder) {
        FuncDecl fn = prog.functions[name];
        for (auto& p : fn.params)
          rewriteType(node, p.type, p.file, p.line, p.col);
        rewriteType(node, fn.returnType, fn.file, fn.line, fn.col);
        Scope scopes = {{}};
        for (auto& p : fn.params) scopes.back().insert(p.name);
        renameBlock(node, fn.body, scopes);
        fn.name = prefix + name;
        order.push_back(fn.name);
        functions[fn.name] = fn;
      }
      prog.functions = functions;
      prog.functionOrder = order;
    }
    for (auto& g : prog.globals) {
      rewriteType(node, g.declaredType, g.file, g.line, g.col);
      Scope scopes;
      renameExpr(node, g.init, scopes);
      g.name = prefix + g.name;
    }
    if (prog.hasStart) {
      Scope scopes = {{}};
      renameBlock(node, prog.startBody, scopes);
    }
  }
};


// ------------------------------------------------------------------ optimizer
//
// Semantics-preserving passes run after type checking, before codegen:
// constant folding, algebraic identities that keep the non-constant side,
// short-circuit folding, inlining of small non-recursive functions
// (including multi-statement bodies that reduce to a conditional
// expression), and bounded recursive expansion of self-recursive
// functions (one call site inlined into the function itself, twice).
// Folding never removes a
// runtime error: division/remainder by zero and the INT64_MIN / -1 case
// are left for the runtime exactly as before, and integer arithmetic
// wraps modulo 2^64 exactly as the generated code does.

struct Optimizer {
  Program& prog;
  Checker& checker;
  std::set<std::string> cyclic;  // functions that can reach themselves
  int cseCounter = 0;
  int foldDepth = 0;  // fold recursion guard (belt and braces)

  Optimizer(Program& p, Checker& c) : prog(p), checker(c) {}

  static ExprPtr litInt(const ExprPtr& at, int64_t v) {
    auto e = std::make_shared<Expr>();
    e->kind = Expr::IntLit; e->line = at->line; e->col = at->col;
    e->type = Type::simple(TypeKind::Int); e->intVal = v;
    return e;
  }
  static ExprPtr litFloat(const ExprPtr& at, double v) {
    auto e = std::make_shared<Expr>();
    e->kind = Expr::FloatLit; e->line = at->line; e->col = at->col;
    e->type = Type::simple(TypeKind::Float); e->floatVal = v;
    return e;
  }
  static ExprPtr litBool(const ExprPtr& at, bool v) {
    auto e = std::make_shared<Expr>();
    e->kind = Expr::BoolLit; e->line = at->line; e->col = at->col;
    e->type = Type::simple(TypeKind::Bool); e->boolVal = v;
    return e;
  }
  static ExprPtr litStr(const ExprPtr& at, const std::string& v) {
    auto e = std::make_shared<Expr>();
    e->kind = Expr::StrLit; e->line = at->line; e->col = at->col;
    e->type = Type::simple(TypeKind::Str); e->text = v;
    return e;
  }
  static bool isNumLit(const ExprPtr& e, double& out) {
    if (e->kind == Expr::IntLit) { out = (double)e->intVal; return true; }
    if (e->kind == Expr::FloatLit) { out = e->floatVal; return true; }
    return false;
  }

  // Iterative (flat chains are thousands deep); stops early once
  // the count passes cap, since callers only compare to a threshold.
  static int nodeCount(const ExprPtr& e, int cap = 1000000000) {
    int n = 0;
    std::vector<ExprPtr> stack = {e};
    while (!stack.empty()) {
      ExprPtr cur = stack.back();
      stack.pop_back();
      if (++n > cap) return n;
      for (auto& a : cur->args) stack.push_back(a);
      for (auto& f : cur->fields) stack.push_back(f.second);
    }
    return n;
  }
  // Pure and cheap: no calls, input, indexing (bounds error), division
  // (zero error), allocation, or string building. Safe to duplicate or
  // evaluate in a different position relative to other pure expressions.
  static bool isPureSimple(const ExprPtr& e) {
    std::vector<ExprPtr> stack = {e};
    while (!stack.empty()) {
      ExprPtr cur = stack.back();
      stack.pop_back();
      switch (cur->kind) {
        case Expr::IntLit: case Expr::FloatLit: case Expr::BoolLit:
        case Expr::Ident:
          break;
        case Expr::Unary:
        case Expr::Field:
          stack.push_back(cur->args[0]);
          break;
        case Expr::Binary: {
          if (cur->text == "/" || cur->text == "%") {
            // Division by a nonzero constant cannot raise the runtime
            // div-by-zero error, so it is pure. -1 is excluded: the
            // INT64_MIN / -1 case must keep its original behavior.
            ExprPtr r = cur->args[1];
            bool constDivisor =
                (r->kind == Expr::IntLit && r->intVal != 0 && r->intVal != -1) ||
                (r->kind == Expr::FloatLit && r->floatVal != 0.0);
            if (!constDivisor) return false;
          }
          if (cur->args[0]->type.kind == TypeKind::Str) return false;
          stack.push_back(cur->args[0]);
          stack.push_back(cur->args[1]);
          break;
        }
        case Expr::Cond:
          for (auto& a : cur->args) stack.push_back(a);
          break;
        default:
          return false;
      }
    }
    return true;
  }
  // Iterative post-order clone (a function body being inlined can
  // contain a flat chain thousands of nodes deep).
  static ExprPtr clone(const ExprPtr& e,
                       const std::map<const Symbol*, ExprPtr>& subst) {
    struct Frame { ExprPtr node; size_t child; };
    auto substHit = [&](const ExprPtr& x, ExprPtr& out) {
      if (x->kind == Expr::Ident && x->symbol) {
        auto it = subst.find(x->symbol.get());
        if (it != subst.end()) { out = it->second; return true; }
      }
      return false;
    };
    ExprPtr hit;
    if (substHit(e, hit)) return hit;
    std::vector<Frame> stack = {{e, 0}};
    std::vector<ExprPtr> results;
    while (!stack.empty()) {
      Frame& fr = stack.back();
      size_t total = fr.node->args.size() + fr.node->fields.size();
      if (fr.child < total) {
        ExprPtr child = fr.child < fr.node->args.size()
                            ? fr.node->args[fr.child]
                            : fr.node->fields[fr.child - fr.node->args.size()].second;
        fr.child++;
        ExprPtr h;
        if (substHit(child, h)) results.push_back(h);
        else stack.push_back({child, 0});
        continue;
      }
      auto c = std::make_shared<Expr>(*fr.node);
      size_t base = results.size() - total;
      for (size_t i = 0; i < c->args.size(); i++) c->args[i] = results[base + i];
      for (size_t i = 0; i < c->fields.size(); i++)
        c->fields[i].second = results[base + c->args.size() + i];
      results.resize(base);
      results.push_back(c);
      stack.pop_back();
    }
    return results.back();
  }
  static void collectCalls(const ExprPtr& e, std::set<std::string>& out) {
    std::vector<ExprPtr> stack = {e};
    while (!stack.empty()) {
      ExprPtr cur = stack.back();
      stack.pop_back();
      if (cur->kind == Expr::Call) out.insert(cur->text);
      // thread.spawn(worker, arg) is a call edge to worker: the
      // function must be emitted even if nothing calls it directly.
      if (cur->kind == Expr::ModuleCall && cur->text == "thread" &&
          cur->text2 == "spawn" && !cur->args.empty() &&
          cur->args[0]->kind == Expr::Ident)
        out.insert(cur->args[0]->text);
      for (auto& a : cur->args) stack.push_back(a);
      for (auto& f : cur->fields) stack.push_back(f.second);
    }
  }
  static void collectCallsStmt(const StmtPtr& s, std::set<std::string>& out) {
    if (s->expr) collectCalls(s->expr, out);
    if (s->expr2) collectCalls(s->expr2, out);
    if (s->target) collectCalls(s->target, out);
    for (auto& b : s->body) collectCallsStmt(b, out);
    for (auto& ei : s->elseIfs) {
      collectCalls(ei.first, out);
      for (auto& b : ei.second) collectCallsStmt(b, out);
    }
    for (auto& b : s->elseBody) collectCallsStmt(b, out);
  }

  void computeCyclic() {
    std::map<std::string, std::set<std::string>> graph;
    for (auto& name : prog.functionOrder) {
      std::set<std::string> calls;
      for (auto& st : prog.functions[name].body) collectCallsStmt(st, calls);
      graph[name] = calls;
    }
    for (auto& name : prog.functionOrder) {
      std::set<std::string> seen;
      std::vector<std::string> stack(graph[name].begin(), graph[name].end());
      while (!stack.empty()) {
        std::string cur = stack.back(); stack.pop_back();
        if (cur == name) { cyclic.insert(name); break; }
        if (!seen.insert(cur).second) continue;
        auto it = graph.find(cur);
        if (it != graph.end())
          stack.insert(stack.end(), it->second.begin(), it->second.end());
      }
    }
  }


  static ExprPtr makeCond(const ExprPtr& cond, const ExprPtr& thenE,
                          const ExprPtr& elseE) {
    auto e = std::make_shared<Expr>();
    e->kind = Expr::Cond; e->line = cond->line; e->col = cond->col;
    e->type = thenE->type;
    e->args = {cond, thenE, elseE};
    return e;
  }
  // Pure except for calls to `selfName` with pure arguments (used for
  // recursive expansion; other calls could have side effects whose
  // order or count inlining would change).
  static bool isPureExceptSelf(const ExprPtr& e, const std::string& selfName) {
    std::vector<ExprPtr> stack = {e};
    while (!stack.empty()) {
      ExprPtr cur = stack.back();
      stack.pop_back();
      if (cur->kind == Expr::Call) {
        if (cur->text != selfName) return false;
        for (auto& a : cur->args) if (!isPureSimple(a)) return false;
      } else if (cur->kind == Expr::Cond || cur->kind == Expr::Binary ||
                 cur->kind == Expr::Unary) {
        for (auto& a : cur->args) stack.push_back(a);
      } else if (!isPureSimple(cur)) {
        return false;
      }
    }
    return true;
  }
  // Reduce a statement list to one expression, or nullptr:
  //   var x = <pure>  ...rest   -> rest with x substituted
  //   if c  ret a  end  ...rest -> Cond(c, a, rest)
  //   if c ret a else ret b end -> Cond(c, a, b)
  //   ret e                     -> e
  ExprPtr bodyToExpr(const std::vector<StmtPtr>& body, size_t i,
                     const std::string& selfName) {
    // Only small bodies inline; this also bounds the recursion over
    // a long statement list.
    if (body.size() - i > 64) return nullptr;
    if (i >= body.size()) return nullptr;
    StmtPtr s = body[i];
    bool last = i + 1 == body.size();
    if (s->kind == Stmt::Ret) {
      if (!last || !s->expr) return nullptr;
      return s->expr;
    }
    if (s->kind == Stmt::VarDecl) {
      if (!s->expr || last) return nullptr;
      if (!typeEq(s->expr->type, s->symbol->type)) return nullptr;
      if (!isPureExceptSelf(s->expr, selfName)) return nullptr;
      // A declaration whose initializer contains a self-call would be
      // duplicated by substitution; keep those out.
      std::set<std::string> calls;
      collectCalls(s->expr, calls);
      if (!calls.empty()) return nullptr;
      ExprPtr rest = bodyToExpr(body, i + 1, selfName);
      if (!rest) return nullptr;
      std::map<const Symbol*, ExprPtr> subst;
      subst[s->symbol.get()] = s->expr;
      return clone(rest, subst);
    }
    if (s->kind == Stmt::If && s->elseIfs.empty()) {
      if (s->body.size() != 1 || s->body[0]->kind != Stmt::Ret ||
          !s->body[0]->expr)
        return nullptr;
      if (!isPureExceptSelf(s->expr, selfName)) return nullptr;
      std::set<std::string> calls;
      collectCalls(s->expr, calls);
      if (!calls.empty()) return nullptr;  // condition must stay call-free
      if (s->hasElse) {
        if (!last || s->elseBody.size() != 1 ||
            s->elseBody[0]->kind != Stmt::Ret || !s->elseBody[0]->expr)
          return nullptr;
        if (!typeEq(s->body[0]->expr->type, s->elseBody[0]->expr->type))
          return nullptr;
        return makeCond(s->expr, s->body[0]->expr, s->elseBody[0]->expr);
      }
      if (last) return nullptr;
      ExprPtr rest = bodyToExpr(body, i + 1, selfName);
      if (!rest) return nullptr;
      if (!typeEq(s->body[0]->expr->type, rest->type)) return nullptr;
      return makeCond(s->expr, s->body[0]->expr, rest);
    }
    return nullptr;
  }
  static int countSelfCalls(const ExprPtr& e, const std::string& name) {
    int n = (e->kind == Expr::Call && e->text == name) ? 1 : 0;
    for (auto& a : e->args) n += countSelfCalls(a, name);
    for (auto& f : e->fields) n += countSelfCalls(f.second, name);
    return n;
  }
  static bool containsCond(const ExprPtr& e) {
    if (e->kind == Expr::Cond) return true;
    for (auto& a : e->args) if (containsCond(a)) return true;
    return false;
  }
  // Find the last (rightmost) self-call node in an expression tree.
  static ExprPtr* findLastSelfCall(ExprPtr& e, const std::string& name) {
    ExprPtr* found = nullptr;
    for (auto& a : e->args) {
      if (ExprPtr* inner = findLastSelfCall(a, name)) found = inner;
    }
    if (found) return found;
    if (e->kind == Expr::Call && e->text == name) return &e;
    return nullptr;
  }
  // Bounded recursive expansion: inline every self-call site into
  // the function itself, up to four rounds. Each round removes one
  // level of calls on every branch (the remaining calls get smaller
  // arguments), at the cost of duplicated guard tests and code
  // size, so expansion stops once the expression passes a node
  // cap. Only for small self-recursive functions with at least two
  // self-calls whose body reduces to a conditional expression.
  // Expanding every branch (rather than one) also exposes repeated
  // identical subcalls -- fib(n-6) reached by several paths --
  // which codegen's lazy pure-call CSE then computes once.
  void expandRecursive(FuncDecl& fn) {
    if (fn.returnType.kind == TypeKind::Void) return;
    ExprPtr bodyExpr = bodyToExpr(fn.body, 0, fn.name);
    if (!bodyExpr) return;
    if (!typeEq(bodyExpr->type, fn.returnType)) return;
    if (nodeCount(bodyExpr, 40) > 40) return;
    if (!isPureExceptSelf(bodyExpr, fn.name)) return;
    if (countSelfCalls(bodyExpr, fn.name) < 2) return;
    if (fn.body.empty() || fn.body.back()->kind != Stmt::Ret) return;
    // Snapshot: bodyExpr shares nodes with the final return
    // expression, so without a deep copy each expansion round
    // would expand the already-expanded tree again (exponential
    // compile time on three-way recursion).
    bodyExpr = clone(bodyExpr, {});
    std::function<bool(ExprPtr&)> expandAll = [&](ExprPtr& e) -> bool {
      if (!e) return true;
      if (e->kind == Expr::Call && e->text == fn.name) {
        if (e->args.size() != fn.params.size()) return false;
        for (size_t i = 0; i < e->args.size(); i++)
          if (!isPureSimple(e->args[i]) ||
              !typeEq(e->args[i]->type, fn.params[i].type))
            return false;
        std::map<const Symbol*, ExprPtr> subst;
        for (size_t i = 0; i < e->args.size() &&
                            i < fn.localsInOrder.size(); i++)
          subst[fn.localsInOrder[i].get()] = e->args[i];
        e = clone(bodyExpr, subst);
        return true;
      }
      for (auto& a : e->args) if (!expandAll(a)) return false;
      for (auto& f : e->fields) if (!expandAll(f.second)) return false;
      return true;
    };
    for (int depth = 0; depth < 4; depth++) {
      ExprPtr& finalExpr = fn.body.back()->expr;
      if (!finalExpr || nodeCount(finalExpr, 512) > 512) return;
      if (!expandAll(finalExpr)) return;
    }
  }

  // Try to inline a call to a small non-recursive function whose body
  // reduces to one (possibly conditional) expression.
  // Arguments must be pure/simple (so duplicating or reordering them is
  // unobservable) or there is at most one argument; types must match the
  // parameters exactly so no conversion is lost.
  ExprPtr tryInline(const ExprPtr& e) {
    auto it = prog.functions.find(e->text);
    if (it == prog.functions.end() || cyclic.count(e->text)) return nullptr;
    FuncDecl& fn = it->second;
    if (fn.returnType.kind == TypeKind::Void) return nullptr;
    if (!typeEq(fn.returnType, e->type)) return nullptr;
    ExprPtr bodyExpr = bodyToExpr(fn.body, 0, fn.name);
    if (!bodyExpr) return nullptr;
    if (!typeEq(bodyExpr->type, fn.returnType)) return nullptr;
    if (nodeCount(bodyExpr) > 60) return nullptr;
    // The body must be pure: otherwise inlining could move argument
    // evaluation across the body's side effects (or vice versa).
    if (!isPureSimple(bodyExpr)) return nullptr;
    if (e->args.size() != fn.params.size()) return nullptr;
    bool allPure = true;
    for (size_t i = 0; i < e->args.size(); i++) {
      if (!typeEq(e->args[i]->type, fn.params[i].type)) return nullptr;
      if (!isPureSimple(e->args[i])) allPure = false;
    }
    if (!allPure && e->args.size() > 1) return nullptr;
    if (!allPure && containsCond(bodyExpr)) return nullptr;
    if (!allPure && e->args.size() == 1) {
      // A single impure argument may be used at most once, in place.
      int uses = 0;
      std::function<void(const ExprPtr&)> count = [&](const ExprPtr& x) {
        if (x->kind == Expr::Ident && x->symbol &&
            fn.localsInOrder.size() > 0 &&
            x->symbol.get() == fn.localsInOrder[0].get())
          uses++;
        for (auto& a : x->args) count(a);
        for (auto& f : x->fields) count(f.second);
      };
      count(bodyExpr);
      if (uses != 1) return nullptr;
      // No other variable reads: the impure argument must not move
      // relative to a global read inside the body.
      bool otherIdent = false;
      std::function<void(const ExprPtr&)> scan = [&](const ExprPtr& x) {
        if (x->kind == Expr::Ident && x->symbol &&
            !(fn.localsInOrder.size() > 0 &&
              x->symbol.get() == fn.localsInOrder[0].get()))
          otherIdent = true;
        for (auto& a : x->args) scan(a);
        for (auto& f : x->fields) scan(f.second);
      };
      scan(bodyExpr);
      if (otherIdent) return nullptr;
    }
    std::map<const Symbol*, ExprPtr> subst;
    for (size_t i = 0; i < e->args.size() && i < fn.localsInOrder.size(); i++)
      subst[fn.localsInOrder[i].get()] = e->args[i];
    ExprPtr body = clone(bodyExpr, subst);
    if (nodeCount(body) > 120) return nullptr;
    return fold(body);
  }

  ExprPtr fold(ExprPtr e) {
    if (++foldDepth > 4096)
      throw CompileError{e->file, e->line, e->col,
                         "expression is nested too deeply", "", ""};
    ExprPtr result = foldInner(e);
    foldDepth--;
    return result;
  }
  ExprPtr foldInner(ExprPtr e) {
    if (e->kind == Expr::Binary) {
      // Iterative left spine (flat chains are thousands deep):
      // fold the leftmost operand, then each node bottom-up with
      // its folded right operand.
      std::vector<ExprPtr> spine;
      ExprPtr cur = e;
      while (cur->kind == Expr::Binary) {
        spine.push_back(cur);
        cur = cur->args[0];
      }
      ExprPtr left = fold(cur);
      for (size_t i = spine.size(); i-- > 0;) {
        ExprPtr node = spine[i];
        ExprPtr right = fold(node->args[1]);
        node->args[0] = left;
        node->args[1] = right;
        left = foldBinaryNode(node, left, right);
      }
      return left;
    }
    if (e->kind == Expr::Field || e->kind == Expr::Index) {
      std::vector<ExprPtr> spine;
      ExprPtr cur = e;
      while (cur->kind == Expr::Field || cur->kind == Expr::Index) {
        spine.push_back(cur);
        cur = cur->args[0];
      }
      ExprPtr base = fold(cur);
      for (size_t i = spine.size(); i-- > 0;) {
        ExprPtr node = spine[i];
        if (node->kind == Expr::Index) node->args[1] = fold(node->args[1]);
        node->args[0] = base;
        base = node;
      }
      return base;
    }
    for (auto& a : e->args) a = fold(a);
    for (auto& f : e->fields) f.second = fold(f.second);

    if (e->kind == Expr::Cond) {
      if (e->args[0]->kind == Expr::BoolLit)
        return e->args[0]->boolVal ? e->args[1] : e->args[2];
      return e;
    }
    if (e->kind == Expr::Call) {
      // Built-in conversions / length of literals.
      if (e->args.size() == 1) {
        ExprPtr a = e->args[0];
        if (e->text == "len" && a->kind == Expr::StrLit)
          return litInt(e, (int64_t)a->text.size());
        if (e->text == "int" && a->kind == Expr::FloatLit &&
            a->floatVal >= -9223372036854775808.0 &&
            a->floatVal < 9223372036854775808.0)
          return litInt(e, (int64_t)a->floatVal);
        if (e->text == "float" && a->kind == Expr::IntLit)
          return litFloat(e, (double)a->intVal);
      }
      if (ExprPtr inlined = tryInline(e)) return inlined;
      return e;
    }
    if (e->kind == Expr::Unary) {
      ExprPtr a = e->args[0];
      if (e->text == "not" && a->kind == Expr::BoolLit)
        return litBool(e, !a->boolVal);
      if (e->text == "not" && a->kind == Expr::Unary && a->text == "not")
        return a->args[0];
      if (e->text == "-" && a->kind == Expr::IntLit)
        return litInt(e, (int64_t)(0ULL - (uint64_t)a->intVal));
      if (e->text == "-" && a->kind == Expr::FloatLit)
        return litFloat(e, -a->floatVal);
      if (e->text == "-" && a->kind == Expr::Unary && a->text == "-" &&
          e->type.kind == TypeKind::Int)
        return a->args[0];
      return e;
    }
    return e;
  }
  // Fold one binary node whose operands are already folded.
  ExprPtr foldBinaryNode(ExprPtr e, ExprPtr l, ExprPtr r) {
    const std::string& op = e->text;

    if (op == "and" || op == "or") {
      if (l->kind == Expr::BoolLit) {
        // Short-circuit: the right side runs exactly when kept.
        if (op == "and") return l->boolVal ? r : litBool(e, false);
        return l->boolVal ? litBool(e, true) : r;
      }
      if (r->kind == Expr::BoolLit && isPureSimple(l)) {
        if (op == "and" && r->boolVal) return l;
        if (op == "or" && !r->boolVal) return l;
      }
      return e;
    }

    bool isCompare = op == "==" || op == "!=" || op == "<" || op == ">" ||
                     op == "<=" || op == ">=";
    // String literals.
    if (l->kind == Expr::StrLit && r->kind == Expr::StrLit) {
      // Cap folded string size: folding a long concat chain copies
      // the growing string at every step (quadratic compile time).
      // Above the cap the runtime concatenation does the work.
      if (op == "+" && l->text.size() + r->text.size() <= kMaxFoldedString)
        return litStr(e, l->text + r->text);
      if (isCompare) {
        int cmp = l->text.compare(r->text);
        bool v = op == "==" ? cmp == 0 : op == "!=" ? cmp != 0
                 : op == "<" ? cmp < 0 : op == ">" ? cmp > 0
                 : op == "<=" ? cmp <= 0 : cmp >= 0;
        return litBool(e, v);
      }
      return e;
    }
    if (l->kind == Expr::BoolLit && r->kind == Expr::BoolLit && isCompare) {
      bool v = op == "==" ? l->boolVal == r->boolVal
               : op == "!=" ? l->boolVal != r->boolVal
               : op == "<" ? l->boolVal < r->boolVal
               : op == ">" ? l->boolVal > r->boolVal
               : op == "<=" ? l->boolVal <= r->boolVal
                             : l->boolVal >= r->boolVal;
      return litBool(e, v);
    }
    // Integer literals (wrapping arithmetic, as generated code).
    if (l->kind == Expr::IntLit && r->kind == Expr::IntLit) {
      uint64_t a = (uint64_t)l->intVal, b = (uint64_t)r->intVal;
      if (isCompare) {
        int64_t x = l->intVal, y = r->intVal;
        bool v = op == "==" ? x == y : op == "!=" ? x != y
                 : op == "<" ? x < y : op == ">" ? x > y
                 : op == "<=" ? x <= y : x >= y;
        return litBool(e, v);
      }
      if (op == "+") return litInt(e, (int64_t)(a + b));
      if (op == "-") return litInt(e, (int64_t)(a - b));
      if (op == "*") return litInt(e, (int64_t)(a * b));
      if (op == "/" || op == "%") {
        if (r->intVal == 0) return e;  // runtime error must still fire
        if (l->intVal == INT64_MIN && r->intVal == -1) return e;
        return litInt(e, op == "/" ? l->intVal / r->intVal
                                   : l->intVal % r->intVal);
      }
      return e;
    }
    // Float / mixed numeric literals.
    double lv, rv;
    if (isNumLit(l, lv) && isNumLit(r, rv) &&
        (l->kind == Expr::FloatLit || r->kind == Expr::FloatLit)) {
      if (isCompare) {
        bool v = op == "==" ? lv == rv : op == "!=" ? lv != rv
                 : op == "<" ? lv < rv : op == ">" ? lv > rv
                 : op == "<=" ? lv <= rv : lv >= rv;
        return litBool(e, v);
      }
      if (op == "+") return litFloat(e, lv + rv);
      if (op == "-") return litFloat(e, lv - rv);
      if (op == "*") return litFloat(e, lv * rv);
      if (op == "/") {
        if (rv == 0.0) return e;  // runtime error must still fire
        return litFloat(e, lv / rv);
      }
      return e;
    }
    // Algebraic identities that keep the non-constant side (int only;
    // float identities would change -0.0 / NaN behavior).
    if (e->type.kind == TypeKind::Int) {
      if (r->kind == Expr::IntLit) {
        if ((op == "+" || op == "-") && r->intVal == 0) return l;
        if ((op == "*" || op == "/") && r->intVal == 1) return l;
        if (op == "%" && (r->intVal == 1 || r->intVal == -1) &&
            isPureSimple(l))
          return litInt(e, 0);
      }
      if (l->kind == Expr::IntLit && l->intVal == 0 && op == "+") return r;
      if (l->kind == Expr::IntLit && l->intVal == 1 && op == "*") return r;
      // Reassociate constant chains: (x - 2) - 2 is x - 4, and
      // (x * 3) * 5 is x * 15. Wrap arithmetic makes both exact;
      // x is still evaluated exactly once. Recursive expansion
      // produces these chains constantly.
      if (r->kind == Expr::IntLit && l->kind == Expr::Binary &&
          l->args[1]->kind == Expr::IntLit) {
        int64_t c1 = l->args[1]->intVal, c2 = r->intVal;
        auto rebuild = [&](const std::string& newOp, int64_t c) {
          auto n = std::make_shared<Expr>(*e);
          n->text = newOp;
          n->args = {l->args[0], litInt(e, c)};
          return n;
        };
        if ((op == "+" || op == "-") &&
            (l->text == "+" || l->text == "-")) {
          int64_t inner = l->text == "+" ? c1 : -c1;
          int64_t total = inner + (op == "+" ? c2 : -c2);
          if (total == 0) return l->args[0];
          return total > 0 ? rebuild("+", total) : rebuild("-", -total);
        }
        if (op == "*" && l->text == "*") {
          int64_t total = (int64_t)((uint64_t)c1 * (uint64_t)c2);
          if (total == 1) return l->args[0];
          return rebuild("*", total);
        }
      }
    }
    return e;
  }

  void foldStmts(std::vector<StmtPtr>& body) {
    for (auto& s : body) foldStmt(s);
  }
  void foldStmt(StmtPtr s) {
    if (s->expr) s->expr = fold(s->expr);
    if (s->expr2) s->expr2 = fold(s->expr2);
    if (s->target) s->target = fold(s->target);
    foldStmts(s->body);
    for (auto& ei : s->elseIfs) {
      ei.first = fold(ei.first);
      foldStmts(ei.second);
    }
    foldStmts(s->elseBody);
  }


  // ---- common subexpression elimination, copy propagation, dead stores
  static std::string exprKey(const ExprPtr& e) {
    std::string k = std::to_string((int)e->kind) + ":" + e->text + ":" +
                    std::to_string(e->intVal) + ":" +
                    (e->boolVal ? "1" : "0") + ":";
    uint64_t fb;
    memcpy(&fb, &e->floatVal, 8);
    k += std::to_string(fb) + ":";
    if (e->symbol) k += std::to_string((uintptr_t)e->symbol.get());
    k += "(";
    for (auto& a : e->args) k += exprKey(a) + ",";
    for (auto& f : e->fields) k += f.first + "=" + exprKey(f.second) + ",";
    return k + ")";
  }
  static bool containsFieldIndex(const ExprPtr& e) {
    if (e->kind == Expr::Field || e->kind == Expr::Index) return true;
    for (auto& a : e->args) if (containsFieldIndex(a)) return true;
    for (auto& f : e->fields) if (containsFieldIndex(f.second)) return true;
    return false;
  }
  static void collectSubexprs(
      const ExprPtr& e,
      std::map<std::string, std::pair<int, ExprPtr>>& occ) {
    // ident +/- const and ident * const compile to a single lea or
    // imul; extracting them into a local costs a register or slot
    // and a store, which is never a win.
    bool cheapAffine = e->kind == Expr::Binary &&
        (e->text == "+" || e->text == "-" || e->text == "*") &&
        ((e->args[0]->kind == Expr::Ident &&
          e->args[1]->kind == Expr::IntLit) ||
         (e->args[1]->kind == Expr::Ident &&
          e->args[0]->kind == Expr::IntLit));
    if (!cheapAffine && nodeCount(e) >= 3 && isPureSimple(e) &&
        !containsFieldIndex(e)) {
      auto& slot = occ[exprKey(e)];
      slot.first++;
      slot.second = e;
    }
    for (auto& a : e->args) collectSubexprs(a, occ);
    for (auto& f : e->fields) collectSubexprs(f.second, occ);
  }
  static ExprPtr replaceSubexpr(const ExprPtr& e, const std::string& key,
                                const std::shared_ptr<Symbol>& sym) {
    if (exprKey(e) == key) {
      auto id = std::make_shared<Expr>();
      id->kind = Expr::Ident; id->line = e->line; id->col = e->col;
      id->text = sym->name; id->symbol = sym; id->type = e->type;
      return id;
    }
    auto c = std::make_shared<Expr>(*e);
    for (auto& a : c->args) a = replaceSubexpr(a, key, sym);
    for (auto& f : c->fields) f.second = replaceSubexpr(f.second, key, sym);
    return c;
  }
  // Extract repeated pure subexpressions of one statement into a fresh
  // local computed just before it. Pure means evaluating it once,
  // unconditionally, is unobservable. While conditions are skipped:
  // they re-evaluate per iteration. This is what makes inlined
  // multi-statement functions cheap (their locals would otherwise be
  // recomputed at every use).
  void cseBlock(std::vector<StmtPtr>& body,
                std::vector<std::shared_ptr<Symbol>>& locals) {
    std::vector<StmtPtr> out;
    for (auto& s : body) {
      cseBlock(s->body, locals);
      for (auto& ei : s->elseIfs) cseBlock(ei.second, locals);
      cseBlock(s->elseBody, locals);
      // CSE keys are built per subexpression, which is quadratic on
      // a huge statement expression (a + a + a + ... x2000 took
      // seconds). Skip CSE entirely above a small node cap; the
      // generated code is the same as without the optimization.
      int stmtNodes = 0;
      if (s->expr) stmtNodes += nodeCount(s->expr, kMaxCseNodes);
      if (stmtNodes <= kMaxCseNodes && s->expr2)
        stmtNodes += nodeCount(s->expr2, kMaxCseNodes);
      if (s->kind != Stmt::While && stmtNodes <= kMaxCseNodes) {
        for (int iter = 0; iter < 6; iter++) {
          std::map<std::string, std::pair<int, ExprPtr>> occ;
          if (s->expr) collectSubexprs(s->expr, occ);
          if (s->expr2) collectSubexprs(s->expr2, occ);
          std::string bestKey;
          ExprPtr bestExpr;
          int bestSaving = 0;
          for (auto& kv : occ) {
            if (kv.second.first < 2) continue;
            int saving = (kv.second.first - 1) * (nodeCount(kv.second.second) - 1);
            if (saving > bestSaving) {
              bestSaving = saving; bestKey = kv.first; bestExpr = kv.second.second;
            }
          }
          if (!bestExpr) break;
          auto sym = std::make_shared<Symbol>();
          sym->name = "$cse" + std::to_string(cseCounter++);
          sym->type = bestExpr->type;
          sym->kind = Symbol::Local;
          sym->index = (int)locals.size();
          locals.push_back(sym);
          auto decl = std::make_shared<Stmt>();
          decl->kind = Stmt::VarDecl;
          decl->line = s->line; decl->col = s->col;
          decl->name = sym->name;
          decl->symbol = sym;
          decl->expr = bestExpr;
          out.push_back(decl);
          if (s->expr) s->expr = replaceSubexpr(s->expr, bestKey, sym);
          if (s->expr2) s->expr2 = replaceSubexpr(s->expr2, bestKey, sym);
        }
      }
      out.push_back(s);
    }
    body = out;
  }
  static void collectReadsWrites(
      const std::vector<StmtPtr>& body,
      std::map<const Symbol*, int>& reads,
      std::set<const Symbol*>& writes) {
    auto readExpr = [&](const ExprPtr& e) {
      std::vector<ExprPtr> stack = {e};
      while (!stack.empty()) {
        ExprPtr cur = stack.back();
        stack.pop_back();
        if (cur->kind == Expr::Ident && cur->symbol)
          reads[cur->symbol.get()]++;
        for (auto& a : cur->args) stack.push_back(a);
        for (auto& f : cur->fields) stack.push_back(f.second);
      }
    };
    std::function<void(const StmtPtr&)> walk = [&](const StmtPtr& s) {
      if (s->expr) readExpr(s->expr);
      if (s->expr2) readExpr(s->expr2);
      if (s->target) {
        if (s->target->kind == Expr::Ident && s->target->symbol) {
          writes.insert(s->target->symbol.get());
          if (s->kind == Stmt::CompoundAssign) reads[s->target->symbol.get()]++;
        } else {
          readExpr(s->target);
        }
      }
      if (s->kind == Stmt::ForRange || s->kind == Stmt::ForList) {
        if (s->symbol) writes.insert(s->symbol.get());
        reads[s->symbol.get()]++;
      }
      if (s->kind == Stmt::Try && s->symbol) writes.insert(s->symbol.get());
      for (auto& b : s->body) walk(b);
      for (auto& ei : s->elseIfs) {
        readExpr(ei.first);
        for (auto& b : ei.second) walk(b);
      }
      for (auto& b : s->elseBody) walk(b);
    };
    for (auto& s : body) walk(s);
  }
  // var x = y where neither x nor y is ever assigned: reads of x
  // become reads of y (the declaration then dies as a dead store).
  void copyPropagate(std::vector<StmtPtr>& body) {
    std::map<const Symbol*, int> reads;
    std::set<const Symbol*> writes;
    collectReadsWrites(body, reads, writes);
    std::map<const Symbol*, std::shared_ptr<Symbol>> copies;
    std::function<void(const std::vector<StmtPtr>&)> find =
        [&](const std::vector<StmtPtr>& b) {
          for (auto& s : b) {
            if (s->kind == Stmt::VarDecl && s->expr &&
                s->expr->kind == Expr::Ident && s->expr->symbol &&
                s->symbol && !writes.count(s->symbol.get()) &&
                !writes.count(s->expr->symbol.get()) &&
                s->symbol->kind == Symbol::Local &&
                s->expr->symbol->kind == Symbol::Local &&
                typeEq(s->symbol->type, s->expr->symbol->type))
              copies[s->symbol.get()] = s->expr->symbol;
            find(s->body);
            for (auto& ei : s->elseIfs) find(ei.second);
            find(s->elseBody);
          }
        };
    find(body);
    if (copies.empty()) return;
    // Iterative post-order substitution (flat chains are deep).
    auto sub = [&](const ExprPtr& e) -> ExprPtr {
      struct Frame { ExprPtr node; size_t child; };
      auto leaf = [&](const ExprPtr& x, ExprPtr& out) {
        if (x->kind == Expr::Ident && x->symbol &&
            copies.count(x->symbol.get())) {
          auto c = std::make_shared<Expr>(*x);
          c->symbol = copies[x->symbol.get()];
          c->text = c->symbol->name;
          out = c;
          return true;
        }
        return false;
      };
      ExprPtr hit;
      if (leaf(e, hit)) return hit;
      std::vector<Frame> stack = {{e, 0}};
      std::vector<ExprPtr> results;
      while (!stack.empty()) {
        Frame& fr = stack.back();
        size_t total = fr.node->args.size() + fr.node->fields.size();
        if (fr.child < total) {
          ExprPtr child = fr.child < fr.node->args.size()
                              ? fr.node->args[fr.child]
                              : fr.node->fields[fr.child - fr.node->args.size()].second;
          fr.child++;
          ExprPtr h;
          if (leaf(child, h)) results.push_back(h);
          else stack.push_back({child, 0});
          continue;
        }
        auto c = std::make_shared<Expr>(*fr.node);
        size_t base = results.size() - total;
        for (size_t i = 0; i < c->args.size(); i++) c->args[i] = results[base + i];
        for (size_t i = 0; i < c->fields.size(); i++)
          c->fields[i].second = results[base + c->args.size() + i];
        results.resize(base);
        results.push_back(c);
        stack.pop_back();
      }
      return results.back();
    };
    std::function<void(std::vector<StmtPtr>&)> apply =
        [&](std::vector<StmtPtr>& b) {
          for (auto& s : b) {
            // Do not rewrite the copy declaration itself.
            bool isCopyDecl = s->kind == Stmt::VarDecl && s->symbol &&
                              copies.count(s->symbol.get());
            if (!isCopyDecl && s->expr) s->expr = sub(s->expr);
            if (s->expr2) s->expr2 = sub(s->expr2);
            if (s->target && s->target->kind != Expr::Ident)
              s->target = sub(s->target);
            apply(s->body);
            for (auto& ei : s->elseIfs) {
              ei.first = sub(ei.first);
              apply(ei.second);
            }
            apply(s->elseBody);
          }
        };
    apply(body);
  }
  // Remove declarations/assignments to locals that are never read,
  // when the value computation is pure.
  void deadStores(std::vector<StmtPtr>& body) {
    std::map<const Symbol*, int> reads;
    std::set<const Symbol*> writes;
    collectReadsWrites(body, reads, writes);
    std::function<void(std::vector<StmtPtr>&)> prune =
        [&](std::vector<StmtPtr>& b) {
          std::vector<StmtPtr> out;
          for (auto& s : b) {
            prune(s->body);
            for (auto& ei : s->elseIfs) prune(ei.second);
            prune(s->elseBody);
            bool dead = false;
            if (s->kind == Stmt::VarDecl && s->symbol &&
                reads[s->symbol.get()] == 0 &&
                (!s->expr || isPureSimple(s->expr)))
              dead = true;
            if (s->kind == Stmt::Assign && s->target &&
                s->target->kind == Expr::Ident && s->target->symbol &&
                s->target->symbol->kind == Symbol::Local &&
                reads[s->target->symbol.get()] == 0 && s->expr &&
                isPureSimple(s->expr))
              dead = true;
            if (!dead) out.push_back(s);
          }
          b = out;
        };
    prune(body);
  }

  // ---- accumulator (sibling-call) transform
  //
  // A pure int function with a return of the shape
  //   ret f(a) + e        or        ret e + f(a)
  // (same for *) is rewritten through a helper f$acc(params, acc)
  // with the invariant f$acc(args, acc) == acc + f(args):
  //   ret f(a) + e   ->   ret f$acc(a, acc + e)   (a tail call: a loop)
  //   ret v          ->   ret acc + v
  // Integer + and * are associative modulo 2^64, so regrouping is
  // exact. This is the transform gcc applies to double recursion:
  // one recursive branch becomes iteration, the other stays a call.
  // Safety conditions, all required:
  //  - f is pure (below): no globals, no I/O, no writes through
  //    parameters, calls only to pure functions. Evaluating e
  //    before the descent instead of after it is then unobservable.
  //  - e and the loop-call arguments are pure, total (no indexing,
  //    map access, or non-constant division that could raise), and
  //    read only locals, so nothing they read can change under them.
  //  - no try/fail anywhere in f, so unwinding never crosses the
  //    accumulator.
  std::set<std::string> pureFuncs;
  bool exprPureTotal(const ExprPtr& e) {
    std::vector<ExprPtr> stack = {e};
    while (!stack.empty()) {
      ExprPtr cur = stack.back();
      stack.pop_back();
      switch (cur->kind) {
        case Expr::IntLit: case Expr::FloatLit: case Expr::BoolLit:
          break;
        case Expr::Ident:
          if (!cur->symbol || cur->symbol->kind != Symbol::Local)
            return false;
          break;
        case Expr::Unary:
          stack.push_back(cur->args[0]);
          break;
        case Expr::Binary: {
          if (cur->args[0]->type.kind == TypeKind::Str) return false;
          if (cur->text == "/" || cur->text == "%") {
            ExprPtr r = cur->args[1];
            bool constDivisor =
                (r->kind == Expr::IntLit && r->intVal != 0 &&
                 r->intVal != -1) ||
                (r->kind == Expr::FloatLit && r->floatVal != 0.0);
            if (!constDivisor) return false;
          }
          stack.push_back(cur->args[0]);
          stack.push_back(cur->args[1]);
          break;
        }
        case Expr::Cond:
          for (auto& a : cur->args) stack.push_back(a);
          break;
        case Expr::Call: {
          if (!pureFuncs.count(cur->text)) return false;
          for (auto& a : cur->args) stack.push_back(a);
          break;
        }
        default:
          return false;
      }
    }
    return true;
  }
  bool stmtPure(const StmtPtr& s) {
    if (s->kind == Stmt::Try || s->kind == Stmt::Fail ||
        s->kind == Stmt::Out || s->kind == Stmt::ExprStmt)
      return false;
    if (s->target && s->target->kind != Expr::Ident) return false;
    if (s->target && s->target->symbol &&
        s->target->symbol->kind != Symbol::Local)
      return false;
    // Every expression in the statement must be pure and total,
    // except return values, which may contain the recursive shape
    // itself (checked by the caller) and other pure calls.
    if (s->kind != Stmt::Ret) {
      if (s->expr && !exprPureTotal(s->expr)) return false;
      if (s->expr2 && !exprPureTotal(s->expr2)) return false;
    }
    for (auto& b : s->body) if (!stmtPure(b)) return false;
    for (auto& ei : s->elseIfs) {
      if (!exprPureTotal(ei.first)) return false;
      for (auto& b : ei.second) if (!stmtPure(b)) return false;
    }
    for (auto& b : s->elseBody) if (!stmtPure(b)) return false;
    return true;
  }
  void computePure() {
    // Fixpoint: start optimistic, remove functions whose bodies are
    // not pure given the current set.
    for (auto& name : prog.functionOrder) pureFuncs.insert(name);
    bool changed = true;
    while (changed) {
      changed = false;
      for (auto& name : prog.functionOrder) {
        if (!pureFuncs.count(name)) continue;
        bool ok = true;
        for (auto& st : prog.functions[name].body)
          if (!stmtPure(st)) ok = false;
        // Return expressions may call pure functions and use pure
        // arithmetic, but a return that reads a global or indexes
        // would make the function impure for our purposes.
        std::function<bool(const std::vector<StmtPtr>&)> rets =
            [&](const std::vector<StmtPtr>& body) {
              for (auto& st : body) {
                if (st->kind == Stmt::Ret && st->expr &&
                    !exprPureTotal(st->expr))
                  return false;
                if (!rets(st->body) || !rets(st->elseBody)) return false;
                for (auto& ei : st->elseIfs)
                  if (!rets(ei.second)) return false;
              }
              return true;
            };
        if (ok && !rets(prog.functions[name].body)) ok = false;
        if (!ok) {
          pureFuncs.erase(name);
          changed = true;
        }
      }
    }
    for (auto& name : pureFuncs) prog.functions[name].pure = true;
  }
  // If e is `f(a) op rest` or `rest op f(a)` with op + or *, fill
  // call/rest/op and return true.
  static bool accPattern(const ExprPtr& e, const std::string& name,
                         ExprPtr& call, ExprPtr& rest, std::string& op) {
    if (!e || e->kind != Expr::Binary) return false;
    if (e->text != "+" && e->text != "*") return false;
    if (e->type.kind != TypeKind::Int) return false;
    ExprPtr l = e->args[0], r = e->args[1];
    auto isSelf = [&](const ExprPtr& x) {
      return x->kind == Expr::Call && x->text == name &&
             x->type.kind == TypeKind::Int;
    };
    if (isSelf(l) && !isSelf(r)) {
      call = l; rest = r; op = e->text; return true;
    }
    if (isSelf(r) && !isSelf(l)) {
      call = r; rest = l; op = e->text; return true;
    }
    // Both sides self-calls: loop on the left, evaluate the right
    // as the accumulated term (the double-recursion shape).
    if (isSelf(l) && isSelf(r)) {
      call = l; rest = r; op = e->text; return true;
    }
    return false;
  }
  void collectRets(std::vector<StmtPtr>& body,
                   std::vector<StmtPtr>& out) {
    for (auto& s : body) {
      if (s->kind == Stmt::Ret) out.push_back(s);
      collectRets(s->body, out);
      for (auto& ei : s->elseIfs) collectRets(ei.second, out);
      collectRets(s->elseBody, out);
    }
  }
  ExprPtr makeBinary(const std::string& op, const ExprPtr& l,
                     const ExprPtr& r) {
    auto e = std::make_shared<Expr>();
    e->kind = Expr::Binary;
    e->line = l->line; e->col = l->col; e->file = l->file;
    e->text = op;
    e->type = Type::simple(TypeKind::Int);
    e->args = {l, r};
    return e;
  }
  ExprPtr makeIdent(const std::shared_ptr<Symbol>& sym,
                    const ExprPtr& at) {
    auto e = std::make_shared<Expr>();
    e->kind = Expr::Ident;
    e->line = at->line; e->col = at->col; e->file = at->file;
    e->text = sym->name;
    e->symbol = sym;
    e->type = sym->type;
    return e;
  }
  bool accumulatorTransform(FuncDecl& fn) {
    if (fn.returnType.kind != TypeKind::Int) return false;
    if (fn.params.size() > 7) return false;  // acc must fit a register
    if (!pureFuncs.count(fn.name)) return false;
    std::string accName = fn.name + "$acc";
    if (prog.functions.count(accName)) return false;
    std::vector<StmtPtr> rets;
    collectRets(fn.body, rets);
    if (rets.empty()) return false;
    std::string op;
    int patterns = 0;
    for (auto& s : rets) {
      if (!s->expr) return false;
      ExprPtr call, rest;
      std::string thisOp;
      if (accPattern(s->expr, fn.name, call, rest, thisOp)) {
        if (op.empty()) op = thisOp;
        else if (op != thisOp) return false;
        if (call->args.size() != fn.params.size()) return false;
        for (size_t i = 0; i < call->args.size(); i++)
          if (!typeEq(call->args[i]->type, fn.params[i].type) ||
              !exprPureTotal(call->args[i]))
            return false;
        if (!exprPureTotal(rest)) return false;
        patterns++;
      }
    }
    if (patterns == 0) return false;
    // Build the helper: same body, extra accumulator parameter.
    FuncDecl helper;
    helper.name = accName;
    helper.params = fn.params;
    helper.params.push_back(Param{"$acc", Type::simple(TypeKind::Int),
                                  fn.line, fn.col, fn.file});
    helper.returnType = fn.returnType;
    helper.line = fn.line; helper.col = fn.col; helper.file = fn.file;
    helper.body = fn.body;
    helper.localsInOrder = fn.localsInOrder;
    auto accSym = std::make_shared<Symbol>();
    accSym->name = "$acc";
    accSym->type = Type::simple(TypeKind::Int);
    accSym->kind = Symbol::Local;
    accSym->index = (int)fn.params.size();
    helper.localsInOrder.insert(
        helper.localsInOrder.begin() + (int)fn.params.size(), accSym);
    // Rewrite remaining self-calls in the helper body to call the
    // helper directly with the identity seed, skipping the wrapper.
    {
      std::function<void(ExprPtr&)> fixExpr = [&](ExprPtr& e) {
        if (!e) return;
        for (auto& a : e->args) fixExpr(a);
        for (auto& f : e->fields) fixExpr(f.second);
        if (e->kind == Expr::Call && e->text == fn.name &&
            e->args.size() == fn.params.size()) {
          e->text = accName;
          e->args.push_back(litInt(e, op == "+" ? 0 : 1));
        }
      };
      std::function<void(std::vector<StmtPtr>&)> fixStmts =
          [&](std::vector<StmtPtr>& body) {
            for (auto& s : body) {
              if (s->kind != Stmt::Ret) {
                fixExpr(s->expr);
                fixExpr(s->expr2);
              }
              fixStmts(s->body);
              for (auto& ei : s->elseIfs) {
                fixExpr(ei.first);
                fixStmts(ei.second);
              }
              fixStmts(s->elseBody);
            }
          };
      fixStmts(helper.body);
    }
    // Rewrite returns in the helper body.
    std::vector<StmtPtr> helperRets;
    collectRets(helper.body, helperRets);
    for (auto& s : helperRets) {
      ExprPtr call, rest;
      std::string thisOp;
      if (accPattern(s->expr, fn.name, call, rest, thisOp)) {
        // Point self-calls inside the accumulated term at the helper.
        {
          std::function<void(ExprPtr&)> fix = [&](ExprPtr& e) {
            if (!e) return;
            for (auto& a : e->args) fix(a);
            for (auto& f : e->fields) fix(f.second);
            if (e->kind == Expr::Call && e->text == fn.name &&
                e->args.size() == fn.params.size()) {
              e->text = accName;
              e->args.push_back(litInt(e, op == "+" ? 0 : 1));
            }
          };
          fix(rest);
        }
        auto tail = std::make_shared<Expr>();
        tail->kind = Expr::Call;
        tail->line = s->expr->line; tail->col = s->expr->col;
        tail->file = s->expr->file;
        tail->text = accName;
        tail->type = Type::simple(TypeKind::Int);
        tail->args = call->args;
        tail->args.push_back(
            makeBinary(op, makeIdent(accSym, s->expr), rest));
        s->expr = tail;
      } else {
        std::function<void(ExprPtr&)> fix = [&](ExprPtr& e) {
          if (!e) return;
          for (auto& a : e->args) fix(a);
          for (auto& f : e->fields) fix(f.second);
          if (e->kind == Expr::Call && e->text == fn.name &&
              e->args.size() == fn.params.size()) {
            e->text = accName;
            e->args.push_back(litInt(e, op == "+" ? 0 : 1));
          }
        };
        fix(s->expr);
        s->expr = makeBinary(op, makeIdent(accSym, s->expr), s->expr);
      }
    }
    // The original becomes a wrapper seeding the identity element.
    auto seed = std::make_shared<Expr>();
    seed->kind = Expr::Call;
    seed->line = fn.line; seed->col = fn.col; seed->file = fn.file;
    seed->text = accName;
    seed->type = Type::simple(TypeKind::Int);
    for (size_t i = 0; i < fn.params.size(); i++)
      seed->args.push_back(makeIdent(fn.localsInOrder[i], seed));
    seed->args.push_back(litInt(seed, op == "+" ? 0 : 1));
    auto ret = std::make_shared<Stmt>();
    ret->kind = Stmt::Ret;
    ret->line = fn.line; ret->col = fn.col; ret->file = fn.file;
    ret->expr = seed;
    fn.body = {ret};
    prog.functions[accName] = helper;
    prog.functionOrder.push_back(accName);
    pureFuncs.insert(accName);
    prog.functions[accName].pure = true;
    return true;
  }

  // ---- Induction-variable strength reduction ----
  // In a for-range loop, a pure subexpression affine in the loop
  // variable (invariant + k*i) is replaced by a fresh local that
  // starts at the expression's value for i=start and steps by k
  // each iteration. Integer wrap arithmetic makes this exact.
  // This is the transform that turns i*31+j in a nested loop into
  // a single incrementing register.
  int ivCounter = 0;
  // Affine analysis: returns true when e == invariant + k*i with
  // invariant pure and free of i. k is the coefficient.
  static bool affineIn(const ExprPtr& e, const Symbol* loopVar,
                       const std::set<const Symbol*>& writes,
                       int64_t& k) {
    if (e->type.kind != TypeKind::Int) return false;
    switch (e->kind) {
      case Expr::IntLit:
        k = 0;
        return true;
      case Expr::Ident:
        if (!e->symbol) return false;
        if (e->symbol.get() == loopVar) { k = 1; return true; }
        if (e->symbol->kind == Symbol::Global) return false;
        if (writes.count(e->symbol.get())) return false;
        k = 0;
        return true;
      case Expr::Unary: {
        if (e->text != "-") return false;
        int64_t ka;
        if (!affineIn(e->args[0], loopVar, writes, ka)) return false;
        k = -ka;
        return true;
      }
      case Expr::Binary: {
        int64_t ka, kb;
        if (e->text == "+" || e->text == "-") {
          if (!affineIn(e->args[0], loopVar, writes, ka)) return false;
          if (!affineIn(e->args[1], loopVar, writes, kb)) return false;
          k = e->text == "+" ? ka + kb : ka - kb;
          return true;
        }
        if (e->text == "*") {
          if (e->args[0]->kind == Expr::IntLit &&
              affineIn(e->args[1], loopVar, writes, kb)) {
            k = e->args[0]->intVal * kb;
            return true;
          }
          if (e->args[1]->kind == Expr::IntLit &&
              affineIn(e->args[0], loopVar, writes, ka)) {
            k = ka * e->args[1]->intVal;
            return true;
          }
          return false;
        }
        return false;
      }
      default:
        return false;
    }
  }

  // Decompose e into invariant + k*loopVar. inv is nullptr when the
  // invariant part is zero. Same purity rules as affineIn.
  static bool decomposeAffine(const ExprPtr& e, const Symbol* loopVar,
                              const std::set<const Symbol*>& writes,
                              int64_t& k, ExprPtr& inv) {
    if (e->type.kind != TypeKind::Int) return false;
    switch (e->kind) {
      case Expr::IntLit:
        k = 0;
        inv = e->intVal == 0 ? nullptr : e;
        return true;
      case Expr::Ident:
        if (!e->symbol) return false;
        if (e->symbol.get() == loopVar) { k = 1; inv = nullptr; return true; }
        if (e->symbol->kind == Symbol::Global) return false;
        if (writes.count(e->symbol.get())) return false;
        k = 0; inv = e;
        return true;
      case Expr::Unary: {
        if (e->text != "-") return false;
        int64_t ka; ExprPtr invA;
        if (!decomposeAffine(e->args[0], loopVar, writes, ka, invA))
          return false;
        k = -ka;
        if (invA) {
          auto n = std::make_shared<Expr>(*e);
          n->args = {invA};
          inv = n;
        } else inv = nullptr;
        return true;
      }
      case Expr::Binary: {
        int64_t ka, kb; ExprPtr invA, invB;
        if (e->text == "+" || e->text == "-") {
          if (!decomposeAffine(e->args[0], loopVar, writes, ka, invA))
            return false;
          if (!decomposeAffine(e->args[1], loopVar, writes, kb, invB))
            return false;
          k = e->text == "+" ? ka + kb : ka - kb;
          if (invA && invB) {
            auto n = std::make_shared<Expr>(*e);
            n->args = {invA, invB};
            inv = n;
          } else if (invA) {
            inv = invA;
          } else if (invB && e->text == "+") {
            inv = invB;
          } else if (invB) {
            auto n = std::make_shared<Expr>();
            n->kind = Expr::Unary; n->text = "-";
            n->line = e->line; n->col = e->col; n->file = e->file;
            n->type = Type::simple(TypeKind::Int);
            n->args = {invB};
            inv = n;
          } else inv = nullptr;
          return true;
        }
        if (e->text == "*") {
          int64_t c;
          ExprPtr sub;
          if (e->args[0]->kind == Expr::IntLit) {
            c = e->args[0]->intVal; sub = e->args[1];
          } else if (e->args[1]->kind == Expr::IntLit) {
            c = e->args[1]->intVal; sub = e->args[0];
          } else return false;
          int64_t ks; ExprPtr invS;
          if (!decomposeAffine(sub, loopVar, writes, ks, invS)) return false;
          k = c * ks;
          if (invS && c != 0) {
            auto n = std::make_shared<Expr>(*e);
            n->args = {litInt(e, c), invS};
            inv = n;
          } else inv = nullptr;
          return true;
        }
        return false;
      }
      default:
        return false;
    }
  }
  static bool stmtBlocksIv(const std::vector<StmtPtr>& body, int loopDepth) {
    for (auto& st : body) {
      if (st->kind == Stmt::Ret || st->kind == Stmt::Try ||
          st->kind == Stmt::Fail)
        return true;
      if (loopDepth == 0 &&
          (st->kind == Stmt::Break || st->kind == Stmt::Continue))
        return true;
      int inner = loopDepth +
          ((st->kind == Stmt::While || st->kind == Stmt::ForRange ||
            st->kind == Stmt::ForList) ? 1 : 0);
      if (stmtBlocksIv(st->body, inner)) return true;
      for (auto& ei : st->elseIfs)
        if (stmtBlocksIv(ei.second, inner)) return true;
      if (stmtBlocksIv(st->elseBody, inner)) return true;
    }
    return false;
  }
  void collectAffine(const ExprPtr& e, const Symbol* loopVar,
                     const std::set<const Symbol*>& writes,
                     std::map<std::string, std::pair<int, ExprPtr>>& occ,
                     std::map<std::string, int64_t>& coeffs) {
    if (!e || nodeCount(e, 40) > 40) return;
    int64_t k;
    if (affineIn(e, loopVar, writes, k) && k != 0 &&
        nodeCount(e) >= 3 &&
        !(e->kind == Expr::Ident)) {
      std::string key = exprKey(e);
      occ[key].first++;
      occ[key].second = e;
      coeffs[key] = k;
      return;  // maximal affine subexpression; do not descend
    }
    for (auto& a : e->args) collectAffine(a, loopVar, writes, occ, coeffs);
    for (auto& f : e->fields)
      collectAffine(f.second, loopVar, writes, occ, coeffs);
  }
  void collectAffineStmt(const StmtPtr& s, const Symbol* loopVar,
                         const std::set<const Symbol*>& writes,
                         std::map<std::string, std::pair<int, ExprPtr>>& occ,
                         std::map<std::string, int64_t>& coeffs) {
    collectAffine(s->expr, loopVar, writes, occ, coeffs);
    collectAffine(s->expr2, loopVar, writes, occ, coeffs);
    if (s->target && s->target->kind != Expr::Ident)
      collectAffine(s->target, loopVar, writes, occ, coeffs);
    for (auto& b : s->body) collectAffineStmt(b, loopVar, writes, occ, coeffs);
    for (auto& ei : s->elseIfs) {
      collectAffine(ei.first, loopVar, writes, occ, coeffs);
      for (auto& b : ei.second) collectAffineStmt(b, loopVar, writes, occ, coeffs);
    }
    for (auto& b : s->elseBody) collectAffineStmt(b, loopVar, writes, occ, coeffs);
  }
  ExprPtr replaceAffine(const ExprPtr& e, const std::string& key,
                        const std::shared_ptr<Symbol>& sym) {
    if (!e) return e;
    return replaceSubexpr(e, key, sym);
  }
  void replaceAffineStmt(const StmtPtr& s, const std::string& key,
                         const std::shared_ptr<Symbol>& sym) {
    if (s->expr) s->expr = replaceAffine(s->expr, key, sym);
    if (s->expr2) s->expr2 = replaceAffine(s->expr2, key, sym);
    if (s->target && s->target->kind != Expr::Ident)
      s->target = replaceAffine(s->target, key, sym);
    for (auto& b : s->body) replaceAffineStmt(b, key, sym);
    for (auto& ei : s->elseIfs) {
      ei.first = replaceAffine(ei.first, key, sym);
      for (auto& b : ei.second) replaceAffineStmt(b, key, sym);
    }
    for (auto& b : s->elseBody) replaceAffineStmt(b, key, sym);
  }
  // Returns declarations to insert before the loop (possibly empty).
  std::vector<StmtPtr> ivReduceLoop(
      const StmtPtr& s,
      std::vector<std::shared_ptr<Symbol>>& locals,
      const std::set<const Symbol*>& nonnegVars) {
    std::vector<StmtPtr> decls;
    if (s->kind != Stmt::ForRange || !s->symbol) return decls;
    if (stmtBlocksIv(s->body, 0)) return decls;
    // Start expression is evaluated again for the IV initial value,
    // so it must be pure and cheap.
    if (!isPureSimple(s->expr)) return decls;
    std::map<const Symbol*, int> reads;
    std::set<const Symbol*> writes;
    collectReadsWrites(s->body, reads, writes);
    // A var declared inside the loop is assigned every iteration,
    // even though collectReadsWrites does not count declarations
    // as writes. An affine candidate mentioning it cannot be
    // hoisted: the IV initial value is computed before the loop,
    // where that local has no (or a stale) value yet.
    std::function<void(const StmtPtr&)> collectDecls =
        [&](const StmtPtr& st) {
          if (st->kind == Stmt::VarDecl && st->symbol)
            writes.insert(st->symbol.get());
          for (auto& b : st->body) collectDecls(b);
          for (auto& ei : st->elseIfs)
            for (auto& b : ei.second) collectDecls(b);
          for (auto& b : st->elseBody) collectDecls(b);
        };
    for (auto& st : s->body) collectDecls(st);
    if (writes.count(s->symbol.get())) return decls;
    std::map<std::string, std::pair<int, ExprPtr>> occ;
    std::map<std::string, int64_t> coeffs;
    for (auto& st : s->body)
      collectAffineStmt(st, s->symbol.get(), writes, occ, coeffs);
    for (auto& kv : occ) {
      ExprPtr cand = kv.second.second;
      int64_t k = coeffs[kv.first];
      auto sym = std::make_shared<Symbol>();
      sym->name = "$iv" + std::to_string(ivCounter++);
      sym->type = Type::simple(TypeKind::Int);
      sym->kind = Symbol::Local;
      sym->index = (int)locals.size();
      locals.push_back(sym);
      // Initial value: candidate with loop var replaced by start.
      std::map<const Symbol*, ExprPtr> subst;
      subst[s->symbol.get()] = s->expr;
      auto decl = std::make_shared<Stmt>();
      decl->kind = Stmt::VarDecl;
      decl->line = s->line; decl->col = s->col;
      decl->name = sym->name;
      decl->symbol = sym;
      decl->expr = clone(cand, subst);
      decls.push_back(decl);
      for (auto& st : s->body) replaceAffineStmt(st, kv.first, sym);
      // Step at the end of every iteration.
      auto step = std::make_shared<Stmt>();
      step->kind = Stmt::CompoundAssign;
      step->line = s->line; step->col = s->col;
      step->op = "+";
      auto target = std::make_shared<Expr>();
      target->kind = Expr::Ident;
      target->text = sym->name;
      target->symbol = sym;
      target->type = Type::simple(TypeKind::Int);
      step->target = target;
      step->expr = litInt(cand, k);
      s->body.push_back(step);
    }
    return decls;
  }
  void ivReduceBlock(std::vector<StmtPtr>& body,
                     std::vector<std::shared_ptr<Symbol>>& locals,
                     std::set<const Symbol*> nonnegVars = {}) {
    std::vector<StmtPtr> out;
    for (auto& s : body) {
      auto decls = ivReduceLoop(s, locals, nonnegVars);
      for (auto& d : decls) out.push_back(d);
      std::set<const Symbol*> inner = nonnegVars;
      if (s->kind == Stmt::ForRange && s->symbol &&
          s->expr->kind == Expr::IntLit && s->expr->intVal >= 0) {
        std::map<const Symbol*, int> reads;
        std::set<const Symbol*> writes;
        collectReadsWrites(s->body, reads, writes);
        if (!writes.count(s->symbol.get())) inner.insert(s->symbol.get());
      }
      ivReduceBlock(s->body, locals, inner);
      for (auto& ei : s->elseIfs) ivReduceBlock(ei.second, locals, inner);
      ivReduceBlock(s->elseBody, locals, inner);
      out.push_back(s);
    }
    body = out;
  }

  void run() {
    computeCyclic();
    for (auto& name : prog.functionOrder)
      if (cyclic.count(name)) expandRecursive(prog.functions[name]);
    computePure();
    {
      std::vector<std::string> names = prog.functionOrder;
      for (auto& name : names)
        if (cyclic.count(name)) accumulatorTransform(prog.functions[name]);
    }
    for (auto& g : prog.globals) g.init = fold(g.init);
    foldStmts(prog.startBody);
    for (auto& name : prog.functionOrder) foldStmts(prog.functions[name].body);
    ivReduceBlock(prog.startBody, checker.startLocals);
    for (auto& name : prog.functionOrder)
      ivReduceBlock(prog.functions[name].body,
                    prog.functions[name].localsInOrder);
    copyPropagate(prog.startBody);
    cseBlock(prog.startBody, checker.startLocals);
    deadStores(prog.startBody);
    for (auto& name : prog.functionOrder) {
      FuncDecl& fn = prog.functions[name];
      copyPropagate(fn.body);
      cseBlock(fn.body, fn.localsInOrder);
      deadStores(fn.body);
    }
  }
};

// ------------------------------------------------------------------ codegen

enum class Target { Linux, Windows, Wasm };

struct CodeGen {
  Program& prog;
  Checker& checker;
  Target target;
  Asm a;
  std::vector<uint8_t> data;
  std::map<std::string, size_t> dataLabels;
  std::map<std::string, std::string> stringLiterals;
  int labelCounter = 0;
  int depth = 0;  // pushes beyond frame base; frame base rsp is 16-aligned
  struct LoopLabels { std::string breakLabel, continueLabel; int tryDepth; };
  std::vector<LoopLabels> loopLabels;
  int tryDepth = 0;  // try blocks enclosing the current statement
  std::map<uint64_t, int> magicRegs;  // hoisted div/mod magic -> r10/r11

  // Lazy pure-call CSE: identical calls to a pure function with
  // local-only simple arguments, repeated within one statement's
  // expressions, are computed once. The first occurrence to execute
  // fills a frame cache slot; later occurrences load it. Lazy (not
  // hoisted) evaluation preserves semantics exactly: a call that
  // would not have executed still does not, and the first executed
  // occurrence runs in its original position. Pure functions read
  // only their arguments (purity analysis forbids globals), and
  // local argument values cannot change during one expression, so
  // a cached result is always the value a fresh call would return.
  // Flags are cleared each time the statement executes, so loops
  // and tail-call iterations never see a stale entry.
  std::map<std::string, int> callCache;  // expr key -> cache entry
  bool cacheableCall(const ExprPtr& e) {
    if (!e || e->kind != Expr::Call) return false;
    auto it = prog.functions.find(e->text);
    if (it == prog.functions.end() || !it->second.pure) return false;
    if (e->type.kind != TypeKind::Int && e->type.kind != TypeKind::Bool &&
        e->type.kind != TypeKind::Float) return false;
    for (auto& a : e->args) {
      if (!Optimizer::isPureSimple(a)) return false;
      // Arguments must read locals only: a global or field could be
      // changed by another subexpression between the two calls.
      std::vector<ExprPtr> stack = {a};
      while (!stack.empty()) {
        ExprPtr cur = stack.back();
        stack.pop_back();
        if (cur->kind == Expr::Field) return false;
        if (cur->kind == Expr::Ident &&
            (!cur->symbol || cur->symbol->kind != Symbol::Local))
          return false;
        for (auto& k : cur->args) stack.push_back(k);
        for (auto& f : cur->fields) stack.push_back(f.second);
      }
    }
    return true;
  }
  void collectCacheable(const ExprPtr& e,
                        std::map<std::string, int>& counts,
                        std::vector<std::string>& order) {
    if (!e) return;
    if (cacheableCall(e)) {
      std::string key = Optimizer::exprKey(e);
      if (!counts.count(key)) order.push_back(key);
      counts[key]++;
    }
    for (auto& a : e->args) collectCacheable(a, counts, order);
    for (auto& f : e->fields) collectCacheable(f.second, counts, order);
  }
  int cacheNeedStmt(const StmtPtr& s) {
    // Loop conditions re-evaluate per iteration; their own
    // expressions are not cached (body statements still are).
    if (s->kind == Stmt::While || s->kind == Stmt::ForRange ||
        s->kind == Stmt::ForList) return 0;
    std::map<std::string, int> counts;
    std::vector<std::string> order;
    if (s->expr) collectCacheable(s->expr, counts, order);
    if (s->expr2) collectCacheable(s->expr2, counts, order);
    int n = 0;
    for (auto& kv : counts) if (kv.second >= 2) n++;
    return std::min(n, 16);
  }
  int cacheNeed(const std::vector<StmtPtr>& body) {
    int need = 0;
    for (auto& s : body) {
      need = std::max(need, cacheNeedStmt(s));
      need = std::max(need, cacheNeed(s->body));
      need = std::max(need, cacheNeed(s->elseBody));
      for (auto& ei : s->elseIfs)
        need = std::max(need, cacheNeed(ei.second));
    }
    return need;
  }
  int cacheDisp(int entry, int which) {  // which: 0 value, 1 flag
    return -(savedCount + 1 + currentFrame.cacheBase + entry * 2 + which) * 8;
  }
  std::set<const Symbol*> nonnegVars;  // loop vars proven >= 0 in body
  std::string currentFuncName;
  std::string funcTopLabel;
  std::vector<std::shared_ptr<Symbol>> currentParams;
  int genDepth = 0;  // genExpr recursion guard (belt and braces)
  std::string returnLabel;
  Type currentReturn = Type::simple(TypeKind::Void);
  bool inStart = false;
  int savedCount = 0;
  // emit-runtime mode: compile runtime-born/ into runtime chunks.
  // rt_* functions use the platform ABI (that is how generated user
  // code calls them); helpers keep the Born ABI. No start block, no
  // global initializers (runtime globals are zero-initialized).
  bool emitRuntime = false;
  bool currentPlatformAbi = false;
  std::map<std::string, std::pair<size_t, size_t>> funcRanges;

  CodeGen(Program& p, Checker& c, Target t) : prog(p), checker(c), target(t) {}

  std::string newLabel(const std::string& hint) {
    return hint + std::to_string(labelCounter++);
  }
  std::string addData(const void* bytes, size_t len, size_t alignment = 8) {
    while (data.size() % alignment) data.push_back(0);
    std::string name = "data" + std::to_string(dataLabels.size());
    dataLabels[name] = data.size();
    const uint8_t* p = (const uint8_t*)bytes;
    data.insert(data.end(), p, p + len);
    return name;
  }
  std::string stringLiteral(const std::string& s) {
    auto it = stringLiterals.find(s);
    if (it != stringLiterals.end()) return it->second;
    std::vector<uint8_t> obj(8 + s.size() + 1, 0);
    int64_t len = (int64_t)s.size();
    memcpy(obj.data(), &len, 8);
    memcpy(obj.data() + 8, s.data(), s.size());
    std::string name = addData(obj.data(), obj.size());
    stringLiterals[s] = name;
    return name;
  }
  std::string cstrData(const std::string& s) {
    return addData(s.c_str(), s.size() + 1, 1);
  }

  void push(int reg) { a.pushReg(reg); depth++; }
  void pop(int reg) { a.popReg(reg); depth--; }

  // Call a runtime function. Arguments have been pushed left-to-right
  // (first argument deepest). argIsFloat marks float arguments.
  // Result in rax (float results converted from xmm0 to bits in rax).
  void callRuntime(const std::string& name, const std::vector<bool>& argIsFloat,
                   bool retFloat) {
    int argc = (int)argIsFloat.size();
    static const int linuxIntRegs[6] = {RDI, RSI, RDX, RCX, 8, 9};
    static const int winIntRegs[4] = {RCX, RDX, 8, 9};
    if (target == Target::Linux) {
      int intIdx = 0, xmmIdx = 0;
      for (int i = 0; i < argc; i++) {
        int32_t off = (argc - 1 - i) * 8;
        if (argIsFloat[i]) a.movqXmmRsp(xmmIdx++, off);
        else a.loadRsp(linuxIntRegs[intIdx++], off);
      }
    } else {
      for (int i = 0; i < argc && i < 4; i++) {
        int32_t off = (argc - 1 - i) * 8;
        if (argIsFloat[i]) a.movqXmmRsp(i, off);
        else a.loadRsp(winIntRegs[i], off);
      }
    }
    int depthBeforeArgs = depth - argc;
    int pad = (depthBeforeArgs % 2 != 0) ? 8 : 0;
    if (target == Target::Windows && argc > 4) {
      // Shadow space plus stack arguments (5th+) above it; the
      // pushed arguments stay below until after the call.
      int stackArgs = argc - 4;
      int total = 32 + stackArgs * 8 + pad;
      a.subRegImm(RSP, total);
      for (int i = 4; i < argc; i++) {
        a.loadRsp(RAX, total + (argc - 1 - i) * 8);
        a.store(RSP, 32 + (i - 4) * 8, RAX);
      }
      a.callRuntime(name);
      a.addRegImm(RSP, total);
      if (argc > 0) a.addRegImm(RSP, argc * 8);
    } else {
      if (argc > 0) a.addRegImm(RSP, argc * 8);
      if (pad) a.subRegImm(RSP, pad);  // alignment pad below saved values
      if (target == Target::Windows) a.subRegImm(RSP, 32);  // shadow space
      a.callRuntime(name);
      if (target == Target::Windows) a.addRegImm(RSP, 32);
      if (pad) a.addRegImm(RSP, pad);
    }
    depth = depthBeforeArgs;
    if (retFloat) a.movqRegXmm(RAX, 0);
  }

  // Evaluate argument expressions, push them, call runtime function.
  void genRuntimeCall(const std::string& name, const std::vector<ExprPtr>& args,
                      const std::vector<Type>& paramTypes, Type retType) {
    std::vector<bool> isFloat;
    for (size_t i = 0; i < args.size(); i++) {
      genExpr(args[i]);
      if (paramTypes[i].kind == TypeKind::Float &&
          args[i]->type.kind == TypeKind::Int)
        convertIntToFloat();
      isFloat.push_back(paramTypes[i].kind == TypeKind::Float);
      push(RAX);
    }
    callRuntime(name, isFloat, retType.kind == TypeKind::Float);
  }

  void convertIntToFloat() {  // rax int -> rax float bits
    a.cvtsi2sd(0, RAX);
    a.movqRegXmm(RAX, 0);
  }
  void genConvert(const Type& from, const Type& to) {
    if (from.kind == TypeKind::Int && to.kind == TypeKind::Float)
      convertIntToFloat();
  }

  [[noreturn]] void internalError(const std::string& msg) {
    throw CompileError{"<compiler>", 0, 0, "internal error: " + msg, ""};
  }

  void genRuntimeError(const std::string& msg) {
    std::string label = cstrData(msg);
    a.leaRip(RAX, label);
    push(RAX);
    callRuntime("rt_error", {false}, false);
  }

  int localDisp(const std::shared_ptr<Symbol>& sym) {
    return -(savedCount + 1 + sym->slot) * 8;
  }
  void loadSymbol(const std::shared_ptr<Symbol>& sym) {
    if (sym->kind == Symbol::Global) {
      a.loadRip(RAX, "globals", sym->index * 8);
    } else if (sym->reg >= 0) {
      a.movRegReg(RAX, sym->reg);
    } else {
      a.load(RAX, RBP, localDisp(sym));
    }
  }
  void storeSymbol(const std::shared_ptr<Symbol>& sym) {  // value in rax
    if (sym->kind == Symbol::Global) {
      a.storeRip("globals", sym->index * 8, RAX);
    } else if (sym->reg >= 0) {
      a.movRegReg(sym->reg, RAX);
    } else {
      a.store(RBP, localDisp(sym), RAX);
    }
  }

  // Assign registers/stack slots to a function's locals; returns frame info.
  struct FrameInfo {
    std::vector<int> savedRegs;
    std::vector<int> tempRegs;  // callee-saved scratch for saving across calls
    int alloc = 0;
    int slotCount = 0;
    int cacheBase = 0;   // first pure-call cache slot
    int cacheCount = 0;  // pure-call cache entries in this frame
  };
  FrameInfo currentFrame;  // frame of the function/start being generated
  int tempDepth = 0;

  static void countUsesExpr(const ExprPtr& e,
                            std::map<const Symbol*, int>& counts,
                            int weight = 1) {
    std::vector<ExprPtr> stack = {e};
    while (!stack.empty()) {
      ExprPtr cur = stack.back();
      stack.pop_back();
      if (cur->kind == Expr::Ident && cur->symbol)
        counts[cur->symbol.get()] += weight;
      for (auto& a : cur->args) stack.push_back(a);
      for (auto& f : cur->fields) stack.push_back(f.second);
    }
  }
  // Uses inside loops execute repeatedly, so they weigh more when
  // choosing which locals get registers (depth capped at 3).
  static void countUsesStmt(const StmtPtr& s,
                            std::map<const Symbol*, int>& counts,
                            int loopDepth = 0) {
    int w = 1 << std::min(loopDepth, 3);
    if (s->expr) countUsesExpr(s->expr, counts, w);
    if (s->expr2) countUsesExpr(s->expr2, counts, w);
    if (s->target) {
      countUsesExpr(s->target, counts, w);
      if (s->kind == Stmt::CompoundAssign && s->target->kind == Expr::Ident &&
          s->target->symbol)
        counts[s->target->symbol.get()] += w;
    }
    if (s->kind == Stmt::ForRange && s->symbol) {
      counts[s->symbol.get()] += 3 * w;
      if (s->hidden && s->expr2->kind != Expr::IntLit)
        counts[s->hidden.get()] += 3 * w;
    }
    if (s->kind == Stmt::ForList) {
      if (s->symbol) counts[s->symbol.get()] += 2 * w;
      if (s->hidden) counts[s->hidden.get()] += 2 * w;
      if (s->hidden2) counts[s->hidden2.get()] += 2 * w;
      if (s->hidden3) counts[s->hidden3.get()] += 2 * w;
      if (s->hidden4) counts[s->hidden4.get()] += 2 * w;
    }
    int inner = loopDepth +
        ((s->kind == Stmt::While || s->kind == Stmt::ForRange ||
          s->kind == Stmt::ForList) ? 1 : 0);
    for (auto& b : s->body) countUsesStmt(b, counts, inner);
    for (auto& ei : s->elseIfs) {
      countUsesExpr(ei.first, counts, w);
      for (auto& b : ei.second) countUsesStmt(b, counts, inner);
    }
    for (auto& b : s->elseBody) countUsesStmt(b, counts, inner);
  }
  // How many callee-saved temp registers binary-expression saving can
  // use at once (nesting depth of "save left across right" in genBinary).
  int exprTempNeed(const ExprPtr& e, int depth = 0) {
    // Deep flat chains: reserving the maximum temp count is always
    // safe (the general path can also push), so stop recursing.
    if (depth > 256) return 2;
    int need = 0;
    for (auto& a : e->args) need = std::max(need, exprTempNeed(a, depth + 1));
    for (auto& f : e->fields)
      need = std::max(need, exprTempNeed(f.second, depth + 1));
    if (e->kind == Expr::Binary && e->text != "and" && e->text != "or" &&
        e->args[0]->type.kind != TypeKind::Str) {
      ExprPtr r = e->args[1];
      bool immPath = r->kind == Expr::IntLit &&
                     e->args[0]->type.kind == TypeKind::Int &&
                     r->type.kind == TypeKind::Int;
      bool simplePath = e->args[0]->type.kind == TypeKind::Int &&
                        r->type.kind == TypeKind::Int && isSimpleInt(r);
      if (!immPath && !simplePath)
        need = std::max(need, 1 + exprTempNeed(r, depth + 1));
    }
    return need;
  }
  int stmtTempNeed(const StmtPtr& s) {
    int need = 0;
    if (s->expr) need = std::max(need, exprTempNeed(s->expr));
    if (s->expr2) need = std::max(need, exprTempNeed(s->expr2));
    if (s->target) need = std::max(need, exprTempNeed(s->target));
    for (auto& b : s->body) need = std::max(need, stmtTempNeed(b));
    for (auto& ei : s->elseIfs) {
      need = std::max(need, exprTempNeed(ei.first));
      for (auto& b : ei.second) need = std::max(need, stmtTempNeed(b));
    }
    for (auto& b : s->elseBody) need = std::max(need, stmtTempNeed(b));
    return need;
  }

  static bool exprHasTryEnter(const ExprPtr& e) {
    if (!e) return false;
    if (e->kind == Expr::ModuleCall && e->text == "raw" &&
        e->text2 == "tryEnter")
      return true;
    for (auto& a : e->args) if (exprHasTryEnter(a)) return true;
    for (auto& f : e->fields) if (exprHasTryEnter(f.second)) return true;
    return false;
  }
  static bool containsTry(const std::vector<StmtPtr>& body) {
    for (auto& s : body) {
      if (s->kind == Stmt::Try) return true;
      // raw.tryEnter (runtime rt_try_enter) captures the caller's
      // frame through rbp and callee-saved registers, so its
      // function needs a real rbp frame and stack-slot locals,
      // exactly like a function containing try.
      if (exprHasTryEnter(s->expr) || exprHasTryEnter(s->expr2) ||
          exprHasTryEnter(s->target))
        return true;
      if (containsTry(s->body) || containsTry(s->elseBody)) return true;
      for (auto& ei : s->elseIfs) {
        if (exprHasTryEnter(ei.first)) return true;
        if (containsTry(ei.second)) return true;
      }
    }
    return false;
  }
  FrameInfo assignLocals(std::vector<std::shared_ptr<Symbol>>& locals,
                         const std::vector<StmtPtr>& body,
                         size_t paramCount = 0) {
    // A function containing try keeps locals in stack slots: unwinding
    // restores callee-saved registers to their try-entry values, so a
    // register local assigned inside try would silently revert.
    bool forceStack = containsTry(body);
    static const int pool[5] = {RBX, 12, 13, 14, 15};
    FrameInfo fi;
    std::map<const Symbol*, int> counts;
    for (auto& st : body) countUsesStmt(st, counts);
    int tempNeed = 0;
    for (auto& st : body) tempNeed = std::max(tempNeed, stmtTempNeed(st));
    tempNeed = std::min(tempNeed, 3);
    // Hottest locals get registers; unused locals get no register (and
    // unused parameters are not even stored). Reserve temp registers
    // from the pool when expression saving can use them.
    std::vector<size_t> order(locals.size());
    for (size_t i = 0; i < locals.size(); i++) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t x, size_t y) {
      // Parameters are live across calls and cheap to keep in a
      // register from entry; weight them above derived locals.
      int cx = counts[locals[x].get()] * (x < paramCount ? 3 : 1);
      int cy = counts[locals[y].get()] * (y < paramCount ? 3 : 1);
      if (cx != cy) return cx > cy;
      return x < y;
    });
    int usedLocals = 0;
    for (auto& sym : locals) if (counts[sym.get()] > 0) usedLocals++;
    int regBudget = forceStack ? 0 : std::min(5, usedLocals);
    if (tempNeed > 0 && regBudget >= 5) regBudget = 4;
    int tempBudget = std::min(tempNeed, 5 - regBudget);
    std::set<int> usedPool;
    int poolIdx = 0;
    for (size_t idx : order) {
      auto& sym = locals[idx];
      if (counts[sym.get()] > 0 && poolIdx < regBudget) {
        sym->reg = pool[poolIdx++];
        sym->slot = -1;
        usedPool.insert(sym->reg);
      } else if (idx < paramCount && counts[sym.get()] == 0) {
        sym->reg = -2;  // unused parameter: never stored
        sym->slot = -1;
      } else {
        sym->reg = -1;
        sym->slot = -1;  // assigned below
      }
    }
    for (int i = 0; i < 5 && (int)fi.tempRegs.size() < tempBudget; i++) {
      if (!usedPool.count(pool[i])) {
        fi.tempRegs.push_back(pool[i]);
        usedPool.insert(pool[i]);
      }
    }
    int slot = 0;
    for (auto& sym : locals)
      if (sym->reg == -1) sym->slot = slot++;
    fi.cacheBase = slot;
    fi.cacheCount = cacheNeed(body);
    slot += fi.cacheCount * 2;
    fi.slotCount = slot;
    for (int r : pool) if (usedPool.count(r)) fi.savedRegs.push_back(r);
    int k = (int)fi.savedRegs.size();
    fi.alloc = ((slot * 8 + 15) / 16) * 16 + (k % 2 ? 8 : 0);
    return fi;
  }
  // Lean frame when every local lives in a register (no stack slots):
  // no rbp chain, just the callee-saved pushes plus at most one
  // alignment slot. Entry rsp % 16 == 8 (return address), so an odd
  // number of pushes lands on the body invariant rsp % 16 == 0 and an
  // even number needs one extra 8-byte slot.
  void genPrologue(const FrameInfo& fi) {
    currentFrame = fi;
    tempDepth = 0;
    savedCount = (int)fi.savedRegs.size();
    if (fi.slotCount == 0) {
      for (int r : fi.savedRegs) a.pushReg(r);
      if (fi.savedRegs.size() % 2 == 0) a.subRegImm(RSP, 8);
      depth = 0;
      return;
    }
    a.pushReg(RBP);
    a.movRegReg(RBP, RSP);
    for (int r : fi.savedRegs) a.pushReg(r);
    if (fi.alloc > 0) a.subRegImm(RSP, fi.alloc);
    depth = 0;
  }
  void genEpilogue(const FrameInfo& fi) {
    // rax holds the return value and is preserved across the pops.
    if (fi.slotCount == 0) {
      if (fi.savedRegs.size() % 2 == 0) a.addRegImm(RSP, 8);
      for (int i = (int)fi.savedRegs.size() - 1; i >= 0; i--)
        a.popReg(fi.savedRegs[i]);
      return;
    }
    if (fi.savedRegs.empty()) {
      a.movRegReg(RSP, RBP);
    } else {
      a.leaRspDisp(-(int)fi.savedRegs.size() * 8);
    }
    for (int i = (int)fi.savedRegs.size() - 1; i >= 0; i--) a.popReg(fi.savedRegs[i]);
    a.popReg(RBP);
  }

  void genProgram() {
    // Globals data area (zero-initialized).
    {
      while (data.size() % 8) data.push_back(0);
      dataLabels["globals"] = data.size();
      data.resize(data.size() + std::max<size_t>(prog.globals.size(), 1) * 8, 0);
    }
    // Entry point.
    a.label("_entry");
    // Save the initial stack pointer: on Linux it points at
    // argc/argv/envp, which rt_init records for os.args/os.env.
    a.movRegReg(RAX, RSP);
    a.bytes({0x48, 0x83, 0xE4, 0xF0});  // and rsp, -16
    depth = 0;
    push(RAX);
    // User globals are GC roots: pass their address and count.
    a.leaRip(RAX, "globals", 0);
    push(RAX);
    a.movRegImm64(RAX, (uint64_t)prog.globals.size());
    push(RAX);
    callRuntime("rt_init", {false, false, false}, false);
    // Simulate the return-address slot a normal function entry would have,
    // so frame prologues land on the alignment invariant (body rsp % 16 == 0).
    a.subRegImm(RSP, 8);
    // Global initializers, in order. No locals are in scope; functions and
    // other globals are accessible. A minimal frame keeps alignment rules.
    {
      FrameInfo empty;
      genPrologue(empty);
      inStart = false;
      currentReturn = Type::simple(TypeKind::Void);
      returnLabel = "";
      for (auto& g : prog.globals) {
        genExpr(g.init);
        genConvert(g.init->type, g.symbol->type);
        storeSymbol(g.symbol);
      }
      genEpilogue(empty);
    }
    // Start block.
    {
      FrameInfo fi = assignLocals(checker.startLocals, prog.startBody);
      tryDepth = 0;
      genPrologue(fi);
      inStart = true;
      currentReturn = Type::simple(TypeKind::Int);
      returnLabel = newLabel("start_exit");
      for (auto& s : prog.startBody) genStmt(s);
      if (!blockTerminates(prog.startBody)) a.movRegImm64(RAX, 0);
      a.label(returnLabel);
      genEpilogue(fi);
      // Exit with code in rax.
      if (target == Target::Linux) {
        a.movRegReg(RDI, RAX);
        a.movRegImm64(RAX, 231);  // exit_group
        a.bytes({0x0F, 0x05});    // syscall
      } else {
        a.movRegReg(RCX, RAX);
        a.subRegImm(RSP, 40);  // shadow space + alignment
        a.callImport("ExitProcess");
      }
    }
    // Functions. Only reachable ones are emitted: a function that no
    // live code calls (for example because every call was inlined)
    // has no observable behavior.
    std::set<std::string> reachable;
    {
      std::set<std::string> seed;
      for (auto& g : prog.globals) Optimizer::collectCalls(g.init, seed);
      for (auto& st : prog.startBody) Optimizer::collectCallsStmt(st, seed);
      std::vector<std::string> stack(seed.begin(), seed.end());
      while (!stack.empty()) {
        std::string cur = stack.back(); stack.pop_back();
        if (!prog.functions.count(cur)) continue;
        if (!reachable.insert(cur).second) continue;
        std::set<std::string> calls;
        for (auto& st : prog.functions[cur].body)
          Optimizer::collectCallsStmt(st, calls);
        stack.insert(stack.end(), calls.begin(), calls.end());
      }
    }
    for (auto& name : prog.functionOrder) {
      if (!reachable.count(name)) continue;
      genFunction(name, false);
    }
  }

  void genFunction(const std::string& name, bool platformAbi) {
    currentPlatformAbi = platformAbi;
    FuncDecl& fn = prog.functions[name];
    a.label("fun:" + name);
    FrameInfo fi = assignLocals(fn.localsInOrder, fn.body, fn.params.size());
    tryDepth = 0;
    static const int paramRegs[8] = {RDI, RSI, RDX, RCX, 8, 9, 10, 11};
    // Shrink-wrapping: a leading base-case check
    //   if p < imm  ret <simple expr over params>
    // is tested in the argument registers before any frame setup,
    // so the common recursive base case pays no prologue at all.
    if (!platformAbi) {
      auto paramIndex = [&](const ExprPtr& e) -> int {
        if (e->kind != Expr::Ident || !e->symbol) return -1;
        for (size_t i = 0; i < fn.params.size(); i++)
          if (fn.localsInOrder[i].get() == e->symbol.get()) return (int)i;
        return -1;
      };
      bool wrapped = false;
      if (!fn.body.empty() && fn.body[0]->kind == Stmt::If &&
          !fn.body[0]->hasElse && fn.body[0]->elseIfs.empty() &&
          fn.body[0]->body.size() == 1 &&
          fn.body[0]->body[0]->kind == Stmt::Ret &&
          fn.body[0]->body[0]->expr &&
          fn.returnType.kind == TypeKind::Int) {
        ExprPtr cond = fn.body[0]->expr;
        ExprPtr retE = fn.body[0]->body[0]->expr;
        int lp = -1, rp = -1;
        bool condOk = cond->kind == Expr::Binary &&
                      isComparison(cond->text) &&
                      cond->args[0]->type.kind == TypeKind::Int &&
                      (lp = paramIndex(cond->args[0])) >= 0 &&
                      ((cond->args[1]->kind == Expr::IntLit &&
                        cond->args[1]->intVal >= -2147483648LL &&
                        cond->args[1]->intVal <= 2147483647LL) ||
                       (rp = paramIndex(cond->args[1])) >= 0);
        // ret expr: param, imm, param +/- imm, imm + param,
        // param + param, param * imm.
        int a1 = paramIndex(retE);
        bool retOk = a1 >= 0 || retE->kind == Expr::IntLit;
        int b1 = -1, b2 = -1;
        if (!retOk && retE->kind == Expr::Binary &&
            (retE->text == "+" || retE->text == "-" ||
             retE->text == "*")) {
          b1 = paramIndex(retE->args[0]);
          b2 = paramIndex(retE->args[1]);
          bool lImm = retE->args[0]->kind == Expr::IntLit;
          bool rImm = retE->args[1]->kind == Expr::IntLit &&
                      retE->args[1]->intVal >= -2147483648LL &&
                      retE->args[1]->intVal <= 2147483647LL;
          retOk = (b1 >= 0 && (rImm || b2 >= 0)) ||
                  (lImm && b2 >= 0 && retE->text == "+");
        }
        if (condOk && retOk) {
          std::string frameLabel = newLabel("frame");
          if (rp >= 0) a.cmpRegReg(paramRegs[lp], paramRegs[rp]);
          else a.cmpRegImm(paramRegs[lp], (int32_t)cond->args[1]->intVal);
          a.jcc(inverseCond(cond->text), frameLabel);
          if (a1 >= 0) {
            a.movRegReg(RAX, paramRegs[a1]);
          } else if (retE->kind == Expr::IntLit) {
            a.movRegImm64(RAX, (uint64_t)retE->intVal);
          } else if (b1 >= 0 && b2 >= 0) {
            a.movRegReg(RAX, paramRegs[b1]);
            if (retE->text == "+") a.addRegReg(RAX, paramRegs[b2]);
            else if (retE->text == "-") a.subRegReg(RAX, paramRegs[b2]);
            else a.imulRegReg(RAX, paramRegs[b2]);
          } else if (b1 >= 0) {
            a.movRegReg(RAX, paramRegs[b1]);
            genImmOp(RAX, retE->text, retE->args[1]->intVal);
          } else {
            a.movRegReg(RAX, paramRegs[b2]);
            genImmOp(RAX, "+", retE->args[0]->intVal);
          }
          a.ret();
          a.label(frameLabel);
          wrapped = true;
        }
      }
      (void)wrapped;
    }
    genPrologue(fi);
    if (!platformAbi) {
      for (size_t i = 0; i < fn.params.size(); i++) {
        auto sym = fn.localsInOrder[i];
        if (sym->reg >= 0) a.movRegReg(sym->reg, paramRegs[i]);
        else if (sym->reg == -1) a.store(RBP, localDisp(sym), paramRegs[i]);
      }
    } else {
      // Platform ABI entry (rt_* in emit-runtime mode): int/pointer
      // params in platform registers, float params in xmm registers
      // (Linux: sequential among floats; Windows: by position).
      static const int linuxRegs[6] = {RDI, RSI, RDX, RCX, 8, 9};
      static const int winRegs[4] = {RCX, RDX, 8, 9};
      int intIdx = 0, xmmIdx = 0;
      for (size_t i = 0; i < fn.params.size(); i++) {
        auto sym = fn.localsInOrder[i];
        if (sym->reg == -2) {
          if (fn.params[i].type.kind == TypeKind::Float) xmmIdx++;
          else intIdx++;
          continue;
        }
        int src;
        bool stackParam = target == Target::Windows ? i >= 4 : intIdx >= 6;
        if (stackParam) {
          // Stack parameter: Windows 5th+ above the 32-byte shadow
          // space, Linux 7th int+ above the return address.
          int disp;
          if (fi.slotCount == 0) {
            int lean = (int)fi.savedRegs.size() * 8 +
                       (fi.savedRegs.size() % 2 == 0 ? 8 : 0);
            disp = lean + (target == Target::Windows
                               ? 40 + ((int)i - 4) * 8
                               : 8 + (intIdx - 6) * 8);
            a.load(RAX, RSP, disp);
          } else {
            disp = target == Target::Windows ? 48 + ((int)i - 4) * 8
                                             : 16 + (intIdx - 6) * 8;
            a.load(RAX, RBP, disp);
          }
          src = RAX;
          if (target == Target::Windows) intIdx++;
          else if (fn.params[i].type.kind != TypeKind::Float) intIdx++;
        } else if (fn.params[i].type.kind == TypeKind::Float) {
          int x = target == Target::Linux ? xmmIdx++ : (int)i;
          a.movqRegXmm(RAX, x);
          src = RAX;
          if (target == Target::Windows) intIdx++;
        } else if (target == Target::Linux) {
          src = linuxRegs[intIdx++];
        } else {
          src = winRegs[intIdx++];
        }
        if (sym->reg >= 0) a.movRegReg(sym->reg, src);
        else if (sym->reg == -1) a.store(RBP, localDisp(sym), src);
      }
    }
    inStart = false;
    currentReturn = fn.returnType;
    currentFuncName = name;
    currentParams.assign(fn.localsInOrder.begin(),
                         fn.localsInOrder.begin() + fn.params.size());
    funcTopLabel = newLabel("func_top");
    a.label(funcTopLabel);
    returnLabel = newLabel("ret");
    for (auto& s : fn.body) genStmt(s);
    if (!blockTerminates(fn.body)) a.movRegImm64(RAX, 0);
    a.label(returnLabel);
    genEpilogue(fi);
    if (platformAbi && fn.returnType.kind == TypeKind::Float)
      a.movqXmmReg(0, RAX);  // platform ABI returns float in xmm0
    a.ret();
  }

  // Emit runtime-born/ as runtime chunks (JSON on stdout via
  // runtimeJson()). Every function becomes one code chunk; rt_*
  // functions use the platform ABI, helpers the Born ABI. Globals
  // and string literals become data chunks. Two tiny compiler-
  // emitted stubs remain (documented in SPEC.md): the Linux signal
  // restorer and the Windows vectored-exception handler, both of
  // which must run with almost no stack / in signal context.
  void genRuntimeProgram() {
    emitRuntime = true;
    {
      while (data.size() % 8) data.push_back(0);
      dataLabels["globals"] = data.size();
      data.resize(data.size() + std::max<size_t>(prog.globals.size(), 1) * 8, 0);
    }
    for (auto& name : prog.functionOrder) {
      size_t begin = a.here();
      genFunction(name, name.rfind("rt_", 0) == 0);
      funcRanges[name] = {begin, a.here()};
    }
    // Stub: Linux rt_sigreturn restorer.
    {
      size_t begin = a.here();
      a.label("stub:sig_restorer");
      a.bytes({0x48, 0xC7, 0xC0, 15, 0, 0, 0});  // mov rax, 15
      a.bytes({0x0F, 0x05});                    // syscall
      funcRanges["stub:sig_restorer"] = {begin, a.here()};
    }
    // Stub: Windows vectored exception handler for stack overflow.
    // Runs on the exhausted stack, so it is hand-sized asm: check
    // the exception code, write the message, exit 1; otherwise
    // return EXCEPTION_CONTINUE_SEARCH (0).
    {
      size_t begin = a.here();
      a.label("stub:veh_handler");
      a.bytes({0x48, 0x8B, 0x01});              // mov rax, [rcx]
      a.bytes({0x81, 0x38, 0xFD, 0x00, 0x00, 0xC0});  // cmp dword [rax], 0xC00000FD
      a.bytes({0x75, 0x43});                    // jne +67 (to ret0)
      a.bytes({0x48, 0x83, 0xEC, 0x38});        // sub rsp, 56
      a.bytes({0x48, 0xC7, 0xC1, 0xF4, 0xFF, 0xFF, 0xFF});  // mov rcx, -12
      a.callImport("kernel32.dll!GetStdHandle");
      a.bytes({0x48, 0x89, 0xC1});              // mov rcx, rax
      // lea rdx, [rip + msg]  (msg follows the ret0 below)
      a.bytes({0x48, 0x8D, 0x15, 0x2B, 0x00, 0x00, 0x00});
      a.bytes({0x49, 0xC7, 0xC0, 30, 0, 0, 0}); // mov r8, 30 (msg len)
      a.bytes({0x4C, 0x8D, 0x4C, 0x24, 0x28});  // lea r9, [rsp+40]
      a.bytes({0x48, 0xC7, 0x44, 0x24, 0x20, 0, 0, 0, 0});  // mov [rsp+32], 0
      a.callImport("kernel32.dll!WriteFile");
      a.bytes({0x48, 0xC7, 0xC1, 1, 0, 0, 0});  // mov rcx, 1
      a.callImport("kernel32.dll!ExitProcess");
      a.bytes({0x31, 0xC0});                    // ret0: xor eax, eax
      a.ret();
      const char* msg = "runtime error: stack overflow\n";
      for (const char* q = msg; *q; q++) a.byte((uint8_t)*q);
      funcRanges["stub:veh_handler"] = {begin, a.here()};
    }
    // Stub: Windows thread entry. CreateThread calls the start
    // routine with the parameter in rcx (Windows ABI); the Born
    // trampoline takes it in rdi (Born ABI). Move and jump: the
    // trampoline returns straight to RtlUserThreadStart.
    {
      size_t begin = a.here();
      a.label("stub:win_thread_entry");
      a.bytes({0x48, 0x89, 0xCF});  // mov rdi, rcx
      a.leaCode(RAX, "fun:threadTrampoline");
      a.bytes({0xFF, 0xE0});        // jmp rax
      funcRanges["stub:win_thread_entry"] = {begin, a.here()};
    }
  }

  std::string runtimeJson() {
    // Chunk list: functions + stubs (code), then data labels.
    struct Chunk { std::string name; int section; size_t off, size; };
    std::vector<Chunk> chunks;
    std::map<std::string, int> chunkIdx;
    for (auto& name : prog.functionOrder) {
      auto r = funcRanges[name];
      chunkIdx[name] = (int)chunks.size();
      chunks.push_back({name, 0, r.first, r.second - r.first});
    }
    for (const char* stub : {"stub:sig_restorer", "stub:veh_handler",
                             "stub:win_thread_entry"}) {
      auto r = funcRanges[stub];
      chunkIdx[stub] = (int)chunks.size();
      chunks.push_back({stub, 0, r.first, r.second - r.first});
    }
    std::vector<std::pair<size_t, std::string>> dl;
    for (auto& kv : dataLabels) dl.push_back({kv.second, kv.first});
    std::sort(dl.begin(), dl.end());
    for (size_t i = 0; i < dl.size(); i++) {
      size_t off = dl[i].first;
      size_t end = i + 1 < dl.size() ? dl[i + 1].first : data.size();
      chunkIdx[dl[i].second] = (int)chunks.size();
      chunks.push_back({dl[i].second, 1, off, end - off});
    }
    auto chunkOfCode = [&](size_t off) -> int {
      for (size_t i = 0; i < chunks.size(); i++)
        if (chunks[i].section == 0 && off >= chunks[i].off &&
            off < chunks[i].off + chunks[i].size)
          return (int)i;
      return -1;
    };
    auto hex = [](const std::vector<uint8_t>& b) {
      static const char* d = "0123456789abcdef";
      std::string out;
      out.reserve(b.size() * 2);
      for (uint8_t c : b) { out += d[c >> 4]; out += d[c & 15]; }
      return out;
    };
    std::string out = "{\"code\":\"" + hex(a.code) + "\",\"data\":\"" +
                      hex(data) + "\",\"chunks\":[";
    for (size_t i = 0; i < chunks.size(); i++) {
      if (i) out += ",";
      out += "[\"" + chunks[i].name + "\"," +
             std::to_string(chunks[i].section) + "," +
             std::to_string(chunks[i].off) + "," +
             std::to_string(chunks[i].size) + ",16]";
    }
    out += "],\"symbols\":[";
    bool first = true;
    for (auto& name : prog.functionOrder) {
      if (!first) out += ",";
      first = false;
      out += "[\"" + name + "\"," + std::to_string(chunkIdx[name]) + ",0]";
    }
    // Runtime globals are exported as data symbols so generated
    // code can inline the GC allocation fast path (genRecordAlloc)
    // against the collector state. They live in the "globals" data
    // chunk, one 8-byte slot each, in declaration order.
    for (size_t i = 0; i < prog.globals.size(); i++) {
      if (!first) out += ",";
      first = false;
      out += "[\"" + prog.globals[i].name + "\"," +
             std::to_string(chunkIdx["globals"]) + "," +
             std::to_string(i * 8) + "]";
    }
    out += "],\"relocs\":[";
    first = true;
    for (auto& fx : a.fixups) {
      int patch = chunkOfCode(fx.offset);
      if (patch < 0) internalError("runtime fixup outside any chunk");
      size_t patchOff = fx.offset - chunks[patch].off;
      int tSection = 0, tChunk = -1;
      size_t tOff = 0;
      std::string importName;
      if (fx.kind == Fixup::Import) {
        tSection = 2;
        importName = fx.name;
      } else if (fx.kind == Fixup::DataLabel) {
        tSection = 1;
        tChunk = chunkIdx[fx.name];
      } else if (fx.kind == Fixup::RuntimeSym) {
        tChunk = chunkIdx[fx.name];
      } else {  // CodeLabel
        if (fx.name.rfind("fun:", 0) == 0) {
          tChunk = chunkIdx[fx.name.substr(4)];
        } else if (fx.name.rfind("stub:", 0) == 0) {
          tChunk = chunkIdx[fx.name];
        } else {
          size_t loff = a.labels[fx.name];
          tChunk = chunkOfCode(loff);
          tOff = loff - chunks[tChunk].off;
        }
      }
      if (!first) out += ",";
      first = false;
      out += "[" + std::to_string(patch) + ",0," + std::to_string(patchOff) +
             ",0," + std::to_string(tSection) + "," + std::to_string(tChunk) +
             "," + std::to_string(tOff) + "," +
             std::to_string(fx.addend - 4) + ",\"" + importName + "\"]";
    }
    out += "]}\n";
    return out;
  }

  // ---------------------------------------------------------- expressions
  // Result is always in rax (float as bits). Caller converts if needed.

  void genStrValue(ExprPtr e) {
    genExpr(e);
    switch (e->type.kind) {
      case TypeKind::Str: break;
      case TypeKind::Int:
        push(RAX); callRuntime("rt_int_str", {false}, false); break;
      case TypeKind::Float:
        push(RAX); callRuntime("rt_float_str", {true}, false); break;
      case TypeKind::Bool:
        push(RAX); callRuntime("rt_bool_str", {false}, false); break;
      default: internalError("genStrValue on non-scalar");
    }
  }


  // ------------------------------------------------- simple expressions
  // A simple expression is pure integer/bool arithmetic (or a leaf of
  // any type) that can be evaluated straight into a chosen register
  // with one scratch register, without stack pushes or calls. This is
  // what turns `fib(n - 1)` into a single lea into the argument
  // register instead of push/pop traffic through rax.

  static bool isSimpleLeaf(ExprPtr e) {
    return e->kind == Expr::IntLit || e->kind == Expr::FloatLit ||
           e->kind == Expr::BoolLit || e->kind == Expr::StrLit ||
           e->kind == Expr::Ident || e->kind == Expr::ModuleConst;
  }
  bool isSimpleInt(ExprPtr e, int depth = 0) {
    if (depth > 256) return false;
    if (e->type.kind != TypeKind::Int && e->type.kind != TypeKind::Bool)
      return false;
    switch (e->kind) {
      case Expr::IntLit: case Expr::BoolLit: case Expr::Ident:
        return true;
      case Expr::Field:
        return e->args[0]->kind == Expr::Ident;
      case Expr::Unary:
        return isSimpleInt(e->args[0], depth + 1);
      case Expr::Binary: {
        const std::string& op = e->text;
        if (op == "/" || op == "%" || op == "and" || op == "or")
          return false;
        ExprPtr l = e->args[0], r = e->args[1];
        if (r->kind == Expr::IntLit) return isSimpleInt(l, depth + 1);
        if (l->kind == Expr::IntLit &&
            (op == "+" || op == "*" || op == "-" || isComparison(op)))
          return isSimpleInt(r, depth + 1);
        if (r->kind == Expr::Ident || r->kind == Expr::Field)
          return isSimpleInt(l, depth + 1) && isSimpleInt(r, depth + 1);
        return false;
      }
      default:
        return false;
    }
  }
  static int condCode(const std::string& op) {
    if (op == "==") return 0x4;
    if (op == "!=") return 0x5;
    if (op == "<") return 0xC;
    if (op == ">") return 0xF;
    if (op == "<=") return 0xE;
    return 0xD;  // >=
  }
  // Emit `reg <op>= imm` for int arithmetic; reg already holds left.
  void genImmOp(int reg, const std::string& op, int64_t v) {
    if (op == "+") {
      if (v != 0) a.leaRegDisp(reg, reg, (int32_t)v);
    } else if (op == "-") {
      if (v != 0) a.leaRegDisp(reg, reg, (int32_t)(-v));
    } else if (op == "*") {
      if (v == 0) a.xorRegReg(reg, reg);
      else if (v == -1) a.negReg(reg);
      else if (v > 0 && (v & (v - 1)) == 0) {
        int shift = 0;
        while ((1LL << shift) < v) shift++;
        if (shift) a.shlRegImm(reg, shift);
      } else if (v == 3) a.leaRegScaled(reg, reg, reg, 2);
      else if (v == 5) a.leaRegScaled(reg, reg, reg, 4);
      else if (v == 9) a.leaRegScaled(reg, reg, reg, 8);
      else if (v != 1) a.imulRegImm(reg, reg, (int32_t)v);
    }
  }
  // Evaluate a simple expression into reg, using scratch as the only
  // other register written (scratch must differ from reg and from any
  // register the caller needs preserved, e.g. earlier argument regs).
  void genSimpleTo(int reg, int scratch, ExprPtr e) {
    switch (e->kind) {
      case Expr::IntLit:
        a.movRegImm64(reg, (uint64_t)e->intVal);
        return;
      case Expr::BoolLit:
        a.movRegImm64(reg, e->boolVal ? 1 : 0);
        return;
      case Expr::FloatLit: {
        uint64_t bits;
        memcpy(&bits, &e->floatVal, 8);
        a.movRegImm64(reg, bits);
        return;
      }
      case Expr::StrLit:
        a.leaRip(reg, stringLiteral(e->text));
        return;
      case Expr::ModuleConst: {
        double v = e->text2 == "PI" ? 3.141592653589793 : 2.718281828459045;
        uint64_t bits; memcpy(&bits, &v, 8);
        a.movRegImm64(reg, bits);
        return;
      }
      case Expr::Ident: {
        auto sym = e->symbol;
        if (sym->kind == Symbol::Global) a.loadRip(reg, "globals", sym->index * 8);
        else if (sym->reg >= 0) { if (sym->reg != reg) a.movRegReg(reg, sym->reg); }
        else a.load(reg, RBP, localDisp(sym));
        return;
      }
      case Expr::Field: {
        genSimpleTo(reg, scratch, e->args[0]);
        const RecordDecl& rec = prog.records[e->args[0]->type.record];
        a.load(reg, reg, rec.fieldIndex(e->text) * 8);
        return;
      }
      case Expr::Unary:
        genSimpleTo(reg, scratch, e->args[0]);
        if (e->text == "not") a.aluRegImm(6, reg, 1);
        else a.negReg(reg);
        return;
      case Expr::Binary: {
        const std::string& op = e->text;
        ExprPtr l = e->args[0], r = e->args[1];
        bool cmp = isComparison(op);
        if (r->kind == Expr::IntLit &&
            r->intVal >= -2147483648LL && r->intVal <= 2147483647LL) {
          // Direct from a register local: lea reg, [local + imm].
          if (l->kind == Expr::Ident && l->symbol &&
              l->symbol->kind == Symbol::Local && l->symbol->reg >= 0 &&
              !cmp && (op == "+" || op == "-")) {
            int64_t disp = op == "+" ? r->intVal : -r->intVal;
            if (disp >= -2147483648LL && disp <= 2147483647LL) {
              a.leaRegDisp(reg, l->symbol->reg, (int32_t)disp);
              return;
            }
          }
          genSimpleTo(reg, scratch, l);
          if (cmp) {
            a.cmpRegImm(reg, (int32_t)r->intVal);
            a.setccReg(condCode(op), reg);
          } else {
            genImmOp(reg, op, r->intVal);
          }
          return;
        }
        if (l->kind == Expr::IntLit &&
            l->intVal >= -2147483648LL && l->intVal <= 2147483647LL) {
          genSimpleTo(reg, scratch, r);
          if (cmp) {
            // lit <op> x  ==  x <flipped op> lit
            std::string flipped = op == "<" ? ">" : op == ">" ? "<"
                                  : op == "<=" ? ">=" : op == ">=" ? "<="
                                  : op;
            a.cmpRegImm(reg, (int32_t)l->intVal);
            a.setccReg(condCode(flipped), reg);
          } else if (op == "-") {
            a.negReg(reg);
            genImmOp(reg, "+", l->intVal);
          } else {
            genImmOp(reg, op, l->intVal);
          }
          return;
        }
        // Right side is an identifier/field leaf.
        genSimpleTo(reg, scratch, l);
        int src = scratch;
        if (r->kind == Expr::Ident && r->symbol &&
            r->symbol->kind == Symbol::Local && r->symbol->reg >= 0) {
          src = r->symbol->reg;
        } else {
          genSimpleTo(scratch, reg, r);
        }
        if (cmp) {
          a.cmpRegReg(reg, src);
          a.setccReg(condCode(op), reg);
        } else if (op == "+") a.addRegReg(reg, src);
        else if (op == "-") a.subRegReg(reg, src);
        else if (op == "*") a.imulRegReg(reg, src);
        return;
      }
      default:
        internalError("genSimpleTo on non-simple expression");
    }
  }

  void genExpr(ExprPtr e) {
    if (++genDepth > 4096) internalError("expression nested too deeply");
    if (isSimpleInt(e)) { genSimpleTo(RAX, RCX, e); genDepth--; return; }
    genExprInner(e);
    genDepth--;
  }
  // One field/index step; the base value is already in rax.
  void genFieldIndexNode(ExprPtr e) {
    if (e->kind == Expr::Field) {
      const RecordDecl& rec = prog.records[e->args[0]->type.record];
      int idx = rec.fieldIndex(e->text);
      a.load(RAX, RAX, idx * 8);
      return;
    }
    if (e->args[0]->type.kind == TypeKind::Str) {
      push(RAX);
      genExpr(e->args[1]); push(RAX);
      callRuntime("rt_str_index", {false, false}, false);
      return;
    }
    if (e->args[0]->type.kind == TypeKind::Map) {
      push(RAX);
      genExpr(e->args[1]); push(RAX);
      callRuntime("rt_map_get", {false, false}, false);
      return;
    }
    push(RAX);
    genExpr(e->args[1]);
    pop(RCX);  // list in rcx, index in rax
    std::string ok = newLabel("idx_ok");
    // cmp rax, [rcx]  (unsigned: catches negative too)
    a.rex(true, RAX, 0, RCX); a.byte(0x3B); a.modrm(0, RAX, RCX);
    a.jcc(0x2, ok);  // below = in bounds
    genRuntimeError("list index out of bounds");
    a.label(ok);
    a.load(RCX, RCX, 16);        // elems
    a.loadSIB(RAX, RCX, RAX);
  }
  void genExprInner(ExprPtr e) {
    switch (e->kind) {
      case Expr::IntLit: a.movRegImm64(RAX, (uint64_t)e->intVal); break;
      case Expr::FloatLit: {
        uint64_t bits;
        memcpy(&bits, &e->floatVal, 8);
        a.movRegImm64(RAX, bits);
        break;
      }
      case Expr::BoolLit: a.movRegImm64(RAX, e->boolVal ? 1 : 0); break;
      case Expr::StrLit: a.leaRip(RAX, stringLiteral(e->text)); break;
      case Expr::Interp: {
        genStrValue(e->args[0]);
        for (size_t i = 1; i < e->args.size(); i++) {
          push(RAX);
          genStrValue(e->args[i]);
          a.movRegReg(RCX, RAX);
          pop(RAX);
          push(RAX); push(RCX);
          callRuntime("rt_str_concat", {false, false}, false);
        }
        break;
      }
      case Expr::Ident: loadSymbol(e->symbol); break;
      case Expr::Ask: {
        if (e->args.empty()) {
          a.movRegImm64(RAX, 0);
          push(RAX);
        } else {
          genExpr(e->args[0]);
          push(RAX);
        }
        callRuntime("rt_ask", {false}, false);
        break;
      }
      case Expr::ListLit: {
        a.movRegImm64(RAX, (uint64_t)std::max<size_t>(e->args.size(), 4));
        push(RAX);
        // Scalar elements never hold heap pointers: no-scan elems.
        bool scalarElem = e->type.elem &&
            (e->type.elem->kind == TypeKind::Int ||
             e->type.elem->kind == TypeKind::Float ||
             e->type.elem->kind == TypeKind::Bool);
        callRuntime(scalarElem ? "rt_list_new_noscan" : "rt_list_new",
                    {false}, false);
        push(RAX);  // list
        Type elem = e->type.elem ? *e->type.elem : Type::simple(TypeKind::Int);
        for (auto& item : e->args) {
          genExpr(item);
          genConvert(item->type, elem);
          a.movRegReg(RCX, RAX);
          a.loadRsp(RAX, 0);
          push(RAX); push(RCX);
          callRuntime("rt_list_push", {false, false}, false);
        }
        pop(RAX);
        break;
      }
      case Expr::RecordLit: {
        const RecordDecl& rec = prog.records[e->text];
        bool scalarRec = true;
        for (auto& f : rec.fields)
          if (f.second.kind != TypeKind::Int &&
              f.second.kind != TypeKind::Float &&
              f.second.kind != TypeKind::Bool)
            scalarRec = false;
        genRecordAlloc(rec.fields.size() * 8, scalarRec ? 8 : 0);
        push(RAX);  // record
        // Zero all fields first.
        for (size_t i = 0; i < rec.fields.size(); i++) {
          a.loadRsp(RCX, 0);
          a.storeImm(RCX, (int32_t)i * 8, 0);
        }
        for (auto& f : e->fields) {
          int idx = rec.fieldIndex(f.first);
          genExpr(f.second);
          genConvert(f.second->type, rec.fields[idx].second);
          a.loadRsp(RCX, 0);
          a.store(RCX, idx * 8, RAX);
        }
        pop(RAX);
        break;
      }
      case Expr::Field:
      case Expr::Index: {
        // Iterative field/index spine (flat postfix chains).
        std::vector<ExprPtr> spine;
        ExprPtr cur = e;
        while (cur->kind == Expr::Field || cur->kind == Expr::Index) {
          spine.push_back(cur);
          cur = cur->args[0];
        }
        genExpr(cur);
        for (size_t i = spine.size(); i-- > 0;) genFieldIndexNode(spine[i]);
        break;
      }
      case Expr::Unary: {
        genExpr(e->args[0]);
        if (e->text == "not") {
          a.aluRegImm(6, RAX, 1);  // xor rax, 1
        } else if (e->type.kind == TypeKind::Float) {
          a.movRegImm64(RCX, 0x8000000000000000ULL);
          a.xorRegReg(RAX, RCX);
        } else {
          a.negReg(RAX);
        }
        break;
      }
      case Expr::Binary: genBinary(e); break;
      case Expr::Cond: {
        std::string elseLabel = newLabel("cond_else");
        std::string doneLabel = newLabel("cond_done");
        genJumpIfFalse(e->args[0], elseLabel);
        genExpr(e->args[1]);
        a.jmpLabel(doneLabel);
        a.label(elseLabel);
        genExpr(e->args[2]);
        a.label(doneLabel);
        break;
      }
      case Expr::Call: genCall(e); break;
      case Expr::ModuleCall: genModuleCall(e); break;
      case Expr::ModuleConst: {
        double v = e->text2 == "PI" ? 3.141592653589793 : 2.718281828459045;
        uint64_t bits; memcpy(&bits, &v, 8);
        a.movRegImm64(RAX, bits);
        break;
      }
    }
  }


  // Signed division/remainder by a nonzero constant without idiv.
  // Input in rax, result in rax. Uses rcx, rdx, r8, r9.
  // Granlund-Montgomery: for |d| > 1 not a power of two, with
  // l = floor(log2|d|) and magic = ceil(2^(64+l)/|d|) - 2^64
  // (negative), q = ((mulhi(magic, x) + x) >> l) + (x < 0 ? 1 : 0)
  // is x/|d| truncated toward zero, with no 64-bit overflow in the
  // add. Verified against idiv semantics in tests (edge values
  // included). INT64_MIN / -1 wraps, % -1 is 0.
  void genDivModConst(const std::string& op, int64_t d, bool nonneg = false,
                      int xReg = -1) {
    if (d == 1) {
      if (op == "%") a.xorRegReg(RAX, RAX);
      return;
    }
    if (d == -1) {
      if (op == "%") a.xorRegReg(RAX, RAX);
      else a.negReg(RAX);
      return;
    }
    uint64_t ad = d < 0 ? (uint64_t)(-(d + 1)) + 1 : (uint64_t)d;
    if ((ad & (ad - 1)) == 0 && ad <= 0x80000000ULL) {  // power of two
      int shift = 0;
      while ((1ULL << shift) < ad) shift++;
      if (op == "/") {
        a.movRegReg(RCX, RAX);
        if (shift == 1) {
          a.shrRegImm(RCX, 63);  // bias is the sign bit
        } else {
          a.sarRegImm(RCX, 63);
          a.andRegImm(RCX, (int32_t)(ad - 1));
        }
        a.addRegReg(RAX, RCX);
        a.sarRegImm(RAX, shift);
        if (d < 0) a.negReg(RAX);
      } else {
        a.movRegReg(RCX, RAX);
        a.sarRegImm(RCX, 63);          // sign mask
        a.xorRegReg(RAX, RCX);
        a.subRegReg(RAX, RCX);         // |x|
        a.andRegImm(RAX, (int32_t)(ad - 1));
        a.xorRegReg(RAX, RCX);
        a.subRegReg(RAX, RCX);         // apply sign
      }
      return;
    }
    if (ad == (1ULL << 63)) {  // d == INT64_MIN
      // x / d is 1 only for x == INT64_MIN, else 0; x % d is x,
      // or 0 for x == INT64_MIN.
      a.movRegImm64(RCX, 1ULL << 63);
      a.cmpRegReg(RAX, RCX);
      if (op == "/") {
        a.setcc(0x4);  // sete
      } else {
        std::string done = newLabel("divmod_done");
        a.jcc(0x5, done);  // jne: keep x
        a.xorRegReg(RAX, RAX);
        a.label(done);
      }
      return;
    }
    if (nonneg && d > 1) {
      // Unsigned magic: q = mulhi(M, x) >> s with M in [2^63, 2^64).
      // No sign correction needed. Verified against idiv semantics
      // for nonnegative x in tests.
      uint64_t magic = 0;
      int shift = 0;
      for (int cand = 0; cand < 128; cand++) {
        unsigned __int128 m =
            (((unsigned __int128)1 << (64 + cand)) + (uint64_t)d - 1) /
            (uint64_t)d;
        if (m >= ((unsigned __int128)1 << 63) &&
            m < ((unsigned __int128)1 << 64)) {
          magic = (uint64_t)m;
          shift = cand;
          break;
        }
      }
      if (magic) {
        if (xReg < 0) a.movRegReg(9, RAX);  // save x
        auto hoisted = magicRegs.find(magic);
        if (hoisted != magicRegs.end()) {
          a.mulOneReg(hoisted->second);   // rdx = mulhi(magic, x)
        } else {
          a.movRegImm64(RCX, magic);
          a.mulOneReg(RCX);               // rdx = mulhi(magic, x)
        }
        if (shift) a.shrRegImm(RDX, shift);
        if (op == "/") {
          a.movRegReg(RAX, RDX);
        } else {
          if (d <= 0x7FFFFFFFLL) a.imulRegImm(RCX, RDX, (int32_t)d);
          else { a.movRegImm64(RCX, (uint64_t)d); a.imulRegReg(RCX, RDX); }
          a.movRegReg(RAX, xReg >= 0 ? xReg : 9);
          a.subRegReg(RAX, RCX);
        }
        return;
      }
    }
    int l = 63 - __builtin_clzll(ad);  // floor(log2(ad))
    unsigned __int128 num = (unsigned __int128)1 << (64 + l);
    uint64_t magic = (uint64_t)((num + ad - 1) / ad - ((unsigned __int128)1 << 64));
    if (xReg < 0) a.movRegReg(9, RAX);    // save x
    int savedX = xReg >= 0 ? xReg : 9;
    auto hoisted = magicRegs.find(magic);
    if (hoisted != magicRegs.end()) {
      a.imulOneReg(hoisted->second);      // rdx = mulhi(magic, x)
    } else {
      a.movRegImm64(RCX, magic);
      a.imulOneReg(RCX);                  // rdx = mulhi(magic, x)
    }
    a.leaRegBaseIndex(RAX, RDX, savedX);  // lea rax, [rdx + x]
    a.sarRegImm(RAX, l);
    a.movRegReg(8, savedX);
    a.shrRegImm(8, 63);                   // sign bit: 0 or 1
    a.addRegReg(RAX, 8);                  // q = x / |d| truncated
    if (op == "/") {
      if (d < 0) a.negReg(RAX);
    } else {
      if (ad <= 0x7FFFFFFFULL) a.imulRegImm(RCX, RAX, (int32_t)ad);
      else { a.movRegImm64(RCX, ad); a.imulRegReg(RCX, RAX); }
      a.movRegReg(RAX, savedX);
      a.subRegReg(RAX, RCX);              // r = x - q*d
    }
  }

  // rax = rax / rcx (op "/") or rax % rcx (op "%"); rcx is known
  // nonzero. INT64_MIN / -1 would raise SIGFPE in idiv, so divisor
  // -1 is handled directly: quotient wraps (neg, so MIN stays MIN)
  // and remainder is 0. One compare and a predictable branch.
  void genIdivMod(const std::string& op) {
    std::string doIdiv = newLabel("idiv");
    std::string done = newLabel("idiv_done");
    a.cmpRegImm(RCX, -1);
    a.jcc(0x5, doIdiv);  // jne
    if (op == "%") a.xorRegReg(RAX, RAX);
    else a.negReg(RAX);
    a.jmpLabel(done);
    a.label(doIdiv);
    a.bytes({0x48, 0x99});              // cqo
    a.bytes({0x48, 0xF7, 0xF9});        // idiv rcx
    if (op == "%") a.movRegReg(RAX, RDX);
    a.label(done);
  }

  void genBinary(ExprPtr e) {
    // Single node whose left side is a register local: the register
    // is callee-saved, so it survives the right side untouched and
    // no save/restore of the left value is needed.
    if (e->args[0]->kind == Expr::Ident && e->args[0]->symbol &&
        e->args[0]->symbol->kind == Symbol::Local &&
        e->args[0]->symbol->reg >= 0 &&
        e->args[0]->type.kind == TypeKind::Int &&
        e->args[1]->type.kind == TypeKind::Int &&
        (e->text == "+" || e->text == "*" || e->text == "-" ||
         e->text == "==" || e->text == "!=") &&
        !isSimpleInt(e->args[1]) &&
        e->args[1]->kind != Expr::IntLit) {
      int leftReg = e->args[0]->symbol->reg;
      genExpr(e->args[1]);  // right in rax
      if (e->text == "+") a.addRegReg(RAX, leftReg);
      else if (e->text == "*") a.imulRegReg(RAX, leftReg);
      else if (e->text == "==" || e->text == "!=") {
        a.cmpRegReg(RAX, leftReg);
        a.setcc(condCode(e->text));
      } else {  // "-": left - right
        a.movRegReg(RCX, RAX);
        a.movRegReg(RAX, leftReg);
        a.subRegReg(RAX, RCX);
      }
      return;
    }
    // Iterative left spine: a flat chain (a + a + a + ...) is a
    // left-deep tree thousands of nodes deep. Evaluate the leftmost
    // operand, then apply each node bottom-up with the running
    // result in rax. Evaluation order is unchanged.
    std::vector<ExprPtr> spine;
    ExprPtr cur = e;
    while (cur->kind == Expr::Binary) {
      spine.push_back(cur);
      cur = cur->args[0];
    }
    genExpr(cur);
    for (size_t i = spine.size(); i-- > 0;) genBinaryNode(spine[i]);
  }
  // One binary node; the left operand value is already in rax.
  void genBinaryNode(ExprPtr e) {
    const std::string& op = e->text;
    if (op == "and" || op == "or") {
      std::string done = newLabel("logic_done");
      a.testRegReg(RAX, RAX);
      if (op == "and") {
        std::string isFalse = newLabel("logic_false");
        a.jcc(0x4, isFalse);
        genExpr(e->args[1]);
        a.jmpLabel(done);
        a.label(isFalse);
        a.movRegImm64(RAX, 0);
        a.label(done);
      } else {
        std::string isTrue = newLabel("logic_true");
        a.jcc(0x5, isTrue);
        genExpr(e->args[1]);
        a.jmpLabel(done);
        a.label(isTrue);
        a.movRegImm64(RAX, 1);
        a.label(done);
      }
      return;
    }
    Type lt = e->args[0]->type, rt = e->args[1]->type;
    bool isCompare = op == "==" || op == "!=" || op == "<" || op == ">" ||
                     op == "<=" || op == ">=";
    if (lt.kind == TypeKind::Str && rt.kind == TypeKind::Str) {
      push(RAX);
      genExpr(e->args[1]); push(RAX);
      if (op == "+") {
        callRuntime("rt_str_concat", {false, false}, false);
      } else {
        callRuntime("rt_str_cmp", {false, false}, false);
        a.cmpRegImm(RAX, 0);
        a.setcc(op == "==" ? 0x4 : op == "!=" ? 0x5 : op == "<" ? 0xC
                : op == ">" ? 0xF : op == "<=" ? 0xE : 0xD);
      }
      return;
    }
    bool floatOp = lt.kind == TypeKind::Float || rt.kind == TypeKind::Float;
    if (!floatOp && lt.kind == TypeKind::Int && rt.kind == TypeKind::Int) {
      ExprPtr r = e->args[1];
      // Right side is an immediate: no push/pop, one instruction.
      if (r->kind == Expr::IntLit && r->intVal >= -2147483648LL &&
          r->intVal <= 2147483647LL) {
        if ((op == "/" || op == "%") && r->intVal == 0) {
          // fall through: runtime div-by-zero error must fire
        } else {
          if (isCompare) {
            a.cmpRegImm(RAX, (int32_t)r->intVal);
            a.setcc(condCode(op));
          } else if (op == "/" || op == "%") {
            genDivModConst(op, r->intVal,
                           e->args[0]->kind == Expr::Ident &&
                               e->args[0]->symbol &&
                               nonnegVars.count(e->args[0]->symbol.get()),
                           (e->args[0]->kind == Expr::Ident &&
                            e->args[0]->symbol &&
                            e->args[0]->symbol->kind == Symbol::Local &&
                            e->args[0]->symbol->reg >= 0)
                               ? e->args[0]->symbol->reg
                               : -1);
          } else {
            genImmOp(RAX, op, r->intVal);
          }
          return;
        }
      }
      // Right side is simple: evaluate it straight into rcx after the
      // left side, preserving evaluation order.
      if (isSimpleInt(r)) {
        genSimpleTo(RCX, RDX, r);
        if (isCompare) {
          a.cmpRegReg(RAX, RCX);
          a.setcc(condCode(op));
          return;
        }
        if (op == "+") a.addRegReg(RAX, RCX);
        else if (op == "-") a.subRegReg(RAX, RCX);
        else if (op == "*") a.imulRegReg(RAX, RCX);
        else if (op == "/" || op == "%") {
          std::string ok = newLabel("div_ok");
          a.testRegReg(RCX, RCX);
          a.jcc(0x5, ok);
          genRuntimeError("division by zero");
          a.label(ok);
          genIdivMod(op);
        }
        return;
      }
    }
    // Left value is in rax; save it across the right side below.
    // Save the left value across the right side in a callee-saved temp
    // register when one is reserved; otherwise push/pop.
    int temp = tempDepth < (int)currentFrame.tempRegs.size()
                   ? currentFrame.tempRegs[tempDepth] : -1;
    if (temp >= 0) {
      a.movRegReg(temp, RAX);
      tempDepth++;
      genExpr(e->args[1]);
      tempDepth--;
    } else {
      push(RAX);
      genExpr(e->args[1]);
    }
    if (!floatOp && (op == "+" || op == "*" || op == "==" || op == "!=")) {
      int leftReg = temp >= 0 ? temp : RCX;
      if (temp < 0) pop(RCX);  // rax = right, leftReg = left; commutative
      if (op == "+") a.addRegReg(RAX, leftReg);
      else if (op == "*") a.imulRegReg(RAX, leftReg);
      else {
        a.cmpRegReg(RAX, leftReg);
        a.setcc(condCode(op));
      }
      return;
    }
    a.movRegReg(RCX, RAX);
    if (temp >= 0) a.movRegReg(RAX, temp);
    else pop(RAX);
    if (floatOp) {
      if (lt.kind == TypeKind::Int) { a.cvtsi2sd(0, RAX); }
      else a.movqXmmReg(0, RAX);
      if (rt.kind == TypeKind::Int) { a.cvtsi2sd(1, RCX); }
      else a.movqXmmReg(1, RCX);
      if (isCompare) {
        a.ucomisd(0, 1);
        if (op == "==") {
          a.setcc(0x4);
          // NaN must compare unequal: also require not-parity.
          a.movRegReg(RCX, RAX);
          a.bytes({0x0F, 0x9B, 0xC0, 0x0F, 0xB6, 0xC0});  // setnp al; movzx eax,al
          a.andRegReg(RAX, RCX);
        } else if (op == "!=") {
          a.setcc(0x5);
          a.movRegReg(RCX, RAX);
          a.bytes({0x0F, 0x9A, 0xC0, 0x0F, 0xB6, 0xC0});  // setp al; movzx eax,al
          a.orRegReg(RAX, RCX);
        } else if (op == "<" || op == "<=") {
          // ucomisd sets CF (and ZF) for unordered (NaN) operands,
          // so plain setb/setbe would wrongly report true. Require
          // not-parity as well, like == above.
          a.setcc(op == "<" ? 0x2 : 0x6);
          a.movRegReg(RCX, RAX);
          a.bytes({0x0F, 0x9B, 0xC0, 0x0F, 0xB6, 0xC0});  // setnp al; movzx eax,al
          a.andRegReg(RAX, RCX);
        } else {
          // > and >= already read false for NaN (CF set).
          a.setcc(op == ">" ? 0x7 : 0x3);
        }
        return;
      }
      if (op == "/") {
        std::string ok = newLabel("div_ok");
        a.movqRegXmm(RAX, 1);
        a.shlRegImm(RAX, 1);  // drop the sign bit: -0.0 is zero too
        a.testRegReg(RAX, RAX);
        a.jcc(0x5, ok);
        genRuntimeError("division by zero");
        a.label(ok);
      }
      int opcode = op == "+" ? 0x58 : op == "-" ? 0x5C : op == "*" ? 0x59 : 0x5E;
      a.sseOp(opcode, 0, 1);
      a.movqRegXmm(RAX, 0);
      return;
    }
    // Integer operations: rax = left, rcx = right.
    if (isCompare) {
      a.cmpRegReg(RAX, RCX);
      a.setcc(op == "==" ? 0x4 : op == "!=" ? 0x5 : op == "<" ? 0xC
              : op == ">" ? 0xF : op == "<=" ? 0xE : 0xD);
      return;
    }
    if (op == "+") a.addRegReg(RAX, RCX);
    else if (op == "-") a.subRegReg(RAX, RCX);
    else if (op == "*") a.imulRegReg(RAX, RCX);
    else if (op == "/" || op == "%") {
      std::string ok = newLabel("div_ok");
      a.testRegReg(RCX, RCX);
      a.jcc(0x5, ok);
      genRuntimeError("division by zero");
      a.label(ok);
      genIdivMod(op);
    }
  }

  void genCall(ExprPtr e) {
    if (cacheableCall(e)) {
      auto cit = callCache.find(Optimizer::exprKey(e));
      if (cit != callCache.end()) {
        int entry = cit->second;
        std::string hit = newLabel("cache_hit");
        std::string done = newLabel("cache_done");
        a.load(RCX, RBP, cacheDisp(entry, 1));
        a.testRegReg(RCX, RCX);
        a.jcc(0x5, hit);  // jne: already computed in this statement
        genCallInner(e);
        a.store(RBP, cacheDisp(entry, 0), RAX);
        a.storeImm(RBP, cacheDisp(entry, 1), 1);
        a.jmpLabel(done);
        a.label(hit);
        a.load(RAX, RBP, cacheDisp(entry, 0));
        a.label(done);
        return;
      }
    }
    genCallInner(e);
  }
  void genCallInner(ExprPtr e) {
    const std::string& name = e->text;
    if (name == "len") {
      genExpr(e->args[0]);
      a.load(RAX, RAX, 0);  // len is the first field of both str and list
      return;
    }
    if (name == "lastError") {
      callRuntime("rt_last_error", {}, false);
      return;
    }
    if (name == "map") {
      callRuntime("rt_map_new", {}, false);
      return;
    }
    if (name == "has" || name == "erase") {
      genExpr(e->args[0]); push(RAX);
      genExpr(e->args[1]); push(RAX);
      callRuntime(name == "has" ? "rt_map_has" : "rt_map_erase",
                  {false, false}, false);
      return;
    }
    if (name == "keys") {
      genExpr(e->args[0]); push(RAX);
      callRuntime("rt_map_keys", {false}, false);
      return;
    }
    if (name == "sort") {
      genExpr(e->args[0]); push(RAX);
      TypeKind ek = e->args[0]->type.elem->kind;
      a.movRegImm64(RAX, ek == TypeKind::Float ? 1 : ek == TypeKind::Str ? 2 : 0);
      push(RAX);
      callRuntime("rt_list_sort", {false, false}, false);
      a.movRegImm64(RAX, 0);
      return;
    }
    if (name == "push") {
      // A register-local list needs no stack round-trip: reading it
      // is unobservable, so the value can be evaluated first. The
      // list object identity cannot change during value evaluation.
      bool listInReg = e->args[0]->kind == Expr::Ident &&
                       e->args[0]->symbol &&
                       e->args[0]->symbol->kind == Symbol::Local &&
                       e->args[0]->symbol->reg >= 0;
      if (listInReg) {
        genExpr(e->args[1]);
        genConvert(e->args[1]->type, *e->args[0]->type.elem);
        a.movRegReg(RCX, RAX);     // value
        a.movRegReg(RAX, e->args[0]->symbol->reg);  // list
      } else {
        genExpr(e->args[0]); push(RAX);
        genExpr(e->args[1]);
        genConvert(e->args[1]->type, *e->args[0]->type.elem);
        a.movRegReg(RCX, RAX);     // value
        pop(RAX);                  // list
      }
      // Inline fast path: len < cap stores directly (list layout is
      // len, cap, elems). Growth still goes through the runtime.
      // Both operands are fully evaluated first, so a value
      // expression that itself pushes keeps its exact order.
      std::string slow = newLabel("push_slow");
      std::string done = newLabel("push_done");
      a.load(RDX, RAX, 0);         // len
      a.rex(true, RDX, 0, RAX); a.byte(0x3B); a.modrm(1, RDX, RAX);
      a.byte(8);                   // cmp rdx, [rax+8]  (cap)
      a.jcc(0x3, slow);            // jae: len >= cap (unsigned)
      a.load(8, RAX, 16);          // elems
      a.storeSIB(8, RDX, RCX);     // elems[len] = value
      a.addRegImm(RDX, 1);
      a.store(RAX, 0, RDX);        // len++
      a.jmpLabel(done);
      a.label(slow);
      push(RAX); push(RCX);
      callRuntime("rt_list_push", {false, false}, false);
      // The runtime may clobber caller-saved registers; restore any
      // hoisted div/mod magic constants for the enclosing loop.
      for (auto& kv : magicRegs) a.movRegImm64(kv.second, kv.first);
      a.label(done);
      a.movRegImm64(RAX, 0);
      return;
    }
    if (name == "int" || name == "float" || name == "str") {
      Type from = e->args[0]->type;
      genExpr(e->args[0]);
      if (name == "int") {
        if (from.kind == TypeKind::Float) {
          a.movqXmmReg(0, RAX);
          a.cvttsd2si(RAX, 0);
        } else if (from.kind == TypeKind::Str) {
          push(RAX);
          callRuntime("rt_parse_int", {false}, false);
        }
      } else if (name == "float") {
        if (from.kind == TypeKind::Int) convertIntToFloat();
        else if (from.kind == TypeKind::Str) {
          push(RAX);
          callRuntime("rt_parse_float", {false}, true);
        }
      } else {
        if (from.kind == TypeKind::Int) {
          push(RAX); callRuntime("rt_int_str", {false}, false);
        } else if (from.kind == TypeKind::Float) {
          push(RAX); callRuntime("rt_float_str", {true}, false);
        } else if (from.kind == TypeKind::Bool) {
          push(RAX); callRuntime("rt_bool_str", {false}, false);
        }
      }
      return;
    }
    FuncDecl& fn = prog.functions[name];
    if (emitRuntime && name.rfind("rt_", 0) == 0) {
      std::vector<Type> pts;
      for (auto& prm : fn.params) pts.push_back(prm.type);
      genPlatformCall(name, e->args, pts, fn.returnType);
      return;
    }
    // Fast path: up to three simple arguments go straight into the
    // argument registers (rdi/rsi/rdx; rcx is the scratch), with no
    // stack traffic. Types must match exactly (no conversion).
    if (e->args.size() <= 3) {
      bool fast = true;
      for (size_t i = 0; i < e->args.size(); i++) {
        if (!typeEq(e->args[i]->type, fn.params[i].type) ||
            !(isSimpleInt(e->args[i]) || isSimpleLeaf(e->args[i])))
          fast = false;
      }
      if (fast) {
        static const int paramRegs[3] = {RDI, RSI, RDX};
        for (size_t i = 0; i < e->args.size(); i++)
          genSimpleTo(paramRegs[i], RCX, e->args[i]);
        int pad = (depth % 2 != 0) ? 8 : 0;
        if (pad) a.subRegImm(RSP, pad);
        a.callLabel("fun:" + name);
        if (pad) a.addRegImm(RSP, pad);
        return;
      }
    }
    for (size_t i = 0; i < e->args.size(); i++) {
      genExpr(e->args[i]);
      genConvert(e->args[i]->type, fn.params[i].type);
      push(RAX);
    }
    int argc = (int)e->args.size();
    static const int paramRegs[8] = {RDI, RSI, RDX, RCX, 8, 9, 10, 11};
    for (int i = 0; i < argc; i++)
      a.loadRsp(paramRegs[i], (argc - 1 - i) * 8);
    int depthBeforeArgs = depth - argc;
    int pad = (depthBeforeArgs % 2 != 0) ? 8 : 0;
    if (argc > 0) a.addRegImm(RSP, argc * 8);
    if (pad) a.subRegImm(RSP, pad);
    a.callLabel("fun:" + name);
    if (pad) a.addRegImm(RSP, pad);
    depth = depthBeforeArgs;
  }

  // Platform-ABI call to an rt_* function defined in runtime-born
  // (emit-runtime mode only). Arguments are evaluated and pushed
  // left-to-right, then loaded into platform registers.
  void genPlatformCall(const std::string& name, const std::vector<ExprPtr>& args,
                       const std::vector<Type>& paramTypes, Type retType) {
    std::vector<bool> isFloat;
    for (size_t i = 0; i < args.size(); i++) {
      genExpr(args[i]);
      if (paramTypes[i].kind == TypeKind::Float &&
          args[i]->type.kind == TypeKind::Int)
        convertIntToFloat();
      isFloat.push_back(paramTypes[i].kind == TypeKind::Float);
      push(RAX);
    }
    int argc = (int)args.size();
    static const int linuxIntRegs[6] = {RDI, RSI, RDX, RCX, 8, 9};
    static const int winIntRegs[4] = {RCX, RDX, 8, 9};
    if (target == Target::Linux) {
      int intIdx = 0, xmmIdx = 0;
      for (int i = 0; i < argc; i++) {
        int32_t off = (argc - 1 - i) * 8;
        if (isFloat[i]) a.movqXmmRsp(xmmIdx++, off);
        else a.loadRsp(linuxIntRegs[intIdx++], off);
      }
    } else {
      for (int i = 0; i < argc && i < 4; i++) {
        int32_t off = (argc - 1 - i) * 8;
        if (isFloat[i]) a.movqXmmRsp(i, off);
        else a.loadRsp(winIntRegs[i], off);
      }
    }
    int depthBeforeArgs = depth - argc;
    // On Windows the pushed arguments stay below the outgoing
    // area until after the call, so the pad must align
    // depthBeforeArgs + argc + stackArgs, not depthBeforeArgs
    // alone (an odd argc <= 4 otherwise calls Windows with
    // rsp % 16 == 8). On Linux the pushed arguments are popped
    // before the call, so only depthBeforeArgs parity matters;
    // applying the Windows formula there also made the two
    // compilers emit different runtime chunks.
    int stackArgs = argc > 4 ? argc - 4 : 0;
    int pad = (target == Target::Windows)
                  ? (((depthBeforeArgs + argc + stackArgs) % 2 != 0) ? 8 : 0)
                  : ((depthBeforeArgs % 2 != 0) ? 8 : 0);
    if (target == Target::Windows) {
      // Shadow space plus stack arguments (5th+) above it.
      int total = 32 + stackArgs * 8 + pad;
      a.subRegImm(RSP, total);
      for (int i = 4; i < argc; i++) {
        a.loadRsp(RAX, total + (argc - 1 - i) * 8);
        a.store(RSP, 32 + (i - 4) * 8, RAX);
      }
      a.callLabel("fun:" + name);
      a.addRegImm(RSP, total);
      if (argc > 0) a.addRegImm(RSP, argc * 8);
    } else {
      if (argc > 0) a.addRegImm(RSP, argc * 8);
      if (pad) a.subRegImm(RSP, pad);
      a.callLabel("fun:" + name);
      if (pad) a.addRegImm(RSP, pad);
    }
    depth = depthBeforeArgs;
    if (retType.kind == TypeKind::Float) a.movqRegXmm(RAX, 0);
    for (auto& kv : magicRegs) a.movRegImm64(kv.second, kv.first);
  }

  // Runtime-only raw intrinsics (import raw; emit-runtime only).
  // Result in rax (float as bits), like every other expression.
  void genRawCall(ExprPtr e) {
    const std::string& fn = e->text2;
    auto genIntArg = [&](size_t i) {
      genExpr(e->args[i]);
    };
    if (fn.rfind("load", 0) == 0) {
      int bits = std::stoi(fn.substr(4));
      genIntArg(0);
      // movzx eax, byte/word ptr [rax] / mov eax,[rax] / mov rax,[rax]
      if (bits == 8) a.bytes({0x0F, 0xB6, 0x00});
      else if (bits == 16) a.bytes({0x0F, 0xB7, 0x00});
      else if (bits == 32) a.bytes({0x8B, 0x00});
      else a.load(RAX, RAX, 0);
      return;
    }
    if (fn.rfind("store", 0) == 0) {
      int bits = std::stoi(fn.substr(5));
      genIntArg(0); push(RAX);
      genIntArg(1);
      pop(RCX);  // rcx = address, rax = value
      if (bits == 8) a.bytes({0x88, 0x01});        // mov [rcx], al
      else if (bits == 16) a.bytes({0x66, 0x89, 0x01});  // mov [rcx], ax
      else if (bits == 32) a.bytes({0x89, 0x01});        // mov [rcx], eax
      else a.store(RCX, 0, RAX);
      a.movRegImm64(RAX, 0);
      return;
    }
    if (fn == "syscall") {
      for (size_t i = 0; i < 7; i++) { genIntArg(i); push(RAX); }
      // Stack: [rsp]=f ... [rsp+48]=n. Load rdi,rsi,rdx,r10,r8,r9,rax.
      static const int regs[6] = {RDI, RSI, RDX, 10, 8, 9};
      for (int i = 0; i < 6; i++) a.loadRsp(regs[i], (5 - i) * 8);
      a.loadRsp(RAX, 48);
      a.addRegImm(RSP, 56);
      depth -= 7;
      a.bytes({0x0F, 0x05});  // syscall (clobbers rcx, r11)
      for (auto& kv : magicRegs) a.movRegImm64(kv.second, kv.first);
      return;
    }
    if (fn == "call" || fn == "callF") {
      std::string dll = e->args[0]->text;
      std::string name = e->args[1]->text;
      int argc = (int)e->args.size() - 2;
      for (int i = 0; i < argc; i++) { genIntArg(i + 2); push(RAX); }
      static const int linuxRegs[6] = {RDI, RSI, RDX, RCX, 8, 9};
      static const int winRegs[4] = {RCX, RDX, 8, 9};
      int depthBeforeArgs = depth - argc;
      int pad = (depthBeforeArgs % 2 != 0) ? 8 : 0;
      if (target == Target::Linux) {
        for (int i = 0; i < argc && i < 6; i++)
          a.loadRsp(linuxRegs[i], (argc - 1 - i) * 8);
        int stackArgs = argc > 6 ? argc - 6 : 0;
        if (stackArgs == 0) {
          if (argc > 0) a.addRegImm(RSP, argc * 8);
          if (pad) a.subRegImm(RSP, pad);
          a.callImportDirect(dll + "!" + name);
          if (pad) a.addRegImm(RSP, pad);
        } else {
          // SysV stack arguments (7th+) at [rsp], [rsp+8], ...;
          // copy them below the pushed arguments, keeping the
          // alignment pad at the bottom of the outgoing area.
          int total = stackArgs * 8 +
                      (((depthBeforeArgs + stackArgs) % 2 != 0) ? 8 : 0);
          a.subRegImm(RSP, total);
          for (int i = 6; i < argc; i++) {
            a.loadRsp(RAX, total + (argc - 1 - i) * 8);
            a.store(RSP, (i - 6) * 8, RAX);
          }
          a.callImportDirect(dll + "!" + name);
          a.addRegImm(RSP, total);
          if (argc > 0) a.addRegImm(RSP, argc * 8);
        }
      } else {
        for (int i = 0; i < argc && i < 4; i++)
          a.loadRsp(winRegs[i], (argc - 1 - i) * 8);
        int stackArgs = argc > 4 ? argc - 4 : 0;
        int winPad = ((depthBeforeArgs + argc + stackArgs) % 2 != 0) ? 8 : 0;
        int total = 32 + stackArgs * 8 + winPad;
        a.subRegImm(RSP, total);
        for (int i = 4; i < argc; i++) {
          a.loadRsp(RAX, total + (argc - 1 - i) * 8);
          a.store(RSP, 32 + (i - 4) * 8, RAX);
        }
        a.callImport(dll + "!" + name);
        a.addRegImm(RSP, total);
        if (argc > 0) a.addRegImm(RSP, argc * 8);
      }
      depth = depthBeforeArgs;
      if (fn == "callF") {
        a.bytes({0xF3, 0x0F, 0x5A, 0xC0});  // cvtss2sd xmm0, xmm0
        a.movqRegXmm(RAX, 0);
      }
      for (auto& kv : magicRegs) a.movRegImm64(kv.second, kv.first);
      return;
    }
    if (fn == "callAddr" || fn == "callAddrF") {
      // Call a C function by address (ffi): fn pointer first, then
      // up to 8 integer/pointer args (callAddr) or double args
      // (callAddrF, double return). Platform C ABI through r11;
      // magic registers restored, mirroring codegen.born.
      bool floatArgs = fn == "callAddrF";
      genExpr(e->args[0]); push(RAX);
      int argc = (int)e->args.size() - 1;
      for (int i = 0; i < argc; i++) {
        genExpr(e->args[i + 1]);
        if (floatArgs && e->args[i + 1]->type.kind == TypeKind::Int)
          convertIntToFloat();
        push(RAX);
      }
      static const int linuxRegs[6] = {RDI, RSI, RDX, RCX, 8, 9};
      static const int winRegs[4] = {RCX, RDX, 8, 9};
      int depthBefore = depth - (argc + 1);
      if (target == Target::Linux) {
        int stackArgs = (!floatArgs && argc > 6) ? argc - 6 : 0;
        if (stackArgs == 0) {
          for (int i = 0; i < argc; i++) {
            if (floatArgs) a.movqXmmRsp(i, (argc - 1 - i) * 8);
            else a.loadRsp(linuxRegs[i], (argc - 1 - i) * 8);
          }
          a.loadRsp(11, argc * 8);
          a.movRegImm64(RAX, floatArgs ? (uint64_t)argc : 0);
          a.addRegImm(RSP, (argc + 1) * 8);
          int pad = (depthBefore % 2 != 0) ? 8 : 0;
          if (pad) a.subRegImm(RSP, pad);
          a.bytes({0x41, 0xFF, 0xD3});  // call r11
          if (pad) a.addRegImm(RSP, pad);
        } else {
          int total = stackArgs * 8 +
                      (((depthBefore + stackArgs) % 2 != 0) ? 8 : 0);
          a.subRegImm(RSP, total);
          for (int i = 6; i < argc; i++) {
            a.loadRsp(RAX, total + (argc - 1 - i) * 8);
            a.store(RSP, (i - 6) * 8, RAX);
          }
          for (int i = 0; i < 6; i++)
            a.loadRsp(linuxRegs[i], total + (argc - 1 - i) * 8);
          a.loadRsp(11, total + argc * 8);
          a.movRegImm64(RAX, 0);
          a.bytes({0x41, 0xFF, 0xD3});
          a.addRegImm(RSP, total);
          a.addRegImm(RSP, (argc + 1) * 8);
        }
      } else {
        int stackArgs = argc > 4 ? argc - 4 : 0;
        int winPad =
            ((depthBefore + argc + 1 + stackArgs) % 2 != 0) ? 8 : 0;
        int total = 32 + stackArgs * 8 + winPad;
        a.subRegImm(RSP, total);
        for (int i = 4; i < argc; i++) {
          a.loadRsp(RAX, total + (argc - 1 - i) * 8);
          a.store(RSP, 32 + (i - 4) * 8, RAX);
        }
        for (int i = 0; i < argc && i < 4; i++) {
          if (floatArgs) a.movqXmmRsp(i, total + (argc - 1 - i) * 8);
          else a.loadRsp(winRegs[i], total + (argc - 1 - i) * 8);
        }
        a.loadRsp(11, total + argc * 8);
        a.bytes({0x41, 0xFF, 0xD3});
        a.addRegImm(RSP, total);
        a.addRegImm(RSP, (argc + 1) * 8);
      }
      depth = depthBefore;
      if (floatArgs) a.movqRegXmm(RAX, 0);
      for (auto& kv : magicRegs) a.movRegImm64(kv.second, kv.first);
      return;
    }
    if (fn == "addr") {
      ExprPtr a0 = e->args[0];
      if (a0->kind == Expr::Ident && a0->symbol &&
          a0->symbol->kind == Symbol::Global) {
        a.leaRip(RAX, "globals", a0->symbol->index * 8);
      } else {
        genExpr(a0);
      }
      return;
    }
    if (fn == "toStr" || fn == "floatBits" || fn == "bitsFloat") {
      genExpr(e->args[0]);
      if (fn == "floatBits" && e->args[0]->type.kind == TypeKind::Int)
        convertIntToFloat();
      return;
    }
    if (fn == "funcAddr") {
      a.leaCode(RAX, "fun:" + e->args[0]->text);
      return;
    }
    if (fn == "sigRestorer") {
      a.leaCode(RAX, "stub:sig_restorer");
      return;
    }
    if (fn == "vehHandler") {
      a.leaCode(RAX, "stub:veh_handler");
      return;
    }
    if (fn == "tryEnter") {
      // Only valid as the body of rt_try_enter: capture the caller's
      // rsp/rip and callee-saved registers into the TryFrame.
      // Frame layout: prev, rsp, rip, rbx, rbp, r12..r15 (8 bytes each).
      // At this point rbp is rt_try_enter's frame base: [rbp] is the
      // caller's rbp, [rbp+8] the return address, rbp+16 the caller's
      // rsp before the call. Callee-saved regs still hold caller
      // values (prologue only pushed copies).
      genIntArg(0);  // rax = frame
      a.bytes({0x48, 0x8D, 0x4D, 0x10});  // lea rcx, [rbp+16]
      a.store(RAX, 8, RCX);
      a.load(RCX, RBP, 8);
      a.store(RAX, 16, RCX);
      a.store(RAX, 24, RBX);
      a.load(RCX, RBP, 0);
      a.store(RAX, 32, RCX);
      a.store(RAX, 40, 12);
      a.store(RAX, 48, 13);
      a.store(RAX, 56, 14);
      a.store(RAX, 64, 15);
      // The prev link and the per-thread try-top are maintained by
      // rt_try_enter in Born (runtime-born/core.born) before this
      // intrinsic runs; here we only capture the machine state.
      a.movRegImm64(RAX, 0);
      return;
    }
    if (fn == "throw") {
      genIntArg(0);  // rax = frame
      a.load(RBX, RAX, 24);
      a.load(RBP, RAX, 32);
      a.load(12, RAX, 40);
      a.load(13, RAX, 48);
      a.load(14, RAX, 56);
      a.load(15, RAX, 64);
      a.load(RCX, RAX, 16);  // rip
      a.load(RDX, RAX, 8);   // rsp
      a.bytes({0x48, 0x8D, 0x62, 0xF8});  // lea rsp, [rdx-8]
      a.bytes({0x48, 0x89, 0x0C, 0x24});  // mov [rsp], rcx
      a.movRegImm64(RAX, 1);
      a.ret();
      return;
    }
    if (fn == "sinX87" || fn == "cosX87") {
      genExpr(e->args[0]);
      if (e->args[0]->type.kind == TypeKind::Int) convertIntToFloat();
      push(RAX);
      a.bytes({0xDD, 0x04, 0x24});  // fld qword [rsp]
      if (fn == "sinX87") a.bytes({0xD9, 0xFE});  // fsin
      else a.bytes({0xD9, 0xFF});                 // fcos
      a.bytes({0xDD, 0x1C, 0x24});  // fstp qword [rsp]
      pop(RAX);
      return;
    }
    if (fn == "powX87") {
      // x^y via x87: fyl2x / frndint / f2xm1 / fscale, matching the
      // retired C runtime exactly. Special cases are handled in
      // Born (rt_pow) before calling this.
      genExpr(e->args[0]);
      if (e->args[0]->type.kind == TypeKind::Int) convertIntToFloat();
      push(RAX);
      genExpr(e->args[1]);
      if (e->args[1]->type.kind == TypeKind::Int) convertIntToFloat();
      push(RAX);  // [rsp]=y, [rsp+8]=x
      a.bytes({0xDD, 0x04, 0x24});        // fld y
      a.bytes({0xDD, 0x44, 0x24, 0x08});  // fld x
      a.bytes({0xD9, 0xF1});              // fyl2x  -> y*log2(x)
      a.bytes({0xD9, 0xC0});              // fld st(0)
      a.bytes({0xD9, 0xFC});              // frndint
      a.bytes({0xD9, 0xC9});              // fxch
      a.bytes({0xD8, 0xE1});              // fsub st, st(1)  (fraction)
      a.bytes({0xD9, 0xF0});              // f2xm1
      a.bytes({0xD9, 0xE8});              // fld1
      a.bytes({0xDE, 0xC1});              // faddp
      a.bytes({0xD9, 0xFD});              // fscale
      a.bytes({0xDD, 0xD9});              // fstp st(1)
      a.bytes({0xDD, 0x1C, 0x24});        // fstp qword [rsp]
      pop(RAX);
      a.addRegImm(RSP, 8);
      depth -= 1;
      return;
    }
    if (fn == "band" || fn == "bor" || fn == "bxor" || fn == "shl" ||
        fn == "shr" || fn == "ushr") {
      genIntArg(0); push(RAX);
      genIntArg(1);
      a.movRegReg(RCX, RAX);
      pop(RAX);
      if (fn == "band") a.bytes({0x48, 0x21, 0xC8});       // and rax, rcx
      else if (fn == "bor") a.bytes({0x48, 0x09, 0xC8});   // or rax, rcx
      else if (fn == "bxor") a.bytes({0x48, 0x31, 0xC8});  // xor rax, rcx
      else if (fn == "shl") a.bytes({0x48, 0xD3, 0xE0});   // shl rax, cl
      else if (fn == "shr") a.bytes({0x48, 0xD3, 0xF8});   // sar rax, cl
      else a.bytes({0x48, 0xD3, 0xE8});                    // shr rax, cl
      return;
    }
    if (fn == "bnot") {
      genIntArg(0);
      a.bytes({0x48, 0xF7, 0xD0});  // not rax
      return;
    }
    if (fn == "cas" || fn == "atomicAdd") {
      // cas(addr, expected, desired) -> previous value at addr:
      //   rcx = addr, rax = expected, rdx = desired
      //   lock cmpxchg [rcx], rdx   (rax = previous)
      // atomicAdd(addr, delta) -> previous value:
      //   rcx = addr, rax = delta
      //   lock xadd [rcx], rax      (rax = previous)
      genIntArg(0); push(RAX);
      genIntArg(1); push(RAX);
      if (fn == "cas") {
        genIntArg(2);
        a.movRegReg(RDX, RAX);
        pop(RAX);  // expected
        pop(RCX);  // addr
        a.bytes({0xF0, 0x48, 0x0F, 0xB1, 0x11});  // lock cmpxchg [rcx], rdx
      } else {
        pop(RAX);  // delta
        pop(RCX);  // addr
        a.bytes({0xF0, 0x48, 0x0F, 0xC1, 0x01});  // lock xadd [rcx], rax
      }
      return;
    }
    if (fn == "callPtr") {
      // callPtr(fn, arg): call a Born-ABI function by address with
      // one int argument in rdi; result in rax. The thread
      // trampoline uses it to run the user's worker function.
      genIntArg(0); push(RAX);
      genIntArg(1); push(RAX);
      a.loadRsp(RDI, 0);
      a.loadRsp(RCX, 8);
      int depthBeforeArgs = depth - 2;
      int pad = (depthBeforeArgs % 2 != 0) ? 8 : 0;
      a.addRegImm(RSP, 16);
      if (pad) a.subRegImm(RSP, pad);
      a.bytes({0xFF, 0xD1});  // call rcx
      if (pad) a.addRegImm(RSP, pad);
      depth = depthBeforeArgs;
      for (auto& kv : magicRegs) a.movRegImm64(kv.second, kv.first);
      return;
    }
    if (fn == "fence") {
      a.bytes({0x0F, 0xAE, 0xF0});  // mfence
      a.movRegImm64(RAX, 0);
      return;
    }
    if (fn == "pause") {
      a.bytes({0xF3, 0x90});  // pause
      a.movRegImm64(RAX, 0);
      return;
    }
    if (fn == "tid") {
      // Current OS thread id. Linux: gettid syscall. Windows: the
      // TEB ClientId.UniqueThread field at gs:[0x48].
      if (target == Target::Linux) {
        a.movRegImm64(RAX, 186);
        a.bytes({0x0F, 0x05});  // syscall (clobbers rcx, r11)
        for (auto& kv : magicRegs) a.movRegImm64(kv.second, kv.first);
      } else {
        a.bytes({0x65, 0x8B, 0x04, 0x25, 0x48, 0, 0, 0});
      }
      return;
    }
    if (fn == "cloneCall") {
      // Linux only: cloneCall(fn, stackTop, clearTidAddr) -> child
      // tid, or a negative errno. The runtime stores the trampoline
      // argument (slot index) at stackTop-16 before the call. The
      // child resumes here on the new stack: it loads that argument
      // into rdi, calls fn (kept in r9, which clone preserves), and
      // exits the thread. The parent returns the tid. Flags:
      // CLONE_VM|FS|FILES|SIGHAND|THREAD|SYSVSEM|CHILD_SETTID|
      // CHILD_CLEARTID. CHILD_SETTID matters: without it the
      // clear-tid word is never set nonzero, so a joiner waiting
      // for it to become 0 returns at once and frees the worker
      // stack while the worker is still exiting on it.
      if (target != Target::Linux)
        internalError("raw.cloneCall is Linux-only");
      genIntArg(0); push(RAX);
      genIntArg(1); push(RAX);
      genIntArg(2); push(RAX);
      a.loadRsp(9, 16);    // fn
      a.loadRsp(RSI, 8);   // stackTop
      a.loadRsp(10, 0);    // clearTidAddr
      a.addRegImm(RSP, 24);
      depth -= 3;
      a.movRegImm64(RDI, 0x100 | 0x200 | 0x400 | 0x800 | 0x10000 |
                         0x40000 | 0x1000000 | 0x200000);
      a.xorRegReg(RDX, RDX);  // parent_tidptr
      a.xorRegReg(8, 8);      // tls
      a.movRegImm64(RAX, 56); // clone
      a.bytes({0x0F, 0x05});  // syscall (clobbers rcx, r11)
      std::string parent = newLabel("clone_parent");
      a.testRegReg(RAX, RAX);
      a.jcc(0x5, parent);     // jne: parent (tid or -errno)
      // Child: rsp = stackTop (16-aligned), argument at [rsp-16].
      a.bytes({0x48, 0x8B, 0x7C, 0x24, 0xF0});  // mov rdi, [rsp-16]
      a.bytes({0x41, 0xFF, 0xD1});              // call r9
      a.movRegImm64(RAX, 60);                   // exit (this thread)
      a.xorRegReg(RDI, RDI);
      a.bytes({0x0F, 0x05});
      a.label(parent);
      for (auto& kv : magicRegs) a.movRegImm64(kv.second, kv.first);
      return;
    }
    if (fn == "winThreadEntry") {
      a.leaCode(RAX, "stub:win_thread_entry");
      return;
    }
    if (fn == "gcCollect") {
      // Conservative GC root capture (runtime only): push every
      // general register so gcCollectFrom can scan them plus the
      // whole stack above them, then restore. Arguments (Born ABI):
      // rdi = saved-register stack pointer, rsi = runtime globals
      // address, rdx = runtime globals count (both known here, in
      // emit-runtime mode, so the runtime needs no hardcoded count).
      bool haveHelper = prog.functions.count("gcCollectFrom") > 0;
      if (!haveHelper)
        internalError("raw.gcCollect needs runtime helper gcCollectFrom");
      static const int regs[15] = {RAX, RCX, RDX, RSI, RDI, RBX, RBP,
                                   8, 9, 10, 11, 12, 13, 14, 15};
      for (int r : regs) push(r);
      a.movRegReg(RDI, RSP);
      a.leaRip(RSI, "globals", 0);
      a.movRegImm64(RDX, (uint64_t)prog.globals.size());
      int pad = (depth % 2 != 0) ? 8 : 0;
      if (pad) a.subRegImm(RSP, pad);
      a.callLabel("fun:gcCollectFrom");
      if (pad) a.addRegImm(RSP, pad);
      for (int i = 14; i >= 0; i--) pop(regs[i]);
      a.movRegImm64(RAX, 0);
      return;
    }
    internalError("unmapped raw intrinsic " + fn);
  }

  void genModuleCall(ExprPtr e) {
    if (e->text == "raw") { genRawCall(e); return; }
    std::string key = e->text + "." + e->text2;
    auto F = Type::simple(TypeKind::Float);
    auto I = Type::simple(TypeKind::Int);
    auto S = Type::simple(TypeKind::Str);
    auto B = Type::simple(TypeKind::Bool);
    if (key == "math.sqrt") {
      genExpr(e->args[0]);
      genConvert(e->args[0]->type, F);
      a.movqXmmReg(0, RAX);
      a.sqrtsd(0, 0);
      a.movqRegXmm(RAX, 0);
      return;
    }
    if (key == "math.abs") {
      genExpr(e->args[0]);
      if (e->type.kind == TypeKind::Float) {
        a.movRegImm64(RCX, 0x7FFFFFFFFFFFFFFFULL);
        a.andRegReg(RAX, RCX);
      } else {
        std::string done = newLabel("abs_done");
        a.testRegReg(RAX, RAX);
        a.jcc(0x9, done);  // jns
        a.negReg(RAX);
        a.label(done);
      }
      return;
    }
    if (key == "math.min" || key == "math.max") {
      genExpr(e->args[0]);
      genConvert(e->args[0]->type, e->type);
      push(RAX);
      genExpr(e->args[1]);
      genConvert(e->args[1]->type, e->type);
      a.movRegReg(RCX, RAX);
      pop(RAX);
      if (e->type.kind == TypeKind::Float) {
        a.movqXmmReg(0, RAX);
        a.movqXmmReg(1, RCX);
        a.sseOp(key == "math.min" ? 0x5D : 0x5F, 0, 1);  // minsd/maxsd (F2 prefix ok)
        a.movqRegXmm(RAX, 0);
      } else {
        a.cmpRegReg(RAX, RCX);
        a.cmov(key == "math.min" ? 0xF : 0xC, RAX, RCX);  // cmovg / cmovl
      }
      return;
    }
    if (key == "math.floor" || key == "math.ceil" || key == "math.round") {
      genExpr(e->args[0]);
      genConvert(e->args[0]->type, F);
      a.movqXmmReg(0, RAX);
      a.roundsd(0, 0, key == "math.floor" ? 1 : key == "math.ceil" ? 2 : 0);
      a.cvttsd2si(RAX, 0);
      return;
    }
    if (key == "gc.pin") {
      // Pin a heap value: pass the object and a kind word derived
      // from the checked type (0 str, 1 list, 2 map/record).
      genExpr(e->args[0]);
      push(RAX);
      int kind = e->args[0]->type.kind == TypeKind::Str    ? 0
                 : e->args[0]->type.kind == TypeKind::List ? 1
                                                           : 2;
      a.movRegImm64(RAX, (uint64_t)kind);
      push(RAX);
      callRuntime("rt_gc_pin", {false, false}, false);
      return;
    }
    if (key == "thread.spawn") {
      // The worker is a bare function name (checked); pass its
      // address and the int argument to the runtime.
      a.leaCode(RAX, "fun:" + e->args[0]->text);
      push(RAX);
      genExpr(e->args[1]);
      push(RAX);
      callRuntime("rt_thread_spawn", {false, false}, false);
      for (auto& kv : magicRegs) a.movRegImm64(kv.second, kv.first);
      return;
    }
    struct RtMap { const char* key; const char* fn; std::vector<Type> params; Type ret; };
    static const std::vector<RtMap> table = {
        {"fs.read", "rt_fs_read", {S}, S},
        {"fs.write", "rt_fs_write", {S, S}, B},
        {"fs.append", "rt_fs_append", {S, S}, B},
        {"fs.exists", "rt_fs_exists", {S}, B},
        {"fs.remove", "rt_fs_remove", {S}, B},
        {"fs.list", "rt_fs_list", {S}, Type::listOf(S)},
        {"math.pow", "rt_pow", {F, F}, F},
        {"math.sin", "rt_sin", {F}, F},
        {"math.cos", "rt_cos", {F}, F},
        {"time.now", "rt_time_now", {}, I},
        {"time.millis", "rt_time_millis", {}, I},
        {"time.sleep", "rt_time_sleep", {I}, Type::simple(TypeKind::Void)},
        {"time.date", "rt_time_date", {}, S},
        {"json.valid", "rt_json_valid", {S}, B},
        {"json.get", "rt_json_get", {S, S}, S},
        {"json.getInt", "rt_json_get_int", {S, S}, I},
        {"json.getFloat", "rt_json_get_float", {S, S}, F},
        {"json.getBool", "rt_json_get_bool", {S, S}, B},
        {"json.escape", "rt_json_escape", {S}, S},
        {"json.quote", "rt_json_quote", {S}, S},
        {"net.get", "rt_net_get", {S}, S},
        {"net.post", "rt_net_post", {S, S}, S},
        {"net.getH", "rt_net_get_headers", {S, Type::mapOf(S)}, S},
        {"net.postH", "rt_net_post_headers", {S, S, Type::mapOf(S)}, S},
        {"net.status", "rt_net_status", {}, I},
        {"net.header", "rt_net_header", {S}, S},
        {"str.split", "rt_str_split", {S, S}, Type::listOf(S)},
        {"str.trim", "rt_str_trim", {S}, S},
        {"str.contains", "rt_str_contains", {S, S}, B},
        {"str.replace", "rt_str_replace", {S, S, S}, S},
        {"str.upper", "rt_str_upper", {S}, S},
        {"str.lower", "rt_str_lower", {S}, S},
        {"str.startsWith", "rt_str_starts_with", {S, S}, B},
        {"str.endsWith", "rt_str_ends_with", {S, S}, B},
        {"str.join", "rt_str_join", {Type::listOf(S), S}, S},
        {"str.byte", "rt_str_byte", {S, I}, I},
        {"str.char", "rt_str_char", {I}, S},
        {"str.slice", "rt_str_slice", {S, I, I}, S},
        {"str.indexOf", "rt_str_index_of", {S, S}, I},
        {"str.repeat", "rt_str_repeat", {S, I}, S},
        {"str.charLen", "rt_str_char_len", {S}, I},
        {"str.charAt", "rt_str_char_at", {S, I}, S},
        {"str.codePointAt", "rt_str_code_point_at", {S, I}, I},
        {"str.charSlice", "rt_str_char_slice", {S, I, I}, S},
        {"str.fromCodePoint", "rt_str_from_code_point", {I}, S},
        {"str.validUtf8", "rt_str_valid_utf8", {S}, B},
        {"str.reverse", "rt_str_reverse", {S}, S},
        {"str.chars", "rt_str_chars", {S}, Type::listOf(S)},
        {"str.indexOfChar", "rt_str_index_of_char", {S, S}, I},
        {"fs.readBytes", "rt_fs_read_bytes", {S}, Type::listOf(I)},
        {"fs.writeBytes", "rt_fs_write_bytes", {S, Type::listOf(I)}, B},
        {"fs.appendBytes", "rt_fs_append_bytes", {S, Type::listOf(I)}, B},
        {"fs.size", "rt_fs_size", {S}, I},
        {"fs.isDir", "rt_fs_is_dir", {S}, B},
        {"fs.mkdir", "rt_fs_mkdir", {S}, B},
        {"fs.join", "rt_fs_join", {S, S}, S},
        {"fs.dirname", "rt_fs_dirname", {S}, S},
        {"fs.basename", "rt_fs_basename", {S}, S},
        {"fs.chmod", "rt_fs_chmod", {S, I}, B},
        {"os.args", "rt_os_args", {}, Type::listOf(S)},
        {"os.exit", "rt_os_exit", {I}, Type::simple(TypeKind::Void)},
        {"os.env", "rt_os_env", {S}, S},
        {"os.name", "rt_os_name", {}, S},
        {"os.err", "rt_os_err", {S}, Type::simple(TypeKind::Void)},
        {"os.cwd", "rt_os_cwd", {}, S},
        {"os.writeStdout", "rt_os_write_stdout", {S}, Type::simple(TypeKind::Void)},
        {"os.readStdin", "rt_os_read_stdin", {I}, S},
        {"os.run", "rt_os_run", {Type::listOf(S)}, I},
        {"os.capture", "rt_os_capture", {Type::listOf(S)}, S},
        {"bit.and", "rt_bit_and", {I, I}, I},
        {"bit.or", "rt_bit_or", {I, I}, I},
        {"bit.xor", "rt_bit_xor", {I, I}, I},
        {"bit.not", "rt_bit_not", {I}, I},
        {"bit.shl", "rt_bit_shl", {I, I}, I},
        {"bit.shr", "rt_bit_shr", {I, I}, I},
        {"bit.ushr", "rt_bit_ushr", {I, I}, I},
        {"gc.collect", "rt_gc_collect", {}, Type::simple(TypeKind::Void)},
        {"gc.liveBytes", "rt_gc_live_bytes", {}, I},
        {"gc.heapUsed", "rt_gc_heap_used", {}, I},
        {"gc.collections", "rt_gc_collections", {}, I},
        {"gc.allocations", "rt_gc_allocations", {}, I},
        {"gui.window", "rt_gui_window", {S, I, I}, Type::simple(TypeKind::Void)},
        {"gui.label", "rt_gui_label", {S, I, I, I, I}, I},
        {"gui.button", "rt_gui_button", {S, I, I, I, I}, I},
        {"gui.input", "rt_gui_input", {S, I, I, I, I}, I},
        {"gui.checkbox", "rt_gui_checkbox", {S, I, I, I, I}, I},
        {"gui.list", "rt_gui_list", {I, I, I, I}, I},
        {"gui.listAdd", "rt_gui_list_add", {I, S}, Type::simple(TypeKind::Void)},
        {"gui.listClear", "rt_gui_list_clear", {I}, Type::simple(TypeKind::Void)},
        {"gui.selected", "rt_gui_selected", {I}, I},
        {"gui.setText", "rt_gui_set_text", {I, S}, Type::simple(TypeKind::Void)},
        {"gui.text", "rt_gui_text", {I}, S},
        {"gui.setChecked", "rt_gui_set_checked", {I, B}, Type::simple(TypeKind::Void)},
        {"gui.checked", "rt_gui_checked", {I}, B},
        {"gui.poll", "rt_gui_poll", {}, B},
        {"gui.clicked", "rt_gui_clicked", {I}, B},
        {"gui.changed", "rt_gui_changed", {I}, B},
        {"gui.close", "rt_gui_close", {}, Type::simple(TypeKind::Void)},
        {"gui.width", "rt_gui_width", {}, I},
        {"gui.height", "rt_gui_height", {}, I},
        {"gui.row", "rt_gui_row", {I, I, I, I}, I},
        {"gui.col", "rt_gui_col", {I, I, I, I}, I},
        {"gui.add", "rt_gui_add", {I, I}, Type::simple(TypeKind::Void)},
        {"gui.x", "rt_gui_x", {I}, I},
        {"gui.y", "rt_gui_y", {I}, I},
        {"gui.w", "rt_gui_w", {I}, I},
        {"gui.h", "rt_gui_h", {I}, I},
        {"gui.setPos", "rt_gui_set_pos", {I, I, I}, Type::simple(TypeKind::Void)},
        {"gui.redraw", "rt_gui_redraw", {}, Type::simple(TypeKind::Void)},
        {"gui.loadImage", "rt_gui_load_image", {S}, I},
        {"gui.image", "rt_gui_image", {I, I, I, I, I}, I},
        {"gui.imageWidth", "rt_gui_image_width", {I}, I},
        {"gui.imageHeight", "rt_gui_image_height", {I}, I},
        {"gui.setImage", "rt_gui_set_image", {I, I}, Type::simple(TypeKind::Void)},
        {"gui.menu", "rt_gui_menu", {S}, I},
        {"gui.menuItem", "rt_gui_menu_item", {I, S}, I},
        {"gui.menuSeparator", "rt_gui_menu_separator", {I}, I},
        {"gui.menuClicked", "rt_gui_menu_clicked", {I}, B},
        {"gui.timer", "rt_gui_timer", {I}, I},
        {"gui.stopTimer", "rt_gui_stop_timer", {I}, Type::simple(TypeKind::Void)},
        {"gui.timerFired", "rt_gui_timer_fired", {I}, B},
        {"gui.canvas", "rt_gui_canvas", {I, I, I, I}, I},
        {"gui.canvasClear", "rt_gui_canvas_clear", {I, I}, Type::simple(TypeKind::Void)},
        {"gui.canvasRect", "rt_gui_canvas_rect", {I, I, I, I, I, I}, Type::simple(TypeKind::Void)},
        {"gui.canvasCircle", "rt_gui_canvas_circle", {I, I, I, I, I}, Type::simple(TypeKind::Void)},
        {"gui.canvasLine", "rt_gui_canvas_line", {I, I, I, I, I, I}, Type::simple(TypeKind::Void)},
        {"gui.canvasPixel", "rt_gui_canvas_pixel", {I, I, I, I}, Type::simple(TypeKind::Void)},
        {"gui.canvasPixelAt", "rt_gui_canvas_pixel_at", {I, I, I}, I},
        {"gui.canvasText", "rt_gui_canvas_text", {I, I, I, S, I}, Type::simple(TypeKind::Void)},
        {"gui.mouseX", "rt_gui_mouse_x", {}, I},
        {"gui.mouseY", "rt_gui_mouse_y", {}, I},
        {"gui.mouseDown", "rt_gui_mouse_down", {}, B},
        {"gui.key", "rt_gui_key", {}, I},
        {"gui.keyPressed", "rt_gui_key_pressed", {}, B},
        {"gui.keyHeld", "rt_gui_key_held", {I}, B},
        {"gui.imagePixelAt", "rt_gui_image_pixel_at", {I, I, I}, I},
        {"thread.join", "rt_thread_join", {I}, I},
        {"thread.detach", "rt_thread_detach", {I},
         Type::simple(TypeKind::Void)},
        {"thread.sleep", "rt_thread_sleep", {I},
         Type::simple(TypeKind::Void)},
        {"thread.yield", "rt_thread_yield", {},
         Type::simple(TypeKind::Void)},
        {"thread.id", "rt_thread_id", {}, I},
        {"thread.mutex", "rt_thread_mutex", {}, I},
        {"thread.lock", "rt_thread_lock", {I},
         Type::simple(TypeKind::Void)},
        {"thread.unlock", "rt_thread_unlock", {I},
         Type::simple(TypeKind::Void)},
        {"thread.channel", "rt_thread_channel", {I}, I},
        {"thread.send", "rt_thread_send", {I, I},
         Type::simple(TypeKind::Void)},
        {"thread.recv", "rt_thread_recv", {I}, I},
        {"thread.close", "rt_thread_close", {I},
         Type::simple(TypeKind::Void)},
        {"server.listen", "rt_server_listen", {I}, I},
        {"server.listen6", "rt_server_listen6", {I}, I},
        {"server.listenTls", "rt_server_listen_tls", {I, S, S}, I},
        {"server.listenTls6", "rt_server_listen_tls6", {I, S, S}, I},
        {"server.accept", "rt_server_accept", {I}, I},
        {"server.next", "rt_server_next", {I}, B},
        {"server.method", "rt_server_method", {I}, S},
        {"server.path", "rt_server_path", {I}, S},
        {"server.body", "rt_server_body", {I}, S},
        {"server.header", "rt_server_header", {I, S}, S},
        {"server.respond", "rt_server_respond", {I, I, S, S},
         Type::simple(TypeKind::Void)},
        {"server.closeClient", "rt_server_close_client", {I},
         Type::simple(TypeKind::Void)},
        {"server.close", "rt_server_close", {I},
         Type::simple(TypeKind::Void)},
        {"crypto.sha256", "rt_crypto_sha256", {S}, S},
        {"crypto.sha256Bytes", "rt_crypto_sha256_bytes", {Type::listOf(I)}, Type::listOf(I)},
        {"crypto.hmac", "rt_crypto_hmac", {S, S}, S},
        {"crypto.randomBytes", "rt_crypto_random_bytes", {I}, Type::listOf(I)},
        {"crypto.hexEncode", "rt_crypto_hex_encode", {Type::listOf(I)}, S},
        {"crypto.hexDecode", "rt_crypto_hex_decode", {S}, Type::listOf(I)},
        {"crypto.base64Encode", "rt_crypto_base64_encode", {S}, S},
        {"crypto.base64Decode", "rt_crypto_base64_decode", {S}, S},
        {"crypto.base64EncodeBytes", "rt_crypto_base64_encode_bytes", {Type::listOf(I)}, S},
        {"crypto.base64DecodeBytes", "rt_crypto_base64_decode_bytes", {S}, Type::listOf(I)},
        {"db.open", "rt_db_open", {S}, I},
        {"db.put", "rt_db_put", {I, S, S, S}, B},
        {"db.get", "rt_db_get", {I, S, S}, S},
        {"db.has", "rt_db_has", {I, S, S}, B},
        {"db.delete", "rt_db_delete", {I, S, S}, B},
        {"db.keys", "rt_db_keys", {I, S}, Type::listOf(S)},
        {"db.count", "rt_db_count", {I, S}, I},
        {"db.tables", "rt_db_tables", {I}, Type::listOf(S)},
        {"db.close", "rt_db_close", {I}, Type::simple(TypeKind::Void)},
        {"regex.match", "rt_regex_match", {S, S}, B},
        {"regex.find", "rt_regex_find", {S, S}, S},
        {"regex.findAll", "rt_regex_find_all", {S, S}, Type::listOf(S)},
        {"regex.replace", "rt_regex_replace", {S, S, S}, S},
        {"regex.split", "rt_regex_split", {S, S}, Type::listOf(S)},
        {"zip.write", "rt_zip_write", {S, Type::listOf(S), Type::listOf(S)}, B},
        {"zip.list", "rt_zip_list", {S}, Type::listOf(S)},
        {"zip.read", "rt_zip_read", {S, S}, S},
        {"zip.has", "rt_zip_has", {S, S}, B},
        {"csv.parse", "rt_csv_parse", {S}, Type::listOf(Type::listOf(S))},
        {"csv.write", "rt_csv_write", {Type::listOf(Type::listOf(S))}, S},
        {"csv.parseLine", "rt_csv_parse_line", {S}, Type::listOf(S)},
        {"csv.writeLine", "rt_csv_write_line", {Type::listOf(S)}, S},
        {"audio.beep", "rt_audio_beep", {I, I}, B},
        {"audio.playWav", "rt_audio_play_wav", {S}, B},
        {"notify.show", "rt_notify_show", {S, S}, B},
        {"game.clamp", "rt_game_clamp", {F, F, F}, F},
        {"game.lerp", "rt_game_lerp", {F, F, F}, F},
        {"game.distance", "rt_game_distance", {F, F, F, F}, F},
        {"game.rectHit", "rt_game_rect_hit", {F, F, F, F, F, F, F, F}, B},
        {"game.circleHit", "rt_game_circle_hit", {F, F, F, F, F, F}, B},
        {"ffi.load", "rt_ffi_load", {S}, I},
        {"ffi.close", "rt_ffi_close", {I}, B},
        {"ffi.has", "rt_ffi_has", {I, S}, B},
        {"ffi.callInt", "rt_ffi_call_int", {I, S, Type::listOf(I)}, I},
        {"ffi.callVoid", "rt_ffi_call_void", {I, S, Type::listOf(I)}, B},
        {"ffi.callStr", "rt_ffi_call_str", {I, S, Type::listOf(I)}, S},
        {"ffi.callFloat", "rt_ffi_call_float", {I, S, Type::listOf(F)}, F},
        {"ffi.cstr", "rt_ffi_cstr", {S}, I},
        {"ffi.freeCstr", "rt_ffi_free_cstr", {I}, B},
        {"ffi.readCstr", "rt_ffi_read_cstr", {I}, S},
        {"gc.unpin", "rt_gc_unpin", {I}, B},
        {"socket.connect", "rt_socket_connect", {S, I}, I},
        {"socket.listen", "rt_socket_listen", {I}, I},
        {"socket.accept", "rt_socket_accept", {I}, I},
        {"socket.send", "rt_socket_send", {I, S}, I},
        {"socket.recv", "rt_socket_recv", {I, I}, S},
        {"socket.udpBind", "rt_socket_udp_bind", {I}, I},
        {"socket.sendTo", "rt_socket_send_to", {I, S, I, S}, I},
        {"socket.recvFrom", "rt_socket_recv_from", {I, I}, S},
        {"socket.fromHost", "rt_socket_from_host", {I}, S},
        {"socket.fromPort", "rt_socket_from_port", {I}, I},
        {"socket.localPort", "rt_socket_local_port", {I}, I},
        {"socket.setTimeout", "rt_socket_set_timeout", {I, I}, B},
        {"socket.close", "rt_socket_close", {I}, B},
        {"stream.openRead", "rt_stream_open_read", {S}, I},
        {"stream.openWrite", "rt_stream_open_write", {S}, I},
        {"stream.openAppend", "rt_stream_open_append", {S}, I},
        {"stream.readLine", "rt_stream_read_line", {I}, S},
        {"stream.readBytes", "rt_stream_read_bytes", {I, I}, Type::listOf(I)},
        {"stream.write", "rt_stream_write", {I, S}, B},
        {"stream.writeBytes", "rt_stream_write_bytes", {I, Type::listOf(I)}, B},
        {"stream.writeLine", "rt_stream_write_line", {I, S}, B},
        {"stream.flush", "rt_stream_flush", {I}, B},
        {"stream.eof", "rt_stream_eof", {I}, B},
        {"stream.close", "rt_stream_close", {I}, B},
        {"big.fromInt", "rt_big_from_int", {I}, S},
        {"big.add", "rt_big_add", {S, S}, S},
        {"big.sub", "rt_big_sub", {S, S}, S},
        {"big.mul", "rt_big_mul", {S, S}, S},
        {"big.div", "rt_big_div", {S, S}, S},
        {"big.mod", "rt_big_mod", {S, S}, S},
        {"big.cmp", "rt_big_cmp", {S, S}, I},
        {"big.pow", "rt_big_pow", {S, I}, S},
        {"dec.add", "rt_dec_add", {S, S}, S},
        {"dec.sub", "rt_dec_sub", {S, S}, S},
        {"dec.mul", "rt_dec_mul", {S, S}, S},
        {"dec.div", "rt_dec_div", {S, S, I}, S},
        {"dec.round", "rt_dec_round", {S, I}, S},
        {"dec.cmp", "rt_dec_cmp", {S, S}, I},
        {"math.gcd", "rt_math_gcd", {I, I}, I},
        {"math.lcm", "rt_math_lcm", {I, I}, I},
        {"math.sum", "rt_math_sum", {Type::listOf(F)}, F},
        {"math.mean", "rt_math_mean", {Type::listOf(F)}, F},
        {"math.median", "rt_math_median", {Type::listOf(F)}, F},
        {"math.variance", "rt_math_variance", {Type::listOf(F)}, F},
        {"math.stddev", "rt_math_stddev", {Type::listOf(F)}, F},
        {"math.minOf", "rt_math_min_of", {Type::listOf(F)}, F},
        {"math.maxOf", "rt_math_max_of", {Type::listOf(F)}, F},
        {"math.fixed", "rt_math_fixed", {F, I}, S},
        {"math.grouped", "rt_math_grouped", {I}, S},
        {"str.padLeft", "rt_str_pad_left", {S, I, S}, S},
        {"str.padRight", "rt_str_pad_right", {S, I, S}, S},
        {"str.center", "rt_str_center", {S, I, S}, S},
        {"str.graphemes", "rt_str_graphemes", {S}, Type::listOf(S)},
        {"str.graphemeLen", "rt_str_grapheme_len", {S}, I},
        {"str.graphemeSlice", "rt_str_grapheme_slice", {S, I, I}, S},
    };
    for (auto& row : table) {
      if (key == row.key) {
        genRuntimeCall(row.fn, e->args, row.params, row.ret);
        return;
      }
    }
    internalError("unmapped module call " + key);
  }

  // ---------------------------------------------------------- statements

  // Allocate a record block of sizeBytes (noscanFlag is 8 for
  // all-scalar fields, else 0); result in rax, clobbers rcx/rdx.
  // The GC fast path (exact size-class pop, or bounded bump) is
  // inlined against the runtime globals, mirroring rt_alloc2 in
  // runtime-born/core.born -- keep the conditions in sync. Record
  // literals are the hottest allocation site in Born programs and
  // the call layer cost more than the allocation itself. Anything
  // else (collection due, large record, heap bound hit, runtime
  // not initialized, emit-runtime mode) falls back to rt_alloc2
  // before any accounting, so the paths cannot double-count.
  // Generated code zeroes every field after this returns.
  void genRecordAlloc(size_t sizeBytes, int noscanFlag) {
    size_t need = (sizeBytes + 31) & ~(size_t)15;
    if (need < 32) need = 32;
    // The inlined fast path mutates the free lists / bump pointer
    // without the allocator lock, so it is disabled in programs
    // that import thread (rt_alloc2 then takes the locked path
    // once threads exist). Single-threaded programs keep it.
    if (emitRuntime || need > 512 || prog.imports.count("thread")) {
      a.movRegImm64(RAX, (uint64_t)sizeBytes);
      push(RAX);
      a.movRegImm64(RAX, (uint64_t)noscanFlag);
      push(RAX);
      callRuntime("rt_alloc2", {false, false}, false);
      return;
    }
    int cls = (int)(need / 16) - 2;
    std::string slow = newLabel("alloc_slow");
    std::string bump = newLabel("alloc_bump");
    std::string bumpOk = newLabel("alloc_bump_ok");
    std::string popped = newLabel("alloc_popped");
    std::string common = newLabel("alloc_common");
    std::string done = newLabel("alloc_done");
    a.loadRipRuntime(RAX, "gGcBytesSince");
    a.leaRegDisp(RCX, RAX, (int32_t)need);
    a.cmpRegRipRuntime(RCX, "gGcThreshold");
    a.jcc(0xF, slow);  // bytesSince + need > threshold: collect first
    a.loadRipRuntime(RAX, "gGcMeta");
    a.testRegReg(RAX, RAX);
    a.jcc(0x4, slow);
    a.load(RDX, RAX, cls * 8);  // exact-class free-list head
    a.testRegReg(RDX, RDX);
    a.jcc(0x4, bump);
    a.load(RCX, RDX, 8);  // next free block
    a.store(RAX, cls * 8, RCX);
    a.testRegReg(RCX, RCX);
    a.jcc(0x5, popped);
    a.load(RCX, RAX, 1024);  // nonempty-class bitmap (cls <= 30)
    a.andRegImm(RCX, (int32_t)~(1u << cls));
    a.store(RAX, 1024, RCX);
    a.label(popped);
    a.aluRipImmRuntime(5, "gGcFreeBytes", (int32_t)need);
    a.jmpLabel(common);
    a.label(bump);
    a.loadRipRuntime(RDX, "gHeap");
    a.loadRipRuntime(RCX, "gHeapEnd");
    a.leaRegDisp(RAX, RDX, (int32_t)need);
    a.cmpRegReg(RAX, RCX);
    a.jcc(0x7, slow);  // bump space exhausted (unsigned above)
    a.movRegReg(RAX, RDX);
    a.subRegReg(RAX, RCX);
    a.loadRipRuntime(RCX, "gHeapSize");
    a.addRegReg(RAX, RCX);  // heapUsed = heap - (heapEnd - heapSize)
    a.cmpRegImm(RAX, 8388608);
    a.jcc(0xE, bumpOk);  // heapUsed <= 8 MiB
    a.loadRipRuntime(RCX, "gGcLiveBytes");
    a.shlRegImm(RCX, 1);
    a.cmpRegReg(RAX, RCX);
    a.jcc(0xF, slow);  // heapUsed > 2x live: reuse free space first
    a.label(bumpOk);
    a.leaRegDisp(RAX, RDX, (int32_t)need);
    a.storeRipRuntime("gHeap", RAX);
    a.label(common);
    a.aluRipImmRuntime(0, "gGcBytesSince", (int32_t)need);
    a.aluRipImmRuntime(0, "gGcAllocations", 1);
    a.loadRipRuntime(RCX, "gGcAllocFlags");
    a.aluRegImm(1, RCX, (int32_t)(need | (size_t)noscanFlag));
    a.store(RDX, 0, RCX);  // header: size | noscan | epoch bit
    a.leaRegDisp(RAX, RDX, 16);
    a.jmpLabel(done);
    a.label(slow);
    a.movRegImm64(RAX, (uint64_t)sizeBytes);
    push(RAX);
    a.movRegImm64(RAX, (uint64_t)noscanFlag);
    push(RAX);
    callRuntime("rt_alloc2", {false, false}, false);
    for (auto& kv : magicRegs) a.movRegImm64(kv.second, kv.first);
    a.label(done);
  }

  void genDefaultValue(const Type& t) {
    switch (t.kind) {
      case TypeKind::Str:
        a.leaRip(RAX, stringLiteral(""));
        break;
      case TypeKind::List: {
        a.movRegImm64(RAX, 4);
        push(RAX);
        bool scalarElem = t.elem &&
            (t.elem->kind == TypeKind::Int ||
             t.elem->kind == TypeKind::Float ||
             t.elem->kind == TypeKind::Bool);
        callRuntime(scalarElem ? "rt_list_new_noscan" : "rt_list_new",
                    {false}, false);
        break;
      }
      case TypeKind::Map:
        callRuntime("rt_map_new", {}, false);
        break;
      case TypeKind::Record: {
        const RecordDecl& rec = prog.records[t.record];
        bool scalarRec = true;
        for (auto& f : rec.fields)
          if (f.second.kind != TypeKind::Int &&
              f.second.kind != TypeKind::Float &&
              f.second.kind != TypeKind::Bool)
            scalarRec = false;
        genRecordAlloc(rec.fields.size() * 8, scalarRec ? 8 : 0);
        for (size_t i = 0; i < rec.fields.size(); i++)
          a.storeImm(RAX, (int32_t)i * 8, 0);
        break;
      }
      default:
        a.movRegImm64(RAX, 0);
        break;
    }
  }

  // Apply compound operator: rax = old, rcx = rhs -> rax = result.
  void genCompoundOp(const std::string& op, const Type& targetType,
                     const Type& rhsType) {
    if (targetType.kind == TypeKind::Str) {  // += concatenation
      push(RAX); push(RCX);
      callRuntime("rt_str_concat", {false, false}, false);
      return;
    }
    if (targetType.kind == TypeKind::Float) {
      a.movqXmmReg(0, RAX);
      if (rhsType.kind == TypeKind::Int) a.cvtsi2sd(1, RCX);
      else a.movqXmmReg(1, RCX);
      if (op == "/") {
        std::string ok = newLabel("div_ok");
        if (rhsType.kind == TypeKind::Float) {
          // rcx holds float bits; -0.0 must raise like +0.0, so
          // test the bits with the sign dropped (in rdx, keeping
          // rax and the xmm registers intact).
          a.movRegReg(RDX, RCX);
          a.shlRegImm(RDX, 1);
          a.testRegReg(RDX, RDX);
        } else {
          a.testRegReg(RCX, RCX);  // rcx holds an int
        }
        a.jcc(0x5, ok);
        genRuntimeError("division by zero");
        a.label(ok);
      }
      int opcode = op == "+" ? 0x58 : op == "-" ? 0x5C : op == "*" ? 0x59 : 0x5E;
      a.sseOp(opcode, 0, 1);
      a.movqRegXmm(RAX, 0);
      return;
    }
    if (op == "+") a.addRegReg(RAX, RCX);
    else if (op == "-") a.subRegReg(RAX, RCX);
    else if (op == "*") a.imulRegReg(RAX, RCX);
    else if (op == "/") {
      std::string ok = newLabel("div_ok");
      a.testRegReg(RCX, RCX);
      a.jcc(0x5, ok);
      genRuntimeError("division by zero");
      a.label(ok);
      genIdivMod(op);  // INT64_MIN / -1 wraps instead of SIGFPE
    }
  }

  static bool blockTerminates(const std::vector<StmtPtr>& body) {
    if (body.empty()) return false;
    const StmtPtr& last = body.back();
    if (last->kind == Stmt::Ret || last->kind == Stmt::Break ||
        last->kind == Stmt::Continue || last->kind == Stmt::Fail)
      return true;
    if (last->kind == Stmt::Try)
      return blockTerminates(last->body) && blockTerminates(last->elseBody);
    if (last->kind == Stmt::If && last->hasElse) {
      if (!blockTerminates(last->body) || !blockTerminates(last->elseBody))
        return false;
      for (auto& ei : last->elseIfs)
        if (!blockTerminates(ei.second)) return false;
      return true;
    }
    return false;
  }


  // Loop-invariant div/mod magic constants: in a call-free loop
  // body, materialize each magic once into r10/r11 (caller-saved
  // registers codegen otherwise leaves alone) instead of a 10-byte
  // movabs per iteration. Returns the previous map to restore.
  static void scanMagicExpr(const ExprPtr& e, bool& callFree,
                            std::vector<uint64_t>& magics) {
    if (!e) return;
    if ((e->kind == Expr::Call && e->text != "push") ||
        (e->kind == Expr::ModuleCall && e->text != "raw") ||
        e->kind == Expr::Ask ||
        e->kind == Expr::ListLit || e->kind == Expr::RecordLit ||
        (e->kind == Expr::Index && e->args[0]->type.kind == TypeKind::Map) ||
        (e->kind == Expr::Binary && e->type.kind == TypeKind::Str))
      callFree = false;
    if (e->kind == Expr::Binary && (e->text == "/" || e->text == "%") &&
        e->args[0]->type.kind == TypeKind::Int &&
        e->args[1]->kind == Expr::IntLit) {
      int64_t d = e->args[1]->intVal;
      uint64_t ad = d < 0 ? (uint64_t)(-(d + 1)) + 1 : (uint64_t)d;
      if (ad > 1 && (ad & (ad - 1)) != 0 && ad != (1ULL << 63)) {
        int l = 63 - __builtin_clzll(ad);
        unsigned __int128 num = (unsigned __int128)1 << (64 + l);
        uint64_t magic =
            (uint64_t)((num + ad - 1) / ad - ((unsigned __int128)1 << 64));
        if (std::find(magics.begin(), magics.end(), magic) == magics.end())
          magics.push_back(magic);
      }
    }
    for (auto& a : e->args) scanMagicExpr(a, callFree, magics);
    for (auto& f : e->fields) scanMagicExpr(f.second, callFree, magics);
  }
  static void scanMagicStmt(const StmtPtr& s, bool& callFree,
                            std::vector<uint64_t>& magics) {
    if (s->kind == Stmt::Out || s->kind == Stmt::Try ||
        s->kind == Stmt::Fail)
      callFree = false;
    scanMagicExpr(s->expr, callFree, magics);
    scanMagicExpr(s->expr2, callFree, magics);
    scanMagicExpr(s->target, callFree, magics);
    for (auto& b : s->body) scanMagicStmt(b, callFree, magics);
    for (auto& ei : s->elseIfs) {
      scanMagicExpr(ei.first, callFree, magics);
      for (auto& b : ei.second) scanMagicStmt(b, callFree, magics);
    }
    for (auto& b : s->elseBody) scanMagicStmt(b, callFree, magics);
  }
  std::map<uint64_t, int> enterLoopMagic(
      const std::vector<StmtPtr>& body, const ExprPtr& extra = nullptr) {
    std::map<uint64_t, int> saved = magicRegs;
    bool callFree = true;
    std::vector<uint64_t> magics;
    scanMagicExpr(extra, callFree, magics);
    for (auto& st : body) scanMagicStmt(st, callFree, magics);
    if (!callFree) return saved;
    std::set<int> used;
    for (auto& kv : magicRegs) used.insert(kv.second);
    for (uint64_t magic : magics) {
      if (magicRegs.count(magic)) continue;
      for (int reg : {10, 11}) {
        if (!used.count(reg)) {
          a.movRegImm64(reg, magic);
          magicRegs[magic] = reg;
          used.insert(reg);
          break;
        }
      }
    }
    return saved;
  }


  // Small loop bodies without control flow that would break
  // duplication can be unrolled by 4 (peel-remainder).
  static bool canUnrollBody(const std::vector<StmtPtr>& body,
                            const Symbol* loopVar) {
    int nodes = 0;
    std::function<bool(const std::vector<StmtPtr>&)> scan =
        [&](const std::vector<StmtPtr>& b) {
          for (auto& st : b) {
            if (++nodes > 40) return false;
            if (st->expr) nodes += Optimizer::nodeCount(st->expr, 40);
            if (nodes > 60) return false;
            if (st->kind == Stmt::Ret || st->kind == Stmt::Try ||
                st->kind == Stmt::Fail || st->kind == Stmt::Break ||
                st->kind == Stmt::Continue)
              return false;
            if (st->target && st->target->kind == Expr::Ident &&
                st->target->symbol.get() == loopVar)
              return false;
            if (st->kind == Stmt::While || st->kind == Stmt::ForRange ||
                st->kind == Stmt::ForList)
              return false;  // unrolling around a loop only bloats
            if (!scan(st->body)) return false;
            for (auto& ei : st->elseIfs)
              if (!scan(ei.second)) return false;
            if (!scan(st->elseBody)) return false;
          }
          return true;
        };
    return scan(body);
  }


  // Evaluate e straight into a chosen register when the shape
  // allows (conditional branches, simple arithmetic, leaves);
  // otherwise evaluate into rax and move. Saves the extra move
  // after conditional expressions in assignments.

  // Cond((e % 2^k) == 0, e / 2^k, else): in the taken branch e is
  // known divisible, so the division is a bare arithmetic shift
  // (no bias correction). e must be pure and identical in both
  // places (structural key match; CSE temps make this common
  // after inlining). Returns true when emitted.
  bool tryCondDiv(const ExprPtr& e, int targetReg) {
    ExprPtr cond = e->args[0];
    if (cond->kind != Expr::Binary || cond->text != "==") return false;
    ExprPtr mod = cond->args[0];
    if (mod->kind != Expr::Binary || mod->text != "%") return false;
    if (cond->args[1]->kind != Expr::IntLit ||
        cond->args[1]->intVal != 0) return false;
    if (mod->args[1]->kind != Expr::IntLit) return false;
    int64_t d = mod->args[1]->intVal;
    if (d < 2 || d > 0x80000000LL || (d & (d - 1)) != 0) return false;
    int shift = 0;
    while ((1LL << shift) < d) shift++;
    ExprPtr thenE = e->args[1];
    if (thenE->kind != Expr::Binary || thenE->text != "/") return false;
    if (thenE->args[1]->kind != Expr::IntLit ||
        thenE->args[1]->intVal != d) return false;
    if (Optimizer::exprKey(thenE->args[0]) !=
        Optimizer::exprKey(mod->args[0])) return false;
    if (!Optimizer::isPureSimple(mod->args[0])) return false;
    std::string elseLabel = newLabel("cond_else");
    std::string doneLabel = newLabel("cond_done");
    genJumpIfFalse(cond, elseLabel);
    genExpr(mod->args[0]);
    a.sarRegImm(RAX, shift);
    if (targetReg >= 0 && targetReg != RAX) a.movRegReg(targetReg, RAX);
    a.jmpLabel(doneLabel);
    a.label(elseLabel);
    if (targetReg >= 0) genExprToReg(e->args[2], targetReg);
    else genExpr(e->args[2]);
    a.label(doneLabel);
    return true;
  }

  void genExprToReg(const ExprPtr& e, int reg) {
    if (e->kind == Expr::Cond && tryCondDiv(e, reg)) return;
    if (e->kind == Expr::Cond) {
      std::string elseLabel = newLabel("cond_else");
      std::string doneLabel = newLabel("cond_done");
      genJumpIfFalse(e->args[0], elseLabel);
      genExprToReg(e->args[1], reg);
      a.jmpLabel(doneLabel);
      a.label(elseLabel);
      genExprToReg(e->args[2], reg);
      a.label(doneLabel);
      return;
    }
    if (isSimpleInt(e) || isSimpleLeaf(e)) {
      genSimpleTo(reg, RCX, e);
      return;
    }
    genExpr(e);
    if (reg != RAX) a.movRegReg(reg, RAX);
  }

  void genStmt(StmtPtr s) {
    // Pure-call CSE scope is one statement's own expressions:
    // assign cache entries to duplicated pure calls and clear
    // their flags, so every execution of the statement starts
    // with an empty cache.
    std::map<std::string, int> counts;
    std::vector<std::string> order;
    if (s->kind != Stmt::While && s->kind != Stmt::ForRange &&
        s->kind != Stmt::ForList) {
      if (s->expr) collectCacheable(s->expr, counts, order);
      if (s->expr2) collectCacheable(s->expr2, counts, order);
    }
    std::map<std::string, int> savedCache = callCache;
    callCache.clear();
    int entry = 0;
    for (auto& key : order) {
      if (counts[key] >= 2 && entry < currentFrame.cacheCount) {
        callCache[key] = entry;
        a.storeImm(RBP, cacheDisp(entry, 1), 0);
        entry++;
      }
    }
    genStmtInner(s);
    callCache = savedCache;
  }
  void genStmtInner(StmtPtr s) {
    switch (s->kind) {
      case Stmt::VarDecl: {
        if (s->expr && s->symbol->kind == Symbol::Local &&
            s->symbol->reg >= 0 &&
            typeEq(s->expr->type, s->symbol->type) &&
            (isSimpleInt(s->expr) || isSimpleLeaf(s->expr))) {
          genSimpleTo(s->symbol->reg, RCX, s->expr);
        } else if (s->expr) {
          genExpr(s->expr);
          genConvert(s->expr->type, s->symbol->type);
          storeSymbol(s->symbol);
        } else {
          genDefaultValue(s->symbol->type);
          storeSymbol(s->symbol);
        }
        break;
      }
      case Stmt::Assign: {
        ExprPtr t = s->target;
        if (t->kind == Expr::Ident) {
          if (t->symbol->kind == Symbol::Local && t->symbol->reg >= 0 &&
              typeEq(s->expr->type, t->type) &&
              (isSimpleInt(s->expr) || isSimpleLeaf(s->expr))) {
            genSimpleTo(t->symbol->reg, RCX, s->expr);
          } else if (t->symbol->kind == Symbol::Local &&
                     t->symbol->reg >= 0 &&
                     typeEq(s->expr->type, t->type) &&
                     s->expr->kind == Expr::Cond) {
            genExprToReg(s->expr, t->symbol->reg);
          } else {
            genExpr(s->expr);
            genConvert(s->expr->type, t->type);
            storeSymbol(t->symbol);
          }
        } else if (t->kind == Expr::Field) {
          genExpr(t->args[0]);
          push(RAX);
          genExpr(s->expr);
          genConvert(s->expr->type, t->type);
          pop(RCX);
          const RecordDecl& rec = prog.records[t->args[0]->type.record];
          a.store(RCX, rec.fieldIndex(t->text) * 8, RAX);
        } else if (t->kind == Expr::Index &&
                   t->args[0]->type.kind == TypeKind::Map) {
          genExpr(t->args[0]); push(RAX);
          genExpr(t->args[1]); push(RAX);
          genExpr(s->expr);
          genConvert(s->expr->type, t->type);
          push(RAX);
          callRuntime("rt_map_set", {false, false, false}, false);
        } else if (t->kind == Expr::Index) {
          genExpr(t->args[0]); push(RAX);
          genExpr(t->args[1]); push(RAX);
          genExpr(s->expr);
          genConvert(s->expr->type, t->type);
          a.movRegReg(RDX, RAX);   // value
          pop(RAX);                // index
          pop(RCX);                // list
          std::string ok = newLabel("idx_ok");
          a.rex(true, RAX, 0, RCX); a.byte(0x3B); a.modrm(0, RAX, RCX);
          a.jcc(0x2, ok);
          genRuntimeError("list index out of bounds");
          a.label(ok);
          a.load(RCX, RCX, 16);
          a.storeSIB(RCX, RAX, RDX);
        }
        break;
      }
      case Stmt::CompoundAssign: {
        ExprPtr t = s->target;
        if (t->kind == Expr::Ident) {
          // Fast path: local register op= immediate / register.
          auto sym = t->symbol;
          if (sym->kind == Symbol::Local && sym->reg >= 0 &&
              t->type.kind == TypeKind::Int) {
            if (s->expr->kind == Expr::IntLit) {
              int64_t v = s->expr->intVal;
              if (v >= -2147483648LL && v <= 2147483647LL &&
                  s->op != "/") {
                genImmOp(sym->reg, s->op, v);
                break;
              }
            }
            if (s->expr->kind == Expr::Ident && s->expr->symbol &&
                s->expr->symbol->kind == Symbol::Local &&
                s->expr->symbol->reg >= 0 &&
                s->expr->type.kind == TypeKind::Int) {
              int src = s->expr->symbol->reg;
              if (s->op == "+") a.addRegReg(sym->reg, src);
              else if (s->op == "-") a.subRegReg(sym->reg, src);
              else if (s->op == "*") a.imulRegReg(sym->reg, src);
              else goto general;
              break;
            }
            if (isSimpleInt(s->expr) && s->op != "/") {
              genSimpleTo(RCX, RDX, s->expr);
              if (s->op == "+") a.addRegReg(sym->reg, RCX);
              else if (s->op == "-") a.subRegReg(sym->reg, RCX);
              else if (s->op == "*") a.imulRegReg(sym->reg, RCX);
              break;
            }
          }
        general:
          if (t->symbol->kind == Symbol::Local && t->symbol->reg >= 0 &&
              t->type.kind == TypeKind::Int &&
              s->expr->type.kind == TypeKind::Int &&
              (s->op == "+" || s->op == "-" || s->op == "*")) {
            // The target register survives the right side (calls
            // preserve callee-saved registers, and nothing in an
            // expression can assign a caller local), so apply the
            // operation straight into it.
            genExpr(s->expr);
            if (s->op == "+") a.addRegReg(t->symbol->reg, RAX);
            else if (s->op == "-") a.subRegReg(t->symbol->reg, RAX);
            else a.imulRegReg(t->symbol->reg, RAX);
            break;
          }
          genExpr(s->expr);
          a.movRegReg(RCX, RAX);
          loadSymbol(t->symbol);
          genCompoundOp(s->op, t->type, s->expr->type);
          storeSymbol(t->symbol);
        } else if (t->kind == Expr::Field) {
          genExpr(t->args[0]);
          push(RAX);
          genExpr(s->expr);
          a.movRegReg(RCX, RAX);
          a.loadRsp(RAX, 0);
          const RecordDecl& rec = prog.records[t->args[0]->type.record];
          int off = rec.fieldIndex(t->text) * 8;
          a.load(RAX, RAX, off);
          genCompoundOp(s->op, t->type, s->expr->type);
          pop(RCX);
          a.store(RCX, off, RAX);
        } else if (t->kind == Expr::Index &&
                   t->args[0]->type.kind == TypeKind::Map) {
          genExpr(t->args[0]); push(RAX);       // map
          genExpr(t->args[1]); push(RAX);       // key
          a.loadRsp(RAX, 8); push(RAX);
          a.loadRsp(RAX, 8); push(RAX);
          callRuntime("rt_map_get", {false, false}, false);  // old
          push(RAX);
          genExpr(s->expr);
          a.movRegReg(RCX, RAX);                // rhs
          pop(RAX);                             // old
          genCompoundOp(s->op, t->type, s->expr->type);
          push(RAX);                            // new value
          callRuntime("rt_map_set", {false, false, false}, false);
        } else if (t->kind == Expr::Index) {
          genExpr(t->args[0]); push(RAX);
          genExpr(t->args[1]); push(RAX);
          genExpr(s->expr);
          a.movRegReg(RDX, RAX);   // rhs
          a.loadRsp(RAX, 0);       // index
          a.loadRsp(RCX, 8);       // list
          std::string ok = newLabel("idx_ok");
          a.rex(true, RAX, 0, RCX); a.byte(0x3B); a.modrm(0, RAX, RCX);
          a.jcc(0x2, ok);
          genRuntimeError("list index out of bounds");
          a.label(ok);
          a.load(RCX, RCX, 16);    // elems
          push(RCX);               // save elems
          push(RAX);               // save index
          a.loadSIB(RAX, RCX, RAX);  // old value
          a.movRegReg(RCX, RDX);
          genCompoundOp(s->op, t->type, s->expr->type);
          pop(RDX);                // index into rdx
          pop(RCX);                // elems
          a.storeSIB(RCX, RDX, RAX);
          // Discard saved list/index pushes.
          a.addRegImm(RSP, 16);
          depth -= 2;
        }
        break;
      }
      case Stmt::Out: {
        if (!s->expr) {
          callRuntime("rt_out_nl", {}, false);
          break;
        }
        genExpr(s->expr);
        push(RAX);
        switch (s->expr->type.kind) {
          case TypeKind::Int: callRuntime("rt_out_int", {false}, false); break;
          case TypeKind::Float: callRuntime("rt_out_float", {true}, false); break;
          case TypeKind::Bool: callRuntime("rt_out_bool", {false}, false); break;
          case TypeKind::Str: callRuntime("rt_out_str", {false}, false); break;
          default: internalError("out of unsupported type");
        }
        break;
      }
      case Stmt::ExprStmt:
        genExpr(s->expr);
        break;
      case Stmt::If: {
        if (s->expr->kind == Expr::BoolLit) {
          if (s->expr->boolVal) {
            for (auto& st : s->body) genStmt(st);
          } else if (s->elseIfs.empty()) {
            if (s->hasElse)
              for (auto& st : s->elseBody) genStmt(st);
          } else {
            // Reuse the general path with a synthetic first test.
            std::string done = newLabel("if_done");
            for (auto& ei : s->elseIfs) {
              std::string next2 = newLabel("if_next");
              genJumpIfFalse(ei.first, next2);
              for (auto& st : ei.second) genStmt(st);
              if (!blockTerminates(ei.second)) a.jmpLabel(done);
              a.label(next2);
            }
            if (s->hasElse)
              for (auto& st : s->elseBody) genStmt(st);
            a.label(done);
          }
          break;
        }
        std::string done = newLabel("if_done");
        std::string next = newLabel("if_next");
        genJumpIfFalse(s->expr, next);
        for (auto& st : s->body) genStmt(st);
        if (!blockTerminates(s->body)) a.jmpLabel(done);
        a.label(next);
        for (auto& ei : s->elseIfs) {
          std::string next2 = newLabel("if_next");
          genJumpIfFalse(ei.first, next2);
          for (auto& st : ei.second) genStmt(st);
          if (!blockTerminates(ei.second)) a.jmpLabel(done);
          a.label(next2);
        }
        if (s->hasElse)
          for (auto& st : s->elseBody) genStmt(st);
        a.label(done);
        break;
      }
      case Stmt::While: {
        if (s->expr->kind == Expr::BoolLit && !s->expr->boolVal) break;
        auto savedMagic = enterLoopMagic(s->body, s->expr);
        std::string top = newLabel("while_top");
        std::string cond = newLabel("while_cond");
        std::string done = newLabel("while_done");
        if (!(s->expr->kind == Expr::BoolLit))
          genJumpIfFalse(s->expr, done);
        a.label(top);
        loopLabels.push_back({done, cond, tryDepth});
        for (auto& st : s->body) genStmt(st);
        loopLabels.pop_back();
        a.label(cond);
        if (s->expr->kind == Expr::BoolLit) a.jmpLabel(top);
        else genJumpIfTrue(s->expr, top);
        a.label(done);
        magicRegs = savedMagic;
        break;
      }
      case Stmt::ForRange: {
        if (s->symbol->reg >= 0 && isSimpleInt(s->expr))
          genSimpleTo(s->symbol->reg, RCX, s->expr);
        else { genExpr(s->expr); storeSymbol(s->symbol); }
        bool immEnd = s->symbol->reg >= 0 &&
                      s->expr2->kind == Expr::IntLit &&
                      s->expr2->intVal >= -2147483648LL &&
                      s->expr2->intVal <= 2147483647LL;
        if (!immEnd) {
          if (s->hidden->reg >= 0 && isSimpleInt(s->expr2))
            genSimpleTo(s->hidden->reg, RCX, s->expr2);
          else { genExpr(s->expr2); storeSymbol(s->hidden); }
        }
        std::string top = newLabel("for_top");
        std::string inc = newLabel("for_inc");
        std::string done = newLabel("for_done");
        auto emitCmp = [&]() {
          if (immEnd) {
            a.cmpRegImm(s->symbol->reg, (int32_t)s->expr2->intVal);
          } else if (s->symbol->reg >= 0 && s->hidden->reg >= 0) {
            a.cmpRegReg(s->symbol->reg, s->hidden->reg);
          } else {
            loadSymbol(s->symbol);
            if (s->hidden->reg >= 0) a.cmpRegReg(RAX, s->hidden->reg);
            else { a.movRegReg(RCX, RAX); loadSymbol(s->hidden); a.cmpRegReg(RCX, RAX); }
          }
        };
        auto savedMagic = enterLoopMagic(s->body);
        bool markedNonneg = false;
        if (s->expr->kind == Expr::IntLit && s->expr->intVal >= 0) {
          std::map<const Symbol*, int> reads;
          std::set<const Symbol*> writes;
          Optimizer::collectReadsWrites(s->body, reads, writes);
          if (!writes.count(s->symbol.get())) {
            nonnegVars.insert(s->symbol.get());
            markedNonneg = true;
          }
        }
        // Unroll small exclusive-range bodies by 4: loop overhead
        // drops and independent iterations can overlap in the CPU.
        // Excluded: break/continue/ret/try/fail at this loop level,
        // assignments to the loop variable, and large bodies (code
        // size). Nested loops keep their own break/continue.
        bool canUnroll = !s->inclusive && s->symbol->reg >= 0 &&
                         (immEnd || s->hidden->reg >= 0) &&
                         canUnrollBody(s->body, s->symbol.get());
        if (canUnroll) {
          // Peel (trip count & 3) iterations first; the main loop
          // then runs whole groups of 4 with a single compare.
          // Trip count is end-start in unsigned arithmetic, exact
          // for every non-empty signed range.
          std::string top4 = newLabel("for_top4");
          std::string peel = newLabel("for_peel");
          emitCmp();
          a.jcc(0xD, done);  // jge: empty range
          if (immEnd) {
            a.movRegImm64(RCX, s->expr2->intVal);
          } else {
            a.movRegReg(RCX, s->hidden->reg);
          }
          a.subRegReg(RCX, s->symbol->reg);
          a.andRegImm(RCX, 3);
          a.testRegReg(RCX, RCX);
          a.jcc(0x4, top4);  // je: nothing to peel
          a.label(peel);
          push(RCX);
          for (auto& st : s->body) genStmt(st);
          pop(RCX);
          a.addRegImm(s->symbol->reg, 1);
          a.addRegImm(RCX, -1);
          a.jcc(0x5, peel);  // jne
          a.label(top4);
          emitCmp();
          a.jcc(0x4, done);  // je: i == end, all groups done
          // Accumulator reassociation: a lone acc += inv + k*i over
          // a group of 4 collapses to acc += 4*inv + k*(4*i + 6),
          // one multiply-add instead of four dependent adds. Wrap
          // arithmetic makes the regrouping exact.
          bool reassoc = false;
          if (s->body.size() == 1 &&
              s->body[0]->kind == Stmt::CompoundAssign &&
              s->body[0]->op == "+" && s->body[0]->target &&
              s->body[0]->target->kind == Expr::Ident &&
              s->body[0]->target->symbol &&
              s->body[0]->target->symbol->kind == Symbol::Local &&
              s->body[0]->target->symbol->reg >= 0 &&
              s->body[0]->target->type.kind == TypeKind::Int &&
              s->body[0]->expr->type.kind == TypeKind::Int &&
              s->body[0]->target->symbol.get() != s->symbol.get()) {
            std::set<const Symbol*> writes;
            writes.insert(s->body[0]->target->symbol.get());
            int64_t k;
            ExprPtr inv;
            if (Optimizer::decomposeAffine(s->body[0]->expr,
                                           s->symbol.get(), writes,
                                           k, inv)) {
              auto lit = [&](int64_t v) {
                auto e = std::make_shared<Expr>();
                e->kind = Expr::IntLit;
                e->type = Type::simple(TypeKind::Int);
                e->intVal = v;
                return e;
              };
              auto bin = [&](const std::string& op, ExprPtr l, ExprPtr r) {
                auto e = std::make_shared<Expr>();
                e->kind = Expr::Binary; e->text = op;
                e->type = Type::simple(TypeKind::Int);
                e->args = {l, r};
                return e;
              };
              auto loopVar = std::make_shared<Expr>();
              loopVar->kind = Expr::Ident;
              loopVar->text = s->symbol->name;
              loopVar->symbol = s->symbol;
              loopVar->type = Type::simple(TypeKind::Int);
              // k*(4*i + 6) = (4k)*i + 6k
              ExprPtr combined = bin("+", bin("*", lit(4 * k), loopVar),
                                     lit(6 * k));
              if (inv) combined = bin("+", bin("*", lit(4), inv), combined);
              genExpr(combined);
              a.addRegReg(s->body[0]->target->symbol->reg, RAX);
              a.addRegImm(s->symbol->reg, 4);
              reassoc = true;
            }
          }
          if (!reassoc) {
            for (int k = 0; k < 4; k++) {
              for (auto& st : s->body) genStmt(st);
              a.addRegImm(s->symbol->reg, 1);
            }
          }
          a.jmpLabel(top4);
          a.label(done);
          magicRegs = savedMagic;
          if (markedNonneg) nonnegVars.erase(s->symbol.get());
          break;
        }
        emitCmp();
        a.jcc(s->inclusive ? 0xF : 0xD, done);  // jg / jge
        a.label(top);
        loopLabels.push_back({done, inc, tryDepth});
        for (auto& st : s->body) genStmt(st);
        loopLabels.pop_back();
        a.label(inc);
        if (s->inclusive) {
          // Inclusive range: stop when i == end BEFORE incrementing.
          // Incrementing first would wrap INT64_MAX to INT64_MIN and
          // loop forever for a..=INT64_MAX. Here i < end, so i + 1
          // cannot pass end and the loop always continues.
          emitCmp();
          a.jcc(0x4, done);  // je: i == end, last iteration done
          if (s->symbol->reg >= 0) a.addRegImm(s->symbol->reg, 1);
          else {
            loadSymbol(s->symbol);
            a.addRegImm(RAX, 1);
            storeSymbol(s->symbol);
          }
          a.jmpLabel(top);
        } else {
          if (s->symbol->reg >= 0) a.addRegImm(s->symbol->reg, 1);
          else {
            loadSymbol(s->symbol);
            a.addRegImm(RAX, 1);
            storeSymbol(s->symbol);
          }
          emitCmp();
          a.jcc(0xC, top);  // jl
        }
        a.label(done);
        magicRegs = savedMagic;
        if (markedNonneg) nonnegVars.erase(s->symbol.get());
        break;
      }
      case Stmt::ForList: {
        genExpr(s->expr);
        if (s->expr->type.kind == TypeKind::Map) {
          push(RAX);
          callRuntime("rt_map_keys", {false}, false);
        }
        storeSymbol(s->hidden2);
        // Hoist the length when the body cannot change it: no calls
        // (push is a call) anywhere in the body means the list object
        // cannot grow during iteration.
        std::set<std::string> bodyCalls;
        for (auto& st : s->body) Optimizer::collectCallsStmt(st, bodyCalls);
        bool hoistLen = bodyCalls.empty() && s->hidden3;
        if (hoistLen) {
          loadSymbol(s->hidden2);
          a.load(RCX, RAX, 16);
          a.load(RAX, RAX, 0);
          storeSymbol(s->hidden3);
          if (s->hidden4) {
            a.movRegReg(RAX, RCX);
            storeSymbol(s->hidden4);
          }
        }
        auto savedMagic = enterLoopMagic(s->body);
        a.movRegImm64(RAX, 0);
        storeSymbol(s->hidden);
        std::string top = newLabel("for_top");
        std::string inc = newLabel("for_inc");
        std::string done = newLabel("for_done");
        auto emitCmp = [&]() {
          if (hoistLen && s->hidden->reg >= 0 && s->hidden3->reg >= 0) {
            a.cmpRegReg(s->hidden->reg, s->hidden3->reg);
            return;
          }
          loadSymbol(s->hidden);       // index
          if (hoistLen && s->hidden3->reg >= 0) {
            a.cmpRegReg(RAX, s->hidden3->reg);
          } else if (hoistLen) {
            a.cmpRegMem(RAX, RBP, localDisp(s->hidden3));
          } else if (s->hidden2->reg >= 0) {
            a.load(RCX, s->hidden2->reg, 0);
            a.cmpRegReg(RAX, RCX);
          } else {
            a.movRegReg(RCX, RAX);
            loadSymbol(s->hidden2);
            a.rex(true, RCX, 0, RAX); a.byte(0x3B); a.modrm(0, RCX, RAX);
          }
        };
        if (hoistLen && s->hidden4 &&
            canUnrollBody(s->body, s->symbol.get())) {
          // Unroll by 4 with peel-remainder, same as for-range.
          auto loadElem = [&]() {
            if (s->hidden4->reg >= 0) a.movRegReg(RAX, s->hidden4->reg);
            else loadSymbol(s->hidden4);
            if (s->hidden->reg >= 0) {
              a.loadSIB(RAX, RAX, s->hidden->reg);
            } else {
              a.movRegReg(RCX, RAX);
              loadSymbol(s->hidden);
              a.loadSIB(RAX, RCX, RAX);
            }
            storeSymbol(s->symbol);
          };
          auto incIndex = [&]() {
            if (s->hidden->reg >= 0) a.addRegImm(s->hidden->reg, 1);
            else {
              loadSymbol(s->hidden);
              a.addRegImm(RAX, 1);
              storeSymbol(s->hidden);
            }
          };
          std::string top4 = newLabel("for_top4");
          std::string peel = newLabel("for_peel");
          emitCmp();
          a.jcc(0x3, done);  // jae: empty list
          loadSymbol(s->hidden3);
          a.andRegImm(RAX, 3);
          a.movRegReg(RCX, RAX);
          a.testRegReg(RCX, RCX);
          a.jcc(0x4, top4);
          a.label(peel);
          push(RCX);
          loadElem();
          for (auto& st : s->body) genStmt(st);
          pop(RCX);
          incIndex();
          a.addRegImm(RCX, -1);
          a.jcc(0x5, peel);
          a.label(top4);
          emitCmp();
          a.jcc(0x4, done);  // je: index == len
          for (int k = 0; k < 4; k++) {
            loadElem();
            for (auto& st : s->body) genStmt(st);
            incIndex();
          }
          a.jmpLabel(top4);
          a.label(done);
          magicRegs = savedMagic;
          break;
        }
        emitCmp();
        a.jcc(0x3, done);  // jae: index >= len (unsigned)
        a.label(top);
        // Load element into loop variable.
        if (hoistLen && s->hidden4 && s->hidden4->reg >= 0) {
          a.movRegReg(RAX, s->hidden4->reg);
        } else if (hoistLen && s->hidden4) {
          loadSymbol(s->hidden4);
        } else {
          loadSymbol(s->hidden2);
          a.load(RAX, RAX, 16);        // elems
        }
        if (s->hidden->reg >= 0) {
          a.loadSIB(RAX, RAX, s->hidden->reg);
        } else {
          a.movRegReg(RCX, RAX);
          loadSymbol(s->hidden);
          a.loadSIB(RAX, RCX, RAX);
        }
        storeSymbol(s->symbol);
        loopLabels.push_back({done, inc, tryDepth});
        for (auto& st : s->body) genStmt(st);
        loopLabels.pop_back();
        a.label(inc);
        if (s->hidden->reg >= 0) a.addRegImm(s->hidden->reg, 1);
        else {
          loadSymbol(s->hidden);
          a.addRegImm(RAX, 1);
          storeSymbol(s->hidden);
        }
        emitCmp();
        a.jcc(0x2, top);  // jb: index < len (unsigned)
        a.label(done);
        magicRegs = savedMagic;
        break;
      }
      case Stmt::Try: {
        std::string elseLabel = newLabel("try_else");
        std::string doneLabel = newLabel("try_done");
        int depthAtEntry = depth;
        // Allocate the 72-byte TryFrame on the stack (80 with
        // padding, preserving alignment parity) instead of the
        // heap: a try inside a long loop must not consume memory
        // per iteration. The frame sits at [rsp, rsp+72) while the
        // body runs; pushes and calls go below it.
        a.subRegImm(RSP, 80);
        depth += 10;
        a.leaRegDisp(RAX, RSP, 0);  // frame pointer
        push(RAX);
        callRuntime("rt_try_enter", {false}, false);
        a.testRegReg(RAX, RAX);
        a.jcc(0x5, elseLabel);  // jne: an error unwound to here
        tryDepth++;
        for (auto& st : s->body) genStmt(st);
        tryDepth--;
        callRuntime("rt_try_pop", {}, false);
        a.addRegImm(RSP, 80);  // reclaim the stack frame
        depth = depthAtEntry;
        a.jmpLabel(doneLabel);
        a.label(elseLabel);
        // Unwinding returns to just after the rt_try_enter call, so
        // callRuntime's post-call reclaim of its alignment pad and
        // the Windows shadow space has already run; rsp is back at
        // the TryFrame base. Reclaim only the frame itself --
        // adding pad/shadow again would drift rsp up on every
        // caught error until the next frame overlaps the locals.
        a.addRegImm(RSP, 80);
        depth = depthAtEntry;
        callRuntime("rt_last_error", {}, false);
        storeSymbol(s->symbol);
        callRuntime("rt_clear_error", {}, false);
        for (auto& st : s->elseBody) genStmt(st);
        a.label(doneLabel);
        break;
      }
      case Stmt::Fail: {
        genExpr(s->expr);
        push(RAX);
        callRuntime("rt_fail", {false}, false);
        break;
      }
      case Stmt::Break: {
        int exiting = tryDepth - loopLabels.back().tryDepth;
        for (int i = 0; i < exiting; i++)
          callRuntime("rt_try_pop", {}, false);
        // Reclaim the stack TryFrames being exited (compile-time
        // depth is unchanged: following statements are generated as
        // if still inside the try).
        if (exiting > 0) a.addRegImm(RSP, 80 * exiting);
        a.jmpLabel(loopLabels.back().breakLabel);
        break;
      }
      case Stmt::Continue: {
        int exiting = tryDepth - loopLabels.back().tryDepth;
        for (int i = 0; i < exiting; i++)
          callRuntime("rt_try_pop", {}, false);
        if (exiting > 0) a.addRegImm(RSP, 80 * exiting);
        a.jmpLabel(loopLabels.back().continueLabel);
        break;
      }
      case Stmt::Ret: {
        // Tail call: ret f(args) becomes epilogue + jump, so deep
        // tail recursion (and accumulator loops) use constant stack.
        // Simple arguments go straight into the argument registers;
        // general arguments are evaluated left to right and pushed,
        // then loaded into the argument registers before the frame
        // is torn down (the epilogue only restores callee-saved
        // registers, never the argument registers).
        // Self tail call: reload the parameter locals and jump to
        // the top of the body. The frame (and its callee-saved
        // registers) stays in place, so accumulator loops and deep
        // tail recursion iterate with no call overhead at all.
        if (!inStart && depth == 0 && tryDepth == 0 && s->expr &&
            s->expr->kind == Expr::Call &&
            s->expr->text == currentFuncName &&
            s->expr->args.size() == currentParams.size()) {
          bool ok = true;
          for (size_t i = 0; ok && i < s->expr->args.size(); i++)
            ok = typeEq(s->expr->args[i]->type, currentParams[i]->type);
          if (ok) {
            for (auto& arg : s->expr->args) {
              genExpr(arg);
              push(RAX);
            }
            for (int i = (int)currentParams.size() - 1; i >= 0; i--) {
              auto sym = currentParams[i];
              if (sym->reg >= 0) pop(sym->reg);
              else if (sym->reg == -1) {
                pop(RCX);
                a.store(RBP, localDisp(sym), RCX);
              } else {
                pop(RCX);  // unused parameter
              }
            }
            a.jmpLabel(funcTopLabel);
            break;
          }
        }
        if (!emitRuntime && !inStart && depth == 0 && tryDepth == 0 &&
            s->expr && s->expr->kind == Expr::Call &&
            prog.functions.count(s->expr->text)) {
          FuncDecl& callee = prog.functions[s->expr->text];
          bool ok = s->expr->args.size() == callee.params.size() &&
                    typeEq(callee.returnType, currentReturn);
          for (size_t i = 0; ok && i < s->expr->args.size(); i++)
            ok = typeEq(s->expr->args[i]->type, callee.params[i].type);
          if (ok) {
            static const int paramRegs[8] = {RDI, RSI, RDX, RCX, 8, 9, 10, 11};
            bool simple = s->expr->args.size() <= 3;
            for (size_t i = 0; simple && i < s->expr->args.size(); i++)
              simple = isSimpleInt(s->expr->args[i]) ||
                       isSimpleLeaf(s->expr->args[i]);
            if (simple) {
              for (size_t i = 0; i < s->expr->args.size(); i++)
                genSimpleTo(paramRegs[i], RCX, s->expr->args[i]);
            } else {
              for (auto& arg : s->expr->args) {
                genExpr(arg);
                push(RAX);
              }
              int argc = (int)s->expr->args.size();
              for (int i = 0; i < argc; i++)
                a.loadRsp(paramRegs[i], (argc - 1 - i) * 8);
              if (argc > 0) a.addRegImm(RSP, argc * 8);
              depth = 0;
            }
            genEpilogue(currentFrame);
            a.jmpLabel("fun:" + s->expr->text);
            break;
          }
        }
        if (s->expr) {
          genExpr(s->expr);
          genConvert(s->expr->type, currentReturn);
        } else {
          a.movRegImm64(RAX, 0);
        }
        if (tryDepth > 0) {
          push(RAX);
          for (int i = 0; i < tryDepth; i++)
            callRuntime("rt_try_pop", {}, false);
          pop(RAX);
          a.addRegImm(RSP, 80 * tryDepth);  // reclaim stack TryFrames
        }
        if (!inStart && depth == 0) {
          genEpilogue(currentFrame);
          if (currentPlatformAbi &&
              currentReturn.kind == TypeKind::Float)
            a.movqXmmReg(0, RAX);
          a.ret();
        } else {
          a.jmpLabel(returnLabel);
        }
        break;
      }
    }
  }

  // Jump to label if expr is false. Handles comparisons and logic
  // directly where profitable; falls back to materializing the bool.
  void genJumpIfFalse(ExprPtr e, const std::string& label) {
    if (e->kind == Expr::Binary && e->text == "and") {
      // Iterative and-spine: test operands left to right.
      std::vector<ExprPtr> spine;
      ExprPtr cur = e;
      while (cur->kind == Expr::Binary && cur->text == "and") {
        spine.push_back(cur);
        cur = cur->args[0];
      }
      genJumpIfFalse(cur, label);
      for (size_t i = spine.size(); i-- > 0;)
        genJumpIfFalse(spine[i]->args[1], label);
      return;
    }
    if (e->kind == Expr::Binary && e->text == "or") {
      std::string isTrue = newLabel("or_true");
      genJumpIfTrue(e->args[0], isTrue);
      genJumpIfFalse(e->args[1], label);
      a.label(isTrue);
      return;
    }
    if (e->kind == Expr::Unary && e->text == "not") {
      genJumpIfTrue(e->args[0], label);
      return;
    }
    if (e->kind == Expr::Binary && isComparison(e->text) &&
        e->args[0]->type.kind == TypeKind::Int &&
        e->args[1]->type.kind == TypeKind::Int) {
      ExprPtr l = e->args[0], r = e->args[1];
      // (x % 2^k) == 0 is a low-bits test; the signed remainder is
      // zero exactly when the low k bits are. Same for != 0.
      if ((e->text == "==" || e->text == "!=") &&
          l->kind == Expr::Binary && l->text == "%" &&
          l->args[1]->kind == Expr::IntLit &&
          r->kind == Expr::IntLit && r->intVal == 0) {
        int64_t d = l->args[1]->intVal;
        uint64_t ad = d < 0 ? (uint64_t)(-(d + 1)) + 1 : (uint64_t)d;
        if (ad >= 2 && ad <= 0x80000000ULL && (ad & (ad - 1)) == 0) {
          if (ad <= 256 && l->args[0]->kind == Expr::Ident &&
              l->args[0]->symbol &&
              l->args[0]->symbol->kind == Symbol::Local &&
              l->args[0]->symbol->reg >= 0) {
            a.testLowByteImm(l->args[0]->symbol->reg, (uint8_t)(ad - 1));
          } else {
            genExpr(l->args[0]);
            a.testRegImm(RAX, (int32_t)(ad - 1));
          }
          // Jump when the comparison is false.
          a.jcc(e->text == "==" ? 0x5 : 0x4, label);
          return;
        }
      }
      // Fast path: local register compared with immediate/register.
      bool emitted = false;
      // (local +/- imm) cmp imm  ==  local cmp imm' : one cmp on the
      // register, no lea into rax first.
      if (l->kind == Expr::Binary && (l->text == "+" || l->text == "-") &&
          l->args[0]->kind == Expr::Ident && l->args[0]->symbol &&
          l->args[0]->symbol->kind == Symbol::Local &&
          l->args[0]->symbol->reg >= 0 &&
          l->args[1]->kind == Expr::IntLit &&
          r->kind == Expr::IntLit) {
        __int128 off = l->text == "+" ? l->args[1]->intVal
                                      : -(__int128)l->args[1]->intVal;
        __int128 k = (__int128)r->intVal - off;
        if (k >= -2147483648LL && k <= 2147483647LL) {
          a.cmpRegImm(l->args[0]->symbol->reg, (int32_t)k);
          emitted = true;
        }
      }
      if (l->kind == Expr::Ident && l->symbol &&
          l->symbol->kind == Symbol::Local && l->symbol->reg >= 0) {
        if (r->kind == Expr::IntLit && r->intVal >= -2147483648LL &&
            r->intVal <= 2147483647LL) {
          a.cmpRegImm(l->symbol->reg, (int32_t)r->intVal);
          emitted = true;
        } else if (r->kind == Expr::Ident && r->symbol &&
                   r->symbol->kind == Symbol::Local && r->symbol->reg >= 0) {
          a.cmpRegReg(l->symbol->reg, r->symbol->reg);
          emitted = true;
        }
      }
      if (!emitted && r->kind == Expr::IntLit &&
          r->intVal >= -2147483648LL && r->intVal <= 2147483647LL) {
        genExpr(l);
        a.cmpRegImm(RAX, (int32_t)r->intVal);
        emitted = true;
      }
      if (!emitted && isSimpleInt(r)) {
        genExpr(l);
        genSimpleTo(RCX, RDX, r);
        a.cmpRegReg(RAX, RCX);
        emitted = true;
      }
      if (!emitted && isSimpleInt(l) && r->kind == Expr::IntLit &&
          r->intVal >= -2147483648LL && r->intVal <= 2147483647LL) {
        genSimpleTo(RAX, RCX, l);
        a.cmpRegImm(RAX, (int32_t)r->intVal);
        emitted = true;
      }
      if (!emitted) {
        genExpr(l);
        push(RAX);
        genExpr(r);
        a.movRegReg(RCX, RAX);
        pop(RAX);
        a.cmpRegReg(RAX, RCX);
      }
      a.jcc(inverseCond(e->text), label);
      return;
    }
    genExpr(e);
    a.testRegReg(RAX, RAX);
    a.jcc(0x4, label);
  }
  void genJumpIfTrue(ExprPtr e, const std::string& label) {
    if (e->kind == Expr::Binary && e->text == "or") {
      // Iterative or-spine: test operands left to right.
      std::vector<ExprPtr> spine;
      ExprPtr cur = e;
      while (cur->kind == Expr::Binary && cur->text == "or") {
        spine.push_back(cur);
        cur = cur->args[0];
      }
      genJumpIfTrue(cur, label);
      for (size_t i = spine.size(); i-- > 0;)
        genJumpIfTrue(spine[i]->args[1], label);
      return;
    }
    if (e->kind == Expr::Binary && e->text == "and") {
      std::string isFalse = newLabel("and_false");
      genJumpIfFalse(e->args[0], isFalse);
      genJumpIfTrue(e->args[1], label);
      a.label(isFalse);
      return;
    }
    if (e->kind == Expr::Unary && e->text == "not") {
      genJumpIfFalse(e->args[0], label);
      return;
    }
    std::string done = newLabel("jt_done");
    genJumpIfFalse(e, done);
    a.jmpLabel(label);
    a.label(done);
  }
  static bool isComparison(const std::string& op) {
    return op == "==" || op == "!=" || op == "<" || op == ">" ||
           op == "<=" || op == ">=";
  }
  static int inverseCond(const std::string& op) {
    // Jump when comparison is false (signed).
    if (op == "==") return 0x5;
    if (op == "!=") return 0x4;
    if (op == "<") return 0xD;   // jge
    if (op == ">") return 0xE;   // jle
    if (op == "<=") return 0xF;  // jg
    return 0xC;                  // jl
  }

  // ---------------------------------------------------------- image output

  static void put16(std::vector<uint8_t>& b, size_t off, uint16_t v) {
    b[off] = (uint8_t)v; b[off + 1] = (uint8_t)(v >> 8);
  }
  static void put32(std::vector<uint8_t>& b, size_t off, uint32_t v) {
    for (int i = 0; i < 4; i++) b[off + i] = (uint8_t)(v >> (8 * i));
  }
  static void put64(std::vector<uint8_t>& b, size_t off, uint64_t v) {
    for (int i = 0; i < 8; i++) b[off + i] = (uint8_t)(v >> (8 * i));
  }
  static size_t alignUp(size_t n, size_t a) { return (n + a - 1) / a * a; }

  std::vector<uint8_t> buildImage() {
    genProgram();
    // 32-bit displacements and PE size fields cannot describe an
    // image near or above 2 GB; fail cleanly instead of truncating.
    if (a.code.size() > kMaxImageBytes || data.size() > kMaxImageBytes ||
        a.code.size() + data.size() > kMaxImageBytes)
      internalError("program is too large to build (image would exceed 2 GB)");
    const RtBlob& rt = target == Target::Linux ? kRtLinuxBlob : kRtWindowsBlob;
    // Include only reachable runtime chunks: roots are the runtime
    // symbols user code calls plus rt_init; a chunk pulls in the
    // chunks its relocations point at. Small programs stay small.
    std::map<std::string, const RtSymbol*> rtSymByName;
    for (size_t i = 0; i < rt.symbolCount; i++)
      rtSymByName[rt.symbols[i].name] = &rt.symbols[i];
    std::vector<bool> chunkUsed(rt.chunkCount, false);
    std::vector<int> work;
    auto markChunk = [&](int c) {
      if (c >= 0 && !chunkUsed[c]) { chunkUsed[c] = true; work.push_back(c); }
    };
    if (auto it = rtSymByName.find("rt_init"); it != rtSymByName.end())
      markChunk(it->second->chunk);
    for (auto& fx : a.fixups)
      if (fx.kind == Fixup::RuntimeSym) {
        auto it = rtSymByName.find(fx.name);
        if (it != rtSymByName.end()) markChunk(it->second->chunk);
      }
    while (!work.empty()) {
      int c = work.back(); work.pop_back();
      for (size_t i = 0; i < rt.relocCount; i++)
        if (rt.relocs[i].patchChunk == c && rt.relocs[i].targetSection != 2)
          markChunk(rt.relocs[i].targetChunk);
    }
    // Compact used chunks, preserving order and alignment.
    std::vector<uint32_t> chunkNewOff(rt.chunkCount, 0);
    std::vector<uint8_t> rtCode, rtData;
    for (size_t i = 0; i < rt.chunkCount; i++) {
      if (!chunkUsed[i]) continue;
      const RtChunk& ch = rt.chunks[i];
      std::vector<uint8_t>& buf = ch.section == 0 ? rtCode : rtData;
      const unsigned char* src = ch.section == 0 ? rt.code : rt.data;
      size_t alignment = ch.section == 0 ? 16 : std::max<uint32_t>(ch.alignment, 8);
      size_t base = alignUp(buf.size(), alignment);
      buf.resize(base, ch.section == 0 ? 0x90 : 0);
      chunkNewOff[i] = (uint32_t)base;
      buf.insert(buf.end(), src + ch.offset, src + ch.offset + ch.size);
    }
    auto remapRt = [&](int chunk, uint32_t oldOff) -> uint32_t {
      return chunkNewOff[chunk] + (oldOff - rt.chunks[chunk].offset);
    };
    std::map<std::string, std::pair<int, uint32_t>> rtSymbols;
    for (size_t i = 0; i < rt.symbolCount; i++)
      if (chunkUsed[rt.symbols[i].chunk])
        rtSymbols[rt.symbols[i].name] = {
            rt.symbols[i].section,
            remapRt(rt.symbols[i].chunk, rt.symbols[i].offset)};

    std::vector<uint8_t> code = a.code;
    size_t rtCodeOff = alignUp(code.size(), 16);
    code.resize(rtCodeOff, 0x90);
    code.insert(code.end(), rtCode.begin(), rtCode.end());

    std::vector<uint8_t> imgData = data;
    size_t rtDataOff = alignUp(imgData.size(), 16);
    imgData.resize(rtDataOff, 0);
    imgData.insert(imgData.end(), rtData.begin(), rtData.end());

    // Linux dynamic imports (OpenSSL for HTTPS, libX11 for gui): the
    // runtime calls them through PLT stubs appended to the code; the
    // dynamic linker fills GOT slots in the data area. Import names
    // carry their library: "libssl.so.3!SSL_new". Programs that use
    // neither net nor gui have no imports and stay fully static.
    std::vector<std::string> linuxImports;
    size_t pltOff = 0;
    size_t dynOff = 0, dynSize = 0;  // dynamic-linking area in imgData
    struct DynLayout {
      size_t got, dynsym, dynstr, hash, versym, verneed, rela, dynamic;
      size_t dynstrSize;
      std::map<std::string, size_t> nameOff;
      std::map<std::string, size_t> libOff;
      std::vector<std::string> libs;
      size_t verNameOff = 0;
      bool hasSsl = false;
    } dyn;
    if (target == Target::Linux) {
      std::set<std::string> names;
      for (size_t i = 0; i < rt.relocCount; i++)
        if (rt.relocs[i].targetSection == 2 && chunkUsed[rt.relocs[i].patchChunk])
          names.insert(rt.relocs[i].importName);
      linuxImports.assign(names.begin(), names.end());
    }
    if (!linuxImports.empty()) {
      pltOff = alignUp(code.size(), 16);
      code.resize(pltOff, 0x90);
      for (size_t i = 0; i < linuxImports.size(); i++) {
        // jmp *disp32(%rip) to this import's GOT slot (disp patched later)
        code.insert(code.end(), {0xFF, 0x25, 0, 0, 0, 0});
      }
      size_t n = linuxImports.size();
      {
        std::set<std::string> libSet;
        for (auto& name : linuxImports) {
          size_t bang = name.find('!');
          libSet.insert(bang == std::string::npos ? "libssl.so.3"
                                                  : name.substr(0, bang));
        }
        dyn.libs.assign(libSet.begin(), libSet.end());
        dyn.hasSsl = libSet.count("libssl.so.3") > 0;
      }
      dynOff = alignUp(imgData.size(), 16);
      size_t cur = 0;
      dyn.got = cur; cur += n * 8;
      cur = alignUp(cur, 8);
      dyn.dynsym = cur; cur += (n + 1) * 24;
      dyn.dynstr = cur;
      std::string strs(1, '\0');
      for (auto& lib : dyn.libs) {
        dyn.libOff[lib] = strs.size();
        strs += lib;
        strs.push_back('\0');
      }
      if (dyn.hasSsl) {
        dyn.verNameOff = strs.size();
        strs += "OPENSSL_3.0.0";
        strs.push_back('\0');
      }
      for (auto& name : linuxImports) {
        size_t bang = name.find('!');
        std::string fn = bang == std::string::npos ? name : name.substr(bang + 1);
        dyn.nameOff[name] = strs.size();
        strs += fn;
        strs.push_back('\0');
      }
      dyn.dynstrSize = strs.size();
      cur += strs.size();
      cur = alignUp(cur, 4);
      dyn.hash = cur; cur += (2 + n + (n + 1)) * 4;
      dyn.versym = cur; cur += (n + 1) * 2;
      cur = alignUp(cur, 8);
      dyn.verneed = cur; cur += dyn.hasSsl ? 32 : 0;
      dyn.rela = cur; cur += n * 24;
      dyn.dynamic = cur; cur += ((dyn.hasSsl ? 15 : 12) + dyn.libs.size()) * 16;
      dynSize = cur;
      imgData.resize(dynOff, 0);
      imgData.resize(dynOff + dynSize, 0);
      memcpy(imgData.data() + dynOff + dyn.dynstr, strs.data(), strs.size());
    }

    // Windows imports are appended to the data area.
    std::map<std::string, uint64_t> importSlotVA;  // filled below for PE
    std::vector<uint8_t> importBlob;
    size_t importOff = 0;      // offset within data area
    uint32_t importDirRVA = 0, importDirSize = 0;
    std::map<std::string, size_t> importSlotOff;  // offset within data area

    const uint64_t imageBase = target == Target::Linux ? 0x400000ULL : 0x140000000ULL;
    const size_t codeFileOff = target == Target::Linux ? 0x1000 : 0x200;
    const uint64_t codeVA = target == Target::Linux
                                ? imageBase + codeFileOff
                                : imageBase + 0x1000;
    size_t dataOffInImage;  // offset from code start to data start
    if (target == Target::Linux) {
      dataOffInImage = alignUp(code.size(), 0x1000);
    } else {
      dataOffInImage = alignUp(code.size(), 16);
    }
    const uint64_t dataVA = codeVA + dataOffInImage;

    if (!linuxImports.empty()) {
      size_t n = linuxImports.size();
      uint64_t dynVA = dataVA + dynOff;
      auto elfHash = [](const std::string& name) -> uint32_t {
        uint32_t h = 0;
        for (unsigned char c : name) {
          h = (h << 4) + c;
          uint32_t g = h & 0xF0000000U;
          if (g) h ^= g >> 24;
          h &= ~g;
        }
        return h;
      };
      // PLT stub displacements + import targets for runtime relocations.
      for (size_t i = 0; i < n; i++) {
        uint64_t stubVA = codeVA + pltOff + i * 6;
        uint64_t gotVA = dynVA + dyn.got + i * 8;
        int32_t disp = (int32_t)(gotVA - (stubVA + 6));
        memcpy(code.data() + pltOff + i * 6 + 2, &disp, 4);
        importSlotVA[linuxImports[i]] = stubVA;
      }
      uint8_t* base = imgData.data() + dynOff;
      // .dynsym: entry 0 is the null symbol.
      for (size_t i = 0; i < n; i++) {
        size_t off = dyn.dynsym + (i + 1) * 24;
        put32(imgData, dynOff + off + 0, (uint32_t)dyn.nameOff[linuxImports[i]]);
        imgData[dynOff + off + 4] = 0x12;  // GLOBAL FUNC
      }
      // SysV hash table: nbucket, nchain, buckets, chains.
      size_t hashOff = dynOff + dyn.hash;
      put32(imgData, hashOff + 0, (uint32_t)n);
      put32(imgData, hashOff + 4, (uint32_t)(n + 1));
      for (size_t i = 0; i < n; i++) {
        size_t bang = linuxImports[i].find('!');
        std::string fn = bang == std::string::npos
                             ? linuxImports[i]
                             : linuxImports[i].substr(bang + 1);
        uint32_t bucket = elfHash(fn) % (uint32_t)n;
        uint32_t head;
        memcpy(&head, imgData.data() + hashOff + 8 + bucket * 4, 4);
        put32(imgData, hashOff + 8 + bucket * 4, (uint32_t)(i + 1));
        put32(imgData, hashOff + 8 + n * 4 + (i + 1) * 4, head);
      }
      // .gnu.version: OpenSSL imports want version index 2, the
      // rest are unversioned (0).
      for (size_t i = 0; i < n; i++) {
        size_t bang = linuxImports[i].find('!');
        std::string lib = bang == std::string::npos
                              ? "libssl.so.3"
                              : linuxImports[i].substr(0, bang);
        put16(imgData, dynOff + dyn.versym + (i + 1) * 2,
              lib == "libssl.so.3" ? 2 : 0);
      }
      if (dyn.hasSsl) {
        // .gnu.version_r: libssl.so.3 / OPENSSL_3.0.0.
        size_t vn = dynOff + dyn.verneed;
        put16(imgData, vn + 0, 1);                    // vn_version
        put16(imgData, vn + 2, 1);                    // vn_cnt
        put32(imgData, vn + 4, (uint32_t)dyn.libOff["libssl.so.3"]);
        put32(imgData, vn + 8, 16);                   // vn_aux
        put32(imgData, vn + 12, 0);                   // vn_next
        put32(imgData, vn + 16, elfHash("OPENSSL_3.0.0"));
        put16(imgData, vn + 20, 0);                   // vna_flags
        put16(imgData, vn + 22, 2);                   // vna_other
        put32(imgData, vn + 24, (uint32_t)dyn.verNameOff);
        put32(imgData, vn + 28, 0);                   // vna_next
      }
      // .rela.plt: JUMP_SLOT for each GOT slot.
      for (size_t i = 0; i < n; i++) {
        size_t off = dynOff + dyn.rela + i * 24;
        put64(imgData, off + 0, dynVA + dyn.got + i * 8);
        put64(imgData, off + 8, ((uint64_t)(i + 1) << 32) | 7);
        put64(imgData, off + 16, 0);
      }
      // .dynamic
      struct DynEnt { int64_t tag; uint64_t val; };
      std::vector<DynEnt> ents;
      for (auto& lib : dyn.libs) ents.push_back({1, dyn.libOff[lib]});
      ents.insert(ents.end(), {
          {4, dynVA + dyn.hash},                      // HASH
          {5, dynVA + dyn.dynstr},                    // STRTAB
          {6, dynVA + dyn.dynsym},                    // SYMTAB
          {10, dyn.dynstrSize},                       // STRSZ
          {11, 24},                                   // SYMENT
      });
      if (dyn.hasSsl) {
        ents.push_back({0x6ffffff0LL, dynVA + dyn.versym});   // VERSYM
        ents.push_back({0x6ffffffeLL, dynVA + dyn.verneed});  // VERNEED
        ents.push_back({0x6fffffffLL, 1});                    // VERNEEDNUM
      }
      ents.insert(ents.end(), {
          {3, dynVA + dyn.got},                       // PLTGOT
          {2, n * 24},                                // PLTRELSZ
          {20, 7},                                    // PLTREL = RELA
          {23, dynVA + dyn.rela},                     // JMPREL
          {24, 0},                                    // BIND_NOW
          {0x6ffffffbLL, 1},                          // FLAGS_1 = DF_1_NOW
          {0, 0},                                     // NULL
      });
      for (size_t i = 0; i < ents.size(); i++) {
        put64(imgData, dynOff + dyn.dynamic + i * 16,
              (uint64_t)ents[i].tag);
        put64(imgData, dynOff + dyn.dynamic + i * 16 + 8, ents[i].val);
      }
      (void)base;
    }

    if (target == Target::Windows) {
      std::set<std::string> importNames;
      importNames.insert("ExitProcess");
      for (size_t i = 0; i < rt.relocCount; i++)
        if (rt.relocs[i].targetSection == 2 && chunkUsed[rt.relocs[i].patchChunk])
          importNames.insert(rt.relocs[i].importName);
      static const std::set<std::string> ws2 = {
          "WSAStartup", "socket", "connect", "send", "recv",
          "closesocket", "getaddrinfo", "freeaddrinfo", "setsockopt"};
      static const std::set<std::string> winhttp = {
          "WinHttpOpen", "WinHttpConnect", "WinHttpOpenRequest",
          "WinHttpSendRequest", "WinHttpReceiveResponse",
          "WinHttpQueryDataAvailable", "WinHttpReadData",
          "WinHttpCloseHandle", "WinHttpSetTimeouts", "WinHttpSetOption",
          "WinHttpQueryHeaders"};
      std::map<std::string, std::vector<std::string>> byDll;
      std::map<std::string, std::string> fnOf;  // import key -> function name
      for (auto& n : importNames) {
        // Runtime-born raw.call imports carry their dll: "dll!Name".
        size_t bang = n.find('!');
        if (bang != std::string::npos) {
          byDll[n.substr(0, bang)].push_back(n);
          fnOf[n] = n.substr(bang + 1);
        } else {
          byDll[ws2.count(n) ? "ws2_32.dll"
                             : winhttp.count(n) ? "winhttp.dll"
                                                : "kernel32.dll"]
              .push_back(n);
          fnOf[n] = n;
        }
      }
      importOff = alignUp(imgData.size(), 16);
      // Layout: descriptors, then per-dll ILT, IAT, hint/name entries, dll names.
      size_t descSize = (byDll.size() + 1) * 20;
      size_t cursor = descSize;
      struct DllLayout { size_t ilt, iat; std::map<std::string, size_t> names; size_t dllName; };
      std::map<std::string, DllLayout> layouts;
      for (auto& kv : byDll) {
        DllLayout lay;
        lay.ilt = cursor; cursor += (kv.second.size() + 1) * 8;
        lay.iat = cursor; cursor += (kv.second.size() + 1) * 8;
        for (auto& fn : kv.second) {
          cursor = alignUp(cursor, 2);
          lay.names[fn] = cursor;
          cursor += 2 + fnOf[fn].size() + 1;
        }
        lay.dllName = cursor;
        cursor += kv.first.size() + 1;
        layouts[kv.first] = lay;
      }
      importBlob.assign(cursor, 0);
      auto rvaOf = [&](size_t offInBlob) -> uint32_t {
        return (uint32_t)(0x1000 + dataOffInImage + importOff + offInBlob);
      };
      size_t di = 0;
      for (auto& kv : byDll) {
        const DllLayout& lay = layouts[kv.first];
        size_t desc = di * 20;
        put32(importBlob, desc + 0, rvaOf(lay.ilt));
        put32(importBlob, desc + 12, rvaOf(lay.dllName));
        put32(importBlob, desc + 16, rvaOf(lay.iat));
        memcpy(importBlob.data() + lay.dllName, kv.first.c_str(), kv.first.size() + 1);
        for (size_t i = 0; i < kv.second.size(); i++) {
          const std::string& fn = kv.second[i];
          size_t nameOff = lay.names.at(fn);
          memcpy(importBlob.data() + nameOff + 2, fnOf[fn].c_str(),
                 fnOf[fn].size() + 1);
          uint64_t entry = rvaOf(nameOff);
          put64(importBlob, lay.ilt + i * 8, entry);
          put64(importBlob, lay.iat + i * 8, entry);
          importSlotOff[fn] = importOff + lay.iat + i * 8;
        }
        di++;
      }
      importDirRVA = rvaOf(0);
      importDirSize = (uint32_t)descSize;
      imgData.resize(importOff, 0);
      imgData.insert(imgData.end(), importBlob.begin(), importBlob.end());
      for (auto& kv : importSlotOff)
        importSlotVA[kv.first] = dataVA + kv.second;
    }

    // Patch compiler fixups (all in code).
    for (auto& fx : a.fixups) {
      uint64_t targetVA = 0;
      switch (fx.kind) {
        case Fixup::CodeLabel: targetVA = codeVA + a.labels[fx.name]; break;
        case Fixup::DataLabel: targetVA = dataVA + dataLabels[fx.name]; break;
        case Fixup::Import: targetVA = importSlotVA[fx.name]; break;
        case Fixup::RuntimeSym: {
          auto it = rtSymbols.find(fx.name);
          if (it == rtSymbols.end()) internalError("missing runtime symbol " + fx.name);
          targetVA = it->second.first == 0
              ? codeVA + rtCodeOff + it->second.second
              : dataVA + rtDataOff + it->second.second;
          break;
        }
      }
      uint64_t patchVA = codeVA + fx.offset;
      int32_t disp = (int32_t)(targetVA + fx.addend - (patchVA + 4));
      memcpy(code.data() + fx.offset, &disp, 4);
    }
    // Patch runtime relocations in included chunks.
    for (size_t i = 0; i < rt.relocCount; i++) {
      const RtReloc& r = rt.relocs[i];
      if (!chunkUsed[r.patchChunk]) continue;
      uint64_t targetVA;
      if (r.targetSection == 0)
        targetVA = codeVA + rtCodeOff + remapRt(r.targetChunk, r.targetOffset);
      else if (r.targetSection == 1)
        targetVA = dataVA + rtDataOff + remapRt(r.targetChunk, r.targetOffset);
      else targetVA = importSlotVA[r.importName];
      std::vector<uint8_t>& patchBuf = r.patchSection == 0 ? code : imgData;
      size_t patchOff = (r.patchSection == 0 ? rtCodeOff : rtDataOff) +
                        remapRt(r.patchChunk, r.patchOffset);
      uint64_t patchVA = (r.patchSection == 0 ? codeVA : dataVA) + patchOff;
      if (r.kind == 0) {  // REL32: target + addend - patchVA
        int32_t v = (int32_t)(targetVA + r.addend - patchVA);
        memcpy(patchBuf.data() + patchOff, &v, 4);
      } else if (r.kind == 1) {  // ADDR64
        uint64_t v = targetVA + (uint64_t)r.addend;
        memcpy(patchBuf.data() + patchOff, &v, 8);
      } else {  // ADDR32 (RVA on Windows, absolute on Linux)
        uint64_t base = target == Target::Windows ? imageBase : 0;
        uint32_t v = (uint32_t)(targetVA - base + (uint64_t)r.addend);
        memcpy(patchBuf.data() + patchOff, &v, 4);
      }
    }

    if (target == Target::Linux)
      return buildElf(code, imgData, dataOffInImage,
                      linuxImports.empty() ? 0 : dynOff + dyn.dynamic,
                      linuxImports.empty() ? 0 : ((dyn.hasSsl ? 15 : 12) + dyn.libs.size()) * 16);
    return buildPe(code, imgData, dataOffInImage, importDirRVA, importDirSize);
  }

  // dynOffInData/dynSize locate the .dynamic table inside imgData
  // (0 = fully static program, the common case). Dynamic programs
  // (net on Linux, for OpenSSL) get PT_INTERP + PT_DYNAMIC so the
  // system dynamic linker resolves libssl.so.3 before entry.
  std::vector<uint8_t> buildElf(const std::vector<uint8_t>& code,
                                const std::vector<uint8_t>& imgData,
                                size_t dataOffInImage,
                                size_t dynOffInData, size_t dynSize) {
    if (code.size() > kMaxImageBytes || imgData.size() > kMaxImageBytes ||
        code.size() + imgData.size() > kMaxImageBytes)
      internalError("program is too large to build (image would exceed 2 GB)");
    size_t codeOff = 0x1000;
    size_t dataOff = codeOff + dataOffInImage;
    size_t total = dataOff + imgData.size();
    std::vector<uint8_t> img(total, 0);
    bool dynamic = dynSize > 0;
    // ELF header.
    memcpy(img.data(), "\x7f" "ELF", 4);
    img[4] = 2;  // 64-bit
    img[5] = 1;  // little endian
    img[6] = 1;  // version
    put16(img, 16, 2);        // ET_EXEC
    put16(img, 18, 0x3E);     // x86-64
    put32(img, 20, 1);
    put64(img, 24, 0x400000 + codeOff);  // entry
    put64(img, 32, 64);       // program header offset
    put16(img, 52, 64);       // ehsize
    put16(img, 54, 56);       // phentsize
    put16(img, 56, dynamic ? 4 : 1);  // phnum
    auto phdr = [&](int idx, uint32_t type, uint32_t flags, uint64_t off,
                    uint64_t vaddr, uint64_t filesz, uint64_t memsz,
                    uint64_t align) {
      size_t ph = 64 + (size_t)idx * 56;
      put32(img, ph + 0, type);
      put32(img, ph + 4, flags);
      put64(img, ph + 8, off);
      put64(img, ph + 16, vaddr);
      put64(img, ph + 24, vaddr);
      put64(img, ph + 32, filesz);
      put64(img, ph + 40, memsz);
      put64(img, ph + 48, align);
    };
    int idx = 0;
    if (dynamic) {
      static const char* interp = "/lib64/ld-linux-x86-64.so.2";
      size_t interpOff = 0x200;
      size_t interpLen = strlen(interp) + 1;
      memcpy(img.data() + interpOff, interp, interpLen);
      phdr(idx++, 6, 5, 64, 0x400000 + 64, 4 * 56, 4 * 56, 8);  // PT_PHDR
      phdr(idx++, 3, 4, interpOff, 0x400000 + interpOff, interpLen,
           interpLen, 1);                                        // PT_INTERP
    }
    // One PT_LOAD covering the whole file, RWX.
    phdr(idx++, 1, 7, 0, 0x400000, total, total, 0x1000);
    if (dynamic) {
      uint64_t dynVA = 0x400000 + dataOff + dynOffInData;
      phdr(idx++, 2, 6, dataOff + dynOffInData, dynVA, dynSize, dynSize,
           8);                                                   // PT_DYNAMIC
    }
    memcpy(img.data() + codeOff, code.data(), code.size());
    memcpy(img.data() + dataOff, imgData.data(), imgData.size());
    return img;
  }

  std::vector<uint8_t> buildPe(const std::vector<uint8_t>& code,
                               const std::vector<uint8_t>& imgData,
                               size_t dataOffInImage,
                               uint32_t importDirRVA, uint32_t importDirSize) {
    if (code.size() > kMaxImageBytes || imgData.size() > kMaxImageBytes ||
        dataOffInImage > kMaxImageBytes ||
        dataOffInImage + imgData.size() > kMaxImageBytes)
      internalError("program is too large to build (image would exceed 2 GB)");
    size_t sectionSize = dataOffInImage + imgData.size();
    size_t rawSize = alignUp(sectionSize, 0x200);
    size_t headersSize = 0x200;
    std::vector<uint8_t> img(headersSize + rawSize, 0);
    // DOS header + stub.
    img[0] = 'M'; img[1] = 'Z';
    put32(img, 0x3C, 0x80);  // PE header offset
    size_t pe = 0x80;
    memcpy(img.data() + pe, "PE\0\0", 4);
    size_t coff = pe + 4;
    put16(img, coff + 0, 0x8664);          // machine x86-64
    put16(img, coff + 2, 1);               // one section
    put16(img, coff + 16, 240);            // optional header size
    put16(img, coff + 18, 0x0022);         // executable, large address aware
    size_t opt = coff + 20;
    put16(img, opt + 0, 0x20B);            // PE32+
    put32(img, opt + 4, (uint32_t)rawSize);          // SizeOfCode
    put32(img, opt + 16, 0x1000);                    // entry point RVA
    put32(img, opt + 20, 0x1000);                    // base of code
    put64(img, opt + 24, 0x140000000ULL);            // image base
    put32(img, opt + 32, 0x1000);                    // section alignment
    put32(img, opt + 36, 0x200);                     // file alignment
    put16(img, opt + 40, 6);                         // OS version
    put16(img, opt + 48, 6);                         // subsystem version
    put32(img, opt + 56, (uint32_t)(0x1000 + alignUp(sectionSize, 0x1000)));  // SizeOfImage
    put32(img, opt + 60, (uint32_t)headersSize);     // SizeOfHeaders
    put16(img, opt + 68, prog.imports.count("gui") ? 2 : 3);  // gui subsystem for gui programs, else console
    put16(img, opt + 70, 0x0100);                    // NX compatible
    put64(img, opt + 72, 0x800000);                  // stack reserve: 8 MiB, matching the Linux default stack so recursion depth is the same on Windows (the PE default is ~1 MiB)
    put64(img, opt + 80, 0x1000);                    // stack commit
    put64(img, opt + 88, 0x100000);                  // heap reserve
    put64(img, opt + 96, 0x1000);                    // heap commit
    put32(img, opt + 108, 16);                       // number of data directories
    // Import directory (index 1).
    put32(img, opt + 112 + 8, importDirRVA);
    put32(img, opt + 112 + 12, importDirSize);
    // Section header.
    size_t sec = opt + 240;
    memcpy(img.data() + sec, ".text", 5);
    put32(img, sec + 8, (uint32_t)sectionSize);      // virtual size
    put32(img, sec + 12, 0x1000);                    // virtual address
    put32(img, sec + 16, (uint32_t)rawSize);         // raw size
    put32(img, sec + 20, (uint32_t)headersSize);     // raw pointer
    put32(img, sec + 36, 0xE0000060);                // code|init data|execute|read|write
    memcpy(img.data() + headersSize, code.data(), code.size());
    memcpy(img.data() + headersSize + dataOffInImage, imgData.data(), imgData.size());
    return img;
  }
};

// ------------------------------------------------------------------ wasm
// WebAssembly backend (Born 2.7.0), ported from src-born/wasm.born,
// which is the reference implementation; this is a near-literal
// translation so both compilers emit byte-identical .wasm modules
// and emit-runtime JSON. The C++ AST is first adapted into WaNode
// records mirroring the Born compiler's Node encoding (common.born):
// kind/name/sval/typ/decl/kids/strs/a/b/sym, with symbol ids assigned
// per distinct Symbol (only identity and global-vs-local kind matter
// to the backend; locals are ordered by the backend's own scan).
//
// Values: int/bool/str/list/map/record are i64 (pointers are i32
// linear-memory offsets held in i64), float is f64 at call
// boundaries and i64 bits everywhere else (shadow slots, operand
// stack), exactly like the native backend keeps float bits in rax.
//
// Frames: every function allocates a shadow frame on the shadow
// stack (wasm global 0 = sp, grows down from 0x2800000, floor
// 0x1800000; global 1 = fail flag; global 2 = call depth). Params,
// locals, expression temps and try frames live in 8-byte shadow
// slots, zero-initialized in the prologue, so every live pointer is
// in a slot or a global at any call and the GC can scan sp..top.
// The wasm operand stack and wasm locals only hold values across
// call-free sequences.
//
// Fail/try: raw.throw only sets the fail flag and returns, so after
// every call that can fail we check the flag: inside a try we branch
// to its handler, otherwise we return a dummy value and let the
// caller check again, unwinding frame by frame to the handler (or
// out of main with exit code 1). rt_try_enter/pop/last_error/
// clear_error cannot fail and are not checked. The handler clears
// the flag and binds rt_last_error(); throwTo already restored the
// try chain, so the handler does not pop again. Break/continue/ret
// pop once per try level crossed. `ret f(args)` to a Born function
// with a matching return type at try depth 0 is a return_call.
//
// Linking mirrors the native backend: runtime chunks come from
// kRtWasmBlob in runtime_blobs.h (plus its RtSig table: sig params
// is a string of 'i'/'f' chars, ret is "i"/"f"/"v"). Reloc kinds:
// 0=CALL (5-byte padded LEB funcidx), 1=DATA64 (10-byte padded
// signed LEB address), 2=DATA32 (5-byte padded signed LEB address),
// 3=IMPORT (host import funcidx). Sections 0=code, 1=data,
// 2=import. In the blob tables patch/target offsets are
// blob-absolute (the native convention: subtract the chunk offset
// for the in-chunk offset); chunk-relative values are also accepted
// when the absolute reading would fall outside the chunk. Chunk
// names are derived exactly like tools/gen_runtime_born.py: the
// first symbol (symbols are sorted) defined in the chunk, else
// "chunk<index>". Used runtime chunks are marked from rt_init +
// user references transitively; func indices are host imports
// (sorted, used only), then used runtime funcs in chunk order, then
// reachable user funcs, then the entry main last. Runtime data is
// laid out from 0x10000, user data from 0x800000. Output is
// deterministic.

struct WaNode {
  std::string kind, name, sval, typ = "unknown", decl = "unknown", file;
  int64_t ival = 0;
  double fval = 0;
  std::vector<std::shared_ptr<WaNode>> kids;
  std::vector<std::string> strs;
  int line = 1, col = 1, a = 0, b = 0, c = 1, sym = -1;
};
using WaNodePtr = std::shared_ptr<WaNode>;

struct WaProgram {
  std::vector<WaNodePtr> funcs, records, globals, startBody;
  std::vector<std::string> imports;
  bool hasStart = false;
};

// One code or data chunk. bytes is the wasm function body (locals
// decl + instructions + end, no size prefix) or the data bytes.
// relocs patch bytes in place at link time. sigP is a string of
// param type chars ('i'=i64, 'f'=f64, 'j'=i32 for host imports and
// the entry), sigR is "i"/"f"/"j"/"v". Chunks are shared_ptr so the
// linker's defined/allUser lists alias the same chunk the patch
// pass mutates, matching Born record/list sharing in wasm.born.
struct WaReloc {
  int64_t patchOff = 0;
  int kind = 0, targetSec = 0, targetChunk = -1;
  int64_t targetOff = 0, addend = 0;
  std::string importName, targetName;  // "f:name" / "r:name" / "d:label"
};
struct WaChunk {
  std::string name;
  int sec = 0;
  std::vector<uint8_t> bytes;
  int64_t align = 16;
  std::vector<WaReloc> relocs;
  std::string sigP, sigR = "v";
  int64_t addr = 0;
  int funcIdx = -1, typeIdx = -1;
};
using WaChunkPtr = std::shared_ptr<WaChunk>;

struct WaGen {
  WaProgram prog;
  bool emitRuntime = false;
  std::map<std::string, int> funcIndex, recordIndex;
  std::map<std::string, int> globalBySym, globalByName;
  std::vector<std::string> symKind;  // by symbol id: "global" or other

  // Data area under construction (globals chunk first, then string
  // literals / C strings / const-list blobs in creation order).
  std::vector<std::vector<uint8_t>> dataParts;
  int64_t dataLen = 0;
  std::map<std::string, int64_t> dataLabels;
  std::vector<std::string> dataLabelNames;
  std::map<std::string, std::string> strLits, cstrs;

  // Current function emission state.
  std::vector<uint8_t> code;
  std::vector<WaReloc> curRelocs;
  int depth = 0, tryDepth = 0;
  std::vector<int> catchDepths, loopBreak, loopCont, loopTry;
  std::string returnType = "void";
  bool inEntry = false;
  std::string funcName;
  int64_t frameSize = 0;
  int slotCount = 0, tempBase = 0, tempCount = 0, tempDepth = 0;
  int tryFrameBase = 0, tryCount = 0, paramCount = 0;
  std::vector<std::string> paramTypes;
  int genDepth = 0, loopOrdinal = 0, pseudoCtr = 0;

  // Current frame locals (params first, then declaration order).
  std::vector<int> localSyms;
  std::vector<std::string> localNames;
  std::map<std::string, int> localIndex, localByName;

  [[noreturn]] void internal(const std::string& msg) {
    fail("<compiler>", 0, 0, "internal error: " + msg, "");
  }
  static bool startsWith(const std::string& s, const std::string& pre) {
    return s.size() >= pre.size() && s.compare(0, pre.size(), pre) == 0;
  }
  static bool isListType(const std::string& t) { return startsWith(t, "list "); }
  static bool isMapType(const std::string& t) { return startsWith(t, "map str "); }
  static std::string elemType(const std::string& t) {
    if (isListType(t)) return t.substr(5);
    if (isMapType(t)) return t.substr(8);
    return "";
  }
  static bool isScalarType(const std::string& t) {
    return t == "int" || t == "float" || t == "bool";
  }
  static bool isComparison(const std::string& op) {
    return op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" ||
           op == ">=";
  }
  static std::string normOp(const std::string& op) {
    if (op == "+=") return "+";
    if (op == "-=") return "-";
    if (op == "*=") return "*";
    if (op == "/=") return "/";
    return op;
  }
  // Return/param type char: float -> f, void -> v, everything else i.
  static std::string typeChar(const std::string& t) {
    if (t == "float") return "f";
    if (t == "void" || t.empty()) return "v";
    return "i";
  }
  static int funcParamCount(const WaNodePtr& fn) {
    if (fn->a > 0 && fn->a <= (int)fn->kids.size()) return fn->a;
    int n = 0;
    while (n < (int)fn->kids.size() && fn->kids[n]->kind == "Param") n++;
    return n;
  }
  std::string sigParams(const WaNodePtr& fn) {
    std::string out;
    int n = funcParamCount(fn);
    for (int i = 0; i < n; i++) out += typeChar(fn->kids[i]->decl);
    return out;
  }
  static std::vector<WaNodePtr> funcBody(const WaNodePtr& fn) {
    return bodyFrom(fn, funcParamCount(fn));
  }
  static std::vector<WaNodePtr> bodyFrom(const WaNodePtr& s, int startIdx) {
    std::vector<WaNodePtr> body;
    for (int i = startIdx; i < (int)s->kids.size(); i++) body.push_back(s->kids[i]);
    return body;
  }

  // IEEE-754 bits of a float (same exact scaling algorithm as
  // wasm.born's waFloatBits / the native cgFloatBits; -0.0 keeps its
  // sign bit through the a == 0 path).
  static int64_t floatBits(double f) {
    if (f != f) return (int64_t)9221120237041090560ULL;
    int64_t sign = 0;
    double a = f;
    if (f < 0.0) { sign = 1; a = 0.0 - f; }
    if (a == 0.0) return (int64_t)((uint64_t)sign << 63);
    if (a + a == a)
      return (int64_t)(((uint64_t)sign << 63) | 9218868437227405312ULL);
    int64_t e = 0;
    while (a >= 2.0) { a = a / 2.0; e++; }
    while (a < 1.0) { a = a * 2.0; e--; }
    if (e >= -1022) {
      int64_t mant = (int64_t)((a - 1.0) * 4503599627370496.0);
      if (mant >= 4503599627370496LL) { mant = 0; e++; }
      return (int64_t)(((uint64_t)sign << 63) |
                       ((uint64_t)(e + 1023) << 52) | (uint64_t)mant);
    }
    double v = a;
    int64_t s = e + 1074;
    while (s > 0) { v = v * 2.0; s--; }
    while (s < 0) { v = v / 2.0; s++; }
    return (int64_t)(((uint64_t)sign << 63) | (uint64_t)(int64_t)v);
  }

  // ---------------------------------------------------------- byte emit
  void byte(int b) { code.push_back((uint8_t)(b & 255)); }
  static void ulebInto(std::vector<uint8_t>& buf, int64_t v) {
    uint64_t x = (uint64_t)v;
    for (;;) {
      uint8_t b = (uint8_t)(x & 127);
      x >>= 7;
      if (x == 0) { buf.push_back(b); break; }
      buf.push_back((uint8_t)(b | 128));
    }
  }
  void uleb(int64_t v) { ulebInto(code, v); }
  static void slebInto(std::vector<uint8_t>& buf, int64_t v) {
    int64_t x = v;
    for (;;) {
      uint8_t b = (uint8_t)(x & 127);
      x >>= 7;  // arithmetic shift, as Born bit.shr
      bool signBit = (b & 64) != 0;
      if ((x == 0 && !signBit) || (x == -1 && signBit)) {
        buf.push_back(b);
        break;
      }
      buf.push_back((uint8_t)(b | 128));
    }
  }
  void sleb(int64_t v) { slebInto(code, v); }
  // Fixed-width padded LEB placeholders that relocs patch in place.
  void padUleb(int width) {
    for (int i = 0; i < width - 1; i++) code.push_back(128);
    code.push_back(0);
  }
  static void patchUleb(std::vector<uint8_t>& bytes, int64_t off, int64_t v,
                        int width) {
    uint64_t x = (uint64_t)v;
    for (int i = 0; i < width; i++) {
      uint8_t b = (uint8_t)(x & 127);
      x >>= 7;
      if (i < width - 1) b = (uint8_t)(b | 128);
      bytes[(size_t)off + i] = b;
    }
  }
  static void patchSleb(std::vector<uint8_t>& bytes, int64_t off, int64_t v,
                        int width) {
    int64_t x = v;
    for (int i = 0; i < width; i++) {
      uint8_t b = (uint8_t)(x & 127);
      x >>= 7;
      if (i < width - 1) b = (uint8_t)(b | 128);
      bytes[(size_t)off + i] = b;
    }
  }
  void i32Const(int64_t v) { byte(65); sleb(v); }
  void i64Const(int64_t v) { byte(66); sleb(v); }
  // i64.const / i32.const whose value is a data address (reloc).
  void dataAddr64(const std::string& label, int64_t addend) {
    byte(66);
    WaReloc r;
    r.patchOff = (int64_t)code.size(); r.kind = 1; r.targetSec = 1;
    r.addend = addend; r.targetName = "d:" + label;
    curRelocs.push_back(r);
    padUleb(10);
  }
  void dataAddr32(const std::string& label, int64_t addend) {
    byte(65);
    WaReloc r;
    r.patchOff = (int64_t)code.size(); r.kind = 2; r.targetSec = 1;
    r.addend = addend; r.targetName = "d:" + label;
    curRelocs.push_back(r);
    padUleb(5);
  }
  // call / return_call with a reloc. targetName is "f:name" (Born
  // function), "r:name" (runtime symbol) or "" for a host import
  // (kind 3, importName set).
  void callReloc(int opcode, int kind, const std::string& targetName,
                 const std::string& importName) {
    byte(opcode);
    WaReloc r;
    r.patchOff = (int64_t)code.size(); r.kind = kind;
    r.targetSec = kind == 3 ? 2 : 0;
    r.importName = importName; r.targetName = targetName;
    curRelocs.push_back(r);
    padUleb(5);
  }

  // ---------------------------------------------------------- data area
  // Data is kept as one byte list per label (no copying: const-list
  // blobs in the compiler's own tables are megabytes). Alignment
  // padding is appended to the previous part, so part lengths match
  // label offset differences exactly.
  std::string addData(std::vector<uint8_t> bytes) {
    int64_t pad = dataLen % 8;
    if (pad != 0) {
      pad = 8 - pad;
      auto& prev = dataParts.back();
      for (int64_t i = 0; i < pad; i++) prev.push_back(0);
      dataLen += pad;
    }
    std::string name = "data" + std::to_string(dataLabelNames.size());
    dataLabels[name] = dataLen;
    dataLabelNames.push_back(name);
    dataLen += (int64_t)bytes.size();
    dataParts.push_back(std::move(bytes));
    return name;
  }
  std::string stringLiteral(const std::string& s) {
    auto it = strLits.find(s);
    if (it != strLits.end()) return it->second;
    std::vector<uint8_t> obj;
    uint64_t n = s.size();
    for (int i = 0; i < 8; i++) obj.push_back((uint8_t)((n >> (i * 8)) & 255));
    for (char c : s) obj.push_back((uint8_t)c);
    obj.push_back(0);
    std::string name = addData(std::move(obj));
    strLits[s] = name;
    return name;
  }
  std::string cstrData(const std::string& s) {
    auto it = cstrs.find(s);
    if (it != cstrs.end()) return it->second;
    std::vector<uint8_t> obj;
    for (char c : s) obj.push_back((uint8_t)c);
    obj.push_back(0);
    std::string name = addData(std::move(obj));
    cstrs[s] = name;
    return name;
  }
  static int recordNoscanFlag(const WaNodePtr& rec) {
    for (auto& f : rec->kids)
      if (!isScalarType(f->decl)) return 0;
    return 8;
  }
  int fieldIndex(const std::string& recordType, const std::string& field) {
    auto it = recordIndex.find(recordType);
    if (it == recordIndex.end()) internal("unknown record " + recordType);
    auto& rec = prog.records[it->second];
    for (int i = 0; i < (int)rec->kids.size(); i++)
      if (rec->kids[i]->name == field) return i;
    internal("unknown field " + field);
  }
  std::string fieldType(const std::string& recordType, const std::string& field) {
    auto& rec = prog.records[recordIndex[recordType]];
    return rec->kids[fieldIndex(recordType, field)]->decl;
  }

  // ---------------------------------------------------------- symbols
  std::string symKindOf(int sym) const {
    if (sym >= 0 && sym < (int)symKind.size()) return symKind[sym];
    return "";
  }
  int localIdxOf(int sym, const std::string& name) {
    auto it = localIndex.find(std::to_string(sym));
    if (it != localIndex.end()) return it->second;
    if (!name.empty()) {
      auto it2 = localByName.find(name);
      if (it2 != localByName.end()) return it2->second;
    }
    return -1;
  }
  int globalIdxOf(int sym, const std::string& name) {
    if (sym >= 0) {
      auto it = globalBySym.find(std::to_string(sym));
      if (it != globalBySym.end()) return it->second;
    }
    if (!name.empty()) {
      auto it = globalByName.find(name);
      if (it != globalByName.end()) return it->second;
    }
    return -1;
  }
  bool isGlobalSym(int sym, const std::string& name) {
    if (sym >= 0 && symKindOf(sym) == "global") return true;
    return localIdxOf(sym, name) < 0 && globalIdxOf(sym, name) >= 0;
  }
  int addLocal(int sym, const std::string& name) {
    auto it = localIndex.find(std::to_string(sym));
    if (it != localIndex.end()) return it->second;
    int idx = (int)localSyms.size();
    localSyms.push_back(sym);
    localNames.push_back(name);
    localIndex[std::to_string(sym)] = idx;
    if (!name.empty() && !localByName.count(name)) localByName[name] = idx;
    return idx;
  }
  int pseudoSym() { return --pseudoCtr; }
  // Hidden loop variables recorded by the checker in Node.strs
  // ("$end:<id>" etc), same encoding the native backend reads. If a
  // node lacks them, create pseudo-locals and record them the same
  // way so generation finds them.
  int loopHidden(const WaNodePtr& s, const std::string& hiddenName) {
    std::string prefix = hiddenName + ":";
    for (auto& entry : s->strs)
      if (startsWith(entry, prefix))
        return std::stoi(entry.substr(prefix.size()));
    int sym = -100000 - loopOrdinal * 8;
    loopOrdinal++;
    s->strs.push_back(prefix + std::to_string(sym));
    return sym;
  }
  static bool isStmtKind(const std::string& kind) {
    return kind == "VarDecl" || kind == "Assign" || kind == "CompoundAssign" ||
           kind == "Out" || kind == "ExprStmt" || kind == "If" ||
           kind == "While" || kind == "ForRange" || kind == "ForList" ||
           kind == "Break" || kind == "Continue" || kind == "Ret" ||
           kind == "Try" || kind == "Fail" || kind == "Else" || kind == "ElseIf";
  }
  // Add a local for every non-global Ident in an expression (the
  // optimizer may reference locals whose declaration the statement
  // scan already added; this also catches its synthesized temps).
  void scanExprUses(const WaNodePtr& e) {
    std::vector<WaNodePtr> stack = {e};
    int top = 1;
    while (top > 0) {
      top--;
      WaNodePtr cur = stack[top];
      if (cur->kind == "Ident" && cur->sym >= 0 &&
          symKindOf(cur->sym) != "global")
        addLocal(cur->sym, cur->name);
      for (auto& kid : cur->kids) {
        if (!isStmtKind(kid->kind)) {
          if (top < (int)stack.size()) stack[top] = kid;
          else stack.push_back(kid);
          top++;
        }
      }
    }
  }
  void scanStmt(const WaNodePtr& s) {
    if (s->kind == "VarDecl") {
      int sym = s->sym;
      if (sym < 0) { sym = pseudoSym(); s->sym = sym; }
      addLocal(sym, s->name);
      for (auto& kid : s->kids) scanExprUses(kid);
      return;
    }
    if (s->kind == "ForRange") {
      int lsym = s->sym;
      if (lsym < 0) { lsym = pseudoSym(); s->sym = lsym; }
      addLocal(lsym, s->name);
      addLocal(loopHidden(s, "$end"), "$end");
      if (!s->kids.empty()) scanExprUses(s->kids[0]);
      if (s->kids.size() > 1) scanExprUses(s->kids[1]);
      for (auto& stmt : bodyFrom(s, 2)) scanStmt(stmt);
      return;
    }
    if (s->kind == "ForList") {
      int lsym = s->sym;
      if (lsym < 0) { lsym = pseudoSym(); s->sym = lsym; }
      addLocal(lsym, s->name);
      addLocal(loopHidden(s, "$index"), "$index");
      addLocal(loopHidden(s, "$list"), "$list");
      addLocal(loopHidden(s, "$len"), "$len");
      addLocal(loopHidden(s, "$elems"), "$elems");
      if (!s->kids.empty()) scanExprUses(s->kids[0]);
      for (auto& stmt : bodyFrom(s, 1)) scanStmt(stmt);
      return;
    }
    if (s->kind == "Try") {
      // Try frame slot index rides in node.b (free for codegen).
      s->b = tryCount;
      tryCount++;
      for (auto& kid : s->kids) {
        if (kid->kind == "Else") {
          int esym = s->sym;
          if (esym < 0) { esym = pseudoSym(); s->sym = esym; }
          addLocal(esym, s->name);
          for (auto& ek : kid->kids) scanStmt(ek);
        } else {
          scanStmt(kid);
        }
      }
      return;
    }
    for (auto& kid : s->kids) {
      if (isStmtKind(kid->kind)) scanStmt(kid);
      else scanExprUses(kid);
    }
  }

  // ---------------------------------------------------------- temp need
  // Upper bound on expression temp slots the generator uses for a
  // node, mirroring the evaluation strategy below (subresults that
  // survive a call sit in temp slots). Overestimating is harmless;
  // acquireTemp internal-errors if the bound is ever exceeded, so
  // a bug here fails the compile instead of corrupting a frame.
  int argsTemps(const std::vector<WaNodePtr>& args) {
    int need = (int)args.size();
    for (int i = 0; i < (int)args.size(); i++)
      need = std::max(need, i + 1 + exprTemps(args[i]));
    return need;
  }
  int exprTemps(const WaNodePtr& e) {
    if (e->kind == "IntLit" || e->kind == "FloatLit" || e->kind == "BoolLit")
      return 0;
    if (e->kind == "StrLit" || e->kind == "Ident" || e->kind == "ModuleConst")
      return 0;
    if (e->kind == "Unary" || e->kind == "Ask") {
      if (!e->kids.empty()) return exprTemps(e->kids[0]) + 1;
      return 1;
    }
    if (e->kind == "Binary") {
      if (e->name == "and" || e->name == "or")
        return std::max(exprTemps(e->kids[0]), exprTemps(e->kids[1])) + 1;
      int need = 2;
      WaNodePtr cur = e;
      while (cur->kind == "Binary" && cur->name != "and" && cur->name != "or") {
        need = std::max(need, 2 + exprTemps(cur->kids[1]));
        cur = cur->kids[0];
      }
      return std::max(need, 1 + exprTemps(cur));
    }
    if (e->kind == "Cond") {
      int need = 0;
      for (auto& kid : e->kids) need = std::max(need, exprTemps(kid));
      return need + 1;
    }
    if (e->kind == "Interp") {
      int need = 2;
      for (auto& kid : e->kids) need = std::max(need, 2 + exprTemps(kid));
      return need;
    }
    if (e->kind == "ListLit") {
      if (e->kids.size() >= 4 && isConstList(e)) return 4;
      int need = 2;
      for (auto& kid : e->kids) need = std::max(need, 2 + exprTemps(kid));
      return need;
    }
    if (e->kind == "RecordLit") {
      int need = 3;
      for (auto& kid : e->kids) need = std::max(need, 2 + exprTemps(kid));
      return need;
    }
    if (e->kind == "Field" || e->kind == "Index") {
      int need = 2;
      WaNodePtr cur = e;
      while (cur->kind == "Field" || cur->kind == "Index") {
        if (cur->kind == "Index")
          need = std::max(need, 2 + exprTemps(cur->kids[1]));
        cur = cur->kids[0];
      }
      return std::max(need, 1 + exprTemps(cur));
    }
    if (e->kind == "Call" || e->kind == "ModuleCall")
      return argsTemps(e->kids) + 4;
    int need = 1;
    for (auto& kid : e->kids)
      if (!isStmtKind(kid->kind)) need = std::max(need, 1 + exprTemps(kid));
    return need;
  }
  static bool isConstList(const WaNodePtr& e) {
    for (auto& item : e->kids)
      if (item->kind != "IntLit" && item->kind != "BoolLit" &&
          item->kind != "FloatLit")
        return false;
    return true;
  }
  int stmtTemps(const WaNodePtr& s) {
    int need = 2;
    if (s->kind == "Assign" || s->kind == "CompoundAssign") {
      need = 4;
      for (int i = 0; i < (int)s->kids.size(); i++)
        need = std::max(need, i + 2 + exprTemps(s->kids[i]));
      return need;
    }
    for (auto& kid : s->kids) {
      if (isStmtKind(kid->kind)) need = std::max(need, stmtTemps(kid));
      else need = std::max(need, 1 + exprTemps(kid));
    }
    return need;
  }
  int bodyTemps(const std::vector<WaNodePtr>& body) {
    int need = 8;
    for (auto& s : body) need = std::max(need, stmtTemps(s));
    return need + 4;
  }

  // ---------------------------------------------------------- frame emit
  // Wasm locals: params, then FP (i32 frame pointer), CTR (i32
  // zeroing counter), TMP (i64 scratch). TMP only holds a value
  // across call-free sequences.
  int fpLocal() const { return paramCount; }
  int ctrLocal() const { return paramCount + 1; }
  int tmpLocal() const { return paramCount + 2; }
  void slotLoad(int slot) {
    byte(32); uleb(fpLocal()); byte(41); uleb(3); uleb((int64_t)slot * 8);
  }
  void slotStore(int slot) {
    // Stack: [value]. Address must be under it, so go through TMP.
    byte(33); uleb(tmpLocal());
    byte(32); uleb(fpLocal());
    byte(32); uleb(tmpLocal());
    byte(55); uleb(3); uleb((int64_t)slot * 8);
  }
  int tempSlot(int tempIdx) const { return tempBase + tempIdx; }
  void loadTemp(int tempIdx) {
    if (tempIdx < 0 || tempIdx >= tempCount)
      internal("expression temp overflow in " + funcName);
    slotLoad(tempSlot(tempIdx));
  }
  void storeTemp(int tempIdx) {
    if (tempIdx < 0 || tempIdx >= tempCount)
      internal("expression temp overflow in " + funcName);
    slotStore(tempSlot(tempIdx));
  }
  int acquireTemp() {
    int idx = tempDepth;
    if (idx >= tempCount) internal("expression temp overflow in " + funcName);
    tempDepth++;
    return idx;
  }
  void loadSym(int sym, const std::string& name) {
    int gi = globalIdxOf(sym, name);
    int li = localIdxOf(sym, name);
    if (li >= 0 && (sym < 0 || gi < 0 || symKindOf(sym) != "global")) {
      slotLoad(li);
      return;
    }
    if (gi >= 0) {
      dataAddr32("globals", (int64_t)gi * 8);
      byte(41); uleb(3); uleb(0);
      return;
    }
    internal("unknown symbol " + name);
  }
  void storeSym(int sym, const std::string& name) {
    int gi = globalIdxOf(sym, name);
    int li = localIdxOf(sym, name);
    if (li >= 0 && (sym < 0 || gi < 0 || symKindOf(sym) != "global")) {
      slotStore(li);
      return;
    }
    if (gi >= 0) {
      byte(33); uleb(tmpLocal());
      dataAddr32("globals", (int64_t)gi * 8);
      byte(32); uleb(tmpLocal());
      byte(55); uleb(3); uleb(0);
      return;
    }
    internal("unknown symbol " + name);
  }
  void convert(const std::string& fromType, const std::string& toType) {
    if (fromType == "int" && toType == "float") { byte(185); byte(189); }
  }
  void restoreFrame() {
    byte(32); uleb(fpLocal()); i32Const(frameSize); byte(106);
    byte(36); uleb(0);
    byte(35); uleb(2); i32Const(1); byte(107);
    byte(36); uleb(2);
  }
  // Return a dummy value (fail propagation / fallthrough). Entry
  // dummy is exit code 1 for fail, 0 for fallthrough: the caller
  // passes which.
  void emitDummyReturn(int entryCode) {
    restoreFrame();
    if (inEntry) i32Const(entryCode);
    else if (returnType == "float") { i64Const(0); byte(191); }
    else if (returnType != "void") i64Const(0);
    byte(15);
  }
  // After a call that can fail: if the fail flag is set, branch to
  // the innermost try handler or return a dummy to the caller.
  void failCheck() {
    byte(35); uleb(1); byte(4); byte(64);
    depth++;
    if (tryDepth > 0) {
      byte(12); uleb(depth - catchDepths[tryDepth - 1]);
    } else {
      emitDummyReturn(1);
    }
    depth--;
    byte(11);
  }
  void prologue() {
    // FP = sp - frameSize; overflow if FP < 0x1800000 or depth full.
    byte(35); uleb(0); i32Const(frameSize); byte(107);
    byte(33); uleb(fpLocal());
    byte(32); uleb(fpLocal()); i32Const(25165824); byte(73);
    byte(35); uleb(2); i32Const(100000); byte(79);
    byte(114); byte(4); byte(64);
    callReloc(16, 0, "r:rt_stack_overflow", "");
    byte(0); byte(11);
    byte(32); uleb(fpLocal()); byte(36); uleb(0);
    byte(35); uleb(2); i32Const(1); byte(106); byte(36); uleb(2);
    // Zero all slots (frame memory may be reused).
    if (slotCount <= 24) {
      for (int slot = 0; slot < slotCount; slot++) {
        byte(32); uleb(fpLocal()); i64Const(0);
        byte(55); uleb(3); uleb((int64_t)slot * 8);
      }
    } else {
      i32Const(0); byte(33); uleb(ctrLocal());
      byte(2); byte(64); byte(3); byte(64);
      byte(32); uleb(ctrLocal()); i32Const(slotCount); byte(79);
      byte(13); uleb(1);
      byte(32); uleb(fpLocal());
      byte(32); uleb(ctrLocal()); i32Const(8); byte(108); byte(106);
      i64Const(0); byte(55); uleb(3); uleb(0);
      byte(32); uleb(ctrLocal()); i32Const(1); byte(106);
      byte(33); uleb(ctrLocal());
      byte(12); uleb(0); byte(11); byte(11);
    }
    // Store params into their slots (float params as bits).
    for (int i = 0; i < paramCount; i++) {
      byte(32); uleb(fpLocal());
      byte(32); uleb(i);
      if (paramTypes[i] == "float") byte(189);
      byte(55); uleb(3); uleb((int64_t)i * 8);
    }
  }

  // ---------------------------------------------------------- calls
  // Arguments sit in consecutive temp slots starting at baseTemp;
  // paramCode chars: i = i64, f = f64 (bits in slot), j = i32 (host
  // imports). Result is left as i64 bits (void leaves a dummy 0).
  void loadCallArgs(int baseTemp, const std::string& paramCode) {
    for (int i = 0; i < (int)paramCode.size(); i++) {
      loadTemp(baseTemp + i);
      char c = paramCode[i];
      if (c == 'f') byte(191);
      else if (c == 'j') byte(167);
    }
  }
  void callFinish(const std::string& retChar, bool canFail) {
    if (retChar == "f") byte(189);
    else if (retChar == "j") byte(172);
    else if (retChar == "v") i64Const(0);
    if (canFail) failCheck();
  }
  void callRtAt(const std::string& name, int baseTemp,
                const std::string& paramCode, const std::string& retChar,
                bool canFail) {
    loadCallArgs(baseTemp, paramCode);
    callReloc(16, 0, "r:" + name, "");
    callFinish(retChar, canFail);
  }
  void callFuncAt(const std::string& name, int baseTemp,
                  const std::string& paramCode, const std::string& retChar) {
    loadCallArgs(baseTemp, paramCode);
    callReloc(16, 0, "f:" + name, "");
    callFinish(retChar, true);
  }
  void callImportAt(const std::string& name, int baseTemp,
                    const std::string& paramCode, const std::string& retChar) {
    loadCallArgs(baseTemp, paramCode);
    callReloc(16, 3, "", name);
    callFinish(retChar, false);
  }
  // Evaluate args left to right into consecutive temps (each arg's
  // own temps go above the args already held). types[i] is the
  // declared param type for int->float conversion. Returns the base
  // temp; tempDepth is left at base + len(args).
  int evalArgs(const std::vector<WaNodePtr>& args,
               const std::vector<std::string>& types) {
    int base = tempDepth;
    for (int i = 0; i < (int)args.size(); i++) {
      tempDepth = base + i + 1;
      genExpr(args[i]);
      if (i < (int)types.size()) convert(args[i]->typ, types[i]);
      storeTemp(base + i);
    }
    tempDepth = base + (int)args.size();
    return base;
  }
  static std::vector<std::string> typesFromCode(const std::string& paramCode) {
    std::vector<std::string> types;
    for (char c : paramCode) types.push_back(c == 'f' ? "float" : "int");
    return types;
  }
  // Evaluate args and call a runtime function by mapping-table code.
  void rtCallExpr(const std::string& name, const std::vector<WaNodePtr>& args,
                  const std::string& paramCode, const std::string& retChar) {
    int base = evalArgs(args, typesFromCode(paramCode));
    callRtAt(name, base, paramCode, retChar, true);
    tempDepth = base;
  }
  void runtimeError(const std::string& msg) {
    int base = acquireTemp();
    dataAddr64(cstrData(msg), 0);
    storeTemp(base);
    callRtAt("rt_error", base, "i", "v", true);
    byte(26); byte(0);
    tempDepth = base;
  }


  // ---------------------------------------------------------- expressions
  // Result is always i64 on the operand stack (float as bits).
  void genStrValue(const WaNodePtr& e) {
    genExpr(e);
    if (e->typ == "str") return;
    int base = acquireTemp();
    storeTemp(base);
    if (e->typ == "int") callRtAt("rt_int_str", base, "i", "i", true);
    else if (e->typ == "float") callRtAt("rt_float_str", base, "f", "i", true);
    else if (e->typ == "bool") callRtAt("rt_bool_str", base, "i", "i", true);
    else internal("string value of non-scalar type " + e->typ);
    tempDepth = base;
  }
  void genInterp(const WaNodePtr& e) {
    int acc = acquireTemp();
    bool first = true;
    if (e->strs.empty()) {
      if (e->kids.empty()) {
        dataAddr64(stringLiteral(""), 0);
        tempDepth = acc;
        return;
      }
      for (auto& kid : e->kids) {
        tempDepth = acc + 1;
        if (kid->kind == "StrLit") dataAddr64(stringLiteral(kid->sval), 0);
        else genStrValue(kid);
        if (first) {
          storeTemp(acc);
          first = false;
        } else {
          storeTemp(acc + 1);
          tempDepth = acc + 2;
          callRtAt("rt_str_concat", acc, "ii", "i", true);
          storeTemp(acc);
        }
      }
    } else {
      bool aligned = e->kids.size() == e->strs.size();
      int exprIdx = 0;
      for (int j = 0; j < (int)e->strs.size(); j++) {
        const std::string& part = e->strs[j];
        tempDepth = acc + 1;
        if (startsWith(part, "t:")) {
          std::string text = part.substr(2);
          if (!first && text.empty()) continue;
          dataAddr64(stringLiteral(text), 0);
        } else {
          WaNodePtr sub = aligned ? e->kids[j] : e->kids[exprIdx];
          exprIdx++;
          genStrValue(sub);
        }
        if (first) {
          storeTemp(acc);
          first = false;
        } else {
          storeTemp(acc + 1);
          tempDepth = acc + 2;
          callRtAt("rt_str_concat", acc, "ii", "i", true);
          storeTemp(acc);
        }
      }
      if (first) {
        dataAddr64(stringLiteral(""), 0);
        storeTemp(acc);
      }
    }
    loadTemp(acc);
    tempDepth = acc;
  }
  void genConstListLit(const WaNodePtr& e) {
    std::string elem = elemType(e->typ);
    std::vector<uint8_t> blob;
    for (auto& item : e->kids) {
      int64_t v = item->ival;
      if (item->kind == "FloatLit") v = floatBits(item->fval);
      else if (elem == "float") v = floatBits((double)item->ival);
      for (int i = 0; i < 8; i++)
        blob.push_back((uint8_t)(((uint64_t)v >> (i * 8)) & 255));
    }
    std::string blobLabel = addData(std::move(blob));
    int64_t cap = (int64_t)e->kids.size();
    if (cap < 4) cap = 4;
    int base = tempDepth;
    tempDepth = base + 4;
    i64Const(cap);
    storeTemp(base + 1);
    callRtAt("rt_list_new_noscan", base + 1, "i", "i", true);
    storeTemp(base);
    // list.len = n; elems = list.elems
    loadTemp(base); byte(167); i64Const((int64_t)e->kids.size());
    byte(55); uleb(3); uleb(0);
    loadTemp(base); byte(167); byte(41); uleb(3); uleb(16);
    storeTemp(base + 1);
    dataAddr64(blobLabel, 0);
    storeTemp(base + 2);
    i64Const(0);
    storeTemp(base + 3);
    // Copy loop: elems[i] = blob[i].
    byte(2); byte(64); byte(3); byte(64);
    loadTemp(base + 3); i64Const((int64_t)e->kids.size()); byte(89);
    byte(13); uleb(1);
    loadTemp(base + 1); loadTemp(base + 3); i64Const(8); byte(126);
    byte(124); byte(167);
    loadTemp(base + 2); loadTemp(base + 3); i64Const(8); byte(126);
    byte(124); byte(167);
    byte(41); uleb(3); uleb(0);
    byte(55); uleb(3); uleb(0);
    loadTemp(base + 3); i64Const(1); byte(124);
    storeTemp(base + 3);
    byte(12); uleb(0); byte(11); byte(11);
    loadTemp(base);
    tempDepth = base;
  }
  void genListLit(const WaNodePtr& e) {
    if (e->kids.size() >= 4 && isConstList(e)) { genConstListLit(e); return; }
    int64_t cap = (int64_t)e->kids.size();
    if (cap < 4) cap = 4;
    std::string elem = elemType(e->typ);
    if (elem.empty()) elem = "int";
    int base = acquireTemp();
    i64Const(cap);
    storeTemp(base + 1);
    tempDepth = base + 2;
    if (isScalarType(elem))
      callRtAt("rt_list_new_noscan", base + 1, "i", "i", true);
    else
      callRtAt("rt_list_new", base + 1, "i", "i", true);
    storeTemp(base);
    for (auto& item : e->kids) {
      tempDepth = base + 2;
      genExpr(item);
      convert(item->typ, elem);
      storeTemp(base + 1);
      tempDepth = base + 2;
      callRtAt("rt_list_push", base, "ii", "v", true);
      byte(26);
    }
    loadTemp(base);
    tempDepth = base;
  }
  void genRecordLit(const WaNodePtr& e) {
    if (!recordIndex.count(e->name)) internal("unknown record " + e->name);
    WaNodePtr rec = prog.records[recordIndex[e->name]];
    int base = acquireTemp();
    i64Const((int64_t)rec->kids.size() * 8);
    storeTemp(base + 1);
    i64Const(recordNoscanFlag(rec));
    storeTemp(base + 2);
    tempDepth = base + 3;
    callRtAt("rt_alloc2", base + 1, "ii", "i", true);
    storeTemp(base);
    // Zero every field before evaluating values, so a GC during a
    // field evaluation never scans stale pointers.
    for (int i = 0; i < (int)rec->kids.size(); i++) {
      loadTemp(base); byte(167); i64Const(0);
      byte(55); uleb(3); uleb((int64_t)i * 8);
    }
    for (int j = 0; j < (int)e->kids.size(); j++) {
      std::string fname = j < (int)e->strs.size() ? e->strs[j] : "";
      int idx = fieldIndex(e->name, fname);
      tempDepth = base + 1;
      genExpr(e->kids[j]);
      convert(e->kids[j]->typ, rec->kids[idx]->decl);
      byte(33); uleb(tmpLocal());
      loadTemp(base); byte(167);
      byte(32); uleb(tmpLocal());
      byte(55); uleb(3); uleb((int64_t)idx * 8);
    }
    loadTemp(base);
    tempDepth = base;
  }
  void genDefaultValue(const std::string& t) {
    if (t == "str") {
      dataAddr64(stringLiteral(""), 0);
    } else if (isListType(t)) {
      int base = acquireTemp();
      i64Const(4);
      storeTemp(base);
      tempDepth = base + 1;
      if (isScalarType(elemType(t)))
        callRtAt("rt_list_new_noscan", base, "i", "i", true);
      else
        callRtAt("rt_list_new", base, "i", "i", true);
      tempDepth = base;
    } else if (isMapType(t)) {
      callRtAt("rt_map_new", tempDepth, "", "i", true);
    } else if (recordIndex.count(t)) {
      WaNodePtr rec = prog.records[recordIndex[t]];
      int base = acquireTemp();
      i64Const((int64_t)rec->kids.size() * 8);
      storeTemp(base + 1);
      i64Const(recordNoscanFlag(rec));
      storeTemp(base + 2);
      tempDepth = base + 3;
      callRtAt("rt_alloc2", base + 1, "ii", "i", true);
      storeTemp(base);
      for (int i = 0; i < (int)rec->kids.size(); i++) {
        loadTemp(base); byte(167); i64Const(0);
        byte(55); uleb(3); uleb((int64_t)i * 8);
      }
      loadTemp(base);
      tempDepth = base;
    } else {
      i64Const(0);
    }
  }
  // Stack: [left, right] i64 -> i64 bool.
  void genIntCompare(const std::string& op) {
    if (op == "==") byte(81);
    else if (op == "!=") byte(82);
    else if (op == "<") byte(83);
    else if (op == ">") byte(85);
    else if (op == "<=") byte(87);
    else byte(89);
    byte(173);
  }
  // Combine acc (left, in temp acc) with right (temp acc+1) for a
  // non-logic binary node; result stored back to acc.
  void genBinaryCombine(const WaNodePtr& e, int acc) {
    const std::string& op = e->name;
    const std::string& lt = e->kids[0]->typ;
    const std::string& rt = e->kids[1]->typ;
    if (lt == "str" && rt == "str") {
      tempDepth = acc + 2;
      if (op == "+") {
        callRtAt("rt_str_concat", acc, "ii", "i", true);
      } else {
        callRtAt("rt_str_cmp", acc, "ii", "i", true);
        i64Const(0);
        genIntCompare(op);
      }
      storeTemp(acc);
      return;
    }
    bool floatOp = lt == "float" || rt == "float";
    if (floatOp) {
      if (lt == "int") {
        loadTemp(acc); convert("int", "float"); storeTemp(acc);
      }
      if (rt == "int") {
        loadTemp(acc + 1); convert("int", "float"); storeTemp(acc + 1);
      }
      if (isComparison(op)) {
        loadTemp(acc); byte(191); loadTemp(acc + 1); byte(191);
        if (op == "==") byte(97);
        else if (op == "!=") byte(98);
        else if (op == "<") byte(99);
        else if (op == ">") byte(100);
        else if (op == "<=") byte(101);
        else byte(102);
        byte(173);
        storeTemp(acc);
        return;
      }
      if (op == "/") {
        loadTemp(acc + 1); i64Const(1); byte(134); byte(80);
        byte(4); byte(64);
        depth++;
        runtimeError("division by zero");
        depth--;
        byte(11);
      }
      loadTemp(acc); byte(191); loadTemp(acc + 1); byte(191);
      if (op == "+") byte(160);
      else if (op == "-") byte(161);
      else if (op == "*") byte(162);
      else byte(163);
      byte(189);
      storeTemp(acc);
      return;
    }
    if (isComparison(op)) {
      loadTemp(acc); loadTemp(acc + 1);
      genIntCompare(op);
      storeTemp(acc);
      return;
    }
    if (op == "/" || op == "%") {
      loadTemp(acc + 1); byte(80);
      byte(4); byte(64);
      depth++;
      runtimeError("division by zero");
      depth--;
      byte(11);
      // INT64_MIN / -1 would trap in wasm; native wraps (div) and
      // gives 0 (mod). Mirror: divisor -1 -> -left or 0.
      loadTemp(acc + 1); i64Const(-1); byte(81);
      byte(4); byte(126);
      depth++;
      if (op == "%") {
        i64Const(0);
      } else {
        i64Const(0); loadTemp(acc); byte(125);
      }
      byte(5);
      loadTemp(acc); loadTemp(acc + 1);
      byte(op == "/" ? 127 : 129);
      depth--;
      byte(11);
      storeTemp(acc);
      return;
    }
    loadTemp(acc); loadTemp(acc + 1);
    if (op == "+") byte(124);
    else if (op == "-") byte(125);
    else if (op == "*") byte(126);
    else internal("unknown binary operator " + op);
    storeTemp(acc);
  }
  void genBinary(const WaNodePtr& e) {
    std::vector<WaNodePtr> spine;
    WaNodePtr cur = e;
    while (cur->kind == "Binary") {
      spine.push_back(cur);
      cur = cur->kids[0];
    }
    int acc = acquireTemp();
    tempDepth = acc + 1;
    genExpr(cur);
    storeTemp(acc);
    for (int i = (int)spine.size() - 1; i >= 0; i--) {
      WaNodePtr node = spine[i];
      if (node->name == "and" || node->name == "or") {
        loadTemp(acc); byte(167);
        byte(4); byte(126);
        depth++;
        if (node->name == "and") {
          tempDepth = acc + 1;
          genExpr(node->kids[1]);
          byte(5);
          i64Const(0);
        } else {
          i64Const(1);
          byte(5);
          tempDepth = acc + 1;
          genExpr(node->kids[1]);
        }
        depth--;
        byte(11);
        storeTemp(acc);
      } else {
        tempDepth = acc + 2;
        genExpr(node->kids[1]);
        storeTemp(acc + 1);
        genBinaryCombine(node, acc);
      }
    }
    loadTemp(acc);
    tempDepth = acc;
  }
  void genFieldIndex(const WaNodePtr& e) {
    std::vector<WaNodePtr> spine;
    WaNodePtr cur = e;
    while (cur->kind == "Field" || cur->kind == "Index") {
      spine.push_back(cur);
      cur = cur->kids[0];
    }
    int acc = acquireTemp();
    tempDepth = acc + 1;
    genExpr(cur);
    storeTemp(acc);
    for (int i = (int)spine.size() - 1; i >= 0; i--) {
      WaNodePtr node = spine[i];
      if (node->kind == "Field") {
        loadTemp(acc); byte(167);
        byte(41); uleb(3);
        uleb((int64_t)fieldIndex(node->kids[0]->typ, node->name) * 8);
        storeTemp(acc);
      } else {
        tempDepth = acc + 2;
        genExpr(node->kids[1]);
        storeTemp(acc + 1);
        if (node->kids[0]->typ == "str") {
          tempDepth = acc + 2;
          callRtAt("rt_str_index", acc, "ii", "i", true);
          storeTemp(acc);
        } else if (isMapType(node->kids[0]->typ)) {
          tempDepth = acc + 2;
          callRtAt("rt_map_get", acc, "ii", "i", true);
          storeTemp(acc);
        } else {
          // Unsigned bounds check: index >= len (covers negative).
          loadTemp(acc + 1);
          loadTemp(acc); byte(167); byte(41); uleb(3); uleb(0);
          byte(90);
          byte(4); byte(64);
          depth++;
          runtimeError("list index out of bounds");
          depth--;
          byte(11);
          loadTemp(acc); byte(167); byte(41); uleb(3); uleb(16);
          loadTemp(acc + 1); i64Const(8); byte(126); byte(124); byte(167);
          byte(41); uleb(3); uleb(0);
          storeTemp(acc);
        }
      }
    }
    loadTemp(acc);
    tempDepth = acc;
  }

  // ---------------------------------------------------------- module map
  // Module call -> "rtName|paramCode|retChar", mirroring the native
  // backend's module-call table. math.sqrt/abs/min/max/floor/ceil/
  // round are inlined in genModuleCall; net/gui/thread/server are
  // rejected at program level before generation.
  static std::string moduleRt(const std::string& key) {
    static const std::map<std::string, const char*> table = {
        {"fs.read", "rt_fs_read|i|i"},
        {"fs.write", "rt_fs_write|ii|i"},
        {"fs.append", "rt_fs_append|ii|i"},
        {"fs.exists", "rt_fs_exists|i|i"},
        {"fs.remove", "rt_fs_remove|i|i"},
        {"fs.list", "rt_fs_list|i|i"},
        {"fs.readBytes", "rt_fs_read_bytes|i|i"},
        {"fs.writeBytes", "rt_fs_write_bytes|ii|i"},
        {"fs.appendBytes", "rt_fs_append_bytes|ii|i"},
        {"fs.size", "rt_fs_size|i|i"},
        {"fs.isDir", "rt_fs_is_dir|i|i"},
        {"fs.mkdir", "rt_fs_mkdir|i|i"},
        {"fs.join", "rt_fs_join|ii|i"},
        {"fs.dirname", "rt_fs_dirname|i|i"},
        {"fs.basename", "rt_fs_basename|i|i"},
        {"fs.chmod", "rt_fs_chmod|ii|i"},
        {"math.pow", "rt_pow|ff|f"},
        {"math.sin", "rt_sin|f|f"},
        {"math.cos", "rt_cos|f|f"},
        {"time.now", "rt_time_now||i"},
        {"time.millis", "rt_time_millis||i"},
        {"time.sleep", "rt_time_sleep|i|v"},
        {"time.date", "rt_time_date||i"},
        {"json.valid", "rt_json_valid|i|i"},
        {"json.get", "rt_json_get|ii|i"},
        {"json.getInt", "rt_json_get_int|ii|i"},
        {"json.getFloat", "rt_json_get_float|ii|f"},
        {"json.getBool", "rt_json_get_bool|ii|i"},
        {"json.escape", "rt_json_escape|i|i"},
        {"json.quote", "rt_json_quote|i|i"},
        {"str.split", "rt_str_split|ii|i"},
        {"str.trim", "rt_str_trim|i|i"},
        {"str.contains", "rt_str_contains|ii|i"},
        {"str.replace", "rt_str_replace|iii|i"},
        {"str.upper", "rt_str_upper|i|i"},
        {"str.lower", "rt_str_lower|i|i"},
        {"str.startsWith", "rt_str_starts_with|ii|i"},
        {"str.endsWith", "rt_str_ends_with|ii|i"},
        {"str.join", "rt_str_join|ii|i"},
        {"str.byte", "rt_str_byte|ii|i"},
        {"str.char", "rt_str_char|i|i"},
        {"str.slice", "rt_str_slice|iii|i"},
        {"str.indexOf", "rt_str_index_of|ii|i"},
        {"str.repeat", "rt_str_repeat|ii|i"},
        {"str.charLen", "rt_str_char_len|i|i"},
        {"str.charAt", "rt_str_char_at|ii|i"},
        {"str.codePointAt", "rt_str_code_point_at|ii|i"},
        {"str.charSlice", "rt_str_char_slice|iii|i"},
        {"str.fromCodePoint", "rt_str_from_code_point|i|i"},
        {"str.validUtf8", "rt_str_valid_utf8|i|i"},
        {"str.reverse", "rt_str_reverse|i|i"},
        {"str.chars", "rt_str_chars|i|i"},
        {"str.indexOfChar", "rt_str_index_of_char|ii|i"},
        {"os.args", "rt_os_args||i"},
        {"os.exit", "rt_os_exit|i|v"},
        {"os.env", "rt_os_env|i|i"},
        {"os.name", "rt_os_name||i"},
        {"os.err", "rt_os_err|i|v"},
        {"os.cwd", "rt_os_cwd||i"},
        {"os.writeStdout", "rt_os_write_stdout|i|v"},
        {"os.readStdin", "rt_os_read_stdin|i|i"},
        {"os.run", "rt_os_run|i|i"},
        {"os.capture", "rt_os_capture|i|i"},
        {"bit.and", "rt_bit_and|ii|i"},
        {"bit.or", "rt_bit_or|ii|i"},
        {"bit.xor", "rt_bit_xor|ii|i"},
        {"bit.not", "rt_bit_not|i|i"},
        {"bit.shl", "rt_bit_shl|ii|i"},
        {"bit.shr", "rt_bit_shr|ii|i"},
        {"bit.ushr", "rt_bit_ushr|ii|i"},
        {"gc.collect", "rt_gc_collect||v"},
        {"gc.liveBytes", "rt_gc_live_bytes||i"},
        {"gc.heapUsed", "rt_gc_heap_used||i"},
        {"gc.collections", "rt_gc_collections||i"},
        {"gc.allocations", "rt_gc_allocations||i"},
        {"crypto.sha256", "rt_crypto_sha256|i|i"},
        {"crypto.sha256Bytes", "rt_crypto_sha256_bytes|i|i"},
        {"crypto.hmac", "rt_crypto_hmac|ii|i"},
        {"crypto.randomBytes", "rt_crypto_random_bytes|i|i"},
        {"crypto.hexEncode", "rt_crypto_hex_encode|i|i"},
        {"crypto.hexDecode", "rt_crypto_hex_decode|i|i"},
        {"crypto.base64Encode", "rt_crypto_base64_encode|i|i"},
        {"crypto.base64Decode", "rt_crypto_base64_decode|i|i"},
        {"crypto.base64EncodeBytes", "rt_crypto_base64_encode_bytes|i|i"},
        {"crypto.base64DecodeBytes", "rt_crypto_base64_decode_bytes|i|i"},
        {"db.open", "rt_db_open|i|i"},
        {"db.put", "rt_db_put|iiii|i"},
        {"db.get", "rt_db_get|iii|i"},
        {"db.has", "rt_db_has|iii|i"},
        {"db.delete", "rt_db_delete|iii|i"},
        {"db.keys", "rt_db_keys|ii|i"},
        {"db.count", "rt_db_count|ii|i"},
        {"db.tables", "rt_db_tables|i|i"},
        {"db.close", "rt_db_close|i|v"},
        {"regex.match", "rt_regex_match|ii|i"},
        {"regex.find", "rt_regex_find|ii|i"},
        {"regex.findAll", "rt_regex_find_all|ii|i"},
        {"regex.replace", "rt_regex_replace|iii|i"},
        {"regex.split", "rt_regex_split|ii|i"},
        {"zip.write", "rt_zip_write|iii|i"},
        {"zip.list", "rt_zip_list|i|i"},
        {"zip.read", "rt_zip_read|ii|i"},
        {"zip.has", "rt_zip_has|ii|i"},
        {"csv.parse", "rt_csv_parse|i|i"},
        {"csv.write", "rt_csv_write|i|i"},
        {"csv.parseLine", "rt_csv_parse_line|i|i"},
        {"csv.writeLine", "rt_csv_write_line|i|i"},
        {"game.clamp", "rt_game_clamp|fff|f"},
        {"game.lerp", "rt_game_lerp|fff|f"},
        {"game.distance", "rt_game_distance|ffff|f"},
        {"game.rectHit", "rt_game_rect_hit|ffffffff|i"},
        {"game.circleHit", "rt_game_circle_hit|ffffff|i"},
        {"gc.unpin", "rt_gc_unpin|i|i"},
        {"stream.openRead", "rt_stream_open_read|i|i"},
        {"stream.openWrite", "rt_stream_open_write|i|i"},
        {"stream.openAppend", "rt_stream_open_append|i|i"},
        {"stream.readLine", "rt_stream_read_line|i|i"},
        {"stream.readBytes", "rt_stream_read_bytes|ii|i"},
        {"stream.write", "rt_stream_write|ii|i"},
        {"stream.writeBytes", "rt_stream_write_bytes|ii|i"},
        {"stream.writeLine", "rt_stream_write_line|ii|i"},
        {"stream.flush", "rt_stream_flush|i|i"},
        {"stream.eof", "rt_stream_eof|i|i"},
        {"stream.close", "rt_stream_close|i|i"},
        {"big.fromInt", "rt_big_from_int|i|i"},
        {"big.add", "rt_big_add|ii|i"},
        {"big.sub", "rt_big_sub|ii|i"},
        {"big.mul", "rt_big_mul|ii|i"},
        {"big.div", "rt_big_div|ii|i"},
        {"big.mod", "rt_big_mod|ii|i"},
        {"big.cmp", "rt_big_cmp|ii|i"},
        {"big.pow", "rt_big_pow|ii|i"},
        {"dec.add", "rt_dec_add|ii|i"},
        {"dec.sub", "rt_dec_sub|ii|i"},
        {"dec.mul", "rt_dec_mul|ii|i"},
        {"dec.div", "rt_dec_div|iii|i"},
        {"dec.round", "rt_dec_round|ii|i"},
        {"dec.cmp", "rt_dec_cmp|ii|i"},
        {"math.gcd", "rt_math_gcd|ii|i"},
        {"math.lcm", "rt_math_lcm|ii|i"},
        {"math.sum", "rt_math_sum|i|f"},
        {"math.mean", "rt_math_mean|i|f"},
        {"math.median", "rt_math_median|i|f"},
        {"math.variance", "rt_math_variance|i|f"},
        {"math.stddev", "rt_math_stddev|i|f"},
        {"math.minOf", "rt_math_min_of|i|f"},
        {"math.maxOf", "rt_math_max_of|i|f"},
        {"math.fixed", "rt_math_fixed|fi|i"},
        {"math.grouped", "rt_math_grouped|i|i"},
        {"str.padLeft", "rt_str_pad_left|iii|i"},
        {"str.padRight", "rt_str_pad_right|iii|i"},
        {"str.center", "rt_str_center|iii|i"},
        {"str.graphemes", "rt_str_graphemes|i|i"},
        {"str.graphemeLen", "rt_str_grapheme_len|i|i"},
        {"str.graphemeSlice", "rt_str_grapheme_slice|iii|i"},
    };
    auto it = table.find(key);
    return it == table.end() ? "" : it->second;
  }
  // Host import for a raw.host* intrinsic (or sin/cos/pow):
  // "importName|wasmParamCode|wasmRetChar", j = i32.
  static std::string hostInfo(const std::string& name) {
    static const std::map<std::string, const char*> table = {
        {"hostWrite", "write|jjj|j"},
        {"hostReadStdin", "read_stdin|jj|j"},
        {"hostExit", "exit|j|v"},
        {"hostNowMs", "now_ms||i"},
        {"hostSleepMs", "sleep_ms|i|v"},
        {"hostFsOpenRead", "fs_open_read|jj|j"},
        {"hostFsRead", "fs_read|jjj|j"},
        {"hostFsOpenWrite", "fs_open_write|jjj|j"},
        {"hostFsWrite", "fs_write|jjj|j"},
        {"hostFsClose", "fs_close|j|v"},
        {"hostFsExists", "fs_exists|jj|j"},
        {"hostFsRemove", "fs_remove|jj|j"},
        {"hostFsSize", "fs_size|jj|i"},
        {"hostFsIsDir", "fs_is_dir|jj|j"},
        {"hostFsMkdir", "fs_mkdir|jj|j"},
        {"hostFsList", "fs_list|jjjj|j"},
        {"hostFsChmod", "fs_chmod|jjj|j"},
        {"hostArgCount", "arg_count||j"},
        {"hostArgLen", "arg_len|j|j"},
        {"hostArgCopy", "arg_copy|jjj|j"},
        {"hostEnvLen", "env_len|jj|j"},
        {"hostEnvCopy", "env_copy|jjjj|j"},
        {"hostCwdCopy", "cwd_copy|jj|j"},
        {"sin", "sin|f|f"},
        {"cos", "cos|f|f"},
        {"pow", "pow|ff|f"},
    };
    auto it = table.find(name);
    return it == table.end() ? "" : it->second;
  }
  static std::string split3(const std::string& s, int idx) {
    size_t first = s.find('|');
    size_t second = s.find('|', first + 1);
    if (idx == 0) return s.substr(0, first);
    if (idx == 1) return s.substr(first + 1, second - first - 1);
    return s.substr(second + 1);
  }
  static std::string moduleKey(const WaNodePtr& e) {
    if (!e->sval.empty()) return e->name + "." + e->sval;
    return e->name;
  }
  static std::string moduleConstName(const WaNodePtr& e) {
    if (!e->sval.empty()) return e->sval;
    size_t dot = e->name.find('.');
    if (dot != std::string::npos) return e->name.substr(dot + 1);
    return e->name;
  }
  // float -> int with native cvttsd2si edge semantics: NaN and
  // overflow above INT64_MAX give INT64_MIN (wasm trunc_sat would
  // give 0 / INT64_MAX); negative overflow saturates to INT64_MIN
  // in both. Stack: [float bits] -> [int].
  void genFloatToInt() {
    int base = acquireTemp();
    storeTemp(base);
    loadTemp(base); byte(191);
    byte(252); uleb(6);
    storeTemp(base + 1);
    // Invalid if NaN (x != x) or x >= 2^63.
    loadTemp(base); byte(191); loadTemp(base); byte(191); byte(98);
    loadTemp(base); byte(191);
    i64Const(4890909195324358656LL); byte(191); byte(102);
    byte(114);
    byte(4); byte(126);
    depth++;
    i64Const(INT64_MIN);
    byte(5);
    loadTemp(base + 1);
    depth--;
    byte(11);
    tempDepth = base;
  }
  void genCall(const WaNodePtr& e) {
    const std::string& name = e->name;
    if (name == "len") {
      genExpr(e->kids[0]);
      byte(167); byte(41); uleb(3); uleb(0);
      return;
    }
    if (name == "lastError") {
      callRtAt("rt_last_error", tempDepth, "", "i", false);
      return;
    }
    if (name == "map") {
      callRtAt("rt_map_new", tempDepth, "", "i", true);
      return;
    }
    if (name == "has" || name == "erase") {
      rtCallExpr(name == "has" ? "rt_map_has" : "rt_map_erase", e->kids, "ii",
                 "i");
      return;
    }
    if (name == "keys") {
      rtCallExpr("rt_map_keys", e->kids, "i", "i");
      return;
    }
    if (name == "sort") {
      int base = acquireTemp();
      tempDepth = base + 2;
      genExpr(e->kids[0]);
      storeTemp(base);
      std::string ek = elemType(e->kids[0]->typ);
      int kind = ek == "float" ? 1 : ek == "str" ? 2 : 0;
      i64Const(kind);
      storeTemp(base + 1);
      tempDepth = base + 2;
      callRtAt("rt_list_sort", base, "ii", "v", true);
      tempDepth = base;
      return;
    }
    if (name == "push") {
      std::vector<std::string> types = {e->kids[0]->typ,
                                        elemType(e->kids[0]->typ)};
      int base = evalArgs(e->kids, types);
      callRtAt("rt_list_push", base, "ii", "v", true);
      tempDepth = base;
      return;
    }
    if (name == "int" || name == "float" || name == "str") {
      const std::string& from = e->kids[0]->typ;
      if (name == "int" && from == "str") {
        rtCallExpr("rt_parse_int", e->kids, "i", "i");
        return;
      }
      if (name == "float" && from == "str") {
        rtCallExpr("rt_parse_float", e->kids, "i", "f");
        return;
      }
      if (name == "str" && from != "str") {
        genStrValue(e->kids[0]);
        return;
      }
      genExpr(e->kids[0]);
      if (name == "int" && from == "float") genFloatToInt();
      else if (name == "float" && from == "int") convert("int", "float");
      return;
    }
    if (!funcIndex.count(name)) internal("unknown function " + name);
    WaNodePtr fn = prog.funcs[funcIndex[name]];
    int paramCount = funcParamCount(fn);
    std::vector<std::string> types;
    std::string code;
    for (int i = 0; i < paramCount; i++) {
      types.push_back(fn->kids[i]->decl);
      code += typeChar(fn->kids[i]->decl);
    }
    int base = evalArgs(e->kids, types);
    callFuncAt(name, base, code, typeChar(fn->decl));
    tempDepth = base;
  }
  void genModuleCall(const WaNodePtr& e) {
    std::string key = moduleKey(e);
    if (e->name == "raw" || startsWith(e->name, "raw.")) {
      genRawCall(e);
      return;
    }
    if (key == "math.sqrt") {
      genExpr(e->kids[0]);
      convert(e->kids[0]->typ, "float");
      byte(191); byte(159); byte(189);
      return;
    }
    if (key == "math.abs") {
      if (e->typ == "float") {
        genExpr(e->kids[0]);
        i64Const(INT64_MAX);
        byte(131);
        return;
      }
      int base = acquireTemp();
      tempDepth = base + 1;
      genExpr(e->kids[0]);
      storeTemp(base);
      loadTemp(base); i64Const(0); byte(83);
      byte(4); byte(126);
      depth++;
      i64Const(0); loadTemp(base); byte(125);
      byte(5);
      loadTemp(base);
      depth--;
      byte(11);
      tempDepth = base;
      return;
    }
    if (key == "math.min" || key == "math.max") {
      int base = evalArgs(e->kids, {e->typ, e->typ});
      if (e->typ == "float") {
        // Mirror x86 minsd/maxsd: the second operand wins unless
        // the first is strictly smaller (min) / larger (max), so
        // NaN in either operand and signed zeros both yield b.
        // Wasm f64.min/max propagate NaN instead.
        loadTemp(base + 1);
        loadTemp(base);
        loadTemp(base); byte(191); loadTemp(base + 1); byte(191);
        byte(key == "math.min" ? 99 : 100);
        byte(69); byte(27);
        tempDepth = base;
        return;
      }
      loadTemp(base); loadTemp(base + 1);
      loadTemp(base); loadTemp(base + 1);
      byte(key == "math.min" ? 83 : 85);
      byte(27);
      tempDepth = base;
      return;
    }
    if (key == "math.floor" || key == "math.ceil" || key == "math.round") {
      genExpr(e->kids[0]);
      convert(e->kids[0]->typ, "float");
      byte(191);
      byte(key == "math.floor" ? 156 : key == "math.ceil" ? 155 : 158);
      byte(189);
      genFloatToInt();
      return;
    }
    if (key == "gc.pin") {
      // Pin a heap value in linear memory: object + kind word
      // (0 str, 1 list, 2 map/record), like the native backend.
      int base = acquireTemp();
      tempDepth = base + 2;
      genExpr(e->kids[0]);
      storeTemp(base);
      std::string pinType = e->kids[0]->typ;
      int kind = pinType == "str" ? 0
                 : pinType.rfind("list", 0) == 0 ? 1
                                                 : 2;
      i64Const(kind);
      storeTemp(base + 1);
      callRtAt("rt_gc_pin", base, "ii", "i", true);
      tempDepth = base;
      return;
    }
    std::string info = moduleRt(key);
    if (info.empty()) {
      if (startsWith(key, "net.") || startsWith(key, "gui.") ||
          startsWith(key, "thread.") || startsWith(key, "server.") ||
          startsWith(key, "socket.")) {
        std::string mod = key.substr(0, key.find('.'));
        fail(e->file, e->line, e->col,
             "module '" + mod + "' is not supported on the wasm target",
             sourceLineOf(e->file, e->line));
      }
      internal("unmapped module call " + key);
    }
    rtCallExpr(split3(info, 0), e->kids, split3(info, 1), split3(info, 2));
  }

  // ---------------------------------------------------------- raw calls
  // Runtime-only intrinsics (emit-runtime). Stubs that must never be
  // called on wasm (syscall/call/callPtr/cloneCall/funcAddr/
  // sigRestorer/vehHandler/winThreadEntry) evaluate their arguments
  // for side effects where that is meaningful, then return 0
  // (cloneCall/syscall return -1, their error value).
  void genRawCall(const WaNodePtr& e) {
    std::string fn = e->sval;
    if (fn.empty() && startsWith(e->name, "raw.")) fn = e->name.substr(4);
    if (fn == "load8" || fn == "load16" || fn == "load32" || fn == "load64") {
      genExpr(e->kids[0]);
      byte(167);
      if (fn == "load8") { byte(49); uleb(0); }
      else if (fn == "load16") { byte(51); uleb(1); }
      else if (fn == "load32") { byte(53); uleb(2); }
      else { byte(41); uleb(3); }
      uleb(0);
      return;
    }
    if (fn == "store8" || fn == "store16" || fn == "store32" ||
        fn == "store64") {
      int base = acquireTemp();
      tempDepth = base + 1;
      genExpr(e->kids[0]);
      storeTemp(base);
      tempDepth = base + 1;
      genExpr(e->kids[1]);
      byte(33); uleb(tmpLocal());
      loadTemp(base); byte(167);
      byte(32); uleb(tmpLocal());
      if (fn == "store8") { byte(60); uleb(0); }
      else if (fn == "store16") { byte(61); uleb(1); }
      else if (fn == "store32") { byte(62); uleb(2); }
      else { byte(55); uleb(3); }
      uleb(0);
      i64Const(0);
      tempDepth = base;
      return;
    }
    if (fn == "band" || fn == "bor" || fn == "bxor" || fn == "shl" ||
        fn == "shr" || fn == "ushr") {
      int base = evalArgs(e->kids, {"int", "int"});
      loadTemp(base); loadTemp(base + 1);
      byte(fn == "band" ? 131 : fn == "bor" ? 132 : fn == "bxor" ? 133
           : fn == "shl" ? 134 : fn == "shr" ? 135 : 136);
      tempDepth = base;
      return;
    }
    if (fn == "bnot") {
      genExpr(e->kids[0]);
      i64Const(-1);
      byte(133);
      return;
    }
    if (fn == "addr") {
      WaNodePtr a0 = e->kids[0];
      if (a0->kind == "Ident" && isGlobalSym(a0->sym, a0->name)) {
        // Address of the global's slot (raw.addr(gAllocLockOwner)).
        dataAddr64("globals", (int64_t)globalIdxOf(a0->sym, a0->name) * 8);
      } else {
        // Address of a string value is the value itself
        // (raw.addr(s), raw.addr(caughtErr)); same for a literal.
        genExpr(a0);
      }
      return;
    }
    if (fn == "toStr" || fn == "bitsFloat") {
      genExpr(e->kids[0]);
      return;
    }
    if (fn == "floatBits") {
      genExpr(e->kids[0]);
      if (e->kids[0]->typ == "int") convert("int", "float");
      return;
    }
    if (fn == "tryEnter") {
      genExpr(e->kids[0]);
      byte(26);
      i64Const(0);
      return;
    }
    if (fn == "throw") {
      genExpr(e->kids[0]);
      byte(26);
      i32Const(1);
      byte(36); uleb(1);
      i64Const(0);
      failCheck();
      return;
    }
    if (fn == "gcCollect") {
      int base = tempDepth;
      tempDepth = base + 3;
      byte(35); uleb(0); byte(173);
      storeTemp(base);
      dataAddr64("globals", 0);
      storeTemp(base + 1);
      i64Const((int64_t)prog.globals.size());
      storeTemp(base + 2);
      callFuncAt("gcCollectFrom", base, "iii", "v");
      tempDepth = base;
      return;
    }
    if (fn == "tid") { i64Const(1); return; }
    if (fn == "cas") {
      // Single-thread compare-exchange returning the old value.
      int base = evalArgs(e->kids, {"int", "int", "int"});
      loadTemp(base); byte(167); byte(41); uleb(3); uleb(0);
      storeTemp(base + 3);
      loadTemp(base + 3); loadTemp(base + 1); byte(81);
      byte(4); byte(64);
      depth++;
      loadTemp(base); byte(167); loadTemp(base + 2);
      byte(55); uleb(3); uleb(0);
      depth--;
      byte(11);
      loadTemp(base + 3);
      tempDepth = base;
      return;
    }
    if (fn == "atomicAdd") {
      int base = evalArgs(e->kids, {"int", "int"});
      loadTemp(base); byte(167); byte(41); uleb(3); uleb(0);
      storeTemp(base + 2);
      loadTemp(base); byte(167);
      loadTemp(base + 2); loadTemp(base + 1); byte(124);
      byte(55); uleb(3); uleb(0);
      loadTemp(base + 2);
      tempDepth = base;
      return;
    }
    if (fn == "fence" || fn == "pause") {
      byte(1);
      i64Const(0);
      return;
    }
    if (fn == "sinX87" || fn == "cosX87" || fn == "powX87") {
      std::string hostName =
          fn == "cosX87" ? "cos" : fn == "powX87" ? "pow" : "sin";
      std::string info = hostInfo(hostName);
      int base = evalArgs(e->kids, typesFromCode(split3(info, 1)));
      callImportAt(split3(info, 0), base, split3(info, 1), split3(info, 2));
      tempDepth = base;
      return;
    }
    if (fn == "hostMemGrow") {
      genExpr(e->kids[0]);
      byte(167); byte(64); byte(0); byte(172);
      return;
    }
    if (fn == "hostMemSize") {
      byte(63); byte(0); byte(173);
      return;
    }
    if (startsWith(fn, "host")) {
      std::string info = hostInfo(fn);
      if (info.empty()) internal("unmapped raw intrinsic " + fn);
      int base = evalArgs(e->kids, typesFromCode(split3(info, 1)));
      callImportAt(split3(info, 0), base, split3(info, 1), split3(info, 2));
      tempDepth = base;
      if (fn == "hostExit") {
        // The host throws; never fall through if it returns.
        byte(26); byte(0);
        i64Const(0);
      }
      return;
    }
    if (fn == "funcAddr" || fn == "sigRestorer" || fn == "vehHandler" ||
        fn == "winThreadEntry") {
      i64Const(0);
      return;
    }
    if (fn == "syscall" || fn == "call" || fn == "callF" || fn == "callAddr" || fn == "callAddrF" || fn == "callPtr" ||
        fn == "cloneCall") {
      for (auto& kid : e->kids) {
        if (kid->kind != "StrLit") {
          genExpr(kid);
          byte(26);
        }
      }
      i64Const(fn == "syscall" || fn == "cloneCall" ? -1 : 0);
      return;
    }
    internal("unmapped raw intrinsic " + fn);
  }
  void genExpr(const WaNodePtr& e) {
    genDepth++;
    if (genDepth > 8192) internal("expression nested too deeply");
    if (e->kind == "IntLit") {
      i64Const(e->ival);
    } else if (e->kind == "FloatLit") {
      i64Const(floatBits(e->fval));
    } else if (e->kind == "BoolLit") {
      i64Const(e->ival != 0 ? 1 : 0);
    } else if (e->kind == "StrLit") {
      dataAddr64(stringLiteral(e->sval), 0);
    } else if (e->kind == "Interp") {
      genInterp(e);
    } else if (e->kind == "Ident") {
      loadSym(e->sym, e->name);
    } else if (e->kind == "Ask") {
      int base = acquireTemp();
      if (e->kids.empty()) {
        if (!e->sval.empty()) dataAddr64(stringLiteral(e->sval), 0);
        else i64Const(0);
        storeTemp(base);
      } else {
        tempDepth = base + 1;
        genExpr(e->kids[0]);
        storeTemp(base);
      }
      tempDepth = base + 1;
      callRtAt("rt_ask", base, "i", "i", true);
      tempDepth = base;
    } else if (e->kind == "ListLit") {
      genListLit(e);
    } else if (e->kind == "RecordLit") {
      genRecordLit(e);
    } else if (e->kind == "Field" || e->kind == "Index") {
      genFieldIndex(e);
    } else if (e->kind == "Unary") {
      if (e->name == "not") {
        genExpr(e->kids[0]);
        byte(80); byte(173);
      } else if (e->typ == "float") {
        genExpr(e->kids[0]);
        i64Const(INT64_MIN);
        byte(133);
      } else {
        i64Const(0);
        genExpr(e->kids[0]);
        byte(125);
      }
    } else if (e->kind == "Binary") {
      genBinary(e);
    } else if (e->kind == "Cond") {
      genExpr(e->kids[0]);
      byte(167);
      byte(4); byte(126);
      depth++;
      genExpr(e->kids[1]);
      convert(e->kids[1]->typ, e->typ);
      byte(5);
      genExpr(e->kids[2]);
      convert(e->kids[2]->typ, e->typ);
      depth--;
      byte(11);
    } else if (e->kind == "Call") {
      genCall(e);
    } else if (e->kind == "ModuleCall") {
      genModuleCall(e);
    } else if (e->kind == "ModuleConst") {
      if (moduleConstName(e) == "PI") i64Const(floatBits(3.141592653589793));
      else i64Const(floatBits(2.718281828459045));
    } else {
      internal("unknown expression kind " + e->kind);
    }
    genDepth--;
  }

  // ---------------------------------------------------------- statements
  void popTrys(int n) {
    for (int i = 0; i < n; i++) {
      callRtAt("rt_try_pop", tempDepth, "", "v", false);
      byte(26);
    }
  }
  // Compound operation: old in temp base, rhs in temp base+1,
  // result left on the stack. Mirrors the native compound op.
  void genCompoundOp(const std::string& op, const std::string& targetType,
                     const std::string& rhsType, int base) {
    if (targetType == "str") {
      tempDepth = base + 2;
      callRtAt("rt_str_concat", base, "ii", "i", true);
      return;
    }
    if (targetType == "float") {
      if (rhsType == "int") {
        loadTemp(base + 1); convert("int", "float"); storeTemp(base + 1);
      }
      if (op == "/") {
        if (rhsType == "float") {
          loadTemp(base + 1); i64Const(1); byte(134); byte(80);
        } else {
          loadTemp(base + 1); byte(80);
        }
        byte(4); byte(64);
        depth++;
        runtimeError("division by zero");
        depth--;
        byte(11);
      }
      loadTemp(base); byte(191); loadTemp(base + 1); byte(191);
      byte(op == "+" ? 160 : op == "-" ? 161 : op == "*" ? 162 : 163);
      byte(189);
      return;
    }
    if (op == "/") {
      loadTemp(base + 1); byte(80);
      byte(4); byte(64);
      depth++;
      runtimeError("division by zero");
      depth--;
      byte(11);
      loadTemp(base + 1); i64Const(-1); byte(81);
      byte(4); byte(126);
      depth++;
      i64Const(0); loadTemp(base); byte(125);
      byte(5);
      loadTemp(base); loadTemp(base + 1); byte(127);
      depth--;
      byte(11);
      return;
    }
    loadTemp(base); loadTemp(base + 1);
    if (op == "+") byte(124);
    else if (op == "-") byte(125);
    else if (op == "*") byte(126);
    else internal("unknown compound operator " + op);
  }
  void genAssign(const WaNodePtr& s) {
    WaNodePtr t = s->kids[0], v = s->kids[1];
    if (t->kind == "Ident") {
      genExpr(v);
      convert(v->typ, t->typ);
      storeSym(t->sym, t->name);
      return;
    }
    if (t->kind == "Field") {
      int base = acquireTemp();
      tempDepth = base + 1;
      genExpr(t->kids[0]);
      storeTemp(base);
      tempDepth = base + 1;
      genExpr(v);
      convert(v->typ, t->typ);
      byte(33); uleb(tmpLocal());
      loadTemp(base); byte(167);
      byte(32); uleb(tmpLocal());
      byte(55); uleb(3);
      uleb((int64_t)fieldIndex(t->kids[0]->typ, t->name) * 8);
      tempDepth = base;
      return;
    }
    if (t->kind == "Index" && isMapType(t->kids[0]->typ)) {
      std::vector<std::string> types = {t->kids[0]->typ, "str", t->typ};
      std::vector<WaNodePtr> args = {t->kids[0], t->kids[1], v};
      int base = evalArgs(args, types);
      callRtAt("rt_map_set", base, "iii", "v", true);
      byte(26);
      tempDepth = base;
      return;
    }
    if (t->kind == "Index") {
      int base = tempDepth;
      tempDepth = base + 1;
      genExpr(t->kids[0]);
      storeTemp(base);
      tempDepth = base + 2;
      genExpr(t->kids[1]);
      storeTemp(base + 1);
      tempDepth = base + 2;
      genExpr(v);
      convert(v->typ, t->typ);
      storeTemp(base + 2);
      loadTemp(base + 1);
      loadTemp(base); byte(167); byte(41); uleb(3); uleb(0);
      byte(90);
      byte(4); byte(64);
      depth++;
      runtimeError("list index out of bounds");
      depth--;
      byte(11);
      loadTemp(base); byte(167); byte(41); uleb(3); uleb(16);
      loadTemp(base + 1); i64Const(8); byte(126); byte(124); byte(167);
      loadTemp(base + 2);
      byte(55); uleb(3); uleb(0);
      tempDepth = base;
      return;
    }
    internal("bad assignment target");
  }
  void genCompoundAssign(const WaNodePtr& s) {
    std::string op = normOp(s->name);
    WaNodePtr t = s->kids[0], v = s->kids[1];
    if (t->kind == "Ident") {
      // Native evaluates the rhs first, then loads the old value.
      int base = tempDepth;
      tempDepth = base + 2;
      genExpr(v);
      storeTemp(base + 1);
      loadSym(t->sym, t->name);
      storeTemp(base);
      genCompoundOp(op, t->typ, v->typ, base);
      storeSym(t->sym, t->name);
      tempDepth = base;
      return;
    }
    if (t->kind == "Field") {
      int base = tempDepth;
      tempDepth = base + 1;
      genExpr(t->kids[0]);
      storeTemp(base + 2);
      tempDepth = base + 3;
      genExpr(v);
      storeTemp(base + 1);
      int64_t off = (int64_t)fieldIndex(t->kids[0]->typ, t->name) * 8;
      loadTemp(base + 2); byte(167); byte(41); uleb(3); uleb(off);
      storeTemp(base);
      genCompoundOp(op, t->typ, v->typ, base);
      byte(33); uleb(tmpLocal());
      loadTemp(base + 2); byte(167);
      byte(32); uleb(tmpLocal());
      byte(55); uleb(3); uleb(off);
      tempDepth = base;
      return;
    }
    if (t->kind == "Index" && isMapType(t->kids[0]->typ)) {
      int base = tempDepth;
      tempDepth = base + 1;
      genExpr(t->kids[0]);
      storeTemp(base);
      tempDepth = base + 2;
      genExpr(t->kids[1]);
      storeTemp(base + 1);
      tempDepth = base + 4;
      callRtAt("rt_map_get", base, "ii", "i", true);
      storeTemp(base + 2);
      tempDepth = base + 4;
      genExpr(v);
      storeTemp(base + 3);
      genCompoundOp(op, t->typ, v->typ, base + 2);
      storeTemp(base + 2);
      tempDepth = base + 3;
      callRtAt("rt_map_set", base, "iii", "v", true);
      byte(26);
      tempDepth = base;
      return;
    }
    if (t->kind == "Index") {
      // Native evaluates obj, index, rhs, then bounds-checks and
      // loads the old element.
      int base = tempDepth;
      tempDepth = base + 1;
      genExpr(t->kids[0]);
      storeTemp(base);
      tempDepth = base + 2;
      genExpr(t->kids[1]);
      storeTemp(base + 1);
      tempDepth = base + 4;
      genExpr(v);
      storeTemp(base + 3);
      loadTemp(base + 1);
      loadTemp(base); byte(167); byte(41); uleb(3); uleb(0);
      byte(90);
      byte(4); byte(64);
      depth++;
      runtimeError("list index out of bounds");
      depth--;
      byte(11);
      loadTemp(base); byte(167); byte(41); uleb(3); uleb(16);
      loadTemp(base + 1); i64Const(8); byte(126); byte(124); byte(167);
      byte(41); uleb(3); uleb(0);
      storeTemp(base + 2);
      genCompoundOp(op, t->typ, v->typ, base + 2);
      byte(33); uleb(tmpLocal());
      loadTemp(base); byte(167); byte(41); uleb(3); uleb(16);
      loadTemp(base + 1); i64Const(8); byte(126); byte(124); byte(167);
      byte(32); uleb(tmpLocal());
      byte(55); uleb(3); uleb(0);
      tempDepth = base;
      return;
    }
    internal("bad compound assignment target");
  }
  void genBlock(const std::vector<WaNodePtr>& body) {
    for (auto& s : body) genStmt(s);
  }
  void genIfChain(const WaNodePtr& cond, const std::vector<WaNodePtr>& thenBody,
                  const std::vector<WaNodePtr>& markers, int idx) {
    genExpr(cond);
    byte(167);
    byte(4); byte(64);
    depth++;
    genBlock(thenBody);
    if (idx < (int)markers.size()) {
      byte(5);
      WaNodePtr m = markers[idx];
      if (m->kind == "ElseIf")
        genIfChain(m->kids[0], bodyFrom(m, 1), markers, idx + 1);
      else
        genBlock(m->kids);
    }
    depth--;
    byte(11);
  }
  void genIf(const WaNodePtr& s) {
    std::vector<WaNodePtr> thenBody, markers;
    for (int i = 1; i < (int)s->kids.size(); i++) {
      if (s->kids[i]->kind == "ElseIf" || s->kids[i]->kind == "Else")
        markers.push_back(s->kids[i]);
      else
        thenBody.push_back(s->kids[i]);
    }
    genIfChain(s->kids[0], thenBody, markers, 0);
  }
  void pushLoop(int breakDepth, int contDepth) {
    loopBreak.push_back(breakDepth);
    loopCont.push_back(contDepth);
    loopTry.push_back(tryDepth);
  }
  void popLoop() {
    loopBreak.pop_back();
    loopCont.pop_back();
    loopTry.pop_back();
  }
  void genWhile(const WaNodePtr& s) {
    auto body = bodyFrom(s, 1);
    byte(2); byte(64);
    depth++;
    int breakDepth = depth;
    byte(3); byte(64);
    depth++;
    int contDepth = depth;
    genExpr(s->kids[0]);
    byte(80); byte(173); byte(167);
    byte(13); uleb(depth - breakDepth);
    pushLoop(breakDepth, contDepth);
    genBlock(body);
    popLoop();
    byte(12); uleb(depth - contDepth);
    depth--;
    byte(11);
    depth--;
    byte(11);
  }
  void genForRange(const WaNodePtr& s) {
    auto body = bodyFrom(s, 2);
    genExpr(s->kids[0]);
    storeSym(s->sym, s->name);
    genExpr(s->kids[1]);
    storeSym(loopHidden(s, "$end"), "$end");
    bool inclusive = s->a == 1;
    byte(2); byte(64);
    depth++;
    int breakDepth = depth;
    byte(3); byte(64);
    depth++;
    int loopDepth = depth;
    loadSym(s->sym, s->name);
    loadSym(loopHidden(s, "$end"), "$end");
    byte(inclusive ? 85 : 89);
    byte(13); uleb(depth - breakDepth);
    byte(2); byte(64);
    depth++;
    int contDepth = depth;
    pushLoop(breakDepth, contDepth);
    genBlock(body);
    popLoop();
    depth--;
    byte(11);
    if (inclusive) {
      // Break before incrementing past INT64_MAX.
      loadSym(s->sym, s->name);
      loadSym(loopHidden(s, "$end"), "$end");
      byte(81);
      byte(13); uleb(depth - breakDepth);
    }
    loadSym(s->sym, s->name);
    i64Const(1); byte(124);
    storeSym(s->sym, s->name);
    byte(12); uleb(depth - loopDepth);
    depth--;
    byte(11);
    depth--;
    byte(11);
  }
  void genForList(const WaNodePtr& s) {
    auto body = bodyFrom(s, 1);
    genExpr(s->kids[0]);
    if (isMapType(s->kids[0]->typ)) {
      int base = acquireTemp();
      storeTemp(base);
      tempDepth = base + 1;
      callRtAt("rt_map_keys", base, "i", "i", true);
      tempDepth = base;
    }
    storeSym(loopHidden(s, "$list"), "$list");
    i64Const(0);
    storeSym(loopHidden(s, "$index"), "$index");
    byte(2); byte(64);
    depth++;
    int breakDepth = depth;
    byte(3); byte(64);
    depth++;
    int loopDepth = depth;
    // Length and elems are re-read every iteration (native only
    // hoists them when the body cannot call, hence cannot mutate).
    loadSym(loopHidden(s, "$index"), "$index");
    loadSym(loopHidden(s, "$list"), "$list");
    byte(167); byte(41); uleb(3); uleb(0);
    byte(90);
    byte(13); uleb(depth - breakDepth);
    loadSym(loopHidden(s, "$list"), "$list");
    byte(167); byte(41); uleb(3); uleb(16);
    loadSym(loopHidden(s, "$index"), "$index");
    i64Const(8); byte(126); byte(124); byte(167);
    byte(41); uleb(3); uleb(0);
    storeSym(s->sym, s->name);
    byte(2); byte(64);
    depth++;
    int contDepth = depth;
    pushLoop(breakDepth, contDepth);
    genBlock(body);
    popLoop();
    depth--;
    byte(11);
    loadSym(loopHidden(s, "$index"), "$index");
    i64Const(1); byte(124);
    storeSym(loopHidden(s, "$index"), "$index");
    byte(12); uleb(depth - loopDepth);
    depth--;
    byte(11);
    depth--;
    byte(11);
  }
  void genTry(const WaNodePtr& s) {
    std::vector<WaNodePtr> tryBody, elseBody;
    for (auto& kid : s->kids) {
      if (kid->kind == "Else") elseBody = kid->kids;
      else tryBody.push_back(kid);
    }
    int frameSlot = tryFrameBase + s->b * 8;
    int base = acquireTemp();
    byte(32); uleb(fpLocal()); i32Const((int64_t)frameSlot * 8); byte(106);
    byte(173);
    storeTemp(base);
    tempDepth = base + 1;
    callRtAt("rt_try_enter", base, "i", "i", false);
    byte(26);
    tempDepth = base;
    byte(2); byte(64);
    depth++;
    int doneDepth = depth;
    byte(2); byte(64);
    depth++;
    int catchDepth = depth;
    catchDepths.push_back(catchDepth);
    tryDepth++;
    genBlock(tryBody);
    tryDepth--;
    catchDepths.pop_back();
    popTrys(1);
    byte(12); uleb(depth - doneDepth);
    depth--;
    byte(11);
    // Handler: throwTo already restored the try chain; do not pop.
    i32Const(0);
    byte(36); uleb(1);
    int base2 = tempDepth;
    callRtAt("rt_last_error", base2, "", "i", false);
    storeSym(s->sym, s->name);
    callRtAt("rt_clear_error", base2, "", "v", false);
    byte(26);
    genBlock(elseBody);
    depth--;
    byte(11);
  }
  static bool isBuiltinName(const std::string& name) {
    return name == "len" || name == "map" || name == "has" || name == "erase" ||
           name == "keys" || name == "sort" || name == "push" || name == "int" ||
           name == "float" || name == "str" || name == "lastError";
  }
  void genRet(const WaNodePtr& s) {
    if (!inEntry && tryDepth == 0 && !s->kids.empty() &&
        s->kids[0]->kind == "Call" && !isBuiltinName(s->kids[0]->name) &&
        funcIndex.count(s->kids[0]->name)) {
      WaNodePtr callee = prog.funcs[funcIndex[s->kids[0]->name]];
      int paramCount = funcParamCount(callee);
      if ((int)s->kids[0]->kids.size() == paramCount &&
          typeChar(callee->decl) == typeChar(returnType)) {
        std::vector<std::string> types;
        std::string code;
        for (int i = 0; i < paramCount; i++) {
          types.push_back(callee->kids[i]->decl);
          code += typeChar(callee->kids[i]->decl);
        }
        int base = evalArgs(s->kids[0]->kids, types);
        loadCallArgs(base, code);
        restoreFrame();
        callReloc(18, 0, "f:" + s->kids[0]->name, "");
        tempDepth = base;
        return;
      }
    }
    if (!s->kids.empty()) {
      genExpr(s->kids[0]);
      if (!inEntry) convert(s->kids[0]->typ, returnType);
    } else {
      i64Const(0);
    }
    byte(33); uleb(tmpLocal());
    popTrys(tryDepth);
    restoreFrame();
    if (inEntry) {
      byte(32); uleb(tmpLocal()); byte(167);
    } else if (returnType == "float") {
      byte(32); uleb(tmpLocal()); byte(191);
    } else if (returnType != "void") {
      byte(32); uleb(tmpLocal());
    }
    byte(15);
  }
  void genStmt(const WaNodePtr& s) {
    if (s->kind == "VarDecl") {
      std::string declType = s->decl;
      if (declType.empty() || declType == "unknown") {
        if (!s->kids.empty()) declType = s->kids[0]->typ;
      }
      if (!s->kids.empty()) {
        genExpr(s->kids[0]);
        convert(s->kids[0]->typ, declType);
      } else {
        genDefaultValue(declType);
      }
      storeSym(s->sym, s->name);
    } else if (s->kind == "Assign") {
      genAssign(s);
    } else if (s->kind == "CompoundAssign") {
      genCompoundAssign(s);
    } else if (s->kind == "Out") {
      if (s->kids.empty()) {
        callRtAt("rt_out_nl", tempDepth, "", "v", true);
        byte(26);
      } else {
        int base = acquireTemp();
        tempDepth = base + 1;
        genExpr(s->kids[0]);
        storeTemp(base);
        tempDepth = base + 1;
        if (s->kids[0]->typ == "int")
          callRtAt("rt_out_int", base, "i", "v", true);
        else if (s->kids[0]->typ == "float")
          callRtAt("rt_out_float", base, "f", "v", true);
        else if (s->kids[0]->typ == "bool")
          callRtAt("rt_out_bool", base, "i", "v", true);
        else if (s->kids[0]->typ == "str")
          callRtAt("rt_out_str", base, "i", "v", true);
        else
          internal("out of unsupported type " + s->kids[0]->typ);
        byte(26);
        tempDepth = base;
      }
    } else if (s->kind == "ExprStmt") {
      if (!s->kids.empty()) {
        genExpr(s->kids[0]);
        byte(26);
      }
    } else if (s->kind == "If") {
      genIf(s);
    } else if (s->kind == "While") {
      genWhile(s);
    } else if (s->kind == "ForRange") {
      genForRange(s);
    } else if (s->kind == "ForList") {
      genForList(s);
    } else if (s->kind == "Try") {
      genTry(s);
    } else if (s->kind == "Fail") {
      int base = acquireTemp();
      tempDepth = base + 1;
      genExpr(s->kids[0]);
      storeTemp(base);
      tempDepth = base + 1;
      callRtAt("rt_fail", base, "i", "v", true);
      byte(26); byte(0);
      tempDepth = base;
    } else if (s->kind == "Break" || s->kind == "Continue") {
      if (loopBreak.empty()) internal("break/continue outside loop");
      int exiting = tryDepth - loopTry.back();
      popTrys(exiting);
      byte(12);
      uleb(depth - (s->kind == "Break" ? loopBreak.back() : loopCont.back()));
    } else if (s->kind == "Ret") {
      genRet(s);
    } else {
      internal("unknown statement kind " + s->kind);
    }
  }

  // ---------------------------------------------------------- functions
  static WaChunkPtr newChunk(const std::string& name, int sec) {
    auto c = std::make_shared<WaChunk>();
    c->name = name;
    c->sec = sec;
    return c;
  }
  // Set up locals/temps/try frames for a body and emit the function
  // into a chunk. paramSyms/paramNames/paramTypes are empty for the
  // entry. extraTemps covers entry global initializers.
  WaChunkPtr genBodyChunk(const std::string& name,
                          const std::vector<WaNodePtr>& body,
                          const std::vector<int>& paramSyms,
                          const std::vector<std::string>& paramNames,
                          const std::vector<std::string>& pTypes,
                          const std::string& retType, int extraTemps) {
    localSyms.clear();
    localNames.clear();
    localIndex.clear();
    localByName.clear();
    tryCount = 0;
    loopOrdinal = 0;
    pseudoCtr = -300000;
    paramCount = (int)paramSyms.size();
    paramTypes = pTypes;
    for (int i = 0; i < (int)paramSyms.size(); i++)
      addLocal(paramSyms[i], paramNames[i]);
    for (auto& s : body) scanStmt(s);
    int localCount = (int)localSyms.size();
    tempBase = localCount;
    tempCount = std::max(bodyTemps(body), extraTemps);
    tryFrameBase = localCount + tempCount;
    slotCount = tryFrameBase + tryCount * 8;
    frameSize = (int64_t)slotCount * 8;
    while (frameSize % 16 != 0) frameSize += 8;
    if (frameSize < 16) frameSize = 16;
    code.clear();
    curRelocs.clear();
    depth = 0;
    tryDepth = 0;
    catchDepths.clear();
    loopBreak.clear();
    loopCont.clear();
    loopTry.clear();
    tempDepth = 0;
    genDepth = 0;
    returnType = retType;
    funcName = name;
    // Locals declaration: FP + CTR (i32), TMP (i64).
    uleb(2); uleb(2); byte(127); uleb(1); byte(126);
    prologue();
    return newChunk(name, 0);
  }
  WaChunkPtr finishChunk(const WaChunkPtr& chunk) {
    chunk->bytes = code;
    chunk->relocs = curRelocs;
    return chunk;
  }
  WaChunkPtr genFunction(const WaNodePtr& fn) {
    auto body = funcBody(fn);
    int paramCount = funcParamCount(fn);
    std::vector<int> paramSyms;
    std::vector<std::string> paramNames, pTypes;
    for (int i = 0; i < paramCount; i++) {
      int psym = fn->kids[i]->sym;
      if (psym < 0) psym = -200000 - i;
      paramSyms.push_back(psym);
      paramNames.push_back(fn->kids[i]->name);
      pTypes.push_back(fn->kids[i]->decl);
    }
    std::string retType = fn->decl.empty() ? "void" : fn->decl;
    inEntry = false;
    WaChunkPtr chunk =
        genBodyChunk(fn->name, body, paramSyms, paramNames, pTypes, retType, 0);
    chunk->sigP = sigParams(fn);
    chunk->sigR = typeChar(retType);
    genBlock(body);
    emitDummyReturn(0);
    byte(11);
    return finishChunk(chunk);
  }
  WaChunkPtr genEntry() {
    int extra = 8;
    for (auto& g : prog.globals)
      for (auto& kid : g->kids)
        extra = std::max(extra, 2 + exprTemps(kid));
    inEntry = true;
    WaChunkPtr chunk =
        genBodyChunk("$main", prog.startBody, {}, {}, {}, "int", extra);
    chunk->sigP = "";
    chunk->sigR = "j";
    // rt_init(shadowTop, userGlobalsAddr, globalsCount)
    int base = tempDepth;
    tempDepth = base + 3;
    i64Const(41943040);
    storeTemp(base);
    dataAddr64("globals", 0);
    storeTemp(base + 1);
    i64Const((int64_t)prog.globals.size());
    storeTemp(base + 2);
    callRtAt("rt_init", base, "iii", "v", true);
    byte(26);
    tempDepth = base;
    // Global initializers in order.
    for (auto& g : prog.globals) {
      if (!g->kids.empty()) {
        genExpr(g->kids[0]);
        std::string gtype = g->decl;
        if (gtype.empty() || gtype == "unknown") gtype = g->kids[0]->typ;
        convert(g->kids[0]->typ, gtype);
      } else {
        genDefaultValue(g->decl);
      }
      storeSym(g->sym, g->name);
    }
    genBlock(prog.startBody);
    emitDummyReturn(0);
    byte(11);
    inEntry = false;
    return finishChunk(chunk);
  }

  // ---------------------------------------------------------- program setup
  void checkUnsupported() {
    for (auto& entry : prog.imports) {
      if (entry == "net" || entry == "gui" || entry == "thread" ||
          entry == "server" || entry == "audio" ||
          entry == "notify" || entry == "ffi" || entry == "socket") {
        std::string file;
        int line = 1, col = 1;
        if (!prog.startBody.empty()) {
          file = prog.startBody[0]->file;
          line = prog.startBody[0]->line;
          col = prog.startBody[0]->col;
        } else if (!prog.funcs.empty()) {
          file = prog.funcs[0]->file;
          line = prog.funcs[0]->line;
          col = prog.funcs[0]->col;
        }
        fail(file, line, col,
             "module '" + entry + "' is not supported on the wasm target",
             sourceLineOf(file, line));
      }
    }
  }
  void setupProgram(bool emitRt) {
    checkUnsupported();
    emitRuntime = emitRt;
    funcIndex.clear();
    for (int i = 0; i < (int)prog.funcs.size(); i++)
      funcIndex[prog.funcs[i]->name] = i;
    recordIndex.clear();
    for (int i = 0; i < (int)prog.records.size(); i++)
      recordIndex[prog.records[i]->name] = i;
    globalBySym.clear();
    globalByName.clear();
    for (int i = 0; i < (int)prog.globals.size(); i++) {
      if (prog.globals[i]->sym >= 0)
        globalBySym[std::to_string(prog.globals[i]->sym)] = i;
      globalByName[prog.globals[i]->name] = i;
    }
    dataParts.clear();
    dataLen = 0;
    dataLabels.clear();
    dataLabelNames.clear();
    strLits.clear();
    cstrs.clear();
    dataLabels["globals"] = 0;
    dataLabelNames.push_back("globals");
    int64_t gcount = (int64_t)prog.globals.size();
    if (gcount < 1) gcount = 1;
    std::vector<uint8_t> globalsBytes((size_t)gcount * 8, 0);
    dataLen = (int64_t)globalsBytes.size();
    dataParts.push_back(std::move(globalsBytes));
  }
  void collectCalls(const WaNodePtr& root, std::vector<std::string>& into) {
    std::vector<WaNodePtr> stack = {root};
    int top = 1;
    while (top > 0) {
      top--;
      WaNodePtr cur = stack[top];
      if (cur->kind == "Call" && funcIndex.count(cur->name) &&
          std::find(into.begin(), into.end(), cur->name) == into.end())
        into.push_back(cur->name);
      for (auto& kid : cur->kids) {
        if (top < (int)stack.size()) stack[top] = kid;
        else stack.push_back(kid);
        top++;
      }
    }
  }
  std::map<std::string, int> reachableFuncs() {
    std::vector<std::string> seed;
    for (auto& g : prog.globals)
      for (auto& kid : g->kids) collectCalls(kid, seed);
    for (auto& s : prog.startBody) collectCalls(s, seed);
    std::map<std::string, int> reachable;
    std::vector<std::string> stack = seed;
    int top = (int)stack.size();
    while (top > 0) {
      top--;
      std::string cur = stack[top];
      if (funcIndex.count(cur) && !reachable.count(cur)) {
        reachable[cur] = 1;
        WaNodePtr fn = prog.funcs[funcIndex[cur]];
        std::vector<std::string> calls;
        for (auto& s : funcBody(fn)) collectCalls(s, calls);
        for (auto& c : calls) {
          if (top < (int)stack.size()) stack[top] = c;
          else stack.push_back(c);
          top++;
        }
      }
    }
    return reachable;
  }
  // Data chunks from the data area labels, in offset order.
  std::vector<WaChunkPtr> dataChunks() {
    std::vector<WaChunkPtr> chunks;
    for (int i = 0; i < (int)dataLabelNames.size(); i++) {
      WaChunkPtr chunk = newChunk(dataLabelNames[i], 1);
      chunk->align = 8;
      chunk->bytes = dataParts[i];
      chunks.push_back(chunk);
    }
    return chunks;
  }

  // ---------------------------------------------------------- linker
  static int64_t alignUp(int64_t v, int64_t alignment) {
    int64_t a = alignment;
    if (a < 1) a = 1;
    if (a > 4096) a = 4096;
    int64_t r = v % a;
    return r == 0 ? v : v + a - r;
  }
  // In-chunk offset from a runtime-table offset. Tables store
  // blob-absolute offsets (native convention); accept chunk-relative
  // too when the absolute reading falls outside the chunk.
  static int64_t inChunkOff(int64_t tableOff, int64_t chunkOff,
                            int64_t chunkSize) {
    int64_t rel = tableOff - chunkOff;
    if (rel >= 0 && rel <= chunkSize) return rel;
    return tableOff;
  }
  static void section(std::vector<uint8_t>& buf, int id,
                      const std::vector<uint8_t>& payload) {
    buf.push_back((uint8_t)id);
    ulebInto(buf, (int64_t)payload.size());
    buf.insert(buf.end(), payload.begin(), payload.end());
  }
  static int ulebLen(int64_t v) {
    int n = 1;
    uint64_t x = (uint64_t)v >> 7;
    while (x != 0) { n++; x >>= 7; }
    return n;
  }
  static int slebLen(int64_t v) {
    int n = 0;
    int64_t x = v;
    for (;;) {
      uint8_t b = (uint8_t)(x & 127);
      x >>= 7;
      n++;
      bool signBit = (b & 64) != 0;
      if ((x == 0 && !signBit) || (x == -1 && signBit)) break;
    }
    return n;
  }
  static void nameInto(std::vector<uint8_t>& buf, const std::string& s) {
    ulebInto(buf, (int64_t)s.size());
    for (char c : s) buf.push_back((uint8_t)c);
  }
  static int typeByte(const std::string& c) {
    if (c == "f") return 124;
    if (c == "j") return 127;
    return 126;
  }
  // Parse a runtime sig params entry defensively: chars i/f are
  // kept, a "params>ret" form is split if present.
  static std::string sigParamsOf(const std::string& raw) {
    std::string parts;
    for (char c : raw) {
      if (c == '>') return parts;
      if (c == 'i' || c == 'f') parts += c;
    }
    return parts;
  }
  static std::string sigRetOf(const std::string& rawParams,
                              const std::string& rawRet) {
    if (rawRet == "i" || rawRet == "f" || rawRet == "v") return rawRet;
    size_t gt = rawParams.find('>');
    if (gt != std::string::npos && gt + 1 < rawParams.size())
      return rawParams.substr(gt + 1, 1);
    return "v";
  }
  // env import name -> "name|wasmParamCode|wasmRetChar".
  static std::string importSig(const std::string& name) {
    static const char* keys[] = {
        "hostWrite", "hostReadStdin", "hostExit", "hostNowMs", "hostSleepMs",
        "hostFsOpenRead", "hostFsRead", "hostFsOpenWrite", "hostFsWrite",
        "hostFsClose", "hostFsExists", "hostFsRemove", "hostFsSize",
        "hostFsIsDir", "hostFsMkdir", "hostFsList", "hostFsChmod",
        "hostArgCount", "hostArgLen", "hostArgCopy", "hostEnvLen",
        "hostEnvCopy", "hostCwdCopy", "sin", "cos", "pow"};
    for (const char* k : keys) {
      std::string info = hostInfo(k);
      if (split3(info, 0) == name) return info;
    }
    return "";
  }
  static void pushUniqueStr(std::vector<std::string>& xs,
                            const std::string& s) {
    if (std::find(xs.begin(), xs.end(), s) == xs.end()) xs.push_back(s);
  }

  std::vector<uint8_t> generate() {
    setupProgram(false);
    WaChunkPtr entry = genEntry();
    auto reachable = reachableFuncs();
    std::vector<WaChunkPtr> userChunks;
    for (auto& fn : prog.funcs)
      if (reachable.count(fn->name)) userChunks.push_back(genFunction(fn));
    std::vector<WaChunkPtr> userData = dataChunks();
    const RtBlob& blob = kRtWasmBlob;
    if (blob.chunkCount == 0)
      internal("wasm runtime tables are missing (rtbLoad wasm)");
    // Runtime chunk names: first symbol defined in the chunk
    // (symbols are sorted, so this is stable), else "chunk<index>"
    // -- the same derivation gen_runtime_born.py uses for the Born
    // tables, since RtChunk carries no name.
    std::vector<std::string> chunkNames(blob.chunkCount);
    for (size_t i = 0; i < blob.symbolCount; i++) {
      int ci = blob.symbols[i].chunk;
      if (ci >= 0 && ci < (int)blob.chunkCount && chunkNames[ci].empty())
        chunkNames[ci] = blob.symbols[i].name;
    }
    for (size_t i = 0; i < blob.chunkCount; i++)
      if (chunkNames[i].empty()) chunkNames[i] = "chunk" + std::to_string(i);
    // Runtime chunks from the tables.
    std::vector<WaChunkPtr> rtChunks;
    std::map<std::string, int> rtChunkByName;
    std::map<std::string, std::string> sigByName;
    for (size_t i = 0; i < blob.sigCount; i++) {
      std::string rawP = blob.sigs[i].params;
      std::string rawR = blob.sigs[i].ret;
      sigByName[blob.sigs[i].name] =
          sigParamsOf(rawP) + ">" + sigRetOf(rawP, rawR);
    }
    for (size_t i = 0; i < blob.chunkCount; i++) {
      const RtChunk& rc = blob.chunks[i];
      WaChunkPtr chunk = newChunk(chunkNames[i], rc.section);
      chunk->align = rc.alignment;
      const unsigned char* src = rc.section == 0 ? blob.code : blob.data;
      chunk->bytes.assign(src + rc.offset, src + rc.offset + rc.size);
      if (rc.section == 0 && sigByName.count(chunk->name)) {
        const std::string& sig = sigByName[chunk->name];
        size_t gt = sig.find('>');
        chunk->sigP = sig.substr(0, gt);
        chunk->sigR = sig.substr(gt + 1);
      }
      rtChunks.push_back(chunk);
      if (!chunk->name.empty() && !rtChunkByName.count(chunk->name))
        rtChunkByName[chunk->name] = (int)i;
    }
    std::map<std::string, int> rtSymChunk;
    for (size_t i = 0; i < blob.symbolCount; i++)
      if (!rtSymChunk.count(blob.symbols[i].name))
        rtSymChunk[blob.symbols[i].name] = blob.symbols[i].chunk;
    // Reloc adjacency by patch chunk.
    std::vector<std::vector<int>> relByChunk(rtChunks.size());
    for (size_t i = 0; i < blob.relocCount; i++) {
      int pc = blob.relocs[i].patchChunk;
      if (pc >= 0 && pc < (int)rtChunks.size()) relByChunk[pc].push_back((int)i);
    }
    // Mark used runtime chunks: rt_init, rt_stack_overflow and every
    // runtime symbol user code references, transitively via relocs.
    std::vector<bool> used(rtChunks.size(), false);
    std::vector<int> work;
    std::vector<std::string> seeds = {"rt_init", "rt_stack_overflow"};
    std::vector<WaChunkPtr> allUser = userChunks;
    allUser.push_back(entry);
    for (auto& c : allUser)
      for (auto& r : c->relocs)
        if (startsWith(r.targetName, "r:"))
          pushUniqueStr(seeds, r.targetName.substr(2));
    for (auto& seed : seeds) {
      int ci = -1;
      if (rtSymChunk.count(seed)) ci = rtSymChunk[seed];
      else if (rtChunkByName.count(seed)) ci = rtChunkByName[seed];
      if (ci < 0) internal("missing runtime symbol " + seed);
      if (!used[ci]) {
        used[ci] = true;
        work.push_back(ci);
      }
    }
    int workTop = (int)work.size();
    while (workTop > 0) {
      workTop--;
      int cur = work[workTop];
      for (int ri : relByChunk[cur]) {
        if (blob.relocs[ri].targetSection != 2) {
          int tc = blob.relocs[ri].targetChunk;
          if (tc >= 0 && tc < (int)rtChunks.size() && !used[tc]) {
            used[tc] = true;
            if (workTop < (int)work.size()) work[workTop] = tc;
            else work.push_back(tc);
            workTop++;
          }
        }
      }
    }
    // Host imports used only, sorted by name.
    std::vector<std::string> importNames;
    for (size_t i = 0; i < rtChunks.size(); i++)
      if (used[i])
        for (int ri : relByChunk[i])
          if (blob.relocs[ri].kind == 3)
            pushUniqueStr(importNames, blob.relocs[ri].importName);
    for (auto& c : allUser)
      for (auto& r : c->relocs)
        if (r.kind == 3) pushUniqueStr(importNames, r.importName);
    std::sort(importNames.begin(), importNames.end());
    std::map<std::string, int> importIdx;
    std::vector<WaChunkPtr> importChunks;
    for (int i = 0; i < (int)importNames.size(); i++) {
      std::string info = importSig(importNames[i]);
      if (info.empty()) internal("unknown host import " + importNames[i]);
      WaChunkPtr ic = newChunk(importNames[i], 2);
      ic->sigP = split3(info, 1);
      ic->sigR = split3(info, 2);
      ic->funcIdx = i;
      importChunks.push_back(ic);
      importIdx[importNames[i]] = i;
    }
    // Func indices: imports, used runtime funcs (chunk order), user
    // funcs (program order), entry last.
    int nextIdx = (int)importNames.size();
    std::vector<WaChunkPtr> defined;
    for (size_t i = 0; i < rtChunks.size(); i++) {
      if (used[i] && rtChunks[i]->sec == 0) {
        if (!sigByName.count(rtChunks[i]->name))
          internal("missing signature for runtime function " +
                   rtChunks[i]->name);
        rtChunks[i]->funcIdx = nextIdx++;
        defined.push_back(rtChunks[i]);
      }
    }
    std::map<std::string, int> userFuncIdx;
    for (auto& c : userChunks) {
      c->funcIdx = nextIdx;
      userFuncIdx[c->name] = nextIdx;
      nextIdx++;
      defined.push_back(c);
    }
    entry->funcIdx = nextIdx++;
    defined.push_back(entry);
    // Data layout: runtime from 0x10000, user from 0x800000.
    int64_t rtAddr = 65536;
    for (size_t i = 0; i < rtChunks.size(); i++) {
      if (used[i] && rtChunks[i]->sec == 1) {
        int64_t alignment = rtChunks[i]->align;
        if (alignment < 8) alignment = 8;
        rtAddr = alignUp(rtAddr, alignment);
        rtChunks[i]->addr = rtAddr;
        rtAddr += (int64_t)rtChunks[i]->bytes.size();
      }
    }
    if (rtAddr > 8388608)
      fail("", 0, 0, "runtime data too large for the wasm target", "");
    int64_t userAddr = 8388608;
    std::map<std::string, int64_t> userDataAddr;
    for (auto& c : userData) {
      userAddr = alignUp(userAddr, 8);
      c->addr = userAddr;
      userDataAddr[c->name] = userAddr;
      userAddr += (int64_t)c->bytes.size();
    }
    if (userAddr > 25165824)
      fail("", 0, 0, "program data too large for the wasm target", "");
    // Patch runtime chunk relocs.
    for (size_t i = 0; i < rtChunks.size(); i++) {
      if (!used[i]) continue;
      for (int ri : relByChunk[i]) {
        const RtReloc& rel = blob.relocs[ri];
        int kind = rel.kind;
        int64_t patchOff = inChunkOff(rel.patchOffset, blob.chunks[i].offset,
                                      blob.chunks[i].size);
        int width = kind == 1 ? 10 : 5;
        if (patchOff < 0 ||
            patchOff + width > (int64_t)rtChunks[i]->bytes.size())
          internal("runtime reloc out of bounds in chunk " + rtChunks[i]->name);
        if (kind == 0) {
          int tc = rel.targetChunk;
          if (tc < 0 || tc >= (int)rtChunks.size() ||
              rtChunks[tc]->funcIdx < 0)
            internal("runtime call reloc to missing chunk in " +
                     rtChunks[i]->name);
          patchUleb(rtChunks[i]->bytes, patchOff, rtChunks[tc]->funcIdx, 5);
        } else if (kind == 3) {
          patchUleb(rtChunks[i]->bytes, patchOff, importIdx[rel.importName],
                    5);
        } else {
          int tc = rel.targetChunk;
          if (tc < 0 || tc >= (int)rtChunks.size())
            internal("runtime data reloc to missing chunk in " +
                     rtChunks[i]->name);
          int64_t targetOff = inChunkOff(rel.targetOffset,
                                         blob.chunks[tc].offset,
                                         blob.chunks[tc].size);
          int64_t addr = rtChunks[tc]->addr + targetOff + rel.addend;
          patchSleb(rtChunks[i]->bytes, patchOff, addr, width);
        }
      }
    }
    // Patch user/entry relocs.
    for (auto& c : allUser) {
      for (auto& r : c->relocs) {
        if (r.kind == 0) {
          int targetIdx = -1;
          if (startsWith(r.targetName, "f:")) {
            std::string fname = r.targetName.substr(2);
            if (userFuncIdx.count(fname)) targetIdx = userFuncIdx[fname];
          } else if (startsWith(r.targetName, "r:")) {
            std::string rname = r.targetName.substr(2);
            int ci = -1;
            if (rtSymChunk.count(rname)) ci = rtSymChunk[rname];
            else if (rtChunkByName.count(rname)) ci = rtChunkByName[rname];
            if (ci >= 0) targetIdx = rtChunks[ci]->funcIdx;
          }
          if (targetIdx < 0)
            internal("call to missing function " + r.targetName);
          patchUleb(c->bytes, r.patchOff, targetIdx, 5);
        } else if (r.kind == 3) {
          patchUleb(c->bytes, r.patchOff, importIdx[r.importName], 5);
        } else {
          std::string label = r.targetName.substr(2);
          if (!userDataAddr.count(label))
            internal("data reloc to missing label " + label);
          int width = r.kind == 1 ? 10 : 5;
          patchSleb(c->bytes, r.patchOff, userDataAddr[label] + r.addend,
                    width);
        }
      }
    }
    return assembleModule(importChunks, defined, rtChunks, used, userData,
                          entry);
  }

  std::vector<uint8_t> assembleModule(
      const std::vector<WaChunkPtr>& imports,
      const std::vector<WaChunkPtr>& defined,
      const std::vector<WaChunkPtr>& rtChunks, const std::vector<bool>& used,
      const std::vector<WaChunkPtr>& userData, const WaChunkPtr& entry) {
    // Type section: distinct signatures in first-use order (imports,
    // then defined funcs in func-index order).
    std::vector<std::string> typeKeys;
    std::map<std::string, int> typeIdxOf;
    std::vector<WaChunkPtr> allFuncs = imports;
    allFuncs.insert(allFuncs.end(), defined.begin(), defined.end());
    for (auto& c : allFuncs) {
      std::string key = c->sigP + ">" + c->sigR;
      if (!typeIdxOf.count(key)) {
        typeIdxOf[key] = (int)typeKeys.size();
        typeKeys.push_back(key);
      }
      c->typeIdx = typeIdxOf[key];
    }
    std::vector<uint8_t> buf = {0, 97, 115, 109, 1, 0, 0, 0};
    std::vector<uint8_t> payload;
    ulebInto(payload, (int64_t)typeKeys.size());
    for (auto& key : typeKeys) {
      size_t gt = key.find('>');
      std::string params = key.substr(0, gt);
      std::string retChar = key.substr(gt + 1);
      payload.push_back(96);
      ulebInto(payload, (int64_t)params.size());
      for (size_t i = 0; i < params.size(); i++)
        payload.push_back((uint8_t)typeByte(params.substr(i, 1)));
      if (retChar == "v") {
        ulebInto(payload, 0);
      } else {
        ulebInto(payload, 1);
        payload.push_back((uint8_t)typeByte(retChar));
      }
    }
    section(buf, 1, payload);
    if (!imports.empty()) {
      payload.clear();
      ulebInto(payload, (int64_t)imports.size());
      for (auto& c : imports) {
        nameInto(payload, "env");
        nameInto(payload, c->name);
        payload.push_back(0);
        ulebInto(payload, c->typeIdx);
      }
      section(buf, 2, payload);
    }
    payload.clear();
    ulebInto(payload, (int64_t)defined.size());
    for (auto& c : defined) ulebInto(payload, c->typeIdx);
    section(buf, 3, payload);
    // Memory: initial 2048 pages (128 MiB), max 17664 pages
    // (heap end 0x45000000; see platform-wasm.born memory map).
    payload.clear();
    ulebInto(payload, 1);
    payload.push_back(1);
    ulebInto(payload, 2048);
    ulebInto(payload, 17664);
    section(buf, 5, payload);
    // Globals: sp, fail flag, call depth (i32 mutable).
    payload.clear();
    ulebInto(payload, 3);
    payload.push_back(127); payload.push_back(1); payload.push_back(65);
    slebInto(payload, 41943040);
    payload.push_back(11);
    payload.push_back(127); payload.push_back(1); payload.push_back(65);
    slebInto(payload, 0);
    payload.push_back(11);
    payload.push_back(127); payload.push_back(1); payload.push_back(65);
    slebInto(payload, 0);
    payload.push_back(11);
    section(buf, 6, payload);
    // Exports: memory, main.
    payload.clear();
    ulebInto(payload, 2);
    nameInto(payload, "memory");
    payload.push_back(2);
    ulebInto(payload, 0);
    nameInto(payload, "main");
    payload.push_back(0);
    ulebInto(payload, entry->funcIdx);
    section(buf, 7, payload);
    // Code (emitted directly: bodies can be megabytes in total).
    int64_t codeLen = ulebLen((int64_t)defined.size());
    for (auto& c : defined)
      codeLen += ulebLen((int64_t)c->bytes.size()) + (int64_t)c->bytes.size();
    buf.push_back(10);
    ulebInto(buf, codeLen);
    ulebInto(buf, (int64_t)defined.size());
    for (auto& c : defined) {
      ulebInto(buf, (int64_t)c->bytes.size());
      buf.insert(buf.end(), c->bytes.begin(), c->bytes.end());
    }
    // Data segments: used runtime data, then user data.
    std::vector<WaChunkPtr> segments;
    for (size_t i = 0; i < rtChunks.size(); i++)
      if (used[i] && rtChunks[i]->sec == 1 && !rtChunks[i]->bytes.empty())
        segments.push_back(rtChunks[i]);
    for (auto& c : userData)
      if (!c->bytes.empty()) segments.push_back(c);
    int64_t dataLen = ulebLen((int64_t)segments.size());
    for (auto& c : segments)
      dataLen += 1 + 1 + slebLen(c->addr) + 1 +
                 ulebLen((int64_t)c->bytes.size()) + (int64_t)c->bytes.size();
    buf.push_back(11);
    ulebInto(buf, dataLen);
    ulebInto(buf, (int64_t)segments.size());
    for (auto& c : segments) {
      ulebInto(buf, 0);
      buf.push_back(65);
      slebInto(buf, c->addr);
      buf.push_back(11);
      ulebInto(buf, (int64_t)c->bytes.size());
      buf.insert(buf.end(), c->bytes.begin(), c->bytes.end());
    }
    return buf;
  }

  // ---------------------------------------------------------- emit runtime
  static std::string hexBytes(const std::vector<uint8_t>& bytes) {
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (uint8_t b : bytes) {
      out += hex[b / 16];
      out += hex[b % 16];
    }
    return out;
  }
  // Compile the runtime program into chunks: every function is a
  // code chunk (wasm body incl. locals decl, no size prefix), globals
  // and literals are data chunks. No start block, no global
  // initializers (runtime globals are zero-initialized). JSON shape
  // mirrors the native emit-runtime plus "sigs".
  std::string emitRuntimeJson() {
    setupProgram(true);
    std::vector<WaChunkPtr> funcChunks;
    for (auto& fn : prog.funcs) funcChunks.push_back(genFunction(fn));
    std::vector<WaChunkPtr> dChunks = dataChunks();
    std::map<std::string, int> chunkIdx;
    std::vector<uint8_t> codeBlob;
    std::vector<int64_t> chunkOffs;
    for (int i = 0; i < (int)funcChunks.size(); i++) {
      chunkIdx[funcChunks[i]->name] = i;
      chunkOffs.push_back((int64_t)codeBlob.size());
      codeBlob.insert(codeBlob.end(), funcChunks[i]->bytes.begin(),
                      funcChunks[i]->bytes.end());
    }
    int dataChunkBase = (int)funcChunks.size();
    for (int i = 0; i < (int)dChunks.size(); i++)
      chunkIdx[dChunks[i]->name] = dataChunkBase + i;
    std::string out;
    std::vector<uint8_t> dataBlob;
    for (auto& part : dataParts)
      dataBlob.insert(dataBlob.end(), part.begin(), part.end());
    out += "{\"code\":\"" + hexBytes(codeBlob) + "\",\"data\":\"" +
           hexBytes(dataBlob) + "\",\"chunks\":[";
    bool first = true;
    for (int i = 0; i < (int)funcChunks.size(); i++) {
      if (!first) out += ",";
      first = false;
      out += "[\"" + funcChunks[i]->name + "\",0," +
             std::to_string(chunkOffs[i]) + "," +
             std::to_string(funcChunks[i]->bytes.size()) + ",16]";
    }
    for (int i = 0; i < (int)dChunks.size(); i++) {
      if (!first) out += ",";
      first = false;
      out += "[\"" + dChunks[i]->name + "\",1," +
             std::to_string(dataLabels[dChunks[i]->name]) + "," +
             std::to_string(dChunks[i]->bytes.size()) + ",16]";
    }
    out += "],\"symbols\":[";
    first = true;
    for (int i = 0; i < (int)funcChunks.size(); i++) {
      if (!first) out += ",";
      first = false;
      out += "[\"" + funcChunks[i]->name + "\"," + std::to_string(i) + ",0]";
    }
    for (int i = 0; i < (int)prog.globals.size(); i++) {
      if (!first) out += ",";
      first = false;
      out += "[\"" + prog.globals[i]->name + "\"," +
             std::to_string(chunkIdx["globals"]) + "," +
             std::to_string(i * 8) + "]";
    }
    out += "],\"relocs\":[";
    first = true;
    for (int i = 0; i < (int)funcChunks.size(); i++) {
      for (auto& r : funcChunks[i]->relocs) {
        int targetChunk = -1;
        int targetSec = r.targetSec;
        if (r.kind == 3) {
          targetSec = 2;
        } else {
          std::string targetName = r.targetName.substr(2);
          if (chunkIdx.count(targetName)) targetChunk = chunkIdx[targetName];
          targetSec = r.kind == 0 ? 0 : 1;
        }
        if (!first) out += ",";
        first = false;
        out += "[" + std::to_string(i) + ",0," + std::to_string(r.patchOff) +
               "," + std::to_string(r.kind) + "," + std::to_string(targetSec) +
               "," + std::to_string(targetChunk) + ",0," +
               std::to_string(r.addend) + ",\"" + r.importName + "\"]";
      }
    }
    out += "],\"sigs\":[";
    first = true;
    for (auto& c : funcChunks) {
      if (!first) out += ",";
      first = false;
      out += "[\"" + c->name + "\",\"" + c->sigP + ">" + c->sigR + "\"]";
    }
    out += "]}\n";
    return out;
  }
};

// ---------------------------------------------------------- AST adapter
// Convert the checked+optimized C++ AST into the WaNode encoding
// wasm.born consumes. Symbol ids are assigned per distinct Symbol;
// only identity and global-vs-local kind are observable to the
// backend (frame local order comes from its own scan). Converted
// nodes are cached by AST node identity: the optimizer shares
// subtrees (substitution, the $acc helper body), and sharing the
// WaNode matches Born list/record sharing. Expression conversion
// is iterative because flat operator chains can be thousands deep.
struct WaAdapter {
  WaGen& gen;
  std::map<const Symbol*, int> symIds;
  std::map<const Expr*, WaNodePtr> exprCache;
  std::map<const Stmt*, WaNodePtr> stmtCache;
  explicit WaAdapter(WaGen& g) : gen(g) {}

  static std::string typeStr(const Type& t) {
    switch (t.kind) {
      case TypeKind::Int: return "int";
      case TypeKind::Float: return "float";
      case TypeKind::Bool: return "bool";
      case TypeKind::Str: return "str";
      case TypeKind::Void: return "void";
      case TypeKind::List:
        return "list " + (t.elem ? typeStr(*t.elem) : std::string("unknown"));
      case TypeKind::Map:
        return "map str " + (t.elem ? typeStr(*t.elem) : std::string("unknown"));
      case TypeKind::Record: return t.record;
      default: return "unknown";
    }
  }
  int symId(const std::shared_ptr<Symbol>& sym) {
    if (!sym) return -1;
    auto it = symIds.find(sym.get());
    if (it != symIds.end()) return it->second;
    int id = (int)gen.symKind.size();
    symIds[sym.get()] = id;
    gen.symKind.push_back(sym->kind == Symbol::Global ? "global" : "var");
    return id;
  }
  static WaNodePtr makeNode(const std::string& kind, int line, int col,
                            const std::string& file) {
    auto n = std::make_shared<WaNode>();
    n->kind = kind;
    n->line = line;
    n->col = col;
    n->file = file;
    return n;
  }
  WaNodePtr exprNode(const ExprPtr& e) {
    auto n = makeNode("", e->line, e->col, e->file);
    n->typ = typeStr(e->type);
    n->c = e->astDepth;
    switch (e->kind) {
      case Expr::IntLit:
        n->kind = "IntLit"; n->ival = e->intVal; break;
      case Expr::FloatLit:
        n->kind = "FloatLit"; n->fval = e->floatVal; break;
      case Expr::BoolLit:
        n->kind = "BoolLit"; n->ival = e->boolVal ? 1 : 0; n->a = n->ival;
        break;
      case Expr::StrLit:
        n->kind = "StrLit"; n->sval = e->text; break;
      case Expr::Interp: n->kind = "Interp"; break;
      case Expr::Ident:
        n->kind = "Ident"; n->name = e->text; n->sym = symId(e->symbol);
        break;
      case Expr::ListLit: n->kind = "ListLit"; break;
      case Expr::RecordLit:
        n->kind = "RecordLit"; n->name = e->text;
        for (auto& f : e->fields) n->strs.push_back(f.first);
        break;
      case Expr::Call: n->kind = "Call"; n->name = e->text; break;
      case Expr::ModuleCall:
        n->kind = "ModuleCall"; n->name = e->text; n->sval = e->text2; break;
      case Expr::ModuleConst:
        n->kind = "ModuleConst"; n->name = e->text; n->sval = e->text2; break;
      case Expr::Field: n->kind = "Field"; n->name = e->text; break;
      case Expr::Index: n->kind = "Index"; break;
      case Expr::Unary: n->kind = "Unary"; n->name = e->text; break;
      case Expr::Binary: n->kind = "Binary"; n->name = e->text; break;
      case Expr::Ask: n->kind = "Ask"; break;
      case Expr::Cond: n->kind = "Cond"; break;
    }
    return n;
  }
  WaNodePtr convertExpr(const ExprPtr& root) {
    if (!root) return nullptr;
    auto cached = exprCache.find(root.get());
    if (cached != exprCache.end()) return cached->second;
    // Post-order with an explicit stack; children are args, or the
    // record-literal field values in order.
    struct Frame { ExprPtr e; size_t child; WaNodePtr node; };
    std::vector<Frame> stack;
    auto pushFrame = [&](const ExprPtr& e) {
      Frame f;
      f.e = e;
      f.child = 0;
      f.node = exprNode(e);
      exprCache[e.get()] = f.node;
      stack.push_back(std::move(f));
    };
    pushFrame(root);
    while (!stack.empty()) {
      Frame& fr = stack.back();
      size_t childCount =
          fr.e->kind == Expr::RecordLit ? fr.e->fields.size() : fr.e->args.size();
      if (fr.child < childCount) {
        ExprPtr kid = fr.e->kind == Expr::RecordLit
                          ? fr.e->fields[fr.child].second
                          : fr.e->args[fr.child];
        fr.child++;
        auto it = exprCache.find(kid.get());
        if (it != exprCache.end()) {
          fr.node->kids.push_back(it->second);
        } else {
          // Placeholder slot, filled when the child frame finishes;
          // kids stay in source order.
          fr.node->kids.push_back(nullptr);
          pushFrame(kid);
        }
      } else {
        WaNodePtr done = fr.node;
        stack.pop_back();
        if (!stack.empty()) {
          // Fill the placeholder this frame was pushed for (the
          // last null kid of the parent; frames finish in order).
          auto& pkids = stack.back().node->kids;
          for (size_t i = pkids.size(); i-- > 0;) {
            if (!pkids[i]) { pkids[i] = done; break; }
          }
        }
      }
    }
    return exprCache[root.get()];
  }
  std::vector<WaNodePtr> convertBlock(const std::vector<StmtPtr>& body) {
    std::vector<WaNodePtr> out;
    for (auto& s : body) out.push_back(convertStmt(s));
    return out;
  }
  WaNodePtr convertStmt(const StmtPtr& s) {
    auto cached = stmtCache.find(s.get());
    if (cached != stmtCache.end()) return cached->second;
    WaNodePtr n;
    switch (s->kind) {
      case Stmt::VarDecl: {
        n = makeNode("VarDecl", s->line, s->col, s->file);
        n->name = s->name;
        n->decl = typeStr(s->declaredType);
        n->typ = s->symbol ? typeStr(s->symbol->type) : n->decl;
        n->a = s->isFix ? 1 : 0;
        n->sym = symId(s->symbol);
        if (s->expr) n->kids.push_back(convertExpr(s->expr));
        break;
      }
      case Stmt::Assign:
      case Stmt::CompoundAssign: {
        n = makeNode(s->kind == Stmt::Assign ? "Assign" : "CompoundAssign",
                     s->line, s->col, s->file);
        n->name = s->op;
        n->kids.push_back(convertExpr(s->target));
        n->kids.push_back(convertExpr(s->expr));
        n->typ = n->kids[0]->typ;
        break;
      }
      case Stmt::Out:
      case Stmt::ExprStmt:
      case Stmt::Ret:
      case Stmt::Fail: {
        const char* kind = s->kind == Stmt::Out ? "Out"
                           : s->kind == Stmt::ExprStmt ? "ExprStmt"
                           : s->kind == Stmt::Ret ? "Ret" : "Fail";
        n = makeNode(kind, s->line, s->col, s->file);
        if (s->expr) n->kids.push_back(convertExpr(s->expr));
        break;
      }
      case Stmt::If: {
        n = makeNode("If", s->line, s->col, s->file);
        n->kids.push_back(convertExpr(s->expr));
        for (auto& st : convertBlock(s->body)) n->kids.push_back(st);
        for (auto& ei : s->elseIfs) {
          WaNodePtr m = makeNode("ElseIf", s->line, s->col, s->file);
          m->kids.push_back(convertExpr(ei.first));
          for (auto& st : convertBlock(ei.second)) m->kids.push_back(st);
          n->kids.push_back(m);
        }
        if (s->hasElse) {
          WaNodePtr m = makeNode("Else", s->line, s->col, s->file);
          m->kids = convertBlock(s->elseBody);
          n->kids.push_back(m);
        }
        break;
      }
      case Stmt::While: {
        n = makeNode("While", s->line, s->col, s->file);
        n->kids.push_back(convertExpr(s->expr));
        for (auto& st : convertBlock(s->body)) n->kids.push_back(st);
        break;
      }
      case Stmt::ForRange: {
        n = makeNode("ForRange", s->line, s->col, s->file);
        n->name = s->name;
        n->a = s->inclusive ? 1 : 0;
        n->typ = "int";
        n->sym = symId(s->symbol);
        int hidden = symId(s->hidden);
        n->b = hidden;
        n->strs.push_back("$end:" + std::to_string(hidden));
        n->kids.push_back(convertExpr(s->expr));
        n->kids.push_back(convertExpr(s->expr2));
        for (auto& st : convertBlock(s->body)) n->kids.push_back(st);
        break;
      }
      case Stmt::ForList: {
        n = makeNode("ForList", s->line, s->col, s->file);
        n->name = s->name;
        n->typ = s->symbol ? typeStr(s->symbol->type) : "unknown";
        n->sym = symId(s->symbol);
        int hiddenList = symId(s->hidden2);
        int hiddenIdx = symId(s->hidden);
        int hiddenLen = symId(s->hidden3);
        int hiddenElems = symId(s->hidden4);
        n->b = hiddenList;
        n->strs.push_back("$list:" + std::to_string(hiddenList));
        n->strs.push_back("$index:" + std::to_string(hiddenIdx));
        n->strs.push_back("$len:" + std::to_string(hiddenLen));
        n->strs.push_back("$elems:" + std::to_string(hiddenElems));
        n->kids.push_back(convertExpr(s->expr));
        for (auto& st : convertBlock(s->body)) n->kids.push_back(st);
        break;
      }
      case Stmt::Break:
        n = makeNode("Break", s->line, s->col, s->file);
        break;
      case Stmt::Continue:
        n = makeNode("Continue", s->line, s->col, s->file);
        break;
      case Stmt::Try: {
        n = makeNode("Try", s->line, s->col, s->file);
        n->name = s->name;
        n->a = (int)s->body.size();
        n->typ = "str";
        n->sym = symId(s->symbol);
        for (auto& st : convertBlock(s->body)) n->kids.push_back(st);
        WaNodePtr m = makeNode("Else", s->line, s->col, s->file);
        m->kids = convertBlock(s->elseBody);
        n->kids.push_back(m);
        break;
      }
    }
    stmtCache[s.get()] = n;
    return n;
  }
  WaProgram convert(Program& prog) {
    WaProgram out;
    out.hasStart = prog.hasStart;
    if (!prog.importOrder.empty()) {
      out.imports = prog.importOrder;
    } else {
      for (auto& m : prog.imports) out.imports.push_back(m);
    }
    for (auto& name : prog.recordOrder) {
      RecordDecl& rec = prog.records[name];
      WaNodePtr n = makeNode("Record", rec.line, rec.col, rec.file);
      n->name = rec.name;
      n->typ = rec.name;
      for (auto& f : rec.fields) {
        WaNodePtr fld = makeNode("Field", rec.line, rec.col, rec.file);
        fld->name = f.first;
        fld->decl = typeStr(f.second);
        fld->typ = fld->decl;
        n->kids.push_back(fld);
      }
      out.records.push_back(n);
    }
    for (auto& g : prog.globals) {
      WaNodePtr n = makeNode("Global", g.line, g.col, g.file);
      n->name = g.name;
      n->decl = typeStr(g.declaredType);
      n->typ = g.symbol ? typeStr(g.symbol->type) : n->decl;
      n->a = g.isFix ? 1 : 0;
      n->sym = symId(g.symbol);
      if (g.init) n->kids.push_back(convertExpr(g.init));
      out.globals.push_back(n);
    }
    for (auto& name : prog.functionOrder) {
      FuncDecl& fn = prog.functions[name];
      WaNodePtr n = makeNode("Func", fn.line, fn.col, fn.file);
      n->name = fn.name;
      n->decl = typeStr(fn.returnType);
      n->typ = n->decl;
      n->a = (int)fn.params.size();
      for (size_t i = 0; i < fn.params.size(); i++) {
        n->strs.push_back(fn.params[i].name);
        WaNodePtr p = makeNode("Param", fn.params[i].line, fn.params[i].col,
                               fn.params[i].file);
        p->name = fn.params[i].name;
        p->decl = typeStr(fn.params[i].type);
        p->typ = p->decl;
        if (i < fn.localsInOrder.size()) p->sym = symId(fn.localsInOrder[i]);
        n->kids.push_back(p);
      }
      for (auto& st : convertBlock(fn.body)) n->kids.push_back(st);
      out.funcs.push_back(n);
    }
    out.startBody = convertBlock(prog.startBody);
    return out;
  }
};

static std::vector<uint8_t> waGenerateWasm(Program& prog) {
  WaGen gen;
  WaAdapter adapter(gen);
  gen.prog = adapter.convert(prog);
  return gen.generate();
}
static std::string waEmitRuntimeJsonWasm(Program& prog) {
  WaGen gen;
  WaAdapter adapter(gen);
  gen.prog = adapter.convert(prog);
  return gen.emitRuntimeJson();
}

// ------------------------------------------------------------------ fmt
//
// born fmt: the canonical formatter. It rewrites a .born file in the
// one true style: two-space indent per block, spaces around operators,
// no trailing whitespace, at most one blank line, final newline.
// Comments and string contents are preserved exactly. Formatting is
// idempotent: fmt(fmt(x)) == fmt(x). The file must parse first; a file
// with a syntax error is reported, never mangled.

struct FmtTok {
  std::string text;
  bool isString = false;
  bool isComment = false;
};

static std::vector<FmtTok> fmtTokenizeLine(const std::string& line) {
  std::vector<FmtTok> toks;
  size_t i = 0, n = line.size();
  while (i < n) {
    char c = line[i];
    if (c == ' ' || c == '\t' || c == '\r') { i++; continue; }
    if (c == '/' && i + 1 < n && line[i + 1] == '/') {
      std::string text = line.substr(i);
      while (!text.empty() && (text.back() == ' ' || text.back() == '\t' ||
                               text.back() == '\r'))
        text.pop_back();
      // Canonical comment: "// text". Existing spacing after // is
      // kept (indented comment blocks stay indented); a missing space
      // is added.
      std::string body = text.substr(2);
      if (!body.empty() && body[0] != ' ' && body[0] != '\t')
        body = " " + body;
      toks.push_back({"//" + body, false, true});
      break;
    }
    if (c == '"') {
      // Scan a string literal, honoring {interpolation} nesting: a
      // quote inside { ... } starts a nested string, it does not end
      // this one. The literal is preserved byte for byte.
      std::function<size_t(size_t)> scanString = [&](size_t start) -> size_t {
        size_t j = start + 1;
        int depth = 0;
        while (j < n) {
          char ch = line[j];
          if (ch == '\\') { j += 2; continue; }
          if (ch == '{') { depth++; j++; continue; }
          if (ch == '}') { if (depth > 0) depth--; j++; continue; }
          if (ch == '"') {
            if (depth == 0) return j + 1;
            j = scanString(j);
            continue;
          }
          j++;
        }
        return j;
      };
      size_t j = scanString(i);
      toks.push_back({line.substr(i, j - i), true, false});
      i = j;
      continue;
    }
    if (std::isalpha((unsigned char)c) || c == '_') {
      size_t j = i;
      while (j < n && (std::isalnum((unsigned char)line[j]) || line[j] == '_'))
        j++;
      toks.push_back({line.substr(i, j - i), false, false});
      i = j;
      continue;
    }
    if (std::isdigit((unsigned char)c)) {
      size_t j = i;
      while (j < n && std::isdigit((unsigned char)line[j])) j++;
      if (j + 1 < n && line[j] == '.' &&
          std::isdigit((unsigned char)line[j + 1])) {
        j++;
        while (j < n && std::isdigit((unsigned char)line[j])) j++;
      }
      if (j < n && (line[j] == 'e' || line[j] == 'E')) {
        size_t k = j + 1;
        if (k < n && (line[k] == '+' || line[k] == '-')) k++;
        if (k < n && std::isdigit((unsigned char)line[k])) {
          while (k < n && std::isdigit((unsigned char)line[k])) k++;
          j = k;
        }
      }
      toks.push_back({line.substr(i, j - i), false, false});
      i = j;
      continue;
    }
    static const char* multi[] = {"..=", "..", "==", "!=", "<=", ">=",
                                  "+=", "-=", "*=", "/="};
    bool matched = false;
    for (const char* m : multi) {
      size_t len = strlen(m);
      if (line.compare(i, len, m) == 0) {
        toks.push_back({m, false, false});
        i += len;
        matched = true;
        break;
      }
    }
    if (matched) continue;
    toks.push_back({std::string(1, c), false, false});
    i++;
  }
  return toks;
}

static bool fmtIsWord(const FmtTok& t) {
  return !t.text.empty() &&
         (std::isalnum((unsigned char)t.text[0]) || t.text[0] == '_');
}

// Is the '-' at position i unary (negation) rather than subtraction?
static bool fmtUnaryMinus(const std::vector<FmtTok>& toks, size_t i) {
  if (toks[i].text != "-") return false;
  if (i == 0) return true;
  const std::string& prev = toks[i - 1].text;
  static const std::set<std::string> ops = {
      "=", "+", "-", "*", "/", "%", "==", "!=", "<", ">", "<=", ">=",
      "+=", "-=", "*=", "/=", "(", "[", "{", ",", ":", "..", "..="};
  if (ops.count(prev)) return true;
  static const std::set<std::string> kws = {
      "ret", "out", "if", "else", "while", "for", "in", "and", "or",
      "not", "var", "fix", "ask", "fail"};
  return kws.count(prev) > 0;
}

static std::string fmtJoinLine(const std::vector<FmtTok>& toks) {
  std::string out;
  for (size_t i = 0; i < toks.size(); i++) {
    const FmtTok& t = toks[i];
    if (i > 0) {
      const FmtTok& prev = toks[i - 1];
      bool space = true;
      if (t.isComment) {
        out += "  ";
        out += t.text;
        continue;
      }
      if (t.text == "," || t.text == ")" || t.text == "]" ||
          t.text == "." || t.text == ".." || t.text == "..=" ||
          t.text == ":")
        space = false;
      if (prev.text == "(" || prev.text == "[" || prev.text == "." ||
          prev.text == ".." || prev.text == "..=")
        space = false;
      if (t.text == "(" && (fmtIsWord(prev) || prev.text == ")" ||
                            prev.text == "]") &&
          prev.text != "if" && prev.text != "while" && prev.text != "for" &&
          prev.text != "else" && prev.text != "and" && prev.text != "or" &&
          prev.text != "not" && prev.text != "ret" && prev.text != "out")
        space = false;  // call: name(...)
      if (t.text == "[" && (fmtIsWord(prev) || prev.text == "]" ||
                            prev.text == ")" || prev.isString))
        space = false;  // index: xs[0]
      if (prev.text == "{" && t.text != "}") space = true;
      if (t.text == "}" && prev.text != "{") space = true;
      if (prev.text == "{" && t.text == "}") space = false;
      if (fmtUnaryMinus(toks, i - 1)) space = false;
      if (space) out += " ";
    }
    out += t.text;
  }
  return out;
}

static std::string formatSource(const std::string& source) {
  std::istringstream in(source);
  std::vector<std::string> lines;
  std::string l;
  while (std::getline(in, l)) lines.push_back(l);
  std::vector<std::string> out;
  int indent = 0;
  int bracketDepth = 0;
  bool pendingBlank = false;
  static const std::set<std::string> openers = {
      "start", "fun", "type", "if", "while", "for", "try"};
  for (auto& raw : lines) {
    std::vector<FmtTok> toks = fmtTokenizeLine(raw);
    if (toks.empty()) {
      if (!out.empty()) pendingBlank = true;
      continue;
    }
    if (pendingBlank) {
      out.push_back("");
      pendingBlank = false;
    }
    const std::string& first = toks[0].text;
    bool firstIsComment = toks[0].isComment;
    int level = indent;
    if (!firstIsComment && (first == "end" || first == "else"))
      level = std::max(0, indent - 1);
    if (bracketDepth > 0) {
      level = indent + 1;
      if (first == ")" || first == "]" || first == "}")
        level = indent;
    }
    std::string joined = fmtJoinLine(toks);
    out.push_back(std::string((size_t)level * 2, ' ') + joined);
    // Update bracket depth (strings/comments do not count).
    int net = 0;
    for (auto& t : toks) {
      if (t.isString || t.isComment) continue;
      if (t.text == "(" || t.text == "[" || t.text == "{") net++;
      if (t.text == ")" || t.text == "]" || t.text == "}") net--;
    }
    bool wasInBrackets = bracketDepth > 0;
    bracketDepth = std::max(0, bracketDepth + net);
    if (!wasInBrackets && bracketDepth == 0 && !firstIsComment) {
      // pub fun / pub type open a block like fun / type.
      bool pubOpener = first == "pub" && toks.size() > 1 &&
                       (toks[1].text == "fun" || toks[1].text == "type");
      if (openers.count(first) || pubOpener) indent++;
      else if (first == "end") indent = std::max(0, indent - 1);
      // "else" / "else if": dedented for its own line, body re-indents.
    }
  }
  std::string result;
  for (auto& line : out) result += line + "\n";
  if (result.empty()) result = "\n";
  return result;
}

// ------------------------------------------------------------------ CLI

static std::string truncateForDisplay(const std::string& s, size_t cap) {
  if (s.size() <= cap) return s;
  size_t end = cap;
  while (end > 0 && ((unsigned char)s[end] & 0xC0) == 0x80) end--;
  return s.substr(0, end) + "... (truncated)";
}

static void printError(const CompileError& e) {
  std::string msg = truncateForDisplay(e.message, 500);
  if (e.line > 0) {
    fprintf(stderr, "%s:%d:%d: error: %s\n", e.file.c_str(), e.line, e.col,
            msg.c_str());
    if (!e.sourceLine.empty()) {
      // Cap the displayed line; show a window around the column so
      // the caret still points at the right place on huge lines.
      const std::string& line = e.sourceLine;
      if (line.size() <= 200) {
        fprintf(stderr, "  %s\n", line.c_str());
        fprintf(stderr, "  %*s^\n", e.col > 0 ? e.col - 1 : 0, "");
      } else {
        size_t colIdx = e.col > 0 ? (size_t)e.col - 1 : 0;
        if (colIdx > line.size()) colIdx = line.size();
        size_t start = colIdx > 80 ? colIdx - 80 : 0;
        if (start + 200 > line.size()) start = line.size() - 200;
        std::string prefix = start > 0 ? "..." : "";
        std::string suffix = start + 200 < line.size() ? "..." : "";
        fprintf(stderr, "  %s%s%s\n", prefix.c_str(),
                line.substr(start, 200).c_str(), suffix.c_str());
        fprintf(stderr, "  %*s^\n",
                (int)(prefix.size() + (colIdx - start)), "");
      }
    }
  } else {
    fprintf(stderr, "%s: error: %s\n", e.file.c_str(), msg.c_str());
  }
}

// JSON string escaping. Invalid UTF-8 bytes (a source file can
// contain arbitrary bytes in a name or string) are replaced with
// U+FFFD so the output is always valid JSON.
static std::string jsonEscape(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size();) {
    unsigned char c = (unsigned char)s[i];
    switch (c) {
      case '"': out += "\\\""; i++; continue;
      case '\\': out += "\\\\"; i++; continue;
      case '\n': out += "\\n"; i++; continue;
      case '\r': out += "\\r"; i++; continue;
      case '\t': out += "\\t"; i++; continue;
      default: break;
    }
    if (c < 0x20) {
      char buf[8];
      snprintf(buf, sizeof(buf), "\\u%04x", c);
      out += buf;
      i++;
      continue;
    }
    if (c < 0x80) {
      out += (char)c;
      i++;
      continue;
    }
    // Validate a multi-byte UTF-8 sequence.
    size_t len = 0;
    uint32_t cp = 0, minCp = 0;
    if (c >= 0xC2 && c <= 0xDF) { len = 2; cp = c & 0x1F; minCp = 0x80; }
    else if (c >= 0xE0 && c <= 0xEF) { len = 3; cp = c & 0x0F; minCp = 0x800; }
    else if (c >= 0xF0 && c <= 0xF4) { len = 4; cp = c & 0x07; minCp = 0x10000; }
    bool valid = len > 0 && i + len <= s.size();
    if (valid) {
      for (size_t j = 1; j < len; j++) {
        unsigned char cc = (unsigned char)s[i + j];
        if ((cc & 0xC0) != 0x80) { valid = false; break; }
        cp = (cp << 6) | (cc & 0x3F);
      }
    }
    if (valid && (cp < minCp || cp > 0x10FFFF ||
                  (cp >= 0xD800 && cp <= 0xDFFF)))
      valid = false;
    if (valid) {
      out.append(s, i, len);
      i += len;
    } else {
      out += "\\ufffd";
      i++;
    }
  }
  return out;
}

// Machine-readable diagnostics for AI and tooling: exactly one JSON
// object on stdout, nothing else.
static void printJsonOk() { printf("{\"ok\":true,\"diagnostics\":[]}\n"); }
static void printJsonError(const CompileError& e) {
  printf("{\"ok\":false,\"diagnostics\":[{\"file\":\"%s\",\"line\":%d,"
         "\"column\":%d,\"message\":\"%s\",\"suggestion\":",
         jsonEscape(e.file).c_str(), e.line, e.col,
         jsonEscape(e.message).c_str());
  if (e.suggestion.empty()) printf("null");
  else printf("\"%s\"", jsonEscape(e.suggestion).c_str());
  printf(",\"source\":\"%s\"}]}\n", jsonEscape(e.sourceLine).c_str());
}
static void printJsonErrorMessage(const std::string& msg) {
  printJsonError(CompileError{"", 0, 0, msg, "", ""});
}

static void printUsage() {
  printf("%s\n\n", kVersion);
  printf("Usage:\n");
  printf("  born build [file.born] [-o <output>] [--target windows|linux|wasm] [--debug] [--offline] [--json]\n");
  printf("  born debug [file.born] [--break <line|file:line|function>] [--offline] [-- <program args>]\n");
  printf("  born check [file.born] [--offline] [--json]\n");
  printf("  born fmt <file.born> [--check] [--json]\n");
  printf("  born init [name] [--json]\n");
  printf("  born add <name>[@version] [--offline] [--json]\n");
  printf("  born add <git-url>[@ref] [--offline] [--json]\n");
  printf("  born add --path <dir> [--offline] [--json]\n");
  printf("  born search [text] [--offline] [--json]\n");
  printf("  born install [--offline] [--json]\n");
  printf("  born emit-runtime <file.born> --target windows|linux|wasm [-o <out.json>]\n");
  printf("  born lsp\n");
  printf("  born --version\n\n");
  printf("build compiles a Born program directly to a native executable:\n");
  printf("a Windows .exe with --target windows, a Linux ELF with --target linux,\n");
  printf("or a WebAssembly module with --target wasm (plus a host .html page).\n");
  printf("The default target is the operating system the compiler runs on.\n");
  printf("With no file, build and check use the born.toml package in the\n");
  printf("current folder (or above it) and build names the executable after\n");
  printf("the package. Dependencies in born.toml are resolved and verified\n");
  printf("against born.lock before compiling; --offline never fetches.\n");
  printf("init creates a package, add adds a dependency (by registry\n");
  printf("name, git URL, or local path) and installs it, search lists\n");
  printf("registry packages, and install fetches dependencies into the\n");
  printf("cache and writes born.lock. The registry index URL comes from\n");
  printf("$BORN_REGISTRY, else [registry] url in born.toml, else the\n");
  printf("default Born registry.\n");
  printf("check reports compile errors without building. fmt rewrites a\n");
  printf("file in the canonical style (--check only reports). --json prints\n");
  printf("machine-readable diagnostics for tools and AI.\n");
  printf("lsp runs the Born language server on stdio (diagnostics,\n");
  printf("completion, hover, definition, symbols, formatting) for editors\n");
  printf("that speak the Language Server Protocol; see editors/vscode/.\n");
  printf("build --debug writes an instrumented executable plus a .bdbg\n");
  printf("debug-info file beside it; debug builds and runs one under the\n");
  printf("Born debugger prompt (break/step/next/print/backtrace, help\n");
  printf("inside). Debug builds are native only (no wasm target).\n");
}

// Do two paths name the same file? equivalent() catches symlinks and
// hard links when both exist; otherwise compare canonical forms.
static bool samePath(const std::string& a, const std::string& b) {
  std::error_code ec;
  if (std::filesystem::exists(a, ec) && std::filesystem::exists(b, ec)) {
    std::error_code ec2;
    if (std::filesystem::equivalent(a, b, ec2) && !ec2) return true;
  }
  auto canon = [](const std::string& p) {
    std::error_code e1, e2;
    return std::filesystem::weakly_canonical(
               std::filesystem::absolute(p, e1), e2)
        .string();
  };
  return canon(a) == canon(b);
}

// Write all bytes and report failure (a full disk or /dev/full must
// not look like success). Checks the stream after write, flush, and
// close.
static bool writeFileChecked(const std::string& path, const char* data,
                             size_t size) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  out.write(data, (std::streamsize)size);
  out.flush();
  if (!out) return false;
  out.close();
  return !out.fail();
}

// Rewrite a file atomically: write a temp file in the same
// directory, then rename over the original. On any failure the
// original is untouched and the temp file is removed.
static bool writeFileAtomic(const std::string& path,
                            const std::string& content, std::string& err) {
  std::error_code ec;
  auto st = std::filesystem::status(path, ec);
  if (!ec && (st.permissions() & std::filesystem::perms::owner_write) ==
                 std::filesystem::perms::none) {
    err = "cannot write " + path + " (read-only)";
    return false;
  }
  std::filesystem::path p(path);
  std::filesystem::path dir = p.parent_path();
  if (dir.empty()) dir = ".";
  std::random_device rd;
  uint64_t seed = ((uint64_t)rd() << 32) ^ rd() ^
                  (uint64_t)std::chrono::steady_clock::now()
                      .time_since_epoch()
                      .count();
  std::filesystem::path tmp;
  for (int attempt = 0; attempt < 100; attempt++) {
    tmp = dir / (p.filename().string() + ".fmt-tmp-" +
                 std::to_string(seed + (uint64_t)attempt));
    if (!std::filesystem::exists(tmp, ec)) break;
    tmp.clear();
  }
  if (tmp.empty()) {
    err = "cannot write " + path;
    return false;
  }
  if (!writeFileChecked(tmp.string(), content.data(), content.size())) {
    std::filesystem::remove(tmp, ec);
    err = "cannot write " + path;
    return false;
  }
  if (!ec) std::filesystem::permissions(tmp, st.permissions(), ec);
  std::filesystem::rename(tmp, p, ec);
  if (ec) {
    std::error_code ec2;
    std::filesystem::remove(tmp, ec2);
    err = "cannot write " + path;
    return false;
  }
  return true;
}

// Minimal host page for a Born .wasm program. Glue only: it
// instantiates the module and provides the env imports (stdout,
// stdin via prompt, clock, libm, an in-memory file system). The
// program itself is Born compiled to WebAssembly. Byte-identical
// to cliWasmHostHtml in src-born/main.born.
static std::string wasmHostHtml(const std::string& wasmName) {
  return std::string(R"WA(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Born program</title>
<style>body{background:#121110;color:#e8e2d9;font:16px/1.6 system-ui,sans-serif;margin:24px}pre{background:#1b1917;border:1px solid #33302b;padding:16px;white-space:pre-wrap;word-break:break-word}</style>
</head><body><pre id="out"></pre>
<script>
const out=document.getElementById('out');
const dec=new TextDecoder(),enc=new TextEncoder();
let mem=null;const files=new Map(),handles=new Map();let nextH=3;
let stdin=new Uint8Array(0),stdinPos=0;
class BornExit extends Error{constructor(c){super('exit');this.code=c}}
function bytes(){return new Uint8Array(mem.buffer)}
function readStr(p,l){return dec.decode(bytes().subarray(p,p+l))}
function writeBytes(p,b,cap){const n=Math.min(b.length,cap);bytes().set(b.subarray(0,n),p);return n}
const env={
write(fd,p,l){out.textContent+=readStr(p,l);return l},
read_stdin(p,cap){if(stdinPos>=stdin.length){const line=prompt('Input:');if(line===null)return 0;stdin=enc.encode(line+'\n');stdinPos=0}const n=Math.min(cap,stdin.length-stdinPos);bytes().set(stdin.subarray(stdinPos,stdinPos+n),p);stdinPos+=n;return n},
exit(c){throw new BornExit(c)},
now_ms(){return BigInt(Date.now())},
sleep_ms(ms){const end=Date.now()+Number(ms);while(Date.now()<end){}},
sin:Math.sin,cos:Math.cos,pow:Math.pow,
fs_open_read(p,l){const d=files.get(readStr(p,l));if(!d)return -1;const h=nextH++;handles.set(h,{data:d,pos:0});return h},
fs_read(h,p,cap){const e=handles.get(h);if(!e||!e.data)return -1;const n=Math.min(cap,e.data.length-e.pos);if(n<=0)return 0;bytes().set(e.data.subarray(e.pos,e.pos+n),p);e.pos+=n;return n},
fs_open_write(p,l,a){const h=nextH++;handles.set(h,{path:readStr(p,l),chunks:[],append:!!a});return h},
fs_write(h,p,l){const e=handles.get(h);if(!e||!e.chunks)return 0;e.chunks.push(bytes().slice(p,p+l));return 1},
fs_close(h){const e=handles.get(h);if(e&&e.chunks){let t=0;for(const c of e.chunks)t+=c.length;const all=new Uint8Array(t);let o=0;for(const c of e.chunks){all.set(c,o);o+=c.length}if(e.append&&files.has(e.path)){const old=files.get(e.path);const m=new Uint8Array(old.length+all.length);m.set(old);m.set(all,old.length);files.set(e.path,m)}else files.set(e.path,all)}handles.delete(h)},
fs_exists(p,l){return files.has(readStr(p,l))?1:0},
fs_remove(p,l){return files.delete(readStr(p,l))?1:0},
fs_size(p,l){const d=files.get(readStr(p,l));return d?BigInt(d.length):-1n},
fs_is_dir(p,l){const d=readStr(p,l);if(d==='.'||d==='/'||d==='')return 1;const k=d.replace(/\/?$/,'/');if(files.has(k))return 1;for(const key of files.keys())if(key.startsWith(k))return 1;return 0},fs_mkdir(p,l){const k=readStr(p,l).replace(/\/?$/,'/');if(files.has(k))return 0;files.set(k,new Uint8Array(0));return 1},
fs_list(p,l,buf,cap){return writeBytes(buf,enc.encode([...files.keys()].sort().join('\n')),cap)},
fs_chmod(p,l){return files.has(readStr(p,l))?1:0},
arg_count(){return 0},arg_len(){return -1},arg_copy(){return -1},
env_len(){return -1},env_copy(){return -1},
cwd_copy(p,cap){return writeBytes(p,enc.encode('/'),cap)}};
WebAssembly.instantiateStreaming(fetch(')WA") + wasmName +
         R"WA('),{env}).then(({instance})=>{mem=instance.exports.memory;try{const code=instance.exports.main();if(code!==0)out.textContent+='\n[exit '+code+']'}catch(e){if(e instanceof BornExit){if(e.code!==0)out.textContent+='\n[exit '+e.code+']'}else if(e instanceof RangeError){out.textContent+='runtime error: stack overflow\n[exit 1]'}else{out.textContent+='\n'+e}}}).catch(e=>{out.textContent+='\n'+e});
</script></body></html>
)WA";
}
static std::string wasmHtmlPath(const std::string& outputPath) {
  if (outputPath.size() >= 5 &&
      outputPath.compare(outputPath.size() - 5, 5, ".wasm") == 0)
    return outputPath.substr(0, outputPath.size() - 5) + ".html";
  return outputPath + ".html";
}

// ------------------------------------------------------------------ packages
//
// born.toml manifests, born.lock, and the package cache. A package
// is a folder with a born.toml; dependencies are git URLs (fetched
// with the system git into $BORN_CACHE or ~/.born/cache) or local
// paths. Installing never runs package code: the only external
// programs run here are git and, for a registry index over HTTPS,
// curl/wget, always through an argv array (fork/exec on Linux,
// CreateProcess on Windows), never a shell. Every package is
// hashed with SHA-256 (implemented below) into born.lock and
// verified before build/check compiles anything. Since 2.14.0
// `born add name[@version]` and `born search` resolve through a
// JSON registry index (SPEC section 3.4) and then write an
// ordinary git dependency, so lock hashing and offline cache
// reuse are unchanged. This mirrors src-born/package.born.

struct Sha256 {
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  uint64_t total = 0;
  uint8_t block[64];
  size_t blockLen = 0;
  static uint32_t rotr(uint32_t x, int n) {
    return (x >> n) | (x << (32 - n));
  }
  void compress(const uint8_t* p) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b,
        0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
        0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7,
        0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
        0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152,
        0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
        0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
        0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
        0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
        0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
      w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
             ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
      uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^
                    (w[i - 15] >> 3);
      uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^
                    (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4],
             f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
      uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
      uint32_t ch = (e & f) ^ (~e & g);
      uint32_t t1 = hh + s1 + ch + k[i] + w[i];
      uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
      uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      uint32_t t2 = s0 + maj;
      hh = g; g = f; f = e; e = d + t1;
      d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }
  void update(const void* data, size_t len) {
    const uint8_t* p = (const uint8_t*)data;
    total += len;
    while (len > 0) {
      size_t take = std::min(len, sizeof(block) - blockLen);
      memcpy(block + blockLen, p, take);
      blockLen += take;
      p += take;
      len -= take;
      if (blockLen == sizeof(block)) {
        compress(block);
        blockLen = 0;
      }
    }
  }
  void update(const std::string& s) { update(s.data(), s.size()); }
  std::string hexDigest() {
    uint64_t bits = total * 8;
    uint8_t pad = 0x80;
    update(&pad, 1);
    uint8_t zero = 0;
    while (blockLen != 56) update(&zero, 1);
    uint8_t lenBytes[8];
    for (int i = 0; i < 8; i++) lenBytes[i] = (uint8_t)(bits >> (56 - 8 * i));
    // Feed the length without counting it in total again: update()
    // only uses total for the bit count captured above.
    update(lenBytes, 8);
    std::string out;
    for (int i = 0; i < 8; i++) out += hexPadded(h[i], 8);
    return out;
  }
};

// Run a program directly (no shell) with an argv array. When
// captureOut is set, stdout is collected; stderr is inherited so
// git's own diagnostics reach the user.
struct ProcessResult {
  bool started = false;
  int exitCode = 1;
  std::string out;
};

#ifdef _WIN32
// Minimal Win32 declarations (including windows.h would collide
// with names in this file). Layouts are the documented x86-64 ones.
#if defined(_MSC_VER) || defined(__MINGW32__)
#define BORN_DLLIMPORT __declspec(dllimport)
#define BORN_STDCALL __stdcall
#else
#define BORN_DLLIMPORT
#define BORN_STDCALL
#endif
extern "C" {
typedef void* BornHandle;
typedef uint32_t BornDword;
typedef int BornBool;
struct BornSecurityAttributes {
  BornDword length;
  void* descriptor;
  BornBool inherit;
};
struct BornStartupInfoA {
  BornDword cb;
  char* reserved;
  char* desktop;
  char* title;
  BornDword x, y, xSize, ySize, xCountChars, yCountChars, fillAttribute,
      flags;
  uint16_t showWindow, reserved2Count;
  uint8_t* reserved2;
  BornHandle stdInput, stdOutput, stdError;
};
struct BornProcessInformation {
  BornHandle process, thread;
  BornDword processId, threadId;
};
static_assert(sizeof(BornStartupInfoA) == 104, "STARTUPINFOA layout");
static_assert(sizeof(BornProcessInformation) == 24,
              "PROCESS_INFORMATION layout");
static_assert(sizeof(BornSecurityAttributes) == 24,
              "SECURITY_ATTRIBUTES layout");
BORN_DLLIMPORT BornBool BORN_STDCALL CreatePipe(BornHandle* readPipe,
                                                    BornHandle* writePipe,
                                                    BornSecurityAttributes* attrs,
                                                    BornDword size);
BORN_DLLIMPORT BornBool BORN_STDCALL SetHandleInformation(BornHandle h,
                                                              BornDword mask,
                                                              BornDword flags);
BORN_DLLIMPORT BornBool BORN_STDCALL CreateProcessA(
    const char* app, char* cmdLine, BornSecurityAttributes* procAttrs,
    BornSecurityAttributes* threadAttrs, BornBool inheritHandles,
    BornDword flags, void* env, const char* cwd, BornStartupInfoA* startup,
    BornProcessInformation* info);
BORN_DLLIMPORT BornDword BORN_STDCALL WaitForSingleObject(BornHandle h,
                                                              BornDword ms);
BORN_DLLIMPORT BornBool BORN_STDCALL GetExitCodeProcess(BornHandle h,
                                                            BornDword* code);
BORN_DLLIMPORT BornBool BORN_STDCALL CloseHandle(BornHandle h);
BORN_DLLIMPORT BornBool BORN_STDCALL ReadFile(BornHandle h, void* buf,
                                                  BornDword toRead,
                                                  BornDword* got,
                                                  void* overlapped);
BORN_DLLIMPORT BornHandle BORN_STDCALL GetStdHandle(BornDword which);
BORN_DLLIMPORT BornDword BORN_STDCALL GetModuleFileNameA(void* module,
                                                            char* path,
                                                            BornDword size);
}
static std::string winQuoteArg(const std::string& arg) {
  if (!arg.empty() &&
      arg.find_first_of(" \t\"") == std::string::npos)
    return arg;
  std::string out = "\"";
  size_t backslashes = 0;
  for (char c : arg) {
    if (c == '\\') {
      backslashes++;
      continue;
    }
    if (c == '"') {
      out.append(backslashes * 2 + 1, '\\');
      out += '"';
    } else {
      out.append(backslashes, '\\');
      out += c;
    }
    backslashes = 0;
  }
  out.append(backslashes * 2, '\\');
  out += '"';
  return out;
}
static ProcessResult runProcess(const std::vector<std::string>& argv,
                                bool captureOut) {
  ProcessResult result;
  if (argv.empty()) return result;
  std::string cmdLine;
  for (size_t i = 0; i < argv.size(); i++) {
    if (i) cmdLine += ' ';
    cmdLine += winQuoteArg(argv[i]);
  }
  BornHandle readPipe = nullptr, writePipe = nullptr;
  BornStartupInfoA startup{};
  startup.cb = sizeof(startup);
  if (captureOut) {
    BornSecurityAttributes attrs{};
    attrs.length = sizeof(attrs);
    attrs.inherit = 1;
    if (!CreatePipe(&readPipe, &writePipe, &attrs, 0)) return result;
    SetHandleInformation(readPipe, 1 /*HANDLE_FLAG_INHERIT*/, 0);
    startup.flags = 0x100;  // STARTF_USESTDHANDLES
    startup.stdInput = GetStdHandle((BornDword)-10);
    startup.stdOutput = writePipe;
    startup.stdError = GetStdHandle((BornDword)-12);
  }
  BornProcessInformation info{};
  std::vector<char> mutableCmd(cmdLine.begin(), cmdLine.end());
  mutableCmd.push_back('\0');
  BornBool ok = CreateProcessA(nullptr, mutableCmd.data(), nullptr,
                               nullptr, captureOut ? 1 : 0, 0, nullptr,
                               nullptr, &startup, &info);
  if (writePipe) CloseHandle(writePipe);
  if (!ok) {
    if (readPipe) CloseHandle(readPipe);
    return result;
  }
  result.started = true;
  if (captureOut) {
    char buf[8192];
    for (;;) {
      BornDword got = 0;
      if (!ReadFile(readPipe, buf, sizeof(buf), &got, nullptr) ||
          got == 0)
        break;
      result.out.append(buf, got);
    }
    CloseHandle(readPipe);
  }
  WaitForSingleObject(info.process, 0xFFFFFFFFu);
  BornDword code = 1;
  GetExitCodeProcess(info.process, &code);
  result.exitCode = (int)code;
  CloseHandle(info.thread);
  CloseHandle(info.process);
  return result;
}
#else
static ProcessResult runProcess(const std::vector<std::string>& argv,
                                bool captureOut) {
  ProcessResult result;
  if (argv.empty()) return result;
  int outPipe[2] = {-1, -1};
  int errPipe[2] = {-1, -1};
  if (captureOut && pipe(outPipe) != 0) return result;
  // The child reports an exec failure (errno) through this pipe;
  // a successful exec closes it (CLOEXEC) and the parent reads EOF.
  if (pipe(errPipe) != 0) {
    if (outPipe[0] >= 0) { close(outPipe[0]); close(outPipe[1]); }
    return result;
  }
  fcntl(errPipe[1], F_SETFD, FD_CLOEXEC);
  pid_t pid = fork();
  if (pid < 0) {
    if (outPipe[0] >= 0) { close(outPipe[0]); close(outPipe[1]); }
    close(errPipe[0]); close(errPipe[1]);
    return result;
  }
  if (pid == 0) {
    close(errPipe[0]);
    if (captureOut) {
      dup2(outPipe[1], 1);
      close(outPipe[0]);
      close(outPipe[1]);
    }
    std::vector<char*> cargv;
    for (auto& a : argv) cargv.push_back((char*)a.c_str());
    cargv.push_back(nullptr);
    execvp(cargv[0], cargv.data());
    int e = errno;
    (void)!write(errPipe[1], &e, sizeof(e));
    _exit(127);
  }
  close(errPipe[1]);
  if (captureOut) close(outPipe[1]);
  int execErr = 0;
  {
    char* dst = (char*)&execErr;
    size_t got = 0;
    while (got < sizeof(execErr)) {
      ssize_t n = read(errPipe[0], dst + got, sizeof(execErr) - got);
      if (n <= 0) break;
      got += (size_t)n;
    }
    if (got < sizeof(execErr)) execErr = 0;
  }
  close(errPipe[0]);
  if (captureOut) {
    char buf[8192];
    for (;;) {
      ssize_t n = read(outPipe[0], buf, sizeof(buf));
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) break;
      result.out.append(buf, (size_t)n);
    }
    close(outPipe[0]);
  }
  int status = 0;
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
  result.started = execErr == 0;
  if (WIFEXITED(status)) result.exitCode = WEXITSTATUS(status);
  else if (WIFSIGNALED(status)) result.exitCode = 128 + WTERMSIG(status);
  else result.exitCode = 1;
  return result;
}
#endif

static bool isPackageName(const std::string& name) {
  if (name.empty() || !std::islower((unsigned char)name[0])) return false;
  for (char c : name)
    if (!std::islower((unsigned char)c) &&
        !std::isdigit((unsigned char)c) && c != '_')
      return false;
  return true;
}
// Sanitize a folder/URL basename into a package name: lowercase,
// '-' and other separators become '_', other characters drop.
static std::string sanitizePackageName(const std::string& raw) {
  std::string out;
  for (char c : raw) {
    if (std::isupper((unsigned char)c))
      out += (char)std::tolower((unsigned char)c);
    else if (std::islower((unsigned char)c) ||
             std::isdigit((unsigned char)c) || c == '_')
      out += c;
    else if (c == '-' || c == '.' || c == ' ')
      out += '_';
  }
  while (!out.empty() && out.front() == '_') out.erase(out.begin());
  return out;
}
static bool validGitUrl(const std::string& url) {
  if (url.empty() || url[0] == '-') return false;
  for (unsigned char c : url)
    if (c <= ' ' || c == 0x7f) return false;
  return url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0 ||
         url.rfind("git@", 0) == 0 || url.rfind("ssh://", 0) == 0 ||
         url.rfind("file://", 0) == 0;
}
static bool validGitRef(const std::string& ref) {
  if (ref.empty() || ref[0] == '-' || ref[0] == '.') return false;
  if (ref.find("..") != std::string::npos) return false;
  for (char c : ref)
    if (!std::isalnum((unsigned char)c) && c != '.' && c != '_' &&
        c != '/' && c != '-')
      return false;
  return true;
}
// A package folder inside a git repository (monorepo layout):
// a relative path that cannot escape the checkout.
static bool validSubdir(const std::string& subdir) {
  if (subdir.empty()) return false;
  for (unsigned char c : subdir)
    if (c <= ' ' || c == 0x7f || c == '\\') return false;
  std::filesystem::path p(subdir);
  if (p.is_absolute()) return false;
  std::string norm = p.lexically_normal().generic_string();
  return norm == subdir && norm != "." && norm != ".." &&
         norm.rfind("../", 0) != 0;
}
// The host part of an http(s) URL, without port or userinfo.
static std::string urlHost(const std::string& url) {
  size_t scheme = url.find("://");
  if (scheme == std::string::npos) return "";
  std::string rest = url.substr(scheme + 3);
  size_t end = rest.find_first_of("/?#");
  std::string authority = rest.substr(0, end);
  size_t at = authority.rfind('@');
  if (at != std::string::npos) authority = authority.substr(at + 1);
  if (!authority.empty() && authority[0] == '[') {
    size_t close = authority.find(']');
    if (close == std::string::npos) return "";
    authority = authority.substr(0, close + 1);
  } else {
    size_t colon = authority.find(':');
    if (colon != std::string::npos) authority = authority.substr(0, colon);
  }
  for (char& c : authority) c = (char)std::tolower((unsigned char)c);
  return authority;
}
// Registry indexes are fetched over HTTPS; file:// names a
// local index and http:// is loopback development only.
static bool validRegistryUrl(const std::string& url) {
  if (url.empty() || url[0] == '-') return false;
  for (unsigned char c : url)
    if (c <= ' ' || c == 0x7f) return false;
  if (url.rfind("file://", 0) == 0) return url.size() > 7;
  if (url.rfind("https://", 0) == 0) return !urlHost(url).empty();
  if (url.rfind("http://", 0) == 0) {
    std::string host = urlHost(url);
    return host == "127.0.0.1" || host == "localhost" ||
           host == "[::1]";
  }
  return false;
}
static bool isStdModuleOrKeyword(const std::string& name) {
  static const std::set<std::string> reserved = {
      "fs", "net", "json", "math", "time", "str", "os", "bit",
      "gc", "gui", "thread", "server", "crypto", "db", "regex",
      "zip", "csv", "audio", "notify", "game", "ffi", "socket", "stream", "big", "dec", "raw", "start", "end",
      "fun", "ret", "var", "fix", "type", "import", "as", "pub",
      "if", "else", "for", "while", "break", "continue", "in",
      "out", "ask", "try", "fail", "and", "or", "not", "true",
      "false", "int", "float", "bool", "list", "map"};
  return reserved.count(name) != 0;
}
static std::string trimWs(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) a++;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' ||
                   s[b - 1] == '\r' || s[b - 1] == '\n'))
    b--;
  return s.substr(a, b - a);
}

struct DepSpec {
  std::string name;
  std::string git;      // git URL, or empty for a path dependency
  std::string ref;      // tag/branch/rev value, may be empty
  std::string refKind;  // "tag", "branch", "rev", or empty
  std::string path;     // local path as written, or empty
  std::string subdir;   // package folder inside the git repo
  int line = 0;
};
struct Manifest {
  std::string file;  // born.toml path as opened
  std::string dir;   // package folder
  std::string name;
  std::string version;
  std::string main;  // [package] main, may be empty
  std::string registryUrl;  // [registry] url, may be empty
  std::vector<DepSpec> deps;
};
struct LockEntry {
  std::string name, source, ref, commit, sha256;
};

// A small TOML subset reader for born.toml / born.lock: sections,
// string values, and inline tables of strings. Anything outside
// the subset is an error naming file and line.
struct TomlReader {
  std::string file;
  std::vector<std::string> lines;
  TomlReader(std::string f, const std::string& text) : file(std::move(f)) {
    std::istringstream in(text);
    std::string l;
    while (std::getline(in, l)) lines.push_back(l);
    g_sourceLines[file] = lines;
  }
  [[noreturn]] void error(int line, const std::string& msg) const {
    fail(file, line, 1, msg, line >= 1 && line <= (int)lines.size()
                                ? lines[line - 1]
                                : "");
  }
  // Strip a trailing # comment that is outside any string.
  static std::string stripComment(const std::string& s) {
    bool inStr = false;
    for (size_t i = 0; i < s.size(); i++) {
      if (inStr) {
        if (s[i] == '\\') i++;
        else if (s[i] == '"') inStr = false;
      } else if (s[i] == '"') inStr = true;
      else if (s[i] == '#') return s.substr(0, i);
    }
    return s;
  }
  // Parse a double-quoted basic string starting at pos (which must
  // point at the opening quote); advances pos past the close.
  std::string parseString(const std::string& s, size_t& pos,
                          int line) const {
    if (pos >= s.size() || s[pos] != '"')
      error(line, "expected a quoted string in " + file);
    pos++;
    std::string out;
    for (;;) {
      if (pos >= s.size())
        error(line, "string is not closed with a quote in " + file);
      char c = s[pos++];
      if (c == '"') break;
      if ((unsigned char)c < 0x20)
        error(line, "control character in string in " + file);
      if (c != '\\') {
        out += c;
        continue;
      }
      if (pos >= s.size())
        error(line, "string is not closed with a quote in " + file);
      char e = s[pos++];
      switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        case 'r': out += '\r'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'u':
        case 'U': {
          int digits = e == 'u' ? 4 : 8;
          if (pos + digits > s.size())
            error(line, "bad unicode escape in " + file);
          uint32_t cp = 0;
          for (int i = 0; i < digits; i++) {
            char hch = s[pos++];
            cp <<= 4;
            if (hch >= '0' && hch <= '9') cp += hch - '0';
            else if (hch >= 'a' && hch <= 'f') cp += hch - 'a' + 10;
            else if (hch >= 'A' && hch <= 'F') cp += hch - 'A' + 10;
            else error(line, "bad unicode escape in " + file);
          }
          if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
            error(line, "bad unicode escape in " + file);
          if (cp < 0x80) out += (char)cp;
          else if (cp < 0x800) {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 0x3F));
          } else if (cp < 0x10000) {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
          } else {
            out += (char)(0xF0 | (cp >> 18));
            out += (char)(0x80 | ((cp >> 12) & 0x3F));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
          }
          break;
        }
        default:
          error(line, std::string("unknown escape '\\") + e +
                          "' in string in " + file);
      }
    }
    return out;
  }
  static void skipWs(const std::string& s, size_t& pos) {
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) pos++;
  }
  // One "key = value" line. Value is a string or an inline table
  // of strings; returns the string, or fills table.
  void parseKeyValue(const std::string& raw, int line, std::string& key,
                     std::string& value,
                     std::map<std::string, std::string>* table) const {
    std::string s = stripComment(raw);
    size_t pos = 0;
    skipWs(s, pos);
    size_t keyStart = pos;
    while (pos < s.size() &&
           (std::isalnum((unsigned char)s[pos]) || s[pos] == '_' ||
            s[pos] == '-'))
      pos++;
    key = s.substr(keyStart, pos - keyStart);
    if (key.empty())
      error(line, "expected a key in " + file + ", like: name = \"app\"");
    skipWs(s, pos);
    if (pos >= s.size() || s[pos] != '=')
      error(line, "expected '=' after key '" + key + "' in " + file);
    pos++;
    skipWs(s, pos);
    if (pos < s.size() && s[pos] == '{') {
      if (!table)
        error(line, "key '" + key + "' must be a string in " + file);
      pos++;
      skipWs(s, pos);
      if (pos < s.size() && s[pos] == '}') {
        pos++;
      } else {
        for (;;) {
          skipWs(s, pos);
          size_t ks = pos;
          while (pos < s.size() &&
                 (std::isalnum((unsigned char)s[pos]) ||
                  s[pos] == '_' || s[pos] == '-'))
            pos++;
          std::string k = s.substr(ks, pos - ks);
          if (k.empty())
            error(line, "expected a key inside { ... } in " + file);
          skipWs(s, pos);
          if (pos >= s.size() || s[pos] != '=')
            error(line, "expected '=' after key '" + k + "' in " + file);
          pos++;
          skipWs(s, pos);
          std::string v = parseString(s, pos, line);
          if (!table->emplace(k, v).second)
            error(line, "key '" + k + "' is given twice in " + file);
          skipWs(s, pos);
          if (pos < s.size() && s[pos] == ',') {
            pos++;
            continue;
          }
          if (pos < s.size() && s[pos] == '}') {
            pos++;
            break;
          }
          error(line, "expected ',' or '}' inside { ... } in " + file);
        }
      }
    } else {
      value = parseString(s, pos, line);
    }
    skipWs(s, pos);
    if (pos != s.size())
      error(line, "unexpected text after the value in " + file);
  }
};

static Manifest parseManifest(const std::string& manifestPath) {
  std::string text, readErr;
  if (!readFileText(manifestPath, text, readErr))
    fail(manifestPath, 0, 0, readErr, "");
  TomlReader toml(manifestPath, text);
  Manifest m;
  m.file = manifestPath;
  std::filesystem::path dir = std::filesystem::path(manifestPath).parent_path();
  m.dir = dir.empty() ? "." : dir.string();
  std::string section;
  std::set<std::string> seenSections, seenKeys, seenDeps;
  for (size_t i = 0; i < toml.lines.size(); i++) {
    int line = (int)i + 1;
    std::string s = trimWs(TomlReader::stripComment(toml.lines[i]));
    if (s.empty()) continue;
    if (s.front() == '[') {
      if (s.size() < 3 || s.back() != ']')
        toml.error(line, "bad section header in " + manifestPath +
                             ", like: [package]");
      section = trimWs(s.substr(1, s.size() - 2));
      if (section != "package" && section != "dependencies" &&
          section != "registry")
        toml.error(line, "unknown section [" + section + "] in " +
                             manifestPath +
                             " (sections are [package], [registry], "
                             "and [dependencies])");
      if (!seenSections.insert(section).second)
        toml.error(line, "section [" + section + "] is given twice in " +
                             manifestPath);
      continue;
    }
    if (section.empty())
      toml.error(line, "key outside any section in " + manifestPath +
                           "; put it under [package], [registry], or "
                           "[dependencies]");
    std::string key, value;
    std::map<std::string, std::string> table;
    bool isTable = false;
    {
      // Peek: an inline table value is only for dependencies.
      size_t eq = TomlReader::stripComment(toml.lines[i]).find('=');
      std::string after = eq == std::string::npos
                              ? ""
                              : trimWs(TomlReader::stripComment(
                                            toml.lines[i])
                                            .substr(eq + 1));
      isTable = !after.empty() && after.front() == '{';
    }
    toml.parseKeyValue(toml.lines[i], line, key, value,
                       section == "dependencies" ? &table : nullptr);
    if (section == "registry") {
      if (key != "url")
        toml.error(line, "unknown key '" + key +
                             "' in [registry] in " + manifestPath +
                             " (the only key is url)");
      if (!seenKeys.insert("registry:" + key).second)
        toml.error(line, "key 'url' is given twice in [registry] in " +
                             manifestPath);
      if (!validRegistryUrl(value))
        toml.error(line, "invalid registry URL '" + value +
                             "' (use https://... for a registry "
                             "index, file://... for a local index, or "
                             "http://127.0.0.1/... for local "
                             "development)");
      m.registryUrl = value;
      continue;
    }
    if (section == "package") {
      if (key != "name" && key != "version" && key != "main")
        toml.error(line, "unknown key '" + key + "' in [package] in " +
                             manifestPath +
                             " (keys are name, version, main)");
      if (!seenKeys.insert(key).second)
        toml.error(line, "key '" + key + "' is given twice in " +
                             manifestPath);
      if (value.empty())
        toml.error(line, "key '" + key + "' must not be empty in " +
                             manifestPath);
      if (key == "name") m.name = value;
      else if (key == "version") m.version = value;
      else m.main = value;
      continue;
    }
    // [dependencies]
    if (!isPackageName(key))
      toml.error(line, "invalid dependency name '" + key + "' in " +
                           manifestPath +
                           " (package names are lowercase letters, "
                           "digits, and underscores, starting with a "
                           "letter)");
    if (!seenDeps.insert(key).second)
      toml.error(line, "dependency '" + key + "' is given twice in " +
                           manifestPath);
    DepSpec dep;
    dep.name = key;
    dep.line = line;
    if (!isTable) {
      dep.git = value;  // plain string = git URL, no ref
    } else {
      for (auto& kv : table) {
        if (kv.first == "git") dep.git = kv.second;
        else if (kv.first == "path") dep.path = kv.second;
        else if (kv.first == "subdir") dep.subdir = kv.second;
        else if (kv.first == "tag" || kv.first == "branch" ||
                 kv.first == "rev") {
          if (!dep.refKind.empty())
            toml.error(line, "dependency '" + key +
                                 "' has more than one of tag, branch, "
                                 "rev in " +
                                 manifestPath);
          dep.refKind = kv.first;
          dep.ref = kv.second;
        } else {
          toml.error(line, "unknown key '" + kv.first +
                               "' for dependency '" + key + "' in " +
                               manifestPath +
                               " (keys are git, tag, branch, rev, "
                               "path, subdir)");
        }
      }
    }
    if (!dep.path.empty() && (!dep.git.empty() || !dep.refKind.empty()))
      toml.error(line, "dependency '" + key +
                           "' cannot combine path with git/tag/branch/"
                           "rev in " +
                           manifestPath);
    if (!dep.path.empty() && !dep.subdir.empty())
      toml.error(line, "dependency '" + key +
                           "' is a path dependency and cannot give a "
                           "subdir in " +
                           manifestPath +
                           " (point path at the package folder "
                           "itself)");
    if (!dep.subdir.empty() && !validSubdir(dep.subdir))
      toml.error(line, "dependency '" + key +
                           "' has an invalid subdir '" + dep.subdir +
                           "' in " + manifestPath +
                           " (subdir is a relative folder inside the "
                           "git repository)");
    if (dep.path.empty() && dep.git.empty())
      toml.error(line, "dependency '" + key +
                           "' needs a git URL or a path in " +
                           manifestPath);
    if (!dep.git.empty() && !validGitUrl(dep.git))
      toml.error(line, "dependency '" + key +
                           "' has an invalid git URL in " +
                           manifestPath +
                           " (URLs start with https://, http://, "
                           "git@, ssh://, or file://)");
    if (!dep.ref.empty() && !validGitRef(dep.ref))
      toml.error(line, "dependency '" + key + "' has an invalid " +
                           dep.refKind + " ref '" + dep.ref + "' in " +
                           manifestPath);
    if (!dep.path.empty()) {
      for (unsigned char c : dep.path)
        if (c < 0x20 || c == 0x7f)
          toml.error(line, "dependency '" + key +
                               "' has an invalid path in " +
                               manifestPath);
    }
    m.deps.push_back(dep);
  }
  if (m.name.empty())
    fail(manifestPath, 0, 0,
         manifestPath + " has no [package] name; add: name = \"app\"",
         "");
  if (!isPackageName(m.name))
    fail(manifestPath, 0, 0,
         "invalid package name '" + m.name + "' in " + manifestPath +
             " (package names are lowercase letters, digits, and "
             "underscores, starting with a letter)",
         "");
  if (!m.main.empty()) {
    // The entry must be a .born file inside the package folder.
    // (Existence is checked when the entry is actually used, so
    // born add can install before main.born is written.)
    bool bad = m.main.size() < 6 ||
               m.main.substr(m.main.size() - 5) != ".born" ||
               m.main[0] == '/' || m.main[0] == '\\' ||
               std::filesystem::path(m.main).is_absolute();
    int depth = 0;
    std::string part;
    auto flush = [&]() {
      if (part == "..") {
        depth--;
        if (depth < 0) bad = true;
      } else if (!part.empty() && part != ".") depth++;
      part.clear();
    };
    for (char c : m.main) {
      if (c == '/' || c == '\\') flush();
      else part += c;
    }
    flush();
    if (bad || depth == 0)
      fail(manifestPath, 0, 0,
           "[package] main '" + m.main + "' in " + manifestPath +
               " must be a .born file inside the package folder",
           "");
  }
  return m;
}

static std::vector<LockEntry> parseLock(const std::string& lockPath) {
  std::string text, readErr;
  if (!readFileText(lockPath, text, readErr))
    fail(lockPath, 0, 0, readErr, "");
  TomlReader toml(lockPath, text);
  std::vector<LockEntry> entries;
  std::set<std::string> seen;
  LockEntry* cur = nullptr;
  std::set<std::string> curKeys;
  for (size_t i = 0; i < toml.lines.size(); i++) {
    int line = (int)i + 1;
    std::string s = trimWs(TomlReader::stripComment(toml.lines[i]));
    if (s.empty()) continue;
    if (s == "[[package]]") {
      entries.push_back(LockEntry());
      cur = &entries.back();
      curKeys.clear();
      continue;
    }
    if (s.front() == '[')
      toml.error(line, "unknown section in " + lockPath +
                           " (born.lock is generated; run: born "
                           "install)");
    if (!cur)
      toml.error(line, "key outside [[package]] in " + lockPath +
                           " (born.lock is generated; run: born "
                           "install)");
    std::string key, value;
    toml.parseKeyValue(toml.lines[i], line, key, value, nullptr);
    if (!curKeys.insert(key).second)
      toml.error(line, "key '" + key + "' is given twice in " + lockPath);
    if (key == "name") cur->name = value;
    else if (key == "source") cur->source = value;
    else if (key == "ref") cur->ref = value;
    else if (key == "commit") cur->commit = value;
    else if (key == "sha256") cur->sha256 = value;
    else
      toml.error(line, "unknown key '" + key + "' in " + lockPath +
                           " (born.lock is generated; run: born "
                           "install)");
  }
  for (auto& e : entries) {
    if (e.name.empty() || e.source.empty() || e.sha256.empty())
      fail(lockPath, 0, 0,
           lockPath +
               " is incomplete (born.lock is generated; run: born "
               "install)",
           "");
    if (!seen.insert(e.name).second)
      fail(lockPath, 0, 0,
           "package '" + e.name + "' is given twice in " + lockPath,
           "");
  }
  return entries;
}

static std::string tomlQuote(const std::string& s) {
  std::string out = "\"";
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20 || c == 0x7f) {
          char buf[8];
          snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else out += (char)c;
    }
  }
  out += '"';
  return out;
}

static std::string packageCacheRoot() {
  const char* env = getenv("BORN_CACHE");
  std::string root;
  if (env && *env) {
    root = env;
  } else {
#ifdef _WIN32
    const char* home = getenv("USERPROFILE");
#else
    const char* home = getenv("HOME");
#endif
    if (!home || !*home)
      fail("born.toml", 0, 0,
           "cannot find the package cache (set BORN_CACHE or HOME)",
           "");
    root = (std::filesystem::path(home) / ".born" / "cache").string();
  }
  std::error_code ec;
  return std::filesystem::weakly_canonical(
             std::filesystem::absolute(root, ec), ec)
      .string();
}

// SHA-256 over every file under dir, sorted by relative path
// (forward slashes), excluding .git/ and .born/: for each file,
// relpath bytes + "\n" + file bytes + "\n".
static std::string hashPackageDir(const std::string& dir,
                                  const std::string& name) {
  std::vector<std::pair<std::string, std::string>> files;
  std::error_code ec;
  std::filesystem::recursive_directory_iterator it(
      dir, std::filesystem::directory_options::skip_permission_denied,
      ec);
  if (ec)
    fail(dir, 0, 0, "cannot read package '" + name + "' folder " + dir,
         "");
  for (auto& entry : it) {
    std::filesystem::path rel =
        std::filesystem::relative(entry.path(), dir, ec);
    if (ec) continue;
    bool excluded = false;
    for (auto& part : rel)
      if (part == ".git" || part == ".born") excluded = true;
    if (excluded) {
      if (entry.is_directory(ec)) it.disable_recursion_pending();
      continue;
    }
    std::error_code ec2;
    if (entry.is_regular_file(ec2))
      files.push_back({rel.generic_string(), entry.path().string()});
  }
  std::sort(files.begin(), files.end());
  Sha256 sha;
  for (auto& f : files) {
    sha.update(f.first);
    sha.update("\n", 1);
    std::ifstream in(f.second, std::ios::binary);
    if (!in)
      fail(f.second, 0, 0, "cannot read " + f.second, "");
    char buf[65536];
    while (in) {
      in.read(buf, sizeof(buf));
      std::streamsize got = in.gcount();
      if (got > 0) sha.update(buf, (size_t)got);
    }
    if (in.bad()) fail(f.second, 0, 0, "cannot read " + f.second, "");
    sha.update("\n", 1);
  }
  return sha.hexDigest();
}

// The entry file of a package folder: [package] main if set, else
// main.born, else <name>.born, else src/main.born.
static std::string packageEntry(const Manifest& m) {
  auto inside = [&](const std::string& rel) {
    // Reject absolute paths and .. escapes: the entry must stay
    // inside the package folder.
    std::filesystem::path p(rel);
    if (p.is_absolute() || rel.empty() || rel[0] == '/' ||
        rel[0] == '\\')
      fail(m.file, 0, 0,
           "[package] main '" + rel + "' in " + m.file +
               " must be a relative path inside the package folder",
           "");
    std::vector<std::string> parts;
    std::string cur;
    auto flush = [&]() {
      if (cur.empty() || cur == ".") {
        cur.clear();
        return;
      }
      if (cur == "..") {
        if (parts.empty())
          fail(m.file, 0, 0,
               "[package] main '" + rel + "' in " + m.file +
                   " escapes the package folder",
               "");
        parts.pop_back();
      } else parts.push_back(cur);
      cur.clear();
    };
    for (char c : rel) {
      if (c == '/' || c == '\\') flush();
      else cur += c;
    }
    flush();
    if (parts.empty())
      fail(m.file, 0, 0,
           "[package] main '" + rel + "' in " + m.file +
               " must name a .born file inside the package folder",
           "");
    std::filesystem::path out = m.dir;
    for (auto& part : parts) out /= part;
    return out.lexically_normal().string();
  };
  auto checkInside = [&](const std::string& entry) {
    // A symlinked entry must not escape the package folder either.
    std::error_code ec;
    std::string canonEntry =
        std::filesystem::canonical(entry, ec).generic_string();
    if (ec) return entry;
    std::string canonDir =
        std::filesystem::canonical(m.dir, ec).generic_string();
    if (ec) return entry;
    if (canonEntry != canonDir &&
        canonEntry.rfind(canonDir + "/", 0) != 0)
      fail(m.file, 0, 0,
           "package '" + m.name + "' entry file " + entry +
               " escapes the package folder " + m.dir,
           "");
    return entry;
  };
  if (!m.main.empty()) {
    if (m.main.size() < 6 ||
        m.main.substr(m.main.size() - 5) != ".born")
      fail(m.file, 0, 0,
           "[package] main '" + m.main + "' in " + m.file +
               " must be a .born file",
           "");
    std::string entry = inside(m.main);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(entry, ec))
      fail(m.file, 0, 0,
           "package '" + m.name + "' main file " + entry +
               " does not exist (from [package] main in " + m.file +
               ")",
           "");
    return checkInside(entry);
  }
  for (const std::string& rel : std::vector<std::string>{
           "main.born", m.name + ".born", "src/main.born"}) {
    std::string entry = inside(rel);
    std::error_code ec;
    if (std::filesystem::is_regular_file(entry, ec))
      return checkInside(entry);
  }
  fail(m.file, 0, 0,
       "package '" + m.name + "' in " + m.dir +
           " has no entry file (looked for main.born, " + m.name +
           ".born, src/main.born; or set [package] main in " + m.file +
           ")",
       "");
}

struct ResolvedPackage {
  DepSpec spec;
  std::string dir;
  std::string entry;
  std::string source;  // lock source: "git <url>" or "path <as written>"
  std::string commit;  // git only
  std::string sha256;
  Manifest manifest;
};
struct PackageResolution {
  Manifest root;
  std::vector<ResolvedPackage> packages;  // sorted by name
  std::map<std::string, std::string> entryByName;
};

static ProcessResult gitRun(const std::vector<std::string>& args,
                            bool captureOut) {
  std::vector<std::string> argv = {"git"};
  argv.insert(argv.end(), args.begin(), args.end());
  return runProcess(argv, captureOut);
}
static std::string gitCapture(const std::vector<std::string>& args,
                              const std::string& what,
                              const std::string& pkgName) {
  ProcessResult r = gitRun(args, true);
  if (!r.started)
    fail("born.toml", 0, 0,
         "cannot run git for package '" + pkgName +
             "' (is git installed and on PATH?)",
         "");
  if (r.exitCode != 0)
    fail("born.toml", 0, 0,
         "git " + what + " failed for package '" + pkgName + "'", "");
  return trimWs(r.out);
}
static void gitMust(const std::vector<std::string>& args,
                    const std::string& what,
                    const std::string& pkgName) {
  ProcessResult r = gitRun(args, true);
  if (!r.started)
    fail("born.toml", 0, 0,
         "cannot run git for package '" + pkgName +
             "' (is git installed and on PATH?)",
         "");
  if (r.exitCode != 0)
    fail("born.toml", 0, 0,
         "git " + what + " failed for package '" + pkgName + "'", "");
}
static std::string gitHead(const std::string& dir,
                           const std::string& pkgName) {
  std::string head =
      gitCapture({"-C", dir, "rev-parse", "HEAD"}, "rev-parse", pkgName);
  bool ok = head.size() == 40 || head.size() == 64;
  for (char c : head)
    if (!std::isxdigit((unsigned char)c) || std::isupper((unsigned char)c))
      ok = false;
  if (!ok)
    fail(dir, 0, 0,
         "package cache folder " + dir +
             " is not a usable git checkout; remove it and run: "
             "born install",
         "");
  return head;
}

// Make sure a git dependency is present in the cache at the right
// commit. lockEntry is the matching born.lock entry (same source
// and ref) or nullptr. Returns the HEAD commit.
static std::string ensureGitPackage(const DepSpec& spec,
                                    const std::string& cacheDir,
                                    bool offline, bool installMode,
                                    const LockEntry* lockEntry,
                                    bool lockExists) {
  std::error_code ec;
  bool exists = std::filesystem::is_directory(cacheDir, ec);
  bool hasGit = exists &&
                std::filesystem::exists(
                    std::filesystem::path(cacheDir) / ".git", ec);
  auto lockMismatch = [&]() -> std::string {
    fail("born.lock", 0, 0,
         "package '" + spec.name +
             "' does not match born.lock (run: born install)",
         "");
  };
  auto checkoutRef = [&](bool online) {
    if (spec.ref.empty()) {
      if (online) gitMust({"-C", cacheDir, "checkout", "--quiet",
                           "origin/HEAD"},
                          "checkout", spec.name);
      return;
    }
    if (online && spec.refKind == "branch") {
      gitMust({"-C", cacheDir, "checkout", "--quiet", "-B", spec.ref,
               "origin/" + spec.ref},
              "checkout", spec.name);
    } else {
      gitMust({"-C", cacheDir, "checkout", "--quiet", spec.ref},
              "checkout", spec.name);
    }
  };
  if (exists && !hasGit)
    fail(cacheDir, 0, 0,
         "package cache folder " + cacheDir +
             " exists but is not a git checkout; remove it and run: "
             "born install",
         "");
  if (!exists) {
    if (offline) {
      if (lockExists) return lockMismatch();
      fail("born.toml", 0, 0,
           "package '" + spec.name +
               "' is not in the package cache and --offline was "
               "given (run: born install)",
           "");
    }
    std::filesystem::create_directories(
        std::filesystem::path(cacheDir).parent_path(), ec);
    ProcessResult clone = gitRun(
        {"clone", "--quiet", "--", spec.git, cacheDir}, true);
    if (!clone.started || clone.exitCode != 0) {
      std::error_code ec2;
      std::filesystem::remove_all(cacheDir, ec2);
      if (!clone.started)
        fail("born.toml", 0, 0,
             "cannot run git for package '" + spec.name +
                 "' (is git installed and on PATH?)",
             "");
      fail("born.toml", 0, 0,
           "git clone failed for package '" + spec.name + "'", "");
    }
    checkoutRef(false);
    std::string head = gitHead(cacheDir, spec.name);
    if (lockEntry && head != lockEntry->commit) {
      // A branch (or the default branch) moved since the lock was
      // written: go to the locked commit, which the clone has.
      gitMust({"-C", cacheDir, "checkout", "--quiet",
               lockEntry->commit},
              "checkout", spec.name);
      head = gitHead(cacheDir, spec.name);
      if (head != lockEntry->commit) return lockMismatch();
    }
    return head;
  }
  // Cache checkout already present. Its origin must be the
  // dependency URL; anything else means the cache was tampered
  // with or reused for a different source.
  {
    ProcessResult origin =
        gitRun({"-C", cacheDir, "remote", "get-url", "origin"}, true);
    if (origin.started && origin.exitCode == 0 &&
        trimWs(origin.out) != spec.git)
      fail(cacheDir, 0, 0,
           "package cache folder " + cacheDir +
               " has a different git origin than born.toml; remove "
               "it and run: born install",
           "");
  }
  std::string head = gitHead(cacheDir, spec.name);
  if (lockEntry && head == lockEntry->commit)
    return head;  // reuse offline, no fetch
  if (offline) {
    if (lockEntry) return lockMismatch();
    if (!spec.ref.empty()) {
      // Satisfy the ref from what is already fetched, if possible.
      ProcessResult target = gitRun(
          {"-C", cacheDir, "rev-parse", "--verify", "--quiet",
           spec.ref + "^{commit}"},
          true);
      if (!target.started || target.exitCode != 0)
        fail("born.toml", 0, 0,
             "package '" + spec.name + "' ref '" + spec.ref +
                 "' is not in the package cache and --offline was "
                 "given (run: born install)",
             "");
      if (trimWs(target.out) != head) {
        gitMust({"-C", cacheDir, "checkout", "--quiet", spec.ref},
                "checkout", spec.name);
        head = gitHead(cacheDir, spec.name);
      }
    }
    return head;
  }
  gitMust({"-C", cacheDir, "fetch", "--quiet", "--tags", "origin"},
          "fetch", spec.name);
  if (lockEntry) {
    gitMust({"-C", cacheDir, "checkout", "--quiet", lockEntry->commit},
            "checkout", spec.name);
    head = gitHead(cacheDir, spec.name);
    if (head != lockEntry->commit) return lockMismatch();
    return head;
  }
  (void)installMode;
  checkoutRef(true);
  return gitHead(cacheDir, spec.name);
}

enum class ResolveMode { Install, BuildCheck };

// Extra git dependencies from direct URL imports in source code
// (3.3.0), set by the CLI before resolvePackages. They resolve
// through the same cache and born.lock as born.toml dependencies;
// build/check pins a URL import that has no lock entry yet and
// drops pins left by removed URL imports, while born.toml
// dependencies keep the strict lock behavior. Mirrors
// pkgSetExtraDeps in src-born/package.born.
static std::vector<DepSpec> gExtraDeps;

// Turn a direct URL import spec into a git dependency, or fail
// with a clear error. The package name is the sanitized repo
// basename and must match the fetched package's born.toml name,
// exactly like `born add <url>`.
static DepSpec pkgUrlDep(const std::string& spec,
                         const std::string& file) {
  std::string url = spec, ref;
  for (size_t i = 0; i < spec.size(); i++) {
    if (spec[i] != '@') continue;
    std::string left = spec.substr(0, i);
    std::string right = spec.substr(i + 1);
    if (!validGitUrl(left) || !validGitRef(right)) continue;
    size_t schemeEnd = left.find("://");
    size_t pathStart = schemeEnd == std::string::npos
                           ? left.find(':')
                           : left.find('/', schemeEnd + 3);
    if (pathStart == std::string::npos || pathStart + 1 >= left.size())
      continue;
    url = left;
    ref = right;
    break;
  }
  if (!validGitUrl(url))
    fail(file, 0, 0,
         "invalid git URL '" + spec +
             "' in direct URL import (URLs start with https://, "
             "http://, git@, ssh://, or file://; add a ref like: "
             "import \"https://github.com/user/repo@v1.0.0\")",
         "");
  DepSpec dep;
  dep.name = urlImportAlias(spec);
  if (dep.name.empty())
    fail(file, 0, 0,
         "cannot tell a package name from the URL '" + url +
             "'; the repository name must become a valid package "
             "name (lowercase letters, digits, underscores)",
         "");
  dep.git = url;
  dep.ref = ref;
  dep.refKind = ref.empty() ? "" : "rev";
  return dep;
}

// Resolve the root manifest's dependencies (transitively, flat),
// fetching/verifying as the mode requires, and write born.lock
// when installing or when build/check had to install because the
// lock was missing.
static PackageResolution resolvePackagesRoot(const Manifest& rootManifest,
                                             const std::string& manifestPath,
                                             bool offline,
                                             ResolveMode mode) {
  PackageResolution result;
  result.root = rootManifest;
  std::string lockPath =
      (std::filesystem::path(result.root.dir) / "born.lock").string();
  std::error_code ec;
  bool lockExists = std::filesystem::is_regular_file(lockPath, ec);
  std::vector<LockEntry> lock;
  std::map<std::string, LockEntry> lockByName;
  if (lockExists) {
    lock = parseLock(lockPath);
    for (auto& e : lock) lockByName[e.name] = e;
  }
  struct Request {
    DepSpec spec;
    std::string declaringDir;
    std::string declaringManifest;
  };
  std::vector<Request> queue;
  for (auto& dep : result.root.deps)
    queue.push_back({dep, result.root.dir, manifestPath});
  std::set<std::string> extraNames;
  for (auto& dep : gExtraDeps) {
    extraNames.insert(dep.name);
    queue.push_back({dep, result.root.dir, manifestPath});
  }
  std::map<std::string, ResolvedPackage> resolved;
  std::map<std::string, std::string> identity;  // name -> source key
  for (size_t qi = 0; qi < queue.size(); qi++) {
    Request req = queue[qi];
    const DepSpec& spec = req.spec;
    if (spec.name == result.root.name)
      fail(req.declaringManifest, spec.line, 1,
           "package '" + spec.name +
               "' cannot depend on itself (the root package has "
               "the same name)",
           sourceLineOf(req.declaringManifest, spec.line));
    std::string dir, source, key;
    if (!spec.path.empty()) {
      std::filesystem::path p(spec.path);
      if (p.is_relative()) p = std::filesystem::path(req.declaringDir) / p;
      dir = std::filesystem::weakly_canonical(
                std::filesystem::absolute(p, ec), ec)
                .string();
      source = "path " + spec.path;
      key = "path " + dir;
    } else {
      std::string cacheDir =
          (std::filesystem::path(packageCacheRoot()) /
           (spec.name + "-" +
            hexPadded(fnv1a64(spec.git + "@" + spec.ref), 16)))
              .string();
      dir = cacheDir;
      source = "git " + spec.git;
      if (!spec.subdir.empty()) source += "#" + spec.subdir;
      key = "git " + spec.git + "@" + spec.refKind + ":" + spec.ref +
            "#" + spec.subdir;
    }
    auto existing = identity.find(spec.name);
    if (existing != identity.end()) {
      if (existing->second != key)
        fail(req.declaringManifest, spec.line, 1,
             "package '" + spec.name +
                 "' is requested with conflicting sources; "
                 "transitive dependencies are resolved flat, so "
                 "every package must ask for the same source and ref",
             sourceLineOf(req.declaringManifest, spec.line));
      continue;
    }
    identity[spec.name] = key;
    const LockEntry* lockEntry = nullptr;
    auto lockIt = lockByName.find(spec.name);
    if (lockIt != lockByName.end() && lockIt->second.source == source &&
        lockIt->second.ref == spec.ref)
      lockEntry = &lockIt->second;
    if (mode == ResolveMode::BuildCheck && lockExists &&
        !lockEntry && !extraNames.count(spec.name))
      fail(lockPath, 0, 0,
           "package '" + spec.name +
               "' does not match born.lock (run: born install)",
           "");
    ResolvedPackage pkg;
    pkg.spec = spec;
    pkg.dir = dir;
    pkg.source = source;
    if (!spec.path.empty()) {
      if (!std::filesystem::is_directory(dir, ec))
        fail(req.declaringManifest, spec.line, 1,
             "package '" + spec.name + "' path '" + spec.path +
                 "' does not exist (looked for " + dir + ")",
             sourceLineOf(req.declaringManifest, spec.line));
    } else {
      pkg.commit = ensureGitPackage(spec, dir, offline,
                                    mode == ResolveMode::Install,
                                    lockEntry, lockExists);
      if (!spec.subdir.empty()) {
        dir = (std::filesystem::path(dir) / spec.subdir)
                  .lexically_normal()
                  .string();
        pkg.dir = dir;
        if (!std::filesystem::is_directory(dir, ec))
          fail(req.declaringManifest, spec.line, 1,
               "package '" + spec.name + "' subdir '" + spec.subdir +
                   "' does not exist in " + spec.git + " at '" +
                   spec.ref + "' (looked for " + dir + ")",
               sourceLineOf(req.declaringManifest, spec.line));
      }
    }
    std::string depManifestPath =
        (std::filesystem::path(dir) / "born.toml").string();
    if (!std::filesystem::is_regular_file(depManifestPath, ec))
      fail(depManifestPath, 0, 0,
           "package '" + spec.name + "' in " + dir +
               " has no born.toml manifest",
           "");
    pkg.manifest = parseManifest(depManifestPath);
    if (pkg.manifest.name != spec.name)
      fail(depManifestPath, 0, 0,
           "package in " + dir + " is named '" + pkg.manifest.name +
               "' in its born.toml, but the dependency asks for '" +
               spec.name + "'",
           "");
    pkg.entry = packageEntry(pkg.manifest);
    for (auto& dep : pkg.manifest.deps)
      queue.push_back({dep, dir, pkg.manifest.file});
    resolved[spec.name] = pkg;
  }
  for (auto& kv : resolved) result.packages.push_back(kv.second);
  std::sort(result.packages.begin(), result.packages.end(),
            [](const ResolvedPackage& a, const ResolvedPackage& b) {
              return a.spec.name < b.spec.name;
            });
  for (auto& pkg : result.packages) {
    pkg.sha256 = hashPackageDir(pkg.dir, pkg.spec.name);
    if (mode == ResolveMode::Install && !pkg.spec.git.empty()) {
      // A tampered cache checkout whose HEAD still matches the
      // lock: restore tracked files, then re-hash. Untracked
      // leftovers still fail the check below.
      auto lockIt = lockByName.find(pkg.spec.name);
      if (lockIt != lockByName.end() &&
          lockIt->second.source == pkg.source &&
          lockIt->second.ref == pkg.spec.ref &&
          lockIt->second.commit == pkg.commit &&
          lockIt->second.sha256 != pkg.sha256) {
        gitMust({"-C", pkg.dir, "checkout", "--quiet", "-f",
                 pkg.commit},
                "checkout", pkg.spec.name);
        pkg.sha256 = hashPackageDir(pkg.dir, pkg.spec.name);
        if (pkg.sha256 != lockIt->second.sha256)
          fail(lockPath, 0, 0,
               "package '" + pkg.spec.name +
                   "' cache folder " + pkg.dir +
                   " does not match born.lock; remove it and run: "
                   "born install",
               "");
      }
    }
    result.entryByName[pkg.spec.name] = pkg.entry;
  }
  if (mode == ResolveMode::BuildCheck && lockExists) {
    bool lockDirty = false;
    for (auto& pkg : result.packages) {
      auto eit = lockByName.find(pkg.spec.name);
      if (eit == lockByName.end()) {
        // A direct URL import with no pin yet: pin it now.
        if (extraNames.count(pkg.spec.name)) {
          lockDirty = true;
          continue;
        }
        fail(lockPath, 0, 0,
             "package '" + pkg.spec.name +
                 "' does not match born.lock (run: born install)",
             "");
      }
      const LockEntry& e = eit->second;
      if (e.source != pkg.source || e.ref != pkg.spec.ref ||
          e.commit != pkg.commit || e.sha256 != pkg.sha256)
        fail(lockPath, 0, 0,
             "package '" + pkg.spec.name +
                 "' does not match born.lock (run: born install)",
             "");
    }
    for (auto& e : lock)
      if (!resolved.count(e.name)) {
        // A pin left by a removed URL import is dropped when
        // URL imports are in play; otherwise strict.
        if (!extraNames.empty()) {
          lockDirty = true;
          continue;
        }
        fail(lockPath, 0, 0,
             "package '" + e.name +
                 "' does not match born.lock (run: born install)",
             "");
      }
    if (!lockDirty) return result;
    // Fall through and rewrite born.lock with the new pin set.
  }
  bool writeLock = mode == ResolveMode::Install ||
                   !result.packages.empty();
  if (writeLock) {
    std::string text = "# Generated by born install. Do not edit.\n";
    for (auto& pkg : result.packages) {
      text += "\n[[package]]\n";
      text += "name = " + tomlQuote(pkg.spec.name) + "\n";
      text += "source = " + tomlQuote(pkg.source) + "\n";
      text += "ref = " + tomlQuote(pkg.spec.ref) + "\n";
      text += "commit = " + tomlQuote(pkg.commit) + "\n";
      text += "sha256 = " + tomlQuote(pkg.sha256) + "\n";
    }
    std::string writeErr;
    if (!writeFileAtomic(lockPath, text, writeErr))
      fail(lockPath, 0, 0, writeErr, "");
  }
  return result;
}

static PackageResolution resolvePackages(const std::string& manifestPath,
                                         bool offline,
                                         ResolveMode mode) {
  return resolvePackagesRoot(parseManifest(manifestPath), manifestPath,
                             offline, mode);
}

// Find born.toml at or above startDir (absolute), or "".
static std::string findManifestUpward(const std::string& startDir) {
  std::error_code ec;
  std::filesystem::path dir = std::filesystem::weakly_canonical(
      std::filesystem::absolute(startDir, ec), ec);
  for (;;) {
    std::filesystem::path candidate = dir / "born.toml";
    if (std::filesystem::is_regular_file(candidate, ec))
      return candidate.string();
    if (!dir.has_parent_path() || dir.parent_path() == dir) return "";
    dir = dir.parent_path();
  }
}

static std::string cwdBasename() {
  std::error_code ec;
  std::filesystem::path cwd = std::filesystem::current_path(ec);
  std::string name = cwd.filename().string();
  if (name.empty()) name = cwd.parent_path().filename().string();
  return name;
}
static void writeNewManifest(const std::string& name) {
  std::string text = "[package]\nname = " + tomlQuote(name) +
                     "\nversion = \"0.1.0\"\nmain = \"main.born\"\n";
  std::string writeErr;
  if (!writeFileAtomic("born.toml", text, writeErr))
    fail("born.toml", 0, 0, writeErr, "");
}

static int pkgInit(const std::string& givenName, bool json) {
  std::error_code ec;
  if (std::filesystem::exists("born.toml", ec))
    fail("born.toml", 0, 0,
         "born.toml already exists in this folder", "");
  std::string name = givenName;
  if (name.empty()) name = sanitizePackageName(cwdBasename());
  if (!isPackageName(name))
    fail("born.toml", 0, 0,
         "invalid package name '" + name +
             "' (package names are lowercase letters, digits, and "
             "underscores, starting with a letter); try: born init "
             "<name>",
         "");
  writeNewManifest(name);
  bool madeMain = false;
  if (!std::filesystem::exists("main.born", ec)) {
    std::string hello = "start\n  out \"hello from " + name + "\"\nend\n";
    std::string writeErr;
    if (!writeFileAtomic("main.born", hello, writeErr))
      fail("main.born", 0, 0, writeErr, "");
    madeMain = true;
  }
  if (json) printJsonOk();
  else {
    printf("created born.toml for package '%s'\n", name.c_str());
    if (madeMain) printf("created main.born\n");
  }
  return 0;
}

static std::string depLine(const DepSpec& dep) {
  if (!dep.path.empty())
    return dep.name + " = { path = " + tomlQuote(dep.path) + " }";
  std::string line =
      dep.name + " = { git = " + tomlQuote(dep.git);
  if (!dep.ref.empty())
    line += ", " + dep.refKind + " = " + tomlQuote(dep.ref);
  if (!dep.subdir.empty())
    line += ", subdir = " + tomlQuote(dep.subdir);
  return line + " }";
}

// Add or replace one dependency line in a born.toml, preserving
// the rest of the file.
static void upsertDependency(const std::string& manifestPath,
                             const DepSpec& dep) {
  // Validate the existing manifest before editing it.
  parseManifest(manifestPath);
  std::string text, readErr;
  if (!readFileText(manifestPath, text, readErr))
    fail(manifestPath, 0, 0, readErr, "");
  std::vector<std::string> lines;
  {
    std::istringstream in(text);
    std::string l;
    while (std::getline(in, l)) lines.push_back(l);
  }
  std::string section;
  int depSectionLine = -1, lastDepLine = -1, existingLine = -1;
  for (size_t i = 0; i < lines.size(); i++) {
    std::string s = trimWs(TomlReader::stripComment(lines[i]));
    if (s.empty()) continue;
    if (s.front() == '[' && s.back() == ']') {
      section = trimWs(s.substr(1, s.size() - 2));
      if (section == "dependencies") depSectionLine = (int)i;
      continue;
    }
    if (section != "dependencies") continue;
    lastDepLine = (int)i;
    size_t eq = s.find('=');
    if (eq != std::string::npos && trimWs(s.substr(0, eq)) == dep.name)
      existingLine = (int)i;
  }
  std::string line = depLine(dep);
  if (existingLine >= 0) {
    lines[existingLine] = line;
  } else if (depSectionLine >= 0) {
    int at = lastDepLine >= 0 ? lastDepLine + 1 : depSectionLine + 1;
    lines.insert(lines.begin() + at, line);
  } else {
    if (!lines.empty() && !trimWs(lines.back()).empty())
      lines.push_back("");
    lines.push_back("[dependencies]");
    lines.push_back(line);
  }
  std::string out;
  for (auto& l : lines) out += l + "\n";
  std::string writeErr;
  if (!writeFileAtomic(manifestPath, out, writeErr))
    fail(manifestPath, 0, 0, writeErr, "");
}

// ------------------------------------------------------------------ registry
//
// A registry is one JSON index file (SPEC section 3.4): name ->
// versions -> git/tag/rev/subdir/sha256/description. This
// mirrors the registry code in src-born/package.born, including
// error messages; keep the two in step.

static const char* kRegistryDefault =
    "https://raw.githubusercontent.com/nardjay/born-language/"
    "main/registry/index.json";

struct RegVersion {
  std::string version, git, ref, refKind, subdir, sha256,
      description;
};
struct RegPackage {
  std::string name, description;
  std::vector<RegVersion> versions;  // newest first
};

static std::vector<std::string> splitChar(const std::string& s,
                                          char sep) {
  std::vector<std::string> parts;
  size_t start = 0;
  for (;;) {
    size_t at = s.find(sep, start);
    if (at == std::string::npos) {
      parts.push_back(s.substr(start));
      return parts;
    }
    parts.push_back(s.substr(start, at - start));
    start = at + 1;
  }
}
static bool validVersionId(const std::string& id,
                           bool numericNoLeadingZero) {
  if (id.empty()) return false;
  bool allDigits = true;
  for (unsigned char c : id) {
    if (!std::isdigit(c)) allDigits = false;
    if (!std::isalnum(c) && c != '-') return false;
  }
  return !(numericNoLeadingZero && allDigits && id.size() > 1 &&
           id[0] == '0');
}
// Semantic versions: MAJOR.MINOR.PATCH with optional
// -prerelease and +build (build ignored for precedence).
static bool validVersion(const std::string& v) {
  std::string core = v;
  size_t plus = v.find('+');
  if (plus != std::string::npos) {
    core = v.substr(0, plus);
    std::string build = v.substr(plus + 1);
    if (build.empty()) return false;
    for (auto& id : splitChar(build, '.'))
      if (!validVersionId(id, false)) return false;
  }
  size_t dash = core.find('-');
  if (dash != std::string::npos) {
    std::string pre = core.substr(dash + 1);
    core = core.substr(0, dash);
    if (pre.empty()) return false;
    for (auto& id : splitChar(pre, '.'))
      if (!validVersionId(id, true)) return false;
  }
  auto parts = splitChar(core, '.');
  if (parts.size() != 3) return false;
  for (auto& part : parts) {
    if (part.empty() || part.size() > 9) return false;
    if (part.size() > 1 && part[0] == '0') return false;
    for (unsigned char c : part)
      if (!std::isdigit(c)) return false;
  }
  return true;
}
static std::string versionPre(const std::string& v) {
  std::string core = v.substr(0, v.find('+'));
  size_t dash = core.find('-');
  return dash == std::string::npos ? "" : core.substr(dash + 1);
}
static bool isNumericId(const std::string& id) {
  if (id.empty()) return false;
  for (unsigned char c : id)
    if (!std::isdigit(c)) return false;
  return true;
}
static int compareVersion(const std::string& a,
                          const std::string& b) {
  auto coreOf = [](const std::string& v) {
    std::string core = v.substr(0, v.find('+'));
    core = core.substr(0, core.find('-'));
    std::vector<long> nums;
    for (auto& part : splitChar(core, '.'))
      nums.push_back(std::stol(part));
    return nums;
  };
  auto ca = coreOf(a), cb = coreOf(b);
  for (int i = 0; i < 3; i++)
    if (ca[i] != cb[i]) return ca[i] < cb[i] ? -1 : 1;
  std::string pa = versionPre(a), pb = versionPre(b);
  if (pa.empty() && pb.empty()) return 0;
  if (pa.empty()) return 1;
  if (pb.empty()) return -1;
  auto idsA = splitChar(pa, '.'), idsB = splitChar(pb, '.');
  size_t shared = std::min(idsA.size(), idsB.size());
  for (size_t i = 0; i < shared; i++) {
    if (idsA[i] == idsB[i]) continue;
    bool na = isNumericId(idsA[i]), nb = isNumericId(idsB[i]);
    if (na && nb) {
      if (idsA[i].size() != idsB[i].size())
        return idsA[i].size() < idsB[i].size() ? -1 : 1;
      return idsA[i] < idsB[i] ? -1 : 1;
    }
    if (na) return -1;
    if (nb) return 1;
    return idsA[i] < idsB[i] ? -1 : 1;
  }
  if (idsA.size() == idsB.size()) return 0;
  return idsA.size() < idsB.size() ? -1 : 1;
}
static std::string cleanDescription(const std::string& desc) {
  std::string out;
  bool lastSpace = true;
  for (unsigned char c : desc) {
    if (c <= ' ' || c == 0x7f) {
      if (!lastSpace) {
        out += ' ';
        lastSpace = true;
      }
    } else {
      out += (char)c;
      lastSpace = false;
    }
    if (out.size() >= 200) break;
  }
  return trimWs(out);
}

struct RegistryParser {
  std::string text, url;
  size_t pos = 0;
  [[noreturn]] void failAt(const std::string& msg) const {
    fail(url, 0, 0,
         "registry index at " + url + " is malformed: " + msg, "");
  }
  void skipWs() {
    while (pos < text.size() &&
           (text[pos] == ' ' || text[pos] == '\t' ||
            text[pos] == '\n' || text[pos] == '\r'))
      pos++;
  }
  int peek() {
    skipWs();
    return pos < text.size() ? (unsigned char)text[pos] : -1;
  }
  void expect(char ch, const std::string& what) {
    if (peek() != ch)
      failAt("expected " + what + " at byte " +
             std::to_string(pos));
    pos++;
  }
  static void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out += (char)cp;
    else if (cp < 0x800) {
      out += (char)(0xC0 | (cp >> 6));
      out += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += (char)(0xE0 | (cp >> 12));
      out += (char)(0x80 | ((cp >> 6) & 0x3F));
      out += (char)(0x80 | (cp & 0x3F));
    } else {
      out += (char)(0xF0 | (cp >> 18));
      out += (char)(0x80 | ((cp >> 12) & 0x3F));
      out += (char)(0x80 | ((cp >> 6) & 0x3F));
      out += (char)(0x80 | (cp & 0x3F));
    }
  }
  uint32_t parseHex4() {
    if (pos + 4 > text.size())
      failAt("bad unicode escape in a string");
    uint32_t cp = 0;
    for (int i = 0; i < 4; i++) {
      char c = text[pos + i];
      cp <<= 4;
      if (c >= '0' && c <= '9') cp += c - '0';
      else if (c >= 'a' && c <= 'f') cp += c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') cp += c - 'A' + 10;
      else failAt("bad unicode escape in a string");
    }
    pos += 4;
    return cp;
  }
  std::string parseString() {
    if (peek() != '"')
      failAt("expected a string at byte " + std::to_string(pos));
    pos++;
    std::string out;
    while (pos < text.size()) {
      unsigned char c = (unsigned char)text[pos];
      if (c == '"') {
        pos++;
        return out;
      }
      if (c < 0x20)
        failAt("control character in a string at byte " +
               std::to_string(pos));
      if (c != '\\') {
        out += (char)c;
        pos++;
        continue;
      }
      if (pos + 1 >= text.size()) failAt("unterminated string");
      char e = text[pos + 1];
      pos += 2;
      switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          uint32_t cp = parseHex4();
          if (cp >= 0xD800 && cp <= 0xDBFF && pos + 6 <= text.size() &&
              text[pos] == '\\' && text[pos + 1] == 'u') {
            size_t save = pos;
            pos += 2;
            uint32_t lo = 0;
            bool ok = true;
            for (int i = 0; i < 4; i++) {
              char h = text[pos + i];
              lo <<= 4;
              if (h >= '0' && h <= '9') lo += h - '0';
              else if (h >= 'a' && h <= 'f') lo += h - 'a' + 10;
              else if (h >= 'A' && h <= 'F') lo += h - 'A' + 10;
              else ok = false;
            }
            if (ok && lo >= 0xDC00 && lo <= 0xDFFF) {
              cp = 0x10000 + (cp - 0xD800) * 0x400 + (lo - 0xDC00);
              pos += 4;
            } else pos = save;
          }
          if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
            failAt("bad unicode escape in a string");
          appendUtf8(out, cp);
          break;
        }
        default:
          failAt("unknown escape in a string at byte " +
                 std::to_string(pos - 2));
      }
    }
    failAt("unterminated string");
  }
  std::string stringValue(const std::string& what) {
    if (peek() != '"') failAt(what + " must be a string");
    return parseString();
  }
  void skipValue(int depth) {
    if (depth > 32) failAt("JSON is nested too deeply");
    int b = peek();
    if (b == '"') {
      parseString();
      return;
    }
    if (b == '{') {
      pos++;
      if (peek() == '}') {
        pos++;
        return;
      }
      for (;;) {
        parseString();
        expect(':', "':'");
        skipValue(depth + 1);
        int next = peek();
        if (next == ',') {
          pos++;
          continue;
        }
        if (next == '}') {
          pos++;
          return;
        }
        failAt("expected ',' or '}' at byte " +
               std::to_string(pos));
      }
    }
    if (b == '[') {
      pos++;
      if (peek() == ']') {
        pos++;
        return;
      }
      for (;;) {
        skipValue(depth + 1);
        int next = peek();
        if (next == ',') {
          pos++;
          continue;
        }
        if (next == ']') {
          pos++;
          return;
        }
        failAt("expected ',' or ']' at byte " +
               std::to_string(pos));
      }
    }
    size_t start = pos;
    while (pos < text.size() &&
           (std::isalnum((unsigned char)text[pos]) ||
            text[pos] == '-' || text[pos] == '+' ||
            text[pos] == '.'))
      pos++;
    std::string token = text.substr(start, pos - start);
    if (token == "true" || token == "false" || token == "null")
      return;
    std::string digits;
    for (char c : token)
      if (c != '-' && c != '+' && c != '.') digits += c;
    if (token.empty() || !isNumericId(digits))
      failAt("bad JSON value at byte " + std::to_string(start));
  }
  // Object body loop helper: calls fn(key) after each key and
  // ':'; the caller consumes the value.
  template <typename Fn>
  void objectBody(Fn&& fn) {
    if (peek() == '}') {
      pos++;
      return;
    }
    for (;;) {
      std::string key = parseString();
      expect(':', "':'");
      fn(key);
      int next = peek();
      if (next == ',') {
        pos++;
        continue;
      }
      if (next == '}') {
        pos++;
        return;
      }
      failAt("expected ',' or '}' at byte " + std::to_string(pos));
    }
  }
  RegVersion parseVersionEntry(const std::string& pkgName,
                               const std::string& version) {
    RegVersion entry;
    entry.version = version;
    expect('{', "'{' for package '" + pkgName + "' version " +
                    version);
    std::set<std::string> seen;
    objectBody([&](const std::string& key) {
      if (!seen.insert(key).second)
        failAt("key '" + key + "' is given twice for package '" +
               pkgName + "' version " + version);
      std::string what = "package '" + pkgName + "' version " +
                         version + " key '" + key + "'";
      if (key == "git") entry.git = stringValue(what);
      else if (key == "tag" || key == "rev") {
        std::string ref = stringValue(what);
        if (!entry.ref.empty())
          failAt("package '" + pkgName + "' version " + version +
                 " gives both tag and rev");
        entry.ref = ref;
        entry.refKind = key;
      } else if (key == "subdir") entry.subdir = stringValue(what);
      else if (key == "sha256") {
        entry.sha256 = stringValue(what);
        for (char& c : entry.sha256)
          c = (char)std::tolower((unsigned char)c);
      } else if (key == "description")
        entry.description = cleanDescription(stringValue(what));
      else
        failAt("unknown key '" + key + "' for package '" + pkgName +
               "' version " + version +
               " (keys are git, tag, rev, subdir, sha256, "
               "description)");
    });
    if (entry.git.empty())
      failAt("package '" + pkgName + "' version " + version +
             " has no git URL");
    if (!validGitUrl(entry.git))
      failAt("package '" + pkgName + "' version " + version +
             " has an invalid git URL '" + entry.git +
             "' (URLs start with https://, http://, git@, ssh://, "
             "or file://)");
    if (!entry.ref.empty() && !validGitRef(entry.ref))
      failAt("package '" + pkgName + "' version " + version +
             " has an invalid " + entry.refKind + " ref '" +
             entry.ref + "'");
    if (!entry.subdir.empty() && !validSubdir(entry.subdir))
      failAt("package '" + pkgName + "' version " + version +
             " has an invalid subdir '" + entry.subdir +
             "' (subdir is a relative folder inside the git "
             "repository)");
    if (!entry.sha256.empty()) {
      bool ok = entry.sha256.size() == 64;
      if (ok)
        for (unsigned char c : entry.sha256)
          if (!std::isxdigit(c)) ok = false;
      if (!ok)
        failAt("package '" + pkgName + "' version " + version +
               " sha256 must be 64 hex digits");
    }
    return entry;
  }
  RegPackage parsePackage(const std::string& pkgName) {
    RegPackage pkg;
    pkg.name = pkgName;
    expect('{', "'{' for package '" + pkgName + "'");
    std::set<std::string> seen;
    bool seenVersions = false;
    objectBody([&](const std::string& key) {
      if (!seen.insert(key).second)
        failAt("key '" + key + "' is given twice for package '" +
               pkgName + "'");
      if (key == "description") {
        pkg.description = cleanDescription(
            stringValue("package '" + pkgName + "' description"));
      } else if (key == "versions") {
        seenVersions = true;
        expect('{', "'{' for package '" + pkgName + "' versions");
        std::set<std::string> versionNames;
        objectBody([&](const std::string& version) {
          if (!versionNames.insert(version).second)
            failAt("version " + version +
                   " is given twice for package '" + pkgName + "'");
          if (!validVersion(version))
            failAt("package '" + pkgName +
                   "' has an invalid version '" + version +
                   "' (versions are MAJOR.MINOR.PATCH, like "
                   "1.0.0)");
          pkg.versions.push_back(
              parseVersionEntry(pkgName, version));
          if (pkg.versions.size() > 1000)
            failAt("package '" + pkgName +
                   "' lists too many versions (limit 1000)");
        });
      } else {
        failAt("unknown key '" + key + "' for package '" + pkgName +
               "' (keys are description, versions)");
      }
    });
    if (!seenVersions || pkg.versions.empty())
      failAt("package '" + pkgName + "' lists no versions");
    std::sort(pkg.versions.begin(), pkg.versions.end(),
              [](const RegVersion& a, const RegVersion& b) {
                return compareVersion(a.version, b.version) > 0;
              });
    if (pkg.description.empty() &&
        !pkg.versions[0].description.empty())
      pkg.description = pkg.versions[0].description;
    return pkg;
  }
  std::vector<RegPackage> parse() {
    std::vector<RegPackage> packages;
    if (text.size() > 4194304)
      failAt("index is too large (limit 4 MiB)");
    expect('{', "'{' at the start of the index");
    std::set<std::string> seen;
    bool seenPackages = false;
    objectBody([&](const std::string& key) {
      if (!seen.insert(key).second)
        failAt("key '" + key + "' is given twice");
      if (key == "version") {
        size_t start = pos;
        skipValue(0);
        std::string token = trimWs(text.substr(start, pos - start));
        if (token != "1")
          failAt("unsupported registry index version '" + token +
                 "' (this Born reads version 1)");
      } else if (key == "packages") {
        seenPackages = true;
        expect('{', "'{' for packages");
        std::set<std::string> names;
        objectBody([&](const std::string& name) {
          if (!names.insert(name).second)
            failAt("package '" + name + "' is given twice");
          if (!isPackageName(name))
            failAt("invalid package name '" + name +
                   "' (package names are [a-z][a-z0-9_]*)");
          if (isStdModuleOrKeyword(name))
            failAt("package name '" + name +
                   "' collides with a Born standard library module "
                   "or keyword");
          packages.push_back(parsePackage(name));
          if (packages.size() > 10000)
            failAt("index lists too many packages (limit 10000)");
        });
      } else {
        failAt("unknown key '" + key +
               "' (keys are version, packages)");
      }
    });
    if (!seenPackages) failAt("index has no packages object");
    if (peek() != -1)
      failAt("unexpected text after the index at byte " +
             std::to_string(pos));
    std::sort(packages.begin(), packages.end(),
              [](const RegPackage& a, const RegPackage& b) {
                return a.name < b.name;
              });
    return packages;
  }
};

static std::string registryUrlFor(
    const std::string& manifestRegistryUrl) {
  const char* env = getenv("BORN_REGISTRY");
  if (env && *env) return env;
  if (!manifestRegistryUrl.empty()) return manifestRegistryUrl;
  return kRegistryDefault;
}
static std::string registryFilePath(const std::string& url) {
  std::string rest = url.substr(7);
  if (rest.rfind("localhost/", 0) == 0) rest = rest.substr(9);
  std::string path;
  for (size_t i = 0; i < rest.size(); i++) {
    if (rest[i] == '%') {
      auto hexVal = [](char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
      };
      if (i + 2 >= rest.size() || hexVal(rest[i + 1]) < 0 ||
          hexVal(rest[i + 2]) < 0)
        fail(url, 0, 0,
             "invalid registry URL '" + url + "' (bad % escape)",
             "");
      path += (char)(hexVal(rest[i + 1]) * 16 + hexVal(rest[i + 2]));
      i += 2;
    } else path += rest[i];
  }
  if (path.size() >= 3 && path[0] == '/' && path[1] != '/' &&
      path[2] == ':')
    path = path.substr(1);
  return path;
}
// Fetch the index text. HTTPS goes through curl (or wget),
// always an argv array with verified TLS and no shell, exactly
// as git fetching already uses the system git.
static std::string fetchRegistry(const std::string& url,
                                 bool offline) {
  if (!validRegistryUrl(url))
    fail(url, 0, 0,
         "invalid registry URL '" + url +
             "' (use https://... for a registry index, file://... "
             "for a local index, or http://127.0.0.1/... for local "
             "development)",
         "");
  if (url.rfind("file://", 0) == 0) {
    std::string path = registryFilePath(url);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec))
      fail(url, 0, 0,
           "cannot read registry index file " + path + " (from " +
               url + ")",
           "");
    auto size = std::filesystem::file_size(path, ec);
    if (!ec && size > 4194304)
      fail(url, 0, 0,
           "registry index at " + url +
               " is malformed: index is too large (limit 4 MiB)",
           "");
    std::string text, err;
    if (!readFileText(path, text, err))
      fail(url, 0, 0,
           "cannot read registry index file " + path + " (from " +
               url + ")",
           "");
    return text;
  }
  if (offline)
    fail(url, 0, 0,
         "registry at " + url +
             " needs the network and --offline was given (use a "
             "file:// registry for a local index, or drop "
             "--offline; installed packages still build offline "
             "from the cache)",
         "");
  ProcessResult r = runProcess(
      {"curl", "-fsSL", "--max-time", "30", "--connect-timeout",
       "10", "--max-filesize", "4194304", "--proto",
       "=https,http", "--proto-redir", "=https", "-A",
       "born-registry/1", "--", url},
      true);
  if (!r.started || r.exitCode != 0)
    r = runProcess({"wget", "-q", "-O", "-", "--timeout=30",
                    "--tries=1", url},
                   true);
  if (!r.started || r.exitCode != 0)
    fail(url, 0, 0,
         "cannot fetch registry index from " + url +
             " (check the URL and your connection; HTTPS "
             "registries are fetched with curl or wget, which "
             "must be on PATH)",
         "");
  if (r.out.size() > 4194304)
    fail(url, 0, 0,
         "registry index at " + url +
             " is malformed: index is too large (limit 4 MiB)",
         "");
  return r.out;
}
static std::vector<RegPackage> loadRegistry(
    const std::string& manifestRegistryUrl, bool offline,
    std::string& urlOut) {
  urlOut = registryUrlFor(manifestRegistryUrl);
  RegistryParser parser;
  parser.text = fetchRegistry(urlOut, offline);
  parser.url = urlOut;
  return parser.parse();
}

static int pkgSearch(const std::string& query, bool offline,
                     bool json) {
  std::string manifestRegistryUrl;
  std::string manifestPath = findManifestUpward(".");
  if (!manifestPath.empty())
    manifestRegistryUrl = parseManifest(manifestPath).registryUrl;
  std::string url;
  auto packages = loadRegistry(manifestRegistryUrl, offline, url);
  std::string needle = query;
  for (char& c : needle) c = (char)std::tolower((unsigned char)c);
  struct Match {
    std::string name, versions, description;
    std::vector<std::string> versionList;
  };
  std::vector<Match> matches;
  for (auto& pkg : packages) {
    std::string lowerName = pkg.name, lowerDesc = pkg.description;
    for (char& c : lowerName)
      c = (char)std::tolower((unsigned char)c);
    for (char& c : lowerDesc)
      c = (char)std::tolower((unsigned char)c);
    if (!needle.empty() &&
        lowerName.find(needle) == std::string::npos &&
        lowerDesc.find(needle) == std::string::npos)
      continue;
    Match m;
    m.name = pkg.name;
    m.description = pkg.description;
    for (auto& entry : pkg.versions) {
      if (!m.versions.empty()) m.versions += ", ";
      m.versions += entry.version;
      m.versionList.push_back(entry.version);
    }
    matches.push_back(m);
  }
  if (json) {
    std::string out = "{\"ok\":true,\"packages\":[";
    bool first = true;
    for (auto& m : matches) {
      if (!first) out += ",";
      first = false;
      out += "{\"name\":\"" + jsonEscape(m.name) +
             "\",\"versions\":[";
      bool firstVersion = true;
      for (auto& v : m.versionList) {
        if (!firstVersion) out += ",";
        firstVersion = false;
        out += "\"" + jsonEscape(v) + "\"";
      }
      out += "],\"description\":\"" + jsonEscape(m.description) +
             "\"}";
    }
    out += "]}";
    printf("%s\n", out.c_str());
    return 0;
  }
  if (matches.empty()) {
    if (query.empty()) printf("registry lists no packages\n");
    else printf("no packages match '%s'\n", query.c_str());
    return 0;
  }
  for (auto& m : matches) {
    if (!m.description.empty())
      printf("%s %s - %s\n", m.name.c_str(), m.versions.c_str(),
             m.description.c_str());
    else
      printf("%s %s\n", m.name.c_str(), m.versions.c_str());
  }
  return 0;
}

// Resolve name[@version] through the registry into an ordinary
// git dependency.
static DepSpec registryDep(const std::string& name,
                           const std::string& wantedVersion,
                           const std::string& manifestRegistryUrl,
                           bool offline, std::string& versionOut,
                           std::string& sha256Out) {
  std::string url;
  auto packages = loadRegistry(manifestRegistryUrl, offline, url);
  const RegPackage* found = nullptr;
  for (auto& pkg : packages)
    if (pkg.name == name) found = &pkg;
  if (!found) {
    std::string hint;
    std::vector<std::string> suggestions;
    for (auto& pkg : packages)
      if (pkg.name.find(name) != std::string::npos ||
          name.find(pkg.name) != std::string::npos)
        suggestions.push_back(pkg.name);
    if (!suggestions.empty()) {
      hint = " (similar: ";
      for (size_t i = 0; i < suggestions.size(); i++) {
        if (i) hint += ", ";
        hint += suggestions[i];
      }
      hint += ")";
    }
    fail(url, 0, 0,
         "package '" + name + "' not found in registry " + url +
             hint + " (try: born search " + name + ")",
         "");
  }
  const RegVersion* chosen = &found->versions[0];
  if (!wantedVersion.empty()) {
    bool matched = false;
    for (auto& entry : found->versions)
      if (entry.version == wantedVersion) {
        chosen = &entry;
        matched = true;
      }
    if (!matched) {
      std::string available;
      for (auto& entry : found->versions) {
        if (!available.empty()) available += ", ";
        available += entry.version;
      }
      fail(url, 0, 0,
           "package '" + name + "' has no version " +
               wantedVersion + " in registry " + url +
               " (available: " + available + ")",
           "");
    }
  }
  versionOut = chosen->version;
  sha256Out = chosen->sha256;
  DepSpec dep;
  dep.name = name;
  dep.git = chosen->git;
  dep.ref = chosen->ref;
  dep.refKind = chosen->refKind;
  if (dep.ref.empty()) {
    dep.ref = "v" + chosen->version;
    dep.refKind = "tag";
  }
  dep.subdir = chosen->subdir;
  return dep;
}
static bool isRegistrySpec(const std::string& spec) {
  if (spec.find("://") != std::string::npos ||
      spec.rfind("git@", 0) == 0)
    return false;
  std::string name = spec.substr(0, spec.find('@'));
  if (name.empty()) return false;
  for (unsigned char c : name)
    if (!std::isalnum(c) && c != '_') return false;
  return std::isalnum((unsigned char)name[0]) != 0;
}

static int pkgInstall(bool offline, bool json) {
  std::string manifestPath = findManifestUpward(".");
  if (manifestPath.empty())
    fail("born.toml", 0, 0,
         "no born.toml found in this folder or above it; run: "
         "born init",
         "");
  PackageResolution res =
      resolvePackages(manifestPath, offline, ResolveMode::Install);
  if (json) printJsonOk();
  else
    printf("ok: %zu package(s) installed\n", res.packages.size());
  return 0;
}

// born add <name>[@version] | born add <git-url>[@ref] |
// born add --path <dir>. A registry add refuses a name that
// collides with the root package or with an existing
// dependency from a different source (same git URL with a new
// version is an upgrade), verifies the registry sha256 when
// the index lists one, and restores born.toml/born.lock on
// any failure.
static int pkgAdd(const std::string& arg, bool isPath, bool offline,
                  bool json) {
  bool registryAdd = !isPath && isRegistrySpec(arg);
  std::string manifestPath = findManifestUpward(".");
  Manifest rootManifest;
  bool haveRoot = !manifestPath.empty();
  if (haveRoot) rootManifest = parseManifest(manifestPath);
  // Snapshot for registry rollback, before anything is written.
  std::string snapManifestPath =
      haveRoot ? manifestPath : "born.toml";
  std::filesystem::path snapDir =
      std::filesystem::path(snapManifestPath).parent_path();
  std::string snapLockPath =
      (snapDir / "born.lock").string();
  if (snapDir.empty()) snapLockPath = "born.lock";
  auto readIfExists = [](const std::string& path, bool& exists) {
    std::error_code ec;
    exists = std::filesystem::is_regular_file(path, ec);
    std::string text, err;
    if (exists) readFileText(path, text, err);
    return text;
  };
  bool snapManifestExists = false, snapLockExists = false;
  std::string snapManifestText =
      readIfExists(snapManifestPath, snapManifestExists);
  std::string snapLockText =
      readIfExists(snapLockPath, snapLockExists);
  auto rollback = [&]() {
    auto restoreOne = [](const std::string& path, bool exists,
                         const std::string& text) {
      std::error_code ec;
      if (exists) {
        std::string err;
        writeFileAtomic(path, text, err);
      } else {
        std::filesystem::remove(path, ec);
      }
    };
    restoreOne(snapManifestPath, snapManifestExists,
               snapManifestText);
    restoreOne(snapLockPath, snapLockExists, snapLockText);
  };
  DepSpec dep;
  std::string regVersion, regSha256;
  if (isPath) {
    std::filesystem::path dir(arg);
    std::string depManifestPath = (dir / "born.toml").string();
    std::error_code ec;
    if (!std::filesystem::is_regular_file(depManifestPath, ec))
      fail(depManifestPath, 0, 0,
           "no born.toml in " + arg +
               "; a path dependency must be a package folder",
           "");
    Manifest m = parseManifest(depManifestPath);
    dep.name = m.name;
    dep.path = arg;
    while (dep.path.size() > 1 && dep.path.back() == '/')
      dep.path.pop_back();
  } else if (registryAdd) {
    std::string name = arg, wantedVersion;
    size_t at = arg.find('@');
    if (at != std::string::npos) {
      name = arg.substr(0, at);
      wantedVersion = arg.substr(at + 1);
      if (!validVersion(wantedVersion))
        fail("born.toml", 0, 0,
             "invalid version '" + wantedVersion + "' in '" + arg +
                 "' (versions are MAJOR.MINOR.PATCH, like: born "
                 "add " +
                 name + "@1.0.0)",
             "");
    }
    if (!isPackageName(name))
      fail("born.toml", 0, 0,
           "invalid package name '" + name +
               "' (package names are [a-z][a-z0-9_]*; for a git "
               "dependency write the full URL, like: born add "
               "https://github.com/user/" +
               name + "@v1.0.0)",
           "");
    if (isStdModuleOrKeyword(name))
      fail("born.toml", 0, 0,
           "package name '" + name +
               "' collides with a Born standard library module or "
               "keyword",
           "");
    dep = registryDep(name, wantedVersion,
                      haveRoot ? rootManifest.registryUrl : "",
                      offline, regVersion, regSha256);
    std::string rootName = haveRoot
                               ? rootManifest.name
                               : sanitizePackageName(cwdBasename());
    if (dep.name == rootName)
      fail("born.toml", 0, 0,
           "package '" + dep.name +
               "' collides with this package's own name in "
               "born.toml; rename one of them",
           "");
    if (haveRoot)
      for (auto& existing : rootManifest.deps)
        if (existing.name == dep.name &&
            (existing.path.empty() == false ||
             existing.git != dep.git)) {
          std::string existingSource =
              existing.path.empty()
                  ? "git " + existing.git
                  : "path " + existing.path;
          fail("born.toml", 0, 0,
               "package '" + dep.name +
                   "' is already a dependency from a different "
                   "source (" +
                   existingSource +
                   ") in born.toml; edit born.toml by hand to "
                   "switch sources, so a registry entry cannot "
                   "silently replace it",
               "");
        }
  } else {
    // Split url@ref: the '@' whose left side is a valid git URL
    // with a path and whose right side is a valid ref. This keeps
    // git@host:user/repo and https://user@host/repo intact.
    std::string url = arg, ref;
    for (size_t i = 0; i < arg.size(); i++) {
      if (arg[i] != '@') continue;
      std::string left = arg.substr(0, i);
      std::string right = arg.substr(i + 1);
      if (!validGitUrl(left) || !validGitRef(right)) continue;
      size_t schemeEnd = left.find("://");
      size_t pathStart = schemeEnd == std::string::npos
                             ? left.find(':')
                             : left.find('/', schemeEnd + 3);
      if (pathStart == std::string::npos ||
          pathStart + 1 >= left.size())
        continue;
      url = left;
      ref = right;
      break;
    }
    if (!validGitUrl(url))
      fail("born.toml", 0, 0,
           "invalid git URL '" + arg +
               "' (URLs start with https://, http://, git@, ssh://, "
               "or file://; add a ref like: born add <url>@v1.0.0)",
           "");
    std::string base = url;
    while (!base.empty() && base.back() == '/') base.pop_back();
    size_t slash = base.find_last_of("/:");
    if (slash != std::string::npos) base = base.substr(slash + 1);
    if (base.size() > 4 &&
        base.substr(base.size() - 4) == ".git")
      base = base.substr(0, base.size() - 4);
    dep.name = sanitizePackageName(base);
    if (!isPackageName(dep.name))
      fail("born.toml", 0, 0,
           "cannot tell a package name from the URL '" + url +
               "'; the repository name must become a valid package "
               "name (lowercase letters, digits, underscores)",
           "");
    dep.git = url;
    dep.ref = ref;
    dep.refKind = ref.empty() ? "" : "tag";
  }
  // Edit the nearest manifest at or above the current folder;
  // create one here if there is none.
  if (manifestPath.empty()) {
    std::string name = sanitizePackageName(cwdBasename());
    if (!isPackageName(name))
      fail("born.toml", 0, 0,
           "cannot tell a package name from this folder; run: "
           "born init <name> first",
           "");
    writeNewManifest(name);
    manifestPath = "born.toml";
  } else if (isPath) {
    // The --path argument is relative to the current folder; the
    // manifest stores it relative to the manifest folder.
    std::error_code ec;
    std::filesystem::path manifestDir =
        std::filesystem::path(manifestPath).parent_path();
    std::filesystem::path cwd =
        std::filesystem::weakly_canonical(
            std::filesystem::absolute(".", ec), ec);
    if (manifestDir != cwd) {
      std::filesystem::path absArg = std::filesystem::weakly_canonical(
          std::filesystem::absolute(arg, ec), ec);
      std::filesystem::path rel =
          std::filesystem::relative(absArg, manifestDir, ec);
      if (!ec && !rel.empty()) dep.path = rel.generic_string();
    }
  }
  PackageResolution res;
  try {
    upsertDependency(manifestPath, dep);
    res = resolvePackages(manifestPath, offline,
                          ResolveMode::Install);
  } catch (...) {
    if (registryAdd) rollback();
    throw;
  }
  if (registryAdd && !regSha256.empty()) {
    std::string installedSha;
    for (auto& pkg : res.packages)
      if (pkg.spec.name == dep.name) installedSha = pkg.sha256;
    if (installedSha != regSha256) {
      rollback();
      fail("born.toml", 0, 0,
           "package '" + dep.name + "' " + regVersion +
               " hash mismatch: the registry lists sha256 " +
               regSha256 + " but the installed files hash to " +
               installedSha +
               "; born.toml and born.lock were restored, nothing "
               "was added",
           "");
    }
  }
  if (json) printJsonOk();
  else {
    if (registryAdd)
      printf("added %s@%s from registry\n", dep.name.c_str(),
             regVersion.c_str());
    else
      printf("added %s\n", dep.name.c_str());
    printf("ok: %zu package(s) installed\n", res.packages.size());
  }
  return 0;
}

// `born lsp`, `born debug`, and `born build --debug` in the C++
// bootstrap: the language server and the debugger are written in
// Born (src-born/lsp.born, src-born/debug.born) and ship in the
// Born-built compiler. The bootstrap delegates to a Born-built
// compiler when one is available -- $BORN_COMPILER first, then
// the legacy $BORN_LSP_COMPILER, then born-born2 / born-born
// beside this executable (the self-host build layout) -- and
// otherwise says plainly how to get one. Delegation replaces
// this process on Linux and forwards the standard streams on
// Windows, so the editor or terminal talks to the real tool
// either way, and debug info emitted through either entry point
// is byte-identical.
static std::string ownExePath() {
#ifdef _WIN32
  char buf[4096];
  BornDword n = GetModuleFileNameA(nullptr, buf, sizeof(buf));
  if (n == 0 || n >= sizeof(buf)) return "";
  return std::string(buf, n);
#else
  char buf[4096];
  ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  if (n <= 0) return "";
  buf[n] = '\0';
  return std::string(buf);
#endif
}
static int delegateToBornCompiler(const std::vector<std::string>& args,
                                  const std::string& what) {
  std::vector<std::string> candidates;
  if (const char* env = getenv("BORN_COMPILER"); env && *env)
    candidates.push_back(env);
  if (const char* env = getenv("BORN_LSP_COMPILER"); env && *env)
    candidates.push_back(env);
  std::string own = ownExePath();
  std::filesystem::path ownDir =
      own.empty() ? std::filesystem::path(".")
                  : std::filesystem::path(own).parent_path();
#ifdef _WIN32
  candidates.push_back((ownDir / "born-born2.exe").string());
  candidates.push_back((ownDir / "born-born.exe").string());
#else
  candidates.push_back((ownDir / "born-born2").string());
  candidates.push_back((ownDir / "born-born").string());
#endif
  std::error_code ec;
  std::filesystem::path ownCanon =
      own.empty() ? std::filesystem::path()
                  : std::filesystem::weakly_canonical(
                        std::filesystem::absolute(own, ec), ec);
  for (const std::string& cand : candidates) {
    std::filesystem::path candPath(cand);
    if (!std::filesystem::is_regular_file(candPath, ec)) continue;
    std::filesystem::path candCanon = std::filesystem::weakly_canonical(
        std::filesystem::absolute(candPath, ec), ec);
    if (!ownCanon.empty() && candCanon == ownCanon) continue;
#ifdef _WIN32
    std::string cmdLine = winQuoteArg(cand);
    for (const std::string& arg : args) cmdLine += " " + winQuoteArg(arg);
    BornStartupInfoA startup{};
    startup.cb = sizeof(startup);
    startup.flags = 0x100;  // STARTF_USESTDHANDLES
    startup.stdInput = GetStdHandle((BornDword)-10);
    startup.stdOutput = GetStdHandle((BornDword)-11);
    startup.stdError = GetStdHandle((BornDword)-12);
    BornProcessInformation info{};
    std::vector<char> mutableCmd(cmdLine.begin(), cmdLine.end());
    mutableCmd.push_back('\0');
    if (!CreateProcessA(nullptr, mutableCmd.data(), nullptr, nullptr, 1, 0,
                        nullptr, nullptr, &startup, &info))
      continue;
    WaitForSingleObject(info.process, 0xFFFFFFFFu);
    BornDword code = 1;
    GetExitCodeProcess(info.process, &code);
    CloseHandle(info.thread);
    CloseHandle(info.process);
    return (int)code;
#else
    if (access(cand.c_str(), X_OK) != 0) continue;
    fflush(nullptr);
    std::vector<char*> execArgs;
    execArgs.push_back(const_cast<char*>(cand.c_str()));
    for (const std::string& arg : args)
      execArgs.push_back(const_cast<char*>(arg.c_str()));
    execArgs.push_back(nullptr);
    execv(cand.c_str(), execArgs.data());
    // execv only returns on failure; try the next candidate.
#endif
  }
  fprintf(stderr,
          "born %s: this tool is part of the Born-built compiler, "
          "and this C++ bootstrap could not find one.\n"
          "Build it with: born build src-born/main.born -o born-born\n"
          "(then born-born %s, or keep born-born beside this "
          "executable, or set BORN_COMPILER to its path).\n",
          what.c_str(), what.c_str());
  return 2;
}

static int runMain(int argc, char** argv, bool json) {
  auto cliFail = [&](const std::string& msg, bool usage = false) {
    // CLI-level errors honor --json too: one JSON object on stdout.
    if (json) {
      printJsonErrorMessage(msg);
    } else {
      fprintf(stderr, "%s\n", msg.c_str());
      if (usage) {
        fprintf(stderr, "\n");
        printUsage();
      }
    }
    return 2;
  };
  if (argc < 2) { printUsage(); return 2; }
  std::string cmd = argv[1];
  if (cmd == "--version" || cmd == "version") {
    if (argc > 2)
      return cliFail(std::string("unknown option '") + argv[2] +
                     "' for --version");
    printf("%s\n", kVersion);
    return 0;
  }
  if (cmd == "--help" || cmd == "help" || cmd == "-h") { printUsage(); return 0; }
  if (cmd == "lsp") {
    if (argc > 2)
      return cliFail(std::string("unknown option '") + argv[2] +
                     "' for born lsp");
    return delegateToBornCompiler({"lsp"}, "lsp");
  }
  if (cmd == "debug" ||
      (cmd == "build" && [&] {
         for (int i = 2; i < argc; i++) {
           std::string arg = argv[i];
           if (arg == "-o" || arg == "--target") { i++; continue; }
           if (arg == "--debug") return true;
         }
         return false;
       }())) {
    std::vector<std::string> args;
    for (int i = 1; i < argc; i++) args.push_back(argv[i]);
    return delegateToBornCompiler(args, cmd);
  }
  if (cmd != "build" && cmd != "check" && cmd != "fmt" &&
      cmd != "emit-runtime" && cmd != "init" && cmd != "add" &&
      cmd != "install" && cmd != "search")
    return cliFail("unknown command '" + cmd + "'", true);
  std::string positional;  // source file, package name, or git URL
  std::string outputPath;
  std::string addPath;
  bool fmtCheck = false;
  bool offline = false;
#ifdef _WIN32
  Target target = Target::Windows;
#else
  Target target = Target::Linux;
#endif
  for (int i = 2; i < argc; i++) {
    std::string arg = argv[i];
    if (arg == "-o") {
      if (cmd != "build" && cmd != "emit-runtime")
        return cliFail("unknown option '-o' for born " + cmd);
      if (i + 1 >= argc) return cliFail("-o needs an output path");
      outputPath = argv[++i];
    } else if (arg == "--target") {
      if (cmd != "build" && cmd != "emit-runtime")
        return cliFail("unknown option '--target' for born " + cmd);
      if (i + 1 >= argc) return cliFail("--target needs windows, linux or wasm");
      std::string t = argv[++i];
      if (t == "windows") target = Target::Windows;
      else if (t == "linux") target = Target::Linux;
      else if (t == "wasm") target = Target::Wasm;
      else if (t == "android" || t == "android-console")
        return cliFail("the Android target is in the Born-written compiler "
                       "(born-born / shipped born); this C++ bootstrap "
                       "builds windows, linux and wasm only");
      else return cliFail("unknown target '" + t + "' (use windows, linux, wasm, android or android-console)");
    } else if (arg == "--path") {
      if (cmd != "add")
        return cliFail("unknown option '--path' for born " + cmd);
      if (i + 1 >= argc) return cliFail("--path needs a folder");
      if (!addPath.empty() || !positional.empty())
        return cliFail("born add takes one dependency", true);
      addPath = argv[++i];
    } else if (arg == "--offline") {
      if (cmd != "build" && cmd != "check" && cmd != "install" &&
          cmd != "add" && cmd != "search")
        return cliFail("unknown option '--offline' for born " + cmd);
      offline = true;
    } else if (arg == "--json") {
      json = true;
    } else if (arg == "--check" && cmd == "fmt") {
      fmtCheck = true;
    } else if (!arg.empty() && arg[0] != '-' && positional.empty() &&
               addPath.empty()) {
      positional = arg;
    } else {
      return cliFail("unknown option '" + arg + "'");
    }
  }

  if (cmd == "init") return pkgInit(positional, json);
  if (cmd == "install") {
    if (!positional.empty())
      return cliFail("unknown option '" + positional +
                     "' for born install");
    return pkgInstall(offline, json);
  }
  if (cmd == "search") return pkgSearch(positional, offline, json);
  if (cmd == "add") {
    if (addPath.empty() && positional.empty())
      return cliFail(
          "born add needs a package name, a git URL, or --path "
          "<dir>",
          true);
    return pkgAdd(addPath.empty() ? positional : addPath,
                  !addPath.empty(), offline, json);
  }

  std::string sourcePath = positional;
  if ((cmd == "fmt" || cmd == "emit-runtime") && sourcePath.empty())
    return cliFail("missing source file", true);

  if (cmd == "fmt") {
    std::string source, readErr;
    if (!readFileText(sourcePath, source, readErr))
      fail(sourcePath, 0, 0, readErr, "");
    // The file must parse; never reformat a broken file. Depth
    // limits apply here too, and the file is left unchanged.
    Lexer lexer(sourcePath, source);
    Parser parser(sourcePath, lexer, lexer.run());
    parser.parseProgram(true, false);
    std::string formatted = formatSource(source);
    if (fmtCheck) {
      if (formatted != source) {
        CompileError e{sourcePath, 0, 0,
                       sourcePath + " is not formatted; run: born fmt " +
                           sourcePath,
                       "", ""};
        if (json) printJsonError(e);
        else fprintf(stderr, "%s\n", e.message.c_str());
        return 1;
      }
      if (json) printJsonOk();
      else printf("%s: formatted\n", sourcePath.c_str());
      return 0;
    }
    if (formatted != source) {
      std::string writeErr;
      if (!writeFileAtomic(sourcePath, formatted, writeErr))
        fail(sourcePath, 0, 0, writeErr, "");
      if (!json) printf("formatted %s\n", sourcePath.c_str());
    } else if (!json) {
      printf("%s: already formatted\n", sourcePath.c_str());
    }
    if (json) printJsonOk();
    return 0;
  }

  // Package resolution for build/check: with no file, the package
  // at or above the current folder; with a file, the nearest
  // born.toml at or above the file, then the current folder.
  std::map<std::string, std::string> packages;
  std::string packageName;
  bool fromManifest = false;
  std::string urlManifestPath;
  if (cmd == "build" || cmd == "check") {
    std::string manifestPath;
    if (sourcePath.empty()) {
      manifestPath = findManifestUpward(".");
      if (manifestPath.empty())
        fail("born.toml", 0, 0,
             "no born.toml found in this folder or above it; run: "
             "born init, or build a file: born build <file.born>",
             "");
    } else {
      std::error_code ec;
      std::filesystem::path srcDir =
          std::filesystem::absolute(sourcePath, ec).parent_path();
      manifestPath = findManifestUpward(srcDir.string());
      if (manifestPath.empty()) manifestPath = findManifestUpward(".");
    }
    if (!manifestPath.empty()) {
      PackageResolution res = resolvePackages(
          manifestPath, offline, ResolveMode::BuildCheck);
      packages = res.entryByName;
      urlManifestPath = manifestPath;
      if (sourcePath.empty()) {
        sourcePath = packageEntry(res.root);
        packageName = res.root.name;
        fromManifest = true;
      }
    }
  }

  if (cmd == "build") {
    if (outputPath.empty()) {
      if (fromManifest) {
        // Named after the package, in the current folder.
        outputPath = packageName;
        if (target == Target::Windows) outputPath += ".exe";
        else if (target == Target::Wasm) outputPath += ".wasm";
      } else {
        std::filesystem::path p(sourcePath);
        std::string stem = p.stem().string();
        std::filesystem::path out = p.parent_path() / stem;
        if (target == Target::Windows) out += ".exe";
        else if (target == Target::Wasm) out += ".wasm";
        outputPath = out.string();
      }
    }
    // Never destroy the source: an extensionless source's default
    // output, or an explicit -o naming the source, is an error.
    if (samePath(outputPath, sourcePath))
      fail(sourcePath, 0, 0,
           "output path '" + outputPath +
               "' is the same file as the source; refusing to "
               "overwrite it (use -o with a different name)",
           "");
    std::error_code ec;
    if (std::filesystem::is_directory(outputPath, ec))
      fail(outputPath, 0, 0, "cannot write " + outputPath + " (it is a directory)", "");
  }

  if (cmd == "emit-runtime") gAllowRaw = true;
  // Direct URL imports (3.3.0): load in pending mode, turn every
  // unresolved URL import into a git dependency resolved through
  // the package system (cache + born.lock pinning, --offline
  // honored), then reload. Repeat, since a fetched package may
  // itself URL-import another. Without a born.toml the lock is
  // kept beside the main source file.
  Program prog;
  {
    std::vector<std::string> urlSpecs;
    for (int urlPass = 0;; urlPass++) {
      Loader loader;
      loader.requireStart = cmd != "emit-runtime";
      loader.packages = packages;
      loader.allowUrlPending = cmd == "build" || cmd == "check";
      prog = loader.load(sourcePath, true, nullptr);
      std::vector<std::string> fresh;
      for (auto& spec : loader.urlPending)
        if (std::find(urlSpecs.begin(), urlSpecs.end(), spec) ==
            urlSpecs.end())
          fresh.push_back(spec);
      if (fresh.empty()) break;
      if (urlPass >= 32)
        fail(sourcePath, 0, 0,
             "too many direct URL imports to resolve (limit 32 "
             "rounds; use born add and born.toml dependencies "
             "instead)",
             "");
      for (auto& spec : fresh) urlSpecs.push_back(spec);
      std::vector<DepSpec> urlDeps;
      for (auto& spec : urlSpecs)
        urlDeps.push_back(pkgUrlDep(spec, sourcePath));
      gExtraDeps = urlDeps;
      PackageResolution res;
      if (!urlManifestPath.empty()) {
        res = resolvePackages(urlManifestPath, offline,
                              ResolveMode::BuildCheck);
      } else {
        std::error_code ec;
        std::filesystem::path srcDir =
            std::filesystem::absolute(sourcePath, ec).parent_path();
        Manifest synth;
        synth.dir = srcDir.string();
        synth.file = (srcDir / "born.toml").string();
        res = resolvePackagesRoot(synth, synth.file, offline,
                                  ResolveMode::BuildCheck);
      }
      gExtraDeps.clear();
      packages = res.entryByName;
      for (size_t i = 0; i < urlSpecs.size(); i++)
        packages[urlSpecs[i]] = res.entryByName[urlDeps[i].name];
    }
  }
  if (cmd == "build") {
    // The output must not overwrite an imported file either.
    for (auto& kv : g_sourceLines) {
      if (samePath(outputPath, kv.first))
        fail(kv.first, 0, 0,
             "output path '" + outputPath +
                 "' is the same file as a source file; refusing to "
                 "overwrite it (use -o with a different name)",
             "");
    }
  }
  Checker checker(sourcePath, prog);
  checker.run();
  if (cmd == "check") {
    if (json) printJsonOk();
    else printf("%s: ok\n", sourcePath.c_str());
    return 0;
  }
  Optimizer optimizer(prog, checker);
  optimizer.run();
  CodeGen gen(prog, checker, target);
  if (cmd == "emit-runtime") {
    std::string jsonOut;
    if (target == Target::Wasm) {
      jsonOut = waEmitRuntimeJsonWasm(prog);
    } else {
      gen.genRuntimeProgram();
      jsonOut = gen.runtimeJson();
    }
    if (outputPath.empty()) {
      fwrite(jsonOut.data(), 1, jsonOut.size(), stdout);
    } else if (!writeFileChecked(outputPath, jsonOut.data(),
                                  jsonOut.size())) {
      fail(outputPath, 0, 0, "cannot write " + outputPath, "");
    }
    return 0;
  }
  std::vector<uint8_t> image = target == Target::Wasm
                                   ? waGenerateWasm(prog)
                                   : gen.buildImage();
  if (!writeFileChecked(outputPath, (const char*)image.data(), image.size()))
    fail(outputPath, 0, 0, "cannot write " + outputPath, "");
  if (target == Target::Wasm) {
    // Minimal host page beside the .wasm: glue only (instantiate,
    // stdout, virtual FS); the program itself is Born WebAssembly.
    std::string htmlPath = wasmHtmlPath(outputPath);
    std::error_code ec;
    if (!samePath(htmlPath, sourcePath) &&
        !std::filesystem::is_directory(htmlPath, ec)) {
      std::string html = wasmHostHtml(
          std::filesystem::path(outputPath).filename().string());
      writeFileChecked(htmlPath, html.data(), html.size());
    }
  }
#ifndef _WIN32
  {
    std::error_code ec;
    std::filesystem::permissions(
        outputPath,
        std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec |
            std::filesystem::perms::others_exec,
        std::filesystem::perm_options::add, ec);
  }
#endif
  if (json) printJsonOk();
  return 0;
}


int main(int argc, char** argv) {
  // Pre-scan for --json so even CLI-level errors (unknown flag or
  // target, missing file) emit one JSON object on stdout. Values of
  // -o/--target are not flags.
  bool json = false;
  for (int i = 1; i < argc; i++) {
    std::string arg = argv[i];
    if (arg == "-o" || arg == "--target" || arg == "--path") { i++; continue; }
    if (arg == "--json") json = true;
  }
  try {
    return runMain(argc, argv, json);
  } catch (const CompileError& e) {
    if (json) printJsonError(e);
    else printError(e);
    return 1;
  } catch (const std::bad_alloc&) {
    if (json)
      printf("{\"ok\":false,\"diagnostics\":[{\"file\":\"\",\"line\":0,"
             "\"column\":0,\"message\":\"out of memory\",\"suggestion\":null,"
             "\"source\":\"\"}]}\n");
    else
      fprintf(stderr, "error: out of memory\n");
    return 1;
  } catch (const std::exception& e) {
    if (json) printJsonErrorMessage(std::string("internal error: ") + e.what());
    else fprintf(stderr, "error: internal error: %s\n", e.what());
    return 1;
  } catch (...) {
    if (json) printJsonErrorMessage("internal error");
    else fprintf(stderr, "error: internal error\n");
    return 1;
  }
}
